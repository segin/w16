#!/bin/bash
# ole2.sh - w16's OLE2.DLL (ole/ole2), as far as it is, with w16's COMPOBJ.DLL
# and STORAGE.DLL, against Microsoft's three: programs that log what each call
# answers, on Windows 3.1 with Win32s's OLE 2, 386 Enhanced mode.
#   usage: [TESTS="..."] tests/ole2/ole2.sh OUTDIR
# OLE2_REF=DIR: Microsoft's logs are kept there and used again.
# One line per test; exit code = failures.
#   p1_init  start and end, classes     p1_mem  streams on memory, two tasks
#   p1_help  classes, texts, data       co1, co2  \1CompObj, \1Ole, conversion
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
names="p1_init p1_mem p1_help co1 co2"
run() {         # ms|w16 TEST
    local w=$1 t=$2 o=$out/$2-$1 a=() x
    [ $w = ms ] || for x in OLE2 STORAGE COMPOBJ; do a+=(-F "$root/build/dos/$x.DLL=WINDOWS/SYSTEM/$x.DLL"); done
    [ $t != p1_mem ] || a+=(-F "$out/exe/o2_p1_mem_cli.exe=P1_MCLI.EXE")
    printf 'ready 60\nsleep 9\n' > "$o.keys"
    for x in 1 2; do            # (Windows does not start now and then)
        timeout 90 python3 -I "$root/tests/qemubox.py" -R "$root/.tools/ref/win31s/cdrive" -w /3 -o "$o" -t 85 -i 'WIN.INI:windows:run=C:\T.EXE' \
            -F "$out/exe/o2_$t.exe=T.EXE" -g "$(echo $t | tr a-z A-Z).LOG" "${a[@]}" "$o.keys" > "$o.txt" 2>&1
        grep -q 'not ready' "$o/input.log" || break
        rm -rf "$o"
    done
}
j=0; slot() { j=$((j + 1)); [ $((j % ${JOBS:-5})) != 0 ] || wait; }
for t in ${TESTS:-$names}; do
    run w16 $t & slot
    [ -s "$ref/$t.log" ] || { run ms $t & slot; }
done
wait
same() {        # TEST LOG: as compared
    tr -d '\r' < "$2" | sed -E 's/\(VAR\)[0-9A-F,]+/(VAR)/g; s/WinExec.*-> [0-9]+/WinExec/; s/^(    00 00 00 00 00 00 00 00) .. .. $/\1/' | case $1 in
    p1_init) grep -v 'CreateInstance(IMoniker)\|CreateInstance(IOleObject)\|creates default handler\|SUMMARY' ;;
    co1) sed '/^version/d; /^Type format/d' ;;
    *) cat ;;
    esac
}
fails=0
for t in ${TESTS:-$names}; do
    x=$(echo $t | tr a-z A-Z).LOG
    [ -s "$ref/$t.log" ] || cp "$out/$t-ms/$x" "$ref/$t.log" 2> /dev/null
    if ! grep -q DONE "$ref/$t.log" 2> /dev/null; then echo "FAIL $t: no whole log of Microsoft's"; rm -f "$ref/$t.log"; fails=$((fails + 1))
    elif diff <(same $t "$ref/$t.log") <(same $t "$out/$t-w16/$x") > "$out/$t.diff" 2>&1; then echo "ok   $t: $(same $t "$ref/$t.log" | wc -l) lines the same"
    else echo "FAIL $t: another log ($out/$t.diff)"; fails=$((fails + 1)); fi
done
case " ${TESTS:-$names} " in *' co1 '*)
    n=$(grep -c '^version.*read 0' "$out/co1-w16/CO1.LOG" 2> /dev/null)
    [ "$n" = 8 ] && echo "ok   versions: 8 streams of other versions of Windows read" || { echo "FAIL versions: $n of 8 read"; fails=$((fails + 1)); } ;;
esac
exit $fails
