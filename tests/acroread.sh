#!/bin/sh
# Adobe Acrobat Reader 2.0 without Adobe Type Manager, on w16's install
# tree and on Windows 3.1 (386 Enhanced mode, DOSBox-X): Reader shows
# "Adobe Type Manager was not found." and, after OK, ends itself (its C
# runtime puts INT 0 back through DOS3Call AX=2500h and ends with
# AX=4C00h while its windows are still there). On w16 (2026-11-27) USER
# then sent its window procedure WM_DESTROY and the rest, Reader faulted
# on its runtime's cleared data and w16 went back to DOS with code FFh.
# Windows 3.1 calls none of the ending program's window procedures
# (TK82, boot-test case appexit).
#
#   usage: tests/acroread.sh [-o OUTDIR] [-2]
#     -2   on an 80286 instead (DOSBox-X cputype=286, Standard mode, WIN /S):
#          3.1 (Microsoft's KRNL286) and w16's tree (w16's KRNL286, DOSX
#          and WIN87EM, twice: with a coprocessor and without one,
#          DROPIN_FPU=false). Reader 2.0 needs a 386: on 3.1 it stops at
#          once with "ACROBAT caused an Illegal Instruction in module
#          ACROREAD.EXE at 0010:1806" (Application Error, Close; Windows
#          goes on). w16 must show the same box (where 3.1's is, with
#          its button, tests/faultboxcmp.py), log the fault in its crash log
#          (W16CRASH.TXT: exception 6 in ACROBAT's segment 16 at 1806h),
#          having loaded WIN87EM (whose __fpMath ran a 386 near Jcc there
#          until 2026-11-28: exception 6 in WIN87EM before Reader got that
#          far), and go on, Windows then ended from Program Manager with
#          "back to DOS, code 0000" (until 2026-11-28 w16's KERNEL had no
#          Application Error box: its report ended Windows)
#
# Reader is never in the repository: $W16_ACROREAD_DIR (default
# ~/Downloads/acroread) must hold the installed C:\ACROREAD directory's
# files (ACROREAD.EXE, ACROCORE.DLL, ACROGRAF.DLL, VIEWLIB.DLL); an
# ACROREAD.INI there (the one Reader's Setup leaves in the Windows
# directory) is put in the Windows directory. Skipped without them.
# Both runs start Reader from WIN.INI run=, press Return at the box, then
# end Windows with Alt+F4 and Return from Program Manager. 3.1 must end
# Windows; w16 must too, without an exception, with "back to DOS, code
# 0000", and its [w16] int21log must show Reader's runtime setting INT 0
# at its start and putting it back at its exit (the 4C00h call itself
# never returns, so it is not logged).
# Prints "ok", "FAIL ..." or "skip ..." lines.
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
out= on286=
while getopts o:2 opt; do
    case $opt in
    o) out=$OPTARG ;;
    2) on286=1 ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
acro=${W16_ACROREAD_DIR:-$HOME/Downloads/acroread}
if [ ! -f "$acro/ACROREAD.EXE" ]; then
    echo "skip acroread: no Acrobat Reader at $acro (W16_ACROREAD_DIR)"
    exit 0
fi
[ -n "$out" ] || out=$(mktemp -d "${TMPDIR:-/tmp}/acroread.XXXXXX")
mkdir -p "$out"
out=$(cd "$out" && pwd)

# -f options for Reader's files: C:\ACROREAD, its INI in the Windows
# directory WIN (paths without blanks)
files() {
    (cd "$acro" && find . -type f) | while read -r f; do
        f=${f#./}
        case $(printf '%s' "$f" | tr a-z A-Z) in
        ACROREAD.INI) printf ' -f %s=%s/ACROREAD.INI' "$acro/$f" "$1" ;;
        *) printf ' -f %s=ACROREAD/%s' "$acro/$f" "$(printf '%s' "$f" | tr a-z A-Z)" ;;
        esac
    done
}

scr=$root/tests/scripts/input/acroread.txt
# w16check RUN: the checks of a w16 run in $out/acro-RUN (w16's KRNL386 in
# 386 Enhanced mode, or KRNL286 on an 80286); r stays ok when they pass
w16check() {
    w=$out/acro-$1/work/c
    [ "$r" != ok ] || ! grep -q '^w16: exception' "$w/OUT.TXT" 2>/dev/null ||
        r="$1: $(grep -m1 '^w16: exception' "$w/OUT.TXT") ($w/OUT.TXT)"
    [ "$r" != ok ] || { grep -q '^Windows ended' "$out/acro-$1/input.log" 2>/dev/null &&
        grep -q '^w16: back to DOS, code 0000' "$w/OUT.TXT"; } ||
        r="$1: w16 did not end Windows after Reader's box ($out/acro-$1)"
    [ "$r" != ok ] || [ "$(grep -c '^ACROBAT [0-9A-F:]* 2500 ' "$w/W16DBG.LOG" 2>/dev/null)" -ge 2 ] ||
        r="$1: Reader did not end itself on w16 (its runtime's INT 21h 2500h at the start and at the exit not both in $w/W16DBG.LOG)"
}

r=ok
if [ -n "$on286" ]; then
    for s in ref286 286 286em; do
        rm -rf "$out/acro-$s"
        f=true; [ $s != 286em ] || f=false
        if [ $s = ref286 ]; then
            # shellcheck disable=SC2046
            set -- -r -c "WIN /S /B" -i 'WIN.INI:windows:run=C:\ACROREAD\ACROREAD.EXE' $(files WINDOWS)
        else
            # shellcheck disable=SC2046
            set -- -T "$root/build/w16" -c "WIN /S /B" -i w16:int21log=1 \
                -i 'WIN.INI:windows:run=C:\ACROREAD\ACROREAD.EXE' $(files W16)
        fi
        DROPIN_FPU=$f timeout 500 "$root/tests/inputrun.sh" -s -b 150 -t 300 "$scr" "$out/acro-$s" -p 286 "$@" \
            > "$out/acro-$s.txt" 2>&1 &
    done
    wait
    grep -q '^Windows ended' "$out/acro-ref286/input.log" 2>/dev/null ||
        r="Windows 3.1 did not end after Reader's Application Error on an 80286 ($out/acro-ref286)"
    for s in 286 286em; do
        w=$out/acro-$s/work/c
        [ "$r" = ok ] || break
        e=$(grep -m1 '^w16: exception' "$w/OUT.TXT" 2>/dev/null || true)
        [ -z "$e" ] || { r="$s: $e ($w/OUT.TXT)"; break; }
        l=$(grep -m1 '^w16: exception' "$w/W16/W16CRASH.TXT" 2>/dev/null || true)
        case $l in
        "w16: exception 0006 at "*":1806 (ACROBAT:16 "*) ;;
        "") r="$s: no fault in the crash log, though Reader needs a 386 ($w/W16/W16CRASH.TXT)" ;;
        *) r="$s: $l ($w/W16/W16CRASH.TXT)" ;;
        esac
        [ "$r" != ok ] || grep -q "^w16: the program ends after Windows' Application Error box" "$w/W16/W16CRASH.TXT" ||
            r="$s: the crash log does not say the program got the box ($w/W16/W16CRASH.TXT)"
        # the box where 3.1's is, its button too (the tree's own fonts and
        # pointer keep the screens from comparing pixel for pixel)
        if [ "$r" = ok ]; then
            m=$(python3 -I "$root/tests/faultboxcmp.py" --box "$out/acro-ref286/01-atm.png" \
                "$out/acro-$s/01-atm.png" 2>&1) ||
                r="$s: the Application Error box differs from 3.1's: $m ($out/acro-$s/01-atm.png)"
        fi
        [ "$r" != ok ] || { grep -q '^Windows ended' "$out/acro-$s/input.log" 2>/dev/null &&
            grep -q '^w16: back to DOS, code 0000' "$w/OUT.TXT"; } ||
            r="$s: Windows did not go on after Reader's box and end from Program Manager ($out/acro-$s)"
        # (its file opened, [w16] int21log)
        [ "$r" != ok ] || grep -q 'SYSTEM.WIN87EM.DLL"' "$w/W16DBG.LOG" 2>/dev/null ||
            r="$s: WIN87EM was not loaded ($w/W16DBG.LOG)"
    done
    if [ "$r" = ok ]; then echo "ok   acroread: Acrobat Reader 2.0 on an 80286 (Standard mode, with a coprocessor and without one) gets past WIN87EM to its own 386 instruction at 0010:1806 and 3.1's Application Error box there; Windows goes on"
    else echo "FAIL acroread: $r"; exit 1; fi
    exit 0
fi
for s in ref w16; do
    rm -rf "$out/acro-$s"
    if [ $s = ref ]; then
        # shellcheck disable=SC2046
        set -- -r -3 -c "WIN /3 /B" -i 'WIN.INI:windows:run=C:\ACROREAD\ACROREAD.EXE' $(files WINDOWS)
    else
        # shellcheck disable=SC2046
        set -- -T "$root/build/w16" -3 -c "WIN /3 /B" -i w16:int21log=1 \
            -i 'WIN.INI:windows:run=C:\ACROREAD\ACROREAD.EXE' $(files W16)
    fi
    timeout 500 "$root/tests/inputrun.sh" -s -b 150 -t 300 "$scr" "$out/acro-$s" -p 386 "$@" \
        > "$out/acro-$s.txt" 2>&1 &
done
wait

grep -q '^Windows ended' "$out/acro-ref/input.log" 2>/dev/null ||
    r="Windows 3.1 did not end after Reader's box ($out/acro-ref)"
w16check w16
if [ "$r" = ok ]; then echo "ok   acroread: Acrobat Reader 2.0 ends itself after its ATM box, Windows goes on and ends as under 3.1"
else echo "FAIL acroread: $r"; exit 1; fi
