#!/usr/bin/env python3
"""setupicon - draw the icon of w16's Setup (original artwork) and write it
as a Windows 3.x .ICO file (32x32, 16 colours): a computer with a diskette
before it.

usage: setupicon.py OUT.ICO
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, NAVY, SILVER, GRAY, WHITE, TEAL  # noqa: E402


def make():
    """@brief Draw it. @return the icon"""
    ic = Icon()
    ic.rect(4, 2, 25, 18, SILVER)       # the screen
    ic.frame(4, 2, 25, 18, BLACK)
    ic.rect(7, 5, 22, 15, TEAL)
    ic.frame(7, 5, 22, 15, GRAY)
    ic.rect(9, 7, 14, 8, WHITE)
    ic.rect(2, 20, 27, 26, SILVER)      # the box below it
    ic.frame(2, 20, 27, 26, BLACK)
    ic.rect(5, 23, 11, 23, GRAY)
    ic.rect(16, 16, 30, 30, NAVY)       # the diskette
    ic.frame(16, 16, 30, 30, BLACK)
    ic.rect(19, 17, 27, 21, SILVER)
    ic.rect(24, 18, 25, 20, BLACK)
    ic.rect(19, 24, 27, 29, WHITE)
    ic.rect(20, 26, 26, 26, GRAY)
    return ic


if __name__ == '__main__':
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())
