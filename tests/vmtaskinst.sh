#!/bin/sh
# vmtaskinst.sh OUTDIR CONF: the VM Task Manager (VMTASK.EXE,
# ARCHITECTURE.md 15.12) as one program among others, on w16's install
# tree in DOSBox-X at fixed cycles. VMTSOAK.EXE (tests/apps/vmtsoak.c,
# WIN.INI run=; its inst_checks) counts a loop that yields for
# VMTASK_BUSY seconds (default 10) without VMTASK, with its window open
# and minimised (what it takes of the processor); loads a module from a
# 75-character path and reads the Drivers... and Virtual Devices...
# dialogs' lists; starts VMTASK a second time (one must stay, its window
# active); sends WM_ENDSESSION (its place saved, the protected-mode
# INT 2Fh handler gone); writes VMTSOAK.LOG and ends Windows with VMTASK
# still running.
#   CONF  tree    386 Enhanced mode with VMTASK.386
#         novxd   386 Enhanced mode without it (VMTASK hooks INT 2Fh)
#         std     Standard mode (WIN /S)
# Prints OUTDIR/VMTSOAK.LOG and KERNEL's output; exits 1 when a check
# failed, there is no log or Windows did not end cleanly ("w16: back to
# DOS, code 0000" and no fault in OUT.TXT).
# Environment: VMTASK_BUSY, VMTASK_TIME (the time limit, default 400 s),
# DROPIN_CYCLES (default "fixed 30000": the busy counts compare between
# runs).
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
o=$1 conf=${2:-tree}
mkdir -p "$o"
o=$(cd "$o" && pwd)
rm -rf "$o/c"
win=W16 mode="WIN /3 /B"
set -- -T "$root/build/w16" -3
case $conf in
tree) ;;
std) mode="WIN /S /B" ;;
novxd)
    # (dropin's S:-K= removes every device= line: put the others back)
    set -- "$@" -i "386Enh:-device=vmtask.386"
    for l in $(grep -i '^device=' "$root/build/w16/SYSTEM.INI" | tr -d '\r' | grep -iv vmtask); do
        set -- "$@" -i "386Enh:+$l"
    done ;;
*) echo "vmtaskinst.sh OUTDIR tree|novxd|std" >&2; exit 2 ;;
esac
# the longest directory DOS takes (63 characters after C:\), the module
# a .DRV: the Drivers... list shows it with its path
deep=LONGDIR1/LONGDIR2/LONGDIR3/LONGDIR4/LONGDIR5/LONGDIR6/LONGDIR7
drv="C:\\$(echo "$deep" | tr / '\\')\\TKDLB.DRV"
set -- "$@" -c "$mode" -t "${VMTASK_TIME:-400}" -o "$o/c" -p 386 \
    -f "$root/build/dos/VMTSOAK.EXE=$win/VMTSOAK.EXE" -f "$root/build/dos/TKDLB.DLL=$deep/TKDLB.DRV" \
    -i "WIN.INI:windows:run=C:\\$win\\VMTSOAK.EXE" \
    -i "WIN.INI:vmtsoak:launch=C:\\$win\\VMTASK.EXE" -i "WIN.INI:vmtsoak:apps=" -i "WIN.INI:vmtsoak:box=" \
    -i "WIN.INI:vmtsoak:cycles=0" -i "WIN.INI:vmtsoak:busy=${VMTASK_BUSY:-10}" \
    -i "WIN.INI:vmtsoak:drvpath=$drv" -i "WIN.INI:vmtsoak:twice=1" -i "WIN.INI:vmtsoak:endsession=1" \
    -i "WIN.INI:vmtsoak:exitwin=1" \
    -i "WIN.INI:VMTask:Interval=500" -i "WIN.INI:VMTask:IDs=1" -i "WIN.INI:VMTask:Graph=1" \
    -i "WIN.INI:VMTask:Left=0" -i "WIN.INI:VMTask:Top=0"
DROPIN_CYCLES=${DROPIN_CYCLES:-fixed 30000} "$root/tests/dropin.sh" "$@" > "$o/dropin.txt" 2>&1
for f in VMTSOAK.LOG TK.LOG OUT.TXT; do
    l=$(find "$o/c" -maxdepth 3 -iname "$f" | head -1)
    [ -n "$l" ] && tr -d '\r' < "$l" > "$o/$f"
done
if [ ! -f "$o/VMTSOAK.LOG" ]; then
    echo "no VMTSOAK.LOG"
    cat "$o/TK.LOG" 2>/dev/null
    tail -30 "$o/dropin.txt"
    exit 1
fi
cat "$o/VMTSOAK.LOG"
echo "== KERNEL's output"
cat "$o/OUT.TXT" 2>/dev/null
rc=0
grep -q '^CHECK FAIL' "$o/VMTSOAK.LOG" && rc=1
grep -q '^VMTSOAK done' "$o/VMTSOAK.LOG" || rc=1
if grep -aq 'exception\|w16: fault\|watchdog' "$o/OUT.TXT" 2>/dev/null; then
    echo "CHECK FAIL a fault: $(grep -a -m1 'exception\|fault\|watchdog' "$o/OUT.TXT")"; rc=1
elif ! grep -aq 'w16: back to DOS, code 0000' "$o/OUT.TXT" 2>/dev/null; then
    echo "CHECK FAIL Windows did not end (no \"back to DOS\")"; rc=1
else
    echo "CHECK ok Windows ended cleanly with the VM Task Manager running"
fi
exit $rc
