#!/bin/sh
# Calendar's calls into USER and GDI recorded (probe US1's tooling, ARCHITECTURE.md
# 10), on QEMU (tests/qinputrun.sh): USRX.DLL, a forwarder to USER generated
# by tools/mkinterpose.py (every ordinal, returns recorded through
# USTRACE.DLL), GDX.DLL the same for GDI, and a scratch copy of a
# CALENDAR.EXE whose imports of USER and GDI are renamed to USRX and GDX (tools/nerename.py: its NE header tables only), in the
# reference Windows 3.1; SCRIPT (default tests/scripts/input/calendar.txt)
# run, the calls decoded into OUTDIR/trace.txt (tools/ustrace.py).
#   usage: tests/caltrace.sh OUTDIR [CALENDAR.EXE [SCRIPT]]
#     CALENDAR.EXE  default Microsoft's (the reference install's); e.g.
#                   build/dos/CALENDAR.EXE for w16's
# Microsoft's binaries are only read for their NE header tables (names,
# ordinals, imports), never disassembled.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tests/caltrace.sh OUTDIR [CALENDAR.EXE [SCRIPT]]}
ref=$root/.tools/ref/win31/cdrive/WINDOWS
cal=${2:-$ref/CALENDAR.EXE}
script=${3:-$root/tests/scripts/input/calendar.txt}
mkdir -p "$out/gen"
out=$(cd "$out" && pwd)
make -C "$root" -s build/dos/USTRACE.DLL >/dev/null
python3 "$root/tools/mkinterpose.py" --name USRX --target USER --real "$ref/SYSTEM/USER.EXE" --modid 0 \
    --spec "$root/.tools/wine/specs/user.spec" --ret all "$out/gen" >/dev/null
nasm -f obj -o "$out/gen/USRX.o" "$out/gen/USRX.asm"
env WATCOM=/opt/watcom /opt/watcom/binl64/wlink @"$out/gen/USRX.lnk" \
    name "$out/gen/USRX.DLL" file "$out/gen/USRX.o" >/dev/null
python3 "$root/tools/mkinterpose.py" --name GDX --target GDI --real "$ref/SYSTEM/GDI.EXE" --modid 1 \
    --spec "$root/.tools/wine/specs/gdi.spec" --ret all "$out/gen" >/dev/null
nasm -f obj -o "$out/gen/GDX.o" "$out/gen/GDX.asm"
env WATCOM=/opt/watcom /opt/watcom/binl64/wlink @"$out/gen/GDX.lnk" \
    name "$out/gen/GDX.DLL" file "$out/gen/GDX.o" >/dev/null
cp "$cal" "$out/gen/CALENDAR.EXE"
chmod u+w "$out/gen/CALENDAR.EXE"
python3 "$root/tools/nerename.py" "$out/gen/CALENDAR.EXE" --import USER=USRX --import GDI=GDX
"$root/tests/qinputrun.sh" -s -t 240 "$script" "$out/run" -r \
    -f "$out/gen/CALENDAR.EXE=WINDOWS/CALENDAR.EXE" -f "$out/gen/USRX.DLL=WINDOWS/SYSTEM/USRX.DLL" \
    -f "$out/gen/GDX.DLL=WINDOWS/SYSTEM/GDX.DLL" \
    -f "$root/build/dos/USTRACE.DLL=WINDOWS/SYSTEM/USTRACE.DLL" -i "ustrace:cap=0" > "$out/run.txt" 2>&1 || true
cp "$out/run/work/c/USTRACE.BIN" "$out/run/work/c/USCOUNT.BIN" "$out/run/work/c/USSEGS.TXT" "$out/" 2>/dev/null || true
python3 "$root/tools/ustrace.py" "$out" > "$out/trace.txt" 2>&1 || true
echo "trace: $out/trace.txt ($(wc -l < "$out/trace.txt") lines)"
