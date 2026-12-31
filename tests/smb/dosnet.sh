#!/bin/bash
# dosnet.sh - w16's IFSHLP.SYS under Windows for Workgroups 3.11's network
# in real mode: MS-DOS 4.00 with NET START FULL (its redirector, NDIS
# driver and NetBEUI, no Windows) and a WfW 3.11 server, both under QEMU on
# a private network (tests/smb/lan.py). The batch file
# tests/scripts/dosnet/net.bat connects, reads, writes, prints; what it
# saw must be the same with Microsoft's IFSHLP.SYS and with w16's.
#   usage: tests/smb/dosnet.sh OUTDIR
# DOSNET_REF=DIR: Microsoft's results are kept there and used again.
# DOSNET_LOG=1: what NET.EXE asks of the driver to com1.txt (IFSLOG.SYS).
# One line; exit code 1 for a difference.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd)
ref=${DOSNET_REF:-$out/ref}; mkdir -p "$ref"
"$root/tests/mk.sh" build/dos/IFSHLP.SYS build/dos/SMBSHARE.EXE > /dev/null
bat=${DOSNET_BAT:-$root/tests/scripts/dosnet/net.bat}   # (another, to find out more)
log=
[ -z "${DOSNET_LOG:-}" ] || { log=,file=$root/build/dos/IFSLOG.SYS,file=$root/build/dos/IFSPROBE.EXE; ref=$out/logref; rm -rf "$ref"; mkdir -p "$ref"; export OWNRUN_IFSLOG=${DOSNET_LOG#0}; }
run() {         # NAME DRIVER
    for try in 1 2 3; do
        LAN_PORT=$((21000 + $(printf %s "$out$1" | cksum | cut -d' ' -f1) % 20000)) \
        LAN_FETCH="N1.LOG N2.LOG N3.LOG N4.LOG N5.LOG N6.LOG N7.LOG N8.LOG N9.LOG END.LOG" \
            "$root/tests/smb/lan.py" "$out/$1" "${DOSNET_SECS:-240}" \
            "SRV,stop=${DOSNET_SECS:-240},prog=$root/build/dos/SMBSHARE.EXE" \
            "CLI,start=45,dos=$bat,file=$2=WINDOWS/IFSHLP.SYS$log" > "$out/$1.txt" 2>&1
        # Microsoft's server comes up now and then, on a busy host, without
        # listening: it answers the client's calls with session 0, for ever.
        # Again then; once a session was made, a run that does not end counts
        [ ! -f "$out/$1/CLI/END.LOG" ] || break
        ! grep -q 'CLI .*SessionInitialize' "$out/$1/net.txt" 2>/dev/null || break
        [ $try = 3 ] || rm -rf "${out:?}/$1"
    done
    # (dates, times, free room and the volume's number differ by themselves)
    (cd "$out/$1/CLI" && for f in N[0-9].LOG END.LOG; do echo "== $f"; cat "$f"; done) 2>/dev/null | tr -d '\r' |
        LC_ALL=C sed -E 's/ +[0-9]+-[0-9]+-[0-9]+ +[0-9]+:[0-9]+[ap]?//; s/[0-9]+ bytes free/bytes free/; /Serial Number/d' > "$out/$1.log"
}
[ -s "$ref/ms.log" ] || run ms "$root/.tools/ref/wfw311t/cdrive/WINDOWS/IFSHLP.SYS" &
run w16 "$root/build/dos/IFSHLP.SYS"
wait
[ -s "$ref/ms.log" ] || ! grep -q '^end' "$out/ms.log" || cp "$out/ms.log" "$ref/ms.log"
if ! grep -q '^end' "$ref/ms.log" 2>/dev/null; then echo "FAIL dosnet: Microsoft's did not end ($out/ms)"; exit 1; fi
if ! diff "$ref/ms.log" "$out/w16.log" > "$out/diff.txt"; then echo "FAIL dosnet: $(grep -c '^[<>]' "$out/diff.txt") lines differ ($out/diff.txt)"; exit 1; fi
echo "ok   dosnet: $(wc -l < "$out/w16.log") lines the same in real mode"
