#!/bin/sh
# freedos-fetch.sh - fetch FreeDOS for w16's test machines (not part of
# w16: FreeDOS is GPL software, kept out of the repository in .tools).
#
# Test disks made with tools/mkhdd.py --os freedos (or W16_DOS=freedos)
# boot FreeDOS instead of TD-DOS: its kernel reports DOS 6.22, which
# Windows for Workgroups 3.11's SERVER needs (it refuses DOS before 5.0).
# Microsoft's HIMEM.SYS 3.07 crashes under it: those disks use HIMEMX.
# For w16's own Windows only: Microsoft's Windows 3.1 in 386 enhanced
# mode stops FreeDOS kernel 2046 ("PANIC: after 4a: MCB chain
# corrupted"), so comparison runs stay on TD-DOS.
#
# Output in .tools/freedos/bin (or $1): KERNEL.SYS (the 386 FAT16 build),
# COMMAND.COM (FreeCOM), SHARE.COM, and FAT16COM.BIN, FreeDOS's FAT16
# boot sector assembled with NASM from the kernel's source (boot/boot.asm,
# -dISFAT16; it finds KERNEL.SYS in the root and loads it at 0060h:0).
# The downloads stay in .tools/freedos/dl; nothing runs from them.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$root/.tools/freedos/bin}
dl=$root/.tools/freedos/dl
src=$root/.tools/freedos/src
KVER=ke2046
FVER=com086
mkdir -p "$out" "$dl" "$src"
for u in https://github.com/FDOS/kernel/releases/download/$KVER/${KVER}_386f16.zip \
         https://github.com/FDOS/kernel/releases/download/$KVER/${KVER}s.zip \
         https://github.com/FDOS/freecom/releases/download/$FVER/command.zip \
         https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base/share.zip; do
    f=$dl/$(basename "$u")
    [ -s "$f" ] || wget -q -O "$f" "$u"
done
unzip -q -o -j "$dl/${KVER}_386f16.zip" bin/kernel.sys -d "$out"
mv -f "$out/kernel.sys" "$out/KERNEL.SYS"
unzip -q -o -j "$dl/command.zip" BIN/COMMAND.COM -d "$out"
unzip -q -o -j "$dl/share.zip" BIN/SHARE.COM -d "$out"
unzip -q -o "$dl/${KVER}s.zip" "SOURCE/$KVER/boot/*" -d "$src"
nasm -dISFAT16 -fbin -I"$src/SOURCE/$KVER/boot/" "$src/SOURCE/$KVER/boot/boot.asm" -o "$out/FAT16COM.BIN"
ls -l "$out"
