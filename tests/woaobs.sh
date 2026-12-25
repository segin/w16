#!/bin/sh
# Observe the windowed DOS box in 386 Enhanced mode (WINOA386,
# ARCHITECTURE.md 12.11; docs/notes/winoa386-handover.md): Windows 3.1
# (the reference install) runs "WIN /3 /B" in DOSBox-X with real keys and
# mouse from an input script (tests/inputrun.sh), with
#   C:\WINPR.PIF  the reference's DOSPRMPT.PIF made windowed (at test time)
#   C:\GV1.COM    fixed screens per video mode (tests/dos/gv1.asm)
#   C:\PK1.COM    the keys a program gets from Paste (tests/dos/pk1.asm;
#                 C:\PK1.LOG, kept as OUTDIR/pk1.log)
#   C:\CL1.COM    the clipboard from DOS (tests/dos/cl1.asm; OUTDIR/cl1.log)
#   C:\CB1.EXE    the clipboard recorder (WIN.INI load=; C:\CB.LOG)
#   C:\DB1.EXE    the DOS box observer (WIN.INI run=; C:\DB1.LOG: the box
#                 window's style, rectangles, scroll bars, WM_GETMINMAXINFO
#                 answer and system menu, its dialogs' controls, whenever
#                 they change; tests/apps/db1.c; and when a box window
#                 appears, WINOA386's DDE questions to Program Manager in
#                 its name: the answers' data in OUTDIR/DB1DDE*.BIN)
# Everything is Microsoft's (its KRNL386, WIN386, WINOA386, VGA.3GR)
# unless:
#   usage: tests/woaobs.sh [-w] [-W] [-s] [-k] [-g] [-n] [-v VXD] [-b SECS] [-t SECS] OUTDIR SCRIPT [dropin.sh options...]
#     -w  w16's WINOA386.MOD (build/dos/WINOA386.MOD)
#     -W  w16's WIN386.EXE (build/win386/WIN386.EXE)
#     -g  w16's VGA.3GR (build/dos/VGA.3GR)
#     -s  w16's WIN386 with its VMM trace ([w16] vmmtrace=1: SHELL's calls)
#         on COM1, kept as OUTDIR/com1.txt
#     -k  w16's KRNL386 (for its [w16] import trace: e.g. -i w16:trace=...
#         -i w16:tracefrom=WINOLDAP -i w16:int21log=1)
#     -n  DB1 not started (its log writes once corrupted DOSBox-X's
#         memory chain at a box's EXIT: DOSAPP.INI runs)
#     -v VXD  the probe VxD build/dos/VXD (VXS.386, VXSH.386, VXSP.386:
#         tests/vxd/vxs.asm) loaded as VXS.386, its COM1 lines kept as
#         OUTDIR/com1.txt
#     -b, -t  tests/inputrun.sh's boot wait and time limit (200, 400)
# WOAOBS_PIF: more tools/mkpif.py settings for C:\WINPR.PIF (e.g. title=X).
# OUTDIR gets the shots, db1.log, cb.log (and the run's work/ drive).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
ref=$root/.tools/ref/win31/cdrive/WINDOWS
woa= w386= k= g= sh= vxd= nodb= b=200 t=400
while getopts wWkgnsv:b:t: opt; do
    case $opt in
    w) woa=1 ;; W) w386=1 ;; s) w386=1 sh=1 ;; k) k=1 ;; g) g=1 ;; n) nodb=1 ;; v) vxd=$OPTARG ;; b) b=$OPTARG ;; t) t=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 2 ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
out=$1 scr=$2
shift 2
[ -e "$out" ] && { echo "$out exists" >&2; exit 2; }
mkdir -p "$out.gen"
gen=$(cd "$out.gen" && pwd)
make -C "$root" -s build/dos/GV1.COM build/dos/CB1.EXE build/dos/WM.COM build/dos/PK1.COM build/dos/CL1.COM build/tests/start.o >/dev/null
# DB1.EXE, built here (an observation tool, not part of the build)
w=${WATCOM:-/opt/watcom}
env WATCOM="$w" "$w/binl64/wcc" -q -bt=windows -ml -2 -s -zl -ox -wx -we -i="$w/h" -i="$w/h/win" \
    -fo="$gen/db1.o" "$root/tests/apps/db1.c" >/dev/null
(cd "$root" && env WATCOM="$w" "$w/binl64/wlink" @tests/apps/db1.lnk name "$gen/DB1.EXE" \
    file "build/tests/start.o,$gen/db1.o" >/dev/null)
python3 -I "$root/tools/mkpif.py" "$ref/DOSPRMPT.PIF" "$gen/WINPR.PIF" windowed=1 ${WOAOBS_PIF:-} >/dev/null
cp "$ref/WIN.INI" "$gen/win.ini"
chmod u+w "$gen/win.ini"
python3 -I "$root/tests/scripts/iniset.py" "$gen/win.ini" 'windows:load=C:\CB1.EXE'
[ -n "$nodb" ] || python3 -I "$root/tests/scripts/iniset.py" "$gen/win.ini" 'windows:run=C:\DB1.EXE'
set -- -p 386 -c "WIN /3 /B" -f "$gen/WINPR.PIF=WINPR.PIF" -f "$root/build/dos/GV1.COM=GV1.COM" \
    -f "$root/build/dos/CB1.EXE=CB1.EXE" -f "$gen/DB1.EXE=DB1.EXE" -f "$root/build/dos/WM.COM=WM.COM" \
    -f "$root/build/dos/PK1.COM=PK1.COM" -f "$root/build/dos/CL1.COM=CL1.COM" -f "$gen/win.ini=WINDOWS/WIN.INI" "$@"
if [ -n "$k" ]; then set -- -3 "$@"
else set -- -r -f "$ref/SYSTEM/KRNL386.EXE=WINDOWS/SYSTEM/KRNL386.EXE" "$@"
fi
[ -z "$woa" ] || set -- "$@" -f "$root/build/dos/WINOA386.MOD=WINDOWS/SYSTEM/WINOA386.MOD"
[ -z "$w386" ] || set -- "$@" -f "$root/build/win386/WIN386.EXE=WINDOWS/SYSTEM/WIN386.EXE"
[ -z "$g" ] || set -- "$@" -f "$root/build/dos/VGA.3GR=WINDOWS/SYSTEM/VGA.3GR"
if [ -n "$vxd" ]; then
    make -C "$root" -s build/dos/VXS.386 >/dev/null
    set -- "$@" -f "$root/build/dos/$vxd=WINDOWS/SYSTEM/VXS.386" -i "386Enh:+device=vxs.386"
fi
if [ -n "$sh" ] || [ -n "$vxd" ]; then
    [ -z "$sh" ] || set -- "$@" -i w16:vmmtrace=1
    DROPIN_CONF="${DROPIN_CONF:-}
[serial]
serial1=file file:$gen/com1.txt"
    export DROPIN_CONF
fi
DROPIN_NOREDIR=1 INPUTRUN_KEYDELAY=${INPUTRUN_KEYDELAY:-150} INPUTRUN_STAY=1 \
    "$root/tests/inputrun.sh" -s -b "$b" -t "$t" "$scr" "$out" "$@" > "$out.txt" 2>&1 || true
mv "$out.txt" "$out/run.txt"
c=$out/work/c
[ ! -f "$c/DB1.LOG" ] || tr -d '\r' < "$c/DB1.LOG" > "$out/db1.log"
for f in "$c"/DB1DDE*.BIN; do [ ! -f "$f" ] || cp "$f" "$out/"; done
[ ! -f "$c/CB.LOG" ] || tr -d '\r' < "$c/CB.LOG" > "$out/cb.log"
[ ! -f "$c/PK1.LOG" ] || tr -d '\r' < "$c/PK1.LOG" > "$out/pk1.log"
[ ! -f "$c/CL1.LOG" ] || tr -d '\r' < "$c/CL1.LOG" > "$out/cl1.log"
[ ! -f "$gen/com1.txt" ] || tr -d '\r' < "$gen/com1.txt" > "$out/com1.txt"
[ ! -f "$c/WINDOWS/DOSAPP.INI" ] || tr -d '\r' < "$c/WINDOWS/DOSAPP.INI" > "$out/dosapp.ini"
[ ! -f "$c/W16DBG.LOG" ] || tr -d '\r' < "$c/W16DBG.LOG" > "$out/w16dbg.log"
rm -rf "$gen"
ls "$out"
