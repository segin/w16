#!/bin/bash
# VXF.386 (tests/vxd/vxf.c), the probe VxD for devices' events, through a 386
# Enhanced mode session (as vxkprobe.sh), with Microsoft's WIN386.EXE (ms) or
# w16's (w16), Microsoft's KRNL386 and the rest. Prints the VXF lines of COM1;
# "cmp" runs both and compares (ARCHITECTURE.md 12.43).
#   usage: tests/vxfprobe.sh ms|w16|cmp [inputrun options...]
# Output also in build/vxfprobe-ms|w16{.com1,.txt,/}.
set -u
cd "$(dirname "$0")/.."
w=$1
if [ "$w" = cmp ]; then
    "$0" ms | grep "^VXF" > build/vxf-ms.txt; "$0" w16 | grep "^VXF" > build/vxf-w16.txt
    grep -q "windows client" build/vxf-ms.txt || { echo "FAIL vxf: Microsoft's did not get to the end"; exit 1; }
    # (of two time-outs at once 3.1 calls one with interrupts on, by mistake)
    # (and where the last time-out finds Windows, in V86 mode or not, is chance: Microsoft's differs from run to run)
    same() { sed '/time-out [12]/d; /^VXF windows /s/client if.*/client/' "$1"; }
    if diff <(same build/vxf-ms.txt) <(same build/vxf-w16.txt); then echo "ok   vxf: $(wc -l < build/vxf-ms.txt) lines the same"; exit 0; else echo "FAIL vxf"; exit 1; fi
fi
shift
K=.tools/ref/win31/cdrive/WINDOWS/SYSTEM/KRNL386.EXE
o=$PWD/build/vxfprobe-$w
rm -rf "$o" "$o.com1"
set -- -f $K=WINDOWS/SYSTEM/KRNL386.EXE -f build/dos/VXF.386=WINDOWS/SYSTEM/VXF.386 -i "386Enh:+device=vxf.386" "$@"
[ "$w" = w16 ] && set -- "$@" -f build/win386/WIN386.EXE=WINDOWS/SYSTEM/WIN386.EXE
DROPIN_MACHINE=svga_s3 DROPIN_CONF="[serial]
serial1=file file:$o.com1" timeout 400 tests/inputrun.sh -s -b 200 -t 200 tests/scripts/input/exitwin.txt "$o" \
    -r -p 386 -c "WIN /3 /B" "$@" > "$o.txt" 2>&1
tail -n 3 "$o/input.log"
tr -d '\r' < "$o.com1" | grep -a 'VXF\|panic\|exit'
