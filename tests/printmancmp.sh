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
# PE*.txt: ports and what goes wrong with them (LPTSIM.COM, tests/apps/
# lptsim.asm; what goes out of LPT1 and COM1 must be the same too); PE9,
# w16's other printer drivers, has Microsoft's GDI on both sides.
# PN*.txt are the same with a network driver that has no network
# (NETT.DRV, tests/drv/nett.c; what it answers in tests/scripts/printman/
# net.ini); there the calls it got must be the same too (NET.LOG, without
# the questions that only read, which 3.1 asks more often), and w16's side
# has w16's MAIN.CPL (Network Connections) as well.
#   usage: tests/printmancmp.sh OUTDIR [PMn|PNn|PEn ...] (default: PM*)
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
calls='^---\|^\(Open\|Close\|Abort\|Hold\|Release\|Cancel\)Job\|^CloseJob\|^\(Unw\|W\)atchQueue\|Dialog\|^\(Add\|Cancel\)Conn'
fails=0
for n in $names; do
    s=$root/tests/scripts/printman/$n.txt
    d=$out/$n
    rm -rf "$d"
    "$root/tests/pifobs.sh" "$s" "$d/ms" > /dev/null 2>&1 &
    more=
    case $n in PE9) gdi= ;; esac
    case $n in PN*)
        more="$root/build/dos/MAIN.CPL=WINDOWS/SYSTEM/MAIN.CPL" ;;
    esac
    # shellcheck disable=SC2086
    PIFOBS_EXE=$root/build/dos/PRINTMAN.EXE PIFOBS_AS=PRINTMAN.EXE \
        "$root/tests/pifobs.sh" "$s" "$d/w16" $gdi $more > /dev/null 2>&1
    wait
    r=ok
    for k in ms w16; do
        [ -f "$d/$k/log.txt" ] || { r="no log ($k)"; break; }
        grep -a '^WIN \|^MENU\|^INFO\|^FOCUS' "$d/$k/log.txt" |
            sed -e 's/ \(hinst\|icon\|cursor\)=[0-9A-F]*//g' -e 's/"[0-9,]* KB Free"/(memory)/' \
                -e 's/"[0-9]*% Free"/(resources)/' > "$d/$k.log"
        [ -s "$d/$k.log" ] || r="an empty log ($k)"
        [ ! -f "$d/$k/NET.LOG" ] || tr -d '\r' < "$d/$k/NET.LOG" |
            LC_ALL=C sed -e 's/^CloseJob(.*/CloseJob/' | grep -a "$calls" > "$d/$k.net" || true
    done
    if [ "$r" = ok ] && ! diff "$d/ms.log" "$d/w16.log" > "$d/log.diff"; then
        r="the logs differ ($d/log.diff)"
    fi
    if [ "$r" = ok ] && [ -f "$d/ms.net" ] && ! diff "$d/ms.net" "$d/w16.net" > "$d/net.diff"; then
        r="the network driver was asked other things ($d/net.diff)"
    fi
    for f in WIN.INI CMP.LOG OUT1.PRN OUT2.PRN LPT1.OUT COM1.OUT NET1.PRN NET2.PRN CONTROL.INI; do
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
            PEA) m="rectangle 5,70 21,400 rectangle 28,70 44,400 rectangle 270,70 500,400" ;;  # (three figures of how much)
            PE*) m="rectangle 5,70 21,400 rectangle 28,70 44,400 rectangle 290,70 500,400" ;;  # (and how much is printed)
            PM9) m="$m rectangle 100,250 300,450" ;;
            PN3|PN8|PN9|PNA) m="rectangle 5,70 21,400 rectangle 28,70 44,400 rectangle 372,70 500,400" ;;
            PN*) m="rectangle 5,70 21,400 rectangle 28,70 44,400" ;;
            esac
            case $n$b in PM1A6.png) m="rectangle 50,76 92,118 rectangle 240,280 380,322" ;; esac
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
