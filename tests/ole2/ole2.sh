#!/bin/bash
# ole2.sh - w16's OLE2.DLL (ole/ole2), as far as it is, with w16's COMPOBJ.DLL
# and STORAGE.DLL, against Microsoft's three: programs that log what each call
# answers, on Windows 3.1 with Win32s's OLE 2, 386 Enhanced mode.
#   usage: [TESTS="..."] tests/ole2/ole2.sh OUTDIR
# OLE2_REF=DIR: Microsoft's logs are kept there and used again.
# One line per test; exit code = failures.
#   p1_init  start and end, classes     p1_mem  streams on memory, two tasks
#   p1_help  classes, texts, data       co1, co2  \1CompObj, \1Ole, conversion
#   p2_ops   monikers: paths, all pairs  p2_mk    the five classes, bytes
#   p2_more  the table, binding, texts   p2_bcrot bind contexts, two tasks
#   p2_bind  binding with a server       p2_weak  weak registrations
#   p2_blind, p3_blind predictions
#   p3_adv   advise holders, formats     p3_more  clipboard, flags, entries
#   p3_clip  the clipboard, three tasks  p3_extra held clipboard, odd ends
#   p3_drag  a drag in one program       p3_dnd   three drags to another one
#   p3_9394  OLE2THK.DLL's helpers
# Where w16's differs on purpose, o2_TEST.own has the differences (diff's words;
# ARCHITECTURE.md 16.16 has the reasons); any other is a failure.
# Not compared: addresses, handles; the objects of parts that are to come
# (p1_init's CreateInstance); \1CompObj of other versions of Windows, which
# Microsoft's refuses and w16's reads (co1).
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd)
ref=${OLE2_REF:-$out/ref}; mkdir -p "$ref"
export WATCOM=${WATCOM:-/opt/watcom}; export PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h:$WATCOM/h/win
make -s -C "$root" build/dos/OLE2.DLL build/dos/STORAGE.DLL build/dos/COMPOBJ.DLL > /dev/null || exit 1
mkdir -p "$out/exe"; cd "$out/exe" || exit 1
for f in "$root"/tests/ole2/o2_*.c; do
    wcl -zq -ml -zw -k24576 -bt=windows -l=windows "$f" compobj.lib storage.lib ole2.lib shell.lib > "$(basename "$f" .c).txt" 2>&1 &
done
wait
names="p1_init p1_mem p1_help co1 co2 p2_ops p2_more p2_mk p2_bcrot p2_bind p2_weak p2_blind p3_adv p3_more p3_clip p3_extra p3_drag p3_dnd p3_9394 p3_blind"
run() {         # ms|w16 TEST
    local w=$1 t=$2 o=$out/$2-$1 a=() x
    [ $w = ms ] || for x in OLE2 STORAGE COMPOBJ; do a+=(-F "$root/build/dos/$x.DLL=WINDOWS/SYSTEM/$x.DLL"); done
    local secs=9
    case $t in
    p1_mem) a+=(-F "$out/exe/o2_p1_mem_cli.exe=P1_MCLI.EXE") ;;
    p2_ops) secs=40 ;;
    p2_more) secs=14 ;;
    p2_weak) secs=18 ;;
    p2_bcrot) secs=16; a+=(-F "$out/exe/o2_p2_rot_b.exe=P2_ROT_B.EXE") ;;
    p2_bind) secs=25; a+=(-F "$out/exe/o2_p2_srv.exe=P2_SRV.EXE" -g P2_SRV.LOG) ;;
    p3_more) secs=14 ;;
    p3_drag) secs=18 ;;
    p3_clip) secs=18; a+=(-F "$out/exe/o2_p3_nole.exe=P3_NOLE.EXE" -F "$out/exe/o2_p3_ccli.exe=P3_CCLI.EXE") ;;
    p3_extra) secs=34; a+=(-F "$out/exe/o2_p3_hold.exe=P3_HOLD.EXE") ;;
    p3_dnd) secs=16; a+=(-F "$out/exe/o2_p3_tgt.exe=P3_TGT.EXE") ;;
    esac
    printf "ready 60\nsleep $secs\n" > "$o.keys"
    # (Microsoft's loop looks for the program's end only when the mouse moves)
    [ $t != p3_extra ] || printf '%s\n' 'ready 60' 'sleep 16' 'wiggle 60' 'sleep 3' 'wiggle 150' 'sleep 3' > "$o.keys"
    for x in 1 2; do            # (Windows does not start now and then)
        timeout $((secs + 81)) python3 -I "$root/tests/qemubox.py" -R "$root/.tools/ref/win31s/cdrive" -w /3 -o "$o" -t $((secs + 76)) -i 'WIN.INI:windows:run=C:\T.EXE' \
            -F "$out/exe/o2_$t.exe=T.EXE" -g "$(echo $t | tr a-z A-Z).LOG" "${a[@]}" "$o.keys" > "$o.txt" 2>&1
        grep -q DONE "$o/$(echo $t | tr a-z A-Z).LOG" 2> /dev/null && break
        [ $x = 2 ] || rm -rf "$o"
    done
}
j=0; slot() { j=$((j + 1)); [ $((j % ${JOBS:-5})) != 0 ] || wait; }
for t in ${TESTS:-$names}; do
    run w16 $t & slot
    [ -s "$ref/$t.log" ] || { run ms $t & slot; }
done
wait
same() {        # TEST LOG: as compared
    tr -d '\r' < "$2" | sed -E 's/\(VAR\)[0-9A-F,]+/(VAR)/g; s/WinExec.*-> [0-9]+/WinExec/; s/GetTime=00000000\([0-9]+\)/GetTime=ok/g; s/\(res=[0-9A-F]*[1-9A-F][0-9A-F]*\)/(res=something)/; s/^(    00 00 00 00 00 00 00 00) .. .. $/\1/' | case $1 in
    p1_init) grep -v 'CreateInstance(IMoniker)\|CreateInstance(IOleObject)\|creates default handler\|SUMMARY' ;;
    p3_dnd) sed -E 's/hwnd=[0-9A-F]+/hwnd/; s/pt=\([-0-9,]+\)/pt/; s/qcd=[0-9]+ gf=[0-9]+//; s/after [0-9]+ Drag/after Drag/' ;;
    p3_clip) sed -E 's/cf=5[0-9]{4}/cf=registered/' ;;
    p3_drag) sed -E 's/asked [0-9]+ shown [0-9]+/asked/' ;;
    co1) sed '/^version/d; /^Type format/d' ;;
    *) cat ;;
    esac
}
fails=0
for t in ${TESTS:-$names}; do
    x=$(echo $t | tr a-z A-Z).LOG
    [ -s "$ref/$t.log" ] || cp "$out/$t-ms/$x" "$ref/$t.log" 2> /dev/null
    if ! grep -q DONE "$ref/$t.log" 2> /dev/null; then echo "FAIL $t: no whole log of Microsoft's"; rm -f "$ref/$t.log"; fails=$((fails + 1))
    elif diff <(same $t "$ref/$t.log") <(same $t "$out/$t-w16/$x") > "$out/$t.diff" 2>&1 || cmp -s "$out/$t.diff" "$root/tests/ole2/o2_$t.own"; then echo "ok   $t: $(same $t "$ref/$t.log" | wc -l) lines$([ -s "$out/$t.diff" ] && echo ", $(grep -c "^>" "$out/$t.diff") different on purpose")"
    else echo "FAIL $t: another log ($out/$t.diff)"; fails=$((fails + 1)); fi
done
case " ${TESTS:-$names} " in *' co1 '*)
    n=$(grep -c '^version.*read 0' "$out/co1-w16/CO1.LOG" 2> /dev/null)
    [ "$n" = 8 ] && echo "ok   versions: 8 streams of other versions of Windows read" || { echo "FAIL versions: $n of 8 read"; fails=$((fails + 1)); } ;;
esac
case " ${TESTS:-$names} " in *' p2_bind '*)
    calls() { tr -d '\r' < "$1" | grep -v 'QI(' | sed 's/^\[[0-9]*\] //'; }     # (who asks for what is COMPOBJ's)
    [ -s "$ref/p2_srv.log" ] || cp "$out/p2_bind-ms/P2_SRV.LOG" "$ref/p2_srv.log" 2> /dev/null
    if diff <(calls "$ref/p2_srv.log") <(calls "$out/p2_bind-w16/P2_SRV.LOG") > "$out/p2_srv.diff" 2>&1; then echo "ok   p2_srv: the server's calls in the same order"
    else echo "FAIL p2_srv: the server is called otherwise ($out/p2_srv.diff)"; fails=$((fails + 1)); fi ;;
esac
exit $fails
