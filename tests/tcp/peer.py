#!/usr/bin/env python3
"""peer.py PORT GUESTPORT LOG SCRIPT: a scripted computer on QEMU's network,
for w16's and Microsoft's TCP/IP (tests/tcp/wire.sh). It speaks raw Ethernet
over UDP (QEMU's -netdev dgram): answers ARP, DHCP and PING as 10.9.0.1, gives the
guest 10.9.0.2, and does with TCP segments exactly what SCRIPT says; it has
no TCP of its own. What the guest sent goes to LOG, with relative sequence
numbers and the time since the last line, rounded, so that two runs compare.

SCRIPT, one step a line (from 10.9.0.1's port P; a connection is named by it):
  P expect FLAGS [WITHIN]   wait for a segment with these flags (S A F R P U,
                            exact but for P) that is not a repeat; WITHIN s
  P data N [WITHIN]         collect until N more bytes of data in order came
  P send FLAGS [N] [seq=D] [ack=D] [win=W] [urg=U] [mss=M] [port=Q] [keep=1]
                            a segment, N bytes of data; D: off from what is due;
                            keep: the same bytes come again
  P ackall on|off           acknowledge data by itself, or not
  P skip N                  N bytes sent out of turn are done with
  P again                   forget the guest's numbers: a new connection
  udp wait PORT S           until the guest sends a datagram, S s at most
  P win W                   the window told from now on
  P open Q                  connect to the guest's port Q (SYN, awaits SYN+ACK)
  quiet S                   for S seconds, log everything that comes
  icmp TYPE CODE P [MTU]    an ICMP error about the last segment of P
  udp P Q N                 N bytes from P to the guest's Q
  ip on                     log ARP, DHCP, IGMP and IP's own fields too
  arp answer ADDR,...|none  whose ARP requests are answered (10.9.0.1)
  arp ask [FROM TELLER]     ask who has the guest's address; or say, unasked,
                            that FROM's card is ours
  arp claim                 say that the guest's address is ours
  ping N [frag=F] [order=012..] [drop=K] [over=B] [df=1] [dst=ADDR]
                            an echo request of N bytes, in fragments of F
                            bytes in that order, the K-th left out, each B
                            bytes longer than its place
  icmpraw TYPE CODE N       an ICMP message, N bytes 0
  way ADDR ROUTER...        ADDR answers echoes, behind these routers; ROUTER/T.C
                            sends that ICMP message and not 11.0, * nothing
  proto P N                 a datagram of a protocol P, N bytes
  badip N                   an echo request whose IP header sum is wrong
  redirect ADDR GATEWAY     ICMP's: for ADDR go to GATEWAY
  dhcp KEY=VALUE...         how DHCP is answered from now on, its messages logged:
                            silent=N not at all N times, nak=N refused N times,
                            lease=S, rapid=1 at once (RFC 4039), opts=HEX
                            more options, over=HEX some in the sname field
  dhcp wait NAME S          until a discover, request or release comes
  dns NAME TYPE ANSWER...   what its DNS says of a name from now on: TYPE A
                            with addresses, CNAME (a name, then its
                            addresses), PTR a name, NX, FAIL, NONE (exists,
                            no address), LATE (nothing the first time),
                            CUT (all of it by TCP only: which it has not)
  nbt on                    log NetBIOS over TCP/IP: names (UDP 137), datagrams
                            (138), sessions (TCP 139)
  ns NAME<20> ANSWER        what it says when asked for a name, or told of one:
                            ADDR[,ADDR...] [group] [ttl=S], neg, conflict (when
                            the guest registers it), wack=S, ok (as a WINS)
  ns ask NAME<20> [status] [all] [from=P]      ask the guest
  ns reg|over|release NAME<20> [group] [all] [addr=A]   tell the guest
  dg FROM<00> TO<20> N [all] [group] [from=ADDR]        a datagram of N bytes
  P nbss call CALLED CALLING | msg N [part=K] | keep | pos | neg CODE |
         retarget ADDR PORT | raw HEX          on a session of port P's
                            (part: only the first K bytes; rest: the others)
  note TEXT
"""
import select, socket, struct, sys, time

ME, YOU = bytes([10, 9, 0, 1]), bytes([10, 9, 0, 2])
MYMAC = b'\x02\x16\x16\x00\x00\x01'
F = {'F': 1, 'S': 2, 'R': 4, 'P': 8, 'A': 16, 'U': 32}


def cksum(b):
    if len(b) & 1:
        b += b'\0'
    s = sum(struct.unpack('!%dH' % (len(b) // 2), b))
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    return ~s & 0xFFFF


def names(f):
    return ''.join(c for c in 'SFRPUA' if f & F[c]) or '-'


def frag_of(b):
    """Where in its datagram a packet's data belongs."""
    return struct.unpack('!H', b[6:8])[0] & 0x1FFF


def pat(i):
    return (i ^ i >> 8 ^ i >> 13) & 255


def nbenc(n):
    """NAME<20> as NetBIOS over TCP/IP writes it."""
    kind = 0
    if n.endswith('>'):
        n, k = n[:-1].rsplit('<', 1)
        kind = int(k, 16)
    b = n.encode().ljust(15, b' ')[:15] + bytes([kind])
    if n == '*':
        b = b'*' + bytes(15)
    return b'\x20' + b''.join(bytes([65 + (c >> 4), 65 + (c & 15)]) for c in b) + b'\0'


def nbdec(b, i):
    """The name at b[i:] as NAME<20>, with its scope, and where it ends."""
    if b[i] & 0xC0:
        return '(as asked)', i + 2
    raw = b[i + 1:i + 1 + b[i]]
    i += 1 + b[i]
    try:
        n = bytes((raw[k] - 65) << 4 | raw[k + 1] - 65 for k in range(0, 32, 2))
        t = '%s<%02x>' % (''.join(chr(c) if 32 < c < 127 else '.' for c in n[:15].rstrip(b' \0')), n[15])
    except (ValueError, IndexError):
        t = 'BAD ' + raw.hex()
    while i < len(b) and b[i]:
        t += '.' + b[i + 1:i + 1 + b[i]].decode('latin1')
        i += 1 + b[i]
    return t, i + 1


class Conn:
    def __init__(self, port):
        self.port, self.guest = port, None
        self.iss, self.nxt = 1000000 * (port % 100 + 1), None       # ours
        self.irs, self.rcv = None, None                             # theirs
        self.win, self.ackall, self.sent, self.last, self.max = 8192, True, 0, None, None
        self.queue = []
        self.nb, self.stream, self.rest = False, b'', b''


class Peer:
    def __init__(self, port, guest, log):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(('127.0.0.1', port))
        self.to = ('127.0.0.1', guest)
        self.mac, self.conns, self.ipid = b'\xff' * 6, {}, 1
        self.log, self.t = open(log, 'w'), time.time()
        self.logging, self.full, self.own, self.pid = True, False, {ME}, 0
        self.dh, self.asked = {}, ''
        self.zone, self.ways = {}, {}
        self.nbt, self.nbnames, self.nbid = False, {}, None

    def out(self, s, timed=False):
        now = time.time()
        if timed:
            d = now - self.t
            # (100 ms ticks: near ones are one thing)
            s = '%5s %s' % ('+%.1f' % (round(d * 2) / 2) if d >= 0.45 else '+.2' if d >= 0.09 else '', s)
        self.t = now
        self.log.write(s + '\n')
        self.log.flush()

    def ether(self, kind, body, mac=None):
        p = (mac or self.mac) + MYMAC + struct.pack('!H', kind) + body
        self.s.sendto(p.ljust(60, b'\0'), self.to)

    def ip(self, proto, body, dst=YOU, src=ME):
        self.ipid += 1
        h = struct.pack('!BBHHHBBH4s4s', 0x45, 0, 20 + len(body), self.ipid & 0xFFFF, 0, 64, proto, 0, src, dst)
        h = h[:10] + struct.pack('!H', cksum(h)) + h[12:]
        self.ether(0x800, h + body, b'\xff' * 6 if dst == b'\xff' * 4 else None)

    def udp(self, sport, dport, data, dst=YOU):
        u = struct.pack('!HHHH', sport, dport, 8 + len(data), 0) + data
        c = cksum(ME + dst + struct.pack('!HH', 17, len(u)) + u) or 0xFFFF
        self.ip(17, u[:6] + struct.pack('!H', c) + u[8:], dst)

    def tcp(self, c, flags, data=b'', seq=0, ack=0, win=None, urg=0, mss=None):
        opt = struct.pack('!BBH', 2, 4, mss) if mss else b''
        sq = (c.nxt if c.nxt is not None else c.iss) + seq & 0xFFFFFFFF
        ak = (c.rcv or 0) + ack & 0xFFFFFFFF if flags & 16 else 0
        t = struct.pack('!HHIIBBHHH', c.port, c.guest, sq, ak, (5 + len(opt) // 4) << 4, flags,
                        c.win if win is None else win, 0, urg) + opt + data
        s = cksum(ME + YOU + struct.pack('!HH', 6, len(t)) + t)
        self.ip(6, t[:16] + struct.pack('!H', s) + t[18:])

    def dhcp(self, b, mac, src, dst):
        """A DHCP client's message; the answer as "dhcp KEY=VALUE" says."""
        o, i = [], 240
        while i < len(b) and b[i] != 255:
            if b[i] == 0:
                i += 1
                continue
            o.append((b[i], b[i + 2:i + 2 + b[i + 1]]))
            i += 2 + b[i + 1]
        kind, a = (dict(o).get(53) or b'\0')[0], self.dh
        name = {1: 'discover', 3: 'request', 4: 'decline', 7: 'release', 8: 'inform'}.get(kind, str(kind))
        if a:
            self.out('dhcp %s to %s from %s flags=%04x opts %s' % (name, 'all' if dst == b'\xff' * 4 else 'us', '.'.join(map(str, b[12:16])),
                     struct.unpack('!H', b[10:12])[0], ' '.join('%d%s' % (t, '=' + v.hex() if t in (50, 54, 57) else '') for t, v in o)), True)
        self.asked = name
        if kind not in (1, 3):
            return
        if a.get('silent', 0) > 0:
            a['silent'] -= 1
            return
        to = 5 if kind == 3 or a.get('rapid') and 80 in dict(o) else 2
        if kind == 3 and a.get('nak', 0) > 0:
            a['nak'] -= 1
            to = 6
        extra, sname, over = a.get('opts', b''), bytes(64), b''
        if a.get('over'):                       # (the last ones in the server name's field)
            sname, over = (a['over'] + b'\xff').ljust(64, b'\0'), b'\x34\x01\x02'
        r = struct.pack('!BBBB', 2, 1, 6, 0) + b[4:8] + b'\0\0\x80\0' + b'\0' * 4 + (YOU if to != 6 else b'\0' * 4) + ME + b'\0' * 4 + b[28:44] + sname + b'\0' * 128
        r += b'\x63\x82\x53\x63' + bytes([53, 1, to, 54, 4]) + ME
        if to != 6:
            r += b'\x33\x04' + struct.pack('!I', a.get('lease', 86400)) + b'\x01\x04\xff\xff\xff\0' + (b'\x03\x04' + ME if not a.get('opts') else b'') + over + extra
            if to == 5 and kind == 1:
                r += b'\x50\0'
        self.udp(67, 68, (r + b'\xff').ljust(300, b'\0'), b'\xff' * 4)

    def dns(self, d):
        """A question to its DNS, port 53."""
        q, i, name = d[8:], 12, []
        while q[i]:
            name.append(q[i + 1:i + 1 + q[i]].decode('latin1'))
            i += 1 + q[i]
        n, (kind, cl) = '.'.join(name), struct.unpack('!HH', q[i + 1:i + 5])
        z = self.zone.get(n.lower())
        self.out('dns %s type %d class %d flags %s' % (n, kind, cl, q[2:4].hex()), True)
        enc = lambda s: b''.join(bytes([len(x)]) + x.encode() for x in s.split('.')) + b'\0'
        ans, code, flags = [], 0, 0x8580
        ip = lambda x: bytes(map(int, x.split('.')))
        if not z or z[0] == 'NX':
            code = 3
        elif z[0] == 'FAIL':
            code = 2
        elif z[0] == 'LATE':
            z[0] = 'A'
            return
        elif z[0] == 'PTR':
            ans = [(b'\xc0\x0c', 12, enc(x)) for x in z[1:]]
        elif z[0] == 'CNAME':
            ans = [(b'\xc0\x0c', 5, enc(z[1]))] + [(enc(z[1]), 1, ip(x)) for x in z[2:]]
        elif z[0] in ('A', 'CUT'):
            ans = [(b'\xc0\x0c', 1, ip(x)) for x in z[1:]]
            flags |= 0x200 if z[0] == 'CUT' else 0
        r = q[:2] + struct.pack('!HHHHH', flags | code, 1, len(ans), 0, 0) + q[12:i + 5]
        for o, t, x in ans:
            r += o + struct.pack('!HHIH', t, 1, 3600, len(x)) + x
        self.udp(53, struct.unpack('!H', d[:2])[0], r)

    def names137(self, d, src, dst):
        """A packet of the name service: logged, answered as "ns" says."""
        sp, b = struct.unpack('!H', d[:2])[0], d[8:]
        ident, fl, qd, an, ns, ar = struct.unpack('!HHHHHH', b[:12])
        op, resp, bcast = fl >> 11 & 15, fl >> 15, fl >> 4 & 1
        what = {0: 'query', 5: 'register', 6: 'release', 7: 'wack', 8: 'refresh', 9: 'refresh9', 15: 'register15'}.get(op, 'op%d' % op)
        i, text, name, qt = 12, '', '', 0
        for _ in range(qd):
            name, i = nbdec(b, i)
            qt = struct.unpack('!H', b[i:i + 2])[0]
            i += 4
            text += ' %s%s' % (name, '' if qt == 0x20 else ' type %x' % qt)
        for _ in range(an + ns + ar):
            n, i = nbdec(b, i)
            t, cl, ttl, ln = struct.unpack('!HHIH', b[i:i + 10])
            x = b[i + 10:i + 10 + ln]
            i += 10 + ln
            if t == 0x20:
                x = ' '.join('%04x %s' % (struct.unpack('!H', x[k:k + 2])[0], '.'.join(map(str, x[k + 2:k + 6]))) for k in range(0, len(x) - 5, 6)) or x.hex()
            elif t == 0x21:
                x = '%d names:' % x[0] + ''.join(' %s<%02x> %04x' % (x[1 + 18 * k:16 + 18 * k].decode('latin1').rstrip(), x[16 + 18 * k],
                    struct.unpack('!H', x[17 + 18 * k:19 + 18 * k])[0]) for k in range(x[0])) + ' card %s rest %d' % (x[1 + 18 * x[0]:7 + 18 * x[0]].hex(), len(x) - 7 - 18 * x[0])
            else:
                x = 'type %x %s' % (t, x.hex())
            text += ' | %s ttl %d %s' % (n, ttl, x)
        self.out('nbns %s%s flags=%04x%s to %s%s%s' % (what, ' answer' if resp else '', fl, text,
                 'all' if dst[3] == 255 else 'us' if dst == ME else '.'.join(map(str, dst)), '' if sp == 137 else ' from port %d' % sp, ' same id' if ident == self.nbid else ''), True)
        self.nbid = ident
        if len(b) != i:
            self.out('  %d bytes more' % (len(b) - i))
        z = self.nbnames.get(name)
        if resp or not z:
            return
        back = lambda f, ttl, data, t=0x20: self.udp(137, sp, struct.pack('!HHHHHH', ident, f, 0, 1, 0, 0) + b[12:12 + 34] + struct.pack('!HHIH', t, 1, ttl, len(data)) + data, src)
        opts = dict(x.split('=') for x in z if '=' in x)
        ttl = int(opts.get('ttl', 300))
        if op == 0 and qt == 0x20:
            if z[0] == 'neg':
                back(0x8583, 0, b'', 0x0A)
            elif z[0][0].isdigit():
                back(0x8580, ttl, b''.join(struct.pack('!H', 0x8000 if 'group' in z else 0) + bytes(map(int, a.split('.'))) for a in z[0].split(',')))
        elif op in (5, 15, 8, 9):
            own = b[-6:]
            if 'wack' in opts:
                back(0xBC00, int(opts['wack']), b'\x29\0')
                del z[[k for k, x in enumerate(z) if x.startswith('wack')][0]]
            elif z[0] == 'conflict':
                back(0xAD86, 0, own)
            elif z[0] == 'ok':
                back(0xAD80, ttl, own)
        elif op == 6 and z[0] == 'ok':
            back(0xB400, 0, b[-6:])

    def datagram138(self, d, dst):
        b = d[8:]
        t, f, ident, ip, port, ln, off = struct.unpack('!BBH4sHHH', b[:14])
        a, i = nbdec(b, 14)
        c, i = nbdec(b, i)
        self.out('nbdg type %02x flags %02x from %s:%d %s to %s, length %d, %s, %d bytes sum %08x' % (t, f, '.'.join(map(str, ip)), port, a, c, ln,
                 'all' if dst[3] == 255 else 'us' if dst == ME else '.'.join(map(str, dst)), len(b) - i, sum(x * (k + 1) for k, x in enumerate(b[i:]))), True)

    def session(self, c, data):
        """Bytes of a NetBIOS session, in order: its messages."""
        c.stream += data
        while len(c.stream) >= 4:
            t, f, n = c.stream[0], c.stream[1], struct.unpack('!H', c.stream[2:4])[0]
            n += (f & 1) << 16
            if len(c.stream) < 4 + n:
                return
            x, c.stream = c.stream[4:4 + n], c.stream[4 + n:]
            if t == 0x81:
                a, i = nbdec(x, 0)
                e, i = nbdec(x, i)
                text = 'call %s from %s' % (a, e)
            else:
                text = {0: 'message', 0x82: 'yes', 0x83: 'no', 0x84: 'elsewhere', 0x85: 'keep alive'}.get(t, '%02x' % t)
                text += ' %d %s%s' % (n, x[:16].hex(), ' sum %08x' % sum(v * (k + 1) for k, v in enumerate(x)) if n else '')
            self.out('  nbss %d: %s' % (c.port, text))

    def raw(self, c, data):
        """Bytes to the guest as a segment, in order."""
        self.tcp(c, 24, data)
        c.nxt += len(data)

    def packet(self, p):
        """One frame; a TCP segment for a connection is queued."""
        kind, b = struct.unpack('!H', p[12:14])[0], p[14:]
        if p[6:12] != MYMAC:
            self.mac = p[6:12]
        if kind == 0x806:
            a = '.'.join(map(str, b[24:28]))
            f = '.'.join(map(str, b[14:18]))
            if self.full:
                self.out('arp %s %s from %s%s' % ('who has' if b[7] == 1 else 'answer to', a, f, ' to all' if p[:6] == b'\xff' * 6 else ' to one'), True)
            if b[6:8] == b'\0\x01' and b[24:28] in self.own:
                self.ether(0x806, b'\0\x01\x08\0\x06\x04\0\x02' + MYMAC + b[24:28] + b[8:18])
        if kind != 0x800:
            return
        hl, n = (b[0] & 15) * 4, struct.unpack('!H', b[2:4])[0]
        proto, src, dst, df, ttl = b[9], b[12:16], b[16:20], b[6] >> 6 & 1, b[8]
        d = b[hl:n]
        if self.nbt and proto == 17 and not frag_of(b) and struct.unpack('!H', d[2:4])[0] in (137, 138) and src != ME:
            if not b[6] & 0x20 and d[6:8] != b'\0\0' and cksum(src + dst + struct.pack('!HH', 17, len(d)) + d):
                self.out('BAD SUM')
            if d[3] == 137:
                self.names137(d, src, dst)
            else:
                self.datagram138(d, dst)
            return
        if self.full and proto == 17 and not frag_of(b) and struct.unpack('!H', d[2:4])[0] in (137, 138):
            return                              # (NetBIOS, on a clock of its own)
        if self.full and proto != 6:
            w = struct.unpack('!H', b[6:8])[0]
            what = ''
            if proto == 1 and not w & 0x1FFF:
                what = ' icmp %d/%d %s' % (d[0], d[1], 'sum ok' if w & 0x2000 or cksum(d) == 0 else 'BAD SUM')
                if d[0] in (3, 4, 5, 11, 12):
                    what += ' about %d bytes' % (len(d) - 8)
            elif proto == 2:
                what = ' igmp type %02x group %s' % (d[0], '.'.join(map(str, d[4:8])))
            elif proto == 17 and not w & 0x1FFF:
                what = ' udp %d to %d' % struct.unpack('!HH', d[:4])
            self.out('ip %s to %s%s: proto %d, %d bytes at %d%s%s ttl=%d tos=%d%s%s' % (
                '.'.join(map(str, src)), '.'.join(map(str, dst)), ' (all)' if p[:6] == b'\xff' * 6 else ' (mac %s)' % p[:6].hex() if p[0] & 1 else '',
                proto, len(d), (w & 0x1FFF) * 8, ' more' if w & 0x2000 else '', ' df' if w & 0x4000 else '', ttl, b[1],
                (' opts=' + b[20:hl].hex() if hl > 20 else '') + ('' if cksum(b[:hl]) == 0 else ' BAD IP SUM'), what), True)
        frag = struct.unpack('!H', b[6:8])[0] & 0x3FFF
        if self.full and proto == 17 and struct.unpack('!H', d[2:4])[0] != 67 and not (self.zone and d[2:4] == b'\0\x35'):
            self.seen = True
            return
        if frag and dst == ME:
            self.out('fragment at %d: %d bytes%s proto %d' % ((frag & 0x1FFF) * 8, len(d), ' more' if frag & 0x2000 else '', proto), True)
            return
        if self.zone and proto == 17 and dst == ME and struct.unpack('!H', d[2:4])[0] == 53:
            self.dns(d)
            return
        if proto == 17 and struct.unpack('!H', d[2:4])[0] == 67:
            self.dhcp(d[8:], p[6:12], src, dst)
        elif proto == 1 and d[0] == 8 and dst in self.ways:
            # behind routers ("way"): each says so when a packet's life ends there
            way = self.ways[dst]
            r = way[ttl - 1] if ttl <= len(way) else None
            if r is None:
                r = b'\0\0\0\0' + d[4:]
                self.ip(1, r[:2] + struct.pack('!H', cksum(r)) + r[4:], src=dst)
            elif r[0] != '*':
                a = r.split('/')
                t, c = map(int, a[1].split('.')) if len(a) > 1 else (11, 0)
                m = bytes([t, c]) + b'\0' * 6 + b[:hl + 8]
                self.ip(1, m[:2] + struct.pack('!H', cksum(m)) + m[4:], src=bytes(map(int, a[0].split('.'))))
        elif dst != ME:
            return
        elif proto == 17:
            sp, dp, ln, su = struct.unpack('!HHHH', d[:8])
            self.seen = True
            if dp not in (137, 138):
                ok = not su or cksum(src + dst + struct.pack('!HH', 17, len(d)) + d) == 0
                self.out('udp to %d: %d bytes%s%s df=%d ttl=%d' % (dp, ln - 8, '' if su else ' no sum', '' if ok else ' BAD SUM', df, ttl), True)
        elif proto == 1:
            if d[0] == 8:
                r = b'\0\0\0\0' + d[4:]
                self.ip(1, r[:2] + struct.pack('!H', cksum(r)) + r[4:])
            elif d[0] == 3:
                self.out('icmp type 3 code %d' % d[1], True)
        elif proto == 6:
            sp, dp, seq, ack, off, fl, win, su, urg = struct.unpack('!HHIIBBHHH', d[:20])
            c = self.conns.get(dp)
            opts, data = d[20:(off >> 4) * 4], d[(off >> 4) * 4:]
            bad = '' if cksum(src + dst + struct.pack('!HH', 6, len(d)) + d) == 0 else ' BAD SUM'
            if c is None:
                return
            if fl & 2 and c.irs is None:
                c.irs, c.guest, c.rcv, c.max = seq, sp, seq + 1, seq
                print('%d: first sequence number %08x, %.3f s' % (dp, seq, time.time()), flush=True)    # (not in the log: another each time)
            base = c.irs if c.irs is not None else seq
            for i, x in enumerate(data if not c.nb else b''):
                if x != pat((seq - base - 1 + i) & 0xFFFFFFFF):
                    bad += ' WRONG DATA'
                    break
            end = seq + len(data) + (1 if fl & 3 else 0)
            rep = c.max is not None and end - seq > 0 and (end - c.max & 0xFFFFFFFF) - (1 << 32 if (end - c.max) & 0x80000000 else 0) <= 0
            if fl & 2 and not rep:
                rep = False
            text = '%d: %s seq %d%s' % (dp, names(fl), 0 if fl & 4 and not seq else seq - base, '+%d' % len(data) if data else '')
            if fl & 16:
                text += ' ack %d' % ((ack - c.iss) & 0xFFFFFFFF)
            text += ' win %d' % win
            if urg:
                text += ' urg %d' % urg
            if opts:
                text += ' opt %s' % opts.hex()
            text += ' df=%d ttl=%d%s%s' % (df, ttl, ' again' if rep else '', bad)
            self.out(text, True)
            if c.nb and data and c.rcv is not None and seq <= c.rcv < seq + len(data):
                self.session(c, data[c.rcv - seq:])
            if end - (c.max or 0) > 0:
                c.max = end
            new = 0
            if c.rcv is not None and seq <= c.rcv < seq + len(data):
                new = seq + len(data) - c.rcv
            if fl & 2:
                pass
            elif c.rcv is not None and c.ackall and seq <= c.rcv and end > c.rcv:
                c.rcv = end
                if c.nxt is not None:
                    self.tcp(c, 16)
            c.last = b[:hl + 8]
            c.queue.append((fl, rep, new, len(data)))

    def run(self, until, done=lambda: False):
        while not done():
            left = until - time.time()
            if left <= 0:
                return False
            if select.select([self.s], [], [], left)[0]:
                self.packet(self.s.recv(4000))
        return True

    def conn(self, p):
        return self.conns.setdefault(int(p), Conn(int(p)))

    def step(self, line):
        w = line.split()
        if w[0] == 'note':
            self.out('-- ' + line[5:])
        elif w[0] == 'quiet':
            self.t = time.time()
            self.run(time.time() + float(w[1]))
            self.out('-- quiet %s' % w[1])
        elif w[0] == 'ip':
            self.full = True
        elif w[0] == 'nbt':
            self.nbt = True
        elif w[0] == 'ns' and w[1] in ('ask', 'reg', 'over', 'release'):
            a = dict(x.split('=') for x in w if '=' in x)
            to = YOU[:3] + b'\xff' if 'all' in w else YOU
            self.nbid = self.nbid or 0
            self.asks = getattr(self, 'asks', 0x5000) + 1
            f = {'ask': 0x0100, 'reg': 0x2900, 'over': 0x2800, 'release': 0x3000}[w[1]] | (0x10 if 'all' in w else 0)
            m = struct.pack('!HHHHHH', self.asks, f, 1, 0, 0, 0 if w[1] == 'ask' else 1) + nbenc(w[2]) + struct.pack('!HH', 0x21 if 'status' in w else 0x20, 1)
            if w[1] != 'ask':
                m += b'\xc0\x0c' + struct.pack('!HHIHH', 0x20, 1, 0 if w[1] == 'release' else 300000, 6, 0x8000 if 'group' in w else 0) + bytes(map(int, a.get('addr', '10.9.0.1').split('.')))
            self.out('-- ' + line)
            self.udp(int(a.get('from', 137)), 137, m, to)
        elif w[0] == 'ns':
            self.nbnames[w[1]] = w[2:]
        elif w[0] == 'dg':
            a = dict(x.split('=') for x in w if '=' in x)
            data = bytes(pat(i) for i in range(int(w[3])))
            n = nbenc(w[1]) + nbenc(w[2]) + data
            self.out('-- ' + line)
            self.udp(138, 138, struct.pack('!BBH4sHHH', 0x12 if w[2].startswith('*') else 0x11 if 'group' in w else 0x10, 2, 0x77,
                     bytes(map(int, a.get('from', '10.9.0.1').split('.'))), 138, len(n), 0) + n, YOU[:3] + b'\xff' if 'all' in w else YOU)
        elif w[1:2] == ['nbss']:
            c, op = self.conn(w[0]), w[2]
            a = dict(x.split('=') for x in w if '=' in x)
            if op == 'call':
                m = nbenc(w[3]) + nbenc(w[4])
                m = b'\x81\0' + struct.pack('!H', len(m)) + m
            elif op == 'msg':
                n = int(w[3])
                m = bytes([0, n >> 16]) + struct.pack('!H', n & 0xFFFF) + bytes(pat(i) for i in range(n))
            elif op == 'neg':
                m = b'\x83\0\0\1' + bytes.fromhex(w[3])
            elif op == 'retarget':
                m = b'\x84\0\0\6' + bytes(map(int, w[3].split('.'))) + struct.pack('!H', int(w[4]))
            elif op == 'rest':
                m = c.rest
            else:
                m = {'keep': b'\x85\0\0\0', 'pos': b'\x82\0\0\0'}.get(op) or bytes.fromhex(w[3])
            if 'part' in a:
                m, c.rest = m[:int(a['part'])], m[int(a['part']):]
            self.out('-- ' + line)
            while m:
                self.raw(c, m[:1460])
                m = m[1460:]
        elif w[0] == 'way':
            self.ways[bytes(map(int, w[1].split('.')))] = w[2:]
        elif w[0] == 'dns':
            self.zone[w[1].lower()] = w[2:]
        elif w[:2] == ['dhcp', 'wait']:
            self.asked = ''
            if not self.run(time.time() + float(w[3]), lambda: self.asked == w[2]):
                self.out('-- %s: did not come' % line)
        elif w[0] == 'dhcp':
            self.out('-- ' + line)
            for k, v in (x.split('=') for x in w[1:]):
                self.dh[k] = bytes.fromhex(v) if k in ('opts', 'over') else int(v)
        elif w[0] == 'arp':
            self.out('-- ' + line)
            if w[1] == 'answer':
                self.own = set() if w[2] == 'none' else {bytes(map(int, x.split('.'))) for x in w[2].split(',')}
            elif w[1] == 'ask' and len(w) == 2:
                self.ether(0x806, b'\0\x01\x08\0\x06\x04\0\x01' + MYMAC + ME + b'\0' * 6 + YOU, b'\xff' * 6)
            else:
                a = YOU if w[1] == 'claim' else bytes(map(int, w[2].split('.')))
                self.ether(0x806, b'\0\x01\x08\0\x06\x04\0\x01' + MYMAC + a + b'\0' * 6 + a, b'\xff' * 6)
        elif w[0] in ('ping', 'icmpraw', 'proto', 'badip', 'redirect'):
            self.out('-- ' + line)
            a = dict(x.split('=') for x in w if '=' in x)
            self.pid += 1
            if w[0] == 'proto':
                proto, body = int(w[1]), bytes(int(w[2]))
            else:
                if w[0] == 'icmpraw':
                    head, body = bytes([int(w[1]), int(w[2])]), bytes(int(w[3]))
                elif w[0] == 'redirect':
                    to = bytes(map(int, w[1].split('.')))
                    q = struct.pack('!BBHHHBBH4s4s', 0x45, 0, 48, 1, 0, 32, 17, 0, YOU, to) + bytes(8)
                    head, body = b'\x05\x01', bytes(map(int, w[2].split('.'))) + q
                else:
                    head, body = b'\x08\0', struct.pack('!HH', 0x1616, self.pid) + bytes(pat(i) for i in range(int(w[1])))
                m = head + b'\0\0' + body
                proto, body = 1, head + struct.pack('!H', cksum(m)) + body
            dst = bytes(map(int, a['dst'].split('.'))) if 'dst' in a else YOU
            size = int(a.get('frag', 65528))
            parts = [(o, body[o:o + size + int(a.get('over', 0))], o + size < len(body)) for o in range(0, max(len(body), 1), size)]
            order = [int(c, 36) for c in a['order']] if 'order' in a else range(len(parts))
            self.ipid += 1
            for i in order:
                if str(i) == a.get('drop'):
                    continue
                o, x, more = parts[i]
                h = struct.pack('!BBHHHBBH4s4s', 0x45, 0, 20 + len(x), self.ipid & 0xFFFF, o // 8 | (0x2000 if more else 0) | (0x4000 if 'df' in a else 0), 64, proto, 0, ME, dst)
                h = h[:10] + struct.pack('!H', cksum(h) ^ (1 if w[0] == 'badip' else 0)) + h[12:]
                self.ether(0x800, h + x, b'\xff' * 6 if dst[3] == 255 else None)
                time.sleep(0.02)                # (a slow card's pace)
        elif w[0] == 'icmp':
            c = self.conn(w[3])
            b = struct.pack('!BBHHH', int(w[1]), int(w[2]), 0, 0, int(w[4]) if len(w) > 4 else 0) + c.last
            self.ip(1, b[:2] + struct.pack('!H', cksum(b)) + b[4:])
            self.out('-- ' + line)
        elif w[:2] == ['udp', 'wait']:
            self.seen = False
            self.run(time.time() + float(w[3]), lambda: self.seen)
        elif w[0] == 'udp':
            self.udp(int(w[1]), int(w[2]), bytes(pat(i) for i in range(int(w[3]))))
            self.out('-- ' + line)
        else:
            c, op = self.conn(w[0]), w[1]
            if op in ('expect', 'data'):
                want = sum(F[x] for x in w[2]) if op == 'expect' else int(w[2])
                got = [0]

                def done():
                    while c.queue:
                        fl, rep, new, n = c.queue.pop(0)
                        got[0] += new if not c.ackall or new else 0
                        if op == 'expect' and not rep and fl & ~8 == want & ~8:
                            return True
                        if op == 'data':
                            got[0] = got[0]
                            if got[0] >= want:
                                return True
                    return False
                if not self.run(time.time() + float(w[3] if len(w) > 3 else 20), done):
                    self.out('-- %s: did not come' % line)
            elif op == 'ackall':
                c.ackall = w[2] == 'on'
            elif op == 'again':
                c.irs = c.rcv = c.max = None
                c.iss = c.nxt
                c.nxt = None
                c.sent = 0
                c.queue = []
            elif op == 'skip':
                c.nxt += int(w[2])
                c.sent += int(w[2])
            elif op == 'win':
                c.win = int(w[2])
            elif op == 'open':
                c.guest, c.irs = int(w[2]), None
                self.out('-- ' + line)
                c.nxt = c.iss
                self.tcp(c, 2, mss=1460)
                c.nxt = c.iss + 1
                self.step('%d expect SA' % c.port)
                self.tcp(c, 16)
            elif op == 'send':
                a = dict(x.split('=') for x in w[3:] if '=' in x)
                n = [int(x) for x in w[3:] if '=' not in x]
                fl = sum(F[x] for x in w[2]) if w[2] != '-' else 0
                d = int(a.get('seq', 0))
                at = c.sent + d
                data = bytes(pat(at + i) for i in range(n[0] if n else 0))
                self.out('-- ' + line)
                q = c.guest
                if 'port' in a:
                    c.guest = int(a['port'])
                self.tcp(c, fl, data, d, int(a.get('ack', 0)), int(a['win']) if 'win' in a else None, int(a.get('urg', 0)), int(a['mss']) if 'mss' in a else None)
                if c.nxt is None:
                    c.nxt = c.iss
                if 'port' in a:
                    c.guest = q or c.guest
                if not d and 'keep' not in a:
                    c.nxt += len(data) + (1 if fl & 2 else 0) + (1 if fl & 1 else 0)
                    c.sent += len(data)
        self.log.flush()


def main():
    p = Peer(int(sys.argv[1]), int(sys.argv[2]), sys.argv[3])
    steps = [x.strip() for x in open(sys.argv[4]) if x.strip() and not x.startswith('#')]
    for x in steps:
        w = x.split()
        if w[0].isdigit():
            p.conn(w[0])
            if any(y.split()[:2] == [w[0], 'nbss'] for y in steps):
                p.conn(w[0]).nb = True
    # Windows starts, perhaps at the second or third go: the first thing the
    # script waits for has time
    first = True
    for x in steps:
        w = x.split()
        if first and (w[1:2] in (['expect'], ['data']) or w[:2] in (['udp', 'wait'], ['dhcp', 'wait'])):
            x = ' '.join(w[:3] + ['3000'])
            first = False
        p.step(x)
    p.out('end')
    p.run(time.time() + 60)


main()
