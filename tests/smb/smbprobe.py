#!/usr/bin/env python3
"""smbprobe.py HOST PORT NAME [SCENARIO...]: SMB requests to a server over
NetBIOS on TCP (RFC 1002), every reply printed, to compare w16's VSERVER
with Windows for Workgroups 3.11's (tests/smb/smbrun.sh).

The requests are made here from the published SMB core and LAN Manager
protocol documents (X/Open's, CIFS's); a reply is printed as its command,
error class and code, flags, tree, user, word count and words, and data in
hexadecimal. What varies from run to run (session keys, challenges, times,
tree and file numbers) is shown as '*', and so is what Microsoft's server
sends of its unused memory.
Exit status 1 if the server could not be reached."""
import functools, os, re, socket, struct, sys, time

print = functools.partial(print, flush=True)    # (smbrun.sh stops it at the end)

DIALECTS = ['PC NETWORK PROGRAM 1.0', 'MICROSOFT NETWORKS 1.03',
            'MICROSOFT NETWORKS 3.0', 'DOS LM1.2X002', 'LANMAN1.0',
            'Windows for Workgroups 3.1a']


def nbname(name, kind):
    """A NetBIOS name, first-level encoded (RFC 1001, 14.1)."""
    raw = name.upper().ljust(15).encode('ascii')[:15] + bytes([kind])
    return b'\x20' + b''.join(bytes([0x41 + (c >> 4), 0x41 + (c & 15)]) for c in raw) + b'\0'


class Smb:
    """One session to the server."""

    def __init__(self, host, port, server, client='SMBPROBE', tries=8):
        self.where = host, port, server
        for t in range(tries):              # (refused for a moment after one closed)
            try:
                self.connect(host, port, server, client)
                return
            except (OSError, EOFError) as e:
                err = e
                time.sleep(0.5)
        raise OSError(str(err))

    def connect(self, host, port, server, client):
        self.s = socket.create_connection((host, port), 10)
        self.s.settimeout(4)
        self.tid = self.uid = self.mid = 0
        self.pid = 0x1234
        self.quiet = False
        body = nbname(server, 0x20) + nbname(client, 0)
        self.s.sendall(struct.pack('>BBH', 0x81, 0, len(body)) + body)
        kind, _ = self.packet()
        if kind != 0x82:
            raise OSError('session refused: %02x' % kind)
        self.s.settimeout(15)

    def exact(self, n):
        b = b''
        while len(b) < n:
            c = self.s.recv(n - len(b))
            if not c:
                raise EOFError('session closed by the server')
            b += c
        return b

    def packet(self):
        while True:
            t, f, n = struct.unpack('>BBH', self.exact(4))
            d = self.exact(n | (f & 1) << 16)
            if t != 0x85:               # keep-alive
                return t, d

    seq = 0                             # the sequence number (connectionless transports)

    def send(self, cmd, words=b'', data=b'', flags=0, flags2=0, tid=None):
        self.mid += 1
        h = b'\xffSMB' + struct.pack('<BIBH8xHxxHHHH', cmd, 0, flags, flags2, self.seq,
                                     self.tid if tid is None else tid, self.pid, self.uid, self.mid)
        m = h + bytes([len(words) // 2]) + words + struct.pack('<H', len(data)) + data
        self.s.sendall(struct.pack('>BBH', 0, 0, len(m)) + m)

    def recv(self):
        _, d = self.packet()
        return Reply(d)

    def call(self, what, cmd, words=b'', data=b'', mw=(), md=(), **k):
        """Sends a request, prints and returns its reply; mw: words, md:
        ranges of its data that vary, shown as '*'."""
        self.send(cmd, words, data, **k)
        try:
            r = self.recv()
        except (EOFError, socket.timeout) as e:
            print('%s: %s' % (what, 'no reply' if isinstance(e, socket.timeout) else e))
            raise
        r.want = self.tid if k.get('tid') is None else k['tid']
        r.mw, r.md = mw, md
        if not self.quiet:
            print('%s: %s' % (what, r))
        return r


class Reply:
    """A reply, its fields apart."""

    def __init__(self, d):
        self.raw = d
        self.cmd = d[4]
        self.cls, self.res, self.code = d[5], d[6], struct.unpack_from('<H', d, 7)[0]
        self.flags, self.flags2 = d[9], struct.unpack_from('<H', d, 10)[0]
        self.tid, self.pid, self.uid, self.mid = struct.unpack_from('<4H', d, 24)
        n = d[32]
        self.words = d[33:33 + 2 * n]
        self.data = d[35 + 2 * n:]
        self.bcc = struct.unpack_from('<H', d, 33 + 2 * n)[0] if len(d) >= 35 + 2 * n else -1
        if not (self.words and self.cmd in (0x73, 0x75) and self.words[0] != 0xFF):
            self.data = self.data[:max(self.bcc, 0)]

    want = None
    mw = md = ()

    def __str__(self):
        w = ['****' if i in self.mw else self.words[2 * i:2 * i + 2].hex() for i in range(len(self.words) // 2)]
        d = ['%02x' % c for c in self.data[:256]]
        if self.cmd in (0x81, 0x82, 0x83):  # (left over after a name's NUL)
            for a in range(33, len(d), 43):
                e = self.data.find(b'\0', a)
                d[e + 1:a + 13] = ['**'] * (a + 13 - e - 1)
        for a, b in self.md:
            for i in range(a, min(b, len(d))):
                d[i] = '**'
        return ('cmd %02x err %d/%d res %02x fl %02x/%04x tid %s uid %04x wct %d [%s] bcc %d [%s]' % (
            self.cmd, self.cls, self.code, self.res, self.flags, self.flags2,
            # (a new one's number is the server's affair)
            '=' if self.tid == self.want else '*', self.uid,
            len(self.words) // 2, ' '.join(w), self.bcc,
            # (WfW's server sends unused memory along: the start is enough)
            ''.join(d) + ('...' if len(self.data) > 256 else '')))


def dial(*names):
    return b''.join(b'\x02' + n.encode() + b'\0' for n in names)


def negotiate(c, *names, what='negotiate'):
    return c.call(what, 0x72, b'', dial(*(names or DIALECTS)), mw=(3, 5, 6, 7, 8, 9), md=((0, 8),))


def tcon(c, path, password=b'', dev='?????', what='tcon', **k):
    """TREE_CONNECT (70h)"""
    r = c.call('%s %s' % (what, path), 0x70, b'', b'\x04' + path.encode() + b'\0\x04' + password
               + b'\0\x04' + dev.encode() + b'\0', mw=(1,), **k)
    if r.cls == 0:
        c.tid = struct.unpack_from('<H', r.words, 2)[0]
    return r


def sc_negotiate(new):
    """each dialect alone, all, none known, in another order"""
    for d in DIALECTS + ['LM1.2X002', 'NT LM 0.12']:
        negotiate(new(), d, what='negotiate %s' % d)
    negotiate(new(), what='negotiate all')
    negotiate(new(), *reversed(DIALECTS), what='negotiate reversed')
    negotiate(new(), 'NOSUCH', what='negotiate unknown')
    c = new()
    negotiate(c)
    negotiate(c, what='negotiate twice')


def sc_echo(new):
    """ECHO and commands the server does not have"""
    c = new()
    negotiate(c)
    c.call('echo 1', 0x2B, struct.pack('<H', 1), b'hello')
    c.send(0x2B, struct.pack('<H', 3), b'abc')
    c.s.settimeout(3)                   # (WfW's server sends one reply for three)
    for i in range(3):
        try:
            print('echo 3, reply %d: %s' % (i + 1, c.recv()))
        except socket.timeout:
            print('echo 3, reply %d: none' % (i + 1))
            break
    c.s.settimeout(15)
    for op in (0x0E, 0x15, 0x20, 0x32, 0x33, 0x74, 0xA0, 0xD0, 0xFE):
        c.call('unknown %02x' % op, op)


def sc_tree(new):
    """tree connections: IPC$, shares that are not there, a bad TID"""
    c = new()
    negotiate(c)
    tcon(c, r'\\SRV\NOSUCH')
    tcon(c, r'\\SRV\IPC$', dev='A:')
    tcon(c, r'\\SRV\IPC$', dev='IPC')
    c.call('chkpth on IPC$', 0x10, b'', b'\x04\\\0')
    c.call('tdis bad tid', 0x71, tid=0x7777)
    c.call('tdis', 0x71)
    c.call('tdis again', 0x71)


def rap(c, what, params, data=b'', maxdata=4096, maxparm=64, hide=(), aux='', auxhide=(2, 9)):
    """a \\PIPE\\LANMAN transaction (TRANSACTION, 25h), its reply decoded by
    the descriptors: status, the words that follow the converter, records"""
    name = b'\\PIPE\\LANMAN\0'
    po = 32 + 1 + 28 + 2 + len(name)
    do = po + len(params)
    w = struct.pack('<HHHHBBHIHHHHHBB', len(params), len(data), maxparm, maxdata, 0, 0, 0, 5000, 0,
                    len(params), po, len(data), do if data else 0, 0, 0)
    c.send(0x25, w, name + params + data)
    par, dat = b'', b''
    while True:
        r = c.recv()
        if r.cls or len(r.words) < 20:
            print('%s: %s' % (what, r))
            return r
        tp, td, _, pc, pof, _, dc, dof, _, _ = struct.unpack('<10H', r.words[:20])
        par += r.raw[pof:pof + pc]
        dat += r.raw[dof:dof + dc]
        if len(par) >= tp and len(dat) >= td:
            break
    descs = params[2:].split(b'\0')
    pd, rd = descs[0].decode(), descs[1].decode()
    if not rd or not rd.isalnum() or 'P' in pd:
        rd = ''
    status, conv = struct.unpack_from('<Hh', par + bytes(8))
    n = [k for k in pd if k in 'eh']
    counts = struct.unpack_from('<%dH' % len(n), par + bytes(8), 4)
    out = 'status %d %s' % (status, ' '.join('%s %d' % (k, v) for k, v in zip(n, counts) if status in (0, 234)))
    recs = 1 if 'e' not in n else counts[0]
    p = 0
    left = [(rd, hide)] * recs if status in (0, 234) and rd else []
    if left:
        while left:
            (rd, hide), f = left.pop(0), []
            for m in re.finditer(r'([BWDzN])(\d*)', rd):
                k, cnt = m[1], int(m[2] or 1)
                if k == 'B' and m.start() and rd[:3] == 'B13' and m.start() == 3:
                    p += cnt            # (a pad: left over)
                    continue
                if k == 'B' and m[2]:
                    f.append(repr(dat[p:p + cnt].split(b'\0')[0].decode('latin-1')))
                    p += cnt
                elif k == 'z':
                    v = struct.unpack_from('<H', dat, p)[0]
                    p += 4
                    f.append(repr(dat[(v - conv) & 0xFFFF:].split(b'\0')[0].decode('latin-1')) if v else 'none')
                else:
                    z = {'B': 1, 'W': 2, 'N': 2, 'D': 4}[k]
                    for j in range(cnt):
                        f.append('%x' % int.from_bytes(dat[p:p + z], 'little'))
                        p += z
            if 'N' in rd:               # records of the other kind follow
                left[:0] = [(aux, auxhide)] * int(f[-1], 16)
            for j in [j for j in hide if j < len(f)]:
                f[j] = '*'
            out += ' (%s)' % ', '.join(f)
    if what:
        print('%s: %s' % (what, out))
    return r


def sc_rap(new):
    """remote administration: NetShareEnum, NetServerGetInfo, NetWkstaGetInfo..."""
    c = new()
    negotiate(c)
    tcon(c, r'\\SRV\IPC$', dev='IPC')
    rap(c, 'NetShareEnum 1', P('<H', 0) + b'WrLeh\0B13BWz\0' + P('<HH', 1, 4096))
    rap(c, 'NetShareEnum 0', P('<H', 0) + b'WrLeh\0B13\0' + P('<HH', 0, 4096))
    rap(c, 'NetShareEnum small', P('<H', 0) + b'WrLeh\0B13BWz\0' + P('<HH', 1, 10))
    rap(c, 'NetServerGetInfo 0', P('<H', 13) + b'WrLh\0B16\0' + P('<HH', 0, 4096))
    rap(c, 'NetServerGetInfo 1', P('<H', 13) + b'WrLh\0B16BBDz\0' + P('<HH', 1, 4096))
    rap(c, 'NetWkstaGetInfo 10', P('<H', 63) + b'WrLh\0zzzBBzz\0' + P('<HH', 10, 4096))
    rap(c, 'NetRemoteTOD', P('<H', 91) + b'rL\0DDBBBBWWBBWB\0' + P('<H', 21), hide=(0, 1, 2, 3, 4, 5))
    rap(c, 'DosPrintQEnum 0', P('<H', 69) + b'WrLeh\0B13\0' + P('<HH', 0, 4096))
    rap(c, 'unknown API 999', P('<H', 999) + b'WrLh\0B16\0' + P('<HH', 0, 4096))


def servers(c, what, level=1, kind=0xFFFFFFFF, domain=None, size=4096):
    """NetServerEnum2"""
    rap(c, 'NetServerEnum2 %d, %s' % (level, what), P('<H', 104) + (b'WrLehDz' if domain is not None else b'WrLehDO')
        + b'\0' + (b'B16BBDz' if level else b'B16') + b'\0' + P('<HHI', level, size, kind)
        + (domain.encode() + b'\0' if domain is not None else b''))


def sc_servers(new):
    """the browser's lists (NetServerEnum2): servers, workgroups, by kind,
    and what is refused"""
    c = new()
    negotiate(c)
    tcon(c, r'\\SRV\IPC$', dev='IPC')
    c.quiet = True
    for t in range(40):                 # (elected after a minute and a half)
        r = rap(c, None, P('<H', 104) + b'WrLeh\0B16\0' + P('<HHI', 0, 0, 0xFFFFFFFF))
        if struct.unpack_from('<H', r.raw, struct.unpack_from('<H', r.words, 8)[0])[0] != 50:
            break
        time.sleep(5)
    c.quiet = False
    servers(c, 'all')
    servers(c, 'names', 0)
    servers(c, 'workgroups', 1, 0x80000000)
    servers(c, 'servers', 1, 2)
    servers(c, 'print servers', 1, 0x200)
    servers(c, 'masters', 1, 0x40000)
    servers(c, 'our workgroup', 1, 0xFFFFFFFF, 'WORKGROUP')
    servers(c, 'another workgroup', 1, 0xFFFFFFFF, 'NOSUCH')
    servers(c, 'workgroups and more', 1, 0x80000002)
    servers(c, 'level 2', 2)
    servers(c, 'little room', 1, 0xFFFFFFFF, None, 30)
    servers(c, 'no room', 1, 0xFFFFFFFF, None, 0)


def sc_hold(new):
    """a session with a file open for 80 seconds, for Net Watcher's lists (ADM3.txt)"""
    for t in range(30):                 # until the share is made (ADM3.txt)
        c = new()
        negotiate(c)
        if tcon(c, r'\\SRV\PROBE1', dev='A:').cls == 0:
            break
        time.sleep(3)
    c.call('open', 0x02, struct.pack('<HH', 0x0042, 0), b'\x04\\AUTOEXEC.BAT\0')
    time.sleep(80)
    c.call('chkpth', 0x10, b'', b'\x04\\\0')


def sc_password(new):
    """a share with two passwords, ROPW and FULLPW (ADM3.txt's PROBE2)"""
    for t in range(40):
        c = new()
        negotiate(c)
        if tcon(c, r'\\SRV\PROBE2', dev='A:').code != 6:
            break
        time.sleep(3)
    for pw in (b'', b' ', b'ROPW', b'ropw', b'FULLPW', b'BAD', b'FULLPW7890'):
        c = new()
        negotiate(c, 'MICROSOFT NETWORKS 1.03')
        r = tcon(c, r'\\SRV\PROBE2', pw, dev='A:', what='tcon with "%s"' % pw.decode())
        if r.cls == 0:
            c.call('mkdir', 0x00, b'', b'\x04\\PWTEST\0')
            c.call('rmdir', 0x01, b'', b'\x04\\PWTEST\0')
    c = new()
    negotiate(c)                        # (24 bytes: an answer to the challenge)
    w = struct.pack('<BBHHH', 0xFF, 0, 0, 0, 24)
    c.call('tconx, a wrong answer', 0x75, w, b'\x5a' * 24 + b'\\\\SRV\\PROBE2\0A:\0')


JOB = 'WB21BB16B10zWWzDDz'


def queue(c, what, level, hide=(), auxhide=(2, 9)):
    """DosPrintQEnum"""
    d = ('B13', 'B13BWWWzzzzzWW', 'B13BWWWzzzzzWN')[level]
    rap(c, what, P('<H', 69) + b'WrLeh\0' + d.encode() + b'\0' + P('<HH', level, 4096)
        + (JOB.encode() + b'\0' if level == 2 else b''), hide=hide, aux=JOB, auxhide=auxhide)


def sc_print(new):
    """a job for the shared printer PROBELPT (ADM6.txt), the queue asked for"""
    for t in range(30):
        c = new()
        negotiate(c)
        if tcon(c, r'\\SRV\PROBELPT', dev='LPT1:').cls == 0:
            break
        time.sleep(3)
    r = c.call('open print', 0xC0, P('<HH', 0, 1), b'\x04PROBE JOB\0')
    if r.cls:
        return
    fid = r.words[:2]
    text = b'%!PS\n% a print job\nshowpage\n'
    c.call('write print', 0xC1, fid, b'\x01' + P('<H', len(text)) + text)
    c.call('close print', 0xC2, fid)
    q = Smb(*c.where)
    negotiate(q)
    tcon(q, r'\\SRV\IPC$', dev='IPC')
    for lv in range(3):
        queue(q, 'DosPrintQEnum %d' % lv, lv)
    time.sleep(8)
    queue(q, 'DosPrintQEnum 2 later', 2)


P = struct.pack


def path(*names):
    """Path buffers: 04h, the name, 00h each"""
    return b''.join(b'\x04' + n.encode('latin-1') + b'\0' for n in names)


def share(new, name=os.environ.get('SMBPROBE_SHARE', 'SMBT'), password=b'', dialects=(), dev='A:'):
    """A session with a tree connection to one of SMBSHARE.EXE's shares, not
    printed; waits until it is there (SMBPROBE_SHARE: another than SMBT)"""
    for t in range(40):
        c = new()
        c.quiet = True
        negotiate(c, *dialects)
        r = tcon(c, '\\\\SRV\\' + name, password, dev=dev)
        c.quiet = False
        if r.cls == 0:
            return c
        time.sleep(2)
    raise OSError('no share ' + name)


def fid(r, i=0):
    return r.words[2 * i:2 * i + 2] if r.cls == 0 and len(r.words) > 2 * i else b'\xee\xee'


def create(c, name, attr=0, what=None, op=0x03):
    return fid(c.call(what or 'create ' + name, op, P('<HI', attr, 0), path(name), mw=(0,)))


def openf(c, name, mode=0x42, attr=0, what=None):
    # words: file, attributes, time (2), size (2), access granted
    return fid(c.call(what or 'open %s mode %02x' % (name, mode), 0x02, P('<HH', mode, attr), path(name), mw=(0, 2, 3)))


def write(c, f, off, data, what='write'):
    return c.call('%s %d at %d' % (what, len(data), off), 0x0B, f + P('<HIH', len(data), off, 0),
                  b'\x01' + P('<H', len(data)) + data)


def read(c, f, off, n, what='read', **k):
    return c.call('%s %d at %d' % (what, n, off), 0x0A, f + P('<HIH', n, off, 0), **k)


def close(c, f, what='close', t=0x2A6B0000):
    return c.call(what, 0x04, f + P('<I', t))


def setatr(c, name, attr, t, what=None):
    return c.call(what or 'setatr %s %02x' % (name, attr), 0x09, P('<HI10x', attr, t), path(name) + b'\x04\0')


def getatr(c, name, mask=False):
    return c.call('getatr ' + name, 0x08, b'', path(name), mw=(1, 2) if mask else ())


def unlink(c, name, attr=0):
    return c.call('unlink %s attr %02x' % (name, attr), 0x06, P('<H', attr), path(name))


def des(key7, block):
    """DES (FIPS 46) of one block with a 56-bit key, for lm_answer()"""
    def perm(v, n, t):
        return sum((v >> (n - b) & 1) << (len(t) - 1 - i) for i, b in enumerate(t))
    ip = [b - 8 * i for b in (58, 60, 62, 64, 57, 59, 61, 63) for i in range(8)]
    fp = [0] * 64
    for i, b in enumerate(ip):
        fp[b - 1] = i + 1
    ex = [(4 * i + j - 1) % 32 + 1 for i in range(8) for j in range(6)]
    pt = [16, 7, 20, 21, 29, 12, 28, 17, 1, 15, 23, 26, 5, 18, 31, 10,
          2, 8, 24, 14, 32, 27, 3, 9, 19, 13, 30, 6, 22, 11, 4, 25]
    pc1 = [57, 49, 41, 33, 25, 17, 9, 1, 58, 50, 42, 34, 26, 18, 10, 2, 59, 51, 43, 35, 27, 19, 11, 3, 60, 52, 44, 36,
           63, 55, 47, 39, 31, 23, 15, 7, 62, 54, 46, 38, 30, 22, 14, 6, 61, 53, 45, 37, 29, 21, 13, 5, 28, 20, 12, 4]
    pc2 = [14, 17, 11, 24, 1, 5, 3, 28, 15, 6, 21, 10, 23, 19, 12, 4, 26, 8, 16, 7, 27, 20, 13, 2,
           41, 52, 31, 37, 47, 55, 30, 40, 51, 45, 33, 48, 44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32]
    sb = ('E4D12FB83A6C59070F74E2D1A6CB953841E8D62BFC973A50FC8249175B3EA06D',
          'F18E6B34972DC05A3D47F28EC01A69B50E7BA4D158C6932FD8A13F42B67C05E9',
          'A09E63F51DC7B428D709346A285ECBF1D6498F30B12C5AE71AD069874FE3B52C',
          '7DE3069A1285BC4FD8B56F03472C1AE9A690CB7DF13E52843F06A1D8945BC72E',
          '2C417AB6853FD0E9EB2C47D150FA3986421BAD78F9C5630EB8C71E2D6F09A453',
          'C1AF92680D34E75BAF427C9561DE0B389EF528C3704A1DB6432C95FABE17608D',
          '4B2EF08D3C975A61D0B7491AE35C2F8614BDC37EAF6805926BD814A7950FE23C',
          'D2846FB1A93E50C71FD8A374C56B0E927B419CE206ADF35821E74A8DFC90356B')
    k = perm(int.from_bytes(key7, 'big'), 56, [b - (b - 1) // 8 for b in pc1])
    c, d = k >> 28, k & 0xFFFFFFF
    v = perm(int.from_bytes(block, 'big'), 64, ip)
    a, b = v >> 32, v & 0xFFFFFFFF
    for r in range(16):
        n = 1 if r in (0, 1, 8, 15) else 2
        c, d = [(x << n | x >> (28 - n)) & 0xFFFFFFF for x in (c, d)]
        e = perm(b, 32, ex) ^ perm(c << 28 | d, 56, pc2)
        f = 0
        for i in range(8):
            x = e >> (42 - 6 * i) & 63
            f = f << 4 | int(sb[i][(x >> 5 << 1 | x & 1) * 16 + (x >> 1 & 15)], 16)
        a, b = b, a ^ perm(f, 32, pt)
    return perm(b << 32 | a, 64, fp).to_bytes(8, 'big')


assert des(bytes.fromhex('12695bc9b7b7f8'), bytes.fromhex('0123456789abcdef')).hex() == '85e813540f0ab405'


def lm_answer(password, challenge):
    """What a LAN Manager client answers to a server's challenge"""
    pw = password.upper().ljust(14, b'\0')
    h = (des(pw[:7], b'KGS!@#$%') + des(pw[7:14], b'KGS!@#$%')).ljust(21, b'\0')
    return b''.join(des(h[i:i + 7], challenge) for i in (0, 7, 14))


T0 = 0x2A6B0000                         # a file time


def sc_files(new):
    """files by the core protocol: create, write, read, seek, close, attributes,
    delete, rename, and what must fail"""
    c = share(new)
    f = create(c, r'\ONE.TXT')
    write(c, f, 0, b'0123456789abcdef')
    write(c, f, 100, b'far', 'write past the end')
    read(c, f, 0, 20, md=((19, 23),))
    read(c, f, 90, 20, md=((3, 13),))
    read(c, f, 103, 20)
    read(c, f, 200, 20)
    write(c, f, 50, b'', 'cut')
    for m, o in ((0, 5), (1, 3), (1, -4), (2, 0), (2, -10), (2, -100), (1, -5), (0, 1000), (3, 0)):
        c.call('seek mode %d by %d' % (m, o), 0x12, f + P('<Hi', m, o))
    c.call('flush', 0x05, f)
    c.call('flush all', 0x05, b'\xff\xff')
    c.call('getatrE', 0x23, f, mw=(0, 1, 2, 3, 4, 5))
    c.call('setatrE', 0x22, f + P('<6H', 0, 0, 0, 0, 0x1A21, 0x6000))
    c.call('getatrE', 0x23, f)
    close(c, f)
    close(c, f, 'close again')
    read(c, f, 0, 5, 'read closed')
    write(c, f, 0, b'x', 'write closed')
    getatr(c, r'\ONE.TXT')
    setatr(c, r'\ONE.TXT', 0x21, 0)
    getatr(c, r'\ONE.TXT')
    close(c, openf(c, r'\ONE.TXT', 0x41))
    f = openf(c, r'\ONE.TXT', 0x40)
    read(c, f, 0, 4)
    write(c, f, 0, b'no', 'write, opened to read')
    close(c, f, t=0)
    unlink(c, r'\ONE.TXT')
    setatr(c, r'\ONE.TXT', 0x02, 0)
    unlink(c, r'\ONE.TXT')
    unlink(c, r'\ONE.TXT', 0x06)
    unlink(c, r'\ONE.TXT')
    getatr(c, r'\ONE.TXT')
    getatr(c, r'\NODIR\ONE.TXT')
    openf(c, r'\ONE.TXT')
    openf(c, r'\NODIR\ONE.TXT')
    openf(c, r'\BAD*.TXT')
    f = create(c, r'\two.txt', op=0x0F)
    write(c, f, 0, b'two')
    close(c, f)
    create(c, r'\TWO.TXT', op=0x0F, what='create new, there')
    f = create(c, r'\TWO.TXT', what='create over')
    read(c, f, 0, 10)
    close(c, f)
    c.call('rename', 0x07, P('<H', 0), path(r'\TWO.TXT', r'\THREE.TXT'))
    c.call('rename, not there', 0x07, P('<H', 0), path(r'\TWO.TXT', r'\FOUR.TXT'))
    close(c, create(c, r'\FOUR.TXT'))
    c.call('rename onto one', 0x07, P('<H', 0), path(r'\THREE.TXT', r'\FOUR.TXT'))
    c.call('rename *', 0x07, P('<H', 0), path(r'\F*.TXT', r'\G*.TXT'))
    getatr(c, r'\GOUR.TXT', True)
    unlink(c, r'\*.TX?')
    c.call('dskattr', 0x80, mw=(3,))
    c.call('process exit', 0x11)
    c.call('ctemp', 0x0E, P('<HI', 0, 0), path('\\'))
    openf(c, r'C:\WINDOWS\WIN.INI')
    getatr(c, '\\', True)
    getatr(c, '', True)
    getatr(c, r'\LONGFILENAME.TEXT')
    close(c, create(c, r'\T.TXT'))
    setatr(c, r'\T.TXT', 0x01, 0)
    c.call('setatr, no second name', 0x09, P('<HI10x', 0, 0), path(r'\T.TXT'))
    getatr(c, r'\T.TXT', True)
    setatr(c, r'\NONE.TXT', 0, 0)
    unlink(c, r'\T.TXT')


def sc_escape(new):
    """names that lead out of the share (Microsoft's server opens them when
    the share's path ends in a backslash, as File Manager's do; w16's must
    not)"""
    c = share(new)
    openf(c, r'..\WINDOWS\WIN.INI')
    openf(c, r'\..\WINDOWS\WIN.INI')
    openf(c, r'\.\..\WINDOWS\WIN.INI')
    openf(c, r'\NODIR\..\..\WINDOWS\WIN.INI')
    openf(c, '../WINDOWS/WIN.INI')
    getatr(c, r'\..\WINDOWS\WIN.INI', True)
    c.call('chkpth ..', 0x10, b'', path(r'\..\WINDOWS'))
    c.call('mkdir ..', 0, b'', path(r'\..\ESCAPED'))


def sc_times(new):
    """a file's time set by its name (Microsoft's server answers 1/50 on the
    test's MS-DOS 4.00; w16's sets it)"""
    c = share(new)
    close(c, create(c, r'\T.TXT'))
    setatr(c, r'\T.TXT', 0x01, T0)
    getatr(c, r'\T.TXT')
    setatr(c, r'\T.TXT', 0, T0 + 86400)
    getatr(c, r'\T.TXT')
    unlink(c, r'\T.TXT')


def sc_dirs(new):
    """directories"""
    c = share(new)

    def do(what, op, name):
        return c.call('%s %s' % (what, name), op, b'', path(name))
    do('mkdir', 0, r'\D1')
    do('mkdir', 0, r'\D1')
    do('mkdir', 0, r'\D1\SUB')
    do('mkdir', 0, r'\NODIR\SUB')
    do('chkpth', 0x10, r'\D1')
    do('chkpth', 0x10, r'\D1\SUB')
    do('chkpth', 0x10, r'\D1\NO')
    do('chkpth', 0x10, r'\READY.TXT')
    do('chkpth', 0x10, '\\')
    do('chkpth', 0x10, '')
    getatr(c, r'\D1', True)
    setatr(c, r'\D1', 0x10, 0)
    setatr(c, r'\D1', 0x02, 0)
    openf(c, r'\D1')
    unlink(c, r'\D1')
    do('rmdir', 1, r'\D1')
    do('rmdir', 1, r'\D1\SUB')
    c.call('rename dir', 0x07, P('<H', 0x10), path(r'\D1', r'\D2'))
    c.call('rename dir, attr 0', 0x07, P('<H', 0), path(r'\D2', r'\D1'))
    do('rmdir', 1, r'\D1')
    do('rmdir', 1, r'\D2')
    do('rmdir', 1, r'\D2')
    do('rmdir', 1, '\\')


def sc_search(new):
    """SEARCH, FIND, FIND UNIQUE, FIND CLOSE"""
    c = share(new)
    c.quiet = True
    c.call('mkdir', 0, b'', path(r'\S'))
    for i in range(12):
        n = r'\S\FILE%d.%s' % (i, 'TXT' if i % 3 else 'DAT')
        f = create(c, n)
        write(c, f, 0, b'x' * i)
        close(c, f, t=T0 + i * 64)
        if i == 5:
            setatr(c, n, 2, 0)
    c.quiet = False
    masks = [(3 + 43 * i, 3 + 43 * i + 21) for i in range(20)]

    def find(what, name, n=20, attr=0, key=b'', op=0x81, md=()):
        r = c.call('%s %s' % (what, name), op, P('<HH', n, attr), path(name) + b'\x05' + P('<H', len(key)) + key,
                   md=masks + list(md))
        d = r.data[3:]
        return d[len(d) - 43:][:21] if len(d) >= 43 else b''
    k = find('search', r'\S\*.TXT', 3)
    k = find('search on', '', 3, key=k)
    k = find('search on', '', 20, key=k)
    find('search on', '', 20, key=k)
    find('search', r'\S\*.TXT', 20, 0x02)
    find('search', r'\S\????????.???', 20, 0x16, md=((25, 29), (68, 72)))
    find('search', r'\S\NONE.*')
    find('search', r'\NODIR\*.*')
    find('search', r'\S\FILE1.TXT', 1)
    find('volume', r'\????????.???', 1, 0x08, md=((25, 29),))
    k = find('find', r'\S\*.DAT', 2, op=0x82)
    find('find on', '', 2, key=k, op=0x82)
    c.call('find close', 0x84, P('<HH', 0, 0), path('') + b'\x05' + P('<H', len(k)) + k)
    find('find unique', r'\S\*.DAT', 2, op=0x83)
    find('search', r'\S', 5, 0x10, md=((25, 29),))
    for a in (0, 2):
        c.call('unlink all', 0x06, P('<H', a), path(r'\S\*.*'))
    c.call('rmdir', 1, b'', path(r'\S'))


def sc_andx(new):
    """the LAN Manager calls: SESSION SETUP, TREE CONNECT, OPEN, READ, WRITE,
    LOCKING ANDX, WRITE AND CLOSE, LOCK AND READ, WRITE AND UNLOCK, IOCTL"""
    c = new()
    negotiate(c)
    w = P('<BBHHHHIHI', 0xFF, 0, 0, 2920, 2, 1, 0, 0, 0)
    c.call('session setup', 0x73, w, b'USER\0')
    # chained: session setup and tree connect
    n = 32 + 1 + 20 + 2 + 5
    w = P('<BBHHHHIHI', 0x75, 0, n, 2920, 2, 1, 0, 0, 0)
    c.call('session setup, tree connect', 0x73, w,
           b'USER\0' + b'\x04' + P('<BBHHH', 0xFF, 0, 0, 0, 1) + P('<H', 16) + b'\0\\\\SRV\\SMBT\0A:\0',
           md=((0, 1),))
    c = share(new)

    def tconx(what, name, dev, pw=b'\0', flags=0):
        d = pw + ('\\\\SRV\\%s' % name).encode() + b'\0' + dev.encode() + b'\0'
        return c.call('tconx ' + what, 0x75, P('<BBHHH', 0xFF, 0, 0, flags, len(pw)), d)
    tconx('IPC', 'IPC$', 'IPC')
    tconx('any device', 'SMBT', '?????')
    tconx('printer', 'SMBLPT', 'LPT1:')
    tconx('wrong device', 'SMBT', 'LPT1:')
    tconx('not there', 'NOSUCH', 'A:')

    def openx(what, name, acc, how, attr=0, flags=1, size=0):
        # reply: chain (2), file, attributes, time (2), size (2), access, type, state, action, id (2), 0
        return fid(c.call('openx ' + what, 0x2D, P('<BBHHHHHIHIII', 0xFF, 0, 0, flags, acc, 0x16, attr, T0, how, size, 0, 0),
                          name.encode() + b'\0', mw=(2, 4, 5, 12, 13)), 2)
    openx('not there', r'\X1.TXT', 0x42, 0x01)
    f = openx('create', r'\X1.TXT', 0x42, 0x11)
    rx = {'mw': (2,), 'md': ((0, 1),)}  # (the word 'remaining' and the pad: left over)
    c.call('writex', 0x2F, P('<BBH', 0xFF, 0, 0) + f + P('<IIHHHHH', 3, 0, 0, 0, 0, 12, 59), b'hello, world')
    c.call('readx', 0x2E, P('<BBH', 0xFF, 0, 0) + f + P('<IHHIH', 0, 100, 100, 0, 0), mw=(2,), md=((0, 4),))
    c.call('readx in part', 0x2E, P('<BBH', 0xFF, 0, 0) + f + P('<IHHIH', 5, 4, 4, 0, 0), **rx)
    c.call('readx past the end', 0x2E, P('<BBH', 0xFF, 0, 0) + f + P('<IHHIH', 50, 4, 4, 0, 0), **rx)

    def lockx(what, unlocks, locks, typ=0, wait=0):
        d = b''.join(P('<HII', *x) for x in unlocks + locks)
        c.call('lockx ' + what, 0x24, P('<BBH', 0xFF, 0, 0) + f + P('<BBIHH', typ, 0, wait, len(unlocks), len(locks)), d)
    lockx('two', [], [(c.pid, 0, 4), (c.pid, 8, 4)])
    lockx('one held', [], [(c.pid, 20, 4), (0x4321, 0, 4)])
    lockx('one held, 2 s', [], [(0x4321, 0, 4)], 0, 2000)
    lockx('off, on', [(c.pid, 0, 4)], [(c.pid, 2, 4)])
    lockx('off', [(c.pid, 2, 4), (c.pid, 8, 4)], [])
    lockx('off again', [(c.pid, 2, 4)], [])
    c.call('lock and read', 0x13, f + P('<HIH', 5, 0, 0), md=((3, 6),))
    c.call('write and unlock', 0x14, f + P('<HIH', 5, 0, 0), b'\x01\x05\0HELLO')
    c.call('ioctl', 0x27, P('<5H', 0, 0x5360, 0, 0, 0) + b'\0' * 18)
    close(c, f)
    openx('there, fail if there', r'\X1.TXT', 0x42, 0x10)
    f = openx('there, open', r'\X1.TXT', 0x40, 0x01)
    close(c, f)
    f = openx('there, cut', r'\X1.TXT', 0x42, 0x02)
    c.call('write and close', 0x2C, f + P('<HII', 5, 0, T0), b'\0hello')
    getatr(c, r'\X1.TXT')
    close(c, f, 'close, closed')
    f = openf(c, r'\X1.TXT')
    c.call('write and close, 12 words', 0x2C, f + P('<HII12x', 3, 2, T0), b'\0LLO')
    unlink(c, r'\X1.TXT')


def sc_locks(new):
    """byte ranges and share modes between two sessions"""
    c = share(new)
    d = Smb(*c.where, client='SMBPROBE2')
    d.quiet = True
    negotiate(d)
    tcon(d, r'\\SRV\SMBT', dev='A:')
    d.quiet = False
    f = create(c, r'\L.TXT')
    write(c, f, 0, b'0123456789')
    g = openf(d, r'\L.TXT', 0x42, what='2: open, created by 1')
    close(c, f)

    def lock(s, n, x, off, cnt, op=0x0C, pid=None):
        old = s.pid
        s.pid = pid or old
        s.call('%d: %s %d at %d%s' % (n, 'lock' if op == 0x0C else 'unlock', cnt, off, '' if not pid else ', other process'),
               op, x + P('<II', cnt, off))
        s.pid = old
    f = openf(c, r'\L.TXT', 0x42, what='1: open')
    g = openf(d, r'\L.TXT', 0x42, what='2: open')
    lock(c, 1, f, 0, 4)
    lock(c, 1, f, 0, 4)
    lock(d, 2, g, 0, 4)
    lock(d, 2, g, 2, 4)
    lock(d, 2, g, 4, 4)
    read(d, g, 0, 4, '2: read')
    write(d, g, 0, b'no', '2: write')
    read(c, f, 0, 4, '1: read')
    read(c, f, 0, 10, '1: read across')
    lock(c, 1, f, 4, 4, 0x0D)
    lock(c, 1, f, 0, 2, 0x0D)
    lock(c, 1, f, 0, 4, 0x0D)
    lock(d, 2, g, 0, 4)
    lock(d, 2, g, 0, 4, 0x0D, pid=0x99)
    close(d, g, '2: close')
    lock(c, 1, f, 0, 10)
    close(c, f, '1: close')
    modes = (0x00, 0x02, 0x10, 0x12, 0x20, 0x22, 0x30, 0x32, 0x40, 0x42, 0x01, 0x41)
    for m in modes:
        c.quiet = d.quiet = True
        f = openf(c, r'\L.TXT', m)
        got = ''
        for m2 in modes:
            r = d.call('', 0x02, P('<HH', m2, 0), path(r'\L.TXT'))
            if r.cls == 0:
                close(d, fid(r))
            got += ' %02x:%d/%d' % (m2, r.cls, r.code)
        print('1 has mode %02x, 2 opens%s' % (m, got))
        close(c, f)
        c.quiet = d.quiet = False
    f = openf(c, r'\L.TXT', 0x12, what='1: open, deny all')
    unlink(d, r'\L.TXT')
    unlink(c, r'\L.TXT')
    d.call('2: rename', 0x07, P('<H', 0), path(r'\L.TXT', r'\M.TXT'))
    d.s.close()
    close(c, f)
    unlink(c, r'\L.TXT')


def sc_shares(new):
    """access by the share: reading only, two passwords"""
    c = share(new)
    c.quiet = True
    f = create(c, r'\A.TXT')
    write(c, f, 0, b'some text')
    close(c, f)
    setatr(c, r'\A.TXT', 0x20, 0)
    c.quiet = False
    for name, pw in (('SMBRO', b''), ('SMBPW', b'ROPW'), ('SMBPW', b'FULLPW')):
        c = share(new, name, pw)
        print('- %s "%s"' % (name, pw.decode()))
        f = openf(c, r'\A.TXT', 0x40)
        read(c, f, 0, 20)
        close(c, f)
        close(c, openf(c, r'\A.TXT', 0x42))
        close(c, openf(c, r'\A.TXT', 0x41))
        close(c, create(c, r'\B.TXT'))
        c.call('mkdir', 0, b'', path(r'\DD'))
        c.call('rmdir', 1, b'', path(r'\DD'))
        c.call('rename', 7, P('<H', 0), path(r'\B.TXT', r'\C.TXT'))
        getatr(c, r'\A.TXT')
        setatr(c, r'\A.TXT', 0x20, 0)
        c.call('chkpth', 0x10, b'', path('\\'))
        c.call('search', 0x81, P('<HH', 1, 0), path(r'\A.*') + b'\x05\0\0', md=((3, 24),))
        unlink(c, r'\C.TXT')
        unlink(c, r'\B.TXT')
        c.call('dskattr', 0x80, mw=(3,))
        for d in ('LPT1:', 'IPC', 'COMM', '?????', 'A:'):
            tcon(c, '\\\\SRV\\' + name, pw, dev=d, what='tcon ' + d)
    for pw in (b'', b' ', b'ropw', b'ROPW ', b'BAD', b'FULLPW7890'):
        c = new()
        c.quiet = True
        negotiate(c)
        c.quiet = False
        tcon(c, r'\\SRV\SMBPW', pw, dev='A:', what='tcon with "%s"' % pw.decode())
    tcon(c, r'\\SRV\smbt', dev='A:', what='tcon, small letters')
    tcon(c, 'SMBT', dev='A:', what='tcon, the name alone')
    c.call('tconx, a wrong answer', 0x75, P('<BBHHH', 0xFF, 0, 0, 0, 24), b'\x5a' * 24 + b'\\\\SRV\\SMBPW\0A:\0')
    for pw in (b'ROPW', b'FULLPW', b'fullpw', b'WRONG'):
        c = new()
        c.quiet = True
        r = negotiate(c)
        c.quiet = False
        c.call('tconx, the answer for "%s"' % pw.decode(), 0x75, P('<BBHHH', 0xFF, 0, 0, 0, 24),
               lm_answer(pw, r.data[:8]) + b'\\\\SRV\\SMBPW\0A:\0')
    unlink(share(new), r'\A.TXT')


def sc_raw(new):
    """READ RAW, WRITE RAW, READ MULTIPLEXED, long reads and writes"""
    c = share(new)
    f = create(c, r'\RAW.BIN')
    data = bytes((i * 7 + (i >> 8)) & 255 for i in range(20000))
    c.quiet = True
    for o in range(0, 20000, 2000):
        write(c, f, o, data[o:o + 2000])
    c.quiet = False
    for o, n in ((0, 1000), (0, 16000), (19000, 4000), (30000, 100)):
        c.send(0x1A, f + P('<IHHIH', o, n, 0, 0, 0))
        _, d = c.packet()
        print('read raw %d at %d: %d bytes, %s' % (n, o, len(d), 'right' if d == data[o:o + n] else 'wrong'))
    c.send(0x1A, b'\xee\xee' + P('<IHHIH', 0, 100, 0, 0, 0))
    print('read raw, bad file: %d bytes' % len(c.packet()[1]))
    r = c.call('write raw, 3 with it, 5000', 0x1D, f + P('<HHIIHIHH', 5003, 0, 0, 0, 1, 0, 3, 59), b'abc')
    if r.cls == 0 and r.cmd == 0x1D:
        c.s.sendall(P('>BBH', 0, 0, 5000) + b'R' * 5000)
        print('write raw, done: %s' % c.recv())
    read(c, f, 0, 8)
    read(c, f, 4999, 8)
    r = c.call('read, more than fits', 0x0A, f + P('<HIH', 8000, 6000, 0))
    print('  %d bytes, %s' % (len(r.data) - 3, 'right' if r.data[3:] == data[6000:6000 + len(r.data) - 3] else 'wrong'))
    c.call('readx, more than fits', 0x2E, P('<BBH', 0xFF, 0, 0) + f + P('<IHHIH', 6000, 8000, 8000, 0, 0))
    c.send(0x1B, f + P('<IHHIH', 6000, 4000, 0, 0, 0))
    got = b''
    while len(got) < 4000:
        r = c.recv()
        r.md = ((0, 1),)
        print('read mpx: %s' % r)
        if r.cls or len(r.words) < 16:
            break
        n = struct.unpack_from('<H', r.words, 12)[0]
        got += r.data[len(r.data) - n:]
    print('  %d bytes, %s' % (len(got), 'right' if got == data[6000:10000] else 'wrong'))
    close(c, f)
    unlink(c, r'\RAW.BIN')


def sc_spool(new):
    """a print job through the core protocol and through OPEN, the queue by
    remote administration (no Print Manager running)"""
    c = share(new, 'SMBLPT', dev='LPT1:')
    f = fid(c.call('open print', 0xC0, P('<HH', 0, 1), path('PROBE JOB'), mw=(0,)))
    q = Smb(*c.where)
    negotiate(q)
    tcon(q, r'\\SRV\IPC$', dev='IPC')

    def queues(what):
        for lv in range(3):             # (Microsoft's are empty without Print Manager, its jobs nameless)
            queue(q, 'DosPrintQEnum %d, %s' % (lv, what), lv, range(1, 12) if lv else (), (0, 2, 9, 11))
    queues('open')
    text = b'%!PS\n% a print job\nshowpage\n'
    c.call('write print', 0xC1, f, b'\x01' + P('<H', len(text)) + text)
    c.call('print job number', 0x27, f + P('<13H', 0x53, 0x60, 0, 0, 32, 0, 0, 0, 0, 0, 0, 0, 0), md=((0, 3),))
    c.call('close print', 0xC2, f)
    queues('closed')
    f = openf(c, 'JOB2', 0x41)
    write(c, f, 0, text)
    close(c, f)
    c.call('chkpth', 0x10, b'', path('\\'))
    # (Microsoft's lists the Windows directory here; w16's does not)
    c.call('get print queue', 0xC3, P('<HH', 5, 0))
    q.s.close()


def sc_jobs(new):
    """jobs Print Manager holds (its queue is paused: ADM9.txt): listed,
    held, let go on, renamed, moved, deleted, by their owner and by another"""
    c = share(new, 'PROBELPT', dev='LPT1:')
    c.call('session setup', 0x73, P('<BBHHHHIHI', 0xFF, 0, 0, 2920, 2, 1, 0, 0, 0), b'OWNER\0')
    time.sleep(20)                      # (the queue is paused by then)
    for i in range(3):
        f = fid(c.call('open print', 0xC0, P('<HH', 0, 1), path('JOB %d' % (i + 1)), mw=(0,)))
        text = b'%!PS\nshowpage\n' * (i + 1)
        c.call('write print', 0xC1, f, b'\x01' + P('<H', len(text)) + text)
        c.call('print job number', 0x27, f + P('<13H', 0x53, 0x60, 0, 0, 32, 0, 0, 0, 0, 0, 0, 0, 0), md=((0, 1),))
        c.call('close print', 0xC2, f)
        time.sleep(2)
    q = Smb(*c.where, client='OTHER')
    negotiate(q)
    q.call('session setup', 0x73, P('<BBHHHHIHI', 0xFF, 0, 0, 2920, 2, 1, 0, 0, 0), b'SOMEONE\0')
    lpt = c.tid
    tcon(c, r'\\SRV\IPC$', dev='IPC')
    tcon(q, r'\\SRV\IPC$', dev='IPC')
    ipc = c.tid

    def show(what):
        time.sleep(3)
        queue(c, 'queue, ' + what, 2)

    def op(s, what, api, job):
        rap(s, '%s %d' % (what, job), P('<H', api) + b'W\0\0' + P('<H', job))

    def setinfo(s, what, job, parm, data, level=1):
        rap(s, 'set %s of %d' % (what, job), P('<H', 147) + b'WWsTP\0'
            + (b'WWzWWDDzz' if level == 3 else JOB.encode()) + b'\0'
            + P('<HHHH', job, level, parm, len(data)), data)
    show('three jobs')
    one, two, three = 0x8000, 0x8001, 0x8002    # (Print Manager's own numbers)
    op(q, "hold another's", 82, two)
    op(c, 'hold', 82, two)
    op(c, 'hold', 82, 99)
    show('2 held')
    op(c, 'go on', 83, two)
    show('2 going on')
    setinfo(c, 'comment', two, 11, b'NEW NAME\0')
    show('2 renamed')
    setinfo(c, 'place', three, 6, P('<H', 1))
    show('3 first')
    setinfo(c, 'place', three, 6, P('<H', 3))
    show('3 last')
    setinfo(c, 'place 2', one, 6, P('<H', 2))
    setinfo(c, 'place 3', one, 6, P('<H', 3))
    show('1 moved down')
    for at in (0, 1, 2, 3, 4, 9):
        setinfo(c, 'place %d' % at, two, 6, P('<H', at))
    setinfo(q, "another's place", one, 6, P('<H', 3))
    show('2 moved')
    c.tid = lpt
    f = fid(c.call('open print', 0xC0, P('<HH', 0, 1), path('JOB 4'), mw=(0,)))
    r = c.call('print job number', 0x27, f + P('<13H', 0x53, 0x60, 0, 0, 32, 0, 0, 0, 0, 0, 0, 0, 0), md=((0, 2),))
    four = struct.unpack_from('<H', r.data, 1)[0]
    lpt, c.tid = c.tid, ipc
    setinfo(q, "another's comment", four, 11, b'X\0')
    setinfo(c, 'comment', four, 11, b'NEW NAME\0')
    setinfo(c, 'place', four, 6, P('<H', 1))
    op(c, 'hold', 82, four)
    show('4 being written')
    op(c, 'go on', 83, four)
    op(q, "delete another's", 81, four)
    c.tid = lpt
    c.call('write print', 0xC1, f, b'\x01' + P('<H', 4) + b'%!PS')
    c.call('close print', 0xC2, f)
    c.tid = ipc
    show('4 there')
    op(c, 'delete', 81, 0x8003)
    setinfo(q, "another's comment", one, 11, b'X\0')
    setinfo(c, 'nothing known', one, 3, P('<H', 1))
    setinfo(c, 'comment, level 3', one, 11, b'LEVEL 3\0', 3)
    setinfo(c, 'comment, level 0', one, 11, b'X\0', 0)
    setinfo(c, 'comment', 99, 11, b'X\0')
    op(q, "delete another's", 81, one)
    op(c, 'delete', 81, one)
    show('1 deleted')
    op(c, 'delete', 81, two)
    op(c, 'delete', 81, three)
    op(c, 'delete', 81, three)
    show('all deleted')
    q.s.close()


def sc_wmpx(new):
    """WRITE MULTIPLEXED (1Eh) and its SECONDARY (1Fh)"""
    c = share(new)
    f = create(c, r'\MPX.BIN')

    def first(what, tot, off, mode, data, mask=0, wait=True):
        w = f + P('<HHIIHIHH', tot, 0, off, 0, mode, mask, len(data), 32 + 1 + 24 + 2 + 1)
        c.send(0x1E, w, b'\0' + data)
        return more(what) if wait else None

    def more(what, secs=4):
        c.s.settimeout(secs)
        got = None
        while True:
            try:
                got = c.recv()
                got.want = c.tid
                print('%s: %s' % (what, got))
            except socket.timeout:
                break
            secs = 1
            c.s.settimeout(1)
        if got is None:
            print('%s: no reply' % what)
        c.s.settimeout(15)
        return got

    def second(what, tot, off, data, wait=False):
        w = f + P('<HIIHH', tot, off, 0, len(data), 32 + 1 + 16 + 2 + 1)
        mid = c.mid
        c.mid -= 1                      # (the same multiplex number)
        c.send(0x1F, w, b'\0' + data)
        c.mid = mid
        if wait:
            more(what)

    first('all in one', 6, 0, 0, b'ABCDEF')
    read(c, f, 0, 8, md=((9, 11),))
    first('all in one, written through', 6, 10, 1, b'abcdef')
    first('two parts, the first', 10, 20, 1, b'01234')
    second('two parts, the second', 10, 25, b'56789', True)
    first('two parts not written through', 10, 30, 0, b'klmno')
    second('the second', 10, 35, b'pqrst', True)
    read(c, f, 0, 40, md=((9, 13), (19, 23)))   # (what was not written: anything)
    first('parts in another order, the first', 9, 40, 1, b'XXX')
    second('', 9, 46, b'ZZZ')
    second('the middle last', 9, 43, b'YYY', True)
    read(c, f, 40, 9)
    first('nothing', 0, 0, 1, b'')
    first('too much', 3, 60, 1, b'much')
    g, f = f, b'\xee\xee'
    first('a bad file', 4, 0, 1, b'none')
    second('a bad file, the second', 4, 0, b'none', True)
    f = g
    second('a second without a first', 4, 90, b'none', True)
    c.call('getatrE', 0x23, f, mw=(0, 1, 2, 3, 4, 5))
    close(c, f)
    f = openf(c, r'\MPX.BIN', 0x40)
    first('opened to read', 4, 0, 1, b'none')
    first('opened to read, not written through', 4, 0, 0, b'none')
    # (Microsoft's reads something else than the file's data then)
    read(c, f, 0, 4, md=((3, 7),))
    close(c, f)
    f = openf(c, r'\MPX.BIN', 0x42)
    c.seq = 1
    first('sequenced', 4, 100, 0x80, b'seq1', 1)
    c.seq = 0
    first('sequenced, more to come', 12, 104, 0x80, b'seq2', 1)
    c.mid -= 1
    first('sequenced, more to come', 12, 112, 0x80, b'seq4', 4)
    c.mid -= 1
    c.seq = 2
    first('sequenced, the last', 12, 108, 0x80, b'seq3', 2)
    c.seq = 0
    read(c, f, 100, 16)
    close(c, f)
    unlink(c, r'\MPX.BIN')


def sc_events(new):
    """what the event log (AUDIT.LOG, auditread.py) says of connections that
    come about and that do not: each by a client of its own name"""
    share(new)
    n = [0]

    def one(what, *conns, name=None, wait=True):
        n[0] += 1
        c = Smb(*new.where, client=name or 'EV%02d' % n[0])
        c.quiet = True
        negotiate(c)
        c.call('', 0x73, P('<BBHHHHIHI', 0xFF, 0, 0, 2920, 2, 1, 0, 0, 0), b'U%d\0' % n[0])
        c.quiet = False
        print('- client EV%02d: %s' % (n[0], what))
        for share_, pw, dev in conns:
            if share_ is None:
                c.call('tdis', 0x71)
            else:
                tcon(c, '\\\\SRV\\' + share_, pw, dev=dev)
        c.s.close()
        time.sleep(1)
    one('right', ('SMBRO', b'', 'A:'))
    one('right, ended', ('SMBRO', b'', 'A:'), (None, 0, 0))
    one('twice the same', ('SMBRO', b'', 'A:'), ('SMBRO', b'', 'A:'))
    one('a wrong device', ('SMBRO', b'', 'LPT1:'))
    one('three wrong devices', ('SMBRO', b'', 'LPT1:'), ('SMBRO', b'', 'IPC'), ('SMBRO', b'', 'COMM'))
    one('a wrong device, then right', ('SMBRO', b'', 'LPT1:'), ('SMBRO', b'', 'A:'))
    one('right, then a wrong device', ('SMBRO', b'', 'A:'), ('SMBRO', b'', 'LPT1:'))
    one('a wrong device, two passwords', ('SMBPW', b'ROPW', 'IPC'))
    for pw in (b'', b' ', b'ropw', b'ROPW ', b'BAD', b'FULLPW7890', b'123456789', b'1234567890'):
        one('password "%s"' % pw.decode(), ('SMBPW', pw, 'A:'))
    one('a wrong password and device', ('SMBPW', b'BAD', 'IPC'))
    one('no such share', ('NOSUCH', b'', 'A:'))
    one('IPC$', ('IPC$', b'', 'IPC'))


def sc_idle(new):
    """how long the server keeps sessions nobody uses ([network]'s
    AutoDisconnect): one with nothing, one connected, one with a file open"""
    c = share(new)
    t0 = time.time()
    f = openf(c, r'\READY.TXT', 0x40)
    a = Smb(*c.where, client='IDLEA')
    b = Smb(*c.where, client='IDLEB')
    d = Smb(*c.where, client='IDLED')
    e = Smb(*c.where, client='IDLEE')
    for x in (b, d, e):
        negotiate(x)
    for x in (d, e):
        tcon(x, r'\\SRV\SMBT', dev='A:')
    socks = {'only a session': a, 'negotiated': b, 'connected': d, 'a file open': c, 'an echo every 20 s': e}
    last = 0
    while socks and time.time() - t0 < 330:
        time.sleep(1)
        if time.time() - last > 20:
            last = time.time()
            if 'an echo every 20 s' in socks:
                e.send(0x10, b'', path('\\'))
        for k, x in list(socks.items()):
            x.s.setblocking(False)
            try:
                if x.s.recv(1000) == b'':
                    raise ConnectionError
            except BlockingIOError:
                pass
            except OSError:
                print('%s: ended by the server after %d s' % (k, time.time() - t0))
                del socks[k]
            else:
                continue
            finally:
                x.s.setblocking(True)
    for k in socks:
        print('%s: kept %d s' % (k, time.time() - t0))


def sc_admin(new):
    """sessions with several trees and files, for the lists SMBSHARE.EXE
    writes"""
    c = share(new)
    f = create(c, r'\ADM1.TXT')
    write(c, f, 0, b'x')
    close(c, f)
    f = openf(c, r'\ADM1.TXT', 0x42)
    g = openf(c, r'\READY.TXT', 0x20)
    t1 = c.tid
    tcon(c, r'\\SRV\SMBRO', dev='A:')
    openf(c, r'\ADM1.TXT', 0x40)
    d = Smb(*c.where, client='SECOND')
    negotiate(d)
    d.call('session setup', 0x73, P('<BBHHHHIHI', 0xFF, 0, 0, 2920, 2, 1, 0, 0, 0), b'THEUSER\0')
    tcon(d, r'\\SRV\SMBT', dev='A:')
    time.sleep(4)
    d.s.close()
    time.sleep(3)
    c.tid = t1
    close(c, f)
    close(c, g)
    time.sleep(3)
    c.call('process exit', 0x11)
    unlink(c, r'\ADM1.TXT')
    time.sleep(2)


SCENARIOS = {k[3:]: v for k, v in list(globals().items()) if k.startswith('sc_')}


def main():
    host, port, server = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    names = sys.argv[4:] or [n for n in SCENARIOS if n in ('negotiate', 'echo', 'tree', 'rap')]
    for t in range(13):                 # until the server answers
        try:
            Smb(host, port, server, tries=1).s.close()
            break
        except (OSError, EOFError) as e:
            err = e
            time.sleep(2)
    else:
        print('no server: %s' % err)
        return 1
    for n in names:
        print('== %s' % n)
        open_ = []

        def new():
            for o in open_:
                o.s.close()
            open_[:] = [Smb(host, port, server)]
            return open_[0]
        new.where = host, port, server
        try:
            SCENARIOS[n](new)
        except (OSError, EOFError) as e:
            print('scenario ended: %s' % e)
        for o in open_:
            o.s.close()
        sys.stdout.flush()
    return 0


if __name__ == '__main__':
    sys.exit(main())
