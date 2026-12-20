#!/bin/sh
# qemu.sh - run a Win16 program as the Windows shell on a PC emulated by
# QEMU, booting MS-DOS 4.00 from a hard disk image: a second emulator
# beside DOSBox, for what depends on the processor (QEMU's -cpu models,
# and the host's own processor under KVM, as a user's virtual machine
# runs w16). Headless (-display none); prints the program's TK.LOG
# afterwards, then WINEXIT when Windows ended.
#
#   usage: tests/qemu.sh PROGRAM.EXE [EXTRA_FILE...]
#
# The image (tools/mkhdd.py): MS-DOS 4.00 built from Microsoft's
# MIT-licensed source (msdos/, built by `make msdos`), HIMEM.SYS
# from the reference install in CONFIG.SYS, the Windows directory, the
# program and the extra files in C:\. AUTOEXEC.BAT runs WIN with the
# program as SYSTEM.INI's shell=, then POWEROFF.COM (APM), which ends QEMU.
# Settings (environment):
#   QEMU_TREE    an install tree (e.g. build/w16) to boot as C:\W16
#                instead of the reference Windows 3.1 (C:\WINDOWS)
#   QEMU_MODE    WIN's switch: /3 (default) or /S
#   QEMU_CPU     QEMU's -cpu model (default qemu32; host needs KVM)
#   QEMU_ACCEL   kvm or tcg (default kvm when /dev/kvm can be opened, else
#                tcg)
#   QEMU_MEM     memory in MB (default 64)
#   QEMU_TIMEOUT seconds (default 180)
#   QEMU_KEEP    a directory: the image and QEMU's output are kept there
#   QEMU_INI     SYSTEM.INI settings, tests/scripts/iniset.py's
#                SECTION:KEY=VALUE, space separated
# Needs qemu-system-i386, mtools, and the MS-DOS build.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
dos=$root/build/msdos/src
ref=$root/.tools/ref/win31/cdrive
[ $# -ge 1 ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
command -v qemu-system-i386 >/dev/null || { echo "qemu.sh: qemu-system-i386 is not installed" >&2; exit 2; }
[ "${W16_DOS:-tddos}" != tddos ] || [ -f "$dos/BIOS/IO.SYS" ] || { echo "qemu.sh: MS-DOS 4.00 not built (make msdos)" >&2; exit 2; }
[ -f "$ref/WINDOWS/HIMEM.SYS" ] || { echo "qemu.sh: no reference install at $ref" >&2; exit 2; }
for f in build/hdd/MBR.BIN build/dos/POWEROFF.COM; do
    [ -f "$root/$f" ] || make -C "$root" "$f" >/dev/null
done
prog=$1; shift
name=$(basename "$prog" | tr a-z A-Z)
work=$(mktemp -d "${TMPDIR:-/tmp}/w16-qemu.XXXXXX")
trap 'rm -rf "$work"' EXIT

if [ -n "${QEMU_TREE:-}" ]; then
    wdir=W16
    cp -r "$QEMU_TREE" "$work/$wdir"
else
    wdir=WINDOWS
    cp -r "$ref/WINDOWS" "$work/$wdir"
fi
# shellcheck disable=SC2086
python3 -I "$root/tests/scripts/iniset.py" "$work/$wdir/SYSTEM.INI" "boot:shell=C:\\$name" ${QEMU_INI:-}
printf 'FILES=30\r\nBUFFERS=20\r\nDEVICE=C:\\HIMEM.SYS\r\n' > "$work/CONFIG.SYS"
printf '@ECHO OFF\r\nPATH C:\\%s\r\nCD \\%s\r\nWIN %s\r\nCD \\\r\nECHO WINEXIT> C:\\WINEXIT.TXT\r\nC:\\POWEROFF.COM\r\n' \
    "$wdir" "$wdir" "${QEMU_MODE:-/3}" > "$work/AUTOEXEC.BAT"
img=$work/hdd.img
python3 "$root/tools/mkhdd.py" "$img" --mbr "$root/build/hdd/MBR.BIN" \
    --os "${W16_DOS:-tddos}" \
    "$work/CONFIG.SYS" "$work/AUTOEXEC.BAT" \
    "$ref/WINDOWS/HIMEM.SYS" "$root/build/dos/POWEROFF.COM" \
    "$work/$wdir=$wdir" "$prog" "$@" 2>&1 | grep -v '^$' || true

accel=${QEMU_ACCEL:-}
if [ -z "$accel" ]; then
    if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm; else accel=tcg; fi
fi
if [ "${QEMU_CPU:-}" = host ] && [ "$accel" != kvm ]; then
    echo "skip qemu.sh: -cpu host needs KVM (/dev/kvm)"
    exit 0
fi
# (-no-reboot: a triple fault ends the run instead of booting again)
timeout -k 10 "${QEMU_TIMEOUT:-180}" qemu-system-i386 \
    -accel "$accel" -cpu "${QEMU_CPU:-qemu32}" -m "${QEMU_MEM:-64}" -machine pc \
    -vga std -display none -no-reboot -monitor none -serial none -parallel none \
    -drive file="$img",format=raw,if=ide,index=0 \
    > "$work/qemu.out" 2>&1 || true
for f in "$wdir/TK.LOG" TK.LOG; do
    MTOOLS_SKIP_CHECK=1 mtype -i "$img@@32256" "::$f" 2>/dev/null | tr -d '\r' || true
done
if MTOOLS_SKIP_CHECK=1 mtype -i "$img@@32256" ::WINEXIT.TXT >/dev/null 2>&1; then
    echo WINEXIT
fi
if [ -s "$work/qemu.out" ]; then
    sed 's/^/qemu: /' "$work/qemu.out"
fi
if [ -n "${QEMU_KEEP:-}" ]; then
    mkdir -p "$QEMU_KEEP"
    cp "$img" "$work/qemu.out" "$QEMU_KEEP/"
fi
