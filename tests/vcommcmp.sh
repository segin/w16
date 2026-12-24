#!/bin/sh
# w16's VCOMM.386, SERIAL.386 and LPT.386 against Windows for Workgroups
# 3.11's (ARCHITECTURE.md 12.35): scenarios of tests/scripts/vcomm in WfW
# 3.11 (its own WIN386 and COMM.DRV; tests/vcdprobe.sh, the probe VxD
# VXO.386) with Microsoft's three, with w16's in the place of one of them
# at a time, and with all of w16's; the logs compared.
#   usage: tests/vcommcmp.sh [-o DIR] [-j N] [-s SETS] [-k FILE] [SCENARIO...]
#     -o DIR   the output (default build/vcommcmp): SCENARIO.ms, .SET (the
#              logs as compared), .SET.diff, and the runs
#     -j N     runs at once (default 4)      -k FILE  ignored (a file the
#              boot test's reference cache depends on)
#     -s SETS  which of w16's are in, a word each of the letters v (VCOMM),
#              s (SERIAL), l (LPT) (default "v s l vsl"); a set without a
#              part in the scenario (lpt: v and l; else v and s) is left
#              out; x: a wrong SERIAL (LPT's file), which must differ
# VCDCMP_REF=DIR: Microsoft's logs are kept there and used again. A line
# per comparison; exit status: how many differ.
set -u
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
o=$root/build/vcommcmp jobs=4 sets="v s l vsl"
while getopts o:j:s:k: opt; do
    case $opt in
    o) o=$OPTARG ;; j) jobs=$OPTARG ;; s) sets=$OPTARG ;; k) ;;
    *) sed -n '2,/^set -u/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
mkdir -p "$o"; o=$(cd "$o" && pwd)
ref=${VCDCMP_REF:-$o}; mkdir -p "$ref"; ref=$(cd "$ref" && pwd)
if [ $# = 0 ]; then
    for f in "$root"/tests/scripts/vcomm/*.txt; do
        head -1 "$f" | grep -q 'not compared' || set -- "$@" "$(basename "$f" .txt)"
    done
fi
cat > "$o/run.sh" <<EOF
f=
case \$1 in *v*) f="\$f $root/build/win386/VCOMM.386=WINDOWS/SYSTEM/VCOMM.386" ;; esac
case \$1 in *l*) f="\$f $root/build/win386/LPT.386=WINDOWS/SYSTEM/LPT.386" ;; esac
case \$1 in *s) [ \$1 = ms ] || f="\$f $root/build/win386/SERIAL.386=WINDOWS/SYSTEM/SERIAL.386" ;; *sl) f="\$f $root/build/win386/SERIAL.386=WINDOWS/SYSTEM/SERIAL.386" ;; esac
[ \$1 != x ] || f="\$f $root/build/win386/LPT.386=WINDOWS/SYSTEM/SERIAL.386"
for t in 1 2; do        # (a run that stops: made once more)
    VCDPROBE_FILES="\$f" "$root/tests/vcdprobe.sh" -o "$o/run-\$1-\$2" wfw "$root/tests/scripts/vcomm/\$2.txt" > "$o/\$2.\$1.txt" 2>&1
    ! grep -q 'vm1 end' "$o/\$2.\$1.txt" || break
done
EOF
# the sets that have a part in scenario $1
of() {
    for x in $sets; do
        case $1:$x in lpt:s | lpt*:s) ;; lpt*) echo "$x" ;; *:l) ;; *) echo "$x" ;; esac
    done
}
# What may differ: WfW's own devices' lines, times
same() {
    grep -a '^VXA\|^peer\|^lpt1' "$1" | sed -E '/VPICD_Virtualize_IRQ/d; /VCD_Get_Focus|VCD_Get_Version|^VXA irq/d
        /^peer2? >/d; s/( text )[0-9A-F]+/\1-/; s/(VCD svc . in: .*) edx .*/\1/'
}
{
    for s; do
        [ -s "$ref/$s.ms" ] || echo "ms $s"
        for x in $(of "$s"); do echo "$x $s"; done
    done
} | xargs -P "$jobs" -L 1 sh "$o/run.sh"
fails=0
for s; do
    [ -s "$ref/$s.ms" ] || ! grep -q 'vm1 end' "$o/$s.ms.txt" || same "$o/$s.ms.txt" > "$ref/$s.ms"
    for x in $(of "$s"); do
        same "$o/$s.$x.txt" > "$o/$s.$x"
        if [ ! -s "$ref/$s.ms" ]; then echo "FAIL $s: WfW's own run did not end"
        elif grep -q 'bad script\|flag never set' "$ref/$s.ms"; then echo "FAIL $s: its script did not run"
        elif diff "$ref/$s.ms" "$o/$s.$x" > "$o/$s.$x.diff"; then echo "ok   $s $x: $(wc -l < "$o/$s.$x") lines"; continue
        else echo "FAIL $s $x: $(grep -c '^[<>]' "$o/$s.$x.diff") lines differ ($o/$s.$x.diff)"
        fi
        fails=$((fails + 1))
    done
done
exit $fails
