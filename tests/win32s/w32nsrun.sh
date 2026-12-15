#!/bin/sh
# W32NS (tests/win32s/w32ns.c: Win32s's sorting) built, then run under QEMU
# on Windows 3.1 with Microsoft's Win32s (ref) and on w16's own (own); each
# run's C:\W32NS.LOG kept as OUTDIR/<which>/W32NS.LOG, and with both, the
# two compared.
#   usage: tests/win32s/w32nsrun.sh OUTDIR [ref|own]   (default both)
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 which=${2:-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32ns.obj" "$root/tests/win32s/w32ns.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32NS.EXE" file "$out/w32ns.obj" option start=_w32nsmain \
    library kernel32,user32 libpath "$W/lib386/nt"
for k in ref own; do
    [ "$which" = both ] || [ "$which" = $k ] || continue
    if [ $k = ref ]; then set -- OWNRUN_REF=1; else set --; fi
    env "$@" OWNRUN_SECS=${W32NSRUN_SECS:-600} "$root/tests/win32s/ownrun.sh" "$out/$k" "$out/W32NS.EXE" \
        > "$out/$k.txt" 2>&1 || true
done
[ "$which" = both ] || exit 0
if cmp -s "$out/ref/W32NS.LOG" "$out/own/W32NS.LOG"; then
    echo "ok   sorting: W32NS's log as 3.1's"
else
    echo "FAIL sorting: $(diff "$out/ref/W32NS.LOG" "$out/own/W32NS.LOG" | grep -c '^<') lines differ"
    exit 1
fi
