#!/bin/sh
# w32syscall.sh - W32SYS.DLL's exports asked by probe TK104
# (tests/apps/tk104.c), Microsoft's and w16's in its place, on the Win32s
# reference install (.tools/ref/win31s/cdrive; ARCHITECTURE.md 12.24).
#   usage: tests/win32s/w32syscall.sh OUTDIR [exec=PATH | err=N]
# W32SYSCALL_WIN='WIN /S' another start of Windows; W32SYSCALL_NODEV=1
# without the W32S.386 line in SYSTEM.INI.
# OUTDIR/ms.log, w16.log; with exec= or err= (a box waits for a key)
# the screens too, ms.png, w16.png.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
out=$1; mode=${2:-}
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
python3 "$root/tests/win32s/w32sysin.py" "$out/pt"
set -- -f "$root/build/dos/TK104.EXE=TK104.EXE" -i 'WIN.INI:windows:load=C:\TK104.EXE'
for f in "$out"/pt/*; do set -- "$@" -f "$f=PT/$(basename "$f")"; done
[ -z "$mode" ] || set -- "$@" -i "WIN.INI:TK104:$mode"
[ -z "${W32SYSCALL_NODEV:-}" ] || grep -a -v -i 'w32s\.386' "$ref/WINDOWS/SYSTEM.INI" > "$out/system.ini"
for v in ms w16; do
    rm -rf "$out/$v"
    (
        [ $v = w16 ] && set -- "$@" -f "$root/build/dos/W32SYS.DLL=WINDOWS/SYSTEM/W32SYS.DLL"
        set -- "$@" -s "$out/$v.png"
        case ${W32SYSCALL_WIN:=WIN /3} in *3) set -- -3 "$@" ;; esac
        [ -z "${W32SYSCALL_NODEV:-}" ] || set -- "$@" -f "$out/system.ini=WINDOWS/SYSTEM.INI"
        DROPIN_WSECS=20 DROPIN_REF=$ref "$root/tests/dropin.sh" -r -c "$W32SYSCALL_WIN" -t "${SECS:-120}" \
            -W TK104.LOG -o "$out/$v" "$@" > "$out/$v.txt" 2>&1 || true
        tr -d '\r' < "$out/$v/c/TK104.LOG" > "$out/$v.log" 2>/dev/null || : > "$out/$v.log"
        # (a resource table's four bytes after its types are any on 3.1;
        # the longest table row ends with the zero word, them and the names)
        python3 "$root/tests/win32s/w32sysin.py" -mask "$out/$v.log"
        rm -rf "$out/$v/c"
    ) &
done
wait
[ -n "$mode" ] || grep -q '^TK104 end' "$out/ms.log" || { echo "FAIL no whole log from 3.1's ($out/ms.txt)"; exit 1; }
if diff "$out/ms.log" "$out/w16.log" > "$out/diff"; then echo "ok   W32SYS.DLL answers as Microsoft's ($(wc -l < "$out/ms.log") lines)"
else echo "FAIL $(grep -c '^[<>]' "$out/diff") lines differ ($out/diff)"; exit 1; fi
