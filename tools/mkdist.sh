#!/bin/sh
# mkdist.sh - w16 packed for others (make dist), named by VERSION and
# commit as the releases are: OUTDIR/w16-V-COMMIT.zip, the install tree
# (build/w16) as W16\ with the licence beside it; OUTDIR/w16-V-COMMIT-qemu.img,
# a bootable hard disk with the same tree in C:\W16, and -qemu.zip, that
# disk zipped with assets/dist/README.TXT. "-dirty": files not committed went in.
# For a snapshot (tools/mksnapshot.sh): W16_DISTNAME, the files' name, and
# W16_DISTNET=1, TCP/IP: set up on the disk, in NETWORK\ in the zip.
#   usage: tools/mkdist.sh OUTDIR
# The disk: tools/mkhdd.py's (256 MB, one FAT16 partition), MS-DOS 4.00
# built from Microsoft's MIT-licensed source (make msdos), HimemX as the
# XMS driver ($W16_HIMEMX, default .tools/himemx/HIMEMX.EXE: free software,
# not in this repository; assets/dist/HIMEMX.TXT, its notice, licence and
# source, goes with it), WIN from
# AUTOEXEC.BAT. Without them the zip alone is made.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tools/mkdist.sh OUTDIR}
mkdir -p "$out"
out=$(cd "$out" && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
name=${W16_DISTNAME:-}
[ -n "$name" ] || name=w16-$(cat "$root/VERSION")-$(git -C "$root" rev-parse --short=8 HEAD)
[ -n "${W16_DISTNAME:-}" ] || [ -z "$(git -C "$root" status --porcelain --untracked-files=no)" ] || name=$name-dirty
cp -r "$root/build/w16" "$work/W16"
sed 's/$/\r/' "$root/LICENSE" > "$work/LICENSE.TXT"
rm -f "$out/$name.zip"
more=
if [ -n "${W16_DISTNET:-}" ]; then
    "$root/tools/qemu-net.sh" -d "$work/NETWORK"
    sed 's/$/\r/' "$root/assets/dist/NETWORK.TXT" > "$work/NETWORK/NETWORK.TXT"
    more=NETWORK
fi
(cd "$work" && zip -q -r -X "$out/$name.zip" W16 LICENSE.TXT $more)
echo "mkdist: $out/$name.zip, $(stat -c %s "$out/$name.zip") bytes"
xms=${W16_HIMEMX:-$root/.tools/himemx/HIMEMX.EXE}
if [ ! -f "$xms" ] || [ ! -f "$root/build/msdos/src/BIOS/IO.SYS" ]; then
    echo "mkdist: no disk image (it needs HimemX, \$W16_HIMEMX, and make msdos)"
    exit 0
fi
printf 'FILES=40\r\nBUFFERS=20\r\nDEVICE=C:\\HIMEMX.EXE\r\nDEVICE=C:\\W16\\IFSHLP.SYS\r\nDEVICE=C:\\W16\\RAMDRIVE.SYS 2048 /E\r\nLASTDRIVE=Z\r\n' > "$work/CONFIG.SYS"
printf '@ECHO OFF\r\nPROMPT $P$G\r\nPATH C:\\W16;C:\\\r\nSET TEMP=C:\\TEMP\r\nSET BLASTER=A220 I7 D1 H5 T6\r\nC:\\W16\\MOUSE.COM\r\nCD \\W16\r\nWIN\r\n' > "$work/AUTOEXEC.BAT"
sed 's/$/\r/' "$root/msdos/LICENSE" > "$work/MSDOS.TXT"
sed 's/$/\r/' "$root/assets/dist/HIMEMX.TXT" > "$work/HIMEMX.TXT"
mkdir "$work/TEMP"
echo 'Temporary files of programs go here.' | sed 's/$/\r/' > "$work/TEMP/README.TXT"
rm -f "$out/$name-qemu.img"
python3 "$root/tools/mkhdd.py" "$out/$name-qemu.img" --mbr "$root/build/hdd/MBR.BIN" --os tddos --cyl 520 \
    "$work/CONFIG.SYS" "$work/AUTOEXEC.BAT" "$xms=HIMEMX.EXE" "$work/LICENSE.TXT" "$work/MSDOS.TXT" "$work/HIMEMX.TXT" \
    "$work/W16=W16" "$work/TEMP=TEMP" > "$work/log" 2>&1 || { cat "$work/log" >&2; exit 1; }
if [ -n "${W16_DISTNET:-}" ]; then
    "$root/tools/qemu-net.sh" "$out/$name-qemu.img" "$out/$name-net.img" > /dev/null
    mv "$out/$name-net.img" "$out/$name-qemu.img"
fi
echo "mkdist: $out/$name-qemu.img, $(stat -c %s "$out/$name-qemu.img") bytes"
rm -f "$out/$name-qemu.zip"
sed -e "s/@VERSION@/$(cat "$root/VERSION")/; s/@NAME@/$name-qemu/" -e 's/$/\r/' \
    "$root/assets/dist/${W16_DISTNET:+SNAP}README.TXT" > "$work/README.TXT"
(cd "$out" && zip -q -X "$name-qemu.zip" "$name-qemu.img" && zip -q -X -j "$name-qemu.zip" "$work/README.TXT" \
    "$work/HIMEMX.TXT" "$work/MSDOS.TXT" "$work/LICENSE.TXT")
echo "mkdist: $out/$name-qemu.zip, $(stat -c %s "$out/$name-qemu.zip") bytes"
