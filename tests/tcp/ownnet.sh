#!/bin/bash
# ownnet.sh - TCP/IP on w16 itself: w16's install tree under QEMU with its
# NE2000, every driver w16's own from the card to Windows Sockets, no file of
# WfW's or TCP/IP-32's; WS2.EXE carries out a script (tests/scripts/ws2 or a file).
#   usage: tests/tcp/ownnet.sh OUTDIR SCRIPT [FILE=DEST...]
# OWNNET_CARD: ne2000 (the default), rtl8139.
# OWNNET_SYSINI: more settings; OWNNET_SECS (120). Prints WS2.LOG.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
script=$2; [ -f "$script" ] || script=$root/tests/scripts/ws2/$2.txt
rm -rf "$1"; mkdir -p "$1"; out=$(cd "$1" && pwd); shift 2
make -s -C "$root" win386 winsock tcptools build/dos/WS2.EXE > /dev/null
sed 's/\r*$/\r/' "$script" > "$out/WS2.TXT"
card=${OWNNET_CARD:-ne2000}; C=$(echo "$card" | tr a-z A-Z)
case $card in
ne2000) dev=ne2k_isa,netdev=n0,iobase=0x300,irq=3; set_="IOBASE=0x300 INTERRUPT=3" ;;
*) dev=$card,netdev=n0; set_= ;;
esac
# shellcheck disable=SC2086
printf '%s\r\n' "[$C]" "Adapters=${C}CARD" '' "[${C}CARD]" $set_ > "$out/PROTOCOL.INI"
files="$out/PROTOCOL.INI=W16/PROTOCOL.INI"
for f in NDIS $C VTDI VIP VDHCP VTCP VNBT VNETBIOS WSOCK WSTCP; do files="$files $root/build/win386/$f.386=W16/SYSTEM/$f.386"; done
files="$files $root/build/dos/WINSOCK.DLL=W16/WINSOCK.DLL $root/build/dos/WSASRV.EXE=W16/SYSTEM/WSASRV.EXE $root/build/dos/IPCONFIG.EXE=W16/IPCONFIG.EXE"
for f in HOSTS.SAM NETWORKS PROTOCOL SERVICES; do files="$files $root/assets/tcpip/$f=W16/$f"; done
for f in PING NETSTAT NBTSTAT ROUTE ARP TRACERT; do files="$files $root/build/dos/$f.EXE=W16/$f.EXE"; done
s='386Enh:+network=vnetbios.386 386Enh:+netmisc=ndis.386 386Enh:+netcard='$card'.386 386Enh:+transport=vip.386 386Enh:+transport=vdhcp.386 386Enh:+transport=vtdi.386 386Enh:+transport=vtcp.386 386Enh:+transport=vnbt.386 386Enh:+netmisc=wsock.386 386Enh:+netmisc=wstcp.386'
s="$s MSTCP:Interfaces=${C}CARD0 MSTCP:EnableRouting=0 ${C}CARD0:Binding=${C}CARD ${C}CARD0:IPAddress=0.0.0.0 ${C}CARD0:IPMask=0.0.0.0 NBT:LANABASE=0 NBT:EnableDNS=0 DNS:HostName=w16own Network:ComputerName=W16OWN"
# shellcheck disable=SC2086
OWNRUN_SECS=${OWNNET_SECS:-120} OWNRUN_SYSINI="$s ${OWNNET_SYSINI:-}" \
    OWNRUN_QEMU="${OWNNET_NETDEV:--netdev user,id=n0,restrict=on} -device $dev" \
    "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/WS2.EXE" -- "$out/WS2.TXT" $files "$@" > "$out/run.txt" 2>&1 || true
MTOOLS_SKIP_CHECK=1 mtype -i "$out/run/hdd.img@@32256" '::WS2.LOG' 2>/dev/null | tr -d '\r' > "$out/WS2.LOG" || true
[ -n "${OWNNET_KEEP:-}" ] || rm -rf "$out/run/hdd.img" "$out/run/tree"
cat "$out/WS2.LOG"
grep -q '^end' "$out/WS2.LOG" || { echo "ownnet: not done ($out/run)"; exit 1; }
