#!/usr/bin/env python3
"""kinds.py FONT.TTF OUTDIR: copies KA.TTF, KB.TTF... of a font, called "Kind A", "Kind B"..., that differ in OS/2's
weight and PANOSE alone (probe FN13, GitHub issues 15 and 16)."""
import os
import struct
import sys

# weight, PANOSE's family type, serif style, proportion
KINDS = [(400, 2, 11, 2), (1, 2, 11, 2), (300, 2, 11, 2), (401, 2, 11, 2), (500, 2, 11, 2), (700, 2, 11, 2),
         (400, 3, 0, 2), (400, 3, 11, 9), (400, 4, 2, 2), (400, 4, 11, 9), (400, 5, 0, 2), (400, 5, 11, 2),
         (400, 2, 0, 2), (400, 2, 2, 2), (400, 2, 10, 2), (400, 2, 15, 2), (400, 2, 2, 9), (400, 0, 0, 2), (400, 0, 11, 2), (400, 6, 2, 2)]


def kind(font, number):
    b = bytearray(font)
    weight, family, serif, proportion = KINDS[number]
    at = {bytes(b[i:i + 4]): struct.unpack_from('>I', b, i + 8)[0]
          for i in range(12, 12 + 16 * struct.unpack_from('>H', b, 4)[0], 16)}
    struct.pack_into('>H', b, at[b'OS/2'] + 4, weight)
    b[at[b'OS/2'] + 32], b[at[b'OS/2'] + 33], b[at[b'OS/2'] + 35] = family, serif, proportion
    name = at[b'name']
    count, strings = struct.unpack_from('>HH', b, name + 2)
    for i in range(count):
        r = name + 6 + 12 * i
        platform, _, _, what, _, offset = struct.unpack_from('>6H', b, r)
        if what not in (1, 3, 4, 6):
            continue
        s = ('Kind %c' % (65 + number)).encode('utf-16-be' if platform != 1 else 'latin-1')
        p = name + strings + offset
        b[p:p + len(s)] = s
        struct.pack_into('>H', b, r + 8, len(s))
    return bytes(b)


if __name__ == '__main__':
    data = open(sys.argv[1], 'rb').read()
    for n in range(len(KINDS)):
        with open(os.path.join(sys.argv[2], 'K%c.TTF' % (65 + n)), 'wb') as f:
            f.write(kind(data, n))
