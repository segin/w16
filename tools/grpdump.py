#!/usr/bin/env python3
"""grpdump - print a Program Manager .GRP file: header, items, tags.
Format as observed (see shell/progman/group.c).

  usage: tools/grpdump.py [-f BITS,PLANES] FILE.GRP

Each item's line shows its cached icon's format (planes x bits) and the
size of its XOR bits; a note follows an item whose icon is in another
format than the header's (bytes 1Ch, 1Dh: bits per pixel, planes) or
whose XOR bits are not the size that format takes: Windows 3.1's Program
Manager converts such a group to the display's format on loading
(ARCHITECTURE.md, Program Manager's group files). With -f, the header
and every item are checked against that format (e.g. 24,1; VGA: 1,4).
Exit status 1 if any note was printed or the checksum is wrong (the
16-bit sum of the file's words, an odd last byte left out as Windows 3.1
sums it), else 0.
"""
import struct
import sys


def s(d, p):
    return d[p:d.index(b'\0', p)].decode('latin-1') if p else ''


def main():
    args = sys.argv[1:]
    want = None
    if len(args) >= 2 and args[0] == '-f':
        want = tuple(int(x) for x in args[1].split(','))
        args = args[2:]
    if len(args) != 1:
        sys.exit(__doc__.split('\n\n')[1])
    d = open(args[0], 'rb').read()
    (ck, cb, show, l, t, r, b, mx, my, pname, cx, cy, b1, b2, w1e, n) = \
        struct.unpack_from('<2xxxHHH4h2hHHH2BHH', d, 0)
    pad = d[:-1] if len(d) % 2 else d      # an odd last byte is left out (3.1)
    total = sum(struct.unpack('<%dH' % (len(pad) // 2), pad)) & 0xFFFF
    print('file %d bytes, cbGroup %d, checksum %04x (sum %s)' % (len(d), cb, ck, 'ok' if total == 0 else 'BAD'))
    print('name %r show %d rc (%d,%d,%d,%d) min (%d,%d) icon %dx%d format %d,%d (bits, planes) w1e %d items %d'
          % (s(d, pname), show, l, t, r, b, mx, my, cx, cy, b1, b2, w1e, n))
    notes = 0 if total == 0 else 1
    fmt = (b1, b2)
    if want and fmt != want:
        print('  note: the header says %d,%d, not %d,%d' % (b1, b2, want[0], want[1]))
        notes += 1
    for i, off in enumerate(struct.unpack_from('<%dH' % n, d, 0x22)):
        if not off:
            print('  [%d] (empty)' % i)
            continue
        it = struct.unpack_from('<2h10H', d, off)
        hdr = d[it[6]:it[6] + it[3]]
        print('  [%d] @%04x x=%d y=%d icon=%d name=%r cmd=%r iconpath=%r hdr=%s xor=%d' % (
            i, off, it[0], it[1], it[2], s(d, it[9]), s(d, it[10]), s(d, it[11]),
            hdr.hex(), it[5]))
        if len(hdr) < 12:
            continue
        icx, icy, planes, bits = struct.unpack_from('<4x2H2xBB', hdr)
        need = ((icx * bits + 15) // 16) * 2 * icy * planes
        for f in (fmt, want):
            if f and (bits, planes) != f:
                print('  note: [%d] icon %d plane(s) x %d bits, not the %s format %d,%d' % (
                    i, planes, bits, 'header\'s' if f is fmt else 'expected', f[0], f[1]))
                notes += 1
                break
        if it[5] != need:
            print('  note: [%d] XOR bits %d bytes, %d for %d x %d at %d plane(s) x %d bits' % (
                i, it[5], need, icx, icy, planes, bits))
            notes += 1
    p = cb
    while p + 6 <= len(d):
        tid, item, c = struct.unpack_from('<HHH', d, p)
        print('  tag %04x item %d cb %d data %r' % (tid, item if item != 0xFFFF else -1, c, d[p + 6:p + c]))
        if tid == 0xFFFF or c < 6:
            break
        p += c
    sys.exit(1 if notes else 0)


if __name__ == '__main__':
    main()
