#!/bin/sh
# W32ICON (tests/win32s/w32icon.c: LoadIconA's image for the display's
# depth, a class icon drawn and minimised) built, then run under QEMU on
# Windows 3.1 with Microsoft's Win32s (the reference install) and on
# w16's own Win32s, on VGA (16 colours) and on SVGA 640 x 480 x 256: the
# logs (C:\W32ICON.LOG) and the screens compared.
#   usage: tests/win32s/w32iconrun.sh OUTDIR
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
python3 -I "$root/tests/win32s/mkw32icon.py" "$out/w32icon.ico"
printf '1 ICON "%s"\n' "$out/w32icon.ico" > "$out/w32icon.rc"
PATH=$W/binl64:$PATH WATCOM=$W wrc -q -bt=nt -r -fo="$out/w32icon.res" "$out/w32icon.rc"
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32icon.obj" "$root/tests/win32s/w32icon.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32ICON.EXE" file "$out/w32icon.obj" option start=_w32iconmain \
    option resource="$out/w32icon.res" library kernel32,user32,gdi32 libpath "$W/lib386/nt"
make -C "$root" -s build/dos/SVGA.DRV >/dev/null
svga="boot:display.drv=svga.drv svga:Width=640 svga:Height=480 svga:BitsPerPixel=8"
bad=0
for d in vga svga; do
    if [ $d = svga ]; then si=$svga; f="$root/build/dos/SVGA.DRV=WINDOWS/SYSTEM/SVGA.DRV"; fw="$root/build/dos/SVGA.DRV=W16/SYSTEM/SVGA.DRV"
    else si=; f=; fw=; fi
    OWNRUN_REF=1 OWNRUN_W16FONTS=1 OWNRUN_SYSINI="$si" OWNRUN_SECS=${W32ICONRUN_SECS:-50} \
        "$root/tests/win32s/ownrun.sh" "$out/ref-$d" "$out/W32ICON.EXE" -- $f > /dev/null 2>&1 || true
    OWNRUN_SYSINI="$si" OWNRUN_SECS=${W32ICONRUN_SECS:-50} \
        "$root/tests/win32s/ownrun.sh" "$out/own-$d" "$out/W32ICON.EXE" -- $fw > /dev/null 2>&1 || true
    for k in ref own; do
        tr -d '\r' < "$out/$k-$d/W32ICON.LOG" > "$out/$k-$d.log" 2>/dev/null || : > "$out/$k-$d.log"
        magick "$out/$k-$d/screen.ppm" -crop 640x480+0+0 +repage "$out/$k-$d.png" 2>/dev/null || true
    done
    # (on SVGA w16 takes the 256-colour image, green, where Win32s 1.30c
    # takes the 16-colour one, red: the project's choice, as Windows 95
    # and later; the corner's colour follows the image)
    if [ $d = svga ]; then
        sed -i 's/middle 0000FF corner 808000/middle 00FF00 corner 800080/' "$out/ref-$d.log"
    fi
    if ! grep -q '^end' "$out/ref-$d.log"; then
        echo "FAIL $d: the reference's log is not complete"; bad=1
    elif ! cmp -s "$out/ref-$d.log" "$out/own-$d.log"; then
        echo "FAIL $d: logs differ:"; diff "$out/ref-$d.log" "$out/own-$d.log" | sed 's/^/  /'; bad=1
    else
        echo "ok   $d: $(grep display "$out/own-$d.log")"
    fi
done
exit $bad
