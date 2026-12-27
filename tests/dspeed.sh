#!/bin/sh
# How long display drivers take on w16's tree under QEMU (KVM), side by
# side: DSPEED.EXE (tests/apps/dspeed.c), microseconds for each operation.
#   usage: tests/dspeed.sh OUTDIR [WHAT...]     (vga ms 800x600x4 800x600x8)
# WHAT: vga (w16's VGA.DRV), ms (Windows 3.1's), WxHxBITS (w16's SVGA.DRV).
# One after the other, on an idle machine: they are times.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
[ $# != 0 ] || set -- vga ms 800x600x4 800x600x8
make -s -C "$root" build/dos/DSPEED.EXE build/dos/VGA.DRV build/dos/SVGA.DRV > /dev/null
for w in "$@"; do
    files= ini="boot:display.drv=vga.drv"
    case $w in
    vga) files="$root/build/dos/VGA.DRV=W16/SYSTEM/VGA.DRV" ;;
    ms) files="$root/.tools/ref/win31/cdrive/WINDOWS/SYSTEM/VGA.DRV=W16/SYSTEM/VGA.DRV" ;;
    *) files="$root/build/dos/SVGA.DRV=W16/SYSTEM/SVGA.DRV"
        x=${w%x*}
        ini="boot:display.drv=svga.drv svga:Width=${x%x*} svga:Height=${x#*x} svga:BitsPerPixel=${w##*x}" ;;
    esac
    # shellcheck disable=SC2086
    OWNRUN_SECS=${DSPEED_SECS:-70} OWNRUN_SYSINI="$ini" "$root/tests/win32s/ownrun.sh" "$out/$w" \
        "$root/build/dos/DSPEED.EXE" -- $files > "$out/$w.txt" 2>&1 || :
    tr -d '\r' < "$out/$w/DSPEED.LOG" > "$out/$w.log" 2>/dev/null || echo "none" > "$out/$w.log"
    rm -rf "$out/$w/tree" "$out/$w/hdd.img"
done
python3 - "$out" "$@" <<'P'
import sys
out, whats = sys.argv[1], sys.argv[2:]
t = {w: dict(l.rsplit(None, 1) for l in open('%s/%s.log' % (out, w)) if len(l.split()) > 1) for w in whats}
print('%-20s' % '' + ''.join('%12s' % w for w in whats))
for k in dict.fromkeys(k for w in whats for k in t[w]):
    print('%-20s' % k + ''.join('%12s' % t[w].get(k, '-') for w in whats))
P
