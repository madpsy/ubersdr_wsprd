// WSJT-X 3.3.0-beta13's JTTY receiver, line for line: lib/jtty's
// jtty_mdecode.f90 (module jtty_mdec: jtty_mdecode, jtty_mdecode_step, the
// message assembly and its updates), jtty_peakup.f90, ana64a.f90,
// subtract_jtty.f90 (with gen_jttywave's render_gfsk, waveform_kernels.f90),
// jtty_frequency_mixer.f90, jtty_payload_correlators.f90, twkfreq.f90 and
// jtty_receive_context.f90, the code and the source grammar from
// jtty_codec.h. Its numbers are the reference's to the bit on x86-64 but
// for the sync surface's FFT (WSJT-X measures that plan, FFTW_MEASURE, so
// its last bits differ from machine to machine there too): what rjtty
// prints and the receive context reports are WSJT-X's
// (scripts/rjtty-oracle.sh, tests/data/rjtty).
//
// What that rests on: no multiply-adds fused (-ffp-contract=off,
// CMakeLists.txt); complex products written out as gfortran does (Fortran
// rules, no NaN fix-up); float sums in the Fortran's order; glibc's float
// maths where gfortran calls it (ft8_maths.h); four2a's FFTs as rjtty plans
// them (FFTW_ESTIMATE: nothing sets its patience there) on buffers aligned
// as glibc's malloc gives arrays that large.
//
// lib/jtty: Joe Taylor, K1JT, and the WSJT-X team (GNU GPL v3), and so is
// this.
#pragma once

#include <complex>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

#include "jtty_codec.h"

namespace rjtty {

// One message update, as jtty_get_updates and jtty_rx_take hand them out.
enum Terminal : int { GROWING = 0, COMPLETE = 1, EXPIRED = 2, RECEPTION_ENDED = 3 };
struct Update {
    int64_t message_id = 0;
    float f1 = 0;             // the latest frame's audio frequency, Hz
    double start_tsync = 0;   // the first frame's sync, seconds of the reception
    double latest_tsync = 0;  // the latest frame's
    float snr = 0;            // the first frame's SNR, dB in 2500 Hz
    std::string text;         // as WSJT-X shows it (display_message_text, trimmed)
    bool complete = false;
    int terminal = GROWING;
};

// A frame the receiver took into a message (ours: what WSJT-X's updates do
// not carry, each frame's payload).
struct FrameTaken {
    int64_t message_id = 0;
    int gap = 0;     // 0: it began the message; 1: the frame after the last; n: n-1 frames missed between
    float f1 = 0;    // tone 0, audio Hz
    double tsync = 0;  // its sync, seconds of the reception (as Update's)
    float snr = 0;   // dB in 2500 Hz
    skimmer::jtty::Payload payload{};
};

class Receiver {
public:
    // print: where the Fortran writes to its standard output (rjtty's lines;
    // null: nowhere).
    explicit Receiver(std::function<void(const std::string&)> print = nullptr);
    ~Receiver();
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;

    // jtty_mdecode_step(iwave, nwave, istart, istart0, nchunk, nsps, ndebug,
    // nfa, nfb, f0, ftol, smin): iwave(1:nwave) is iwave[0..nwave-1], istart
    // and istart0 1-based as there.
    void mdecode_step(const int16_t* iwave, int nwave, int istart, int istart0, int nchunk, int nsps, int ndebug,
                      int nfa, int nfb, float f0, float ftol, float smin);
    // discard_pending_updates; ndecodes = 0 (rjtty's, before each file).
    void discard_pending_updates();
    void clear_ndecodes();

    // The receive context (jtty_receive_context.f90): one reception, samples
    // at 12 kHz in order, decoded a quarter frame at a time.
    // jtty_rx_begin(reception_id, sample_origin, first_search_sample, nsps):
    // false (nothing changed) for an nsps other than 240, 320, 384 or 480.
    bool rx_begin(int64_t reception_id, int64_t sample_origin, int64_t first_search_sample, int nsps);
    // jtty_rx_process: samples from absolute sample first_sample (first_sample
    // .. first_sample+n-1, the oldest still needed or older) decoded for at
    // most max_steps quarter frames (0: all that are ready). The return: steps
    // done; -1 when not begun, -2 when the samples begin after the next
    // step's first or end before it can run (nothing done).
    int rx_process(const int16_t* samples, int64_t first_sample, int n, int nfa, int nfb, float f0, float ftol,
                   float smin, int ndebug, int max_steps);
    // The first sample the next step reads (keep it and those after).
    int64_t rx_next_required_sample() const;
    // jtty_rx_end(status): every message still being received ends with status (EXPIRED or RECEPTION_ENDED).
    void rx_end(int status);
    bool rx_active() const;
    // Updates since the last take, oldest first (each message once, as it is now).
    std::vector<Update> take_updates();

    // Called with each frame as it is taken into a message (a frame that
    // only repeats one already had is not).
    void on_frame(std::function<void(const FrameTaken&)> f);

    // Bytes held.
    size_t memory() const;

    struct State;  // jtty_mdec's module variables and jtty_mdecode's saved ones (rjtty.cpp)

private:
    std::unique_ptr<State> s_;
};

// rjtty's command line (lib/jtty/rjtty.f90): args as after the program name;
// its output to out, a runtime error's to err (as gfortran words it, without
// a backtrace). The exit status. "-0" first: the streaming mode instead
// (rjtty_cli.cpp).
int rjtty_main(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);

}  // namespace rjtty
