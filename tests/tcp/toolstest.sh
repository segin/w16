#!/bin/bash
# toolstest.sh - FTP.EXE and TELNET.EXE in the networked WfW 3.11 on the test
# servers (ftprun.sh, telnetrun.sh), over Microsoft's drivers: what the
# servers were told and got, against tests/scripts/ftp/*.log and telnet.log.
#   usage: tests/tcp/toolstest.sh OUTDIR
# One line per check; status 1 if one failed. TOOLSTEST_NEW=1: the logs of
# this run become the expected ones.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd)
exp=$root/tests/scripts/ftp fails=0
# the numbers of ports are VTCP's; how long a file's transfer takes nobody's
plain() { sed 's/^PORT .*/PORT/; s/Port [0-9]*/Port/; s/^\(PASV\|  227\).*/\1/' "$1"; }
check() {       # NAME LOG EXPECTED
    plain "$2" > "$out/$1.log" 2>/dev/null
    [ -z "${TOOLSTEST_NEW:-}" ] || cp "$out/$1.log" "$3"
    if [ -s "$out/$1.log" ] && diff "$3" "$out/$1.log" > "$out/$1.diff"; then echo "ok   $1: $(wc -l < "$3") lines as they should be"
    else echo "FAIL $1 ($out/$1.diff)"; fails=$((fails + 1)); fi
}
"$root/tests/tcp/ftprun.sh" "$out/all" all > "$out/all.txt" 2>&1
check ftp "$out/all/ftp.log" "$exp/all.log"
cd "$out/all/srv" 2>/dev/null && {
    for p in "random.bin random2.bin" "random.bin random3.bin" "random.bin dir/random.bin" "a long name.tar.gz:short.gz" "text.txt text4.txt"; do
        case $p in *:*) a=${p%%:*} b=${p#*:} ;; *) a=${p% *} b=${p#* } ;; esac
        if cmp -s "$a" "$b"; then echo "ok   ftp: $a came back unchanged as $b"; else echo "FAIL ftp: $b is not $a"; fails=$((fails + 1)); fi
    done
}
FTPRUN_OLD=1 "$root/tests/tcp/ftprun.sh" "$out/old" old > "$out/old.txt" 2>&1
check ftpold "$out/old/ftp.log" "$exp/old.log"
TELNET_KEYS="33:a,b,ret,up,f1,home,delete,ctrl-c,alt-e,a,ctrl-insert,shift-insert" "$root/tests/tcp/telnetrun.sh" "$out/telnet" > "$out/telnet.txt" 2>&1
check telnet "$out/telnet/telnet.log" "$exp/telnet.log"
exit $((fails != 0))
