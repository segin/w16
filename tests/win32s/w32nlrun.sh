#!/bin/sh
# W32NL (tests/win32s/w32nl.c: Win32s's locales) built, then run under QEMU
# on Windows 3.1 with Microsoft's Win32s (ref) and on w16's own (own); each
# run's C:\W32NL.LOG kept as OUTDIR/<which>/W32NL.LOG, and with both, the
# two compared.
#   usage: tests/win32s/w32nlrun.sh OUTDIR [ref|own]   (default both)
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 which=${2:-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32nl.obj" "$root/tests/win32s/w32nl.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32NL.EXE" file "$out/w32nl.obj" option start=_w32nlmain \
    library kernel32,user32 libpath "$W/lib386/nt"
for k in ref own; do
    [ "$which" = both ] || [ "$which" = $k ] || continue
    if [ $k = ref ]; then set -- OWNRUN_REF=1; else set --; fi
    env "$@" OWNRUN_SECS=${W32NLRUN_SECS:-240} "$root/tests/win32s/ownrun.sh" "$out/$k" "$out/W32NL.EXE" \
        > "$out/$k.txt" 2>&1 || true
done
[ "$which" = both ] || exit 0
if cmp -s "$out/ref/W32NL.LOG" "$out/own/W32NL.LOG"; then
    echo "ok   locales: W32NL's log as 3.1's"
else
    echo "FAIL locales: $(diff "$out/ref/W32NL.LOG" "$out/own/W32NL.LOG" | grep -c '^<') lines differ"
    exit 1
fi
