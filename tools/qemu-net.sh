#!/bin/sh
# qemu-net.sh - a copy of a w16 disk image with TCP/IP in it: the drivers
# from the network card to Windows Sockets, the tools, and their settings (DHCP).
#   usage: tools/qemu-net.sh FROM.img TO.img [CARD] (C:\W16 in the first partition;
#                                                 CARD ne2000, the default, or rtl8139)
#          tools/qemu-net.sh -k IMAGE.img         (such an image's files brought up to date, its settings kept)
#          tools/qemu-net.sh -d DIR              (the files alone, laid out as in C:\W16)
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
make -s -C "$root" win386 winsock tcptools > /dev/null 2>&1 || { echo "qemu-net: does not build" >&2; exit 1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM
if [ "$1" = -d ]; then
    mkdir -p "$2/SYSTEM"
    put() { cp "$1" "$2"; }
    dest=$2
else
    dest=W16
fi
files() {
    for f in NDIS NE2000 RTL8139 VTDI VIP VDHCP VTCP VNBT VNETBIOS WSOCK WSTCP; do put "$root/build/win386/$f.386" "$dest/SYSTEM/$f.386"; done
    put "$root/build/dos/WSASRV.EXE" "$dest/SYSTEM/WSASRV.EXE"
    put "$root/build/dos/WINSOCK.DLL" "$dest/WINSOCK.DLL"
    for f in IPCONFIG PING TRACERT NETSTAT ROUTE ARP NBTSTAT; do put "$root/build/dos/$f.EXE" "$dest/$f.EXE"; done
    for f in FTP TELNET; do put "$root/build/dos/$f.EXE" "$dest/$f.EXE"; done
    for f in NETWORKS PROTOCOL SERVICES; do put "$root/assets/tcpip/$f" "$dest/$f"; done
}
[ "$1" != -d ] || { files; exit 0; }
if [ "$1" = -k ]; then at="$2@@32256"; else cp --reflink=auto "$1" "$2.new"; at="$2.new@@32256"; fi
export MTOOLS_SKIP_CHECK=1 MTOOLS_NO_VFAT=1
put() { mcopy -o -D o -i "$at" "$1" "::$2" < /dev/null; }
files
[ "$1" != -k ] || { echo "qemu-net: $2 brought up to date"; exit 0; }
mcopy -n -i "$at" ::W16/SYSTEM.INI "$tmp/SYSTEM.INI" < /dev/null
python3 - "$tmp" "${3:-ne2000}" <<'P'
import re, sys
d, card = sys.argv[1:]
C = card.upper() + 'CARD'
s = open(d + '/SYSTEM.INI', encoding='latin-1', newline='').read()
if re.search(r'(?im)^\[MSTCP\]', s):
    sys.exit('qemu-net: the image has TCP/IP already')
enh = ['network=vnetbios.386', 'netmisc=ndis.386', 'netcard=%s.386' % card, 'transport=vip.386', 'transport=vdhcp.386',
       'transport=vtdi.386', 'transport=vtcp.386', 'transport=vnbt.386', 'netmisc=wsock.386', 'netmisc=wstcp.386']
s, n = re.subn(r'(?im)^(\[386Enh\][^\r\n]*\r?\n)', lambda m: m.group(1) + ''.join(x + '\r\n' for x in enh), s, count=1)
assert n == 1
s = s.rstrip('\r\n') + '\r\n' + '\r\n'.join(['', '[MSTCP]', 'Interfaces=%s0' % C, 'EnableRouting=0', '',
    '[%s0]' % C, 'Binding=' + C, 'IPAddress=0.0.0.0', 'IPMask=0.0.0.0', '', '[NBT]', 'LANABASE=0', 'EnableDNS=0', '',
    '[DNS]', 'HostName=w16', '', '[Network]', 'ComputerName=W16', ''])
open(d + '/SYSTEM.INI', 'w', encoding='latin-1', newline='').write(s)
open(d + '/PROTOCOL.INI', 'w', newline='').write('\r\n'.join(['[%s]' % card.upper(), 'Adapters=' + C, '', '[%s]' % C] + (['IOBASE=0x300', 'INTERRUPT=3'] if card == 'ne2000' else []) + ['']))
P
put "$tmp/SYSTEM.INI" W16/SYSTEM.INI
put "$tmp/PROTOCOL.INI" W16/PROTOCOL.INI
# FTP and Telnet in Accessories (the way update.sh adds items, if it is there)
add=$root/build/qemu-apps/addgrp.py
if [ -f "$add" ]; then
    mkdir "$tmp/tree" "$tmp/img" "$tmp/grp"
    cp "$root/build/dos/FTP.EXE" "$root/build/dos/TELNET.EXE" "$tmp/tree/"
    { cat "$root/assets/progman/ACCESSOR.txt"; echo 'item Telnet | TELNET.EXE | TELNET.EXE'; echo 'item FTP | FTP.EXE | FTP.EXE'; } > "$tmp/ACCESSOR.txt"
    python3 "$root/tools/mkgrp.py" -d "$root/build/dos" "$tmp/ACCESSOR.txt" "$tmp/tree/ACCESSOR.GRP" > /dev/null
    grep '^item' "$root/assets/progman/ACCESSOR.txt" | sed 's/.*| *//; s/^/ACCESSOR.GRP|/' > "$tmp/seen"
    mcopy -n -i "$at" ::W16/ACCESSOR.GRP "$tmp/img/ACCESSOR.GRP" < /dev/null
    python3 "$add" "$root/tools" "$tmp/tree" "$tmp/img" "$tmp/grp" "$tmp/seen"
    [ ! -f "$tmp/grp/ACCESSOR.GRP" ] || put "$tmp/grp/ACCESSOR.GRP" W16/ACCESSOR.GRP
fi
mv "$2.new" "$2"
echo "qemu-net: $2"
