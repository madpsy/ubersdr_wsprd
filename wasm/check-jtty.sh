#!/usr/bin/env bash
# The JTTY package (wasm/dist/jtty) against WSJT-X 3.3.0-beta13's rjtty and
# receive context, as tests/data/rjtty holds them (scripts/rjtty-oracle.sh):
#
#   - rjtty.cjs (the command line under Node) on every case: stdout, the exit
#     status and stderr byte for byte, and every streaming case's NDJSON
#     (scripts/rjtty-check.sh)
#   - jtty.mjs (the JavaScript API, wasm/check-jtty-api.mjs) on every
#     streaming case, the audio pushed in uneven pieces: each update as
#     rjtty -0 prints it
#
# Needs the recordings (recordings/rjtty-real, recordings/rjtty-sim).
#
#   wasm/check-jtty.sh [WORK]
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
work=${1:-$here/build/check-jtty}
[ -f "$here/dist/jtty/rjtty.cjs" ] && [ -f "$here/dist/jtty/jtty.mjs" ] ||
    { echo "no wasm/dist/jtty: run wasm/build.sh first" >&2; exit 2; }
command -v node >/dev/null || { echo "node is needed" >&2; exit 2; }
rm -rf "$work"
mkdir -p "$work"
printf '#!/bin/sh\nexec node "%s" "$@"\n' "$here/dist/jtty/rjtty.cjs" > "$work/rjtty-node"
chmod +x "$work/rjtty-node"

failed=0
if RJTTY_CHECK_OUT=$work/cli JOBS=$(nproc 2>/dev/null || echo 4) "$root/scripts/rjtty-check.sh" "$work/rjtty-node" > "$work/cli.log" 2>&1; then
    echo "  rjtty.cjs: $(tail -1 "$work/cli.log" | sed 's/^rjtty-check: //; s/ match.*//') cases as WSJT-X's rjtty"
else
    grep -v '^ok' "$work/cli.log" >&2
    echo "  rjtty.cjs: DIFFERS ($work/cli)"
    failed=1
fi
if node "$here/check-jtty-api.mjs" "$here/dist/jtty/jtty.mjs" > "$work/api.log" 2>&1; then
    echo "  jtty.mjs: $(tail -1 "$work/api.log" | sed 's/^jtty API: //')"
else
    grep -v '^ok' "$work/api.log" >&2
    echo "  jtty.mjs: DIFFERS ($work/api.log)"
    failed=1
fi
[ "$failed" = 0 ] && echo "the JTTY package decodes as WSJT-X's rjtty" || { echo "the JTTY package differs" >&2; exit 1; }
