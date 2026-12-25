#!/usr/bin/env python3
"""recordericon - w16 Recorder's icon (our own design, ARCHITECTURE.md 6.8):
a key and a mouse pointer on a strip of tape, a red recording lamp.

usage: recordericon.py OUT.ICO
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import Icon, BLACK, WHITE, GRAY, NAVY, TEAL, RED  # noqa: E402


def make():
    i = Icon()
    # the strip of tape, with holes along its edges
    i.rect(0, 20, 31, 30, BLACK)
    i.rect(0, 23, 31, 27, TEAL)
    for x in range(1, 32, 4):
        i.rect(x, 21, x + 1, 21, WHITE)
        i.rect(x, 29, x + 1, 29, WHITE)
    # a key of the keyboard
    i.rect(2, 3, 16, 17, BLACK)
    i.rect(3, 4, 15, 16, GRAY)
    i.rect(5, 5, 13, 12, WHITE)
    for k in range(4):                  # an R on it
        i.set(7, 6 + k, NAVY)
    i.set(7, 10, NAVY)
    i.rect(8, 6, 10, 6, NAVY)
    i.set(10, 7, NAVY)
    i.rect(8, 8, 9, 8, NAVY)
    i.set(9, 9, NAVY)
    i.set(10, 10, NAVY)
    # a pointer
    for k in range(9):
        i.rect(19, 6 + k, 19 + k, 6 + k, BLACK)
    for k in range(1, 7):
        i.rect(20, 7 + k, 20 + k - 1, 7 + k, WHITE)
    i.rect(22, 15, 24, 18, BLACK)
    # the lamp
    i.rect(26, 2, 29, 5, RED)
    i.rect(27, 1, 28, 6, RED)
    i.rect(25, 3, 30, 4, RED)
    i.set(27, 2, WHITE)
    return i


def main():
    with open(sys.argv[1], 'wb') as f:
        f.write(make().ico())


if __name__ == '__main__':
    main()
