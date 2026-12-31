// jt9 -s KEY: our jt9 as a back end over shared memory, as WSJT-X 2.7.0's
// jt9 runs under WSJT-X and under jt9-decode (lib/jt9a.f90 at v2.7.0, the
// classic protocol: ipc[1] 1 to decode, 999 to quit, ipc[2] 1 to go on;
// not 567ad29ce's generation-bound one). FT8, FT4 and FT2, by the same
// decoders as jt9's file mode (ft8.h, ft4.h, ft2.h), their parameters read
// from the memory's params as decoder.f90 reads them; the memory is Qt 5's
// QSharedMemory (qt_shm.h: System V on Linux, named objects on Windows),
// laid out as jt9_commons.h has it. What it prints is what jt9 prints: each
// decode's line and <DecodeFinished>, and decoded.txt in the temp dir.
//
// A request this jt9 cannot decode as jt9 would (another mode, FT8's
// multithreaded decoder, its Fox or SuperFox mode, an EME delay) is said
// once on err and answered with no decodes, so the caller is never left
// waiting.
#pragma once

#include <memory>
#include <ostream>
#include <string>

#include "ft8_nn.h"

namespace jt9_shm {

struct Options {
    std::string key;       // -s
    std::string temp_dir;  // -t: decoded.txt's
    bool fast_subtract = false;  // ours, --fast-subtract: not in the memory's params, so taken from the command line
    std::shared_ptr<ft8::NnMetric> nn;  // ours, --nn MODEL (FT8): likewise from the command line; null: none
    int nn_level = 1;                   // ours, --nn-level N (1 or 2)
    bool band = false;                  // ours, --shm-band: an int32 band number follows the layout (FT8's a7, below)
    std::string program = "jt9";
};

// Options::band: a caller that decodes several bands in turn with one jt9 says
// which each request is from, in an int32 after dec_data_t (memory of
// sizeof(dec_data_t) + 4 or more; set with the params, under the lock), and
// its period's start as HHMMSS in nutc. FT8's a7 then has a history for each
// band (ft8.h's set_band). Read at each FT8 request with ndiskdat set and
// nagain not; the others (live decodes, a decode again) go to the band decoded
// last.
//
// Attaches to the memory and decodes each request until told to quit (0).
// The memory not there: said, and abort() as jt9a's "call abort". Memory
// smaller than jt9_commons.h's layout: said, status 2.
int run(const Options& o, const std::string& cwd, std::ostream& out, std::ostream& err);

}  // namespace jt9_shm
