#!/bin/sh
# fastdisk.sh - 32-bit disk access (WDCTRL, INT13, BLOCKDEV) on QEMU's PC:
# TK103 (tests/apps/tk103.c: INT 13h for drive 80h through DOS, reads,
# a verify, a write of a sector's own bytes, geometry, status, refused
# functions) under Windows 3.1 and under w16, each with [386Enh]
# 32BitDiskAccess=on, device=*int13, device=*wdctrl and WDCtrlDrive0=on
# (QEMU's SeaBIOS reads by LBA, so WDCTRL's own checks refuse its disk at
# phase 7 on both: the setting takes the disk unchecked). Every disk is a
# fresh image of tests/qemu.sh's, thrown away after.
#   usage: tests/fastdisk.sh [-o OUTDIR]
# Checks: the two logs the same (the ~ lines, which depend on the disk's
# own contents, aside); w16's disk afterwards passes fsck.fat (when
# installed). Prints "ok" or "FAIL ..." lines; exit status the failures.
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
out=
while getopts o: opt; do
    case $opt in
    o) out=$OPTARG ;;
    *) exit 2 ;;
    esac
done
[ -n "$out" ] || out=$(mktemp -d "${TMPDIR:-/tmp}/w16-fastdisk.XXXXXX")
mkdir -p "$out"
make -s -C "$root" build/dos/TK103.EXE install-tree >/dev/null
ini="386Enh:32BitDiskAccess=on 386Enh:+device=*int13 386Enh:+device=*wdctrl 386Enh:WDCtrlDrive0=on"
QEMU_INI=$ini QEMU_KEEP=$out/ref "$root/tests/qemu.sh" "$root/build/dos/TK103.EXE" > "$out/ref.txt" 2>&1 || true
QEMU_INI=$ini QEMU_KEEP=$out/w16 QEMU_TREE=$root/build/w16 "$root/tests/qemu.sh" "$root/build/dos/TK103.EXE" > "$out/w16.txt" 2>&1 || true
fails=0
for s in ref w16; do
    tr -d '\r' < "$out/$s.txt" | grep -E '^(OBS [^~]|TK103|WINEXIT)' > "$out/$s.log" || true
done
if ! grep -q '^TK103 done' "$out/ref.log"; then
    echo "FAIL fastdisk: Windows 3.1's run did not finish ($out/ref.txt)"; fails=$((fails + 1))
elif diff "$out/ref.log" "$out/w16.log" > "$out/diff.txt"; then
    echo "ok fastdisk: TK103 as Windows 3.1's"
else
    echo "FAIL fastdisk: TK103 differs from Windows 3.1's ($out/diff.txt)"; fails=$((fails + 1))
fi
if command -v fsck.fat >/dev/null && [ -f "$out/w16/hdd.img" ]; then
    dd if="$out/w16/hdd.img" of="$out/part.img" bs=512 skip=63 status=none
    if fsck.fat -n "$out/part.img" > "$out/fsck.txt" 2>&1; then
        echo "ok fastdisk: w16's disk is sound"
    else
        echo "FAIL fastdisk: w16's disk has errors ($out/fsck.txt)"; fails=$((fails + 1))
    fi
    rm -f "$out/part.img"
fi
exit $fails
