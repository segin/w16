#!/bin/sh
# qemuboxcheck.sh - a DOS box in 386 Enhanced mode on QEMU's PC (its
# SeaBIOS and standard VGA, the Bochs VBE adapter), w16's tree, 2 GB and
# HimemX when it is there (the user's report, 2026-12-06: on QEMU a
# windowed MS-DOS Prompt turned SVGA.DRV's screen black, its keyboard
# died after a key or two, and its text came into the window split and
# interleaved after full screen).
#
#   usage: tests/qemuboxcheck.sh -o OUTDIR [vga|svga|load|enter|early|cad4|cad8|cad24]
# Input: tests/scripts/qemu/boxcheck.txt (tests/qemubox.py). Checks:
#   keys     VER > C:\FS.TXT typed full screen and VER > C:\WIN.TXT typed
#            in the window both ran (the files hold MS-DOS's version)
#   text     the window after full screen and back, nothing typed, is the
#            window before (all but a few pixels: the cursor)
#   screen   svga: the desktop away from the window is what it was before
#            the window opened (1024 x 768 x 8)
# Part load: tests/scripts/qemu/loadbox.txt on a loaded host (qemubox.py
# -L), TK89 reading the disk in Windows meanwhile (tests/apps/tk89.c): the
# box started and ended eight times (the user's report,
# 2026-12-06: on a busy desktop a box's start now and then stopped
# everything with its icon half drawn, or a second box kept the processor
# for good). Checks:
#   boxes    COM1's trace has each box's program ended, none faulted
#   end      the desktop after the last box is the desktop before the first
# Part enter: tests/scripts/qemu/enterbox.txt, SVGA.DRV at 1024 x 768 x
# 24 and QEMU's -cpu host (KVM; else its qemu32), as the user's: Program
# Manager's Command Prompt started with Enter after the mouse was idle,
# and ended with EXIT, sixteen times over, Enter held 30 to 120 ms (the
# user's report, 2026-12-06: mostly everything stopped with the box's icon
# empty: WIN386 ended in a box's first instructions, its keyboard
# interrupt's handler switched out halfway through DOS's STACKS). Checks:
#   boxes    COM1's trace has each box's program ended, no VMM panic
# Part early: tests/scripts/qemu/earlybox.txt, else as enter: keys typed
# while the box starts, then EXIT, eight times over (2026-12-25: the box
# took no key any more). Check: boxes, as enter
# Parts cad4, cad8, cad24: tests/scripts/qemu/cadbox.txt on SVGA.DRV at 800
# x 600 x 4, 1024 x 768 x 8 and x 24: Ctrl+Alt+Del's text screen and back,
# twice (2026-12-26: Windows' mode did not come back from it). Checks:
#   screen   the text screen is one (720 x 400)
#   back     the desktop is what it was, each time
#   menu     Alt+F opens Program Manager's menu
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
# (one make at a time: the boot test runs the parts side by side, and two
# makes of TK89.EXE at once left an invalid object file)
mkdir -p "$root/build"
for f in build/hdd/MBR.BIN build/dos/POWEROFF.COM build/dos/TK89.EXE; do
    [ -f "$root/$f" ] || flock "$root/build/.qemuboxcheck.lock" make -C "$root" "$f" >/dev/null
done
script=boxcheck.txt
set -- -T "$root/build/w16" -m 2048 -q=-device -q=sb16 -g FS.TXT -g WIN.TXT -t 400
for x in "$root/.tools/himemx/HIMEMX.EXE"; do
    [ -f "$x" ] && { set -- "$@" -x "$x"; break; }
done
case $part in
vga) ;;
svga) set -- "$@" -i boot:display.drv=svga.drv -i svga:Width=1024 -i svga:Height=768 -i svga:BitsPerPixel=8 ;;
load) set -- "$@" -L -t 700 -f "$root/build/dos/TK89.EXE=TK89.EXE"; script=loadbox.txt ;;
enter|early)
    set -- "$@" -t 500 -i boot:display.drv=svga.drv -i svga:Width=1024 -i svga:Height=768 -i svga:BitsPerPixel=24
    [ -r /dev/kvm ] && [ -w /dev/kvm ] && set -- "$@" -c host
    [ $part = enter ] || set -- "$@" -L       # (the box behind with its keys)
    script=${part}box.txt ;;
cad4|cad8|cad24)
    w=1024 h=768; [ $part = cad4 ] && w=800 h=600
    set -- "$@" -i boot:display.drv=svga.drv -i svga:Width=$w -i svga:Height=$h -i svga:BitsPerPixel=${part#cad}
    script=cadbox.txt ;;
*) echo "qemuboxcheck: no part $part" >&2; exit 2 ;;
esac
o=$out/$part
rm -rf "$o"
mkdir -p "$out"
python3 -I "$root/tests/qemubox.py" -o "$o" "$@" "$root/tests/scripts/qemu/$script" > "$o.txt" 2>&1 || true
python3 -I - "$o" "$part" <<'EOF'
import os, sys
o, part = sys.argv[1], sys.argv[2]
fails = []
try:
    from PIL import Image, ImageChops
except ImportError:
    Image = None
def shot(n):
    p = os.path.join(o, n + '.png')
    return Image.open(p).convert('RGB') if os.path.exists(p) else None
def differ(a, b, box=None):
    if box:
        a, b = a.crop(box), b.crop(box)
    d = ImageChops.difference(a, b).convert('L').point(lambda v: 255 if v else 0)
    return d.histogram()[255]
if part in ('enter', 'early'):
    want = 16 if part == 'enter' else 8
    p = os.path.join(o, 'com1.txt')
    t = open(p, 'rb').read().decode('latin-1') if os.path.exists(p) else ''
    ended, panic = t.count("'s program ended"), t.find('VMM panic')
    if ended != want or panic >= 0:
        fails.append('boxes: %d of %d ended%s' % (ended, want, ', ' + t[panic:].split('\n')[0] if panic >= 0 else ''))
    for f in fails:
        print('FAIL qemuboxcheck %s: %s (%s)' % (part, f, o))
    if not fails:
        print('ok qemuboxcheck %s' % part)
    sys.exit(len(fails))
if part.startswith('cad'):
    size = (800, 600) if part == 'cad4' else (1024, 768)
    s = [shot(n) for n in ('00-desktop', '01-screen', '02-back', '03-again', '04-menu')] if Image else []
    if Image and None in s:
        fails.append('no shots')
    elif Image:
        if s[0].size != size:
            fails.append('the desktop is %dx%d' % s[0].size)
        if len(s[0].getcolors(1 << 20) or [0, 0]) < 2:
            fails.append('the desktop is one colour')
        if s[1].size != (720, 400):
            fails.append('screen: %dx%d' % s[1].size)
        for n, b in (('back', s[2]), ('back again', s[3])):
            if b.size != s[0].size:
                fails.append('%s: the screen is %dx%d' % ((n,) + b.size))
            elif differ(s[0], b):
                fails.append('%s: %d pixels differ' % (n, differ(s[0], b)))
        if s[4].size == s[3].size and differ(s[3], s[4]) < 1000:
            fails.append('menu: none')
    for f in fails:
        print('FAIL qemuboxcheck %s: %s (%s)' % (part, f, o))
    if not fails:
        print('ok qemuboxcheck %s' % part)
    sys.exit(len(fails))
if part == 'load':
    p = os.path.join(o, 'com1.txt')
    t = open(p, 'rb').read().decode('latin-1') if os.path.exists(p) else ''
    ended, faults = t.count("'s program ended"), t.count(': a fault at ')
    if ended != 8 or faults:
        fails.append('boxes: %d of 8 ended, %d faulted' % (ended, faults))
    if Image:
        a, b = shot('00-desktop'), shot('09-end')
        if not a or not b or a.size != b.size:
            fails.append('end: no shots')
        elif differ(a, b) > 50:
            fails.append('end: the desktop differs in %d pixels' % differ(a, b))
    for f in fails:
        print('FAIL qemuboxcheck %s: %s (%s)' % (part, f, o))
    if not fails:
        print('ok qemuboxcheck %s' % part)
    sys.exit(len(fails))
for name in ('FS.TXT', 'WIN.TXT'):
    p = os.path.join(o, name)
    t = open(p, 'rb').read().decode('latin-1') if os.path.exists(p) else ''
    if 'Version 4.00' not in t:
        fails.append('keys: %s %s' % (name, 'without the version' if t else 'not written'))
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
