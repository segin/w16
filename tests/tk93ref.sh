#!/bin/sh
# Run TK93 (tests/apps/tk93.c, KERNEL selectors, TDB fields, atoms) on the reference
# Windows 3.1: KRNL386 in Standard and 386 Enhanced mode, and KRNL286 in
# Standard mode (REFRUN_KRNL286=1; tests/refrun.sh). Logs:
# OUTDIR/TK93-win31-S.log, -3.log, -286.log.
#   usage: tests/tk93ref.sh OUTDIR [MODES]   (MODES: default "S 3 286")
# Then: tools/obsref.py OUTDIR/TK93-win31-S.log OUTDIR/TK93-win31-3.log \
#           > tests/apps/tk93ref.h
#       tools/obsref.py --k286 OUTDIR/TK93-win31-286.log OUTDIR/TK93-win31-S.log \
#           OUTDIR/TK93-win31-3.log > tests/apps/tk93ref286.h
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1
d=$root/build/dos
mkdir -p "$out"
for mode in ${2:-S 3 286}; do
    case $mode in
    286) REFRUN_KRNL286=1 "$root/tests/refrun.sh" "$d/TK93.EXE" /S > "$out/TK93-win31-286.log" 2>&1 || true ;;
    *) "$root/tests/refrun.sh" "$d/TK93.EXE" /$mode > "$out/TK93-win31-$mode.log" 2>&1 || true ;;
    esac
done
