#!/usr/bin/env python3
"""mkcalendaricon - w16 Calendar's icon and alarm bell: our own artwork
(ARCHITECTURE.md 6.8), drawn with mkicons.Icon.

The icon: a desk calendar page with a red top band, two binder rings and
a grid of days, one of them circled. The bell: a 16 x 16 four-bit bitmap
of a small black outline bell on the window colour, for the Day view's alarm
rows.

usage: mkcalendaricon.py OUT.ICO OUT.BMP
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, PAL, BLACK, WHITE, RED, MAROON, GRAY, SILVER, NAVY, YELLOW, OLIVE  # noqa: E402


def icon():
    i = Icon()
    i.rect(4, 5, 27, 28, WHITE)
    i.frame(4, 5, 27, 28, BLACK)
    i.rect(5, 6, 26, 10, RED)
    i.rect(5, 11, 26, 11, MAROON)
    for x in (10, 21):
        i.rect(x, 2, x + 1, 8, GRAY)
        i.frame(x - 1, 2, x + 2, 8, BLACK)
    # the days: a 5 x 4 grid of small marks, one circled
    for r in range(4):
        for c in range(5):
            x, y = 7 + 4 * c, 14 + 3 * r
            i.rect(x, y, x + 1, y + 1, NAVY)
    i.ring(16, 18, 3, RED)
    # a shadow
    i.rect(6, 29, 28, 29, SILVER)
    i.rect(28, 7, 28, 29, SILVER)
    return i


# the bell: 16 x 16, '.' the window colour (white), others palette letters
BELL = [
    "................",
    "................",
    "................",
    "................",
    ".......k........",
    "......k.k.......",
    ".....k...k......",
    ".....k...k......",
    ".....k...k......",
    "....k.....k.....",
    "....kkkkkkk.....",
    ".......k........",
    "................",
    "................",
    "................",
    "................",
]
COLOURS = {'.': WHITE, 'k': BLACK, 'y': YELLOW, 'o': OLIVE}


def bell_bmp():
    """a 4-bit DIB file of the bell (bottom row first)"""
    rows = b''
    for line in reversed(BELL):
        px = [COLOURS[ch] for ch in line]
        rows += bytes((px[k] << 4) | px[k + 1] for k in range(0, 16, 2))
    pal = b''.join(struct.pack('<BBBB', b, g, r, 0) for r, g, b in PAL)
    info = struct.pack('<IiiHHIIiiII', 40, 16, 16, 1, 4, 0, len(rows), 0, 0, 16, 0)
    off = 14 + len(info) + len(pal)
    head = struct.pack('<2sIHHI', b'BM', off + len(rows), 0, 0, off)
    return head + info + pal + rows


if __name__ == '__main__':
    with open(sys.argv[1], 'wb') as f:
        f.write(icon().ico())
    with open(sys.argv[2], 'wb') as f:
        f.write(bell_bmp())
