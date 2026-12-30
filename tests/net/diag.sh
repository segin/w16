#!/bin/bash
# diag.sh - NET DIAG between two computers (MS-DOS under QEMU on a private
# network, tests/smb/lan.py; NetBEUI): one answers, the other asks, each with
# Microsoft's NET.EXE or w16's.
#   usage: tests/net/diag.sh OUTDIR [ANSWERS:ASKS...]   (ms or own; default all but ms:ms)
# DIAG_NE=1: both sides have w16's card driver and Protocol Manager.
# DIAG_NBF=1: w16's side has w16's NetBEUI, and no other to fall back on.
# One line each; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
[ $# -gt 0 ] || set -- ms:own own:ms own:own
"$root/tests/mk.sh" build/dos/NET.EXE build/dos/NETRDR.EXE build/dos/NETBEUI.EXE build/dos/NE2000.DOS build/dos/PROTMAN.DOS > /dev/null
ms=$root/.tools/ref/wfw311t/cdrive/WINDOWS/NET.EXE
one() {
    d=$out/${1/:/-}; rm -rf "$d"; mkdir -p "$d"
    a=NET; b=NET; no=n              # (Microsoft's does not wait for Enter)
    [ "${1%:*}" = ms ] || { a=WNET; no=n+ret; }
    [ "${1#*:}" = ms ] || b=WNET
    printf '%s\r\n' '@ECHO OFF' "C:\\WINDOWS\\$a START NETBEUI /YES > C:\\START.LOG" "C:\\WINDOWS\\$a DIAG > C:\\DIAG.OUT" 'ECHO end >> C:\DIAG.OUT' 'C:\POWEROFF.COM' > "$d/A.BAT"
    printf '%s\r\n' '@ECHO OFF' "C:\\WINDOWS\\$b START NETBEUI /YES > C:\\START.LOG" "C:\\WINDOWS\\$b DIAG > C:\\DIAG.OUT" "C:\\WINDOWS\\WNET DIAG /STATUS < C:\\STATUS.IN > C:\\STATUS.OUT" 'ECHO end >> C:\DIAG.OUT' 'C:\POWEROFF.COM' > "$d/B.BAT"
    printf 'Z1Y2X3JPCMSTEST\r\n' > "$d/STATUS.IN"
    extra=file=$root/build/dos/NET.EXE=WINDOWS/WNET.EXE
    if [ -n "${DIAG_NBF:-}" ]; then extra=$extra,file=$root/build/dos/NETBEUI.EXE=WINDOWS/NETBEUI.EXE
    else extra=$extra,file=$ms=WINDOWS/NETMS.EXE; fi
    [ -z "${DIAG_NE:-}" ] || extra=$extra,file=$root/build/dos/NE2000.DOS=WINDOWS/NE2000.DOS,file=$root/build/dos/PROTMAN.DOS=WINDOWS/PROTMAN.DOS
    LAN_PORT=$((21000 + $(printf %s "$out$1" | cksum | cut -d' ' -f1) % 20000)) LAN_FETCH="DIAG.OUT START.LOG STATUS.OUT" \
        "$root/tests/smb/lan.py" "$d/lan" 150 "AA,dos=$d/A.BAT,$extra,keys=45:$no,keys=130:spc" "BB,start=55,dos=$d/B.BAT,$extra,file=$d/STATUS.IN" > "$d/run.txt" 2>&1
    if grep -aqi 'correct\|is right' "$d/lan/BB/DIAG.OUT" && grep -aq '^end' "$d/lan/AA/DIAG.OUT" &&
        grep -aq '^Name  .: Z1Y2X3JPCMSTEST <00>  computer' "$d/lan/BB/STATUS.OUT"; then echo "ok   diag $1: the answer is right, and the other one's names are there"
    else echo "FAIL diag $1 ($d)"; return 1; fi
}
pids=; bad=0
for c; do one "$c" & pids="$pids $!"; done
for p in $pids; do wait "$p" || bad=$((bad + 1)); done
exit $bad
