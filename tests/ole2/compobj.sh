#!/bin/bash
# compobj.sh - calls between programs through w16's COMPOBJ.DLL (ole/compobj),
# against Microsoft's: the same test programs on Windows 3.1 with Win32s's
# OLE 2, their logs compared but for addresses and times.
#   usage: tests/ole2/compobj.sh OUTDIR
# COMPOBJ_REF=DIR: Microsoft's logs are kept there and used again.
# One line per test; exit code = failures.
#   t3   one task: an object in a stream and out of it, locks
#   t4   a class object of another task, its filter asks to try later
#   t7   an interface of their own with its proxy library, a call back during a
#        call, a call given up, objects in files, the server's end during a call
#   pair a container and a server of ours through OLE2.DLL: an object embedded,
#        its verbs, its data, saved, closed, loaded and run again
#   t11  OLE2PROX.DLL's interfaces: streams, storages, enumerators, data,
#        drag and drop; here each result is checked by the program itself
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd)
ref=${COMPOBJ_REF:-$out/ref}; mkdir -p "$ref"
export WATCOM=${WATCOM:-/opt/watcom}; export PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h:$WATCOM/h/win
make -s -C "$root" build/dos/COMPOBJ.DLL > /dev/null || exit 1
mkdir -p "$out/exe"; cd "$out/exe" || exit 1
for f in "$root"/tests/ole2/*.c; do
    n=$(basename "$f" .c)
    case $n in stg_*) continue ;; esac      # (storage.sh's)
    case $n in
    *_ps) wcl -zq -ml -bd -zu -zw -bt=windows -l=windows_dll "$f" compobj.lib storage.lib ;;
    *) wcl -zq -ml -zw -k16384 -bt=windows -l=windows "$f" compobj.lib storage.lib ole2.lib shell.lib toolhelp.lib ;;
    esac > "$n.txt" 2>&1 &
done
wait
run() {         # ms|w16 TEST
    local w=$1 t=$2 o=$out/$2-$1 a=() x
    [ $w = ms ] || a=(-F "$root/build/dos/COMPOBJ.DLL=WINDOWS/SYSTEM/COMPOBJ.DLL")
    case $t in
    t3) a+=(-F "$out/exe/t3_marshal.exe=T.EXE" -i 'WIN.INI:windows:run=C:\T.EXE') ;;
    t4) a+=(-F "$out/exe/t4_srv.exe=T4_SRV.EXE" -F "$out/exe/t4_cli.exe=WINDOWS/T4_CLI.EXE" -i 'WIN.INI:windows:run=C:\T4_SRV.EXE') ;;
    t7) a+=(-F "$out/exe/t7_adv_srv.exe=T7_SRV.EXE" -F "$out/exe/t7_adv_cli.exe=T7_CLI.EXE" -F "$out/exe/t7_ps.dll=T7_PS.DLL" -i 'WIN.INI:windows:run=C:\T7_SRV.EXE') ;;
    pair) a+=(-F "$out/exe/pair_srv.exe=PAIR_SRV.EXE" -F "$out/exe/pair_cli.exe=PAIR_CLI.EXE" -i 'WIN.INI:windows:run=C:\PAIR_CLI.EXE') ;;
    t11) a+=(-F "$out/exe/t11_srv.exe=T11_SRV.EXE" -F "$out/exe/t11_cli.exe=T11_CLI.EXE" -i 'WIN.INI:windows:run=C:\T11_SRV.EXE') ;;
    esac
    for x in $(logs $t); do a+=(-g "$x.LOG"); done
    printf 'ready 60\nsleep 12\n' > "$o.keys"
    for x in 1 2; do            # (Windows does not start now and then)
        timeout 100 python3 -I "$root/tests/qemubox.py" -R "$root/.tools/ref/win31s/cdrive" -w /3 -o "$o" -t 95 "${a[@]}" "$o.keys" > "$o.txt" 2>&1
        grep -q 'not ready' "$o/input.log" || break
        rm -rf "$o"
    done
}
logs() { case $1 in t3) echo T3_MAR ;; t4) echo T4_SRV T4_CLI ;; t7) echo T7_SRV T7_CLI ;; t11) echo T11_STM ;; pair) echo PAIR_CLI PAIR_SRV ;; esac; }
same() { tr -d '\r' < "$1" | sed -E 's/(cookie|pCF|pTest|p|pCh|caller|callee)=[0-9A-F:]+/\1=x/g; s/tick=[0-9]+/tick=x/'; }
for t in ${TESTS:-t3 t4 t7 pair t11}; do
    run w16 $t &
    for x in $(logs $t); do [ $t = t11 ] || [ -s "$ref/$x.LOG" ] || { run ms $t & break; }; done
done
wait
fails=0
for t in ${TESTS:-t3 t4 t7 pair}; do
    for x in $(logs $t); do
        [ -s "$ref/$x.LOG" ] || cp "$out/$t-ms/$x.LOG" "$ref/" 2> /dev/null
        if [ ! -s "$ref/$x.LOG" ]; then echo "FAIL $x: no log of Microsoft's"; fails=$((fails + 1))
        elif diff <(same "$ref/$x.LOG") <(same "$out/$t-w16/$x.LOG") > "$out/$x.diff" 2>&1; then echo "ok   $x: $(wc -l < "$ref/$x.LOG") lines the same"
        else echo "FAIL $x: another log ($out/$x.diff)"; fails=$((fails + 1)); fi
    done
done
if grep -q 'SUMMARY fails=0' "$out/t11-w16/T11_STM.LOG" 2> /dev/null; then echo "ok   T11_STM: $(grep -c CHECK=PASS "$out/t11-w16/T11_STM.LOG") calls with the right results"
else echo "FAIL T11_STM: $(grep -m1 -o 'RESULT.*FAIL' "$out/t11-w16/T11_STM.LOG" 2> /dev/null || echo 'no end') ($out/t11-w16)"; fails=$((fails + 1)); fi
exit $fails
