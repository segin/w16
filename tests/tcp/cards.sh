#!/bin/bash
# cards.sh - w16's network cards' drivers on w16 itself (ownnet.sh): much
# data through each card to an echo and back, checked by WS2.EXE, large pings,
# no error at all.
#   usage: tests/tcp/cards.sh OUTDIR [CARD...]      (ne2000 rtl8139)
# One line per card; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
[ $# != 0 ] || set -- ne2000 rtl8139
want=$(grep -c '^\(send\|recv\) ' "$root/tests/scripts/ws2/bulk.txt")
fails=0
for c; do
    OWNNET_CARD=$c OWNNET_NETDEV="-netdev user,id=n0,guestfwd=tcp:10.0.2.9:7-cmd:cat" OWNNET_SECS=${CARDS_SECS:-250} \
        "$root/tests/tcp/ownnet.sh" "$out/$c" bulk > "$out/$c.log" 2>&1
    n=$(grep -c '^\(send\|recv\) .* bytes$' "$out/$c.log")
    if [ "$n" = "$want" ] && grep -q '^end' "$out/$c.log" && ! grep -qE 'error|timed out' "$out/$c.log" &&
        [ "$(grep -c '^Reply from 10.0.2.2: bytes=\(32\|1472\|8000\) ' "$out/$c.log")" = 8 ]; then
        echo "ok   card/$c: $n lines"
    else echo "FAIL card/$c: $n of $want went through ($out/$c.log)"; fails=$((fails + 1)); fi
done
exit $fails
