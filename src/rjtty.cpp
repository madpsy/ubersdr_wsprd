// WSJT-X 3.3.0-beta13's JTTY receiver (rjtty.h): lib/jtty's Fortran, line
// for line, its names kept so the two read side by side. Arrays keep the
// Fortran's lower bounds where they are 0 (c0, c1, csync, s0) and are
// shifted by one where they are 1 (cand, active_messages, iwave: [i - 1]).
#include "rjtty.h"

#include <fftw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>

#include "fft.h"
#include "ft8_maths.h"
#include "jtty_codec.h"

namespace rjtty {

namespace {

using cf = std::complex<float>;
namespace jt = skimmer::jtty;

// ---------------------------------------------------------------------------
// gfortran's arithmetic.

// a*b and conjg(a)*b, a*conjg(b) as gfortran expands them (Fortran rules:
// the plain formula, no NaN recovery; no multiply-add fused).
inline cf cmul(cf a, cf b) {
    const float ar = a.real(), ai = a.imag(), br = b.real(), bi = b.imag();
    return cf(ar * br - ai * bi, ar * bi + ai * br);
}
inline cf cjmul(cf a, cf b) {  // conjg(a)*b
    const float ar = a.real(), ai = a.imag(), br = b.real(), bi = b.imag();
    return cf(ar * br + ai * bi, ar * bi - ai * br);
}
inline cf mulcj(cf a, cf b) {  // a*conjg(b)
    const float ar = a.real(), ai = a.imag(), br = b.real(), bi = b.imag();
    return cf(ar * br + ai * bi, ai * br - ar * bi);
}
inline float norm2(cf z) { return z.real() * z.real() + z.imag() * z.imag(); }  // real(z)**2+aimag(z)**2

// nint: round half away from zero, to a default integer.
inline int nint(float x) { return static_cast<int>(std::lround(x)); }
inline int nint(double x) { return static_cast<int>(std::lround(x)); }

// lib/db.f90
float db(float x) {
    float r = -99.0f;
    if (x > 1.259e-10f) r = 10.0f * ft8::log10f_glibc(x);
    return r;
}

// character(len=80): kept padded with blanks to 80.
constexpr int LEN80 = 80;
std::string f80(const std::string& s) {
    std::string r = s.substr(0, LEN80);
    r.resize(LEN80, ' ');
    return r;
}
int len_trim(const std::string& s) {
    int n = static_cast<int>(s.size());
    while (n > 0 && s[static_cast<size_t>(n - 1)] == ' ') --n;
    return n;
}
std::string trim(const std::string& s) { return s.substr(0, static_cast<size_t>(len_trim(s))); }
// s(a:b), 1-based, as a character(len=80) has it (blanks past its end).
std::string sub(const std::string& s, int a, int b) {
    if (b < a) return {};
    std::string p = f80(s);
    return p.substr(static_cast<size_t>(a - 1), static_cast<size_t>(b - a + 1));
}
// Fortran's string equality: shorter blank-padded.
bool feq(const std::string& a, const std::string& b) { return trim(a) == trim(b); }

// ---------------------------------------------------------------------------
// four2a's FFTs as rjtty makes them: in place, one plan per buffer address
// (and size and direction), FFTW_ESTIMATE (rjtty never sets the patience in
// /patience/, so npatience is 0). Each buffer is aligned as glibc's malloc
// gives an array this large (mmap: 16 bytes past a page), so FFTW sees the
// alignment it saw there.

// FFTW's planner, the process's wisdom set aside (as msk_frontend.cpp's make_plan).
template <typename Make>
fftwf_plan plan_apart(Make make) {
    std::lock_guard<std::mutex> lock(skimmer::fft_planner_lock());
    char* const saved = fftwf_export_wisdom_to_string();
    fftwf_forget_wisdom();
    skimmer::decoder_wisdom_before_plan();
    fftwf_plan p = make();
    skimmer::decoder_wisdom_after_plan();
    fftwf_forget_wisdom();
    if (saved) {
        fftwf_import_wisdom_from_string(saved);
        std::free(saved);
    }
    if (!p) throw std::runtime_error("rjtty: FFTW could not plan");
    return p;
}

class Buffer {
public:
    Buffer() = default;
    ~Buffer() { release(); }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    // n complex values, zero; plans kept until the size changes.
    void resize(int n) {
        if (n == n_) return;
        release();
        // 64-aligned plus 16 (as gfortran's arrays sit): room for both
        // whatever fftwf_malloc's alignment (8 under WebAssembly)
        raw_ = static_cast<char*>(fftwf_malloc(sizeof(cf) * static_cast<size_t>(n) + 64 + 16));
        if (!raw_) throw std::bad_alloc();
        const uintptr_t at = (reinterpret_cast<uintptr_t>(raw_) + 63) & ~uintptr_t{63};
        data_ = reinterpret_cast<cf*>(at + 16);
        n_ = n;
        std::fill(data_, data_ + n, cf());
    }
    int size() const { return n_; }
    cf* data() { return data_; }
    const cf* data() const { return data_; }
    cf& operator[](int i) { return data_[i]; }
    const cf& operator[](int i) const { return data_[i]; }

    // four2a(a, nfft, 1, isign, 1) on the first nfft values.
    void four2a(int nfft, int isign) {
        fftwf_plan p = nullptr;
        for (const auto& e : plans_)
            if (e.n == nfft && e.isign == isign) p = e.plan;
        if (!p) {
            auto* d = reinterpret_cast<fftwf_complex*>(data_);
            p = plan_apart([&] { return fftwf_plan_dft_1d(nfft, d, d, isign < 0 ? FFTW_FORWARD : FFTW_BACKWARD, FFTW_ESTIMATE); });
            plans_.push_back({nfft, isign, p});
        }
        fftwf_execute(p);
    }

private:
    struct Plan {
        int n, isign;
        fftwf_plan plan;
    };
    void release() {
        if (!plans_.empty()) {
            std::lock_guard<std::mutex> lock(skimmer::fft_planner_lock());
            for (auto& e : plans_) fftwf_destroy_plan(e.plan);
        }
        plans_.clear();
        if (raw_) fftwf_free(raw_);
        raw_ = nullptr;
        data_ = nullptr;
        n_ = 0;
    }
    char* raw_ = nullptr;
    cf* data_ = nullptr;
    int n_ = 0;
    std::vector<Plan> plans_;
};

// The plans WSJT-X makes with FFTW_MEASURE. Under WebAssembly FFTW times its
// candidates with a slow clock and MEASURE takes minutes an 8192-point plan;
// there its plans are not x86-64's anyway (no SIMD codelets), so ESTIMATE.
#ifdef __EMSCRIPTEN__
constexpr unsigned MEASURED = FFTW_ESTIMATE;
#else
constexpr unsigned MEASURED = FFTW_MEASURE;
#endif

// The sync surface's 8192-point FFT (build_s0's full path), out of place,
// the input kept: measured as WSJT-X measures it, with the process's wisdom.
class SyncFft {
public:
    explicit SyncFft(int n) : n_(n) {
        in_ = static_cast<cf*>(fftwf_malloc(sizeof(cf) * static_cast<size_t>(n)));
        out_ = static_cast<cf*>(fftwf_malloc(sizeof(cf) * static_cast<size_t>(n)));
        if (!in_ || !out_) throw std::bad_alloc();
        std::lock_guard<std::mutex> lock(skimmer::fft_planner_lock());
        skimmer::fft_load_wisdom();
        auto* i = reinterpret_cast<fftwf_complex*>(in_);
        auto* o = reinterpret_cast<fftwf_complex*>(out_);
        const unsigned flags = MEASURED | FFTW_PRESERVE_INPUT;
        plan_ = fftwf_plan_dft_1d(n, i, o, FFTW_FORWARD, flags | FFTW_WISDOM_ONLY);
        if (!plan_) {
            plan_ = fftwf_plan_dft_1d(n, i, o, FFTW_FORWARD, flags);
            skimmer::fft_save_wisdom();
        }
        if (!plan_) throw std::runtime_error("rjtty: FFTW could not plan");
        std::fill(in_, in_ + n, cf());
    }
    ~SyncFft() {
        std::lock_guard<std::mutex> lock(skimmer::fft_planner_lock());
        fftwf_destroy_plan(plan_);
        fftwf_free(in_);
        fftwf_free(out_);
    }
    SyncFft(const SyncFft&) = delete;
    SyncFft& operator=(const SyncFft&) = delete;
    cf* in() { return in_; }
    const cf* out() const { return out_; }
    void run() { fftwf_execute(plan_); }
    int size() const { return n_; }

private:
    int n_;
    cf* in_;
    cf* out_;
    fftwf_plan plan_;
};

// ---------------------------------------------------------------------------
// lib/twkfreq.f90 with a(2) = a(3) = 0: c4(1:npts) = c3(1:npts) mixed by a(1) Hz.
void twkfreq(const cf* c3, cf* c4, int npts, float fsample, float a1) {
    const float twopi = 6.283185307f;
    cf w(1.0f, 0.0f);
    const float dphi = a1 * (twopi / fsample);
    float s, c;
    ft8::sincosf_glibc(dphi, &s, &c);
    const cf wstep(c, s);
    for (int i = 0; i < npts; ++i) {
        w = cmul(w, wstep);
        c4[i] = cmul(w, c3[i]);
    }
}

// jtty_frequency_mixer.f90: twkfreq's oscillator, started part way.
struct Mixer {
    cf oscillator, step;
    void start(float frequency, float sample_rate, int skip_samples) {
        const float TWO_PI = 6.283185307f;
        const float phase_step = frequency * (TWO_PI / sample_rate);
        float s, c;
        ft8::sincosf_glibc(phase_step, &s, &c);
        step = cf(c, s);
        oscillator = cf(1.0f, 0.0f);
        for (int i = 0; i < skip_samples; ++i) oscillator = cmul(oscillator, step);
    }
    void mix(const cf* samples, cf* mixed, int n) {
        cf o = oscillator;
        for (int i = 0; i < n; ++i) {
            o = cmul(o, step);
            mixed[i] = cmul(o, samples[i]);
        }
        oscillator = o;
    }
};

// ---------------------------------------------------------------------------
// gen_jttywave(itone, nsym, nsps, 2.0, 6000.0, f0, cwave, ..., 1, nsym*nsps):
// gen_ft8wave_samples' render_gfsk (waveform_kernels.f90) for a constant
// pulse (bt 2), hmod 1, its edges repeated, its table output, then its ramps.

constexpr int TABLE_SIZE = 65536;
constexpr float TWOPI32 = 6.28318548202514648438f;   // 8*atan(1.0_real32)
constexpr double TWOPI64 = 6.283185307179586232;      // 8*atan(1.0_real64)

// sine_table: gfortran's compile-time cos and sin (correctly rounded) of
// sine_index*twopi32/table_size in single precision.
const std::vector<cf>& sine_table() {
    static const std::vector<cf> t = [] {
        std::vector<cf> v(TABLE_SIZE);
        for (int i = 0; i < TABLE_SIZE; ++i) {
            const float x = static_cast<float>(i) * TWOPI32 / static_cast<float>(TABLE_SIZE);
            const long double xl = x;
            v[static_cast<size_t>(i)] = cf(static_cast<float>(std::cos(xl)), static_cast<float>(std::sin(xl)));
        }
        return v;
    }();
    return t;
}

// Degree-7 fits to the Gaussian pulse's tail (waveform_kernels.f90).
constexpr float GAUSSIAN_TAIL[6][8] = {
    {5.0000001060e-01f, -4.0143699492e-01f, 2.7879711670e-05f, 6.7525139834e-02f, 8.4390282254e-04f,
     -1.2019631203e-02f, 1.8832168991e-03f, 3.2416026847e-04f},
    {1.5714766810e-01f, -2.4196063061e-01f, 1.2248410863e-01f, -4.0768555284e-04f, -2.0931988665e-02f,
     4.9998295295e-03f, 1.3055976697e-03f, -5.5327145377e-04f},
    {2.2083633794e-02f, -5.2982998986e-02f, 5.3648991606e-02f, -2.7283679391e-02f, 4.7874692750e-03f,
     2.1822789881e-03f, -1.4261730032e-03f, 2.5957854055e-04f},
    {1.2691003031e-03f, -4.2149261689e-03f, 6.4025699484e-03f, -5.7789798419e-03f, 3.3382097089e-03f,
     -1.2173568110e-03f, 2.5020123015e-04f, -2.0330375958e-05f},
    {2.8487585466e-05f, -1.2180120633e-04f, 2.4641871082e-04f, -3.1031749180e-04f, 2.6601979334e-04f,
     -1.5570536506e-04f, 5.6917427841e-05f, -9.7759014033e-06f},
    {2.4364111365e-07f, -1.2782691538e-06f, 3.2216653813e-06f, -5.1118894247e-06f, 5.5147612333e-06f,
     -3.9805748439e-06f, 1.7311866883e-06f, -3.3974367042e-07f},
};

// prepare_narrow_steps(first, n, nsps, region_scale, next_tone, current_tone,
// previous_tone, peak, carrier, scale, steps(1:n)).
void prepare_narrow_steps(int first, int n, int nsps, int region_scale, int next_tone, int current_tone,
                          int previous_tone, double peak, double carrier, double scale, double* steps) {
    const double inverse_nsps = 1.0 / nsps;
    const float inverse_nsps32 = 1.0f / static_cast<float>(nsps);
    const double cutoff = 6.0 / region_scale;
    const double center = static_cast<double>(current_tone);
    int i = 1;
    while (i <= n) {
        const int position = first + i;
        int last;
        if (position > cutoff * nsps && position < (1.0 - cutoff) * nsps) {
            last = std::min(n, std::max(i, static_cast<int>(std::ceil((1.0 - cutoff) * nsps)) - 1 - first));
            const double v = (peak * center + carrier) * scale;
            for (int j = i; j <= last; ++j) steps[j - 1] = v;
        } else {
            int region, origin, direction;
            double difference;
            if (position >= (1.0 - cutoff) * nsps) {
                region = std::min(5, std::max(0, static_cast<int>(static_cast<double>(nsps - position) * inverse_nsps * region_scale)));
                last = std::min(n, std::max(i, static_cast<int>(std::floor(nsps * (1.0 - static_cast<double>(region) / region_scale))) - first));
                origin = nsps - first;
                direction = -1;
                difference = static_cast<double>(next_tone) - center;
            } else {
                region = std::min(5, std::max(0, static_cast<int>(static_cast<double>(position) * inverse_nsps * region_scale)));
                last = std::min(n, std::max(i, static_cast<int>(std::ceil(static_cast<double>(nsps) * (region + 1) / region_scale)) - 1 - first));
                origin = first;
                direction = 1;
                difference = static_cast<double>(previous_tone) - center;
            }
            const float* c = GAUSSIAN_TAIL[region];
            for (int j = i; j <= last; ++j) {
                const float u = static_cast<float>(origin + direction * j) * inverse_nsps32 * static_cast<float>(region_scale) -
                                static_cast<float>(region);
                const float tail = std::max(
                    0.0f, c[0] + u * (c[1] + u * (c[2] + u * (c[3] + u * (c[4] + u * (c[5] + u * (c[6] + u * c[7])))))));
                steps[j - 1] = (peak * (center + difference * static_cast<double>(tail)) + carrier) * scale;
            }
        }
        i = last + 1;
    }
}

// gen_jttywave's complex waveform: cwave(1:nsym*nsps) is cwave[0..].
void gen_jttywave(const int* tones, int nsym, int nsps, float f0, cf* cwave) {
    const int nwave = nsym * nsps;
    if (nsym <= 0 || nwave <= 0) return;
    const double carrier = TWOPI64 * static_cast<double>(f0) / static_cast<double>(6000.0f);
    // render_gfsk(work, tones, nsps, 2.0, 1, carrier, nsps, nwave, 1, .true., .true., cwave=cwave)
    const int hmod = 1, source_offset = nsps, active_count = nwave, region_scale = 15;
    const float pulse_bound = std::fabs(TWOPI32 * static_cast<float>(hmod) / static_cast<float>(nsps));
    const double constant_peak = TWOPI64 * static_cast<double>(hmod) / static_cast<double>(nsps);
    int maxtone = 0, mintone = tones[0];
    for (int i = 0; i < nsym; ++i) {
        maxtone = std::max(maxtone, std::abs(tones[i]));
        mintone = std::min(mintone, tones[i]);
    }
    const double bound = std::fabs(carrier) + 3.0 * static_cast<double>(pulse_bound) * static_cast<double>(maxtone);
    enum { GENERAL, BOUNDED, POSITIVE } wrap_mode = GENERAL;
    if (bound <= 0.5 * TWOPI64) wrap_mode = BOUNDED;
    if (wrap_mode == BOUNDED && carrier >= 0 && mintone >= 0) wrap_mode = POSITIVE;  // positive_pulse: hmod >= 0
    const std::vector<cf>& table = sine_table();
    constexpr double TABLE_SCALE = TABLE_SIZE / TWOPI64;
    double phi = 0.0;
    double phases[256];
    int first = 0;
    while (first < active_count) {
        const int raw = source_offset + first;
        const int q = raw / nsps, r = raw % nsps;
        const int n = std::min({256, nsps - r, active_count - first});
        int t0 = 0, t1 = 0, t2 = 0;
        if (q >= 2 && q <= nsym + 1) t0 = tones[q - 2];
        if (q >= 1 && q <= nsym) t1 = tones[q - 1];
        if (q >= 0 && q < nsym) t2 = tones[q];
        if (q == 0) t1 = tones[0];
        if (q == 1) t0 = tones[0];
        if (q == nsym) t2 = tones[nsym - 1];
        if (q == nsym + 1) t1 = tones[nsym - 1];
        if (q == nsym + 2) t0 = tones[nsym - 1];
        prepare_narrow_steps(r, n, nsps, region_scale, t2, t1, t0, constant_peak, 0.0, 1.0, phases);
        cf* out = cwave + first;
        if (wrap_mode == POSITIVE) {
            for (int i = 0; i < n; ++i) {
                const int index = static_cast<int>(phi * TABLE_SCALE) & (TABLE_SIZE - 1);
                out[i] = table[static_cast<size_t>(index)];
                phi = phi + (phases[i] + carrier);
                if (phi >= TWOPI64) phi = phi - TWOPI64;
            }
        } else {
            for (int i = 0; i < n; ++i) phases[i] = phases[i] + carrier;
            for (int i = 0; i < n; ++i) {  // integrate_phase
                const double increment = phases[i];
                phases[i] = phi;
                if (wrap_mode == BOUNDED) {
                    const double s = phi + increment;
                    if (s >= TWOPI64)
                        phi = s - TWOPI64;
                    else if (s <= -TWOPI64)
                        phi = s + TWOPI64;
                    else
                        phi = s;
                } else {
                    phi = std::fmod(phi + increment, TWOPI64);
                }
            }
            for (int i = 0; i < n; ++i) {  // emit_table_complex
                const int index = static_cast<int>(phases[i] * TABLE_SCALE) & (TABLE_SIZE - 1);
                out[i] = table[static_cast<size_t>(index)];
            }
        }
        first += n;
    }
    // apply_waveform_ramp (ramp_complex), the first and last nramp samples
    const int nramp = nint(static_cast<float>(nsps) / 8.0f);
    if (nramp <= 0) return;
    const float denominator = static_cast<float>(2 * nramp);
    for (int pass = 0; pass < 2; ++pass) {
        const int start = pass == 0 ? 0 : nsym * nsps - nramp;
        const float direction = pass == 0 ? -1.0f : 1.0f;
        const int kfirst = 1 + start, klast = std::min(nwave, start + nramp);
        for (int k = kfirst; k <= klast; ++k) {
            const int i = k - 1 - start;
            const float g = 1.0f + direction * ft8::cosf_glibc(TWOPI32 * static_cast<float>(i) / denominator);
            cf w = cwave[k - 1];
            w = cf(w.real() * g, w.imag() * g);
            cwave[k - 1] = cf(w.real() / 2.0f, w.imag() / 2.0f);
        }
    }
}

// ---------------------------------------------------------------------------
// The module's constants (jtty_mdecode.f90).
constexpr int MAX_FRAMES = 16;
constexpr int MAX_ACTIVE_MESSAGES = 30;
constexpr int MAX_RECENT_FRAMES = MAX_ACTIVE_MESSAGES * MAX_FRAMES;
constexpr int MAX_CONTINUATION_GAP = 3;
constexpr int MAX_RETRO_STEPS = 3;
constexpr float FRAME_HISTORY_TIME_TOLERANCE = 0.05f;
constexpr float FRAME_HISTORY_FREQ_TOLERANCE = 3.0f;
constexpr float NEAR_SIMULTANEOUS_FREQ_TOLERANCE = 12.0f;
constexpr float CONTINUATION_TIME_TOLERANCE = 0.1f;
constexpr float ALIAS_FREQ_TONES = 2.5f;
constexpr float ALIAS_MAX_SYMBOL_FRACTION = 0.25f;
constexpr int ALIAS_MIN_OVERLAP = 9;
constexpr float ALIAS_MIN_AGREEMENT = 0.8f;
constexpr int MAX_ALIAS_REFERENCES = 32;
constexpr int ALIAS_FRAME_SYMBOLS = 59;
constexpr float SNR_FLOOR_DB = -17.0f;
constexpr int MAX_SUBTRACTED = 16;
constexpr int SYNC_SURFACE_CACHE_SIZE = MAX_RETRO_STEPS + 1;
constexpr int ANALYTIC_CACHE_SIZE = MAX_RETRO_STEPS + 1;

constexpr int MAXCAND = 100;
constexpr float CHANWIDTH = 300.0f;
constexpr int MAXCHAN = 16;
constexpr int NSYNC_SYM = 13;
constexpr int NCHAN_SYM = 46;
constexpr int NFRAME_SYM = 59;
constexpr float FSAMPLE = 6000.0f;
constexpr float TWOPI = 6.283185307179586f;
constexpr int PAYLOAD_BITS = jt::PAYLOAD_BITS;
constexpr int IS13[NSYNC_SYM] = {0, 2, 2, 3, 0, 0, 3, 2, 1, 3, 1, 2, 0};

struct Decode {
    float f1 = 0, xdt = 0;
    double tsync = 0;
    float snrdb = 0;
    std::string decoded = std::string(LEN80, ' ');
    bool trailing_sep = false, is_last_frame = false;
};

struct Assembly {
    int64_t message_id = 0;
    float f1 = 0;
    double tsync = 0, start_tsync = 0;
    float start_snrdb = 0;
    int k = 0;
    std::string decoded = std::string(LEN80, ' ');
    bool trailing_sep = false;
};

struct Fingerprint {
    float f1 = 0;
    double tsync = 0;
};

struct Pending {
    int64_t message_id = 0;
    float f1 = 0;
    double start_tsync = 0, latest_tsync = 0;
    float snr = 0;
    std::string decoded;
    bool complete = false;
    int terminal = GROWING;
};

// display_message_layout's text (its gaps not wanted here).
std::string display_message_text(const std::string& decoded) {
    std::string msg = f80(decoded);
    const int n1 = len_trim(msg) - 4;
    for (int i = 1; i <= n1; ++i)
        if (msg.compare(static_cast<size_t>(i - 1), 5, "~~~~~") == 0) msg.replace(static_cast<size_t>(i - 1), 5, " ... ");
    const int n2 = len_trim(msg);
    for (int i = 0; i < n2; ++i)
        if (msg[static_cast<size_t>(i)] == '~') msg[static_cast<size_t>(i)] = ' ';
    if (msg[0] == ' ') msg = f80(trim(msg.substr(1)));
    return msg;
}

// jtty_payload_correlators.f90
struct PayloadCorrelator {
    int samples_per_symbol = 0;
    std::vector<float> re, im;  // [sample][tone]
    void prepare(int nss) {
        if (nss <= 0 || nss % 2 != 0) throw std::runtime_error("invalid JTTY payload symbol length");
        if (samples_per_symbol == nss) return;
        samples_per_symbol = nss;
        re.assign(static_cast<size_t>(4 * nss), 0.0f);
        im.assign(re.size(), 0.0f);
        const float TWO_PI = 6.2831853071795864769f;
        for (int tone = 0; tone < 4; ++tone) {
            float phase = 0.0f;
            const float phase_step = TWO_PI * static_cast<float>(tone) / static_cast<float>(nss);
            for (int sample = 0; sample < nss; ++sample) {
                float s, c;
                ft8::sincosf_glibc(phase, &s, &c);
                re[static_cast<size_t>(4 * sample + tone)] = c;
                im[static_cast<size_t>(4 * sample + tone)] = s;
                phase = phase + phase_step;
            }
        }
    }
    // samples(0:nsamples-1), payload_start 0-based.
    void correlate(const cf* samples, int nsamples, int payload_start, jt::Corr& full, jt::Corr& half) const {
        for (auto& s : full) s.fill(cf());
        for (auto& s : half) s.fill(cf());
        if (payload_start >= nsamples) return;
        const int nss = samples_per_symbol;
        const int available = std::min(NCHAN_SYM, (nsamples - payload_start) / nss);
        const int half_length = nss / 2;
        for (int symbol = 1; symbol <= available; ++symbol) {
            const int first = payload_start + (symbol - 1) * nss;
            float fr[4] = {0, 0, 0, 0}, fi[4] = {0, 0, 0, 0};
            double energy[4] = {0, 0, 0, 0};
            for (int segment = 0; segment <= 1; ++segment) {
                float hr[4] = {0, 0, 0, 0}, hi[4] = {0, 0, 0, 0};
                for (int offset = segment * half_length; offset < (segment + 1) * half_length; ++offset) {
                    const float sr = samples[first + offset].real(), si = samples[first + offset].imag();
                    const float* rr = &re[static_cast<size_t>(4 * offset)];
                    const float* ri = &im[static_cast<size_t>(4 * offset)];
                    for (int t = 0; t < 4; ++t) {
                        const float p_rr = rr[t] * sr, p_ii = ri[t] * si, p_ri = rr[t] * si, p_ir = ri[t] * sr;
                        fr[t] = fr[t] + p_rr + p_ii;
                        fi[t] = fi[t] + p_ri - p_ir;
                        hr[t] = hr[t] + p_rr + p_ii;
                        hi[t] = hi[t] + p_ri - p_ir;
                    }
                }
                for (int t = 0; t < 4; ++t) energy[t] = energy[t] + static_cast<double>(hr[t] * hr[t] + hi[t] * hi[t]);
            }
            for (int t = 0; t < 4; ++t) {
                full[static_cast<size_t>(symbol - 1)][static_cast<size_t>(t)] = cf(fr[t], fi[t]);
                half[static_cast<size_t>(symbol - 1)][static_cast<size_t>(t)] =
                    cf(static_cast<float>(std::sqrt(std::max(0.0, energy[t]))), 0.0f);
            }
        }
    }
};

// s0's smoothing over five bins, p(j-2) + 2 p(j-1) + 3 p(j) + 2 p(j+1) +
// p(j+2) summed left to right: out[i] from p[i..i+4].
void smooth5(const float* p, float* out, int n) {
    for (int i = 0; i < n; ++i) out[i] = p[i] + 2 * p[i + 1] + 3 * p[i + 2] + 2 * p[i + 3] + p[i + 4];
}

// Vectors of floats and ints (GCC's vector extensions: AVX2, NEON or wasm
// SIMD as the build has them), each lane the scalar code's own operations.
using V8 = float __attribute__((vector_size(8 * sizeof(float))));
using I8 = int32_t __attribute__((vector_size(8 * sizeof(int32_t))));
// Sixteen lanes as two of eight (GCC splits a wider vector piece by piece).
struct V16 {
    V8 lo, hi;
    float operator[](int l) const { return l < 8 ? lo[l] : hi[l - 8]; }
    void set(int l, float x) {
        if (l < 8)
            lo[l] = x;
        else
            hi[l - 8] = x;
    }
};
inline V16 operator+(V16 a, V16 b) { return {a.lo + b.lo, a.hi + b.hi}; }
inline V16 operator-(V16 a, V16 b) { return {a.lo - b.lo, a.hi - b.hi}; }
inline V16 operator*(V16 a, V16 b) { return {a.lo * b.lo, a.hi * b.hi}; }
inline V16 operator*(float a, V16 b) { return {a * b.lo, a * b.hi}; }
inline V16 operator*(V16 a, float b) { return {a.lo * b, a.hi * b}; }
inline V8 load8(const float* p) {
    V8 v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

// maxloc(s(ja:jb)): the first index of the largest value (s has no NaN).
// Eight lanes, each its first largest, then the lowest index among the
// lanes holding the largest of all: the same index as the plain loop.
int first_maxloc(const float* s, int ja, int jb) {
    constexpr int L = 8;
    const int n = jb - ja + 1;
    if (n < 2 * L) {
        int location = ja;
        for (int j = ja + 1; j <= jb; ++j)
            if (s[j] > s[location]) location = j;
        return location;
    }
    V8 bv = load8(s + ja);
    I8 bi = {0, 1, 2, 3, 4, 5, 6, 7};
    bi += ja;
    I8 idx = bi;
    int j = ja + L;
    for (; j + L - 1 <= jb; j += L) {
        idx += L;
        const V8 x = load8(s + j);
        const I8 gt = x > bv;
        bv = gt ? x : bv;
        bi = gt ? idx : bi;
    }
    float lv[L];
    int li[L];
    std::memcpy(lv, &bv, sizeof lv);
    std::memcpy(li, &bi, sizeof li);
    // the tail: indices past every lane's, so it wins only on a larger value
    for (; j <= jb; ++j) {
        const int l = (j - ja) % L;
        if (s[j] > lv[l]) {
            lv[l] = s[j];
            li[l] = j;
        }
    }
    float best = lv[0];
    for (int l = 1; l < L; ++l) best = lv[l] > best ? lv[l] : best;
    int location = jb + 1;
    for (int l = 0; l < L; ++l)
        if (lv[l] == best && li[l] < location) location = li[l];
    return location;
}

// jtty_peakup(c0, c1, csync, nchunk, nss, xdt0, f0, xdt, f1, snr)
void jtty_peakup(const cf* c0, cf* c1, const cf* csync, int nchunk, int nss, float xdt0, float f0, float& xdt, float& f1,
                 float& snr) {
    constexpr int hop = 4;
    const float TWOPI_P = 6.283185307179586f, PI = 3.141592653589793f;
    const int npsync = 13 * nss;
    cf qstep[13], zbest[13];
    for (int i = 0; i <= 12; ++i) {
        const int istart = i * nss;
        qstep[i] = mulcj(csync[istart + hop], csync[istart]);
    }
    const float fsample = 6000.0f;
    const float dt = 1.0f / fsample;
    const int ia = std::max(0, nint((xdt0 - 0.004f) / dt));
    const int ib = std::min(nchunk - npsync, nint((xdt0 + 0.004f) / dt));
    float pmax = 0.0f, fpk = 0.0f, xdtpk = 0.0f;
    // The eleven idf at once, each in its lane, every lane the scalar code's
    // own operations in its order: twkfreq(c0, c1, ib+npsync, fsample, a1)
    // (its output kept only from ia on, where it is read), the thirteen sync
    // sums, and their slide; then the powers compared in the order the
    // Fortran compares them (idf, then i0).
    (void)c1;
    (void)xdt;
    constexpr int NDF = 11, LANES = 16;
    if (ia <= ib) {
        const int npts = ib + npsync, span = npts - ia;
        thread_local std::vector<V16> mr, mi;  // c1(ia+n) of every lane
        if (static_cast<int>(mr.size()) < span) {
            mr.resize(static_cast<size_t>(span));
            mi.resize(static_cast<size_t>(span));
        }
        V16 vsr{}, vsi{}, wr{}, wi{};
        for (int l = 0; l < LANES; ++l) {
            vsr.set(l, 1.0f);
            wr.set(l, 1.0f);
        }
        for (int l = 0; l < NDF; ++l) {
            const float a1 = -f0 + 0.5f * static_cast<float>(l - 5);
            const float dphi = a1 * (6.283185307f / fsample);
            float sn, cs;
            ft8::sincosf_glibc(dphi, &sn, &cs);
            vsr.set(l, cs);
            vsi.set(l, sn);
        }
        for (int i = 0; i < ia; ++i) {
            const V16 r = wr * vsr - wi * vsi;
            const V16 m = wr * vsi + wi * vsr;
            wr = r;
            wi = m;
        }
        for (int i = ia; i < npts; ++i) {
            const float cr = c0[i].real(), ci = c0[i].imag();
            const V16 r = wr * vsr - wi * vsi;
            const V16 m = wr * vsi + wi * vsr;
            wr = r;
            wi = m;
            mr[static_cast<size_t>(i - ia)] = r * cr - m * ci;
            mi[static_cast<size_t>(i - ia)] = r * ci + m * cr;
        }
        // z += conjg(csync(k)) * c1(k): (s_r c_r + s_i c_i, s_r c_i - s_i c_r)
        auto cj_sum = [&](int k0, int n0, int count, V16& zr, V16& zi) {
            for (int r = 0; r < count; ++r) {
                const float sr = csync[k0 + r].real(), si = csync[k0 + r].imag();
                const V16 xr = mr[static_cast<size_t>(n0 + r)], xi = mi[static_cast<size_t>(n0 + r)];
                zr = zr + (sr * xr + si * xi);
                zi = zi + (sr * xi - si * xr);
            }
        };
        V16 zr[13], zi[13];
        for (int i = 0; i <= 12; ++i) {
            zr[i] = V16{};
            zi[i] = V16{};
            cj_sum(i * nss, i * nss, nss, zr[i], zi[i]);
        }
        const int npos = (ib - ia) / hop + 1;
        thread_local std::vector<V16> pw, kr, ki;  // each position's power and sums
        pw.resize(static_cast<size_t>(npos));
        kr.resize(static_cast<size_t>(npos) * 13);
        ki.resize(static_cast<size_t>(npos) * 13);
        int pos = 0;
        for (int i0 = ia; i0 <= ib; i0 += hop, ++pos) {
            V16 p{};
            for (int i = 0; i <= 12; ++i) p = p + (zr[i] * zr[i] + zi[i] * zi[i]);
            pw[static_cast<size_t>(pos)] = p;
            for (int i = 0; i <= 12; ++i) {
                kr[static_cast<size_t>(pos * 13 + i)] = zr[i];
                ki[static_cast<size_t>(pos * 13 + i)] = zi[i];
            }
            if (i0 + hop <= ib) {
                for (int i = 0; i <= 12; ++i) {
                    const int istart = i * nss;
                    V16 z_r{}, z_i{};
                    cj_sum(istart, i0 - ia + istart, hop, z_r, z_i);
                    const V16 dr = zr[i] - z_r, di = zi[i] - z_i;
                    const float qr = qstep[i].real(), qi = qstep[i].imag();
                    zr[i] = qr * dr - qi * di;
                    zi[i] = qr * di + qi * dr;
                    z_r = V16{};
                    z_i = V16{};
                    cj_sum(istart + nss - hop, i0 - ia + istart + nss, hop, z_r, z_i);
                    zr[i] = zr[i] + z_r;
                    zi[i] = zi[i] + z_i;
                }
            }
        }
        for (int l = 0; l < NDF; ++l) {
            const float a1 = -f0 + 0.5f * static_cast<float>(l - 5);
            pos = 0;
            for (int i0 = ia; i0 <= ib; i0 += hop, ++pos) {
                const float p = pw[static_cast<size_t>(pos)][l];
                if (p > pmax) {
                    pmax = p;
                    fpk = -a1;
                    xdtpk = static_cast<float>(i0) * dt;
                    for (int i = 0; i <= 12; ++i)
                        zbest[i] = cf(kr[static_cast<size_t>(pos * 13 + i)][l], ki[static_cast<size_t>(pos * 13 + i)][l]);
                }
            }
        }
    }
    if (pmax > 0.0f) {
        const float tsym = static_cast<float>(nss) / fsample;
        float phase[13], uw[13];
        for (int i = 0; i <= 12; ++i) phase[i] = ft8::atan2f_glibc(zbest[i].imag(), zbest[i].real());
        uw[0] = phase[0];
        for (int i = 1; i <= 12; ++i) {
            float dphi = phase[i] - phase[i - 1];
            while (dphi > PI) dphi = dphi - TWOPI_P;
            while (dphi < -PI) dphi = dphi + TWOPI_P;
            uw[i] = uw[i - 1] + dphi;
        }
        const float xm = 6.0f;
        float ym = 0.0f;
        for (int i = 0; i <= 12; ++i) ym = ym + uw[i];
        ym = ym / 13.0f;
        float sxy = 0.0f, sxx = 0.0f;
        for (int i = 0; i <= 12; ++i) {
            sxy = sxy + (static_cast<float>(i) - xm) * (uw[i] - ym);
            const float d = static_cast<float>(i) - xm;
            sxx = sxx + d * d;
        }
        const float slope = sxy / sxx;
        const float intercept = ym - slope * xm;
        float resid_rms = 0.0f;
        for (int i = 0; i <= 12; ++i) {
            const float resid = uw[i] - (slope * static_cast<float>(i) + intercept);
            resid_rms = resid_rms + resid * resid;
        }
        resid_rms = std::sqrt(resid_rms / 13.0f);
        const float dfhz = slope / (TWOPI_P * tsym);
        if (resid_rms < 1.0f && std::fabs(dfhz) <= 0.5f) {
            cf ztot(0.0f, 0.0f);
            for (int i = 0; i <= 12; ++i) {
                float s, c2;
                ft8::sincosf_glibc(-(slope * static_cast<float>(i)), &s, &c2);
                ztot = ztot + cmul(zbest[i], cf(c2, s));
            }
            fpk = fpk + dfhz;
            pmax = ztot.real() * ztot.real() + ztot.imag() * ztot.imag();
        }
    }
    f1 = fpk;
    xdt = xdtpk;
    snr = pmax;
}

}  // namespace

// ---------------------------------------------------------------------------
// The module jtty_mdec's state, and jtty_mdecode's saved variables.
struct Receiver::State {
    std::function<void(const std::string&)> print;
    std::function<void(const FrameTaken&)> on_frame;

    // module variables
    int ndecodes = 0;
    int nactive = 0;
    int nrecent = 0;
    int64_t next_message_id = 1;
    int64_t sample_origin = 0;
    int64_t first_search_sample = 0;
    bool explicit_receive_context = false;
    Assembly active_messages[MAX_ACTIVE_MESSAGES];
    std::vector<Fingerprint> recent_frames = std::vector<Fingerprint>(MAX_RECENT_FRAMES);
    std::vector<Pending> pending;  // npending of them from pending_first: here all of them
    bool interferer_pending = false;
    float interferer_f1 = 0;
    double interferer_tsync = 0;
    int interferer_payload[PAYLOAD_BITS] = {};
    int nsubtracted = 0;
    float subtracted_f1[MAX_SUBTRACTED] = {};
    double subtracted_tsync[MAX_SUBTRACTED] = {};
    int subtracted_payload[MAX_SUBTRACTED][PAYLOAD_BITS] = {};
    int nalias_refs = 0, next_alias_ref = 1;
    float alias_ref_f1[MAX_ALIAS_REFERENCES] = {};
    double alias_ref_tsync[MAX_ALIAS_REFERENCES] = {};
    int alias_ref_tones[MAX_ALIAS_REFERENCES][ALIAS_FRAME_SYMBOLS] = {};

    struct SurfaceEntry {
        bool valid = false;
        int nchunk = 0, nsps = 0, first_bin = 0, last_bin = -1, nstep = -1;
        std::vector<int16_t> pcm;
        std::vector<float> surface;  // [col][first_bin..last_bin]
    };
    SurfaceEntry sync_surface_cache[SYNC_SURFACE_CACHE_SIZE];
    int sync_surface_cache_next = 1;
    struct AnalyticEntry {
        bool valid = false;
        int nchunk = 0, nana = 0;
        std::vector<int16_t> pcm;
        std::vector<cf> base;
    };
    AnalyticEntry analytic_cache[ANALYTIC_CACHE_SIZE];
    int analytic_cache_next = 1;

    // jtty_mdecode's saved variables
    int ntstep = 0, ntgrid = 0, nframe6 = 0, nsps0 = -999, nfft = 0, nh2 = 0, nss = 0;
    PayloadCorrelator payload_correlator;
    std::vector<float> s0, s0_channel0;  // (0:nh2, 0:ntgrid): [col * (nh2+1) + bin]
    std::vector<float> column_peak;
    std::vector<int> column_peak_bin;
    float baud = 0, dt = 0, df2 = 0;
    Buffer c0;
    std::vector<cf> c1;
    std::vector<cf> csync, ctones;  // csync(0:13*nss-1); ctones(0:nss-1, 0:3): [tone*nss + j]
    std::vector<float> ctones_re4, ctones_im4;  // ctones by sample, the four tones together: [4*j + tone]
    std::unique_ptr<SyncFft> sync_fft;
    // the chirp path's
    std::vector<cf> sync_chirp_weights, sync_chirp_kernel;
    int sync_chirp_samples = 0, sync_chirp_first_bin = -1, sync_chirp_output_count = 0, chirp_nfft = 0;
    Buffer chirp_in, chirp_spec, chirp_inv;
    fftwf_plan chirp_forward = nullptr, chirp_backward = nullptr;

    // subtract_jtty's saved variables
    int nframe_save = -1, nfft_save = -1;
    std::vector<cf> cref, camp;
    Buffer cfilt, cw;

    // the receive context (one reception at a time)
    struct Retro {
        bool active = false;
        int count = 0, signal = 1, step = 1;
        float frequency[MAX_SUBTRACTED] = {};
        double sync_time[MAX_SUBTRACTED] = {};
        int payload[MAX_SUBTRACTED][PAYLOAD_BITS] = {};
    };
    bool running = false;
    int rx_nsps = 384;
    int64_t session_id = 0, grid_origin = 0, first_search = 0, next_search = 0;
    Retro retro;

    ~State() {
        std::lock_guard<std::mutex> lock(skimmer::fft_planner_lock());
        if (chirp_forward) fftwf_destroy_plan(chirp_forward);
        if (chirp_backward) fftwf_destroy_plan(chirp_backward);
    }

    double sample_time(int index) const { return static_cast<double>(sample_origin + static_cast<int64_t>(index - 1)) / 12000.0; }

    void write(const std::string& line) {
        if (print) print(line);
    }

    void reset_decode_search_state() {
        nactive = 0;
        nrecent = 0;
        nalias_refs = 0;
        next_alias_ref = 1;
    }

    static bool same_frame(float f1_a, double tsync_a, float f1_b, double tsync_b) {
        return std::fabs(f1_a - f1_b) < FRAME_HISTORY_FREQ_TOLERANCE &&
               std::fabs(tsync_a - tsync_b) < static_cast<double>(FRAME_HISTORY_TIME_TOLERANCE);
    }
    static bool same_recent_frame(float f1_a, double tsync_a, float f1_b, double tsync_b) {
        return std::fabs(f1_a - f1_b) < NEAR_SIMULTANEOUS_FREQ_TOLERANCE &&
               std::fabs(tsync_a - tsync_b) < static_cast<double>(FRAME_HISTORY_TIME_TOLERANCE);
    }

    void remember_alias_reference(float f1, double tsync, const int* tones) {
        for (int i = 0; i < nalias_refs; ++i)
            if (std::fabs(alias_ref_tsync[i] - tsync) < 0.01 && std::fabs(alias_ref_f1[i] - f1) < 3.0f) return;
        alias_ref_f1[next_alias_ref - 1] = f1;
        alias_ref_tsync[next_alias_ref - 1] = tsync;
        std::copy(tones, tones + ALIAS_FRAME_SYMBOLS, alias_ref_tones[next_alias_ref - 1]);
        nalias_refs = std::min(nalias_refs + 1, MAX_ALIAS_REFERENCES);
        next_alias_ref = next_alias_ref % MAX_ALIAS_REFERENCES + 1;
    }

    bool is_frame_alias(float f1, double tsync, const int* rx, float tone_spacing, float frame_period) const {
        for (int i = 0; i < nalias_refs; ++i) {
            const float df = f1 - alias_ref_f1[i];
            if (std::fabs(df) >= ALIAS_FREQ_TONES * tone_spacing) continue;
            bool gone = false;
            for (int j = 0; j < nsubtracted; ++j)
                if (std::fabs(subtracted_tsync[j] - alias_ref_tsync[i]) < 0.001 && std::fabs(subtracted_f1[j] - alias_ref_f1[i]) < 0.1f)
                    gone = true;
            if (gone) continue;
            const double dt = tsync - alias_ref_tsync[i];
            if (std::fabs(dt) >= static_cast<double>(frame_period)) continue;
            const double nsym = dt * static_cast<double>(tone_spacing);
            if (std::fabs(nsym - std::round(nsym)) > static_cast<double>(ALIAS_MAX_SYMBOL_FRACTION)) continue;
            const int nshift = nint(nsym);
            if (nshift == 0) continue;
            const int ktone = -nint(df / tone_spacing);
            int noverlap = 0, nagree = 0;
            for (int j = 1; j <= ALIAS_FRAME_SYMBOLS; ++j) {
                const int m = j + nshift;
                if (m < 1 || m > ALIAS_FRAME_SYMBOLS) continue;
                const int expected = alias_ref_tones[i][m - 1] + ktone;
                if (expected < 0 || expected > 3) continue;
                ++noverlap;
                if (rx[j - 1] == expected) ++nagree;
            }
            if (noverlap < ALIAS_MIN_OVERLAP) continue;
            if (static_cast<float>(nagree) >= ALIAS_MIN_AGREEMENT * static_cast<float>(noverlap)) return true;
        }
        return false;
    }

    bool is_recent_frame(const Decode& c) const {
        for (int i = 0; i < nrecent; ++i)
            if (same_recent_frame(c.f1, c.tsync, recent_frames[static_cast<size_t>(i)].f1, recent_frames[static_cast<size_t>(i)].tsync))
                return true;
        return false;
    }

    void remember_recent_frame(const Decode& c) {
        if (nrecent >= MAX_RECENT_FRAMES)
            std::copy(recent_frames.begin() + 1, recent_frames.end(), recent_frames.begin());
        else
            ++nrecent;
        recent_frames[static_cast<size_t>(nrecent - 1)] = {c.f1, c.tsync};
    }

    void queue_message_update(const Assembly& m, bool complete, int terminal = -1) {
        int status = complete ? COMPLETE : GROWING;
        if (terminal >= 0) status = terminal;
        for (Pending& p : pending)
            if (p.message_id == m.message_id) {
                p.f1 = m.f1;
                p.decoded = m.decoded;
                p.complete = complete;
                p.latest_tsync = m.tsync;
                p.terminal = status;
                return;
            }
        Pending p;
        p.message_id = m.message_id;
        p.f1 = m.f1;
        p.start_tsync = m.start_tsync;
        p.latest_tsync = m.tsync;
        p.snr = m.start_snrdb;
        p.decoded = m.decoded;
        p.complete = complete;
        p.terminal = status;
        pending.push_back(std::move(p));
    }

    void remove_active_message(int index) {
        if (index < 1 || index > nactive) return;
        if (index < nactive) active_messages[index - 1] = active_messages[nactive - 1];
        --nactive;
    }

    void start_message(const Decode& c, Assembly& message, bool& accepted) {
        message = Assembly();
        accepted = false;
        if (!c.is_last_frame && nactive >= MAX_ACTIVE_MESSAGES) return;
        remember_recent_frame(c);
        message.message_id = next_message_id;
        message.f1 = c.f1;
        message.tsync = c.tsync;
        message.start_tsync = c.tsync;
        message.start_snrdb = c.snrdb;
        message.decoded = c.decoded;
        if (message.decoded.compare(0, 4, "599 ") == 0) message.decoded = f80("~" + trim(message.decoded));
        message.k = len_trim(message.decoded);
        message.trailing_sep = c.trailing_sep;
        ++next_message_id;
        queue_message_update(message, c.is_last_frame);
        if (!c.is_last_frame) {
            ++nactive;
            active_messages[nactive - 1] = message;
        }
        accepted = true;
    }

    void append_active_message(int index, const Decode& c, int nframes_gap, Assembly& message, bool& accepted) {
        message = Assembly();
        accepted = false;
        if (index < 1 || index > nactive) return;
        remember_recent_frame(c);
        Assembly& a = active_messages[index - 1];
        const int k = a.k;
        const int n = len_trim(c.decoded);
        if (nframes_gap > 1) {
            int nstart = 1;
            if (n >= 1 && c.decoded[0] == '~') nstart = 2;
            const int kz = std::min(k + 5 + (n - nstart + 1), 80);
            const int nchar = std::max(kz - k - 5, 0);
            a.decoded = f80(trim(a.decoded) + "~~~~~" + sub(c.decoded, nstart, nstart + nchar - 1));
            a.k = k + 5 + nchar;
        } else {
            const int kz = std::min(k + n, 80);
            if (a.trailing_sep)
                a.decoded = f80(trim(a.decoded) + " " + sub(c.decoded, 1, kz - k));
            else
                a.decoded = f80(trim(a.decoded) + sub(c.decoded, 1, kz - k));
            a.k = kz;
        }
        a.trailing_sep = c.trailing_sep;
        a.f1 = c.f1;
        a.tsync = c.tsync;
        queue_message_update(a, c.is_last_frame);
        message = a;
        if (c.is_last_frame) remove_active_message(index);
        accepted = true;
    }

    void prune_receive_state(double forward_tsync, float frame_period) {
        const double oldest_revisit = forward_tsync - static_cast<double>(static_cast<float>(MAX_RETRO_STEPS) * frame_period / 4.0f);
        int keep = 0;
        for (int i = 1; i <= nrecent; ++i) {
            if (recent_frames[static_cast<size_t>(i - 1)].tsync < oldest_revisit - static_cast<double>(FRAME_HISTORY_TIME_TOLERANCE)) continue;
            ++keep;
            if (keep != i) recent_frames[static_cast<size_t>(keep - 1)] = recent_frames[static_cast<size_t>(i - 1)];
        }
        nrecent = keep;
        int i = 1;
        while (i <= nactive) {
            if (oldest_revisit - active_messages[i - 1].tsync >
                static_cast<double>(static_cast<float>(MAX_CONTINUATION_GAP) * frame_period + CONTINUATION_TIME_TOLERANCE)) {
                queue_message_update(active_messages[i - 1], false, EXPIRED);
                remove_active_message(i);
            } else {
                ++i;
            }
        }
    }

    static void classify_active_candidate(const Assembly& existing, const Decode& c, float frame_period, bool& match,
                                          bool& is_window_dupe, int& nframes_gap) {
        const float df1 = c.f1 - existing.f1;
        const double dtsync = c.tsync - existing.tsync;
        match = false;
        nframes_gap = 1;
        const int nfp = nint(dtsync / static_cast<double>(frame_period));
        const double fp_resid = std::fabs(dtsync - static_cast<double>(frame_period * static_cast<float>(nfp)));
        if (nfp >= 1 && nfp <= MAX_CONTINUATION_GAP && fp_resid < static_cast<double>(CONTINUATION_TIME_TOLERANCE)) {
            const float df_tol = 10.0f + 3.0f * static_cast<float>(nfp - 1);
            match = std::fabs(df1) < df_tol;
            if (match) nframes_gap = nfp;
        }
        is_window_dupe = false;
        if (!match) {
            const double qstep = static_cast<double>(frame_period / 4.0f);
            const int nstep = nint(dtsync / qstep);
            const double resid = std::fabs(dtsync - qstep * nstep);
            if (std::abs(nstep) <= MAX_RETRO_STEPS && std::fabs(df1) < 10.0f && resid < static_cast<double>(0.003f) &&
                !(std::abs(nstep) % 4 == 0 && nstep != 0)) {
                match = true;
                is_window_dupe = true;
            }
        }
    }

    // jtty_search_window
    static void jtty_search_window(float& fc, float fwid, int nfa, int nfb, bool constrain_to_graph, float df, int first_bin,
                                   int last_bin, int& ja, int& jb, bool& usable) {
        ja = first_bin;
        jb = last_bin;
        usable = false;
        if (df <= 0.0f || fwid < 0.0f || first_bin > last_bin) return;
        if (constrain_to_graph) {
            if (nfa > nfb) return;
            fc = std::max(static_cast<float>(nfa), std::min(fc, static_cast<float>(nfb)));
        }
        ja = std::max(first_bin, static_cast<int>((fc - fwid) / df));
        jb = std::min(last_bin, static_cast<int>((fc + fwid) / df));
        if (constrain_to_graph) {
            ja = std::max(ja, static_cast<int>(std::ceil(static_cast<float>(nfa) / df)));
            jb = std::min(jb, static_cast<int>(std::floor(static_cast<float>(nfb) / df)));
        }
        usable = ja <= jb;
    }

    // subtract_jtty(c0, n, nvalid, tone_symbols, nsym_total, nss, f1, xdt)
    void subtract_jtty(cf* c0p, int n, int nvalid, const int* tone_symbols, int nsym_total, int nss_, float f1, float xdt) {
        const float FSAMPLE6 = 6000.0f;
        const int nframe = nsym_total * nss_;
        const int nfft_ = n;
        const int nfilt = 2 * nss_;
        if (nframe != nframe_save || nfft_ != nfft_save) {
            cref.assign(static_cast<size_t>(nframe), cf());
            camp.assign(static_cast<size_t>(nfft_), cf());
            cfilt.resize(nfft_);
            cw.resize(nfft_);
            const float pi = 3.14159274101257324219f;  // 4.0*atan(1.0)
            const float fac = 1.0f / static_cast<float>(nfft_);
            float sumw = 0.0f;
            std::vector<float> window(static_cast<size_t>(nfilt + 1));
            for (int j = -nfilt / 2; j <= nfilt / 2; ++j) {
                const float c = ft8::cosf_glibc(pi * static_cast<float>(j) / static_cast<float>(nfilt));
                window[static_cast<size_t>(j + nfilt / 2)] = c * c;
                sumw = sumw + window[static_cast<size_t>(j + nfilt / 2)];
            }
            std::vector<cf> w(static_cast<size_t>(nfft_), cf());
            for (int j = 0; j <= nfilt; ++j) w[static_cast<size_t>(j)] = cf(window[static_cast<size_t>(j)] / sumw, 0.0f);
            const int shift = nfilt / 2 + 1;  // cshift(cw, nfilt/2+1)
            for (int i = 0; i < nfft_; ++i) cw[i] = w[static_cast<size_t>((i + shift) % nfft_)];
            cw.four2a(nfft_, -1);
            for (int i = 0; i < nfft_; ++i) cw[i] = cf(cw[i].real() * fac, cw[i].imag() * fac);
            nframe_save = nframe;
            nfft_save = nfft_;
        }
        gen_jttywave(tone_symbols, nsym_total, nss_, f1, cref.data());
        const int nstart = nint(xdt * FSAMPLE6);
        std::fill(camp.begin(), camp.end(), cf());
        for (int i = 1; i <= nframe; ++i) {
            const int j = nstart + i - 1;
            if (j >= 0 && j < nvalid) camp[static_cast<size_t>(i - 1)] = mulcj(c0p[j], cref[static_cast<size_t>(i - 1)]);
        }
        std::copy(camp.begin(), camp.end(), cfilt.data());
        cfilt.four2a(nfft_, -1);
        for (int i = 0; i < nfft_; ++i) cfilt[i] = cmul(cfilt[i], cw[i]);
        cfilt.four2a(nfft_, 1);
        for (int i = 1; i <= nframe; ++i) {
            const int j = nstart + i - 1;
            if (j >= 0 && j < nvalid) {
                const cf z = cmul(cfilt[i - 1], cref[static_cast<size_t>(i - 1)]);
                c0p[j] = c0p[j] - z;
            }
        }
    }

    // ana64a(iwave, npts, c0, nfft1)
    void ana64a(const int16_t* iwave, int npts, Buffer& c, int nfft1) {
        const int nfft2 = nfft1 / 2;
        const float fac = 2.0f / (32767.0f * static_cast<float>(nfft1));
        for (int i = 0; i < npts; ++i) c[i] = cf(fac * static_cast<float>(iwave[i]), 0.0f);
        for (int i = npts; i < nfft1; ++i) c[i] = cf();
        c.four2a(nfft1, -1);
        for (int i = nfft2 / 2 + 1; i <= nfft2 - 1; ++i) c[i] = cf();
        c[0] = cf(0.5f * c[0].real(), 0.5f * c[0].imag());
        c.four2a(nfft2, 1);
        for (int i = npts; i < nfft1; ++i) c[i] = cf();
    }

    void jtty_mdecode(int istart, int istart0, const int16_t* iwave, int nchunk, int nsps, int ndebug, int nfa, int nfb,
                      float f0, float ftol, float smin);
    void mdecode_step(const int16_t* iwave, int nwave, int istart, int istart0, int nchunk, int nsps, int ndebug, int nfa,
                      int nfb, float f0, float ftol, float smin);
};

// ---------------------------------------------------------------------------
// jtty_mdecode: one call's locals and its contained subroutines.
namespace {

struct Mdecode {
    using State = Receiver::State;
    Mdecode(State& m_, int istart_, int istart0_, const int16_t* iwave_, int nchunk_, int nsps_, int ndebug_, int nfa_, int nfb_,
            float f0_, float ftol_, float smin_)
        : m(m_), istart(istart_), istart0(istart0_), iwave(iwave_), nchunk(nchunk_), nsps(nsps_), ndebug(ndebug_), nfa(nfa_),
          nfb(nfb_), f0(f0_), ftol(ftol_), smin(smin_) {}
    State& m;
    // arguments
    int istart, istart0;
    const int16_t* iwave;
    int nchunk, nsps, ndebug, nfa, nfb;
    float f0, ftol, smin;
    // locals
    int nchunk6 = 0, nana = 0;
    int ichan = 0, ipass = 0, ja = 0, jb = 0, nchan = 0;
    int first_sync_bin = 0, last_sync_bin = 0, nstep_search = 0;
    int nfz = 0, ntz = 0, nc = 2, nc0 = 2, ncand = 0, ic = 0, n_ch0_ok = 0;
    int ja_ch0_ok[16] = {}, jb_ch0_ok[16] = {};
    float f1_ch0_ok[16] = {};
    double tsync_ch0_ok[16] = {};
    int nsync = 0, nsymerrs = 0;
    float fc = 0, fwid = 0, pt = 0, pa = 0, pn = 0, fbest = 0, xdtbest = 0, fpk = 0, snrdb = 0, xdt = 0;
    bool usable = false, channel_decoded = false, any_subtracted = false, s0_valid = false;
    bool use_interferer = false, cache_raw_surface = false, surface_reuse_eligible = false, reuse_pristine_columns = false;
    int interferer_start = 0;
    float use_interferer_f1 = 0;
    double use_interferer_tsync = 0;
    int use_interferer_payload[PAYLOAD_BITS] = {};
    Decode cand[MAXCAND];
    Decode dec;
    int irxsync[NSYNC_SYM] = {}, irxchan[NCHAN_SYM] = {}, rx_frame[NFRAME_SYM] = {};
    float pow[NCHAN_SYM][4] = {};
    int tone_symbols_chk[NCHAN_SYM] = {}, tone_symbols_full[NFRAME_SYM] = {};
    jt::Payload final_payload{};
    Mixer candidate_mixer{};
    int candidate_mixed_until = -1;

    float& S0(int bin, int col) { return m.s0[static_cast<size_t>(col) * static_cast<size_t>(m.nh2 + 1) + static_cast<size_t>(bin)]; }
    float& S0C(int bin, int col) {
        return m.s0_channel0[static_cast<size_t>(col) * static_cast<size_t>(m.nh2 + 1) + static_cast<size_t>(bin)];
    }

    void reencode(const jt::Payload& p, int* tones) {
        const auto t = jt::encode(p);
        std::copy(t.begin(), t.end(), tones);
    }

    void channel_window() {
        if (ichan == 0) {
            fc = f0;
            fwid = ftol;
        } else {
            fwid = 0.5f * static_cast<float>(nfb - nfa) / static_cast<float>(nchan);
            fc = static_cast<float>(nfa) + static_cast<float>(2 * ichan - 1) * fwid;
            fwid = fwid + 10.0f;
        }
        State::jtty_search_window(fc, fwid, nfa, nfb, ichan != 0, m.df2, 3, m.nh2 - 2, ja, jb, usable);
    }

    bool restore_sync_surface() {
        if (first_sync_bin > last_sync_bin) return false;
        for (auto& e : m.sync_surface_cache) {
            if (!e.valid) continue;
            if (e.nchunk != nchunk || e.nsps != nsps || e.first_bin != first_sync_bin || e.last_bin != last_sync_bin ||
                e.nstep != nstep_search)
                continue;
            if (e.pcm.size() != static_cast<size_t>(nchunk) || e.surface.empty()) continue;
            if (std::memcmp(e.pcm.data(), iwave, sizeof(int16_t) * static_cast<size_t>(nchunk)) != 0) continue;
            const int w = last_sync_bin - first_sync_bin + 1;
            for (int col = 0; col <= nstep_search; ++col)
                std::copy(e.surface.begin() + static_cast<long>(col) * w, e.surface.begin() + static_cast<long>(col + 1) * w,
                          &S0(first_sync_bin, col));
            return true;
        }
        return false;
    }

    void store_sync_surface() {
        if (first_sync_bin > last_sync_bin) return;
        auto& e = m.sync_surface_cache[m.sync_surface_cache_next - 1];
        e.valid = false;
        e.pcm.assign(iwave, iwave + nchunk);
        const int w = last_sync_bin - first_sync_bin + 1;
        e.surface.resize(static_cast<size_t>(w) * static_cast<size_t>(nstep_search + 1));
        for (int col = 0; col <= nstep_search; ++col)
            std::copy(&S0(first_sync_bin, col), &S0(first_sync_bin, col) + w, e.surface.begin() + static_cast<long>(col) * w);
        e.nchunk = nchunk;
        e.nsps = nsps;
        e.first_bin = first_sync_bin;
        e.last_bin = last_sync_bin;
        e.nstep = nstep_search;
        e.valid = true;
        m.sync_surface_cache_next = m.sync_surface_cache_next % SYNC_SURFACE_CACHE_SIZE + 1;
    }

    // build_s0's chirp-z setup (ensure_sync_fft_cache with its backward plan,
    // the weights and kernel); false where WSJT-X falls back to the full FFT.
    bool chirp_ready(int chirp_nfft, int first_output_bin, int output_count) {
        const int ns = NSYNC_SYM * m.nss;
        if (m.chirp_nfft != chirp_nfft) {
            std::lock_guard<std::mutex> lock(skimmer::fft_planner_lock());
            if (m.chirp_forward) fftwf_destroy_plan(m.chirp_forward);
            if (m.chirp_backward) fftwf_destroy_plan(m.chirp_backward);
            m.chirp_forward = m.chirp_backward = nullptr;
        }
        if (!m.chirp_forward) {
            m.chirp_in.resize(chirp_nfft);
            m.chirp_spec.resize(chirp_nfft);
            m.chirp_inv.resize(chirp_nfft);
            std::lock_guard<std::mutex> lock(skimmer::fft_planner_lock());
            skimmer::fft_load_wisdom();
            auto* i = reinterpret_cast<fftwf_complex*>(m.chirp_in.data());
            auto* s = reinterpret_cast<fftwf_complex*>(m.chirp_spec.data());
            auto* v = reinterpret_cast<fftwf_complex*>(m.chirp_inv.data());
            std::vector<cf> keep(m.chirp_in.data(), m.chirp_in.data() + chirp_nfft);
            m.chirp_forward = fftwf_plan_dft_1d(chirp_nfft, i, s, FFTW_FORWARD, MEASURED | FFTW_PRESERVE_INPUT);
            m.chirp_backward = fftwf_plan_dft_1d(chirp_nfft, s, v, FFTW_BACKWARD, MEASURED);
            skimmer::fft_save_wisdom();
            std::copy(keep.begin(), keep.end(), m.chirp_in.data());
            if (!m.chirp_forward || !m.chirp_backward) return false;
            m.chirp_nfft = chirp_nfft;
            m.sync_chirp_samples = 0;
        }
        if (m.sync_chirp_samples != ns || m.sync_chirp_first_bin != first_output_bin || m.sync_chirp_output_count != output_count) {
            constexpr double CHIRP_TWOPI = 6.2831853071795864769;
            m.sync_chirp_weights.assign(static_cast<size_t>(ns), cf());
            m.sync_chirp_kernel.assign(static_cast<size_t>(chirp_nfft), cf());
            for (int index = 0; index < ns; ++index) {
                const double phase = -CHIRP_TWOPI * (static_cast<double>(first_output_bin) * static_cast<double>(index) +
                                                     0.5 * static_cast<double>(index) * static_cast<double>(index)) /
                                     static_cast<double>(m.nfft);
                m.sync_chirp_weights[static_cast<size_t>(index)] =
                    cmul(std::conj(m.csync[static_cast<size_t>(index)]), cf(static_cast<float>(std::cos(phase)), static_cast<float>(std::sin(phase))));
            }
            cf* in = m.chirp_in.data();
            std::fill(in, in + chirp_nfft, cf());
            for (int distance = 0; distance < std::max(ns, output_count); ++distance) {
                const double phase = 0.5 * CHIRP_TWOPI * static_cast<double>(distance) * static_cast<double>(distance) / static_cast<double>(m.nfft);
                const cf v(static_cast<float>(std::cos(phase)), static_cast<float>(std::sin(phase)));
                if (distance < output_count) in[distance] = v;
                if (distance > 0 && distance < ns) in[chirp_nfft - distance] = v;
            }
            fftwf_execute_dft(m.chirp_forward, reinterpret_cast<fftwf_complex*>(in), reinterpret_cast<fftwf_complex*>(m.chirp_spec.data()));
            std::copy(m.chirp_spec.data(), m.chirp_spec.data() + chirp_nfft, m.sync_chirp_kernel.begin());
            m.sync_chirp_samples = ns;
            m.sync_chirp_first_bin = first_output_bin;
            m.sync_chirp_output_count = output_count;
        }
        return true;
    }

    void build_s0() {
        const int ns = NSYNC_SYM * m.nss;
        const int first_output_bin = first_sync_bin - 2;
        const int output_count = last_sync_bin - first_sync_bin + 5;
        const int convolution_length = ns + output_count - 1;
        int chirp_nfft = 1;
        while (chirp_nfft < convolution_length) chirp_nfft = 2 * chirp_nfft;
        bool use_chirp = output_count > 0 && chirp_nfft < m.nfft && chirp_nfft <= m.nfft / 2;
        if (use_chirp) {
            const int order = __builtin_ctz(static_cast<unsigned>(chirp_nfft));
            use_chirp = order >= 11 && order <= 13 && chirp_ready(chirp_nfft, first_output_bin, output_count);
        }
        cf* in = nullptr;
        float chirp_scale = 0;
        if (use_chirp) {
            in = m.chirp_in.data();
            std::fill(in + ns, in + chirp_nfft, cf());
            chirp_scale = 1.0f / static_cast<float>(chirp_nfft);
        } else {
            if (!m.sync_fft || m.sync_fft->size() != m.nfft) m.sync_fft = std::make_unique<SyncFft>(m.nfft);
            in = m.sync_fft->in();
            std::fill(in + ns, in + m.nfft, cf());
        }
        const cf* c0 = m.c0.data();
        thread_local std::vector<float> power;
        if (static_cast<int>(power.size()) < output_count) power.resize(static_cast<size_t>(output_count));
        int istep = 0;
        for (int i0 = 0; i0 <= m.ntstep; i0 += 12) {
            xdt = static_cast<float>(i0) * m.dt;
            if (reuse_pristine_columns) {
                if (i0 + ns <= interferer_start || i0 >= interferer_start + NFRAME_SYM * m.nss) {
                    ++istep;
                    continue;
                }
            }
            if (use_chirp) {
                for (int k = 0; k < ns; ++k) in[k] = cmul(m.sync_chirp_weights[static_cast<size_t>(k)], c0[i0 + k]);
                cf* spec = m.chirp_spec.data();
                fftwf_execute_dft(m.chirp_forward, reinterpret_cast<fftwf_complex*>(in), reinterpret_cast<fftwf_complex*>(spec));
                for (int k = 0; k < chirp_nfft; ++k) spec[k] = cmul(spec[k], m.sync_chirp_kernel[static_cast<size_t>(k)]);
                const cf* inv = m.chirp_inv.data();
                fftwf_execute_dft(m.chirp_backward, reinterpret_cast<fftwf_complex*>(spec), reinterpret_cast<fftwf_complex*>(m.chirp_inv.data()));
                float* p = power.data();
                for (int k = 0; k < output_count; ++k) {
                    const float re = inv[k].real() * chirp_scale, im = inv[k].imag() * chirp_scale;
                    p[k] = re * re + im * im;
                }
                smooth5(p, &S0(first_sync_bin, istep), last_sync_bin - first_sync_bin + 1);
            } else {
                for (int k = 0; k < ns; ++k) in[k] = cjmul(m.csync[static_cast<size_t>(k)], c0[i0 + k]);
                m.sync_fft->run();
                const cf* out = m.sync_fft->out() + first_output_bin;
                float* p = power.data();
                for (int k = 0; k < output_count; ++k) p[k] = norm2(out[k]);
                smooth5(p, &S0(first_sync_bin, istep), last_sync_bin - first_sync_bin + 1);
            }
            ++istep;
        }
        nstep_search = istep - 1;
        reuse_pristine_columns = false;
        s0_valid = true;
        if (cache_raw_surface) {
            store_sync_surface();
            cache_raw_surface = false;
        }
    }

    void refresh_peak_columns(int first_column, int last_column, int first_changed_bin = -1, int last_changed_bin = -1,
                              bool changed = false) {
        for (int column = first_column; column <= last_column; ++column) {
            if (changed && (m.column_peak_bin[static_cast<size_t>(column)] < first_changed_bin ||
                            m.column_peak_bin[static_cast<size_t>(column)] > last_changed_bin))
                continue;
            const float* s = ichan == 0 ? &S0C(0, column) : &S0(0, column);
            const int location = first_maxloc(s, ja, jb);
            m.column_peak[static_cast<size_t>(column)] = s[location];
            m.column_peak_bin[static_cast<size_t>(column)] = location;
        }
    }

    void mix_candidate_symbols(int first, int symbol_count) {
        Decode& c = cand[ncand - 1];
        if (first < 0) {
            twkfreq(m.c0.data(), m.c1.data(), nchunk6, FSAMPLE, -c.f1);
            candidate_mixed_until = -1;
            return;
        }
        if (first >= nchunk6) return;
        const int available_symbols = std::min(symbol_count, (nchunk6 - first) / m.nss);
        const int last = first + available_symbols * m.nss;
        if (candidate_mixed_until != first) candidate_mixer.start(-c.f1, FSAMPLE, first);
        candidate_mixer.mix(m.c0.data() + first, m.c1.data() + first, last - first);
        candidate_mixed_until = last;
    }

    void record_ch0_success() {
        if (ichan != 0) return;
        if (n_ch0_ok >= 16) return;
        ++n_ch0_ok;
        const Decode& c = cand[ncand - 1];
        ja_ch0_ok[n_ch0_ok - 1] = nint(c.f1 / m.df2) - nfz;
        jb_ch0_ok[n_ch0_ok - 1] = nint(c.f1 / m.df2) + nfz;
        f1_ch0_ok[n_ch0_ok - 1] = c.f1;
        tsync_ch0_ok[n_ch0_ok - 1] = c.tsync;
    }

    // Fortran's Iw: the number right-justified, or w asterisks if it does not fit.
    static std::string iw(long v, int w) {
        std::string s = std::to_string(v);
        if (static_cast<int>(s.size()) > w) return std::string(static_cast<size_t>(w), '*');
        return std::string(static_cast<size_t>(w) - s.size(), ' ') + s;
    }
    // Fortran's Fw.d (gfortran: round half to even on the binary value, as printf).
    static std::string fw(double v, int w, int d) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.*f", d, v);
        std::string s = buf;
        if (s.compare(0, 2, "0.") == 0 && static_cast<int>(s.size()) > w) s.erase(0, 1);
        if (s.compare(0, 3, "-0.") == 0 && static_cast<int>(s.size()) > w) s.erase(1, 1);
        if (static_cast<int>(s.size()) > w) return std::string(static_cast<size_t>(w), '*');
        return std::string(static_cast<size_t>(w) - s.size(), ' ') + s;
    }

    void decode_and_merge(int ic_label, bool& decoded_ok) {
        Decode& cn = cand[ncand - 1];
        decoded_ok = false;
        const int payload_start = nint(cn.xdt / m.dt) + NSYNC_SYM * m.nss;
        mix_candidate_symbols(payload_start, NCHAN_SYM);
        jt::Corr zsym, zhalf;
        m.payload_correlator.correlate(m.c1.data(), nchunk6, payload_start, zsym, zhalf);
        const bool success_dec = jt::decode_symbols(zsym, zhalf, final_payload);
        for (int j = 0; j < NCHAN_SYM; ++j) {
            for (int t = 0; t < 4; ++t) {
                const float a = ft8::hypotf_glibc(zsym[static_cast<size_t>(j)][static_cast<size_t>(t)].real(),
                                                  zsym[static_cast<size_t>(j)][static_cast<size_t>(t)].imag());
                pow[j][t] = a * a;
            }
            int iloc = 0;
            for (int t = 1; t < 4; ++t)
                if (pow[j][t] > pow[j][iloc]) iloc = t;
            irxchan[j] = iloc;
        }
        cn.decoded = std::string(LEN80, ' ');
        if (!success_dec) return;
        const jt::Unpacked u = jt::unpack(final_payload);
        cn.decoded = f80(u.valid ? u.text : std::string());
        cn.trailing_sep = u.valid && u.trailing_sep;
        cn.is_last_frame = u.valid && u.eom;
        if (!u.valid) return;
        ++m.ndecodes;
        reencode(final_payload, tone_symbols_chk);
        nsymerrs = 13 - nsync;
        for (int j = 0; j < NCHAN_SYM; ++j) {
            const int is = tone_symbols_chk[j];
            if (is != irxchan[j]) ++nsymerrs;
            pt = pt + pow[j][is];
            pa = pa + (((0.0f + pow[j][0]) + pow[j][1]) + pow[j][2]) + pow[j][3];
        }
        pn = (pa - pt) / 3.0f;
        if (pn > 0.0f) {
            snrdb = std::max(db((pt - pn) / pn) - db(2500.0f / m.baud), SNR_FLOOR_DB);
            cn.snrdb = snrdb;
        }
        if (ndebug > 1)
            m.write("symerr-gate" + iw(ichan, 3) + fw(cn.f1, 8, 1) + "  nsync=" + iw(nsync, 3) + "  nsymerrs=" + iw(nsymerrs, 3) +
                    "  ic=" + iw(ic_label, 3) + "  |" + trim(cn.decoded) + "|");
        cn.tsync = m.sample_time(istart) + static_cast<double>(cn.xdt);
        if (ic_label >= 0) {
            std::copy(irxsync, irxsync + NSYNC_SYM, rx_frame);
            std::copy(irxchan, irxchan + NCHAN_SYM, rx_frame + NSYNC_SYM);
            if (m.is_frame_alias(cn.f1, cn.tsync, rx_frame, m.baud, static_cast<float>(m.nframe6) / 6000.0f)) return;
        }
        decoded_ok = true;

        bool dupe = false;
        for (int i = 1; i <= ncand - 1; ++i)
            if (feq(cand[i - 1].decoded, cn.decoded) && std::fabs(cand[i - 1].tsync - cn.tsync) < static_cast<double>(0.032f)) dupe = true;
        if (ichan != 0)
            for (int i = 0; i < n_ch0_ok; ++i)
                if (State::same_frame(cn.f1, cn.tsync, f1_ch0_ok[i], tsync_ch0_ok[i])) dupe = true;
        if (dupe) return;

        std::copy(IS13, IS13 + NSYNC_SYM, tone_symbols_full);
        std::copy(tone_symbols_chk, tone_symbols_chk + NCHAN_SYM, tone_symbols_full + NSYNC_SYM);
        m.subtract_jtty(m.c0.data(), nana, nchunk6, tone_symbols_full, NFRAME_SYM, m.nss, cn.f1, cn.xdt);
        any_subtracted = true;
        m.remember_alias_reference(cn.f1, cn.tsync, tone_symbols_full);
        s0_valid = false;
        if (m.nsubtracted < MAX_SUBTRACTED) {
            ++m.nsubtracted;
            m.subtracted_f1[m.nsubtracted - 1] = cn.f1;
            m.subtracted_tsync[m.nsubtracted - 1] = cn.tsync;
            for (int b = 0; b < PAYLOAD_BITS; ++b) m.subtracted_payload[m.nsubtracted - 1][b] = final_payload[static_cast<size_t>(b)];
        }

        dec = cn;
        bool match = false;
        bool is_pure_dupe = m.is_recent_frame(dec);
        int iactive = 0;
        int best_gap = 1;
        if (!is_pure_dupe && m.nactive > 0) {
            bool have_win = false;
            int best_cont = 0;
            float best_df = 1.0e30f;
            for (int i = 1; i <= m.nactive; ++i) {
                bool is_window_dupe;
                int gap;
                State::classify_active_candidate(m.active_messages[i - 1], dec, static_cast<float>(m.nframe6) / 6000.0f, match,
                                                 is_window_dupe, gap);
                if (!match) continue;
                if (is_window_dupe) {
                    if (!have_win) iactive = i;
                    have_win = true;
                    continue;
                }
                const float dfabs = std::fabs(dec.f1 - m.active_messages[i - 1].f1);
                if (dfabs < best_df) {
                    best_df = dfabs;
                    best_cont = i;
                    best_gap = gap;
                }
            }
            if (have_win) {
                match = true;
                is_pure_dupe = true;
            } else if (best_cont > 0) {
                match = true;
                iactive = best_cont;
            } else {
                match = false;
            }
        }
        std::string msg;
        Assembly accepted_message;
        bool accepted;
        auto taken = [&](int64_t id, int gap) {
            if (!m.on_frame) return;
            FrameTaken f;
            f.message_id = id;
            f.gap = gap;
            f.f1 = dec.f1;
            f.tsync = dec.tsync;
            f.snr = dec.snrdb;
            f.payload = final_payload;
            m.on_frame(f);
        };
        if (!is_pure_dupe && match) {
            m.append_active_message(iactive, dec, best_gap, accepted_message, accepted);
            if (!accepted) return;
            taken(accepted_message.message_id, best_gap);
            msg = accepted_message.decoded;
            if (dec.is_last_frame) iactive = 0;
        } else if (!is_pure_dupe) {
            m.start_message(dec, accepted_message, accepted);
            if (!accepted) return;
            taken(accepted_message.message_id, 0);
            msg = accepted_message.decoded;
            iactive = dec.is_last_frame ? 0 : m.nactive;
        } else {
            msg = dec.decoded;
        }
        msg = display_message_text(msg);
        if (ndebug == 0) {
            if (!is_pure_dupe) m.write(iw(nint(dec.f1), 4) + "  " + trim(msg));
        } else if (ndebug > 0) {
            m.write(iw(ichan, 4) + iw(ipass, 4) + iw(ic_label, 4) + iw(m.ndecodes, 4) + iw(iactive, 4) + iw(m.nactive, 4) +
                    (match ? "  T" : "  F") + (use_interferer ? "  T" : "  F") + fw(dec.f1, 7, 1) + fw(dec.xdt, 7, 3) +
                    fw(dec.tsync, 9, 3) + iw(nint(dec.snrdb - 20.0f), 5) + iw(nsync, 4) + iw(nsymerrs, 4) + "  " + trim(msg));
        }
    }

    void process_channel() {
        channel_window();
        if (!usable) return;
        nc0 = nc;
        if (ichan == 0) nc0 = std::max(2, std::min(8, nint(fwid / (static_cast<float>(nfz) * m.df2))));
        fbest = 0.0f;
        xdtbest = 0.0f;
        fpk = 0.0f;
        channel_decoded = false;
        if (ichan != 0 && n_ch0_ok > 0)
            for (int i = 0; i < n_ch0_ok; ++i) {
                const int a = std::max(ja, ja_ch0_ok[i]), b = std::min(jb, jb_ch0_ok[i]);
                if (a <= b)
                    for (int col = 0; col <= nstep_search; ++col) std::fill(&S0(a, col), &S0(a, col) + (b - a + 1), 0.0f);
            }
        if (ichan == 0)
            for (int col = 0; col <= nstep_search; ++col) std::copy(&S0(ja, col), &S0(ja, col) + (jb - ja + 1), &S0C(ja, col));
        refresh_peak_columns(0, nstep_search);

        for (ic = 1; ic <= nc0; ++ic) {
            int col = 0;
            for (int k = 1; k <= nstep_search; ++k)
                if (m.column_peak[static_cast<size_t>(k)] > m.column_peak[static_cast<size_t>(col)]) col = k;
            const int nsloc2 = col + 1;
            const int nsloc1 = m.column_peak_bin[static_cast<size_t>(col)] - ja + 1;
            const int ra = std::max(ja, nsloc1 - nfz + ja), rb = std::min(jb, nsloc1 + nfz + ja);
            const int ca = std::max(0, nsloc2 - ntz), cb = std::min(nstep_search, nsloc2 + ntz);
            for (int cc = ca; cc <= cb; ++cc) {
                if (ra > rb) break;
                if (ichan == 0)
                    std::fill(&S0C(ra, cc), &S0C(ra, cc) + (rb - ra + 1), -std::numeric_limits<float>::max());
                else
                    std::fill(&S0(ra, cc), &S0(ra, cc) + (rb - ra + 1), 0.0f);
            }
            refresh_peak_columns(ca, cb, ra, rb, true);
            fbest = static_cast<float>(nsloc1 - 1 + ja) * m.df2;
            xdtbest = static_cast<float>(nsloc2 - 1) * m.dt * 12.0f;

            if (ichan == 0) {
                float xdt1, f11, snr0;
                jtty_peakup(m.c0.data(), m.c1.data(), m.csync.data(), nchunk6, m.nss, xdtbest, fbest, xdt1, f11, snr0);
                xdtbest = xdt1;
                fbest = f11;
            }
            if (ncand >= MAXCAND) break;
            ++ncand;
            Decode& cn = cand[ncand - 1];
            cn.xdt = xdtbest;
            cn.f1 = fbest;

            candidate_mixed_until = -1;
            mix_candidate_symbols(nint(cn.xdt / m.dt), NSYNC_SYM);
            pt = 0.0f;
            pa = 0.0f;
            for (auto& p : pow) std::fill(p, p + 4, 0.0f);
            for (int j = 1; j <= NSYNC_SYM; ++j) {
                const int i0 = nint(cn.xdt / m.dt) + (j - 1) * m.nss;
                if (i0 + m.nss > nchunk6) break;
                // dot_product(ctones(:,i), c1(i0:i0+nss-1)) for the four tones in lanes
                float zr[4] = {0, 0, 0, 0}, zi[4] = {0, 0, 0, 0};
                const float* tr = m.ctones_re4.data();
                const float* ti = m.ctones_im4.data();
                const cf* x = &m.c1[static_cast<size_t>(i0)];
                for (int k = 0; k < m.nss; ++k) {
                    const float br = x[k].real(), bi = x[k].imag();
                    for (int t = 0; t < 4; ++t) {
                        const float ar = tr[4 * k + t], ai = ti[4 * k + t];
                        zr[t] = zr[t] + (ar * br + ai * bi);
                        zi[t] = zi[t] + (ar * bi - ai * br);
                    }
                }
                for (int i = 0; i < 4; ++i) pow[j - 1][i] = zr[i] * zr[i] + zi[i] * zi[i];
                int iloc = 0;
                for (int t = 1; t < 4; ++t)
                    if (pow[j - 1][t] > pow[j - 1][iloc]) iloc = t;
                irxsync[j - 1] = iloc;
                pt = pt + pow[j - 1][IS13[j - 1]];
                pa = pa + (((0.0f + pow[j - 1][0]) + pow[j - 1][1]) + pow[j - 1][2]) + pow[j - 1][3];
            }
            snrdb = -99.9f;
            pn = (pa - pt) / 3.0f;
            if (pn > 0.0f) snrdb = db(pt / pn);
            nsync = 0;
            for (int j = 0; j < NSYNC_SYM; ++j)
                if (IS13[j] == irxsync[j]) ++nsync;
            cn.snrdb = snrdb;
            if (ndebug > 1)
                m.write("sync-gate" + iw(ichan, 4) + iw(ipass, 4) + iw(ic, 4) + fw(cn.f1, 8, 1) + fw(cn.xdt, 7, 3) + iw(nsync, 4) +
                        fw(snrdb, 7, 1) + "   need nsync>" + iw(ichan == 0 ? 6 : 8, 2) + " snr>=" + fw(ichan == 0 ? smin : 5.0f, 5, 1));
            if (ichan == 0 && (nsync <= 6 || snrdb < smin)) continue;
            if (ichan != 0 && (nsync <= 8 || snrdb < 5.0f)) continue;
            bool decoded_ok;
            decode_and_merge(ic, decoded_ok);
            if (decoded_ok) record_ch0_success();
            if (decoded_ok) channel_decoded = true;
        }

        if (!channel_decoded) {
            for (int ir = 1; ir <= m.nactive; ++ir) {
                const Assembly& a = m.active_messages[ir - 1];
                if (a.f1 < fc - fwid || a.f1 > fc + fwid) continue;
                if (std::fabs((m.sample_time(istart) - a.tsync) - static_cast<double>(static_cast<float>(m.nframe6) / 6000.0f)) >
                    static_cast<double>(0.1f))
                    continue;
                const float xdt_retry =
                    static_cast<float>(a.tsync + static_cast<double>(static_cast<float>(m.nframe6) / 6000.0f) - m.sample_time(istart));
                if (xdt_retry < 0.0f) continue;
                if (ncand >= MAXCAND) break;
                ++ncand;
                cand[ncand - 1].xdt = xdt_retry;
                cand[ncand - 1].f1 = a.f1;
                candidate_mixed_until = -1;
                nsync = -1;
                bool decoded_ok;
                decode_and_merge(-1, decoded_ok);
                if (decoded_ok) record_ch0_success();
                if (decoded_ok) channel_decoded = true;
                break;
            }
        }
    }

    void run() {
        use_interferer = m.interferer_pending;
        use_interferer_f1 = m.interferer_f1;
        use_interferer_tsync = m.interferer_tsync;
        std::copy(m.interferer_payload, m.interferer_payload + PAYLOAD_BITS, use_interferer_payload);
        m.interferer_pending = false;
        m.nsubtracted = 0;
        nsync = 0;
        if (istart == istart0 && !use_interferer && !m.explicit_receive_context) {
            m.ndecodes = 0;
            m.reset_decode_search_state();
        }
        bool any = false;
        for (int i = 0; i < nchunk && !any; ++i) any = iwave[i] != 0;
        if (!any) return;

        nchunk6 = nchunk / 2;
        nana = 1 << nint(ft8::logf_glibc(static_cast<float>(nchunk)) / 0.693147182464599609375f + 0.5f);

        if (nsps != m.nsps0) {
            m.nsps0 = nsps;
            m.nss = nsps / 2;
            m.nfft = 8192;
            m.df2 = FSAMPLE / static_cast<float>(m.nfft);
            m.nh2 = m.nfft / 2;
            m.nframe6 = NFRAME_SYM * m.nss;
            m.ntstep = m.nframe6 / 4;
            m.ntgrid = m.ntstep / 12;
            m.csync.assign(static_cast<size_t>(NSYNC_SYM * m.nss), cf());
            m.ctones.assign(static_cast<size_t>(4 * m.nss), cf());
            m.ctones_re4.assign(static_cast<size_t>(4 * m.nss), 0.0f);
            m.ctones_im4.assign(static_cast<size_t>(4 * m.nss), 0.0f);
            m.s0.assign(static_cast<size_t>(m.nh2 + 1) * static_cast<size_t>(m.ntgrid + 1), 0.0f);
            m.s0_channel0.assign(m.s0.size(), 0.0f);
            m.column_peak.assign(static_cast<size_t>(m.ntgrid + 1), 0.0f);
            m.column_peak_bin.assign(static_cast<size_t>(m.ntgrid + 1), 0);
            m.baud = FSAMPLE / static_cast<float>(m.nss);
            m.dt = 1.0f / FSAMPLE;
            {  // gen_syncwave(csync, nss)
                const float twopi = 6.28318548202514648438f, fsample = 6000.0f;
                const float gdt = 1.0f / fsample, gbaud = fsample / static_cast<float>(m.nss);
                int k = 0;
                float phi = 0.0f;
                for (int i = 0; i < NSYNC_SYM; ++i) {
                    const float dphi = twopi * gbaud * static_cast<float>(IS13[i]) * gdt;
                    for (int j = 0; j < m.nss; ++j) {
                        float s, c;
                        ft8::sincosf_glibc(phi, &s, &c);
                        m.csync[static_cast<size_t>(k++)] = cf(c, s);
                        phi = phi + dphi;
                    }
                }
            }
            for (int i = 0; i <= 3; ++i) {
                float phi = 0.0f;
                const float dphi = static_cast<float>(i) * TWOPI / static_cast<float>(m.nss);
                for (int j = 0; j < m.nss; ++j) {
                    float s, c;
                    ft8::sincosf_glibc(phi, &s, &c);
                    m.ctones[static_cast<size_t>(i * m.nss + j)] = cf(c, s);
                    m.ctones_re4[static_cast<size_t>(4 * j + i)] = c;
                    m.ctones_im4[static_cast<size_t>(4 * j + i)] = s;
                    phi = phi + dphi;
                }
            }
        }
        if (m.c0.size() != nana) m.c0.resize(nana);
        if (static_cast<int>(m.c1.size()) != nchunk6) m.c1.assign(static_cast<size_t>(nchunk6), cf());
        m.payload_correlator.prepare(m.nss);

        // load_analytic_cache / ana64a / store_analytic_cache. Only c0(0:nchunk6-1)
        // kept and restored: the rest is zero after ana64a and never written
        // (subtract_jtty writes below nvalid = nchunk6 alone), so it is zero
        // still.
        bool hit = false;
        for (auto& e : m.analytic_cache) {
            if (!e.valid || e.nchunk != nchunk || e.nana != nana) continue;
            if (std::memcmp(e.pcm.data(), iwave, sizeof(int16_t) * static_cast<size_t>(nchunk)) != 0) continue;
            std::copy(e.base.begin(), e.base.end(), m.c0.data());
            hit = true;
            break;
        }
        if (!hit) {
            m.ana64a(iwave, nchunk, m.c0, nana);
            for (int i = nchunk6; i < nana; ++i) m.c0[i] = cf();
            auto& e = m.analytic_cache[m.analytic_cache_next - 1];
            e.valid = false;
            e.pcm.assign(iwave, iwave + nchunk);
            e.base.assign(m.c0.data(), m.c0.data() + nchunk6);
            e.nchunk = nchunk;
            e.nana = nana;
            e.valid = true;
            m.analytic_cache_next = m.analytic_cache_next % ANALYTIC_CACHE_SIZE + 1;
        }

        surface_reuse_eligible = false;
        if (use_interferer) {
            std::copy(IS13, IS13 + NSYNC_SYM, tone_symbols_full);
            jt::Payload p{};
            for (int b = 0; b < PAYLOAD_BITS; ++b) p[static_cast<size_t>(b)] = static_cast<uint8_t>(use_interferer_payload[b]);
            reencode(p, tone_symbols_chk);
            std::copy(tone_symbols_chk, tone_symbols_chk + NCHAN_SYM, tone_symbols_full + NSYNC_SYM);
            const float use_interferer_xdt = static_cast<float>(use_interferer_tsync - m.sample_time(istart));
            m.subtract_jtty(m.c0.data(), nana, nchunk6, tone_symbols_full, NFRAME_SYM, m.nss, use_interferer_f1, use_interferer_xdt);
            interferer_start = nint(use_interferer_xdt * FSAMPLE);
            surface_reuse_eligible = interferer_start >= m.ntgrid * 12 + NSYNC_SYM * m.nss || interferer_start + NFRAME_SYM * m.nss <= 0;
        }

        nfz = nint(10.0f / m.df2);
        ntz = nint(0.016f * 6000.0f / 12.0f);
        nchan = std::max(2, std::min(MAXCHAN, nint(static_cast<float>(nfb - nfa) / CHANWIDTH)));
        first_sync_bin = m.nh2 - 2;
        last_sync_bin = 3;
        for (ichan = 0; ichan <= nchan; ++ichan) {
            channel_window();
            if (!usable) continue;
            first_sync_bin = std::min(first_sync_bin, ja);
            last_sync_bin = std::max(last_sync_bin, jb);
        }

        nc = 2;
        nstep_search = m.ntgrid;
        ncand = 0;
        any_subtracted = false;
        s0_valid = false;
        reuse_pristine_columns = false;
        cache_raw_surface = !use_interferer;
        if (surface_reuse_eligible)
            s0_valid = restore_sync_surface();
        else if (use_interferer)
            reuse_pristine_columns = restore_sync_surface();

        n_ch0_ok = 0;
        for (ipass = 1; ipass <= 2; ++ipass) {
            if (ipass == 2 && !any_subtracted) break;
            if (!s0_valid) build_s0();
            ichan = 0;
            process_channel();
        }
        any_subtracted = false;
        for (ipass = 1; ipass <= 2; ++ipass) {
            if (ipass == 2 && !any_subtracted) break;
            if (!s0_valid) build_s0();
            for (ichan = 1; ichan <= nchan; ++ichan) process_channel();
            s0_valid = false;
        }
    }
};

}  // namespace

void Receiver::State::jtty_mdecode(int istart, int istart0, const int16_t* iwave, int nchunk, int nsps, int ndebug, int nfa,
                                   int nfb, float f0, float ftol, float smin) {
    // Its locals (cand's hundred candidates among them) made anew each call, as the Fortran's are.
    auto d = std::make_unique<Mdecode>(*this, istart, istart0, iwave, nchunk, nsps, ndebug, nfa, nfb, f0, ftol, smin);
    d->run();
}

void Receiver::State::mdecode_step(const int16_t* iwave, int nwave, int istart, int istart0, int nchunk, int nsps, int ndebug,
                                   int nfa, int nfb, float f0, float ftol, float smin) {
    (void)nwave;
    const int nframe = 59 * nsps;
    const int step = nframe / 4;
    prune_receive_state(sample_time(istart), static_cast<float>(nframe) / 12000.0f);
    interferer_pending = false;
    jtty_mdecode(istart, istart0, iwave + (istart - 1), nchunk, nsps, ndebug, nfa, nfb, f0, ftol, smin);
    const int n_local = nsubtracted;
    float f1_local[MAX_SUBTRACTED];
    double tsync_local[MAX_SUBTRACTED];
    int payload_local[MAX_SUBTRACTED][PAYLOAD_BITS];
    for (int i = 0; i < n_local; ++i) {
        f1_local[i] = subtracted_f1[i];
        tsync_local[i] = subtracted_tsync[i];
        std::copy(subtracted_payload[i], subtracted_payload[i] + PAYLOAD_BITS, payload_local[i]);
    }
    for (int i = 0; i < n_local; ++i)
        for (int k = 1; k <= MAX_RETRO_STEPS; ++k) {
            const int istart_prev = istart - k * step;
            if (istart_prev < 1) continue;
            if (explicit_receive_context && sample_origin + static_cast<int64_t>(istart_prev - 1) < first_search_sample) continue;
            interferer_pending = true;
            interferer_f1 = f1_local[i];
            interferer_tsync = tsync_local[i];
            std::copy(payload_local[i], payload_local[i] + PAYLOAD_BITS, interferer_payload);
            jtty_mdecode(istart_prev, istart0, iwave + (istart_prev - 1), nchunk, nsps, ndebug, nfa, nfb, f0, ftol, smin);
        }
}

// ---------------------------------------------------------------------------
Receiver::Receiver(std::function<void(const std::string&)> print) : s_(std::make_unique<State>()) { s_->print = std::move(print); }
Receiver::~Receiver() = default;

void Receiver::mdecode_step(const int16_t* iwave, int nwave, int istart, int istart0, int nchunk, int nsps, int ndebug, int nfa,
                            int nfb, float f0, float ftol, float smin) {
    s_->mdecode_step(iwave, nwave, istart, istart0, nchunk, nsps, ndebug, nfa, nfb, f0, ftol, smin);
}

void Receiver::discard_pending_updates() { s_->pending.clear(); }
void Receiver::clear_ndecodes() { s_->ndecodes = 0; }

bool Receiver::rx_begin(int64_t reception_id, int64_t sample_origin, int64_t first_search_sample, int nsps) {
    State& m = *s_;
    rx_end(RECEPTION_ENDED);
    if (nsps != 240 && nsps != 320 && nsps != 384 && nsps != 480) return false;
    const int64_t step = 59 * nsps / 4;
    int64_t start = std::max(first_search_sample, sample_origin);
    int64_t r = (sample_origin - start) % step;  // modulo(grid_origin-start, step)
    if (r < 0) r += step;
    start += r;
    m.session_id = reception_id;
    m.grid_origin = sample_origin;
    m.first_search = start;
    m.next_search = start;
    m.rx_nsps = nsps;
    m.nactive = 0;
    m.nrecent = 0;
    m.ndecodes = 0;
    m.retro = State::Retro();
    m.running = true;
    return true;
}

int64_t Receiver::rx_next_required_sample() const {
    const State& m = *s_;
    const int64_t step = 59 * m.rx_nsps / 4;
    return std::max(m.first_search, m.next_search - static_cast<int64_t>(MAX_RETRO_STEPS) * step);
}

bool Receiver::rx_active() const { return s_->running; }

int Receiver::rx_process(const int16_t* pcm, int64_t first_sample, int count, int nfa, int nfb, float f0, float ftol, float smin,
                         int ndebug, int max_steps) {
    State& m = *s_;
    if (!m.running || count < 0) return -1;
    if (first_sample > rx_next_required_sample()) return -2;
    int done = 0;
    if (max_steps <= 0) max_steps = std::numeric_limits<int>::max();
    if (count == 0) return 0;
    const int nframe = 59 * m.rx_nsps, nchunk = nframe + nframe / 4, step = nframe / 4;
    const int64_t limit = first_sample + count;
    const int64_t old_origin = m.sample_origin, old_first_search = m.first_search_sample;
    const bool old_explicit = m.explicit_receive_context;
    m.sample_origin = first_sample;
    m.first_search_sample = m.first_search;
    m.explicit_receive_context = true;
    while (done < max_steps) {
        bool performed = false;
        while (m.retro.active && !performed) {
            const int signal = m.retro.signal, retro_step = m.retro.step;
            if (signal > m.retro.count) {
                m.retro = State::Retro();
                m.next_search += step;
                break;
            }
            m.retro.step = retro_step + 1;
            if (retro_step > MAX_RETRO_STEPS) {
                m.retro.signal = signal + 1;
                m.retro.step = 1;
                continue;
            }
            const int64_t search = m.next_search - static_cast<int64_t>(retro_step) * step;
            if (search < m.first_search) continue;
            const int index = static_cast<int>(search - first_sample) + 1;
            if (index < 1 || index + nchunk - 1 > count) {
                done = -2;
                break;
            }
            m.interferer_pending = true;
            m.interferer_f1 = m.retro.frequency[signal - 1];
            m.interferer_tsync = m.retro.sync_time[signal - 1];
            std::copy(m.retro.payload[signal - 1], m.retro.payload[signal - 1] + PAYLOAD_BITS, m.interferer_payload);
            m.jtty_mdecode(index, 0, pcm + (index - 1), nchunk, m.rx_nsps, ndebug, nfa, nfb, f0, ftol, smin);
            ++done;
            performed = true;
        }
        if (done < 0) break;
        if (performed) continue;
        if (m.next_search + nchunk > limit) break;
        const int index = static_cast<int>(m.next_search - first_sample) + 1;
        m.prune_receive_state(m.sample_time(index), static_cast<float>(nframe) / 12000.0f);
        m.interferer_pending = false;
        m.jtty_mdecode(index, 0, pcm + (index - 1), nchunk, m.rx_nsps, ndebug, nfa, nfb, f0, ftol, smin);
        ++done;
        if (m.nsubtracted > 0) {
            m.retro.active = true;
            m.retro.count = m.nsubtracted;
            m.retro.signal = 1;
            m.retro.step = 1;
            for (int i = 0; i < m.nsubtracted; ++i) {
                m.retro.frequency[i] = m.subtracted_f1[i];
                m.retro.sync_time[i] = m.subtracted_tsync[i];
                std::copy(m.subtracted_payload[i], m.subtracted_payload[i] + PAYLOAD_BITS, m.retro.payload[i]);
            }
        } else {
            m.next_search += step;
        }
    }
    m.sample_origin = old_origin;
    m.first_search_sample = old_first_search;
    m.explicit_receive_context = old_explicit;
    return done;
}

void Receiver::rx_end(int status) {
    State& m = *s_;
    if (!m.running) return;
    const int terminal = status == EXPIRED ? EXPIRED : RECEPTION_ENDED;
    for (int i = 0; i < m.nactive; ++i) m.queue_message_update(m.active_messages[i], false, terminal);
    m.reset_decode_search_state();
    m.retro = State::Retro();
    m.running = false;
}

std::vector<Update> Receiver::take_updates() {
    std::vector<Update> out;
    out.reserve(s_->pending.size());
    for (const Pending& p : s_->pending) {
        Update u;
        u.message_id = p.message_id;
        u.f1 = p.f1;
        u.start_tsync = p.start_tsync;
        u.latest_tsync = p.latest_tsync;
        u.snr = p.snr;
        u.text = trim(display_message_text(p.decoded));
        u.complete = p.complete;
        u.terminal = p.terminal;
        out.push_back(std::move(u));
    }
    s_->pending.clear();
    return out;
}

void Receiver::on_frame(std::function<void(const FrameTaken&)> f) { s_->on_frame = std::move(f); }

size_t Receiver::memory() const {
    const State& m = *s_;
    size_t b = sizeof(State) + (m.s0.size() + m.s0_channel0.size()) * sizeof(float) + static_cast<size_t>(m.c0.size()) * sizeof(cf) +
               m.c1.size() * sizeof(cf) + (m.cref.size() + m.camp.size()) * sizeof(cf) +
               static_cast<size_t>(m.cfilt.size() + m.cw.size()) * sizeof(cf);
    for (const auto& e : m.analytic_cache) b += e.pcm.size() * 2 + e.base.size() * sizeof(cf);
    for (const auto& e : m.sync_surface_cache) b += e.pcm.size() * 2 + e.surface.size() * sizeof(float);
    return b;
}

}  // namespace rjtty
