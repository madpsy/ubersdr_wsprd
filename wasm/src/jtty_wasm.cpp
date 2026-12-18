// The JTTY receiver for JavaScript (embind): one JttyDecoder is WSJT-X
// 3.3.0-beta13's receive context (rjtty.h) on one stream of 12 kHz audio,
// decoded a quarter frame (0.47 s at 31.25 baud) at a time as the samples
// come, each message's updates handed out as it grows, completes, expires
// or the reception ends: what rjtty -0 prints, line for line.
//
// Samples: an Int16Array (a .wav's) or a Float32Array (-1..1).
#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

#include "rjtty.h"

using emscripten::val;

namespace {

const char* const STATES[] = {"growing", "complete", "expired", "ended"};

class JttyDecoder {
public:
    // options: nsps (240, 320, 384 or 480: samples a symbol, default 384),
    // nfa and nfb (the audio searched, Hz, default 200 and 2800), f0 and
    // ftol (the window channel 0 searches first, default 1500 +- 50).
    JttyDecoder() : JttyDecoder(val::undefined()) {}
    explicit JttyDecoder(const val& options) {
        auto has = [&](const char* k) {
            return !options.isUndefined() && !options.isNull() && options.hasOwnProperty(k) && !options[k].isUndefined();
        };
        if (has("nsps")) nsps_ = options["nsps"].as<int>();
        if (has("nfa")) nfa_ = options["nfa"].as<int>();
        if (has("nfb")) nfb_ = options["nfb"].as<int>();
        if (has("f0")) f0_ = options["f0"].as<float>();
        if (has("ftol")) ftol_ = options["ftol"].as<float>();
        if (!rx_.rx_begin(++reception_, 0, 0, nsps_))
            throw std::runtime_error("nsps choices are: 240, 320, 384, 480 samples/symbol");
    }

    // The next samples: the updates they made, oldest first.
    val push(const val& samples) {
        if (samples["constructor"]["name"].as<std::string>() == "Int16Array") {
            const std::vector<int16_t> s = emscripten::convertJSArrayToNumberVector<int16_t>(samples);
            held_.insert(held_.end(), s.begin(), s.end());
        } else {
            const std::vector<float> s = emscripten::convertJSArrayToNumberVector<float>(samples);
            for (float v : s) held_.push_back(static_cast<int16_t>(std::lround(std::clamp(v * 32767.0f, -32767.0f, 32767.0f))));
        }
        val out = val::array();
        for (;;) {
            const int done = rx_.rx_process(held_.data(), first_, static_cast<int>(held_.size()), nfa_, nfb_, f0_, ftol_, 4.6f, -1, 1);
            take(out);
            if (done <= 0) break;
        }
        const int64_t need = rx_.rx_next_required_sample();
        if (need > first_) {
            const auto drop = static_cast<size_t>(std::min<int64_t>(need - first_, static_cast<int64_t>(held_.size())));
            held_.erase(held_.begin(), held_.begin() + static_cast<std::ptrdiff_t>(drop));
            first_ += static_cast<int64_t>(drop);
        }
        return out;
    }

    // The reception ended: every unfinished message's last update ("ended").
    // The decoder then starts a new reception, its time from 0 again.
    val end() {
        rx_.rx_end(rjtty::RECEPTION_ENDED);
        val out = val::array();
        take(out);
        held_.clear();
        first_ = 0;
        rx_.rx_begin(++reception_, 0, 0, nsps_);
        return out;
    }

private:
    static double printed(const char* format, double v) {
        char b[64];
        std::snprintf(b, sizeof b, format, v);
        return std::strtod(b, nullptr);
    }
    void take(val& out) {
        for (const rjtty::Update& u : rx_.take_updates()) {
            val o = val::object();
            o.set("id", static_cast<double>(u.message_id));
            // rounded as rjtty -0 prints them (printf's %.1f and %.3f)
            o.set("freq", printed("%.1f", static_cast<double>(u.f1)));
            o.set("start", printed("%.3f", u.start_tsync));
            o.set("latest", printed("%.3f", u.latest_tsync));
            o.set("snr", static_cast<int>(std::lround(u.snr)));
            o.set("state", std::string(STATES[u.terminal >= 0 && u.terminal <= 3 ? u.terminal : 3]));
            o.set("text", u.text);
            out.call<void>("push", o);
        }
    }

    rjtty::Receiver rx_;
    int nsps_ = 384, nfa_ = 200, nfb_ = 2800;
    float f0_ = 1500.0f, ftol_ = 50.0f;
    int64_t reception_ = 0, first_ = 0;
    std::vector<int16_t> held_;
};

}  // namespace

EMSCRIPTEN_BINDINGS(jtty) {
    emscripten::class_<JttyDecoder>("JttyDecoder")
        .constructor<>()
        .constructor<val>()
        .function("push", &JttyDecoder::push)
        .function("end", &JttyDecoder::end);
}
