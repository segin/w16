#!/bin/sh
# W32CC (tests/win32s/w32cc.c: one of each COMCTL32 control in a window)
# built, then run under QEMU on Windows 3.1 with Microsoft's Win32s (the
# reference install, with w16's fonts: OWNRUN_W16FONTS) and on w16's own
# Win32s, and each finished control's place on the two screens compared
# pixel for pixel, and the controls' answers (C:\W32CC.LOG).
#   usage: tests/win32s/w32ccrun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32cc.obj" "$root/tests/win32s/w32cc.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32CC.EXE" file "$out/w32cc.obj" option start=_w32ccmain \
    library kernel32,user32,gdi32,comctl32 libpath "$W/lib386/nt"
OWNRUN_REF=1 OWNRUN_W16FONTS=1 OWNRUN_SECS=${W32CCRUN_SECS:-60} \
    "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32CC.EXE" > /dev/null 2>&1 || true
OWNRUN_SECS=${W32CCRUN_SECS:-60} "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32CC.EXE" > /dev/null 2>&1 || true
python3 -I - "$out" <<'PY'
import sys
from PIL import Image
out = sys.argv[1]
a = Image.open(out + '/ref/screen.ppm').convert('RGB').load()
b = Image.open(out + '/own/screen.ppm').convert('RGB').load()
# the controls' places on the 640x480 screen (the window's client at 4,23)
regions = {'progress': (4, 58, 320, 90), 'status': (4, 445, 636, 476), 'trackbar': (14, 93, 314, 123),
           'updown': (14, 133, 94, 155), 'hotkey': (124, 133, 274, 155), 'header': (14, 163, 314, 187),
           'tab': (334, 63, 624, 183), 'listview': (14, 198, 314, 348), 'treeview': (334, 198, 624, 348)}
# the toolbar, but for its buttons' images (w16 draws its own: tools/mkccbmp.py)
regions['toolbar'] = (4, 23, 636, 56)
skip = [(7, 30), (30, 30), (61, 30)]


def other(x, y):
    return not any(ix <= x < ix + 16 and iy <= y < iy + 15 for ix, iy in skip)


bad = 0
for n, (x0, y0, x1, y1) in regions.items():
    d = sum(1 for y in range(y0, y1) for x in range(x0, x1) if a[x, y] != b[x, y] and other(x, y))
    print('%s %s: %d pixels differ' % ('ok  ' if not d else 'FAIL', n, d))
    bad += d != 0
la = open(out + '/ref/W32CC.LOG').read().split('\n') if True else []
lb = open(out + '/own/W32CC.LOG').read().split('\n')
for x, y in zip(la, lb):
    x, y = x.strip(), y.strip()
    if not x:
        continue
    k = x.split()[0]
    if x != y and (k in ('tb.addbitmap', 'tb.add', 'tb.count', 'sb.parts', 'pb.pos', 'tk.pos', 'ud.pos',
                         'hk.get', 'hd.count', 'tc.count') or k[:3] in ('lv.', 'tv.')):
        print('FAIL answer: 3.1 %s, w16 %s' % (x.strip(), y.strip()))
        bad += 1
sys.exit(1 if bad else 0)
PY
