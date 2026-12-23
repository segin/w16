#!/usr/bin/env python3
"""mkwftool - the pictures of w16 File Manager's toolbar: our own artwork
(ARCHITECTURE.md 6.8), one 4-bit .BMP of 432 x 39 pixels.

  rows 0-14   27 buttons, 16 x 15 each, on silver (the button's face), in
              the order File Manager's table has them (shell/winfile/bars.c)
  rows 15-24  six small drives for the drive box, 16 x 10 each, on magenta
              (the ground behind them): CD-ROM, floppy, hard disk, RAM
              disk, network, network (not connected)
  rows 25-38  the same drives for the drive bar of that look, 23 x 14 each

usage: mkwftool.py OUT.BMP
"""
import struct
import sys

PAL = [(0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0), (0, 0, 128), (128, 0, 128), (0, 128, 128),
       (192, 192, 192), (128, 128, 128), (255, 0, 0), (0, 255, 0), (255, 255, 0), (0, 0, 255),
       (255, 0, 255), (0, 255, 255), (255, 255, 255)]
# a letter a colour: '.' the face
KEY = {'.': 7, '#': 0, 'W': 15, 's': 8, 'Y': 11, 'o': 3, 'B': 12, 'n': 4, 'R': 9, 'm': 1, 'G': 10, 'g': 2,
       't': 6, 'C': 14, 'M': 13}


def art(*rows):
    """15 rows of 16 from rows that may be shorter (padded with face)."""
    rows = [r.ljust(16, '.')[:16] for r in rows]
    return rows + ['.' * 16] * (15 - len(rows))


LETTERS = {
    'A': ('.#.', '#.#', '###', '#.#', '#.#'), 'Z': ('###', '..#', '.#.', '#..', '###'),
    'T': ('###', '.#.', '.#.', '.#.', '.#.'),
}


def with_letters(base, *put):
    g = [list(r) for r in base]
    for ch, x, y in put:
        for j, r in enumerate(LETTERS[ch]):
            for i, c in enumerate(r):
                if c == '#':
                    g[y + j][x + i] = 'n'
    return [''.join(r) for r in g]


ARROW = with_letters(art('', '...........##', '...........##', '...........##', '...........##', '...........##',
                         '...........##', '...........##', '.........######', '..........####', '...........##'))

PICS = [
    # 0 connect a network drive: a drive with a cable and a plus
    art('...........gg', '...........gg', '.........gggggg', '.........gggggg', '...........gg', '...........gg', '',
        '.############', '.#WWWWWWWWWs#', '.#W.####.G.s#', '.#sssssssss##', '.############', '......##',
        '.nnnnnnnnnnnnn'),
    # 1 disconnect: the same with a red cross
    art('.........RR..RR', '..........RRRR', '...........RR', '..........RRRR', '.........RR..RR', '', '',
        '.############', '.#WWWWWWWWWs#', '.#W.####.G.s#', '.#sssssssss##', '.############', '......##',
        '.nnnnnnnnnnnnn'),
    # 2 share: a folder held out on a hand
    art('', '...####', '..#YYYY#', '.#############', '.#WWWWWWWWWWW#', '.#YYYYYYYYYYY#', '.#YYYYYYYYYYY#',
        '.#ooooooooooo#', '.#############', '....#WWWWWW##', '.##WWWWWWWWWWW#', '.##WWWWWW#####', '.##WWWWWW#',
        '....######'),
    # 3 stop sharing: the folder crossed out
    art('', '...####', '..#YYYY#', '.#############', '.#WWWWWWWWWWW#', '.#YYYYYYYYYYY#', '.#YYYYYYYYYYY#',
        '.#ooooooooooo#', '.#############', '..........RR..RR', '...........RRRR', '............RR', '...........RRRR',
        '..........RR..RR'),
    # 4 names: a list in columns
    art('', '.##..nnn.##..nnn', '.##......##', '', '.##..nn..##..nnn', '.##......##', '', '.##..nnn.##..nn',
        '.##......##', '', '.##..nn..##..nnn', '.##......##'),
    # 5 all details: lines with more behind the names
    art('', '.##.nnn.ttt.tt', '.##', '', '.##.nn..ttt.tt', '.##', '', '.##.nnn.ttt.tt', '.##', '',
        '.##.nn..ttt.tt', '.##'),
    # 6 by name: A over Z and an arrow down
    with_letters(ARROW, ('A', 3, 1), ('Z', 3, 8)),
    # 7 by type: the letters of the extension
    with_letters(ARROW, ('T', 3, 1), ('A', 1, 8), ('Z', 5, 8)),
    # 8 by size: a large and a small sheet
    art('', '.#######...##', '.#WWWWW#...##', '.#WWWWW#...##', '.#WWWWW#...##', '.#WWWWW#...##', '.#WWWWW#...##',
        '.#######...##', '.........######', '..####....####', '..#WW#.....##', '..#WW#', '..####'),
    # 9 by date: a calendar leaf
    art('', '.########..##', '.#RRRRRR#..##', '.########..##', '.#WWWWWW#..##', '.#Wnn.n.#..##', '.#WWWWWW#..##',
        '.#Wnn.nn#..##', '.#WWWWWW######', '.#Wnn...#.####', '.#WWWWWW#..##', '.########'),
    # 10 new window: a window with a spark
    art('.........Y.Y.Y', '..........YYY', '.########YYYYY', '.#nnnnnnn#YYY', '.#########.Y.Y', '.#WWWWWWWWW#',
        '.#WWWWWWWWW#', '.#WWWWWWWWW#', '.#WWWWWWWWW#', '.#WWWWWWWWW#', '.###########'),
    # 11 copy: two sheets
    art('.######', '.#WWWW##', '.#WttW###', '.#WWWW######', '.#WttW#WWWW##', '.#WWWW#WttW###', '.#WttW#WWWWWW#',
        '.#WWWW#WttttW#', '.######WWWWWW#', '......#WttttW#', '......#WWWWWW#', '......########'),
    # 12 move: a sheet and an arrow away from its place
    art('.s.s.s.s', '........', '.s.....s', '........######', '.s.nn..s#WWWW##', '...nnn..#WttW###', '.nnnnnn.#WWWWWW#',
        '.nnnnnnn#WttttW#', '.nnnnnn.#WWWWWW#', '...nnn..#WttttW#', '.s.nn..s#WWWWWW#', '........########',
        '.s.s.s.s'),
    # 13 delete: a cross
    art('', '..mm.......mm', '..mmm.....mmm', '...mmm...mmm', '....mmm.mmm', '.....mmmmm', '......mmm', '.....mmmmm',
        '....mmm.mmm', '...mmm...mmm', '..mmm.....mmm', '..mm.......mm'),
    # 14 rename: a field being written
    art('', '............nn.n', '.............n', '.#############n#', '.#WWWWWWWWWWWnW#', '.#W###W#WWWWWnW#',
        '.#WWW#W###WWWnW#', '.#W###W#W#WWWnW#', '.#W###W###WWWnW#', '.#WWWWWWWWWWWnW#', '.#############n#',
        '.............n', '............nn.n'),
    # 15 properties: a sheet with check marks
    art('...##########', '...#WWWWWWWW#', '...#WgWWWWWW#', '...#gWttttWW#', '...#WWWWWWWW#', '...#WgWWWWWW#',
        '...#gWttttWW#', '...#WWWWWWWW#', '...#WgWWWWWW#', '...#gWttttWW#', '...#WWWWWWWW#', '...##########'),
    # 16 print: a printer
    art('....########', '....#WWWWWW#', '....#WttttW#', '....#WWWWWW#', '..############', '.#WWWWWWWWWWs##',
        '.#W........Gs#s', '.#WWWWWWWWWWs#s', '.#############s', '...#WWWWWWW#', '...#WtttttW#', '...#########'),
    # 17 create a directory: a folder with a spark
    art('...........Y.Y.Y', '............YYY', '..#####....YYYYY', '.#YYYYY#....YYY', '.##########Y.Y.Y',
        '.#WWWWWWWWWW##', '.#YYYYYYYYYYY#', '.#YYYYYYYYYYY#', '.#YYYYYYYYYYY#', '.#YYYYYYYYYYY#',
        '.#ooooooooooo#', '.#############'),
    # 18 search: a sheet under a glass
    art('.#######', '.#WWWWW##', '.#WttWW###', '.#WW####WW#', '.#W#CCCC#W#', '.##CWCCCC##', '.##CCCCCC##',
        '.##CCCCCC##', '.#W#CCCC#W#', '.#WW######W#', '.#WWWWWW###', '.##########n#', '...........##n', '............##'),
    # 19 select files: lines, one chosen
    art('', '.ss..sssssss', '.ss', '', '.nnnnnnnnnnnnn', '.nWWnnWWWWWWnn', '.nWWnnnnnnnnnn', '.nnnnnnnnnnnnn', '',
        '.ss..sssssss', '.ss', '', '.ss..sssssss', '.ss'),
    # 20 partial details
    art('', '.##.nnn.ttt', '.##', '', '.##.nn..ttt', '.##', '', '.##.nnn.ttt', '.##', '', '.##.nn..ttt', '.##'),
    # 21 by file type: kinds of files, one ticked
    art('', '.####..#######', '.#WW#..#nnnnn#', '.#WW#..#WWWWW#', '.####..#######', '', '.....g', '....gg.####',
        '.g.gg..#WW#', '.ggg...#tt#', '..g....#WW#', '.......####'),
    # 22 font: two letters
    art('', '....##', '....##', '...####', '...#.##', '..##.##....ss', '..#####...sss', '.##...##.ss.s', '.##...##.ssss',
        '.##...##ss..s', '', '.nnnnnnnnnnnnn'),
    # 23 cascade
    art('.########', '.#nnnnnn#', '.###########', '.#W#nnnnnn#', '.#W###########', '.#W#W#nnnnnnn#', '.#W#W#########',
        '.###W#WWWWWWW#', '...#W#WWWWWWW#', '...###WWWWWWW#', '.....#WWWWWWW#', '.....#########'),
    # 24 tile horizontally: one above the other
    art('.##############', '.#nnnnnnnnnnnn#', '.##############', '.#WWWWWWWWWWWW#', '.#WWWWWWWWWWWW#',
        '.##############', '.#nnnnnnnnnnnn#', '.##############', '.#WWWWWWWWWWWW#', '.#WWWWWWWWWWWW#',
        '.##############'),
    # 25 help
    art('', '....#####', '...##YYY##', '..##YY#YY##', '..#YY###YY#', '...##..#Y##', '......#YY#', '.....#YY#', '.....#YY#',
        '.....####', '.....#YY#', '.....####'),
    # 26 tile vertically: side by side
    art('.##############', '.#nnnnn##nnnnn#', '.##############', '.#WWWWW##WWWWW#', '.#WWWWW##WWWWW#',
        '.#WWWWW##WWWWW#', '.#WWWWW##WWWWW#', '.#WWWWW##WWWWW#', '.#WWWWW##WWWWW#', '.#WWWWW##WWWWW#',
        '.##############'),
]


def drive(kind):
    """A 16 x 10 drive for the drive box, on magenta."""
    g = [['M'] * 16 for _ in range(10)]
    for x in range(16):
        g[1][x] = g[8][x] = '#'
    for y in range(2, 8):
        g[y] = ['#'] + ['.'] * 14 + ['#']
    g[2][1:14] = ['W'] * 13
    for y in range(3, 7):
        g[y][1] = 'W'
        g[y][14] = 's'
    g[7][1:15] = ['s'] * 14
    if kind == 'cd':
        for x in range(5, 11):
            g[4][x] = g[5][x] = 'C'
        g[4][7] = g[4][8] = '#'
    elif kind == 'floppy':
        g[4][3:13] = ['#'] * 10
        g[3][7:9] = g[5][7:9] = ['s', 's']
    elif kind == 'hard':
        g[4][3:13] = ['s'] * 10
        g[6][3:5] = ['R', 'R']
    elif kind == 'ram':
        g[4][4:12] = ['#'] * 8
        g[5][4:12] = ['#'] * 8
    else:
        g[4][3:13] = ['s'] * 10
        c = 'g' if kind == 'net' else 'R'
        g[8][7:9] = [c, c]
        g[9] = ['M'] + [c] * 14 + ['M']
    return [''.join(r) for r in g]


def bar_drive(kind):
    """A 23 x 14 drive for the drive bar."""
    W, H = 23, 14
    g = [['.'] * W for _ in range(H)]
    for x in range(W):
        g[0][x] = g[H - 1][x] = '#'
    for y in range(H):
        g[y][0] = g[y][W - 1] = '#'
    for x in range(1, W - 2):
        g[1][x] = 'W'
    for y in range(1, H - 2):
        g[y][1] = 'W'
    for x in range(1, W - 1):
        g[H - 2][x] = 's'
    for y in range(1, H - 1):
        g[y][W - 2] = 's'

    def rect(x0, y0, x1, y1, c):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                g[y][x] = c
    if kind == 'cd':
        rect(3, 5, 19, 6, '#')
        rect(9, 4, 13, 7, 'C')
        rect(8, 5, 14, 6, 'C')
        rect(11, 5, 11, 6, '#')
        g[9][18] = 'g'
    elif kind == 'floppy':
        rect(3, 6, 19, 7, '#')
        rect(9, 5, 13, 8, 's')
        g[10][18] = 'g'
    elif kind == 'hard':
        rect(3, 4, 19, 4, 's')
        rect(3, 7, 19, 7, 's')
        rect(3, 9, 4, 10, 'R')
    elif kind == 'ram':
        rect(5, 4, 17, 9, '#')
        for x in range(6, 18, 2):
            g[3][x] = g[10][x] = '#'
    else:
        c = 'g' if kind == 'net' else 'R'
        rect(3, 4, 19, 4, 's')
        rect(3, 9, 19, 9, c)
        rect(10, 7, 12, 9, c)
    return [''.join(r) for r in g]


def main():
    w, h = 16 * len(PICS), 39
    px = [[13] * w for _ in range(h)]
    for i, p in enumerate(PICS):
        for y in range(15):
            for x in range(16):
                px[y][i * 16 + x] = KEY[p[y][x]]
    for i, k in enumerate(('cd', 'floppy', 'hard', 'ram', 'net', 'off')):
        for y, r in enumerate(drive(k)):
            for x, c in enumerate(r):
                px[15 + y][i * 16 + x] = KEY[c]
        for y, r in enumerate(bar_drive(k)):
            for x, c in enumerate(r):
                px[25 + y][i * 23 + x] = KEY[c]
    stride = (w // 2 + 3) & ~3
    data = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytes((px[y][x] << 4) | px[y][x + 1] for x in range(0, w, 2))
        data += row + b'\0' * (stride - len(row))
    pal = b''.join(bytes((b, g, r, 0)) for r, g, b in PAL)
    off = 14 + 40 + len(pal)
    with open(sys.argv[1], 'wb') as f:
        f.write(b'BM' + struct.pack('<IHHI', off + len(data), 0, 0, off) +
                struct.pack('<IiiHHIIiiII', 40, w, h, 1, 4, 0, len(data), 0, 0, 0, 0) + pal + data)


main()
