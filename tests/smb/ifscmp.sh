#!/bin/sh
# w16's file system manager (win386/ifsmgr, build/win386/IFSMGR.386) against
# Windows for Workgroups 3.11's, in the same reference WfW 3.11 under QEMU,
# with a redirector on it: the same calls of a program (tests/scripts/smbcli,
# SMBCLI.EXE) must have the same results as with Microsoft's drivers, and
# VXX.386 (tests/vxd/vxx.c), a driver, must get the same answers.
#   usage: tests/smb/ifscmp.sh OUTDIR [REDIRECTOR:]CASE...
# REDIRECTOR: ms (Microsoft's VREDIR.386 on w16's IFSMGR) or w16 (w16's VREDIR,
# as without). CASE: a script, or vxx. IFSCMP_REF=DIR: Microsoft's results are
# kept there and used again (clicmp.sh's CLICMP_REF does). NAME.w16 beside a
# script: what w16's redirector answers where it differs on purpose; it is
# used with that one only. NAME.ifs: what w16's IFSMGR does on purpose.
# IFSCMP_FILES: more of w16's drivers, as ownrun.sh takes files (FILE=PATH).
# One line per case; exit code = failures.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
dir=$root/tests/scripts/smbcli
# (what differs by itself: addresses in DOS's tables, a name's number)
same() {
    sed -E 's/ [0-9]+-[0-9]+-[2-9][0-9] +[0-9]+:[0-9]+[ap]/ today/; /^net 5f81/s/800[1-9]/80../g; /IFS\$HLP\$ at/s/IFS.*//; / 43=.*52=/s/ (49|4a|4b|4c|4d|4e)=../ \1=../g
        s/ (b|c|1[0-9a-f]|2f|30|31|32|33|34|35|36)=(NUL|..)/ \1=../g' "$1"
}
# (and here the clock's seconds, two events made at once and what a new request block has left in it)
vxx() { tr -d '\r' < "$1" | grep -a '^VXX' | grep -v '^VXX 21' | sed -E 's/ same time.*//; s/(event [01] fired.*) order .*/\1/; s/( request( in time)?): .* freed/\1 freed/' |
    awk '/event [01] fired/ { print | "sort" ; next } { close("sort"); print }' || :; }
if [ "${1:-}" = -one ]; then            # OUTDIR REFDIR CASE
    out=$2 ref=$3 n=${4#*:} red=w16
    case $4 in ms:*) red=ms ;; esac
    port=$((21000 + $(printf %s "$out$4" | cksum | cut -d' ' -f1) % 30000))
    run() {                             # NAME FILES: a run
        script=$n files=$2 ini=
        if [ "$n" = vxx ]; then
            script=small ini='386Enh:+device=vxx.386' files="$files $root/build/dos/VXX.386=WINDOWS/SYSTEM/VXX.386"
        fi
        CLIRUN_SECS=${CLIRUN_SECS:-110} CLIRUN_PORT=$port CLIRUN_FILES=$files CLIRUN_SYSINI=$ini "$root/tests/smb/clirun.sh" "$out/$1" "$script" > "$out/$1.txt" 2>&1 || :
        [ "$n" != vxx ] || vxx "$out/$1/run/com1.txt" > "$out/$1/SMBCLI.LOG"
    }
    if [ ! -s "$ref/$n.log" ] || [ "$dir/$n.txt" -nt "$ref/$n.log" ]; then
        run "$n.ref" ""
        rm -f "$ref/$n.log"
        grep -q 'did not end' "$out/$n.ref.txt" || cp "$out/$n.ref/SMBCLI.LOG" "$ref/$n.log" 2>/dev/null || :
    fi
    files="$root/build/win386/IFSMGR.386=WINDOWS/SYSTEM/IFSMGR.386 ${IFSCMP_FILES:-}"
    [ $red = ms ] || files="$files $root/build/win386/VREDIR.386=WINDOWS/SYSTEM/VREDIR.386"
    run "$n.$red" "$files"
    touch "$out/$n.$red/SMBCLI.LOG" "$ref/$n.log"
    grep 'did not end' "$out/$n.$red.txt" >> "$out/$n.$red/SMBCLI.LOG" || :
    want=$ref/$n.log
    [ $red = ms ] || [ ! -f "$dir/$n.w16" ] || want=$dir/$n.w16
    [ ! -f "$dir/$n.ifs" ] || want=$dir/$n.ifs
    same "$want" > "$out/$n.$red.want"
    same "$out/$n.$red/SMBCLI.LOG" > "$out/$n.$red.got"
    if [ "$(wc -l < "$want")" -lt 3 ]; then echo "FAIL $4: no result of Microsoft's ($out/$n.ref.txt)"
    elif diff "$out/$n.$red.want" "$out/$n.$red.got" > "$out/$n.$red.diff"; then echo "ok   $4: $(wc -l < "$want") lines the same"
    else echo "FAIL $4: $(grep -c '^[<>]' "$out/$n.$red.diff") lines differ ($out/$n.$red.diff)"; fi
    exit 0
fi
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=${IFSCMP_REF:-$out/ref}; mkdir -p "$ref"; ref=$(cd "$ref" && pwd)
"$root/tests/mk.sh" build/win386/IFSMGR.386 build/win386/VREDIR.386 build/dos/SMBCLI.EXE build/dos/VXX.386 > /dev/null
# (a machine each, idle most of the time)
jobs() { n=$(($(nproc) / 3)); [ "$n" -ge 4 ] || n=4; [ "$n" -le 12 ] || n=12; echo "$n"; }
printf '%s\n' "$@" | xargs -P "${IFSCMP_JOBS:-$(jobs)}" -I '{}' "$0" -one "$out" "$ref" '{}' | tee "$out/result.txt"
exit "$(grep -c '^FAIL' "$out/result.txt")"
