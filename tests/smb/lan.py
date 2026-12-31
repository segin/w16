#!/usr/bin/env python3
"""lan.py OUTDIR SECS GUEST...: several Windows for Workgroups 3.11 (the
reference with networking, tests/wfwnetsetup.sh) on a private network of
QEMU's own, a multicast group on the loopback interface that never leaves
the machine, headless.

GUEST: NAME[,ITEM...] with the items
  w16             w16's server (build/win386/VSERVER.386), else Microsoft's
  vserver=FILE    that VSERVER.386 in place of Microsoft's
  start=SECS      started that much later
  stop=SECS       pulled the plug at that time (from the run's start)
  ini=SEC:KEY=V   a SYSTEM.INI setting (repeatable)
  prog=FILE       the program started with Windows (default: CLOCK.EXE)
  text=NAME:TEXT  a file C:\\NAME with that text ('+' for a space)
  file=A[=B]      a file put on C: (repeatable)
  script=FILE     prog=SNAP.EXE with this script (C:\\SNAP.TXT)
  dos=FILE        no Windows: MS-DOS with these batch lines (dosnet.sh)
  keys=T:K+K      keys sent at those seconds (QEMU's names; repeatable)
  card2=IRQ       a second card, at 320h with that interrupt. It is the one on the
                  network; the first one's cable goes nowhere
  netcard=A+B     SYSTEM.INI's [network drivers] netcard=A,B
  transport=A+B   and transport=A,B (none: empty)
  probe           VXN.386 logs what the server says (NAME/com1.txt)
  tcp=PORT        TCP/IP too, on QEMU's user-mode network beside the private
                  one: the host reaches its server at 127.0.0.1:PORT
                  (smbprobe.py)
Without ipx only NetBEUI is loaded; with the item "ipx" in any guest's list
NWLink is there for it too.

OUTDIR gets net.txt (every frame of interest decoded, netsniff.py), and for
each guest NAME/ (ownrun.sh's: screen.ppm, com1.txt, and the files its
programs left on C: that are named in LAN_FETCH="FILE ...").
LAN_RAW=1: the frames themselves too, in hexadecimal; 2: every frame.
LAN_CROWD=SECS:N: N servers that are not there (HOST000...) announce
themselves over IPX at that time and again a minute later, for long lists.
LAN_LOSS=N: the first guest is on a network of its own, joined to the
others' by a bridge (here) that loses one frame in N, the same ones each time.
LAN_SMBSRV="OPTION=VALUE ...": the server smbsrv.py is a computer of this network,
W16HOST, over NetBEUI (nbfsrv.py); its log is OUTDIR/srv.log ("1": no option).
LAN_UNTIL=NAME: when that guest has ended Windows, the others are stopped.
The group's port is LAN_PORT, else one made from this process's number."""
import os, random, struct, subprocess, sys, threading, time

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(here))
sys.path.insert(0, here)
import netsniff                                             # noqa: E402


def make(*targets):
    subprocess.run([os.path.join(root, 'tests/mk.sh')] + list(targets), stdout=subprocess.DEVNULL, check=True)


class Guest:
    def __init__(self, text, n, out, secs, port):
        self.items = text.split(',')
        self.name, self.n, self.out, self.secs, self.port = self.items[0].upper(), n, out, secs, port
        self.dir = os.path.join(out, self.name)
        self.p, self.seen = None, False     # (seen: it has sent something)

    def all(self, k):
        return [i[len(k) + 1:] for i in self.items[1:] if i.startswith(k + '=')]

    def get(self, k, d=None):
        return (self.all(k) or [d])[-1]

    def run(self):
        """Prepares and starts this guest (ownrun.sh); returns when it ends."""
        ini = ['Network:ComputerName=' + self.name, 'Network:UserName=' + self.name,
               'network:FileSharing=Yes', 'network:PrintSharing=Yes', 'network:EnableSharing=yes']
        if 'ipx' in self.items:
            ini += ['386Enh:transport=nwlink.386,nwnblink.386' + ('' if 'nonbf' in self.items else ',netbeui.386')]
        elif self.get('tcp'):
            ini += ['386Enh:transport=netbeui.386,vip.386,vdhcp.386,vtdi.386,vtcp.386,vnbt.386']
        else:
            ini += ['386Enh:transport=netbeui.386']
        files = []
        v = self.get('vserver', os.path.join(root, 'build/win386/VSERVER.386') if 'w16' in self.items else None)
        if v:
            files.append(v + '=WINDOWS/SYSTEM/VSERVER.386')
        if 'probe' in self.items:
            files.append(os.path.join(root, 'build/dos/VXN.386') + '=WINDOWS/SYSTEM/VXN.386')
            ini.append('386Enh:+device=vxn.386')
        prog = self.get('prog', os.path.join(root, 'build/dos/CLOCK.EXE'))
        os.makedirs(self.dir, exist_ok=True)
        if self.get('script'):
            prog = os.path.join(root, 'build/dos/SNAP.EXE')
            t = os.path.join(self.dir, 'SNAP.TXT')
            with open(self.get('script')) as a, open(t, 'w') as b:
                b.write(a.read())
            files.append(t)
        files += self.all('file')
        for t in self.all('text'):
            f = os.path.join(self.dir, t.split(':')[0])
            with open(f, 'w') as b:
                b.write(t.split(':', 1)[1].replace('+', ' ') + '\r\n')
            files.append(f)
        ini += self.all('ini')
        env = dict(os.environ, OWNRUN_REF='1', OWNRUN_NET='1', OWNRUN_SECS=str(self.secs - int(self.get('start', 0))),
                   W16_WIN32S_REF=os.path.join(root, '.tools/ref/wfw311t/cdrive'),
                   OWNRUN_STOP=os.path.join(self.dir, 'stop'),
                   OWNRUN_SYSINI=' '.join(ini), OWNRUN_KEYS=' '.join(k.replace('+', ',') for k in self.all('keys')),
                   OWNRUN_NETDEV=('-netdev socket,id=n1,mcast=%s:%d,localaddr=127.0.0.1 ' % self.port
                                  + '-netdev hubport,id=h1,hubid=1,netdev=n1 -netdev hubport,id=n0,hubid=1 '
                                  + ('-netdev user,id=n2,hostfwd=tcp:127.0.0.1:%s-:139 '
                                     '-netdev hubport,id=h2,hubid=1,netdev=n2 ' % self.get('tcp') if self.get('tcp') else '')
                                  + ('-netdev hubport,id=n9,hubid=9 -device ne2k_isa,netdev=n9,iobase=0x300,irq=3,mac=52:54:00:16:00:%02x '
                                     '-device ne2k_isa,netdev=n0,iobase=0x320,irq=%s,mac=52:54:00:16:01:%02x' % (self.n + 1, self.get('card2'), self.n + 1)
                                     if self.get('card2') else
                                     '-device ne2k_isa,netdev=n0,iobase=0x300,irq=3,mac=52:54:00:16:00:%02x' % (self.n + 1))))
        if self.get('netcard'):
            env['OWNRUN_NETCARD'] = self.get('netcard').replace('+', ',')
        if self.get('transport'):
            env['OWNRUN_TRANSPORT'] = self.get('transport').replace('+', ',')
        if self.get('dos'):
            env['OWNRUN_DOSBAT'] = os.path.abspath(self.get('dos'))
        a = [os.path.join(root, 'tests/win32s/ownrun.sh'), self.dir, prog, '--'] + files
        stop, end = os.path.join(self.dir, 'stop'), time.time() + self.secs
        time.sleep(int(self.get('start', 0)))
        with open(self.dir + '.txt', 'w') as log:
            for t in range(6):          # (the reference stops during start-up now and then)
                env['OWNRUN_SECS'] = str(max(int(end - time.time()), 1))
                self.p = subprocess.Popen(a, stdout=log, stderr=log, env=env)
                began = time.time()
                while self.p.poll() is None and (self.seen or time.time() - began < 40):
                    time.sleep(1)
                if self.p.poll() is None:
                    open(stop, 'w').close()
                    self.p.wait()
                    os.remove(stop)
                    print('lan: %s did not start (try %d)' % (self.name, t + 1), flush=True)
                else:
                    if time.time() - began < 5:
                        print('lan: %s ended at once (%s.txt)' % (self.name, self.name), flush=True)
                    break
        img = os.path.join(self.dir, 'hdd.img')
        for f in os.environ.get('LAN_FETCH', '').split() + (['TK.LOG'] if self.get('script') else []):
            subprocess.run(['mcopy', '-n', '-i', img + '@@32256', '::' + f, self.dir], stderr=subprocess.DEVNULL,
                           env=dict(os.environ, MTOOLS_SKIP_CHECK='1'))
        if self.get('script'):
            subprocess.run('mcopy -n -i "%s@@32256" "::*.BMP" "%s" 2>/dev/null; cd "%s"; for f in *.BMP; do '
                           '[ -f "$f" ] && magick "$f" "${f%%.BMP}.png" && rm "$f"; done' % (img, self.dir, self.dir),
                           shell=True, env=dict(os.environ, MTOOLS_SKIP_CHECK='1'))
        if not os.environ.get('LAN_KEEP'):
            if os.path.exists(img):
                os.remove(img)
            subprocess.run(['rm', '-rf', os.path.join(self.dir, 'tree')])


def crowd(net, n):
    """N servers' announcements over IPX (socket 0553h), as VREDIR.386 sends them"""
    for i in range(n):
        mac = bytes([2, 0, 0, 0, i >> 8, i & 255])
        name, text = b'HOST%03d' % i, b'a server that is not there, number %03d\0' % i
        data = b'\x01\x01\x60\xea\0\0' + name.ljust(16, b'\0') + b'\x01\x33\x03\x20\0\0\x0b\x03\x55\xaa' + text
        slot = b'\\MAILSLOT\\BROWSE\0'
        h = struct.pack
        m = b'\xffSMB\x25'.ljust(32, b'\0') + b'\x11' + h('<HH', 0, len(data)) + bytes(16) + h('<HH', 0, len(data)) \
            + h('<HHHHH', 86, 3, 1, 1, 2) + h('<H', 17 + len(data)) + slot + data
        b = bytes(32) + b'\xfc\x02\0\0' + b'WORKGROUP'.ljust(15) + b'\0' + name.ljust(15) + b'\0' + m
        ipx = b'\xff\xff' + h('>H', 30 + len(b)) + b'\0\x14' + bytes(4) + b'\xff' * 6 + b'\x05\x53' + bytes(4) + mac + b'\x05\x53' + b
        net.send(b'\xff' * 6 + mac + h('>H', len(ipx)) + ipx)
        time.sleep(0.02)


def bridge(guests, a, b, loss, stop):
    """Frames of the first guest go from group a to b, the others' back, but one in loss"""
    rnd = random.Random(16)
    first = bytes([0x52, 0x54, 0, 0x16, 0, guests[0].n + 1])

    def way(src, dst, mine):
        while not stop.is_set():
            f = src.recv(0.5)
            # (what the bridge itself has sent comes back, too: told by its sender)
            if f and (f[6:12] == first) == mine and rnd.randrange(loss):
                dst.send(f)
    ab = netsniff.Net(*a), netsniff.Net(*b)
    for x in ((ab[0], ab[1], True), (ab[1], ab[0], False)):
        threading.Thread(target=way, args=x, daemon=True).start()


def main():
    out, secs = os.path.abspath(sys.argv[1]), int(sys.argv[2])
    subprocess.run(['rm', '-rf', out])
    os.makedirs(out)
    port = ('239.16.%d.1' % (os.getpid() % 250 + 1), int(os.environ.get('LAN_PORT', 21000 + os.getpid() % 20000)))
    guests = [Guest(g, i, out, secs, port) for i, g in enumerate(sys.argv[3:])]
    make('build/dos/LANCLI.EXE', 'build/dos/SMBSHARE.EXE', 'build/dos/CLOCK.EXE', 'build/dos/SNAP.EXE', 'build/dos/VXN.386', 'build/win386/VSERVER.386', 'build/hdd/MBR.BIN')
    lossy = threading.Event()
    if os.environ.get('LAN_LOSS'):
        guests[0].port = (port[0], port[1] + 1)
        bridge(guests, guests[0].port, port, int(os.environ['LAN_LOSS']), lossy)
    # (one before the others: ownrun.sh asks make for its files)
    names = {'52540016%02x%02x' % (c, g.n + 1): g for g in guests for c in (0, 1)}
    net = netsniff.Net(*port)
    stop = threading.Event()
    t0 = time.time()

    def sniff():
        with open(os.path.join(out, 'net.txt'), 'w', buffering=1) as log:
            while not stop.is_set():
                f = net.recv(0.5)
                if not f:
                    continue
                g = names.get(f[6:12].hex())
                if g:
                    g.seen = True
                r = netsniff.decode(f, os.environ.get('LAN_RAW') == '2')
                if r and os.environ.get('LAN_RAW'):
                    r = r[0], r[1] + ' ' + f.hex()
                if r:
                    log.write('%7.2f %-8s %s\n' % (time.time() - t0, g.name if g else r[0], r[1]))
    threads = [threading.Thread(target=g.run) for g in guests]
    helpers = []
    s = threading.Thread(target=sniff)
    s.start()
    for g in guests:
        if g.get('stop'):
            t = threading.Timer(int(g.get('stop')), lambda g=g: open(os.path.join(g.dir, 'stop'), 'w'))
            t.daemon = True             # (nobody waits for it when all have ended before)
            t.start()
    if os.environ.get('LAN_SMBSRV'):
        p = random.SystemRandom().randrange(20000, 60000)
        o = [x for x in os.environ['LAN_SMBSRV'].split() if '=' in x]
        for a in (['smbsrv.py', str(p), os.path.join(out, 'srv.log')] + o, ['nbfsrv.py', '%s:%d' % port, str(p), os.path.join(out, 'nbf.log')]):
            helpers.append(subprocess.Popen([sys.executable, os.path.join(here, a[0])] + a[1:], stdout=subprocess.DEVNULL,
                                            stderr=open(os.path.join(out, a[0] + '.err'), 'w')))
    if os.environ.get('LAN_CROWD'):
        at, n = map(int, os.environ['LAN_CROWD'].split(':'))
        for t in (at, at + 60):
            threading.Timer(t, crowd, (netsniff.Net(*port), n)).start()
    for t in threads:
        t.start()
        time.sleep(1.5)
    for g, t in zip(guests, threads):
        if g.name == os.environ.get('LAN_UNTIL', '').upper():
            t.join()
            for o in guests:
                if o is not g:
                    open(os.path.join(o.dir, 'stop'), 'w').close()
    for t in threads:
        t.join()
    for h in helpers:
        h.kill()
    stop.set()
    s.join()


main()
