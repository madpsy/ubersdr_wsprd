# ubersdr-jtty-wasm

WSJT-X's JTTY receiver (WSJT-X 3.3.0-beta13's `lib/jtty`: `rjtty`, and its
streaming receive context) in WebAssembly, for browsers, Web Workers and
Node 18+. JTTY is WSJT-X's keyboard-to-keyboard mode: 4-GFSK frames of five
characters or a call, sent one after another into running messages.

Its decodes are WSJT-X's own, byte for byte: on every one of the test cases
WSJT-X's `rjtty` and its receive context were run on, every line `rjtty`
prints, and every message update, is the same.

## Use

```js
import createJtty from "ubersdr-jtty-wasm";

const jtty = await createJtty();
const dec = new jtty.JttyDecoder({ f0: 1500, ftol: 50 });

// 12 kHz mono audio as it comes, any length at a time: Int16Array, or
// Float32Array -1..1. Each quarter frame (0.47 s) is decoded once its
// audio is in.
for (const u of dec.push(samples)) console.log(u.id, u.freq, u.state, u.text);

// At the end of the audio: each message still growing, as it ended.
for (const u of dec.end()) console.log(u.id, u.state, u.text);

dec.delete();                                // when finished with it
```

Each update is a message as it now stands: `id` (the same for each of its
updates), `freq` (its latest frame's tone 0, audio Hz), `start` and
`latest` (its first and latest frame's sync, seconds from the start of the
audio), `snr` (its first frame's, dB in 2500 Hz), `state` (`growing`;
`complete`, its last frame came; `expired`, no frame came for a while;
`ended`, the audio ended first) and `text` (as WSJT-X shows it, missed
frames as ` ... `).

Options (all optional):

| option | default | |
|---|---|---|
| `nsps` | 384 | samples a symbol at 12 kHz: 240, 320, 384 (31.25 baud) or 480 |
| `nfa`, `nfb` | 200, 2800 | the audio searched, Hz |
| `f0`, `ftol` | 1500, 50 | the window searched first and most keenly, Hz: `f0` ± `ftol` |

The updates are what `rjtty -0` prints, line for line, and do not depend on
how the audio is divided between calls. One stream takes 11 to 18% of a
core under Node on x86-64 (about five times the native `rjtty`): run it in a
Web Worker in a browser.

## rjtty on Node

`rjtty.cjs` is `rjtty`'s command line on the real file system, for Node,
with WSJT-X's arguments and output:

    npx rjtty-wasm 4.6 0 384 1500 50 260807_134110.wav

and `-0` to stream 12 kHz 16-bit PCM from standard input (or WAV files),
one JSON line a message update:

    npx rjtty-wasm -0 384 200 2800 1500 50 < audio.raw

## Licence

GPL-3.0-or-later, as WSJT-X. `lib/jtty`: Joe Taylor, K1JT, and the WSJT-X
team.
