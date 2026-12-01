#!/bin/sh
# Observe a Clock (Windows 3.1's or w16's) under a SNAP script, black-box,
# on the reference Windows 3.1 in DOSBox-X: the run's TK.LOG, screenshots,
# CLOCK.INI, and on request GDI's calls (GD2) or w16's KERNEL's record of
# the program's calls (its [w16] debugging aids: profilelog, int21log,
# trace=...). For questions tests/clockscenarios.sh does not answer
# (ARCHITECTURE.md 15.2): how often the minimized clock is redrawn, what it
# reads when WM_WININICHANGE comes, what it does when its discardable bitmap
# was discarded, how much of the processor it takes.
#   usage: tests/clockobs.sh [options] OUTDIR SCRIPT
#     -w          w16's Clock (build/dos/CLOCK.EXE; "run CLOCK.EXE" in the
#                 script runs it); default Windows 3.1's
#     -k          w16's KRNL386 in place of Microsoft's (Standard mode on
#                 DOSBox-X's 386 runs KRNL386), its debuglog in
#                 OUTDIR/W16DBG.LOG
#     -i S:K=V    a SYSTEM.INI setting (repeatable), e.g. w16:profilelog=1
#     -W S:K=V    a WIN.INI setting (repeatable), e.g. intl:iTime=1
#     -I FILE     the CLOCK.INI to start from
#     -g          GDI's calls in OUTDIR/GD.LOG (tools/gdcalls.py reads it)
#     -c CYCLES   DOSBox-X's cycles= (e.g. "fixed 3000": counts that do not
#                 depend on the host's load)
#     -t SECS     time limit (default 240)
# SCRIPT is a SNAP.EXE script (tests/apps/snap.c). Prints the TK.LOG.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
w16=0 krnl=0 gdlog= cycles=max secs=240 sysini= winini= cini=
while getopts wki:W:I:gc:t: opt; do
    case $opt in
    w) w16=1 ;; k) krnl=1 ;; g) gdlog=1 ;; c) cycles=$OPTARG ;; t) secs=$OPTARG ;;
    i) sysini="$sysini
$OPTARG" ;;
    W) winini="$winini
$OPTARG" ;;
    I) cini=$OPTARG ;;
    *) sed -n '2,24p' "$0"; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -eq 2 ] || { sed -n '2,24p' "$0"; exit 2; }
mkdir -p "$1"
d=$(cd "$1" && pwd) script=$2
ref=$root/.tools/ref/win31/cdrive/WINDOWS
make -C "$root" -s build/dos/CLOCK.EXE build/dos/SNAP.EXE >/dev/null
[ $krnl = 0 ] || make -C "$root" -s build/dos/KRNL386.EXE >/dev/null
if [ $w16 = 1 ]; then
    sed 's/^run CLOCK.EXE$/run C:\\CLOCK.EXE/; s/$/\r/' "$script" > "$d/SNAP.TXT"
    files="$d/SNAP.TXT $root/build/dos/CLOCK.EXE"
else
    sed 's/$/\r/' "$script" > "$d/SNAP.TXT"
    files=$d/SNAP.TXT
fi
cp "$ref/WIN.INI" "$d/WIN.INI.in"
printf '%s\n' "$winini" | while IFS= read -r kv; do
    if [ -n "$kv" ]; then python3 -I "$root/tests/scripts/iniset.py" "$d/WIN.INI.in" "$kv"; fi
done
files="$files $d/WIN.INI.in=WINDOWS/WIN.INI"
if [ -n "$cini" ]; then
    sed 's/$/\r/' "$cini" > "$d/CLOCK.INI.in"
    files="$files $d/CLOCK.INI.in=WINDOWS/CLOCK.INI"
fi
get="WINDOWS/CLOCK.INI TK.LOG"
if [ $krnl = 1 ]; then
    files="$files $root/build/dos/KRNL386.EXE=WINDOWS/SYSTEM/KRNL386.EXE"
    sysini="w16:debuglog=C:\\W16DBG.LOG
w16:watchdog=0$sysini"
    get="$get W16DBG.LOG"
fi
[ -z "$gdlog" ] || get="$get GD.LOG"
REFRUN_X=1 REFRUN_TIMEOUT=$secs REFRUN_CYCLES=$cycles REFRUN_FILES="$files" \
    REFRUN_OUT=$d REFRUN_GET="$get" REFRUN_GDLOG=$gdlog REFRUN_INI="$sysini" \
    "$root/tests/refrun.sh" "$root/build/dos/SNAP.EXE" /S > "$d/log.txt" 2>&1 || true
tr -d '\0' < "$d/log.txt"
