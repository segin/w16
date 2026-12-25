#!/bin/sh
# A DOS mouse driver on MS-DOS 4.00 (built from msdos/) in QEMU, a PS/2
# mouse moved and pressed from outside at each step M33.COM announces on
# COM1 (tests/dos/m33.asm; ARCHITECTURE.md 12.46):
#   usage: tests/mousecom.sh OUTDIR ms|w16 [box|win]
# box: under w16 (build/w16, 386 Enhanced mode), M33.COM in a full-screen DOS
# box, the driver loaded before Windows; OUTDIR/before.ppm and
# box.ppm are Windows' screen after it, before and after a move of the mouse.
# win: M33W.COM (tests/dos/m33w.asm) in a windowed box, the pointer moved over
# it: under w16, or for ms under Windows 3.1; OUTDIR/M33W.LOG, win.png.
# ms: Windows 3.1's MOUSE.COM (.tools/ref/win31/src/MOUSE.CO_, expanded);
# w16: build/dos/MOUSE.COM (MOUSECOM_MSDRV=1: Microsoft's there too). OUTDIR gets M33.LOG and the driver's words.
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1 host=$2 box=${3:-}
rm -rf "$out"; mkdir -p "$out"; out=$(cd "$out" && pwd)
if [ "$host" = ms ] || [ -n "${MOUSECOM_MSDRV:-}" ]; then
    python3 -I "$root/tests/szdd.py" "$root/.tools/ref/win31/src/MOUSE.CO_" "$out/MOUSE.COM"
else cp "$root/build/dos/MOUSE.COM" "$out/MOUSE.COM"; fi
printf 'FILES=30\r\nBUFFERS=20\r\n' > "$out/CONFIG.SYS"
printf '@ECHO OFF\r\nC:\\MOUSE.COM > C:\\DRV.TXT\r\nC:\\M33.COM\r\nC:\\MOUSE.COM OFF >> C:\\DRV.TXT\r\nC:\\POWEROFF.COM\r\n' > "$out/AUTOEXEC.BAT"
img=$out/hdd.img
if [ "$box" = win ]; then
    ref=$root/.tools/ref/win31/cdrive/WINDOWS
    python3 -I "$root/tools/mkpif.py" "$ref/DOSPRMPT.PIF" "$out/M33W.PIF" windowed=1 'program=C:\M33W.COM' title=M33W params= > /dev/null
    if [ "$host" = ms ]; then dir=WINDOWS; cp -r "$ref" "$out/W"; chmod -R u+w "$out/W"; else dir=W16; cp -r "$root/build/w16" "$out/W"; fi
    printf 'FILES=30\r\nBUFFERS=20\r\nDEVICE=C:\\HIMEMX.EXE\r\n' > "$out/CONFIG.SYS"
    printf '@ECHO OFF\r\nC:\\MOUSE.COM > C:\\DRV.TXT\r\nPATH C:\\%s\r\nSET TEMP=C:\\\r\nCD \\%s\r\nWIN /3\r\n' $dir $dir > "$out/AUTOEXEC.BAT"
    for k in 'windows:run=C:\M33W.PIF' windows:MouseSpeed=0 windows:MouseThreshold1=0 windows:MouseThreshold2=0; do
        python3 -I "$root/tests/scripts/iniset.py" "$out/W/WIN.INI" "$k"
    done
    set -- "${W16_HIMEMX:-$root/.tools/himemx/HIMEMX.EXE}=HIMEMX.EXE" "$out/W=$dir" "$root/build/dos/M33W.COM" "$out/M33W.PIF"
elif [ -n "$box" ]; then
    printf 'FILES=30\r\nBUFFERS=20\r\nDEVICE=C:\\HIMEMX.EXE\r\n' > "$out/CONFIG.SYS"
    printf '@ECHO OFF\r\nC:\\MOUSE.COM > C:\\DRV.TXT\r\nPATH C:\\W16\r\nSET TEMP=C:\\\r\nCD \\W16\r\nWIN /3\r\n' > "$out/AUTOEXEC.BAT"
    set -- "${W16_HIMEMX:-$root/.tools/himemx/HIMEMX.EXE}=HIMEMX.EXE" "$out/W16=W16"
    cp -r "$root/build/w16" "$out/W16"
    python3 -I "$root/tests/scripts/iniset.py" "$out/W16/WIN.INI" "windows:run=C:\M33.COM"
else set --; fi
python3 "$root/tools/mkhdd.py" "$img" --mbr "$root/build/hdd/MBR.BIN" --os tddos ${box:+--cyl 200} "$out/CONFIG.SYS" \
    "$out/AUTOEXEC.BAT" "$out/MOUSE.COM" "$root/build/dos/M33.COM" "$root/build/dos/POWEROFF.COM" "$@" > "$out/mkhdd.txt" 2>&1
python3 -I - "$out" "$img" "$box" <<'PY'
import json, os, socket, subprocess, sys, time
out, img, box = sys.argv[1:4]
q, com = out + '/qmp.sock', out + '/com.sock'
accel = 'kvm' if os.access('/dev/kvm', os.W_OK) else 'tcg'
p = subprocess.Popen(['qemu-system-i386', '-accel', accel, '-m', '16', '-machine', 'pc', '-vga', 'std', '-display', 'none',
    '-no-reboot', '-parallel', 'none', '-qmp', 'unix:%s,server,nowait' % q, '-serial', 'unix:%s,server,nowait' % com,
    '-drive', 'file=%s,format=raw,if=ide,index=0' % img], stdout=open(out + '/qemu.txt', 'w'), stderr=subprocess.STDOUT)
def conn(path):
    for i in range(100):
        s = socket.socket(socket.AF_UNIX)
        try:
            s.connect(path)
            return s
        except OSError:
            time.sleep(0.05)
    raise SystemExit('no ' + path)
c = conn(com)
m = conn(q)
f = m.makefile('rw')
f.readline()
def cmd(name, **a):
    f.write(json.dumps({'execute': name, 'arguments': a}) + '\n'); f.flush()
    while True:
        r = json.loads(f.readline())
        if 'return' in r or 'error' in r: return r
cmd('qmp_capabilities')
def move(x, y):
    cmd('input-send-event', events=[{'type': 'rel', 'data': {'axis': 'x', 'value': x}}, {'type': 'rel', 'data': {'axis': 'y', 'value': y}}])
    time.sleep(0.05)
def btn(b, down):
    cmd('input-send-event', events=[{'type': 'btn', 'data': {'button': b, 'down': down}}])
    time.sleep(0.1)
# each step: small moves (no double speed), larger ones, buttons
steps = [
    lambda: [move(2, 0) for i in range(10)],
    lambda: [move(0, 2) for i in range(10)],
    lambda: [move(-1, -1) for i in range(20)],
    lambda: [btn('left', True), btn('left', False)],
    lambda: [btn('right', True), move(3, 0), btn('left', True), btn('left', False), btn('right', False)],
    lambda: [move(20, 0) for i in range(5)],
    lambda: [move(-40, -30) for i in range(5)],
    lambda: [move(-100, -100) for i in range(12)],
]
if box == 'win':
    at = [0, 0]
    def go(x, y):
        if at == [0, 0]:
            for i in range(20): move(-60, -60)
        while at != [x, y]:
            d = [max(-40, min(40, x - at[0])), max(-40, min(40, y - at[1]))]
            move(*d)
            at[0] += d[0]; at[1] += d[1]
    def click(b): btn(b, True); btn(b, False)
    # places in the window: its client area begins at 4, 23
    steps = [
        lambda: go(104, 83),
        lambda: go(204, 123),
        lambda: click('left'),
        lambda: [btn('left', True), go(284, 147), btn('left', False), cmd('screendump', filename=out + '/win.ppm')],
        lambda: click('right'),
        lambda: [go(286, 147), go(296, 147)],
        lambda: [go(300, 460), go(304, 90)],
        lambda: go(204, 123),
    ]
c.settimeout(150)
b = b''
t0 = time.time()
try:
    while time.time() - t0 < 240:
        d = c.recv(16)
        if not d: break
        b += d
        while len(b) >= 2:
            i = b.find(b'S')
            if i < 0 or len(b) < i + 2: break
            n = b[i + 1] - 48
            b = b[i + 2:]
            if 0 <= n < len(steps): steps[n]()
            if box and n == len(steps) - 1: raise socket.timeout
except (OSError, socket.timeout):
    pass
if box == 'win':
    time.sleep(10)
    cmd('screendump', filename=out + '/end.ppm')
    p.kill()
elif box:
    time.sleep(8)
    cmd('screendump', filename=out + '/before.ppm')
    for i in range(5): move(5, 5)       # Windows' own pointer again
    time.sleep(1)
    cmd('screendump', filename=out + '/box.ppm')
    p.kill()
try:
    p.wait(20)
except subprocess.TimeoutExpired:
    try: cmd('screendump', filename=out + '/stuck.ppm')
    except Exception: pass
    p.kill()
    print('mousecom: still running')
PY
export MTOOLS_SKIP_CHECK=1
log=M33; [ "$box" != win ] || log=M33W
for n in $log.LOG DRV.TXT; do mcopy -n -i "$img@@32256" "::$n" "$out/$n" 2>/dev/null || echo "mousecom: no $n"; done
rm -rf "$img" "$out/W16" "$out/W"
[ ! -f "$out/$log.LOG" ] || { tr -d '\r' < "$out/$log.LOG" > "$out/m33.txt"; grep -q '^end' "$out/m33.txt"; }
