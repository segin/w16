#!/bin/sh
# qemuboxcheck.sh - a DOS box in 386 Enhanced mode on QEMU's PC (its
# SeaBIOS and standard VGA, the Bochs VBE adapter), w16's tree, 2 GB and
# HimemX when it is there (the user's report, 2026-12-06: on QEMU a
# windowed MS-DOS Prompt turned SVGA.DRV's screen black, its keyboard
# died after a key or two, and its text came into the window split and
# interleaved after full screen).
#
#   usage: tests/qemuboxcheck.sh -o OUTDIR [vga|svga]
# Input: tests/scripts/qemu/boxcheck.txt (tests/qemubox.py). Checks:
#   keys     VER > C:\FS.TXT typed full screen and VER > C:\WIN.TXT typed
#            in the window both ran (the files hold MS-DOS's version)
#   text     the window after full screen and back, nothing typed, is the
#            window before (all but a few pixels: the cursor)
#   screen   svga: the desktop away from the window is what it was before
#            the window opened (1024 x 768 x 8)
# Prints "ok" or "FAIL ..." lines; exit status the failures. KVM when
# /dev/kvm can be opened (QEMU's qemu32 processor), else TCG.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
out=
while getopts o: opt; do
    case $opt in
    o) out=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
part=${1:-vga}
[ -n "$out" ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
command -v qemu-system-i386 >/dev/null || { echo "skip qemuboxcheck: qemu-system-i386 is not installed"; exit 0; }
for f in build/hdd/MBR.BIN build/dos/POWEROFF.COM; do
    [ -f "$root/$f" ] || make -C "$root" "$f" >/dev/null
done
set -- -T "$root/build/w16" -m 2048 -q=-device -q=sb16 -g FS.TXT -g WIN.TXT -t 400
for x in "$root/.tools/himemx/HIMEMX.EXE"; do
    [ -f "$x" ] && { set -- "$@" -x "$x"; break; }
done
case $part in
vga) ;;
svga) set -- "$@" -i boot:display.drv=svga.drv -i svga:Width=1024 -i svga:Height=768 -i svga:BitsPerPixel=8 ;;
*) echo "qemuboxcheck: no part $part" >&2; exit 2 ;;
esac
o=$out/$part
rm -rf "$o"
mkdir -p "$out"
python3 -I "$root/tests/qemubox.py" -o "$o" "$@" "$root/tests/scripts/qemu/boxcheck.txt" > "$o.txt" 2>&1 || true
python3 -I - "$o" "$part" <<'EOF'
import os, sys
o, part = sys.argv[1], sys.argv[2]
fails = []
for name in ('FS.TXT', 'WIN.TXT'):
    p = os.path.join(o, name)
    t = open(p, 'rb').read().decode('latin-1') if os.path.exists(p) else ''
    if 'Version 4.00' not in t:
        fails.append('keys: %s %s' % (name, 'without the version' if t else 'not written'))
try:
    from PIL import Image, ImageChops
except ImportError:
    Image = None
def shot(n):
    p = os.path.join(o, n + '.png')
    return Image.open(p).convert('RGB') if os.path.exists(p) else None
if Image:
    a, b = shot('02-ver'), shot('04-window')
    if not a or not b:
        fails.append('text: no shots')
    elif a.size != b.size:
        fails.append('text: the screen is %dx%d, was %dx%d' % (b.size + a.size))
    else:
        d = ImageChops.difference(a, b).convert('L').point(lambda v: 255 if v else 0)
        n = d.histogram()[255]
        if n > 400:
            fails.append('text: the window differs in %d pixels after full screen and back' % n)
    if part == 'svga':
        a, b = shot('00-desktop'), shot('01-window')
        if not a or not b or a.size != (1024, 768) or b.size != (1024, 768):
            fails.append('screen: not 1024 x 768 (%s, %s)' % (a and a.size, b and b.size))
        else:
            box = (700, 520, 1024, 740)
            d = ImageChops.difference(a.crop(box), b.crop(box)).convert('L').point(lambda v: 255 if v else 0)
            n = d.histogram()[255]
            if n > 50:
                fails.append('screen: the desktop changed in %d pixels when the window opened' % n)
for f in fails:
    print('FAIL qemuboxcheck %s: %s (%s)' % (part, f, o))
if not fails:
    print('ok qemuboxcheck %s' % part)
sys.exit(len(fails))
EOF
