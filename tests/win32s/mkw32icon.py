#!/usr/bin/env python3
"""mkw32icon - W32ICON's icon (tests/win32s/w32icon.c): one group of three
32 x 32 images, each its own colour in the middle so that a screen shows
which one a display got: monochrome (black), 16 colours (red), 256 colours
(green); each with a white border two pixels wide and its top-left 8 x 8
transparent (the AND mask).

usage: mkw32icon.py OUT.ICO
"""
import struct
import sys

W = H = 32


def image(bpp, colour):
    """An icon image (BITMAPINFOHEADER, colour table, XOR bits, AND bits)."""
    ncol = 1 << bpp
    pal = [(0, 0, 0)] * ncol
    pal[0] = (0, 0, 0)
    pal[1] = (255, 255, 255)
    if bpp > 1:
        pal[2] = colour
    centre = 0 if bpp == 1 else 2
    rows = []
    for y in range(H):              # bottom-up
        yy = H - 1 - y
        px = []
        for x in range(W):
            border = x < 2 or yy < 2 or x >= W - 2 or yy >= H - 2
            px.append(1 if border else centre)
        if bpp == 1:
            b = bytearray(4)
            for x, v in enumerate(px):
                if v:
                    b[x // 8] |= 0x80 >> (x % 8)
        elif bpp == 4:
            b = bytearray(16)
            for x, v in enumerate(px):
                b[x // 2] |= v << (4 if x % 2 == 0 else 0)
        else:
            b = bytearray(px)
        rows.append(bytes(b))
    xor = b''.join(rows)
    androws = []
    for y in range(H):
        yy = H - 1 - y
        b = bytearray(4)
        for x in range(W):
            if x < 8 and yy < 8:
                b[x // 8] |= 0x80 >> (x % 8)
        androws.append(bytes(b))
    andb = b''.join(androws)
    hdr = struct.pack('<IiiHHIIiiII', 40, W, H * 2, 1, bpp, 0, len(xor) + len(andb), 0, 0, ncol, 0)
    ctab = b''.join(struct.pack('BBBB', b, g, r, 0) for r, g, b in pal)
    return hdr + ctab + xor + andb, ncol


imgs = [image(1, (0, 0, 0)), image(4, (255, 0, 0)), image(8, (0, 255, 0))]
out = struct.pack('<HHH', 0, 1, len(imgs))
off = 6 + 16 * len(imgs)
for (data, ncol), bpp in zip(imgs, (1, 4, 8)):
    out += struct.pack('<BBBBHHII', W, H, ncol if ncol < 256 else 0, 0, 1, bpp, len(data), off)
    off += len(data)
for data, _ in imgs:
    out += data
open(sys.argv[1], 'wb').write(out)
