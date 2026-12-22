#!/bin/sh
# w16 Character Map against Windows 3.1's (ARCHITECTURE.md 15.16): each
# SNAP script in tests/scripts/charmap/CM*.txt (tests/apps/snap.c) runs on
# the reference Windows 3.1 with Microsoft's CHARMAP.EXE and with w16's
# (build/dos/CHARMAP.EXE over C:\WINDOWS\CHARMAP.EXE, tests/pifobs.sh).
# Must be the same: the log (every window dump, focus, the clipboard's
# formats and bytes; the registered format's number left out), WIN.INI,
# and every screenshot to the pixel, but for w16's own pictures: the
# TrueType mark in the Font box (and in its list when it is open) and the
# minimized window's icon.
#   usage: tests/charmapcmp.sh OUTDIR [CMn ...]     (default: all)
# Prints one line per scenario; exit code = failures.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1; shift
mkdir -p "$out"
names=${*:-$(cd "$root/tests/scripts/charmap" && ls CM*.txt | sed 's/\.txt$//')}
fails=0
for n in $names; do
    s=$root/tests/scripts/charmap/$n.txt
    d=$out/$n
    rm -rf "$d"
    "$root/tests/pifobs.sh" "$s" "$d/ms" > /dev/null 2>&1 &
    PIFOBS_EXE=$root/build/dos/CHARMAP.EXE PIFOBS_AS=CHARMAP.EXE \
        "$root/tests/pifobs.sh" "$s" "$d/w16" > /dev/null 2>&1
    wait
    r=ok
    for k in ms w16; do
        [ -f "$d/$k/log.txt" ] || { r="no log ($k)"; break; }
        grep -v '^SNAP\|^INFO' "$d/$k/log.txt" |
            sed -e 's/ hinst=[0-9A-F]*//' -e 's/^CLIP C[0-9A-F][0-9A-F][0-9A-F] /CLIP (registered) /' > "$d/$k.log"
    done
    if [ "$r" = ok ] && ! diff "$d/ms.log" "$d/w16.log" > "$d/log.diff"; then
        r="the logs differ ($d/log.diff)"
    fi
    if [ "$r" = ok ] && ! cmp -s "$d/ms/WIN.INI" "$d/w16/WIN.INI"; then
        r="WIN.INI differs ($d)"
    fi
    if [ "$r" = ok ]; then
        for f in "$d"/ms/*.png; do
            b=$(basename "$f")
            [ -f "$d/w16/$b" ] || { r="no $b from w16's"; break; }
            # w16's own pictures: the TrueType mark (the Font box; the
            # open list's left column), the minimized window's icon
            m="rectangle 60,58 92,80 rectangle 20,405 60,445"
            case $b in C2.png) m="$m rectangle 63,79 88,160" ;; esac
            magick "$f" -fill black -draw "$m" "$d/a.png"
            magick "$d/w16/$b" -fill black -draw "$m" "$d/b.png"
            px=$(magick compare -metric AE "$d/a.png" "$d/b.png" "$d/diff-$b" 2>&1 >/dev/null || true)
            px=${px%% *}
            [ "$px" = 0 ] || { r="$b: $px pixels differ ($d/diff-$b)"; break; }
        done
    fi
    if [ "$r" = ok ]; then echo "ok   $n"
    else echo "FAIL $n: $r"; fails=$((fails + 1)); fi
done
exit $fails
