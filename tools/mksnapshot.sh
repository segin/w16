#!/bin/sh
# mksnapshot.sh - a development snapshot for others (make snapshot): the last
# commit, exported and built apart, so that nothing uncommitted and nothing
# of an earlier build goes in. It says "snapshot DATE" wherever a release has
# its version (VERSION in the export). tools/mkdist.sh makes the files:
# OUTDIR/w16-snapshot-DATE-COMMIT.zip, -qemu.img and -qemu.zip.
#   usage: tools/mksnapshot.sh OUTDIR
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "${1:?usage: tools/mksnapshot.sh OUTDIR}"
out=$(cd "$1" && pwd)
date=$(git -C "$root" log -1 --format=%cd --date=short)
commit=$(git -C "$root" rev-parse --short=8 HEAD)
src=$root/build/snapshot
rm -rf "$src"; mkdir -p "$src/build"
git -C "$root" archive HEAD | tar -x -C "$src"
echo "snapshot $date" > "$src/VERSION"
[ ! -d "$root/.tools" ] || ln -s "$root/.tools" "$src/.tools"
# the DOS on the disk: built once, by `make msdos`
[ ! -d "$root/build/msdos" ] || cp -a "$root/build/msdos" "$src/build/msdos"
export W16_BUILD="$(git -C "$root" rev-parse --short=7 HEAD)" W16_DISTNET=1
export W16_DISTNAME="w16-snapshot-$(echo "$date" | tr -d -)-$commit"
python3 "$src/tools/mklogo.py" "$src/assets/boot" > /dev/null
make -C "$src" -j"$(nproc)" install-tree win386 winsock tcptools build/hdd/MBR.BIN > "$out/snapshot.log" 2>&1 || { tail -20 "$out/snapshot.log" >&2; exit 1; }
"$src/tools/mkdist.sh" "$out"
