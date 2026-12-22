#!/usr/bin/env python3
"""printmanicon - w16 Print Manager's icon (our own design, ARCHITECTURE.md
6.8): three sheets waiting in a pile on the left, a desktop printer on the
right with a sheet coming out of it.

usage: printmanicon.py OUT.ICO
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, WHITE, GRAY, SILVER, NAVY, LIME, TEAL  # noqa: E402


def sheet(i, x, y, w, h, lines):
    """a sheet of paper with lines of text"""
    i.rect(x, y, x + w, y + h, BLACK)
    i.rect(x + 1, y + 1, x + w - 1, y + h - 1, WHITE)
    for k in range(lines):
        i.rect(x + 2, y + 3 + 2 * k, x + w - 2 - (k % 2), y + 3 + 2 * k, NAVY)


def make():
    i = Icon()
    # the queue: three sheets, one behind the other
    sheet(i, 6, 1, 9, 12, 0)
    sheet(i, 4, 3, 9, 12, 0)
    sheet(i, 2, 5, 9, 12, 4)
    # the printer
    i.rect(10, 17, 30, 27, BLACK)
    i.rect(11, 18, 29, 26, SILVER)
    i.rect(11, 24, 29, 26, GRAY)
    i.rect(26, 20, 27, 21, LIME)
    i.rect(13, 22, 24, 22, BLACK)
    # paper in at the back, a page out at the front
    i.rect(14, 11, 26, 17, BLACK)
    i.rect(15, 12, 25, 17, WHITE)
    i.rect(13, 25, 24, 31, BLACK)
    i.rect(14, 23, 23, 30, WHITE)
    i.rect(16, 25, 21, 25, TEAL)
    i.rect(16, 27, 20, 27, TEAL)
    return i


def main():
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())


if __name__ == '__main__':
    main()
