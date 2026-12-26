#!/bin/sh
# Win32 programs under Win32s 1.30c that fault, or end while another runs,
# and Windows going on (ARCHITECTURE.md 12.20): W32F.EXE
# (tests/win32s/w32f.c, w16's own Win32 probe, its mode the letter after
# "W32F" in its file name) from WIN.INI run=, in DOSBox-X as a 386, real
# keys through tests/inputrun.sh (tests/scripts/win32s/w32fault.txt); after
# them W32FO.EXE from Program Manager's File > Run must start, make
# C:\W32F.END and end: Win32s still there. MODE:
#   p   W32FP faults in its window procedure a second after its window
#       comes up (a write to address 0, a page fault)
#   g   the same with a general protection fault (a bad selector in ES)
#       -w with p or g: W32FW (20 seconds of ticks) is started first and
#       runs beside the faulting program; it must run to its end
#   e   no fault: W32FO (ends after a second) and W32FW (20 seconds) start
#       together; W32FW must run to its end. Win32s makes each Win32
#       program a module of its own by rewriting WIN32S.EXE's load path in
#       its module table (TK87, tests/apps/tk87.c); w16's KERNEL looked
#       modules up by its own copy of the path, made W32FW a second
#       instance of W32FO's module, and W32FW's window got W32FO's window
#       class: once W32FO had ended, a message to it faulted in WIN32S16
#       and Windows ended
# On 3.1 a Win32 program's fault that nothing handles ends it without a
# box. Parts:
#   ref    the Win32s reference install (.tools/ref/win31s/cdrive: 3.1 with
#          Win32s installed by its own Setup), Microsoft's KRNL386, WIN386
#          and W32S.386: the reference
#   tree   w16's install tree alone (its WIN386 and W32S device) with
#          Win32s's files taken from the reference install at test time,
#          as tests/win32s/w32mrun.sh does
#   own    w16's install tree alone with w16's own Win32s, no file of
#          Microsoft's (until 2026-12-26 the first of two programs to end
#          took the Win32s session from the other, and Windows with it)
# Checked in each part: W32F's log (C:\W32F.LOG: the fault and nothing
# after it in the faulting program, every program's end), C:\W32F.END, and
# on w16's tree no crash report that ended Windows (one for a program's
# fault alone is allowed: [w16] FaultBox writes it). The screens (box1,
# box2, second, end) are kept.
# Win32s is not w16's: its files are copied into the scratch drive only
# and never committed. Without the reference install the test says so and
# passes ("skip").
#
#   usage: tests/win32s/w32fault.sh [-o OUTDIR] [-m MODE] [-w] [PART ...]  (default: ref tree own)
# W32FAULT_ARGS: more tests/dropin.sh options for the tree and own parts (blanks
# split them); W32FAULT_SECS: the time limit (default 400).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
out= mode=p beside=
while getopts o:m:w opt; do
    case $opt in
    w) beside='C:\W32FW.EXE ' ;;
    o) out=$OPTARG ;;
    m) mode=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
case $mode in
p) runs="${beside}C:\\W32FP.EXE" ;;
g) runs="${beside}C:\\W32FG.EXE" ;;
e) runs='C:\W32FO.EXE C:\W32FW.EXE' beside=x ;;
*) echo "FAIL w32fault: unknown mode $mode"; exit 2 ;;
esac
parts=${*:-ref tree own}
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
[ -n "$out" ] || out=$(mktemp -d)
mkdir -p "$out"
out=$(cd "$out" && pwd)
fails=0

# the probe (as tests/win32s/w32mrun.sh builds W32M)
W=${WATCOM:-/opt/watcom}
mkdir -p "$out/w32f"
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -ecc -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32f/w32f.obj" "$root/tests/win32s/w32f.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/w32f/W32F.EXE" file "$out/w32f/w32f.obj" \
    option start=_w32fmain library kernel32,user32 libpath "$W/lib386/nt"

# PART dropin.sh-options...: the run in $out/PART
run() {
    p=$1; shift
    rm -rf "$out/$p"
    set -- -f "$out/w32f/W32F.EXE=W32FP.EXE" -f "$out/w32f/W32F.EXE=W32FG.EXE" \
        -f "$out/w32f/W32F.EXE=W32FO.EXE" -f "$out/w32f/W32F.EXE=W32FW.EXE" "$@"
    "$root/tests/inputrun.sh" -s -b 90 -t "${W32FAULT_SECS:-400}" \
        "$root/tests/scripts/win32s/w32fault.txt" "$out/$p" -c 'WIN /3' -p 386 \
        -i "WIN.INI:windows:run=$runs" "$@" > "$out/$p.txt" 2>&1 || true
    if [ -f "$out/$p/work/c/W32F.LOG" ]; then tr -d '\r' < "$out/$p/work/c/W32F.LOG" > "$out/$p.log"
    else : > "$out/$p.log"; fi
}

# PART WINDIR: what is wrong with the part's result, or "ok"
check() {
    p=$1 c=$out/$1/work/c
    if [ "$mode" != e ]; then
        grep -q "^W32F $mode fault" "$out/$p.log" || { echo "W32F did not fault ($out/$p.log)"; return; }
        ! grep -q "^W32F $mode after" "$out/$p.log" || { echo "W32F went on after its fault ($out/$p.log)"; return; }
    fi
    n=1; [ "$mode" = e ] && n=2
    [ "$(grep -c '^W32F o end' "$out/$p.log")" -ge $n ] && [ -e "$c/W32F.END" ] ||
        { echo "no Win32 program after the others ($out/$p.log, $out/$p/second.png)"; return; }
    [ -z "$beside" ] || grep -q '^W32F w end' "$out/$p.log" ||
        { echo "W32FW did not run to its end ($out/$p.log)"; return; }
    if [ -e "$c/$2/W16CRASH.TXT" ]; then
        n=$(grep -c '^w16 crash report' "$c/$2/W16CRASH.TXT" || true)
        b=$(grep -c "^w16: the program ends after Windows'" "$c/$2/W16CRASH.TXT" || true)
        [ "$n" = "$b" ] || { echo "a crash report that ended Windows ($c/$2/W16CRASH.TXT)"; return; }
    fi
    echo ok
}

what="W32F ($mode${beside:+, two programs}): the programs ended, Win32s ran again"
for p in $parts; do
    case $p in
    ref)
        DROPIN_REF=$ref run ref -3 -r
        r=$(check ref WINDOWS)
        if [ "$r" = ok ]; then echo "ok   ref: $what on 3.1"
        else echo "FAIL ref: $r ($out/ref)"; fails=$((fails + 1)); fi ;;
    tree)
        set --
        for f in W32SYS.DLL WIN32S16.DLL WINMM16.DLL WIN32S.INI; do
            set -- "$@" -f "$ref/WINDOWS/SYSTEM/$f=W16/SYSTEM/$f"
        done
        for f in $(cd "$ref/WINDOWS/SYSTEM/WIN32S" && ls); do
            set -- "$@" -f "$ref/WINDOWS/SYSTEM/WIN32S/$f=W16/SYSTEM/WIN32S/$f"
        done
        # shellcheck disable=SC2086
        run tree -T "$root/build/w16" -3 "$@" -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386' \
            -i 'boot:drivers=mmsystem.dll winmm16.dll' ${W32FAULT_ARGS:-}
        r=$(check tree W16)
        if [ "$r" = ok ]; then echo "ok   tree: $what on w16's tree"
        else echo "FAIL tree: $r ($out/tree)"; fails=$((fails + 1)); fi ;;
    own)
        # shellcheck disable=SC2086
        run own -T "$root/build/w16" -3 -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386' ${W32FAULT_ARGS:-}
        r=$(check own W16)
        if [ "$r" = ok ]; then echo "ok   own: $what on w16's own Win32s"
        else echo "FAIL own: $r ($out/own)"; fails=$((fails + 1)); fi ;;
    *) echo "FAIL w32fault: unknown part $p"; fails=$((fails + 1)) ;;
    esac
done
[ $fails = 0 ]
