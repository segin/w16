#!/bin/sh
# w16's file system manager (win386/ifsmgr, build/win386/IFSMGR.386) against
# Windows for Workgroups 3.11's, in the same reference WfW 3.11 under QEMU,
# with a redirector on it: the same calls of a program (tests/scripts/smbcli,
# SMBCLI.EXE) must have the same results as with Microsoft's drivers, and
# VXX.386 (tests/vxd/vxx.c), a driver, must get the same answers.
#   usage: tests/smb/ifscmp.sh OUTDIR [[REDIRECTOR:]CASE...]
# REDIRECTOR: ms (Microsoft's VREDIR.386 on w16's IFSMGR) or w16 (w16's VREDIR,
# as without). CASE: a script, or vxx. IFSCMP_REF=DIR: Microsoft's results are
# kept there and used again (clicmp.sh's CLICMP_REF does). NAME.w16 beside a
# script: what w16's redirector answers where it differs on purpose; it is
# used with that one only. NAME.ifs: what w16's IFSMGR does on purpose.
# Without any: those of the boot-test case ifsmgr.
# IFSCMP_FILES: more of w16's drivers, as ownrun.sh takes files (FILE=PATH).
# One line per case; exit code = failures.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
dir=$root/tests/scripts/smbcli
# (what differs by itself: addresses in DOS's tables, a name's number)
same() {
    sed -E '/NUL 0: /s/sum [0-9a-f]+//; s/ [0-9]+-[0-9]+-[2-9][0-9] +[0-9]+:[0-9]+[ap]/ today/; /^net 5f81/s/800[1-9]/80../g; /IFS\$HLP\$ at/s/IFS.*//; / 43=.*52=/s/ (49|4a|4b|4c|4d|4e)=../ \1=../g
        s/ (b|c|1[0-9a-f]|2f|30|31|32|33|34|35|36)=(NUL|..)/ \1=../g; s/ (d|e|f|10)=../ \1=../g; s/^space C.*/space/; /^space/!s/[0-9]+ bytes free/free/
        s/^ftime (.: ok ).*/ftime \1/; s/^(    .* )5d9[0-9a-f]+ /\1today /; s/found, sum [0-9a-f]+, then error (0|18)/found/; s/ff then error (0|2)$/ff/; /^temp/s/C:.*//' "$1"
}
# (and here the clock's seconds, events that came at once when the machine was busy and what a new request block has left in it)
vxx() { tr -d '\r' < "$1" | grep -a '^VXX' | grep -v '^VXX 21' | sed -E 's/ same time.*//; s/(event [0-3] fired.*) order [0-9]+/\1/; s/( request( in time)?): .* freed/\1 freed/' |
    awk '/event [0-3] fired/ { print | "sort" ; next } { close("sort"); print }' || :; }
if [ "${1:-}" = -one ]; then            # OUTDIR REFDIR CASE
    out=$2 ref=$3 n=${4#*:} red=w16
    case $4 in ms:*) red=ms ;; ref:*) red=ref ;; esac
    # (a DOS session beside Windows: not with KVM, which loses data the BIOS
    # reads from the disk to a page that is not there: ARCHITECTURE.md 12.52)
    case $n in dosvm | dosend | vfatdos) export QEMU_ACCEL=tcg CLIRUN_SECS="${CLIRUN_SECS:-240}" ;; esac
    port=$((21000 + $(printf %s "$out$4" | cksum | cut -d' ' -f1) % 30000))
    run() {                             # NAME FILES: a run
        script=$n files=$2 ini=
        # (32-bit file access, as Control Panel sets it up; QEMU's disk is taken unchecked)
        case $n in vfat*)
            ini='386Enh:-PagingFile= 386Enh:-MaxPagingFileSize= 386Enh:Paging=0 386Enh:+device=*int13 386Enh:+device=vfat.386 386Enh:+device=*wdctrl 386Enh:32BitDiskAccess=on 386Enh:WDCtrlDrive0=on'
            export CLIRUN_KEEP=1 ;;
        esac
        if [ "$n" = vxx ]; then
            script=small ini='386Enh:+device=vxx.386' files="$files $root/build/dos/VXX.386=WINDOWS/SYSTEM/VXX.386"
        fi
        [ "$n" != svcs ] || ini='386Enh:+device=vxx.386 386Enh:VXXLog=4' files="$files $root/build/dos/VXX.386=WINDOWS/SYSTEM/VXX.386"
        CLIRUN_SECS=${CLIRUN_SECS:-110} CLIRUN_PORT=$port CLIRUN_FILES=$files CLIRUN_SYSINI=$ini "$root/tests/smb/clirun.sh" "$out/$1" "$script" > "$out/$1.txt" 2>&1 || :
        [ "$n" != vxx ] || vxx "$out/$1/run/com1.txt" > "$out/$1/SMBCLI.LOG"
        # (the machine's disk afterwards)
        case $n in vfat*)
            tail -c +32257 "$out/$1/run/hdd.img" > "$out/$1/disk"
            if fsck.fat -n "$out/$1/disk" > "$out/$1/fsck.txt" 2>&1; then echo "disk sound"; else echo "disk damaged"; fi >> "$out/$1/SMBCLI.LOG"
            rm -rf "$out/$1/disk" "$out/$1/run/hdd.img" "$out/$1/run/tree" ;;
        esac
        # (what the driver saw: not what is left in registers, and only how the services end)
        [ "$n" != svcs ] || tr -d '\r' < "$out/$1/run/com1.txt" | grep -aE '^VXX (2[abcd] |0c|drive|own|handler [01])' |
            sed -E 's/ ret [0-9a-f]+//; s/(handler . ).*( ax ....)/\1\2/; s/ (rh|fh|vol|8c|provider) [^ ]+//g; s/ path .*//; s/ (flags|options) [^ ]+//g' | uniq >> "$out/$1/SMBCLI.LOG" || :
        # (what became of the file when its virtual machine ended: the server
        # knows; a file that was only read may be closed there before or after)
        [ "$n" != dosend ] || grep -o ': close .*' "$out/$1/srv.log" | sort >> "$out/$1/SMBCLI.LOG" || :
    }
    if [ $red = ref ]; then             # Microsoft's result, if it is not there
        [ ! -s "$ref/$n.log" ] || [ "$dir/$n.txt" -nt "$ref/$n.log" ] || exit 0
        run "$n.ref" ""
        rm -f "$ref/$n.log"
        grep -q 'did not end' "$out/$n.ref.txt" || cp "$out/$n.ref/SMBCLI.LOG" "$ref/$n.log" 2>/dev/null || :
        exit 0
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
if [ $# = 0 ]; then
    for n in conn files dirs share mslot pipes print lost ifs ifs2 ifs3 ifs4 rap uinfo svcs vfat vfatdos dosvm dosend; do set -- "$@" "ms:$n" "w16:$n"; done
    set -- "$@" w16:vxx
fi
ref=${IFSCMP_REF:-$out/ref}; mkdir -p "$ref"; ref=$(cd "$ref" && pwd)
"$root/tests/mk.sh" build/win386/IFSMGR.386 build/win386/VREDIR.386 build/dos/SMBCLI.EXE build/dos/VXX.386 > /dev/null
# (a machine each, idle most of the time)
jobs() { n=$(($(nproc) / 3)); [ "$n" -ge 4 ] || n=4; [ "$n" -le 12 ] || n=12; echo "$n"; }
# (Microsoft's first: two cases want the same one)
for c; do echo "ref:${c#*:}"; done | sort -u | xargs -P "${IFSCMP_JOBS:-$(jobs)}" -I '{}' "$0" -one "$out" "$ref" '{}'
printf '%s\n' "$@" | xargs -P "${IFSCMP_JOBS:-$(jobs)}" -I '{}' "$0" -one "$out" "$ref" '{}' | tee "$out/result.txt"
exit "$(grep -c '^FAIL' "$out/result.txt")"
