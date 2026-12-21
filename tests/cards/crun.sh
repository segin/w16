#!/bin/sh
# Run the CARDS.DLL probe CDP.EXE (tests/cards/cdp.c) as the shell of a
# scratch copy of the reference Windows 3.1, with Windows for Workgroups
# 3.11's CARDS.DLL (ms) or w16's (build/dos/CARDS.DLL) copied to C:\.
# OUTDIR/cdp.log is its log.
#   usage: tests/cards/crun.sh OUTDIR [ms|w16] [mode]
# mode: WIN's switch, /S (default) or /3.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 lib=${2:-ms} mode=${3:-/S}
dos=$root/build/dos
mkdir -p "$out"
rm -f "$out/CDP.LOG" "$out/cdp.log"
if [ "$lib" = w16 ]; then dll=$dos/CARDS.DLL
else dll=$root/.tools/ref/wfw311n/PLAIN/cdrive/WINDOWS/CARDS.DLL; fi
REFRUN_FILES="$dll=CARDS.DLL" REFRUN_OUT=$out REFRUN_GET="CDP.LOG" \
    REFRUN_TIMEOUT=${CRUN_TIMEOUT:-120} "$root/tests/refrun.sh" "$dos/CDP.EXE" "$mode" \
    > "$out/refrun.txt" 2>&1 || true
if [ -f "$out/CDP.LOG" ]; then
    tr -d '\r' < "$out/CDP.LOG" > "$out/cdp.log"
    cat "$out/cdp.log"
else
    echo "no CDP.LOG" >&2
    cat "$out/refrun.txt" >&2
    exit 3
fi
