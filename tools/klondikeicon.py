#!/usr/bin/env python3
"""klondikeicon - w16 Klondike's icon (our own design, ARCHITECTURE.md
6.8): two cards, one face down, one with a red heart, on a teal felt
corner.

usage: klondikeicon.py OUT.ICO
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, WHITE, TEAL, RED, BLUE, NAVY  # noqa: E402


def heart(i, cx, cy):
    """a small heart centred near cx, cy"""
    for dy, (a, b) in enumerate(((-3, -1), (1, 3), (-4, 4), (-4, 4), (-3, 3),
                                 (-2, 2), (-1, 1), (0, 0))):
        if dy == 0:
            i.rect(cx - 3, cy - 3, cx - 1, cy - 3, RED)
            i.rect(cx + 1, cy - 3, cx + 3, cy - 3, RED)
        else:
            i.rect(cx + a, cy - 3 + dy, cx + b, cy - 3 + dy, RED)


def make():
    i = Icon()
    i.poly([(0, 31), (31, 31), (31, 20)], TEAL)
    # the face-down card behind
    i.rect(3, 2, 19, 25, BLACK)
    i.rect(4, 3, 18, 24, WHITE)
    for y in range(5, 23):
        for x in range(6, 17):
            i.set(x, y, BLUE if (x + y) % 4 < 2 else NAVY)
    # the face-up card in front
    i.rect(11, 7, 28, 30, BLACK)
    i.rect(12, 8, 27, 29, WHITE)
    heart(i, 20, 18)
    i.rect(14, 10, 14, 13, RED)               # its corner index, a bar
    i.rect(25, 24, 25, 27, RED)
    return i


def main():
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())


if __name__ == '__main__':
    main()
