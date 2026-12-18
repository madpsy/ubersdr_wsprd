// rjtty: WSJT-X's rjtty (lib/jtty/rjtty.f90) on WAV files, its command line
// and output as WSJT-X 3.3.0-beta13's; rjtty -0 decodes 12 kHz PCM as it
// comes (rjtty.h).
#include <iostream>
#include <string>
#include <vector>

#include "rjtty.h"

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    const std::vector<std::string> args(argv + 1, argv + argc);
    const int status = rjtty::rjtty_main(args, std::cout, std::cerr);
    std::cout.flush();
    std::cerr.flush();
    return status;
}
