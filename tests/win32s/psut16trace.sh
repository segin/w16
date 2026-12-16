#!/bin/sh
# A 16-bit DLL's calls into KERNEL recorded while LLP.EXE (tests/apps/llp.c)
# loads it (probe US1's tooling, ARCHITECTURE.md 10): KERNXX.DLL, a
# forwarder to KERNEL made by tools/mkinterpose.py (every ordinal, returns
# recorded through USTRACE.DLL), and a scratch copy of the DLL whose KERNEL
# imports are renamed to KERNXX (tools/nerename.py: its NE header tables
# only). Under QEMU (tests/win32s/ownrun.sh) on Windows 3.1 (the Win32s
# reference install) and on w16's tree; each decoded into OUTDIR/ref.txt
# and OUTDIR/w16.txt (tools/ustrace.py). For Photoshop 4.0.1's PSUT16.DLL,
# which gave up at its start under w16 ("no main procedure") and loads
# under Windows 3.1.
#   usage: tests/win32s/psut16trace.sh OUTDIR DLL
# The DLL is only read for its NE header tables, never disassembled.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:?usage: tests/win32s/psut16trace.sh OUTDIR DLL}
dll=${2:?usage: tests/win32s/psut16trace.sh OUTDIR DLL}
ref=$root/.tools/ref/win31/cdrive/WINDOWS
mkdir -p "$out/gen"
out=$(cd "$out" && pwd)
name=$(basename "$dll" | tr a-z A-Z)
make -C "$root" -s build/dos/USTRACE.DLL build/dos/LLP.EXE >/dev/null
# returns recorded for every ordinal but InitTask (91: it returns with the
# stack moved a word, which the recording's swapped return address breaks)
# and WaitEvent (30: it switches tasks)
rets=$(seq 1 600 | grep -vx '91' | grep -vx '30' | paste -sd, -)
python3 "$root/tools/mkinterpose.py" --name KERNXX --target KERNEL --real "$ref/SYSTEM/KRNL386.EXE" --modid 0 \
    --spec "$root/.tools/wine/specs/kernel.spec" --ret "$rets" "$out/gen" >/dev/null
nasm -f obj -o "$out/gen/KERNXX.o" "$out/gen/KERNXX.asm"
env WATCOM=/opt/watcom /opt/watcom/binl64/wlink @"$out/gen/KERNXX.lnk" \
    name "$out/gen/KERNXX.DLL" file "$out/gen/KERNXX.o" >/dev/null
cp "$dll" "$out/gen/$name"
chmod u+w "$out/gen/$name"
python3 "$root/tools/nerename.py" "$out/gen/$name" --import KERNEL=KERNXX
for side in ref w16; do
    if [ $side = ref ]; then wd=WINDOWS; r=1; else wd=W16; r=; fi
    OWNRUN_REF=$r OWNRUN_SECS=60 OWNRUN_WININI="LLP:dll=$name" OWNRUN_SYSINI="ustrace:cap=0 ustrace:flushall=1" \
        "$root/tests/win32s/ownrun.sh" "$out/$side" "$root/build/dos/LLP.EXE" -- \
        "$out/gen/$name=$wd/SYSTEM/$name" "$out/gen/KERNXX.DLL=$wd/SYSTEM/KERNXX.DLL" \
        "$root/build/dos/USTRACE.DLL=$wd/SYSTEM/USTRACE.DLL" > "$out/$side.run.txt" 2>&1 || true
    mkdir -p "$out/$side/bin"
    for f in USTRACE.BIN USCOUNT.BIN USSEGS.TXT TK.LOG; do
        MTOOLS_SKIP_CHECK=1 mcopy -o -i "$out/$side/hdd.img@@32256" "::$f" "$out/$side/bin/$f" 2>/dev/null || true
    done
    python3 "$root/tools/ustrace.py" "$out/$side/bin" > "$out/$side.txt" 2>&1 || true
    echo "$side: $(cat "$out/$side/bin/TK.LOG" 2>/dev/null | tr -d '\r' | tr '\n' ' ') trace $(wc -l < "$out/$side.txt") lines"
done
