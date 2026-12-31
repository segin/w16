#!/usr/bin/env python3
"""mkdwicon - w16 Dr. Watson's icon (original art): a page with lines and a
magnifying glass over a red spot. usage: mkdwicon.py OUT.ico"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, GRAY, SILVER, WHITE, RED, CYAN, OLIVE  # noqa: E402


def make():
    i = Icon()
    # the report
    i.rect(4, 2, 23, 29, BLACK)
    i.rect(5, 3, 22, 28, WHITE)
    for y in range(6, 27, 3):
        i.rect(7, y, 20 if y % 2 else 17, y, GRAY)
    # the glass, on what is wrong
    i.disc(19, 13, 7, SILVER)
    i.disc(19, 13, 5, CYAN)
    i.ring(19, 13, 7, BLACK)
    i.disc(19, 13, 2, RED)
    # its handle
    for k in range(7):
        i.rect(24 + k, 18 + k, 26 + k if k < 5 else 30, 19 + k, OLIVE)
    return i


open(sys.argv[1], 'wb').write(make().ico())
