#!/usr/bin/env python3
"""mksricon - w16 Sound Recorder's icon (original art): a microphone on a
stand before a sound wave. usage: mksricon.py OUT.ico"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, GRAY, SILVER, WHITE, LIME, GREEN, NAVY  # noqa: E402


def make():
    i = Icon()
    # the wave: a green trace on a dark screen
    i.rect(1, 3, 30, 17, BLACK)
    i.frame(1, 3, 30, 17, GRAY)
    ys = [10, 8, 6, 5, 6, 9, 12, 14, 15, 13, 10, 7, 5, 6, 8, 10, 12, 13, 12, 10, 9, 8, 8, 9, 10, 11, 11, 10]
    for x, y in enumerate(ys):
        i.set(2 + x, y, LIME)
    i.rect(2, 10, 29, 10, GREEN)
    # the microphone: a head, a neck, a stand
    i.disc(16, 19, 4, SILVER)
    i.ring(16, 19, 4, BLACK)
    for y in (17, 19, 21):
        i.rect(13, y, 19, y, GRAY)
    i.rect(15, 24, 17, 27, GRAY)
    i.frame(15, 24, 17, 27, BLACK)
    i.rect(10, 28, 22, 30, NAVY)
    i.frame(10, 28, 22, 30, BLACK)
    i.set(14, 17, WHITE)
    return i


open(sys.argv[1], 'wb').write(make().ico())
