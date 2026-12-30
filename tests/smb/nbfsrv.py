#!/usr/bin/env python3
"""nbfsrv.py GROUP:PORT SMBPORT LOG [NAME...]: a computer on the private
network of lan.py that is only NetBEUI: it has the names NAME<20> (W16HOST)
and hands each session on to smbsrv.py at 127.0.0.1:SMBPORT. So a client that
knows nothing but NetBEUI (DOS) gets what that server can do. It keeps WORKGROUP's
list of computers, too.

NetBIOS frames over 802.2 as in IBM's LAN Technical Reference (IEEE 802.2,
connection-oriented, modulo 128): a link for each station, its sessions on
it. LOG: what comes and goes, a line each. For tests; it trusts everybody."""
import os
import socket
import struct
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netsniff                                             # noqa: E402

MAC = bytes.fromhex('525400160099')
ALL = bytes.fromhex('030000000001')
DOMAIN = 'W16DOM'                       # it checks the logons of this domain
MOST = 1400                             # data in one frame
WINDOW = 1                              # one frame, then its acknowledgement: a guest that gets little time loses more


def name16(n, last=0x20):
    return n.encode().ljust(15) + bytes([last])


class Session:
    def __init__(self, link, theirs, port, who):
        self.link, self.theirs, self.mine, self.up = link, theirs, link.new_number(), False
        self.tcp = socket.create_connection(('127.0.0.1', port))
        self.tcp.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        enc = lambda n: b' ' + bytes(x for c in n for x in (65 + (c >> 4), 65 + (c & 15))) + b'\0'  # noqa: E731
        body = enc(name16(link.host.names[0])) + enc(who)
        self.tcp.sendall(struct.pack('>BBH', 0x81, 0, len(body)) + body)
        self.got, self.acked, self.parts = 0, threading.Event(), b''
        threading.Thread(target=self.from_server, daemon=True).start()

    def exact(self, n):
        b = b''
        while len(b) < n:
            c = self.tcp.recv(n - len(b))
            if not c:
                raise EOFError
            b += c
        return b

    def from_server(self):
        try:
            while True:
                t, f, n = struct.unpack('>BBH', self.exact(4))
                d = self.exact(n | (f & 1) << 16)
                if t == 0:
                    self.link.host.later(self.send, d)
        except (EOFError, OSError):
            self.link.host.later(self.end)

    def send(self, d):
        """A message, in as many frames as it takes"""
        while len(d) > MOST:
            self.link.frame(0x15, self, d[:MOST])
            d = d[MOST:]
        self.link.frame(0x16, self, d)

    def end(self, tell=True):
        if self.mine in self.link.sessions:
            self.link.host.say('session %d ended%s' % (self.mine, ' by the server' if tell else ''))
            if tell:
                self.link.frame(0x18, self, b'', data2=0)
            del self.link.sessions[self.mine]
        try:
            self.tcp.shutdown(socket.SHUT_RDWR)     # (the thread that reads it keeps it open else)
        except OSError:
            pass
        self.tcp.close()


class Link:
    """One station's link: numbered frames both ways"""
    def __init__(self, host, mac):
        self.last = 0
        self.host, self.mac, self.sessions = host, mac, {}
        self.reset()

    def reset(self):
        self.vs = self.vr = self.va = 0         # sent, received, acknowledged
        self.out, self.waiting, self.told = [], [], 0

    def new_number(self):
        while True:                     # (as late as possible again: a goodbye may still be on its way)
            self.last = self.last % 200 + 1
            if self.last not in self.sessions:
                return self.last

    def raw(self, llc):
        self.host.net.send(self.mac + MAC + struct.pack('>H', len(llc)) + llc)

    def frame(self, cmd, s, data, data1=0, data2=0, xmit=0, resp=0):
        self.waiting.append(struct.pack('<HHBBHHHBB', 14, 0xEFFF, cmd, data1, data2, xmit, resp, s.theirs, s.mine) + data)
        self.go()

    def go(self):
        while self.waiting and len(self.out) < WINDOW:
            d = self.waiting.pop(0)
            self.out.append((self.vs, d, time.time()))
            self.raw(bytes([0xF0, 0xF0, self.vs << 1, self.vr << 1]) + d)
            self.told = self.vr
            self.vs = self.vs + 1 & 127

    def take_ack(self, nr):
        while self.out and (nr - self.out[0][0] - 1 & 127) < WINDOW + 1 and self.out[0][0] != nr:
            self.out.pop(0)
        self.go()

    def again(self):
        for n, d, _ in self.out:
            self.raw(bytes([0xF0, 0xF0, n << 1, self.vr << 1]) + d)
        self.out = [(n, d, time.time()) for n, d, _ in self.out]

    def tick(self):
        if self.out and time.time() - self.out[0][2] > 0.6:
            self.host.say('nothing acknowledged: sent again')
            self.again()

    def numbered(self, llc):
        """What comes on the link"""
        ssap, ctl = llc[1], llc[2]
        if ctl & 3 == 3:                # SABME, DISC, UA...
            pf = ctl & 0x10
            if ctl & 0xEF == 0x6F:
                self.reset()
                self.raw(bytes([0xF0, 0xF1, 0x63 | pf]))
            elif ctl & 0xEF == 0x43:
                self.raw(bytes([0xF0, 0xF1, 0x63 | pf]))
                for s in list(self.sessions.values()):
                    s.end(False)
            return
        nr, pf = llc[3] >> 1, llc[3] & 1
        if ctl & 1:                     # RR, RNR, REJ
            self.take_ack(nr)
            if ctl == 9:
                self.again()
            if pf and not ssap & 1:
                self.raw(bytes([0xF0, 0xF1, 0x01, self.vr << 1 | 1]))
            return
        self.take_ack(nr)
        if ctl >> 1 != self.vr:
            self.raw(bytes([0xF0, 0xF1, 0x09 if (self.vr - (ctl >> 1) & 127) > 64 else 0x01, self.vr << 1 | pf]))
            return
        self.vr = self.vr + 1 & 127
        if pf:
            self.raw(bytes([0xF0, 0xF1, 0x01, self.vr << 1 | 1]))
            self.told = self.vr
        self.content(llc[4:])
        if self.told != self.vr:        # (no frame of ours has said it)
            self.raw(bytes([0xF0, 0xF1, 0x01, self.vr << 1]))
            self.told = self.vr

    def content(self, d):
        n, _, cmd, d1, d2, xmit, resp, to, frm = struct.unpack_from('<HHBBHHHBB', d)
        s, data = self.sessions.get(to), d[n:]
        if cmd == 0x1F or not s:
            return
        if cmd == 0x19:                 # begun
            s.up = True
            self.host.say('session %d>%d with %s, flags %02x, frames of %d' % (frm, to, self.mac.hex(), d1, d2))
            self.frame(0x17, s, b'', data1=0x01, data2=MOST + 14, xmit=resp)
        elif cmd in (0x15, 0x16):
            s.parts += data
            if cmd == 0x16:
                m, s.parts = s.parts, b''
                if not d1 & 0x04 or d1 & 0x08:          # (an answer may carry it: here none does)
                    pass
                self.frame(0x14, s, b'', xmit=resp)
                try:
                    s.tcp.sendall(struct.pack('>BBH', 0, len(m) >> 16, len(m) & 0xFFFF) + m)
                except OSError:
                    s.end()
        elif cmd == 0x18:
            s.end(False)


class Slow:
    """The wire at the pace of a real one, 10 megabits: a frame takes its time, and
    nothing answers before it is over. An emulated card whose driver is still busy
    with a frame it has sent may miss the interrupt for the answer, and then it never hears
    anything again (Microsoft's NE2000.DOS)."""
    def __init__(self, net):
        self.net, self.free = net, 0

    def busy(self, f):
        self.free = max(self.free, time.time()) + len(f) * 0.8e-6 + 0.001

    def recv(self, timeout):
        f = self.net.recv(timeout)
        if f and f[6:12] != MAC:
            self.busy(f)
        return f

    def send(self, f):
        d = self.free - time.time()
        if d > 0:
            time.sleep(d)
        self.net.send(f)
        self.busy(f)


class Host:
    def __init__(self, net, port, log, names):
        self.net, self.port, self.log, self.names = net, port, log, names
        self.links, self.todo, self.lock = {}, [], threading.Lock()

    def say(self, *a):
        print(*a, file=self.log, flush=True)

    def later(self, *a):
        with self.lock:
            self.todo.append(a)

    def link(self, mac):
        return self.links.setdefault(mac, Link(self, mac))

    def ui(self, mac, cmd, dest, src, data=b'', data1=0, data2=0, xmit=0, resp=0):
        llc = b'\xF0\xF0\x03' + struct.pack('<HHBBHHH', 44, 0xEFFF, cmd, data1, data2, xmit, resp) + dest + src + data
        self.net.send(mac + MAC + struct.pack('>H', len(llc)) + llc)

    def unnumbered(self, mac, d):
        n, delim, cmd, d1, d2, xmit, resp = struct.unpack_from('<HHBBHHH', d)
        dest, src = d[12:28], d[28:44]
        if delim == 0xEFFF and cmd == 0x01 and any(src in (name16(x), name16(x, 0)) for x in self.names):       # somebody wants our name
            self.ui(mac, 0x0D, src, src, xmit=resp)
            return
        if delim != 0xEFFF or not (any(dest == name16(x) for x in self.names) or dest == name16('WORKGROUP', 0x1D) or
                                   dest[:15] == name16(DOMAIN)[:15] and dest[15] in (0, 0x1B, 0x1C)):
            return
        if cmd == 0x0A:                 # where is that name? And, with a number: a session with it
            l, number = self.link(mac), d2 & 0xFF
            if number:
                for s in list(l.sessions.values()):
                    if s.theirs == number and not s.up:
                        break
                else:
                    try:
                        s = Session(l, number, self.port, src)
                    except OSError:
                        return
                    l.sessions[s.mine] = s
                self.say('%s calls %s' % (netsniff.nm(src), netsniff.nm(dest)))
            self.ui(mac, 0x0E, src, dest, data2=s.mine if number else 0, xmit=resp, resp=s.mine if number else 0)
        elif cmd in (0x08, 0x09):
            self.mail(mac, src, dest, d[44:])
        elif cmd == 0x03:               # its state
            names = [name16(x) for x in self.names] + [name16(x, 0) for x in self.names]
            st = MAC + b'\2\0\xFF\x22' + bytes(48) + struct.pack('<H', len(names)) + b''.join(x + bytes([i + 2, 4]) for i, x in enumerate(names))
            self.ui(mac, 0x0F, src, dest, st, data1=1, data2=len(st), xmit=resp)

    def mail(self, mac, src, dest, d):
        """A message for a mailslot: \\NET\\NETLOGON's questions are answered (the first word: 7 which
        computer is the domain's first, 0 a logon of LAN Manager's)"""
        self.say('mail %s to %s: %s' % (netsniff.nm(src), netsniff.nm(dest), d.hex()))
        if d[:5] != b'\xFFSMB\x25':
            return
        n, at = struct.unpack_from('<HH', d, 33 + 22)
        q = d[at:at + n]
        name = d[33 + d[32] * 2 + 2:].split(b'\0')[0].upper()
        if name != b'\\MAILSLOT\\NET\\NETLOGON' or len(q) < 4:
            return
        t = q[2:].split(b'\0')
        if q[0] == 7:
            to, answer = t[1], b'\x0C\0' + self.names[0].encode() + b'\0\xFF\xFF'
        elif q[0] == 0:
            to, answer = t[2], b'\6\0\\\\' + self.names[0].encode() + b'\0\xFF\xFF'
        else:
            return
        b = to + b'\0'
        at = 32 + 1 + 17 * 2 + 2 + len(b)
        smb = b'\xFFSMB\x25' + bytes(27) + struct.pack('<B14H3H', 17, 0, len(answer), 0, 0, 0, 0, 0, 0, 0, 0, at, len(answer), at, 3, 1, 1, 2)
        smb += struct.pack('<H', len(b) + len(answer)) + b + answer
        self.ui(mac, 0x08, src[:15] + b'\0', name16(self.names[0], 0), smb)

    def run(self):
        self.say('here: %s' % ' '.join(self.names))
        while True:
            f = self.net.recv(0.02)
            with self.lock:
                todo, self.todo = self.todo, []
            for a in todo:
                a[0](*a[1:])
            for l in list(self.links.values()):
                l.tick()
            if not f or f[6:12] == MAC or f[:6] not in (MAC, ALL):
                continue
            n = struct.unpack_from('>H', f, 12)[0]
            llc = f[14:14 + n]
            if n > 1500 or len(llc) < 3 or llc[0] != 0xF0:
                continue
            if llc[2] & 0xEF == 3:
                if len(llc) >= 47:
                    self.unnumbered(f[6:12], llc[3:])
            elif f[:6] == MAC:
                self.link(f[6:12]).numbered(llc)


def main():
    g, p = sys.argv[1].split(':')
    Host(Slow(netsniff.Net(g, int(p))), int(sys.argv[2]), open(sys.argv[3], 'a'), [x.upper() for x in sys.argv[4:]] or ['W16HOST']).run()


main()
