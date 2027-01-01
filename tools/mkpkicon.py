#!/usr/bin/env python3
"""mkpkicon - w16 Object Packager's pictures (original art): the icon, a
parcel with a string round it and a sheet of paper looking out; the icon of
a file that no program knows, a sheet with a corner turned down; the
pointer over the bar between the halves. usage: mkpkicon.py OUT.ico DOC.ico
SPLIT.cur"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, GRAY, SILVER, WHITE, OLIVE, YELLOW, MAROON, NAVY  # noqa: E402


def sheet(i, x0, y0, x1, y1, fold):
    i.rect(x0, y0, x1, y1, WHITE)
    i.rect(x0, y0, x1 - fold, y0, BLACK)
    i.rect(x0, y0, x0, y1, BLACK)
    i.rect(x0, y1, x1, y1, BLACK)
    i.rect(x1, y0 + fold, x1, y1, BLACK)
    for k in range(fold + 1):
        i.rect(x1 - fold + k, y0 + k, x1 - fold + k, y0 + k, BLACK)
        if k:
            i.rect(x1 - fold, y0 + k, x1 - fold + k - 1, y0 + k, SILVER)


def parcel():
    i = Icon()
    sheet(i, 11, 1, 23, 16, 4)
    for y in (6, 9, 12):
        i.rect(13, y, 20, y, NAVY)
    i.rect(3, 13, 28, 29, OLIVE)            # the box
    i.rect(4, 14, 27, 16, YELLOW)
    for a in ((3, 13, 28, 13), (3, 29, 28, 29), (3, 13, 3, 29), (28, 13, 28, 29), (3, 17, 28, 17)):
        i.rect(*a, BLACK)
    i.rect(15, 13, 16, 29, MAROON)          # the string and its bow
    i.rect(4, 22, 27, 23, MAROON)
    i.ring(12, 20, 2, MAROON)
    i.ring(19, 20, 2, MAROON)
    return i


def document():
    i = Icon()
    i.rect(8, 4, 26, 30, GRAY)
    sheet(i, 6, 2, 24, 28, 6)
    for y in range(12, 26, 3):
        i.rect(9, y, 21, y, GRAY)
    return i


def split():
    """32 x 32, black lines with a white edge: a bar, an arrow each side"""
    black = set()
    for y in range(8, 24):
        black |= {(14, y), (17, y)}
    for k in range(4):
        for y in range(16 - k, 16 + k + 1):
            black |= {(6 + k, y), (25 - k, y)}
    for x in range(8, 13):
        black |= {(x, 16), (31 - x, 16)}
    edge = {(x + a, y + b) for x, y in black for a in (-1, 0, 1) for b in (-1, 0, 1)} - black
    xor, both = bytearray(), bytearray()
    for y in range(31, -1, -1):             # bottom up
        for n in range(4):
            v = m = 0
            for b in range(8):
                p = (n * 8 + b, y)
                v = v << 1 | (p in edge)
                m = m << 1 | (p not in edge and p not in black)
            xor.append(v)
            both.append(m)
    dib = struct.pack('<IiiHHIIiiII', 40, 32, 64, 1, 1, 0, 256, 0, 0, 0, 0)
    dib += bytes((0, 0, 0, 0, 255, 255, 255, 0)) + xor + both
    return struct.pack('<HHHBBBBHHII', 0, 2, 1, 32, 32, 2, 0, 16, 16, len(dib), 22) + dib


open(sys.argv[1], 'wb').write(parcel().ico())
open(sys.argv[2], 'wb').write(document().ico())
open(sys.argv[3], 'wb').write(split())
