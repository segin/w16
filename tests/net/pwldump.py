#!/usr/bin/env python3
"""pwldump.py PASSWORD < LIST: what is in a list of passwords (.PWL) that
NETRUN's @show has printed; the format: ARCHITECTURE.md 15.27. For tests."""
import re
import struct
import sys


def key(password):
    a = 0
    for c in password.encode('latin-1')[:14] + b'\0':
        a = a + c & 0xFFFFFFFF
        a = (a << 7 | a >> 25) & 0xFFFFFFFF
    return struct.pack('<I', a)


def rc4(k, data):
    s = list(range(256))
    j = 0
    for i in range(256):
        j = j + s[i] + k[i % len(k)] & 255
        s[i], s[j] = s[j], s[i]
    i = j = 0
    out = bytearray()
    for c in data:
        i = i + 1 & 255
        j = j + s[i] & 255
        s[i], s[j] = s[j], s[i]
        out.append(c ^ s[s[i] + s[j] & 255])
    return bytes(out)


def dump(d, password):
    k = key(password)
    magic, changes, n = struct.unpack_from('<IIH', d)
    head = rc4(k, d[0x208:0x23E])
    at = struct.unpack('<17H', head[20:])
    print('%08x changed %d times, %d entries, order %s, user %r, %d bytes' %
          (magic, changes, n, list(d[10:10 + n]), head[:20].rstrip(b'\0'), at[16]))
    for i in range(16):
        b = rc4(k, d[at[i]:at[i + 1]])
        p = 0
        while p + 2 <= len(b) and b[p:p + 2] != b'\0\0':
            size, a, c, slot, kind = struct.unpack_from('<HHHBB', b, p)
            print('  bucket %d (map %d): slot %d type %d %r = %r' % (i, d[0x109 + slot], slot, kind, b[p + 8:p + 8 + a], b[p + 8 + a:p + size]))
            p += size


if __name__ == '__main__':
    d = bytearray()
    for l in sys.stdin:
        m = re.match(r'([0-9a-f]{4})((?: [0-9a-f]{2})+)$', l.rstrip())
        if m:
            d += bytes.fromhex(m.group(2))
    dump(bytes(d), sys.argv[1])
