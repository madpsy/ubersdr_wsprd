# wsprd, jt9 and rjtty

WSJT-X's WSPR decoder, `wsprd`, its `jt9` for FST4W, FT8, FT4 and
MSK144 (and FT2, as WSJT-X improved decodes it), and its JTTY receiver,
`rjtty`, rewritten in C++ to take a fraction of the CPU.

**A drop-in replacement for WSJT-X's `wsprd`.** It takes exactly the same
arguments, plus one more (`-n`), and gives the same output and files, byte
for byte. Put it where WSJT-X's `wsprd` is and whatever runs `wsprd` runs
this one, with nothing to change.

- **The same decodes, to the bit.** The decoder is WSJT-X's own `wsprd.c`
  (with its OSD, `osdwspr.f90`) at WSJT-X 3.2.0-rc1, commit `567ad29ce`,
  kept line for line where it could be, so the two read side by side. Every
  decode's SNR, DT, frequency, drift and sync are the reference's from the
  same samples, and so is everything it prints and writes: stdout,
  `ALL_WSPR.TXT`, `wspr_spots.txt`, `hashtable.txt` and the `-c` file.
- **A tenth of the CPU on x86-64, a sixth on a Raspberry Pi 5.** The same
  arithmetic, done in a cheaper order and many lanes at once (AVX2 on x86-64,
  NEON on arm64).
- **Two options more, `-n` and `-F`**: no drift search, and each signal's spread; each signal's frequency to 0.001 Hz.
- Linux (x86-64, arm64) and Windows.
- The original works are the WSJT-X project's, and this is released under
  the same licence, the GNU GPL v3 (see [Credits and licence](#credits-and-licence)).

It decodes what WSJT-X's `wsprd` decodes, WSPR-2 and WSPR-15. FST4W is
`jt9`'s (below).

**And `jt9` for FST4W, FT8, FT4, FT2 and MSK144.** WSJT-X decodes FST4W
(FST4W-120 to -1800), FT8, FT4 and MSK144 with its `jt9`; this `jt9` does
the same from WAV files, as `jt9 -p 120 --fst4w ... file.wav`,
`jt9 -8 ... file.wav`, `jt9 -5 ... file.wav` and `jt9 -k ... file.wav` do: the
same command line, the same output and files
(`fst4_decodes.dat`, `decoded.txt`, `fst4w_calls.txt`), byte for byte, in
about a seventh of the CPU for FST4W, under half for FT8 and about a third
for FT4. MSK144 (`jt9 -k`) matches the same way in about a quarter of
WSJT-X's CPU.
FT2, which only WSJT-X improved has, is `jt9 --ft2 ... file.wav`
as improved's `jt9` runs it: improved's FT2 code on the FT4 decoder above,
in a quarter to a sixth of improved's CPU on x86-64 (about a third on a
Pi 5). FST4W, FT8, FT4, FT2 and MSK144 so far, more
of `jt9`'s modes to follow. Linux (x86-64, arm64) and Windows. For FT8,
FT4 and FT2 it also runs as a back end over shared memory (`jt9 -s KEY`),
as WSJT-X 2.7 and WSJT-X improved run their `jt9`, so a program driving
`jt9` that way (jt9-decode, for one) can use it: see
[jt9 -s](#jt9--s-shared-memory). It does not replace `jt9` inside WSJT-X
itself, which runs it for every mode: see [jt9: FST4W](#jt9-fst4w),
[jt9: FT8](#jt9-ft8), [jt9: FT4](#jt9-ft4), [jt9: FT2](#jt9-ft2) and
[jt9: MSK144](#jt9-msk144).

**And `rjtty` for JTTY.** WSJT-X 3.3.0-beta13's JTTY receiver (`lib/jtty`),
the same command line and output as its `rjtty`, byte for byte, in half
to three fifths of its CPU; and `rjtty -0`, its streaming receive context (what WSJT-X's
GUI runs as the audio comes) on 12 kHz audio from standard input, each
message update a JSON line. See [rjtty: JTTY](#rjtty-jtty).

Originally designed for UberSDR Skimmer.

## Download

Nothing to build: each release has a ready-made binary. Pick the file for
your operating system and CPU from the
[latest release](https://github.com/madpsy/ubersdr_wsprd/releases/tag/latest):

| File | For |
|---|---|
| `wsprd-linux-x86_64` | Linux on an x86-64 CPU with AVX2 |
| `wsprd-linux-aarch64` | Linux on 64-bit ARM (NEON): a Raspberry Pi 3, 4, 5 or Zero 2 W on a 64-bit OS, for one |
| `wsprd-windows-x86_64.exe` | 64-bit Windows 10 or 11 on an x86-64 CPU with AVX2; nothing else to install |
| `jt9-linux-x86_64` | `jt9` (FST4W, FT8, FT4, FT2 and MSK144) for Linux on an x86-64 CPU with AVX2 |
| `jt9-linux-aarch64` | `jt9` (FST4W, FT8, FT4, FT2 and MSK144) for Linux on 64-bit ARM |
| `jt9-windows-x86_64.exe` | `jt9` (FST4W, FT8, FT4, FT2 and MSK144) for 64-bit Windows 10 or 11 on an x86-64 CPU with AVX2 |
| `rjtty-linux-x86_64`, `rjtty-linux-aarch64`, `rjtty-windows-x86_64.exe` | `rjtty` (JTTY) for Linux on x86-64 with AVX2 or 64-bit ARM, and 64-bit Windows: see [rjtty: JTTY](#rjtty-jtty) |
| `jt9-wasm.tgz` | the FT8, FT4, FT2 and MSK144 decoders in WebAssembly, for JavaScript (a browser, a Web Worker or Node): see [WebAssembly](#webassembly-wspr-ft8-ft4-ft2-msk144-and-jtty-in-javascript) |
| `wsprd-wasm.tgz` | `wsprd` in WebAssembly, for JavaScript likewise |
| `jtty-wasm.tgz` | the JTTY receiver in WebAssembly, for JavaScript likewise |
| `ft8nn-jt9.onnx` | the model for `jt9 -8 --nn` (optional): see [--nn](#--nn-a-neural-network-for-the-ft8-signals-missed) |
| `onnxruntime-linux-x86_64.tgz`, `onnxruntime-linux-aarch64.tgz`, `onnxruntime-windows-x86_64.zip` | ONNX Runtime's library, for `jt9 --nn` only: unpack it beside `jt9` (on Windows with the Visual C++ runtime DLLs it needs) |

**The CPU: the prebuilt binaries need AVX2 on x86-64 (Linux and Windows)
and NEON on ARM.** The decoder's searches run eight lanes at a time with
these vector instructions:

- **x86-64: AVX2** (with FMA and BMI2, the x86-64-v3 level). Intel: Core
  i3/i5/i7 from the 4th generation (Haswell, 2013) on, and Xeons from E3/E5
  v3; Pentium, Celeron and Atom only from Alder Lake-N (N100, N200, N305,
  2023), not the earlier ones (Gemini Lake, Jasper Lake and the like). AMD:
  every Ryzen, EPYC and Threadripper (Zen, 2017 on), and Excavator APUs
  (2015). On Linux, `grep -o -m1 avx2 /proc/cpuinfo` prints `avx2` if yours
  has it. Without it the program stops at once ("Illegal instruction"):
  build it yourself instead, without AVX2 (see [Building it](#building-it)).
- **ARM: NEON**, which every 64-bit ARM CPU has: on a Raspberry Pi 3, 4, 5,
  400, 500, Compute Module 3, 4 or 5, or Zero 2 W, running a 64-bit OS
  (Raspberry Pi OS 64-bit, `uname -m` says `aarch64`). Not the original Pi,
  Pi 2 (v1.1) or Pi Zero / Zero W, nor a 32-bit OS (`armv7l`): build it
  yourself there (see [Building it](#building-it)), without the vector code.

Built without the vector code, it decodes the same, only slower.

The release `latest` always holds the newest, so its links stay the same,
e.g. `https://github.com/madpsy/ubersdr_wsprd/releases/download/latest/wsprd-linux-x86_64`;
each version is also kept as a release of its own (`vYYYY.MM.DD`), and
`wsprd --version` says which you have.

Each is one file with FFTW built in: nothing else to install (`jt9` on Linux also
uses glibc's vector maths library, `libmvec`, part of the C library itself).

Then rename it `wsprd` (`wsprd.exe` on Windows) and put it in place of
WSJT-X's: whatever ran WSJT-X's `wsprd` runs this one, with nothing else to
change. Keep WSJT-X's as `wsprd.orig` if you like, to go back. For example,
where WSJT-X is installed from a package:

```
curl -LO https://github.com/madpsy/ubersdr_wsprd/releases/download/latest/wsprd-linux-x86_64
chmod +x wsprd-linux-x86_64
sudo mv /usr/bin/wsprd /usr/bin/wsprd.orig
sudo cp wsprd-linux-x86_64 /usr/bin/wsprd
wsprd --version
```

On Windows, WSJT-X's is `wsprd.exe` in its `bin` folder (by default
`C:\WSJT\wsjtx\bin`). Or leave WSJT-X's where it is and point your program
at this one.

An update of WSJT-X puts its own `wsprd` back: copy this one in again after.

## Using it

Exactly as WSJT-X's `wsprd`: the same arguments, and `-n` besides.

```
wsprd [options...] infile        (infile: a .wav or .c2)

  -a <path>  path to writeable data files, default="."
  -B         disable block demodulation - use single-symbol noncoherent demod
  -c         write .c2 file at the end of the first pass
  -C         maximum number of decoder cycles per bit, default 10000
  -d         deeper search. Slower, a few more decodes
  -e x       transceiver dial frequency error in Hz
  -f x       transceiver dial frequency in MHz
  -H         do not use (or update) the hash table
  -J         use the stack decoder instead of Fano decoder
  -m         decode wspr-15 .wav file
  -o n       (0<=n<=5), decoding depth for OSD, default is disabled
  -q         quick mode - doesn't dig deep for weak signals
  -s         single pass mode, no subtraction (same as original wsprd)
  -v         verbose mode (shows dupes)
  -w         wideband mode - decode signals within +/- 150 Hz of center
  -z x       fano metric table bias, default is 0.45
  -n         no drift, does not attempt to follow a drifting frequency
  -F         fine frequency: each decode's frequency measured to 0.001 Hz
  -I dir     write each decode's carrier, modulation removed, as an IQ .wav in dir
  -0         streaming mode: PCM audio on stdin, decodes as NDJSON on stdout
```

For example, a 20 m period, decoded deep:

```
./wsprd -c -C 500 -o 4 -d -f 14.0956 261011_1200.wav
```

The date and time of each decode come from the file's name (`YYMMDD_HHMM`),
as with WSJT-X's. WSPR-2 and WSPR-15 (`-m`) only, as WSJT-X's `wsprd`:
FST4W's periods go to WSJT-X's `jt9`.

**32-bit float `.wav` files too.** A mono file of 32-bit IEEE float samples
(`WAVE_FORMAT_IEEE_FLOAT`, or `WAVE_FORMAT_EXTENSIBLE` with that subformat,
its chunks read wherever they are, as sox and ka9q-radio's `radiod` write
them) is decoded from its samples as they are, at full scale 1.0, with no
rounding to 16 bits and no need to normalize it first: a 16-bit sample `s`
is `s/32768` of that scale, so a float file of the same samples decodes byte
for byte as the 16-bit file does (`scripts/float-input-check.sh`). The level
does not matter: an SDR's unscaled output, its noise at -135 dBFS, decodes
as it would at any other level. Any other file is read as WSJT-X's `wsprd`
reads it, 16-bit samples after a 44-byte header, whatever its header says.
`-0` (streaming) stays 16-bit.

### `-n`: no drift, and the signal's spread

With `-n` the decoder does not search for a drifting signal (each candidate's
drift is held at 0 in every pass), and each line of `ALL_WSPR.TXT` ends in
one more column, the signal's spread in Hz (`%6.3f`): how wide it arrived,
which is what the path did to it. Without `-n`, nothing differs from WSJT-X's
`wsprd`.

The spread is measured as WSJT-X's `jt9` measures FST4W's (`dopspread` in
`lib/fst4_decode.f90`, its w50): the samples times the decoded signal's
conjugate, transformed, and the width holding the middle half of the power
within 1 Hz, less the noise beside it. Its bins are FST4W-120's (1/240 Hz;
WSPR-15's 1/1800 Hz). A steady signal reads about 0.008 Hz; a Gaussian
Doppler spread of 0.02 to 0.5 Hz reads within its noise of the 1.35 sigma
expected, at SNRs down to -25 dB. It costs about 0.7 ms a decode.

### `-F`: the frequency to 0.001 Hz

With `-F` each decode's frequency is measured, not just searched for, and
`ALL_WSPR.TXT` prints it in MHz with 9 decimals (`%13.9f`, WSJT-X's
`%11.7f`); stdout, `wspr_spots.txt` and `-0`'s lines carry the same
frequency, to their own decimals. WSJT-X's frequency is the best of a search in 0.05 Hz steps,
printed to 0.1 Hz; `-F` adds the offset of the frequency that splits the
spread's spectrum (the samples times the decoded signal's conjugate) in half,
so it is the signal's centre at the middle of its transmission. For a
GPS-locked transmitter and receiver that is a Doppler shift to about a
millihertz.

Two things are not as the spread has them. WSJT-X's half-power point (its
`xi2`) puts each bin's power at the bin's edge, up to one and a half bins
(6 mHz) off; `-F` reads it from the bins' edges. And wsprd builds the
decoded signal's reference with a float phase it never wraps, which by the
end of a transmission is tens of thousands of radians, where a float's steps
leave the product's carrier wandering by up to 15 mHz; `-F` measures from a
reference whose phase is made in double (`spread_gain_precise`).

On synthetic WSPR-2 signals at known frequencies 1410 to 1590 Hz
(`scripts/fine-freq-check.sh`), `-n -F` is within 0.33 mHz RMS of the truth
at -10 dB and 0.35 at -20 dB, against 32 mHz for the 0.1 Hz frequency. At
-26 dB, near the threshold, 4 of 50 decodes were off by 2 to 35 mHz, each
with a spread of 0.24 Hz or more against a clean signal's 0.004: a wide
spread marks a frequency not to trust. Without `-F` nothing differs, and the
spread is measured as before.

### `-I DIR`: each decode's carrier

With `-I DIR` each WSPR-2 decode's carrier is written to `DIR` (which must
exist): the samples times the conjugate of the decoded signal's reference
(its tones, at its frequency, with no drift), so the modulation is gone and
what is left is what the path did to the signal over the whole
transmission, its Doppler shift and spread, not one frequency at its middle.
It is low-passed and decimated to 15 Hz (complex, +-7.5 Hz around the
reference) and written as a 2-channel 32-bit float `.wav` (I, Q), named
`CALL_FREQ.wav` (the message's callsign, `/` as `_`, and the reference in
audio Hz, `K1ABC_1500.124.wav`), with the decode's particulars as JSON in
its `LIST/INFO/ICMT` comment: `t0_s` (the first sample's time into the
file), `ref_hz`, `rate_hz`, the SNR, DT, drift, spread and, with `-F`,
`fine_hz`. The carrier's frequency at a sample is `ref_hz` plus its
baseband frequency. `scripts/carrier-read.py FILE.wav` prints the JSON and
the frequency over time (`--mean` once for the whole transmission).

A decode whose callsign is an unknown hash (`<...>`) has no file, nor has
WSPR-15. The name carries no time: give each period its own directory, or a
later period's carrier of the same station on the same frequency replaces
the earlier one. Without `-I` nothing differs.

`wsprd --version` (alone) prints the release it came from, where WSJT-X's
would refuse `--version`.

## jt9: FST4W

Run it as WSJT-X's `jt9` is run on WAV files, for FST4W:

```
jt9 -a DIR -p 120 --fst4w -f 1500 -F 100 -d 3 YYMMDD_HHMM.wav [more.wav ...]
```

`-p` the period in seconds (FST4W-120 to -1800: 120, 300, 900, 1800; and
15, 30 or 60), `--fst4w` (or `-W`; `-Y` to print the hash22 values), `-f`
and `-F` the frequency and tolerance (at most 100 Hz for FST4W), `-d` the
depth (1 to 3), `-a` and `-t` the data and temporary directories, `-c` and
`-x` the calls fst4_decode is given (`K1ABC` and `W9XYZ` unless given), `-X`
the noise blanker's flags, `-q` no `<DecodeFinished>`. Several files in one
run share one hash table and calls list, as with WSJT-X's. Everything is
WSJT-X's: the decodes, every field of `fst4_decodes.dat` (with a `decdata`
file in the data directory), `decoded.txt`, `fst4w_calls.txt`, and its
messages, down to its command line's quirks (`jt9 -h` lists the options).

Two options more. `--spread fast|exact|off`: the spread (w50, with a
`plotspec` file in the directory it runs in). `fast`, the default, measures
it from the same product decimated by 120 before a 120 times smaller FFT,
within 0.0001 Hz of WSJT-X's (the printed w50 the same on 463 of 465 test
decodes) and several times cheaper; `exact` is WSJT-X's own, to the bit; `off`
measures none.

`--fine-freq`: `fst4_decodes.dat`'s `fsig` as the signal's measured
frequency, to 0.001 Hz (`f9.3`, WSJT-X's `f7.1`), the same fields otherwise.
WSJT-X's `fsig` is the best of a search in steps of 0.02 of the baud rate
(0.029 Hz at FST4W-120, 0.0018 Hz at FST4W-1800), printed to 0.1 Hz;
`--fine-freq` adds the offset of the frequency that splits the spread's
spectrum in half, read from the bins' edges (WSJT-X's own half-power point,
its `xi2`, is up to one and a half bins, 6 mHz at FST4W-120, off). It needs the
spread (`plotspec`, not `--spread off`). On synthetic FST4W signals at known
frequencies (`scripts/fine-freq-check.sh`) it is within 0.3 to 0.46 mHz RMS
of the truth at every period, from 15 dB above the threshold to 3 dB above
it, against about 30 mHz for the 0.1 Hz `fsig`.

`--carrier-dir DIR`: each decode's carrier, as `wsprd -I DIR` writes it
(above), from the start of the transmission to its end, against a reference
at `fsig` (the lowest tone, `"ref_tone":"lowest"` in the JSON). The JSON's
`fine_hz` is there with `--fine-freq`. Several files in one run write into
the same directory, and the names carry no time, so a station decoded on the
same frequency in a later file replaces the earlier carrier: run one period
a directory to keep them all.

`-c` and `-x` take standard calls only for FST4W.

`jt9 --fst4w` takes a mono 32-bit float `.wav` as well, as `wsprd` does
(above): its samples are decoded as they are, scaled to the 16-bit full
scale, with nothing rounded or clipped, and a float file of the same samples
as a 16-bit one decodes byte for byte as it does. Two things differ for a
float file because its level is its own: only an all-zero file counts as
silent (a 16-bit file whose first 15 s have an RMS under 0.5 is skipped, but
an unscaled SDR's quiet band sits far below that), and the noise blanker's
histogram puts |x| of 32768 and over in its top bin, which no 16-bit sample
reaches. FT8, FT4, FT2 and MSK144 take float files too (below).

## jt9: FT8

Run it as WSJT-X's `jt9` is run on WAV files, for FT8:

```
jt9 -a DIR -8 -d 2 YYMMDD_HHMMSS.wav [more.wav ...]
```

`-8` (or `--ft8`) FT8, `-d` the depth (1 to 3, default 1, as WSJT-X's),
`-L` and `-H` the lowest and highest frequency searched (200 and 4000 Hz),
`-f` and `-F` the QSO frequency and its tolerance (1500 and 20 Hz), `-c`
and `-x` my call and his call (`K1ABC` and `W9XYZ` unless given, `b` for
none), `-g` his grid, `-G` my grid, `-Q` the QSO progress (0 to 5, for the
a-priori passes on my call), `-X` the contest mode (NA VHF, EU VHF, Field
Day, RTTY Roundup, WW Digi, Hound), `-p` how many seconds of each file are
read (at most an FT8 period's), `-a` and `-t` the data and temporary
directories, `-q` no `<DecodeFinished>` (`jt9 -h` lists the options). Several files in
one run are a sequence of periods, as WSJT-X's: its a-priori decoding of
calls heard in earlier periods (a7) and its hash tables run across them.

Everything is WSJT-X's, byte for byte: the decodes and their order, SNR,
DT, frequency and the `a1`..., `?` annotations on stdout, `decoded.txt`,
the messages (`EOF on input file` for a short WAV, `STOP 2`...), the exit
status, down to its command line's quirks. The decoder is WSJT-X's
`ft8_decode.f90` and what it calls (`sync8`, `ft8b`, `decode174_91`,
`osd174_91`, `subtractft8`, `ft8_a7`, `ft8_a8`, `packjt77`...), as WSJT-X
3.2.0-rc1, commit `567ad29ce`, builds it; the maths library's functions it
calls (glibc's, and its vector `cosf`, `sinf` and `log10f`) are carried
in `src/ft8_maths.cpp`, so it decodes the same on every platform.

On arm64 FFTW's NEON code rounds its transforms differently from the x86
code WSJT-X's build uses, and a decode near a threshold can go the other
way: on our test set 6 of 179 cases print a line differently there (a
decode more or less, or a DT or SNR one step apart). On x86-64 Linux and
Windows every case is the reference's to the bit.

FT8's Fox mode (`-X` with Fox's bit) is refused.

`jt9 -8`, `jt9 -5` and `jt9 --ft2` (FT4 and FT2, below) take a mono 32-bit float `.wav` as well,
as `jt9 --fst4w` does: its samples are decoded as they are, scaled to the
16-bit full scale, nothing rounded or clipped, and a float file of the same
samples as a 16-bit one decodes byte for byte as it does. One thing differs
for a float file, as for FST4W's: only an all-zero period counts as silent
(WSJT-X skips a period whose RMS is under 0.5 of a 16-bit step, and an
unscaled SDR's quiet band sits far below that).

### --feed: one jt9 for a stream of files

`--feed` (ours, FT8, FT4, FT2 and MSK144) reads the files to decode from stdin,
one a line, and decodes each as it arrives. For FT8, FT4 and FT2 one decoder
serves all of them, so the a-priori decoding of calls heard in earlier periods
(a7) and the hash tables run across them as they do in WSJT-X's own live jt9.
MSK144 differs: each file starts afresh, as with one `jt9` process per file.

```
inotifywait -m -q -e moved_to --format '%w%f' /var/lib/ka9q-radio/ft8 | jt9 -a DIR -8 -d 2 --feed
```

A line is `PATH`, or `PATH HHMMSS` to give the period's UTC; without it the
UTC is jt9's from the name (`..._HHMMSS.wav`), else ka9q-radio's `pcmrecord`'s
(`YYYYMMDDTHHMMSSZ_...`), else 0. FT8 needs it: its a7 passes tell even
periods from odd ones by it. Each file's decodes and `<DecodeFinished>` are
printed as `jt9 -8 FILE` (or `-5`, `--ft2`) prints them, then `<FileDone> PATH N` (N its
decodes), and stdout is flushed, so a caller feeding many files knows where
each ends. A file that cannot be read is said on stderr, gets `N = 0`, and
the feed goes on. It ends when stdin does.

This is what jt9-decode's `-F` does over WSJT-X's shared memory (`jt9 -s`,
below), without the shared memory, and so it takes float files as well
which that memory's 16-bit `d2` cannot carry.

### --fast-subtract and -w: the same decodes for less CPU

Two options give up WSJT-X's output to the bit for speed, and keep its
decodes. Without them every mode decodes as WSJT-X's does, to the bit.

- `--fast-subtract` (ours; FT8, FT4 and FT2). After each decode the decoder
  subtracts the decoded signal from the period, smoothing the received
  signal against it with a window a few Hz wide (FT8's 4001 taps, FT4's and
  FT2's 1401) through two FFTs of the whole period; FT8 refining DT (depth
  3, and the early decodes' subtraction) does so three more times. Here the
  smoothing is computed at a low rate (FT8 300 S/s, FT4 and FT2 857 S/s) and
  interpolated back. FT8's refinement still measures its trials with WSJT-X's
  own FFT: measuring them more cheaply changed about 5% of the decodes on
  crowded bands.
- `-w N`, WSJT-X's planning patience, as WSJT-X's `jt9` takes it (its
  `four2a` maps it so): 0 `FFTW_ESTIMATE`, 1 (the default, and what WSJT-X
  runs its `jt9` with) `FFTW_ESTIMATE_PATIENT`, 2 `FFTW_MEASURE`, 3
  `FFTW_PATIENT`, 4 `FFTW_EXHAUSTIVE`, for the decoders' FFT plans (FST4W's
  plans made on the data itself stay at 1: a measured plan writes over its
  buffer). A measured plan rounds differently and runs faster. It takes
  about 20 s to make the first time on x86-64 (on a Raspberry Pi 5, over 10
  minutes: `-w 1` is the one to use there, where measuring gains little)
  and is kept after that, in its own
  `jt9_wisdom-wN.dat` beside `jt9_wisdom.dat`: FFTW takes wisdom made at the
  same patience or more, so a measured plan kept in `jt9_wisdom.dat` would be
  taken by every later `-w 1` run, and those would no longer be WSJT-X's to
  the bit.

`scripts/ft-fast-subtract-check.sh` decodes each FT8, FT4 and FT2 recording
set at depths 1 to 3 as WSJT-X does, with `--fast-subtract`, and with
`-w 2 --fast-subtract`, and requires 99% of WSJT-X's decodes and no more than
1% new. On x86-64, of 48 runs, `--fast-subtract` has had exactly WSJT-X's
decodes in every one; `-w 2` one decode fewer in one (426 of 427).

CPU on x86-64 (Ryzen 9 3900X, user time, the mean of three runs; one run is
a set's files in one `jt9`, at the same decodes in every row):

| | as WSJT-X's | `--fast-subtract` | `-w 2 --fast-subtract` |
|---|---|---|---|
| FT8 `-d 2`, `ft8-sim` (1,498 decodes) | 29.1 s | 24.9 s (-14%) | 19.2 s (-34%) |
| FT8 `-d 3` (1,863) | 47.0 s | 38.2 s (-19%) | 31.8 s (-32%) |
| FT4 `-d 2`, `ft4-sim` (373) | 1.05 s | 0.76 s (-28%) | 0.74 s (-30%) |
| FT4 `-d 3` (412) | 1.22 s | 0.92 s (-25%) | 0.86 s (-30%) |
| FT2 `-d 2`, `ft2-sim` (174) | 1.09 s | 0.96 s (-12%) | 0.94 s (-14%) |
| FT2 `-d 3` (201) | 1.26 s | 1.10 s (-13%) | 1.06 s (-16%) |

The busier the band, the more decodes are subtracted, and the more it saves.
On 504 live 15 s periods from 12 FT8 bands at one station (one `jt9 --feed`
a band, one run after another on x86-64; CPU times vary ~10% between runs;
an earlier `--fast-subtract`, the same decodes, slower than this one):

| jt9 -8 | Decodes | CPU |
|---|---|---|
| `-d 2` | 7,051 | 294 s |
| `-d 2 --fast-subtract` | 7,050 | 180 s (-39%) |
| `-d 2 -w 2 --fast-subtract` | 7,050 | 172 s (-41%) |
| `-d 3` | 7,412 (+5.1%) | 651 s (+122%) |
| `-d 3 --fast-subtract` | 7,411 (+5.1%) | 432 s (+47%) |
| `-d 3 -w 2 --fast-subtract` | 7,411 (+5.1%) | 396 s (+35%) |

### --nn: a neural network for the FT8 signals missed

Ours, optional: `jt9 -8 --nn ft8nn-jt9.onnx` also tries
a neural soft demodulator on each
FT8 candidate WSJT-X's own metrics fail, and drops implausible OSD and
a-priori decodes: about 9% more decodes for about 1.5 times the CPU
(`--nn-level 2`: about 10% for about twice). Without `--nn` every decode is
WSJT-X's as before.

It needs two files beside `jt9`, both in each release: the model,
`ft8nn-jt9.onnx`, and ONNX Runtime's library from your platform's
`onnxruntime-<platform>` archive (`libonnxruntime.so.1`, or `onnxruntime.dll`
on Windows: Microsoft's official release, unchanged, with its licence).
`jt9` loads the library only for `--nn`, from beside itself or the library
path, so a `jt9` started every cycle pays nothing for it otherwise. More in
`models/README.md`.

## jt9: FT4

Run it as WSJT-X's `jt9` is run on WAV files, for FT4:

```
jt9 -a DIR -5 -d 2 YYMMDD_HHMMSS.wav [more.wav ...]
```

`-5` (or `--ft4`) FT4, with the options FT8 has that WSJT-X's FT4 reads:
`-d` the depth (1 to 3), `-L` and `-H` the frequencies searched, `-f` the
QSO frequency, `-c` and `-x` my call and his call (`b` for none), `-Q` the
QSO progress (the a-priori passes on my and his call), `-X` the contest
mode, `-a`, `-t` and `-q` as for FT8; `-F`, `-g` and `-G` are taken but, as
in WSJT-X's, not used. Each file is one 7.5 s period (21 blocks of 3456
samples, whatever `-p` says, `EOF on input file` when a file is shorter);
several files are a sequence of periods, the hash tables kept across them.

Everything is WSJT-X's, byte for byte, as for FT8: stdout and its `+`
lines, `decoded.txt`, the messages, the exit status. The decoder is WSJT-X's
`ft4_decode.f90` and what it calls (`getcandidates4`, `sync4d`,
`get_ft4_bitmetrics`, `decode174_91`, `osd174_91`, `subtractft4`,
`packjt77`...), as WSJT-X 3.2.0-rc1, commit `567ad29ce`, builds it, sharing
FT8's LDPC decoder, `packjt77` and carried maths functions. Every case is
the reference's on x86-64 Linux and Windows; on arm64 FFTW's NEON code
moves the last bits of its sums, but no printed line of the decoder's 82
test cases differed.

## jt9: FT2

Run it as WSJT-X improved's `jt9` is run on WAV files, for FT2:

```
jt9 -a DIR --ft2 -d 2 YYMMDD_HHMMSS.wav [more.wav ...]
```

`--ft2` FT2 (only the long option: improved's `jt9` lists `-2` but does
not take it, and neither does this one), with FT4's options above. Each
file is one 3.75 s period (10 blocks of 3456 samples, 34,560 in all,
whatever `-p` says, `EOF on input file` when a file is shorter); several
files are a sequence of periods, the hash tables kept across them. It
takes float files and `--feed` as FT8 does (above).

WSJT-X itself has no FT2; WSJT-X improved 3.2.0 decodes it with its FT4
decoder on the audio stretched to twice its length, with FT2's own sizes,
sync threshold, frequency range and output line. That FT2 code is
improved's, line for line; the FT4 decoder under it is the one above
(WSJT-X 3.2.0-rc1, commit `567ad29ce`), not improved's, which added to its
FT4 (an extra a-priori pass, more bit metrics, a slightly different front
end). So the reference is a hybrid: improved's FT2 code built on
`567ad29ce`'s FT4, as a `jt9` of its own (`ft2-jt9`). Against it,
everything is byte for byte on x86-64 Linux and Windows (stdout and its
`*` lines, `decoded.txt`, the messages, the exit status), and no printed
line differed on arm64. Against improved 3.2.0's own `jt9 --ft2`, most
output is the same (every recorded period's); where it differs, it is
improved's FT4 or its older command line and WAV reader: a decode more or
less, `-0.0` for `0.0`, 1 Hz or 1 dB apart, runtime errors where this one
checks its options, and odd WAV files it reads that this one refuses as
WSJT-X's does. No FT2 was heard on the air while this was made, so its
tests are generated FT2 periods and recorded 40 m periods without any.

## jt9: MSK144

Run it the way WSJT-X's `jt9` runs on WAV files, for MSK144:

```
jt9 -a DIR -k -p 15 -f 1500 -F 200 -d 3 YYMMDD_HHMMSS.wav [more.wav ...]
```

`-k` (or `--msk144`) selects MSK144, the meteor-scatter mode. It reads `-p`
(the period, 15 or 30 s for MSK144), `-f` the frequency, `-F` the tolerance
(limited to 1000 Hz, as `jt9.f90` limits it), `-d` the depth (1 decodes
single pings only, 3 adds the averages over several frames), `-c` and `-x`
my call and his call, and `-a`, `-t` and `-q` as FT8 does. `-g`, `-G`, `-L`,
`-H`, `-Q` and `-X` it takes and, as in WSJT-X's, leaves unused. When two mode
switches meet, the last one wins: `-Y --msk144` decodes MSK144, and
`--msk144 -8` decodes FT8.

Each file counts as one period of `-p` seconds, read in blocks of 3456
samples. A longer file gives up its first period and no more; a shorter one
prints `EOF on input file`. A WAV that ends before its header says, or that
carries the streaming size 0xFFFFFFFF, is refused: `jt9` prints
`cannot read WAV file ...` and exits 2, as WSJT-X 3.2.0-rc1 does, where 3.0.2
decoded the samples present and exited 0. So write each WAV whole before running
`jt9` on it (to a temporary name, renamed when complete), and read exit 2 as
"slot unreadable", not as a decoder fault. MSK144 writes nothing to
`decoded.txt`, which
stays empty. The decodes go to stdout, followed by
`<DecodeFinished>   0   0        0`: MSK144 counts nothing in that line.
Several files make a sequence of periods. As with one `jt9` process per file,
which is how WSJT-X runs it, each file starts afresh: a message that repeats
in the next file prints again. `--feed` does the same for a stream of paths.

This program adds two options. WSJT-X's `jt9` fixes MSK40, the short
message form, and the SWL mode off, and offers no way to switch them on.
`--msk-shmsg` switches on MSK40 messages to my call and his call
(WSJT-X's `bshmsg`: `<MYCALL HISCALL> RPT`). `--msk-swl` switches on the SWL
mode (`bswl`): MSK40 messages between any pair of calls heard, and
`<HHHH> RPT` for a hash that no call explains. Both stay off by default, as
in `jt9`. Without them it decodes as WSJT-X's does.

`jt9 --msk144` takes a mono 32-bit float `.wav` too, as the other modes do (ours:
WSJT-X's refuses it). Each sample `x` enters the decoder as `x*32768.0f`, the 16-bit
count it would have been, so a float file made from 16-bit samples decodes byte for
byte as the 16-bit file does (`scripts/float-input-check.sh`, under every MSK144
command line of the corpus, `--msk-shmsg` and `--msk-swl` too). Two things differ,
and only for float files. `mskrtd` skips a block as silent when its rms is below
one 16-bit count; a float file has no such quantisation floor (radiod's F32 can
sit at -135 dBFS), so only a block of whole counts takes that test, and a very
quiet float file decodes like a loud one (`float-level`). The same difference can
change the printed SNR on very quiet float audio: a block that 16-bit input would
skip as silent still updates the noise level, so a later decode prints the SNR it
earned, where the 16-bit file prints a lower one (a test file at an rms of 0.7
count: SNR 8 as float, 0 as rounded 16-bit). The float figure is the better one.
A block with a NaN or an
inf is skipped as silent as well, where it would otherwise poison the noise level
for the rest of the file (`float-nan`); the run still exits 0 and prints
`<DecodeFinished>`. The `decoded.txt` test uses the scaled values too, so a file
quieter than rms 0.5 count leaves no `decoded.txt`, and a NaN among the first
180000 samples makes that rms NaN, which writes the (empty) file whatever the
level, as `decoder.f90`'s test does. These two cases have no
reference output: their stored files come from our jt9. The 16-bit path
keeps its parity with WSJT-X 3.2.0-rc1: the 395 reference runs still match.

It matches WSJT-X's byte for byte, as for FT8: stdout, the exit status
and the files left behind. The decoder follows WSJT-X's `decode_msk144.f90` and
`mskrtd.f90`, with what they call (`msk144spd`, `msk144sync`,
`msk144_freq_search`, `msk144decodeframe`, `bpdecode128_90`,
`msk144signalquality`, `analytic`, `tweak1` and `packjt77`), and for the
short messages `msk40spd`, `msk40sync`, `msk40_freq_search`,
`msk40decodeframe`, `bpdecode40` and the call hash, as WSJT-X 3.2.0-rc1,
commit `567ad29ce`, builds them. The Fortran reads side by side with the C++.
On x86-64 and arm64 Linux, and as `jt9.exe` under wine, all stored runs match the reference: simulated pings
from 0.05 s to a whole period, T/R of 15 and 30 s, `-d 1` and `-d 3`, the
options, several files in a run, MSK40 and SWL, WSJT-X's own samples, real
slots (one of 6 m from AC0G/B4, twenty from UACNJ), and odd WAV files
(silence, noise, clipping, short, stereo, 8-bit, 11025 Hz, truncated,
streaming header). The two flags have no reference to run beside, so their stored runs
compare against outputs stored from a copy of the reference patched to read
them from the environment (`tests/data/msk144/README.md`).

Not here: `jt9 -s` for MSK144, the training mode (`btrain`) and `pcoeffs`,
which file mode leaves off and at zero.

Against WSJT-X 3.0.2: on the 321 runs it can take, 3.0.2
prints what 3.2.0-rc1 prints in 287. In the other 34 it reports a frequency
1 or 2 Hz apart (7 runs), aborts when `-f` and `-F` push a search window past
the spectrum, with bounds checking built in (7), or reads WAV
files that 3.2.0-rc1 refuses (20, among them a file cut mid-data and one with
the streaming size). Each difference and the WSJT-X change
behind it stand in `tests/data/msk144/AB-3.0.2.md`.

The other modes of WSJT-X's `jt9` (JT65, Q65...) and its stdin
stream are not here yet: they are unknown options to this one, so do not put
it in place of WSJT-X's `jt9` inside WSJT-X. Run it where `jt9 --fst4w`,
`jt9 -8`, `jt9 -5`, `jt9 --ft2` or `jt9 -k` is run on files, or where `jt9 -s` is run
for FT8, FT4 or FT2 (below). `jt9_wisdom.dat` is kept as WSJT-X's `jt9`
keeps it (FFTW's plans, read from `-a`'s directory at the start and written
back at a normal end, so a second run starts at once); `timer.out` is not
written.

## jt9 -s: shared memory

```
jt9 -s KEY [-w patience] [-m threads] [-e path] [-a path] [-t path] [-r path]
```

As WSJT-X 2.7 and WSJT-X improved run their `jt9`: the program that starts
it makes Qt's shared memory under `KEY` (Qt 5's System V memory and
semaphore on Linux, named objects on Windows), laid out as their `dec_data`,
puts each period's 12 kHz samples in `d2` and the decode's parameters in
`params`, and sets `ipc[1]` to 1. `jt9` prints each decode's line and
`<DecodeFinished>` on stdout (and writes `decoded.txt` in `-t`'s directory),
then waits for `ipc[2]` to be 1 before the next; `ipc[1]` 999 ends it. FT8
with `ndiskdat` set gets jt9's early passes (at 41 and 47 half-symbols, then
50); without it, one pass at `nzhsym`, as WSJT-X's live decodes. `-w`, `-m`,
`-e` and `-r` are read but change nothing (FFTW's planning is the
decoders' own). `--fast-subtract`, `--nn` and `--nn-level` (FT8)
are taken from `jt9`'s command line, as for files: the shared memory has
no room for them.

`--shm-band` (ours; FT8) is for a caller that decodes several bands in turn
with one `jt9`. FT8's a7 pass looks for the stations it decoded 30 s earlier
again, and WSJT-X keeps one table of them, which is right for one receiver on
one band: with several bands in turn, a7 tries one band's calls on another.
With this option the caller puts the band (any `int32`, the same one each time)
after the layout, in memory of `sizeof(dec_data_t) + 4` bytes or more, and the
period's start as HHMMSS in `nutc`; a7 then keeps a table for each band, and
drops one that is not from exactly 30 s before. The seconds matter: a7 tells
odd periods from even by them. The band is read only from requests for a whole
period: `ndiskdat` set and `nagain` not. Any other (a live decode at `nzhsym`, a
decode again) uses the table of the band decoded last, so a caller with several
bands sends whole periods. The callsigns behind `<...>` are remembered for all
the bands together. Without the option nothing changes.

FT8 (`nmode` 8), FT4 (5) and FT2 (52) only. A request for another mode,
or for FT8's multithreaded decoder (`lmultift8`), its Fox or SuperFox mode or
an EME delay, is said once on stderr and answered with `<DecodeFinished>`
and no decodes, so the caller never waits. WSJT-X 3.x's newer
shared-memory protocol is not taken.

Run by jt9-decode, against WSJT-X 3.1.0's own `jt9` run by it on the same
recorded periods (FT8 and FT4 at every depth: 27 periods, 1,135 decodes), every
decode line was the same.

## rjtty: JTTY

```
rjtty smin ndebug nsps f0 ftol file.wav [...]
rjtty -0 nsps nfa nfb f0 ftol [file.wav ...]
```

JTTY is WSJT-X's keyboard-to-keyboard mode, new in 3.3.0: 4-GFSK frames of
five characters or a call, 13 sync and 46 coded symbols each, sent one after
another into running messages, at 31.25 baud (`nsps` 384; 240, 320 and 480
too). WSJT-X decodes it with `lib/jtty`, not `jt9`: its `rjtty` decodes WAV
files, and its GUI runs the same receiver as the audio comes. This `rjtty`
is that code at 3.3.0-beta13, rewritten in C++.

**The same output, byte for byte.** `rjtty 4.6 0 384 1500 50 *.wav` prints
what WSJT-X's prints: each message as it grows, frame by frame, its audio
frequency and text (with `ndebug` 1, its debug lines too), and the same
errors and exit statuses. The files are one stream, as WSJT-X's `rjtty`
takes them; `smin` is the sync threshold, `f0` and `ftol` the window
searched first and most keenly (Hz), `nsps` the speed.

**`rjtty -0`: the receive context, streaming.** WSJT-X's GUI decodes JTTY
a quarter frame at a time as the audio comes, each message's update handed
on as it grows, completes, expires or the reception ends; `rjtty -0` is that
receiver on 12 kHz 16-bit mono audio from standard input (a WAV header at
its start skipped), or on each file given, one reception a file. One JSON
line an update:

```
{"id":1,"freq":1507.6,"start":3.137,"latest":5.024,"snr":-2,"state":"growing","text":"RAN ALL NI"}
```

`start` and `latest` are seconds from the reception's first sample, `snr`
the first frame's in 2500 Hz, `state` `growing`, `complete`, `expired` or
`ended`, missed frames in `text` as ` ... `. The lines are WSJT-X's receive
context's, driven from the same audio, and do not depend on how the audio
arrives: `arecord -f S16_LE -r 12000 -c 1 | rjtty -0 384 200 2800 1500 50`.

Linux (x86-64 with AVX2, 64-bit ARM) and Windows, one file each with FFTW
built in. See [rjtty](#rjtty) for its CPU and
[Checking it](#checking-it-against-wsjt-xs-own) for how it is checked.

## WebAssembly: WSPR, FT8, FT4, FT2, MSK144 and JTTY in JavaScript

Each release has three packages for JavaScript in a browser, a Web Worker or
Node 18 or later, nothing else to install: `wsprd-wasm.tgz`, `wsprd`;
`jt9-wasm.tgz`, `jt9`'s FT8, FT4, FT2 and MSK144 decoders; and
`jtty-wasm.tgz`, the JTTY receiver, built to WebAssembly.

### wsprd-wasm.tgz

`wsprd` itself, WSPR-2 and WSPR-15. Its decodes are this `wsprd`'s: run
on every case of `tests/data/wsprd` (`scripts/wsprd-stored-check.sh`), every
decode and every line of stdout, `ALL_WSPR.TXT`, `wspr_spots.txt` and
`hashtable.txt` is WSJT-X's `wsprd`'s, byte for byte. Two things differ:
where WSJT-X's `wsprd` crashes (a read-only data directory, `-J` with a
large `-z`), what it had printed is not lost; and the `.c2` file `-c` writes
from a `.wav` differs in its last bits (its FFTs are FFTW's without SIMD,
as on arm64).

```
npm install https://github.com/madpsy/ubersdr_wsprd/releases/download/latest/wsprd-wasm.tgz
```

```js
import createWspr from "ubersdr-wsprd-wasm";

const wspr = await createWspr();
const dec = new wspr.WsprDecoder();
// One period's 12 kHz audio from its start (114 s): an Int16Array or a
// Float32Array (-1..1). The options are wsprd's (as WSJT-X runs it: -C 500 -o 4).
const r = dec.decode(samples, { dialFreq: 14.0956, date: "261022", time: "1200" });
for (const d of r.decodes) console.log(d.snr, d.dt, d.freq, d.drift, d.callsign, d.grid, d.power);
```

Keep one `WsprDecoder` per dial: it keeps the hash table from period to
period (`dec.hashtable()` and `dec.loadHashtable(text)` are
`hashtable.txt`). Each decode carries wsprd's three lines (stdout,
`ALL_WSPR.TXT`, `wspr_spots.txt`) and its fields, and its spread. It also
holds `wsprd`'s command line for Node (`npx wsprd-wasm -f 14.0956
file.wav`). Five recorded 40 m periods took 0.66 s a period under Node
against the native `wsprd`'s 0.11 s (x86-64, `-C 500 -o 4`).

### jt9-wasm.tgz

`jt9-wasm.tgz` is the same FT8, FT4, FT2 and MSK144 decoders
built to WebAssembly, for a browser, a Web Worker or Node 18 or later, with
nothing else to install. They decode as `jt9` does: on every FT8, FT4, FT2 and
MSK144 recording here, at depths 1 to 3, the same output byte for byte.
Against WSJT-X's own outputs, 299 of 305 test cases are identical; in the
other six a few decodes differ (weak a-priori decodes at -25 dB, and in one
43-period run three decodes of one crowded period): WebAssembly has no
fused multiply-add and FFTW has no WebAssembly SIMD, so a few results
round differently from x86-64's in their last bits.

```
npm install https://github.com/madpsy/ubersdr_wsprd/releases/download/latest/jt9-wasm.tgz
```

```js
import createFt from "ubersdr-jt9-wasm";

const ft = await createFt();
const dec = new ft.Decoder("ft8");          // "ft8", "ft4" or "ft2"
// One period's 12 kHz audio from its start (FT8 15 s, FT4 7.5 s, FT2
// 3.75 s): a Float32Array (-1..1) or an Int16Array. utc as HHMMSS.
const r = dec.decode(samples, 193500, { depth: 2 });
for (const d of r.decodes) console.log(d.snr, d.dt, d.freq, d.message);

const msk = new ft.Decoder("msk144");       // jt9 -k: each period afresh
const m = msk.decode(samples15s, 120500, { rxFreq: 1500, tolerance: 200 });
```

Keep one `Decoder` per dial and give it every period in turn: it carries
what `jt9` carries from period to period (the hashed calls, the a7
decodes). The parameters default to WSJT-X's as its GUI runs `jt9` (blank
calls, 100-3200 Hz, depth 2); the package's README lists them all. It also
holds `jt9`'s command line for Node (`npx jt9-wasm -8 -d 2 file.wav`, and
`-k` for MSK144; not `-s`).

It is the plain code, without AVX2 or NEON, and WebAssembly is slower than
native code: on x86-64 under Node, 43 busy recorded 40 m FT8 periods at
depth 2 took 86 s against the native `jt9`'s 34 s, about 2 s a period, and
FT4 and FT2 about four times the native time. Run it in a Web Worker in a
browser so the page does not stop while it decodes.

### jtty-wasm.tgz

The JTTY receiver, `rjtty -0`'s, for JavaScript: give it the audio as it
comes and it hands back each message's updates, the same as `rjtty -0`
prints, line for line, however the audio is divided between calls. It also
holds `rjtty`'s command line for Node (`npx rjtty-wasm 4.6 0 384 1500 50
file.wav`, and `-0`). Both print what WSJT-X's own print, byte for byte, on
every case of `tests/data/rjtty`.

```
npm install https://github.com/madpsy/ubersdr_wsprd/releases/download/latest/jtty-wasm.tgz
```

```js
import createJtty from "ubersdr-jtty-wasm";

const jtty = await createJtty();
const dec = new jtty.JttyDecoder({ nsps: 384, f0: 1500, ftol: 50 });
// 12 kHz audio, any length at a time: an Int16Array or a Float32Array (-1..1).
for (const u of dec.push(samples)) console.log(u.id, u.freq, u.state, u.text);
for (const u of dec.end()) console.log(u.id, u.state, u.text);   // the audio ended
```

WebAssembly is slower than native code, and its FFTs are FFTW's plain code:
under Node on x86-64 (the inputs of [rjtty's CPU](#rjtty)) one stream took
11 to 18% of a core, about five times the native `rjtty` and three times
WSJT-X's, and 211 s of audio 17.8 s. Run it in a Web Worker in a browser.

### Building them

Building them needs Emscripten ([emsdk](https://emscripten.org/docs/getting_started/downloads.html)):
`./build.sh --wasm`, or `wasm/build.sh` alone (FFTW is fetched and built
for WebAssembly once, into `wasm/build`). `wasm/check.sh build/jt9
build/wsprd` checks them against the native programs, byte for byte: `jt9`'s
command line and the JavaScript API on every FT8, FT4, FT2 and MSK144
recording here at depths 1 to 3 (MSK144's with `--msk-swl` and `--msk-shmsg`
too), and `wsprd`'s command line and API on every WSPR
recording here under eight option sets. `wasm/check-jtty.sh` checks the
JTTY package against WSJT-X's stored outputs: `rjtty.cjs` on every case of
`tests/data/rjtty`, and the JavaScript API on every streaming case.

## Its CPU

Against WSJT-X's own `wsprd`, built from the same commit with WSJT-X's
Release flags on each machine. User CPU over six real 2-minute periods (five
on 40 m, WSJT-X's 20 m sample, all in `recordings/`) with `-C 500 -o 4 -d`,
the median of three runs; every decode the same:

| CPU for 6 periods | WSJT-X's wsprd | this wsprd | |
|---|---:|---:|---:|
| x86-64 (Ryzen 7 5700U) | 13.7 s | 1.5 s | 9.1x |
| Raspberry Pi 5 | 19.6 s | 3.4 s | 5.7x |

Period by period, side by side (user CPU, seconds; decodes the number of
`ALL_WSPR.TXT` lines, identical from both):

| Period | Decodes | x86-64: WSJT-X's | this | | Pi 5: WSJT-X's | this | |
|---|---:|---:|---:|---:|---:|---:|---:|
| 40 m, 19:14 | 3 | 2.13 | 0.22 | 9.5x | 3.03 | 0.52 | 5.8x |
| 40 m, 19:16 | 8 | 2.81 | 0.29 | 9.7x | 3.95 | 0.70 | 5.6x |
| 40 m, 19:18 | 2 | 2.00 | 0.23 | 8.6x | 2.93 | 0.50 | 5.8x |
| 40 m, 19:20 | 4 | 2.06 | 0.23 | 9.0x | 2.98 | 0.52 | 5.7x |
| 40 m, 19:22 | 4 | 1.72 | 0.19 | 9.1x | 2.49 | 0.47 | 5.3x |
| 20 m, WSJT-X's sample | 8 | 3.00 | 0.34 | 8.9x | 4.19 | 0.71 | 5.9x |
| **all six** | 29 | **13.7** | **1.5** | **9.1x** | **19.6** | **3.4** | **5.7x** |

Without AVX2 (built with `-DWSPRD_X86_ARCH=`, for an x86-64 CPU that lacks
it) the decodes are the same, and it still takes half WSJT-X's CPU; with AVX2
(the prebuilt binaries) four times less again. On the same x86-64 machine,
the same six periods:

| Period | WSJT-X's | this, without AVX2 | this, with AVX2 | AVX2's gain |
|---|---:|---:|---:|---:|
| 40 m, 19:14 | 2.13 | 0.96 | 0.25 | 3.9x |
| 40 m, 19:16 | 2.81 | 1.51 | 0.31 | 4.9x |
| 40 m, 19:18 | 2.00 | 0.96 | 0.23 | 4.1x |
| 40 m, 19:20 | 2.06 | 1.01 | 0.24 | 4.2x |
| 40 m, 19:22 | 1.72 | 0.93 | 0.22 | 4.3x |
| 20 m, WSJT-X's sample | 3.00 | 1.34 | 0.35 | 3.8x |
| **all six** | **13.7** | **6.7** | **1.6** | **4.2x** |

About 21 MB while a WSPR period decodes (140 MB for WSPR-15), freed after.
To time it yourself, on any of `recordings/`:

```
time ./build/wsprd -C 500 -o 4 -d -f 7.0386 recordings/40m-wspr-20261010-1914/261010_1914.wav
```

### jt9

Against WSJT-X's `jt9` built from the same commit with WSJT-X's Release
flags on each machine (`-p P --fst4w -f 1500 -F 100 -d 3`, with `plotspec`
and `decdata`; user and system CPU, best of three; WSJT-X's run once a
period, as it is run on files): nine periods, five real 40 m ones (busy with
WSPR, which FST4W tries and fails on), a busy generated FST4W-120 and one
each of FST4W-300, -900 and -1800; every decode the same.

| CPU for 9 periods | WSJT-X's jt9 | this jt9 | |
|---|---:|---:|---:|
| x86-64 (Ryzen 7 5700U) | 32.8 s | 4.4 s | 7.5x |
| Raspberry Pi 5 | 56.4 s | 8.5 s | 6.6x |

With `--spread exact` (WSJT-X's own spread, an FFT of twice the period's
length a decode) 10.8 s and 28.5 s. An FST4W-1800 period takes about 0.5 GB
while it decodes, WSJT-X's 1.1 GB.

FT8, against WSJT-X's FT8 decoder from the same commit with WSJT-X's
Release flags on each machine, period by period as WSJT-X decodes them
(three passes a period), CPU of the decoding alone, best of three, every
decode the same: six busy 40 m periods, six quieter 20 m ones, four of a
busy generated band and one weak generated period, at each depth:

| CPU for 17 periods | WSJT-X's | this | |
|---|---:|---:|---:|
| x86-64 (Ryzen 7 5700U), depth 1 | 7.9 s | 3.9 s | 2.1x |
| x86-64, depth 2 | 24.5 s | 9.7 s | 2.5x |
| x86-64, depth 3 | 62.8 s | 21.8 s | 2.9x |
| Raspberry Pi 5, depth 1 | 13.6 s | 8.5 s | 1.6x |
| Raspberry Pi 5, depth 2 | 46.5 s | 21.8 s | 2.1x |
| Raspberry Pi 5, depth 3 | 125.2 s | 50.4 s | 2.5x |

A busy 40 m period at depth 2 takes 0.67 s on the x86-64 machine (WSJT-X's
1.62 s), 1.53 s on the Pi 5 (3.08 s).

FT4 the same way (one decoder call a 7.5 s period): eight recorded 40 m
periods, eight 20 m ones, two of a crowded generated band and two weak or
empty generated ones, at each depth (a different x86-64 machine from the
tables above):

| CPU for 20 periods | WSJT-X's | this | |
|---|---:|---:|---:|
| x86-64 (Ryzen 9 3900X), depth 1 | 0.50 s | 0.14 s | 3.7x |
| x86-64, depth 2 | 2.08 s | 0.72 s | 2.9x |
| x86-64, depth 3 | 3.70 s | 0.86 s | 4.3x |
| Raspberry Pi 5, depth 1 | 0.90 s | 0.34 s | 2.6x |
| Raspberry Pi 5, depth 2 | 3.97 s | 1.90 s | 2.1x |
| Raspberry Pi 5, depth 3 | 7.26 s | 2.22 s | 3.3x |

Like WSJT-X's, `jt9 -5` reads its FFTs' plans back from `jt9_wisdom.dat`
(in `-a`'s directory); its first run there plans them afresh, about half a
second on x86-64, and every run after starts at once.

FT2 the same way (one decoder call a 3.75 s period, as improved's GUI
makes it), against WSJT-X improved 3.2.0's own `jt9` built with its
Release flags on each machine: sixteen recorded 40 m periods (with no FT2
in them), four of a crowded generated band and five weak, faded or empty
generated ones, at each depth (improved's FT4 finds a few decodes more or
less on them; the hybrid reference above, every decode the same, takes
3.6x, 3.4x and 5.6x this one's CPU on x86-64, 2.6x, 2.4x and 4.4x on the
Pi):

| CPU for 25 periods | improved's jt9 | this | |
|---|---:|---:|---:|
| x86-64 (Ryzen 9 3900X), depth 1 | 1.34 s | 0.32 s | 4.2x |
| x86-64, depth 2 | 2.29 s | 0.54 s | 4.2x |
| x86-64, depth 3 | 4.22 s | 0.70 s | 6.0x |
| Raspberry Pi 5, depth 1 | 2.52 s | 0.85 s | 3.0x |
| Raspberry Pi 5, depth 2 | 4.29 s | 1.48 s | 2.9x |
| Raspberry Pi 5, depth 3 | 8.68 s | 1.84 s | 4.7x |

Run on files (`jt9 --ft2`, each program's whole run, no wisdom file for
either), 239 recorded 40 m periods in one run take 3.5 s against
improved's 14.2 s at depth 2 (4.0x) and 4.4 s against 28.6 s at depth 3
(6.5x); a single file, mostly FFTW's planning, 0.51 s against 0.69 s.

MSK144 takes about a quarter of WSJT-X's CPU: every run of `tests/data/msk144`
once, one file a process as WSJT-X runs it (278 processes, `-d 1` and `-d 3`
among the options, the runs with `--msk-shmsg`, `--msk-swl` or `--feed` and
the odd WAVs WSJT-X 3.0.2 reads differently left out), single thread
(`OMP_NUM_THREADS=1`), `scripts/msk144-cpu.sh`, three sweeps each, both
programs in the `wsjtx-oracle` image (Ubuntu 24.04), each on a core of its
own of an AMD Ryzen 9 3900X:

| 278 runs, user CPU, three sweeps | seconds |
|---|---:|
| this `jt9` | 72.3 to 72.9 |
| WSJT-X 3.2.0-rc1's `jt9` (567ad29ce), Release | 305.3 to 307.5 |

That is 4.2 times less. Most of the gain is in `msk144_freq_search`, eight
trial frequencies stepped side by side and the correlation's lags vectorised,
and in the LDPC decoder, its messages kept by edge and `tanh` taken eight at a
time: each value computed from the same operands in the same order as
WSJT-X's, so the output stays the same.

### rjtty

Against WSJT-X 3.3.0-beta13's `rjtty`, built by WSJT-X's own CMake with its
Release flags, on an x86-64 machine (Ryzen 9 3900X): user CPU as a share of
one core for the audio's length (`rjtty 4.6 0 384 1500 FTOL *.wav`, the best
of five runs), on WSJT-X's JTTY sample and three busy generated sets of
`recordings/rjtty-sim`; every line printed the same.

| Input | ftol 50: WSJT-X's | this | | ftol 1300: WSJT-X's | this | |
|---|---:|---:|---:|---:|---:|---:|
| WSJT-X's sample (one message, 30 s) | 3.35% | 2.04% | 1.6x | 3.98% | 2.27% | 1.8x |
| q384-busy (five signals in 1200-1800 Hz) | 3.76% | 2.20% | 1.7x | 4.86% | 2.53% | 1.9x |
| q384-wide (ten across 300-2700 Hz) | 5.12% | 2.96% | 1.7x | 7.87% | 3.60% | 2.2x |
| s384-hd (one message, a disturbed channel) | 4.61% | 2.49% | 1.9x | 5.72% | 2.82% | 2.0x |

Each run includes planning its FFTs (FFTW_MEASURE, as WSJT-X's does: neither
keeps wisdom between runs), a fixed cost, so over a longer recording the
share falls: 211 s of audio took 3.0 s (1.4%). `rjtty -0` takes about a fifth
more than `rjtty` on the same audio (3.6 s for those 211 s): it decodes each
quarter frame as it comes, where `rjtty` has the whole file.

## Building it

Most users only need a prebuilt binary from
[the latest release](https://github.com/madpsy/ubersdr_wsprd/releases/tag/latest) (see
[Download](#download)); building is for another platform, or to change or
check the code.

On Debian, Ubuntu or Raspberry Pi OS:

```
sudo apt install build-essential cmake pkg-config libfftw3-dev git
git clone https://github.com/madpsy/ubersdr_wsprd.git
cd ubersdr_wsprd
./build.sh
```

That builds for the machine it runs on, x86-64 or arm64 (a Pi builds its own
in a few minutes): `build/wsprd`, `build/jt9` and `build/rjtty`, and stripped, in
`build/dist`. `./build.sh --rjtty` builds `rjtty` alone, and
`--only wsprd`, `--only jt9` or `--only rjtty` with any build that program
alone. Where Docker is
usable it builds in Ubuntu 24.04 (`docker/linux.Dockerfile`), so the programs
also run on systems older than yours; `BUILD_NATIVE=1 ./build.sh` builds on
yours as it is. Or by hand:

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

FFTW is linked into the binary (`libfftw3-dev`'s static library); add
`-DWSPRD_STATIC_FFTW=OFF` to link the shared one instead.

On an x86-64 CPU without AVX2, build for the compiler's baseline instead
(the same decodes, slower):

```
cmake -B build -DCMAKE_BUILD_TYPE=Release -DWSPRD_X86_ARCH=
cmake --build build
```

A 32-bit ARM system (`armv7l`) builds the plain code by itself.

The compiler must be GCC 9 or later, or Clang: some decoder code uses
their vector extensions (`__builtin_convertvector` among them). MSVC
cannot build it; the Windows build uses mingw-w64's GCC.

**Windows**, cross-compiled on Linux with Docker (mingw-w64, FFTW built in,
so `wsprd.exe` and `jt9.exe` are one file each that need nothing beside them):

```
./build.sh --windows
```

They land in `build/dist/wsprd-windows-x86_64.exe` and
`jt9-windows-x86_64.exe`, and when `wine` is installed they are checked:
`wsprd.exe` decodes as the Linux build does, and `jt9.exe` prints and writes
what WSJT-X's `jt9` does on every case of `tests/data/fst4w`,
`tests/data/ft8`, `tests/data/ft4` and `tests/data/ft2` (the hybrid's, for
FT2) whose inputs are there (`scripts/jt9-wine-check.sh`; `fort.52`, the
spread's debug spectrum, to within its last printed digit: Windows' maths
library and FFTW's build round differently). FT8's, FT4's and FT2's are
byte for byte, and so are MSK144's. FFTW for Windows is built
with Ubuntu's SIMD set (SSE2 and AVX) for that.

Build with the settings in `CMakeLists.txt`: the decoder's files are
compiled with no fused multiply-adds (`-ffp-contract=off`), as WSJT-X's own
build rounds them, on every platform; that is part of what keeps the decodes
the reference's.

## Checking it against WSJT-X's own

```
./build.sh --check
```

checks the build against WSJT-X's own outputs stored in `tests/data`,
nothing of WSJT-X built, in a few minutes: `scripts/wsprd-stored-check.sh`
runs `wsprd` on every case in `tests/data/wsprd/cases` as WSJT-X's was run
(stdout, the files written and the exit statuses byte for byte), and
`scripts/jt9-wine-check.sh` runs `jt9` on every stored FST4W, FT8, FT4, FT2
and MSK144 case whose inputs are here (367 of the 395 MSK144 runs that have a reference, and the 3 float runs, 370 in all: the other 28
use odd WAV files that only `--deep-check` makes; the script counts and prints
them). The same script checks `jt9.exe` under wine.
`scripts/rjtty-check.sh` runs `rjtty` on every case in `tests/data/rjtty`
as WSJT-X 3.3.0-beta13's was run (stdout, stderr and the exit status byte for
byte), and `rjtty -0` on every streaming case, against the NDJSON WSJT-X's
receive context printed from the same audio (`scripts/rjtty-oracle.sh` built
WSJT-X's in Docker and made the cases; `scripts/rjtty-stream-oracle.f90`
drives its receive context from WAV files); `rjtty.exe` is checked the same
under wine.
`scripts/float-input-check.sh` writes each 16-bit recording again as 32-bit
float, the same samples, and requires `wsprd` (under four option sets) and
`jt9 --fst4w` to leave the same files from it, byte for byte, and `jt9 --msk144` under
every command line of the MSK144 corpus that reads 16-bit recordings, including the
runs with several files and `--feed`, which carry state from file to file.
`scripts/ft-float-feed-check.sh` decodes each FT8, FT4 and FT2 recording set as
one run (one decoder for its files, in order) under three option sets, from
the 16-bit files, from their float copies, and through `--feed` from each,
and requires every way to print what jt9 prints from the 16-bit files, and
leave the same `decoded.txt`, byte for byte. On 64-bit ARM a few of jt9's outputs differ in known ways, FFTW's
NEON code rounding differently from its AVX code the stored outputs were
made with (the spread's debug spectrum, `fort.52`, in its last digits; one
weak FT8 decode in three short periods): each is listed with its exact ARM
output in `tests/data/jt9-arm64-accepted.txt`, and the check counts those
as accepted, not as failures; any other difference still fails it. The deep check builds WSJT-X's own programs and runs them beside
these on every option and recording:

```
sudo apt install gfortran
git clone https://github.com/wsjtx/wsjtx ~/repos/wsjtx && git -C ~/repos/wsjtx checkout 567ad29ce
./build.sh --deep-check
```

`scripts/wsprd-oracle.sh --build-only` builds WSJT-X's `wsprd` from its
source with WSJT-X's Release flags (`WSJTX=` another checkout), and
`scripts/wsprd-compare.sh` runs both side by side, each in fresh
directories, comparing everything they print and write byte for byte:

- every case in `tests/data/wsprd/cases`: the WSJT-X sample, the five 40 m
  periods, synthetic periods (SNR sweeps down to where Fano gives up and the
  OSD takes over, crowds past the 50-decode cap, drift, hashed and compound
  calls, WSPR-15), each under many option sets, seeded hash tables, runs in
  sequence in one data directory, read-only files (see its README);
- the command line: no arguments, bad and missing options, clustered flags
  and attached values, operands anywhere, `--`, missing and misnamed files,
  `-a` directories, odd values, `-m`, `-0`;
- every recording under each option alone and the common sets.

802 cases, all identical (only `wspr_timer.out`'s times, which are the
clock's, are compared by their shape).

For `jt9` (Docker needed): `scripts/fst4w-oracle.sh --sim-only` builds
WSJT-X's `jt9` with WSJT-X's own CMake in a container
(`docker/wsjtx-oracle.Dockerfile`) and makes the generated inputs
(`recordings/fst4w-sim`: FST4W of every period and type, hashed calls, weak
and faded signals, with WSPR beside them; and WSJT-X's own FST4W-1800 sample),
and `scripts/jt9-compare.sh` runs both, comparing stdout, stderr, the exit
status and every file written, byte for byte: every case in
`tests/data/fst4w/cases`, the command line (bad, missing and attached
values, long options, `--`, odd and broken WAV files, every option's
values), and every recording. For FT8 the same on the cases of
`tests/data/ft8` and every FT8 recording in `recordings/` (generated
periods: QSOs, crowded and weak bands, every message type, signals late
and at the band's edges; WSJT-X's own FT8 sample and a recorded period;
and the file-mode inputs: a-priori decoding on my and his call at every
QSO progress, contest modes, short and odd WAVs, sequences), at several
depths and options, and FT8's command line (every option's values, odd
and broken WAV files, calls and grids as Fortran reads them, several files
in a run). For FT4 likewise (`tests/data/ft4` and every FT4 recording in
`recordings/`: generated periods, WSJT-X's own FT4 sample and eight
recorded 40 m periods; a-priori decoding at every QSO progress, the
contest modes, short WAVs, sequences, the command line with `-5`). FT2's
reference is not WSJT-X's `jt9` but the hybrid `ft2-jt9` (improved
3.2.0's FT2 code built into the `567ad29ce` tree, [jt9: FT2](#jt9-ft2)),
which `--deep-check` does not build: the 19 `jt9 --ft2` cases of
`tests/data/ft2` (generated FT2 periods and twenty recorded 40 m
periods: sequences, a-priori decoding with calls, the defaults, short,
late and quiet periods, the band's edges) are checked against its outputs
stored there, and FT2's other cases (every generated period at each
depth, odd WAVs and cuts around the 34,560 samples read, the command line
with `--ft2`) run only with that `jt9` given as `scripts/jt9-compare.sh`'s
second program, and are skipped otherwise (230 of them). Over 650
cases run by `--deep-check`, every one identical on x86-64 Linux (25 FT8 cases
that need recorded periods not included here are skipped). Against the
hybrid itself all 468 of FT2's cases, with 239 recorded 40 m periods, were
identical. For MSK144, `scripts/msk144-oracle.sh` builds WSJT-X's `jt9` and `msk144sim`
at the same commit in the same container and makes the corpus in
`tests/data/msk144` (395 runs with a reference, 398 with our float cases, listed in its `README.md`): simulated pings
across SNR, frequency, width, number and period, WSJT-X's samples, 21 real
slots, odd WAV files, several files in one run, MSK40 and SWL. `--deep-check`
runs every one beside the reference, and all 398 match on x86-64 Linux. The
runs with several files and `--feed` compare against outputs stored from one
reference process per file; the runs with `--msk-shmsg` and `--msk-swl`,
against outputs stored from a copy of the reference patched to read the two
switches from the environment. `scripts/msk144-piece-check.sh` checks the
parts one by one (`ldpc`, `frontend`, `sync`, `frame` and `msk40`) against
Fortran oracles built from the reference's own routines, comparing their
intermediate values as well as their results. `scripts/msk144-ab-302.sh`
runs WSJT-X 3.0.2's `jt9` over the same corpus
([tests/data/msk144/AB-3.0.2.md](tests/data/msk144/AB-3.0.2.md)).
On
arm64 FFTW's NEON code rounds the spread's debug spectrum (`fort.52`)
differently in its last printed digit, and a few FT8 decodes near a
threshold (see [jt9: FT8](#jt9-ft8)); everything else is the same.

On another platform than x86-64 Linux, FFTW's code paths differ, so a .wav's
first transforms differ in their last bits; no WSPR or FST4W decode differed
in any case.

## What is here

| | |
|---|---|
| `src/wsprd.cpp`, `wsprd_fano.cpp`, `wsprd_unpack.cpp`, `wsprd_osd.cpp` | the decoder: WSJT-X's `wsprd.c`, `fano.c`, `wsprd_utils.c`/`wsprsim_utils.c` and `osdwspr.f90`/`indexx.f90` (each file's head says what changed and why) |
| `src/wsprd_files.cpp` | its command line, files and output: `wsprd.c`'s `main()` |
| `src/wsprd_main.cpp` | the program |
| `src/fft.cpp`, `fft_wisdom.cpp` | a small FFTW wrapper, for the spread |
| `src/fst4w*.cpp` | jt9's FST4W decoder: WSJT-X's `fst4_decode.f90` and what it calls (`get_fst4_bitmetrics`, `decode240_74`, `osd240_74`, `packjt77`'s unpacking, `gen_fst4wave`...) |
| `src/ft8*.cpp`, `packjt77.cpp` | jt9's FT8 decoder: WSJT-X's `ft8_decode.f90` and what it calls (`sync8`, `ft8b`, `decode174_91`, `osd174_91`, `subtractft8`, `ft8_a7`, `ft8_a8`, `packjt77`), and the maths library's functions it uses (`ft8_maths.cpp`) |
| `src/ft4*.cpp` | jt9's FT4 decoder: WSJT-X's `ft4_decode.f90` and what it calls (`getcandidates4`, `sync4d`, `get_ft4_bitmetrics`, `subtractft4`, `gen_ft4wave`), on FT8's LDPC decoder, `packjt77` and maths |
| `src/ft2*.cpp` | WSJT-X improved's FT2: its decoder's FT2 branch (the audio stretched 2x, FT2's sizes and threshold) and `ft2_decoded`'s output, on the FT4 decoder |
| `src/msk144*.cpp`, `msk40.cpp`, `msk_frontend.cpp` | jt9's MSK144 decoder: WSJT-X's `decode_msk144.f90`, `mskrtd.f90` and what they call (`msk144spd`, `msk144sync`, `msk144decodeframe`, `bpdecode128_90`, `msk144signalquality`, `analytic`), with MSK40's `msk40spd`, `msk40sync`, `msk40decodeframe` and `bpdecode40`; on `packjt77` and FT8's LDPC and maths |
| `src/jt9_cli.cpp`, `fst4w_jt9.cpp`, `ft8_jt9.cpp`, `ft4_jt9.cpp`, `ft2_jt9.cpp`, `msk144_jt9.cpp`, `jt9_main.cpp` | jt9's command line, files and output: `jt9.f90`, `decoder.f90`, `options.f90` |
| `src/rjtty.cpp`, `rjtty_cli.cpp`, `rjtty_main.cpp`, `jtty_codec.cpp`, `jtty_viterbi.cpp` | the JTTY receiver: WSJT-X 3.3.0-beta13's `lib/jtty` (`jtty_mdecode`, its receive context, `subtract_jtty`, the code and list decoder), and `rjtty`'s command line, `rjtty.f90` |
| `wasm/` | the WebAssembly builds: `build.sh`, the JavaScript APIs (`src/ft_wasm.cpp`, `src/wspr_wasm.cpp`), the packages' files and the check against the native programs |
| `scripts/` | the comparisons with WSJT-X's `wsprd` and `jt9`, and the synthetic periods' generators |
| `tests/data/rjtty` | WSJT-X's `rjtty`'s and receive context's outputs, case by case, and the inputs' checksums |
| `tests/data/wsprd`, `tests/data/fst4w`, `tests/data/ft8`, `tests/data/ft4`, `tests/data/ft2`, `tests/data/msk144` | WSJT-X's `wsprd`'s and `jt9`'s outputs (the hybrid's for FT2), case by case, and wsprd's synthetic inputs; for MSK144 also `AB-3.0.2.md`, the differences of WSJT-X 3.0.2 |
| `recordings/` | the six real WSPR periods, and FT8's, FT4's, FT2's and MSK144's inputs |

## Credits and licence

The original works are the WSJT-X project's, and the credit for the decoder
is theirs: <https://wsjt.sourceforge.io/wsjtx.html>. In particular
`wsprd.c`, Copyright 2001-2018 Joe Taylor, K1JT, with much of it by Steven
Franke, K9AN, 2014-2018; `fano.c`, Phil Karn, KA9Q, 1994; `osdwspr.f90`,
Steven Franke and Joe Taylor; FST4W's `fst4_decode.f90` and its routines,
Steven Franke, K9AN, and Joe Taylor, K1JT; FT8's `ft8_decode.f90`,
`sync8.f90`, `ft8b.f90`, `decode174_91.f90`, `osd174_91.f90` and
`subtractft8.f90`, and FT4's `ft4_decode.f90` and its routines, Joe
Taylor, K1JT, and Steven Franke, K9AN;
`packjt77.f90`, Joe Taylor, Steven Franke and the WSJT-X developers; FT2's
code, WSJT-X improved 3.2.0, Uwe Risse, DG2YCB, and the WSJT-X developers;
MSK144's `decode_msk144.f90`, `mskrtd.f90`, `msk144spd.f90`,
`msk144sync.f90`, `msk144decodeframe.f90`, `bpdecode128_90.f90` and the MSK40
routines, Joe Taylor, K1JT, and Steven Franke, K9AN, and the call hash,
`lookup3.c`, Bob Jenkins, 2006, public domain; JTTY's `lib/jtty`, Joe
Taylor, K1JT, and the WSJT-X developers. The
maths functions in `src/ft8_maths.cpp` are the GNU C Library's (LGPL 2.1
or later).

ONNX Runtime is Microsoft's (MIT licence; only its C API headers are here, in
`vendor/onnxruntime`, and its library ships unchanged in the
`onnxruntime-<platform>` archives).

This code is released under the same licence as WSJT-X, the GNU General
Public License, version 3 (`LICENSE`).
