#!/usr/bin/env python3
"""smbprobe.py HOST PORT NAME [SCENARIO...]: SMB requests to a server over
NetBIOS on TCP (RFC 1002), every reply printed, to compare w16's VSERVER
with Windows for Workgroups 3.11's (tests/smb/smbrun.sh).

The requests are made here from the published SMB core and LAN Manager
protocol documents (X/Open's, CIFS's); a reply is printed as its command,
error class and code, flags, tree, user, word count and words, and data in
hexadecimal. What varies from run to run (session keys, challenges, times)
is left as it is.
Exit status 1 if the server could not be reached."""
import functools, socket, struct, sys, time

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

    def __init__(self, host, port, server, client='SMBPROBE'):
        self.s = socket.create_connection((host, port), 10)
        self.s.settimeout(15)
        self.where = host, port, server
        self.tid = self.uid = self.mid = 0
        self.pid = 0x1234
        body = nbname(server, 0x20) + nbname(client, 0)
        self.s.sendall(struct.pack('>BBH', 0x81, 0, len(body)) + body)
        kind, _ = self.packet()
        if kind != 0x82:
            raise OSError('session refused: %02x' % kind)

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

    def send(self, cmd, words=b'', data=b'', flags=0, flags2=0, tid=None):
        self.mid += 1
        h = b'\xffSMB' + struct.pack('<BIBH12xHHHH', cmd, 0, flags, flags2,
                                     self.tid if tid is None else tid, self.pid, self.uid, self.mid)
        m = h + bytes([len(words) // 2]) + words + struct.pack('<H', len(data)) + data
        self.s.sendall(struct.pack('>BBH', 0, 0, len(m)) + m)

    def recv(self):
        _, d = self.packet()
        return Reply(d)

    def call(self, what, cmd, words=b'', data=b'', **k):
        """Sends a request, prints and returns its reply."""
        self.send(cmd, words, data, **k)
        try:
            r = self.recv()
        except (EOFError, socket.timeout) as e:
            print('%s: %s' % (what, 'no reply' if isinstance(e, socket.timeout) else e))
            raise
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

    def __str__(self):
        return ('cmd %02x err %d/%d res %02x fl %02x/%04x tid %04x uid %04x wct %d [%s] bcc %d [%s]' % (
            self.cmd, self.cls, self.code, self.res, self.flags, self.flags2, self.tid, self.uid,
            len(self.words) // 2, self.words.hex(' ', 2), self.bcc,
            # (WfW's server sends unused memory along: the start is enough)
            self.data[:256].hex() + ('...' if len(self.data) > 256 else '')))


def dial(*names):
    return b''.join(b'\x02' + n.encode() + b'\0' for n in names)


def negotiate(c, *names, what='negotiate'):
    return c.call(what, 0x72, b'', dial(*(names or DIALECTS)))


def tcon(c, path, password=b'', dev='?????', what='tcon'):
    """TREE_CONNECT (70h)"""
    r = c.call('%s %s' % (what, path), 0x70, b'', b'\x04' + path.encode() + b'\0\x04' + password
               + b'\0\x04' + dev.encode() + b'\0')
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


def rap(c, what, params, data=b'', maxdata=4096, maxparm=64):
    """a \\PIPE\\LANMAN transaction (TRANSACTION, 25h)"""
    name = b'\\PIPE\\LANMAN\0'
    po = 32 + 1 + 28 + 2 + len(name)
    do = po + len(params)
    w = struct.pack('<HHHHBBHIHHHHHBB', len(params), len(data), maxparm, maxdata, 0, 0, 0, 5000, 0,
                    len(params), po, len(data), do if data else 0, 0, 0)
    return c.call(what, 0x25, w, name + params + data)


def sc_rap(new):
    """remote administration: NetShareEnum, NetServerGetInfo, NetWkstaGetInfo..."""
    c = new()
    negotiate(c)
    tcon(c, r'\\SRV\IPC$', dev='IPC')
    P = struct.pack
    rap(c, 'NetShareEnum 1', P('<H', 0) + b'WrLeh\0B13BWz\0' + P('<HH', 1, 4096))
    rap(c, 'NetShareEnum 0', P('<H', 0) + b'WrLeh\0B13\0' + P('<HH', 0, 4096))
    rap(c, 'NetShareEnum small', P('<H', 0) + b'WrLeh\0B13BWz\0' + P('<HH', 1, 10))
    rap(c, 'NetServerGetInfo 0', P('<H', 13) + b'WrLh\0B16\0' + P('<HH', 0, 4096))
    rap(c, 'NetServerGetInfo 1', P('<H', 13) + b'WrLh\0B16BBDz\0' + P('<HH', 1, 4096))
    rap(c, 'NetWkstaGetInfo 10', P('<H', 63) + b'WrLh\0zzzBBzz\0' + P('<HH', 10, 4096))
    rap(c, 'NetRemoteTOD', P('<H', 91) + b'rL\0DDBBBBWWBBWB\0' + P('<H', 21))
    rap(c, 'DosPrintQEnum 0', P('<H', 69) + b'WrLeh\0B13\0' + P('<HH', 0, 4096))
    rap(c, 'unknown API 999', P('<H', 999) + b'WrLh\0B16\0' + P('<HH', 0, 4096))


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


def sc_print(new):
    """a job for the shared printer PROBELPT (ADM6.txt), the queue asked for"""
    for t in range(30):
        c = new()
        negotiate(c)
        if tcon(c, r'\\SRV\PROBELPT', dev='LPT1:').cls == 0:
            break
        time.sleep(3)
    P = struct.pack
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
    for lv, d in ((0, b'B13'), (1, b'B13BWWWzzzzzWW'), (2, b'B13BWWWzzzzzWN\0WB21BB16B10zWWzDDz')):
        rap(q, 'DosPrintQEnum %d' % lv, P('<H', 69) + b'WrLeh\0' + d + b'\0' + P('<HH', lv, 4096))
    time.sleep(8)
    rap(q, 'DosPrintQEnum 2 later', P('<H', 69) + b'WrLeh\0' + d + b'\0' + P('<HH', 2, 4096))


SCENARIOS = {k[3:]: v for k, v in list(globals().items()) if k.startswith('sc_')}


def main():
    host, port, server = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    names = sys.argv[4:] or [n for n in SCENARIOS if n not in ('hold', 'print', 'password')]
    for t in range(60):                 # until the server answers
        try:
            Smb(host, port, server).s.close()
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
        try:
            SCENARIOS[n](new)
        except (OSError, EOFError) as e:
            print('scenario ended: %s' % e)
        for o in open_:
            o.s.close()
        sys.stdout.flush()
    return 0


sys.exit(main())
