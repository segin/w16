#!/bin/bash
# nbprobe.sh - the virtual NetBIOS device (ARCHITECTURE.md 12.8) seen by a
# provider and by programs, under QEMU: VXL.386 (tests/vxd/vxl.c) registers
# LANA 3 and 1, NBSTUB.COM (tests/dos/nbstub.asm, loaded before Windows)
# plays a real-mode NetBIOS, LANA 0; NBP.EXE and, in a DOS box, NBD.EXE
# (tests/apps/nbp.c) give them commands through INT 5Ch and INT 2Ah.
#   usage: tests/nbprobe.sh OUTDIR ms|dev|w16 [ARG]
# ms: Windows for Workgroups 3.11's *vnetbios on its own WIN386; dev: w16's
# VNETBIOS.386 on that WIN386; w16: w16's install tree. ARG for NBP.EXE (x:
# only that the box ends with a command pending, k: Windows does).
# NBPROBE_SYSINI: more SYSTEM.INI settings. NBPROBE_NOSTUB=1: no NBSTUB.
# ownrun.sh's variables work too (OWNRUN_KEYS).
# OUTDIR gets vxl.txt, nbp.txt, nbd.txt (VXL's, NBP's and NBD's logs).
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); kind=$2; arg=${3:-}
d=$root/build/dos
# (one at a time: nbcmp.sh runs several of these)
exec 9> "$root/build/.nbprobe"; flock 9
make -s -C "$root" build/dos/VXL.386 build/dos/NBP.EXE build/dos/NBD.EXE build/dos/NBSTUB.COM build/win386/VNETBIOS.386 > /dev/null || exit 2
[ "$kind" != w16 ] || make -s -C "$root" install-tree > /dev/null || exit 2
exec 9>&-
files="$d/NBD.EXE $d/NBSTUB.COM"
if [ "$kind" = w16 ]; then
    wd=W16
    s="386Enh:network=*dosnet,*vnetbios"
else
    export OWNRUN_REF=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive"
    wd=WINDOWS
    # (its network's drivers left out: there is no card)
    s="386Enh:-netcard= 386Enh:-transport= 386Enh:-netmisc= 386Enh:-secondnet= 386Enh:-device=vshare.386 boot:network.drv="
    if [ "$kind" = dev ]; then
        s="$s 386Enh:network=vnetbios.386,*vwc"
        files="$files $root/build/win386/VNETBIOS.386=$wd/SYSTEM/VNETBIOS.386"
    else s="$s 386Enh:network=*vnetbios,*vwc"; fi
fi
files="$files $d/VXL.386=$wd/SYSTEM/VXL.386"
rm -rf "$out/run"
# shellcheck disable=SC2086
OWNRUN_CONFIG="${NBPROBE_NOSTUB:+REM }INSTALL=C:\\NBSTUB.COM" OWNRUN_SECS=${NBPROBE_SECS:-150} \
    OWNRUN_WININI="nbp:arg=$arg" OWNRUN_SYSINI="$s 386Enh:+device=vxl.386 ${NBPROBE_SYSINI:-}" \
    "$root/tests/win32s/ownrun.sh" "$out/run" "$d/NBP.EXE" -- $files > "$out/run.txt" 2>&1
export MTOOLS_SKIP_CHECK=1
for f in NBP NBD; do
    mtype -i "$out/run/hdd.img@@32256" "::$f.LOG" 2> /dev/null | tr -d '\r' > "$out/$(echo $f | tr A-Z a-z).txt"
done
tr -d '\r' < "$out/run/com1.txt" | grep -a '^VXL' > "$out/vxl.txt"
[ -n "${NBPROBE_KEEP:-}" ] || rm -rf "$out/run/hdd.img" "$out/run/tree"
wc -l "$out/vxl.txt" "$out/nbp.txt" "$out/nbd.txt" | sed '$d' | awk '{ n = split($2, p, "/"); printf "%s %s  ", p[n], $1 } END { print "" }'
[ -n "$arg" ] || { grep -q '^end' "$out/nbp.txt" && grep -q '^end' "$out/nbd.txt"; }
