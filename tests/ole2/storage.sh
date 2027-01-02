#!/bin/bash
# storage.sh - w16's STORAGE.DLL (ole/storage) against Microsoft's: programs
# that log what each call answers, on Windows 3.1 with Win32s's OLE 2, 386
# Enhanced mode, with SHARE.
#   usage: [TESTS="..."] tests/ole2/storage.sh OUTDIR
# STORAGE_REF=DIR: Microsoft's logs are kept there and used again.
# One line per test; exit code = failures.
#   s1_stgm, s1_noshare  every combination of modes; names; without SHARE too
#   s2_ops    streams, storages, enumerators, priority, exclusion
#   s3_tx     transactions, two openers of one file
#   s4_ilb    an ILockBytes of the program's own, and one that fails
#   s5_gen    files of all kinds: tests/cfbcheck.py reads them, and both
#             libraries read w16's alike (rdall)
#   s6_dmg    damaged files        s7_mar  passed to another program
#   s8_share  the locks another program sees
#   s9_blind  bytes of an empty file, small streams that grow and shrink
#   twice     elements opened twice, moved, read only, after their parents
#   pair      a container and a server through OLE2.DLL, with w16's COMPOBJ.DLL
#             and STORAGE.DLL both
# Not compared, as w16's is another on purpose or need not be the same: the
# order of writes (s4, s9), what is in a packet (s7), damaged files where
# Microsoft's hangs or goes on (s6), 80030020h for its 80030000h (s8).
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd)
ref=${STORAGE_REF:-$out/ref}; mkdir -p "$ref"
export WATCOM=${WATCOM:-/opt/watcom}; export PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h:$WATCOM/h/win
make -s -C "$root" build/dos/STORAGE.DLL build/dos/COMPOBJ.DLL > /dev/null || exit 1
share=$root/build/msdos/src/CMD/SHARE/SHARE.EXE
[ -f "$share" ] || { echo "skip storage: no SHARE.EXE (make msdos)"; exit 0; }
mkdir -p "$out/exe"; cd "$out/exe" || exit 1
for f in "$root"/tests/ole2/stg_*.c "$root"/tests/ole2/pair_*.c; do
    n=$(basename "$f" .c)
    wcl -zq -ml -zw -k24576 -bt=windows -l=windows "$f" compobj.lib storage.lib ole2.lib shell.lib toolhelp.lib > "$n.txt" 2>&1 &
done
wait
names="s1_noshare s1_stgm s2_ops s3_tx s4_ilb s5_gen s6_dmg s7_mar s8_share s9_blind twice pair"
logs() { case $1 in pair) echo PAIR_CLI PAIR_SRV ;; s1_noshare) echo S1_STGM ;; *) echo "$1" | tr a-z A-Z ;; esac; }
run() {         # ms|w16 TEST
    local w=$1 t=$2 o=$out/$2-$1 a=() x secs=14
    [ $w = ms ] || a=(-F "$root/build/dos/STORAGE.DLL=WINDOWS/SYSTEM/STORAGE.DLL")
    case $t in
    s7_mar) a+=(-F "$out/exe/stg_s7_mar_srv.exe=T.EXE" -F "$out/exe/stg_s7_mar_cli.exe=S7_CLI.EXE") ;;
    s8_share) a+=(-F "$out/exe/stg_s8_share_a.exe=T.EXE" -F "$out/exe/stg_s8_share_b.exe=S8_SHRB.EXE") ;;
    s1_noshare) a+=(-F "$out/exe/stg_s1_stgm.exe=T.EXE") ;;
    s5_gen) a+=(-F "$out/exe/stg_s5_gen.exe=T.EXE" -C "$o.c"); secs=25 ;;
    pair) a+=(-F "$out/exe/pair_cli.exe=T.EXE" -F "$out/exe/pair_srv.exe=PAIR_SRV.EXE"); secs=20
        [ $w = ms ] || a+=(-F "$root/build/dos/COMPOBJ.DLL=WINDOWS/SYSTEM/COMPOBJ.DLL") ;;
    *) a+=(-F "$out/exe/stg_$t.exe=T.EXE") ;;
    esac
    for x in $(logs $t); do a+=(-g "$x.LOG"); done
    qemu "$o" $secs $([ $t = s1_noshare ] || echo share) -- "${a[@]}"
}
qemu() {        # OUT SECS [share] -- OPTIONS...
    local o=$1 secs=$2 s=(); shift 2
    [ "$1" = -- ] || { s=(-F "$share=SHARE.EXE" -K 'INSTALL=C:\SHARE.EXE'); shift; }
    shift
    printf 'ready 60\nsleep %s\n' "$secs" > "$o.keys"
    for _ in 1 2; do            # (Windows does not start now and then)
        timeout 120 python3 -I "$root/tests/qemubox.py" -R "$root/.tools/ref/win31s/cdrive" -w /3 -o "$o" -t 115 \
            -i 'WIN.INI:windows:run=C:\T.EXE' "${s[@]}" "$@" "$o.keys" > "$o.txt" 2>&1
        grep -q 'not ready' "$o/input.log" || break
        rm -rf "$o"
    done
}
j=0; slot() { j=$((j + 1)); [ $((j % ${JOBS:-6})) != 0 ] || wait; }
for t in ${TESTS:-$names}; do
    run w16 $t & slot
    for x in $(logs $t); do [ -s "$ref/$t.$x" ] || { run ms $t & slot; break; }; done
done
wait
same() {        # TEST LOG: as compared
    tr -d '\r' < "$2" | sed -E 's/~DFT[0-9A-F]+/~DFTx/; s/\(VAR\)[0-9A-F]+/(VAR)/; /^$/d' | case $1 in
    s4_ilb) grep -v 'ILB::' ;;
    s6_dmg) sed '/bad_sector_shift/d; /bad_dir/d; /csectFat/d; /SUMMARY/d; /DONE/d' ;;
    s7_mar) sed -E '/szMax|WIRE|^ +00[0-9A-F]{2}:/d' ;;
    s8_share) sed -E 's/SX=80030000/SX=80030020/; /CHECK Conflicting R.SX/d; /SUMMARY/d' ;;
    s9_blind) grep -v 'BP4 [WF]' ;;
    *) cat ;;
    esac
}
fails=0
for t in ${TESTS:-$names}; do
    for x in $(logs $t); do
        [ -s "$ref/$t.$x" ] || cp "$out/$t-ms/$x.LOG" "$ref/$t.$x" 2> /dev/null
        if [ ! -s "$ref/$t.$x" ]; then echo "FAIL $t: no log of Microsoft's"; fails=$((fails + 1))
        elif diff <(same $t "$ref/$t.$x") <(same $t "$out/$t-w16/$x.LOG") > "$out/$t.$x.diff" 2>&1; then echo "ok   $t: $(same $t "$ref/$t.$x" | wc -l) lines the same"
        else echo "FAIL $t: another log ($out/$t.$x.diff)"; fails=$((fails + 1)); fi
    done
done
case " ${TESTS:-$names} " in *' s5_gen '*)
    if python3 "$root/tests/cfbcheck.py" -l "$out"/s5_gen-w16.c/*.STG > "$out/files.txt" 2>&1; then echo "ok   files: $(wc -l < "$out/files.txt") of w16's without a fault"
    else echo "FAIL files: $(grep -m1 -v '^ok' "$out/files.txt") ($out/files.txt)"; fails=$((fails + 1)); fi
    a=() i=0
    for f in "$out"/s5_gen-w16.c/*.STG; do i=$((i + 1)); a+=(-F "$f=R$i.STG"); done
    a+=(-F "$out/exe/stg_rdall.exe=T.EXE" -g RDALL.LOG)
    qemu "$out/rd-ms" 20 share -- "${a[@]}" &
    qemu "$out/rd-w16" 20 share -- "${a[@]}" -F "$root/build/dos/STORAGE.DLL=WINDOWS/SYSTEM/STORAGE.DLL" &
    wait
    if grep -q DONE "$out/rd-ms/RDALL.LOG" && cmp -s "$out/rd-ms/RDALL.LOG" "$out/rd-w16/RDALL.LOG"; then echo "ok   rdall: Microsoft's library reads w16's files, $(wc -l < "$out/rd-ms/RDALL.LOG") lines the same"
    else echo "FAIL rdall: w16's files read otherwise ($out/rd-ms, rd-w16)"; fails=$((fails + 1)); fi ;;
esac
exit $fails
