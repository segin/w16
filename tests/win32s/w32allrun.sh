#!/bin/sh
# Build W32ALL.EXE (tests/win32s/w32all.c: every KERNEL32, USER32 and GDI32
# function called once with zeroed arguments) into OUTDIR and run it on the
# Win32s reference install (3.1 with Microsoft's Win32s; DOSBox-X):
# OUTDIR/w32all.log. With -b, only build (OUTDIR/W32ALL.EXE, for
# tests/win32s/gdbtrace.sh: GDBTRACE_FILES, GDBTRACE_EXEC).
#   usage: tests/win32s/w32allrun.sh [-b] OUTDIR [dropin.sh options]
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
build=
[ "${1:-}" = -b ] && { build=1; shift; }
out=$1; shift
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
python3 "$root/tools/mkw32all.py" "$out/w32allfn.h"
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -ecc -i="$W/h" -i="$W/h/nt" -i="$out" \
    -fo="$out/w32all.obj" "$root/tests/win32s/w32all.c"
nasm -f obj -o "$out/w32allx.obj" "$root/tests/win32s/w32allx.asm"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32ALL.EXE" file "$out/w32all.obj","$out/w32allx.obj" \
    option start=_w32allmain library kernel32,user32 libpath "$W/lib386/nt"
[ -n "$build" ] && exit 0
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
# a run that hangs on a function goes on after it in a new run (W32ALL.LOG
# kept: [w32all] from=), at most W32ALL_TRIES runs; that function's line
# then has no result; a run that logs nothing new (DOSBox-X crashed, as
# KERNEL32.UnhandledExceptionFilter makes it) goes on one function further.
# W32ALL_FROM, W32ALL_TO: the table's indexes to start at and stop before
# W32ALL_TREE=1: on w16's install tree (its KERNEL, USER, GDI, WIN386 and
# W32S device) with Win32s's files from the reference install, as
# tests/win32s/w32mrun.sh's tree part; else on the reference install
where=
if [ -n "${W32ALL_TREE:-}" ]; then
    set -- -T "$root/build/w16" -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL=W16/SYSTEM/W32SYS.DLL" "$@"
    for f in WIN32S16.DLL WINMM16.DLL WIN32S.INI; do
        set -- -f "$ref/WINDOWS/SYSTEM/$f=W16/SYSTEM/$f" "$@"
    done
    for f in $(cd "$ref/WINDOWS/SYSTEM/WIN32S" && ls); do
        set -- -f "$ref/WINDOWS/SYSTEM/WIN32S/$f=W16/SYSTEM/WIN32S/$f" "$@"
    done
    set -- "$@" -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386' -i 'boot:drivers=mmsystem.dll winmm16.dll'
else
    where=1
fi
from=${W32ALL_FROM:-0} try=0 log="$out/w32all.log"
# a run from W32ALL_FROM adds to the log that is there (the probe opens
# it at its end when [w32all] from= is not 0)
[ "$from" != 0 ] && [ -f "$log" ] || : > "$log"
while [ $try -lt "${W32ALL_TRIES:-40}" ]; do
    try=$((try + 1))
    rm -rf "$out/run"
    DROPIN_REF=${where:+$ref} "$root/tests/dropin.sh" -3 ${where:+-r} -c 'WIN /3' -t "${W32ALL_SECS:-900}" -W W32ALL.END \
        -o "$out/run" -f "$out/W32ALL.EXE=W32ALL.EXE" -f "$log=W32ALL.LOG" \
        -i 'WIN.INI:windows:run=C:\W32ALL.EXE' -i "WIN.INI:w32all:from=$from" -i "WIN.INI:w32all:to=${W32ALL_TO:-0}" "$@" \
        > "$out/run$try.txt" 2>&1 || true
    tr -d '\r' < "$out/run/c/W32ALL.LOG" > "$log.new" 2>/dev/null || break
    mv "$log.new" "$log"
    [ -f "$out/run/c/W32ALL.END" ] && break
    # the last function begun (a line of its own after "hung" lines)
    last=$(grep -E '^[0-9A-F]{8} ' "$log" | tail -1 | cut -d' ' -f1)
    # nothing new logged (DOSBox-X itself crashed, losing the lines not
    # yet on its disk): one function further each time
    if [ -n "$last" ] && [ $(( 0x$last + 1 )) -gt "$from" ]; then
        from=$(( 0x$last + 1 ))
    else
        from=$(( from + 1 ))
    fi
    echo "run $try: hung at $(grep -E '^[0-9A-F]{8} ' "$log" | tail -1 | cut -d' ' -f2); on from $from"
    # the hung line ended, so that the next run's lines start lines of
    # their own (they ran into it, and every run started again there)
    printf 'hung\n' >> "$log"
done
echo "$(wc -l < "$log") functions logged ($log); $(grep -vc ' absent$' "$log") present; $try runs"
