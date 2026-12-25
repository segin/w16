#!/bin/bash
# wire.sh - what TCP/IP-32's drivers send, packet for packet: WfW 3.11 under
# QEMU carries out tests/scripts/wire/NAME.txt (WS2.EXE) against a computer
# that is only a script, NAME.peer (tests/tcp/peer.py); its log of the
# guest's packets and WS2's of the calls are kept, for Microsoft's drivers
# and w16's in their place, and compared.
#   usage: tests/tcp/wire.sh OUTDIR NAME...
# WIRE_FILES="FILE=DEST ...": w16's (VTCP.386). WIRE_REF=DIR: Microsoft's logs
# are kept there and used again. One line per script; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=${WIRE_REF:-$out/ref}; mkdir -p "$ref"
make -s -C "$root" build/dos/WS2.EXE build/dos/ERRS.EXE build/win386/VTCP.386 > /dev/null || exit 1
files=${WIRE_FILES-$root/build/win386/VTCP.386=WINDOWS/SYSTEM/VTCP.386}
run() {         # KIND NAME FILE...
    local kind=$1 n=$2 p f more=; shift 2
    # NAME.files/: into the guest's Windows directory; NAME.ini: SYSTEM.INI
    for f in "$root/tests/scripts/wire/$n.files"/*; do [ ! -f "$f" ] || more="$more $f=WINDOWS/$(basename "$f")"; done
    # (a DOS program's outputs told apart)
    ! grep -q '^dos ERRS ' "$root/tests/scripts/wire/$n.txt" || more="$more $root/build/dos/ERRS.EXE=WINDOWS/ERRS.EXE"
    p=$((20000 + 2 * ($(printf %s "$out$kind$n" | cksum | cut -d' ' -f1) % 15000)))
    rm -rf "$out/$n.$kind"; mkdir -p "$out/$n.$kind"
    python3 "$root/tests/tcp/peer.py" $p $((p + 1)) "$out/$n.$kind/peer.log" "$root/tests/scripts/wire/$n.peer" > "$out/$n.$kind/peer.txt" 2>&1 &
    local peer=$!
    WSRUN_NETDEV="-netdev dgram,id=n0,local.type=inet,local.host=127.0.0.1,local.port=$((p + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$p" \
        WSRUN_SYSINI="$(cat "$root/tests/scripts/wire/$n.ini" 2>/dev/null)" \
        "$root/tests/tcp/wsrun.sh" "$out/$n.$kind/ws" "$root/tests/scripts/wire/$n.txt" $more "$@" > "$out/$n.$kind/ws.txt" 2>&1
    kill $peer 2>/dev/null
    { cat "$out/$n.$kind/ws/WS2.LOG"; echo ==; cat "$out/$n.$kind/peer.log"; } > "$out/$n.$kind.log" 2>/dev/null
}
pair() {        # NAME: both, compared; its line
    local n=$1
    { [ -s "$ref/$n.log" ] && [ ! "$root/tests/scripts/wire/$n.txt" -nt "$ref/$n.log" ] && [ ! "$root/tests/scripts/wire/$n.peer" -nt "$ref/$n.log" ]; } || run ms "$n" &
    # shellcheck disable=SC2086
    run w16 "$n" $files &
    wait
    [ ! -s "$out/$n.ms.log" ] || { grep -q '^end' "$out/$n.ms.log" && mv "$out/$n.ms.log" "$ref/$n.log"; }
    if [ ! -s "$ref/$n.log" ]; then echo "FAIL $n: Microsoft's did not end ($out/$n.ms)"
    elif python3 "$root/tests/tcp/wirediff.py" "$ref/$n.log" "$out/$n.w16.log" > "$out/$n.diff"; then echo "ok   $n: $(wc -l < "$ref/$n.log") lines the same"
    else echo "FAIL $n: $(grep -c '^[<>]' "$out/$n.diff") lines differ ($out/$n.diff)"; fi
}
for n; do
    while [ "$(jobs -rp | wc -l)" -ge "${TCPCMP_JOBS:-3}" ]; do wait -n; done
    pair "$n" > "$out/$n.res" &
done
wait
fails=0
for n; do cat "$out/$n.res"; grep -q '^ok' "$out/$n.res" || fails=$((fails + 1)); done
exit $fails
