#!/bin/sh
# w16's Paintbrush (shell/pbrush) on w16's install tree alone
# (tests/dropin.sh -T): SNAP.EXE as the shell runs
# tests/scripts/pbrush/tree/<SCRIPT>.txt; the screens come back as
# OUTDIR/*.png, SNAP's log as tk.log, and the C:\*.BMP pictures the
# script saves as OUTDIR/*.bmp.
#   usage: tests/pbtree.sh OUTDIR [SCRIPT]   (default: draw)
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tests/pbtree.sh OUTDIR [SCRIPT]} script=${2:-draw}
rm -rf "$out"; mkdir -p "$out"
sed -e 's/\r*$/\r/' "$root/tests/scripts/pbrush/tree/$script.txt" > "$out/SNAP.TXT"
DROPIN_TREEDIR=WINDOWS "$root/tests/dropin.sh" -T "$root/build/w16" -t ${PB_TIME:-240} \
    -o "$out/work" -i 'boot:shell=C:\SNAP.EXE' -i 'WIN.INI:windows:CursorBlinkRate=65000' \
    -i 'w16:watchdog=0' -f "$root/build/dos/SNAP.EXE=SNAP.EXE" -f "$out/SNAP.TXT=SNAP.TXT" \
    > "$out/dropin.txt" 2>&1 || true
c=$out/work/c
[ -f "$c/WINDOWS/TK.LOG" ] && tr -d '\r' < "$c/WINDOWS/TK.LOG" > "$out/tk.log"
for f in "$c"/*.BMP; do
    [ -f "$f" ] || continue
    case $(basename "$f") in
    S*.BMP) magick "$f" "$out/$(basename "$f" .BMP).png" ;;
    *) cp "$f" "$out/$(basename "$f" | tr A-Z a-z)" ;;
    esac
done
rm -rf "$out/work"
exit 0
