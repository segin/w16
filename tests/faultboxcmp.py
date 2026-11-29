#!/usr/bin/env python3
"""faultboxcmp.py REFDIR DIR: TK85's screens (tests/faultbox.sh) on w16's
install tree against 3.1's, where the tree's own fonts and pointer keep
them from comparing pixel for pixel: for every NN-*.png of REFDIR, DIR's
must have the same error box (its dark blue frame's rectangle, or none),
the same push buttons in it (their black borders' rectangles) and the same
case window behind it (TK85A's frame there or not). Prints what differs;
exit status 1 then.
faultboxcmp.py --box REF.png PNG: one screen's box and buttons against
3.1's (tests/acroread.sh -2)."""
import glob
import os
import sys

from PIL import Image

BLUE = (0, 0, 170)
BLACK = (0, 0, 0)


def features(path):
    im = Image.open(path).convert('RGB')
    px = im.load()
    w, h = im.size
    # the box's frame: the rows below the top windows' captions with a run
    # of dark blue 300 pixels or more long (its top and bottom band)
    rows = []
    for y in range(120, h):
        x = 0
        while x < w:
            if px[x, y] == BLUE:
                s = x
                while x < w and px[x, y] == BLUE:
                    x += 1
                if x - s >= 300:
                    rows.append((y, s, x - 1))
            x += 1
    frame = (min(r[1] for r in rows), rows[0][0], max(r[2] for r in rows), rows[-1][0]) if rows else None
    buttons = []
    if frame:
        # a button: a black run 60 or more long on a row inside the frame,
        # its top row (the row above is not black there)
        x0, y0, x1, y1 = frame
        for y in range(y0 + 4, y1 - 3):
            x = x0 + 4
            while x < x1 - 3:
                if px[x, y] == BLACK:
                    s = x
                    while x < x1 - 3 and px[x, y] == BLACK:
                        x += 1
                    if x - s >= 60 and px[(s + x) // 2, y - 1] != BLACK:
                        buttons.append((s, y, x - 1))
                x += 1
    # the case window (TK85A, at 40,80 300x160): its client area
    case = px[100, 130] != px[20, 300]
    return frame, buttons, case


def main():
    if sys.argv[1] == '--box':
        # two screens: the same box and buttons (the windows behind it
        # left out)
        a, b = features(sys.argv[2])[:2], features(sys.argv[3])[:2]
        if a != b:
            print('box %s buttons %s; 3.1: box %s buttons %s' % (b + a))
            return 1
        return 0
    ref, run = sys.argv[1], sys.argv[2]
    bad = 0
    shots = sorted(glob.glob(os.path.join(ref, '[0-9][0-9]-*.png')))
    if not shots:
        print('no screens in %s' % ref)
        return 1
    for f in shots:
        g = os.path.join(run, os.path.basename(f))
        if not os.path.exists(g):
            print('%s: missing' % g)
            bad += 1
            continue
        a, b = features(f), features(g)
        if a != b:
            print('%s: box %s buttons %s window %s; 3.1: box %s buttons %s window %s'
                  % ((os.path.basename(f),) + b + a))
            bad += 1
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
