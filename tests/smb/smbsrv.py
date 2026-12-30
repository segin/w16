#!/usr/bin/env python3
"""smbsrv.py PORT LOG [OPTION=VALUE...]: a small SMB file server over NetBIOS
on TCP (RFC 1002), for testing a client: Windows for Workgroups 3.11's
redirector, Microsoft's or w16's VREDIR.386, in a guest under QEMU
(tests/smb/clirun.sh). It listens on 127.0.0.1 only.

Every request is written to LOG, one line each, so that two clients' request
streams can be compared (tests/smb/clicmp.sh). Its files are in memory, their
times are fixed and its numbers count up, so that two runs are the same.
Written from the published SMB core and LAN Manager protocol documents.

Options:
  dialect=N   the best dialect taken, by its place in the client's list (4)
  sec=N       1: user level, 2: passwords as answers to a challenge (2)
  raw=N       1: READ RAW, 2: WRITE RAW (3)
  maxbuf=N    the largest message taken (2920)
  mpx=N       requests at once (10)
  oplock=0    never grants one
  name=NAME   its computer name (W16HOST)
  far=1       also FARHOST and FARTWO, which the file LMFAR says (LMHOSTS's kind)
Shares: DATA (files), RO (the same, to read only), PW (password SECRET),
LPT (a printer), IPC$.

A directory made below \\_CTL does something instead, as another client would:
  DROP        the session is closed, without a reply
  DROPNEXT    the same at the next request
  STALE.TXT   that file (in the root) is changed; a client with an oplock on
              it is told first, and waited for (5 seconds)
  LOCK.TXT    its bytes 0 to 9 are locked by another client; UNLOCK.TXT ends that
  FULL        the disk is full: writes store nothing; ROOM ends that
  DELAY       the next request is answered after 3 seconds
  GARBAGE     the next reply is 40 random-looking bytes, BADLEN: its lengths
              and offsets point outside it, SHORT: it is cut short
"""
import socket, struct, sys, threading, time
from os import path as ospath
sys.path.insert(0, ospath.dirname(ospath.abspath(__file__)))

U = struct.unpack_from
P = struct.pack
T0 = 0x2E000000                         # when every file was made (16 June 1994)
CMD = {0: 'mkdir', 1: 'rmdir', 2: 'open', 3: 'create', 4: 'close', 5: 'flush', 6: 'unlink', 7: 'rename',
       8: 'getatr', 9: 'setatr', 0xA: 'read', 0xB: 'write', 0xC: 'lock', 0xD: 'unlock', 0xE: 'ctemp', 0xF: 'mknew',
       0x10: 'chkpth', 0x11: 'exit', 0x12: 'lseek', 0x13: 'lockread', 0x14: 'writeunlock', 0x1A: 'readraw',
       0x1B: 'readmpx', 0x1D: 'writeraw', 0x1E: 'writempx', 0x22: 'setattrE', 0x23: 'getattrE', 0x24: 'lockingX',
       0x25: 'trans', 0x26: 'transs', 0x27: 'ioctl', 0x2B: 'echo', 0x2C: 'writeclose', 0x2D: 'openX', 0x2E: 'readX',
       0x2F: 'writeX', 0x32: 'trans2', 0x70: 'tcon', 0x71: 'tdis', 0x72: 'negprot', 0x73: 'sesssetupX',
       0x74: 'logoffX', 0x75: 'tconX', 0x80: 'dskattr', 0x81: 'search', 0xC0: 'splopen', 0xC1: 'splwr',
       0xC2: 'splclose', 0xC3: 'splretq', 0xD0: 'sends'}
ANDX = (0x24, 0x2D, 0x2E, 0x2F, 0x73, 0x74, 0x75)
opt = {'dialect': '4', 'sec': '2', 'raw': '3', 'maxbuf': '2920', 'mpx': '10', 'oplock': '1', 'name': 'W16HOST', 'far': '0'}
lock = threading.RLock()
log = None


class Err(Exception):
    """An error reply: class and code"""


def bad(c, n):
    raise Err(c, n)


class Node:
    """A file or a directory."""

    def __init__(self, name, attr=0x20, data=b''):
        self.name, self.attr, self.data, self.time = name, attr, bytearray(data), T0
        self.kids = {} if attr & 0x10 else None
        self.opens, self.locks = [], []     # locks: (owner, offset, length)


root = Node('', 0x10)


def add(where, name, data=None, attr=None):
    n = Node(name, attr if attr is not None else 0x10 if data is None else 0x20, data or b'')
    where.kids[name] = n
    return n


def fill():
    """The files there are at the start"""
    add(root, '_CTL')
    add(root, 'HELLO.TXT', b'Hello from the host.\r\n')
    if opt['far'] != '0':
        add(root, 'LMFAR', b'10.0.2.100 FARHOST\r\n10.0.2.100 FARTWO #PRE\r\n')
    add(root, 'STALE.TXT', b'old contents of the file\r\n' * 200)
    add(root, 'RDONLY.TXT', b'to read only\r\n', 0x21)
    add(root, 'HIDDEN.TXT', b'hidden\r\n', 0x22)
    add(root, 'BIG.BIN', b''.join(P('<I', i * 2654435761 & 0xFFFFFFFF) for i in range(50000)))
    s = add(root, 'SUB')
    add(s, 'INNER.TXT', b'inner\r\n')
    add(s, 'DEEP')
    m = add(root, 'MANY')
    for i in range(75):
        add(m, 'FILE%03d.DAT' % i, b'x' * i)


def find(path, parent=False):
    """The node of a path; parent: its directory and its last name"""
    parts = [p for p in path.upper().replace('/', '\\').split('\\') if p]
    if any(p in ('.', '..') for p in parts):
        bad(1, 3)
    n = root
    last = parts.pop() if parent and parts else ''
    for i, p in enumerate(parts):
        if n.kids is None or p not in n.kids:
            bad(1, 2 if i == len(parts) - 1 and not parent and n.kids is not None else 3)
        n = n.kids[p]
    return (n, last) if parent else n


def match(pat, name):
    """DOS's patterns"""
    def eleven(s, wild):
        if s in ('.', '..'):
            return s.ljust(11)
        b, _, e = s.partition('.')
        out = ''
        for part, n in ((b, 8), (e, 3)):
            part = part[:n]
            if wild and '*' in part:
                part = part[:part.index('*')].ljust(n, '?')
            out += part.ljust(n)
        return out
    return all(a == '?' or a == b for a, b in zip(eleven(pat.upper(), 1), eleven(name, 0)))


def dostime(t):
    g = time.gmtime(t)
    return (g.tm_hour << 11 | g.tm_min << 5 | g.tm_sec // 2, (g.tm_year - 1980) << 9 | g.tm_mon << 5 | g.tm_mday)


class Handle:
    def __init__(self, c, node, fid, mode, pid):
        self.c, self.node, self.fid, self.mode, self.pid = c, node, fid, mode, pid
        self.oplock, self.acked = 0, threading.Event()


def lockhit(node, who, off, n):
    return any(o != who and off < b + l and b < off + n for o, b, l in node.locks)


class Conn(threading.Thread):
    """A session with a client."""
    count = 0

    def __init__(self, s):
        super().__init__(daemon=True)
        Conn.count += 1
        self.s, self.no = s, Conn.count
        self.files, self.trees, self.searches = {}, {}, {}
        self.nfid, self.ntid, self.nuid, self.nsearch = 0x100 * self.no, 0x10 * self.no, 0, 0
        self.dialect, self.raw_to, self.tricks, self.pend = -1, None, [], []
        self.slock = threading.Lock()
        self.user = ''

    def say(self, *a):
        with lock:
            print('C%d' % self.no, *a, file=log, flush=True)

    def exact(self, n):
        b = b''
        while len(b) < n:
            c = self.s.recv(n - len(b))
            if not c:
                raise EOFError
            b += c
        return b

    def packet(self):
        while True:
            t, f, n = struct.unpack('>BBH', self.exact(4))
            d = self.exact(n | (f & 1) << 16)
            if t == 0x81:               # a session asked for
                names = [bytes((a - 65) << 4 | b - 65 for a, b in zip(d[k:k + 32:2], d[k + 1:k + 33:2])) for k in (1, 35)]
                called, caller = [x[:15].decode('latin-1').rstrip() + '<%02X>' % x[15] for x in names]
                ok = called in (opt['name'] + '<20>', '*SMBSERVER<20>') or opt['far'] != '0' and called in ('FARHOST<20>', 'FARTWO<20>')
                self.say('call %s from %s%s' % (called, caller, '' if ok else ' refused'))
                self.s.sendall(P('>BBH', 0x82, 0, 0) if ok else P('>BBHB', 0x83, 0, 1, 0x82))
                if not ok:
                    raise EOFError
            elif t == 0:
                return d

    def out(self, d):
        with self.slock:
            self.s.sendall(P('>BBH', 0, len(d) >> 16, len(d) & 0xFFFF) + d)

    def run(self):
        try:
            while True:
                d = self.packet()
                if self.raw_to:
                    f, self.raw_to = self.raw_to, None
                    f(d)
                elif d[:4] == b'\xffSMB' and len(d) >= 35:
                    self.request(d)
                else:
                    self.say('no SMB', d[:40].hex())
        except (EOFError, OSError):
            pass
        with lock:
            for h in list(self.files.values()):
                self.drop(h)
        self.say('gone')
        self.s.close()

    # a request's fields; the replies
    def request(self, d):
        cmd = self.first = d[4]
        self.head = d
        self.flags, self.flags2 = d[9], U('<H', d, 10)[0]
        self.tid, self.pid, self.uid, self.mid = U('<4H', d, 24)
        self.replies, at, self.noreply = [], 32, False
        text, err = [], (0, 0)
        self.chainfid = None
        n = 0
        tricks, self.tricks = self.tricks, []
        while True:
            n += 1
            wc = d[at]
            w = d[at + 1:at + 1 + 2 * wc]
            bcc = U('<H', d, at + 1 + 2 * wc)[0]
            self.bat = at + 3 + 2 * wc
            b = d[self.bat:self.bat + bcc]
            if len(b) != bcc:
                self.say('!! a request whose data is outside it', d.hex())
            text.append(self.show(cmd, w, b))
            try:
                with lock:
                    r = getattr(self, 'do_' + CMD.get(cmd, ''))(w, b) if cmd in CMD and hasattr(self, 'do_' + CMD[cmd]) else bad(2, 64)
                self.replies.append((cmd, *(r or (b'', b''))))
            except Err as e:
                self.replies.append((cmd, None, b''))
                err = e.args
                break
            if cmd not in ANDX or wc < 2 or w[0] == 0xFF or n > 4:
                break
            cmd, at = w[0], U('<H', w, 2)[0]
        self.say('%s fl %02x/%04x %s uid %d: %s' % (
            'm' if self.mid else 'mid0', self.flags, self.flags2, 'tid %x' % self.tid, self.uid, ' + '.join(text)),
            '-> ' + ('none' if self.noreply else 'ok' if err == (0, 0) else '%d/%d' % err))
        if self.pend:
            for p in self.pend:
                p()
            self.pend = []
        if 'DROPNEXT' in tricks:
            raise EOFError
        if self.noreply:
            return
        if 'DELAY' in tricks:
            time.sleep(3)
        m = self.build(err)
        if 'GARBAGE' in tricks:
            m = bytes(i * 73 + 11 & 0xFF for i in range(40))
        if 'BADLEN' in tricks:
            b2 = bytearray(m)
            for i in range(33, len(b2)):
                b2[i] = 0xFF
            m = bytes(b2)
        if 'SHORT' in tricks:
            m = m[:34]
        self.out(m)

    def build(self, err=(0, 0), replies=None):
        d = self.head
        m = b'\xffSMB' + P('<BBBH', self.first, err[0], 0, err[1]) + bytes([0x80 | self.flags & 0x18 if self.dialect > 0 else 0x80]) \
            + P('<H', 1 if self.dialect > 0 else 0) + d[12:24] + P('<4H', self.tid, self.pid, self.uid, self.mid)
        rs = replies or self.replies
        for i, (cmd, w, b) in enumerate(rs):
            if w is None:               # (an error)
                w = b''
            elif cmd in ANDX:
                w = P('<BBH', 0xFF, 0, 0) + w
                if callable(b):         # (its data's place is in its words)
                    w, b = b(len(m) + 3 + len(w), w)
                if i + 1 < len(rs):
                    w = P('<BBH', rs[i + 1][0], 0, len(m) + 3 + len(w) + len(b)) + w[4:]
            elif callable(b):
                w, b = b(len(m) + 3 + len(w), w)
            m += bytes([len(w) // 2]) + w + P('<H', len(b) & 0xFFFF) + b
        return m

    def show(self, cmd, w, b):
        name = CMD.get(cmd, '%02x' % cmd)
        ws = [w[i:i + 2][::-1].hex() for i in range(0, len(w), 2)]
        if cmd in ANDX and len(ws) > 1:
            ws[1] = '....'
        if cmd == 0x73 and len(ws) == 10:
            ws[5] = ws[6] = '....'
        if cmd in (4, 0x03, 0x0F, 0xC2) and len(ws) > 1:    # (a time)
            ws[1:3] = ['t' if any(w[2:6]) else '0'] if ws[1:3] != ['ffff', 'ffff'] else ['-']
        if cmd in (0x0B, 0xC1, 0x1D, 0x1E, 0x2F) or cmd in (0x25, 0x32) and len(b) > 200:
            t = '%d bytes, sum %04x' % (len(b), sum(b) & 0xFFFF)
        else:
            t = ''.join(chr(c) if 32 <= c < 127 else '\\%02x' % c for c in b)
        return '%s [%s] "%s"' % (name, ' '.join(ws), t)

    def tree(self, disk=True):
        t = self.trees.get(self.tid)
        if not t:
            bad(2, 5)
        if disk and t not in ('DATA', 'RO', 'PW'):
            bad(1, 5)
        return t

    def write_ok(self):
        if self.tree() == 'RO':
            bad(1, 5)

    @staticmethod
    def names(b):
        """Buffers: 04h and a name, each"""
        out, i = [], 0
        while i < len(b) and b[i] == 4:
            e = b.index(0, i)
            out.append(b[i + 1:e].decode('latin-1'))
            i = e + 1
        return out

    def do_negprot(self, w, b):
        names = [x[1:].decode('latin-1') for x in b.split(b'\0') if x]
        k = min(int(opt['dialect']), len(names) - 1)
        self.dialect = k
        if k == 0:
            return P('<H', 0), b''
        sec = int(opt['sec'])
        t, dt = dostime(T0)
        key = b'12345678' if sec & 2 else b''
        self.key = key
        return P('<HHHHHHIHHhHH', k, sec, int(opt['maxbuf']), int(opt['mpx']), 1, int(opt['raw']), 0x1234,
                 t, dt, 0, len(key), 0), key + (b'WORKGROUP\0' if names[k] == 'DOS LANMAN2.1' else b'')

    def check(self, pw, want):
        if len(pw) == 24 and int(opt['sec']) & 2:
            from smbprobe import lm_answer
            return pw == lm_answer(want.encode(), self.key)
        return pw.rstrip(b'\0').decode('latin-1').upper().strip() == want

    def do_sesssetupX(self, w, b):
        n = U('<H', w, 14)[0]
        pw, rest = b[:n], b[n:].split(b'\0')
        self.user = rest[0].decode('latin-1')
        if int(opt['sec']) & 1 and self.user.upper() != 'GUEST' and not self.check(pw, 'USERPW'):
            bad(2, 2)
        self.nuid += 1
        self.uid = self.nuid if int(opt['sec']) & 1 else 1
        return P('<H', 0), b''

    def do_logoffX(self, w, b):
        return b'', b''

    def connect(self, path, pw, dev):
        share = path.split('\\')[-1].upper()
        kind = {'DATA': 'A:', 'RO': 'A:', 'PW': 'A:', 'LPT': 'LPT1:', 'IPC$': 'IPC'}.get(share)
        if not kind:
            bad(2, 6)
        if dev not in (kind, '?????'):
            bad(2, 7)
        if share == 'PW' and not int(opt['sec']) & 1 and not self.check(pw, 'SECRET'):
            bad(2, 2)
        self.ntid += 1
        self.trees[self.ntid] = share
        self.tid = self.ntid
        return kind

    def do_tcon(self, w, b):
        p, pw, dev = self.names(b)
        self.connect(p, pw.encode('latin-1'), dev)
        return P('<HH', int(opt['maxbuf']), self.tid), b''

    def do_tconX(self, w, b):
        n = U('<H', w, 6)[0]
        f = b[n:].split(b'\0')
        return b'', self.connect(f[0].decode('latin-1'), b[:n], f[1].decode('latin-1')).encode() + b'\0'

    def do_tdis(self, w, b):
        self.tree(False)
        for h in [h for h in self.files.values() if h.tid == self.tid]:
            self.drop(h)
        del self.trees[self.tid]

    def do_echo(self, w, b):
        return P('<H', 1), b

    def do_dskattr(self, w, b):
        self.tree()
        return P('<5H', 40000, 4, 512, 20000, 0), b''

    # files
    def ctl(self, name):
        if name == 'UNLOCK.TXT':
            root.kids['STALE.TXT'].locks.clear()
        elif name == 'LOCK.TXT':
            root.kids['STALE.TXT'].locks.append(((0, 0), 0, 10))
        elif name == 'STALE.TXT':
            n = root.kids['STALE.TXT']
            self.pend.append(lambda: threading.Thread(target=self.change, args=(n,), daemon=True).start())
        elif name in ('FULL', 'ROOM'):
            opt['full'] = '1' if name == 'FULL' else ''
        elif name == 'DROP':
            raise EOFError
        elif name in ('DROPNEXT', 'DELAY', 'GARBAGE', 'BADLEN', 'SHORT'):
            self.tricks.append(name)

    def nested(self, until):
        """Takes this client's next requests while one waits for its answer to a break"""
        keep = dict(self.__dict__)
        self.s.settimeout(5)
        try:
            while not until.is_set():
                self.request(self.packet())
        except socket.timeout:
            pass
        self.s.settimeout(None)
        for k in ('head', 'first', 'flags', 'flags2', 'tid', 'pid', 'uid', 'mid', 'replies', 'noreply', 'bat',
                  'chainfid', 'pend', 'tricks'):
            setattr(self, k, keep[k])

    @staticmethod
    def break_oplocks(node, me=None):
        for h in list(node.opens):
            if h.oplock:
                h.acked.clear()
                h.c.say('break fid %x' % h.fid)
                h.c.out(b'\xffSMB' + P('<BIBH12xHHHH', 0x24, 0, 0, 0, h.tid, 0xFFFF, 0, 0xFFFF)
                        + bytes([8]) + P('<BBHHBBIHH', 0xFF, 0, 0, h.fid, 2, 0, 0xFFFFFFFF, 0, 0) + b'\0\0')
                if h.c is me:
                    me.nested(h.acked)
                else:
                    lock.release()
                    h.acked.wait(5)
                    lock.acquire()
                h.oplock = 0

    def change(self, n):
        with lock:
            self.break_oplocks(n)
            for h in n.opens:
                h.c.say('before the change: %d bytes, sum %04x' % (len(n.data), sum(n.data) & 0xFFFF))
            n.data[0:12] = b'NEW contents'
            n.data += b'one more line\r\n'
            n.time += 60

    def opened(self, node, mode, oplock=0):
        for h in list(node.opens):      # sharing: DOS's
            if h.oplock:
                self.break_oplocks(node, self)
        acc, deny = mode & 7, mode >> 4 & 7
        for h in node.opens:
            a2, d2 = h.mode & 7, h.mode >> 4 & 7
            rd, wr = acc in (0, 2), acc in (1, 2)
            r2, w2 = a2 in (0, 2), a2 in (1, 2)
            if deny == 0 or d2 == 0:
                if (deny or d2) and (wr or w2) or (deny != d2 and h.pid != self.pid):
                    if not (deny == 0 and d2 == 0):
                        bad(1, 32)
                continue
            if d2 == 1 or d2 == 2 and wr or d2 == 3 and rd or deny == 1 or deny == 2 and w2 or deny == 3 and r2:
                bad(1, 32)
        self.nfid += 1
        h = Handle(self, node, self.nfid, mode, self.pid)
        h.tid = self.tid
        self.files[h.fid] = h
        if oplock and opt['oplock'] == '1' and not node.opens:
            h.oplock = 2 if oplock & 4 else 1
        node.opens.append(h)
        return h

    def drop(self, h):
        if h in h.node.opens:
            h.node.opens.remove(h)
        h.node.locks = [l for l in h.node.locks if l[0][0] is not h]
        h.acked.set()
        self.files.pop(h.fid, None)

    def h(self, w, i=0):
        f = U('<H', w, 2 * i)[0]
        if f not in self.files:
            bad(1, 6)
        return self.files[f]

    @staticmethod
    def attr_ok(n, a):
        if n.attr & 6 & ~a:
            bad(1, 2)

    def make(self, path, attr, new):
        self.write_ok()
        d, name = find(path, True)
        if not name or name in d.kids and d.kids[name].attr & 0x11:
            bad(1, 5)
        if name in d.kids:
            if new:
                bad(1, 80)
            n = d.kids[name]
            self.break_oplocks(n, self)
            del n.data[:]
        else:
            n = add(d, name, b'', attr & 0x27 | 0x20)
        return n

    def do_mkdir(self, w, b):
        self.write_ok()
        d, name = find(self.names(b)[0], True)
        if d.name == '_CTL':
            return self.ctl(name)
        if not name or name in d.kids:
            bad(1, 5)
        add(d, name)

    def do_rmdir(self, w, b):
        self.write_ok()
        d, name = find(self.names(b)[0], True)
        if name not in d.kids:
            bad(1, 3)
        if d.kids[name].kids is None or d.kids[name].kids:
            bad(1, 5)
        del d.kids[name]

    def do_open(self, w, b):
        mode, attr = U('<HH', w)
        n = find(self.names(b)[0])
        self.attr_ok(n, attr)
        if mode & 7:
            self.write_ok()
        if n.kids is not None or n.attr & 1 and mode & 7:
            bad(1, 5)
        h = self.opened(n, mode)
        return P('<HHIIH', h.fid, n.attr, n.time, len(n.data), mode & 7), b''

    def do_create(self, w, b, new=False):
        n = self.make(self.names(b)[0], U('<H', w)[0], new)
        return P('<H', self.opened(n, 2).fid), b''

    def do_mknew(self, w, b):
        return self.do_create(w, b, True)

    def do_openX(self, w, b):
        flags, mode, sa, attr, ct, fun, alloc = U('<HHHHIHI', w, 4)
        name = b.lstrip(b'\0').split(b'\0')[0].decode('latin-1')
        if self.tree(False) == 'LPT':
            h = self.opened(Node('JOB', 0x20, b''), 0x11)
            return P('<HHIIHHHHIH', h.fid, 0, T0, 0, 1, 1, 0, 2, 0, 0), b''
        if self.tree(False) == 'IPC$':
            if name.upper() not in ('\\PIPE\\ECHO', '\\PIPE\\MSG'):
                bad(1, 2)
            h = self.opened(Node('PIPE', 0, b''), 0x42)
            h.queue, h.state = [], 0x05FF if name.upper().endswith('MSG') else 0x00FF
            return P('<HHIIHHHHIH', h.fid, 0, 0, 0, 2, 2, h.state, 1, 0, 0), b''
        self.tree()
        if mode & 7:
            self.write_ok()
        d, last = find(name, True)
        act = 1
        if last in d.kids:
            n = d.kids[last]
            self.attr_ok(n, sa)
            if fun & 3 == 0:
                bad(1, 80)
            if n.kids is not None or n.attr & 1 and (mode & 7 or fun & 3 == 2):
                bad(1, 5)
            h = self.opened(n, mode, flags >> 1 & 3 and flags & 6)
            if fun & 3 == 2:
                del n.data[:]
                act = 3
        else:
            if not fun & 0x10:
                bad(1, 2)
            n = self.make(name, attr, True)
            h = self.opened(n, mode, flags & 6)
            act = 2
        if h.oplock:
            act |= 0x8000
        return P('<HHIIHHHHIH', h.fid, n.attr, n.time, len(n.data), mode & 7, 0, 0, act, 0, 0), b''

    def do_close(self, w, b):
        h = self.h(w)
        t = U('<I', w, 2)[0]
        if h.node.name == 'JOB':
            return self.do_splclose(w, b)
        if t not in (0, 0xFFFFFFFF):
            h.node.time = t
        self.drop(h)

    def do_flush(self, w, b):
        if U('<H', w)[0] != 0xFFFF:
            self.h(w)

    def do_exit(self, w, b):
        for h in [h for h in self.files.values() if h.pid == self.pid]:
            self.drop(h)

    def each(self, pat, attr):
        d, last = find(pat, True)
        if d.kids is None:
            bad(1, 3)
        return d, [n for n in d.kids.values() if match(last, n.name) and not n.attr & 0x16 & ~attr]

    def do_unlink(self, w, b):
        self.write_ok()
        d, l = self.each(self.names(b)[0], U('<H', w)[0] & ~0x10)
        if not l:
            bad(1, 2)
        for n in l:
            if n.attr & 1:
                bad(1, 5)
            if n.opens:
                self.break_oplocks(n, self)
            if n.opens:
                bad(1, 32)
            del d.kids[n.name]

    def do_rename(self, w, b):
        self.write_ok()
        a, c = self.names(b)
        d, l = self.each(a, U('<H', w)[0] | 0x10)
        d2, last = find(c, True)
        if not l:
            bad(1, 2)
        for n in l:
            new = last
            if '?' in last or '*' in last:
                ob, _, oe = n.name.partition('.')
                nb, _, ne = last.partition('.')
                f = lambda o, p, k: ''.join((o.ljust(k)[i] if q == '?' else q) for i, q in
                                            enumerate((p[:p.index('*')].ljust(k, '?') if '*' in p else p)[:k])).rstrip()
                new = f(ob, nb, 8) + ('.' + f(oe, ne, 3)).rstrip('.')
            if n.opens:
                self.break_oplocks(n, self)
            if n.opens:
                bad(1, 32)
            if new in d2.kids:
                bad(1, 5)
            del d.kids[n.name]
            n.name = new
            d2.kids[new] = n

    def do_getatr(self, w, b):
        n = find(self.names(b)[0])
        self.tree()
        return P('<HII10x', n.attr, n.time, len(n.data)), b''

    def do_setatr(self, w, b):
        self.write_ok()
        n = find(self.names(b)[0])
        a, t = U('<HI', w)
        if n.kids is not None and not a & 0x10 and a & 0xFFD8 or a & 0xFFC8:
            bad(1, 5)
        n.attr = a & 0x27 | n.attr & 0x10
        if t:
            n.time = t

    def do_chkpth(self, w, b):
        self.tree()
        try:
            n = find(self.names(b)[0])
        except Err:
            bad(1, 3)
        if n.kids is None:
            bad(1, 3)

    def do_read(self, w, b):
        h = self.h(w)
        f, n, off, _ = U('<HHIH', w)
        d = self.get(h, off, min(n, 2920 - 48))
        return P('<H8x', len(d)), b'\x01' + P('<H', len(d)) + d

    def get(self, h, off, n):
        if h.node.name == 'PIPE':       # what was written, turned round
            if not h.queue:
                bad(1, 232)
            m = h.queue.pop(0)
            if len(m) > n:
                h.queue.insert(0, m[n:])
                self.more = h.state & 0x100
            return m[:n]
        if h.mode & 7 == 1:
            bad(1, 5)
        if lockhit(h.node, (h, self.pid), off, n):
            bad(1, 33)
        return bytes(h.node.data[off:off + n])

    def put(self, h, off, data):
        if h.node.name == 'PIPE':
            if h.state & 0x100 or not h.queue:
                h.queue.append(bytes(data[::-1]))
            else:
                h.queue[-1] += bytes(data[::-1])
            return
        if h.mode & 7 == 0:
            bad(1, 5)
        if lockhit(h.node, (h, self.pid), off, len(data)):
            bad(1, 33)
        d = h.node.data
        if len(d) < off:
            d += bytes(off - len(d))
        d[off:off + len(data)] = data

    def do_write(self, w, b):
        h = self.h(w)
        f, n, off, _ = U('<HHIH', w)
        if n and opt.get('full'):
            return P('<H', 0), b''
        if n == 0:
            if h.mode & 7 == 0:
                bad(1, 5)
            del h.node.data[off:]
            h.node.data += bytes(off - len(h.node.data))
        else:
            self.put(h, off, b[3:3 + n])
        return P('<H', n), b''

    def do_readX(self, w, b):
        h = self.h(w, 2)
        off, n = U('<IH', w, 6)
        d = self.get(h, off, min(n, 2920 - 60))
        return P('<HHHH', 0xFFFF, 0, 0, len(d)) + bytes(12), lambda at, w: (w[:12] + P('<H', at) + w[14:], d)

    def do_writeX(self, w, b):
        h = self.h(w, 2)
        off = U('<I', w, 6)[0]
        n, do = U('<HH', w, 20)
        self.put(h, off, self.head[do:do + n])
        return P('<HHI', n, 0, 0), b''

    def do_lseek(self, w, b):
        h = self.h(w)
        f, how, off = U('<HHi', w)
        h.pos = max(0, off + (0, getattr(h, 'pos', 0), len(h.node.data))[how])
        return P('<I', h.pos), b''

    def do_lock(self, w, b):
        h = self.h(w)
        f, n, off = U('<HII', w)
        if any(off < x + l and x < off + n for o, x, l in h.node.locks):
            bad(1, 33)
        h.node.locks.append(((h, self.pid), off, n))

    def do_unlock(self, w, b):
        h = self.h(w)
        f, n, off = U('<HII', w)
        if ((h, self.pid), off, n) not in h.node.locks:
            bad(1, 158)
        h.node.locks.remove(((h, self.pid), off, n))

    def do_lockingX(self, w, b):
        h = self.h(w, 2)
        kind, _, tmo, nu, nl = U('<BBIHH', w, 6)
        r = [U('<HII', b, 10 * i) for i in range(nu + nl)]
        for pid, off, n in r[:nu]:
            if ((h, pid), off, n) not in h.node.locks:
                bad(1, 158)
            h.node.locks.remove(((h, pid), off, n))
        for pid, off, n in r[nu:]:
            if any(off < x + l and x < off + n for o, x, l in h.node.locks):
                bad(1, 33)
            h.node.locks.append(((h, pid), off, n))
        if kind & 2:
            h.acked.set()
            if not nu and not nl:
                self.noreply = True
        return b'', b''

    def do_readraw(self, w, b):
        self.noreply = True
        try:
            h = self.h(w)
            off, n = U('<IH', w, 2)
            d = self.get(h, off, n)
        except Err:
            d = b''
        self.pend.append(lambda: self.out(d))

    def do_writeraw(self, w, b):
        h = self.h(w)
        f, n, _, off, tmo, mode, _, dl, do = U('<HHHIIHIHH', w)
        full = opt.get('full')
        if not full:
            self.put(h, off, self.head[do:do + dl])
        keep = self.head, self.tid, self.uid, self.mid, self.pid, self.flags

        def rest(d):
            with lock:
                err = (0, 0)
                try:
                    if not full:
                        self.put(h, off + dl, d)
                except Err as e:
                    err = e.args
            self.say('raw data: %d bytes, sum %04x' % (len(d), sum(d) & 0xFFFF))
            if mode & 1:
                self.head, self.tid, self.uid, self.mid, self.pid, self.flags = keep
                self.first = 0x20
                self.out(self.build(err, [(0x20, P('<H', 0 if full else dl + len(d)), b'')]))
        if not int(opt['raw']) & 2:
            bad(2, 250)
        self.raw_to = rest
        return P('<H', 0xFFFF), b''

    def do_readmpx(self, w, b):
        h = self.h(w)
        off, n = U('<IH', w, 2)
        d = self.get(h, off, n)
        step = int(opt['maxbuf']) - 64
        self.noreply = True

        def go():
            for i in range(0, len(d) or 1, step):
                p = d[i:i + step]
                self.out(self.build((0, 0), [(0x1B, P('<IHHHHHH', off + i, len(d), 0, 0, 0, len(p), 51), p)]))
        self.pend.append(go)

    def do_search(self, w, b):
        n, attr = U('<HH', w)
        pat = self.names(b)[0]
        self.tree()
        i = b.index(0) + 1
        kl = U('<H', b, i + 1)[0]
        key = b[i + 3:i + 3 + kl]
        if kl == 0:
            self.nsearch += 1
            ident, at = self.nsearch, 0
            if attr == 8:
                l = [(0x28, 0, 0, 'W16DATA')]
            else:
                d, l = self.each(pat, attr)
                dots = [Node('.', 0x10), Node('..', 0x10)] if d is not root and attr & 0x10 else []
                last = pat.split('\\')[-1]
                l = [(x.attr, x.time, len(x.data), x.name) for x in [y for y in dots if match(last, y.name)] + l]
            self.searches[ident] = l
        else:
            if kl != 21:
                bad(1, 18)
            ident, at = U('<HH', key, 13)
        l = self.searches.get(ident) or bad(1, 18)
        out = b''
        got = l[at:at + min(n, (int(opt['maxbuf']) - 40) // 43)]
        if not got:
            bad(1, 18)
        base = pat.split('\\')[-1][:8].partition('.')[0].ljust(11).encode('latin-1')
        for k, (a, t, size, name) in enumerate(got):
            tt, dd = dostime(t) if t else (0, 0)
            out += b'\x01' + base[:11] + b'\0' + P('<HH', ident, at + k + 1) + b'\0\0\0\0' + bytes([a]) \
                + P('<HHI', tt, dd, size) + name.encode('latin-1').ljust(13, b'\0')
        return P('<H', len(got)), b'\x05' + P('<H', len(out)) + out

    # a printer
    def do_splopen(self, w, b):
        if self.tree(False) != 'LPT':
            bad(1, 5)
        h = self.opened(Node('JOB', 0x20, b''), 0x11)
        return P('<H', h.fid), b''

    def do_splwr(self, w, b):
        h = self.h(w)
        h.node.data += b[3:]

    def do_splclose(self, w, b):
        h = self.h(w)
        self.say('printed: %d bytes, sum %04x' % (len(h.node.data), sum(h.node.data) & 0xFFFF))
        self.drop(h)

    def do_ioctl(self, w, b):               # DosPrintJobGetId
        h = self.h(w)
        d = P('<H', 7) + opt['name'].encode().ljust(16, b'\0') + b'LPT'.ljust(14, b'\0')
        return P('<HHHHHHHH', 0, len(d), 0, 0, 0, len(d), 0, 0), lambda at, w: \
            (w[:12] + P('<H', at) + w[14:], d)

    # remote administration
    def do_trans(self, w, b):
        tp, td, mp, md = U('<4H', w)
        pc, po, dc, do = U('<4H', w, 18)
        par, dat = self.head[po:po + pc], self.head[do:do + dc]
        name = b.split(b'\0')[0].decode('latin-1').upper()
        ns = w[26]
        st = U('<%dH' % ns, w, 28)
        if name == '\\PIPE\\LANMAN':
            r, d = self.rap(par, dat, md)
        elif ns >= 2:
            r, d = self.pipe(st, name, par, dat, md)
        else:
            bad(1, 2)
        if self.noreply:
            return
        return P('<10H', len(r), len(d), 0, len(r), 0, 0, len(d), 0, 0, 0), lambda at, w: \
            (w[:8] + P('<H', at) + w[10:14] + P('<H', at + len(r)) + w[16:], r + d)

    def pipe(self, st, name, par, dat, md):
        if st[0] in (0x53, 0x54):       # WaitNmPipe, CallNmPipe
            if name not in ('\\PIPE\\ECHO', '\\PIPE\\MSG'):
                bad(1, 2)
            return b'', dat[::-1][:md] if st[0] == 0x54 else b''
        h = self.files.get(st[1])
        if not h:
            bad(1, 6)
        if st[0] == 0x01:
            h.state = h.state & 0xFF | U('<H', par)[0]
            return b'', b''
        if st[0] == 0x21:
            return P('<H', h.state), b''
        if st[0] == 0x22:
            return b'', P('<HHBBB', 1024, 1024, 255, 1, 11) + b'\\PIPE\\ECHO\0'
        if st[0] == 0x23:
            m = h.queue[0] if h.queue else b''
            return P('<HHH', sum(map(len, h.queue)), len(m), 3), m[:md]
        if st[0] == 0x26:
            return b'', dat[::-1][:md]
        bad(1, 1)

    def rap(self, par, dat, md):
        api = U('<H', par)[0]
        f = par[2:].split(b'\0', 2)
        args = f[2]
        self.say('rap %d %s %s %s%s' % (api, f[0].decode(), f[1].decode(), args.hex(),
                                        ' data ' + dat.hex() if dat else ''))
        conv = 0x100
        heap = b''

        def z(s, base):
            nonlocal heap
            heap += s.encode() + b'\0'
            return base + len(heap) - len(s) - 1 + conv
        if api == 0:                    # NetShareEnum
            lv, size = U('<HH', args)
            sh = [('DATA', 0, 'the files'), ('RO', 0, 'to read'), ('PW', 0, 'a password'), ('LPT', 1, 'a printer'), ('IPC$', 3, '')]
            if lv == 0:
                d = b''.join(n.encode().ljust(13, b'\0') for n, *_ in sh)
            else:
                d = b''.join(n.encode().ljust(14, b'\0') + P('<HI', t, z(c, 20 * len(sh))) for n, t, c in sh) + heap
            if len(d) > size:
                return P('<HHHH', 234, conv, 0, len(sh)), b''
            return P('<HHHH', 0, conv, len(sh), len(sh)), d
        if api in (104, 13):            # NetServerEnum2, NetServerGetInfo
            lv, size = U('<HH', args)
            sv = [(opt['name'], 0x3, 'the test server'), ('OTHER', 0x3, 'another')][:1 if api == 13 else 2]
            if lv == 0:
                d = b''.join(n.encode().ljust(16, b'\0') for n, *_ in sv)
            else:
                d = b''.join(n.encode().ljust(16, b'\0') + P('<BBII', 3, 11, t, z(c, 26 * len(sv))) for n, t, c in sv) + heap
            return (P('<HHHH', 0, conv, len(sv), len(sv)) if api == 104 else P('<HHH', 0, conv, len(d))), d
        if api == 91:                   # NetRemoteTOD
            return P('<HH', 0, 0), P('<IIBBBBhHBBHB', T0, 0, 0, 0, 0, 0, 0, 310, 16, 6, 1994, 4)
        if api == 132:                  # NetWkstaUserLogon: who has this session?
            who = args[2 if f[0][:1] == b'O' else 4:][:21].split(b'\0')[0].decode().upper()
            if who != self.user.upper():
                return P('<HHH', 5, conv, 0), b''
            d = P('<H21sxHIHHIIIIIII', 0, who.encode(), 1, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0)
            d += P('<IIII', z(opt['name'], 78), z('W16DOM', 78), z('', 78), 0)
            return P('<HHH', 0, conv, len(d) + len(heap)), d + heap
        if api == 133:                  # NetWkstaUserLogoff
            return P('<HHH', 0, conv, 8), P('<HIH', 0, 60, 1)
        if api == 119:                  # NetGetDCName
            return P('<HH', 0, conv), b'\\\\' + opt['name'].encode().ljust(16, b'\0')
        if api == 115:                  # NetUserPasswordSet
            who, rest = args.split(b'\0', 1)
            ok = self.check(rest[:16].split(b'\0')[0], 'USERPW')
            return P('<HH', 0 if ok else 86, conv), b''
        if api == 56:                   # NetUserGetInfo
            who, rest = args.split(b'\0', 1)
            lv = U('<H', rest)[0]
            if who.decode().upper() != self.user.upper():
                return P('<HHH', 2221, conv, 0), b''
            if lv != 11:
                return P('<HHH', 124, conv, 0), b''
            e = z('', 103)
            d = P('<21sxIII', who, e, e, e) + P('<HII', 1, 0, 0) + P('<II', z('\\\\' + opt['name'] + '\\DATA\\SUB', 103), e)
            d += P('<IIHHIHIIH21sH', 0, 0, 0, 7, z('\\\\*', 103), 0, e, 0xFFFFFFFF, 168, b'\xFF' * 21, 0)
            return P('<HHH', 0, conv, len(d) + len(heap)), d + heap
        if api == 3:                    # NetShareAdd: taken, nothing done
            return P('<HH', 0, 0), b''
        if api == 1000:                 # none of LAN Manager's: an answer of each kind (WgihrL)
            return P('<HHBIH', 0, conv, 0x41, 0x11223344, 0x5566), b'answer\0'
        if api == 1001:                 # auxiliary structures: two of W after each of the one B13N
            d = b'FIRST'.ljust(13, b'\0') + P('<H', 2) + P('<HH', 0x1111, 0x2222)
            return P('<HHH', 0, conv, len(d)), d
        return P('<HH', 50, 0), b''


def main():
    global log
    port, log = int(sys.argv[1]), open(sys.argv[2], 'a')
    for a in sys.argv[3:]:
        k, _, v = a.partition('=')
        opt[k] = v
    fill()
    l = socket.socket()
    l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    l.bind(('127.0.0.1', port))
    l.listen(16)
    while True:
        s, _ = l.accept()
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        Conn(s).start()


main()
