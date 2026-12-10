#!/bin/sh
# SSE and the coprocessor's state per VM (ARCHITECTURE.md 12.26): TK99.EXE
# (tests/apps/tk99.c) as the shell on a Pentium III (DOSBox-X
# cputype=pentium_iii) in 386 Enhanced mode on MS-DOS 4.00 (tests/inputrun.sh
# INPUTRUN_HDD: DOS boxes), with Windows 3.1's WIN386 (ms: SSE is an invalid
# opcode there, CR4.OSFXSR clear) or w16's (w16). TK99 runs an ADDPS, then
# holds its own XMM7 and x87 ST0 while VX21.COM (tests/dos/vx21.asm) holds
# other values in a DOS box; each then checks its own.
#   usage: tests/sseprobe.sh ms|w16
# Output also in build/sseprobe-ms|w16{.txt,/}.
set -u
cd "$(dirname "$0")/.."
w=$1
o=$PWD/build/sseprobe-$w
rm -rf "$o"
K=.tools/ref/win31/cdrive/WINDOWS/SYSTEM/KRNL386.EXE
set -- -f $K=WINDOWS/SYSTEM/KRNL386.EXE -f build/dos/TK99.EXE=TK99.EXE -f build/dos/VX21.COM=VX21.COM \
    -i 'boot:shell=C:\TK99.EXE'
[ "$w" = w16 ] && set -- "$@" -f build/win386/WIN386.EXE=WINDOWS/SYSTEM/WIN386.EXE
INPUTRUN_HDD=1 DROPIN_CPUTYPE=pentium_iii DROPIN_MACHINE=svga_s3 DROPIN_CONF="[serial]
serial1=file file:$o.com1" timeout 400 \
    tests/inputrun.sh -b 30 -t 200 tests/scripts/input/wait90.txt "$o" -r -p 386 -c "WIN /3" "$@" > "$o.txt" 2>&1
tr -d '\r' < "$o/work/c/TK.LOG" 2>/dev/null || echo "no TK.LOG"
[ -f "$o.com1" ] && tr -d '\r' < "$o.com1" | grep -a "coprocessor"
