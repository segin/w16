#!/bin/sh
# Compare w16's CARDS.DLL with Windows for Workgroups 3.11's: CDP.EXE
# (tests/cards/cdp.c) run with each (tests/cards/crun.sh), the logs diffed.
#   usage: tests/cards/ccmp.sh OUTDIR [mode]
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 mode=${2:-/S}
"$root/tests/cards/crun.sh" "$out/ms" ms "$mode" > /dev/null &
"$root/tests/cards/crun.sh" "$out/w16" w16 "$mode" > /dev/null &
wait
if diff -u "$out/ms/cdp.log" "$out/w16/cdp.log" > "$out/cdp.diff"; then
    echo "cards: identical ($(wc -l < "$out/ms/cdp.log") lines)"
else
    echo "cards: differs ($out/cdp.diff)"
    cat "$out/cdp.diff"
    exit 1
fi
