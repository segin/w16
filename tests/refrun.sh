#!/bin/sh
# Run a Win16 program under the reference Windows install (black-box
# observation only) in headless DOSBox, with the program as the shell so
# Windows exits when it does. Prints what the program wrote to stdout.
#   usage: tests/refrun.sh <program.exe> [mode] [ref-dir]
# mode is the WIN.COM switch: /S (Standard, the default) or /3 (386
# Enhanced). ref-dir defaults to .tools/ref/win31/cdrive (a completed
# Windows 3.1 Setup); .tools/ref/wfw311a/cdrive is WfW 3.11 (Enhanced only).
# Prints the program's TK.LOG followed by WINEXIT.
# Environment: REFRUN_FILES = extra host files copied to C:\ (upper-cased
# names); REFRUN_OUT = directory that receives every C:\*.BMP afterwards;
# REFRUN_GET = paths under C:\ (e.g. WINDOWS/MAIN.GRP; D:/PATH: under D:\)
# also copied there;
# REFRUN_PRE = DOS commands (one per line) run before WIN, e.g. SET PATH=...
# REFRUN_INI = SYSTEM.INI settings, SECTION:KEY=VALUE, one per line
# REFRUN_DDRIVE = a host directory whose copy is mounted as D: as well
# REFRUN_FLOPPY = a 1.44 MB disk image whose copy is mounted as B:
# REFRUN_GDLOG=1: log every GDI call to C:\GD.LOG (see below).
# REFRUN_DONE=FILE:TEXT: the run ends REFRUN_DONEWAIT seconds (default 5)
# after C:\FILE holds TEXT (the program's last line, for a program after
# which Windows goes on: another task stays), not at the time limit.
# REFRUN_CYCLES: DOSBox's cycles= (default max; e.g. "fixed 10000" to time
# a program by the emulated machine's speed alone)
# REFRUN_HDIMG = a raw hard disk image (512-byte sectors, 63 per track, 16
# heads) attached as BIOS disk 80h without a DOS drive (imgmount 2 -fs none;
# implies REFRUN_X): INT 13h's own disk. REFRUN_COM1 = a host file that gets
# COM1 (serial1=file; implies REFRUN_X): a probe VxD's lines. With it,
# REFRUN_LPT1 = the same for LPT1 (a printer that takes everything).
# REFRUN_X=1: run in DOSBox-X instead of DOSBox (its FPU keeps the status
# flags); REFRUN_FPU=false then runs without a coprocessor.
# Standard mode (/S) on a 386 or later runs KRNL386.EXE; KRNL286.EXE only
# on an 80286. To observe KRNL286: REFRUN_CPU=286 (DOSBox-X, implies
# REFRUN_X) emulates an 80286, or REFRUN_KRNL286=1 copies KRNL286.EXE over
# KRNL386.EXE in the scratch copy (KRNL286 then runs on the 386; GetWinFlags
# reports the real processor, and TOOLHELP still reads its heap).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
exe=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
mode=${2:-/S}
ref=${3:-$root/.tools/ref/win31/cdrive}
[ -f "$ref/WINDOWS/WIN.COM" ] || { echo "no reference install at $ref" >&2; exit 2; }
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cp -r "$ref" "$work/c"
name=$(basename "$exe" | tr a-z A-Z)
cp "$exe" "$work/c/$name"
for f in ${REFRUN_FILES:-}; do
    case $f in
    *=*) mkdir -p "$(dirname "$work/c/${f#*=}")"           # src=path/under/C
         cp "${f%%=*}" "$work/c/${f#*=}" ;;
    *)   cp "$f" "$work/c/$(basename "$f" | tr a-z A-Z)" ;;
    esac
done
# REFRUN_TREE = a host directory whose contents are copied over C:\ with
# their dates kept (cp -a), e.g. a test tree with fixed file times
if [ -n "${REFRUN_TREE:-}" ]; then
    cp -a "$REFRUN_TREE"/. "$work/c/"
fi
# w16's USER (when REFRUN_FILES brings it) as stock 3.1: no desktop version
# stamp ([w16] DesktopVersion, user/deskver.c), and w16's Notepad (when
# it brings that, tests/npscenarios.sh) with 3.1's menus and accelerators
# ([w16] NotepadAccelerators), w16's REGEDIT without View > New Style
# ([w16] RegeditNewStyle; a script's own [w16] section comes first and
# wins: the New Style scenarios), w16's File Manager with 3.1's look
# ([w16] FileManagerWfW), and w16's KERNEL (when it brings that)
# running a 32-bit program's MS-DOS stub as 3.1 does ([w16] PEError), as
# tests/dropin.sh does
printf '\r\n[w16]\r\nDesktopVersion=0\r\nNotepadAccelerators=0\r\nRegeditNewStyle=0\r\nPEError=0\r\nFileManagerWfW=0\r\n' >> "$work/c/WINDOWS/SYSTEM.INI"
if [ -n "${REFRUN_GDLOG:-}" ]; then
    # REFRUN_GDLOG=1: record every GDI call in C:\GD.LOG (GD2, `make
    # gdprobes`, in front of the GDI renamed GDJ, as tests/gdiboot.sh -L;
    # REFRUN_GET=GD.LOG fetches it)
    sys=$work/c/WINDOWS/SYSTEM
    cp "$sys/GDI.EXE" "$sys/GDJ.DLL"
    python3 "$root/tools/nerename.py" "$sys/GDJ.DLL" --module GDJ
    python3 "$root/tools/ne2res.py" "$sys/GDI.EXE" "$work/gdi.res"
    b=$root/build/gdi
    (cd "$root" && PATH=${WATCOM:-/opt/watcom}/binl64:$PATH WATCOM=${WATCOM:-/opt/watcom} \
        wlink @$b/gd2.lnk name "$sys/GDI.EXE" libpath ${WATCOM:-/opt/watcom}/lib286/win \
        $( [ -s "$work/gdi.res" ] && echo option resource="$work/gdi.res" ) \
        file { $b/gdlog.o $b/gd2stubs.o $b/gd2log.o }) >/dev/null
fi
if [ -n "${REFRUN_SHELL:-}" ]; then
    # REFRUN_SHELL=PROG: PROG is the shell and our program starts from
    # WIN.INI's load= line (to test a program as the Windows shell)
    sed -i "s/^shell=.*/shell=${REFRUN_SHELL}\r/" "$work/c/WINDOWS/SYSTEM.INI"
    sed -i "s/^load=.*/load=C:\\\\$name\r/" "$work/c/WINDOWS/WIN.INI"
else
    sed -i "s/^shell=.*/shell=C:\\\\$name\r/" "$work/c/WINDOWS/SYSTEM.INI"
fi
if [ -n "${REFRUN_INI:-}" ]; then
    # REFRUN_INI: SYSTEM.INI settings, one SECTION:KEY=VALUE per line (as
    # tests/dropin.sh -i: +KEY adds a line, -KEY= removes the key)
    printf '%s\n' "$REFRUN_INI" | while IFS= read -r f; do
        [ -n "$f" ] && python3 -I "$root/tests/scripts/iniset.py" "$work/c/WINDOWS/SYSTEM.INI" "$f"
    done
fi
if [ -n "${REFRUN_DDRIVE:-}" ]; then
    cp -r "$REFRUN_DDRIVE" "$work/d"
fi
if [ -n "${REFRUN_FLOPPY:-}" ]; then
    cp "$REFRUN_FLOPPY" "$work/b.img"
fi
cputype=386
hdimg= com1=
if [ -n "${REFRUN_HDIMG:-}" ]; then
    cp "$REFRUN_HDIMG" "$work/hd.img"
    hdimg="imgmount 2 \"$work/hd.img\" -size 512,63,16,$(( $(stat -c %s "$REFRUN_HDIMG") / (512 * 63 * 16) )) -fs none"
    REFRUN_X=1
fi
if [ -n "${REFRUN_COM1:-}" ]; then
    rm -f "$REFRUN_COM1"
    com1="[serial]
serial1=file file:$REFRUN_COM1${REFRUN_LPT1:+
[parallel]
parallel1=file append:$REFRUN_LPT1}"
    REFRUN_X=1
fi
if [ -n "${REFRUN_CPU:-}" ]; then
    REFRUN_X=1 cputype=$REFRUN_CPU
fi
if [ -n "${REFRUN_X:-}" ]; then
    emu="dosbox-x -nogui -fastlaunch" xdos="quit warning=false" xcpu="fpu=${REFRUN_FPU:-true}"
else
    emu="dosbox -noconsole" xdos= xcpu=
fi
cat > "$work/dosbox.conf" <<CONF
[sdl]
output=surface
[dosbox]
memsize=16
$xdos
[cpu]
core=normal
cputype=$cputype
cycles=${REFRUN_CYCLES:-max}
$xcpu
[mixer]
nosound=true
[speaker]
pcspeaker=false
$com1
[autoexec]
$hdimg
mount c "$work/c"${REFRUN_DDRIVE:+
mount d $work/d}${REFRUN_FLOPPY:+
imgmount b "$work/b.img" -t floppy}
c:
${REFRUN_KRNL286:+COPY C:\\WINDOWS\\SYSTEM\\KRNL286.EXE C:\\WINDOWS\\SYSTEM\\KRNL386.EXE > NUL}
${REFRUN_PRE:-}
cd \\WINDOWS
WIN $mode > C:\\OUT.TXT
echo WINEXIT >> C:\\OUT.TXT
exit
CONF
if [ -n "${REFRUN_DONE:-}" ]; then
    # the program's own end: C:\FILE holds TEXT; DOSBox is ended
    # REFRUN_DONEWAIT seconds (default 5) later. For a program that leaves
    # Windows running (another task stays: TDDE's Program Manager, OS2's
    # server), which otherwise waited out the whole time limit
    df=$work/c/${REFRUN_DONE%%:*} dt=${REFRUN_DONE#*:}
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout -k 10 ${REFRUN_TIMEOUT:-120} $emu -conf "$work/dosbox.conf" >/dev/null 2>&1 &
    dpid=$!
    while kill -0 "$dpid" 2>/dev/null; do
        if grep -aq "$dt" "$df" 2>/dev/null; then
            sleep "${REFRUN_DONEWAIT:-5}"; kill "$dpid" 2>/dev/null || true; break
        fi
        sleep 1
    done
    wait "$dpid" 2>/dev/null || true
else
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout -k 10 ${REFRUN_TIMEOUT:-120} $emu -conf "$work/dosbox.conf" >/dev/null 2>&1 || true
fi
# the files asked for are collected even after a timeout (to see how far
# a hung session got)
if [ -n "${REFRUN_OUT:-}" ]; then
    mkdir -p "$REFRUN_OUT"
    for f in "$work"/c/*.BMP; do [ -f "$f" ] && cp "$f" "$REFRUN_OUT/"; done
    for f in ${REFRUN_GET:-}; do
        case $f in D:/*) g=$work/d/${f#D:/} ;; *) g=$work/c/$f ;; esac
        [ -f "$g" ] && cp "$g" "$REFRUN_OUT/"
    done
fi
[ -f "$work/c/OUT.TXT" ] || { echo "no output (DOSBox failed or timed out)" >&2; exit 3; }
for log in "$work/c/WINDOWS/TK.LOG" "$work/c/TK.LOG"; do   # cwd varies
    [ -f "$log" ] && tr -d '\r' < "$log"
done
tr -d '\r' < "$work/c/OUT.TXT"
