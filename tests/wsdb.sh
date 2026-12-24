#!/bin/sh
# wsdb.sh - Windows Sockets' name tables (HOSTS, NETWORKS, PROTOCOL,
# SERVICES, LMHOSTS) as Microsoft's TCP/IP-32 reads them, in the networked
# WfW 3.11 (.tools/ref/wfw311t) under QEMU: WS1.EXE (tests/apps/ws1.c)
# carries out a script of tests/scripts/wsdb.
#   usage: tests/wsdb.sh OUTDIR SCRIPT [FILE...]
# FILE: put in the Windows directory in place of the reference's.
# No name leaves the machine: QEMU's network is cut off (restrict=on).
# WSDB_SECS: the longest it takes (200). Prints C:\WS1.LOG (OUTDIR/WS1.LOG).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
script=$2; [ -f "$script" ] || script=$root/tests/scripts/wsdb/$2.txt
rm -rf "$1"; mkdir -p "$1"; out=$(cd "$1" && pwd); shift 2
make -s -C "$root" build/dos/WS1.EXE > /dev/null
sed 's/\r*$/\r/' "$script" > "$out/WS1.TXT"
files= n=0
for f; do files="$files $f=WINDOWS/$(basename "$f")"; done
while [ $n -lt 4 ]; do                  # (the reference stops during start-up now and then)
    n=$((n + 1))
    # shellcheck disable=SC2086
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" OWNRUN_SECS=${WSDB_SECS:-200} \
        OWNRUN_SYSINI="NBT:LmHostFile=C:\\WINDOWS\\LMHOSTS ${WSDB_SYSINI:-}" \
        OWNRUN_NETDEV="-netdev user,id=n0,restrict=on -device ne2k_isa,netdev=n0,iobase=0x300,irq=3" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/WS1.EXE" -- "$out/WS1.TXT" $files > "$out/run.txt" 2>&1 || true
    MTOOLS_SKIP_CHECK=1 mtype -i "$out/run/hdd.img@@32256" '::WS1.LOG' 2>/dev/null | tr -d '\r' > "$out/WS1.LOG" || true
    ! grep -q '^end' "$out/WS1.LOG" || break
done
rm -rf "$out/run/hdd.img" "$out/run/tree"
cat "$out/WS1.LOG"
grep -q '^end' "$out/WS1.LOG" || { echo "wsdb: not done ($out/run)"; exit 1; }
