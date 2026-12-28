#!/bin/bash
# vtdicmp.sh - w16's VTDI.386 (win386/tcpip/vtdi.asm) against Microsoft
# TCP/IP-32's, in the reference WfW 3.11 under QEMU: VXU.386
# (tests/vxd/vxu.c) must see the same of both, and Microsoft's TCP/IP must
# work on w16's: the redirector's scripts of clirun.sh, the same results.
#   usage: tests/smb/vtdicmp.sh OUTDIR [SCRIPT...]     (conn files)
# VTDICMP_REF=DIR: Microsoft's results are kept there and used again.
# One line per script; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=${VTDICMP_REF:-$out/ref}; mkdir -p "$ref"
[ $# != 0 ] || set -- conn files
"$root/tests/mk.sh" build/dos/VXU.386 build/win386/VTDI.386 build/dos/SMBCLI.EXE > /dev/null
run() {         # NAME SCRIPT FILES
    CLIRUN_PORT=$((21000 + $(printf %s "$out$1$2" | cksum | cut -d' ' -f1) % 30000)) \
    CLIRUN_SYSINI="386Enh:+device=vxu.386" CLIRUN_SECS=${CLIRUN_SECS:-120} \
    CLIRUN_FILES="$root/build/dos/VXU.386=WINDOWS/SYSTEM/VXU.386 $3" \
        "$root/tests/smb/clirun.sh" "$out/$2.$1" "$2" > "$out/$2.$1.txt" 2>&1
    { tr -d '\r' < "$out/$2.$1/run/com1.txt" | grep -a '^VXU'; echo ==; cat "$out/$2.$1/SMBCLI.LOG"; } > "$out/$2.$1.log" 2>/dev/null
}
fails=0
for s; do
    [ -s "$ref/$s.log" ] || run ms "$s" "" &
    run w16 "$s" "$root/build/win386/VTDI.386=WINDOWS/SYSTEM/VTDI.386" &
    wait
    [ -s "$ref/$s.log" ] || { grep -q '^VXU end' "$out/$s.ms.log" && sed '1,/^==/d' "$out/$s.ms.log" | grep -q . && cp "$out/$s.ms.log" "$ref/$s.log"; }
    if [ ! -s "$ref/$s.log" ]; then echo "FAIL $s: Microsoft's did not end ($out/$s.ms.txt)"
    elif diff "$ref/$s.log" "$out/$s.w16.log" > "$out/$s.diff"; then echo "ok   $s: $(wc -l < "$ref/$s.log") lines the same"; continue
    else echo "FAIL $s: $(grep -c '^[<>]' "$out/$s.diff") lines differ ($out/$s.diff)"; fi
    fails=$((fails + 1))
done
exit $fails
