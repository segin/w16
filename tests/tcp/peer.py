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


class Conn:
    def __init__(self, port):
        self.port, self.guest = port, None
        self.iss, self.nxt = 1000000 * (port % 100 + 1), None       # ours
        self.irs, self.rcv = None, None                             # theirs
        self.win, self.ackall, self.sent, self.last, self.max = 8192, True, 0, None, None
        self.queue = []


class Peer:
    def __init__(self, port, guest, log):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(('127.0.0.1', port))
        self.to = ('127.0.0.1', guest)
        self.mac, self.conns, self.ipid = b'\xff' * 6, {}, 1
        self.log, self.t = open(log, 'w'), time.time()
        self.logging, self.full, self.own, self.pid = True, False, {ME}, 0
        self.dh, self.asked = {}, ''
        self.zone = {}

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
                '' if cksum(b[:hl]) == 0 else ' BAD IP SUM', what), True)
        frag = struct.unpack('!H', b[6:8])[0] & 0x3FFF
        if self.full and proto == 17 and struct.unpack('!H', d[2:4])[0] != 67:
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
            for i, x in enumerate(data):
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
