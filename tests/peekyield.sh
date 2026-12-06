#!/bin/sh
# peekyield.sh - probe US49 (tests/apps/us49.c): programs spinning on
# PeekMessage while Program Manager's File > Run, another task's timer,
# paints, keys and SendMessage must go on; on Windows 3.1 and w16's tree,
# Standard and 386 Enhanced mode (tests/inputrun.sh, DOSBox on a virtual
# X display: run it on the remote host, tools/remote-run.sh).
#   usage: tests/peekyield.sh [RUN ...]
#     RUN: ref-std, ref-enh (the reference install, Microsoft's KERNEL),
#     tree-std, tree-enh (build/w16, KRNL386); a suffix after the name
#     (tree-std2) runs it again under that name. Default: all four.
#   PYS=NAME in the environment: tests/scripts/input/NAME.txt instead of
#     peekyield.txt (peekdos: the DOS box stages alone).
# Each run's C:\US49.LOG is printed; the runs are in build/py/RUN.
root=$(pwd) o=$(pwd)/build/py
rm -rf "$o"; mkdir -p "$o"
s=$root/tests/scripts/input/${PYS:-peekyield}.txt
run() {
    n=$1; shift
    DROPIN_NOREDIR=1 "$root/tests/inputrun.sh" -s -b 60 -t 420 "$s" "$o/$n" \
        -f "$root/build/dos/US49.EXE=US49.EXE" -f "$root/build/dos/US49B.EXE=US49B.EXE" \
        -f "$root/assets/CMD.PIF=CMD.PIF" "$@" > "$o/$n.txt" 2>&1
}
want=${*:-ref-std ref-enh tree-std tree-enh}
for n in $want; do
    case $n in
    ref-std*) run $n -r & ;;
    ref-enh*) run $n -r -3 -c 'WIN /3 /B' & ;;
    tree-std*) run $n -T "$root/build/w16" -3 & ;;
    tree-enh*) run $n -T "$root/build/w16" -3 -c 'WIN /3 /B' & ;;
    *) echo "peekyield: no run $n" >&2 ;;
    esac
    sleep 2
done
wait
for n in $want; do
    echo "== $n"
    tr -d '\r' < "$o/$n/work/c/US49.LOG" 2>/dev/null
    tail -2 "$o/$n/input.log"
done
