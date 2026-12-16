#!/bin/sh
# Calendar's printing against Windows 3.1's: Generic / Text Only on FILE:
# (TTY.DRV from .tools/ref/w386/src) installed in the scratch Windows 3.1
# on QEMU with KVM (tests/qinputrun.sh),
# tests/scripts/input/calendar-print.txt run with Microsoft's Calendar and
# with w16's, the two C:\PRINT.TXT compared.
#   usage: tests/calprintrun.sh OUTDIR
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tests/calprintrun.sh OUTDIR}
mkdir -p "$out"
out=$(cd "$out" && pwd)
tty=$root/.tools/ref/win31/expanded/TTY.DRV  # (tools/szdd.py .tools/ref/win31/src/TTY.DR_)
[ -f "$tty" ] || { echo "no $tty" >&2; exit 2; }
make -C "$root" build/dos/CALENDAR.EXE >/dev/null
for who in ms w16; do
    rm -rf "$out/$who"
    set -- -r -f "$tty=WINDOWS/SYSTEM/TTY.DRV" \
        -i "WIN.INI:windows:device=Generic / Text Only,TTY,FILE:" \
        -i "WIN.INI:devices:Generic / Text Only=TTY,FILE:" \
        -i "WIN.INI:PrinterPorts:Generic / Text Only=TTY,FILE:,15,45"
    [ $who = ms ] || set -- "$@" -f "$root/build/dos/CALENDAR.EXE=WINDOWS/CALENDAR.EXE"
    "$root/tests/qinputrun.sh" -s -t 150 "$root/tests/scripts/input/calendar-print.txt" "$out/$who" "$@" \
        > "$out/$who.txt" 2>&1 || true
    cp "$out/$who/work/c/PRINT.TXT" "$out/$who.prn" 2>/dev/null || echo "$who: no PRINT.TXT"
done
if cmp -s "$out/ms.prn" "$out/w16.prn"; then echo "ok   PRINT.TXT as Windows 3.1's"; else echo "FAIL PRINT.TXT differs"; exit 1; fi
