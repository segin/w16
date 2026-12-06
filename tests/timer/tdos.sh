#!/bin/sh
# The timer services around a DOS program (ARCHITECTURE.md 21.6): the
# timer probe TPR.EXE's section d (tests/timer/tpr.c) started from Program
# Manager, an MS-DOS Prompt started and ended meanwhile
# (tests/scripts/input/tdos.txt, tests/inputrun.sh: DOSBox on a virtual X
# display), with the logging driver TMS.DRV between MMSYSTEM and the timer
# driver, and DRT.DLL (tests/drv/drt.c) as a second boot driver after
# MMSYSTEM, logging its messages and INT 8's owner at DRV_ENABLE and
# DRV_DISABLE; on the reference 3.1 and on w16's install tree. Each run's
# C:\TPR.LOG and C:\DRP.LOG are printed, TPR.LOG checked.
#   usage: tests/timer/tdos.sh [-o OUTDIR] RUN...
#     RUN: ref-std-ms, ref-std-w16, ref-enh-ms (the reference install,
#     Microsoft's KRNL386, Standard or 386 Enhanced mode, Microsoft's
#     TIMER.DRV or w16's), tree-std-w16, tree-std-ms, tree-enh-w16 (w16's
#     install tree with its MMSYSTEM, w16's TIMER.DRV or Microsoft's).
#     Three at a time.
# Exit status: the runs whose log does not show, after the DOS program,
# INT 8 with the timer driver, timeGetTime gone on from where it was and
# keeping time, the periodic event set before called after, and new
# events called (in 386 Enhanced mode on 3.1 the driver does not hook
# INT 8: there only the timing is checked).
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$root/build/tdos
if [ "${1:-}" = -o ]; then out=$2; shift 2; fi
mkdir -p "$out"
dos=$root/build/dos
ref=$root/.tools/ref/win31/cdrive/WINDOWS/SYSTEM
printf d > "$out/TPR.ARG"
run() {
    n=$1
    case $n in
    ref-*) sys=WINDOWS/SYSTEM; set -- -r -3 ;;
    tree-*) sys=W16/SYSTEM; set -- -T "$root/build/w16" -3 ;;
    esac
    case $n in
    ref-*-w16) set -- "$@" -f "$dos/TIMER.DRV=$sys/TIMER.DRV" ;;
    tree-*-ms) set -- "$@" -f "$ref/TIMER.DRV=$sys/TIMER.DRV" ;;
    esac
    case $n in *-enh-*) set -- "$@" -c 'WIN /3 /B' ;; esac
    rm -rf "${out:?}/$n"
    DROPIN_NOREDIR=1 "$root/tests/inputrun.sh" -s -b 60 -t 240 "$root/tests/scripts/input/tdos.txt" "$out/$n" \
        -f "$dos/TPR.EXE=TPR.EXE" -f "$out/TPR.ARG=TPR.ARG" -f "$dos/TPC.DLL=$sys/TPC.DLL" \
        -f "$dos/TMS.DRV=$sys/TMS.DRV" -i 'drivers:timer=tms.drv' \
        -f "$dos/DRT.DLL=$sys/DRT.DLL" -i 'boot:drivers=mmsystem.dll drt.dll' -i 'drt:int8=1' \
        -f "$root/assets/CMD.PIF=CMD.PIF" "$@" > "$out/$n.txt" 2>&1
}
i=0
for n in "$@"; do
    case $n in
    ref-std-ms|ref-std-w16|ref-enh-ms|tree-std-w16|tree-std-ms|tree-enh-w16) ;;
    *) echo "tdos: no run $n" >&2; continue ;;
    esac
    run "$n" &
    i=$((i + 1))
    [ $((i % 3)) -eq 0 ] && wait
    sleep 2
done
wait
fails=0
for n in "$@"; do
    l=$out/$n/work/c/TPR.LOG
    echo "== $n"
    tr -d '\r' < "$l" 2>/dev/null || { echo "(no TPR.LOG)"; fails=$((fails + 1)); continue; }
    echo "-- DRT.DLL, a boot driver after MMSYSTEM (C:\\DRP.LOG)"
    tr -d '\r' < "$out/$n/work/c/DRP.LOG" 2>/dev/null
    w=
    case $n in ref-enh-*) ;; *) w="dos after: INT 8 TIMER|" ;; esac
    want="${w}dos after: timeGetTime keeps time|dos after: periodic 10 ms called|dos after: one-shot 50 ms called once"
    want="$want|dos: timeGetTime across the DOS program went on|dos: periodic 100 ms event set before: called after"
    r=ok
    grep -q '^a DOS program came and went: 1' "$l" || r="no DOS program seen"
    if [ "$r" = ok ]; then
        echo "$want" | tr '|' '\n' | while read -r w; do
            tr -d '\r' < "$l" | grep -qx "$w" || echo "$w"
        done > "$out/$n.miss"
        [ -s "$out/$n.miss" ] && r="not: $(tr '\n' ';' < "$out/$n.miss")"
    fi
    if [ "$r" = ok ]; then echo "ok   tdos $n"
    else echo "FAIL tdos $n: $r ($out/$n)"; fails=$((fails + 1)); fi
done
exit $fails
