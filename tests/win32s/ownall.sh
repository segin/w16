#!/bin/sh
# W32ALL (tests/win32s/w32all.c) on w16's own Win32s under QEMU
# (tests/win32s/ownrun.sh): run after run, each from the function after the
# last one logged ([w32all] from=), until W32ALL.END. OUTDIR/w32all.log: the
# log, OUTDIR/stops.txt: the functions a run ended at (a hang or a crash).
#   usage: tests/win32s/ownall.sh OUTDIR [FROM]   (W32ALL.EXE: build/w32allb)
# OWNALL_EXE: another W32ALL.EXE (e.g. built with W32ALL_LIBS);
# OWNALL_SYSINI: SYSTEM.INI settings (as ownrun.sh's OWNRUN_SYSINI).
# OWNALL_SECS: each run's limit (default 300); OWNALL_WININI: more WIN.INI
# settings (e.g. w32all:to=1051, KERNEL32 alone).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 from=${2:-0}
exe=${OWNALL_EXE:-$root/build/w32allb/W32ALL.EXE}
[ -f "$exe" ] || { echo "no $exe (tests/win32s/w32allrun.sh -b)"; exit 2; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
: > "$out/stops.txt"
[ "$from" = 0 ] && : > "$out/w32all.log"
export MTOOLS_SKIP_CHECK=1
while :; do
    OWNRUN_SYSINI="${OWNALL_SYSINI:-}" OWNRUN_SECS=${OWNALL_SECS:-300} OWNRUN_WININI="w32all:from=$from ${OWNALL_WININI:-}" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$exe" > /dev/null 2>&1 || true
    mtype -i "$out/run/hdd.img@@32256" ::W32ALL.LOG 2>/dev/null | tr -d '\r' > "$out/part.log" || true
    cat "$out/part.log" >> "$out/w32all.log"
    if mdir -i "$out/run/hdd.img@@32256" ::W32ALL.END > /dev/null 2>&1; then
        echo "done: $(wc -l < "$out/w32all.log") lines"
        break
    fi
    line=$(tail -n 1 "$out/part.log")
    last=$(echo "$line" | cut -d' ' -f1)
    # the function that hung or crashed: the last one logged if its line has
    # no result (W32ALL writes the name before the call), else the next
    if [ -z "$last" ]; then stop=$from
    elif echo "$line" | grep -Eq 'absent$|\] [0-9A-F]{8} [0-9A-F]{8} [0-9A-F]{8} ?$'; then
        stop=$(( 0x$last + 1 ))
    else
        stop=$(( 0x$last ))
    fi
    echo "$(printf '%08X' "$stop")" >> "$out/stops.txt"
    from=$((stop + 1))
    echo "stopped at $(printf '%08X' "$stop"), on from $from"
done
