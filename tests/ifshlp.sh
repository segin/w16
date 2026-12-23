#!/bin/bash
# ifshlp.sh - w16's IFSHLP.SYS against Windows for Workgroups 3.11's, in
# MS-DOS 4.00 under QEMU: IFSPROBE.EXE (tests/dos/ifsprobe.c) must see the
# same of both. And Windows for Workgroups itself on w16's: its redirector
# must do as on its own (tests/smb/clicmp.sh with CLIRUN_FILES).
#   usage: tests/ifshlp.sh OUTDIR [PART...]
# PART: 1 what reaches an attached handler; 2 the same with a network
# drive, 3 that one current; 4 what the ways back do; 5 deadlines, the
# second table, the hand-over to Windows; 7 the clock, registers given
# back; 8 NetBIOS, the shared block; 9 INT 2Fh AH=11h function by function.
# IFSHLP_REF=DIR: the reference's logs are kept there and used again.
# One line per part; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1; shift
mkdir -p "$out"; out=$(cd "$out" && pwd)
ref=${IFSHLP_REF:-$out/ref}; mkdir -p "$ref"
make -s -C "$root" build/dos/IFSHLP.SYS build/dos/IFSPROBE.EXE build/dos/CHAINSEE.SYS build/dos/POWEROFF.COM build/hdd/MBR.BIN > /dev/null
[ $# != 0 ] || set -- 1 2 3 4 5 7 8 9
run() {         # DRIVER LOG PART
    DOSSYS_ARGS=$3 "$root/tests/dossys.sh" "$2" "$root/build/dos/IFSPROBE.EXE" COM1 \
        'DEVICE=C:\CHAINSEE.SYS|DEVICE=C:\IFSHLP.SYS /V' "$1" "$root/build/dos/CHAINSEE.SYS"
}
# What may differ: where things are loaded and what DOS's stack holds; the
# flags but carry (w16's gives the caller its own back); the clock (the
# reference's days are wrong) and DOS's calls for it; INT 2Fh AX=BF02h and
# BF03h, which change DX in the reference.
same() {
    sed -E '/^(#|scr|seconds since|[12][0-9]{3}-|2f\/bf0[23])/d; /passed on 2[1a]:/d; /passed on 2f.*bf0[23]/d
        /^deadline/s/ss .*//; s/\| .*182c.*//; s/ [0-9a-f]{4} FRAME/ flags FRAME/; s/ (es|ds) 0[0-9a-f]{3}//g; s/ si 0[bc][0-9a-f]{2}//
        s/dx 0[0-9a-f]00//; s/dx [0-9a-f]{4}$//; s/path [0-9A-F]{4,}[^:]*//; s/ax 0b70/ax H/; s/^info block:.*\(/info (/
        s/fl [0-9a-f]{3}[13579bdf]/carry/; s/fl [0-9a-f]{4}/no carry/; s/(2f\/111[de]: .*\|).*(flags FRAME)/\1 \2/
        s/^(shared (at|de)tached: ([^ ]+ ){10})[^ ]+ [^ ]+ [^ ]+/\1- - -/' "$1"
}
fails=0
for p; do
    { [ -s "$ref/$p.log" ] || run "$root/.tools/ref/wfw311t/cdrive/WINDOWS/IFSHLP.SYS" "$ref/$p.log" "$p" > "$out/$p.ref.txt" 2>&1; } &
    run "$root/build/dos/IFSHLP.SYS" "$out/$p.log" "$p" > "$out/$p.txt" 2>&1 &
done
wait
for p; do
    if [ ! -s "$ref/$p.log" ]; then echo "FAIL $p: no result of the reference's"
    elif diff <(same "$ref/$p.log") <(same "$out/$p.log") > "$out/$p.diff"; then echo "ok   $p: $(wc -l < "$out/$p.log") lines"; continue
    else echo "FAIL $p: $(grep -c '^[<>]' "$out/$p.diff") lines differ ($out/$p.diff)"; fi
    fails=$((fails + 1))
done
exit $fails
