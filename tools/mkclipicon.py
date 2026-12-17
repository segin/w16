#!/usr/bin/env python3
"""mkclipicon - draw w16 Clipboard Viewer's icon (original artwork) and
write it as a Windows 3.x .ICO file (32x32, 16 colours).

The design is our own: a brown clipboard with a silver clip at its top
holding a white sheet with a few navy lines of writing.

usage: mkclipicon.py OUT.ICO
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, NAVY, SILVER, GRAY, WHITE, MAROON, OLIVE  # noqa: E402


def make():
    ic = Icon()
    # the board, with a shadow on the right and bottom
    ic.rect(6, 4, 25, 30, OLIVE)
    ic.frame(5, 3, 26, 31, BLACK)
    ic.rect(27, 5, 27, 31, GRAY)
    ic.rect(7, 31, 27, 31, GRAY)
    ic.rect(6, 4, 25, 4, MAROON)
    # the sheet
    ic.rect(8, 7, 23, 28, WHITE)
    ic.frame(8, 7, 23, 28, BLACK)
    for y in (12, 15, 18, 21, 24):
        ic.rect(10, y, 21 if y != 24 else 16, y, NAVY)
    # the clip
    ic.rect(11, 1, 20, 5, SILVER)
    ic.frame(11, 1, 20, 5, BLACK)
    ic.rect(14, 2, 17, 2, GRAY)
    return ic


def main():
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())


if __name__ == '__main__':
    main()
