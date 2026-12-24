#!/bin/sh
# w16's virtual COM port device (VCD) against Windows 3.1's: scenarios of
# tests/scripts/vcd under Microsoft's WIN386 and under w16's
# (tests/vcdprobe.sh), the logs compared (ARCHITECTURE.md 12.34).
#   usage: tests/vcdcmp.sh [-o DIR] [-j N] [-k FILE] [SCENARIO...]
#     -o DIR   the output (default build/vcdcmp): SCENARIO.ms, .w16 (the
#              logs as compared), .diff, and the runs
#     -j N     runs at once (default 4)      -k FILE  ignored (a file the
#              boot test's reference cache depends on)
# Default: every scenario but those whose first line says "not compared".
# VCDCMP_REF=DIR: Microsoft's logs are kept there and used again.
# VCDPROBE_WIN386, VCDPROBE_FILES: as vcdprobe.sh takes them. A line per
# scenario; exit status: how many differ.
set -u
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
o=$root/build/vcdcmp jobs=4
while getopts o:j:k: opt; do
    case $opt in
    o) o=$OPTARG ;; j) jobs=$OPTARG ;; k) ;;
    *) sed -n '2,/^set -u/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
mkdir -p "$o"; o=$(cd "$o" && pwd)
ref=${VCDCMP_REF:-$o}; mkdir -p "$ref"; ref=$(cd "$ref" && pwd)
if [ $# = 0 ]; then
    for f in "$root"/tests/scripts/vcd/*.txt; do
        head -1 "$f" | grep -q 'not compared' || set -- "$@" "$(basename "$f" .txt)"
    done
fi
# What may differ: the devices' own IRQs (12, 13, 0, 1: other devices), of
# an IRQ's status everything but "physically masked" (bit 4), the probe's
# address of a handler, what is only the emulator's timing, w16's name; the
# order of two VMs' lines (each VM's are put together); the IRQ taken for a
# bimodal handler (inside w16's VPICD, not through its service)
same() {
    grep -a '^VXA\|^peer' "$1" | sed -E '/VPICD_Virtualize_IRQ: irq [CD0] /,+1d; /VXA b[ahqu]( |$)/d; /^VXA callback/d
        /VCD_Get_Version/d; /^peer2? >/d; /VPICD_Virtualize_IRQ out/d
        /virt no eoi no mask no iret no/d
        s/(status )[0-9A-F]*([4567CDEF]) /\1masked /; s/(status )[0-9A-F]+ /\1open /
        s/VPICD API (in|out) .*/VPICD API \1/; /^VXA   es:/d
        s/(VCD API (in |out)) eax .*cf/\1 cf/; s/(api [^>]*> [0-9A-F]{4} )[0-9A-F]{4} [0-9A-F]{4}( [0-9A-F]{4} cf 0)/\1- -\2/
        s/( text )[0-9A-F]+/\1-/; s/ out 00[0-9A-F]{2}$/ out -/' |
    awk '/^VXA vm/ { k = $2 } !/^VXA vm/ { k = /^peer/ ? "z" : /VPICD_Virtualize/ ? "1" : /(Create|Destroy)_VM|System_Exit/ ? "2" $0 : "0"; gsub(/ /, "_", k) } { print k, NR, $0 }' | sort -s -k1,1 | cut -d" " -f3-
}
{
    for s; do
        [ -s "$ref/$s.ms" ] || echo "ms $s"
        echo "w16 $s"
    done
} | xargs -P "$jobs" -L 1 sh -c '"$0/tests/vcdprobe.sh" -o "$1/run-$2-$3" $2 "$3" > "$1/$3.$2.txt" 2>&1' "$root" "$o"
fails=0
for s; do
    # (Windows 3.1 itself stops now and then: its run made again)
    for try in 1 2; do
        [ ! -s "$ref/$s.ms" ] && ! grep -q 'vm1 end' "$o/$s.ms.txt" || break
        "$root/tests/vcdprobe.sh" -o "$o/run-ms-$s" ms "$s" > "$o/$s.ms.txt" 2>&1
    done
    [ -s "$ref/$s.ms" ] || ! grep -q 'vm1 end' "$o/$s.ms.txt" || same "$o/$s.ms.txt" > "$ref/$s.ms"
    same "$o/$s.w16.txt" > "$o/$s.w16"
    if [ ! -s "$ref/$s.ms" ]; then echo "FAIL $s: Windows 3.1's run did not end"
    elif grep -q 'bad script\|flag never set' "$ref/$s.ms"; then echo "FAIL $s: its script did not run"
    elif diff "$ref/$s.ms" "$o/$s.w16" > "$o/$s.diff"; then echo "ok   $s: $(wc -l < "$o/$s.w16") lines"; continue
    else echo "FAIL $s: $(grep -c '^[<>]' "$o/$s.diff") lines differ ($o/$s.diff)"
    fi
    fails=$((fails + 1))
done
exit $fails
