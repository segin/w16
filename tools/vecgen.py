#!/usr/bin/env python3
"""vecgen - draws w16's vector fonts Roman, Script and Modern
(ARCHITECTURE.md 6.9.2).

Writes fonts/roman.txt, script.txt and modern.txt (tools/fontc.py's format,
vector glyphs) from fonts/skeleton.txt, w16's own designs as strokes. Each
design's unit box goes into the character's advance width, in the fonts'
units: 32 (Script 37) to the cell's height, three across as long as two
down. Modern is the design's plain strokes; Roman has serifs and its upright
strokes and bowls twice, a unit apart; Script leans, and its small letters
end in a stroke towards the next.

The advance widths and the metrics are what Windows 3.1 reports through the
API for its fonts of these names (GetCharWidth at lfWidth 19, 17 and 17,
where a unit is a dot; EnumFonts): layouts depend on them. No font data of
Microsoft's was read.

    vecgen.py [--out DIR] [--png FILE] [NAME ...]
"""
import argparse
import math
import os
import unicodedata

from fontgen import ACCENTS, ROOT, Design, cp_table

FACES = {
    'roman': dict(face='Roman', height=32, avg=19, max=33, pf=0x11, style='serif', widths=[
        16, 10, 16, 21, 20, 24, 25, 10, 14, 14, 16, 26, 10, 26, 10, 22, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 10, 10,
        24, 26, 24, 18, 27, 20, 22, 21, 22, 21, 20, 23, 24, 11, 15, 22, 18, 25, 23, 22, 22, 22, 22, 20, 19, 24, 20, 24,
        20, 21, 20, 14, 14, 14, 22, 20, 10, 20, 21, 19, 21, 19, 13, 19, 22, 11, 11, 21, 11, 33, 22, 20, 21, 20, 17, 17,
        15, 22, 18, 24, 20, 19, 18, 14, 8, 14, 24, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
        10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 19, 20, 20, 21, 11, 21, 22, 20, 20, 20,
        20, 20, 20, 20, 11, 26, 20, 20, 10, 19, 15, 10, 10, 20, 20, 20, 20, 20, 20, 18, 20, 20, 20, 20, 20, 20, 20, 21,
        21, 21, 21, 21, 11, 11, 11, 11, 22, 23, 22, 22, 22, 22, 22, 20, 22, 24, 24, 24, 24, 21, 21, 22, 20, 20, 20, 20,
        20, 20, 30, 19, 19, 19, 19, 19, 11, 11, 11, 11, 20, 22, 20, 20, 20, 20, 20, 18, 20, 22, 22, 22, 22, 19, 21, 19,
    ]),
    'script': dict(face='Script', height=37, avg=17, max=33, pf=0x41, style='sans', widths=[
        16, 10, 16, 21, 20, 24, 26, 10, 14, 14, 16, 26, 10, 26, 10, 22, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 10, 10,
        24, 26, 24, 18, 27, 20, 23, 20, 23, 20, 20, 23, 24, 17, 15, 24, 19, 33, 24, 21, 25, 22, 25, 20, 19, 24, 23, 28,
        24, 23, 21, 14, 14, 14, 22, 16, 11, 16, 14, 11, 16, 10, 8, 15, 15, 7, 7, 14, 8, 25, 18, 14, 15, 15, 13, 11,
        9, 15, 15, 21, 16, 15, 14, 14, 8, 14, 24, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
        10, 11, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 11, 19, 14, 23, 8, 14, 20, 14, 16, 20,
        20, 20, 14, 20, 20, 20, 20, 20, 20, 19, 21, 20, 20, 20, 14, 20, 20, 20, 20, 18, 20, 20, 20, 20, 20, 20, 28, 20,
        20, 20, 20, 20, 17, 17, 17, 17, 23, 24, 21, 21, 21, 21, 21, 16, 20, 24, 24, 24, 24, 23, 22, 22, 16, 16, 16, 16,
        16, 16, 19, 11, 10, 10, 10, 10, 7, 7, 7, 7, 14, 18, 14, 14, 14, 14, 14, 20, 14, 15, 15, 15, 15, 15, 19, 15,
    ]),
    'modern': dict(face='Modern', height=32, avg=17, max=30, pf=0x31, style='sans', widths=[
        16, 10, 16, 21, 20, 24, 26, 10, 14, 14, 16, 26, 10, 26, 10, 22, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 10, 10,
        24, 26, 24, 18, 27, 18, 21, 21, 21, 19, 18, 21, 22, 8, 16, 21, 17, 24, 22, 22, 21, 22, 21, 20, 16, 22, 18, 24,
        20, 18, 20, 14, 14, 14, 22, 14, 10, 19, 19, 18, 19, 18, 12, 19, 19, 8, 10, 17, 8, 30, 19, 19, 19, 19, 13, 17,
        12, 19, 16, 22, 17, 16, 17, 14, 8, 14, 24, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
        10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 18, 20, 19, 16, 10, 14, 12, 19, 19, 14,
        14, 10, 19, 10, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 14, 19, 19, 19, 18, 18, 18, 18, 18, 18, 18, 19, 18,
        19, 19, 19, 19, 19, 19, 19, 19, 21, 22, 22, 22, 22, 22, 22, 17, 22, 22, 22, 22, 22, 18, 19, 22, 19, 19, 19, 19,
        19, 19, 19, 18, 18, 18, 18, 18, 8, 8, 8, 8, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 16, 19, 16,
    ]),
}
# rows: the baseline, cap height, x-height, ascender, descender
BASE, CAP, XH, ASC, DESC = 25, 21, 14, 21, 7
LEAN = 0.5                              # Script: across for one down


class Pen:
    """draws one character's designs into polylines"""

    def __init__(self, design, style, lean):
        self.d, self.style, self.lean = design, style, lean
        self.lines = []

    def draw(self, ch, L, R, base, cap, xh, asc, desc, thin=False):
        """a design in the box L..R across; False: there is none"""
        spec = self.d.get(ch, self.style)
        if spec is None:
            return False
        frame, cmds = spec
        self.frame, self.L, self.R = frame, float(L), float(R)
        self.rows = {'B': base, 'C': base - cap, 'X': base - xh, 'A': base - asc, 'D': base + desc}
        if frame == 'f':
            self.rows.update(B=base + desc, C=base - asc)
        self.thin = thin or self.style != 'serif'
        for op, a in cmds:
            if op == 'K':
                break                   # (what a design erases stays an outline)
            self.cmd(op, a, (base, cap, xh, asc, desc))
        return True

    def x(self, v):
        return self.L + float(v) * (self.R - self.L)

    def y(self, v):
        """as fontgen's Geom.rowf"""
        if v in self.rows:
            return float(self.rows[v])
        for k, s in (('^', -1), ('_', 1)):
            if k in v:
                a, n = v.split(k)
                return self.y(a) + s * int(n) * 1.5
        f = self.frame
        if v[0] in 'cxad' and len(v) > 1:
            f, v = v[0], v[1:]
        n = float(v)
        top = self.rows[{'x': 'X', 'a': 'A'}.get(f, 'C')]
        if f == 'd' or n < 0:
            return self.rows['B'] + abs(n) * (self.rows['D'] - self.rows['B'])
        return self.rows['B'] - n * (self.rows['B'] - top)

    def add(self, pts):
        """a polyline, in whole units, without repeated or needless points"""
        out = []
        for x, y in pts:
            p = (int(round(x + self.lean * (BASE - y))), int(round(y)))
            if out and out[-1] == p:
                continue
            while len(out) > 1 and (out[-1][0] - out[-2][0]) * (p[1] - out[-1][1]) == \
                    (out[-1][1] - out[-2][1]) * (p[0] - out[-1][0]) and \
                    (out[-1][0] - out[-2][0]) * (p[0] - out[-1][0]) + \
                    (out[-1][1] - out[-2][1]) * (p[1] - out[-1][1]) > 0:
                out.pop()
            out.append(p)
        if len(out) == 1:
            out.append((out[0][0] + 1, out[0][1]))      # (a point is a dot)
        if out and out not in self.lines:
            self.lines.append(out)

    def arc(self, x0, y0, x1, y1, a0, a1, grow=0):
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
        rx, ry = abs(x1 - x0) / 2 + grow, abs(y1 - y0) / 2
        # corners half way between the quarters, so that a bowl's top, bottom
        # and sides are short straight strokes and not points; the ends exact
        step = 360.0 / (8 if rx + ry < 7 else 16)
        k = math.floor(a0 / step) if a0 <= a1 else math.ceil(a0 / step)
        ts, d = [a0], 1 if a0 <= a1 else -1
        for i in range(40):
            t = (k + d * (i + 0.5)) * step
            if (t - a0) * d > step * 0.2 and (a1 - t) * d > step * 0.2:
                ts.append(t)
        ts.append(a1)
        if abs(a1 - a0) >= 360:         # closed: from corner to corner
            ts = ts[1:-1] + ts[1:2]
        grow_y = 1 / math.cos(math.radians(step / 2))   # (the flats touch the box)
        self.add([(cx + max(-rx, min(rx, rx * grow_y * math.cos(math.radians(t)))),
                   cy - max(-ry, min(ry, ry * grow_y * math.sin(math.radians(t))))) for t in ts])

    def cmd(self, op, a, m):
        if op == 'L':
            pts = [(self.x(a[i]), self.y(a[i + 1])) for i in range(0, len(a), 2)]
            self.add(pts)
            if not self.thin:           # the thick strokes: upright, or down to the right
                for p, q in zip(pts, pts[1:]):
                    if p[1] > q[1]:
                        p, q = q, p
                    if q[1] - p[1] >= 5 and q[0] - p[0] >= -0.6:
                        d = 1 if p[0] < (self.L + self.R) / 2 + 1 else -1
                        self.add([(p[0] + d, p[1]), (q[0] + d, q[1])])
        elif op == 'E':
            box = self.x(a[0]), self.y(a[1]), self.x(a[2]), self.y(a[3])
            a0, a1 = (float(a[4]), float(a[5])) if len(a) > 4 else (0.0, 360.0)
            self.arc(*box, a0, a1)
            if not self.thin and abs(box[2] - box[0]) > 6 and abs(box[3] - box[1]) > 6:
                self.arc(*box, a0, a1, -1)
        elif op == 'D':
            x, y = self.x(a[0]), self.y(a[1]) - 1
            self.add([(x - 1, y), (x, y - 1), (x + 1, y), (x, y + 1), (x - 1, y)])
        elif op in 'FG':
            x0, y0, x1, y1 = self.x(a[0]), self.y(a[1]), self.x(a[2]), self.y(a[3])
            if op == 'F':
                self.add([(x0, y0), (x1, y0), (x1, y1), (x0, y1), (x0, y0)])
            n = int(abs(y1 - y0)) + 1
            for i in range(n):          # filled: a stroke a row
                t = (i + 0.5) / n * 2 - 1
                w = 1 if op == 'F' else math.sqrt(1 - t * t)
                cx, hw = (x0 + x1) / 2, abs(x1 - x0) / 2 * w
                y = min(y0, y1) + (i + 0.5) / n * abs(y1 - y0)
                self.add([(cx - hw, y), (cx + hw, y)])
        elif op == 'P':
            pts = [(self.x(a[i]), self.y(a[i + 1])) for i in range(0, len(a), 2)]
            self.add(pts + pts[:1])
        elif op in 'ST' and self.style == 'serif':
            x, y = self.x(a[0]), self.y(a[1])
            sides = a[2] if len(a) > 2 else ('lr' if op == 'S' else 'd')
            if op == 'S':
                self.add([(x - (3 if 'l' in sides else 0), y), (x + (4 if 'r' in sides else 1), y)])
            else:
                self.add([(x, y - (4 if 'u' in sides else 0)), (x, y + (4 if 'd' in sides else 0))])
        elif op in 'gR':
            keep = self.frame, self.L, self.R, self.rows, self.thin
            ch = chr(int(a[0][2:], 16))
            if op == 'R':
                self.draw(ch, self.L, self.R, *m)
            else:
                x0, x1, bot, top = self.x(a[1]), self.x(a[3]), self.y(a[2]), self.y(a[4])
                h = bot - top
                style, self.style = self.style, 'sans'
                self.draw(ch, x0, x1, bot, h, h * XH / CAP, h, h * DESC / CAP, True)
                self.style = style
            self.frame, self.L, self.R, self.rows, self.thin = keep


def bearings(w, ch, f):
    """the ink's left and right ends in a character w wide"""
    if ch in 'Iilj|!.,:;\'':
        s = {'i': .5, 'l': .5, 'j': .35}.get(ch, .4)
        return (w / 2 - 2, w / 2 + 2) if ch != 'j' else (0, w - w * s)
    side = 3 if w >= 18 else 2
    if f['style'] == 'serif' and ch in 'ABDEFHKLMNPRTUVWXYhkmnruvwxy':
        side += 1                       # (room for the serifs)
    if f['face'] == 'Script':
        side = 1 if ch.islower() else 2
    return side, w - side


def glyph(design, f, ch, w):
    """a character's polylines"""
    script = f['face'] == 'Script'
    pen = Pen(design, f['style'], LEAN if script else 0)
    L, R = bearings(w, ch, f)
    if script:                          # upright shapes, moved back for the lean
        L, R = L - 3, R - 3 - (4 if ch.isupper() else 0)
        if R - L < 3:
            R = L + 3
    xh = XH - 4 if script else XH
    m = (BASE, CAP, xh, ASC, DESC + (4 if script else 0))
    if ch == ' ' or ch == '\xa0':
        return []
    base = unicodedata.normalize('NFD', ch)
    marks = base[1:]
    if marks and all(c in ACCENTS for c in marks):
        base = base[0]
        if base == 'i' and marks != '\u0327':
            base = '\u0131'
            L, R = w / 2 - 2 - (3 if script else 0), w / 2 + 2 - (3 if script else 0)
        elif base == 'I':
            L, R = w / 2 - 2 - (3 if script else 0), w / 2 + 2 - (3 if script else 0)
        pen.draw(base, L, R, *m)
        top = BASE - (CAP if base.isupper() else xh)
        cx = (L + R) / 2
        for c in marks:
            if ACCENTS[c] == 'cedil':
                pen.draw(c, cx - 2, cx + 2, BASE + 6, 6, 6, 6, 0, True)
                continue
            half = 4 if ACCENTS[c] in ('tilde', 'diaer') else 3
            lift = 1.5 if base.isupper() else 2.5
            pen.draw(c, cx - half, cx + half, top - lift, 3 if base.isupper() else 4, 3, 3, 0, True)
    elif not pen.draw(ch, L, R, *m):
        return None
    if script and ch.islower() and ch not in 'gjy':
        # the last stroke goes on to the next letter
        if ch in 'acdehiklmntuxz\u00df':
            e = int(round(R))
            pen.lines.append([(e, BASE), (e + 1, BASE), (max(w, e + 2), BASE - 3)])
    # a line's last dot is not drawn (OS_POLYLINE): where two strokes end at
    # one point and none starts there, one is drawn the other way round
    for i, a in enumerate(pen.lines):
        if any(a[-1] in b[:-1] for b in pen.lines):
            continue
        for j, b in enumerate(pen.lines):
            if j != i and b[-1] == a[-1]:
                pen.lines[j] = b[::-1]
                break
    return pen.lines


def make(name, design):
    """{code: (width, polylines)} of a font"""
    f = FACES[name]
    cp = cp_table('ansi')
    out = {}
    for c, w in zip(range(32, 256), f['widths']):
        ch = cp[c] if c < 127 or c >= 160 or c in (0x91, 0x92) else None
        lines = glyph(design, f, ch, w) if ch else None
        if lines is None:               # no character: the default one
            lines = glyph(design, f, '.', 10)
        out[c] = w, lines
    return out


def source(name, glyphs):
    """the font as fontc's text"""
    f = FACES[name]
    t = ['; %s.txt - w16\'s vector font %s, drawn by tools/vecgen.py from' % (name, f['face']),
         '; fonts/skeleton.txt. Original design for w16 (public domain, CC0 1.0).',
         'face %s' % f['face'], 'version 1', 'type 1',
         'copyright w16 (public domain, CC0 1.0)', 'points 24', 'vertres 2', 'horizres 3',
         'height %d' % f['height'], 'ascent 25', 'internal-leading 4', 'external-leading 2',
         'weight 400', 'charset 255', 'pitch-family 0x%02X' % f['pf'], 'avgwidth %d' % f['avg'],
         'maxwidth %d' % f['max'], 'first 32', 'last 255', 'default 46', 'break 32', '']
    for c, (w, lines) in sorted(glyphs.items()):
        s = ' / '.join(' '.join('%d,%d' % p for p in line) for line in lines)
        t.append(('vector 0x%02X %d: %s' % (c, w, s)).rstrip())
    return '\n'.join(t) + '\n'


def specimen(path, fonts, scale=1.6):
    """all of the fonts as they look at 3:2 dots (a PNG, by Pillow)"""
    from PIL import Image, ImageDraw
    texts = ['ABCDEFGHIJKLMNOPQRSTUVWXYZ', 'abcdefghijklmnopqrstuvwxyz 0123456789',
             'The quick brown fox jumps over the lazy dog. @&%$#!?*()[]{}',
             ''.join(chr(c) for c in range(0xA1, 0xD0)), ''.join(chr(c) for c in range(0xD0, 0x100))]
    im = Image.new('L', (1500, int(len(texts) * len(fonts) * 40 * scale * 1.3) + 20), 255)
    d = ImageDraw.Draw(im)
    y = 10
    for g in fonts:
        for t in texts:
            x = 10
            for ch in t:
                w, lines = g[ord(ch)]
                for line in lines:
                    d.line([(x + px * scale * 2 / 3 * 1.3, y + py * scale * 1.3) for px, py in line], fill=0)
                x += w * scale * 2 / 3 * 1.3
            y += int(40 * scale * 1.3)
    im.save(path)


def main():
    ap = argparse.ArgumentParser(description="w16's vector fonts from its stroke designs")
    ap.add_argument('names', nargs='*')
    ap.add_argument('--out', default=os.path.join(ROOT, 'fonts'))
    ap.add_argument('--png', help='write a specimen of the fonts instead')
    args = ap.parse_args()
    design = Design(os.path.join(ROOT, 'fonts/skeleton.txt'))
    names = args.names or list(FACES)
    fonts = [make(n, design) for n in names]
    if args.png:
        specimen(args.png, fonts)
        return
    for n, g in zip(names, fonts):
        open(os.path.join(args.out, n + '.txt'), 'w').write(source(n, g))


if __name__ == '__main__':
    main()
