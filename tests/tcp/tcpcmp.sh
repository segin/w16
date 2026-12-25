#!/bin/bash
# tcpcmp.sh - w16's TCP/IP drivers (win386/tcpip) against Microsoft
# TCP/IP-32's, in the reference WfW 3.11 under QEMU beside its others: programs' calls (tests/scripts/ws2, wsrun.sh), the packets
# (tests/scripts/wire, wire.sh), and WfW's redirector over it
# (tests/scripts/smbcli, clirun.sh) must come out the same.
#   usage: tests/tcp/tcpcmp.sh OUTDIR [ws2/NAME|wire/NAME|smb/NAME...]
# TCPCMP_REF=DIR: Microsoft's results are kept there and used again.
# TCPCMP_DRIVERS ("NDIS NE2000 VTDI VIP VTCP VDHCP VNBT WSOCK WSTCP WINSOCK IPCONFIG PING TRACERT NETSTAT ROUTE ARP NBTSTAT"): which ones are w16's. One line per script;
# exit code = failures. TCPCMP_JOBS (3): scripts at once.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=${TCPCMP_REF:-$out/ref}; mkdir -p "$ref"
[ $# != 0 ] || set -- ws2/loop ws2/udp ws2/calls ws2/tables ws2/tools ws2/ipconfig ws2/wait wire/talk wire/serve wire/full wire/slow wire/ip wire/names wire/nbself wire/nbname wire/nbsess wire/nbdg wire/nbwins wire/lmhosts wire/ping wire/pingcl wire/tracert wire/nettools wire/arp wire/priod wire/priob smb/conn smb/files
files=; vxds=
for d in ${TCPCMP_DRIVERS:-NDIS NE2000 VTDI VIP VTCP VDHCP VNBT WSOCK WSTCP WINSOCK IPCONFIG PING TRACERT NETSTAT ROUTE ARP NBTSTAT}; do
    case $d in
    WINSOCK) files="$files $root/build/dos/WINSOCK.DLL=WINDOWS/WINSOCK.DLL $root/build/dos/WSASRV.EXE=WINDOWS/SYSTEM/WSASRV.EXE"; vxds="$vxds winsock" ;;
    IPCONFIG|PING|TRACERT|NETSTAT|ROUTE|ARP|NBTSTAT) files="$files $root/build/dos/$d.EXE=WINDOWS/$d.EXE"; vxds="$vxds build/dos/$d.EXE" ;;
    *) files="$files $root/build/win386/$d.386=WINDOWS/SYSTEM/$d.386"; vxds="$vxds build/win386/$d.386" ;;
    esac
done
# shellcheck disable=SC2086
make -s -C "$root" $vxds build/dos/WS2.EXE build/dos/SMBCLI.EXE > "$out/make.txt" 2>&1 ||
    { echo "FAIL build ($out/make.txt)"; exit 1; }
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
# How long a ping takes is the machine's, and when it was. w16's DHCP client
# asks for more than Microsoft's: the bytes counted differ; and after a
# release Microsoft's leaves a broadcast route by 0.0.0.0, w16's none.
# Without a WINS server Microsoft's VNBT says Hybrid, w16's Broadcast. How many
# messages say that data has come while much is read depends on its pieces.
plain() {
    # (IPCONFIG's heading and the card's name are w16's own)
    sed -E 's/^(Windows|w16) IP Config/IP Config/; s/Novell 2000|NE2000 compatible/CARD/' "$1" |
    # (NETSTAT -r: Microsoft's starts ROUTE, whose lines come before its own in a file)
    sed '/^Route Table$/d; /^$/d; s/Recieved/Received/' |
    sed 's/time[<=][0-9]*ms/time/; s/\( read\)\{3,\}/ read read+/; s/\(Lease [OE].*: \).*/\1/' |
        case " ${TCPCMP_DRIVERS:-NDIS NE2000 VTDI VIP VTCP VDHCP VNBT WSOCK WSTCP WINSOCK IPCONFIG PING TRACERT NETSTAT ROUTE ARP NBTSTAT} " in
        *" VNBT "*) sed '/^Bytes  /d; /^ *255\.255\.255\.255 .* 0\.0\.0\.0  *1$/d; /Node Type/d' ;;
        *" VDHCP "*) sed '/^Bytes  /d; /^ *255\.255\.255\.255 .* 0\.0\.0\.0  *1$/d' ;;
        *) cat ;;
        esac
}
pair() {        # NAME: both, compared; its line
    local n=$1
    [ -s "$ref/$n.log" ] || one ms "$n" "" &
    one w16 "$n" "$files" &
    wait
    [ ! -s "$out/$n.ms.log" ] || { grep -q '^end' "$out/$n.ms.log" && mv "$out/$n.ms.log" "$ref/$n.log"; }
    if [ ! -s "$ref/$n.log" ]; then echo "FAIL $n: Microsoft's did not end ($out/$n.ms.txt)"
    elif diff <(plain "$ref/$n.log") <(plain "$out/$n.w16.log") > "$out/$n.diff"; then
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
    WIRE_REF=$ref/wire WIRE_FILES=$files WSRUN_SECS=300 "$root/tests/tcp/wire.sh" "$out/wire" $wire
    fails=$((fails + $?))
fi
exit $fails
