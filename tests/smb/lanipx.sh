#!/bin/sh
# w16's redirector (win386/vredir) without NetBIOS: two WfW 3.11 guests on a
# private network (tests/smb/lan.py) with IPX alone. CLIB sends mailslot
# messages and users' messages to SRVA and asks for the list of servers,
# which 70 made-up ones make longer than a packet (LAN_CROWD).
#   usage: tests/smb/lanipx.sh OUTDIR [PAIR...]
# PAIR: whose redirector CLIB has and whose server and redirector SRVA has,
# ms or w16 each (w16-ms ms-w16 w16-w16). Prints a line for each; exit code
# = failures. OUTDIR/PAIR/net.txt is the network (LAN_RAW=1: with the bytes).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1; shift
[ $# != 0 ] || set -- w16-ms ms-w16 w16-w16
"$root/tests/mk.sh" build/dos/SMBCLI.EXE build/win386/VREDIR.386 build/win386/VSERVER.386
mkdir -p "$out"; out=$(cd "$out" && pwd)
ours=file=$root/build/win386/VREDIR.386=WINDOWS/SYSTEM/VREDIR.386,ini=network:RedirDebug=1
one() {                                 # a pair; its line goes to PAIR.txt
    pair=$1
    d=$out/$pair t=$out/$pair.in
    mkdir -p "$t/c" "$t/s"
    sed 's/$/\r/' "$root/tests/scripts/smblan/ipxcli.txt" > "$t/c/SMBCLI.TXT"
    sed 's/$/\r/' "$root/tests/scripts/smblan/ipxsrv.txt" > "$t/s/SMBCLI.TXT"
    p=ipx,nonbf,prog=$root/build/dos/SMBCLI.EXE
    a=SRVA,$p,file=$t/s/SMBCLI.TXT b=CLIB,start=65,ini=network:EnableSharing=no,$p,file=$t/c/SMBCLI.TXT
    case $pair in w16-*) b=$b,$ours ;; esac
    case $pair in *-w16) a=$a,w16,$ours ;; esac
    # (the reference stops during start-up now and then, and a guest that comes
    # up late is not there when it is asked: once more then)
    for try in 1 2 3; do
        LAN_UNTIL=CLIB LAN_CROWD=135:70 LAN_FETCH=SMBCLI.LOG "$root/tests/smb/lan.py" "$d" "${LANIPX_SECS:-290}" "$a" "$b" > "$t/log" 2>&1 || :
        grep -q 'did not start' "$t/log" || break
    done
    c=$t/c.txt s=$t/s.txt why=
    tr -d '\r' < "$d/CLIB/SMBCLI.LOG" > "$c" 2>/dev/null || :
    tr -d '\r' < "$d/SRVA/SMBCLI.LOG" > "$s" 2>/dev/null || :
    want() { grep -q "$2" "$1" || why="$why; no \"$2\""; }
    want "$c" 'mread 100: ok 6 bytes, sum 021c'         # to all of the workgroup
    want "$c" 'mread 100: ok 5 bytes, sum 01b5'         # to itself
    for n in 10 78 150 600; do want "$c" "^msg SRVA $n: 0$"; done
    want "$c" '^msg NOSUCH 10: 53$'
    want "$c" '^msg CLIB 10: 5$'
    want "$c" '^msg WORKGROUP\* 10: 0$'
    want "$c" '^net 5f81 .*: 1000000082000100000080'
    want "$c" '^nsv - 1 2000: 0 read 71 total 71: .*HOST037'
    want "$c" '^nv2 - 1 2000 ffffffff: 0 read 71 total 71'
    want "$c" '^nv2 - 0 100 ffffffff: 234 read 16 total 7[12]'
    want "$s" 'mread 100: ok 6 bytes, sum 0214 68656c6c6f00'
    # the sessions and messages went straight over IPX, not by NetBIOS
    grep -q ' IPX type 04 0550 -> 0552: SMB 72' "$d/net.txt" || why="$why; no session over IPX"
    grep -q ' IPX type 04 0554 -> 0554: SMB d6' "$d/net.txt" || why="$why; no message over IPX"
    if [ -z "$why" ]; then echo "ok   lanipx $pair: messages, mailslots, 71 servers listed"
    else echo "FAIL lanipx $pair${why} ($d)"; fi
}
for pair in "$@"; do one "$pair" > "$out/$pair.txt" & done
wait
for pair in "$@"; do cat "$out/$pair.txt"; done
exit "$(for pair in "$@"; do cat "$out/$pair.txt"; done | grep -vc '^ok')"
