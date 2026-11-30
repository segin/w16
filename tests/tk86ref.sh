#!/bin/sh
# Run TK86 (tests/apps/tk86.c, the second KERNEL audit) on the reference
# Windows 3.1: KRNL386 in Standard and 386 Enhanced mode, and KRNL286 in
# Standard mode (REFRUN_KRNL286=1), with TK86A.EXE beside it
# (tests/refrun.sh). Logs: OUTDIR/TK86-win31-S.log, -3.log, -286.log.
#   usage: tests/tk86ref.sh OUTDIR [MODES]   (MODES: default "S 3 286")
# Then: tools/obsref.py OUTDIR/TK86-win31-S.log OUTDIR/TK86-win31-3.log \
#           | grep -v 'past its limit' > tests/apps/tk86ref.h
#       tools/obsref.py --k286 OUTDIR/TK86-win31-286.log OUTDIR/TK86-win31-S.log \
#           OUTDIR/TK86-win31-3.log | grep -v 'past its limit' > tests/apps/tk86ref286.h
# ("past its limit": DOSBox checks no segment limits, so 3.1's values
# there are not what a processor gives: tk86.c)
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1
d=$root/build/dos
mkdir -p "$out"
REFRUN_FILES="$d/TK86A.EXE"
export REFRUN_FILES
for mode in ${2:-S 3 286}; do
    case $mode in
    286) REFRUN_KRNL286=1 "$root/tests/refrun.sh" "$d/TK86.EXE" /S > "$out/TK86-win31-286.log" 2>&1 || true ;;
    *) "$root/tests/refrun.sh" "$d/TK86.EXE" /$mode > "$out/TK86-win31-$mode.log" 2>&1 || true ;;
    esac
done
