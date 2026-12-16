#!/bin/sh
# Boot 386 Enhanced mode with w16's WIN386.EXE (ARCHITECTURE.md 12) and see
# how far it gets, against Windows 3.1's own WIN386.EXE.
#
# Two runs on QEMU with KVM (the host's processor; TCG where /dev/kvm
# cannot be opened), headless, each booting MS-DOS 4.00 from a hard disk
# image with a copy of the reference install (.tools/ref/win31/cdrive):
# "WIN /3 /B" with build/win386/WIN386.EXE copied over
# WINDOWS\SYSTEM\WIN386.EXE, and the same with Microsoft's
# (tests/qemubox.py drives QEMU). SECS seconds after KERNEL's boot log ends
# each takes a screenshot; the two are compared pixel for pixel.
# Microsoft's KRNL386, USER, GDI and drivers run in both. (Until
# 2026-12-16 the runs were DOSBox-X's.)
#
#   usage: tests/win386.sh [-t SECS] [-m MAXSECS] [-o DIR] [-n] [-i S:K=V]...
#     -t SECS   time between the end of KERNEL's boot log (INITDONE=TSRQuery)
#               and the screenshot (default 10)
#     -m MAXSECS  the most to wait for that end (default 300: busy hosts)
#     -o DIR    where the screenshots, boot logs and the VMM's trace go
#               (default build/win386-<timestamp>)
#     -n        only w16's run (no reference run, no comparison)
#     -i S:K=V  set key K in section S of SYSTEM.INI (repeatable), e.g.
#               w16:vmmtrace=1 for the VMM's detailed trace (COM1)
#     -c ARGS   WIN's arguments (default "/3 /B")
#     -f SRC=DST  copy SRC to C:\DST in both runs (repeatable), e.g.
#               build/dos/VXP.386=WINDOWS/SYSTEM/VXP.386
#     -x ACTS   input once the boot is done, before the screenshot: words
#               separated by ";" (e.g. "mousemove 300 200;sleep 1;click 1;
#               key alt+f4"): mousemove X Y, click, key KEYS, sleep SECS;
#               the screenshot follows SECS seconds later
# WIN386_WAIT=1: after the screenshot, wait (up to MAXSECS) for Windows to
# end. Prints the VMM's trace (from COM1), KRNL386's BOOTLOG.TXT summary and
# the comparison; exit status 0 when the screens are identical.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
ref=$root/.tools/ref/win31/cdrive
[ -d "$ref" ] || ref=$(cd "$root/../../.." && pwd)/.tools/ref/win31/cdrive
secs=10 maxsecs=300 out= norefrun= inis= winargs='/3 /B' acts= files=
while getopts t:m:o:ni:c:x:f: opt; do
    case $opt in
    t) secs=$OPTARG ;;
    m) maxsecs=$OPTARG ;;
    o) out=$OPTARG ;;
    n) norefrun=1 ;;
    i) inis="$inis $OPTARG" ;;
    c) winargs=$OPTARG ;;
    x) acts=$OPTARG ;;
    f) files="$files $OPTARG" ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
[ -f "$ref/WINDOWS/WIN.COM" ] || { echo "no reference install at $ref" >&2; exit 2; }
[ -f "$root/build/win386/WIN386.EXE" ] || { echo "build/win386/WIN386.EXE missing (make win386)" >&2; exit 2; }
[ -n "$out" ] || out=$root/build/win386-$(date +%Y%m%d-%H%M%S)
mkdir -p "$out"

run() {   # run NAME (w16|ms)
    name=$1
    d=$(mktemp -d)
    : > "$d/empty"
    # (KERNEL's boot log from this run alone)
    set -- -F "$d/empty=WINDOWS/BOOTLOG.TXT"
    [ "$name" = w16 ] && set -- "$@" -F "$root/build/win386/WIN386.EXE=WINDOWS/SYSTEM/WIN386.EXE"
    for f in $files; do set -- "$@" -F "$f"; done
    for i in $inis; do set -- "$@" -i "$i"; done
    {
        echo "waitfile WINDOWS/BOOTLOG.TXT INITDONE=TSRQuery $maxsecs"
        if [ -n "$acts" ]; then
            echo "sleep 3"
            echo "$acts" | tr ';' '\n' | while read -r a; do
                case $a in
                '') ;;
                mousemove*) echo "mouse ${a#mousemove }" ;;
                click*) echo "click" ;;
                *) echo "$a" ;;
                esac
            done
        fi
        echo "sleep $secs"
        echo "shot s"
        [ -z "${WIN386_WAIT:-}" ] || echo "waitfile WINEXIT.TXT WINEXIT $maxsecs"
    } > "$d/script"
    accel=tcg cpu=qemu32
    if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm cpu=host; fi
    python3 -I "$root/tests/qemubox.py" -o "$d/o" -a "$accel" -c "$cpu" -t $((maxsecs * 2 + secs + 60)) \
        -w "$winargs > C:\\OUT.TXT" -C "$d/c" "$@" "$d/script" > "$d/qemubox.log" 2>&1 || true
    [ -f "$d/o/s.png" ] && cp "$d/o/s.png" "$out/$name.png"
    [ -f "$d/c/WINDOWS/BOOTLOG.TXT" ] && tr -d '\r' < "$d/c/WINDOWS/BOOTLOG.TXT" > "$out/$name-bootlog.txt"
    [ -f "$d/c/OUT.TXT" ] && tr -d '\r' < "$d/c/OUT.TXT" > "$out/$name-out.txt"
    [ -f "$d/o/com1.txt" ] && cp "$d/o/com1.txt" "$out/$name-com1.txt"
    cat "$d/qemubox.log" "$d/o/input.log" > "$out/$name-qemu.log" 2>/dev/null || true
    [ -n "${WIN386_KEEP:-}" ] && echo "kept $d" || rm -rf "$d"
}

run w16
[ -n "$norefrun" ] || run ms

echo "== w16's WIN386: the VMM's trace (COM1)"
[ -f "$out/w16-com1.txt" ] && tr -d '\r' < "$out/w16-com1.txt" | cut -c1-300 | head -40
echo "== w16's WIN386: standard output"
[ -f "$out/w16-out.txt" ] && cat "$out/w16-out.txt" || echo "(none: still running at the time limit)"
for n in w16 ms; do
    [ -f "$out/$n-bootlog.txt" ] || continue
    echo "== $n: BOOTLOG.TXT: $(grep -c . "$out/$n-bootlog.txt") lines, last: $(tail -1 "$out/$n-bootlog.txt")"
done
status=1
if [ -z "$norefrun" ] && [ -f "$out/w16.png" ] && [ -f "$out/ms.png" ]; then
    diffpx=$(compare -metric AE "$out/w16.png" "$out/ms.png" "$out/diff.png" 2>&1 || true)
    echo "== screenshots: $out/w16.png $out/ms.png; differing pixels: $diffpx"
    [ "${diffpx%% *}" = 0 ] && status=0      # compare prints "0 (0)"
else
    echo "== screenshot: $out/w16.png"
fi
exit $status
