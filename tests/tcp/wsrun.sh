#!/bin/sh
# wsrun.sh - a script of tests/scripts/ws2 carried out by WS2.EXE
# (tests/apps/ws2.c) in the networked WfW 3.11 (.tools/ref/wfw311t) under
# QEMU, over Microsoft's TCP/IP-32 or w16's drivers in its place.
#   usage: tests/tcp/wsrun.sh OUTDIR SCRIPT [FILE=DEST...]
# FILE: e.g. build/win386/VTCP.386=WINDOWS/SYSTEM/VTCP.386.
# WSRUN_SYSINI: as ownrun.sh's. WSRUN_NETDEV: QEMU's network (by default a
# user-mode one that lets nothing out). WSRUN_SECS (150): the longest.
# WSRUN_KEEP: files of the guest's drive to keep in OUTDIR.
# Prints WS2.LOG (OUTDIR/WS2.LOG); OUTDIR/run/com1.txt: what probes sent.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
script=$2; [ -f "$script" ] || script=$root/tests/scripts/ws2/$2.txt
rm -rf "$1"; mkdir -p "$1"; out=$(cd "$1" && pwd); shift 2
make -s -C "$root" build/dos/WS2.EXE > /dev/null
sed 's/\r*$/\r/' "$script" > "$out/WS2.TXT"
n=0
while [ $n -lt ${WSRUN_TRIES:-4} ]; do                # (the reference stops during start-up now and then)
    n=$((n + 1))
    # shellcheck disable=SC2086
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" OWNRUN_SECS=${WSRUN_SECS:-150} \
        OWNRUN_SYSINI="${WSRUN_SYSINI:-}" \
        OWNRUN_NETDEV="${WSRUN_NETDEV:--netdev user,id=n0,restrict=on} -device ne2k_isa,netdev=n0,iobase=0x300,irq=3" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/WS2.EXE" -- "$out/WS2.TXT" "$@" > "$out/run.txt" 2>&1 || true
    MTOOLS_SKIP_CHECK=1 mtype -i "$out/run/hdd.img@@32256" '::WS2.LOG' 2>/dev/null | tr -d '\r' > "$out/WS2.LOG" || true
    [ ! -s "$out/WS2.LOG" ] || break
done
for f in ${WSRUN_KEEP:-}; do MTOOLS_SKIP_CHECK=1 mcopy -n -i "$out/run/hdd.img@@32256" "::$f" "$out/" 2>/dev/null || true; done
rm -rf "$out/run/hdd.img" "$out/run/tree"
cat "$out/WS2.LOG"
grep -q '^end' "$out/WS2.LOG" || { echo "wsrun: not done ($out/run)"; exit 1; }
