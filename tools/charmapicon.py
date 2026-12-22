#!/usr/bin/env python3
"""charmapicon - w16 Character Map's icon (our own design, ARCHITECTURE.md
6.8): a small grid of character cells with one cell raised and enlarged,
an "Ag" in it.

usage: charmapicon.py OUT.ICO
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, WHITE, GRAY, NAVY, TEAL  # noqa: E402


def make():
    i = Icon()
    # the grid: 4 x 4 cells of 6 pixels, black lines on white
    i.rect(2, 8, 26, 29, WHITE)
    for k in range(5):
        i.rect(2 + 6 * k, 8, 2 + 6 * k, 29, BLACK)
    for k in range(4):
        i.rect(2, 8 + 7 * k, 26, 8 + 7 * k, BLACK)
    i.rect(2, 29, 26, 29, BLACK)
    for x, y in ((4, 11), (10, 18), (16, 25), (22, 11), (4, 25), (16, 11)):
        i.rect(x, y, x + 2, y + 2, GRAY)
    # the raised cell: a white box with a shadow, a large letter in it
    i.rect(12, 1, 29, 18, BLACK)
    i.rect(13, 2, 28, 17, WHITE)
    i.rect(30, 3, 31, 20, BLACK)
    i.rect(14, 19, 31, 20, BLACK)
    # an "A" (navy) and a small "g" (teal)
    for y in range(4, 15):
        d = (y - 4) // 2
        i.set(18 - d, y, NAVY)
        i.set(19 + d, y, NAVY)
    i.rect(16, 11, 21, 11, NAVY)
    i.rect(23, 10, 26, 10, TEAL)
    i.rect(23, 11, 23, 13, TEAL)
    i.rect(26, 11, 26, 16, TEAL)
    i.rect(23, 13, 26, 13, TEAL)
    i.rect(23, 16, 26, 16, TEAL)
    return i


def main():
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())


if __name__ == '__main__':
    main()
