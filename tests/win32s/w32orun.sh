#!/bin/sh
# W32O (tests/win32s/w32o.c: Win32s's OLE32 called with real arguments)
# built, then run under QEMU on Windows 3.1 with Microsoft's Win32s (the
# reference install) and on w16's own Win32s with Microsoft's 16-bit OLE 2
# (tests/win32s/ownrun.sh, OWNRUN_OLE2=1), and the logs compared.
#   usage: tests/win32s/w32orun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32o.obj" "$root/tests/win32s/w32o.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32O.EXE" file "$out/w32o.obj" option start=_w32omain \
    library kernel32,user32,gdi32,ole32,uuid libpath "$W/lib386/nt"
export MTOOLS_SKIP_CHECK=1
log() { mtype -i "$out/$1/hdd.img@@32256" ::W32O.LOG 2>/dev/null | tr -d '\r' > "$out/$1.log" || true; }
OWNRUN_SHARE=1 OWNRUN_REF=1 OWNRUN_SECS=${W32ORUN_SECS:-90} "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32O.EXE" > /dev/null 2>&1 || true
log ref
OWNRUN_SHARE=1 OWNRUN_OLE2=1 OWNRUN_SECS=${W32ORUN_SECS:-90} \
    "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32O.EXE" > /dev/null 2>&1 || true
log own
if ! grep -q '^W32O end' "$out/ref.log"; then
    echo "FAIL: W32O did not finish on 3.1 ($out/ref.log)"; exit 1
elif diff "$out/ref.log" "$out/own.log" > "$out/diff.txt"; then
    echo "ok   W32O: w16's own Win32s as 3.1's ($(wc -l < "$out/own.log") lines)"
else
    echo "FAIL: W32O differs ($out/diff.txt)"; exit 1
fi
