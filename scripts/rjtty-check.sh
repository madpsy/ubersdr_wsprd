#!/usr/bin/env bash
# Our rjtty (CMake target rjtty) against WSJT-X's, as tests/data/rjtty holds
# it (scripts/rjtty-oracle.sh): every case's output, status and error byte
# for byte, and every streaming case's NDJSON from rjtty -0. Needs the
# recordings (recordings/rjtty-real, recordings/rjtty-sim).
#   scripts/rjtty-check.sh path/to/rjtty [case-regex]
# Exit 0 when all match; the differences under $RJTTY_CHECK_OUT (default a
# temporary directory) otherwise.
set -uo pipefail
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
sel=${2:-.}
repo=$(cd "$(dirname "$0")/.." && pwd)
data=$repo/tests/data/rjtty
out=${RJTTY_CHECK_OUT:-$(mktemp -d)}
mkdir -p "$out"
expand() {
    local a
    for a in "$@"; do
        if [[ $a == @* ]]; then
            local p=$repo/recordings/${a#@}
            if [[ -d $p ]]; then find "$p" -maxdepth 1 -name '*.wav' | LC_ALL=C sort
            else printf '%s\n' "$p"; fi
        else printf '%s\n' "$a"; fi
    done
}
run_one() {  # kind name -> pass/fail line
    local kind=$1 name=$2 d=$out/$2 args=()
    rm -rf "$d"; mkdir -p "$d/run"
    if [[ $kind == rjtty ]]; then
        eval "set -- $(cat "$data/cases/$name/args")"
    else
        eval "set -- $(cat "$data/stream/$name.args")"
        set -- -0 "$1" "$2" "$3" "$4" "$5" "${@:7}"
    fi
    while IFS= read -r a; do args+=("$a"); done < <(expand "$@")
    (cd "$d/run" && "$bin" "${args[@]}" > ../stdout 2> ../stderr; echo $? > ../status)
    sed -i.bak "s|$repo/|REPO/|g" "$d/stdout" "$d/stderr"; rm -f "$d"/*.bak
    rmdir "$d/run" 2> /dev/null
    local ok=1
    if [[ $kind == rjtty ]]; then
        cmp -s "$d/stdout" "$data/cases/$name/stdout" || ok=0
        cmp -s "$d/status" "$data/cases/$name/status" || ok=0
        if [[ -f $data/cases/$name/stderr ]]; then cmp -s "$d/stderr" "$data/cases/$name/stderr" || ok=0
        else [[ -s $d/stderr ]] && ok=0; fi
    else
        cmp -s "$d/stdout" "$data/stream/$name.ndjson" || ok=0
    fi
    if (( ok )); then echo "ok   $name"; rm -rf "$d"; else echo "FAIL $name"; fi
}
export -f run_one expand; export bin repo data out
{
    for c in "$data"/cases/*/; do c=$(basename "$c"); [[ $c =~ $sel ]] && echo "rjtty $c"; done
    for s in "$data"/stream/*.args; do s=$(basename "$s" .args); [[ $s =~ $sel ]] && echo "stream $s"; done
} | xargs -P "${JOBS:-8}" -L1 bash -c 'run_one "$0" "$1"' | LC_ALL=C sort -k2 > "$out/summary"
cat "$out/summary"
n=$(grep -c . "$out/summary"); f=$(grep -c '^FAIL' "$out/summary")
echo "rjtty-check: $((n - f)) of $n match; differences in $out" >&2
(( f == 0 ))
