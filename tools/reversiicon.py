#!/usr/bin/env python3
"""reversiicon - w16 Reversi's icon (our own design, ARCHITECTURE.md 6.8):
a corner of the green board, a black piece and a white one half turned
over between them.

usage: reversiicon.py OUT.ICO
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, WHITE, GREEN, GRAY, SILVER  # noqa: E402


def disc(i, cx, cy, rx, ry, col, edge):
    """a piece, rx by ry, with its edge"""
    for y in range(-ry, ry + 1):
        for x in range(-rx, rx + 1):
            d = (x * x) * ry * ry + (y * y) * rx * rx
            if d <= rx * rx * ry * ry:
                inner = (x * x) * (ry - 1) ** 2 + (y * y) * (rx - 1) ** 2 <= ((rx - 1) * (ry - 1)) ** 2
                i.set(cx + x, cy + y, col if inner else edge)


def make():
    i = Icon()
    i.rect(1, 1, 30, 30, BLACK)
    i.rect(2, 2, 29, 29, GREEN)
    i.rect(15, 2, 16, 29, BLACK)
    i.rect(2, 15, 29, 16, BLACK)
    disc(i, 8, 8, 6, 6, BLACK, BLACK)
    i.rect(5, 5, 7, 5, GRAY)
    i.rect(5, 5, 5, 7, GRAY)
    disc(i, 23, 23, 6, 6, WHITE, BLACK)
    disc(i, 23, 8, 3, 6, SILVER, BLACK)        # turning over
    disc(i, 8, 23, 6, 6, WHITE, BLACK)
    return i


def main():
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())


if __name__ == '__main__':
    main()
