#!/bin/sh
# INT 13h translation (INT13, BLOCKDEV; ARCHITECTURE.md 12.25): TK98.EXE
# (tests/apps/tk98.c) as the shell reads, writes and verifies BIOS disk 81h
# through DPMI 0300h in 386 Enhanced mode, with VXKD.386 (tests/vxd/vxk.asm
# built with FASTDISK) registered as that drive's FastDisk and
# device=*int13, on MS-DOS 4.00 (tests/inputrun.sh INPUTRUN_HDD: Windows
# 3.1's INT13 hooks the BIOS below DOS, INT 2Fh AH=13h, which DOSBox's own
# DOS does not have), with Windows 3.1's WIN386 (ms) or w16's (w16). Disk
# 81h is a blank image (INPUTRUN_HDD2: 4 cylinders, 16 heads, 63 sectors,
# the FastDisk's geometry), so what holds the FastDisk's pattern came
# through INT13. Prints TK98's lines, then VXK's (COM1).
#   usage: tests/int13probe.sh ms|w16
# Output also in build/int13probe-ms|w16{.txt,.com1,/}.
set -u
cd "$(dirname "$0")/.."
w=$1
o=$PWD/build/int13probe-$w
img=$PWD/build/int13probe.img
mkdir -p build
rm -rf "$o" "$o.com1"
[ -f "$img" ] || head -c $((4 * 16 * 63 * 512)) /dev/zero > "$img"
K=.tools/ref/win31/cdrive/WINDOWS/SYSTEM/KRNL386.EXE
set -- -f $K=WINDOWS/SYSTEM/KRNL386.EXE -f build/dos/VXKD.386=WINDOWS/SYSTEM/VXKD.386 \
    -f build/dos/TK98.EXE=TK98.EXE -i "386Enh:+device=vxkd.386" -i "386Enh:+device=*int13" \
    -i 'boot:shell=C:\TK98.EXE'
[ "$w" = w16 ] && set -- "$@" -f build/win386/WIN386.EXE=WINDOWS/SYSTEM/WIN386.EXE
INPUTRUN_HDD=1 INPUTRUN_HDD2=$img DROPIN_MACHINE=svga_s3 DROPIN_CONF="[serial]
serial1=file file:$o.com1" timeout 400 tests/inputrun.sh -b 30 -t 200 tests/scripts/input/wait90.txt "$o" \
    -r -p 386 -c "WIN /3" "$@" > "$o.txt" 2>&1
tr -d '\r' < "$o/work/c/TK.LOG" 2>/dev/null || echo "no TK.LOG"
tr -d '\r' < "$o.com1" | grep -a 'VXK Register D80\|d80\|panic\|not in w16'
