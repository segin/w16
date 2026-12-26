#!/bin/sh
# Observe Win32s 1.30c's WIN32S16.DLL at run time on Windows 3.1 (the
# Win32s reference install, .tools/ref/win31s/cdrive: Microsoft's WIN386,
# W32S.386 and Win32s files) with w16's KRNL386, whose import trace
# ([w16] trace=, ARCHITECTURE.md 9.4, docs/w16-settings.md) logs the calls
# while W32M (tests/win32s/w32m.c, w16's own Win32 probe) runs. For w16's
# own WIN32S16 (win32s/win32s16, ARCHITECTURE.md 12.23): what it is called
# with and what it calls. Microsoft's files are only run, never read.
#   usage: tests/win32s/w32s16obs.sh OUTDIR [RUN ...]   (default: in out)
#     in    every call into WIN32S16 (trace=WIN32S16.*) by the modules that
#           import it or get its procedures with GetProcAddress, with
#           results: OUTDIR/in.log
#     out   WIN32S16's own calls to KERNEL (not InitTask: its registers do
#           not survive the trace thunk), USER and GDI (tracefrom=WIN32S16),
#           with results, and every call through a VxD's API entry
#           (vxdlog=1: W32S.386's): OUTDIR/out.log
#     outk  the same for KERNEL alone, outu for USER and GDI alone, each
#           with the 32 bytes at a call's far pointer after its result
#           (tracedump=16: the strings it passes)
# Each log is the debuglog (with int21log=1, which also makes the trace
# write each call there as it happens).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
out=$1; shift
runs=${*:-in out}
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
mkdir -p "$out/w32m"
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -ecc -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32m/w32m.obj" "$root/tests/win32s/w32m.c"
nasm -f obj -o "$out/w32m/w32mx.obj" "$root/tests/win32s/w32mx.asm"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/w32m/W32M.EXE" file "$out/w32m/w32m.obj","$out/w32m/w32mx.obj" \
    option start=_w32mmain library kernel32,user32,gdi32 libpath "$W/lib386/nt"
for r in $runs; do
    case $r in
    in)  set -- -i 'w16:trace=WIN32S16.*' ;;
    out) set -- -i 'w16:trace=KERNEL.*,!KERNEL.91,USER.*,GDI.*' -i w16:tracefrom=WIN32S16 \
             -i w16:vxdlog=1 ;;
    outk) set -- -i 'w16:trace=KERNEL.*,!KERNEL.91' -i w16:tracefrom=WIN32S16 \
             -i w16:vxdlog=1 -i w16:tracedump=16 ;;
    outu) set -- -i 'w16:trace=USER.*,GDI.*' -i w16:tracefrom=WIN32S16 -i w16:tracedump=16 ;;
    *) echo "w32s16obs: unknown run $r" >&2; exit 2 ;;
    esac
    rm -rf "$out/$r"
    DROPIN_REF=$ref "$root/tests/dropin.sh" -3 -c 'WIN /3' -t "${W32S16OBS_SECS:-300}" \
        -W W32M.END -o "$out/$r" -f "$out/w32m/W32M.EXE=W32M.EXE" \
        -i 'WIN.INI:windows:run=C:\W32M.EXE' -i w16:traceret=1 -i w16:int21log=1 \
        -i 'w16:debuglog=C:\W16DBG.LOG' "$@" > "$out/$r.txt" 2>&1 || true
    if [ -f "$out/$r/c/W16DBG.LOG" ]; then tr -d '\r' < "$out/$r/c/W16DBG.LOG" > "$out/$r.log"
    else : > "$out/$r.log"; fi
    [ -f "$out/$r/c/W32M.LOG" ] && tr -d '\r' < "$out/$r/c/W32M.LOG" > "$out/$r-w32m.log"
    echo "$r: $(wc -l < "$out/$r.log") lines ($out/$r.log); W32M $(grep -c '^W32M end' "$out/$r-w32m.log" 2>/dev/null || echo 0) end"
done
