// JTTY's list Viterbi (jtty.cpp's list_decode) in vector lanes: a block's
// end states that share their predecessors side by side (AVX2 or NEON).
// Only when every branch metric is finite: then a state's four survivors
// are the best four of its candidates by metric, ties by key (lower
// first), each key once, whatever order they are looked at in; and each
// candidate's metric is the one addition the scalar decoder makes, so
// every survivor is the scalar one, bit for bit.
#pragma once

#include <cstddef>
#include <cstdint>

#include "jtty_codec.h"

namespace skimmer::jtty::viterbi {

// Whether this build has a vector path (else jtty.cpp walks it as before).
bool vectorised();

// A rung's plan, as jtty.cpp's Plan holds it.
struct Trellis {
    int L, blocks;
    const int* start;            // [block]
    const int* len;              // [block]
    const int* energy_off;       // [block]: its first energy
    const int* seq;              // [block][state][word]: index into the energies
    const uint64_t* identity;    // [block][word]
};

// Both passes round the circle from no bits; the final survivors out as
// list_decode keeps them, [state][rank] (slots stride bytes apart): metric
// and key, an empty one key 0 (metric -1e300). after, if given, sees them so
// after each block (JTTY_TRACE's seam).
using AfterBlock = void (*)(int L, int wrap, int block, const double* metric, const uint64_t* key, size_t stride);
void walk(const Trellis& T, const double* e, double* metric, uint64_t* key, size_t stride, AfterBlock after = nullptr);

// For tests: if set, called with each walk's rung and energies.
extern void (*capture)(int L, const double* e, size_t n);

}  // namespace skimmer::jtty::viterbi
