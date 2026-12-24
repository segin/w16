#!/bin/bash
# ftprun.sh - w16's FTP.EXE in the networked WfW 3.11 (.tools/ref/wfw311t)
# under QEMU, with a script of tests/scripts/ftp, on ftpsrv.py.
#   usage: tests/tcp/ftprun.sh OUTDIR SCRIPT [FILE=DEST...]
# FTPRUN_OLD=1: an old server. FTPRUN_MON, FTPRUN_KEYS: as ownrun.sh's.
# FTPRUN_CMD: FTP's command line instead of -s:.
# Left in OUTDIR: ftp.log (what the server was told and said), srv/ (its
# files afterwards), run/screen.ppm. Prints the log and the files' sums.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
script=$root/tests/scripts/ftp/$2.txt
rm -rf "$1"; mkdir -p "$1/srv"; out=$(cd "$1" && pwd); shift 2
make -s -C "$root" build/dos/FTP.EXE build/dos/WS2.EXE > /dev/null 2>&1
printf 'one\ntwo\n\nfour' > "$out/srv/text.txt"
python3 -c "
import random
random.seed(16)
b = bytes(random.randrange(256) for _ in range(100000))
open('$out/srv/random.bin', 'wb').write(b)
open('$out/srv/slow.bin', 'wb').write(b)
open('$out/srv/a long name.tar.gz', 'wb').write(b[:5000])
open('$out/srv/empty', 'wb')"
printf '#!/bin/sh\nexec python3 %s/tests/tcp/ftpsrv.py %s/srv %s/ftp.log %s\n' "$root" "$out" "$out" "${FTPRUN_OLD:+old}" > "$out/server"
fwd=guestfwd=tcp:10.0.2.9:21-cmd:$out/server
for i in 0 1 2 3 4 5 6 7 8 9; do
    printf '#!/usr/bin/env python3\nimport os, socket, threading\ns = socket.create_connection(("127.0.0.1", %d))\ndef up():\n    while True:\n        d = os.read(0, 4096)\n        if not d:\n            break\n        s.sendall(d)\n    s.shutdown(1)\nthreading.Thread(target=up, daemon=True).start()\nwhile True:\n    d = s.recv(4096)\n    if not d:\n        break\n    os.write(1, d)\n' $((23000 + i)) > "$out/relay$i"
    fwd=$fwd,guestfwd=tcp:10.0.2.9:$((3000 + i))-cmd:$out/relay$i
done
chmod +x "$out/server" "$out"/relay*
for i in $(seq 1025 1064); do fwd=$fwd,hostfwd=tcp:127.0.0.1:$((20000 + i))-:$i; done
sed 's/\r*$/\r/' "$script" > "$out/T.FTP"
printf 'sleep 1000\r\nwin %s\r\n' "${FTPRUN_CMD:-C:\\FTP.EXE -i -d -s:C:\\T.FTP}" > "$out/WS2.TXT"
for n in 1 2 3; do
    rm -f "$out/ftp.log"
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" OWNRUN_SECS=${FTPRUN_SECS:-100} \
        OWNRUN_NETDEV="-netdev user,id=n0,restrict=on,$fwd -device ne2k_isa,netdev=n0,iobase=0x300,irq=3" \
        OWNRUN_KEYS="${FTPRUN_KEYS:-}" OWNRUN_MON="${FTPRUN_MON:-}" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/WS2.EXE" -- "$out/WS2.TXT" "$out/T.FTP" "$root/build/dos/FTP.EXE" "$@" \
        > "$out/run.txt" 2>&1 || true
    [ ! -s "$out/ftp.log" ] || break            # (the reference stops during start-up now and then)
done
MTOOLS_SKIP_CHECK=1 mtype -i "$out/run/hdd.img@@32256" '::WS2.LOG' 2>/dev/null || true
cat "$out/ftp.log" || true
cd "$out/srv" && find . -type f -print0 | sort -z | xargs -0 md5sum
