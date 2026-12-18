// JTTY's list Viterbi in vector lanes (jtty_viterbi.h).
//
// Why the survivors are the scalar decoder's, bit for bit. With every
// energy finite list_decode is 'ordered': its insert() keeps each end
// state's four best candidates by (metric higher, then key lower), a strict
// order since no two candidates of a state share a key, except in a pass's
// first block, where a state's survivors all carry the same key (the pass
// begins anew) and the dedupe keeps the best of them, its rank 0. The best
// four under a strict order do not depend on the order they are met in, so
// lanes may meet them in another, and merge a state's four at once; those
// skipped (a state's whose best is under the fourth) could not have
// entered. Each metric is the scalar's one addition, previous plus branch,
// so the same double; a state's four, in order, stay in metric order down a
// branch (rounding is monotonic), and are put back in key order where the
// addition made metrics equal. An empty place is metric -inf, key
// INT64_MAX: every real candidate (finite metric, key under 2^58) goes
// before it, and one from an empty place or a pruned end (metric -inf, key
// INT64_MAX) never does.
#include "jtty_viterbi.h"

#include <cmath>
#include <cstring>
#include <limits>

#if defined(__AVX2__)
#include <immintrin.h>
#define JTTY_VITERBI_LANES 1
#elif defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#define JTTY_VITERBI_LANES 1
#endif

namespace skimmer::jtty::viterbi {

void (*capture)(int L, const double* e, size_t n) = nullptr;

#if JTTY_VITERBI_LANES

namespace {

constexpr int NU = 9, STATES = 1 << NU, WIDTH = 4, WRAPS = 2;
constexpr int ORIGIN_SHIFT = INFO_BITS, VALID_BIT = INFO_BITS + 11, RESERVED_BIT = 33;
constexpr int64_t EMPTY = std::numeric_limits<int64_t>::max();
constexpr double NINF = -std::numeric_limits<double>::infinity();

#if defined(__AVX2__)
// Four lanes.
struct V {
    static constexpr int N = 4;
    using D = __m256d;
    using K = __m256i;
    using M = __m256d;
    static D set1(double v) { return _mm256_set1_pd(v); }
    static K set1k(int64_t v) { return _mm256_set1_epi64x(v); }
    static K loadk(const uint64_t* p) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)); }
    static D gather(const double* e, const int* idx) {
        return _mm256_setr_pd(e[idx[0]], e[idx[1]], e[idx[2]], e[idx[3]]);
    }
    static D add(D a, D b) { return _mm256_add_pd(a, b); }
    static M gt(D a, D b) { return _mm256_cmp_pd(a, b, _CMP_GT_OQ); }
    static M eq(D a, D b) { return _mm256_cmp_pd(a, b, _CMP_EQ_OQ); }
    static M lt(D a, D b) { return _mm256_cmp_pd(a, b, _CMP_LT_OQ); }
    static M gtk(K a, K b) { return _mm256_castsi256_pd(_mm256_cmpgt_epi64(a, b)); }
    static M and_(M a, M b) { return _mm256_and_pd(a, b); }
    static M or_(M a, M b) { return _mm256_or_pd(a, b); }
    static K ork(K a, K b) { return _mm256_or_si256(a, b); }
    static K andk(K a, K b) { return _mm256_and_si256(a, b); }
    static M nonzero(K a) {  // lanes where a != 0
        return _mm256_xor_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(a, _mm256_setzero_si256())),
                             _mm256_castsi256_pd(_mm256_set1_epi64x(-1)));
    }
    static M none() { return _mm256_setzero_pd(); }
    static bool all(M m) { return _mm256_movemask_pd(m) == 0xF; }
    static bool any(M m) { return _mm256_movemask_pd(m) != 0; }
    static D blend(D a, D b, M m) { return _mm256_blendv_pd(a, b, m); }  // m ? b : a
    static K blendk(K a, K b, M m) {
        return _mm256_castpd_si256(_mm256_blendv_pd(_mm256_castsi256_pd(a), _mm256_castsi256_pd(b), m));
    }
    static void store(double* p, D v) { _mm256_storeu_pd(p, v); }
    static void storek(int64_t* p, K v) { _mm256_storeu_si256(reinterpret_cast<__m256i*>(p), v); }
    // Two groups of two ends: [p0, p0, p1, p1], and ids [i0, i1, i0, i1].
    static D dup2(const double* p) { return _mm256_permute4x64_pd(_mm256_castpd128_pd256(_mm_loadu_pd(p)), 0x50); }
    static K dup2k(const int64_t* p) {
        return _mm256_permute4x64_epi64(_mm256_castsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p))),
                                        0x50);
    }
    static K pairk(const uint64_t* p) {
        return _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p)));
    }
};
#else
// Two lanes, NEON.
struct V {
    static constexpr int N = 2;
    using D = float64x2_t;
    using K = int64x2_t;
    using M = uint64x2_t;
    static D set1(double v) { return vdupq_n_f64(v); }
    static K set1k(int64_t v) { return vdupq_n_s64(v); }
    static K loadk(const uint64_t* p) { return vreinterpretq_s64_u64(vld1q_u64(p)); }
    static D gather(const double* e, const int* idx) { return vcombine_f64(vld1_f64(e + idx[0]), vld1_f64(e + idx[1])); }
    static D add(D a, D b) { return vaddq_f64(a, b); }
    static M gt(D a, D b) { return vcgtq_f64(a, b); }
    static M eq(D a, D b) { return vceqq_f64(a, b); }
    static M lt(D a, D b) { return vcltq_f64(a, b); }
    static M gtk(K a, K b) { return vcgtq_s64(a, b); }
    static M and_(M a, M b) { return vandq_u64(a, b); }
    static M or_(M a, M b) { return vorrq_u64(a, b); }
    static K ork(K a, K b) { return vorrq_s64(a, b); }
    static K andk(K a, K b) { return vandq_s64(a, b); }
    static M nonzero(K a) { return vtstq_s64(a, a); }
    static M none() { return vdupq_n_u64(0); }
    static bool all(M m) { return vminvq_u32(vreinterpretq_u32_u64(m)) != 0; }
    static bool any(M m) { return vmaxvq_u32(vreinterpretq_u32_u64(m)) != 0; }
    static D blend(D a, D b, M m) { return vbslq_f64(m, b, a); }
    static K blendk(K a, K b, M m) { return vbslq_s64(m, b, a); }
    static void store(double* p, D v) { vst1q_f64(p, v); }
    static void storek(int64_t* p, K v) { vst1q_s64(p, v); }
    // (Two lanes never pair groups.)
    static D dup2(const double*) { return vdupq_n_f64(0.0); }
    static K dup2k(const int64_t*) { return vdupq_n_s64(0); }
    static K pairk(const uint64_t* p) { return loadk(p); }
};
#endif

// The branch's tone word: what the plan's seq holds less the block's
// first energy, for blocks of one and two bits (as jtty.cpp's transition).
int tone_word(int state, int w, int n) {
    int tw = 0;
    for (int o = 0; o < n; ++o) {
        const uint32_t reg = ((static_cast<uint32_t>(state) << 1) | static_cast<uint32_t>((w >> (n - 1 - o)) & 1)) & 0x3FF;
        const int b0 = __builtin_popcount(reg & 01167) & 1, b1 = __builtin_popcount(reg & 01545) & 1;
        tw = 4 * tw + 2 * b0 + (b0 ^ b1);
        state = static_cast<int>(reg & (STATES - 1));
    }
    return tw;
}

#if defined(__AVX2__)
// The branch energies of blocks of one and two bits picked from the
// block's 4 or 16 by permutes, not gathers: each lane's two halves the
// double's two floats (2t, 2t + 1, of four doubles), and of 16, bit 2 of
// the word in bit 62, bit 3 in bit 63 (the halves picked by blends).
struct Perms {
    alignas(32) int32_t one[STATES / 2][8];  // even state s: (s, 0) (s, 1) (s + 1, 0) (s + 1, 1)
    alignas(32) int32_t two[STATES][8];      // state s: words 0-3
    Perms() {
        for (int s = 0; s < STATES; s += 2)
            for (int l = 0; l < 4; ++l) {
                const int t = tone_word(s + l / 2, l % 2, 1);
                one[s / 2][2 * l] = 2 * t;
                one[s / 2][2 * l + 1] = 2 * t + 1;
            }
        for (int s = 0; s < STATES; ++s)
            for (int w = 0; w < 4; ++w) {
                const int t = tone_word(s, w, 2);
                two[s][2 * w] = 2 * (t & 3);
                two[s][2 * w + 1] = static_cast<int32_t>(static_cast<uint32_t>(2 * (t & 3) + 1) | (uint32_t((t >> 3) & 1) << 31) |
                                                         (uint32_t((t >> 2) & 1) << 30));
            }
    }
};
const Perms& perms() {
    static const Perms p;
    return p;
}
inline __m256d permute(__m256d v, __m256i c) {
    return _mm256_castps_pd(_mm256_permutevar8x32_ps(_mm256_castpd_ps(v), c));
}
#endif

// A place in a state's list, lanes apart.
struct Place {
    V::D m;
    V::K k;
};

// Whether a goes before b: metric higher, or the same and key lower.
inline V::M before(const Place& a, const Place& b) {
    return V::or_(V::gt(a.m, b.m), V::and_(V::eq(a.m, b.m), V::gtk(b.k, a.k)));
}
inline Place pick(const Place& a, const Place& b, V::M take_b) {
    return {V::blend(a.m, b.m, take_b), V::blendk(a.k, b.k, take_b)};
}
inline void exchange(Place& x, Place& y) {
    const V::M swap = before(y, x);
    const Place hi = pick(x, y, swap), lo = pick(y, x, swap);
    x = hi;
    y = lo;
}
// A state's survivors down a branch are in metric order, but where adding
// the branch made two metrics equal their keys may not be: put them in
// order (sentinels tie too, harmlessly).
inline void order(Place* a) {
    const V::M tie = V::or_(V::or_(V::eq(a[0].m, a[1].m), V::eq(a[1].m, a[2].m)), V::eq(a[2].m, a[3].m));
    if (!V::any(tie)) return;
    exchange(a[0], a[1]);
    exchange(a[2], a[3]);
    exchange(a[0], a[2]);
    exchange(a[1], a[3]);
    exchange(a[1], a[2]);
}
// The best four of two lists of four, each best first: s, then a reversed,
// is bitonic; the better of each pair holds the best four, bitonic, sorted
// by two more steps.
inline void merge(Place* s, const Place* a) {
    for (int i = 0; i < WIDTH; ++i) s[i] = pick(s[i], a[WIDTH - 1 - i], before(a[WIDTH - 1 - i], s[i]));
    exchange(s[0], s[2]);
    exchange(s[1], s[3]);
    exchange(s[0], s[1]);
    exchange(s[2], s[3]);
}

// One block: pm/pk the survivors before it, cm/ck after, [rank][state].
// Ends g * W + w (w < W) all come from states g + j * (STATES / W): lanes
// are consecutive ends, of one group or (PAIRS: W = 2, four lanes) two.
// Branch energies by gathers, or (AVX2) by permutes: PICK 4 (blocks of one
// bit, PAIRS) or 16 (of two).
template <bool PAIRS, int PICK>
void block(const Trellis& T, int b, const double* e, bool first, const double* pm, const int64_t* pk, double* cm,
           int64_t* ck) {
    const int n = T.len[b], W = 1 << n, stride = STATES / W, L = T.L;
    const bool prune = T.start[b] < RESERVED_BIT && T.start[b] + n >= RESERVED_BIT;
    const auto reserved = static_cast<int64_t>(uint64_t{1} << (INFO_BITS - RESERVED_BIT));
    const uint64_t* identity = T.identity + (static_cast<size_t>(b) << L);
    const Place none{V::set1(NINF), V::set1k(EMPTY)};
#if defined(__AVX2__)
    const double* eb = e + T.energy_off[b];
    const __m256d e4 = _mm256_loadu_pd(eb);
    // Blocks of one bit have 4 energies only: the rest are read for PICK 16.
    __m256d e16[4] = {e4, e4, e4, e4};
    if constexpr (PICK == 16)
        for (int i = 1; i < 4; ++i) e16[i] = _mm256_loadu_pd(eb + 4 * i);
    const Perms& pt = perms();
    (void)e16;
    (void)pt;
#endif
    for (int w0 = 0; w0 < W; w0 += PAIRS ? W : V::N) {
        // A pruned end (its word sets the reserved bit) takes nothing.
        V::K ids = PAIRS ? V::pairk(identity) : V::loadk(identity + w0);
        const V::M kill = prune ? V::nonzero(V::andk(ids, V::set1k(reserved))) : V::none();
        ids = V::blendk(ids, V::set1k(EMPTY), kill);
        for (int g = 0; g < stride; g += PAIRS ? 2 : 1) {
            Place sel[WIDTH], a[WIDTH];
            for (int j = 0; j < W; ++j) {
                const int st = g + j * stride;
                V::D bm;
#if defined(__AVX2__)
                if (PICK == 4) {
                    bm = permute(e4, _mm256_load_si256(reinterpret_cast<const __m256i*>(pt.one[st / 2])));
                } else if (PICK == 16) {
                    const __m256i c = _mm256_load_si256(reinterpret_cast<const __m256i*>(pt.two[st]));
                    const __m256d bit2 = _mm256_castsi256_pd(_mm256_slli_epi64(c, 1));
                    bm = _mm256_blendv_pd(_mm256_blendv_pd(permute(e16[0], c), permute(e16[1], c), bit2),
                                          _mm256_blendv_pd(permute(e16[2], c), permute(e16[3], c), bit2),
                                          _mm256_castsi256_pd(c));
                } else
#endif
                    bm = V::gather(e, T.seq + ((static_cast<size_t>(b) * STATES + st) << L) + w0);
                bm = V::blend(bm, V::set1(NINF), kill);
                // This state's survivors down this branch, best first (in a
                // pass's first block only its best: they share a key).
                for (int r = 0; r < WIDTH; ++r) {
                    if (first && r > 0) {
                        a[r] = none;
                        continue;
                    }
                    const V::D m = PAIRS ? V::dup2(pm + r * STATES + st) : V::set1(pm[r * STATES + st]);
                    const V::K k = PAIRS ? V::dup2k(pk + r * STATES + st) : V::set1k(pk[r * STATES + st]);
                    a[r] = {V::add(m, bm), V::ork(k, ids)};
                }
                if (j == 0) {
                    if (!first) order(a);
                    for (int r = 0; r < WIDTH; ++r) sel[r] = a[r];
                    continue;
                }
                // None can enter where even the best is under the fourth.
                if (V::all(V::or_(V::lt(a[0].m, sel[WIDTH - 1].m), kill))) continue;
                if (!first) order(a);
                merge(sel, a);
            }
            const int end = g * W + w0;
            for (int r = 0; r < WIDTH; ++r) {
                V::store(cm + r * STATES + end, sel[r].m);
                V::storek(ck + r * STATES + end, sel[r].k);
            }
        }
    }
}

// The survivors as list_decode keeps them.
void survivors(const double* m, const int64_t* k, double* metric, uint64_t* key, size_t stride) {
    for (int st = 0; st < STATES; ++st)
        for (int r = 0; r < WIDTH; ++r) {
            const int64_t kk = k[r * STATES + st];
            const size_t at = (static_cast<size_t>(st) * WIDTH + r) * stride;
            const double mm = kk == EMPTY ? -1e300 : m[r * STATES + st];
            const uint64_t kv = kk == EMPTY ? 0 : static_cast<uint64_t>(kk);
            std::memcpy(reinterpret_cast<char*>(metric) + at, &mm, sizeof mm);
            std::memcpy(reinterpret_cast<char*>(key) + at, &kv, sizeof kv);
        }
}

}  // namespace

bool vectorised() { return true; }

void walk(const Trellis& T, const double* e, double* metric, uint64_t* key, size_t stride, AfterBlock after) {
    if (capture) {
        const int last = T.blocks - 1;
        capture(T.L, e, static_cast<size_t>(T.energy_off[last] + (1 << (2 * T.len[last]))));
    }
    alignas(64) thread_local double m[2][WIDTH * STATES];
    alignas(64) thread_local int64_t k[2][WIDTH * STATES];
    int at = 0;
    for (int i = 0; i < WIDTH * STATES; ++i) {
        m[0][i] = NINF;
        k[0][i] = EMPTY;
    }
    for (int st = 0; st < STATES; ++st) {
        m[0][st] = 0.0;
        k[0][st] = 0;  // its key is set as the pass begins
    }
    for (int wrap = 0; wrap < WRAPS; ++wrap) {
        // Each pass begins anew: origins the states the paths are in, no bits.
        for (int r = 0; r < WIDTH; ++r)
            for (int st = 0; st < STATES; ++st) {
                int64_t& kk = k[at][r * STATES + st];
                if (kk != EMPTY) kk = static_cast<int64_t>((uint64_t{1} << VALID_BIT) | (uint64_t(st) << ORIGIN_SHIFT));
            }
        for (int b = 0; b < T.blocks; ++b) {
#if defined(__AVX2__)
            if (T.len[b] == 1)
                block<true, 4>(T, b, e, b == 0, m[at], k[at], m[at ^ 1], k[at ^ 1]);
            else if (T.len[b] == 2)
                block<false, 16>(T, b, e, b == 0, m[at], k[at], m[at ^ 1], k[at ^ 1]);
            else
#endif
                block<false, 0>(T, b, e, b == 0, m[at], k[at], m[at ^ 1], k[at ^ 1]);
            at ^= 1;
            if (after) {
                survivors(m[at], k[at], metric, key, stride);
                after(T.L, wrap, b, metric, key, stride);
            }
        }
    }
    survivors(m[at], k[at], metric, key, stride);
}

#else

bool vectorised() { return false; }
void walk(const Trellis&, const double*, double*, uint64_t*, size_t, AfterBlock) {}

#endif

}  // namespace skimmer::jtty::viterbi
