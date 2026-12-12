#!/bin/sh
# W32CRT (tests/win32s/w32crt.c: Win32s's CRTDLL through GetProcAddress)
# built, then run under QEMU on Windows 3.1 with Microsoft's Win32s (the
# reference install) and on w16's own Win32s, and the logs compared, but
# for what cannot match: _iob's contents (on 3.1 not the streams a program
# gets, whose FILEs live elsewhere; w16's _iob is the FILE array) and the
# command line's address (_acmdln_dll); and setlocale's named locale and
# localeconv after it (w16's KERNEL32 knows English (United States) alone,
# 3.1's Win32s German too).
#   usage: tests/win32s/w32crtrun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -zro -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32crt.obj" "$root/tests/win32s/w32crt.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32CRT.EXE" file "$out/w32crt.obj" option start=_w32crtmain \
    library kernel32,user32 libpath "$W/lib386/nt"
OWNRUN_REF=1 OWNRUN_SECS=${W32CRTRUN_SECS:-60} \
    "$root/tests/win32s/ownrun.sh" "$out/ref" "$out/W32CRT.EXE" > /dev/null 2>&1 || true
OWNRUN_SECS=${W32CRTRUN_SECS:-60} "$root/tests/win32s/ownrun.sh" "$out/own" "$out/W32CRT.EXE" > /dev/null 2>&1 || true
for d in ref own; do
    tr -d '\r' < "$out/$d/W32CRT.LOG" 2>/dev/null |
        grep -v '^iob\|^fileno\.iob\|^fileno\.after\|^data\._iob\|^data\._acmdln_dll\|^setlocale\.x\|^lconv\.' > "$out/$d.log" || true
done
if [ -s "$out/ref.log" ] && cmp -s "$out/ref.log" "$out/own.log"; then
    echo "ok   W32CRT: w16's own CRTDLL as 3.1's ($(wc -l < "$out/ref.log") lines)"
else
    echo "FAIL W32CRT: the logs differ ($out/ref.log, $out/own.log)"
    diff "$out/ref.log" "$out/own.log" | head -40
    exit 1
fi
