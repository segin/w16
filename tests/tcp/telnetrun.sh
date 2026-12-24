#!/bin/sh
# telnetrun.sh - w16's TELNET.EXE in the networked WfW 3.11
# (.tools/ref/wfw311t) under QEMU, on a server that says a fixed part
# (telsrv.py), called by its menu 20 s after the start. usage: tests/tcp/telnetrun.sh OUTDIR [FILE=DEST...]
# TELNET_KEYS, TELNET_MON: as ownrun.sh's (screendump+FILE).
# Left in OUTDIR: telnet.log (what the server got).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
rm -rf "$1"; mkdir -p "$1"; out=$(cd "$1" && pwd); shift
printf '#!/bin/sh\nexec python3 %s/tests/tcp/telsrv.py %s/telnet.log\n' "$root" "$out" > "$out/server"
chmod +x "$out/server"
make -s -C "$root" build/dos/TELNET.EXE > /dev/null
for n in 1 2 3; do
    rm -f "$out"/*.ppm "$out/telnet.log"
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" OWNRUN_SECS=75 \
        OWNRUN_GUESTFWD="tcp:10.0.2.9:23-cmd:$out/server" \
        OWNRUN_KEYS="20:alt-c,r,1,0,dot,0,dot,2,dot,9,ret ${TELNET_KEYS:-}" OWNRUN_MON="${TELNET_MON:-}" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/TELNET.EXE" -- "$@" > "$out/run.txt" 2>&1 || true
    [ ! -s "$out/telnet.log" ] || break         # (the reference stops during start-up now and then)
done
cat "$out/telnet.log"
