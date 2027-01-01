#!/usr/bin/env python3
"""mineart - w16 Minesweeper's pictures (our own design, ARCHITECTURE.md
6.8): the cells, the counters' digits and the face button, each as a strip
from top to bottom in colour and in black and white, and the icon.

usage: mineart.py OUTDIR    writes cells, digits, faces (.bmp; cellsm,
                            digitsm, facesm the black and white ones),
                            winmine.ico
"""
import os
import struct
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import (Icon, PAL, BLACK, MAROON, GREEN, NAVY, TEAL, SILVER, GRAY,  # noqa: E402
                     RED, YELLOW, BLUE, WHITE)


class Pic:
    def __init__(self, w, h, c):
        self.w, self.h = w, h
        self.px = [[c] * w for _ in range(h)]

    def set(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y][x] = c

    def rect(self, x0, y0, x1, y1, c):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.set(x, y, c)

    def dither(self, x0, y0, x1, y1, a, b):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.set(x, y, a if (x + y) & 1 else b)

    def rows(self, x0, y0, rows, colours):
        """a drawing in letters: colours gives each its colour"""
        for y, r in enumerate(rows):
            for x, ch in enumerate(r):
                if ch in colours:
                    self.set(x0 + x, y0 + y, colours[ch])


def strip(name, pics):
    """the pictures one below the other, as a 16-colour .BMP"""
    w, rows = pics[0].w, [r for p in pics for r in p.px]
    pitch = (w * 4 + 31) // 32 * 4
    bits = b''
    for r in reversed(rows):
        b = bytearray(pitch)
        for x, c in enumerate(r):
            b[x // 2] |= c << (0 if x & 1 else 4)
        bits += bytes(b)
    head = struct.pack('<IiiHHIIiiII', 40, w, len(rows), 1, 4, 0, len(bits), 0, 0, 0, 0)
    pal = b''.join(struct.pack('<4B', b, g, r, 0) for r, g, b in PAL)
    with open(name, 'wb') as f:
        f.write(struct.pack('<2sIHHI', b'BM', 14 + 40 + 64 + len(bits), 0, 0, 14 + 40 + 64))
        f.write(head + pal + bits)


# ---- the cells ----

NUMBERS = [
    ['...##...', '..###...', '.####...', '...##...', '...##...', '...##...', '...##...', '...##...', '.######.', '.######.'],
    ['.######.', '########', '##....##', '......##', '....####', '..####..', '####....', '##......', '########', '########'],
    ['#######.', '########', '......##', '......##', '..#####.', '..#####.', '......##', '......##', '########', '#######.'],
    ['....###.', '...####.', '..##.##.', '.##..##.', '##...##.', '########', '########', '.....##.', '.....##.', '.....##.'],
    ['########', '########', '##......', '##......', '#######.', '########', '......##', '......##', '########', '#######.'],
    ['.######.', '#######.', '##......', '##......', '#######.', '########', '##....##', '##....##', '########', '.######.'],
    ['########', '########', '......##', '.....##.', '.....##.', '....##..', '....##..', '...##...', '...##...', '...##...'],
    ['.######.', '########', '##....##', '##....##', '.######.', '.######.', '##....##', '##....##', '########', '.######.'],
]
NUMBER_COLOURS = [BLUE, GREEN, RED, NAVY, MAROON, TEAL, BLACK, GRAY]
QUERY = ['.#####.', '##...##', '##...##', '....##.', '...##..', '...##..', '.......', '...##..', '...##..']
MINE = [                                # o: where light falls on it
    '......#......',
    '......#......',
    '..#.#####.#..',
    '...#######...',
    '..#########..',
    '..##oo#####..',
    '####oo#######',
    '..#########..',
    '..#########..',
    '...#######...',
    '..#.#####.#..',
    '......#......',
    '......#......',
]
FLAG = [                                # r the cloth, # the pole and its foot
    '....rr...',
    '..rrrr...',
    'rrrrrr...',
    '..rrrr...',
    '....rr...',
    '.....#...',
    '.....#...',
    '...####..',
    '.########',
    '.########',
]


def flat(mono, c=None):
    if mono:
        p = Pic(16, 16, WHITE if c is None else c)
        p.rect(0, 15, 15, 15, BLACK)
        p.rect(15, 0, 15, 15, BLACK)
    else:
        p = Pic(16, 16, SILVER if c is None else c)
        p.rect(0, 0, 15, 0, GRAY)
        p.rect(0, 0, 0, 15, GRAY)
    return p


def raised(mono, w=16, h=16):
    p = Pic(w, h, SILVER)
    if mono:
        p.dither(0, 0, w - 1, h - 1, BLACK, WHITE)
    for i in range(2):
        if not (mono and i):
            p.rect(i, i, w - 1 - i, i, WHITE)
            p.rect(i, i, i, h - 1 - i, WHITE)
        p.rect(i + 1, h - 1 - i, w - 1 - i, h - 1 - i, BLACK if mono else GRAY)
        p.rect(w - 1 - i, i + 1, w - 1 - i, h - 1 - i, BLACK if mono else GRAY)
    return p


def cells(mono):
    """in the order of winmine.h's CELL_*: open 0 to 8, a pressed question
    mark, mine, wrong flag, the mine that went off, question mark, flag,
    covered"""
    d = 0 if mono else 1                # (the grid's line is left and above, or right and below)
    out = [flat(mono)]
    for n in range(8):
        p = flat(mono)
        p.rows(3 + d, 2 + d, NUMBERS[n], {'#': BLACK if mono else NUMBER_COLOURS[n]})
        out.append(p)
    p = flat(mono)
    p.rows(4 + d, 3 + d, QUERY, {'#': BLACK})
    out.append(p)
    p = flat(mono)
    p.rows(1 + d, 1 + d, MINE, {'#': BLACK, 'o': WHITE})
    out.append(p)
    p = flat(mono)
    p.rows(1 + d, 1 + d, MINE, {'#': BLACK, 'o': WHITE})
    for i in range(13):
        for k in (0, 1):
            p.set(1 + d + i + k, 1 + d + i, WHITE if mono else RED)
            p.set(1 + d + 12 - i + k, 1 + d + i, WHITE if mono else RED)
        if mono:
            p.set(3 + i, 1 + i, BLACK)
            p.set(12 - i, 1 + i, BLACK)
    out.append(p)
    p = flat(mono, BLACK if mono else RED)
    p.rows(1 + d, 1 + d, MINE, {'#': WHITE if mono else BLACK, 'o': BLACK if mono else WHITE})
    out.append(p)
    p = raised(mono)
    if mono:
        p.rect(4, 2, 12, 12, WHITE)
    p.rows(5 if mono else 4, 3, QUERY, {'#': BLACK})
    out.append(p)
    p = raised(mono)
    if mono:
        p.rect(2, 2, 12, 12, WHITE)
    p.rows(3, 3, FLAG, {'#': BLACK, 'r': BLACK if mono else RED})
    out.append(p)
    out.append(raised(mono))
    return out


# ---- the counters' digits: seven bars ----

# a top, g middle, d bottom: lines (x0, y, x1); f b above, e c below at the sides
BARS = {'a': [(2, 1, 10), (3, 2, 9), (4, 3, 8)], 'd': [(4, 19, 8), (3, 20, 9), (2, 21, 10)],
        'g': [(4, 10, 8), (3, 11, 9), (4, 12, 8)]}
LIT = ['abcdef', 'bc', 'abdeg', 'abcdg', 'bcfg', 'acdfg', 'acdefg', 'abc', 'abcdefg', 'abcdfg', '', 'g']


def digit(lit, mono):
    p = Pic(13, 23, BLACK)

    def dot(x, y, on):
        if on:
            p.set(x, y, WHITE if mono else RED)
        elif not mono and (x + y) & 1:
            p.set(x, y, MAROON)
    for k, lines in BARS.items():
        for x0, y, x1 in lines:
            for x in range(x0, x1 + 1):
                dot(x, y, k in lit)
    for k, right, top in ('f', 0, 2), ('b', 1, 2), ('e', 0, 12), ('c', 1, 12):
        for i in range(3):              # three columns, the inner ones shorter
            for y in range(top + i, top + 9 - i):
                dot(11 - i if right else 1 + i, y, k in lit)
    return p


# ---- the face ----

SMILE, CAREFUL, DEAD, COOL, PRESSED = range(5)


def face(kind, mono):
    if kind == PRESSED:
        p = Pic(24, 24, SILVER)
        if mono:
            p.dither(0, 0, 23, 23, BLACK, WHITE)
        p.rect(0, 0, 23, 0, BLACK if mono else GRAY)
        p.rect(0, 0, 0, 23, BLACK if mono else GRAY)
    else:
        p = raised(mono, 24, 24)
    o = 1 if kind == PRESSED else 0
    for y in range(24):                 # the disc, its middle between two pixels
        for x in range(24):
            r = (2 * x - 23) ** 2 + (2 * y - 23) ** 2
            if r <= 314:
                p.set(x + o, y + o, (WHITE if mono else YELLOW) if r <= 250 else BLACK)
    dots = {
        SMILE: ([(8, 9), (9, 9), (8, 10), (9, 10), (14, 9), (15, 9), (14, 10), (15, 10)],
                [(7, 13), (8, 14), (9, 15), (10, 16), (11, 16), (12, 16), (13, 16), (14, 15), (15, 14), (16, 13)]),
        CAREFUL: ([(8, 8), (9, 8), (7, 9), (8, 9), (9, 9), (10, 9), (8, 10), (9, 10),
                   (14, 8), (15, 8), (13, 9), (14, 9), (15, 9), (16, 9), (14, 10), (15, 10)],
                  [(11, 13), (12, 13), (10, 14), (13, 14), (10, 15), (13, 15), (10, 16), (13, 16), (11, 17), (12, 17)]),
        DEAD: ([(7, 8), (9, 8), (8, 9), (7, 10), (9, 10), (14, 8), (16, 8), (15, 9), (14, 10), (16, 10)],
               [(8, 16), (9, 15), (10, 14), (11, 14), (12, 14), (13, 14), (14, 15), (15, 16)]),
        COOL: ([(x, 8) for x in range(5, 19)] + [(x, y) for y in (9, 10) for x in (7, 8, 9, 10, 13, 14, 15, 16)]
               + [(8, 11), (9, 11), (14, 11), (15, 11)],
               [(8, 15), (9, 16), (10, 16), (11, 16), (12, 16), (13, 16), (14, 16), (15, 15)]),
    }
    dots[PRESSED] = dots[SMILE]
    for part in dots[kind]:
        for x, y in part:
            p.set(x + o, y + o, BLACK)
    return p


def icon():
    i = Icon()
    i.line(15, 1, 15, 30, BLACK)
    i.line(16, 1, 16, 30, BLACK)
    i.line(1, 15, 30, 15, BLACK)
    i.line(1, 16, 30, 16, BLACK)
    for d in (0, 1):
        i.line(5 + d, 5, 26, 26 - d, BLACK)
        i.line(26 - d, 5, 5, 26 - d, BLACK)
    for y in range(32):
        for x in range(32):
            r = (2 * x - 31) ** 2 + (2 * y - 31) ** 2
            if r <= 21 * 21:            # lighter towards the upper left
                i.set(x, y, BLACK if r > 18 * 18 else GRAY if (x - 12) ** 2 + (y - 12) ** 2 <= 26 else BLACK)
    i.rect(10, 11, 12, 12, WHITE)
    i.rect(11, 10, 12, 10, WHITE)
    i.rect(10, 13, 11, 13, SILVER)
    i.rect(13, 10, 13, 11, SILVER)
    return i


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for m, mono in ('', False), ('m', True):
        strip(os.path.join(out, 'cells%s.bmp' % m), cells(mono))
        strip(os.path.join(out, 'digits%s.bmp' % m), [digit(x, mono) for x in LIT])
        strip(os.path.join(out, 'faces%s.bmp' % m), [face(k, mono) for k in range(5)])
    with open(os.path.join(out, 'winmine.ico'), 'wb') as f:
        f.write(icon().ico())


if __name__ == '__main__':
    main()
