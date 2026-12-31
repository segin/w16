#!/bin/sh
# w16's redirector (win386/vredir, build/win386/VREDIR.386) against Windows
# for Workgroups 3.11's own, in the same reference WfW 3.11: the same calls
# of a program (tests/scripts/smbcli, SMBCLI.EXE) must have the same
# results. The requests the server got from each are left beside them
# (NAME.ms.srv, NAME.w16.srv): they need not be the same.
#   usage: tests/smb/clicmp.sh OUTDIR [SCRIPT...]
# CLICMP_REF=DIR: Microsoft's results are kept there and used again.
# CLICMP_JOBS: scripts at once (a third of the host's threads, 4 to 12). NAME.w16 beside a script: what w16's
# must answer where it differs on purpose; Microsoft's is not asked then.
# Prints one line per script; exit code = failures.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
dir=$root/tests/scripts/smbcli
if [ "${1:-}" = -one ]; then            # one script: OUTDIR NAME REFDIR
    out=$2 n=$3 ref=$4
    port=$((21000 + $(printf %s "$out$n" | cksum | cut -d' ' -f1) % 30000))
    if [ -f "$dir/$n.w16" ]; then : > "$ref/$n.log"
    elif [ ! -s "$ref/$n.log" ] || [ "$dir/$n.txt" -nt "$ref/$n.log" ]; then
        CLIRUN_PORT=$port "$root/tests/smb/clirun.sh" "$out/$n.ms" "$n" > "$out/$n.ms.txt" 2>&1 || :
        rm -f "$ref/$n.log"
        # (kept only when Windows ended: the script was done)
        grep -q 'did not end' "$out/$n.ms.txt" || cp "$out/$n.ms/SMBCLI.LOG" "$ref/$n.log" 2>/dev/null || :
        cp "$out/$n.ms/srv.log" "$ref/$n.srv" 2>/dev/null || :
        rm -rf "$out/$n.ms/run/tree" "$out/$n.ms/run/hdd.img"
    fi
    CLIRUN_PORT=$port CLIRUN_VREDIR=$root/build/win386/VREDIR.386 \
        "$root/tests/smb/clirun.sh" "$out/$n.w16" "$n" > "$out/$n.w16.txt" 2>&1 || :
    touch "$out/$n.w16/SMBCLI.LOG"
    grep 'did not end' "$out/$n.w16.txt" >> "$out/$n.w16/SMBCLI.LOG" || :
    cp "$ref/$n.srv" "$out/$n.ms.srv" 2>/dev/null || :
    cp "$out/$n.w16/srv.log" "$out/$n.w16.srv" 2>/dev/null || :
    # (a name's number at the transport varies)
    [ -f "$ref/$n.log" ] || : > "$ref/$n.log"
    sed '/^net 5f81/s/800[1-9]/80../g' "$ref/$n.log" > "$out/$n.want"
    sed '/^net 5f81/s/800[1-9]/80../g' "$out/$n.w16/SMBCLI.LOG" > "$out/$n.got"
    want=$out/$n.want
    [ ! -f "$dir/$n.w16" ] || want=$dir/$n.w16
    if [ ! -f "$want" ] || [ "$(wc -l < "$want")" -lt 3 ]; then echo "FAIL $n: no result of Microsoft's ($out/$n.ms)"
    elif diff "$want" "$out/$n.got" > "$out/$n.diff"; then
        if [ "$want" = "$out/$n.want" ]; then echo "ok   $n: $(wc -l < "$want") lines the same"
        else echo "ok   $n: $(wc -l < "$want") lines as w16's should be"; fi
    else echo "FAIL $n: $(grep -c '^>' "$out/$n.diff" || :) lines differ ($out/$n.diff)"; fi
    exit 0
fi
out=$1; shift
mkdir -p "$out"
out=$(cd "$out" && pwd)
if [ $# = 0 ]; then
    # (ifs*, dosvm, dosend: about the file system manager, vfat*: about the
    # machine's own disk; ifscmp.sh)
    for f in "$dir"/[!i]*.txt; do case $f in */vfat*) continue ;; esac; [ -f "${f%.txt}.bat" ] || set -- "$@" "$(basename "$f" .txt)"; done
fi
ref=${CLICMP_REF:-$out/ref}
mkdir -p "$ref"
ref=$(cd "$ref" && pwd)
"$root/tests/mk.sh" build/win386/VREDIR.386 build/dos/SMBCLI.EXE > /dev/null
# (a machine each, idle most of the time)
jobs() { n=$(($(nproc) / 3)); [ "$n" -ge 4 ] || n=4; [ "$n" -le 12 ] || n=12; echo "$n"; }
printf '%s\n' "$@" | xargs -P "${CLICMP_JOBS:-$(jobs)}" -I '{}' "$0" -one "$out" '{}' "$ref" | tee "$out/result.txt"
exit "$(grep -c '^FAIL' "$out/result.txt")"
