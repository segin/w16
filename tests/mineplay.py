#!/usr/bin/env python3
"""mineplay.py - w16 Minesweeper played by tests/inputrun.sh, and read from
its pictures (boot-test case winmine).

usage: mineplay.py script PLAY            the input script, to stdout
       mineplay.py read PLAY ART SHOTDIR  the fields in the shots, as
                                          tests/minetest.c prints them (ART:
                                          tools/mineart.py's output), and
                                          "clock NAME SECONDS" lines

PLAY: see tests/scripts/input/winmine.play. The window is where it is at
first: its client area from 79,79.
"""
import os
import subprocess
import sys

X0, Y0 = 79, 79
CELLS = '012345678q*X#?F.'
FACES = ['smile', 'careful', 'dead', 'cool', 'pressed']


def moves(name):
    for line in open(name):
        w = line.split(None, 1)
        if w and w[0] != ';' and not w[0].startswith(';'):
            yield w[0], (w[1].strip() if len(w) > 1 else '')


def script(name):
    at = [0, 0]
    # (the first click only gives DOSBox the mouse)
    print('settle 30 3\nclick 1\nsleep 1\nhome\nsettle 3 1')

    def go(x, y):
        # (short steps: no acceleration, nothing lost)
        while at != [x, y]:
            d = [max(-100, min(100, x - at[0])), max(-100, min(100, y - at[1]))]
            print('move %d %d' % tuple(d))
            at[0] += d[0]
            at[1] += d[1]
        print('sleep 0.3')
    for what, arg in moves(name):
        a = arg.split()
        if what in ('open', 'mark', 'around', 'hold'):
            go(X0 + 12 + 16 * (int(a[0]) - 1) + 8, Y0 + 55 + 16 * (int(a[1]) - 1) + 8)
        if what == 'open':
            print('click 1\nsleep 0.3')
        elif what == 'mark':
            print('click 3\nsleep 0.3')
        elif what == 'around':
            print('down 1\nsleep 0.2\ndown 3\nsleep 0.2\nup 3\nsleep 0.2\nup 1\nsleep 0.3')
        elif what == 'hold':
            print('down 1\nsettle 3 1\nshot %s' % a[2])
            go(300, 300)
            print('up 1\nsleep 0.3')
        elif what == 'new':
            go(X0 + 76, Y0 + 28)
            print('click 1\nsleep 0.3')
        elif what == 'see':
            # (the pointer out of the picture; the clock goes on, so no settle)
            go(300, 300)
            print('sleep 1\nshot %s' % a[0])
        elif what == 'input':
            print(arg)


def kind(r, g, b):
    if max(r, g, b) < 16:
        return 0
    if min(r, g, b) > 240:
        return 1
    if r > 240 and max(g, b) < 16:
        return 2
    return 3 if min(r, g, b) > 180 and max(r, g, b) < 216 else 4


class Image:
    """a picture's pixels, through ImageMagick"""
    def __init__(self, name):
        out = subprocess.run(['magick', name, '-alpha', 'off', '-depth', '8', 'ppm:-'],
                             stdout=subprocess.PIPE, check=True).stdout
        head = out.split(b'\n', 3)
        self.w, self.h = map(int, head[1].split())
        self.px = memoryview(head[3])

    def part(self, x, y, w, h):
        """black, white, red, light grey, others: Windows 3.1's VGA has
        other dark colours than the file"""
        return bytes(kind(*self.px[(r * self.w + c) * 3:][:3]) for r in range(y, y + h) for c in range(x, x + w))


def strip(name, h):
    i = Image(name)
    return {i.part(0, y, i.w, h): y // h for y in range(0, i.h, h)}


def read(name, art, shots):
    cells = strip(os.path.join(art, 'cells.bmp'), 16)
    digits = strip(os.path.join(art, 'digits.bmp'), 23)
    faces = strip(os.path.join(art, 'faces.bmp'), 24)

    def number(i, x):
        s = ''.join('0123456789 -!'[digits.get(i.part(x + 13 * k, Y0 + 16, 13, 23), 12)] for k in range(3))
        return int(s) if s.lstrip('-').isdigit() else s
    for what, arg in moves(name):
        if what != 'see' and what != 'hold':
            continue
        shot = arg.split()[-1]
        file = os.path.join(shots, shot + '.png')
        if not os.path.exists(file):
            print('%s: no picture' % shot)
            continue
        i = Image(file)
        f = faces.get(i.part(X0 + 64, Y0 + 16, 24, 24))
        rows = []
        for r in range(8):
            row = [cells.get(i.part(X0 + 12 + 16 * c, Y0 + 55 + 16 * r, 16, 16)) for c in range(8)]
            rows.append(''.join('!' if c is None else CELLS[c] for c in row))
        if what == 'hold':              # (the pointer lies over the cell)
            print('held %s %s' % (shot, FACES[f] if f is not None else '!'))
            continue
        print('%s: %s left, %s' % (shot, number(i, X0 + 17), FACES[f] if f is not None else '!'))
        print('\n'.join(rows))
        print('clock %s %s' % (shot, number(i, X0 + 152 - 2 - 56)))


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == 'script':
        script(sys.argv[2])
    elif len(sys.argv) == 5 and sys.argv[1] == 'read':
        read(*sys.argv[2:])
    else:
        sys.exit(__doc__)
