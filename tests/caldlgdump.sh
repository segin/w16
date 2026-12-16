#!/bin/sh
# Calendar's dialogs' windows dumped (class, text, style, rectangle) on
# QEMU (tests/qemubox.py): SNAP.EXE as the shell of the reference Windows
# 3.1 runs tests/scripts/snap/caldlgs.txt, which starts Calendar, opens each
# dialog as tests/scripts/input/calendar-dlgs.txt does and dumps every
# window; once with Microsoft's Calendar (ms) and once with w16's (w16),
# OUTDIR/<which>.log each run's dump, then the two compared.
#   usage: tests/caldlgdump.sh OUTDIR
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tests/caldlgdump.sh OUTDIR}
mkdir -p "$out"
out=$(cd "$out" && pwd)
make -C "$root" build/dos/SNAP.EXE build/dos/CALENDAR.EXE >/dev/null
accel=tcg cpu=qemu32
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm cpu=host; fi
printf 'sleep 70\n' > "$out/.script"
for who in ms w16; do
    set -- -F "$root/build/dos/SNAP.EXE=WINDOWS/SNAP.EXE" -F "$root/tests/scripts/snap/caldlgs.txt=SNAP.TXT" \
        -i "boot:shell=C:\\WINDOWS\\SNAP.EXE"
    [ $who = ms ] || set -- "$@" -F "$root/build/dos/CALENDAR.EXE=WINDOWS/CALENDAR.EXE"
    rm -rf "$out/$who"
    python3 -I "$root/tests/qemubox.py" -o "$out/$who" -a "$accel" -c "$cpu" -t 120 -C "$out/$who/c" \
        -q=-rtc -q=base=1992-06-15T10:00:00 "$@" "$out/.script" > "$out/$who.txt" 2>&1 || true
    tr -d '\r' < "$out/$who/c/WINDOWS/TK.LOG" > "$out/$who.log" 2>/dev/null || echo "$who: no TK.LOG"
done
diff "$out/ms.log" "$out/w16.log" > "$out/diff.txt" && echo "same" || echo "differ: $out/diff.txt ($(grep -c '^<' "$out/diff.txt") lines)"
