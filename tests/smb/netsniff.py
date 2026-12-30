#!/usr/bin/env python3
"""netsniff.py GROUP:PORT [SECS] [all] [raw]: the frames of a private network of QEMU
guests (-netdev socket,mcast=GROUP:PORT on the loopback: tests/smb/lan.py),
decoded, a line each: seconds, sender, what. Shown: NetBIOS over NetBEUI
(names added and asked for, datagrams, sessions begun and ended), the
browser's mailslot messages (\\MAILSLOT\\BROWSE and \\LANMAN), server
message blocks in sessions (command and error only), IPX (sockets 0550h to
0555h). Formats: IBM's LAN Technical Reference (NetBIOS frames), the CIFS
browser protocol's published description.

Used as a module too: Net(group, port) sends and receives whole frames."""
import socket, struct, sys, time


class Net:
    """The wire: every datagram of the group is an Ethernet frame."""

    def __init__(self, group, port, iface='127.0.0.1'):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
        s.bind((group, port))
        s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                     socket.inet_aton(group) + socket.inet_aton(iface))
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(iface))
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 0)     # never leaves the machine
        self.s, self.to = s, (group, port)

    def recv(self, timeout=None):
        self.s.settimeout(timeout)
        try:
            return self.s.recv(4096)
        except (socket.timeout, BlockingIOError):
            return None

    def send(self, frame):
        self.s.sendto(frame.ljust(60, b'\0'), self.to)


def nm(b):
    """A NetBIOS name: its text and its last byte"""
    t = b[:15].rstrip(b' \0')
    return ''.join(chr(c) if 32 < c < 127 else '\\x%02x' % c for c in t) + ('<%02x>' % b[15] if len(b) > 15 else '<cut off>')


def z(b):
    return b.split(b'\0')[0].decode('latin-1')


TYPES = ('WKSTA SERVER SQL DC BDC TIME AFP NOVELL MEMBER PRINTQ DIALIN XENIX NT WFW NTSERVER0 NTSERVER '
         'POTENTIAL BACKUP MASTER DMASTER').split()


def kinds(t):
    r = [n for i, n in enumerate(TYPES) if t >> i & 1]
    if t >> 20:
        r.append('%x00000' % (t >> 20))
    return '+'.join(r) or '0'


def browse(d):
    """A \\MAILSLOT\\BROWSE message"""
    op = d[0]
    if op in (1, 12, 15) and len(d) >= 32:
        upd, per = d[1], struct.unpack_from('<I', d, 2)[0]
        kind = struct.unpack_from('<I', d, 24)[0]
        return '%s %s every %d s, update %d, version %d.%d, %s, browser %s, "%s"' % (
            {1: 'HostAnnouncement', 12: 'WorkgroupAnnouncement', 15: 'LocalMasterAnnouncement'}[op],
            z(d[6:22]), per // 1000, upd, d[22], d[23], kinds(kind), d[28:32].hex(), z(d[32:]))
    if op == 2:
        return 'AnnouncementRequest flags %02x reply to %s' % (d[1], z(d[2:]))
    if op == 8 and len(d) >= 14:
        v, c, up, mbz = struct.unpack_from('<BIII', d, 1)
        return 'Election version %d criteria %08x uptime %d ms, %s' % (v, c, up, z(d[14:]) or '(nobody)')
    if op == 9:
        return 'GetBackupListRequest count %d token %s' % (d[1], d[2:].hex())
    if op == 10:
        return 'GetBackupListResponse count %d token %s: %s' % (
            d[1], d[2:6].hex(), ' '.join(x.decode('latin-1') for x in d[6:].split(b'\0') if x))
    if op == 11:
        return 'BecomeBackup ' + z(d[1:])
    if op == 13:
        return 'MasterAnnouncement ' + z(d[1:])
    if op == 14:
        return 'ResetBrowserState %02x' % d[1]
    return 'opcode %d %s' % (op, d[1:].hex())


COMMANDS = {0x70: 'TreeConnect', 0x71: 'TreeDisconnect', 0x72: 'Negotiate', 0x73: 'SessionSetup',
            0x75: 'TreeConnectX', 0x25: 'Transaction'}


def smb(d):
    """A server message block"""
    if d[:4] != b'\xffSMB' or len(d) < 35:
        return '%d bytes' % len(d)
    cmd, cls, code, fl = d[4], d[5], struct.unpack_from('<H', d, 7)[0], d[9]
    r = 'SMB %02x%s%s' % (cmd, ' ' + COMMANDS[cmd] if cmd in COMMANDS else '', ' reply %d/%d' % (cls, code) if fl & 0x80 else '')
    n = d[32]
    if cmd == 0x25 and not fl & 0x80 and n >= 14:
        w = struct.unpack_from('<%dH' % n, d, 33)
        name = z(d[35 + 2 * n:])
        data = d[w[12]:w[12] + w[11]]
        par = d[w[10]:w[10] + w[9]]
        if name.upper() == '\\MAILSLOT\\BROWSE' and data:
            return 'BROWSE ' + browse(data)
        if name.upper().startswith('\\MAILSLOT'):
            return '%s %s' % (name, data.hex())
        if len(par) > 2:
            return r + ' API %d %s' % (struct.unpack_from('<H', par)[0], par[2:].hex())
    return r


NBF = {0: 'AddGroupNameQuery', 1: 'AddNameQuery', 2: 'NameInConflict', 3: 'StatusQuery', 7: 'TerminateTrace',
       8: 'Datagram', 9: 'DatagramBroadcast', 10: 'NameQuery', 13: 'AddNameResponse', 14: 'NameRecognized',
       15: 'StatusResponse', 0x15: 'DataFirstMiddle', 0x16: 'DataOnlyLast', 0x17: 'SessionConfirm',
       0x18: 'SessionEnd', 0x19: 'SessionInitialize'}


def decode(f, everything=False):
    """@return (sender, text) or None for a frame of no interest"""
    src = f[6:12].hex()[-4:]
    n = struct.unpack_from('>H', f, 12)[0]
    d = f[14:14 + n] if n <= 1500 else f[14:]
    if n <= 1500 and d[:1] == b'\xf0':      # NetBEUI
        info = d[3:] if d[2] & 3 == 3 else d[4:]
        if len(info) < 14 or info[2:4] != b'\xff\xef':
            return (src, 'LLC %s' % d[:4].hex()) if everything else None
        hl, cmd = struct.unpack_from('<H', info)[0], info[4]
        what = NBF.get(cmd, 'NetBIOS %02x' % cmd)
        if cmd in (8, 9):
            a, b = info[12:28], info[28:44]
            return src, '%s %s -> %s: %s' % ('datagram' if cmd == 8 else 'broadcast', nm(b), nm(a), smb(info[hl:]))
        if cmd in (0, 1, 2, 10, 13, 14, 3, 15):
            if not everything and cmd in (3, 15):
                return None
            return src, '%s %s from %s (session %02x)' % (what, nm(info[12:28]), nm(info[28:44]), info[6])
        if cmd in (0x15, 0x16):
            return src, 'session %d>%d: %s' % (info[13], info[12], smb(info[hl:]))
        if cmd in (0x17, 0x18, 0x19):
            return src, '%s %d>%d' % (what, info[13], info[12])
        return (src, what) if everything else None
    if n == 0x8137 or (n <= 1500 and d[:2] in (b'\xff\xff', b'\xe0\xe0')):
        ipx = d[3:] if d[:2] == b'\xe0\xe0' else d
        if len(ipx) < 30:
            return None
        ds, ss = ipx[16:18].hex(), ipx[28:30].hex()
        body = ipx[30:]
        k = body.find(b'\xffSMB')
        return src, 'IPX type %02x %s -> %s: %s%s' % (ipx[5], ss, ds, body[:k].hex() + ' ' if k > 0 else '',
                                                    smb(body[k:]) if k >= 0 else body[:64].hex())
    return (src, 'type %04x, %d bytes' % (n, len(d))) if everything else None


def main():
    group, port = sys.argv[1].split(':')
    net = Net(group, int(port))
    t0, end = time.time(), float(sys.argv[2]) if len(sys.argv) > 2 else 1e9
    while time.time() - t0 < end:
        f = net.recv(1)
        r = decode(f, 'all' in sys.argv) if f else None
        if r and 'raw' in sys.argv:
            r = r[0], r[1] + ' ' + f.hex()
        if r:
            print('%7.2f %s %s' % ((time.time() - t0,) + r), flush=True)


if __name__ == '__main__':
    main()
