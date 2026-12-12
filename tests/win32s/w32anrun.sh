#!/bin/sh
# W32AN (tests/win32s/w32an.c: three animation controls on two clips it
# writes) built, then run under QEMU on Windows 3.1 with Microsoft's Win32s
# (the reference install, with w16's fonts: OWNRUN_W16FONTS) and on w16's
# own Win32s; the controls' pixels the probe read off the screen
# (C:\W32AN.PIX) compared, and every answer and notification in
# C:\W32AN.LOG.
#   usage: tests/win32s/w32anrun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32an.obj" "$root/tests/win32s/w32an.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32AN.EXE" file "$out/w32an.obj" option start=_w32anmain \
    library kernel32,user32,gdi32,comctl32 libpath "$W/lib386/nt"
OWNRUN_REF=1 OWNRUN_W16FONTS=1 OWNRUN_SECS=${W32ANRUN_SECS:-60} \
    "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32AN.EXE" > /dev/null 2>&1 || true
OWNRUN_SECS=${W32ANRUN_SECS:-60} "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32AN.EXE" > /dev/null 2>&1 || true
python3 -I - "$out" <<'PY'
import re, sys
out = sys.argv[1]
bad = False
def read(f):
    try:
        return open(f).read()
    except OSError:
        return ''
pa, pb = read(out + '/ref/W32AN.PIX').split(), read(out + '/own/W32AN.PIX').split()
d = sum(1 for x, y in zip(pa, pb) if x != y) + abs(len(pa) - len(pb))
print('%s controls: %d pixels differ (of %d)' % ('ok  ' if pa and not d else 'FAIL', d, len(pa)))
bad = not pa or d != 0
strip = lambda t: [re.sub(r' \(\d+ ms\)', '', l.strip()) for l in t.split('\n') if l.strip()]
la, lb = strip(read(out + '/ref/W32AN.LOG')), strip(read(out + '/own/W32AN.LOG'))
if len(la) != len(lb):
    print('FAIL answers: 3.1 %d lines, w16 %d' % (len(la), len(lb)))
    bad = True
for x, y in zip(la, lb):
    if x != y:
        print('FAIL answer: 3.1 %s, w16 %s' % (x, y))
        bad = True
sys.exit(1 if bad else 0)
PY
