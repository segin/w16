#!/bin/sh
# What Win32s's W32SYS.DLL hands the task it starts for a Win32 program,
# with Microsoft's W32SYS.DLL and with w16's (win32s/w32sys,
# ARCHITECTURE.md 12.24), on the Win32s reference install
# (.tools/ref/win31s/cdrive: Microsoft's KERNEL, WIN386 and Win32s files;
# only W32SYS.DLL is swapped). W32FW.EXE (tests/win32s/w32f.c, 20 seconds
# in its message loop) runs from WIN.INI run=, the probe TK95
# (tests/apps/tk95.c) from load= finds its task and logs the PDB's FCB
# block, command tail, environment and the block at PDB 62h.
#   usage: tests/win32s/w32sysobs.sh OUTDIR
# OUTDIR/ms.log and OUTDIR/w16.log are TK95's logs; the lines that hold
# addresses (selectors, handles) differ from run to run.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
out=$1
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
mkdir -p "$out/w32f"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -ecc -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32f/w32f.obj" "$root/tests/win32s/w32f.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/w32f/W32FW.EXE" file "$out/w32f/w32f.obj" \
    option start=_w32fmain library kernel32,user32 libpath "$W/lib386/nt"
for v in ms w16; do
    set --
    [ $v = w16 ] && set -- -f "$root/build/dos/W32SYS.DLL=WINDOWS/SYSTEM/W32SYS.DLL"
    rm -rf "$out/$v"
    # (TK95 waits up to 60 s for the task with its log open: a quiet log
    # is no end)
    DROPIN_WSECS=70 DROPIN_REF=$ref "$root/tests/dropin.sh" -3 -r -c 'WIN /3' -t 240 \
        -W TK95.LOG -o "$out/$v" -f "$out/w32f/W32FW.EXE=W32FW.EXE" \
        -f "$root/build/dos/TK95.EXE=TK95.EXE" -i 'WIN.INI:windows:load=C:\TK95.EXE' \
        -i 'WIN.INI:windows:run=C:\W32FW.EXE' "$@" > "$out/$v.txt" 2>&1 &
done
wait
for v in ms w16; do
    if [ -f "$out/$v/c/TK95.LOG" ]; then tr -d '\r' < "$out/$v/c/TK95.LOG" > "$out/$v.log"
    else : > "$out/$v.log"; fi
    echo "== $v"; cat "$out/$v.log"
done
