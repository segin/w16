#!/bin/sh
# w16 Print Manager against Windows 3.1's (ARCHITECTURE.md 15.18): each
# SNAP script in tests/scripts/printman/PM*.txt (tests/apps/snap.c) runs on
# the reference Windows 3.1 with Microsoft's PRINTMAN.EXE and with w16's
# (build/dos/PRINTMAN.EXE over C:\WINDOWS\PRINTMAN.EXE, tests/pifobs.sh).
# The jobs come from PRJ.EXE (tests/apps/prj.c), through GDI's spooler.
# Must be the same: SNAP's log (every window dump, the menus, the focus),
# WIN.INI, what the spooler's functions returned (CMP.LOG), what was
# printed (OUT*.PRN), and every screenshot to the pixel but for w16's own
# pictures (the marks before a paused or printing queue and its first job,
# the icon), the time a job came, the free memory and resources in
# About (w16's GDI takes less of its heap).
#   usage: tests/printmancmp.sh OUTDIR [PMn ...]     (default: all)
# w16's side has w16's GDI (the spooler) as well; PRINTMANCMP_GDI=ms:
# Microsoft's under both.
# Prints one line per scenario; exit code = failures.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1; shift
mkdir -p "$out"
names=${*:-$(cd "$root/tests/scripts/printman" && ls PM*.txt | sed 's/\.txt$//')}
gdi=$root/build/dos/GDI.EXE=WINDOWS/SYSTEM/GDI.EXE
[ "${PRINTMANCMP_GDI:-}" != ms ] || gdi=
export PIFOBS_TIMEOUT="${PIFOBS_TIMEOUT:-100}"     # (scenarios that leave a job waiting never end Windows)
fails=0
for n in $names; do
    s=$root/tests/scripts/printman/$n.txt
    d=$out/$n
    rm -rf "$d"
    "$root/tests/pifobs.sh" "$s" "$d/ms" > /dev/null 2>&1 &
    # shellcheck disable=SC2086
    PIFOBS_EXE=$root/build/dos/PRINTMAN.EXE PIFOBS_AS=PRINTMAN.EXE \
        "$root/tests/pifobs.sh" "$s" "$d/w16" $gdi > /dev/null 2>&1
    wait
    r=ok
    for k in ms w16; do
        [ -f "$d/$k/log.txt" ] || { r="no log ($k)"; break; }
        grep -a '^WIN \|^MENU\|^INFO\|^FOCUS' "$d/$k/log.txt" |
            sed -e 's/ \(hinst\|icon\|cursor\)=[0-9A-F]*//g' -e 's/"[0-9,]* KB Free"/(memory)/' \
                -e 's/"[0-9]*% Free"/(resources)/' > "$d/$k.log"
        [ -s "$d/$k.log" ] || r="an empty log ($k)"
    done
    if [ "$r" = ok ] && ! diff "$d/ms.log" "$d/w16.log" > "$d/log.diff"; then
        r="the logs differ ($d/log.diff)"
    fi
    for f in WIN.INI CMP.LOG OUT1.PRN OUT2.PRN; do
        [ "$r" = ok ] || break
        [ -f "$d/ms/$f" ] || [ -f "$d/w16/$f" ] || continue
        cmp -s "$d/ms/$f" "$d/w16/$f" || r="$f differs ($d)"
    done
    if [ "$r" = ok ]; then
        for f in "$d"/ms/*.png; do
            [ -f "$f" ] || break
            b=$(basename "$f")
            [ -f "$d/w16/$b" ] || { r="no $b from w16's"; break; }
            # the queues' marks; the first job's; the time and date
            m="rectangle 5,70 21,400 rectangle 28,87 44,102 rectangle 372,70 500,400"
            case $n in
            PM1) m= ;;
            PM3) m= ;;
            PM5) m="rectangle 22,409 56,443" ;;
            PM8) m="rectangle 5,70 21,225 rectangle 28,150 44,167 rectangle 372,70 500,170 rectangle 100,250 300,450" ;;
            PM9) m="$m rectangle 100,250 300,450" ;;
            esac
            case $b in A6.png) m="rectangle 50,76 92,118 rectangle 240,280 380,322" ;; esac
            magick "$f" -fill black ${m:+-draw "$m"} "$d/a.png"
            magick "$d/w16/$b" -fill black ${m:+-draw "$m"} "$d/b.png"
            px=$(magick compare -metric AE "$d/a.png" "$d/b.png" "$d/diff-$b" 2>&1 >/dev/null || true)
            px=${px%% *}
            [ "$px" = 0 ] || { r="$b: $px pixels differ ($d/diff-$b)"; break; }
        done
    fi
    if [ "$r" = ok ]; then echo "ok   $n"
    else echo "FAIL $n: $r"; fails=$((fails + 1)); fi
done
exit $fails
