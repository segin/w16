#!/bin/sh
# clipsrv.sh - a ClipBook Server at work: CSP.EXE (tests/apps/csp.c)
# carries out a script against CLIPSRV.EXE in Windows for Workgroups 3.11
# under QEMU, Microsoft's or w16's.
#   usage: tests/clipsrv.sh OUTDIR ms|w16 SCRIPT
#          tests/clipsrv.sh OUTDIR cmp [SCRIPT...]
# SCRIPT: a file of tests/scripts/clipsrv. Output: CSP.LOG, run/. cmp: both,
# one line per script, exit code = failures; CLIPSRV_REF=DIR keeps
# Microsoft's logs for the next time.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1 which=$2
# What may differ: the sizes and ends of blocks (Windows rounds them up and
# does not clear them), a page file's number, the order of a server's last
# words, the picture for Thumbnails.
same() {
    sed -E 's/[0-9]+ bytes:/bytes:/; s/CBK[0-9]{4}/CBKnnnn/; /^  \[ended\]/d; /^req 5 FormatList/d; s/(req [0-9] (Topics|FormatList) 1: +bytes:[^|]*).*/\1/; s/(req 1 Topics 7: +bytes:).*/\1/
        s/(\[advise Topics: bytes:[^|]*).*/\1/; s/^(  [17]: bytes:[^|]*).*/\1/; s/^(  (Link|ObjectLink): bytes:( [0-9a-f]{2}){25}).*/\1/; s/^(  ObjectLink: bytes: 6f).*/\1/
        s/^(req [0-9] &Text [0-9]: bytes:[^|]*).*/\1/; s/^(req 3 (Link|LnkCpy|lnkcpy) 0: bytes:( [0-9a-f]{2}){24}).*/\1/; s/^(req [0-9] &Picture [03]: bytes:( [0-9a-f]{2}){6}).*/\1/
        s/^(req [0-9] MyFormat 0: bytes: 6d 69 6e 65).*/\1/; s/^(req [0-9] &Bitmap 2: bytes:( [0-9a-f]{2}){10}).*/\1/; s/^(req [0-9] &DIB_Bitmap 8: bytes:( [0-9a-f]{2}){20}).*/\1/
        s/^(file C:.[A-Z]*\.CLP: [0-9]+ bytes:( [0-9a-f]{2}){4}).*/\1/' "$1"
}
if [ "$which" = cmp ]; then
    shift 2
    [ $# != 0 ] || set -- $(cd "$root/tests/scripts/clipsrv" && ls ./*.txt | sed 's/^..//; s/\.txt$//')
    mkdir -p "$out"; out=$(cd "$out" && pwd)
    ref=${CLIPSRV_REF:-$out/ref}; mkdir -p "$ref"
    for n in "$@"; do
        [ -s "$ref/$n.log" ] || { "$0" "$out/$n.ms" ms "$n" > "$out/$n.ms.txt" 2>&1; cp "$out/$n.ms/CSP.LOG" "$ref/$n.log" 2>/dev/null; } &
        "$0" "$out/$n.w16" w16 "$n" > "$out/$n.w16.txt" 2>&1 &
    done
    wait
    fails=0
    for n in "$@"; do
        same "$ref/$n.log" > "$out/$n.want" || :
        same "$out/$n.w16/CSP.LOG" > "$out/$n.got" || :
        if [ -s "$out/$n.want" ] && diff "$out/$n.want" "$out/$n.got" > "$out/$n.diff"; then echo "ok   $n: $(wc -l < "$out/$n.got") lines"
        else echo "FAIL $n: $(grep -c '^[<>]' "$out/$n.diff" || :) lines differ ($out/$n.diff)"; fails=$((fails + 1)); fi
    done
    exit $fails
fi
script=$3
case $script in */*) ;; *) script=$root/tests/scripts/clipsrv/$script.txt ;; esac
rm -rf "$out"; mkdir -p "$out"; out=$(cd "$out" && pwd)
make -s -C "$root" build/dos/CSP.EXE >/dev/null
f=
[ "$which" = ms ] || { make -s -C "$root" build/dos/CLIPSRV.EXE >/dev/null; f="$root/build/dos/CLIPSRV.EXE=WINDOWS/CLIPSRV.EXE"; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
sed 's/$/\r/' "$script" > "$tmp/CSP.TXT"
for try in 1 2 3 4; do
    OWNRUN_REF=1 W16_WIN32S_REF="$root/.tools/ref/wfw311s/cdrive" OWNRUN_SECS=${CLIPSRV_SECS:-120} \
        OWNRUN_SYSINI="${CLIPSRV_SYSINI:-}" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/CSP.EXE" -- "$tmp/CSP.TXT" $f > "$out/run.txt" 2>&1 || true
    [ ! -s "$out/run/CSP.LOG" ] || break
    echo "clipsrv: Windows did not start (try $try)"
done
tr -d '\r' < "$out/run/CSP.LOG" > "$out/CSP.LOG" 2>/dev/null || true
rm -rf "$out/run/tree"
[ -n "${CLIPSRV_KEEP:-}" ] || rm -f "$out/run/hdd.img"
if grep -q 'still running' "$out/run.txt"; then echo "clipsrv: Windows did not end ($out/run/screen.ppm)"; exit 1; fi
