#!/bin/sh
# W32A (tests/win32s/w32a.c: Win32s's OLEAUT32 called with real arguments)
# built, then run under QEMU on Windows 3.1 with Microsoft's Win32s (the
# reference install) and on w16's own Win32s with Microsoft's 16-bit OLE 2
# (tests/win32s/ownrun.sh, OWNRUN_OLE2=1), and the logs compared.
# Built with -ei: enums an int, as Win32's headers mean them (OpenWatcom's
# smallest-type enums put TYPEATTR's cFuncs at 42, not 44).
#   usage: tests/win32s/w32arun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32a.obj" "$root/tests/win32s/w32a.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32A.EXE" file "$out/w32a.obj" option start=_w32amain \
    library kernel32,user32,gdi32,ole32,oleaut32,uuid libpath "$W/lib386/nt"
export MTOOLS_SKIP_CHECK=1
log() { mtype -i "$out/$1/hdd.img@@32256" ::W32A.LOG 2>/dev/null | tr -d '\r' > "$out/$1.log" || true; }
OWNRUN_SHARE=1 OWNRUN_REF=1 OWNRUN_SECS=${W32ARUN_SECS:-90} "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32A.EXE" > /dev/null 2>&1 || true
log ref
OWNRUN_SHARE=1 OWNRUN_OLE2=1 OWNRUN_SECS=${W32ARUN_SECS:-90} \
    "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32A.EXE" > /dev/null 2>&1 || true
log own
if ! grep -q '^W32A end' "$out/ref.log"; then
    echo "FAIL: W32A did not finish on 3.1 ($out/ref.log)"; exit 1
elif diff "$out/ref.log" "$out/own.log" > "$out/diff.txt"; then
    echo "ok   W32A: w16's own Win32s as 3.1's ($(wc -l < "$out/own.log") lines)"
else
    echo "FAIL: W32A differs ($out/diff.txt)"; exit 1
fi
