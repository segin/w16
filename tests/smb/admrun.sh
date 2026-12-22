#!/bin/sh
# Windows for Workgroups 3.11's own tools administering its file server
# (File Manager, Net Watcher, Control Panel, Print Manager, WinMeter), with
# the probe VxD VXN.386 logging what reaches the server: a SNAP script of
# tests/scripts/smb run in the reference WfW under QEMU (smbrun.sh).
#   usage: tests/smb/admrun.sh OUTDIR ADMn [SCENARIO]
# ADM1 the tools' windows, ADM2 the dialogs, ADM3 shares, sessions, files,
# ADM4 and ADM5 priority and event log, ADM6 a shared printer (w16's
# PSCRIPT.DRV). SCENARIO: what smbprobe.py does meanwhile (hold; for ADM6
# print). OUTDIR gets the screens (*.png), TK.LOG, smb.txt and
# run/com1.txt, to be read with vxnread.py. The reference stops during
# start-up now and then, with or without the probe: tried three times.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 name=$2 scen=${3:-}
mkdir -p "$out"; out=$(cd "$out" && pwd)
secs=100 files=
case $name in
    ADM3) secs=170 ;;
    ADM5) secs=130 ;;
    ADM6) scen=${scen:-print} files="$root/build/dos/PSCRIPT.DRV=WINDOWS/SYSTEM/PSCRIPT.DRV"
          export OWNRUN_WININI="windows:device=W16PS,pscript,LPT1: devices:W16PS=pscript,LPT1: PrinterPorts:W16PS=pscript,LPT1:,15,45" ;;
esac
make -s -C "$root" build/dos/SNAP.EXE build/dos/VXN.386 ${files:+build/dos/PSCRIPT.DRV} > /dev/null
s=$(mktemp -d); trap 'rm -rf "$s"' EXIT
cp "$root/tests/scripts/smb/$name.txt" "$s/SNAP.TXT"
export MTOOLS_SKIP_CHECK=1
for try in 1 2 3; do
    SMBRUN_PROBE=1 SMBRUN_FILES="$s/SNAP.TXT $files" SMBRUN_PROG=$root/build/dos/SNAP.EXE \
        SMBRUN_SECS=${ADMRUN_SECS:-$secs} "$root/tests/smb/smbrun.sh" "$out" "${scen:-hold}"
    img=$out/run/hdd.img@@32256
    mcopy -n -i "$img" ::TK.LOG "$out/" 2>/dev/null && break
    echo "admrun: Windows did not start (try $try)"
done
[ -f "$out/TK.LOG" ] || exit 1
mcopy -n -i "$img" '::*.BMP' "$out/"
for f in "$out"/*.BMP; do magick "$f" "${f%.BMP}.png"; rm "$f"; done
rm -f "$out/run/hdd.img"; rm -rf "$out/run/tree"
grep -c 'VXN pm .* in ' "$out/run/com1.txt" | sed "s/\$/ calls of the server's API ($name)/"
