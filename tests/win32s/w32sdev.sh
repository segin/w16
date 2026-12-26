#!/bin/sh
# w32sdev.sh - Win32s's device asked directly by probe TK105
# (tests/apps/tk105.c): Microsoft's W32S.386 on the Win32s reference install
# and w16's on its own tree (ARCHITECTURE.md 12.20).
#   usage: tests/win32s/w32sdev.sh OUTDIR [ref | w16]...   (default both)
# OUTDIR/ref.log, w16.log; both: OUTDIR/dev.diff, "ok" or "FAIL".
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
out=$1; shift
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
parts=${*:-ref w16}
for v in $parts; do
    rm -rf "$out/$v"
    set -- -3 -c 'WIN /3' -t "${SECS:-150}" -W TK105.LOG -s "$out/$v.png" -o "$out/$v" \
        -f "$root/build/dos/TK105.EXE=TK105.EXE" -i 'WIN.INI:windows:load=C:\TK105.EXE'
    if [ "$v" = ref ]; then
        DROPIN_WSECS=20 DROPIN_REF=$ref "$root/tests/dropin.sh" -r "$@" > "$out/$v.txt" 2>&1 || true
    else
        DROPIN_WSECS=20 "$root/tests/dropin.sh" -T "$root/build/w16" "$@" \
            -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386' > "$out/$v.txt" 2>&1 || true
    fi
    tr -d '\r' < "$out/$v/c/TK105.LOG" > "$out/$v.log" 2>/dev/null || : > "$out/$v.log"
    rm -rf "$out/$v"
    grep -q '^T end' "$out/$v.log" || echo "FAIL $v: TK105 did not end ($out/$v.log)"
done
case $parts in
*ref*w16*)
    # (a mapped file's length after its change: 3.1 fills its last page up
    # with zeros, w16 keeps the length: 16 bytes, 10h)
    grep -q '^ len=10$' "$out/w16.log" || echo "FAIL w16: the mapped file's length changed ($out/w16.log)"
    # (a copy-on-write view: refused by Microsoft's device, private on w16's)
    for l in 'wc shared byte=31' 'wc own byte=32'; do
        grep -qx "$l" "$out/w16.log" || echo "FAIL w16: no \"$l\" ($out/w16.log)"
    done
    if diff "$out/ref.log" "$out/w16.log" | grep '^[<>]' | grep -v '^[<>]  len=\|^[<>] wc ' > "$out/dev.diff"; then false; else true; fi
    if [ ! -s "$out/dev.diff" ]; then
        echo "ok   w32sdev: w16's W32S.386 answers as Microsoft's ($(wc -l < "$out/ref.log") lines)"
    else echo "FAIL w32sdev: $(grep -c '^>' "$out/dev.diff") lines differ ($out/dev.diff)"; fi ;;
esac
