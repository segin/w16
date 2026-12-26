#!/bin/sh
# w32mg.sh - messages between 16-bit USER and Win32 programs
# (tests/win32s/w32mg.c): Win32s 1.30c on its reference install, w16's own
# Win32s on its tree.
#   usage: tests/win32s/w32mg.sh OUTDIR [ref | own]...   (default both)
# OUTDIR/ref.log, own.log, mg.diff; "ok" or "FAIL" lines.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
out=$1; shift
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
(
    PATH=$W/binl64:$PATH WATCOM=$W; export PATH WATCOM
    cd "$out"
    wcc386 -q -bt=nt -zl -s -3s -ox -i="$W/h" -i="$W/h/nt" -fo=w32mg.obj "$root/tests/win32s/w32mg.c"
    wlink option quiet system nt_win runtime windows=3.10 option start=_start name W32MG.EXE file w32mg.obj \
        library kernel32,user32,gdi32 libpath "$W/lib386/nt"
)
for v in ${*:-ref own}; do
    rm -rf "$out/$v"
    set -- -3 -c 'WIN /3' -t "${SECS:-150}" -W W32MG.END -s "$out/$v.png" -o "$out/$v" \
        -f "$out/W32MG.EXE=W32MG.EXE" -i 'WIN.INI:windows:run=C:\W32MG.EXE'
    if [ "$v" = ref ]; then
        DROPIN_REF=$ref "$root/tests/dropin.sh" -r "$@" > "$out/$v.txt" 2>&1 || true
    else
        set -- "$@" -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386'
        for f in W32SYS.DLL WIN32S16.DLL; do set -- "$@" -f "$root/build/dos/$f=W16/SYSTEM/$f"; done
        for f in WIN32S.EXE W32SKRNL.DLL USER32.DLL GDI32.DLL; do
            [ -f "$root/build/dos/$f" ] || make -C "$root" "build/dos/$f" > /dev/null
            set -- "$@" -f "$root/build/dos/$f=W16/SYSTEM/WIN32S/$f"
        done
        "$root/tests/dropin.sh" -T "$root/build/w16" "$@" > "$out/$v.txt" 2>&1 || true
    fi
    tr -d '\r' < "$out/$v/c/W32MG.LOG" > "$out/$v.log" 2>/dev/null || : > "$out/$v.log"
    rm -rf "$out/$v"
    grep -q '^T end' "$out/$v.log" || echo "FAIL $v: W32MG did not end ($out/$v.log)"
done
if [ -s "$out/ref.log" ] && [ -s "$out/own.log" ]; then
    # Left out of both: the scroll bar's part (Win32s passes its parameters
    # on unconverted, so that SBM_SETRANGE from Win32 code sets a wrong
    # range; w16 converts them), the word-break procedure (never called on
    # 3.1, EM_GETWORDBREAKPROC 0), pointers and handles without a name, and
    # what differs in 16-bit USER already: a default size in WM_CREATE's
    # CREATESTRUCT, WM_MEASUREITEM's unused item, the order of a comparison,
    # the combo box's own messages to itself, when a new dialog selects
    # its first field's text.
    for v in ref own; do
        sed -e '/^T scroll bar/,/^T owner/d' -e '/break/d' -e '/^plain create/d' -e '/^plain owner \(2C\|39\)/d' \
            -e '/^T dialog/,/^T sent/{/^edit 0B1/d}' -e '/^combo 15[67]/d' -e 's/^edit 0B0 .*/edit 0B0/' -e 's/^\(kid. 222 kid1\) [0-9A-F]*$/\1 H/' \
            -e 's/ 086 0 [1-9A-F][0-9A-F]*$/ 086 0 H/' "$out/$v.log" > "$out/$v.cmp"
    done
    for l in 'range = 3 28' 'pos = 11 11' "break 's' n 15 code 0" 'getbreak = 1 0'; do
        grep -qx "$l" "$out/own.log" || echo "FAIL own: no \"$l\" ($out/own.log)"
    done
    if diff "$out/ref.cmp" "$out/own.cmp" > "$out/mg.diff"; then
        echo "ok   w32msg: messages as Win32s converts them ($(wc -l < "$out/ref.log") lines)"
    else echo "FAIL w32msg: $(grep -c '^[<>]' "$out/mg.diff") lines differ ($out/mg.diff)"; fi
fi
