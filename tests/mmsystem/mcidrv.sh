#!/bin/sh
# w16's MCI drivers against Windows 3.1's (drivers/mciwave, ...): each
# script in tests/mmsystem/mci/ runs through the MCI probe (MMP's section
# Q) on the reference Windows 3.1 with Microsoft's MMSYSTEM.DLL, once with
# Windows 3.1's driver and once with w16's, both behind the logging driver
# (tests/mmsystem/mcirun.sh shim, MRUN_MCIW16), and the two logs are
# compared by tests/mmsystem/mcmp.py: the MCI answers, what MMSYSTEM sends
# the driver and what the driver writes into the parameter blocks, the
# MM_MCINOTIFY messages. Left out: the driver's own calls of MMSYSTEM and
# the wave and MIDI devices' traffic (how each driver does its work),
# USER's DRV_EXITAPPLICATION (000Ch, which open it reaches depends on when
# a device's task ends) and the logger's lost-record counts.
#   usage: tests/mmsystem/mcidrv.sh [-o OUTDIR] [CASE...]
#   a CASE is DRIVER:SCRIPT (default: MCIWAVE:wave1.txt MCIWAVE:wave2.txt
#   MCISEQ:seq1.txt MCISEQ:seq2.txt MCISEQ:seq3.txt MCISEQ:seq6.txt
#   MCISEQ:seq7.txt; seq5.txt
#   is a longer exploration of the same)
# Exit status 0 when every pair agrees.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=
if [ "${1:-}" = -o ]; then out=$2; shift 2; fi
cases=${*:-MCIWAVE:wave1.txt MCIWAVE:wave2.txt MCISEQ:seq1.txt MCISEQ:seq2.txt MCISEQ:seq3.txt MCISEQ:seq6.txt MCISEQ:seq7.txt}
[ -n "$out" ] || out=$root/build/mcidrv-$(date +%H%M%S)
mkdir -p "$out"
# the sequencer scripts' MIDI files (mkmidi.py), in C:\ for every run
python3 "$root/tests/mmsystem/mci/mkmidi.py" "$out/midi"
MRUN_FILES=
for f in "$out"/midi/*; do MRUN_FILES="$MRUN_FILES $f=$(basename "$f")"; done
export MRUN_FILES
fails=0
for c in $cases; do
    drv=${c%%:*} script=${c#*:} n=$drv-${c#*:}
    n=${n%.txt}
    "$root/tests/mmsystem/mcirun.sh" "$out/$n-ms" ms "$root/tests/mmsystem/mci/$script" shim \
        > "$out/$n-ms.txt" 2>&1 || true
    MRUN_MCIW16=$drv "$root/tests/mmsystem/mcirun.sh" "$out/$n-w16" ms \
        "$root/tests/mmsystem/mci/$script" shim > "$out/$n-w16.txt" 2>&1 || true
    a=$out/$n-ms/mmp.log b=$out/$n-w16/mmp.log
    if [ ! -s "$a" ] || [ ! -s "$b" ]; then
        echo "FAIL $n: no log"; fails=$((fails + 1)); continue
    fi
    if python3 "$root/tests/mmsystem/mcmp.py" \
            --drop '^  (FWD |DCB |MD MDS[WM]|MD lost |MD MDSC[0-9] DriverProc 000C )' \
            "$a" "$b" > "$out/cmp-$n.txt" 2>&1; then
        echo "ok   $n: $(tail -n 1 "$out/cmp-$n.txt")"
    else
        echo "FAIL $n: $(grep -m1 FAIL "$out/cmp-$n.txt") ($out/cmp-$n.txt)"; fails=$((fails + 1))
    fi
done
exit $fails
