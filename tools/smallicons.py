#!/usr/bin/env python3
"""smallicons - icons of w16's small programs, drawn here (our own designs,
ARCHITECTURE.md 6.8): winver, w16's stacked slabs with a sheet's number;
sysedit, three sheets of settings; sheet, one of them; telnet, a terminal's
screen with a prompt and a line that goes out to the world; ftp, two sheets
that change places.

usage: smallicons.py NAME OUT.ICO
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, WHITE, BLUE, TEAL, SILVER, GRAY, NAVY  # noqa: E402


def slab(i, y, top, side):
    """one of the logo's slabs, its upper corner at y"""
    i.poly([(16, y), (30, y + 6), (16, y + 12), (2, y + 6)], top, BLACK)
    i.poly([(2, y + 6), (16, y + 12), (16, y + 15), (2, y + 9)], side, BLACK)
    i.poly([(16, y + 12), (30, y + 6), (30, y + 9), (16, y + 15)], side, BLACK)


def page(i, x, y, w, h, lines):
    """a sheet of settings: a section in brackets, then keys and values"""
    i.rect(x, y, x + w, y + h, WHITE)
    i.frame(x, y, x + w, y + h, BLACK)
    i.rect(x + 2, y + 2, x + w - 6, y + 3, NAVY)
    for n in range(lines):
        i.rect(x + 2, y + 6 + 3 * n, x + 6, y + 6 + 3 * n, TEAL)
        i.rect(x + 8, y + 6 + 3 * n, x + w - 3, y + 6 + 3 * n, GRAY)


def make(name):
    i = Icon()
    if name == 'winver':
        slab(i, 15, BLUE, NAVY)
        slab(i, 8, TEAL, GRAY)
        slab(i, 1, WHITE, SILVER)
    elif name == 'sysedit':
        page(i, 11, 1, 19, 19, 4)
        page(i, 6, 6, 19, 19, 4)
        page(i, 1, 11, 19, 19, 4)
    elif name == 'telnet':
        i.rect(2, 3, 24, 19, SILVER)
        i.frame(2, 3, 24, 19, BLACK)
        i.rect(5, 6, 21, 16, NAVY)
        i.rect(7, 8, 8, 8, WHITE)
        i.rect(8, 9, 9, 9, WHITE)
        i.rect(7, 10, 8, 10, WHITE)
        i.rect(11, 11, 15, 11, TEAL)
        i.rect(8, 20, 18, 21, GRAY)
        i.rect(4, 22, 22, 25, SILVER)
        i.frame(4, 22, 22, 25, BLACK)
        i.rect(23, 24, 28, 24, BLACK)
        i.rect(28, 12, 28, 24, BLACK)
        i.poly([(25, 12), (28, 8), (31, 12)], BLUE, BLACK)
    elif name == 'ftp':
        page(i, 1, 1, 14, 18, 3)
        page(i, 16, 12, 14, 18, 3)
        i.poly([(17, 6), (23, 6), (23, 3), (29, 8), (23, 11), (23, 9), (17, 9)], BLUE, BLACK)
        i.poly([(14, 23), (8, 23), (8, 20), (2, 25), (8, 29), (8, 26), (14, 26)], TEAL, BLACK)
    else:
        page(i, 5, 2, 21, 27, 7)
    return i


if __name__ == '__main__':
    with open(sys.argv[2], 'wb') as f:
        f.write(make(sys.argv[1]).ico())
