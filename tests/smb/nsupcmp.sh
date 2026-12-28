#!/bin/sh
# w16's VNETSUP.386 (win386/vxd/vnetsup.c) against Windows for Workgroups
# 3.11's, in the reference WfW 3.11 under QEMU: VXZ.386 (tests/vxd/vxz.c)
# must see the same settings, drives and password answers of both, with
# right and wrong settings in SYSTEM.INI, and SMBCLI.EXE the same reports.
#   usage: tests/smb/nsupcmp.sh OUTDIR [CASE...]
# NSUPCMP_REF=DIR: Microsoft's results are kept there and used again.
# One line per case; exit code = failures.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
settings() {
    case $1 in
    plain) ;;
    all) echo 'LANROOT=c:\windows Comment=a_comment_that_is_longer_than_the_48_characters_a_list_has NumDgramBuf=5' \
        'NumWorkBuf=16 SizWorkBuf=4096 KeepConn=60 SessTimeout=30 CharCount=1 CharTime=0 Exclude=5,7 RawBuf=0' \
        'Priority=9000 AutoDisconnect=0 DropTime=5 DirectHost=no MaintainServerList=yes LMAnnounce=yes' \
        'AuditEnabled=true AuditEvents=1f AuditLogSize=999 SlowLanas=2 PrefTrans=1,0,2 M:=\\SRV\DATA' \
        'D:=\\OTHER\SHARE' ;;
    c48) echo Comment=123456789012345678901234567890123456789012345678 ;;
    c49) echo Comment=1234567890123456789012345678901234567890123456789 ;;
    c50) echo Comment=12345678901234567890123456789012345678901234567890 ;;
    words) echo 'DirectHost=on MaintainServerList=auto LMAnnounce=1 AuditEnabled=off AuditEvents= NumDgramBuf=' ;;
    low) echo SessTimeout=9 ;;
    high) echo AuditLogSize=1000 ;;
    bool) echo MaintainServerList=perhaps ;;
    flag) echo LMAnnounce=auto ;;
    list) echo PrefTrans=1,x ;;
    comma) echo Exclude=1, ;;
    lana) echo Exclude=8 ;;
    long) echo Workgroup=ABCDEFGHIJKLMNOP ;;
    *) echo "nsupcmp: no case $1" >&2; exit 2 ;;
    esac
}
if [ "${1:-}" = -one ]; then            # OUTDIR REFDIR CASE
    out=$2 ref=$3 c=$4 ini="386Enh:+device=vxz.386"
    for s in $(settings "$c"); do ini="$ini Network:$s"; done
    port=$((21000 + $(printf %s "$out$c" | cksum | cut -d' ' -f1) % 30000))
    run() {                             # NAME FILES: a run that got to the end of VXZ's part
        for try in 1 2 3; do
            CLIRUN_PORT=$port CLIRUN_ONCE=1 CLIRUN_SECS=${CLIRUN_SECS:-75} CLIRUN_SYSINI=$ini \
                CLIRUN_FILES="$root/build/dos/VXZ.386=WINDOWS/SYSTEM/VXZ.386 $2" \
                "$root/tests/smb/clirun.sh" "$out/$c.$1" "$root/tests/scripts/smblan/nsup.txt" > "$out/$c.$1.txt" 2>&1 || :
            tr -d '\r' < "$out/$c.$1/run/com1.txt" 2>/dev/null | grep -a '^VXZ' > "$out/$c.$1.log" || :
            cat "$out/$c.$1/SMBCLI.LOG" >> "$out/$c.$1.log" 2>/dev/null || :
            ! grep -q '^VXZ end' "$out/$c.$1.log" || [ "$c" != plain -a "$c" != all ] || [ -s "$out/$c.$1/SMBCLI.LOG" ] || continue
            ! grep -q '^VXZ end' "$out/$c.$1.log" || break
        done
    }
    if [ ! -s "$ref/$c.log" ]; then
        run ms ""
        ! grep -q '^VXZ end' "$out/$c.ms.log" || cp "$out/$c.ms.log" "$ref/$c.log"
    fi
    run w16 "$root/build/win386/VNETSUP.386=WINDOWS/SYSTEM/VNETSUP.386"
    if [ ! -s "$ref/$c.log" ]; then echo "FAIL $c: nothing of Microsoft's ($out/$c.ms.txt)"
    elif diff "$ref/$c.log" "$out/$c.w16.log" > "$out/$c.diff"; then echo "ok   $c: $(wc -l < "$ref/$c.log") lines the same"
    else echo "FAIL $c: $(grep -c '^[<>]' "$out/$c.diff") lines differ ($out/$c.diff)"; fi
    exit 0
fi
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=${NSUPCMP_REF:-$out/ref}; mkdir -p "$ref"; ref=$(cd "$ref" && pwd)
[ $# != 0 ] || set -- plain all c48 c49 c50 words low high bool flag list comma lana long
"$root/tests/mk.sh" build/dos/VXZ.386 build/dos/SMBCLI.EXE build/win386/VNETSUP.386 > /dev/null
# (a machine each, idle most of the time)
jobs() { n=$(($(nproc) / 3)); [ "$n" -ge 4 ] || n=4; [ "$n" -le 12 ] || n=12; echo "$n"; }
printf '%s\n' "$@" | xargs -P "${NSUPCMP_JOBS:-$(jobs)}" -I '{}' "$0" -one "$out" "$ref" '{}' | tee "$out/result.txt"
exit "$(grep -c '^FAIL' "$out/result.txt")"
