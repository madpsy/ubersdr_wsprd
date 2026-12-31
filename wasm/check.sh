#!/usr/bin/env bash
# The WebAssembly builds (wasm/dist) against native jt9 and wsprd of the
# same source, byte for byte, on the recordings here:
#
#   - jt9.cjs (the command line under Node) and the native jt9 on each FT8,
#     FT4, FT2 and MSK144 recording set as one run, at depths 1 to 3: stdout
#     and decoded.txt (MSK144's also with --msk-swl and --msk-shmsg)
#   - ft.mjs (the JavaScript API, wasm/check-api.mjs) given what jt9's file
#     mode reads and its parameters: every period's lines as the native
#     jt9's
#   - wsprd.cjs and the native wsprd on each WSPR recording set, its files
#     one after another in one directory, under several option sets: stdout,
#     ALL_WSPR.TXT, wspr_spots.txt and hashtable.txt; and wspr.mjs
#     (wasm/check-wspr-api.mjs) given each period's samples and the same
#     options: its lines as the native wsprd's stdout
#
#   wasm/check.sh NATIVE_JT9 NATIVE_WSPRD [WORK]
#
# NATIVE_JT9 or NATIVE_WSPRD as - leaves that program's checks out. JOBS runs
# at once (default a third of the CPUs), each in a directory of its own; what
# they say is printed in order.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
[ $# -ge 2 ] || { echo "usage: $0 NATIVE_JT9 NATIVE_WSPRD [WORK]" >&2; exit 2; }
native=$1 native_wsprd=$2
[ "$native" = - ] || native=$(readlink -f "$1")
[ "$native_wsprd" = - ] || native_wsprd=$(readlink -f "$2")
work=${3:-$here/build/check}
[ "$native" = - ] || [ -x "$native" ] || { echo "no native jt9 at $1" >&2; exit 2; }
[ "$native_wsprd" = - ] || [ -x "$native_wsprd" ] || { echo "no native wsprd at $2" >&2; exit 2; }
[ -f "$here/dist/jt9/jt9.cjs" ] && [ -f "$here/dist/wsprd/wsprd.cjs" ] ||
    { echo "no wasm/dist: run wasm/build.sh first" >&2; exit 2; }
command -v node >/dev/null || { echo "node is needed" >&2; exit 2; }

failed=0
jobs=${JOBS:-$(( $(nproc) / 3 ))}
[ "$jobs" -ge 1 ] || jobs=1
said=$work/said
rm -rf "$said"; mkdir -p "$said"
n=0 printed=0
print_said() {  # those finished, in order; "all": waits for every one
    while [ "$printed" -lt "$n" ]; do
        [ -f "$said/$printed.status" ] || { [ "${1:-}" = all ] || return 0; wait -n 2>/dev/null || true; continue; }
        cat "$said/$printed"
        [ "$(cat "$said/$printed.status")" = 0 ] || failed=1
        printed=$((printed + 1))
    done
}
queue() {  # queue FUNCTION ARGS...: run beside the others, once there is room
    while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n 2>/dev/null || true; done
    local i=$n
    n=$((n + 1))
    # Its status is written last, whatever ends it: a run that dies counts as failed.
    ( st=1; trap 'echo $st > "$said/$i.tmp"; mv "$said/$i.tmp" "$said/$i.status"' EXIT
      failed=0; "$@"; st=$failed ) > "$said/$i" 2>&1 &
    print_said
}
run_set() {  # name, mode flags (one word, split here), depth, files...
    local name=$1 flag=$2 d=$3; shift 3
    local dir=$work/$name-d$d
    rm -rf "$dir"
    mkdir -p "$dir/native" "$dir/wasm"
    local -a fl
    read -r -a fl <<< "$flag"
    (cd "$dir/native" && "$native" "${fl[@]}" -d "$d" "$@" > stdout)
    (cd "$dir/wasm" && node "$here/dist/jt9/jt9.cjs" "${fl[@]}" -d "$d" "$@" > stdout)
    local ok=true
    for f in stdout decoded.txt; do
        if [ -f "$dir/native/$f" ] || [ -f "$dir/wasm/$f" ]; then
            cmp -s "$dir/native/$f" "$dir/wasm/$f" || ok=false
        fi
    done
    if $ok && node "$here/check-api.mjs" "$flag" "$d" "$dir/native/stdout" "$@"; then
        echo "  $name -d $d: identical ($(grep -vc '^<DecodeFinished>' "$dir/native/stdout") lines)"
    else
        echo "  $name -d $d: DIFFERS ($dir)"
        failed=1
    fi
}

# wsprd: name, "options", files... (each file a run, one directory)
run_wsprd() {
    local name=$1 opts=$2; shift 2
    local dir=$work/wsprd-$name
    rm -rf "$dir"
    mkdir -p "$dir/native" "$dir/wasm"
    local f wavs=()
    for f in "$@"; do
        # shellcheck disable=SC2086
        (cd "$dir/native" && "$native_wsprd" $opts "$f" >> stdout)
        # shellcheck disable=SC2086
        (cd "$dir/wasm" && node "$here/dist/wsprd/wsprd.cjs" $opts "$f" >> stdout)
        case "$f" in *.wav) wavs+=("$f") ;; esac
    done
    local ok=true
    for f in stdout ALL_WSPR.TXT wspr_spots.txt hashtable.txt; do
        if [ -f "$dir/native/$f" ] || [ -f "$dir/wasm/$f" ]; then
            cmp -s "$dir/native/$f" "$dir/wasm/$f" || ok=false
        fi
    done
    if $ok && [ ${#wavs[@]} -gt 0 ] && [ ${#wavs[@]} = $# ]; then
        node "$here/check-wspr-api.mjs" "$dir/native/stdout" "$opts" "${wavs[@]}" || ok=false
    fi
    if $ok; then
        echo "  wsprd $name: identical ($(grep -vc '^<DecodeFinished>' "$dir/native/stdout") decodes)"
    else
        echo "  wsprd $name: DIFFERS ($dir)"
        failed=1
    fi
}

sets=()
# MSK144: its 15 s sets at -p 15 (the 30 s simulations' first 15 s), the
# real 30 s slots at -p 30, all at -F 200; the simulations again with
# --msk-swl (MSK40 for any pair of calls) and --msk-shmsg.
for s in ft8-sim:-8 ft8-real:-8 ft4-sim:-5 ft4-real:-5 ft2-sim:--ft2 \
         "msk144-samples:-k -p 15 -F 200" "msk144-sim:-k -p 15 -F 200" "msk144-float:-k -p 15 -F 200" \
         "msk144-real:-k -p 30 -F 200" "msk144-uacnj:-k -p 30 -F 200" \
         "msk144-sim:-k -p 15 -F 200 --msk-swl" "msk144-sim:-k -p 15 -F 200 --msk-shmsg"; do
    [ -n "$(ls "$root/recordings/${s%%:*}"/*.wav 2>/dev/null)" ] && sets+=("$s")
done
[ ${#sets[@]} -gt 0 ] || { echo "no FT8, FT4, FT2 or MSK144 recordings under recordings/" >&2; exit 2; }
echo "the wasm builds against $native and $native_wsprd"
for s in "${sets[@]}"; do
    [ "$native" = - ] && break
    mapfile -t wavs < <(ls "$root/recordings/${s%%:*}"/*.wav)
    for d in 1 2 3; do queue run_set "${s%%:*}$(tr -d ' ' <<< "${s#*:}" | grep -o -- '--msk-[a-z]*' || true)" "${s#*:}" "$d" "${wavs[@]}"; done
done

# WSPR: the 40 m periods (7.0386 MHz), WSJT-X's sample (14.0956), the
# generated .c2 periods (their own dial; the command line only).
mapfile -t forty < <(ls "$root"/recordings/40m-wspr-*/*.wav 2>/dev/null)
sample=$root/recordings/wspr2-150426_0918-14.0956.wav
mapfile -t c2s < <(ls "$root"/recordings/wsprd-sim/*.c2 2>/dev/null)
for opts in "-C 500 -o 4" "-C 500 -o 4 -d" "" "-q" "-s" "-B" "-n -C 500 -o 4" "-w -H -C 500"; do
    [ "$native_wsprd" = - ] && break
    tag=$(tr -d ' ' <<<"${opts:-defaults}")
    [ ${#forty[@]} -gt 0 ] && queue run_wsprd "40m$tag" "$opts -f 7.0386" "${forty[@]}"
    [ -f "$sample" ] && queue run_wsprd "sample$tag" "$opts -f 14.0956" "$sample"
    [ ${#c2s[@]} -gt 0 ] && queue run_wsprd "c2$tag" "$opts" "${c2s[@]}"
done
print_said all

[ "$failed" = 0 ] && echo "the wasm builds decode as the native jt9 and wsprd" || { echo "the wasm builds differ" >&2; exit 1; }
