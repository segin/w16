#!/bin/sh
# SVGA.DRV (drivers/svga) booted in the modes asked for, a screenshot of
# each (Program Manager, the boot settled), its size checked against the
# mode, and the probe SV1's log (tests/apps/sv1.c: the device's caps, the
# palette, colours, DIBs and blits at that depth, C:\TK.LOG), run from
# WIN.INI's load= line, kept beside it; a FAIL of SV1's own checks (its
# image-list section: masks, icons, the pixels each must have) fails the
# mode.
#
#   usage: tests/svga.sh [options] OUTDIR MODE...
#     MODE      WIDTHxHEIGHTxBITS (BITS 4, 8, 15, 16, 24), e.g. 800x600x8;
#               "vga": the install's own VGA.DRV, as it is
#     -T        w16's install tree (build/w16) alone, under its KRNL386 in
#               Standard mode (default: the reference Windows 3.1 install
#               with Microsoft's KERNEL, GDI and USER: the driver under
#               the real GDI)
#     -3        386 Enhanced mode (WIN /3)
#     -d        DOSBox 0.74 (its own VBE; default DOSBox-X, machine
#               svga_s3 with 16 MB of video memory and its HD modes listed)
#     -M        Microsoft's resources linked into SVGA.DRV (tests/vgamsres.sh)
#     -D FILE   this display driver instead of SVGA.DRV (as SVGA.DRV: e.g.
#               build/dos/VGA.DRV, for the comparison of 640x480x4)
#     -S        no SV1
#     -t SECS   time limit a boot (default 90, with SV1 240: the screen is
#               taken when SV1 has ended, which at 1920x1080 took up to
#               100 s on a loaded host; with -X 300)
#     -c ARGS   more of WIN's command line (e.g. "CONTROL.EXE DISPCPL.CPL")
#     -P CMD    a DOS command line run before WIN (e.g. C:\VBELFB.COM, a
#               TSR; the file copied with -f)
#     -X SCRIPT real input instead of a plain boot: tests/inputrun.sh with
#               SCRIPT (its boot wait -s), the shots in OUTDIR/MODE/ (the
#               boot-test cases check them); the line printed says only
#               that it ran
#     -f SRC=DST, -i S:K=V   passed on to tests/dropin.sh
# OUTDIR/MODE.png is the screenshot, OUTDIR/MODE.txt dropin's report,
# OUTDIR/MODE.log SV1's log. Prints one line a mode:
#   ok   MODE: 800x600 (the boot completes, the screen that size)
#   FAIL MODE: ...
# Exit status: the number of failures.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
tree= mode3= emu=x msres= drv=$root/build/dos/SVGA.DRV sv1=1 secs= extra= args= script= pre=
while getopts T3dMD:St:f:i:c:X:P: opt; do
    case $opt in
    T) tree=1 ;; 3) mode3=1 ;; d) emu=d ;; M) msres=1 ;; D) drv=$OPTARG ;;
    S) sv1= ;; t) secs=$OPTARG ;; c) args=" $OPTARG" ;;
    P) pre="$OPTARG
" ;;
    X) script=$(cd "$(dirname "$OPTARG")" && pwd)/$(basename "$OPTARG") ;;
    f) extra="$extra
-f
$OPTARG" ;;
    i) extra="$extra
-i
$OPTARG" ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 2 ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
out=$1; shift
mkdir -p "$out"
out=$(cd "$out" && pwd)
if [ -n "$msres" ]; then
    VGAMSRES_LINK=build/svga/link.lnk "$root/tests/vgamsres.sh" "$out/SVGA-msres.drv" > /dev/null
    drv=$out/SVGA-msres.drv
fi
fails=0
for m in "$@"; do
    set --
    if [ -n "$tree" ]; then
        wd=W16
        # (KERNEL's boot watchdog at 60 s, not dropin.sh's 15: the
        # display driver's Enable at 1920x1080 writes no boot log line
        # while it clears the screen, which took more than 15 s on a
        # loaded host, and the watchdog ended a boot that was going on)
        set -- -T "$root/build/w16" -3 -i w16:watchdog=60
    else
        wd=WINDOWS
        set -- -r
    fi
    if [ -n "$mode3" ]; then set -- "$@" -c "${pre}WIN /3 /B$args"; [ -n "$tree" ] || set -- "$@" -K "$root/.tools/ref/win31/cdrive/WINDOWS/SYSTEM/KRNL386.EXE"
    else set -- "$@" -c "${pre}WIN /S /B$args"; fi
    [ $emu = d ] || set -- "$@" -p 386
    case $m in
    vga) w=640 h=480 ;;
    *x*x*)
        w=${m%%x*} r=${m#*x} h=${r%%x*} b=${r#*x}
        set -- "$@" -f "$drv=$wd/SYSTEM/SVGA.DRV" -i boot:display.drv=svga.drv \
            -i svga:Width=$w -i svga:Height=$h -i svga:BitsPerPixel=$b ;;
    *) echo "FAIL $m: not a mode"; fails=$((fails + 1)); continue ;;
    esac
    if [ -n "$sv1" ]; then
        # (the screenshot once SV1 has ended: its sections leave the
        # screen still for seconds at the larger sizes)
        set -- "$@" -f "$root/build/dos/SV1.EXE=SV1.EXE" -i 'WIN.INI:windows:load=C:\SV1.EXE'
        [ -n "$script" ] || set -- "$@" -W SV1.END
    fi
    # (dropin's -f and -i from the command line)
    oldifs=$IFS; IFS='
'
    for a in $extra; do set -- "$@" "$a"; done
    IFS=$oldifs
    conf="[dosbox]
machine=svga_s3
[video]
vmemsize=16
allow high definition vesa modes=true
vesa modelist width limit=0
vesa modelist height limit=0"
    [ $emu = x ] || conf=
    if [ -n "$script" ]; then
        rm -rf "${out:?}/$m"
        XVFB_SCREEN=2048x1280x24 DROPIN_CONF=$conf DROPIN_NOREDIR=1 INPUTRUN_KEYDELAY=${INPUTRUN_KEYDELAY:-250} \
            "$root/tests/inputrun.sh" -s -b 200 -t "${secs:-300}" "$script" "$out/$m" "$@" \
            > "$out/$m.txt" 2>&1 || true
        echo "ran  $m: $script ($out/$m)"
        continue
    fi
    rm -rf "$out/$m.dir"
    bsecs=${secs:-90}; [ -n "$secs" ] || [ -z "$sv1" ] || bsecs=240
    XVFB_SCREEN=2048x1280x24 DROPIN_CONF=$conf "$root/tests/dropin.sh" "$@" -t "$bsecs" \
        -s "$out/$m.png" -o "$out/$m.dir" > "$out/$m.txt" 2>&1 || true
    for l in "$out/$m.dir/c/TK.LOG" "$out/$m.dir/c/$wd/TK.LOG"; do
        [ -f "$l" ] && tr -d '\r' < "$l" > "$out/$m.log"
    done
    [ -n "${SVGA_KEEP:-}" ] || rm -rf "$out/$m.dir"
    size=$(magick identify -format '%wx%h' "$out/$m.png" 2>/dev/null || echo none)
    if ! grep -q '^boot: complete' "$out/$m.txt"; then
        echo "FAIL $m: the boot did not complete ($out/$m.txt)"; fails=$((fails + 1))
    elif [ "$size" != "${w}x$h" ]; then
        echo "FAIL $m: the screen is $size, not ${w}x$h ($out/$m.png)"; fails=$((fails + 1))
    elif [ -n "$sv1" ] && ! grep -q '^SV1 done' "$out/$m.log" 2>/dev/null; then
        # (a log cut short is not a difference to look for)
        echo "FAIL $m: SV1 did not finish in $bsecs s ($out/$m.log)"; fails=$((fails + 1))
    elif [ -n "$sv1" ] && grep -q '^FAIL' "$out/$m.log"; then
        # (SV1's own checks: its image-list section's pixels)
        echo "FAIL $m: SV1: $(grep -m1 '^FAIL' "$out/$m.log" | tr -d '\r') ($out/$m.log)"; fails=$((fails + 1))
    else
        echo "ok   $m: ${w}x$h"
    fi
done
exit "$fails"
