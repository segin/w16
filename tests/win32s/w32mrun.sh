#!/bin/sh
# W32M.EXE (tests/win32s/w32m.c, w16's own Win32 memory probe) under Win32s
# 1.30c with w16's W32S device against Windows 3.1 with Microsoft's
# W32S.386 (ARCHITECTURE.md 12.20). Parts:
#   ref    the Win32s reference install (.tools/ref/win31s/cdrive: 3.1 with
#          Win32s installed by its own Setup), Microsoft's KRNL386 and
#          WIN386: W32M's log, the reference
#   tree   w16's install tree alone (its WIN386 and W32S device) with
#          Win32s's files taken from the reference install at test time
#          (WINDOWS\SYSTEM's W32SYS.DLL, WIN32S16.DLL, WINMM16.DLL,
#          WIN32S.INI and WIN32S, and the SYSTEM.INI lines Win32s's Setup
#          writes): W32M's log the same as the reference's
#   sys    the ref part with w16's W32SYS.DLL (build/dos/W32SYS.DLL,
#          win32s/w32sys, ARCHITECTURE.md 12.24) in place of Microsoft's:
#          W32M's log the same as the reference's
#   treesys  the tree part with w16's W32SYS.DLL: the same
#   exe    the ref part with w16's WIN32S.EXE (build/dos/WIN32S.EXE,
#          win32s/win32sexe, ARCHITECTURE.md 12.21) in place of Microsoft's
#          (SYSTEM\WIN32S\WIN32S.EXE): the same
#   own    w16's tree with w16's own Win32s alone (build/dos's W32SYS.DLL,
#          WIN32S.EXE, WIN32S16.DLL and W32SKRNL.DLL, KERNEL32 in the
#          last; no file of Microsoft's): the same
#   big    the tree part with a large memory: DOSBox-X (-p 386) with
#          memsize 2048 (W32MRUN_BIGMEM MB), whose XMS 3.0 offers WIN386 2 GB
#          (as a 2 GB QEMU machine with HimemX does): Win32s's arena past
#          the VMM's window was out of reach then and every Win32 program
#          said Win32s was not installed (ARCHITECTURE.md 12.20)
# The logs are compared by tests/win32s/w32mcmp.py, which writes Win32s's
# addresses relative to the first reservation's (3.1's own differ from run
# to run). Win32s is not w16's: its files are copied into the scratch drive
# only and never committed. Without the reference install the test says so
# and passes ("skip").
#
#   usage: tests/win32s/w32mrun.sh [-o OUTDIR] [-x] [PART ...]  (default: ref tree)
#     -x   W32M's exception section too: the program run as W32MX.EXE
#          (WIN.INI's run= passes the program no arguments; W32M takes "x"
#          from its name)
# W32MRUN_ARGS: more tests/dropin.sh options for the tree part (blanks split
# them), e.g. "-p 386 -i w16:vmmtrace=1" with DROPIN_CONF's serial1=file.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
out= mexe=W32M.EXE
while getopts o:x opt; do
    case $opt in
    o) out=$OPTARG ;;
    x) mexe=W32MX.EXE ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
parts=${*:-ref tree}
mem0=${DROPIN_MEMSIZE:-16}
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
[ -n "$out" ] || out=$(mktemp -d)
mkdir -p "$out"
out=$(cd "$out" && pwd)
fails=0

# the probe (as tests/win32ssetup.sh builds W32T)
W=${WATCOM:-/opt/watcom}
mkdir -p "$out/w32m"
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -ecc -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32m/w32m.obj" "$root/tests/win32s/w32m.c"
nasm -f obj -o "$out/w32m/w32mx.obj" "$root/tests/win32s/w32mx.asm"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/w32m/W32M.EXE" file "$out/w32m/w32m.obj","$out/w32m/w32mx.obj" \
    option start=_w32mmain library kernel32,user32,gdi32 libpath "$W/lib386/nt"

# PART dropin.sh-options...: W32M in $out/PART, its log in $out/PART.log
run() {
    p=$1; shift
    rm -rf "$out/$p"
    "$root/tests/dropin.sh" -c 'WIN /3' -t "${W32MRUN_SECS:-300}" -W W32M.END -o "$out/$p" \
        -f "$out/w32m/W32M.EXE=$mexe" -i "WIN.INI:windows:run=C:\\$mexe" \
        "$@" > "$out/$p.txt" 2>&1 || true
    if [ -f "$out/$p/c/W32M.LOG" ]; then tr -d '\r' < "$out/$p/c/W32M.LOG" > "$out/$p.log"
    else : > "$out/$p.log"; fi
    python3 -I "$root/tests/win32s/w32mcmp.py" "$out/$p.log" > "$out/$p.cmp"
}

for p in $parts; do
    case $p in
    ref)
        DROPIN_REF=$ref run ref -3 -r
        if grep -q '^W32M end' "$out/ref.log"; then echo "ok   ref: W32M ran on 3.1 with Microsoft's W32S.386"
        else echo "FAIL ref: W32M did not finish on 3.1 ($out/ref.log)"; fails=$((fails + 1)); fi ;;
    sys)
        [ -f "$root/build/dos/W32SYS.DLL" ] || make -C "$root" build/dos/W32SYS.DLL > /dev/null
        DROPIN_REF=$ref run sys -3 -r -f "$root/build/dos/W32SYS.DLL=WINDOWS/SYSTEM/W32SYS.DLL"
        if [ ! -s "$out/ref.cmp" ]; then
            echo "FAIL sys: no reference log (part ref first)"; fails=$((fails + 1))
        elif ! grep -q '^W32M end' "$out/sys.log"; then
            echo "FAIL sys: W32M did not finish on 3.1 with w16's W32SYS.DLL ($out/sys.log)"; fails=$((fails + 1))
        elif diff "$out/ref.cmp" "$out/sys.cmp" > "$out/sys.diff"; then
            echo "ok   sys: W32M's log with w16's W32SYS.DLL as with Microsoft's ($(wc -l < "$out/sys.cmp") lines)"
        else echo "FAIL sys: W32M's log differs from 3.1's ($out/sys.diff)"; fails=$((fails + 1)); fi ;;
    exe)
        [ -f "$root/build/dos/WIN32S.EXE" ] || make -C "$root" build/dos/WIN32S.EXE > /dev/null
        DROPIN_REF=$ref run exe -3 -r -f "$root/build/dos/WIN32S.EXE=WINDOWS/SYSTEM/WIN32S/WIN32S.EXE"
        if [ ! -s "$out/ref.cmp" ]; then
            echo "FAIL exe: no reference log (part ref first)"; fails=$((fails + 1))
        elif ! grep -q '^W32M end' "$out/exe.log"; then
            echo "FAIL exe: W32M did not finish on 3.1 with w16's WIN32S.EXE ($out/exe.log)"; fails=$((fails + 1))
        elif diff "$out/ref.cmp" "$out/exe.cmp" > "$out/exe.diff"; then
            echo "ok   exe: W32M's log with w16's WIN32S.EXE as with Microsoft's ($(wc -l < "$out/exe.cmp") lines)"
        else echo "FAIL exe: W32M's log differs from 3.1's ($out/exe.diff)"; fails=$((fails + 1)); fi ;;
    tree|big|treesys)
        sys=$ref/WINDOWS/SYSTEM/W32SYS.DLL
        if [ "$p" = treesys ]; then
            [ -f "$root/build/dos/W32SYS.DLL" ] || make -C "$root" build/dos/W32SYS.DLL > /dev/null
            sys=$root/build/dos/W32SYS.DLL
        fi
        set -- -f "$sys=W16/SYSTEM/W32SYS.DLL"
        for f in WIN32S16.DLL WINMM16.DLL WIN32S.INI; do
            set -- "$@" -f "$ref/WINDOWS/SYSTEM/$f=W16/SYSTEM/$f"
        done
        for f in $(cd "$ref/WINDOWS/SYSTEM/WIN32S" && ls); do
            set -- "$@" -f "$ref/WINDOWS/SYSTEM/WIN32S/$f=W16/SYSTEM/WIN32S/$f"
        done
        mem=$mem0
        if [ "$p" = big ]; then mem=${W32MRUN_BIGMEM:-2048}; set -- "$@" -p 386; fi
        # shellcheck disable=SC2086
        DROPIN_MEMSIZE=$mem; export DROPIN_MEMSIZE
        run $p -T "$root/build/w16" -3 "$@" -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386' \
            -i 'boot:drivers=mmsystem.dll winmm16.dll' ${W32MRUN_ARGS:-}
        if [ ! -s "$out/ref.cmp" ]; then
            echo "FAIL $p: no reference log (part ref first)"; fails=$((fails + 1))
        elif ! grep -q '^W32M end' "$out/$p.log"; then
            echo "FAIL $p: W32M did not finish on w16's tree with $mem MB ($out/$p.log)"; fails=$((fails + 1))
        elif diff "$out/ref.cmp" "$out/$p.cmp" > "$out/$p.diff"; then
            echo "ok   $p: W32M's log on w16's W32S device with $mem MB as on 3.1 ($(wc -l < "$out/$p.cmp") lines)"
        else echo "FAIL $p: W32M's log differs from 3.1's ($out/$p.diff)"; fails=$((fails + 1)); fi ;;
    own)
        # w16's own Win32s: its W32SYS, WIN32S.EXE, WIN32S16 and W32SKRNL
        # (KERNEL32 in it) and no file of Microsoft's
        for f in W32SYS.DLL WIN32S.EXE WIN32S16.DLL W32SKRNL.DLL; do
            [ -f "$root/build/dos/$f" ] || make -C "$root" "build/dos/$f" > /dev/null
        done
        run own -T "$root/build/w16" -3 -f "$root/build/dos/W32SYS.DLL=W16/SYSTEM/W32SYS.DLL" \
            -f "$root/build/dos/WIN32S16.DLL=W16/SYSTEM/WIN32S16.DLL" \
            -f "$root/build/dos/WIN32S.EXE=W16/SYSTEM/WIN32S/WIN32S.EXE" \
            -f "$root/build/dos/W32SKRNL.DLL=W16/SYSTEM/WIN32S/W32SKRNL.DLL" \
            -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386' ${W32MRUN_ARGS:-}
        if [ ! -s "$out/ref.cmp" ]; then
            echo "FAIL own: no reference log (part ref first)"; fails=$((fails + 1))
        elif ! grep -q '^W32M end' "$out/own.log"; then
            echo "FAIL own: W32M did not finish on w16's own Win32s ($out/own.log)"; fails=$((fails + 1))
        elif diff "$out/ref.cmp" "$out/own.cmp" > "$out/own.diff"; then
            echo "ok   own: W32M's log on w16's own Win32s as on 3.1 ($(wc -l < "$out/own.cmp") lines)"
        else echo "FAIL own: W32M's log differs from 3.1's ($out/own.diff)"; fails=$((fails + 1)); fi ;;
    *) echo "FAIL w32m: unknown part $p"; fails=$((fails + 1)) ;;
    esac
done
[ $fails = 0 ]
