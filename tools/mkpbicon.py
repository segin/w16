#!/usr/bin/env python3
"""mkpbicon - w16 Paintbrush's icon: our own artwork (ARCHITECTURE.md 6.8),
drawn with mkicons.Icon. An artist's palette with dabs of colour and its
thumb hole, a brush lying across it.

usage: mkpbicon.py OUT.ICO
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, WHITE, RED, YELLOW, BLUE, LIME, OLIVE, MAROON, SILVER  # noqa: E402


def make():
    i = Icon()
    # the palette: a wide oval, its thumb hole at the lower left
    i.disc(14, 17, 12, OLIVE)
    i.disc(14, 17, 11, YELLOW)
    i.ring(14, 17, 12, BLACK)
    i.disc(8, 22, 3, WHITE)
    i.ring(8, 22, 3, BLACK)
    # dabs of paint
    for (x, y, c) in ((10, 11, RED), (16, 9, BLUE), (21, 13, LIME), (21, 20, MAROON)):
        i.disc(x, y, 2, c)
    # the brush, from the upper right down to the middle
    i.line(30, 1, 17, 16, BLACK)
    i.line(31, 2, 18, 17, MAROON)
    i.disc(16, 18, 2, BLACK)
    i.set(15, 19, SILVER)
    return i


if __name__ == '__main__':
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())
