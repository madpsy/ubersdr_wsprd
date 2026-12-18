// JTTY's protocol (WSJT-X lib/jtty): keyboard-to-keyboard contest exchanges
// in 1.888 s frames, each 13 sync symbols then 46 coded ones, 4-GFSK at
// 31.25 baud, tones 31.25 Hz apart (about 127 Hz wide). A frame carries 34
// source bits (a callsign action, a typed exchange, or five characters) and
// a CRC-12, under a tail-biting K=10 rate-1/2 convolutional code. Here what
// every receiver shares: the code and its list Viterbi decoder
// (jtty_tbcc_list_decoder, jtty_tbcc_decoder), the source grammar
// (jtty_source_codec, unpack_jtty) and what is told from a message's text.
#pragma once

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace skimmer::jtty {

constexpr double BAUD = 31.25;
constexpr int SYNC_SYMBOLS = 13;
constexpr int CODED_SYMBOLS = 46;
constexpr int FRAME_SYMBOLS = SYNC_SYMBOLS + CODED_SYMBOLS;
constexpr double FRAME_S = FRAME_SYMBOLS / BAUD;  // 1.888 s
constexpr int PAYLOAD_BITS = 34;                  // 32 grammar, reserved zero, end of message
constexpr int INFO_BITS = PAYLOAD_BITS + 12;      // and the CRC
// The sync tones.
constexpr std::array<int, SYNC_SYMBOLS> SYNC = {0, 2, 2, 3, 0, 0, 3, 2, 1, 3, 1, 2, 0};

using Payload = std::array<uint8_t, PAYLOAD_BITS>;  // bit 1 first, 0 or 1 each

// The coded tones (0-3) of a frame's 46 symbols for a payload: CRC-12
// appended, then the tail-biting code.
std::array<int, CODED_SYMBOLS> encode(const Payload& p);
// What a frame carries, for telling who sent what: one of the six call
// actions (CQ, CALL, TU_CQ, CALL_TU, CALL_AGN, TU_NOW) with its call, a
// typed exchange, grid or control phrase, or five characters of text; or,
// in a message, frames missed between two.
enum class Act : int8_t { Cq = 0, Call, TuCq, CallTu, CallAgn, TuNow, Struct, Text, Gap };
struct Atom {
    Act act = Act::Text;
    std::string call;  // the call actions' only
};

// A payload's text as a receiver shows it, WSJT-X's rendering (TEXT5's
// spaces as '~'); whether it is a valid source word (if not, the text is
// empty); whether a separator column follows; its end-of-message bit.
struct Unpacked {
    bool valid = false;
    std::string text;
    bool trailing_sep = false;
    bool eom = false;
    Atom atom;
};

// Who each call in a message is, by WSJT-X's own function keys: CQ (its
// sender calling CQ: "CQ X CQ", "TU X CQ", F3's "A TU CQ X CQ"); DE (its
// sender, as N1MM's S&P keys send it: "A X", "A TU X"); Heard (alone, F4's
// my call or F5's his: either); Worked (the other station: "X 599 nnn",
// "TU NOW X", "X AGN?", "X TU"). For each call atom whose role is decided:
// a call alone at the end is decided only once the message is complete.
enum class Role : int8_t { Cq, De, Heard, Worked };
struct CallRole {
    size_t atom;  // its index in the message
    std::string call;
    Role role;
};
std::vector<CallRole> roles(const std::vector<Atom>& atoms, bool complete);
Unpacked unpack(const Payload& p);
// Packs one atom for tests: a TEXT5 (up to five alphabet characters) or a
// call action ("CQ K1ABC CQ", "K1ABC", "TU K1ABC CQ", "K1ABC TU",
// "K1ABC AGN?", "TU NOW K1ABC"). False if it cannot.
bool pack_text5(const std::string& five, bool eom, Payload& p);
bool pack_call(const std::string& rendered, bool eom, Payload& p);

// A Maidenhead locator as a station gives it: AA00 or AA00AA (fields A-R,
// squares 0-9, subsquares A-X, either case); and its centre, degrees north
// and east.
bool maidenhead(std::string_view s);
bool locator_centre(std::string_view s, double& lat, double& lon);
// Great-circle distance, km.
double km_between(double lat1, double lon1, double lat2, double lon2);
// The locator a sender gives after its own call in a message, as a CQ in
// free text does ("CQ IS0UDF JN40SW CQ", "CQ EU1BO KO34") or a typed grid
// after its CQ ("CQ K1ABC CQ FN42"): the token after `call`, or after the
// "CQ" closing it; normalised AA00 or AA00aa. Empty if none.
std::string locator_after(std::string_view text, std::string_view call);

// A frame's 59 tones (sync then coded) for a payload.
std::array<int, FRAME_SYMBOLS> frame_tones(const Payload& p);
// The transmitted signal for these tones (WSJT-X's gen_jttywave): unit
// amplitude, Gaussian-smoothed (BT 2) frequency, tone 0 at f0_hz, sampled at
// fs, the first and last eighth symbol ramped. frame_tones() for one frame.
std::vector<std::complex<float>> waveform(const std::vector<int>& tones, double fs, double f0_hz);

// Decoding 46 symbols' tone correlations (each tone's complex sum over the
// symbol, and over each half-symbol's energy): the payload, if one passes
// the CRC, the reserved bit and is not all zero.
// Each symbol's four tone correlations.
using Corr = std::array<std::array<std::complex<float>, 4>, CODED_SYMBOLS>;
bool decode_symbols(const Corr& full, const Corr& half, Payload& out);

}  // namespace skimmer::jtty
