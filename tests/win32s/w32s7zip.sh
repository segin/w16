#!/bin/sh
# 7-Zip's Win32 installer (7zsetw32.exe, a third-party program) under Win32s
# 1.30c, driven by real keys (tests/inputrun.sh, the script
# tests/scripts/win32s/7zip.txt): Install, Close, then 7-Zip's File Manager
# (7zFM.exe) from Program Manager's File > Run, ended with Alt+F4. In
# DOSBox-X as a 386 (under DOSBox 0.74 the installer's start ended in
# Win32s's "Initialization of a dynamic link library failed" on 3.1 too).
# Parts:
#   ref    the Win32s reference install (.tools/ref/win31s/cdrive: 3.1 with
#          Win32s installed by its own Setup), Microsoft's KRNL386, WIN386
#          and W32S.386: the reference
#   refuser  the reference with w16's USER.EXE (build/dos) over Microsoft's
#   tree   w16's install tree alone (its WIN386 and W32S device) with
#          Win32s's files taken from the reference install at test time,
#          as tests/win32s/w32mrun.sh does
#   svga   tree on w16's SVGA.DRV at 1024 x 768 with 256 colours
#          (DOSBox-X's svga_s3): also the file list's icons in colour
#          (fm.png; until 2026-12-01 they were black: SVGA.DRV's
#          colour-to-monochrome masks and GetPixel of monochrome bitmaps,
#          drivers/svga/README.md). At 16 and 24 bits Win32s's image
#          lists refuse the display (its GetDeviceCaps BITSPIXEL above 8)
#          and the list has no icons, on 3.1's GDI and USER as well
# Checked in each part: C:\7-ZIP holds the files 3.1's run installed (names
# and sizes), the group file 7ZIP*.GRP was made with its two items side by
# side (x not -1, no two at one place), 7-Zip's File Manager came up (its
# window at the top of the screen: 5,000 pixels of the active caption's
# blue in the top 20 rows, where the desktop is otherwise), its File menu
# opened (fmmenu.png) is laid out as on 3.1 (the highlight's and the
# popup's lines, at the reference's screen size), and it ended; and on w16's tree no crash log. Until 2026-12-01 the installer's
# window came up and KERNEL's error box (and a crash report that faulted
# itself) followed: Win32s's heap touches a reserved page and commits it
# from its exception handler, and w16's W32S did not send the fault to
# Win32s (ARCHITECTURE.md 12.20).
# Neither Win32s nor 7-Zip is w16's: nothing of them is committed. The
# installer is $W16_7ZIP_SETUP (default .tools/win32s/apps/7zsetw32.exe, any
# case); without it, or without the reference install, the test says so
# and passes ("skip").
#
#   usage: tests/win32s/w32s7zip.sh [-o OUTDIR] [PART ...]  (default: ref tree svga)
# W32S7ZIP_REFARGS: more tests/dropin.sh options for the parts ref and
# refuser (e.g. SVGA.DRV and its settings);
# W32S7ZIP_ARGS: more tests/dropin.sh options for the parts tree and refuser (blanks
# split them); W32S7ZIP_SECS: the time limit (default 1200).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
setup=${W16_7ZIP_SETUP:-$(find "$root/.tools/win32s/apps" -maxdepth 1 -iname 7zsetw32.exe 2>/dev/null | head -1)}
out=
while getopts o: opt; do
    case $opt in
    o) out=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
parts=${*:-ref tree svga}
[ -n "$setup" ] && [ -f "$setup" ] ||
    { echo "skip: no 7-Zip installer (W16_7ZIP_SETUP, .tools/win32s/apps/7zsetw32.exe)"; exit 0; }
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
[ -n "$out" ] || out=$(mktemp -d)
mkdir -p "$out"
out=$(cd "$out" && pwd)
fails=0

# PART dropin.sh-options...: the run in $out/PART
run() {
    p=$1; shift
    rm -rf "$out/$p"
    "$root/tests/inputrun.sh" -s -b 90 -t "${W32S7ZIP_SECS:-1200}" \
        "$root/tests/scripts/win32s/7zip.txt" "$out/$p" -c 'WIN /3' -p 386 \
        -i 'WIN.INI:windows:MouseSpeed=0' -f "$setup=INST/7ZSETW32.EXE" \
        -i 'WIN.INI:windows:run=C:\INST\7ZSETW32.EXE' "$@" > "$out/$p.txt" 2>&1 || true
}

# count SHOT COLOUR GEOMETRY: pixels of COLOUR in that crop of the part's shot
count() {
    magick "$out/$p/$1.png" -crop "$3" +repage -fill black +opaque "$2" -fill white -opaque "$2" \
        -format '%[fx:int(mean*w*h+0.5)]' info: 2>/dev/null || echo 0
}

# menu PNG: where fmmenu.png's open File menu lies at VGA (one line): the
# highlight's box in the bar and the popup's first item (COLOR_HIGHLIGHT,
# 0000AAh at 16 colours), the black lines down column 100 and across row
# 300 of the popup (its frame, separators: its height and width). Not the
# pixels: w16's tree draws its own System font
menu() {
    m=$(magick "$1" -crop 230x40+0+22 +repage -fill white -opaque '#0000AA' -fill black +opaque white \
        -format '%@' info: 2>/dev/null)
    v=$(magick "$1" -crop 240x440+0+40 +repage -fill white -opaque black -fill black +opaque white \
        -crop 1x440+100+0 +repage -format '%@' info: 2>/dev/null)
    h=$(magick "$1" -crop 240x440+0+40 +repage -fill white -opaque black -fill black +opaque white \
        -crop 240x1+0+300 +repage -format '%@' info: 2>/dev/null)
    echo "$m $v $h"
}

# PART WINDIR: what is wrong with the part's result, or "ok"
check() {
    p=$1 c=$out/$1/work/c
    [ -d "$c/7-ZIP" ] || { echo "nothing installed (no C:\\7-ZIP)"; return; }
    (cd "$c/7-ZIP" && find . -type f -printf '%P %s\n' | tr a-z A-Z | sort) > "$out/$p.files"
    grep -q '^7ZFM.EXE ' "$out/$p.files" || { echo "no 7zFM.exe in C:\\7-ZIP"; return; }
    if [ "$p" != ref ] && [ -s "$out/ref.files" ] && ! cmp -s "$out/ref.files" "$out/$p.files"; then
        echo "C:\\7-ZIP not as on 3.1 ($out/$p.files, $out/ref.files)"; return
    fi
    g=$(find "$c/$2" -maxdepth 1 -iname '7ZIP*.GRP' | head -1)
    [ -n "$g" ] || { echo "no group file 7ZIP*.GRP in $2"; return; }
    python3 -I "$root/tools/grpdump.py" "$g" > "$out/$p.grp" 2>&1 || { echo "group file unreadable ($g)"; return; }
    python3 -I - "$out/$p.grp" <<'PY' || { echo "group items not side by side ($out/$p.grp)"; return; }
import re, sys
pos = re.findall(r'^  \[\d+\] @\w+ x=(-?\d+) y=(-?\d+)', open(sys.argv[1]).read(), re.M)
sys.exit(not (len(pos) == 2 and len(set(pos)) == 2 and all(x != '-1' for x, y in pos)))
PY
    # (the caption's blue: 0000AAh in DOSBox-X's shot of 16 colours, 000080h at
    # 16 and 24 bits, 000082h at 256 colours (the DAC's 6 bits): SVGA.DRV)
    blue() { echo $(( $(count "$1" '#0000AA' 640x20+0+0) + $(count "$1" '#000080' 640x20+0+0) +
                      $(count "$1" '#000082' 640x20+0+0) )); }
    w=$(blue fm)
    [ "$w" -ge 5000 ] || { echo "7-Zip's File Manager did not come up ($w pixels of its caption in fm.png's top rows)"; return; }
    [ "$(blue fmend)" -lt 1000 ] || { echo "7-Zip's File Manager did not end (fmend.png)"; return; }
    # its File menu as on 3.1 (the shots at the same size: VGA; until
    # 2026-12-01 the popups' items were in the bar, US48)
    r=$out/ref/fmmenu.png
    if [ "$p" != ref ] && [ -f "$r" ] && [ -f "$out/$p/fmmenu.png" ] &&
       [ "$(magick identify -format %wx%h "$r")" = "$(magick identify -format %wx%h "$out/$p/fmmenu.png")" ] &&
       [ "$(menu "$r")" != "$(menu "$out/$p/fmmenu.png")" ]; then
        echo "7-Zip's File menu not as on 3.1 (fmmenu.png: $(menu "$out/$p/fmmenu.png"); 3.1: $(menu "$r"))"; return
    fi
    [ ! -e "$c/$2/W16CRASH.TXT" ] || { echo "a crash log ($c/$2/W16CRASH.TXT)"; return; }
    echo ok
}

for p in $parts; do
    case $p in
    ref)
        # shellcheck disable=SC2086
        DROPIN_REF=$ref run ref -3 -r ${W32S7ZIP_REFARGS:-}
        r=$(check ref WINDOWS)
        if [ "$r" = ok ]; then echo "ok   ref: 7-Zip installed and its File Manager ran on 3.1 with Win32s"
        else echo "FAIL ref: $r ($out/ref)"; fails=$((fails + 1)); fi ;;
    refuser)
        # shellcheck disable=SC2086
        DROPIN_REF=$ref run refuser -3 -r -f "$root/build/dos/USER.EXE=WINDOWS/SYSTEM/USER.EXE" \
            ${W32S7ZIP_REFARGS:-} ${W32S7ZIP_ARGS:-}
        r=$(check refuser WINDOWS)
        if [ "$r" = ok ]; then echo "ok   refuser: 7-Zip installed and its File Manager ran on 3.1 with w16's USER"
        else echo "FAIL refuser: $r ($out/refuser)"; fails=$((fails + 1)); fi ;;
    tree|svga)
        set --
        # (and the OLE 2 libraries Win32s's Setup installs: the installer
        # needs STORAGE.DLL)
        for f in W32SYS.DLL WIN32S16.DLL WINMM16.DLL WIN32S.INI COMPOBJ.DLL STORAGE.DLL \
                 OLE2.DLL OLE2DISP.DLL OLE2NLS.DLL OLE2PROX.DLL OLE2CONV.DLL TYPELIB.DLL STDOLE.TLB; do
            [ -f "$ref/WINDOWS/SYSTEM/$f" ] && set -- "$@" -f "$ref/WINDOWS/SYSTEM/$f=W16/SYSTEM/$f"
        done
        for f in $(cd "$ref/WINDOWS/SYSTEM/WIN32S" && ls); do
            set -- "$@" -f "$ref/WINDOWS/SYSTEM/WIN32S/$f=W16/SYSTEM/WIN32S/$f"
        done
        if [ "$p" = svga ]; then
            set -- "$@" -f "$root/build/dos/SVGA.DRV=W16/SYSTEM/SVGA.DRV" -i boot:display.drv=svga.drv \
                -i svga:Width=1024 -i svga:Height=768 -i svga:BitsPerPixel=8
            export DROPIN_CONF="[dosbox]
machine=svga_s3
[video]
vmemsize=16
allow high definition vesa modes=true
vesa modelist width limit=0
vesa modelist height limit=0" XVFB_SCREEN=2048x1280x24
        fi
        # shellcheck disable=SC2086
        run "$p" -T "$root/build/w16" -3 "$@" -i '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386' \
            -i 'boot:drivers=mmsystem.dll winmm16.dll' -i '386Enh:PagingFile=C:\W16\WIN386.SWP' \
            ${W32S7ZIP_ARGS:-}
        unset DROPIN_CONF XVFB_SCREEN
        r=$(check "$p" W16)
        # (svga: the file list's icons in colour: saturated pixels in their
        # column, 219 when right, none when black or missing)
        if [ "$r" = ok ] && [ "$p" = svga ]; then
            n=$(magick "$out/svga/fm.png" -crop 18x70+2+138 +repage -colorspace HSL -channel G \
                -separate -threshold 50% -format '%[fx:int(mean*w*h+0.5)]' info: 2>/dev/null || echo 0)
            [ "$n" -ge 100 ] || r="the file list's icons not in colour ($n saturated pixels in fm.png's icon column)"
        fi
        if [ "$r" = ok ]; then echo "ok   $p: 7-Zip installed and its File Manager ran on w16's tree (w16's W32S)"
        else echo "FAIL $p: $r ($out/$p)"; fails=$((fails + 1)); fi ;;
    *) echo "FAIL w32s7zip: unknown part $p"; fails=$((fails + 1)) ;;
    esac
done
[ $fails = 0 ]
