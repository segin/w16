#!/bin/sh
# w16's redirector (win386/vredir) and the browser on a private network of
# two WfW 3.11 guests (tests/smb/lan.py): SRVA, a server, becomes the
# workgroup's master browser; CLIB asks for the lists of servers through
# INT 21h and NETAPI.DLL (tests/scripts/smblan/lanlist.txt).
#   usage: tests/smb/lanlist.sh OUTDIR [ms|w16 [ms|w16]]
# The first: whose redirector CLIB has (w16), the second: whose server and
# redirector SRVA has (ms). OUTDIR/CLIB/SMBCLI.LOG is what the program
# got, OUTDIR/net.txt the network. Exit code 1 when SRVA was not found.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 cli=${2:-w16} srv=${3:-ms}
"$root/tests/mk.sh" build/dos/SMBCLI.EXE build/win386/VREDIR.386
ours=file=$root/build/win386/VREDIR.386=WINDOWS/SYSTEM/VREDIR.386
a=SRVA b=CLIB,start=65,ini=network:EnableSharing=no,prog=$root/build/dos/SMBCLI.EXE
[ "$srv" = ms ] || a=$a,w16,$ours
[ "$cli" = ms ] || b=$b,$ours
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
sed 's/$/\r/' "$root/tests/scripts/smblan/lanlist.txt" > "$tmp/SMBCLI.TXT"
LAN_FETCH=SMBCLI.LOG "$root/tests/smb/lan.py" "$out" "${LANLIST_SECS:-190}" "$a" "$b,file=$tmp/SMBCLI.TXT"
grep '^n[esv][tv2]* ' "$out/CLIB/SMBCLI.LOG" | tr -d '\r'
grep -q '1 read 1\|read 1 total 1: SRVA' "$out/CLIB/SMBCLI.LOG"
