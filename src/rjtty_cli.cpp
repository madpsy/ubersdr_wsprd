// rjtty's command line (lib/jtty/rjtty.f90, WSJT-X 3.3.0-beta13), its
// output byte for byte; and rjtty -0, the streaming mode (ours): the
// receive context (jtty_receive_context.f90) on 12 kHz PCM, one NDJSON line
// per message update.
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

#include "rjtty.h"

namespace rjtty {

namespace {

// where WSJT-X 3.3.0-beta13 was built for the reference (scripts/rjtty-oracle.sh)
constexpr const char* SOURCE = "/src/lib/jtty/rjtty.f90";
constexpr int NMAX = 180 * 12000;

struct Fail {
    int line;
    std::string unit;  // " (unit = 10)" and the like, or empty
    std::string message;
};

// getarg into character*8, then list-directed read of one value: the token
// up to the first blank, comma or slash.
std::string token(const std::string& arg) {
    std::string a = arg.substr(0, 8);
    size_t i = a.find_first_not_of(' ');
    if (i == std::string::npos) return {};
    size_t j = a.find_first_of(" ,/", i);
    return a.substr(i, j == std::string::npos ? std::string::npos : j - i);
}

float read_real(const std::string& arg, int line) {
    std::string t = token(arg);
    if (t.empty()) throw Fail{line, "", "End of file"};
    for (char& c : t)
        if (c == 'd' || c == 'D' || c == 'q' || c == 'Q') c = 'e';
    char* end = nullptr;
    errno = 0;
    const float v = std::strtof(t.c_str(), &end);
    if (end == t.c_str() || *end != '\0' || t.find_first_of("xXpPnN") != std::string::npos)
        throw Fail{line, "", "Bad real number in item 1 of list input"};
    return v;
}

int read_int(const std::string& arg, int line) {
    const std::string t = token(arg);
    if (t.empty()) throw Fail{line, "", "End of file"};
    size_t i = 0;
    if (t[0] == '+' || t[0] == '-') i = 1;
    if (i >= t.size() || t.find_first_not_of("0123456789", i) != std::string::npos)
        throw Fail{line, "", "Bad integer for item 1 in list input"};
    errno = 0;
    const long v = std::strtol(t.c_str(), nullptr, 10);
    if (errno == ERANGE || v > 2147483647L || v < -2147483647L - 1)
        throw Fail{line, "", "Integer overflow while reading item 1"};
    return static_cast<int>(v);
}

// One WAV file as rjtty reads it: a 44-byte header (its data size at byte
// 40), then min(ndata/2, NMAX) samples.
std::vector<int16_t> read_wav(const std::string& fname) {
    std::FILE* f = std::fopen(fname.c_str(), "rb");
    if (!f) throw Fail{57, " (unit = 10)", "Cannot open file '" + fname + "': " + std::strerror(errno)};
    const std::string where = " (unit = 10, file = '" + fname + "')";
    unsigned char h[44];
    if (std::fread(h, 1, 44, f) != 44) {
        std::fclose(f);
        throw Fail{58, where, "End of file"};
    }
    const int32_t ndata = static_cast<int32_t>(static_cast<uint32_t>(h[40]) | static_cast<uint32_t>(h[41]) << 8 |
                                               static_cast<uint32_t>(h[42]) << 16 | static_cast<uint32_t>(h[43]) << 24);
    const int nwave = std::min(ndata / 2, NMAX);
    std::vector<int16_t> iwave(static_cast<size_t>(std::max(nwave, 0)));
    if (nwave > 0) {
        std::vector<unsigned char> b(static_cast<size_t>(nwave) * 2);
        const size_t got = std::fread(b.data(), 1, b.size(), f);
        if (got != b.size()) {
            std::fclose(f);
            throw Fail{60, where, "End of file"};
        }
        for (int i = 0; i < nwave; ++i)
            iwave[static_cast<size_t>(i)] =
                static_cast<int16_t>(static_cast<uint16_t>(b[2 * static_cast<size_t>(i)] | b[2 * static_cast<size_t>(i) + 1] << 8));
    }
    std::fclose(f);
    return iwave;
}

int classic(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    const int nargs = static_cast<int>(args.size());
    if (nargs < 6) {
        out << " Usage:    rjtty smin ndebug nsps  f0  ftol  fname [...]\n"
               " Examples: rjtty  4.6   0    384  1500  50  000000_000001.wav\n"
               "           rjtty  4.6   1    240  1500  50  *.wav\n"
               " nsps choices are: 240, 320, 384, 480 samples/symbol\n";
        return 0;
    }
    Receiver rx([&out](const std::string& line) { out << line << '\n'; });
    try {
        const float smin = read_real(args[0], 38);
        const int ndebug = read_int(args[1], 40);
        const int nsps = read_int(args[2], 42);
        if (nsps != 240 && nsps != 320 && nsps != 384 && nsps != 480)
            out << " nsps choices are: 240, 320, 384, 480 samples/symbol\n";
        const float f0 = read_real(args[3], 47);
        const float ftol = read_real(args[4], 49);
        const int nfa = 200, nfb = 2800;
        const int nframe = 59 * nsps;
        const int nchunk = nframe + nframe / 4;
        for (int ifile = 1; ifile <= nargs - 5; ++ifile) {
            const std::string fname = args[static_cast<size_t>(ifile + 4)];
            const std::vector<int16_t> iwave = read_wav(fname);
            const int nwave = static_cast<int>(iwave.size());
            if (ndebug > 0) {
                const int n = static_cast<int>(fname.size());
                out << (n >= 17 ? fname.substr(static_cast<size_t>(n - 17)) : fname) << '\n';
            }
            rx.clear_ndecodes();
            int istart = 1;
            while (istart + nchunk - 1 <= nwave) {
                rx.mdecode_step(iwave.data(), nwave, istart, 1, nchunk, nsps, ndebug, nfa, nfb, f0, ftol, smin);
                rx.discard_pending_updates();
                istart += nframe / 4;
            }
        }
    } catch (const Fail& f) {
        out.flush();
        err << "At line " << f.line << " of file " << SOURCE << f.unit << "\nFortran runtime error: " << f.message
            << "\n\nError termination.\n";
        return 2;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// rjtty -0 nsps nfa nfb f0 ftol [file.wav ...]: each file one reception (its
// samples after a 44-byte header); with no file (or "-"), 16-bit mono PCM at
// 12 kHz on standard input (a WAV header at its start skipped), decoded as
// it comes. One line per update:
//   {"id":1,"freq":1507.6,"start":3.137,"latest":5.024,"snr":-2,"state":"growing","text":"RAN ALL NI"}
// start and latest: seconds from the reception's first sample; state
// growing, complete, expired or ended (the reception ended with the message
// unfinished). Updates are printed after every quarter frame decoded, so
// the lines do not depend on how the input arrives.

void print_updates(Receiver& rx, std::ostream& out) {
    static const char* const STATE[] = {"growing", "complete", "expired", "ended"};
    for (const Update& u : rx.take_updates()) {
        std::string text;
        for (char c : u.text) {
            if (c == '"' || c == '\\') text += '\\';
            text += c;
        }
        char head[200];
        std::snprintf(head, sizeof head, "{\"id\":%lld,\"freq\":%.1f,\"start\":%.3f,\"latest\":%.3f,\"snr\":%ld,\"state\":\"%s\",\"text\":\"",
                      static_cast<long long>(u.message_id), static_cast<double>(u.f1), u.start_tsync, u.latest_tsync,
                      std::lround(u.snr), STATE[u.terminal >= 0 && u.terminal <= 3 ? u.terminal : 3]);
        out << head << text << "\"}\n";
    }
    out.flush();
}

struct Stream {
    Receiver& rx;
    std::ostream& out;
    int nfa, nfb;
    float f0, ftol;
    std::vector<int16_t> held;
    int64_t first_held = 0;

    void feed(const int16_t* s, size_t n) {
        held.insert(held.end(), s, s + n);
        int steps;
        do {
            steps = rx.rx_process(held.data(), first_held, static_cast<int>(held.size()), nfa, nfb, f0, ftol, 4.6f, -1, 1);
            print_updates(rx, out);
        } while (steps > 0);
        const int64_t required = rx.rx_next_required_sample();
        if (required > first_held) {
            const size_t drop = static_cast<size_t>(std::min<int64_t>(required - first_held, static_cast<int64_t>(held.size())));
            held.erase(held.begin(), held.begin() + static_cast<long>(drop));
            first_held += static_cast<int64_t>(drop);
        }
    }
};

int streaming(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    if (args.size() < 5) {
        err << "usage: rjtty -0 nsps nfa nfb f0 ftol [file.wav ...]\n"
               "  12 kHz 16-bit mono PCM on standard input (or each file, after its 44-byte header) decoded\n"
               "  as it comes; one JSON line per message update on standard output.\n"
               "  nsps 240, 320, 384 or 480 (384: 31.25 baud); nfa-nfb the audio searched (200 2800);\n"
               "  f0 +- ftol the QSO window searched first (1500 50).\n";
        return 2;
    }
    int nsps, nfa, nfb;
    float f0, ftol;
    try {
        nsps = read_int(args[0], 0);
        nfa = read_int(args[1], 0);
        nfb = read_int(args[2], 0);
        f0 = read_real(args[3], 0);
        ftol = read_real(args[4], 0);
    } catch (const Fail& f) {
        err << "rjtty: " << f.message << "\n";
        return 2;
    }
    if (nsps != 240 && nsps != 320 && nsps != 384 && nsps != 480) {
        err << "rjtty: nsps choices are: 240, 320, 384, 480 samples/symbol\n";
        return 2;
    }
    Receiver rx;
    std::vector<std::string> files(args.begin() + 5, args.end());
    if (files.empty()) files.push_back("-");
    int64_t reception = 0;
    for (const std::string& name : files) {
        std::FILE* f = name == "-" ? stdin : std::fopen(name.c_str(), "rb");
        if (!f) {
            err << "rjtty: cannot open " << name << ": " << std::strerror(errno) << "\n";
            return 1;
        }
        rx.rx_begin(++reception, 0, 0, nsps);
        Stream st{rx, out, nfa, nfb, f0, ftol, {}, 0};
        std::vector<unsigned char> buf(65536);
        std::vector<int16_t> s;
        bool first = true;
        unsigned char odd = 0;
        bool have_odd = false;
        for (;;) {
            size_t got = std::fread(buf.data(), 1, buf.size(), f);
            if (got == 0) break;
            size_t at = 0;
            if (first) {
                first = false;
                // a file's header always; standard input's when it is one
                if (name != "-" || (got >= 4 && std::memcmp(buf.data(), "RIFF", 4) == 0)) {
                    while (got < 44) {
                        const size_t more = std::fread(buf.data() + got, 1, 44 - got, f);
                        if (more == 0) break;
                        got += more;
                    }
                    at = std::min<size_t>(44, got);
                }
            }
            s.clear();
            if (have_odd && at < got) {
                s.push_back(static_cast<int16_t>(static_cast<uint16_t>(odd | buf[at] << 8)));
                ++at;
                have_odd = false;
            }
            for (; at + 1 < got; at += 2) s.push_back(static_cast<int16_t>(static_cast<uint16_t>(buf[at] | buf[at + 1] << 8)));
            if (at < got) {
                odd = buf[at];
                have_odd = true;
            }
            if (!s.empty()) st.feed(s.data(), s.size());
        }
        if (f != stdin) std::fclose(f);
        rx.rx_end(RECEPTION_ENDED);
        print_updates(rx, out);
    }
    return 0;
}

}  // namespace

int rjtty_main(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    if (!args.empty() && args[0] == "-0") return streaming(std::vector<std::string>(args.begin() + 1, args.end()), out, err);
    return classic(args, out, err);
}

}  // namespace rjtty
