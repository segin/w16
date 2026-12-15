#!/bin/sh
# W32RE (tests/win32s/w32re.c: RICHED32's RICHEDIT control) built, then run
# under QEMU on Windows 3.1 with Microsoft's Win32s (the reference install,
# with w16's fonts: OWNRUN_W16FONTS) and on w16's own Win32s; every answer
# in C:\W32RE.LOG compared, and the control left on the screen compared
# pixel for pixel.
#   usage: tests/win32s/w32rerun.sh OUTDIR [ref|own]   (default both)
# W32RERUN_SECS: each run's time (default 120).
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 which=${2:-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32re.obj" "$root/tests/win32s/w32re.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32RE.EXE" file "$out/w32re.obj" option start=_w32remain \
    library kernel32,user32,gdi32 libpath "$W/lib386/nt"
for k in ref own; do
    [ "$which" = both ] || [ "$which" = $k ] || continue
    if [ $k = ref ]; then set -- OWNRUN_REF=1 OWNRUN_W16FONTS=1; else set --; fi
    env "$@" OWNRUN_SECS=${W32RERUN_SECS:-120} "$root/tests/win32s/ownrun.sh" "$out/$k" "$out/W32RE.EXE" \
        > "$out/$k.txt" 2>&1 || true
done
[ "$which" = both ] || exit 0
python3 -I - "$out" <<'PY'
import sys
from PIL import Image
out = sys.argv[1]
a = Image.open(out + '/ref/screen.ppm').convert('RGB').load()
b = Image.open(out + '/own/screen.ppm').convert('RGB').load()
# the control (its client: the frame at 0,0, the control at 8,8 in its client)
x0, y0, x1, y1 = 14, 34, 414, 274
# (the mouse pointer's box left out: the two systems' I-beams differ)
d = sum(1 for y in range(y0, y1) for x in range(x0, x1)
        if a[x, y] != b[x, y] and not (312 <= x < 328 and 226 <= y < 256))
print('%s control: %d pixels differ' % ('ok  ' if not d else 'FAIL', d))
la = open(out + '/ref/W32RE.LOG', errors='replace').read().split('\n')
lb = open(out + '/own/W32RE.LOG', errors='replace').read().split('\n')
bad = d != 0
n = 0
for x, y in zip(la, lb):
    if x.strip() != y.strip():
        n += 1
        if n <= 40:
            print('FAIL 3.1: %s\n     w16: %s' % (x.strip(), y.strip()))
        bad = True
if len(la) != len(lb):
    print('FAIL answers: 3.1 %d lines, w16 %d' % (len(la), len(lb)))
    bad = True
print('%d answers differ' % n)
sys.exit(1 if bad else 0)
PY
