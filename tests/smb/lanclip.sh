#!/bin/sh
# ClipBook Server over the network (ARCHITECTURE.md 15.19): two Windows for
# Workgroups 3.11 under QEMU on a private network (tests/smb/lan.py), SRVA
# with a ClipBook Server and its pages, CLIB reading them through NetDDE;
# both programs are CSP.EXE (tests/apps/csp.c) with the scripts
# tests/scripts/clipsrv/lan/server.txt and client.txt.
#   usage: tests/smb/lanclip.sh OUTDIR ms|w16 [viewer]
# ms, w16: whose CLIPSRV.EXE SRVA has. OUTDIR/SRVA/CSP.LOG and
# OUTDIR/CLIB/CSP.LOG: what the programs got; the client's must be client.ms
# or client.w16 (blocks cut where the data ends). They differ on purpose:
# Microsoft's server gives another computer its unshared pages and carries
# out its commands. Exit code 1 if not.
# viewer: CLIB runs WfW's ClipBook Viewer instead (viewer.txt, SNAP.EXE):
# its screens in OUTDIR/CLIB, to be looked at.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 who=$2 view=${3:-}
s=$root/tests/scripts/clipsrv/lan
"$root/tests/mk.sh" build/dos/CSP.EXE build/dos/CLIPSRV.EXE >/dev/null
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
for n in server client; do
    sed 's/$/\r/' "$s/$n.txt" > "$tmp/$n.txt"
done
a=SRVA,prog=$root/build/dos/CSP.EXE,file=$tmp/server.txt=CSP.TXT
[ "$who" = ms ] || a=$a,file=$root/build/dos/CLIPSRV.EXE=WINDOWS/CLIPSRV.EXE
b=CLIB,start=5,prog=$root/build/dos/CSP.EXE,file=$tmp/client.txt=CSP.TXT
[ -z "$view" ] || b=CLIB,start=5,script=$s/viewer.txt
LAN_FETCH="CSP.LOG" "$root/tests/smb/lan.py" "$out" "${LANCLIP_SECS:-340}" "$a" "$b"
[ -z "$view" ] || exit 0
# (a block's size and what is in it after its data: chance)
tr -d '\r' < "$out/CLIB/CSP.LOG" | LC_ALL=C sed -E '/^  \[ended\]/d; s/  \[ended\]//; /^$/d; s/[0-9]+ bytes:/bytes:/; s/(bytes:[^|]*)\|.*/\1/; s/(bytes:( [0-9a-f]{2}){24}).*/\1/' > "$out/client.got" || :
if diff "$s/client.$who" "$out/client.got" > "$out/client.diff"; then
    echo "ok   lanclip $who: $(wc -l < "$out/client.got") lines, pages read from another computer"
else
    echo "FAIL lanclip $who: $out/client.diff"; cat "$out/client.diff"; exit 1
fi
