#!/usr/bin/env bash
# Build wsprd, jt9 and rjtty.
#
#   ./build.sh            build wsprd and jt9 for this machine, Linux on
#                         x86-64 or arm64 (a Raspberry Pi too): build/wsprd,
#                         build/jt9, and stripped, build/dist/wsprd-linux-<arch>
#                         and build/dist/jt9-linux-<arch>
#   ./build.sh --windows  the same, and wsprd.exe and jt9.exe for 64-bit Windows,
#                         cross-compiled here on Linux in Docker (mingw-w64):
#                         build/dist/wsprd-windows-x86_64.exe, checked under
#                         wine when it is installed; it runs in the background
#                         once the Linux build is done, beside the checks and
#                         the WebAssembly build (its output: build/windows.log)
#   ./build.sh --check    the same as ./build.sh, then this wsprd and jt9
#                         against WSJT-X's own's stored outputs, byte for byte
#                         (scripts/wsprd-stored-check.sh, scripts/jt9-wine-check.sh
#                         run natively; about four minutes, nothing of WSJT-X
#                         built), and their 32-bit float input against the same
#                         samples as 16-bit (scripts/float-input-check.sh). On arm64 jt9's known differences (FFTW's
#                         NEON rounding: tests/data/jt9-arm64-accepted.txt)
#                         print as "accepted" and pass; only "differs:"
#                         fails
#   ./build.sh --deep-check
#                         the same as ./build.sh, then this wsprd and jt9
#                         run beside WSJT-X's own, built here, on every option
#                         and recording (scripts/wsprd-compare.sh,
#                         scripts/jt9-compare.sh; longer)
#   ./build.sh --wasm     the same, and jt9's FT8, FT4, FT2 and MSK144 decoders and
#                         wsprd for JavaScript (WebAssembly, Emscripten:
#                         wasm/build.sh): build/dist/jt9-wasm.tgz and
#                         wsprd-wasm.tgz, checked against this jt9 and
#                         wsprd (wasm/check.sh)
#   ./build.sh --rjtty    rjtty alone (WSJT-X's JTTY receiver): build/dist-rjtty/rjtty-linux-<arch>,
#                         checked against WSJT-X's rjtty's and receive
#                         context's stored outputs (scripts/rjtty-check.sh);
#                         with --windows also rjtty-windows-x86_64.exe
#                         (checked the same under wine), with --wasm also
#                         jtty-wasm.tgz (wasm/check-jtty.sh). Nothing of wsprd
#                         or jt9 is built
#   ./build.sh --only jt9 (or wsprd, or rjtty)
#                         with any of the above but --rjtty and --deep-check: that program
#                         alone built, checked and put in build/dist
#   ./build.sh --version TAG
#                         built as release TAG (wsprd --version, jt9 -v); otherwise
#                         dev-<commit>
#
# Releases (the maintainer's):
#   ./build.sh --release [TAG]
#                         --check, --windows and --wasm (--deep-check too when given),
#                         then release both as TAG on
#                         GitHub (default vYYYY.MM.DD, with -2, -3... if that
#                         is taken), and as the release "latest" (its tag
#                         moved to TAG's commit, its files replaced): the
#                         newest's files always at
#                         .../releases/download/latest/<file>. Earlier
#                         releases are kept.
#   ./build.sh --release [TAG] --only jt9 (or wsprd, or rjtty)
#                         a release with that program alone new: only it is
#                         built and checked, and the other programs' files are
#                         those of the release "latest" holds, byte for byte;
#                         the notes say which release and commit each is of. Its
#                         arm64 file joins as ever, by --add-built, from a
#                         build made with --only and --version TAG (until then
#                         the release has none for it, never the old one)
#   ./build.sh --add-built TAG DIR
#                         no build: add the wsprd and jt9 another machine built (a
#                         copy of its build/dist, made with --version TAG) to
#                         release TAG, and to "latest" while that is TAG: an
#                         arm64 build from a Pi, for one (with its rjtty too)
#   ./build.sh --add-rjtty TAG DIR
#                         no build: add the rjtty files in DIR (a --rjtty
#                         build's build/dist-rjtty, from a pushed commit) to
#                         release TAG, and to "latest" while that is TAG, the
#                         release's SHA256SUMS-rjtty and notes brought up to date
#
# The deep check needs WSJT-X's source at the decoder's commit (WSJTX, default
# ~/repos/wsjtx, at 567ad29ce; scripts/wsprd-oracle.sh --build-only builds its
# wsprd with WSJT-X's Release flags; scripts/fst4w-oracle.sh builds its jt9
# with WSJT-X's own CMake in Docker, and makes jt9's inputs) and takes some
# minutes (jt9's the longer, building WSJT-X); WSPRD_SKIP_COMPARE=1 leaves
# wsprd's out, JT9_SKIP_COMPARE=1 jt9's. Publishing needs the GitHub CLI logged
# in (gh auth login), a clean working tree and HEAD pushed, so what is
# released is a commit on GitHub; Windows needs Docker; WebAssembly Emscripten
# (emsdk: EMSDK, default ~/emsdk; or Docker, in emsdk's image: EMSDK_IMAGE) and
# Node.
#
# The Linux programs are built in Ubuntu 24.04 (docker/linux.Dockerfile) when
# Docker is usable, whatever this machine runs: a program needs at least the
# glibc it was linked against, and 24.04's (2.39) is the newest a release may
# ask for. BUILD_NATIVE=1, or no Docker: on this machine as it is, which needs
# (Debian or Ubuntu) cmake, g++, pkg-config and libfftw3-dev. The deep check
# needs gfortran and Docker.
set -euo pipefail

cd "$(dirname "$0")"
root=$(pwd)
build=$root/build

release=false
windows=false
wasm=false
check=false
deep=false
rjtty_only=false
only=""
added=""
added_rjtty=""
tag=""
version=""
while [ $# -gt 0 ]; do
    case "$1" in
        --release)
            release=true
            if [ $# -gt 1 ] && [ "${2#-}" = "$2" ]; then tag=$2; shift; fi
            ;;
        --windows) windows=true ;;
        --wasm) wasm=true ;;
        --check) check=true ;;
        --deep-check) deep=true ;;
        --rjtty) rjtty_only=true ;;
        --only)
            case "${2:-}" in
                wsprd|jt9|rjtty) only=$2 ;;
                *) echo "--only needs wsprd, jt9 or rjtty" >&2; exit 2 ;;
            esac
            shift
            ;;
        --add-rjtty)
            [ $# -gt 2 ] || { echo "--add-rjtty needs the release's tag and a directory" >&2; exit 2; }
            tag=$2
            added_rjtty=$3
            shift 2
            ;;
        --version)
            [ $# -gt 1 ] || { echo "--version needs the release's tag" >&2; exit 2; }
            version=$2
            shift
            ;;
        --add-built)
            [ $# -gt 2 ] || { echo "--add-built needs the release's tag and a directory" >&2; exit 2; }
            tag=$2
            added=$3
            shift 2
            ;;
        -h|--help)
            sed -n '2,/^set -euo/p' "$root/$(basename "$0")" | sed '$d' | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            echo "unknown argument: $1 (see --help)" >&2
            exit 2
            ;;
    esac
    shift
done
if $release; then windows=true; wasm=true; check=true; fi
if $release && $rjtty_only; then
    echo "--rjtty builds rjtty alone; --add-rjtty adds it to a release" >&2
    exit 2
fi
if [ -n "$only" ] && { $rjtty_only || $deep || [ -n "$added$added_rjtty" ]; }; then
    echo "--only goes with a build or --release, without --rjtty and --deep-check (--add-built sees from DIR what it holds)" >&2
    exit 2
fi
if $release && [ -n "$version" ]; then
    echo "--version is for a plain build; a release is built as its tag" >&2
    exit 2
fi

say() { printf '\n== %s\n' "$*"; }
wants() { [ -z "$only" ] || [ "$only" = "$1" ]; }  # wants PROGRAM: is it being built?

# Emscripten's image, where it is not installed (wasm/build.sh).
export EMSDK_IMAGE=${EMSDK_IMAGE:-emscripten/emsdk:6.0.13}

# The Linux build: in Ubuntu 24.04 (docker/linux.Dockerfile) when Docker is
# usable, at the same path, as this user; else on this machine.
max_glibc=2.39
native=${BUILD_NATIVE:-${RJTTY_NATIVE:-0}}
in_docker=false
if [ "$native" != 1 ] && command -v docker >/dev/null && docker info >/dev/null 2>&1; then in_docker=true; fi
linux_build() {  # linux_build DIR TARGET [CMAKE OPTION...]: TARGET (all for every one) in DIR
    local dir=$1 target=$2 run=(); shift 2
    if $in_docker; then
        docker build -q -t ubersdr-wsprd-linux -f "$root/docker/linux.Dockerfile" "$root/docker" >/dev/null
        run=(docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$root:$root" -w "$root" ubersdr-wsprd-linux)
    fi
    "${run[@]}" cmake -S "$root" -B "$dir" -DCMAKE_BUILD_TYPE=Release "$@"
    "${run[@]}" cmake --build "$dir" --target "$target" -j "$(nproc)"
}
linux_built_on() {
    local here; here=$(. /etc/os-release && echo "$PRETTY_NAME")
    if $in_docker; then echo "Ubuntu 24.04 (in Docker, on $here)"; else echo "$here"; fi
}
glibc_check() {  # glibc_check PROGRAM: refused when it needs a newer glibc than a release may
    local needs
    needs=$(objdump -T "$1" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -1)
    echo "$(basename "$1") needs glibc $needs or newer"
    if [ "$(printf '%s\n' "$needs" "$max_glibc" | sort -V | tail -1)" != "$max_glibc" ]; then
        echo "$(basename "$1") needs glibc $needs, newer than Ubuntu 24.04's $max_glibc: build it with Docker usable" >&2
        return 1
    fi
}

# wsprd's or jt9's files for one platform (linux-x86_64, linux-aarch64,
# windows-x86_64, wasm), the program first (rjtty's are apart: rjtty_files).
program_files() {  # program_files PROGRAM PLATFORM
    case "$1:$2" in
        *:wasm) echo "$1-wasm.tgz" ;;
        wsprd:windows-*) echo "wsprd-$2.exe" ;;
        wsprd:*) echo "wsprd-$2" ;;
        jt9:windows-*) echo "jt9-$2.exe onnxruntime-$2.zip ft8nn-jt9.onnx" ;;
        jt9:*) echo "jt9-$2 onnxruntime-$2.tgz ft8nn-jt9.onnx" ;;
    esac
}
platform_files() {  # platform_files DIR PLATFORM: those of the programs DIR holds
    local p names
    for p in wsprd jt9; do
        names=$(program_files "$p" "$2")
        [ -f "$1/${names%% *}" ] && echo "$names"
    done
    return 0
}
platform_sums() {  # platform_sums DIR PLATFORM: its SHA256SUMS-PLATFORM (none for no files)
    local names; names=$(platform_files "$1" "$2")
    rm -f "$1/SHA256SUMS-$2"
    # shellcheck disable=SC2086
    [ -z "$names" ] || (cd "$1" && sha256sum -- $names > "SHA256SUMS-$2")
}
# A dist directory's files for one platform, to upload. The model,
# ft8nn-jt9.onnx, is in every platform's SHA256SUMS but uploaded once.
dist_assets() {
    local f
    for f in $(platform_files "$1" "$2"); do [ "$f" = ft8nn-jt9.onnx ] || echo "$1/$f"; done
    echo "$1/SHA256SUMS-$2"
}

# jt9 --nn's ONNX Runtime: loaded only for --nn, from beside jt9 or the
# library path. It is not built into jt9, which some run afresh every cycle:
# a release carries Microsoft's official library for each platform (checked
# by its SHA-256) as onnxruntime-<platform>.tgz or .zip, to unpack beside
# jt9, and the model, ft8nn-jt9.onnx.
ORT_VERSION=1.31.1
ort_pack() {  # ort_pack PLATFORM DIST: DIST/onnxruntime-PLATFORM.tgz or .zip
    local platform=$1 dist=$2 plat ext sha lib out
    case "$platform" in
        linux-x86_64) plat=linux-x64 ext=tgz lib=libonnxruntime.so.$ORT_VERSION out=libonnxruntime.so.1
            sha=c849e36a1ef3e22d4ff217b9d1ce4a3cf5b9467b975610913ae959ad5b16bdc9 ;;
        linux-aarch64) plat=linux-aarch64 ext=tgz lib=libonnxruntime.so.$ORT_VERSION out=libonnxruntime.so.1
            sha=5317505e2da99be65f8e2775ba3c2afd6d2961fd78aba1bd8f56159f48820c78 ;;
        windows-x86_64) plat=win-x64 ext=zip lib=onnxruntime.dll out=onnxruntime.dll
            sha=5869e26bb25314375f2d5ef1877e3ea06b1543d6c710e6e4a1ec2f7177ab4b2c ;;
        *) echo "no ONNX Runtime release for $platform" >&2; exit 1 ;;
    esac
    local name=onnxruntime-$plat-$ORT_VERSION cache=${XDG_CACHE_HOME:-$HOME/.cache}/ubersdr-wsprd t
    mkdir -p "$cache"
    # The repository's copy (third_party/onnxruntime), else the cache, else Microsoft's release.
    if echo "$sha  $root/third_party/onnxruntime/$name.$ext" | sha256sum --quiet -c >/dev/null 2>&1; then
        cache=$root/third_party/onnxruntime
    elif ! echo "$sha  $cache/$name.$ext" | sha256sum --quiet -c >/dev/null 2>&1; then
        echo "fetching ONNX Runtime $ORT_VERSION ($plat)"
        curl -fsSL -o "$cache/$name.$ext.part" \
            "https://github.com/microsoft/onnxruntime/releases/download/v$ORT_VERSION/$name.$ext"
        echo "$sha  $cache/$name.$ext.part" | sha256sum --quiet -c ||
            { echo "$name.$ext is not ONNX Runtime's release (SHA-256 differs)" >&2; exit 1; }
        mv "$cache/$name.$ext.part" "$cache/$name.$ext"
    fi
    t=$(mktemp -d)
    case "$ext" in
        tgz) tar xzf "$cache/$name.$ext" -C "$t" "$name/lib/$lib" "$name/LICENSE" "$name/ThirdPartyNotices.txt" ;;
        zip) unzip -q "$cache/$name.$ext" "$name/lib/$lib" "$name/LICENSE" "$name/ThirdPartyNotices.txt" -d "$t" ;;
    esac
    mkdir "$t/p"
    cp "$t/$name/lib/$lib" "$t/p/$out"
    cp "$t/$name/LICENSE" "$t/p/onnxruntime-LICENSE.txt"
    cp "$t/$name/ThirdPartyNotices.txt" "$t/p/onnxruntime-ThirdPartyNotices.txt"
    # Windows: the Visual C++ runtime onnxruntime.dll needs (Microsoft's DLLs, third_party/vcruntime), beside it:
    # Windows has none until something installs it.
    local vcrt=()
    if [ "$ext" = zip ]; then
        vcrt=(msvcp140.dll msvcp140_1.dll vcruntime140.dll vcruntime140_1.dll)
        (cd "$root/third_party/vcruntime" && cp "${vcrt[@]}" "$t/p/")
    fi
    rm -f "$dist/onnxruntime-$platform.$ext"
    case "$ext" in
        tgz) tar czf "$dist/onnxruntime-$platform.tgz" --owner=0 --group=0 -C "$t/p" "$out" onnxruntime-LICENSE.txt onnxruntime-ThirdPartyNotices.txt ;;
        zip) (cd "$t/p" && zip -qX "$dist/onnxruntime-$platform.zip" "$out" "${vcrt[@]}" onnxruntime-LICENSE.txt onnxruntime-ThirdPartyNotices.txt) ;;
    esac
    rm -rf "$t"
}

# jt9 -8 --nn with the packed library beside it, on a real FT8 period: it
# must load and decode at least what jt9 without it does.
# nn_check JT9 LIBDIR WORK [wine]
nn_check() {
    local jt9=$1 libdir=$2 work=$3 run=() wav=$root/recordings/ft8-real/261012_125100.wav plain nn
    # wine: its own Visual C++ runtime off, so the packed one must be what is loaded (as on a Windows without it)
    [ "${4:-}" = wine ] && run=(env WINEPREFIX="$build/wineprefix" WINEDEBUG=-all
        WINEDLLOVERRIDES="msvcp140,msvcp140_1,vcruntime140,vcruntime140_1=n" wine)
    rm -rf "$work"; mkdir -p "$work/plain" "$work/nn"
    cp "$jt9" "$libdir"/* "$root/models/ft8nn-jt9.onnx" "$work/nn/"
    cp "$jt9" "$work/plain/"
    plain=$(cd "$work/plain" && "${run[@]}" "./$(basename "$jt9")" -8 -d 3 "$wav" | tr -d '\r' | grep -vc '<DecodeFinished>')
    nn=$(cd "$work/nn" && "${run[@]}" "./$(basename "$jt9")" -8 -d 3 --nn ft8nn-jt9.onnx "$wav" | tr -d '\r' | grep -vc '<DecodeFinished>')
    [ "$nn" -ge "$plain" ] && [ "$nn" -gt 0 ] ||
        { echo "$(basename "$jt9") --nn: $nn lines, without it $plain" >&2; exit 1; }
    echo "$(basename "$jt9") --nn with the packed ONNX Runtime: $nn lines, $plain without"
}

# The notes' section for one platform: where it was built, what it needs,
# and the checksum.
section_for() {
    local dir=$1 platform=$2 needs built_on built fence='```'
    case "$platform" in
        linux-x86_64) needs="an x86-64 CPU with AVX2 (Intel since Haswell, AMD since Zen); nothing else to install (for jt9 --nn, ft8nn-jt9.onnx and onnxruntime-linux-x86_64.tgz's library beside jt9)" ;;
        linux-aarch64) needs="64-bit ARM (a Raspberry Pi 4 or 5 on a 64-bit OS, for one); nothing else to install (for jt9 --nn, ft8nn-jt9.onnx and onnxruntime-linux-aarch64.tgz's library beside jt9)" ;;
        windows-x86_64) needs="64-bit Windows 10 or 11 on an x86-64 CPU with AVX2; nothing else to install (for jt9 --nn, ft8nn-jt9.onnx and onnxruntime-windows-x86_64.zip's DLLs beside jt9.exe)" ;;
        wasm) needs="a browser or Node 18 or later" ;;
        *) needs="an ${platform#*-} CPU" ;;
    esac
    built_on=$dir/built-on
    [ -f "$dir/built-on-$platform" ] && built_on=$dir/built-on-$platform
    built=$(cat "$built_on")
    printf '### %s\n\n%sNeeds %s.\n\n%s\n%s\n%s' "$platform" "${built:+Built on $built. }" "$needs" \
        "$fence" "$(cat "$dir/SHA256SUMS-$platform")" "$fence"
}

# put_section NOTES PLATFORM SECTION: the notes with that platform's section
# replaced, or added after the other platforms' (rjtty's stays the last).
put_section() {
    local body rjtty=""
    body=$(awk -v h="### $2" '$0 == h { skip = 1; next } /^### / || /^<!-- rjtty -->/ { skip = 0 } !skip' <<<"$1")
    case "$body" in *"<!-- rjtty -->"*) rjtty="<!-- rjtty -->${body#*<!-- rjtty -->}"; body=${body%%<!-- rjtty -->*} ;; esac
    while [ "${body%$'\n'}" != "$body" ]; do body=${body%$'\n'}; done
    printf '%s\n\n%s' "$body" "$3"
    [ -z "$rjtty" ] || printf '\n\n%s' "$rjtty"
}

# --- a release of one program (--only) -------------------------------------------
# Its notes start by saying what is new and which release and commit the
# others are of; the next one reads that back.
new_in() {  # new_in NOTES: the one program that release has new, or nothing (all are)
    sed -n 's/^New in this release: `\([a-z0-9]*\)`, built from .*/\1/p' <<<"$1" | head -1
}
from_of() {  # from_of NOTES TAG PROGRAM: the "RELEASE COMMIT" that program is of in release TAG
    local r
    r=$(grep -oE "\`$3\` of v[0-9.-]+ \(built from [0-9a-f]{40}\)" <<<"$1" | head -1 | sed -E 's/.* of (v[0-9.-]+) \(built from ([0-9a-f]+)\)/\1 \2/' || true)
    if [ -z "$r" ]; then
        # rjtty's section has its own commit (--add-rjtty may have changed it since).
        if [ "$3" = rjtty ]; then r=$(awk '/^<!-- rjtty -->/ { on = 1 } on' <<<"$1"); else r=$1; fi
        r=$(grep -oiE 'built from [0-9a-f]{40}' <<<"$r" | head -1 | awk '{ print $3 }' || true)
        [ -n "$r" ] || { echo "$2's notes do not say what $3 was built from" >&2; return 1; }
        r="$2 $r"
    fi
    echo "$r"
}
built_on_of() {  # built_on_of NOTES PLATFORM: what its section says it was built on
    awk -v h="### $2" '/^### /{ on = ($0 == h) } on' <<<"$1" | sed -n 's/^Built on \(.*\)\. Needs .*/\1/p' | head -1
}
built_on_with() {  # built_on_with OLD NEW: OLD, with the new program's NEW beside it where it differs
    local old; old=$(sed -E "s/; $only: [^;]*//" <<<"$1")
    if [ -z "$old" ]; then echo "$2 ($only)"; elif [ "$old" = "$2" ]; then echo "$old"; else echo "$old; $only: $2"; fi
}
# carry_over TAG DIST DIR: into DIST, every file of release TAG (downloaded to
# DIR, its checksums checked) that is not $only's, with the checksums and
# "built on"s of each platform for the two together. Leaves TAG's notes in
# DIR/notes.
carry_over() {
    local tag=$1 dist=$2 dir=$3 f n owner platform old new
    rm -rf "$dir"; mkdir -p "$dir"
    gh release view "$tag" --json body -q .body | tr -d '\r' > "$dir/notes"
    gh release download "$tag" -D "$dir"
    (cd "$dir" && for f in SHA256SUMS-*; do sha256sum --quiet -c "$f" || exit 1; done) ||
        { echo "$tag's files do not match its checksums" >&2; return 1; }
    for f in "$dir"/*; do
        n=${f##*/}
        case "$n" in
            SHA256SUMS-*|notes) continue ;;
            wsprd-*) owner=wsprd ;;
            jt9-*|onnxruntime-*|ft8nn-jt9.onnx) owner=jt9 ;;
            rjtty-*|jtty-*) owner=rjtty ;;
            *) echo "$tag holds $n, of none of wsprd, jt9 and rjtty" >&2; return 1 ;;
        esac
        [ "$owner" = "$only" ] && continue
        cat "$dir"/SHA256SUMS-* | grep -qF "  $n" || { echo "$tag has no checksum for $n" >&2; return 1; }
        cp "$f" "$dist/$n"
        echo "  $n, as in $tag"
    done
    for platform in "linux-$arch" linux-aarch64 windows-x86_64 wasm; do
        old=$(built_on_of "$(cat "$dir/notes")" "$platform") new=""
        if [ "$only" != rjtty ]; then
            [ "$platform" = "linux-$arch" ] && new=$(cat "$dist/built-on")
            [ -f "$dist/built-on-$platform" ] && new=$(cat "$dist/built-on-$platform")
        fi
        [ -z "$new" ] || old=$(built_on_with "$old" "$new")
        echo "$old" > "$dist/built-on-$platform.new"
    done
    for platform in "linux-$arch" linux-aarch64 windows-x86_64 wasm; do
        [ -f "$dist/built-on-$platform.new" ] && mv "$dist/built-on-$platform.new" "$dist/built-on-$platform"
        platform_sums "$dist" "$platform"
    done
}

# --- rjtty ---------------------------------------------------------------------
# Its files: rjtty-linux-<arch>, rjtty-windows-x86_64.exe and jtty-wasm.tgz,
# their checksums together in SHA256SUMS-rjtty (each machine's build adds its
# own lines to a release's), and rjtty-commit, the commit they were built from.
rjtty_files() {  # rjtty_files DIR: those of its rjtty files it holds
    local f
    for f in "$1"/rjtty-linux-* "$1"/rjtty-windows-x86_64.exe "$1"/jtty-wasm.tgz; do [ -f "$f" ] && echo "$f"; done
    return 0
}
rjtty_sums() {  # rjtty_sums DIR
    local names=() f
    for f in $(rjtty_files "$1"); do names+=("$(basename "$f")"); done
    (cd "$1" && sha256sum -- "${names[@]}" > SHA256SUMS-rjtty)
    local c; c=$(git rev-parse HEAD)
    [ -z "$(git status --porcelain)" ] || c="$c-dirty"
    echo "$c" > "$1/rjtty-commit"
}

# rjtty_check BIN [wine]: every case of WSJT-X's rjtty and its receive
# context that tests/data/rjtty holds, printed as WSJT-X printed it.
rjtty_check() {
    local bin=$1 run=$1 out
    out=$build/rjtty-check-$(basename "$bin")
    if [ "${2:-}" = wine ]; then
        run=$build/rjtty-wine.sh
        WINEPREFIX="$build/wineprefix" WINEDEBUG=-all wineboot -i > /dev/null 2>&1 || true
        cat > "$run" <<EOF
#!/usr/bin/env bash
t=\$(mktemp -d)
WINEPREFIX="$build/wineprefix" WINEDEBUG=-all wine "$bin" "\$@" > "\$t/o" 2> "\$t/e"; s=\$?
tr -d '\r' < "\$t/o"; tr -d '\r' < "\$t/e" >&2; rm -rf "\$t"; exit \$s
EOF
        chmod +x "$run"
    fi
    if ! RJTTY_CHECK_OUT=$out JOBS=$(nproc) "$root/scripts/rjtty-check.sh" "$run" > "$out.log" 2>&1; then
        grep -v '^ok' "$out.log" >&2
        echo "$(basename "$bin") differs from WSJT-X's rjtty ($out)" >&2
        exit 1
    fi
    echo "$(basename "$bin"): $(tail -1 "$out.log" | sed 's/^rjtty-check: //; s/ match.*//') cases as WSJT-X's rjtty"
}

# The notes' rjtty section (at their end, after its marker): the commit, the
# checksums.
rjtty_section() {  # rjtty_section SUMS COMMIT
    local fence='```'
    printf '<!-- rjtty -->\n### rjtty (JTTY)\n\n%s\n\nBuilt from %s. Linux (Ubuntu 24.04, Debian 13 or newer) and Windows: nothing else to install, the same CPUs as `jt9`'"'"'s; `jtty-wasm.tgz`: a browser or Node 18 or later.\n\n%s\n%s\n%s' \
        "WSJT-X 3.3.0-beta13's JTTY receiver (\`lib/jtty\`): \`rjtty\`, the same command line and output as WSJT-X's \`rjtty\`, byte for byte, and \`rjtty -0\`, its receive context on a stream of 12 kHz audio, each message update a JSON line, in half to three fifths of WSJT-X's CPU (x86-64). \`jtty-wasm.tgz\`: the receiver in WebAssembly for JavaScript, its updates as \`rjtty -0\`'s, with \`rjtty\`'s command line for Node." \
        "$2" "$fence" "$(cat "$1")" "$fence"
}

# publish_rjtty TAG DIR: DIR's rjtty files to TAG, and to latest while it
# holds TAG; their lines replace the same files' in the release's
# SHA256SUMS-rjtty, and the notes' rjtty section is written again.
publish_rjtty() {
    local tag=$1 dir=$2 files t commit r body
    files=$(rjtty_files "$dir")
    [ -n "$files" ] || { echo "$dir holds no rjtty files" >&2; exit 1; }
    (cd "$dir" && sha256sum --quiet -c SHA256SUMS-rjtty) || { echo "$dir: rjtty's checksums do not match" >&2; exit 1; }
    commit=$(cat "$dir/rjtty-commit" 2>/dev/null || true)
    case "$commit" in
        ""|*-dirty) echo "$dir's rjtty was not built from a commit (${commit:-none}): commit, push and build again" >&2; exit 1 ;;
    esac
    git fetch --quiet origin
    git branch -r --contains "$commit" 2>/dev/null | grep -q . ||
        { echo "$dir's rjtty was built from $commit, not on GitHub: push it first" >&2; exit 1; }
    t=$(mktemp -d)
    gh release download "$tag" -p SHA256SUMS-rjtty -D "$t/old" > /dev/null 2>&1 || true
    touch "$t/old/SHA256SUMS-rjtty" 2> /dev/null || { mkdir -p "$t/old"; touch "$t/old/SHA256SUMS-rjtty"; }
    awk 'NR == FNR { mine[$2]; next } !($2 in mine)' "$dir/SHA256SUMS-rjtty" "$t/old/SHA256SUMS-rjtty" > "$t/kept"
    sort -k2 "$t/kept" "$dir/SHA256SUMS-rjtty" > "$t/SHA256SUMS-rjtty"
    for r in "$tag" latest; do
        [ "$r" = latest ] && [ "$(latest_holds)" != "$tag" ] && continue
        say "adding $(echo "$files" | xargs -n1 basename | tr '\n' ' ')to $r"
        # shellcheck disable=SC2086
        gh release upload "$r" $files "$t/SHA256SUMS-rjtty" --clobber
        body=$(gh release view "$r" --json body -q .body)
        body=${body%%<!-- rjtty -->*}
        while [ "${body%$'\n'}" != "$body" ]; do body=${body%$'\n'}; done
        gh release edit "$r" --notes "$body

$(rjtty_section "$t/SHA256SUMS-rjtty" "$commit")"
        echo "  $(gh release view "$r" --json url -q .url)"
    done
    rm -rf "$t"
}

# rjtty.exe alone, in the Windows build's image, under wine when it is there.
rjtty_windows() {
    local image=ubersdr-wsprd-win wbuild=$build/rjtty-windows other
    command -v docker >/dev/null && docker info >/dev/null 2>&1 ||
        { echo "--windows builds rjtty.exe in Docker: Docker is not usable here" >&2; exit 1; }
    say "building rjtty.exe (mingw-w64)"
    docker build -q -t "$image" -f docker/windows.Dockerfile docker >/dev/null
    mkdir -p "$wbuild"
    docker run --rm -u "$(id -u):$(id -g)" -v "$root:$root:ro" -v "$wbuild:/b" "$image" sh -c "
        cmake -S '$root' -B /b -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=/win/toolchain.cmake &&
        cmake --build /b --target rjtty"
    file "$wbuild/rjtty.exe" | grep -q 'PE32+ executable.*x86-64' || { echo "rjtty.exe was not built" >&2; exit 1; }
    other=$(docker run --rm -v "$wbuild:/b" "$image" x86_64-w64-mingw32-objdump -p /b/rjtty.exe |
        awk '/DLL Name:/ {print $3}' |
        grep -viE '^(kernel32|advapi32|bcrypt|crypt32|ws2_32|msvcrt|user32|shell32|ole32)\.dll$' || true)
    [ -z "$other" ] || { echo "rjtty.exe needs DLLs Windows does not have: $other" >&2; exit 1; }
    docker run --rm -u "$(id -u):$(id -g)" -v "$wbuild:/b" "$image" \
        x86_64-w64-mingw32-strip -o /b/rjtty-windows-x86_64.exe /b/rjtty.exe
    if command -v wine >/dev/null; then
        say "checking rjtty.exe under wine"
        rjtty_check "$wbuild/rjtty-windows-x86_64.exe" wine
    else
        echo "wine is not installed: rjtty.exe is built but not checked"
    fi
    cp "$wbuild/rjtty-windows-x86_64.exe" "$1/"
}

# jtty-wasm.tgz: wasm/build.sh, then rjtty.cjs and the API checked
# against WSJT-X's stored outputs.
rjtty_wasm() {
    say "building the JTTY receiver for WebAssembly"
    "$root/wasm/build.sh" --version "$version" --pack
    if [ "${WASM_SKIP_CHECK:-0}" != 1 ]; then
        say "checking jtty-wasm against WSJT-X's rjtty and receive context"
        "$root/wasm/check-jtty.sh" "$build/rjtty-check-wasm"
    fi
    cp "$root"/wasm/dist/jtty/ubersdr-jtty-wasm-*.tgz "$1/jtty-wasm.tgz"
}

# "latest": the newest release's files under one tag that does not change.
# Its title names the release it holds.
latest_holds() {
    gh release view latest --json name -q .name 2>/dev/null | sed -n 's/^latest (\(.*\))$/\1/p'
}
make_latest() {
    local tag=$1 commit=$2 notes=$3; shift 3
    git tag -f latest "$commit" >/dev/null
    git push -q -f origin refs/tags/latest
    # Made again each time, not edited: a release's date is when it was
    # first published, and an edited one would go on showing the first.
    if gh release view latest >/dev/null 2>&1; then gh release delete latest -y; fi
    gh release create latest "$@" --verify-tag --title "latest ($tag)" --notes "$notes" --latest
    echo "  $(gh release view latest --json url -q .url)"
}

if [ -n "$added_rjtty" ]; then
    gh auth status >/dev/null 2>&1 || { echo "gh is not logged in: run gh auth login" >&2; exit 1; }
    gh release view "$tag" >/dev/null 2>&1 || { echo "there is no release $tag" >&2; exit 1; }
    publish_rjtty "$tag" "$added_rjtty"
    exit 0
fi

if [ -n "$added" ]; then
    gh auth status >/dev/null 2>&1 || { echo "gh is not logged in: run gh auth login" >&2; exit 1; }
    gh release view "$tag" >/dev/null 2>&1 || { echo "there is no release $tag" >&2; exit 1; }
    only=$(cat "$added/only" 2>/dev/null || true)
    body=$(gh release view "$tag" --json body -q .body | tr -d '\r')
    if [ "$(new_in "$body")" != "$only" ]; then
        new=$(new_in "$body")
        echo "$tag is a release of ${new:-every program}, and $added a build of ${only:-every program}: build it with ./build.sh --version $tag${new:+ --only $new}" >&2
        exit 1
    fi
    main=${only:-wsprd}
    arch=$(cd "$added" && ls "$main"-linux-* 2>/dev/null | head -1 | sed "s/^$main-linux-//")
    [ -n "$arch" ] || { echo "$added holds no $main-linux-<arch>" >&2; exit 1; }
    [ -n "$only" ] || [ -f "$added/jt9-linux-$arch" ] || { echo "$added holds no jt9-linux-$arch" >&2; exit 1; }
    built=$(cat "$added/version" 2>/dev/null || true)
    if [ "$built" != "$tag" ]; then
        echo "$added was built as ${built:-no version}, not $tag: build it with ./build.sh --version $tag" >&2
        exit 1
    fi
    if [ "$only" = rjtty ]; then publish_rjtty "$tag" "$added"; exit 0; fi
    for f in $(dist_assets "$added" "linux-$arch") "$added/built-on"; do
        [ -f "$f" ] || { echo "$added has no $(basename "$f")" >&2; exit 1; }
    done
    (cd "$added" && sha256sum --quiet -c "SHA256SUMS-linux-$arch") || { echo "$added: checksums do not match" >&2; exit 1; }
    if [ -n "$only" ]; then
        # The release's other program here: its line kept, its file as it is.
        t=$(mktemp -d)
        gh release download "$tag" -p "SHA256SUMS-linux-$arch" -D "$t" >/dev/null 2>&1 || true
        touch "$t/SHA256SUMS-linux-$arch"
        cp "$added/SHA256SUMS-linux-$arch" "$t/mine"
        awk 'NR == FNR { mine[$2]; next } !($2 in mine)' "$t/mine" "$t/SHA256SUMS-linux-$arch" > "$t/kept"
        if [ "$only" = wsprd ]; then cat "$t/mine" "$t/kept"; else cat "$t/kept" "$t/mine"; fi > "$added/SHA256SUMS-linux-$arch"
        built_on_with "$(built_on_of "$body" "linux-$arch")" "$(cat "$added/built-on")" > "$added/built-on-linux-$arch"
        rm -rf "$t"
    fi
    say "adding ${only:+$only for }linux-$arch from $added to $tag"
    # shellcheck disable=SC2046
    gh release upload "$tag" $(dist_assets "$added" "linux-$arch") --clobber
    gh release edit "$tag" --notes "$(put_section "$body" "linux-$arch" "$(section_for "$added" "linux-$arch")")"
    echo "  $(gh release view "$tag" --json url -q .url)"
    if [ "$(latest_holds)" = "$tag" ]; then
        # shellcheck disable=SC2046
        gh release upload latest $(dist_assets "$added" "linux-$arch") --clobber
        gh release edit latest --notes "$(gh release view "$tag" --json body -q .body)"
        echo "  and latest"
    fi
    [ -n "$(rjtty_files "$added")" ] && publish_rjtty "$tag" "$added"
    exit 0
fi

# --- release preconditions, before spending time on the build ----------------
if $release; then
    say "checking the release can be made"
    gh auth status >/dev/null 2>&1 || { echo "gh is not logged in: run gh auth login" >&2; exit 1; }
    docker info >/dev/null 2>&1 || { echo "a release carries wsprd.exe, built in Docker: Docker is not usable here" >&2; exit 1; }
    if ! command -v emcc >/dev/null; then
        # shellcheck disable=SC1091
        [ -f "${EMSDK:-$HOME/emsdk}/emsdk_env.sh" ] && source "${EMSDK:-$HOME/emsdk}/emsdk_env.sh" >/dev/null 2>&1
    fi
    # (Without Emscripten, wasm/build.sh builds in its image: Docker is here.)
    command -v node >/dev/null ||
        { echo "a release carries jt9-wasm.tgz and wsprd-wasm.tgz, checked in Node: Node is needed" >&2; exit 1; }
    [ "$native" != 1 ] || { echo "a release is built in Ubuntu 24.04 (Docker), not with BUILD_NATIVE=1" >&2; exit 1; }
    if [ -n "$(git status --porcelain)" ]; then
        echo "the working tree has changes; commit or stash them first:" >&2
        git status --short >&2
        exit 1
    fi
    git fetch --quiet origin
    branch=$(git rev-parse --abbrev-ref HEAD)
    if ! git merge-base --is-ancestor HEAD "origin/$branch" 2>/dev/null; then
        echo "HEAD ($(git rev-parse --short HEAD)) is not pushed to origin/$branch; push it first" >&2
        exit 1
    fi
    if [ -z "$tag" ]; then
        # Today's date, numbered past any release or tag of today already
        # made, so the newest always sorts last.
        base="v$(date -u +%Y.%m.%d)"
        last=0
        for t in $(gh release list --limit 200 --json tagName -q '.[].tagName' 2>/dev/null) $(git tag -l "$base*"); do
            case "$t" in
                "$base") [ "$last" -lt 1 ] && last=1 ;;
                "$base"-*) n=${t#"$base"-}; [ "$n" -eq "$n" ] 2>/dev/null && [ "$n" -gt "$last" ] && last=$n ;;
            esac
        done
        if [ "$last" -eq 0 ]; then tag=$base; else tag="$base-$((last + 1))"; fi
    elif gh release view "$tag" >/dev/null 2>&1; then
        echo "release $tag already exists" >&2
        exit 1
    fi
    if [ -n "$only" ]; then
        prev=$(latest_holds)
        [ -n "$prev" ] || { echo "there is no release \"latest\" to take the other programs from: release them all, without --only" >&2; exit 1; }
        echo "$only alone is new; the other programs' files are $prev's"
    fi
    [ "$tag" != latest ] || { echo "\"latest\" is the newest release's own tag; name the release by its date" >&2; exit 1; }
    echo "will release $(git rev-parse --short HEAD) as $tag"
    version=$tag
fi
[ -n "$version" ] || version="dev-$(git rev-parse --short HEAD 2>/dev/null || echo unknown)"

if $rjtty_only; then
    say "building rjtty (Release)"
    dist=$build/dist-rjtty
    rm -rf "$build/rjtty" "$dist"
    mkdir -p "$dist"
    linux_build "$build/rjtty" rjtty
    linux_built_on > "$dist/built-on"
    glibc_check "$build/rjtty/rjtty" || [ "$native" = 1 ] || exit 1
    if ldd "$build/rjtty/rjtty" | grep -q libfftw3; then
        echo "rjtty needs FFTW's shared library: FFTW's static one (libfftw3f.a, in libfftw3-dev) was not found" >&2
        exit 1
    fi
    arch=$(uname -m)
    cp "$build/rjtty/rjtty" "$dist/rjtty-linux-$arch"
    strip "$dist/rjtty-linux-$arch"
    say "checking rjtty against WSJT-X's rjtty's stored outputs"
    rjtty_check "$dist/rjtty-linux-$arch"
    $windows && rjtty_windows "$dist"
    $wasm && rjtty_wasm "$dist"
    rjtty_sums "$dist"
    echo
    echo "built: $(rjtty_files "$dist" | tr '\n' ' ')(from $(cat "$dist/rjtty-commit"))"
    exit 0
fi

# --- build (Linux, this machine) ---------------------------------------------
programs="wsprd jt9 rjtty"
[ -z "$only" ] || programs=$only
say "building ${programs// /, } $version (Release)"
rm -rf "$build"
linux_build "$build" "${only:-all}" -DWSPRD_VERSION="$version"
! wants wsprd || "$build/wsprd" --version | grep -qF "wsprd $version " || { echo "wsprd was not built as $version" >&2; exit 1; }
! wants jt9 || "$build/jt9" -v | grep -qF "jt9 $version " || { echo "jt9 was not built as $version" >&2; exit 1; }
# FFTW is linked in (CMakeLists.txt, libfftw3-dev's libfftw3f.a): a binary
# that would need it installed is not one to hand out.
for p in $programs; do
    if ldd "$build/$p" | grep -q libfftw3; then
        echo "$p needs FFTW's shared library: FFTW's static one (libfftw3f.a, in libfftw3-dev) was not found" >&2
        exit 1
    fi
    # A build for this machine alone (no --version) may need its own glibc.
    glibc_check "$build/$p" || [ "$native" = 1 ] || [[ $version == dev-* ]] || exit 1
done

arch=$(uname -m)
dist=$build/dist
mkdir -p "$dist"
for p in $programs; do
    cp "$build/$p" "$dist/$p-linux-$arch"
    strip "$dist/$p-linux-$arch"
done
if wants jt9; then
    ort_pack "linux-$arch" "$dist"
    cp "$root/models/ft8nn-jt9.onnx" "$dist/"
fi
platform_sums "$dist" "linux-$arch"
linux_built_on > "$dist/built-on"
echo "$version" > "$dist/version"
[ -z "$only" ] || echo "$only" > "$dist/only"
! wants rjtty || rjtty_sums "$dist"
echo "built: $(cd "$dist" && ls -d ./*-linux-* | grep -v SHA256SUMS | sed "s#^\.#$dist#" | tr '\n' ' ')($version)"

# --- Windows (Docker, mingw-w64) -----------------------------------------------
# Needs only the Linux wsprd and jt9 above (wsprd.exe is compared with Linux's
# wsprd), so it runs in the background beside the checks and the WebAssembly
# build, in its own directories (build/windows, build/wine-*, build/wineprefix,
# build/nn-check-wine), its output in build/windows.log, printed when it ends.
windows_build() {
    command -v docker >/dev/null && docker info >/dev/null 2>&1 ||
        { echo "--windows builds wsprd.exe in Docker: Docker is not usable here" >&2; exit 1; }
    say "building ${programs// /.exe, }.exe (mingw-w64)"
    image=ubersdr-wsprd-win
    wbuild=$build/windows
    docker build -q -t "$image" -f docker/windows.Dockerfile docker >/dev/null
    mkdir -p "$wbuild"
    docker run --rm --name "$win_name" -u "$(id -u):$(id -g)" -v "$root:$root:ro" -v "$wbuild:/b" "$image" sh -c "
        cmake -S '$root' -B /b -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=/win/toolchain.cmake \
              -DWSPRD_VERSION='$version' &&
        cmake --build /b --target ${only:-all}"
    for p in $programs; do
        file "$wbuild/$p.exe" | grep -q 'PE32+ executable.*x86-64' || { echo "$p.exe was not built" >&2; exit 1; }
        # One file: any DLL but Windows' own would have to be shipped beside it.
        other=$(docker run --rm --name "$win_name" -v "$wbuild:/b" "$image" x86_64-w64-mingw32-objdump -p "/b/$p.exe" |
            awk '/DLL Name:/ {print $3}' |
            grep -viE '^(kernel32|advapi32|bcrypt|crypt32|ws2_32|msvcrt|user32|shell32|ole32)\.dll$' || true)
        [ -z "$other" ] || { echo "$p.exe needs DLLs Windows does not have: $other" >&2; exit 1; }
        docker run --rm --name "$win_name" -u "$(id -u):$(id -g)" -v "$wbuild:/b" "$image" \
            x86_64-w64-mingw32-strip -o "/b/$p-windows-x86_64.exe" "/b/$p.exe"
    done
    # Under wine, when it is there: the same decodes as Linux's of a .c2 (whose
    # FFT is the same on both; a .wav's first FFTs' last bits are FFTW's build's).
    if command -v wine >/dev/null; then
        if wants wsprd; then
        say "checking wsprd.exe under wine"
        c2=$root/tests/data/wsprd/inputs/sim-types-261010_1200.c2
        for side in linux windows; do
            rm -rf "$build/wine-$side"; mkdir -p "$build/wine-$side"; cp "$c2" "$build/wine-$side/"
        done
        (cd "$build/wine-linux" && "$build/wsprd" -C 500 -o 4 -d "$(basename "$c2")" > stdout)
        (cd "$build/wine-windows" && WINEPREFIX="$build/wineprefix" WINEDEBUG=-all \
            wine "$wbuild/wsprd-windows-x86_64.exe" -C 500 -o 4 -d "$(basename "$c2")" | tr -d '\r' > stdout)
        for f in stdout ALL_WSPR.TXT wspr_spots.txt; do
            cmp -s <(tr -d '\r' < "$build/wine-linux/$f") <(tr -d '\r' < "$build/wine-windows/$f") ||
                { echo "wsprd.exe's $f differs from Linux's" >&2; exit 1; }
        done
        echo "wsprd.exe decodes as Linux's does"
        fi
        if wants jt9; then
        # jt9.exe: every case of WSJT-X's jt9 whose inputs are here (FST4W's
        # made by --deep-check, or kept from an earlier one) printed and written
        # as WSJT-X's.
        say "checking jt9.exe under wine"
        "$root/scripts/jt9-wine-check.sh" "$wbuild/jt9-windows-x86_64.exe" "$build/wine-jt9"
        say "checking jt9.exe --nn with the packed ONNX Runtime under wine"
        ort_pack windows-x86_64 "$dist"
        rm -rf "$build/ort-windows"; mkdir -p "$build/ort-windows"
        unzip -q "$dist/onnxruntime-windows-x86_64.zip" '*.dll' -d "$build/ort-windows"
        nn_check "$wbuild/jt9-windows-x86_64.exe" "$build/ort-windows" "$build/nn-check-wine" wine
        fi
        if wants rjtty; then
            say "checking rjtty.exe under wine"
            rjtty_check "$wbuild/rjtty-windows-x86_64.exe" wine
        fi
    else
        echo "wine is not installed: the Windows programs are built but not checked"
    fi
    for p in $programs; do cp "$wbuild/$p-windows-x86_64.exe" "$dist/"; done
    ! wants jt9 || [ -f "$dist/onnxruntime-windows-x86_64.zip" ] || ort_pack windows-x86_64 "$dist"
    platform_sums "$dist" windows-x86_64
    compiler=$(docker run --rm --name "$win_name" "$image" x86_64-w64-mingw32-g++ -dumpfullversion)
    echo "$(. /etc/os-release && echo "$PRETTY_NAME"), cross-compiled with mingw-w64 GCC $compiler" > "$dist/built-on-windows-x86_64"
    echo
    for p in $programs; do echo "built: $dist/$p-windows-x86_64.exe"; done
}

if $windows; then
    say "building ${programs// /.exe, }.exe in the background (build/windows.log)"
    # Its containers by one name, so a failing check here can stop them:
    # docker run hands a SIGTERM on to the container, whose shell ignores it.
    win_name=ubersdr-wsprd-win-$$
    ( windows_build ) > "$build/windows.log" 2>&1 &
    win_pid=$!
    # A failing check ends the script: take the Windows build with it, every
    # process under it (wine's too) and its container.
    kill_tree() { local c; for c in $(pgrep -P "$1"); do kill_tree "$c"; done; kill "$1" 2>/dev/null || true; }
    trap 'kill_tree "$win_pid"; docker kill "$win_name" >/dev/null 2>&1 || true' EXIT
fi
if $check && wants jt9; then
    say "checking jt9 --nn with the packed ONNX Runtime"
    rm -rf "$build/ort-linux"; mkdir -p "$build/ort-linux"
    tar xzf "$dist/onnxruntime-linux-$arch.tgz" -C "$build/ort-linux" libonnxruntime.so.1
    nn_check "$dist/jt9-linux-$arch" "$build/ort-linux" "$build/nn-check"
fi

# --- the check: WSJT-X's own's stored outputs ---------------------------------
# With 8 CPUs or more the checks run beside each other (each in its own
# directory of build/, its output in build/check-NAME.log, printed as it is
# waited for), else one after another.
check_wsprd=false check_jt9=false
if $check && wants wsprd && [ "${WSPRD_SKIP_COMPARE:-0}" != 1 ]; then check_wsprd=true; fi
if $check && wants jt9 && [ "${JT9_SKIP_COMPARE:-0}" != 1 ]; then check_jt9=true; fi
check_names=() check_pids=() check_says=()
run_check() {  # run_check NAME WHAT COMMAND...
    local name=$1 what=$2; shift 2
    if [ "$(nproc)" -lt 8 ]; then say "$what"; "$@"; return; fi
    "$@" > "$build/check-$name.log" 2>&1 &
    check_pids+=($!); check_names+=("$name"); check_says+=("$what")
}
if $check_wsprd; then
    run_check stored-wsprd "checking wsprd against WSJT-X's wsprd's stored outputs" \
        "$root/scripts/wsprd-stored-check.sh" "$build/wsprd" "$build/stored-wsprd"
fi
if $check_jt9; then
    run_check stored-jt9 "checking jt9 against WSJT-X's jt9's stored outputs" \
        "$root/scripts/jt9-wine-check.sh" "$build/jt9" "$build/stored-jt9"
fi
if $check_wsprd || $check_jt9; then
    float_wsprd=- float_jt9=-
    if $check_wsprd; then float_wsprd=$build/wsprd; fi
    if $check_jt9; then float_jt9=$build/jt9; fi
    run_check float-input "checking 32-bit float input against the same samples as 16-bit" \
        "$root/scripts/float-input-check.sh" "$float_wsprd" "$float_jt9" "$build/float-input"
fi
if $check_jt9; then
    run_check ft-float-feed "checking jt9's FT8, FT4 and FT2 on 32-bit float input and through --feed against its 16-bit file mode" \
        "$root/scripts/ft-float-feed-check.sh" "$build/jt9" "$build/ft-float-feed"
    run_check ft-fast-subtract "checking jt9's FT8, FT4 and FT2 --fast-subtract (and -w 2) against its decodes as WSJT-X's" \
        "$root/scripts/ft-fast-subtract-check.sh" "$build/jt9" "$build/ft-fast-subtract"
fi
check_failed=""
for i in "${!check_pids[@]}"; do
    say "${check_says[i]}"
    wait "${check_pids[i]}" || check_failed="$check_failed ${check_names[i]}"
    cat "$build/check-${check_names[i]}.log"
done
[ -z "$check_failed" ] || { echo "failed:$check_failed (build/check-*.log)" >&2; exit 1; }

if $check && wants rjtty; then
    say "checking rjtty against WSJT-X's rjtty's stored outputs"
    rjtty_check "$dist/rjtty-linux-$arch"
fi

# --- the deep check: WSJT-X's own wsprd, every option and recording -----------
if $deep && [ "${WSPRD_SKIP_COMPARE:-0}" != 1 ]; then
    say "comparing with WSJT-X's wsprd"
    WSPRD_ORACLE_WORK=$build/stock "$root/scripts/wsprd-oracle.sh" --build-only
    WSPRD_COMPARE_WORK=$build/compare "$root/scripts/wsprd-compare.sh" "$build/wsprd" "$build/stock/bin/wsprd-release"
fi
if $deep && [ "${JT9_SKIP_COMPARE:-0}" != 1 ]; then
    say "comparing with WSJT-X's jt9"
    # WSJT-X's jt9 (built in Docker, image wsjtx-oracle) and the inputs.
    FST4W_ORACLE_WORK=$build/stock-jt9 "$root/scripts/fst4w-oracle.sh" --sim-only
    # On arm64 fort.52 (the spread's debug spectrum) differs in its last
    # printed digit: FFTW's NEON code rounds differently from the reference's.
    ignore=; [ "$(uname -m)" = x86_64 ] || ignore=fort.52
    JT9_COMPARE_IGNORE=$ignore JT9_COMPARE_WORK=$build/compare-jt9 \
        "$root/scripts/jt9-compare.sh" "$build/jt9" "$build/stock-jt9/release/jt9" --docker wsjtx-oracle
fi

# --- WebAssembly (Emscripten) -------------------------------------------------
if $wasm; then
    # (All three are compiled whatever --only says; only what it names is
    # checked and kept.)
    say "building ${programs// /, } for WebAssembly"
    "$root/wasm/build.sh" --version "$version" --pack
    if [ "${WASM_SKIP_CHECK:-0}" != 1 ] && { wants jt9 || wants wsprd; }; then
        say "checking the WebAssembly builds against the native ones"
        wasm_jt9=- wasm_wsprd=-
        if wants jt9; then wasm_jt9=$build/jt9; fi
        if wants wsprd; then wasm_wsprd=$build/wsprd; fi
        "$root/wasm/check.sh" "$wasm_jt9" "$wasm_wsprd" "$build/wasm-check"
    fi
    if wants jt9; then cp "$root"/wasm/dist/jt9/ubersdr-jt9-wasm-*.tgz "$dist/jt9-wasm.tgz"; fi
    if wants wsprd; then cp "$root"/wasm/dist/wsprd/ubersdr-wsprd-wasm-*.tgz "$dist/wsprd-wasm.tgz"; fi
    if wants rjtty; then
        if [ "${WASM_SKIP_CHECK:-0}" != 1 ]; then
            say "checking jtty-wasm against WSJT-X's rjtty and receive context"
            "$root/wasm/check-jtty.sh" "$build/rjtty-check-wasm"
        fi
        cp "$root"/wasm/dist/jtty/ubersdr-jtty-wasm-*.tgz "$dist/jtty-wasm.tgz"
    fi
    platform_sums "$dist" wasm
    if command -v emcc >/dev/null; then em=$(emcc -dumpversion); else em=$(docker run --rm "$EMSDK_IMAGE" emcc -dumpversion); fi
    echo "Emscripten $em" > "$dist/built-on-wasm"
    echo "built: $(cd "$dist" && ls ./*-wasm.tgz | sed "s#^\.#$dist#" | tr '\n' ' ')"
fi

$windows || exit 0
say "waiting for the Windows build"
win_status=0
wait "$win_pid" || win_status=$?
trap - EXIT
cat "$build/windows.log"
[ "$win_status" -eq 0 ] || { echo "the Windows build or its check failed (exit $win_status): build/windows.log" >&2; exit 1; }
$release || exit 0

# --- publish -------------------------------------------------------------------
say "releasing $tag"
commit=$(git rev-parse HEAD)
platforms="linux-$arch windows-x86_64 wasm"
wsprd_gives="this release" jt9_gives="this release"
built_from="Built from $commit."
if [ -n "$only" ]; then
    say "taking the other programs' files from $prev"
    carry_over "$prev" "$dist" "$build/prev"
    prev_notes=$(cat "$build/prev/notes")
    others=""
    for p in wsprd jt9 rjtty; do
        [ "$p" = "$only" ] && continue
        from=$(from_of "$prev_notes" "$prev" "$p")
        others="$others${others:+, }\`$p\` of ${from% *} (built from ${from#* })"
        case "$p" in
            wsprd) wsprd_gives=${from% *} ;;
            jt9) jt9_gives=${from% *} ;;
            rjtty) rjtty_from=${from#* } ;;
        esac
    done
    built_from="New in this release: \`$only\`, built from $commit. The others are the same files as before: $others."
    platforms="linux-$arch linux-aarch64 windows-x86_64 wasm"
fi
notes="$built_from

WSJT-X's \`wsprd\` (567ad29ce's decoder), a drop-in for it: the same options, output and files, byte for byte, in a tenth of its CPU on x86-64 and a sixth on a Raspberry Pi 5. Two options more: \`-n\`, no search for a drifting signal, and each ALL_WSPR.TXT line ending in the signal's spread in Hz; and \`-F\`, each decode's frequency measured to 0.001 Hz. \`wsprd --version\` gives $wsprd_gives.

And WSJT-X's \`jt9\` for FST4W (FST4W-120 to -1800, and 15, 30 and 60 s), FT8 (\`jt9 -8\`) and FT4 (\`jt9 -5\`), run on WAV files: the same command line, output and files, byte for byte, in about a seventh of its CPU for FST4W, 2.1 to 2.9 times less for FT8 and 2.9 to 4.3 times less for FT4 (x86-64, depths 1 to 3). And FT2 (\`jt9 --ft2\`) as WSJT-X improved 3.2.0's \`jt9\` runs it: improved's FT2 code on the FT4 decoder above, in 4.2 to 6.0 times less CPU than improved's \`jt9\` (x86-64, depths 1 to 3). And MSK144 (\`jt9 -k\`, meteor scatter) as WSJT-X 3.2.0-rc1's \`jt9\` decodes it, in about a quarter of its CPU. Two options more for FST4W: \`--spread fast|exact|off\`, and \`--fine-freq\`, each decode's frequency measured to 0.001 Hz. FST4W, FT8, FT4, FT2 and MSK144 only so far: keep WSJT-X's own \`jt9\` for WSJT-X and its other modes. \`jt9 -v\` gives $jt9_gives.

- \`wsprd-linux-x86_64\`, \`wsprd-linux-aarch64\`, \`jt9-linux-x86_64\`, \`jt9-linux-aarch64\`: Linux.
- \`wsprd-windows-x86_64.exe\`, \`jt9-windows-x86_64.exe\`: Windows.
- \`jt9-wasm.tgz\`: the FT8, FT4, FT2 and MSK144 decoders in WebAssembly, for JavaScript in a browser, a Web Worker or Node (\`npm install\` it), decoding as this \`jt9\` does (the same decodes but a few weak ones); with \`jt9\`'s command line for Node.
- \`wsprd-wasm.tgz\`: \`wsprd\` in WebAssembly likewise (WSPR-2 and WSPR-15), its decodes as this \`wsprd\`'s; with \`wsprd\`'s command line for Node.
- \`ft8nn-jt9.onnx\`, \`onnxruntime-linux-x86_64.tgz\`, \`onnxruntime-linux-aarch64.tgz\`, \`onnxruntime-windows-x86_64.zip\`: for \`jt9 -8 --nn ft8nn-jt9.onnx\` (optional): a neural network tries the FT8 signals WSJT-X's own decoding misses, about 9% more decodes for about 1.5 times the CPU (\`--nn-level 2\`: about 10% for about twice). Put the model and the library from your platform's archive (Microsoft's official ONNX Runtime $ORT_VERSION, with its licence) beside \`jt9\`; without \`--nn\` neither is needed."
assets=()
for platform in $platforms; do
    [ -f "$dist/SHA256SUMS-$platform" ] || continue
    notes="$notes

$(section_for "$dist" "$platform")"
    # shellcheck disable=SC2207
    assets+=($(dist_assets "$dist" "$platform"))
done
assets+=("$dist/ft8nn-jt9.onnx")
rjtty_sums "$dist"
rjtty_from=${rjtty_from:-$commit}
# shellcheck disable=SC2207
assets+=($(rjtty_files "$dist") "$dist/SHA256SUMS-rjtty")
notes="$notes

$(rjtty_section "$dist/SHA256SUMS-rjtty" "$rjtty_from")"
printf '%s\n' "$notes" > "$build/notes.md"
gh release create "$tag" "${assets[@]}" --target "$commit" --title "$tag" --notes "$notes" --latest=false
echo "  $(gh release view "$tag" --json url -q .url)"
make_latest "$tag" "$commit" "$notes" "${assets[@]}"
