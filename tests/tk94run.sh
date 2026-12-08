#!/bin/sh
# Run probe TK94 (tests/apps/tk94.c: KERNEL's functions given a bad
# pointer) through tests/us27run.sh: on Windows 3.1 under KRNL286
# (OUT/ref286) and KRNL386 (OUT/ref386), and with w16's KRNL286 and
# KRNL386 dropped into it (OUT/w16-286, OUT/w16-386); then once more on
# 3.1 with TEMP set to a directory without a drive letter (OUT/temp*:
# its "TEMPDRIVE" line, GetTempDrive's answer).
#   usage: tests/tk94run.sh OUT
# Then: tools/obsref.py OUT/ref286/us27.log OUT/ref386/us27.log |
#           grep -v '"OpenFile[OP]\.R' > tests/apps/tk94ref.h
# (OpenFile with a read-only OFSTRUCT is left out: the emulator lets
# 3.1's KRNL386 write it and faults on w16's, where a processor faults
# on both; the boot-test case gpkernel skips those two cases)
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1
mkdir -p "$out"
export US27_PROBE=TK94
r=$root/tests/us27run.sh
"$r" "$out/ref286" -r -p 386x > "$out/ref286.txt" 2>&1 &
"$r" "$out/ref386" -r -3 -p 386x > "$out/ref386.txt" 2>&1 &
"$r" "$out/w16-286" -p 386x > "$out/w16-286.txt" 2>&1 &
"$r" "$out/w16-386" -3 -p 386x > "$out/w16-386.txt" 2>&1
wait
# TEMP without a drive letter: WIN started from a batch file that sets it
bat=$out/tk94temp.bat
printf 'MD C:\\TMP\r\nSET TEMP=\\TMP\r\nWIN /S\r\n' > "$bat"
"$root/tests/dropin.sh" -r -p 386x -t 120 -o "$out/temp" -W WINDOWS/TK.LOG \
    -f "$root/build/dos/TK94.EXE=TK94.EXE" -f "$bat=TK94TEMP.BAT" -c 'C:\TK94TEMP.BAT' \
    -i 'boot:shell=C:\TK94.EXE' -i 'WIN.INI:TK94:last=-1' > "$out/temp.txt" 2>&1 || true
grep -h TEMPDRIVE "$out/temp/c/WINDOWS/TK.LOG" > "$out/temp.log" 2>/dev/null || true
"$root/tests/dropin.sh" -p 386x -t 120 -o "$out/tempw16" -W WINDOWS/TK.LOG \
    -f "$root/build/dos/TK94.EXE=TK94.EXE" -f "$bat=TK94TEMP.BAT" -c 'C:\TK94TEMP.BAT' \
    -i 'boot:shell=C:\TK94.EXE' -i 'WIN.INI:TK94:last=-1' > "$out/tempw16.txt" 2>&1 || true
grep -h TEMPDRIVE "$out/tempw16/c/WINDOWS/TK.LOG" > "$out/tempw16.log" 2>/dev/null || true
cat "$out"/ref286.txt "$out"/ref386.txt "$out"/w16-286.txt "$out"/w16-386.txt
echo "3.1 with TEMP=\\TMP: $(cat "$out/temp.log")"
echo "w16 with TEMP=\\TMP: $(cat "$out/tempw16.log")"
