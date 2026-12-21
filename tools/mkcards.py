#!/usr/bin/env python3
"""mkcards - draw w16's own deck of playing cards for CARDS.DLL.

Every picture here is original (ARCHITECTURE.md 6.8: artwork and games
get original designs): suit symbols built from circles and polygons,
rank indices from a small pixel font defined below, court cards as
framed monograms, card backs as geometric patterns. Only the sizes and
resource numbers follow the CARDS.DLL interface that programs use
(71 x 96 cards; faces 1-52 by suit then rank, the outline 53, backs
54-65, the empty-stock markers 67 and 68, animation frames 678-684).

usage: mkcards.py OUTDIR     writes OUTDIR/c<id>.bmp for every resource,
                             OUTDIR/cards.rc2 (the resource lines) and
                             OUTDIR/cardsani.h (the animation table)
"""
import math
import os
import struct
import sys

W, H = 71, 96

# VGA palette in Windows system order
PAL = [
    (0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0),
    (0, 0, 128), (128, 0, 128), (0, 128, 128), (192, 192, 192),
    (128, 128, 128), (255, 0, 0), (0, 255, 0), (255, 255, 0),
    (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
]
BLACK, MAROON, GREEN, OLIVE, NAVY, PURPLE, TEAL, SILVER = range(8)
GRAY, RED, LIME, YELLOW, BLUE, FUCHSIA, CYAN, WHITE = range(8, 16)

CLUBS, DIAMONDS, HEARTS, SPADES = range(4)
SUIT_COLOUR = {CLUBS: BLACK, DIAMONDS: RED, HEARTS: RED, SPADES: BLACK}


class Img:
    def __init__(self, w, h, fill=WHITE):
        self.w, self.h = w, h
        self.px = [[fill] * w for _ in range(h)]

    def set(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y][x] = c

    def get(self, x, y):
        return self.px[y][x]

    def rect(self, x0, y0, x1, y1, c):
        """filled, inclusive"""
        for y in range(max(0, y0), min(self.h - 1, y1) + 1):
            for x in range(max(0, x0), min(self.w - 1, x1) + 1):
                self.px[y][x] = c

    def frame(self, x0, y0, x1, y1, c):
        self.rect(x0, y0, x1, y0, c)
        self.rect(x0, y1, x1, y1, c)
        self.rect(x0, y0, x0, y1, c)
        self.rect(x1, y0, x1, y1, c)

    def shape(self, inside, x0, y0, x1, y1, c):
        """fill the pixels of [x0,x1] x [y0,y1] whose centre `inside(x, y)`
        accepts (x, y the pixel centre's coordinates)"""
        for y in range(int(math.floor(y0)), int(math.ceil(y1)) + 1):
            for x in range(int(math.floor(x0)), int(math.ceil(x1)) + 1):
                if inside(x + 0.5, y + 0.5):
                    self.set(x, y, c)

    def blit(self, other, x, y, transparent=None):
        for yy in range(other.h):
            for xx in range(other.w):
                c = other.px[yy][xx]
                if c != transparent:
                    self.set(x + xx, y + yy, c)

    def rotated(self):
        """turned half a turn"""
        r = Img(self.w, self.h)
        for y in range(self.h):
            for x in range(self.w):
                r.px[self.h - 1 - y][self.w - 1 - x] = self.px[y][x]
        return r

    def mirror_bottom(self):
        """the bottom half made the top half turned half a turn"""
        for y in range((self.h + 1) // 2, self.h):
            for x in range(self.w):
                self.px[y][x] = self.px[self.h - 1 - y][self.w - 1 - x]


# ---- suit symbols: a unit shape in [-1, 1] x [-1, 1], y down ----
def in_heart(u, v):
    # two lobes and a point
    if v < 0.05:
        return (u + 0.48) ** 2 + (v + 0.35) ** 2 <= 0.27 or \
               (u - 0.48) ** 2 + (v + 0.35) ** 2 <= 0.27 or \
               (abs(u) < 0.5 and v > -0.45)
    return abs(u) <= 0.98 * (1.0 - (v - 0.05) / 0.95)


def in_diamond(u, v):
    return abs(u) / 0.78 + abs(v) <= 1.0


def in_spade(u, v):
    # a heart standing on its point, and a flared stem
    if v < 0.45 and in_heart(u, -v * 1.05 + 0.02):
        return True
    return v >= 0.2 and abs(u) <= 0.1 + (v - 0.2) * 0.75 and v <= 1.0


def in_club(u, v):
    r = 0.30
    for cx, cy in ((0.0, -0.55), (-0.52, 0.02), (0.52, 0.02)):
        if (u - cx) ** 2 + (v - cy) ** 2 <= r * r * 1.15:
            return True
    if abs(u) < 0.22 and -0.5 < v < 0.15:
        return True
    return v >= 0.1 and abs(u) <= 0.08 + (v - 0.1) * 0.6 and v <= 1.0


SUIT_SHAPE = {CLUBS: in_club, DIAMONDS: in_diamond, HEARTS: in_heart,
              SPADES: in_spade}


def pip(img, suit, cx, cy, size, flip=False, colour=None):
    """a suit symbol of `size` pixels (its height) centred at cx, cy"""
    f = SUIT_SHAPE[suit]
    c = SUIT_COLOUR[suit] if colour is None else colour
    s = size / 2.0

    def inside(x, y):
        u, v = (x - cx) / s, (y - cy) / s
        if flip:
            u, v = -u, -v
        return f(u, v)
    img.shape(inside, cx - s - 1, cy - s - 1, cx + s + 1, cy + s + 1, c)


# ---- rank indices: w16's own 5 x 7 pixel glyphs ----
GLYPHS = {
    'A': ["..#..", ".#.#.", "#...#", "#...#", "#####", "#...#", "#...#"],
    '2': [".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"],
    '3': ["####.", "....#", "....#", ".###.", "....#", "....#", "####."],
    '4': ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    '5': ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],
    '6': [".###.", "#....", "#....", "####.", "#...#", "#...#", ".###."],
    '7': ["#####", "....#", "...#.", "..#..", "..#..", ".#...", ".#..."],
    '8': [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."],
    '9': [".###.", "#...#", "#...#", ".####", "....#", "....#", ".###."],
    'T': ["#..#.", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "#..#."],
    'J': ["..###", "...#.", "...#.", "...#.", "#..#.", "#..#.", ".##.."],
    'Q': [".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"],
    'K': ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],
}
RANKS = "A23456789TJQK"


def glyph(img, ch, x, y, c, flip=False):
    rows = GLYPHS[ch]
    for gy, row in enumerate(rows):
        for gx, b in enumerate(row):
            if b == '#':
                if flip:
                    img.set(x + 4 - gx, y + 6 - gy, c)
                else:
                    img.set(x + gx, y + gy, c)


# ---- the card's shape: white, a black 1-pixel border, rounded by one
# pixel at each corner (the corners CARDS.DLL keeps from the table) ----
def blank_card(fill=WHITE):
    img = Img(W, H, fill)
    img.rect(2, 0, W - 3, 0, BLACK)
    img.rect(2, H - 1, W - 3, H - 1, BLACK)
    img.rect(0, 2, 0, H - 3, BLACK)
    img.rect(W - 1, 2, W - 1, H - 3, BLACK)
    for x, y in ((1, 1), (W - 2, 1), (1, H - 2), (W - 2, H - 2)):
        img.set(x, y, BLACK)
    # outside the rounding: white (the DLL puts the table back there)
    for x, y in ((0, 0), (1, 0), (0, 1), (W - 1, 0), (W - 2, 0), (W - 1, 1),
                 (0, H - 1), (1, H - 1), (0, H - 2),
                 (W - 1, H - 1), (W - 2, H - 1), (W - 1, H - 2)):
        img.set(x, y, WHITE)
    return img


def corner_index(img, suit, rank):
    c = SUIT_COLOUR[suit]
    glyph(img, RANKS[rank], 3, 3, c)
    pip(img, suit, 5.5, 15.5, 7)
    glyph(img, RANKS[rank], W - 8, H - 10, c, flip=True)
    pip(img, suit, W - 5.5, H - 15.5, 7, flip=True)


# pip positions for 2-10 on a grid: columns L, M, R; rows as fractions of
# the pip area from top (0) to bottom (1). Rows past the middle are drawn
# upside down.
COLS = {'L': 22.5, 'M': 35.5, 'R': 48.5}
LAYOUT = {
    2: [('M', 0), ('M', 1)],
    3: [('M', 0), ('M', .5), ('M', 1)],
    4: [('L', 0), ('R', 0), ('L', 1), ('R', 1)],
    5: [('L', 0), ('R', 0), ('M', .5), ('L', 1), ('R', 1)],
    6: [('L', 0), ('R', 0), ('L', .5), ('R', .5), ('L', 1), ('R', 1)],
    7: [('L', 0), ('R', 0), ('M', .25), ('L', .5), ('R', .5), ('L', 1), ('R', 1)],
    8: [('L', 0), ('R', 0), ('M', .25), ('L', .5), ('R', .5), ('M', .75),
        ('L', 1), ('R', 1)],
    9: [('L', 0), ('R', 0), ('L', 1 / 3.), ('R', 1 / 3.), ('M', .5),
        ('L', 2 / 3.), ('R', 2 / 3.), ('L', 1), ('R', 1)],
    10: [('L', 0), ('R', 0), ('M', 1 / 6.), ('L', 1 / 3.), ('R', 1 / 3.),
         ('L', 2 / 3.), ('R', 2 / 3.), ('M', 5 / 6.), ('L', 1), ('R', 1)],
}
PIP_TOP, PIP_BOTTOM = 15.5, 80.5


def pip_card(suit, rank):
    img = blank_card()
    corner_index(img, suit, rank)
    n = rank + 1
    if n == 1:
        # the ace: one large symbol in a thin ring of its colour
        c = SUIT_COLOUR[suit]
        ring = lambda x, y: 15.5 <= math.hypot(x - 35.5, y - 48) <= 16.5
        img.shape(ring, 18, 30, 53, 66, c)
        pip(img, suit, 35.5, 48, 22)
    else:
        for col, frac in LAYOUT[n]:
            y = PIP_TOP + (PIP_BOTTOM - PIP_TOP) * frac
            pip(img, suit, COLS[col], y, 11, flip=frac > 0.5)
    return img


# ---- court cards: a framed monogram, the top half turned to make the
# bottom (w16's own design: a banner of the suit's colour, the rank's
# letter large, a crown-like ornament for K, a circlet for Q, a band for J)
COURT_TRIM = {CLUBS: GREEN, DIAMONDS: YELLOW, HEARTS: FUCHSIA, SPADES: BLUE}


def big_letter(img, ch, x, y, c, scale=3):
    for gy, row in enumerate(GLYPHS[ch]):
        for gx, b in enumerate(row):
            if b == '#':
                img.rect(x + gx * scale, y + gy * scale,
                         x + gx * scale + scale - 1, y + gy * scale + scale - 1, c)


def court_card(suit, rank):
    img = blank_card()
    c = SUIT_COLOUR[suit]
    trim = COURT_TRIM[suit]
    x0, y0, x1, y1 = 11, 9, W - 12, H - 10
    half = Img(W, H, WHITE)
    # the panel's top half
    half.rect(x0, y0, x1, (y0 + y1) // 2, trim if suit != SPADES else CYAN)
    half.rect(x0 + 2, y0 + 2, x1 - 2, (y0 + y1) // 2, WHITE)
    # ornament above the letter
    cx = (x0 + x1) // 2
    if rank == 12:      # K: three points
        for i, dx in enumerate((-10, 0, 10)):
            tip = y0 + 5 if dx == 0 else y0 + 8
            tri = lambda x, y, dx=dx, tip=tip: abs(x - (cx + dx + 0.5)) <= (y - tip) * 0.55
            half.shape(tri, cx + dx - 5, tip, cx + dx + 6, y0 + 14, OLIVE)
        half.rect(cx - 14, y0 + 14, cx + 14, y0 + 16, OLIVE)
        for dx in (-10, 0, 10):
            half.set(cx + dx, y0 + 15, RED if suit in (DIAMONDS, HEARTS) else BLUE)
    elif rank == 11:    # Q: a circlet of beads
        for i in range(7):
            a = math.pi * (0.15 + 0.7 * i / 6)
            bx = cx + 0.5 + 13 * math.cos(a)
            by = y0 + 17 - 8 * math.sin(a)
            dot = lambda x, y, bx=bx, by=by: (x - bx) ** 2 + (y - by) ** 2 <= 3.2
            half.shape(dot, bx - 3, by - 3, bx + 3, by + 3, OLIVE)
    else:               # J: a striped band
        for i in range(5):
            half.rect(cx - 13, y0 + 7 + i * 2, cx + 13, y0 + 7 + i * 2,
                      OLIVE if i % 2 == 0 else trim)
    # the letter and a pip beside it
    big_letter(half, RANKS[rank], cx - 4, y0 + 21, c, scale=2)
    pip(half, suit, x0 + 7, y0 + 27, 8)
    pip(half, suit, x1 - 6, y0 + 27, 8)
    half.mirror_bottom()
    # a rule across the middle
    half.rect(x0, (y0 + y1) // 2, x1, (y0 + y1) // 2, trim if suit != SPADES else CYAN)
    img.blit(half, 0, 0, transparent=WHITE)
    corner_index(img, suit, rank)
    return img


# ---- card backs: geometric patterns inside a white margin ----
def back(pattern):
    img = blank_card()
    inner = (4, 4, W - 5, H - 5)
    x0, y0, x1, y1 = inner
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            img.set(x, y, pattern(x - x0, y - y0, x1 - x0 + 1, y1 - y0 + 1))
    img.frame(x0, y0, x1, y1, BLACK)
    return img


def p_lattice(x, y, w, h):
    return BLUE if (x + y) % 8 < 2 or (x - y) % 8 < 2 else NAVY


def p_checks(x, y, w, h):
    return MAROON if (x // 5 + y // 5) % 2 else RED


def p_waves(x, y, w, h):
    return CYAN if (y + int(3 * math.sin(x / 3.0))) % 7 < 2 else TEAL


def p_stars(x, y, w, h):
    gx, gy = x % 12 - 6, y % 12 - 6
    if (abs(gx) <= 1 and abs(gy) <= 3) or (abs(gy) <= 1 and abs(gx) <= 3):
        return YELLOW
    return PURPLE


def p_chevrons(x, y, w, h):
    return LIME if (y + abs((x % 12) - 6)) % 8 < 3 else GREEN


def p_squares(x, y, w, h):
    d = min(x, y, w - 1 - x, h - 1 - y)
    return MAROON if d % 6 < 3 else OLIVE


def p_dots(x, y, w, h):
    gx, gy = x % 9 - 4, (y + (x // 9 % 2) * 4) % 9 - 4
    return WHITE if gx * gx + gy * gy <= 4 else NAVY


def p_weave(x, y, w, h):
    bx, by = x // 6, y // 6
    over = (bx + by) % 2
    if over:
        return OLIVE if y % 6 in (0, 5) else YELLOW
    return OLIVE if x % 6 in (0, 5) else SILVER


def p_triangles(x, y, w, h):
    cx = x % 10
    return RED if (y % 10) >= abs(cx - 5) * 2 else NAVY


def p_harbour(x, y, w, h):
    # animated (56): sea and sky, a buoy whose light blinks
    if y < h * 0.55:
        return BLUE if y % 6 else CYAN
    return NAVY if (x + y) % 5 else BLUE


def p_night(x, y, w, h):
    # animated (63): a night sky, a moon, a star that twinkles
    if (x - 44) ** 2 + (y - 18) ** 2 <= 49:
        return YELLOW
    if ((x * 73856093) ^ (y * 19349663)) % 61 == 0:
        return WHITE
    return NAVY


SUN_PHASE = [0.0]


def p_sunrise(x, y, w, h):
    # animated (64): rays over a hill (SUN_PHASE turns the rays)
    if y > h * 0.7 - 6 * math.sin(x / 10.0):
        return GREEN
    a = math.atan2(y - h * 0.7, x - w / 2.0) + SUN_PHASE[0]
    return YELLOW if int((a + math.pi) * 8 / math.pi) % 2 else RED


def p_gears(x, y, w, h):
    # animated (65): a clock face whose hand goes round
    d = math.hypot(x - w / 2.0 + 0.5, y - h / 2.0 + 0.5)
    if d <= 18:
        return WHITE if d < 17 else BLACK
    return GRAY if (x // 3 + y // 3) % 2 else SILVER


BACKS = {
    54: p_lattice, 55: p_checks, 56: p_harbour, 57: p_stars,
    58: p_chevrons, 59: p_squares, 60: p_dots, 61: p_weave,
    62: p_triangles, 63: p_night, 64: p_sunrise, 65: p_gears,
}


def buoy(img, lit):
    img.rect(32, 50, 38, 58, RED)
    img.rect(34, 46, 36, 49, YELLOW if lit else SILVER)
    if lit:
        img.set(32, 46, YELLOW)
        img.set(38, 46, YELLOW)


def clock_hand(img, quarter):
    """the hand from the hub (35, 48) to 12, 3 or 6 o'clock"""
    if quarter == 0:
        img.rect(35, 33, 35, 47, BLACK)
    elif quarter == 1:
        img.rect(36, 48, 48, 48, BLACK)
    else:
        img.rect(35, 49, 35, 61, BLACK)
    img.rect(34, 47, 36, 49, BLACK)


def twinkle(img):
    for i in range(-4, 5):
        c = WHITE if abs(i) < 3 else CYAN
        img.set(18 + i, 30, c)
        img.set(18, 30 + i, c)


def back_card(cd, variant=None):
    """a back; `variant` one of its animation frames' states"""
    if cd == 64:
        SUN_PHASE[0] = (variant or 0) * math.pi / 16
    img = back(BACKS[cd])
    SUN_PHASE[0] = 0.0
    if cd == 56:
        buoy(img, variant == 1 or variant == 2)
        if variant == 2:            # the light's glow
            img.set(31, 45, YELLOW)
            img.set(39, 45, YELLOW)
    if cd == 65:
        clock_hand(img, variant or 0)
    if cd == 63 and variant:
        twinkle(img)
    return img


# Animation (cdtAnimate): per back, the region the frames cover and the
# frames, each its own resource cut from the back drawn in another state;
# the last frame is the back itself again (as the CARDS.DLL interface has
# it: callers count frames up until cdtAnimate says no). Frame counts as
# Windows for Workgroups 3.11's CARDS.DLL has them for the same backs:
# 65: 4, 63: 2, 64: 4, 56: 4. Written to cardsani.h for cards.c.
ANIM = [
    # cd, (x, y, dx, dy), frames: (resource id, variant) or (cd, None)
    (65, (26, 32, 24, 31), [(678, 1), (679, 2), (678, 1), (65, None)]),
    (63, (13, 25, 11, 11), [(680, 1), (63, None)]),
    (64, (4, 4, 63, 66), [(681, 1), (682, 2), (681, 1), (64, None)]),
    (56, (30, 44, 11, 16), [(683, 1), (684, 2), (683, 1), (56, None)]),
]


def crop(img, x, y, dx, dy):
    f = Img(dx, dy)
    for yy in range(dy):
        for xx in range(dx):
            f.px[yy][xx] = img.px[y + yy][x + xx]
    return f


def anim_frames():
    out = {}
    for cd, (x, y, dx, dy), frames in ANIM:
        for rid, var in frames:
            if rid != cd and rid not in out:
                out[rid] = crop(back_card(cd, var), x, y, dx, dy)
    return out


def write_anim_header(path):
    lines = ['/* cardsani.h - written by tools/mkcards.py: CARDS.DLL\'s',
             '   animation table (cards.c), from the art\'s own frames */',
             '#define NANI %d' % len(ANIM),
             'static const ANI aniTable[NANI] = {']
    for cd, (x, y, dx, dy), frames in ANIM:
        fr = ', '.join('{%d, %d, %d}' % (rid, x, y) for rid, _ in frames)
        fr += ', {0, 0, 0}' * (4 - len(frames))
        lines.append('    {%d, %d, %d, %d, {%s}},' % (cd, dx, dy, len(frames), fr))
    lines.append('};')
    with open(path, 'w') as f:
        f.write('\n'.join(lines) + '\n')


def deck_marker(kind):
    """67: no more passes (a red cross in an empty slot); 68: deal again
    (a green ring). The slot: a dotted outline."""
    img = Img(W, H, WHITE)
    for x in range(2, W - 2, 2):
        img.set(x, 0, BLACK)
        img.set(x, H - 1, BLACK)
    for y in range(2, H - 2, 2):
        img.set(0, y, BLACK)
        img.set(W - 1, y, BLACK)
    if kind == 67:
        for t in range(-2, 3):
            for i in range(28):
                img.set(21 + i + t, 34 + i, RED)
                img.set(49 - i + t, 34 + i, RED)
    else:
        ring = lambda x, y: 10 <= math.hypot(x - 35.5, y - 48) <= 14
        img.shape(ring, 20, 32, 52, 64, GREEN)
    return img


# ---- DIB files ----
def write_bmp1(path, img):
    """a 1-bit BITMAPINFOHEADER DIB, black and white (the outline, 53:
    a two-colour bitmap takes the background colour in the outline
    modes, as the interface has it; tests/cards/cdp.c)"""
    row = ((img.w + 31) // 32) * 4
    data = bytearray()
    for y in range(img.h - 1, -1, -1):
        r = bytearray(row)
        for x in range(img.w):
            if img.px[y][x] != BLACK:
                r[x // 8] |= 0x80 >> (x % 8)
        data += r
    pal = struct.pack('<BBBBBBBB', 0, 0, 0, 0, 255, 255, 255, 0)
    off = 14 + 40 + len(pal)
    with open(path, 'wb') as f:
        f.write(b'BM' + struct.pack('<IHHI', off + len(data), 0, 0, off))
        f.write(struct.pack('<IiiHHIIiiII', 40, img.w, img.h, 1, 1, 0,
                            len(data), 0, 0, 2, 0))
        f.write(pal)
        f.write(data)


def write_bmp(path, img):
    """a 4-bit BITMAPINFOHEADER DIB"""
    row = ((img.w * 4 + 31) // 32) * 4
    data = bytearray()
    for y in range(img.h - 1, -1, -1):
        r = bytearray(row)
        for x in range(img.w):
            c = img.px[y][x]
            if x % 2 == 0:
                r[x // 2] |= c << 4
            else:
                r[x // 2] |= c
        data += r
    pal = b''.join(struct.pack('<BBBB', b, g, r, 0) for r, g, b in PAL)
    off = 14 + 40 + len(pal)
    with open(path, 'wb') as f:
        f.write(b'BM' + struct.pack('<IHHI', off + len(data), 0, 0, off))
        f.write(struct.pack('<IiiHHIIiiII', 40, img.w, img.h, 1, 4, 0,
                            len(data), 0, 0, 16, 0))
        f.write(pal)
        f.write(data)


def all_images():
    out = {}
    for suit in range(4):
        for rank in range(13):
            rid = suit * 13 + rank + 1
            out[rid] = court_card(suit, rank) if rank >= 10 else pip_card(suit, rank)
    out[53] = blank_card()
    for cd in BACKS:
        out[cd] = back_card(cd)
    out[67] = deck_marker(67)
    out[68] = deck_marker(68)
    out.update(anim_frames())
    return out


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(2)
    outdir = sys.argv[1]
    os.makedirs(outdir, exist_ok=True)
    lines = []
    for rid, img in sorted(all_images().items()):
        name = 'c%d.bmp' % rid
        (write_bmp1 if rid == 53 else write_bmp)(os.path.join(outdir, name), img)
        lines.append('%d BITMAP MOVEABLE PURE DISCARDABLE "%s"' % (rid, name))
    with open(os.path.join(outdir, 'cards.rc2'), 'w') as f:
        f.write('\n'.join(lines) + '\n')
    write_anim_header(os.path.join(outdir, 'cardsani.h'))


if __name__ == '__main__':
    main()
