#!/bin/sh
# WfW 3.11 clients at work on a WfW file server, all under QEMU on a private
# network (tests/smb/lan.py): one server with SMBSHARE.EXE's shares, three
# clients with LANCLI.EXE (tests/apps/lancli.c), the third cut off while it
# writes.
#   usage: tests/smb/lanclient.sh OUTDIR ms|w16 [ITEM...]
# ITEM: more items of lan.py for all four (ipx, for one). OUTDIR/log.txt:
# what the clients found; it must be what they found on Microsoft's server
# (tests/smb/lanclient.txt; lines that vary left out). Exit code 1 if not.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 who=$2
shift 2
more=
for i in "$@"; do more="$more,$i"; done
"$root/tests/mk.sh" build/dos/LANCLI.EXE build/dos/SMBSHARE.EXE
srv=SRVR
[ "$who" = ms ] || srv=SRVR,w16
cli=prog=$root/build/dos/LANCLI.EXE
# (no password list yet: Windows asks to log on, for a name and password, to
# make a list, to confirm the password; Enter to all)
keys=keys=${LANCLIENT_LOGON:-70}:ret,keys=$((${LANCLIENT_LOGON:-70} + 6)):ret,keys=$((${LANCLIENT_LOGON:-70} + 12)):ret,keys=$((${LANCLIENT_LOGON:-70} + 18)):ret
LAN_FETCH="LANCLI.LOG SMBSHARE.LOG WINDOWS/SYSTEM.INI" "$root/tests/smb/lan.py" "$out" "${LANCLIENT_SECS:-560}" \
    "$srv,prog=$root/build/dos/SMBSHARE.EXE$more" \
    "CLIA,start=5,$cli,$keys,text=LANCLI.TXT:A+SRVR$more" \
    "CLIB,start=10,$cli,$keys,text=LANCLI.TXT:B+SRVR$more" \
    "CLIC,start=15,$cli,$keys,text=LANCLI.TXT:C+SRVR,stop=${LANCLIENT_CUT:-330}$more"
bad=0
: > "$out/log.txt"
for c in A B C; do
    echo "-- client $c" >> "$out/log.txt"
    tr -d '\r' < "$out/CLI$c/LANCLI.LOG" >> "$out/log.txt" 2>/dev/null || bad=1
done
grep -v '^blocks\|(after\|^mkdir' "$out/log.txt" > "$out/log.cmp" || :
diff "$root/tests/smb/lanclient.txt" "$out/log.cmp" > "$out/log.diff" || bad=1
if [ $bad = 0 ]; then echo "ok   lanclient $who: $(wc -l < "$out/log.cmp") lines as on Windows for Workgroups 3.11's server"
else echo "FAIL lanclient $who: $out/log.diff"; cat "$out/log.diff"; fi
grep '(after' "$out/log.txt" || :
exit $bad
