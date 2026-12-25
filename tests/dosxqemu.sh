#!/bin/sh
# DOSX under a V86-mode memory manager: Windows 3.1's Standard mode on
# MS-DOS 4.00 (built from msdos/) in QEMU, HIMEM.SYS and EMM386.EXE from
# the reference install in CONFIG.SYS, a DX probe in the KERNEL slot or
# Windows itself (ARCHITECTURE.md 9.6). DOSBox-X's own EMM386 emulation
# never puts the processor in V86 mode, so it shows nothing of this.
#   usage: tests/dosxqemu.sh OUTDIR ms|w16 PROBE|win [EMM386 options]
#     PROBE    DX1, DX11... as KRNL286.EXE and KRNL386.EXE (its log and
#              WIN's output: OUTDIR/PROBE.LOG, OUT.TXT); win: Windows with
#              its own KERNEL (the screen after DOSXQ_SECS, screen.png)
#     options  what follows EMM386.EXE's name (RAM, NOEMS...); "none": no
#              EMM386 line at all
# DOSXQ_SECS (default 40; the probe's run ends by itself), DOSXQ_ARGS (the
# command tail after "WIN /S"), DOSXQ_DOSX=FILE (another w16 DOSX.EXE),
# DOSXQ_PRE=FILE (a program run before WIN, a TSR), DOSXQ_MEM (megabytes,
# default 16), QEMU_CPU (default host with KVM).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1 host=$2 probe=$3; shift 3
rm -rf "$out"; mkdir -p "$out"; out=$(cd "$out" && pwd)
ref=$root/.tools/ref/win31/cdrive
c=$out/tree; cp -r "$ref/WINDOWS" "$c"; chmod -R u+w "$c"
[ "$host" = ms ] || cp "${DOSXQ_DOSX:-$root/build/dos/DOSX.EXE}" "$c/SYSTEM/DOSX.EXE"
if [ "$probe" != win ]; then
    cp "$root/build/dos/$probe.COM" "$c/SYSTEM/KRNL286.EXE"
    rm -f "$c/SYSTEM/KRNL386.EXE"
fi
printf 'FILES=30\r\nBUFFERS=20\r\nDEVICE=C:\\WINDOWS\\HIMEM.SYS\r\n' > "$out/CONFIG.SYS"
[ "${1:-}" = none ] || printf 'DEVICE=C:\\WINDOWS\\EMM386.EXE %s\r\n' "$*" >> "$out/CONFIG.SYS"
redir=' > C:\\OUT.TXT'
[ "$probe" != win ] || redir=
pre=; prefile=
[ -z "${DOSXQ_PRE:-}" ] || { prefile=$DOSXQ_PRE; pre="C:\\\\$(basename "$DOSXQ_PRE")\r\n"; }
printf "@ECHO OFF\r\n${pre}PATH C:\\\\WINDOWS\r\nCD \\\\WINDOWS\r\nWIN /S ${DOSXQ_ARGS:-}$redir\r\nIF ERRORLEVEL 1 ECHO ERRORLEVEL >> C:\\\\OUT.TXT\r\nECHO WINEXIT >> C:\\\\OUT.TXT\r\nC:\\\\POWEROFF.COM\r\n" > "$out/AUTOEXEC.BAT"
[ -f "$root/build/hdd/MBR.BIN" ] || make -s -C "$root" build/hdd/MBR.BIN >/dev/null
[ -f "$root/build/dos/POWEROFF.COM" ] || make -s -C "$root" build/dos/POWEROFF.COM >/dev/null
img=$out/hdd.img
python3 "$root/tools/mkhdd.py" "$img" --mbr "$root/build/hdd/MBR.BIN" --os tddos \
    "$out/CONFIG.SYS" "$out/AUTOEXEC.BAT" "$root/build/dos/POWEROFF.COM" $prefile "$c=WINDOWS" > "$out/mkhdd.txt" 2>&1
accel=tcg; [ ! -w /dev/kvm ] || accel=kvm
cpu=${QEMU_CPU:-}; [ -n "$cpu" ] || { [ $accel = kvm ] && cpu=host || cpu=qemu32; }
mon=$out/mon.sock
qemu-system-i386 -accel $accel -cpu "$cpu" -m "${DOSXQ_MEM:-16}" -machine pc -vga std -display none -no-reboot \
    -parallel none -serial "file:$out/com1.txt" -monitor "unix:$mon,server,nowait" \
    -drive file="$img",format=raw,if=ide,index=0 > "$out/qemu.txt" 2>&1 &
pid=$!
i=0
while [ $i -lt "${DOSXQ_SECS:-40}" ] && kill -0 $pid 2>/dev/null; do sleep 1; i=$((i + 1)); done
if kill -0 $pid 2>/dev/null; then
    python3 -I - "$mon" "$out/screen.ppm" "$out/regs.txt" <<'PY'
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
time.sleep(0.3)
s.recv(65536)
s.sendall(b'screendump ' + sys.argv[2].encode() + b'\n')
time.sleep(1)
s.recv(65536)
s.sendall(b'info registers\n')
time.sleep(0.3)
open(sys.argv[3], 'wb').write(s.recv(65536))
s.sendall(b'quit\n')
time.sleep(0.5)
PY
    magick "$out/screen.ppm" "$out/screen.png" 2>/dev/null || true
    echo "dosxqemu: still running after ${DOSXQ_SECS:-40} s"
fi
wait $pid 2>/dev/null || true
export MTOOLS_SKIP_CHECK=1
for f in OUT.TXT "$probe.LOG" DOSX.TRC; do mcopy -n -i "$img@@32256" "::$f" "$out/" 2>/dev/null || true; done
rm -rf "$c" "$img"
for f in "$out/$probe.LOG" "$out/OUT.TXT"; do [ ! -f "$f" ] || { echo "== $(basename "$f")"; tr -d '\r' < "$f"; }; done
