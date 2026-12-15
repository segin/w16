#!/bin/sh
# W32OD (tests/win32s/w32od.c): OLEDLG's dialogs under the Win32s
# reference install (ref) and w16's own Win32s (own), with Microsoft's
# 16-bit OLE 2 from the reference install (OWNRUN_OLE2) and SHARE; each
# run's C:\W32OD.LOG and screen kept, the logs compared.
#   usage: tests/win32s/w32odrun.sh OUTDIR [ref|own]   (default both)
# W32ODRUN_SECS: each run's time (default 120). W32ODRUN_SHOW=N: dialog N
# left up for the screen (1 Insert Object, 2 Change Icon, 3 Convert, ...).
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 which=${2:-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32od.obj" "$root/tests/win32s/w32od.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32OD.EXE" file "$out/w32od.obj" option start=_w32odmain \
    library kernel32,user32,gdi32,ole32,oledlg libpath "$W/lib386/nt"
for k in ref own; do
    [ "$which" = both ] || [ "$which" = $k ] || continue
    if [ $k = ref ]; then set -- OWNRUN_REF=1 OWNRUN_W16FONTS=1; else set --; fi
    # W32ODRUN_SHOW=N: that dialog left up for the screen ([w32od] show=)
    [ -z "${W32ODRUN_SHOW:-}" ] || set -- "$@" OWNRUN_WININI="w32od:show=$W32ODRUN_SHOW"
    env "$@" OWNRUN_OLE2=1 OWNRUN_SHARE=1 OWNRUN_SECS=${W32ODRUN_SECS:-120} \
        "$root/tests/win32s/ownrun.sh" "$out/$k" "$out/W32OD.EXE" > "$out/$k.txt" 2>&1 || true
done
for k in ref own; do
    [ -f "$out/$k/W32OD.LOG" ] && tr -d '\r' < "$out/$k/W32OD.LOG" > "$out/$k.log"
done
if [ -f "$out/ref.log" ] && [ -f "$out/own.log" ]; then
    diff "$out/ref.log" "$out/own.log" > "$out/diff.txt" && echo "w32odrun: logs identical" \
        || echo "w32odrun: $(grep -c '^[<>]' "$out/diff.txt") lines differ ($out/diff.txt)"
fi
