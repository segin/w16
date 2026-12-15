#!/bin/sh
# W32WS (tests/win32s/w32ws.c: WSOCK32) built, then run under QEMU on 3.1
# with Microsoft's Win32s (ref) and on w16's own (own), each with the fake
# WINSOCK.DLL (tests/win32s/wsfake.c) in the Windows directory (W32WSRUN_NOWS=1:
# without one); each run's C:\W32WS.LOG and C:\W32WS.WSF kept in
# OUTDIR/<which>, and with both, compared.
#   usage: tests/win32s/w32wsrun.sh OUTDIR [ref|own]   (default both)
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 which=${2:-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
make -C "$root" build/tests/WINSOCK.DLL >/dev/null
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32ws.obj" "$root/tests/win32s/w32ws.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32WS.EXE" file "$out/w32ws.obj" option start=_w32wsmain \
    library kernel32,user32 libpath "$W/lib386/nt"
for k in ref own; do
    [ "$which" = both ] || [ "$which" = $k ] || continue
    # (the Windows directory: the reference's WINDOWS, w16's W16)
    if [ $k = ref ]; then set -- OWNRUN_REF=1; wd=WINDOWS; else set --; wd=W16; fi
    files=
    [ -n "${W32WSRUN_NOWS:-}" ] || files="-- $root/build/tests/WINSOCK.DLL=$wd/WINSOCK.DLL"
    # W32WSRUN_ASYNC=1: WINSOCK's asynchronous answers waited for too (3.1's
    # WSOCK32 ends the program when one comes: w16's alone, then)
    if [ -n "${W32WSRUN_ASYNC:-}" ]; then : > "$out/W32WS.ASY"; files="$files $out/W32WS.ASY"; fi
    # shellcheck disable=SC2086
    [ -z "${W32WSRUN_NOWS:-}" ] || set -- "$@" OWNRUN_KEYS="60:ret"
    env "$@" OWNRUN_SECS=${W32WSRUN_SECS:-120} "$root/tests/win32s/ownrun.sh" "$out/$k" "$out/W32WS.EXE" $files \
        > "$out/$k.txt" 2>&1 || true
done
[ "$which" = both ] || exit 0
bad=0
for f in W32WS.LOG W32WS.WSF; do
    [ -f "$out/ref/$f" ] || continue
    if cmp -s "$out/ref/$f" "$out/own/$f"; then echo "ok   $f as 3.1's"
    else echo "FAIL $f: $(diff "$out/ref/$f" "$out/own/$f" 2>/dev/null | grep -c '^<') lines differ"; bad=1; fi
done
exit $bad
