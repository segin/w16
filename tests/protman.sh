#!/bin/bash
# protman.sh - w16's PROTMAN.DOS against Windows for Workgroups 3.11's (with its
# PROTMAN.EXE) in MS-DOS under QEMU: PMPROBE.EXE (tests/dos/pmprobe.c) must see the same of
# both, with pretended cards and protocols.
#   usage: tests/protman.sh OUTDIR [CASE...]
# s 1 m d u: static, one protocol, the same with /M, dynamic, a binding that is not there; i1 i2 ...:
# j1 j2 ...: PROTOCOL.INIs (below), good ones and bad ones. One line per case; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=$root/.tools/ref/wfw311t/cdrive/WINDOWS
make -s -C "$root" build/dos/PROTMAN.DOS build/dos/PMPROBE.EXE build/dos/POWEROFF.COM build/hdd/MBR.BIN > /dev/null
usual='[protman]\nDriverName=PROTMAN$\n'
ini() {
    case $1 in
    s) printf "${usual}PRIORITY=PROT2 PROT1\n[A]\nX=1\n" ;;
    1 | u | m) printf "$usual" ;;
    d) printf "${usual}DYNAMIC=YES\n" ;;
    i1) printf '; a comment\n\n[ protman ]\n  DriverName = PROTMAN$ ; more\n[net.card]\nDriverName=MS2000$\nINTERRUPT=3\nIOBASE=0x300,-0x10 +5\n\tNodeAddress = "52540016;00 99" other\nempty=\nnothing\n[none]\n[last]\nAVeryLongKeywordName=1\nTwice=1\ntwice=2\nneg=-2147483648 2147483647\nlist = a,b ,, c\n' ;;
    i2) printf "${usual}[x]\nA=5x\n" ;;
    i3) printf "${usual}[x]\nA=0x5g\n" ;;
    i4) printf "${usual}[x]\nA=\"open\n" ;;
    i5) printf "A=5\n${usual}" ;;
    i6) printf "${usual}[x]\nA=2147483648\n" ;;
    i7) printf "${usual}[x]\nA B=5\n" ;;
    i8) printf "${usual}WHAT=5\n" ;;
    i9) printf "${usual}DYNAMIC=PERHAPS\n" ;;
    i10) printf "${usual}PRIORITY=A B C D E F G H I\n" ;;
    i11) printf "${usual}[b]\nDriverName=PROTMAN$\n" ;;
    i12) printf "\n; nothing\n" ;;
    i13) printf "${usual}[x]\n"; for i in $(seq 400); do printf 'K%s=1\n' $i; done ;;
    i14) printf "${usual}[ALongSectionNameThatIsTooLong]\nA=0x80000000 0xFFFFFFFF -1\nB=1,2;3\nC=-x +y\nD=\"\"\n[]\nE=1\n" ;;
    real) tr -d '\r' < "$ref/PROTOCOL.INI" ;;
    j1) printf '[protman]\nDriverName=PROTMAN$\n[x]\nnothing\n' ;;
    j2) printf '[protman]\nDriverName=PROTMAN$\n[x]\nempty=\n' ;;
    j3) printf '[protman]\nDriverName=PROTMAN$\n[x]\n[ y ]\nA=1\n' ;;
    j4) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=+5\n' ;;
    j5) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA="a;b"\n' ;;
    j6) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=a,b ,, c\n' ;;
    j7) printf '[protman]\nDriverName=PROTMAN$\n[x]\nAVeryLongKeywordName=1\n' ;;
    j8) printf '[protman]\nDriverName=PROTMAN$\n[x]\n[]\nE=1\n' ;;
    j9) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=""\n' ;;
    j10) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=1,2;3\n' ;;
    j11) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=0xFFFFFFFF\n' ;;
    j12) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=-x +y\n' ;;
    j13) printf '[protman]\nDriverName=PROTMAN$\n[x]\n[ALongSectionNameThatIsTooLong]\nA=1\n' ;;
    j14) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=-2147483648 2147483647\n' ;;
    j15) printf '[protman]\nDriverName=PROTMAN$\n[x]\n[none]\n[z]\nB=1\n' ;;
    j16) printf '[protman]\nDriverName=PROTMAN$\n[x]\n\tN = "5 5" other\n' ;;
    j17) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=0x80000000\n' ;;
    j18) printf '[protman]\nDriverName=PROTMAN$\n[x]\n[b.c]\nA=1\n' ;;
    j19) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=-0x10\n' ;;
    j20) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=5,,6\n' ;;
    j21) printf '[protman]\nDriverName=PROTMAN$\n[x]\na-b=1\n' ;;
    j22) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=1 ; c\n' ;;
    j23) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=b"c" d\n' ;;
    j24) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=1\nA=2\n' ;;
    j25) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA = 1\n' ;;
    j26) printf '[protman]\nDriverName=PROTMAN$\n[x]\nAVeryLongKeywordName =1\nB=2\n' ;;
    j27) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=-2147483648\n' ;;
    j28) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=3COM\n' ;;
    j29) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA="3"5\n' ;;
    j30) printf '[protman]\nDriverName=PROTMAN$\n[x]\nA=1\t2,3\n' ;;
    esac | sed 's/$/\r/'
}
run() {                                 # CASE ms|own
    d=$out/$1.$2.d; mkdir -p "$d"
    ini "$1" > "$d/PROTOCOL.INI"
    if [ "$2" = ms ]; then set -- "$1" "$2" "$ref/PROTMAN.DOS=NET/PROTMAN.DOS" "$ref/PROTMAN.EXE=NET/PROTMAN.EXE"
    else set -- "$1" "$2" "$root/build/dos/PROTMAN.DOS=NET/PROTMAN.DOS"; fi
    n=$1 k=$2; shift 2
    m=; [ "$n" != m ] || m=' /M'
    a=$n; case $n in m) a=1 ;; i* | j* | real) a=i ;; esac
    DOSSYS_ARGS="$a > AUX" DOSSYS_SECS=40 "$root/tests/dossys.sh" "$out/$n.$k" "$root/build/dos/PMPROBE.EXE" COM1 \
        'DEVICE=C:\NET\PROTMAN.DOS /I:C:\NET'"$m" "$@" "$d/PROTOCOL.INI=NET/PROTOCOL.INI" > "$d/run.txt" 2>&1
}
[ $# -gt 0 ] || set -- s 1 m d u real i1 i2 i3 i4 i5 i6 i7 i8 i9 i10 i11 i12 i13 i14 $(seq -f j%g 30)
bad=0
# (CASE.want: what is right where Microsoft's is wrong)
for c; do { [ ! -f "$root/tests/scripts/protman/$c.want" ] || cp "$root/tests/scripts/protman/$c.want" "$out/$c.ms"; [ -s "$out/$c.ms" ] || run "$c" ms; run "$c" own; } & done; wait
for c; do
    if [ -s "$out/$c.ms" ] && diff "$out/$c.ms" "$out/$c.own" > "$out/$c.diff"; then echo "ok   protman:$c: $(wc -l < "$out/$c.ms") lines the same"
    else echo "FAIL protman:$c: $(grep -c '^[<>]' "$out/$c.diff") lines differ ($out/$c.diff)"; bad=$((bad + 1)); fi
done
exit $bad
