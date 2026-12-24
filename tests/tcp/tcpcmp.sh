#!/bin/bash
# tcpcmp.sh - w16's VTCP.386 (win386/tcpip/vtcp) against Microsoft
# TCP/IP-32's, both beside Microsoft's other drivers in the reference WfW
# 3.11 under QEMU: programs' calls (tests/scripts/ws2, wsrun.sh), the packets
# (tests/scripts/wire, wire.sh), and WfW's redirector over it
# (tests/scripts/smbcli, clirun.sh) must come out the same.
#   usage: tests/tcp/tcpcmp.sh OUTDIR [ws2/NAME|wire/NAME|smb/NAME...]
# TCPCMP_REF=DIR: Microsoft's results are kept there and used again.
# TCPCMP_VTDI=1: with w16's VTDI.386 too. One line per script; exit code =
# failures. TCPCMP_JOBS (3): scripts at once.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=${TCPCMP_REF:-$out/ref}; mkdir -p "$ref"
[ $# != 0 ] || set -- ws2/loop ws2/udp ws2/calls ws2/tables ws2/tools wire/talk wire/serve wire/full wire/slow smb/conn smb/files
make -s -C "$root" build/win386/VTCP.386 build/win386/VTDI.386 build/dos/WS2.EXE build/dos/SMBCLI.EXE > "$out/make.txt" 2>&1 ||
    { echo "FAIL build ($out/make.txt)"; exit 1; }
files="$root/build/win386/VTCP.386=WINDOWS/SYSTEM/VTCP.386${TCPCMP_VTDI:+ $root/build/win386/VTDI.386=WINDOWS/SYSTEM/VTDI.386}"
one() {         # KIND NAME FILES
    local k=$1 n=$2
    case $n in
    ws2/*) # shellcheck disable=SC2086
        "$root/tests/tcp/wsrun.sh" "$out/$n.$k" "${n#ws2/}" $3 > "$out/$n.$k.txt" 2>&1
        cp "$out/$n.$k/WS2.LOG" "$out/$n.$k.log" 2>/dev/null ;;
    smb/*)
        CLIRUN_PORT=$((21000 + $(printf %s "$out$n$k" | cksum | cut -d' ' -f1) % 30000)) CLIRUN_SECS=${CLIRUN_SECS:-120} CLIRUN_FILES=$3 \
            "$root/tests/smb/clirun.sh" "$out/$n.$k" "${n#smb/}" > "$out/$n.$k.txt" 2>&1
        { cat "$out/$n.$k/SMBCLI.LOG"; grep -q 'did not end' "$out/$n.$k.txt" || echo end; } > "$out/$n.$k.log" 2>/dev/null ;;
    esac
}
pair() {        # NAME: both, compared; its line
    local n=$1
    [ -s "$ref/$n.log" ] || one ms "$n" "" &
    one w16 "$n" "$files" &
    wait
    [ ! -s "$out/$n.ms.log" ] || { grep -q '^end' "$out/$n.ms.log" && mv "$out/$n.ms.log" "$ref/$n.log"; }
    # (how long a ping takes is the machine's)
    if [ ! -s "$ref/$n.log" ]; then echo "FAIL $n: Microsoft's did not end ($out/$n.ms.txt)"
    elif diff <(sed 's/time[<=][0-9]*ms/time/' "$ref/$n.log") <(sed 's/time[<=][0-9]*ms/time/' "$out/$n.w16.log") > "$out/$n.diff"; then
        echo "ok   $n: $(wc -l < "$ref/$n.log") lines the same"
    else echo "FAIL $n: $(grep -c '^[<>]' "$out/$n.diff") lines differ ($out/$n.diff)"; fi
}
mkdir -p "$out/ws2" "$out/smb" "$out/wire" "$ref/ws2" "$ref/smb" "$ref/wire"
wire=
for n; do
    case $n in wire/*) wire="$wire ${n#wire/}"; continue ;; esac
    while [ "$(jobs -rp | wc -l)" -ge "${TCPCMP_JOBS:-3}" ]; do wait -n; done
    pair "$n" > "$out/$n.res" &
done
wait
fails=0
for n; do
    [ -f "$out/$n.res" ] || continue
    cat "$out/$n.res"; grep -q '^ok' "$out/$n.res" || fails=$((fails + 1))
done
if [ -n "$wire" ]; then
    # shellcheck disable=SC2086
    WIRE_REF=$ref/wire WIRE_FILES=$files WSRUN_SECS=230 "$root/tests/tcp/wire.sh" "$out/wire" $wire
    fails=$((fails + $?))
fi
exit $fails
