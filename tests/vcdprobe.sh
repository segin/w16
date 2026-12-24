#!/bin/sh
# The virtual COM port device (VCD, device 000Eh; ARCHITECTURE.md 12.32):
# a scenario under Windows 3.1's WIN386 (ms), Windows for Workgroups 3.11's
# (wfw) or w16's (w16), on QEMU with two 16550s, the probe VxD VXQ.386
# (tests/vxd/vxq.c) logging to QEMU's debugging port, COMTW.EXE as
# Windows' shell and COMT.EXE in DOS boxes doing what the scenario's
# scripts say (tests/apps/comt.c). Headless.
#   usage: tests/vcdprobe.sh [-o DIR] ms|wfw|w16 SCENARIO
#     -o DIR   the output directory (default build/vcdprobe-SIDE-SCENARIO)
# SCENARIO: a file of tests/scripts/vcd (without .txt) or a path, in parts:
#   [ini]    SYSTEM.INI settings, SECTION:KEY=VALUE, one a line
#   [win]    COMTW's script      [a] [b]  COMT's in the boxes C:\A.PIF,
#            C:\B.PIF (windowed, running in the background), which the
#            Windows script starts (xC:\A.PIF); [pifa] [pifb] more of
#            tools/mkpif.py's settings for them
#   [peer]   the far end of COM1 (tests/serpeer.py); without it COM1 goes
#            to com1.txt; [peer2] COM2's
#   [input]  qemubox.py's lines (keys, shots), after which Windows' end is
#            waited for
#   [qemu]   more QEMU arguments, one a line; @LPT@: LPT1 there, its bytes
#            in lpt1.txt
# VCDPROBE_TRACE=N: w16's VMM trace ([w16] vmmtrace=N) in vxq.raw too.
# VCDPROBE_NOVCD=1: w16's WIN386 with *vcd taken out of SYSTEM.INI.
# VCDPROBE_WAIT=SECS (100): how long Windows may take to end.
# VCDPROBE_WIN386=FILE: that WIN386.EXE for w16's side; VCDPROBE_FILES:
# more files, SRC=DST each. Output: vxq.txt (the log), peer.txt, run/ (the
# shots, input.log).
set -u
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
o=
while getopts o: opt; do
    case $opt in
    o) o=$OPTARG ;;
    *) sed -n '2,/^set -u/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
side=$1 sc=$2
f=$sc
[ -f "$f" ] || f=$root/tests/scripts/vcd/$sc.txt
[ -f "$f" ] || { echo "no scenario $sc" >&2; exit 2; }
[ -n "$o" ] || o=$root/build/vcdprobe-$side-$(basename "$sc" .txt)
rm -rf "$o"; mkdir -p "$o/s"
o=$(cd "$o" && pwd)
part() { awk -v p="[$1]" '/^\[/ { on = ($0 == p); next } on' "$f"; }
for p in ini win a b pifa pifb peer peer2 input qemu; do part $p > "$o/s/$p"; done
sed 's/$/\r/' "$o/s/win" > "$o/s/W.T"
sed 's/$/\r/' "$o/s/a" > "$o/s/A.T"
sed 's/$/\r/' "$o/s/b" > "$o/s/B.T"
case $side in wfw) ref=$root/.tools/ref/wfw311a/cdrive ;; *) ref=$root/.tools/ref/win31/cdrive ;; esac
base31=$root/.tools/ref/win31/cdrive/WINDOWS
for b in a b; do
    B=$(echo $b | tr a-z A-Z)
    # shellcheck disable=SC2046
    python3 "$root/tools/mkpif.py" "$base31/DOSPRMPT.PIF" "$o/s/$B.PIF" "title=Box $B" 'program=C:\COMT.EXE' \
        "params=C:\\$B.T" 'dir=C:\' windowed=1 background=1 idle=0 allowclose=1 $(cat "$o/s/pif$b") || exit 2
done
sock=$(mktemp -d)
trap 'rm -rf "$sock"; [ -z "${pids:-}" ] || kill $pids 2>/dev/null' EXIT
pids=
ser1=file:$o/com1.txt ser2=null
if [ -s "$o/s/peer" ]; then
    ser1=unix:$sock/1,server=on,wait=off
    python3 -I "$root/tests/serpeer.py" "$sock/1" "$o/s/peer" "$o/peer.txt" &
    pids="$pids $!"
fi
if [ -s "$o/s/peer2" ]; then
    ser2=unix:$sock/2,server=on,wait=off
    python3 -I "$root/tests/serpeer.py" "$sock/2" "$o/s/peer2" "$o/peer2.txt" &
    pids="$pids $!"
fi
{
    [ ! -s "$o/s/input" ] || cat "$o/s/input"
    echo "waitfile WINEXIT.TXT WINEXIT ${VCDPROBE_WAIT:-100}"
} > "$o/s/script"
set --
while read -r l; do [ -z "$l" ] || set -- "$@" -i "$l"; done < "$o/s/ini"
while read -r l; do [ -z "$l" ] || [ "$l" = @LPT@ ] || set -- "$@" "-q=$(echo "$l" | sed "s|@SOCK@|$sock|")"; done < "$o/s/qemu"
for x in ${VCDPROBE_FILES:-}; do set -- "$@" -F "$x"; done
! grep -q "VXS.386" "$o/s/ini" || set -- "$@" -F "$root/build/dos/VXSH.386=VXS.386"
[ "$side" != w16 ] || set -- "$@" -F "${VCDPROBE_WIN386:-$root/build/win386/WIN386.EXE}=WINDOWS/SYSTEM/WIN386.EXE" -i "w16:vmmtraceport=${VCDPROBE_TRACE:+E9}"
[ -z "${VCDPROBE_NOVCD:-}" ] || [ "$side" != w16 ] || set -- "$@" -i '386Enh:-device=*vcd'
[ -z "${VCDPROBE_TRACE:-}" ] || set -- "$@" -i "w16:vmmtrace=$VCDPROBE_TRACE"
# (VCOMM's probe, and LPT1's output, when the scenario names them)
! grep -q 'VXO.386' "$o/s/ini" || set -- "$@" -F "$root/build/dos/VXO.386=VXO.386"
! grep -q '^@LPT@' "$o/s/qemu" || set -- "$@" -P "file:$o/lpt1.txt"
grep -q '^-serial' "$o/s/qemu" || set -- "$@" -q=-serial "-q=$ser2"
accel=tcg cpu=qemu32
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm cpu=host; fi
python3 -I "$root/tests/qemubox.py" -o "$o/run" -a $accel -c $cpu -t "${VCDPROBE_SECS:-240}" -R "$ref" -S "$ser1" \
    -q=-debugcon "-q=file:$o/vxq.raw" -w '/3' \
    -i 'boot:shell=C:\COMTW.EXE' -i '386Enh:+device=C:\VXQ.386' \
    -F "$root/build/dos/VXQ.386=VXQ.386" -F "$root/build/dos/COMTW.EXE=COMTW.EXE" -F "$root/build/dos/COMT.EXE=COMT.EXE" \
    -F "$o/s/W.T=W.T" -F "$o/s/A.T=A.T" -F "$o/s/B.T=B.T" -F "$o/s/A.PIF=A.PIF" -F "$o/s/B.PIF=B.PIF" \
    "$@" "$o/s/script" > "$o/run.txt" 2>&1
tr -d '\r' < "$o/vxq.raw" 2>/dev/null | grep -a '^VXQ' > "$o/vxq.txt"
echo "== $side $sc: $(cat "$o/run/result.txt" 2>/dev/null || tail -n 1 "$o/run.txt")"
cat "$o/vxq.txt"
[ ! -f "$o/peer.txt" ] || { sleep 0.3; sed 's/^/peer /' "$o/peer.txt"; }
[ ! -f "$o/peer2.txt" ] || sed 's/^/peer2 /' "$o/peer2.txt"
[ ! -f "$o/lpt1.txt" ] || echo "lpt1 $(wc -c < "$o/lpt1.txt") bytes, $(md5sum < "$o/lpt1.txt" | cut -c1-8)"
