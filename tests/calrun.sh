#!/bin/sh
# Calendar's scenarios (tests/scripts/input/calendar*.txt) against Windows
# 3.1's, on QEMU with KVM (tests/qinputrun.sh): each run with Microsoft's
# Calendar and with w16's (build/dos/CALENDAR.EXE over WINDOWS\CALENDAR.EXE)
# in the reference Windows 3.1, every shot compared pixel for pixel;
# calendar-save's C:\T1.CAL compared byte for byte, and Microsoft's then
# opened by calendar-open in both. calendar-print: tests/calprintrun.sh.
#   usage: tests/calrun.sh OUTDIR [SCENARIO...]
#     SCENARIO  calendar, calendar-dlgs, calendar-save, calendar-open,
#               calendar-alarm (default: all of them, in that order)
# Exit status 0 when everything is Windows 3.1's.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tests/calrun.sh OUTDIR [SCENARIO...]}
shift
[ $# -gt 0 ] || set -- calendar calendar-dlgs calendar-save calendar-open calendar-alarm
mkdir -p "$out"
out=$(cd "$out" && pwd)
make -C "$root" build/dos/CALENDAR.EXE >/dev/null
bad=0
for sc in "$@"; do
    script=$root/tests/scripts/input/$sc.txt
    [ -f "$script" ] || { echo "no $script" >&2; exit 2; }
    mkdir -p "$out/$sc"
    for who in ms w16; do
        set --
        [ $who = ms ] || set -- -f "$root/build/dos/CALENDAR.EXE=WINDOWS/CALENDAR.EXE"
        if [ "$sc" = calendar-open ]; then
            [ -f "$out/calendar-save/ms/work/c/T1.CAL" ] || {
                echo "FAIL $sc: no T1.CAL of Microsoft's (run calendar-save first)"; bad=1; continue 2; }
            set -- "$@" -f "$out/calendar-save/ms/work/c/T1.CAL=T1.CAL"
        fi
        # (the caret's blink as slow as it goes: a shot sees it on in both,
        # never in its two phases)
        "$root/tests/qinputrun.sh" -s -t 240 "$script" "$out/$sc/$who" -r "$@" \
            -i "WIN.INI:windows:CursorBlinkRate=65535" \
            > "$out/$sc/$who.txt" 2>&1 || true
    done
    # the shots
    n=0
    for a in "$out/$sc/ms"/*.png; do
        [ -f "$a" ] || continue
        b=$out/$sc/w16/$(basename "$a")
        n=$((n + 1))
        if [ ! -f "$b" ]; then
            echo "FAIL $sc $(basename "$a" .png): no w16 shot"; bad=1; continue
        fi
        d=$(compare -metric AE "$a" "$b" "$out/$sc/diff-$(basename "$a")" 2>&1 || true)
        if [ "${d%% *}" = 0 ]; then
            rm -f "$out/$sc/diff-$(basename "$a")"
        else
            echo "FAIL $sc $(basename "$a" .png): ${d%% *} pixels differ"; bad=1
        fi
    done
    [ $n -gt 0 ] || { echo "FAIL $sc: no shots"; bad=1; }
    if [ "$sc" = calendar-save ]; then
        # (the descriptors' block past the last descriptor is never written,
        # by either Calendar: it holds what the disk held, under MS-DOS on
        # a hard disk not zeros, so it is left out of the comparison)
        if python3 -I - "$out/$sc/ms/work/c/T1.CAL" "$out/$sc/w16/work/c/T1.CAL" <<'PY'
import sys
a, b = (bytearray(open(f, 'rb').read()) for f in sys.argv[1:3])
for d in (a, b):
    if len(d) >= 10:
        n = d[8] | d[9] << 8
        end = 0x40 + n * 12
        for i in range(end, min(len(d), (end + 63) // 64 * 64)):
            d[i] = 0
sys.exit(0 if a == b else 1)
PY
        then
            echo "ok   $sc T1.CAL as Windows 3.1's"
        else
            echo "FAIL $sc T1.CAL differs"; bad=1
        fi
    fi
    echo "     $sc: $n shots compared"
done
exit $bad
