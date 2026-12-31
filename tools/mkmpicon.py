#!/usr/bin/env python3
"""mkmpicon - w16 Media Player's icon (original art): a reel of film, a
strip running off it, a play sign before it. usage: mkmpicon.py OUT.ico"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, GRAY, SILVER, WHITE, TEAL, NAVY  # noqa: E402


def make():
    i = Icon()
    # the strip: along the bottom, with its holes
    i.rect(12, 22, 30, 29, BLACK)
    for x in range(14, 30, 4):
        i.rect(x, 23, x + 1, 23, WHITE)
        i.rect(x, 28, x + 1, 28, WHITE)
    for x in (13, 21):
        i.rect(x + 1, 25, x + 6, 26, SILVER)
    # the reel
    i.disc(12, 12, 11, SILVER)
    i.ring(12, 12, 11, BLACK)
    for x, y in ((12, 5), (12, 19), (5, 12), (19, 12)):
        i.disc(x, y, 3, TEAL)
        i.ring(x, y, 3, GRAY)
    i.disc(12, 12, 2, NAVY)
    # the play sign
    for k in range(6):
        i.rect(22 + k, 6 + k, 22 + k, 16 - k, NAVY)
    return i


open(sys.argv[1], 'wb').write(make().ico())
