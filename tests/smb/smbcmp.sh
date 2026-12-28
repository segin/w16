#!/bin/sh
# w16's file server (win386/vserver, build/win386/VSERVER.386) against
# Windows for Workgroups 3.11's own, in the same reference WfW 3.11: the
# same SMB requests (tests/smb/smbprobe.py) must bring the same replies,
# and SERVER's API the same answers (SMBSHARE.EXE's log). What varies is
# masked there. Two scenarios differ on purpose and are checked on w16's
# server alone: times (all must work) and escape (names that lead out of the
# share: all must be refused).
#   usage: tests/smb/smbcmp.sh OUTDIR [SCENARIO...]
# SMBCMP_REF=DIR: an earlier run's OUTDIR/ms in place of a new one.
# Prints one line per scenario; exit code = failures. The scenario events is
# compared by what the event log has of it (AUDIT.LOG).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1; shift
mkdir -p "$out"
out=$(cd "$out" && pwd)
# (files last: Microsoft's server takes no new session after it)
[ $# -gt 0 ] || set -- negotiate echo tree rap dirs search andx shares raw wmpx spool locks times escape events files
export SMBRUN_SYSINI="network:AuditEnabled=1 network:AuditEvents=3FF network:AuditLogSize=64 ${SMBRUN_SYSINI:-}"
"$root/tests/mk.sh" build/win386/VSERVER.386 build/dos/SMBSHARE.EXE > /dev/null
if [ -n "${SMBCMP_REF:-}" ]; then
    [ "$SMBCMP_REF" = "$out/ms" ] || { rm -rf "$out/ms"; cp -r "$SMBCMP_REF" "$out/ms"; }
else
    "$root/tests/smb/smbrun.sh" "$out/ms" "$@" > "$out/ms.txt"
fi
SMBRUN_VSERVER=$root/build/win386/VSERVER.386 "$root/tests/smb/smbrun.sh" "$out/w16" "$@" > "$out/w16.txt"
rm -f "$out"/*/run/hdd.img
fails=0
for n in "$@"; do
    for k in ms w16; do
        awk -v n="$n" '/^== /{p = $2 == n} p' "$out/$k/smb.txt" > "$out/$n.$k"
        # (connections and wrong passwords: which ends of connections
        # refused for their device Microsoft's has varies)
        [ "$n" != events ] || python3 "$root/tests/smb/auditread.py" "$out/$k/AUDIT.LOG" |
            sed -n "s/^\([24]: [0-9a-f]* 'EV[^']*' '[^']*' '[^']*'\).*/\1/p" >> "$out/$n.$k"
    done
    case $n in times|escape)
        want=' err 0/0 '; [ "$n" = times ] || want=' err [1-9]'
        all=$(grep -c ': cmd ' "$out/$n.w16" || :)
        # (the connection itself works in both)
        good=$(grep ': cmd ' "$out/$n.w16" | grep -v '^tcon' | grep -c "$want" || :)
        cons=$(grep -c '^tcon' "$out/$n.w16" || :)
        if [ "$good" -gt 3 ] && [ $((good + cons)) = "$all" ]; then
            echo "ok   $n: $good replies as w16's should be"
        else
            echo "FAIL $n: $good of $((all - cons)) replies as they should be ($out/$n.w16)"; fails=$((fails + 1))
        fi
        continue ;;
    esac
    if [ "$(wc -l < "$out/$n.ms")" -lt 2 ] || grep -q '^scenario ended' "$out/$n.ms"; then
        echo "FAIL $n: Microsoft's server did not finish it ($out/$n.ms)"; fails=$((fails + 1))
    elif diff "$out/$n.ms" "$out/$n.w16" > "$out/$n.diff"; then
        echo "ok   $n: $(grep -c '^[^=]' "$out/$n.ms") replies the same"
    else
        echo "FAIL $n: $(grep -c '^>' "$out/$n.diff") replies differ ($out/$n.diff)"; fails=$((fails + 1))
    fi
done
# the API: an empty block's leavings after an error are not compared
for k in ms w16; do
    sed -n '/^SMBT add/,/^ready/p' "$out/$k/SMBSHARE.LOG" 2>/dev/null | tr -d '\r' |
        sed -E '/= (0906|00EA) /s/ [0-9A-F]*$//' > "$out/api.$k"
done
if [ "$(wc -l < "$out/api.ms")" -gt 20 ] && diff "$out/api.ms" "$out/api.w16" > "$out/api.diff"; then
    echo "ok   api: $(wc -l < "$out/api.ms") calls answered the same"
else
    echo "FAIL api: $(grep -c '^>' "$out/api.diff") answers differ ($out/api.diff)"; fails=$((fails + 1))
fi
exit $fails
