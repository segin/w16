#!/usr/bin/env python3
"""ttcmaps - test fonts with several character maps, for probe FN12
(tests/apps/fn12.c): which one does GDI use, and is the font a symbol font?

w16's own code, dedicated to the public domain under CC0 1.0 (LICENSE).

  ttcmaps.py [-2] OUTDIR       writes F0.TTF to FN.TTF, faces Fcmap0 to N

Each character map leads to glyphs of its own, and an advance width at 2048
pixels to the em names them: thousands = the map and the kind of code (1:
Macintosh; 2, 3: platform 0, codes 20h-FFh and F020h-F0FFh; 4, 5: Microsoft
Symbol; 6, 7: Microsoft Unicode), the rest the character. .notdef is 7 wide.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import w16ttf  # noqa: E402

# (platform, encoding) of the maps, in the file's order
FONTS = [
    [(3, 1)],
    [(3, 0)],
    [(0, 0), (3, 0)],
    [(0, 0), (1, 0), (3, 0)],       # as Passport's Anastasia
    [(0, 0)],
    [(0, 3), (3, 0)],
    [(3, 0), (3, 1)],
    [(0, 0), (3, 1)],
    [(0, 0), (1, 0)],
    [(1, 0), (3, 0)],
    # and with codes F020h-F0FFh alone in the Symbol map (S) or the first
    # character F020h in OS/2 (F)
    ['SF', (3, 0)],
    ['S', (3, 0)],
    ['SF', (0, 0), (1, 0), (3, 0)],
    ['S', (0, 0), (1, 0), (3, 0)],
    ['F', (3, 0)],
    ['F', (3, 1)],
    ['SF', (3, 0), (3, 1)],
    ['SF', (0, 0), (3, 0)],
    # with names for Microsoft Symbol only (N)
    ['SFN', (3, 0)],
    ['N', (3, 0)],
    ['SFN', (0, 0), (1, 0), (3, 0)],
    ['SFN', (3, 0), (3, 1)],
    ['SFN', (0, 0), (3, 0)],
    ['SN', (3, 0)],
]
SETS = {1: (0, None), 0: (1, 2), (3, 0): (3, 4), (3, 1): (5, 6)}
CODES = range(0x20, 0x100)


# the second set (-2): the first and last character OS/2 gives, and the codes
# of the Microsoft map (P: 20h-FFh, S: F020h-F0FFh, PS: both), for GitHub
# issue 8: 3.1 tells a symbol font by OS/2
FIELDS = [
    (0xF020, 0xF0FF, 'S', 0), (0xF020, 0xF0FF, 'P', 0), (0xF020, 0xF0FF, 'PS', 0),
    (0x20, 0xF0FF, 'S', 0), (0x20, 0xF0FF, 'P', 0), (0x20, 0xF0FF, 'PS', 0),
    (0xF020, 0xFF, 'S', 0), (0xF020, 0xFF, 'P', 0), (0xF020, 0xFF, 'PS', 0),
    (0x20, 0xFF, 'S', 0), (0x20, 0xFF, 'P', 0), (0x20, 0xFF, 'PS', 0),
    (0xF020, 0xF0FF, 'PS', 1), (0xF020, 0xF0FF, 'S', 1), (0x20, 0xF0FF, 'PS', 1), (0x20, 0xFF, 'PS', 1),
    (0xF000, 0xF07E, 'PS', 0), (0xF120, 0xF1FF, 'PS', 0), (0xEF20, 0xEFFF, 'PS', 0), (0x20, 0x266B, 'PS', 0),
    (0xF020, 0xFFFF, 'PS', 0), (0x20, 0xF000, 'PS', 0), (0x20, 0xEFFF, 'PS', 0), (0xFF00, 0xFFFF, 'PS', 0),
]


class Font(w16ttf.Font):
    maps = ()
    how = ''
    codes = None                        # (FIELDS' P, S or PS)

    def _cmap(self):
        subs = []
        for plat, enc in self.maps:
            plain, priv = SETS.get((plat, enc), SETS.get(plat))
            gid = lambda s, c: 1 + s * len(CODES) + c - 0x20
            if plat == 1:
                subs.append(struct.pack('>HHH', 0, 262, 0) +
                            bytes(0 if c < 0x20 else gid(plain, c) for c in range(256)))
                continue
            self.cmap = {} if 'S' in self.how and enc == 0 and plat == 3 else {c: gid(plain, c) for c in CODES}
            self.cmap.update({0xF000 + c: gid(priv, c) for c in CODES})
            if self.codes:
                self.cmap = {c: g for c, g in self.cmap.items() if ('S' if c >= 0xF000 else 'P') in self.codes}
            subs.append(w16ttf.Font._cmap(self)[12:])
        out, at = struct.pack('>HH', 0, len(subs)), 4 + 8 * len(subs)
        for (plat, enc), s in zip(self.maps, subs):
            out += struct.pack('>HHI', plat, enc, at)
            at += len(s)
        return out + b''.join(subs)

    def _name(self):
        """the names for the Macintosh, Microsoft Symbol and Microsoft Unicode: 3.1 refuses a symbol font without its own"""
        recs, data = [], b''
        for plat, enc, lang in ((1, 0, 0), (3, 0, 0x409)) + (() if 'N' in self.how else ((3, 1, 0x409),)):
            for i, t in sorted(self.names.items()):
                b = t.encode('latin-1') if plat == 1 else t.encode('utf-16-be')
                recs.append(struct.pack('>6H', plat, enc, lang, i, len(b), len(data)))
                data += b
        return struct.pack('>HHH', 0, len(recs), 6 + 12 * len(recs)) + b''.join(recs) + data


def main():
    fields = sys.argv[1] == '-2'
    for i, maps in enumerate([['N' if enc == 0 else '', (1, 0), (3, enc)] for _, _, _, enc in FIELDS] if fields else FONTS):
        f = Font()
        f.how = maps[0] if isinstance(maps[0], str) else ''
        f.maps = [m for m in maps if m != f.how]
        f.first_char = 0xF020 if 'F' in f.how else 0x20
        if fields:
            f.first_char, f.last_char, f.codes, _ = FIELDS[i]
        box = [(100, 0, True), (100, 700, True), (500, 700, True), (500, 0, True)]
        f.glyphs.append(w16ttf.Glyph('.notdef', 7, [box]))
        for s in range(7):
            for c in CODES:
                f.glyphs.append(w16ttf.Glyph('s%dc%02X' % (s, c), 1000 * (s + 1) + c))
        f.cmap = {c: 1 for c in CODES}
        name = 'Fcmap%c' % (48 + i if i < 10 else 55 + i)
        f.names = {0: 'w16 test font, public domain (CC0 1.0)', 1: name, 2: 'Regular', 3: name + ' 1.0', 4: name,
                   5: 'Version 1.00', 6: name}
        f.hhea, f.typo, f.win = (1854, -434, 67), (1491, -431, 307), (1854, 434)
        f.avg_width = 904
        f.unicode_ranges = (3, 0, 0, 0)
        with open(os.path.join(sys.argv[-1], 'F%c.TTF' % (48 + i if i < 10 else 55 + i)), 'wb') as o:
            o.write(f.build())


if __name__ == '__main__':
    main()
