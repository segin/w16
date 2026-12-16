#!/bin/sh
# qinputrun.sh - tests/inputrun.sh's scenarios on QEMU with KVM (the
# host's processor; TCG where /dev/kvm cannot be opened) instead of DOSBox:
# Windows 3.1 booted from a hard disk image with MS-DOS 4.00 (built from
# Microsoft's MIT-licensed source), driven by tests/qemubox.py through
# QEMU's QMP (keys, typing, the mouse, screendumps). Headless.
#
#   usage: tests/qinputrun.sh [-s] [-b SECS] [-t SECS] SCRIPT OUTDIR [-r] [-T TREE]
#                             [-f SRC=DST]... [-i [FILE:]SEC:KEY=VALUE]...
#     -s        the script starts once Windows is up (the screen still for
#               5 seconds with an active window: Program Manager), at most
#               -b SECS (default 120) after QEMU starts; without -s it
#               starts -b SECS (default 25) after
#     -t SECS   the whole run's limit (default 120)
#     -r        the reference Windows 3.1 (.tools/ref/win31/cdrive: the
#               default)        -T TREE  an install tree booted as C:\W16
#     -f SRC=DST  a file put at DST of C:\ (e.g. build/dos/CALENDAR.EXE=
#               WINDOWS/CALENDAR.EXE), as tests/dropin.sh's -f
#     -i [FILE:]SEC:KEY=VALUE  a setting of SYSTEM.INI, or of FILE
#               (WIN.INI:windows:device=...)
# SCRIPT: inputrun.sh's lines that qemubox.py knows (sleep, key, type, shot,
# mouse, click, dclick, settle, ...). OUTDIR gets the shots (NAME.png),
# input.log, com1.txt and the whole of C:\ after the run in work/c, as
# inputrun.sh leaves them.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
settle= boot= total=120
while getopts sb:t: opt; do
    case $opt in
    s) settle=1 ;;
    b) boot=$OPTARG ;;
    t) total=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 2 ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
script=$1 out=$2
shift 2
# (dropin.sh's options turned into qemubox.py's, in the positional
# parameters: values may hold blanks)
tree=
n=$#
while [ "$n" -gt 0 ]; do
    a=$1
    shift
    n=$((n - 1))
    case $a in
    -r) ;;
    -T) tree=$1; shift; n=$((n - 1)) ;;
    -f) set -- "$@" -F "$1"; shift; n=$((n - 1)) ;;
    -i) set -- "$@" -i "$1"; shift; n=$((n - 1)) ;;
    *) echo "qinputrun.sh: unknown option $a" >&2; exit 2 ;;
    esac
done
rm -rf "$out"
mkdir -p "$out"
out=$(cd "$out" && pwd)
for f in build/hdd/MBR.BIN build/dos/POWEROFF.COM; do
    [ -f "$root/$f" ] || make -C "$root" "$f" >/dev/null
done
# the script, after the wait for Windows
if [ -n "$settle" ]; then
    printf 'ready %s\n' "${boot:-120}" > "$out/.script"
else
    printf 'sleep %s\n' "${boot:-25}" > "$out/.script"
fi
cat "$script" >> "$out/.script"
accel=tcg cpu=qemu32
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm cpu=host; fi
echo "$accel" > "$out/accel.txt"
[ -z "$tree" ] || set -- "$@" -T "$tree"
# every boot starts at the same moment, Monday 15 June 1992 10:00, as
# tests/dropin.sh's (CLOCKSET.COM): screens never show the host's date or
# time, and Calendar's alarm scenario has its 10:00 row
# (characters typed 0.3 s apart, keys 0.3 s apart: QINPUTRUN_KEYDELAY;
# faster, Calendar drawing each one, Windows' input queue overflowed and
# the keys after a long line were lost)
QEMUBOX_KEYDELAY=${QINPUTRUN_KEYDELAY:-0.3} \
python3 -I "$root/tests/qemubox.py" -o "$out" -a "$accel" -c "$cpu" -t "$total" -C "$out/work/c" \
    -q=-rtc -q=base=1992-06-15T10:00:00 "$@" "$out/.script"
