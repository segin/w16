#!/usr/bin/env python3
"""mkpbtools - w16 Paintbrush's toolbox pictures: our own artwork
(ARCHITECTURE.md 6.8), 18 cells of 24 x 24 pixels side by side in one
16-colour bitmap, in the toolbox's order (row by row, left then right):
free-form cutout, rectangular cutout, airbrush, text, colour eraser,
eraser, paint roller, brush, curve, line, box, filled box, rounded box,
filled rounded box, ellipse, filled ellipse, polygon, filled polygon.

usage: mkpbtools.py OUT.BMP
"""
import struct
import sys

# the VGA palette in Windows' system order
PAL = [
    (0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0),
    (0, 0, 128), (128, 0, 128), (0, 128, 128), (192, 192, 192),
    (128, 128, 128), (255, 0, 0), (0, 255, 0), (255, 255, 0),
    (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
]
(BLACK, MAROON, GREEN, OLIVE, NAVY, PURPLE, TEAL, SILVER,
 GRAY, RED, LIME, YELLOW, BLUE, FUCHSIA, CYAN, WHITE) = range(16)
N = 24


class Cell:
    """a 24 x 24 picture, white to start with"""

    def __init__(self):
        self.p = [[WHITE] * N for _ in range(N)]

    def set(self, x, y, c):
        if 0 <= x < N and 0 <= y < N:
            self.p[y][x] = c

    def rect(self, x0, y0, x1, y1, c):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.set(x, y, c)

    def frame(self, x0, y0, x1, y1, c):
        for x in range(x0, x1 + 1):
            self.set(x, y0, c)
            self.set(x, y1, c)
        for y in range(y0, y1 + 1):
            self.set(x0, y, c)
            self.set(x1, y, c)

    def line(self, x0, y0, x1, y1, c, dash=0):
        dx, dy = abs(x1 - x0), -abs(y1 - y0)
        sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
        e, k = dx + dy, 0
        while True:
            if not dash or (k // dash) % 2 == 0:
                self.set(x0, y0, c)
            k += 1
            if x0 == x1 and y0 == y1:
                return
            e2 = 2 * e
            if e2 >= dy:
                e += dy
                x0 += sx
            if e2 <= dx:
                e += dx
                y0 += sy

    def ellipse(self, cx, cy, rx, ry, c, fill=None):
        """an ellipse's outline (and inside) by its equation"""
        for y in range(N):
            for x in range(N):
                d = ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2
                if fill is not None and d <= 1.0:
                    self.set(x, y, fill)
        for y in range(N):
            for x in range(N):
                d = ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2
                if d <= 1.0:
                    # an edge pixel: a neighbour outside
                    out = any(((x + ax - cx) / rx) ** 2 + ((y + ay - cy) / ry) ** 2 > 1.0
                              for ax, ay in ((1, 0), (-1, 0), (0, 1), (0, -1)))
                    if out:
                        self.set(x, y, c)

    def poly(self, pts, c, fill=None):
        if fill is not None:
            for y in range(N):
                xs = []
                for i in range(len(pts)):
                    (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % len(pts)]
                    if (y0 <= y < y1) or (y1 <= y < y0):
                        xs.append(x0 + (y - y0) * (x1 - x0) / (y1 - y0))
                xs.sort()
                for a, b in zip(xs[0::2], xs[1::2]):
                    for x in range(int(a + 0.5), int(b + 0.5) + 1):
                        self.set(x, y, fill)
        for i in range(len(pts)):
            (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % len(pts)]
            self.line(x0, y0, x1, y1, c)

    def glyph(self, x, y, rows, c):
        for j, r in enumerate(rows):
            for i, ch in enumerate(r):
                if ch == '#':
                    self.set(x + i, y + j, c)


def roundbox(c, x0, y0, x1, y1, r, edge, fill=None):
    if fill is not None:
        c.rect(x0 + 1, y0 + r, x1 - 1, y1 - r, fill)
        c.rect(x0 + r, y0 + 1, x1 - r, y1 - 1, fill)
        for (cx, cy) in ((x0 + r, y0 + r), (x1 - r, y0 + r), (x0 + r, y1 - r), (x1 - r, y1 - r)):
            for y in range(cy - r, cy + r + 1):
                for x in range(cx - r, cx + r + 1):
                    if (x - cx) ** 2 + (y - cy) ** 2 <= (r - 0.5) ** 2:
                        c.set(x, y, fill)
    c.line(x0 + r, y0, x1 - r, y0, edge)
    c.line(x0 + r, y1, x1 - r, y1, edge)
    c.line(x0, y0 + r, x0, y1 - r, edge)
    c.line(x1, y0 + r, x1, y1 - r, edge)
    # the corners: quarter circles of radius r
    import math
    for k in range(0, 91, 5):
        a = math.radians(k)
        dx, dy = round(r * math.cos(a)), round(r * math.sin(a))
        for (cx, cy, sx, sy) in ((x0 + r, y0 + r, -1, -1), (x1 - r, y0 + r, 1, -1),
                                 (x0 + r, y1 - r, -1, 1), (x1 - r, y1 - r, 1, 1)):
            c.set(cx + sx * dx, cy + sy * dy, edge)


def scissors(c, x, y):
    """small scissors: two blades crossing, two ring handles below"""
    c.line(x + 2, y, x + 7, y + 7, GRAY)
    c.line(x + 3, y, x + 8, y + 7, SILVER)
    c.line(x + 10, y, x + 5, y + 7, GRAY)
    c.line(x + 9, y, x + 4, y + 7, SILVER)
    c.set(x + 6, y + 6, BLACK)
    for (hx, hy) in ((x + 3, y + 10), (x + 9, y + 10)):
        c.ellipse(hx, hy, 2.4, 2.4, RED)
    c.line(x + 4, y + 7, x + 3, y + 8, RED)
    c.line(x + 8, y + 7, x + 9, y + 8, RED)


def make():
    cells = []
    # 1. free-form cutout: a dashed lasso and scissors
    c = Cell()
    c.poly([(3, 9), (9, 3), (17, 4), (21, 10), (15, 13), (19, 19), (8, 20), (4, 15)], BLACK)
    for y in range(N):
        for x in range(N):
            if c.p[y][x] == BLACK and (x + y) % 3 == 0:
                c.p[y][x] = WHITE
    scissors(c, 11, 9)
    cells.append(c)
    # 2. rectangular cutout: a dashed rectangle and scissors
    c = Cell()
    c.frame(2, 3, 18, 15, BLACK)
    for y in range(N):
        for x in range(N):
            if c.p[y][x] == BLACK and (x + y) % 3 == 0:
                c.p[y][x] = WHITE
    scissors(c, 11, 10)
    cells.append(c)
    # 3. airbrush: a spray can, its nozzle, a fan of paint
    c = Cell()
    c.rect(3, 9, 9, 21, NAVY)
    c.rect(4, 10, 4, 20, BLUE)
    c.rect(4, 6, 8, 8, SILVER)
    c.frame(3, 6, 9, 8, GRAY)
    c.rect(5, 4, 7, 5, BLACK)
    for (x, y) in ((12, 3), (14, 5), (16, 2), (17, 7), (19, 4), (13, 8), (20, 9), (18, 11),
                   (21, 6), (15, 10), (22, 2), (12, 5), (16, 9)):
        c.set(x, y, RED)
    cells.append(c)
    # 4. text: "abc"
    c = Cell()
    a = [".###.", "....#", ".####", "#...#", ".####"]
    b = ["#....", "#....", "####.", "#...#", "#...#", "#...#", "####."]
    cc = [".###.", "#....", "#....", "#....", ".###."]
    for dx in (0, 1):
        c.glyph(1 + dx, 10, a, NAVY)
        c.glyph(8 + dx, 8, b, NAVY)
        c.glyph(15 + dx, 10, cc, NAVY)
    cells.append(c)
    # 5. colour eraser: a block of two colours over a coloured line
    c = Cell()
    c.line(2, 19, 21, 19, RED)
    c.line(2, 20, 21, 20, RED)
    c.poly([(5, 8), (12, 4), (20, 9), (13, 14)], BLACK, BLUE)
    c.poly([(5, 8), (13, 14), (13, 17), (5, 11)], BLACK, NAVY)
    c.poly([(13, 14), (20, 9), (20, 12), (13, 17)], BLACK, RED)
    cells.append(c)
    # 6. eraser: a plain block, crumbs at its foot
    c = Cell()
    c.poly([(4, 9), (11, 5), (20, 10), (13, 14)], BLACK, WHITE)
    c.poly([(4, 9), (13, 14), (13, 18), (4, 13)], BLACK, SILVER)
    c.poly([(13, 14), (20, 10), (20, 14), (13, 18)], BLACK, GRAY)
    for (x, y) in ((6, 19), (9, 21), (16, 20), (19, 18)):
        c.set(x, y, GRAY)
    cells.append(c)
    # 7. paint roller: the roller, its handle, a painted stripe
    c = Cell()
    c.rect(2, 19, 21, 22, TEAL)
    c.rect(3, 4, 16, 8, CYAN)
    c.frame(3, 4, 16, 8, BLACK)
    c.rect(4, 5, 15, 5, WHITE)
    c.line(17, 6, 19, 6, BLACK)
    c.line(19, 6, 19, 11, BLACK)
    c.line(19, 11, 11, 11, BLACK)
    c.rect(10, 11, 12, 17, MAROON)
    c.frame(10, 11, 12, 17, BLACK)
    cells.append(c)
    # 8. brush: a wooden handle, a silver ferrule, a tip with paint
    c = Cell()
    c.line(19, 2, 12, 11, MAROON)
    c.line(20, 3, 13, 12, MAROON)
    c.line(20, 2, 13, 11, OLIVE)
    c.poly([(10, 11), (13, 14), (11, 16), (8, 13)], BLACK, SILVER)
    c.poly([(8, 13), (11, 16), (6, 21), (3, 21), (4, 18)], BLACK, BLACK)
    c.set(4, 20, BLUE)
    c.set(5, 19, BLUE)
    cells.append(c)
    # 9. curve
    c = Cell()
    import math
    pts = []
    for k in range(0, 41):
        t = k / 40.0
        x = (1 - t) ** 3 * 3 + 3 * (1 - t) ** 2 * t * 4 + 3 * (1 - t) * t * t * 20 + t ** 3 * 20
        y = (1 - t) ** 3 * 20 + 3 * (1 - t) ** 2 * t * 0 + 3 * (1 - t) * t * t * 24 + t ** 3 * 4
        pts.append((round(x), round(y)))
    for a, b in zip(pts, pts[1:]):
        c.line(a[0], a[1], b[0], b[1], BLACK)
        c.line(a[0] + 1, a[1], b[0] + 1, b[1], BLACK)
    cells.append(c)
    # 10. line
    c = Cell()
    c.line(3, 20, 20, 3, BLACK)
    c.line(4, 20, 20, 4, BLACK)
    cells.append(c)
    # 11-18: the shapes, hollow and filled (teal inside a black outline)
    for fill in (None, TEAL):
        pass
    c = Cell()
    c.frame(3, 5, 20, 18, BLACK)
    c.frame(4, 6, 19, 17, BLACK)
    cells.append(c)
    c = Cell()
    c.rect(3, 5, 20, 18, TEAL)
    c.frame(3, 5, 20, 18, BLACK)
    cells.append(c)
    c = Cell()
    roundbox(c, 3, 5, 20, 18, 4, BLACK)
    roundbox(c, 4, 6, 19, 17, 3, BLACK)
    cells.append(c)
    c = Cell()
    roundbox(c, 3, 5, 20, 18, 4, BLACK, TEAL)
    cells.append(c)
    c = Cell()
    c.ellipse(11.5, 11.5, 9.2, 7.2, BLACK)
    c.ellipse(11.5, 11.5, 8.2, 6.2, BLACK)
    cells.append(c)
    c = Cell()
    c.ellipse(11.5, 11.5, 9.2, 7.2, BLACK, TEAL)
    cells.append(c)
    shape = [(3, 6), (14, 3), (21, 11), (15, 20), (8, 15), (3, 19)]
    c = Cell()
    c.poly(shape, BLACK)
    cells.append(c)
    c = Cell()
    c.poly(shape, BLACK, TEAL)
    cells.append(c)
    return cells


def bmp(cells):
    """the cells side by side as a 4-bit DIB file (bottom row first)"""
    w, h = N * len(cells), N
    row = ((w * 4 + 31) // 32) * 4
    data = bytearray()
    for y in range(h - 1, -1, -1):
        line = []
        for c in cells:
            line.extend(c.p[y])
        b = bytearray()
        for i in range(0, w, 2):
            b.append((line[i] << 4) | (line[i + 1] if i + 1 < w else 0))
        b.extend(b'\0' * (row - len(b)))
        data.extend(b)
    pal = b''.join(struct.pack('<BBBB', bb, g, r, 0) for (r, g, bb) in PAL)
    info = struct.pack('<IiiHHIIiiII', 40, w, h, 1, 4, 0, len(data), 0, 0, 16, 0)
    off = 14 + len(info) + len(pal)
    head = struct.pack('<2sIHHI', b'BM', off + len(data), 0, 0, off)
    return head + info + pal + bytes(data)


if __name__ == '__main__':
    with open(sys.argv[1], 'wb') as f:
        f.write(bmp(make()))
