#!/usr/bin/env python3
"""mkdragcur - the pointers w16's OLE2.DLL shows while something is dragged
(original art, 32 x 32, black with a white edge): a barred circle where it
cannot go; else an arrow with a parcel hanging from it, which is empty
(move), has a plus (copy) or a chain of two rings (link) beside it; the
same with a small double arrow while the window scrolls.
usage: mkdragcur.py OUTDIR (none, move, copy, link, moves, copys, links .cur)"""
import os
import struct
import sys


def cur(black, hot, white=()):
    """A cursor: black pixels, white ones, and a white edge round the black."""
    edge = {(x + dx, y + dy) for x, y in black for dx in (-1, 0, 1) for dy in (-1, 0, 1)}
    white = (edge | set(white)) - set(black)
    xor, mask = bytearray(128), bytearray(b'\xff' * 128)
    for pts, lit in ((black, 0), (white, 1)):
        for x, y in pts:
            if 0 <= x < 32 and 0 <= y < 32:
                at, bit = (31 - y) * 4 + x // 8, 0x80 >> x % 8
                mask[at] &= ~bit & 0xFF
                if lit:
                    xor[at] |= bit
    img = struct.pack('<IiiHHIIiiII', 40, 32, 64, 1, 1, 0, 0, 0, 0, 2, 0) + bytes([0, 0, 0, 0, 255, 255, 255, 0]) + xor + mask
    return struct.pack('<HHHBBBBHHII', 0, 2, 1, 32, 32, 0, 0, *hot, len(img), 22) + img


def box(x0, y0, x1, y1):
    return {(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1) if x in (x0, x1) or y in (y0, y1)}


def barred():
    p = set()
    for x in range(32):
        for y in range(32):
            d = (x - 15) ** 2 + (y - 15) ** 2
            if 81 <= d <= 132 or (d < 100 and abs(x - y) <= 1):
                p.add((x, y))
    return p


def arrow():
    """An arrow head with its tip at 8,4"""
    p = {(8 + x, 4 + y) for y in range(10) for x in range(y + 1)}
    return p | {(8 + 3 + y // 2, 4 + 9 + y) for y in range(5)} | {(8 + 4 + y // 2, 4 + 9 + y) for y in range(5)}


def parcel():
    """A parcel: a box with a string round it"""
    p = box(14, 18, 25, 27)
    p |= {(x, 21) for x in range(14, 26)} | {(19, y) for y in range(18, 28)}
    return p, {(x, y) for x in range(15, 25) for y in range(19, 27)}


PLUS = {(28, y) for y in range(18, 23)} | {(x, 20) for x in range(26, 31)}
RINGS = box(25, 15, 28, 18) | box(27, 17, 30, 20)
SCROLL = {(4, y) for y in range(17, 30)} | {(4 + d * s, y + abs(d)) for d in (1, 2) for s in (-1, 1) for y in (17,)} | \
    {(4 + d * s, 29 - d) for d in (1, 2) for s in (-1, 1)}


def main():
    out = sys.argv[1]
    a, (p, inside) = arrow(), parcel()
    pics = {'none': cur(barred(), (15, 15))}
    for name, extra in (('move', set()), ('copy', PLUS), ('link', RINGS)):
        pics[name] = cur(a | p | extra, (8, 4), inside)
        pics[name + 's'] = cur(a | p | extra | SCROLL, (8, 4), inside)
    for name, data in pics.items():
        with open(os.path.join(out, name + '.cur'), 'wb') as f:
            f.write(data)


main()
