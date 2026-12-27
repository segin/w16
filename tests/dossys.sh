#!/bin/sh
# dossys.sh - a real-mode device driver in CONFIG.SYS under QEMU, headless:
# MS-DOS 4.00 (make msdos) from a hard disk image, then one program from
# AUTOEXEC.BAT, then POWEROFF.COM.
#   usage: tests/dossys.sh OUT.LOG PROGRAM LOG 'LINE|LINE...' FILE...
# LOG: the file PROGRAM writes in C:\, copied to OUT.LOG (COM1: what it
# sends to the serial port). LINE: CONFIG.SYS
# lines. FILE (or FILE=DEST): more files for C:\ (the driver).
# W16_DOS=freedos: FreeDOS instead (a line VERSION=5.0 is what it says it is).
# DOSSYS_ACCEL=tcg: QEMU's own processor (KVM never switches A20 off).
# DOSSYS_ARGS: PROGRAM's arguments. DOSSYS_SECS: the most it takes (90). DOSSYS_MEM: megabytes (16).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1 prog=$2 log=$3 lines=$4; shift 4
work=$(mktemp -d "${TMPDIR:-/tmp}/w16-dossys.XXXXXX")
trap 'rm -rf "$work"' EXIT
printf 'FILES=20\r\nBUFFERS=10\r\nLASTDRIVE=Z\r\n%s\r\n' "$(echo "$lines" | sed 's/|/\r\n/g')" > "$work/CONFIG.SYS"
printf '@ECHO OFF\r\nC:\\%s %s\r\nC:\\POWEROFF.COM\r\n' "$(basename "$prog")" "${DOSSYS_ARGS:-}" > "$work/AUTOEXEC.BAT"
img=$work/hdd.img
python3 "$root/tools/mkhdd.py" "$img" --mbr "$root/build/hdd/MBR.BIN" --os "${W16_DOS:-tddos}" \
    "$work/CONFIG.SYS" "$work/AUTOEXEC.BAT" "$root/build/dos/POWEROFF.COM" "$prog" "$@" > "$work/mk.txt" 2>&1 ||
    { cat "$work/mk.txt"; exit 2; }
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm; else accel=tcg; fi
accel=${DOSSYS_ACCEL:-$accel}
timeout -k 5 "${DOSSYS_SECS:-90}" qemu-system-i386 -accel $accel -cpu qemu32 -m "${DOSSYS_MEM:-16}" \
    -machine pc -vga std -display none -no-reboot -monitor none -serial file:"$work/com1" -parallel none -nic none \
    -drive file="$img",format=raw,if=ide,index=0 > "$work/qemu.out" 2>&1 || true
rm -f "$out"
if [ "$log" = COM1 ]; then tr -d '\r' < "$work/com1" > "$out"
else MTOOLS_SKIP_CHECK=1 mtype -i "$img@@32256" "::$log" 2>/dev/null | tr -d '\r' > "$out" || true; fi
[ -s "$out" ] || { echo "dossys: no $log"; cat "$work/qemu.out"; exit 1; }
