#!/bin/sh
# W32X (tests/win32s/w32x.c: Win32s's LZ32, VERSION, ADVAPI32, WINMM, OLECLI32, OLESVR32,
# COMDLG32 and SHELL32 called with real arguments) built, then run under
# QEMU on Windows 3.1 with Microsoft's Win32s (the reference install) and
# on w16's own Win32s (tests/win32s/ownrun.sh), and the logs compared.
# W32X's timeSetEvent fires on w16's (an enhancement; [w16]
# Win32sTimeEvents=0 gives 3.1's failure) and its wide-character WINMM
# functions work (Win32sWideWinMM=0: Win32s's failures): the run on w16
# sets both 0.
#   usage: tests/win32s/w32xrun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32x.obj" "$root/tests/win32s/w32x.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32X.EXE" file "$out/w32x.obj" option start=_w32xmain \
    alias "'_OleRegisterClientDoc@16'='_OleRegisterClientDoc@8'" \
    alias "'_OleRenameClientDoc@8'='_OleRenameClientDoc@16'" \
    library kernel32,user32,gdi32,winmm,lz32,version,advapi32,comdlg32,shell32,olecli32,olesvr32 libpath "$W/lib386/nt"
export MTOOLS_SKIP_CHECK=1
log() { mtype -i "$out/$1/hdd.img@@32256" ::W32X.LOG 2>/dev/null | tr -d '\r' > "$out/$1.log" || true; }
OWNRUN_REF=1 OWNRUN_SECS=${W32XRUN_SECS:-90} "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32X.EXE" > /dev/null 2>&1 || true
log ref
OWNRUN_SYSINI='w16:Win32sTimeEvents=0 w16:Win32sWideWinMM=0' OWNRUN_SECS=${W32XRUN_SECS:-90} \
    "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32X.EXE" > /dev/null 2>&1 || true
log own
if ! grep -q '^W32X end' "$out/ref.log"; then
    echo "FAIL: W32X did not finish on 3.1 ($out/ref.log)"; exit 1
elif diff "$out/ref.log" "$out/own.log" > "$out/diff.txt"; then
    echo "ok   W32X: w16's own Win32s as 3.1's ($(wc -l < "$out/own.log") lines)"
else
    echo "FAIL: W32X differs ($out/diff.txt)"; exit 1
fi
