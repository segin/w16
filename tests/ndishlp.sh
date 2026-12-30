#!/bin/bash
# ndishlp.sh - w16's NDISHLP.SYS against Windows for Workgroups 3.11's in MS-DOS under
# QEMU: NHPROBE.EXE (tests/dos/nhprobe.c) must see the same of both, on Microsoft's PROTMAN.
#   usage: tests/ndishlp.sh OUTDIR [CASE...]
# a two cards; r a card that refuses; b no [NETBEUI]; k settings, some wrong; n no cards in
# [NETBEUI]; x no section, y no BINDINGS=, z too many. One line per case; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=$root/.tools/ref/wfw311t/cdrive/WINDOWS
make -s -C "$root" build/dos/NDISHLP.SYS build/dos/NHPROBE.EXE build/dos/POWEROFF.COM build/hdd/MBR.BIN > /dev/null
ini() {
    printf '[protman]\nDriverName=PROTMAN$\n'
    case $1 in
    a | r) printf '[MS$NDISHLP]\nDriverName=ndishlp$\nBINDINGS=TMAC1,TMAC2\n[NETBEUI]\nDriverName=netbeui$\nBINDINGS=TMAC1\n' ;;
    b) printf '[MS$NDISHLP]\nDriverName=NDISHLP$\nBINDINGS=TMAC1\nSTACKSIZE=1024\nLANABASE=0\nT1=250\nNCBS=300\n' ;;
    k) printf '[NETBEUI]\nBINDINGS=TMAC2\nDriverName=netbeui$\nSESSIONS=254\nNCBS=0\nNAMES=5 6\nPACKETS=70000\nMAXIN=128\nMAXOUT=127\nTI=x\nPIPELINE=7\nPIGGYBACKACKS=0\n[H]\nDriverName=ndishlp$\nBINDINGS=TMAC1\n' ;;
    n) printf '[NETBEUI]\nDriverName=netbeui$\nSESSIONS=9\n[H]\nDriverName=ndishlp$\nBINDINGS=TMAC1\n' ;;
    x) printf '[NETBEUI]\nDriverName=netbeui$\nBINDINGS=TMAC1\n' ;;
    y) printf '[H]\nDriverName=ndishlp$\n' ;;
    z) printf '[H]\nDriverName=ndishlp$\nBINDINGS=A B C D E F G H I\n' ;;
    esac | cat
}
run() {                                 # CASE ms|own
    d=$out/$1.$2.d; mkdir -p "$d"
    ini "$1" | sed 's/$/\r/' > "$d/PROTOCOL.INI"
    s=$ref/NDISHLP.SYS; [ "$2" = ms ] || s=$root/build/dos/NDISHLP.SYS
    a=a; [ "$1" != r ] || a=r
    DOSSYS_ARGS="$a > AUX" DOSSYS_SECS=40 "$root/tests/dossys.sh" "$out/$1.$2" "$root/build/dos/NHPROBE.EXE" COM1 \
        'DEVICE=C:\NET\PROTMAN.DOS /I:C:\NET|DEVICE=C:\NET\NDISHLP.SYS' "$ref/PROTMAN.DOS=NET/PROTMAN.DOS" "$ref/PROTMAN.EXE=NET/PROTMAN.EXE" \
        "$s=NET/NDISHLP.SYS" "$d/PROTOCOL.INI=NET/PROTOCOL.INI" > "$d/run.txt" 2>&1
}
[ $# -gt 0 ] || set -- a r b k n x y z
bad=0
for c; do { [ -s "$out/$c.ms" ] || run "$c" ms; run "$c" own; } & done; wait
for c; do
    if [ -s "$out/$c.ms" ] && diff "$out/$c.ms" "$out/$c.own" > "$out/$c.diff"; then echo "ok   ndishlp:$c: $(wc -l < "$out/$c.ms") lines the same"
    else echo "FAIL ndishlp:$c: $(grep -c '^[<>]' "$out/$c.diff") lines differ ($out/$c.diff)"; bad=$((bad + 1)); fi
done
exit $bad
