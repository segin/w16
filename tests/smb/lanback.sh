#!/bin/sh
# Microsoft's server as a backup browser on w16's redirector (win386/vredir),
# on a private network with IPX alone (tests/smb/lan.py): SRVA becomes the
# master, six made-up servers bring the workgroup to the size where it makes
# SRVB its backup, which fetches the lists through the redirector (INT 21h
# AX=5F88h, from ring 0). CLIC then asks SRVB for them.
#   usage: tests/smb/lanback.sh OUTDIR [ms|w16]
# The last: whose redirector SRVB has (w16). Exit code 1 when SRVB is
# not a backup that asked the master, or its list is not whole. Takes about six minutes.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 redir=${2:-w16}
"$root/tests/mk.sh" build/dos/SMBCLI.EXE build/win386/VREDIR.386
b=SRVB,start=8,ipx,nonbf,ini=network:Comment=second
[ "$redir" = ms ] || b=$b,file=$root/build/win386/VREDIR.386=WINDOWS/SYSTEM/VREDIR.386
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
sed 's/$/\r/' "$root/tests/scripts/smblan/lanback.txt" > "$tmp/SMBCLI.TXT"
# (the reference stops during start-up now and then; the master is another then: once more)
for try in 1 2 3 4; do
    LAN_UNTIL=CLIC LAN_CROWD=140:6 LAN_FETCH=SMBCLI.LOG "$root/tests/smb/lan.py" "$out" "${LANBACK_SECS:-400}" \
        "SRVA,ipx,nonbf,ini=network:Comment=master" "$b" \
        "CLIC,start=250,ipx,nonbf,ini=network:EnableSharing=no,prog=$root/build/dos/SMBCLI.EXE,file=$tmp/SMBCLI.TXT" > "$tmp/log"
    cat "$tmp/log"
    grep -q 'SRV[AB] did not start' "$tmp/log" || break
done
grep '^nv2' "$out/CLIC/SMBCLI.LOG" | tr -d '\r'
grep -q '^nv2 ..SRVB 1 .*: 0 read 8 total 8: .*HOST005.*SRVA .*"master" SRVB 1.51 00032003 "second"' "$out/CLIC/SMBCLI.LOG"
grep -q 'SRVB .*SMB 25 Transaction API 104' "$out/net.txt"
