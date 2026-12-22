#!/bin/sh
# w16's Write prints Windows 3.1's README.WRI with w16's PostScript
# driver (drivers/pscript), on w16's install tree alone (tests/dropin.sh
# -T): WIN.INI's printer is "PostScript Printer" (PSCRIPT) on the file
# C:\README.PS, Print Manager off (WRPS_SPOOLER=yes: on, the same
# PostScript through w16's Print Manager); SNAP.EXE as the shell runs
# tests/scripts/write/tree/psprint.txt. The PostScript comes back as
# OUTDIR/README.PS, the screens as OUTDIR/P*.png, SNAP's log as tk.log;
# with ps2pdf on the host, OUTDIR/README.pdf as well.
#   usage: tests/wrpstree.sh OUTDIR [286|386]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tests/wrpstree.sh OUTDIR [286|386]} k=${2:-286}
ref=$root/.tools/ref/win31/cdrive/WINDOWS
rm -rf "$out"; mkdir -p "$out"
sed -e 's/\r*$/\r/' "$root/tests/scripts/write/tree/psprint.txt" > "$out/SNAP.TXT"
set -- -f "$root/build/dos/SNAP.EXE=SNAP.EXE" -f "$out/SNAP.TXT=SNAP.TXT" \
    -f "$ref/README.WRI=WINDOWS/README.WRI"
[ "$k" = 386 ] && set -- "$@" -3
DROPIN_TREEDIR=WINDOWS "$root/tests/dropin.sh" -T "$root/build/w16" -t ${WRPS_TIME:-7300} \
    -o "$out/work" -i 'boot:shell=C:\SNAP.EXE' -i 'WIN.INI:windows:CursorBlinkRate=65000' \
    -i 'WIN.INI:windows:device=PostScript Printer,PSCRIPT,C:\README.PS' \
    -i "WIN.INI:windows:Spooler=${WRPS_SPOOLER:-no}" \
    -i 'WIN.INI:devices:PostScript Printer=PSCRIPT,C:\README.PS' \
    -i 'WIN.INI:PrinterPorts:PostScript Printer=PSCRIPT,C:\README.PS,15,45' \
    -i 'w16:watchdog=0' "$@" > "$out/dropin.txt" 2>&1 || true
c=$out/work/c
[ -f "$c/WINDOWS/TK.LOG" ] && tr -d '\r' < "$c/WINDOWS/TK.LOG" > "$out/tk.log"
for f in "$c"/*.BMP; do [ -f "$f" ] && magick "$f" "$out/$(basename "$f" .BMP).png"; done
[ -f "$c/README.PS" ] || { echo "wrpstree: no C:\\README.PS (see $out)"; exit 1; }
cp "$c/README.PS" "$out/README.PS"
rm -rf "$out/work"
echo "wrpstree: README.PS $(wc -c < "$out/README.PS") bytes, $(grep -c '^%%Page:' "$out/README.PS") pages"
command -v ps2pdf >/dev/null && ps2pdf "$out/README.PS" "$out/README.pdf"
exit 0
