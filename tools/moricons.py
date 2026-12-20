#!/usr/bin/env python3
"""moricons - w16's MORICONS.DLL: icons for DOS programs (original art).

Windows 3.1's MORICONS.DLL is a resource-only library of 106 icons that
Program Manager's Change Icon dialog offers and that Setup's program
lists refer to by index (ExtractIcon "MORICONS.DLL", n). This set keeps
their count and the subject of each index (observed with
tests/apps/ticons.c: ExtractIcon and DrawIcon on 3.1, a screenshot), drawn
anew: where the original shows a product's logo or name, the icon here
shows what kind of program that is (a compiler, a spreadsheet, a
database, a word processor's tools), never the logo or the name.

Each image is 32 x 32 in 16 colours, with a monochrome copy (2 colours,
for displays without colour), as the original pairs them: group n (1 to
106) holds icons 2n-1 (colour) and 2n (monochrome).

usage: moricons.py OUT.DLL [--preview PNG]
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkicons import (Icon, PAL, BLACK, MAROON, GREEN, OLIVE, NAVY, PURPLE, TEAL, SILVER,  # noqa: E402
                     GRAY, RED, LIME, YELLOW, BLUE, FUCHSIA, CYAN, WHITE, CLEAR)
import stockicons  # noqa: E402
import mkne  # noqa: E402

# a 3x5 pixel font of our own for the few labels (digits, some letters)
FONT = {
    '0': '111101101101111', '1': '010110010010111', '2': '111001111100111',
    '3': '111001011001111', '4': '101101111001001', '5': '111100111001111',
    '6': '111100111101111', '7': '111001010010010', '8': '111101111101111',
    '9': '111101111001111', '.': '000000000000010', '+': '000010111010000',
    'A': '010101111101101', 'B': '110101110101110', 'C': '111100100100111',
    'D': '110101101101110', 'E': '111100110100111', 'F': '111100110100100',
    'I': '111010010010111', 'K': '101101110101101', 'M': '101111111101101',
    'N': '101111111111101', 'O': '111101101101111', 'P': '111101111100100',
    'R': '110101110101101', 'S': '111100111001111', 'T': '111010010010010',
    'V': '101101101101010', 'X': '101101010101101', 'Q': '111101101111001',
    ':': '000010000010000', '\\': '100100010001001', '>': '100010001010100',
    '_': '000000000000111', '$': '011110111011110', '?': '111001011000010',
    'L': '100100100100111', 'G': '111100101101111', 'W': '101101101111101',
    'U': '101101101101111', 'H': '101101111101101', ' ': '000000000000000',
}


def text(i, x, y, s, c):
    for ch in s:
        bits = FONT[ch]
        for r in range(5):
            for k in range(3):
                if bits[r * 3 + k] == '1':
                    i.set(x + k, y + r, c)
        x += 4


def text2(i, x, y, s, c):
    """the same font at double size"""
    for ch in s:
        bits = FONT[ch]
        for r in range(5):
            for k in range(3):
                if bits[r * 3 + k] == '1':
                    i.rect(x + 2 * k, y + 2 * r, x + 2 * k + 1, y + 2 * r + 1, c)
        x += 8


# ---- motifs ----

def monitor(i, screen=BLACK, x=3, y=2, w=26, h=19, stand=True):
    i.rect(x, y, x + w, y + h, SILVER)
    i.frame(x, y, x + w, y + h, BLACK)
    i.rect(x + 3, y + 3, x + w - 3, y + h - 3, screen)
    i.frame(x + 2, y + 2, x + w - 2, y + h - 2, GRAY)
    if stand:
        i.rect(x + w // 2 - 4, y + h + 1, x + w // 2 + 4, y + h + 2, GRAY)
        i.rect(x + 2, y + h + 3, x + w - 2, y + h + 6, SILVER)
        i.frame(x + 2, y + h + 3, x + w - 2, y + h + 6, BLACK)


def prompt(i, x, y, c=SILVER):
    text(i, x, y, 'C:\\>', c)
    i.rect(x + 16, y + 4, x + 18, y + 4, WHITE)


def sheet(i, x0=3, y0=3, x1=28, y1=28, head=NAVY, cells=WHITE, rule=GRAY):
    """a spreadsheet grid"""
    i.rect(x0, y0, x1, y1, cells)
    i.rect(x0, y0, x1, y0 + 3, head)
    i.rect(x0, y0, x0 + 4, y1, head)
    for y in range(y0 + 7, y1, 4):
        i.rect(x0 + 5, y, x1, y, rule)
    for x in range(x0 + 10, x1, 6):
        i.rect(x, y0 + 4, x, y1, rule)
    i.frame(x0, y0, x1, y1, BLACK)


def cylinder(i, x0, y0, x1, y1, body=TEAL, top=CYAN, bands=3):
    """a database drum"""
    cx = (x0 + x1) // 2
    rx = (x1 - x0) // 2
    i.rect(x0, y0 + 2, x1, y1 - 2, body)
    for y in (y0, y1 - 4):
        for x in range(x0, x1 + 1):
            d = abs(x - cx)
            dy = 2 if d < rx * 0.5 else (1 if d < rx * 0.85 else 0)
            i.rect(x, y + 2 - dy, x, y + 2 + dy, body if y != y0 else top)
            i.set(x, y + 2 - dy, BLACK)
            i.set(x, y + 2 + dy, BLACK)
    i.rect(x0, y0 + 2, x0, y1 - 2, BLACK)
    i.rect(x1, y0 + 2, x1, y1 - 2, BLACK)
    step = (y1 - y0 - 6) // (bands + 1)
    for k in range(1, bands + 1):
        y = y0 + 3 + k * step
        for x in range(x0 + 1, x1):
            d = abs(x - cx)
            dy = 2 if d < rx * 0.5 else (1 if d < rx * 0.85 else 0)
            i.set(x, y + dy, GRAY)


def db(i, label=None, body=TEAL, top=CYAN, lc=YELLOW):
    cylinder(i, 5, 2, 26, 29, body, top)
    if label:
        w = len(label) * 4 - 1
        i.rect(15 - w // 2 - 2, 13, 15 - w // 2 + w + 1, 21, NAVY)
        text(i, 15 - w // 2, 15, label, lc)


def bars(i, x0=3, y0=6, x1=28, y1=27, cols=(RED, LIME, BLUE, YELLOW), hs=(8, 14, 10, 18),
         depth=3, back=None):
    if back is not None:
        i.rect(x0, y0, x1, y1, back)
    i.line(x0 + 1, y1 - 1, x1 - 1, y1 - 1, BLACK)
    i.line(x0 + 1, y0, x0 + 1, y1 - 1, BLACK)
    n = len(cols)
    w = (x1 - x0 - 4 - depth) // n
    for k, (c, h) in enumerate(zip(cols, hs)):
        x = x0 + 3 + k * w
        top = y1 - 2 - h
        if depth:
            i.poly([(x, top), (x + depth, top - depth), (x + w - 2 + depth, top - depth),
                    (x + w - 2 + depth, y1 - 2 - depth), (x + w - 2, y1 - 2)], GRAY, BLACK)
        i.rect(x, top, x + w - 2, y1 - 2, c)
        i.frame(x, top, x + w - 2, y1 - 2, BLACK)


def envelope(i, x0=3, y0=9, x1=28, y1=24, body=WHITE, stamp=RED):
    i.rect(x0, y0, x1, y1, body)
    i.frame(x0, y0, x1, y1, BLACK)
    i.line(x0, y0, (x0 + x1) // 2, (y0 + y1) // 2, BLACK)
    i.line(x1, y0, (x0 + x1) // 2 + 1, (y0 + y1) // 2, BLACK)
    if stamp is not None:
        i.rect(x1 - 5, y0 + 2, x1 - 2, y0 + 5, stamp)


def terminal(i, screen=NAVY, x=2, y=3):
    """a keyboard terminal"""
    monitor(i, screen, x, y, 27, 16, stand=False)
    i.poly([(x + 1, y + 21), (x + 26, y + 21), (x + 28, y + 26), (x - 1, y + 26)], SILVER, BLACK)
    for k in range(x + 2, x + 26, 3):
        i.rect(k, y + 23, k + 1, y + 24, GRAY)


def modem(i, x=4, y=19):
    i.poly([(x, y + 4), (x + 3, y), (x + 23, y), (x + 23, y + 7), (x, y + 7)], SILVER, BLACK)
    for k in range(4):
        i.rect(x + 5 + 4 * k, y + 5, x + 6 + 4 * k, y + 5, (RED, LIME, LIME, YELLOW)[k])


def bolt(i, x, y, c=YELLOW):
    i.poly([(x + 4, y), (x + 9, y), (x + 6, y + 6), (x + 10, y + 6), (x + 2, y + 16),
            (x + 4, y + 9), (x, y + 9)], c, BLACK)


def wrench(i, x0, y0, x1, y1, c=SILVER):
    for d in (-1, 0, 1):
        i.line(x0 + d, y0, x1 + d, y1, c)
    i.line(x0 - 2, y0, x1 - 2, y1, BLACK)
    i.line(x0 + 2, y0, x1 + 2, y1, BLACK)
    i.disc(x0, y0, 3, c)
    i.ring(x0, y0, 3, BLACK)
    i.disc(x0 - 1, y0 - 1, 1, CLEAR)


def hammer(i, x, y, head=GRAY, handle=OLIVE):
    i.rect(x + 6, y + 6, x + 8, y + 20, handle)
    i.frame(x + 6, y + 6, x + 8, y + 20, BLACK)
    i.rect(x, y, x + 14, y + 5, head)
    i.frame(x, y, x + 14, y + 5, BLACK)


def toolbox(i, body=RED, lid=MAROON):
    i.rect(3, 14, 28, 28, body)
    i.frame(3, 14, 28, 28, BLACK)
    i.rect(3, 14, 28, 17, lid)
    i.frame(3, 14, 28, 17, BLACK)
    i.frame(11, 9, 20, 14, BLACK)
    i.frame(12, 10, 19, 14, BLACK)
    i.rect(14, 19, 17, 21, SILVER)
    i.frame(14, 19, 17, 21, BLACK)


def brush(i, x0, y0, x1, y1, tip=RED, handle=YELLOW):
    i.line(x0, y0, x1, y1, handle)
    i.line(x0 + 1, y0, x1 + 1, y1, handle)
    i.line(x0 - 1, y0, x1 - 1, y1, BLACK)
    i.line(x0 + 2, y0, x1 + 2, y1, BLACK)
    i.disc(x1, y1, 3, tip)
    i.ring(x1, y1, 3, BLACK)


def pencil(i, x0, y0, x1, y1, c=YELLOW):
    for d in (-1, 0, 1):
        i.line(x0 + d, y0 - d, x1 + d, y1 - d, c)
    i.line(x0 - 2, y0 + 2, x1 - 2, y1 + 2, BLACK)
    i.line(x0 + 2, y0 - 2, x1 + 2, y1 - 2, BLACK)
    i.set(x1 + 1, y1 + 1, BLACK)
    i.set(x1 + 2, y1 + 2, BLACK)


def globe(i, cx=16, cy=16, r=12, sea=BLUE, land=LIME):
    i.disc(cx, cy, r, sea)
    i.poly([(cx - 8, cy - 7), (cx - 2, cy - 9), (cx, cy - 4), (cx - 4, cy), (cx - 3, cy + 6),
            (cx - 7, cy + 3), (cx - 10, cy - 2)], land)
    i.poly([(cx + 3, cy - 6), (cx + 9, cy - 5), (cx + 10, cy + 1), (cx + 5, cy + 3),
            (cx + 6, cy + 9), (cx + 2, cy + 7), (cx + 2, cy)], land)
    i.ring(cx, cy, r, BLACK)


def orgchart(i, back=BLUE, box=CYAN, line=WHITE):
    i.rect(1, 2, 30, 29, back)
    i.frame(1, 2, 30, 29, BLACK)
    i.rect(12, 5, 19, 9, box)
    i.line(15, 10, 15, 13, line)
    i.line(6, 13, 25, 13, line)
    for x in (3, 12, 21):
        i.line(x + 3, 13, x + 3, 16, line)
        i.rect(x, 17, x + 7, 20, box)
    i.line(6, 21, 6, 24, line)
    i.rect(3, 25, 10, 27, box)


def cabinet(i, body=SILVER, n=3, open_=False):
    i.rect(6, 2, 25, 29, body)
    i.frame(6, 2, 25, 29, BLACK)
    h = 26 // n
    for k in range(n):
        y = 3 + k * h
        i.frame(8, y + 1, 23, y + h - 1, GRAY)
        i.rect(13, y + h // 2, 18, y + h // 2 + 1, BLACK)
    if open_:
        i.poly([(4, 12), (27, 12), (29, 18), (2, 18)], YELLOW, BLACK)
        for x in (7, 11, 15, 19):
            i.rect(x, 10, x + 2, 12, WHITE)
            i.frame(x, 10, x + 2, 12, BLACK)


def phone(i, x=0, y=0, body=RED):
    i.poly([(x + 6, y + 19), (x + 9, y + 13), (x + 22, y + 13), (x + 25, y + 19), (x + 25, y + 27),
            (x + 6, y + 27)], body, BLACK)
    i.poly([(x + 3, y + 9), (x + 28, y + 9), (x + 28, y + 12), (x + 22, y + 12), (x + 21, y + 10),
            (x + 10, y + 10), (x + 9, y + 12), (x + 3, y + 12)], BLACK, BLACK)
    for kx in (12, 15, 18):
        for ky in (17, 20, 23):
            i.rect(x + kx, y + ky, x + kx + 1, y + ky + 1, WHITE)


def calculator(i, x0=7, y0=2, x1=24, y1=29, body=GRAY):
    i.rect(x0, y0, x1, y1, body)
    i.frame(x0, y0, x1, y1, BLACK)
    i.rect(x0 + 2, y0 + 2, x1 - 2, y0 + 6, LIME)
    i.frame(x0 + 2, y0 + 2, x1 - 2, y0 + 6, BLACK)
    for kx in range(4):
        for ky in range(4):
            c = RED if (kx == 3 and ky == 3) else WHITE
            x = x0 + 2 + kx * ((x1 - x0 - 2) // 4)
            y = y0 + 9 + ky * ((y1 - y0 - 10) // 4)
            i.rect(x, y, x + 1, y + 2, c)


def clock(i, cx=16, cy=16, r=12, face=WHITE, rim=RED):
    i.disc(cx, cy, r, rim)
    i.disc(cx, cy, r - 2, face)
    i.ring(cx, cy, r, BLACK)
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0)):
        i.set(cx + dx * (r - 4), cy + dy * (r - 4), BLACK)
    i.line(cx, cy, cx, cy - r + 5, BLACK)
    i.line(cx, cy, cx + r - 6, cy + 2, BLACK)


def calendar(i, x0=4, y0=4, x1=27, y1=28, head=RED):
    i.rect(x0, y0, x1, y1, WHITE)
    i.rect(x0, y0, x1, y0 + 5, head)
    i.frame(x0, y0, x1, y1, BLACK)
    for ky in range(4):
        for kx in range(5):
            i.rect(x0 + 3 + kx * 4, y0 + 8 + ky * 4, x0 + 4 + kx * 4, y0 + 9 + ky * 4, GRAY)
    i.rect(x0 + 7, y0 + 12, x0 + 8, y0 + 13, RED)


def magnifier(i, cx=13, cy=13, r=8):
    i.disc(cx, cy, r, CYAN)
    i.ring(cx, cy, r, BLACK)
    i.ring(cx, cy, r - 1, NAVY)
    for d in (-1, 0, 1):
        i.line(cx + 6 + d, cy + 6, cx + 14 + d, cy + 14, MAROON)
    i.set(cx - 3, cy - 3, WHITE)
    i.set(cx - 4, cy - 2, WHITE)


def floppy(i, x0=4, y0=4, body=NAVY):
    i.rect(x0, y0, x0 + 22, y0 + 22, body)
    i.frame(x0, y0, x0 + 22, y0 + 22, BLACK)
    i.rect(x0 + 6, y0, x0 + 16, y0 + 7, SILVER)
    i.rect(x0 + 12, y0 + 1, x0 + 14, y0 + 6, body)
    i.rect(x0 + 4, y0 + 11, x0 + 18, y0 + 22, WHITE)
    for y in (y0 + 14, y0 + 17):
        i.rect(x0 + 6, y, x0 + 16, y, GRAY)


def tree(i, c=YELLOW):
    """a directory tree: folders on a branching line"""
    def folder(x, y):
        i.rect(x, y + 1, x + 9, y + 7, c)
        i.rect(x, y, x + 4, y + 1, c)
        i.frame(x, y + 1, x + 9, y + 7, BLACK)
    folder(2, 2)
    i.line(5, 10, 5, 25, BLACK)
    for y in (13, 22):
        i.line(5, y + 3, 11, y + 3, BLACK)
        folder(12, y)


def doc_with(i, fn, body=WHITE):
    """a page with a small picture on it"""
    i.page(4, 2, 26, 29, 5, body)
    fn(i)


def lines(i, x0, y0, x1, n, step=3, c=GRAY):
    for k in range(n):
        i.rect(x0, y0 + k * step, x1 - (k % 3) * 2, y0 + k * step, c)


def badge(i, c=SILVER, edge=GRAY):
    """the frame several of the word processor family's icons share"""
    i.rect(1, 1, 30, 30, c)
    i.frame(1, 1, 30, 30, BLACK)
    i.line(2, 30, 30, 30, edge)
    i.line(30, 2, 30, 30, edge)
    i.line(2, 2, 29, 2, WHITE)
    i.line(2, 2, 2, 29, WHITE)


def wp(i, inner):
    """the word processor family: a quill on a framed tile, then a tool"""
    badge(i)
    i.poly([(4, 12), (11, 3), (13, 4), (7, 12)], WHITE, NAVY)
    i.line(4, 12, 3, 14, BLACK)
    inner(i)


def letter(i, x, y, ch, c=NAVY):
    text2(i, x, y, ch, c)


def version(i, label, top=None, c=NAVY):
    """a framed tile with a version number (a release of one program)"""
    badge(i)
    if top:
        text(i, 16 - (len(top) * 4 - 1) // 2, 5, top, BLACK)
    w = len(label) * 8 - 2
    text2(i, 16 - w // 2, 15, label, c)


# ---- the 106 icons: index, subject in 3.1's, ours ----

def m00(i):  # DOS program: a monitor with a prompt
    monitor(i, NAVY)
    prompt(i, 7, 9, WHITE)


def m01(i):  # DOS shell: bold coloured letters on a stack of disks
    floppy(i, 2, 7, GRAY)
    text2(i, 4, 2, 'DOS', RED)


def m02(i):  # factory: an industry program
    i.rect(2, 16, 29, 28, MAROON)
    i.frame(2, 16, 29, 28, BLACK)
    i.poly([(2, 16), (9, 10), (9, 16), (16, 10), (16, 16), (23, 10), (23, 16)], RED, BLACK)
    i.rect(24, 3, 27, 16, GRAY)
    i.frame(24, 3, 27, 16, BLACK)
    for x in (5, 12, 19):
        i.rect(x, 20, x + 3, 24, YELLOW)
    i.disc(22, 1, 1, SILVER)


def m03(i):  # C compiler: a large letter over code lines
    i.page(4, 2, 27, 29)
    lines(i, 7, 18, 24, 4)
    text2(i, 7, 4, 'C', BLUE)


def m04(i):  # landscape: mountains, a flight or map program
    i.rect(1, 4, 30, 27, CYAN)
    i.poly([(1, 22), (9, 10), (15, 18), (21, 8), (30, 20), (30, 27), (1, 27)], GREEN, BLACK)
    i.poly([(9, 10), (11, 13), (7, 13)], WHITE)
    i.poly([(21, 8), (24, 12), (18, 12)], WHITE)
    i.disc(25, 7, 2, YELLOW)
    i.frame(1, 4, 30, 27, BLACK)


def m05(i):  # a computer with a disk: disk utilities
    monitor(i, TEAL, 2, 2, 20, 15)
    i.rect(16, 16, 29, 29, NAVY)
    i.frame(16, 16, 29, 29, BLACK)
    i.rect(19, 16, 26, 20, SILVER)
    i.rect(18, 23, 27, 29, WHITE)


def m06(i):  # calculator over a ledger: figures
    i.page(2, 6, 20, 29)
    lines(i, 5, 11, 17, 5, 3, GREEN)
    calculator(i, 15, 2, 29, 26)


def m07(i):  # paper and pen on a ruler: writing and drawing
    i.page(3, 5, 22, 29)
    lines(i, 6, 10, 19, 5)
    i.poly([(18, 28), (30, 16), (30, 20), (22, 28)], YELLOW, BLACK)
    pencil(i, 28, 3, 17, 14)


def m08(i):  # a computer that teaches: an apple and a book on screen
    monitor(i, WHITE, 3, 2, 26, 18)
    i.disc(16, 11, 4, RED)
    i.rect(16, 5, 17, 7, GREEN)


def m09(i):  # word processor: pages with a large W
    i.page(3, 2, 22, 25)
    lines(i, 6, 7, 19, 6)
    text2(i, 17, 16, 'W', NAVY)


def m10(i):  # integrated suite: page, chart and grid together
    i.page(2, 2, 17, 21)
    lines(i, 4, 7, 14, 4)
    sheet(i, 14, 14, 29, 29, GREEN)
    bars(i, 15, 2, 29, 14, depth=0, cols=(RED, BLUE), hs=(5, 8))


def m11(i):  # writing: a pen over a page
    i.page(4, 3, 25, 29)
    lines(i, 7, 9, 22, 6)
    pencil(i, 29, 2, 15, 16, RED)


def m12(i):  # painting: a brush and palette
    i.poly([(2, 14), (10, 8), (22, 9), (27, 16), (22, 26), (8, 27), (2, 21)], YELLOW, BLACK)
    for x, y, c in ((8, 13, RED), (14, 12, BLUE), (20, 14, LIME), (8, 21, FUCHSIA)):
        i.disc(x, y, 2, c)
    i.disc(16, 20, 2, CLEAR)
    brush(i, 30, 1, 21, 13, CYAN, MAROON)


def m13(i):  # tools: a hammer and screwdriver
    hammer(i, 3, 4)
    i.line(28, 3, 18, 24, NAVY)
    i.line(29, 3, 19, 24, NAVY)
    i.rect(17, 24, 20, 28, RED)
    i.frame(17, 24, 20, 28, BLACK)


def m14(i):  # a toolbox
    toolbox(i, TEAL, NAVY)
    i.line(8, 13, 14, 5, GRAY)


def m15(i):  # wrench and screwdriver
    wrench(i, 8, 6, 24, 26)
    i.line(25, 4, 9, 24, RED)
    i.line(26, 4, 10, 24, RED)
    i.line(27, 4, 11, 24, BLACK)


def m16(i):  # a red toolbox
    toolbox(i)
    i.line(19, 13, 26, 6, GRAY)
    i.line(20, 13, 27, 6, BLACK)


def m17(i):  # presentation: a page of charts in a folder
    i.rect(2, 8, 29, 28, YELLOW)
    i.frame(2, 8, 29, 28, BLACK)
    i.rect(2, 5, 12, 8, YELLOW)
    i.frame(2, 5, 12, 8, BLACK)
    i.page(8, 2, 26, 22)
    bars(i, 9, 8, 25, 21, depth=0, cols=(RED, BLUE, LIME), hs=(5, 9, 7))


def m18(i):  # forms or calculation on a screen
    i.rect(1, 3, 30, 28, NAVY)
    i.frame(1, 3, 30, 28, BLACK)
    i.rect(4, 6, 16, 11, CYAN)
    for kx in range(3):
        for ky in range(3):
            i.rect(19 + kx * 4, 6 + ky * 4, 21 + kx * 4, 8 + ky * 4, WHITE)
    i.rect(4, 15, 16, 25, YELLOW)
    lines(i, 6, 17, 14, 3, 3, BLACK)


def m19(i):  # money: a ledger with a coin
    i.page(3, 2, 24, 29)
    lines(i, 6, 8, 21, 6, 3, GREEN)
    i.disc(22, 22, 7, YELLOW)
    i.ring(22, 22, 7, OLIVE)
    text(i, 21, 20, '$', OLIVE)


def m20(i):  # graphics: a striped heart shape
    i.poly([(16, 29), (2, 14), (3, 6), (9, 3), (16, 9), (23, 3), (29, 6), (30, 14)], WHITE, BLACK)
    for y in range(6, 27, 3):
        for x in range(2, 31):
            if i.px[y][x] == WHITE:
                i.set(x, y, RED)


def m21(i):  # a note to oneself: a sticky note with an exclamation
    i.rect(4, 3, 27, 27, YELLOW)
    i.frame(4, 3, 27, 27, BLACK)
    i.poly([(21, 27), (27, 21), (27, 27)], OLIVE, BLACK)
    i.rect(14, 7, 17, 18, RED)
    i.rect(14, 21, 17, 23, RED)


def m22(i):  # a cheerful face: entertainment
    i.poly([(16, 1), (30, 15), (16, 29), (2, 15)], YELLOW, BLACK)
    i.rect(11, 11, 12, 13, BLACK)
    i.rect(19, 11, 20, 13, BLACK)
    i.line(10, 18, 13, 21, BLACK)
    i.line(13, 21, 18, 21, BLACK)
    i.line(18, 21, 21, 18, BLACK)


def m23(i):  # C++ compiler
    i.rect(1, 6, 30, 26, NAVY)
    i.frame(1, 6, 30, 26, BLACK)
    text2(i, 4, 11, 'C', YELLOW)
    text(i, 13, 14, '++', YELLOW)
    i.rect(1, 2, 30, 5, YELLOW)
    i.frame(1, 2, 30, 5, BLACK)


def m24(i):  # spreadsheet: a tile with a grid
    badge(i)
    sheet(i, 5, 5, 26, 26, MAROON)


def m25(i):  # Pascal compiler: a tile with code
    badge(i)
    text(i, 5, 5, 'PAS', NAVY)
    lines(i, 5, 14, 26, 5, 3, BLACK)


def m26(i):  # database, release 3.0
    badge(i)
    cylinder(i, 9, 3, 22, 14, TEAL, CYAN, 1)
    text2(i, 6, 18, '3', NAVY)
    i.rect(15, 26, 16, 27, NAVY)
    text2(i, 19, 18, '0', NAVY)


def m27(i):  # database, release 3.5
    badge(i)
    cylinder(i, 9, 3, 22, 14, TEAL, CYAN, 1)
    text2(i, 6, 18, '3', NAVY)
    i.rect(15, 26, 16, 27, NAVY)
    text2(i, 19, 18, '5', NAVY)


def m28(i):  # database, a second edition
    badge(i)
    cylinder(i, 9, 3, 22, 14, TEAL, CYAN, 1)
    text2(i, 8, 18, 'SE', NAVY)


def m29(i):  # a database: cards filed by key
    badge(i)
    cylinder(i, 7, 4, 24, 27, NAVY, BLUE, 3)


def m30(i):  # accounting: a ledger on a diamond
    i.poly([(16, 1), (30, 15), (16, 29), (2, 15)], PURPLE, BLACK)
    i.rect(10, 10, 21, 20, WHITE)
    i.frame(10, 10, 21, 20, BLACK)
    for y in (13, 16):
        i.rect(12, y, 19, y, GREEN)


def m31(i):  # accounting add-on: a diamond with plus signs
    i.poly([(16, 3), (28, 15), (16, 27), (4, 15)], FUCHSIA, BLACK)
    for x, y in ((3, 3), (28, 3), (3, 28), (28, 28)):
        i.rect(x - 2, y, x + 2, y, PURPLE)
        i.rect(x, y - 2, x, y + 2, PURPLE)
    text(i, 15, 13, '+', WHITE)
    i.rect(12, 15, 20, 15, WHITE)
    i.rect(16, 11, 16, 19, WHITE)


def m32(i):  # DOS program (the same as 0, on its own)
    monitor(i, BLACK)
    prompt(i, 7, 9)


def m33(i):  # drawing: diagonal hatching beside a yellow bar
    for k in range(0, 24, 3):
        i.line(2, 4 + k, 2 + 24 - k, 4 + 24, RED)
    i.rect(26, 2, 29, 29, YELLOW)
    i.frame(26, 2, 29, 29, BLACK)


def m34(i):  # drawing: the same hatching in another colour
    for k in range(0, 24, 3):
        i.line(2, 4 + k, 2 + 24 - k, 4 + 24, PURPLE)
    i.rect(26, 2, 29, 29, CYAN)
    i.frame(26, 2, 29, 29, BLACK)


def m35(i):  # design: a rising wave of lines
    i.rect(2, 2, 29, 29, NAVY)
    for k in range(0, 22, 3):
        i.line(4, 26 - k, 27, 18 - k, WHITE)
    i.frame(2, 2, 29, 29, BLACK)


def m36(i):  # database: a drum in a frame of diagonals
    i.poly([(2, 2), (29, 2), (16, 29)], CYAN, BLACK)
    cylinder(i, 9, 4, 22, 18, TEAL, WHITE, 1)


def m37(i):  # communications, one release: a modem and a number 4
    terminal(i, TEAL, 2, 2)
    text2(i, 12, 6, '4', YELLOW)


def m38(i):  # communications, another: the modem and a 16
    terminal(i, MAROON, 2, 2)
    text(i, 11, 9, '16', YELLOW)


def m39(i):  # remote control: two computers and a lightning link
    monitor(i, BLUE, 1, 1, 13, 9, stand=False)
    monitor(i, BLUE, 1, 18, 13, 9, stand=False)
    bolt(i, 17, 8, YELLOW)
    i.line(15, 6, 20, 6, BLACK)
    i.line(15, 23, 20, 23, BLACK)


def m40(i):  # mail: an envelope
    envelope(i)


def m41(i):  # connection: a computer and a plug
    monitor(i, TEAL, 1, 6, 15, 12)
    i.line(17, 16, 22, 16, BLACK)
    i.rect(22, 13, 26, 19, GRAY)
    i.frame(22, 13, 26, 19, BLACK)
    i.rect(27, 14, 29, 14, BLACK)
    i.rect(27, 18, 29, 18, BLACK)


def m42(i):  # a list: a page of red lines
    i.page(5, 2, 26, 29)
    lines(i, 8, 7, 23, 7, 3, RED)


def m43(i):  # a terminal emulator
    terminal(i, NAVY)
    text(i, 7, 7, 'VT', WHITE)
    i.rect(16, 11, 18, 11, WHITE)


def m44(i):  # a network: a dish and two linked boxes
    i.poly([(18, 2), (29, 10), (22, 13)], SILVER, BLACK)
    i.line(22, 8, 22, 15, BLACK)
    for x in (2, 18):
        i.rect(x, 18, x + 11, 24, SILVER)
        i.frame(x, 18, x + 11, 24, BLACK)
        i.rect(x + 2, 20, x + 5, 21, LIME)
    i.line(14, 21, 17, 21, BLACK)
    i.line(22, 15, 22, 17, BLACK)


def m45(i):  # network protocols: a green plate with a cable
    i.rect(2, 6, 29, 24, GREEN)
    i.frame(2, 6, 29, 24, BLACK)
    i.frame(4, 8, 27, 22, LIME)
    text(i, 6, 13, 'NET', WHITE)
    i.line(16, 24, 16, 29, BLACK)


def m46(i):  # backup: tapes in colours
    for k, c in enumerate((RED, LIME, YELLOW, CYAN)):
        x = 2 + k * 7
        i.rect(x, 8, x + 5, 28, c)
        i.frame(x, 8, x + 5, 28, BLACK)
        i.disc(x + 2, 13, 1, BLACK)
    i.rect(2, 2, 29, 6, NAVY)
    i.frame(2, 2, 29, 6, BLACK)


def m47(i):  # backup: a tree of files to a tape
    i.rect(2, 2, 29, 6, NAVY)
    i.frame(2, 2, 29, 6, BLACK)
    i.rect(2, 7, 29, 29, BLUE)
    i.line(6, 10, 6, 24, WHITE)
    for y in (12, 17, 22):
        i.line(6, y, 12, y, WHITE)
        i.rect(13, y - 1, 18, y + 1, YELLOW)
    i.frame(2, 7, 29, 29, BLACK)


def m48(i):  # a utility suite: a red tile with a sign
    i.rect(3, 3, 28, 28, RED)
    i.frame(3, 3, 28, 28, BLACK)
    text2(i, 12, 7, '$', WHITE)


def m49(i):  # home and garden: a flower in a pot
    i.rect(15, 12, 16, 24, GREEN)
    for dx, dy in ((0, -5), (5, 0), (0, 5), (-5, 0), (4, -4), (4, 4), (-4, 4), (-4, -4)):
        i.disc(16 + dx, 8 + dy, 2, YELLOW)
    i.disc(16, 8, 2, OLIVE)
    i.poly([(9, 23), (23, 23), (21, 29), (11, 29)], MAROON, BLACK)
    i.poly([(16, 18), (22, 15), (17, 20)], LIME)


def m50(i):  # spreadsheet: a grid with numbers
    sheet(i, 2, 2, 29, 29, NAVY)
    text(i, 12, 8, '123', BLACK)


def m51(i):  # spreadsheet, another release: grid and numbers on purple
    sheet(i, 2, 2, 29, 29, PURPLE)
    text(i, 12, 8, '123', BLACK)
    i.rect(12, 16, 22, 16, RED)


def m52(i):  # address book: a notebook and a handset
    i.rect(8, 2, 28, 29, BLUE)
    i.frame(8, 2, 28, 29, BLACK)
    for y in range(4, 28, 4):
        i.rect(6, y, 9, y + 1, SILVER)
    i.rect(12, 6, 25, 25, WHITE)
    lines(i, 14, 9, 24, 5, 3, GRAY)
    i.poly([(2, 4), (6, 3), (7, 8), (5, 9), (5, 20), (7, 21), (6, 27), (2, 26)], RED, BLACK)


def m53(i):  # a presentation: a pie chart on a tilted tile
    i.poly([(16, 1), (30, 15), (16, 29), (2, 15)], MAROON, BLACK)
    i.disc(16, 15, 7, WHITE)
    i.poly([(16, 15), (16, 8), (22, 11), (23, 15)], CYAN)
    i.poly([(16, 15), (23, 15), (20, 21)], YELLOW)
    i.ring(16, 15, 7, BLACK)


def m54(i):  # electronic mail: a stamp
    i.rect(3, 3, 28, 28, YELLOW)
    for k in range(3, 29, 3):
        for x, y in ((k, 2), (k, 29), (2, k), (29, k)):
            i.set(x, y, YELLOW)
    i.frame(6, 6, 25, 25, BLACK)
    envelope(i, 9, 11, 22, 20, WHITE, None)


def m55(i):  # a ship: a game or travel program
    i.rect(1, 22, 30, 29, BLUE)
    i.poly([(3, 18), (28, 18), (24, 25), (7, 25)], MAROON, BLACK)
    i.rect(14, 4, 15, 18, BLACK)
    i.poly([(16, 4), (27, 16), (16, 16)], WHITE, BLACK)
    i.poly([(13, 7), (13, 16), (5, 16)], YELLOW, BLACK)
    i.rect(14, 2, 19, 4, RED)


def m56(i):  # communications: a page relayed between machines
    i.page(3, 2, 22, 22)
    lines(i, 6, 7, 19, 4, 3, FUCHSIA)
    i.poly([(20, 22), (28, 22), (28, 19), (31, 24), (28, 29), (28, 26), (20, 26)], LIME, BLACK)


def m57(i):  # a design program: triangles
    i.poly([(16, 2), (23, 14), (9, 14)], RED, BLACK)
    i.poly([(9, 15), (16, 27), (2, 27)], RED, BLACK)
    i.poly([(23, 15), (30, 27), (16, 27)], RED, BLACK)


def m58(i):  # a screen designer: a framed panel of fields
    i.rect(1, 2, 30, 29, BLUE)
    i.frame(1, 2, 30, 29, BLACK)
    i.rect(4, 5, 27, 9, CYAN)
    for y in (13, 18, 23):
        i.rect(5, y, 11, y + 2, WHITE)
        i.rect(14, y, 26, y + 2, CYAN)


def m59(i):  # business graphics: a bar chart
    bars(i, 1, 4, 30, 28, (RED, LIME, BLUE), (10, 16, 20))


def m60(i):  # business graphics: another bar chart
    bars(i, 1, 4, 30, 28, (YELLOW, RED, LIME), (12, 18, 9))


def m61(i):  # maps: a globe on black
    i.rect(1, 2, 30, 29, BLACK)
    globe(i, 16, 16, 12, TEAL, LIME)


def m62(i):  # organisation charts
    orgchart(i)


def m63(i):  # organisation charts, a red-titled release
    orgchart(i)
    i.rect(1, 2, 30, 4, RED)


def m64(i):  # signatures and handwriting: a hand with a pen
    i.rect(2, 2, 29, 29, SILVER)
    i.frame(2, 2, 29, 29, BLACK)
    i.poly([(6, 25), (6, 17), (12, 12), (20, 14), (24, 21), (18, 26)], WHITE, BLACK)
    pencil(i, 27, 4, 16, 15, NAVY)
    i.line(4, 27, 14, 27, BLACK)


def m65(i):  # filing: an open drawer of folders
    cabinet(i, SILVER, 3, True)


def m66(i):  # a triangle: a design tool
    i.poly([(16, 4), (29, 27), (2, 27)], BLUE, NAVY)


def m67(i):  # a telephone with a computer: telephony
    monitor(i, CYAN, 13, 1, 17, 11, stand=False)
    phone(i, -2, 4)


def m68(i):  # faxing: a page going into a machine
    stockicons.i15(i)
    i.rect(24, 2, 29, 7, TEAL)


def wptool_calc(i):
    calculator(i, 14, 9, 27, 27, SILVER)


def wptool_grid(i):
    sheet(i, 12, 12, 27, 27, NAVY)


def wptool_file(i):
    i.rect(10, 15, 27, 26, YELLOW)
    i.frame(10, 15, 27, 26, BLACK)
    i.page(13, 11, 24, 22)


def wptool_chart(i):
    bars(i, 10, 11, 28, 27, (RED, LIME, BLUE), (5, 9, 7), depth=0)


def wptool_edit(i):
    i.page(12, 10, 26, 27)
    lines(i, 14, 15, 23, 4)
    pencil(i, 28, 9, 18, 19, YELLOW)


def wptool_folder(i):
    i.rect(11, 14, 27, 26, YELLOW)
    i.rect(11, 12, 17, 14, YELLOW)
    i.frame(11, 14, 27, 26, BLACK)
    i.rect(14, 18, 24, 18, OLIVE)


def wptool_pen(i):
    i.line(8, 26, 25, 9, RED)
    i.line(9, 26, 26, 9, RED)
    i.line(10, 26, 27, 9, BLACK)
    i.line(7, 22, 12, 27, NAVY)


def wptool_mail(i):
    envelope(i, 10, 13, 27, 25, WHITE, PURPLE)


def wptool_notes(i):
    i.rect(11, 10, 26, 27, WHITE)
    i.frame(11, 10, 26, 27, BLACK)
    for x in range(12, 26, 3):
        i.rect(x, 9, x + 1, 11, GRAY)
    lines(i, 13, 15, 24, 4)


def wptool_plot(i):
    i.rect(10, 11, 27, 27, WHITE)
    i.frame(10, 11, 27, 27, BLACK)
    i.line(11, 24, 15, 20, RED)
    i.line(15, 20, 18, 22, RED)
    i.line(18, 22, 22, 15, RED)
    i.line(22, 15, 26, 13, RED)


def wptool_clock(i):
    clock(i, 19, 19, 8, WHITE, PURPLE)


def wptool_cards(i):
    for k in range(3):
        i.rect(11 + k * 2, 12 + k * 3, 24 + k * 2, 20 + k * 3, WHITE)
        i.frame(11 + k * 2, 12 + k * 3, 24 + k * 2, 20 + k * 3, BLACK)


def wptool_big(i):
    i.poly([(6, 26), (22, 6), (26, 8), (11, 27)], WHITE, NAVY)
    i.line(6, 26, 5, 29, BLACK)


def m69(i):
    wp(i, wptool_calc)  # word processor family: calculator


def m70(i):
    wp(i, wptool_grid)  # word processor family: tables


def m71(i):
    wp(i, wptool_file)  # word processor family: file manager


def m72(i):
    wp(i, wptool_chart)  # word processor family: charts


def m73(i):
    wp(i, wptool_edit)  # word processor family: editor


def m74(i):
    wp(i, wptool_folder)  # word processor family: office shell


def m75(i):
    wp(i, wptool_pen)  # word processor family: the word processor


def m76(i):
    wp(i, wptool_mail)  # word processor family: mail


def m77(i):
    wp(i, wptool_notes)  # word processor family: notebook


def m78(i):
    wp(i, wptool_plot)  # word processor family: planner graph


def m79(i):
    wp(i, wptool_clock)  # word processor family: scheduler


def m80(i):
    wp(i, wptool_cards)  # word processor family: card files


def m81(i):  # word processor family: its main program
    badge(i)
    wptool_big(i)
    i.line(4, 22, 12, 29, NAVY)


def m82(i):  # a database, release 1
    version(i, '1', 'DB')


def m83(i):  # a database, release 2
    version(i, '2', 'DB')


def m84(i):  # a database, release 4
    version(i, '4', 'DB')


def m85(i):  # a database, release 7
    version(i, '7', 'DB')


def m86(i):  # a database, release 8
    version(i, '8', 'DB')


def m87(i):  # network mail: a tile with an envelope
    badge(i)
    text(i, 6, 4, 'NET', BLACK)
    envelope(i, 6, 12, 25, 25, WHITE, RED)


def m88(i):  # a database, release IV+: a brush over a drum
    cylinder(i, 4, 8, 21, 28, OLIVE, YELLOW, 2)
    brush(i, 29, 1, 19, 11, BLUE, NAVY)
    text(i, 21, 24, '4+', BLACK)


def m89(i):  # a graphical environment: a large cross over a bar
    i.line(3, 2, 28, 20, RED)
    i.line(28, 2, 3, 20, RED)
    for d in (-1, 1):
        i.line(3 + d, 2, 28 + d, 20, RED)
        i.line(28 + d, 2, 3 + d, 20, RED)
    i.rect(1, 23, 30, 29, BLUE)
    i.frame(1, 23, 30, 29, BLACK)


def m90(i):  # finding files: a magnifier over a page
    i.page(3, 2, 24, 29)
    magnifier(i, 14, 14, 7)


def m91(i):  # a database with an animal: a fox's head in outline
    i.poly([(4, 3), (11, 10), (21, 10), (28, 3), (27, 14), (22, 22), (16, 28),
            (10, 22), (5, 14)], WHITE, RED)
    i.rect(11, 14, 12, 15, RED)
    i.rect(20, 14, 21, 15, RED)
    i.rect(15, 24, 17, 25, RED)


def m92(i):  # charts: a green and red bar chart
    bars(i, 1, 4, 30, 28, (GREEN, RED, LIME), (14, 8, 19))


def m93(i):  # a spreadsheet, release 5: a sheet with a large 5
    sheet(i, 2, 2, 22, 22, NAVY)
    i.poly([(14, 12), (29, 8), (30, 28), (16, 30)], YELLOW, BLACK)
    text2(i, 18, 13, '5', NAVY)


def m94(i):  # office: page, chart, files and phone together
    i.page(2, 2, 13, 14)
    bars(i, 16, 2, 29, 14, (RED, BLUE), (6, 9), depth=0)
    i.rect(3, 18, 13, 29, BLUE)
    i.frame(3, 18, 13, 29, BLACK)
    i.rect(5, 18, 11, 21, WHITE)
    i.poly([(17, 22), (19, 18), (27, 18), (29, 22), (29, 29), (17, 29)], RED, BLACK)


def m95(i):  # music: notes on a tile
    i.poly([(16, 1), (30, 15), (16, 29), (2, 15)], PURPLE, BLACK)
    i.disc(12, 21, 3, BLACK)
    i.disc(21, 18, 3, BLACK)
    i.rect(14, 7, 15, 21, BLACK)
    i.rect(23, 5, 24, 18, BLACK)
    i.rect(14, 5, 24, 7, BLACK)


def m96(i):  # statistics: a curve with figures
    i.rect(1, 2, 30, 29, CYAN)
    i.frame(1, 2, 30, 29, BLACK)
    text(i, 4, 4, '604', NAVY)
    for x in range(3, 29):
        d = (x - 16) / 5.0
        y = 27 - int(14 * 2.718 ** (-d * d / 2))
        i.set(x, y, BLACK)
        i.set(x, y + 1, BLACK)


def m97(i):  # a desk organiser: a calendar page with a number
    calendar(i, 3, 3, 28, 28, BLUE)
    text(i, 6, 4, '2.0', WHITE)


def m98(i):  # DOS program (again, as 0)
    monitor(i, NAVY)
    prompt(i, 7, 9, WHITE)


def m99(i):  # a program on a desk with a page: a DOS program's documents
    monitor(i, NAVY, 2, 2, 18, 13)
    prompt(i, 5, 7, WHITE)
    i.page(16, 12, 29, 29)
    lines(i, 18, 18, 27, 4)


def m100(i):  # a DOS program with a mouse
    monitor(i, NAVY, 2, 2, 20, 15)
    prompt(i, 5, 8, WHITE)
    i.poly([(22, 19), (28, 19), (29, 27), (21, 27)], SILVER, BLACK)
    i.line(25, 19, 25, 22, BLACK)
    i.line(25, 19, 25, 14, BLACK)


def m101(i):  # a typesetting program: letters on a blue tile
    i.rect(2, 2, 29, 29, BLUE)
    i.frame(2, 2, 29, 29, BLACK)
    text2(i, 5, 5, 'A', WHITE)
    text2(i, 15, 15, 'T', CYAN)


def m102(i):  # office machines: a calculator with a handset
    calculator(i, 2, 2, 20, 29, SILVER)
    i.poly([(23, 4), (28, 3), (29, 9), (26, 10), (26, 21), (29, 22), (28, 28), (23, 27)],
           GRAY, BLACK)


def m103(i):  # a directory tree with a moving folder
    tree(i)
    i.line(20, 5, 26, 11, RED)
    i.line(26, 11, 26, 7, RED)
    i.line(26, 11, 22, 11, RED)


def m104(i):  # a DOS computer: system unit and screen
    i.rect(2, 20, 29, 28, SILVER)
    i.frame(2, 20, 29, 28, BLACK)
    i.rect(18, 23, 26, 24, BLACK)
    monitor(i, NAVY, 5, 2, 21, 15, stand=False)
    prompt(i, 9, 8, WHITE)


def m105(i):  # a filing cabinet
    cabinet(i, SILVER, 2)


ICONS = [globals()['m%02d' % n] for n in range(106)]


def make(n):
    i = Icon()
    ICONS[n](i)
    return i


# ---- images ----

def image(icon, mono=False):
    """one RT_ICON resource: BITMAPINFOHEADER, palette, XOR bits, AND mask"""
    rows, mask = [], []
    for y in range(31, -1, -1):
        m = 0
        for x in range(32):
            m = (m << 1) | (1 if icon.px[y][x] is CLEAR else 0)
        mask.append(struct.pack('>I', m))
        if mono:
            v = 0
            for x in range(32):
                c = icon.px[y][x]
                r, g, b = PAL[c] if c is not None else (0, 0, 0)
                v = (v << 1) | (1 if c is not None and 30 * r + 59 * g + 11 * b >= 12800 else 0)
            rows.append(struct.pack('>I', v))
        else:
            row = bytearray()
            for x in range(0, 32, 2):
                a, b = icon.px[y][x], icon.px[y][x + 1]
                row.append(((a or 0) << 4) | (b or 0))
            rows.append(bytes(row))
    xor, andm = b''.join(rows), b''.join(mask)
    bits = 1 if mono else 4
    bih = struct.pack('<IiiHHIIiiII', 40, 32, 64, 1, bits, 0, len(xor) + len(andm), 0, 0,
                      2 if mono else 16, 0)
    pal = PAL if not mono else [(0, 0, 0), (255, 255, 255)]
    return bih + b''.join(struct.pack('<BBBB', b, g, r, 0) for r, g, b in pal) + xor + andm


def group(n, colour, mono):
    """RT_GROUP_ICON n: the colour image 2n-1 and the monochrome 2n"""
    d = struct.pack('<HHH', 0, 1, 2)
    d += struct.pack('<BBBBHHIH', 32, 32, 16, 0, 1, 4, len(colour), 2 * n - 1)
    d += struct.pack('<BBBBHHIH', 32, 32, 2, 0, 1, 1, len(mono), 2 * n)
    return d


def build():
    icons, groups = [], []
    for k in range(len(ICONS)):
        ic = make(k)
        c, m = image(ic), image(ic, True)
        icons += [(3, 2 * k + 1, c, None), (3, 2 * k + 2, m, None)]
        groups.append((14, k + 1, group(k + 1, c, m), None))
    return mkne.build('MORICONS', 'w16 DOS Application Icons', icons + groups)


def preview(path):
    """a PNG of every icon, 15 across, for looking at the art"""
    import zlib
    cols, cell = 15, 40
    w, h = cols * cell, ((len(ICONS) + cols - 1) // cols) * cell
    px = [[(255, 255, 255)] * w for _ in range(h)]
    for k in range(len(ICONS)):
        ic = make(k)
        ox, oy = (k % cols) * cell + 4, (k // cols) * cell + 4
        for y in range(32):
            for x in range(32):
                c = ic.px[y][x]
                if c is not None:
                    px[oy + y][ox + x] = PAL[c]
    raw = b''.join(b'\0' + bytes(v for p in row for v in p) for row in px)

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
           + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
    open(path, 'wb').write(png)


def main():
    out = sys.argv[1]
    if len(sys.argv) > 3 and sys.argv[2] == '--preview':
        preview(sys.argv[3])
    open(out, 'wb').write(build())


if __name__ == '__main__':
    main()
