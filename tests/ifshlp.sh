#!/bin/bash
# ifshlp.sh - w16's IFSHLP.SYS against Windows for Workgroups 3.11's, in
# MS-DOS 4.00 under QEMU: IFSPROBE.EXE (tests/dos/ifsprobe.c) must see the
# same of both. And Windows for Workgroups itself on w16's: its redirector
# must do as on its own (tests/smb/clicmp.sh with CLIRUN_FILES).
#   usage: tests/ifshlp.sh OUTDIR [PART...]
# PART: 1 what reaches an attached handler; 2 the same with a network
# drive, 3 that one current; 4 what the ways back do; 5 deadlines, the
# second table, the hand-over to Windows; 7 the clock, registers given
# back; 8 NetBIOS, the shared block; 9 INT 2Fh AH=11h function by function;
# a what a kernel debugger is told (INT 68h); b INT 21h AH=5Eh, 5Fh, every number.
# c INT 2Fh AH=11h by the flags of drives and files; d printers; e DOS idle;
# f the helper for critical errors.  14, 24, 34, 94: 1, 2, 3, 9 with the network
# drive and the file flagged as the redirector's.  11, 21 ...: the same with the shared block's byte that the real-mode
# redirector sets.  PART@VERSION (1@3.30): the same in FreeDOS saying it is that MS-DOS.
# IFSHLP_REF=DIR: the reference's logs are kept there and used again.
# One line per part; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1; shift
mkdir -p "$out"; out=$(cd "$out" && pwd)
ref=${IFSHLP_REF:-$out/ref}; mkdir -p "$ref"
make -s -C "$root" build/dos/IFSHLP.SYS build/dos/IFSPROBE.EXE build/dos/CHAINSEE.SYS build/dos/POWEROFF.COM build/hdd/MBR.BIN > /dev/null
[ $# != 0 ] || set -- 1 2 3 4 5 7 8 9 a b 11 21 31 41 71 81 91 14 24 34 94 c4 d e f4
run() {         # DRIVER LOG PART
    local debug=
    local part=${3%@*} dos=tddos version=
    [ "$part" != a ] || debug=' /D'
    [ "$part" = "$3" ] || { dos=freedos version="VERSION=${3#*@}|"; }
    W16_DOS=$dos DOSSYS_ARGS=$part "$root/tests/dossys.sh" "$2" "$root/build/dos/IFSPROBE.EXE" COM1 \
        "$version"'DEVICE=C:\CHAINSEE.SYS'"$debug"'|DEVICE=C:\IFSHLP.SYS /V' "$1" "$root/build/dos/CHAINSEE.SYS"
}
# What may differ: where things are loaded and what DOS's stack holds; the
# flags but carry (w16's gives the caller its own back); the clock (the
# reference's days are wrong) and DOS's calls for it; AL and DX with
# INT 68h; INT 2Fh AX=BF02h and BF03h, which change DX in the reference. FreeDOS's kernel lies behind the
# driver: its segments, by a caller's address on the stack; there the reference
# changes the program's BP (INT 21h AX=5Fxxh), and AX=111Eh from outside DOS
# writes to whatever frame the last call left.
same() {
    local k= dos=ffff free=
    case $1 in *@*) free='/^done|^    es .* ds /d; s/ bp (0910|b9b9) / /; /^  (back|stack)/s/ (0[56]|21)[0-9a-f]{2}\b/ DOS/g; '; k=$(sed -nE '/\|.* 17[0-9a-f]{2} 0[56][0-9a-f]{2} 0[0-9a-f]{3} /{s/.*\|.* 17[0-9a-f]{2} (0[56][0-9a-f]{2}) 0[0-9a-f]{3} .*/\1/p;q}' "$1") ;; esac
    [ -z "$k" ] || dos=$(printf '%04x|%04x|%04x' $((0x$k)) $((0x$k - 0x13f)) $((0x$k + 0x1b3a)))
    sed -E "/\|/s/ ($dos)\b/ DOS/g; s/ off H 0[0-9a-f]{3} / off H flags /"'
        '"$free"'/^(#|scr|seconds since|[12][0-9]{3}-|2f\/bf0[23])/d; /passed on 2[1a]:/d; /passed on 2f.*bf0[23]/d
        /^deadline/s/ss .*//; s/\| .*182c.*//; s/ [0-9a-f]{4} FRAME/ flags FRAME/; s/ (es|ds) 0[0-9a-f]{3}//g; s/ si 0[bc][0-9a-f]{2}//
        s/ax 43[0-9a-f]{2}/ax 43/; s/(ax 5010.*) dx [0-9a-f]{4}/\1/
        s/dx 0[0-9a-f]00//; s/dx [0-9a-f]{4}$//; s/path [0-9A-F]{4,}[^:]*//; s/ax 0b70/ax H/; s/^info block:.*\(/info (/
        s/fl [0-9a-f]{3}[13579bdf]/carry/; s/fl [0-9a-f]{4}/no carry/; s/(2f\/111[de]: .*\|).*(flags FRAME)/\1 \2/
        s/^  stack [0-9a-f]{4} H/  stack off H/
        s/^(1123 .*passed on 0 carry 0) ax [0-9a-f]{4}/\1/
        s/^(shared (at|de)tached: ([^ ]+ ){10})[^ ]+ [^ ]+ [^ ]+/\1- - -/' "$1"
}
fails=0
for p; do
    { [ -s "$ref/$p.log" ] || run "$root/.tools/ref/wfw311t/cdrive/WINDOWS/IFSHLP.SYS" "$ref/$p.log" "$p" > "$out/$p.ref.txt" 2>&1; } &
    run "$root/build/dos/IFSHLP.SYS" "$out/$p.log" "$p" > "$out/$p.txt" 2>&1 &
done
wait
for p; do
    if [ "$(same "$ref/$p.log" | wc -l)" -lt 20 ]; then echo "FAIL $p: no result of the reference's"
    elif diff <(same "$ref/$p.log") <(same "$out/$p.log") > "$out/$p.diff"; then echo "ok   $p: $(wc -l < "$out/$p.log") lines"; continue
    else echo "FAIL $p: $(grep -c '^[<>]' "$out/$p.diff") lines differ ($out/$p.diff)"; fi
    fails=$((fails + 1))
done
exit $fails
