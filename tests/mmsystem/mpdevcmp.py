#!/usr/bin/env python3
"""mpdevcmp - what two Media Players told the same pretended devices.

usage: mpdevcmp.py REFDIR OURDIR    (tests/mmsystem/mpdev.sh)

The driver's records (mpt.txt) are compared without the time (told). How often the device was asked is told apart: the usual
time between two such questions, in front, in the background, and the
longest silence (an icon).
"""
import collections
import difflib
import os
import sys


def read(d):
    try:
        return [l.split(None, 1) for l in open(os.path.join(d, 'mpt.txt'), encoding='latin-1').read().splitlines() if l]
    except OSError:
        sys.exit('no record in ' + d)


def told(lines):
    """The commands. A look at the device (mode, position) counts only when it shows something new. The mode asked for
    twice is once: the second is MMSYSTEM's, for the title's word, which 3.1's player keeps between two devices. Never's
    after its time formats are left out: 3.1's player goes on looking at it behind the message, w16's has closed it."""
    out, look, skip = [], None, False
    c = [l[1].strip() for l in lines]
    i = 0
    while i < len(c):
        if skip and not c[i].startswith('N close'):
            i += 1
            continue
        skip = c[i] == 'N format 3 0'
        if ' mode ' in c[i]:
            this = [c[i]]
            while i < len(c) and c[i] == this[0]:
                i += 1
            if i < len(c) and ' position ' in c[i]:
                this.append(c[i])
                i += 1
            if this != look:
                out += this
            look = this
        else:
            out.append(c[i])
            i += 1
    return out


def rates(lines):
    """the times between two looks, by how often they come, and the longest silence"""
    t = [int(l[0]) for l in lines if ' mode ' in l[1]]
    gaps = [b - a for a, b in zip(t, t[1:])]
    n = collections.Counter('front' if 400 <= g <= 700 else 'behind' if 1900 <= g <= 2500 else 'other' for g in gaps)
    return n['front'], n['behind'], max(gaps)


ref, our = read(sys.argv[1]), read(sys.argv[2])
a, b = told(ref), told(our)
diff = list(difflib.unified_diff(a, b, 'Windows 3.1', 'w16', lineterm='', n=2))
print('\n'.join(diff))
ra, rb = rates(ref), rates(our)
print('commands: %d and %d; asked every 0.5 s %d and %d times, every 2 s %d and %d times; longest silence %d and %d ms'
      % (len(a), len(b), ra[0], rb[0], ra[1], rb[1], ra[2], rb[2]))
for x, y in zip(ra[:2], rb[:2]):
    if abs(x - y) > max(3, x // 10):
        print('not asked as often')
        diff = True
sys.exit(1 if diff else 0)
