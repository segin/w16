#!/usr/bin/env python3
"""savericons - draw the icons of w16's Flying Windows, Marquee and Mystify
screen savers (our own artwork, ARCHITECTURE.md 6.8): the monitor of
tools/starsicon.py with each saver's picture on its screen.

usage: savericons.py flywin|marque|myst OUT.ICO
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, GRAY, SILVER, WHITE, TEAL, CYAN, NAVY, RED, YELLOW, LIME, FUCHSIA  # noqa: E402


def monitor():
    i = Icon()
    i.slab(5, 24, 18, NAVY, CYAN, TEAL)         # the stand
    i.rect(2, 2, 29, 22, BLACK)                 # the case
    i.rect(3, 3, 28, 21, SILVER)
    i.frame(3, 3, 28, 21, GRAY)
    i.rect(5, 5, 26, 19, BLACK)                 # the screen
    return i


def line(i, x0, y0, x1, y1, c):
    n = max(abs(x1 - x0), abs(y1 - y0))
    for k in range(n + 1):
        i.set(x0 + round((x1 - x0) * k / n), y0 + round((y1 - y0) * k / n), c)


def flywin(i):
    for x, y, w, h, c in ((6, 6, 7, 6, YELLOW), (18, 7, 5, 4, RED), (15, 12, 10, 7, WHITE), (8, 14, 4, 3, LIME)):
        i.frame(x, y, x + w - 1, y + h - 1, c)
        i.rect(x, y, x + w - 1, y + 1, c)


def marque(i):
    for y, row in enumerate(("#...#..#...###", "#...#.##..#...", "#.#.#..#..###.", "#.#.#..#..#..#", ".#.#..###..##.")):
        for x, c in enumerate(row):
            if c == '#':
                i.set(9 + x, 9 + y, FUCHSIA)
    for x in range(6, 26, 3):
        i.set(x, 17, GRAY)


def myst(i):
    for d, c in ((0, TEAL), (2, CYAN)):
        p = ((7 + d, 17), (10 + d, 6 + d), (22, 9 + d), (15 + d, 17 - d))
        for k in range(4):
            line(i, *p[k], *p[(k + 1) % 4], c)
    line(i, 13, 7, 24, 16, YELLOW)
    line(i, 24, 16, 24, 6, YELLOW)
    line(i, 24, 6, 13, 7, YELLOW)


def main():
    i = monitor()
    {'flywin': flywin, 'marque': marque, 'myst': myst}[sys.argv[1]](i)
    with open(sys.argv[2], 'wb') as f:
        f.write(i.ico())


if __name__ == '__main__':
    main()
