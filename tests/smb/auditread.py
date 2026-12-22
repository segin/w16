#!/usr/bin/env python3
"""auditread.py AUDIT.LOG [-t]: the event log of Windows for Workgroups'
file server, a line per record: type, time (with -t), payload. A record:
length, type (words), seconds since 1970, payload, the length again; types
0101h (free space) and 0102h (back to the start) are the ring's own."""
import struct
import sys

d = open(sys.argv[1], 'rb').read()
p, last = 0, 0
while p + 8 <= len(d):
    n, t = struct.unpack_from('<HH', d, p)
    if n < 10 and t not in (0x101, 0x102):
        print('%04x: %d bytes, type %04x: the end' % (p, n, t))
        break
    if t in (0x101, 0x102):
        print('%04x: ring record %04x, %d bytes' % (p, t, n))
        if t == 0x102 or n < 4:
            break
        if n == 4:
            break
        p += n
        continue
    when = struct.unpack_from('<I', d, p + 4)[0]
    if struct.unpack_from('<H', d, p + n - 2)[0] != n:
        print('%04x: lengths differ' % p)
        break
    body = d[p + 8:p + n - 2]
    print('%s%d: %s' % ('%08x ' % when if '-t' in sys.argv else '', t, ' '.join(
        [body[:2].hex()] + [repr(s.decode('latin-1')) for s in body[2:].rstrip(b'\0').split(b'\0')])))
    p += n
