#!/usr/bin/env python3
"""mkccbmp.py - w16's COMCTL32 (win32s/comctl32/): the toolbar's standard
button images (IDB_STD_SMALL_COLOR, IDB_STD_LARGE_COLOR,
IDB_VIEW_SMALL_COLOR, IDB_VIEW_LARGE_COLOR), w16's own drawings, as 4-bit
BMP files: small 16 x 15, large 24 x 24 (the small ones' pixels made 1.5
times as big). The background is silver (C0C0C0), which the toolbar maps
to the button face (CreateMappedBitmap's colours: black, gray, silver,
white to button text, shadow, face and highlight), as Windows does with
its own bitmaps.

  usage: tools/mkccbmp.py OUTDIR
"""
import struct
import sys

PAL = {'.': (192, 192, 192), 'K': (0, 0, 0), 'W': (255, 255, 255), 'D': (128, 128, 128),
       'Y': (255, 255, 0), 'y': (128, 128, 0), 'B': (0, 0, 128), 'b': (0, 0, 255),
       'R': (255, 0, 0), 'r': (128, 0, 0), 'C': (0, 255, 255), 'c': (0, 128, 128),
       'G': (0, 255, 0), 'g': (0, 128, 0), 'M': (255, 0, 255), 'm': (128, 0, 128)}
ORDER = '.KWDYyBbRrCcGgMm'

# the standard images, in STD_ order: CUT COPY PASTE UNDO REDOW DELETE
# FILENEW FILEOPEN FILESAVE PRINTPRE PROPERTIES HELP FIND REPLACE PRINT
STD = [
    ["................", "....K.....K.....", "....K.....K.....", "....K.....K.....",
     "....KK...KK.....", ".....K...K......", ".....KK.KK......", "......KKK.......",
     ".......K........", "......BKB.......", ".....B.B.BBB....", "...BBB.B.B..B...",
     "..B..B.B..BB....", "..B..B..........", "...BB..........."],
    ["................", ".KKKKKK.........", ".KWWWWKK........", ".KWKKWKWK.......",
     ".KWWWWKKKKKK....", ".KWKKKKWWWWKK...", ".KWWWWKWKKWKWK..", ".KWKKKKWWWWKKKK.",
     ".KWWWWKWKKKKWWK.", ".KKKKKKWWWWWWWK.", "......KWKKKKKWK.", "......KWWWWWWWK.",
     "......KKKKKKKKK.", "................", "................"],
    ["................", ".....KKKK.......", "..KKKKWWKKKK....", ".KyyKWKKWKyyK...",
     ".KyKKKKKKKKyK...", ".KyyyyyyyyyyK...", ".KyyyyKKKKKKKK..", ".KyyyyKWWWWWWKK.",
     ".KyyyyKWKKKKWKWK", ".KyyyyKWWWWWWKKK", ".KyyyyKWKKKKKWWK", ".KyyyyKWWWWWWWWK",
     "..KKKKKWKKKKKKWK", "......KWWWWWWWWK", "......KKKKKKKKKK"],
    ["................", "................", "....K...........", "...KK...........",
     "..KKKKKKKK......", ".KKKKKKKKKK.....", "..KK......KK....", "...K.......K....",
     "...........K....", "...........K....", "..........K.....", ".........K......",
     ".......KK.......", "................", "................"],
    ["................", "................", "...........K....", "...........KK...",
     "......KKKKKKKK..", ".....KKKKKKKKKK.", "....KK......KK..", "....K.......K...",
     "....K...........", "....K...........", ".....K..........", "......K.........",
     ".......KK.......", "................", "................"],
    ["................", "..R.........R...", ".RRR.......RRR..", "..RRR.....RRR...",
     "...RRR...RRR....", "....RRR.RRR.....", ".....RRRRR......", "......RRR.......",
     ".....RRRRR......", "....RRR.RRR.....", "...RRR...RRR....", "..RRR.....RRR...",
     ".RRR.......RRR..", "..R.........R...", "................"],
    ["................", "...KKKKKKK......", "...KWWWWWKK.....", "...KWWWWWKWK....",
     "...KWWWWWKKKK...", "...KWWWWWWWWK...", "...KWWWWWWWWK...", "...KWWWWWWWWK...",
     "...KWWWWWWWWK...", "...KWWWWWWWWK...", "...KWWWWWWWWK...", "...KWWWWWWWWK...",
     "...KWWWWWWWWK...", "...KKKKKKKKKK...", "................"],
    ["................", "...........K....", "..........K.K.K.", "...........KK...",
     ".KKK.......KKK..", "KYWYKKKKKKK.....", "KWYWYWYWYWK.....", "KYWYWYWYWYK.....",
     "KWYWKKKKKKKKKKK.", "KYWKyyyyyyyyyK..", "KWKyyyyyyyyyK...", "KKyyyyyyyyyK....",
     "KKKKKKKKKKK.....", "................", "................"],
    ["................", ".KKKKKKKKKKKKKK.", ".KcKWWWWWWWWKcK.", ".KcKWWWWWWWWKcK.",
     ".KcKWWWWWWWWKcK.", ".KcKWWWWWWWWKcK.", ".KccKKKKKKKKccK.", ".KccccccccccccK.",
     ".KccKKKKKKKKKcK.", ".KccKKKKKKWWKcK.", ".KccKKKKKKWWKcK.", ".KccKKKKKKWWKcK.",
     "..KKKKKKKKKKKKK.", "................", "................"],
    ["................", ".KKKKKKKK.......", ".KWWWWWWKK......", ".KWWWWWWKWK.....",
     ".KWWWKKKKKKK....", ".KWWKbbbbKWK....", ".KWKbCCCCbKW....", ".KWKbCbbCbKK....",
     ".KWKbCbbCbKK....", ".KWKbCCCCbKW....", ".KWWKbbbbKKK....", ".KWWWKKKKKKKK...",
     ".KWWWWWWWWWKKK..", ".KKKKKKKKKKK.KK.", "................"],
    ["................", "..KKKKKKKKKK....", "..KWWWWWWWWKK...", "..KWKKKWWWWKWK..",
     "..KWWWWWWWWKKKK.", "..KWKKKKKKWWWWK.", "..KWWWWWWWWWWWK.", "..KWKKKKKKKKWWK.",
     "..KWWWWWWWWWWWK.", "..KWKKKKKKKWWWK.", "..KWWWWWWWWWWWK.", "..KWKKKKKWWWWWK.",
     "..KWWWWWWWWWWWK.", "..KKKKKKKKKKKKK.", "................"],
    ["................", "......KKKK......", ".....KbbbbK.....", "....KbbKKbbK....",
     "....KbbK.KbbK...", "........KbbK....", ".......KbbK.....", "......KbbK......",
     "......KbbK......", "......KKKK......", "................", "......KbbK......",
     "......KbbK......", "......KKKK......", "................"],
    ["................", "................", ".KKKK...........", "KbbbbK..........",
     "KbCCbK..........", "KbCbbK..........", "KbbbbK..........", ".KKKKKK.........",
     ".....KKK........", "......KKK.......", ".......KKK......", "........KK......",
     "................", "................", "................"],
    ["................", "................", ".KKKK...........", "KbbbbK...RRR....",
     "KbCCbK..R...R...", "KbCbbK......R...", "KbbbbK.....R....", ".KKKKKK...R.....",
     ".....KKK..R.....", "......KKK.......", ".......KKK.R....", "........KK......",
     "................", "................", "................"],
    ["................", "....KKKKKKK.....", "....KWWWWWK.....", "....KWKKKWK.....",
     "....KWWWWWK.....", "..KKKKKKKKKKK...", ".KDDDDDDDDDDDK..", ".KWWWWWWWWWGWK..",
     ".KDDDDDDDDDDDK..", ".KDDDDDDDDDDDK..", ".KKKKKKKKKKKKK..", "..KWWWWWWWWWK...",
     "..KKKKKKKKKKK...", "................", "................"],
]

# the view images, in VIEW_ order: LARGEICONS SMALLICONS LIST DETAILS
# SORTNAME SORTSIZE SORTDATE SORTTYPE PARENTFOLDER NETCONNECT NETDISCONNECT
# NEWFOLDER
VIEW = [
    ["................", ".KKKK....KKKK...", ".KbbK....KbbK...", ".KbbK....KbbK...",
     ".KKKK....KKKK...", "................", "KKKKKK..KKKKKK..", "................",
     ".KKKK....KKKK...", ".KbbK....KbbK...", ".KbbK....KbbK...", ".KKKK....KKKK...",
     "................", "KKKKKK..KKKKKK..", "................"],
    ["................", "................", ".Kb.KKKK.Kb.KKK.", "................",
     ".Kb.KKKK.Kb.KKK.", "................", ".Kb.KKKK.Kb.KKK.", "................",
     ".Kb.KKKK.Kb.KKK.", "................", ".Kb.KKKK.Kb.KKK.", "................",
     ".Kb.KKKK.Kb.KKK.", "................", "................"],
    ["................", "................", ".Kb.KKKKKK......", "................",
     ".Kb.KKKKKK......", "................", ".Kb.KKKKKK......", "................",
     ".Kb.KKKKKK......", "................", ".Kb.KKKKKK......", "................",
     ".Kb.KKKKKK......", "................", "................"],
    ["................", "................", ".Kb.KKKK.KKK.KK.", "................",
     ".Kb.KKKK.KKK.KK.", "................", ".Kb.KKKK.KKK.KK.", "................",
     ".Kb.KKKK.KKK.KK.", "................", ".Kb.KKKK.KKK.KK.", "................",
     ".Kb.KKKK.KKK.KK.", "................", "................"],
    ["................", "..K.....K.......", ".K.K....K.......", ".KKK....K.......",
     ".K.K..KKKKK.....", ".K.K...KKK......", "........K.......", "..KKK...........",
     ".K......K.......", ".K......K.......", ".K......K.......", "..KKK.KKKKK.....",
     ".......KKK......", "........K.......", "................"],
    ["................", "................", ".KKKKKKKKKKKKK..", "................",
     ".KKKKKKKKKK.....", "................", ".KKKKKKK........", "................",
     ".KKKK...........", "................", ".KK.............", "................",
     "................", "................", "................"],
    ["................", "....KKKKKKK.....", "...KWWWKWWWK....", "..KWWWWKWWWWK...",
     ".KWWWWWKWWWWWK..", ".KWWWWWKWWWWWK..", ".KWWWWWKKKKWWK..", ".KWWWWWWWWWWWK..",
     ".KWWWWWWWWWWWK..", "..KWWWWWWWWWK...", "...KWWWWWWWK....", "....KKKKKKK.....",
     "................", "................", "................"],
    ["................", "................", ".KKKKKK.........", ".KbbbbK.........",
     ".KbbbbK.........", ".KKKKKK.........", "................", ".KKKKKK..KKKKKK.",
     ".KRRRRK..KGGGGK.", ".KRRRRK..KGGGGK.", ".KKKKKK..KKKKKK.", "................",
     "................", "................", "................"],
    ["................", ".KKKK...........", "KYYYYK..........", "KYYYYKKKKKKK....",
     "KYYYYYYYYYYK....", "KYYYYYKYYYYK....", "KYYYYKKKYYYK....", "KYYYKKKKKYYK....",
     "KYYYYYKYYYYK....", "KYYYYYKYYYYK....", "KYYYYYKKKKYK....", "KYYYYYYYYYYK....",
     "KKKKKKKKKKKK....", "................", "................"],
    ["................", ".KKKK...........", "KYYYYK..........", "KYYYYKKKKKKK....",
     "KYYYYYYYYYYK....", "KYYYYYYYYYYK....", "KKKKKKKKKKKK....", "......K.........",
     "......K.........", "..KKKKKKKKK.....", "..K.......K.....", "..K.......K.....",
     "KKKK.....KKKK...", "KbbK.....KbbK...", "KKKK.....KKKK..."],
    ["................", ".KKKK...........", "KYYYYK..........", "KYYYYKKKKKKK....",
     "KYYYYYYYYYYK....", "KYYYYYYYYYYK....", "KKKKKKKKKKKK....", "......K.........",
     "......K..R...R..", "..KKKKKKK.R.R...", "..K........R....", "..K.......R.R...",
     "KKKK....R...R...", "KbbK............", "KKKK............"],
    ["................", ".KKKK.....Y.....", "KYYYYK..Y.Y.Y...", "KYYYYKKKKYYY....",
     "KYYYYYYYYYYYY...", "KYYYYYYYYYY.Y...", "KYYYYYYYYY.Y.Y..", "KYYYYYYYYYK.....",
     "KYYYYYYYYYK.....", "KYYYYYYYYYK.....", "KYYYYYYYYYK.....", "KYYYYYYYYYK.....",
     "KKKKKKKKKKK.....", "................", "................"],
]


def bmp(rows, w, h, path):
    """a 4-bit bottom-up BMP of rows (h strings of w palette letters)"""
    stride = ((w * 4 + 31) // 32) * 4
    data = bytearray()
    for y in range(h - 1, -1, -1):
        line = bytearray(stride)
        for x in range(w):
            v = ORDER.index(rows[y][x])
            if x % 2 == 0:
                line[x // 2] |= v << 4
            else:
                line[x // 2] |= v
        data += line
    pal = b''.join(struct.pack('<BBBB', PAL[c][2], PAL[c][1], PAL[c][0], 0) for c in ORDER)
    off = 14 + 40 + len(pal)
    hdr = struct.pack('<2sIHHI', b'BM', off + len(data), 0, 0, off)
    info = struct.pack('<IiiHHIIiiII', 40, w, h, 1, 4, 0, len(data), 0, 0, 16, 16)
    open(path, 'wb').write(hdr + info + pal + data)


def strip(images, scale):
    """images side by side, each scaled (1 or 1.5: 16 x 15 -> 24 x 24)"""
    if scale == 1:
        h = 15
        return [''.join(img[y] for img in images) for y in range(h)], 16 * len(images), h
    w1, h1 = 24, 24
    rows = []
    for y in range(h1):
        sy = min(14, y * 15 // 24)
        rows.append(''.join(''.join(img[sy][x * 16 // 24] for x in range(w1)) for img in images))
    return rows, w1 * len(images), h1


def main():
    out = sys.argv[1]
    for name, imgs, scale in (('stdsm', STD, 1), ('stdlg', STD, 1.5), ('viewsm', VIEW, 1), ('viewlg', VIEW, 1.5)):
        for i, img in enumerate(imgs):
            assert len(img) == 15 and all(len(r) == 16 for r in img), (name, i)
        rows, w, h = strip(imgs, scale)
        bmp(rows, w, h, '%s/%s.bmp' % (out, name))


if __name__ == '__main__':
    main()
