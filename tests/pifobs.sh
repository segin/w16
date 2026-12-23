#!/bin/sh
# Black-box observation of the PIF Editor (probes PE*): run a SNAP.EXE
# script on the reference Windows 3.1 and keep what it produced
# (ARCHITECTURE.md 15.11).
#   usage: tests/pifobs.sh <script.txt> <outdir> [host files for C:\ ...]
# The script is a SNAP.EXE script (tests/apps/snap.c); "run PIFEDIT.EXE"
# starts the original from C:\WINDOWS. PIFOBS_EXE=path runs that file
# instead, copied over C:\WINDOWS\PIFEDIT.EXE (PIFOBS_AS=NAME.EXE: over that
# one instead, e.g. CHARMAP.EXE). PIFOBS_MODE=/3 runs 386
# Enhanced mode (default /S, Standard mode).
# Script directives:
#   ; ini: section:key=value       a WIN.INI key
#   ; sysini: section:key=value    a SYSTEM.INI key
#   ; get: PATH                    a file under C:\ to bring back
#   ; put: SRC=DEST                a file of the checkout as C:\DEST (SRC
#                                  may name the reference install's own
#                                  files under .tools: they are copied at
#                                  test time, never into the repository)
#   ; mode: /3                     the WIN.COM switch, as PIFOBS_MODE
#   ; pre: COMMAND                 a DOS command before Windows
#   ; ports:                       what goes out of COM1 and LPT1 to
#                                  <outdir>/COM1.OUT and LPT1.OUT (DOSBox-X)
#   ; floppyfree: BYTES            a disk in drive B: with so much room
# Afterwards <outdir> holds the screenshots (*.png), SNAP's log (log.txt),
# WIN.INI as the session left it, and the files asked for.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
script=$1 out=$2
shift 2
mkdir -p "$out"
sed 's/$/\r/' "$script" > "$out/SNAP.TXT"
files="$out/SNAP.TXT"
if [ -n "${PIFOBS_EXE:-}" ]; then
    _as=${PIFOBS_AS:-PIFEDIT.EXE}
    cp "$PIFOBS_EXE" "$out/$_as"
    files="$files $out/$_as=WINDOWS/$_as"
fi
# carets must not blink while screenshots are taken
ref=$root/.tools/ref/win31/cdrive
tr -d '\r' < "$ref/WINDOWS/WIN.INI" | sed 's/$/\r/' > "$out/WIN.INI.in"
python3 -I "$root/tests/scripts/iniset.py" "$out/WIN.INI.in" "windows:CursorBlinkRate=${PIFOBS_BLINK:-65000}"
sed -n 's/^; ini: *//p' "$script" | while IFS= read -r s; do
    python3 -I "$root/tests/scripts/iniset.py" "$out/WIN.INI.in" "$s"
done
files="$files $out/WIN.INI.in=WINDOWS/WIN.INI"
if grep -q '^; sysini:' "$script"; then
    tr -d '\r' < "$ref/WINDOWS/SYSTEM.INI" | sed 's/$/\r/' > "$out/SYSTEM.INI.in"
    sed -n 's/^; sysini: *//p' "$script" | while IFS= read -r s; do
        python3 -I "$root/tests/scripts/iniset.py" "$out/SYSTEM.INI.in" "$s"
    done
    files="$files $out/SYSTEM.INI.in=WINDOWS/SYSTEM.INI"
fi
for p in $(sed -n 's/^; put: *//p' "$script"); do
    files="$files $root/${p%%=*}=${p#*=}"
done
# "; var: NAME SRC [OFF=HEX ...]": SRC (of the checkout, or the reference
# install under .tools) with those bytes changed, as C:\NAME
# (tests/scripts/pifedit/pifvar.py; made here, under the output directory)
sed -n 's/^; var: *//p' "$script" | while read -r name src edits; do
    # shellcheck disable=SC2086
    python3 -I "$root/tests/scripts/pifedit/pifvar.py" "$root/$src" "$out/$name.in" $edits
done
for name in $(sed -n 's/^; var: *\([^ ]*\).*/\1/p' "$script"); do
    files="$files $out/$name.in=$name"
done
pre=$(sed -n 's/^; pre: *//p' "$script")
[ -z "$pre" ] || export REFRUN_PRE="$pre"
if grep -q '^; ports:' "$script"; then
    export REFRUN_COM1="$out/COM1.OUT" REFRUN_LPT1="$out/LPT1.OUT"
fi
free=$(sed -n 's/^; floppyfree: *//p' "$script")
if [ -n "$free" ]; then
    dd if=/dev/zero of="$out/b.in" bs=1024 count=1440 2> /dev/null
    mformat -i "$out/b.in" -f 1440 ::
    dd if=/dev/zero of="$out/fill.in" bs=512 count=$((2847 - free / 512)) 2> /dev/null
    mcopy -i "$out/b.in" "$out/fill.in" ::FILL
    export REFRUN_FLOPPY="$out/b.in"
fi
mode=${PIFOBS_MODE:-$(sed -n 's/^; mode: *//p' "$script" | head -1)}
get="WINDOWS/WIN.INI $(sed -n 's/^; get: *//p' "$script" | tr '\n' ' ')"
REFRUN_FILES="$files $*" REFRUN_OUT=$out REFRUN_GET="$get" \
    REFRUN_TIMEOUT=${PIFOBS_TIMEOUT:-180} \
    "$root/tests/refrun.sh" "$root/build/dos/SNAP.EXE" "${mode:-/S}" > "$out/log.txt" || true
for f in "$out"/*.BMP; do
    [ -f "$f" ] && magick "$f" "${f%.BMP}.png" && rm -f "$f"
done
tail -n 3 "$out/log.txt"
