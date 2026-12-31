#!/bin/sh
# w16's ADLIB.DRV (drivers/adlib) heard: QEMU's AdLib plays MIDI files under
# w16, with Media Player, and the sound is measured (sound.py; ARCHITECTURE.md
# 24.8).
#   usage: tests/adlib/adlib.sh OUTDIR [TUNE...]
# TUNE: scale, programs, drums, bend (mkmid.py) or a MIDI file. OUTDIR gets
# TUNE.wav and the screens.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"
out=$(cd "$1" && pwd); shift
rc=0
for tune in ${*:-scale programs drums bend}; do
    n=$(basename "$tune" .MID)
    if [ -f "$tune" ]; then cp "$tune" "$out/$n.mid"; else python3 "$root/tests/adlib/mkmid.py" "$n" "$out/$n.mid"; fi
    case $n in programs) secs=75 ;; drums) secs=34 ;; scale|bend) secs=16 ;; *) secs=${ADLIB_SECS:-60} ;; esac
    printf 'ready 200\nsleep 2\nkey spc\nsleep %s\nshot %s\n' "$secs" "$n" > "$out/$n.keys"
    rm -rf "$out/$n"; mkdir "$out/$n"
    python3 -I "$root/tests/qemubox.py" -o "$out/$n" -T "$root/build/w16" -a "${QEMU_ACCEL:-kvm}" -c "${ADLIB_CPU:-host}" -m 64 \
        -w "${ADLIB_MODE:-/3}" -t 400 -F "$out/$n.mid=TUNE.MID" -i 'WIN.INI:windows:run=MPLAYER.EXE C:\TUNE.MID' \
        -q=-audiodev -q="wav,id=a0,path=$out/$n.wav,out.frequency=44100" -q=-device -q=adlib,audiodev=a0,iobase=0x240 \
        "$out/$n.keys" > "$out/$n.txt" 2>&1 || true
    [ ! -f "$out/$n/$n.png" ] || cp "$out/$n/$n.png" "$out/$n.png"
    python3 "$root/tests/adlib/sound.py" "$n" "$out/$n.wav" || rc=1
done
exit $rc
