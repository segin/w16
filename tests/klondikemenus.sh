#!/bin/sh
# w16 Klondike's menus and Select Card Back dialog against Windows 3.1's
# Solitaire (ARCHITECTURE.md 15.15): the same SNAP script
# (tests/scripts/klondike/menus-*.txt) on the reference 3.1 with SOL.EXE
# and with w16's KLONDIKE.EXE and CARDS.DLL; the menus (dumpmenu) and the
# dialog's INFO lines (its client size, each control's class, ID, style,
# place and size) must be the same, the program's name and the window
# handles aside.
#   usage: tests/klondikemenus.sh OUTDIR
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1
mkdir -p "$out"
rm -rf "$out/sol" "$out/kl"
"$root/tests/pifobs.sh" "$root/tests/scripts/klondike/menus-sol.txt" "$out/sol" > /dev/null 2>&1 || true
"$root/tests/pifobs.sh" "$root/tests/scripts/klondike/menus-kl.txt" "$out/kl" \
    "$root/build/dos/KLONDIKE.EXE" "$root/build/dos/CARDS.DLL" > /dev/null 2>&1 || true
for k in sol kl; do
    [ -f "$out/$k/log.txt" ] || { echo "klondikemenus: no log from $k ($out/$k)"; exit 1; }
    grep '^MENU\|^INFO\|^SNAP info' "$out/$k/log.txt" |
        sed -e 's/About Solitaire/About Klondike/' -e 's/ hinst=[0-9A-F]*//' \
            -e 's/ icon=[0-9A-F]*//' -e 's/ cursor=[0-9A-F]*//' -e 's/ brush=[0-9A-F]*//' \
            -e '/^INFO class="Solitaire"/d' -e '/^INFO class="w16Klondike"/d' \
            -e 's/ clientx=[0-9-]* clienty=[0-9-]*//' > "$out/$k.txt"
done
if diff -u "$out/sol.txt" "$out/kl.txt" > "$out/diff.txt"; then
    echo "klondikemenus: as Solitaire's ($(wc -l < "$out/sol.txt") lines)"
else
    echo "klondikemenus: differs ($out/diff.txt)"
    cat "$out/diff.txt"
    exit 1
fi
