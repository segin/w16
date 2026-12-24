#!/usr/bin/env python3
"""qemubox.py - drive a Windows session on QEMU's PC with an input script.

A hard disk image booting TD-DOS (tools/mkhdd.py: the MS-DOS 4.00 build
of tools/msdos-build.sh; W16_DOS=freedos: FreeDOS), an XMS driver in CONFIG.SYS, and AUTOEXEC.BAT
running WIN; QEMU headless (-display none), its keyboard driven through
QMP (send-key) and its screen captured by QMP's screendump.

usage: qemubox.py -o OUTDIR [options] SCRIPT

  -T TREE    an install tree (build/w16) booted as C:\\W16; default the
             reference Windows 3.1 (.tools/ref/win31/cdrive/WINDOWS)
  -R DIR     another reference C: drive (.tools/ref/wfw311a/cdrive)
  -S SPEC    COM1's QEMU character device instead of the file com1.txt
             (e.g. unix:SOCK,server=on,wait=off); -q=-serial -q=SPEC: COM2
  -P SPEC    LPT1's (default none: no such port), e.g. file:lpt1.txt
  -I IMAGE   boot a copy of this hard disk image instead (MBR, FAT16 at
             sector 63) as it is; -T, -x, -i, -f leave it alone
  -m MB      memory (default 64)      -c CPU   -cpu model (default qemu32)
  -a ACCEL   kvm or tcg (default kvm when /dev/kvm opens)
  -x XMS     the XMS driver (default HIMEMX on FreeDOS, else the
             reference install's HIMEM.SYS)
  -w ARGS    WIN's arguments (default /3)
  -i [FILE:]SEC:KEY=VALUE  a setting in SYSTEM.INI, or in FILE of the
             Windows directory (WIN.INI:...) (repeatable)
  -f SRC=DEST  a file put in the Windows directory as DEST (repeatable)
  -F SRC=PATH  a file put at PATH of C: (WINDOWS/X.EXE, or X.CAL in the
             root) (repeatable)
  -C DIR     the whole of C:\\ copied to DIR after the run
  -g NAME    a file of C:\\ copied to OUTDIR after the run (repeatable)
  -q ARG     one more QEMU argument (repeatable, e.g. -q=-device -q=sb16)
  -t SECS    the whole run's time limit (default 300)
  -L         a loaded host: QEMU on one processor of this machine, shared
             with a busy loop (QEMU's processor then runs about half the
             time, in slices: as on a desktop busy with other work)
  -D UI      QEMU's own window (-display UI, e.g. gtk or sdl) instead of
             none, on the X display in $DISPLAY: run it under xvfb-run,
             never on a desktop (QEMU's GTK window and a Sound Blaster
             16 playing starve the guest: ARCHITECTURE.md 12.10)

SCRIPT lines (as tests/inputrun.sh's, the keys QEMU's names or xdotool's
common ones): sleep SECS, key KEY[+KEY...] ..., type TEXT, shot NAME;
mouse X Y (the pointer to the top left corner, then to X,Y in steps of
2 mickeys, below the driver's acceleration threshold: a pixel each),
click, dclick (the left button), down, up (it pressed or released alone),
move DX DY (the pointer moved by DX, DY pixels, the buttons as they are: a
drag), wiggle N (N small moves there and back);
ready MAX (until Windows is up: the screen unchanged for 5 seconds with an
active window's caption on it, at most MAX seconds); settle MAX (until two
screens a second apart are the same); waitfile PATH TEXT MAX (until the
file PATH of C:\\ holds TEXT, e.g. WINDOWS/BOOTLOG.TXT INITDONE=TSRQuery);
regs NAME (the processor's registers, five times, in OUTDIR/NAME.txt);
press KEY MS (the key down, held MS milliseconds, up: QMP's
input-send-event); hmp NAME COMMAND (a monitor command's output added to
OUTDIR/NAME.txt); lag NAME N [X Y W H] (the pointer moved 16 pixels
right and back N times from where the last mouse line put it, each move
timed until the screen around the pointer changes: how long the system
takes to draw the pointer anew, its median and longest in OUTDIR/NAME.txt;
a region X,Y,W,H to watch instead, e.g. away from a moving picture);
drag NAME [HZ [X Y W H]] (the pointer moved 2 pixels right every 20 ms
for 2 s from where the last mouse line put it, over a plain background,
or a pixel HZ times a second, up to 400 pixels; the screen read
meanwhile: how far the pointer drawn trails the pointer moved, as time,
its mean and longest in OUTDIR/NAME.txt; with a region X Y W H,
also how often the picture there changed meanwhile: a movie's frame
rate); fps NAME SECS X Y W H (how often the picture in the region
changed in SECS seconds, the pointer left alone).
Shots land in OUTDIR/NAME.png; QEMU's process ID in OUTDIR/qemu.pid; COM1 (under w16, [w16] vmmtrace=1's
trace) in OUTDIR/com1.txt; QEMU's output in OUTDIR/qemu.out; the end:
OUTDIR/result.txt ("running" when QEMU was still up after the script,
else how it ended).
"""
import argparse
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOS = os.path.join(ROOT, 'build/msdos/src')
REF = os.path.join(ROOT, '.tools/ref/win31/cdrive')
KEYDELAY = float(os.environ.get('QEMUBOX_KEYDELAY', '0.1'))

KEYS = {'return': 'ret', 'enter': 'kp_enter', 'escape': 'esc', 'space': 'spc',
        'backspace': 'backspace', 'tab': 'tab', 'up': 'up', 'down': 'down',
        'left': 'left', 'right': 'right', 'ctrl': 'ctrl', 'control': 'ctrl',
        'alt': 'alt', 'shift': 'shift', 'delete': 'delete', 'home': 'home',
        'end': 'end', 'prior': 'pgup', 'next': 'pgdn'}
CHARS = {' ': 'spc', '.': 'dot', ',': 'comma', '/': 'slash', '\\': 'backslash',
         '-': 'minus', '=': 'equal', ';': 'semicolon', "'": 'apostrophe',
         '[': 'bracket_left', ']': 'bracket_right', '`': 'grave_accent'}
SHIFTED = {':': 'semicolon', '*': '8', '?': 'slash', '_': 'minus', '+': 'equal',
           '>': 'dot', '<': 'comma', '"': 'apostrophe', '!': '1', '|': 'backslash'}


def keyname(k):
    lk = k.lower()
    if lk in KEYS:
        return KEYS[lk]
    if len(lk) > 1 and lk[0] == 'f' and lk[1:].isdigit():
        return lk
    return lk


class QMP:
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX)
        for _ in range(200):
            try:
                self.s.connect(path)
                break
            except OSError:
                time.sleep(0.05)
        self.f = self.s.makefile('rw')
        self.f.readline()
        self.cmd('qmp_capabilities')

    def cmd(self, name, **args):
        self.f.write(json.dumps({'execute': name, 'arguments': args}) + '\n')
        self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if 'return' in r or 'error' in r:
                return r

    def move(self, dx, dy):
        return self.cmd('input-send-event', events=[
            {'type': 'rel', 'data': {'axis': 'x', 'value': dx}},
            {'type': 'rel', 'data': {'axis': 'y', 'value': dy}}])

    def button(self, down, btn='left'):
        return self.cmd('input-send-event', events=[
            {'type': 'btn', 'data': {'down': down, 'button': btn}}])

    def key1(self, name, down):
        return self.cmd('input-send-event', events=[
            {'type': 'key', 'data': {'down': down, 'key': {'type': 'qcode', 'data': name}}}])

    def keys(self, names, hold=100):
        return self.cmd('send-key', keys=[{'type': 'qcode', 'data': n} for n in names],
                        **{'hold-time': hold})


def mkimage(a, work):
    img = os.path.join(work, 'hdd.img')
    if a.image:
        shutil.copyfile(a.image, img)       # writable, whatever the original's mode
        return img
    if a.tree:
        wdir = 'W16'
        shutil.copytree(a.tree, os.path.join(work, wdir))
    else:
        wdir = 'WINDOWS'
        shutil.copytree(os.path.join(a.ref or REF, 'WINDOWS'), os.path.join(work, wdir))
    for spec in a.files:
        src, _, dest = spec.partition('=')
        shutil.copy(src, os.path.join(work, wdir, dest or os.path.basename(src).upper()))
    root_files = []
    for spec in a.cfiles:
        # (a path of C:\: into the tree when it has a directory, else a
        # file of the root)
        src, _, dest = spec.partition('=')
        dest = dest or os.path.basename(src).upper()
        if '/' in dest:
            d = os.path.join(work, dest)
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.copy(src, d)
        else:
            root_files.append('%s=%s' % (src, dest))
    for spec in a.ini:
        # [FILE:]SEC:KEY=VALUE (FILE a file of the Windows directory)
        f, _, rest = spec.partition(':')
        if f.upper().endswith('.INI'):
            ini, spec = os.path.join(work, wdir, f.upper()), rest
        else:
            ini = os.path.join(work, wdir, 'SYSTEM.INI')
        subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'tests/scripts/iniset.py'),
                        ini, spec], check=True)
    # (FreeDOS: HIMEMX; Microsoft's HIMEM.SYS 3.07 crashes under its
    # kernel 2046 whatever its A20 options, before COMMAND.COM runs)
    himemx = os.path.join(ROOT, '.tools/himemx/HIMEMX.EXE')
    if (os.environ.get('W16_DOS') or 'tddos') == 'freedos' and os.path.exists(himemx):
        xms = a.xms or himemx
    else:
        xms = a.xms or os.path.join(REF, 'WINDOWS/HIMEM.SYS')
    xname = os.path.basename(xms).upper()
    with open(os.path.join(work, 'CONFIG.SYS'), 'wb') as f:
        f.write(('FILES=40\r\nBUFFERS=20\r\nDEVICE=C:\\%s\r\n' % xname).encode())
    with open(os.path.join(work, 'AUTOEXEC.BAT'), 'wb') as f:
        f.write(('@ECHO OFF\r\nPATH C:\\%s;C:\\\r\nSET TEMP=C:\\\r\nCD \\%s\r\n'
                 'WIN %s\r\nCD \\\r\nECHO WINEXIT> C:\\WINEXIT.TXT\r\nC:\\POWEROFF.COM\r\n'
                 % (wdir, wdir, a.win)).encode())
    subprocess.run([sys.executable, os.path.join(ROOT, 'tools/mkhdd.py'), img,
                    '--mbr', os.path.join(ROOT, 'build/hdd/MBR.BIN'),
                    '--os', os.environ.get('W16_DOS') or 'tddos',
                    os.path.join(work, 'CONFIG.SYS'), os.path.join(work, 'AUTOEXEC.BAT'),
                    '%s=%s' % (xms, xname), os.path.join(ROOT, 'build/dos/POWEROFF.COM'),
                    '%s=%s' % (os.path.join(work, wdir), wdir)] + root_files, check=True,
                   stdout=subprocess.DEVNULL)
    return img


def screen(q, work):
    """the screen now, as a PIL image (or None)"""
    ppm = os.path.join(work, 'screen.ppm')
    q.cmd('screendump', filename=ppm)
    try:
        from PIL import Image
        return Image.open(ppm).convert('RGB')
    except Exception:
        return None


def same(a, b):
    return a is not None and b is not None and a.size == b.size and a.tobytes() == b.tobytes()


def ready(q, work, limit):
    """until Windows is up: the screen unchanged for 5 seconds, not blank,
    with an active caption (500 pixels of its dark blue) on it"""
    t0 = time.time()
    last, since = None, None
    while time.time() - t0 < limit:
        time.sleep(1)
        im = screen(q, work)
        if im is None:
            continue
        if same(im, last):
            if since is None:
                since = time.time()
            if time.time() - since >= 5 and len(im.getcolors(1 << 24) or ()) > 1:
                # (the active caption's dark blue: 0,0,128 in Windows'
                # palette, 0,0,168 on QEMU's VGA)
                navy = sum(n for n, c in im.getcolors(1 << 24) if c[0] < 32 and c[1] < 32 and c[2] >= 112)
                if navy >= 500:
                    return 'ready after %d s' % (time.time() - t0)
        else:
            since = None
        last = im
    return 'not ready in %d s' % limit


def settle(q, work, limit):
    t0 = time.time()
    last = screen(q, work)
    while time.time() - t0 < limit:
        time.sleep(1)
        im = screen(q, work)
        if same(im, last):
            return 'settled after %d s' % (time.time() - t0)
        last = im
    return 'not settled in %d s' % limit


def waitfile(img, path, text, limit):
    """until the file PATH of C: holds TEXT (read from the image while
    QEMU runs: what DOS has written out)"""
    env = dict(os.environ, MTOOLS_SKIP_CHECK='1')
    t0 = time.time()
    while time.time() - t0 < limit:
        r = subprocess.run(['mtype', '-i', img + '@@32256', '::' + path.replace('/', '\\')],
                           capture_output=True, env=env)
        if text.encode() in r.stdout:
            return 'found after %d s' % (time.time() - t0)
        time.sleep(1)
    return 'not found in %d s' % limit


def shot(q, out, name):
    ppm = os.path.join(out, name + '.ppm')
    q.cmd('screendump', filename=ppm)
    try:
        from PIL import Image
        Image.open(ppm).save(os.path.join(out, name + '.png'))
        os.unlink(ppm)
    except Exception:
        pass


def grab(q, path, box):
    q.cmd('screendump', filename=path)
    from PIL import Image
    return Image.open(path).convert('RGB').crop(box).tobytes()


def lag(q, out, name, n, pos, region):
    # the pointer 16 pixels right (eight moves of 2 mickeys: no
    # acceleration) and back, each timed to the first change of the screen
    # around it (QMP screendumps as fast as they come, at most 3 s)
    x, y = pos
    box = region or (max(0, x - 8), max(0, y - 8), x + 40, y + 40)
    if region:
        box = (box[0], box[1], box[0] + box[2], box[1] + box[3])
    ppm = os.path.join(out, '.lag.ppm')
    res = []
    for i in range(n):
        before = grab(q, ppm, box)
        d = 2 if i % 2 == 0 else -2
        t = time.time()
        for _ in range(8):
            q.move(d, 0)
        while True:
            el = time.time() - t
            if grab(q, ppm, box) != before or el > 3:
                break
        res.append(el)
        time.sleep(0.15)
    os.unlink(ppm)
    s = sorted(res)
    with open(os.path.join(out, name + '.txt'), 'a') as f:
        f.write('lag ms: median %d max %d n %d (%s)\n' % (
            s[len(s) // 2] * 1000, s[-1] * 1000, len(s),
            ' '.join('%d' % (v * 1000) for v in res)))


def fps(q, out, name, secs, region):
    from PIL import Image
    box = (region[0], region[1], region[0] + region[2], region[1] + region[3])
    ppm = os.path.join(out, '.fps.ppm')
    last, n, t0 = None, 0, time.time()
    while time.time() - t0 < secs:
        q.cmd('screendump', filename=ppm)
        b = Image.open(ppm).convert('RGB').crop(box).tobytes()
        if last is not None and b != last:
            n += 1
        last = b
    os.unlink(ppm)
    with open(os.path.join(out, name + '.txt'), 'a') as f:
        f.write('fps: %.1f (%d changes in %.1f s)\n' % (n / secs, n, secs))


def drag(q, out, name, pos, region=None, hz=50):
    # moves of 2 mickeys 50 times a second for 2 s (100 pixels a second),
    # or of 1 mickey HZ times a second (a host mouse's report rate) for
    # up to 400 pixels; the pointer drawn: the rightmost pixel unlike the
    # background in the rows below the hotspot, minus where it was at the
    # start. The moves come from a thread of their own, so that reading
    # the screen does not hold them up
    import threading
    from PIL import Image
    step = 2 if hz <= 50 else 1
    total = min(200 if hz <= 50 else 400, int(step * hz * 2))
    speed = float(step * hz)
    x, y = pos
    box = (x, y, x + total + 60, y + 12)
    ppm = os.path.join(out, '.drag.ppm')
    lock = threading.Lock()
    vbox = region and (region[0], region[1], region[0] + region[2], region[1] + region[3])
    vid = {'last': None, 'n': 0}

    def edge():
        with lock:
            q.cmd('screendump', filename=ppm)
        full = Image.open(ppm).convert('RGB')
        if vbox:
            b = full.crop(vbox).tobytes()
            if vid['last'] is not None and b != vid['last']:
                vid['n'] += 1
            vid['last'] = b
        im = full.crop(box)
        px = im.load()
        bg = px[box[2] - box[0] - 1, 0]
        m = -1
        for j in range(im.size[1]):
            for i in range(im.size[0] - 1, -1, -1):
                if px[i, j] != bg:
                    m = max(m, i)
                    break
        return m
    st = {'sent': 0}

    def mover():
        t0 = time.time()
        while st['sent'] < total:
            due = int((time.time() - t0) * hz) + 1
            while st['sent'] < min(total, due * step):
                with lock:
                    q.move(step, 0)
                st['sent'] += step
            time.sleep(max(0.0, t0 + due / float(hz) - time.time()))
    e0 = edge()
    lags = []
    th = threading.Thread(target=mover)
    t0 = time.time()
    th.start()
    while th.is_alive():
        sent = st['sent']
        e = edge()
        if e >= 0 and sent > 10 * step:
            lags.append((sent - (e - e0)) / speed)
    el = time.time() - t0
    nv = vid['n']
    time.sleep(3)
    e = edge()
    os.unlink(ppm)
    lags.sort()
    with open(os.path.join(out, name + '.txt'), 'a') as f:
        f.write('drag %d Hz trail ms: mean %d max %d samples %d, moved %d of %d in %.1f s%s\n' % (
            hz, 1000 * sum(lags) / max(1, len(lags)), 1000 * (lags[-1] if lags else 0),
            len(lags), e - e0, total, el, ', picture %.1f fps' % (nv / el) if vbox else ''))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-o', dest='out', required=True)
    ap.add_argument('-T', dest='tree')
    ap.add_argument('-R', dest='ref')
    ap.add_argument('-S', dest='serial')
    ap.add_argument('-P', dest='parallel', default='none')
    ap.add_argument('-I', dest='image')
    ap.add_argument('-m', dest='mem', default='64')
    ap.add_argument('-c', dest='cpu', default='qemu32')
    ap.add_argument('-a', dest='accel')
    ap.add_argument('-x', dest='xms')
    ap.add_argument('-w', dest='win', default='/3')
    ap.add_argument('-i', dest='ini', action='append', default=[])
    ap.add_argument('-f', dest='files', action='append', default=[])
    ap.add_argument('-g', dest='get', action='append', default=[])
    ap.add_argument('-F', dest='cfiles', action='append', default=[])
    ap.add_argument('-C', dest='cdir')
    ap.add_argument('-q', dest='qemu', action='append', default=[])
    ap.add_argument('-t', dest='limit', type=int, default=300)
    ap.add_argument('-L', dest='load', action='store_true')
    ap.add_argument('-D', dest='ui', default='none')
    ap.add_argument('script')
    a = ap.parse_args()
    if a.ui == 'none':
        os.environ.pop('DISPLAY', None)
    os.environ.pop('WAYLAND_DISPLAY', None)
    accel = a.accel or ('kvm' if os.access('/dev/kvm', os.R_OK | os.W_OK) else 'tcg')
    if a.cpu == 'host' and accel != 'kvm':
        print('skip qemubox: -cpu host needs KVM')
        return 0
    os.makedirs(a.out, exist_ok=True)
    out = os.path.abspath(a.out)
    work = tempfile.mkdtemp(prefix='w16-qemubox.')
    hog = None
    try:
        img = mkimage(a, work)
        sock = os.path.join(work, 'qmp.sock')
        pin = None
        if a.load:
            # one of this process's processors, picked by its PID (parallel
            # runs spread out), for QEMU and a busy loop beside it
            cpus = sorted(os.sched_getaffinity(0))
            pin = {cpus[os.getpid() % len(cpus)]}
            hog = subprocess.Popen(['sh', '-c', 'while :; do :; done'],
                                   preexec_fn=lambda: os.sched_setaffinity(0, pin))
        qemu = subprocess.Popen(
            ['qemu-system-i386', '-accel', accel, '-cpu', a.cpu, '-m', a.mem,
             '-machine', 'pc', '-vga', 'std', '-display', a.ui, '-no-reboot',
             '-monitor', 'none', '-parallel', a.parallel,
             '-serial', a.serial or 'file:' + os.path.join(out, 'com1.txt'),
             '-qmp', 'unix:%s,server=on,wait=off' % sock,
             '-drive', 'file=%s,format=raw,if=ide,index=0' % img] + a.qemu,
            stdout=open(os.path.join(out, 'qemu.out'), 'wb'), stderr=subprocess.STDOUT,
            preexec_fn=(lambda: os.sched_setaffinity(0, pin)) if pin else None)
        open(os.path.join(out, 'qemu.pid'), 'w').write('%d\n' % qemu.pid)
        t0 = time.time()
        q = QMP(sock)
        log = open(os.path.join(out, 'input.log'), 'w')
        pos = (0, 0)
        for line in open(a.script):
            line = line.strip()
            if not line or line.startswith(';') or line.startswith('#'):
                continue
            if qemu.poll() is not None or time.time() - t0 > a.limit:
                break
            op, _, arg = line.partition(' ')
            log.write('%7.1f %s\n' % (time.time() - t0, line))
            log.flush()
            if op == 'sleep':
                time.sleep(float(arg))
            elif op == 'ready':
                log.write('        %s\n' % ready(q, work, float(arg or 120)))
            elif op == 'settle':
                log.write('        %s\n' % settle(q, work, float(arg.split()[0] if arg else 30)))
            elif op == 'waitfile':
                v = arg.split()
                log.write('        %s\n' % waitfile(img, v[0], v[1], float(v[2]) if len(v) > 2 else 120))
            elif op == 'shot':
                shot(q, out, arg)
            elif op == 'regs':
                # the processor's registers now (QEMU's monitor), five
                # times 0.2 s apart: where a hung session spins
                with open(os.path.join(out, arg + '.txt'), 'w') as f:
                    for _ in range(5):
                        r = q.cmd('human-monitor-command', **{'command-line': 'info registers'})
                        f.write(r.get('return', '') + '\n')
                        time.sleep(0.2)
            elif op == 'mouse':
                x, y = (int(v) for v in arg.split())
                pos = (x, y)
                for _ in range(120):
                    q.move(-40, -40)
                    time.sleep(0.01)
                while x > 0 or y > 0:
                    dx, dy = min(x, 2), min(y, 2)
                    q.move(dx, dy)
                    x -= dx
                    y -= dy
                    time.sleep(0.005)
            elif op in ('click', 'dclick'):
                for _ in range(2 if op == 'dclick' else 1):
                    q.button(True)
                    time.sleep(0.05)
                    q.button(False)
                    time.sleep(0.08)
            elif op in ('down', 'up'):
                # the left button pressed or released where the pointer is
                q.button(op == 'down')
                time.sleep(0.1)
            elif op == 'move1':
                # as move, in steps of 1 mickey (no acceleration anywhere)
                dx, dy = (int(v) for v in arg.split())
                while dx or dy:
                    sx = max(-1, min(1, dx))
                    sy = max(-1, min(1, dy))
                    q.move(sx, sy)
                    dx -= sx
                    dy -= sy
                    time.sleep(0.01)
            elif op == 'move':
                # the pointer moved DX DY (pixels: steps of 2 mickeys, as
                # mouse does), the buttons as they are: a drag
                dx, dy = (int(v) for v in arg.split())
                pos = (pos[0] + dx, pos[1] + dy)
                while dx or dy:
                    sx = max(-2, min(2, dx))
                    sy = max(-2, min(2, dy))
                    q.move(sx, sy)
                    dx -= sx
                    dy -= sy
                    time.sleep(0.01)
            elif op == 'wiggle':
                for i in range(int(arg)):
                    q.move(2 if i % 2 else -2, 1 if i % 2 else -1)
                    time.sleep(0.02)
            elif op == 'key':
                for k in arg.split():
                    q.keys([keyname(p) for p in k.split('+')])
                    time.sleep(max(0.15, KEYDELAY))
            elif op == 'press':
                # a key down, held MS milliseconds, then up
                k, _, ms = arg.partition(' ')
                q.key1(keyname(k), True)
                time.sleep(float(ms or 100) / 1000)
                q.key1(keyname(k), False)
                time.sleep(0.15)
            elif op == 'lag':
                v = arg.split()
                lag(q, out, v[0], int(v[1]), pos,
                    tuple(int(c) for c in v[2:6]) if len(v) >= 6 else None)
            elif op == 'drag':
                v = arg.split()
                drag(q, out, v[0], pos, tuple(int(c) for c in v[2:6]) if len(v) >= 6 else None,
                     int(v[1]) if len(v) > 1 else 50)
            elif op == 'fps':
                v = arg.split()
                fps(q, out, v[0], float(v[1]), tuple(int(c) for c in v[2:6]))
            elif op == 'hmp':
                # a monitor command's output added to OUTDIR/NAME.txt
                name, _, c = arg.partition(' ')
                r = q.cmd('human-monitor-command', **{'command-line': c})
                with open(os.path.join(out, name + '.txt'), 'a') as f:
                    f.write('== %s\n%s\n' % (c, r.get('return', r)))
            elif op == 'type':
                for ch in arg:
                    if ch in SHIFTED:
                        q.keys(['shift', SHIFTED[ch]])
                    elif ch.isupper():
                        q.keys(['shift', ch.lower()])
                    else:
                        q.keys([CHARS.get(ch, ch)])
                    # (QEMUBOX_KEYDELAY seconds between characters, default
                    # 0.1: a program slow to draw each one lets Windows'
                    # input queue fill, and what comes after is lost)
                    time.sleep(KEYDELAY)
        if qemu.poll() is None:
            res = 'running'
            r = q.cmd('query-status')
            res += ' ' + json.dumps(r.get('return'))
            qemu.kill()
        else:
            res = 'ended %d' % qemu.returncode
        qemu.wait()
        env = dict(os.environ, MTOOLS_SKIP_CHECK='1')
        r = subprocess.run(['mtype', '-i', img + '@@32256', '::WINEXIT.TXT'],
                           capture_output=True, env=env)
        if r.returncode == 0:
            res += ' WINEXIT'
        if a.cdir:
            # the whole of C:\ (as inputrun.sh's work/c)
            os.makedirs(a.cdir, exist_ok=True)
            subprocess.run(['mcopy', '-s', '-n', '-o', '-i', img + '@@32256', '::*', a.cdir],
                           capture_output=True, env=env)
        for name in a.get:
            subprocess.run(['mcopy', '-n', '-o', '-i', img + '@@32256', '::' + name,
                            os.path.join(out, name)], capture_output=True, env=env)
        open(os.path.join(out, 'result.txt'), 'w').write(res + '\n')
        print(res)
    finally:
        if hog:
            hog.kill()
            hog.wait()
        shutil.rmtree(work, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
