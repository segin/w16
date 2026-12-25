#!/bin/bash
# dhcptest.sh - w16's VDHCP.386 (win386/tcpip/vdhcp) with a DHCP server that
# is only a script (tests/scripts/wire/dhcp*.peer, peer.py), in the reference
# WfW 3.11 under QEMU: what Microsoft's does not do (more options, leases in
# two messages) and what happens without a server, or with one that refuses.
#   usage: tests/tcp/dhcptest.sh OUTDIR
# DHCPTEST_DRIVERS ("VDHCP VTDI VIP VTCP"): which drivers are w16's.
# One line per check; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd)
drivers=${DHCPTEST_DRIVERS:-VDHCP VTDI VIP VTCP}; files=(); vxds=()
for d in $drivers; do files+=("$root/build/win386/$d.386=WINDOWS/SYSTEM/$d.386"); vxds+=("build/win386/$d.386"); done
make -s -C "$root" "${vxds[@]}" build/dos/WS2.EXE > "$out/make.txt" 2>&1 || { echo "FAIL build ($out/make.txt)"; exit 1; }
fails=0
# QEMU's BIOS (SeaBIOS, seen with QEMU 11.2) sets its clock wrong after 21:50,
# by 21 h 50: a test begun late gets a clock ten hours behind instead
export behind=0
[ "$(date +%H)" -lt 21 ] || behind=36000
run() {         # NAME FILE...
    local n=$1 p; shift
    p=$((20000 + 2 * ($(printf %s "$out$n" | cksum | cut -d' ' -f1) % 15000)))
    rm -rf "${out:?}/$n"; mkdir -p "$out/$n"
    python3 "$root/tests/tcp/peer.py" $p $((p + 1)) "$out/$n/peer.log" "$root/tests/scripts/wire/$n.peer" > "$out/$n/peer.txt" 2>&1 &
    local peer=$!
    OWNRUN_QEMU="-rtc base=$(date -d "$behind seconds ago" +%Y-%m-%dT%H:%M:%S)" \
    WSRUN_KEEP=WINDOWS/DHCP.BIN WSRUN_SECS=${WSRUN_SECS:-330} \
    WSRUN_NETDEV="-netdev dgram,id=n0,local.type=inet,local.host=127.0.0.1,local.port=$((p + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$p" \
        "$root/tests/tcp/wsrun.sh" "$out/$n/ws" "$root/tests/scripts/wire/$n.txt" "${files[@]}" "$@" > "$out/$n.txt" 2>&1
    kill $peer 2>/dev/null
    grep '  dhcp \|^-- ' "$out/$n/peer.log" | sed 's/^  *//' > "$out/$n.log"
}
check() {       # WHAT COMMAND...: it has to succeed
    local what=$1; shift
    if "$@" > /dev/null 2>&1; then echo "ok   dhcp: $what"
    else echo "FAIL dhcp: $what ($out)"; fails=$((fails + 1)); fi
}
seq_of() {      # LOG: its messages' names, a dash for a note, on one line
    awk '/^dhcp / { printf "%s-%s ", $2, $4 } /^-- / { printf "| " }' "$1"
}
has() { grep -qE -- "$2" "$1"; }
run dhcp &
run dhcp3 &
wait
run dhcp4 &
a=$out/dhcp.txt; l=$out/dhcp/peer.log
check "everything of the first script was done" has "$a" '^end$'
check "domain name servers (6)" has "$a" 'DNS Servers.*10\.9\.0\.1$'
check "WINS server from the overloaded field (52, 44)" has "$a" 'Primary WINS.*10\.9\.0\.4$'
check "node type (46)" has "$a" 'Node Type.*Broadcast'
check "a classless route (121), in two parts (RFC 3396)" has "$a" '10\.20\.0\.0 +255\.255\.0\.0 +10\.9\.0\.6 '
check "the default route is 121's, not 3's" has "$a" ' 0\.0\.0\.0 +0\.0\.0\.0 +10\.9\.0\.1 '
check "no default route of 3's" bash -c "! grep -q '10\\.9\\.0\\.9 ' '$a'"
case " $drivers " in *" VIP "*) check "hops (23) and the largest packet (26)" has "$l" 'at 1952 ttl=77' ;; esac
s=$(seq_of "$out/dhcp.log")
check "asked again, taken, released: $s" has <(echo "$s") '^\| discover-all discover-all (discover-all )?request-all release-us'
check "back in two messages (80)" has <(echo "$s") 'release-us \| \| discover-all \|'
check "refused: a new one at once" has <(echo "$s") '\| \| request-us discover-all request-all \|'
check "a lease that ends: its server, any, then a new one" has <(echo "$s") 'request-us request-us request-all request-all discover-all'
check "an address again when there is a server again" has <(echo "$s") 'discover-all \| \| (discover-all )+request-all (request-us )*\|? *$'
b=$out/dhcp3.txt
check "no server: Windows starts without an address" has "$b" 'IP Address.*: 0\.0\.0\.0$'
check "no server at first: an address later" has "$b" 'IP Address.*: 10\.9\.0\.2$'
# the lease of the first run, made one of ten days that began an hour ago
python3 - "$out/dhcp/ws/DHCP.BIN" "$out/lease.bin" <<'EOF'
import os, struct, sys, time
b, now = bytearray(open(sys.argv[1], 'rb').read()), int(time.time()) - 315532800 - int(os.environ['behind'])
struct.pack_into('<5I', b, 20, 864000, now - 3600, now + 400000, now + 700000, now + 860000)
open(sys.argv[2], 'wb').write(b)
EOF
run dhcp2 "$out/lease.bin=WINDOWS/DHCP.BIN"
wait
c=$out/dhcp2.txt; s=$(seq_of "$out/dhcp2.log")
check "the lease of last time, nobody answers: used" has "$c" 'IP Address.*: 10\.9\.0\.2$'
check "its options from DHCP.BIN" has "$c" 'Primary WINS.*10\.9\.0\.4$'
check "asked about first, and again later: $s" has <(echo "$s") '^\| request-all request-all \| \| request-us'
# four renewals of 40 s leases went by: the file has the last one's time, not the first's
check "renewed by itself while Windows runs: in DHCP.BIN" python3 - "$out/dhcp4/ws/DHCP.BIN" "$out/dhcp4/ws/WS2.LOG" <<'EOF'
import os, struct, sys, time
got = struct.unpack_from('<I', open(sys.argv[1], 'rb').read(), 24)[0] + 315532800 + int(os.environ['behind'])
sys.exit(not -5 < os.path.getmtime(sys.argv[2]) - got < 45)
EOF
exit $fails
