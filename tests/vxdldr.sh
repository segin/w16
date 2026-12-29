#!/bin/sh
# vxdldr.sh - w16's VXDLDR.386 beside Microsoft's in Windows for Workgroups
# 3.11 under QEMU (ARCHITECTURE.md 12.53): the probe VxD VXLD.386
# (tests/vxd/vxld.c) loads the drivers of tests/vxd/d32.asm with each, while
# Windows starts and once it is up, and the programs' API is called from a
# DOS session (tests/dos/vldapi.asm, tests/scripts/smbcli/vxdldr.bat).
#   usage: tests/vxdldr.sh OUTDIR
# One line; exit code 1 for a difference (OUTDIR/diff.txt).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd)
"$root/tests/mk.sh" build/win386/VXDLDR.386 build/dos/VXLD.386 build/dos/d32/.made build/dos/VLDAPI.COM > /dev/null
port=$((21000 + $(printf %s "$out" | cksum | cut -d' ' -f1) % 30000))
files="$root/build/dos/VXLD.386=WINDOWS/SYSTEM/VXLD.386 $root/build/dos/VLDAPI.COM"
for f in "$root"/build/dos/d32/*.D32; do files="$files $f=D32/${f##*/}"; done
run() {                                 # NAME FILES
    QEMU_ACCEL=tcg CLIRUN_SECS=240 CLIRUN_PORT=$2 CLIRUN_FILES="$files $3" \
        CLIRUN_SYSINI="386Enh:+device=vxdldr.386 386Enh:+device=vxld.386" \
        "$root/tests/smb/clirun.sh" "$out/$1" vxdldr > "$out/$1.txt" 2>&1 || :
    { tr -d '\r' < "$out/$1/run/com1.txt" | grep -a '^VXLD'; sed -n '/^run/,$p' "$out/$1/SMBCLI.LOG"; } > "$out/$1.log" || :
}
run ms $port "" &
run w16 $((port + 1)) "$root/build/win386/VXDLDR.386=WINDOWS/SYSTEM/VXDLDR.386" &
wait
# (a driver cut off: Microsoft's loads it, w16's refuses it, on purpose)
for n in ms w16; do
    want=ok; [ $n = ms ] || want="carry eax 00000004"
    [ "$(grep -c "^VXLD 1 CUT.D32: $want" "$out/$n.log")" = 2 ] || { echo "FAIL vxdldr: $n and the cut-off driver ($out/$n.log)"; exit 1; }
    sed -i '/^VXLD 1 CUT.D32/d' "$out/$n.log"
done
if [ "$(grep -c '^VXLD end' "$out/ms.log")" != 2 ] || ! grep -q '^api done' "$out/ms.log"; then echo "FAIL vxdldr: Microsoft's did not end ($out/ms.log)"; exit 1; fi
if diff "$out/ms.log" "$out/w16.log" > "$out/diff.txt"; then echo "ok   vxdldr: $(wc -l < "$out/ms.log") lines the same"; exit 0; fi
echo "FAIL vxdldr: $(grep -c '^[<>]' "$out/diff.txt") lines differ ($out/diff.txt)"; exit 1
