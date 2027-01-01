#!/usr/bin/env python3
"""terminalicon - w16 Terminal's icon (our own design, ARCHITECTURE.md 6.8):
a screen with a prompt, and a serial plug on a cable below it.

usage: terminalicon.py OUT.ICO
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, SILVER, GRAY, LIME, WHITE, NAVY  # noqa: E402


def make():
    i = Icon()
    i.rect(2, 1, 29, 20, SILVER)
    i.frame(2, 1, 29, 20, BLACK)
    i.rect(3, 2, 28, 2, WHITE)
    i.rect(3, 2, 3, 19, WHITE)
    i.rect(5, 4, 26, 17, BLACK)
    i.text(7, 6, '>', LIME)
    i.rect(12, 10, 15, 10, LIME)
    i.rect(7, 13, 20, 13, LIME)
    i.rect(7, 15, 14, 15, LIME)
    i.rect(14, 21, 17, 22, GRAY)                # the cable, down and round
    i.line(15, 22, 15, 24, NAVY)
    i.line(16, 22, 16, 24, NAVY)
    i.poly([(6, 24), (25, 24), (23, 30), (8, 30)], SILVER, BLACK)
    for x in range(10, 23, 3):
        i.set(x, 26, BLACK)
        i.set(x + 1, 28, BLACK)
    return i


if __name__ == '__main__':
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())
