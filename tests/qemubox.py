#!/usr/bin/env python3
"""qemubox.py - drive a Windows session on QEMU's PC with an input script.

A hard disk image booting MS-DOS 4.00 (tools/mkhdd.py: the MS-DOS build
of tools/msdos-build.sh), an XMS driver in CONFIG.SYS, and AUTOEXEC.BAT
running WIN; QEMU headless (-display none), its keyboard driven through
QMP (send-key) and its screen captured by QMP's screendump.

usage: qemubox.py -o OUTDIR [options] SCRIPT

  -T TREE    an install tree (build/w16) booted as C:\\W16; default the
             reference Windows 3.1 (.tools/ref/win31/cdrive/WINDOWS)
  -I IMAGE   boot a copy of this hard disk image instead (MBR, FAT16 at
             sector 63) as it is; -T, -x, -i, -f leave it alone
  -m MB      memory (default 64)      -c CPU   -cpu model (default qemu32)
  -a ACCEL   kvm or tcg (default kvm when /dev/kvm opens)
  -x XMS     the XMS driver (default the reference install's HIMEM.SYS)
  -w ARGS    WIN's arguments (default /3)
  -i SEC:KEY=VALUE  a SYSTEM.INI setting (repeatable)
  -f SRC=DEST  a file put in the Windows directory as DEST (repeatable)
  -g NAME    a file of C:\\ copied to OUTDIR after the run (repeatable)
  -q ARG     one more QEMU argument (repeatable, e.g. -q=-device -q=sb16)
  -t SECS    the whole run's time limit (default 300)
  -L         a loaded host: QEMU on one processor of this machine, shared
             with a busy loop (QEMU's processor then runs about half the
             time, in slices: as on a desktop busy with other work)

SCRIPT lines (as tests/inputrun.sh's, the keys QEMU's names or xdotool's
common ones): sleep SECS, key KEY[+KEY...] ..., type TEXT, shot NAME;
mouse X Y (the pointer to the top left corner, then to X,Y in steps of
2 mickeys, below the driver's acceleration threshold: a pixel each),
click, dclick (the left button), wiggle N (N small moves there and back);
regs NAME (the processor's registers, five times, in OUTDIR/NAME.txt);
press KEY MS (the key down, held MS milliseconds, up: QMP's
input-send-event); hmp NAME COMMAND (a monitor command's output added to
OUTDIR/NAME.txt).
Shots land in OUTDIR/NAME.png; COM1 (under w16, [w16] vmmtrace=1's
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
DOS = os.path.join(ROOT, '.tools/msdos/build/src')
REF = os.path.join(ROOT, '.tools/ref/win31/cdrive')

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
        shutil.copytree(os.path.join(REF, 'WINDOWS'), os.path.join(work, wdir))
    for spec in a.files:
        src, _, dest = spec.partition('=')
        shutil.copy(src, os.path.join(work, wdir, dest or os.path.basename(src).upper()))
    sysini = os.path.join(work, wdir, 'SYSTEM.INI')
    if a.ini:
        subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'tests/scripts/iniset.py'),
                        sysini] + a.ini, check=True)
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
                    '--boot', os.path.join(DOS, 'BOOT/MSBOOT.BIN'),
                    '--io', os.path.join(DOS, 'BIOS/IO.SYS'),
                    '--dos', os.path.join(DOS, 'DOS/MSDOS.SYS'),
                    os.path.join(DOS, 'CMD/COMMAND/COMMAND.COM'),
                    os.path.join(work, 'CONFIG.SYS'), os.path.join(work, 'AUTOEXEC.BAT'),
                    '%s=%s' % (xms, xname), os.path.join(ROOT, 'build/dos/POWEROFF.COM'),
                    '%s=%s' % (os.path.join(work, wdir), wdir)], check=True,
                   stdout=subprocess.DEVNULL)
    return img


def shot(q, out, name):
    ppm = os.path.join(out, name + '.ppm')
    q.cmd('screendump', filename=ppm)
    try:
        from PIL import Image
        Image.open(ppm).save(os.path.join(out, name + '.png'))
        os.unlink(ppm)
    except Exception:
        pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-o', dest='out', required=True)
    ap.add_argument('-T', dest='tree')
    ap.add_argument('-I', dest='image')
    ap.add_argument('-m', dest='mem', default='64')
    ap.add_argument('-c', dest='cpu', default='qemu32')
    ap.add_argument('-a', dest='accel')
    ap.add_argument('-x', dest='xms')
    ap.add_argument('-w', dest='win', default='/3')
    ap.add_argument('-i', dest='ini', action='append', default=[])
    ap.add_argument('-f', dest='files', action='append', default=[])
    ap.add_argument('-g', dest='get', action='append', default=[])
    ap.add_argument('-q', dest='qemu', action='append', default=[])
    ap.add_argument('-t', dest='limit', type=int, default=300)
    ap.add_argument('-L', dest='load', action='store_true')
    ap.add_argument('script')
    a = ap.parse_args()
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
             '-machine', 'pc', '-vga', 'std', '-display', 'none', '-no-reboot',
             '-monitor', 'none', '-parallel', 'none',
             '-serial', 'file:' + os.path.join(out, 'com1.txt'),
             '-qmp', 'unix:%s,server=on,wait=off' % sock,
             '-drive', 'file=%s,format=raw,if=ide,index=0' % img] + a.qemu,
            stdout=open(os.path.join(out, 'qemu.out'), 'wb'), stderr=subprocess.STDOUT,
            preexec_fn=(lambda: os.sched_setaffinity(0, pin)) if pin else None)
        t0 = time.time()
        q = QMP(sock)
        log = open(os.path.join(out, 'input.log'), 'w')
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
            elif op == 'wiggle':
                for i in range(int(arg)):
                    q.move(2 if i % 2 else -2, 1 if i % 2 else -1)
                    time.sleep(0.02)
            elif op == 'key':
                for k in arg.split():
                    q.keys([keyname(p) for p in k.split('+')])
                    time.sleep(0.15)
            elif op == 'press':
                # a key down, held MS milliseconds, then up
                k, _, ms = arg.partition(' ')
                q.key1(keyname(k), True)
                time.sleep(float(ms or 100) / 1000)
                q.key1(keyname(k), False)
                time.sleep(0.15)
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
                    time.sleep(0.1)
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
