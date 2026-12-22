#!/bin/sh
# logwatch.sh OUTDIR PID: beside a boot test (tests/boottest.sh), until PID
# ends or OUTDIR/.logwatch-stop is there: keeps the emulators' logs small, and reports the ones that loop.
# DOSBox-X logs every invalid opcode ("Illegal Unhandled Interrupt Called
# 6"); a machine stuck on one (its INT 6 handler returns to the same
# instruction) writes a gigabyte in a minute or two, and the case may pass
# all the same: the loop starts after Windows has ended, when what the
# case checks is done. A log over 8 MB has its middle given back to the
# disk (a hole: the emulator goes on writing where it was), the first and
# last 512 KB kept; at the end it is cut to those. One whose last lines
# are all that message is a loop: a line in OUTDIR/loops.txt.
#   usage: tests/logwatch.sh OUTDIR PID
set -u
out=$1 pid=$2 max=8388608 keep=524288
looping() { [ "$(tail -c 4000 "$1" | tail -n 20 | grep -ac 'Illegal Unhandled Interrupt Called 6$')" -ge 19 ]; }
logs() { find "$out" \( -name dosbox.log -o -name emu.log \) -type f -size +${max}c 2>/dev/null; }
note() {
    looping "$1" || return 0
    n=${1#"$out"/}
    grep -qsF " $n " "$out/loops.txt" ||
        echo "loop $n : invalid opcode (INT 6) over and over" >> "$out/loops.txt"
}
while kill -0 "$pid" 2>/dev/null && [ ! -e "$out/.logwatch-stop" ]; do
    logs | while read -r f; do
        note "$f"
        s=$(stat -c %s "$f" 2>/dev/null) || continue
        len=$(( (s - 2 * keep) / 4096 * 4096 ))
        [ $len -le 0 ] || fallocate -p -o $keep -l $len "$f" 2>/dev/null
    done
    i=0; while [ $i -lt 5 ] && [ ! -e "$out/.logwatch-stop" ]; do sleep 1; i=$((i + 1)); done
done
# (the emulators have ended: head and tail in one plain file)
logs | while read -r f; do
    note "$f"
    { head -c $keep "$f"; echo; echo "[logwatch: $(stat -c %s "$f") bytes, the middle left out]"; tail -c $keep "$f"; } > "$f.cut" &&
        mv "$f.cut" "$f"
done
