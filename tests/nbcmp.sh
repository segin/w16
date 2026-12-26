#!/bin/bash
# nbcmp.sh - w16's virtual NetBIOS device against Windows for Workgroups
# 3.11's (tests/nbprobe.sh, ARCHITECTURE.md 12.8): what a provider, a
# Windows program and a DOS program see must be the same.
#   usage: tests/nbcmp.sh OUTDIR [KIND...]
# KIND: w16 (w16's install tree; the default), dev (w16's device on
# Microsoft's WIN386). NBCMP_REF=DIR: Microsoft's logs are kept there and
# used again. NBPROBE_SYSINI, NBPROBE_NOSTUB as in nbprobe.sh.
# One line; exit code 1 for a difference.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
[ $# != 0 ] || set -- w16
ref=${NBCMP_REF:-$out/ref}; mkdir -p "$ref"
export NBPROBE_SECS=${NBPROBE_SECS:-300}
for k in ms "$@"; do
    [ $k = ms ] && [ -s "$ref/nbd.txt" ] && continue
    "$root/tests/nbprobe.sh" "$out/$k" $k > "$out/$k.txt" 2>&1 &
done
wait
if [ ! -s "$ref/nbd.txt" ]; then
    grep -q '^end' "$out/ms/nbd.txt" || { echo "FAIL nbcmp: Microsoft's did not end ($out/ms)"; exit 1; }
    cp "$out/ms/"{vxl,nbp,nbd}.txt "$ref/"
fi
# (left out: 48h and 72h, whose second buffers w16 treats better, and a
# DOS program's no-wait status commands, whose buffer it maps, see
# vnetbios.c; the address with a length of 0, which Microsoft's leaves as
# whatever a register held; AH after a cancel that NBSTUB made up, and what
# it saw at a cancel's buffer; whether a DOS box was given time before a
# command's 100 ms were over)
plain() {
    grep -v -E '^VXL ncb cmd=(48|C8|72|F2)|^ +(stub .*)?cmd=(48|C8|72|F2|B3|B4)' "$1" |
        sed -E '/^VXL ncb .* len=0000/s/ buf=.*//; s/(again ax=)..(00 )/\1\2/
                /^ +stub .* len=0000/s/ (block|b1)=.*//' |
        case $1 in *nbd.txt) sed -E 's/ pending ret=FF//; s/ early=.//' ;; *) cat ;; esac
}
bad=0
for k in "$@"; do
    for f in vxl nbp nbd; do
        plain "$ref/$f.txt" > "$out/a"; plain "$out/$k/$f.txt" > "$out/b"
        if ! diff "$out/a" "$out/b" > "$out/$k-$f.diff"; then
            echo "FAIL nbcmp: $k: $(grep -c '^[<>]' "$out/$k-$f.diff") lines differ ($out/$k-$f.diff)"; bad=1
        fi
    done
    if grep -h -q 'call=CHANGED' "$out/$k"/nb?.txt || grep -E 'cmd=(C8|F2).*as it was' "$out/$k/vxl.txt" > /dev/null; then
        echo "FAIL nbcmp: $k: a chain send's second buffer"; bad=1
    fi
done
[ $bad = 0 ] || exit 1
echo "ok   nbcmp: $(cat "$ref"/{vxl,nbp,nbd}.txt | wc -l) lines the same ($*)"
