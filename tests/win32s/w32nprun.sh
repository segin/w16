#!/bin/sh
# W32NP (tests/win32s/w32np.c: MPR's network enumeration, ADVAPI32's
# token functions and USER32's wsprintfW, reached by name) built, then
# run under QEMU on Windows 3.1 with Microsoft's Win32s (the reference
# install) and on w16's own Win32s; every answer in C:\W32NP.LOG compared.
#   usage: tests/win32s/w32nprun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32np.obj" "$root/tests/win32s/w32np.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32NP.EXE" file "$out/w32np.obj" option start=_w32npmain \
    library kernel32,user32 libpath "$W/lib386/nt"
OWNRUN_REF=1 OWNRUN_W16FONTS=1 OWNRUN_SECS=${W32NPRUN_SECS:-60} \
    "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32NP.EXE" > /dev/null 2>&1 || true
OWNRUN_SECS=${W32NPRUN_SECS:-60} "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32NP.EXE" > /dev/null 2>&1 || true
python3 -I - "$out" <<'PY'
import re, sys
out = sys.argv[1]
bad = False
def read(f):
    try:
        return open(f).read()
    except OSError:
        return ''
strip = lambda t: [re.sub(r' \(\d+ ms\)', '', l.strip()) for l in t.split('\n') if l.strip()]
la, lb = strip(read(out + '/ref/W32NP.LOG')), strip(read(out + '/own/W32NP.LOG'))
if len(la) != len(lb):
    print('FAIL answers: 3.1 %d lines, w16 %d' % (len(la), len(lb)))
    bad = True
for x, y in zip(la, lb):
    if x != y:
        print('FAIL answer: 3.1 %s, w16 %s' % (x, y))
        bad = True
sys.exit(1 if bad else 0)
PY
