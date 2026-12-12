#!/bin/sh
# W32PS (tests/win32s/w32ps.c: a modeless property sheet of two pages and a
# plain 32-bit dialog) built, then run under QEMU on Windows 3.1 with
# Microsoft's Win32s (the reference install, with w16's fonts:
# OWNRUN_W16FONTS) and on w16's own Win32s; the sheet's client compared
# pixel for pixel (but for the mouse pointer: the two systems' shapes),
# and every answer in C:\W32PS.LOG.
#   usage: tests/win32s/w32psrun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32ps.obj" "$root/tests/win32s/w32ps.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32PS.EXE" file "$out/w32ps.obj" option start=_w32psmain \
    library kernel32,user32,gdi32,comctl32 libpath "$W/lib386/nt"
OWNRUN_REF=1 OWNRUN_W16FONTS=1 OWNRUN_SECS=${W32PSRUN_SECS:-60} \
    "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32PS.EXE" > /dev/null 2>&1 || true
OWNRUN_SECS=${W32PSRUN_SECS:-60} "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32PS.EXE" > /dev/null 2>&1 || true
python3 -I - "$out" <<'PY'
import sys
from PIL import Image
out = sys.argv[1]
a = Image.open(out + '/ref/screen.ppm').convert('RGB').load()
b = Image.open(out + '/own/screen.ppm').convert('RGB').load()
# the sheet's client (the sheet at 0,0, 403x283), the pointer's box left out
x0, y0, x1, y1 = 5, 24, 398, 278
d = sum(1 for y in range(y0, y1) for x in range(x0, x1)
        if a[x, y] != b[x, y] and not (318 <= x < 336 and 238 <= y < 262))
print('%s sheet: %d pixels differ' % ('ok  ' if not d else 'FAIL', d))
bad = d != 0
la = open(out + '/ref/W32PS.LOG').read().split('\n')
lb = open(out + '/own/W32PS.LOG').read().split('\n')
if len(la) != len(lb):
    print('FAIL answers: 3.1 %d lines, w16 %d' % (len(la), len(lb)))
    bad = True
for x, y in zip(la, lb):
    x, y = x.strip(), y.strip()
    if x != y:
        print('FAIL answer: 3.1 %s, w16 %s' % (x, y))
        bad = True
sys.exit(1 if bad else 0)
PY
