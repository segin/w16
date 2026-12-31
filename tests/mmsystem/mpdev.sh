#!/bin/sh
# w16's Media Player and Windows 3.1's with the same keys and pretended
# devices (mpt.c: a disc with tracks and a door, frames only, not ready, no
# end of others): the commands their driver gets, how often it is asked,
# the screens (ARCHITECTURE.md 15.34).
#   usage: tests/mmsystem/mpdev.sh OUTDIR
# OUTDIR/ms and OUTDIR/w16: the shots, mpt.txt (the driver's record)
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
rm -rf "$out"
mkdir -p "$out"
cp "$root/.tools/ref/win31/cdrive/WINDOWS/WIN.INI" "$out/WIN.INI"
python3 "$root/tests/scripts/iniset.py" "$out/WIN.INI" windows:run=MPLAYER.EXE windows:CursorBlinkRate=65535 \
    intl:sDecimal=, 'mci extensions:ofs=Offset'
echo x > "$out/x.ofs"
one() {
    who=$1; shift
    set -- -r -f "$out/WIN.INI=WINDOWS/WIN.INI" -f "$root/build/dos/MPT.DRV=WINDOWS/SYSTEM/MPT.DRV" \
        -f "$out/x.ofs=WINDOWS/ONE.OFS" -f "$out/x.ofs=WINDOWS/TWO.OFS" "$@"
    for k in Disc Tape Never Late Offset Hundred Short Mute; do set -- "$@" -i "mci:$k=mpt.drv $k"; done
    "$root/tests/inputrun.sh" -s -b 40 -t 400 "$root/tests/scripts/input/mmmpdev.txt" "$out/$who" "$@" > "$out/$who.txt" 2>&1 || true
    find "$out/$who/work" -name MPT.TXT -exec cp {} "$out/$who/mpt.txt" \;
    find "$out/$who/work" -name MPLAYER.INI -exec cp {} "$out/$who/mplayer.ini" \;
}
one ms &
one w16 -f "$root/build/dos/MPLAYER.EXE=WINDOWS/MPLAYER.EXE" &
wait
[ -f "$out/ms/29-gone.png" ] || { echo "FAIL: 3.1's did not end ($out/ms.txt)"; exit 1; }
r=0
python3 "$root/tests/mmsystem/mpdevcmp.py" "$out/ms" "$out/w16" || r=1
for f in "$out/ms"/[0-9]*.png; do
    n=$(basename "$f" .png)
    # w16's icon; the window behind a message (w16's has closed the device
    # by then); the position of a device that is not ready (w16: 0)
    case $n in 10-icon) a=700 ;; 13-never) a=1500 ;; 14-notready) a=200 ;; *) a=0 ;; esac
    d=$(magick compare -metric AE "$f" "$out/w16/$n.png" "$out/$n-diff.png" 2>&1 >/dev/null || true)
    d=${d%% *}; d=${d%%.*}
    case $d in ''|*[!0-9]*) d=999999 ;; esac
    [ "$d" -le "$a" ] || { echo "FAIL: $n: $d pixels off (allowed $a)"; r=1; }
done
exit $r
