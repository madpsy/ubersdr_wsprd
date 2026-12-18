#include "jtty_codec.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <unordered_map>

#include "jtty_viterbi.h"

namespace skimmer::jtty {

namespace {

constexpr double PI = 3.14159265358979323846;
using C = std::complex<float>;

// ---------------------------------------------------------------------------
// The code: tail-biting rate-1/2, K = 10 (generators 1167, 1545 octal), its
// two output bits per input bit Gray-mapped to a tone (00 01 11 10 -> 0 1 2
// 3), after a CRC-12 (polynomial 0x80F) over the 34 payload bits.

constexpr int NU = 9;
constexpr int STATES = 1 << NU;
constexpr uint32_t G0 = 01167, G1 = 01545;
constexpr int RESERVED_BIT = 33;  // 1-based: always zero

inline int parity(uint32_t v) { return __builtin_popcount(v) & 1; }

inline void transition(int state, int bit, int& next, int& tone) {
    const uint32_t reg = ((static_cast<uint32_t>(state) << 1) | static_cast<uint32_t>(bit)) & 0x3FF;
    const int b0 = parity(reg & G0), b1 = parity(reg & G1);
    tone = 2 * b0 + (b0 ^ b1);
    next = static_cast<int>(reg & (STATES - 1));
}

// The CRC register after these bits (zero: they end in their CRC).
int crc12(const uint8_t* bits, int n) {
    int reg = 0;
    for (int i = 0; i < n; ++i) {
        reg ^= bits[i] << 11;
        reg = (reg & 0x800) ? ((reg << 1) ^ 0x80F) : (reg << 1);
        reg &= 0xFFF;
    }
    return reg;
}

// The list Viterbi (WAVA) decoder, jtty_tbcc_list_decoder's optimised one:
// the trellis is walked a block of L symbols at a time, a block's metric
// the coherent energy of its L tone correlations summed (|sum|^2 / L);
// four survivors are kept per state; two passes round the circle; of the
// paths that close (end where they began), the four best by a clean one-pass
// score go to the CRC. A survivor is packed into a key: the input bits so far
// (first bit highest, at 45), the state it began the pass in, and a valid bit.
constexpr int WIDTH = 4, WRAPS = 2, HYPOTHESES = 4;
constexpr int ORIGIN_SHIFT = INFO_BITS;          // 11 bits of origin state
constexpr int VALID_BIT = INFO_BITS + 11;

struct Survivor {
    double metric;
    uint64_t key;
    bool valid() const { return (key >> VALID_BIT) & 1; }
};

struct Plan {
    int L = 0, blocks = 0;
    std::vector<int> start, len, energy_off;
    std::vector<uint64_t> identity;   // [block][word]
    std::vector<int> end_state;       // [block][state][word]
    std::vector<int> seq;             // [block][state][word]: index into the energies
    int energies = 0;

    explicit Plan(int l) : L(l) {
        blocks = (INFO_BITS + L - 1) / L;
        const int words = 1 << L;
        identity.assign(static_cast<size_t>(blocks) * words, 0);
        end_state.assign(static_cast<size_t>(blocks) * STATES * words, 0);
        seq.assign(end_state.size(), 0);
        for (int b = 0; b < blocks; ++b) {
            const int s = b * L, n = std::min(L, INFO_BITS - s);
            start.push_back(s);
            len.push_back(n);
            energy_off.push_back(energies);
            energies += 1 << (2 * n);
            for (int w = 0; w < (1 << n); ++w) {
                uint64_t id = 0;
                for (int o = 0; o < n; ++o)
                    if ((w >> (n - 1 - o)) & 1) id |= uint64_t{1} << (INFO_BITS - 1 - (s + o));
                identity[static_cast<size_t>(b) * words + w] = id;
                for (int st = 0; st < STATES; ++st) {
                    int state = st, tw = 0;
                    for (int o = 0; o < n; ++o) {
                        int next, tone;
                        transition(state, (w >> (n - 1 - o)) & 1, next, tone);
                        tw = 4 * tw + tone;
                        state = next;
                    }
                    const size_t at = (static_cast<size_t>(b) * STATES + st) * words + w;
                    end_state[at] = state;
                    seq[at] = energy_off.back() + tw;
                }
            }
        }
    }
    size_t at(int b, int st, int w) const { return (static_cast<size_t>(b) * STATES + st) * (1u << L) + w; }
};

const Plan& plan(int L) {
    static const Plan p1(1), p2(2), p4(4);
    return L == 1 ? p1 : L == 2 ? p2 : p4;
}


bool precedes(const Survivor& a, const Survivor& b) {
    if (a.metric != b.metric) return a.metric > b.metric;
    return a.key < b.key;
}

void insert(Survivor* sel, const Survivor& c, bool dedupe) {
    if (dedupe) {
        for (int s = 0; s < WIDTH; ++s) {
            if (!sel[s].valid() || sel[s].key != c.key) continue;
            if (c.metric <= sel[s].metric) return;
            for (int i = s; i < WIDTH - 1; ++i) sel[i] = sel[i + 1];
            sel[WIDTH - 1].key = 0;
            break;
        }
    }
    int at = WIDTH;
    for (int s = 0; s < WIDTH; ++s)
        if (!sel[s].valid() || precedes(c, sel[s])) {
            at = s;
            break;
        }
    if (at == WIDTH) return;
    for (int s = WIDTH - 1; s > at; --s) sel[s] = sel[s - 1];
    sel[at] = c;
}

struct Candidate {
    uint64_t identity;   // info bit p (1-based) at bit p - 1
    int start_state;
    double clean, wava;
    bool crc_ok;
};

// The best closed paths for one rung, best first (at most HYPOTHESES).
std::vector<Candidate> list_decode(const Plan& P, const Corr& corr) {
    // Scratch reused from call to call (cleared as needed below).
    thread_local std::vector<double> e;
    e.resize(static_cast<size_t>(P.energies));
    bool ordered = true;
    for (int b = 0; b < P.blocks; ++b) {
        const int s = P.start[b], n = P.len[b];
        for (int w = 0; w < (1 << (2 * n)); ++w) {
            C sum{};
            for (int o = 0; o < n; ++o) sum += corr[static_cast<size_t>(s + o)][(w >> (2 * (n - 1 - o))) & 3];
            // |sum|^2 in float, each square rounded (no multiply-add fused:
            // -ffp-contract=off), then over n in double, as WSJT-X has it.
            const float re = sum.real(), im = sum.imag();
            const float p = re * re + im * im;
            const double v = static_cast<double>(p) / n;
            e[static_cast<size_t>(P.energy_off[b] + w)] = v;
            if (!std::isfinite(v)) ordered = false;
        }
    }
    thread_local std::vector<Survivor> prev, cur;
    prev.assign(STATES * WIDTH, Survivor{-1e300, 0});
    cur.resize(prev.size());
    for (int st = 0; st < STATES; ++st)
        prev[static_cast<size_t>(st) * WIDTH] = {0.0, (uint64_t{1} << VALID_BIT) | (uint64_t(st) << ORIGIN_SHIFT)};
    const uint64_t reserved = uint64_t{1} << (INFO_BITS - RESERVED_BIT);
    // With every energy finite, in vector lanes where built (jtty_viterbi.h:
    // the same survivors, bit for bit).
    const bool walked = ordered && viterbi::vectorised();
    if (walked) {
#if defined(JTTY_TRACING) && JTTY_TRACING
        const viterbi::AfterBlock after = [](int L, int wrap, int b, const double* m, const uint64_t* k, size_t stride) {
            JTTY_HOOK_SURVIVORS(L, wrap, b, size_t{STATES * WIDTH}, m, k, stride, VALID_BIT);
        };
#else
        const viterbi::AfterBlock after = nullptr;
#endif
        viterbi::walk({P.L, P.blocks, P.start.data(), P.len.data(), P.energy_off.data(), P.seq.data(), P.identity.data()},
                      e.data(), &prev[0].metric, &prev[0].key, sizeof(Survivor), after);
    }
    for (int wrap = 0; !walked && wrap < WRAPS; ++wrap) {
        // Each pass begins anew: origins the states the paths are in, no bits.
        for (int st = 0; st < STATES; ++st)
            for (int r = 0; r < WIDTH; ++r) {
                Survivor& s = prev[static_cast<size_t>(st) * WIDTH + r];
                if (s.valid()) s.key = (uint64_t{1} << VALID_BIT) | (uint64_t(st) << ORIGIN_SHIFT);
            }
        for (int b = 0; b < P.blocks; ++b) {
            const int words = 1 << P.len[b], stride = STATES / words;
            const int words_l = 1 << P.L;
            const bool prune = P.start[b] < RESERVED_BIT && P.start[b] + P.len[b] >= RESERVED_BIT;
            for (int end = 0; end < STATES; ++end) {
                Survivor sel[WIDTH];
                for (auto& s : sel) s = {-1e300, 0};
                const int w = end & (words - 1);
                const uint64_t id = P.identity[static_cast<size_t>(b) * words_l + w];
                if (!(prune && (id & reserved))) {
                    for (int st = end / words; st < STATES; st += stride) {
                        const double bm = e[static_cast<size_t>(P.seq[P.at(b, st, w)])];
                        for (int r = 0; r < WIDTH; ++r) {
                            const Survivor& p = prev[static_cast<size_t>(st) * WIDTH + r];
                            if (!p.valid()) continue;
                            const double m = p.metric + bm;
                            if (sel[WIDTH - 1].valid() && m < sel[WIDTH - 1].metric) {
                                if (ordered) break;  // lower ranks get the same branch: no better
                                continue;
                            }
                            insert(sel, {m, p.key | id}, b == 0);
                        }
                    }
                }
                std::copy(sel, sel + WIDTH, cur.begin() + static_cast<long>(end) * WIDTH);
            }
            prev.swap(cur);
        }
    }
    // The closed paths, each word once (its best WAVA metric).
    std::vector<Candidate> pool;
    thread_local std::unordered_map<uint64_t, size_t> seen;
    seen.clear();
    for (int st = 0; st < STATES; ++st)
        for (int r = 0; r < WIDTH; ++r) {
            const Survivor& s = prev[static_cast<size_t>(st) * WIDTH + r];
            if (!s.valid() || static_cast<int>((s.key >> ORIGIN_SHIFT) & 0x7FF) != st) continue;
            uint64_t id = 0;
            for (int i = 0; i < INFO_BITS; ++i)
                if ((s.key >> i) & 1) id |= uint64_t{1} << (INFO_BITS - 1 - i);
            auto it = seen.find(id);
            if (it != seen.end()) {
                Candidate& c = pool[it->second];
                if (s.metric > c.wava || (!(s.metric < c.wava) && st < c.start_state)) {
                    c.wava = s.metric;
                    c.start_state = st;
                }
                continue;
            }
            seen.emplace(id, pool.size());
            // The clean score: one pass of this word alone.
            int start = 0;
            for (int i = INFO_BITS - NU; i < INFO_BITS; ++i) start = ((start << 1) | static_cast<int>((id >> i) & 1)) & (STATES - 1);
            int state = start;
            double clean = 0.0;
            for (int b = 0; b < P.blocks; ++b) {
                int w = 0;
                for (int o = 0; o < P.len[b]; ++o) w = 2 * w + static_cast<int>((id >> (P.start[b] + o)) & 1);
                const size_t at = P.at(b, state, w);
                clean += e[static_cast<size_t>(P.seq[at])];
                state = P.end_state[at];
            }
            uint8_t bits[INFO_BITS];
            for (int i = 0; i < INFO_BITS; ++i) bits[i] = static_cast<uint8_t>((id >> i) & 1);
            pool.push_back({id, st, clean, s.metric, crc12(bits, INFO_BITS) == 0});
        }
    std::stable_sort(pool.begin(), pool.end(), [](const Candidate& a, const Candidate& b) {
        if (a.clean != b.clean) return a.clean > b.clean;
        if (a.identity != b.identity) return a.identity < b.identity;
        if (a.start_state != b.start_state) return a.start_state < b.start_state;
        return a.wava > b.wava;
    });
    if (pool.size() > static_cast<size_t>(HYPOTHESES)) pool.resize(HYPOTHESES);
    return pool;
}

// A rung: the first of its hypotheses through the CRC, unless that is the
// all-zero payload (then none).
bool rung(int L, const Corr& corr, Payload& out) {
    for (const Candidate& c : list_decode(plan(L), corr)) {
        if (!c.crc_ok) continue;
        if ((c.identity & ((uint64_t{1} << PAYLOAD_BITS) - 1)) == 0) return false;
        for (int i = 0; i < PAYLOAD_BITS; ++i) out[static_cast<size_t>(i)] = static_cast<uint8_t>((c.identity >> i) & 1);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// The source grammar (jtty_source_codec).

const char* const ALPHABET = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ +-./?!\"#$%,&*()_'=[]{}<>|:;";
constexpr uint32_t NTOKENS = 2063592, MAX22 = 4194304;
const char* const CONTROL[18] = {"AGN?", "CALL?",  "AGN CALL", "NR?", "AGN NR", "EXCH?", "STATE?", "SECTION?", "ZONE?",
                                 "GRID?", "RPRT?", "QSL TU",   "TU",  "QRZ?",   "QSO B4", "WAIT",   "NIL?",     "OK?"};
const char* const SECTIONS[86] = {
    "AB",  "AK",  "AL",  "AR",  "AZ",  "BC",  "CO",  "CT",  "DE",  "EB",  "EMA", "ENY", "EPA", "EWA", "GA",
    "GH",  "IA",  "ID",  "IL",  "IN",  "KS",  "KY",  "LA",  "LAX", "NS",  "MB",  "MDC", "ME",  "MI",  "MN",
    "MO",  "MS",  "MT",  "NC",  "ND",  "NE",  "NFL", "NH",  "NL",  "NLI", "NM",  "NNJ", "NNY", "TER", "NTX",
    "NV",  "OH",  "OK",  "ONE", "ONN", "ONS", "OR",  "ORG", "PAC", "PR",  "QC",  "RI",  "SB",  "SC",  "SCV",
    "SD",  "SDG", "SF",  "SFL", "SJV", "SK",  "SNJ", "STX", "SV",  "TN",  "UT",  "VA",  "VI",  "VT",  "WCF",
    "WI",  "WMA", "WNY", "WPA", "WTX", "WV",  "WWA", "WY",  "DX",  "PE",  "NB"};
const char* const C1 = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const char* const C2 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const char* const C3 = "0123456789";
const char* const C4 = " ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const char* const B36 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_letter(char c) { return c >= 'A' && c <= 'Z'; }

// A standard call as pack28/unpack28 carry it both ways, and as JTTY
// accepts one (callok, chkcall, no Q first, letters and digits only).
bool standard_call(const std::string& w) {
    const size_t n = w.size();
    if (n < 3 || n > 6 || w[0] == 'Q') return false;
    for (char c : w)
        if (!is_digit(c) && !is_letter(c)) return false;
    // The call area: the last digit, second or third.
    size_t area = 0;
    for (size_t i = n; i-- > 1;)
        if (is_digit(w[i])) {
            area = i + 1;
            break;
        }
    if (area != 2 && area != 3) return false;
    int pl = 0, pd = 0;
    for (size_t i = 0; i + 1 < area; ++i) (is_digit(w[i]) ? pd : pl)++;
    if (pl == 0 || pd >= static_cast<int>(area) - 1) return false;
    const size_t suffix = n - area;
    if (suffix < 1 || suffix > 3) return false;
    for (size_t i = area; i < n; ++i)
        if (!is_letter(w[i])) return false;
    // chkcall: one of the first two a letter, a digit second or third.
    if (!is_letter(w[0]) && !is_letter(w[1])) return false;
    return is_digit(w[1]) || is_digit(w[2]);
}

bool unpack28(uint32_t n28, std::string& call) {
    if (n28 < NTOKENS + MAX22) return false;  // a token or a hash: never a JTTY call
    uint32_t n = n28 - NTOKENS - MAX22;
    const uint32_t i1 = n / (36 * 10 * 27 * 27 * 27);
    n -= 36 * 10 * 27 * 27 * 27 * i1;
    const uint32_t i2 = n / (10 * 27 * 27 * 27);
    n -= 10 * 27 * 27 * 27 * i2;
    const uint32_t i3 = n / (27 * 27 * 27);
    n -= 27 * 27 * 27 * i3;
    const uint32_t i4 = n / (27 * 27);
    n -= 27 * 27 * i4;
    const uint32_t i5 = n / 27, i6 = n - 27 * i5;
    if (i1 > 36) return false;
    std::string s{C1[i1], C2[i2], C3[i3], C4[i4], C4[i5], C4[i6]};
    const size_t a = s.find_first_not_of(' ');
    if (a == std::string::npos) return false;
    s = s.substr(a);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.find(' ') != std::string::npos) return false;
    call = s;
    return standard_call(s);
}

bool pack28(const std::string& call, uint32_t& n28) {
    if (!standard_call(call)) return false;
    size_t area = 0;
    for (size_t i = call.size(); i-- > 1;)
        if (is_digit(call[i])) {
            area = i + 1;
            break;
        }
    std::string c = area == 2 ? " " + call : call;
    c.resize(6, ' ');
    auto idx = [](const char* t, char ch) { return static_cast<uint32_t>(std::strchr(t, ch) - t); };
    if (!std::strchr(C1, c[0]) || !std::strchr(C2, c[1]) || !std::strchr(C3, c[2]) || !std::strchr(C4, c[3]) ||
        !std::strchr(C4, c[4]) || !std::strchr(C4, c[5]))
        return false;
    n28 = 36 * 10 * 27 * 27 * 27 * idx(C1, c[0]) + 10 * 27 * 27 * 27 * idx(C2, c[1]) + 27 * 27 * 27 * idx(C3, c[2]) +
          27 * 27 * idx(C4, c[3]) + 27 * idx(C4, c[4]) + idx(C4, c[5]) + NTOKENS + MAX22;
    return true;
}

std::string pad(int v, int width) {
    std::string s = std::to_string(v);
    if (static_cast<int>(s.size()) < width) s.insert(0, static_cast<size_t>(width) - s.size(), '0');
    return s;
}

std::string base36(uint64_t v, int n) {
    std::string s(static_cast<size_t>(n), '0');
    for (int i = n - 1; i >= 0; --i) {
        s[static_cast<size_t>(i)] = B36[v % 36];
        v /= 36;
    }
    return s;
}

std::string role(int r, const std::string& field) { return r ? "599 " + field : field; }

uint64_t bits_of(uint64_t v, int pos, int len) { return (v >> pos) & ((uint64_t{1} << len) - 1); }

uint64_t word(const Payload& p, int first, int n) {  // bits first.. (1-based), MSB first
    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v = (v << 1) | p[static_cast<size_t>(first - 1 + i)];
    return v;
}

const char* const CALL_FORM[6][2] = {{"CQ ", " CQ"}, {"", ""}, {"TU ", " CQ"}, {"", " TU"}, {"", " AGN?"}, {"TU NOW ", ""}};

// Rendered text of one STRUCT30 body (family below), or empty if invalid.
std::string render_struct(uint64_t top30) {
    const int family = static_cast<int>(top30 & 7);
    const uint64_t body = top30 >> 3;
    switch (family) {
        case 0: {  // EXCH_NUM: role, kind, value, zero5
            const int r = static_cast<int>(bits_of(body, 26, 1)), kind = static_cast<int>(bits_of(body, 22, 4));
            const int v = static_cast<int>(bits_of(body, 5, 17));
            if (bits_of(body, 0, 5) || kind > 7) return {};
            if (kind == 1 && (v < 1 || v > 40)) return {};
            if (kind == 2 && (v < 1 || v > 90)) return {};
            if (kind == 6 && v > 9999) return {};
            std::string f;
            if (kind == 0) f = pad(v, 3);
            else if (kind == 1 || kind == 2 || kind == 5) f = pad(v, 2);
            else if (kind == 6) f = pad(v, 4);
            else f = std::to_string(v);
            return role(r, f);
        }
        case 1: {  // EXCH_LOC: role, kind, length, token16, zero5
            const int r = static_cast<int>(bits_of(body, 26, 1)), kind = static_cast<int>(bits_of(body, 22, 4));
            const int n = static_cast<int>(bits_of(body, 21, 1)) + 2;
            const uint64_t tok = bits_of(body, 5, 16);
            if (bits_of(body, 0, 5) || kind > 4 || tok >= (n == 2 ? 36u * 36 : 36u * 36 * 36)) return {};
            if (n == 3 && tok < 36 * 36) return {};
            return role(r, base36(tok, n));
        }
        case 2: {  // EXCH_PAIR: schema, pair data, zero1
            const int schema = static_cast<int>(bits_of(body, 24, 3));
            const uint64_t d = bits_of(body, 1, 23);
            if (bits_of(body, 0, 1)) return {};
            if (schema == 0) {  // zone and location
                const int zone = static_cast<int>(bits_of(d, 17, 6)), n = static_cast<int>(bits_of(d, 16, 1)) + 2;
                const uint64_t tok = bits_of(d, 0, 16);
                if (zone < 1 || zone > 40 || tok >= (n == 2 ? 36u * 36 : 36u * 36 * 36)) return {};
                if (n == 3 && tok < 36 * 36) return {};
                return "599 " + pad(zone, 2) + " " + base36(tok, n);
            }
            if (schema == 1) {  // Field Day class and section
                const int count = static_cast<int>(bits_of(d, 17, 6)), cls = static_cast<int>(bits_of(d, 14, 3));
                const int sec = static_cast<int>(bits_of(d, 7, 7));
                if (count < 1 || count > 32 || cls > 5 || sec < 1 || sec > 86 || bits_of(d, 0, 7)) return {};
                return std::to_string(count) + static_cast<char>('A' + cls) + " " + SECTIONS[sec - 1];
            }
            return {};
        }
        case 3: {  // EXCH_NUM_TIME: role, serial14, minute11, zero1
            const int r = static_cast<int>(bits_of(body, 26, 1)), serial = static_cast<int>(bits_of(body, 12, 14));
            const int minute = static_cast<int>(bits_of(body, 1, 11));
            if (bits_of(body, 0, 1) || minute > 1439) return {};
            return role(r, pad(serial, 3) + " " + pad(minute / 60, 2) + pad(minute % 60, 2));
        }
        case 4: {  // MISC: subtype4, data23
            const int sub = static_cast<int>(bits_of(body, 23, 4));
            const uint64_t d = bits_of(body, 0, 23);
            if (sub == 0) {  // a control phrase
                const int id = static_cast<int>(bits_of(d, 16, 7));
                if (bits_of(d, 0, 16) || id > 17) return {};
                return CONTROL[id];
            }
            if (sub == 1) {  // GRID4
                const int r = static_cast<int>(bits_of(d, 22, 1)), g = static_cast<int>(bits_of(d, 7, 15));
                if (bits_of(d, 0, 7) || g >= 32400) return {};
                std::string grid{static_cast<char>('A' + g / 1800), static_cast<char>('A' + g / 100 % 18),
                                 static_cast<char>('0' + g / 10 % 10), static_cast<char>('0' + g % 10)};
                return role(r, grid);
            }
            return {};
        }
        default:
            return {};  // reserved, and the guard
    }
}


}  // namespace

// ---------------------------------------------------------------------------

std::array<int, CODED_SYMBOLS> encode(const Payload& p) {
    uint8_t info[INFO_BITS];
    std::copy(p.begin(), p.end(), info);
    const int crc = crc12(info, PAYLOAD_BITS);
    for (int i = 0; i < 12; ++i) info[PAYLOAD_BITS + i] = static_cast<uint8_t>((crc >> (11 - i)) & 1);
    int state = 0;
    for (int i = INFO_BITS - NU; i < INFO_BITS; ++i) state = ((state << 1) | info[i]) & (STATES - 1);
    std::array<int, CODED_SYMBOLS> tones{};
    for (int t = 0; t < INFO_BITS; ++t) transition(state, info[t], state, tones[static_cast<size_t>(t)]);
    return tones;
}

bool maidenhead(std::string_view s) {
    if (s.size() != 4 && s.size() != 6) return false;
    const auto up = [](char c) { return static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c); };
    for (int i : {0, 1})
        if (up(s[i]) < 'A' || up(s[i]) > 'R') return false;
    for (int i : {2, 3})
        if (s[i] < '0' || s[i] > '9') return false;
    if (s.size() == 6)
        for (int i : {4, 5})
            if (up(s[i]) < 'A' || up(s[i]) > 'X') return false;
    return true;
}

bool locator_centre(std::string_view s, double& lat, double& lon) {
    if (!maidenhead(s)) return false;
    const auto up = [](char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; };
    lon = -180.0 + (up(s[0]) - 'A') * 20.0 + (s[2] - '0') * 2.0;
    lat = -90.0 + (up(s[1]) - 'A') * 10.0 + (s[3] - '0') * 1.0;
    if (s.size() == 6) {
        lon += (up(s[4]) - 'A') * (2.0 / 24.0) + 1.0 / 24.0;
        lat += (up(s[5]) - 'A') * (1.0 / 24.0) + 0.5 / 24.0;
    } else {
        lon += 1.0;
        lat += 0.5;
    }
    return true;
}

double km_between(double lat1, double lon1, double lat2, double lon2) {
    const double r = PI / 180.0;
    const double a = std::sin((lat2 - lat1) * r / 2), b = std::sin((lon2 - lon1) * r / 2);
    const double h = a * a + std::cos(lat1 * r) * std::cos(lat2 * r) * b * b;
    return 2.0 * 6371.0 * std::asin(std::min(1.0, std::sqrt(h)));
}

std::string locator_after(std::string_view text, std::string_view call) {
    std::vector<std::string_view> t;
    for (size_t i = 0; i < text.size();) {
        while (i < text.size() && (text[i] == ' ' || text[i] == '~')) ++i;
        size_t j = i;
        while (j < text.size() && text[j] != ' ' && text[j] != '~') ++j;
        if (j > i) t.push_back(text.substr(i, j - i));
        i = j;
    }
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] != call) continue;
        size_t k = i + 1;
        if (k < t.size() && t[k] == "CQ") ++k;
        if (k >= t.size() || !maidenhead(t[k])) continue;
        std::string loc(t[k]);
        for (size_t c = 0; c < loc.size(); ++c)
            loc[c] = static_cast<char>(c < 4 ? (loc[c] >= 'a' && loc[c] <= 'z' ? loc[c] - 32 : loc[c])
                                             : (loc[c] >= 'A' && loc[c] <= 'Z' ? loc[c] + 32 : loc[c]));
        return loc;
    }
    return {};
}

std::array<int, FRAME_SYMBOLS> frame_tones(const Payload& p) {
    std::array<int, FRAME_SYMBOLS> t{};
    std::copy(SYNC.begin(), SYNC.end(), t.begin());
    const auto c = encode(p);
    std::copy(c.begin(), c.end(), t.begin() + SYNC_SYMBOLS);
    return t;
}

std::vector<C> waveform(const std::vector<int>& tones, double fs, double f0_hz) {
    const int nsym = static_cast<int>(tones.size());
    const int nsps = static_cast<int>(std::lround(fs / BAUD));
    if (nsym == 0) return {};
    constexpr double BT = 2.0;
    const double c = PI * std::sqrt(2.0 / std::log(2.0));
    std::vector<double> pulse(static_cast<size_t>(3 * nsps));
    for (int i = 0; i < 3 * nsps; ++i) {
        const double t = (i - 1.5 * nsps) / nsps;
        pulse[static_cast<size_t>(i)] = 0.5 * (std::erf(c * BT * (t + 0.5)) - std::erf(c * BT * (t - 0.5)));
    }
    // The smoothed phase step, a dummy symbol either end like the first and last.
    std::vector<double> dphi(static_cast<size_t>((nsym + 2) * nsps), 0.0);
    const double peak = 2.0 * PI / nsps;
    for (int j = 0; j < nsym; ++j)
        for (int i = 0; i < 3 * nsps; ++i) dphi[static_cast<size_t>(j * nsps + i)] += peak * pulse[static_cast<size_t>(i)] * tones[static_cast<size_t>(j)];
    for (int i = 0; i < 2 * nsps; ++i) {
        dphi[static_cast<size_t>(i)] += peak * tones[0] * pulse[static_cast<size_t>(nsps + i)];
        dphi[static_cast<size_t>(nsym * nsps + i)] += peak * tones[static_cast<size_t>(nsym - 1)] * pulse[static_cast<size_t>(i)];
    }
    std::vector<C> w(static_cast<size_t>(nsym * nsps));
    double phi = 0.0;
    const double carrier = 2.0 * PI * f0_hz / fs;
    for (int k = 0; k < nsym * nsps; ++k) {
        w[static_cast<size_t>(k)] = C(static_cast<float>(std::cos(phi)), static_cast<float>(std::sin(phi)));
        phi = std::fmod(phi + dphi[static_cast<size_t>(nsps + k)] + carrier, 2.0 * PI);
    }
    const int ramp = static_cast<int>(std::lround(nsps / 8.0));
    for (int i = 0; i < ramp; ++i) {
        const float up = static_cast<float>((1.0 - std::cos(2.0 * PI * i / (2.0 * ramp))) / 2.0);
        const float down = static_cast<float>((1.0 + std::cos(2.0 * PI * i / (2.0 * ramp))) / 2.0);
        w[static_cast<size_t>(i)] *= up;
        w[static_cast<size_t>(nsym * nsps - ramp + i)] *= down;
    }
    return w;
}

Unpacked unpack(const Payload& p) {
    Unpacked u;
    if (p[RESERVED_BIT - 1]) return u;
    if (word(p, 1, 32) == 0) return u;
    const uint64_t top30 = word(p, 1, 30);
    const int i2 = static_cast<int>(word(p, 31, 2));
    if (i2 == 3) {
        u.atom.act = Act::Text;
        for (int i = 0; i < 5; ++i) {
            char c = ALPHABET[(top30 >> (6 * (4 - i))) & 63];
            u.text += c == ' ' ? '~' : c;
        }
    } else if (i2 == 2) {
        u.text = render_struct(top30);
        if (u.text.empty()) return u;
        u.trailing_sep = true;
        u.atom.act = Act::Struct;
    } else {
        const int n2 = static_cast<int>(word(p, 29, 2));
        if (i2 == 1 && n2 > 1) return u;
        std::string call;
        if (!unpack28(static_cast<uint32_t>(word(p, 1, 28)), call)) return u;
        const int action = i2 == 0 ? n2 : n2 + 4;
        u.text = std::string(CALL_FORM[action][0]) + call + CALL_FORM[action][1];
        u.trailing_sep = true;
        // Rendered: 0 CQ, 1 CALL, 2 TU_CQ, 3 CALL_TU, 4 CALL_AGN, 5 TU_NOW.
        u.atom.act = static_cast<Act>(action);
        u.atom.call = call;
    }
    u.eom = p[PAYLOAD_BITS - 1];
    u.valid = true;
    return u;
}

std::vector<CallRole> roles(const std::vector<Atom>& atoms, bool complete) {
    std::vector<CallRole> out;
    const size_t n = atoms.size();
    bool de_next = false;  // the call after an S&P "A" or "A TU": its sender's
    for (size_t i = 0; i < n; ++i) {
        const Atom& a = atoms[i];
        const Atom* next = i + 1 < n ? &atoms[i + 1] : nullptr;
        const bool de = de_next;
        de_next = false;
        switch (a.act) {
            case Act::Cq:
            case Act::TuCq:
                out.push_back({i, a.call, Role::Cq});
                break;
            case Act::CallTu:
                // F3's "A TU CQ X CQ", or N1MM's "A TU X": A was worked.
                out.push_back({i, a.call, Role::Worked});
                de_next = next && next->act == Act::Call;
                break;
            case Act::CallAgn:
            case Act::TuNow:
                out.push_back({i, a.call, Role::Worked});
                break;
            case Act::Call:
                if (de) {
                    out.push_back({i, a.call, Role::De});
                } else if (next && next->act == Act::Call) {
                    // N1MM's "his call, my call".
                    out.push_back({i, a.call, Role::Worked});
                    de_next = true;
                } else if (next && next->act == Act::Struct) {
                    out.push_back({i, a.call, Role::Worked});  // F2's "his call, exchange"
                } else if (next || complete) {
                    out.push_back({i, a.call, Role::Heard});  // F4 or F5 (or before text)
                }
                break;
            default:
                break;
        }
    }
    return out;
}

namespace {
void put(Payload& p, uint64_t n32, bool eom) {
    for (int i = 0; i < 32; ++i) p[static_cast<size_t>(i)] = static_cast<uint8_t>((n32 >> (31 - i)) & 1);
    p[32] = 0;
    p[33] = eom;
}
}  // namespace

bool pack_text5(const std::string& five, bool eom, Payload& p) {
    if (five.size() > 5) return false;
    uint64_t top30 = 0;
    for (size_t i = 0; i < 5; ++i) {
        const char c = i < five.size() ? five[i] : ' ';
        const char* at = std::strchr(ALPHABET, c);
        if (!at || !c) return false;
        top30 = 64 * top30 + static_cast<uint64_t>(at - ALPHABET);
    }
    put(p, 4 * top30 + 3, eom);
    return true;
}

bool pack_call(const std::string& rendered, bool eom, Payload& p) {
    for (int action = 0; action < 6; ++action) {
        const std::string pre = CALL_FORM[action][0], post = CALL_FORM[action][1];
        if (rendered.size() <= pre.size() + post.size() || rendered.compare(0, pre.size(), pre) != 0 ||
            rendered.compare(rendered.size() - post.size(), post.size(), post) != 0)
            continue;
        const std::string call = rendered.substr(pre.size(), rendered.size() - pre.size() - post.size());
        uint32_t n28;
        if (call.find(' ') != std::string::npos || !pack28(call, n28)) continue;
        const int i2 = action < 4 ? 0 : 1, n2 = action < 4 ? action : action - 4;
        put(p, (uint64_t{n28} << 4) + 4 * static_cast<uint64_t>(n2) + static_cast<uint64_t>(i2), eom);
        return true;
    }
    return false;
}

bool decode_symbols(const Corr& full, const Corr& half, Payload& out) {
    // Coherent over 1, 2 then 4 symbols; then the half-symbol energies (for
    // a signal whose phase wanders within a symbol), over one.
    for (int L : {1, 2, 4})
        if (rung(L, full, out)) return true;
    return rung(1, half, out);
}

}  // namespace skimmer::jtty
