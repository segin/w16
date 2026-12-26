#!/bin/sh
# w32dl.sh - DllMain for programs that share DLLs (tests/win32s/w32dl.c):
# Win32s 1.30c on its reference install and w16's own Win32s on its tree.
#   usage: tests/win32s/w32dl.sh OUTDIR [ref | own]...   (default both)
# OUTDIR/ref.log, own.log, dl.diff; "ok" or "FAIL" lines.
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
PATH=$W/binl64:$PATH WATCOM=$W; export PATH WATCOM
cd "$out"
for p in B A C 0; do
    case $p in 0) d=0 ;; *) d="'$p'" ;; esac
    wcc386 -q -bt=nt -zl -s -3s -ox -i="$W/h" -i="$W/h/nt" "-dPART=$d" -fo="w32d$p.obj" "$root/tests/win32s/w32dl.c"
done
lk() { wlink option quiet libpath "$W/lib386/nt" library kernel32,user32 "$@"; }
lk system nt_dll option "start='_dll_start@12'" name W32DB.DLL file w32dB.obj export "fb='_fb@0'"
wlib -q -n b.lib +W32DB.DLL
lk system nt_dll option "start='_dll_start@12'" name W32DA.DLL file w32dA.obj library b.lib export "fa='_fa@0'"
wlib -q -n a.lib +W32DA.DLL
lk system nt_dll option "start='_dll_start@12'" name W32DC.DLL file w32dC.obj export "fc='_fc@0'"
lk system nt_win runtime windows=3.10 option start=_start name W32D1.EXE file w32d0.obj library a.lib
cp W32D1.EXE W32D2.EXE
for v in ${*:-ref own}; do
    rm -rf "$out/$v"
    set -- -3 -c 'WIN /3' -t "${SECS:-200}" -W W32DL.END -s "$out/$v.png" -o "$out/$v" -i 'WIN.INI:windows:run=C:\W32D1.EXE C:\W32D2.EXE'
    for f in W32D1.EXE W32D2.EXE W32DA.DLL W32DB.DLL W32DC.DLL; do set -- "$@" -f "$out/$f=$f"; done
    if [ "$v" = ref ]; then
        DROPIN_WSECS=6 DROPIN_REF=$ref "$root/tests/dropin.sh" -r "$@" > "$out/$v.txt" 2>&1 || true
    else
        set -- "$@" -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386'
        for f in W32SYS.DLL WIN32S16.DLL; do set -- "$@" -f "$root/build/dos/$f=W16/SYSTEM/$f"; done
        for f in WIN32S.EXE W32SKRNL.DLL USER32.DLL; do
            [ -f "$root/build/dos/$f" ] || make -C "$root" "build/dos/$f" > /dev/null
            set -- "$@" -f "$root/build/dos/$f=W16/SYSTEM/WIN32S/$f"
        done
        DROPIN_WSECS=6 "$root/tests/dropin.sh" -T "$root/build/w16" "$@" > "$out/$v.txt" 2>&1 || true
    fi
    tr -d '\r' < "$out/$v/c/W32DL.LOG" > "$out/$v.log" 2>/dev/null || : > "$out/$v.log"
    rm -rf "$out/$v"
    grep -q '^1: exe end' "$out/$v.log" || echo "FAIL $v: W32D1 did not end ($out/$v.log)"
done
if [ -s "$out/ref.log" ] && [ -s "$out/own.log" ]; then
    if diff "$out/ref.log" "$out/own.log" > "$out/dl.diff"; then
        echo "ok   w32dll: DllMain as Win32s calls it ($(wc -l < "$out/ref.log") lines)"
    else echo "FAIL w32dll: differs ($out/dl.diff)"; fi
fi
