#!/usr/bin/env python3
"""escp2png.py FILE OUT: an Epson ESC/P printer in software, for ESCP.DRV's
tests: each page of FILE becomes OUT-1.png, OUT-2.png ... (720 dots an inch
scaled down to 180, dots as the pins would leave them).

Knows what ESCP.DRV sends (ESC @, 2, 3, C, J, *, CR, LF, FF) and stops at
anything else, saying where: the driver must send nothing a printer would
not know. usage: escp2png.py [-24] FILE OUT"""
import sys
import zlib
import struct

MODES = {1: (1, 120), 0: (1, 60), 33: (3, 120), 39: (3, 180), 32: (3, 60)}


def png(path, rows, w):
    raw = b''.join(b'\0' + bytes(r) for r in rows)
    def chunk(t, d):
        c = t + d
        return struct.pack('>I', len(d)) + c + struct.pack('>I', zlib.crc32(c))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, len(rows), 8, 0, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def main():
    args = sys.argv[1:]
    pins24 = '-24' in args
    args = [a for a in args if a != '-24']
    d = open(args[0], 'rb').read()
    unit = 720 // 180 if pins24 else 720 / 216
    pin = 720 // 180 if pins24 else 720 // 72
    i = y = x = 0
    lines, spacing, pages, dots, used = 66, 120, 0, [], 0
    scale = 4                           # 720 / 180

    def flush():
        nonlocal pages, dots, y, x
        pages += 1
        h = lines * 120 // scale
        w = max([1530] + [a // scale + 3 for a, _ in dots])
        rows = [bytearray(b'\xff' * w) for _ in range(h)]
        over = 0
        r = 1 if pins24 else 2
        for a, b in dots:
            for dy in range(-r + 1, r + 1 if not pins24 else r):
                for dx in range(0, r):
                    cy, cx = b // scale + dy, a // scale + dx
                    if 0 <= cy < h:
                        rows[cy][cx] = 0
                    elif dy == 0 and dx == 0:
                        over += 1
        png('%s-%d.png' % (args[1], pages), rows, w)
        print('page %d: %d dots%s, last at %.2f in' % (pages, len(dots), ', %d off the page' % over if over else '',
                                                    max([b for _, b in dots] + [0]) / 720))
        dots, y, x = [], 0, 0

    while i < len(d):
        c = d[i]
        if c == 27:
            k = chr(d[i + 1])
            if k == '@':
                spacing, i = 120, i + 2
            elif k == '2':
                spacing, i = 120, i + 2
            elif k == '3':
                spacing, i = d[i + 2] * unit, i + 3
            elif k == 'C':
                lines, i = d[i + 2], i + 3
            elif k == 'J':
                y, i = y + d[i + 2] * unit, i + 3
            elif k == '*':
                n, dpi = MODES[d[i + 2]]
                cnt = d[i + 3] + 256 * d[i + 4]
                i += 5
                for col in range(cnt):
                    for b in range(n):
                        v = d[i + col * n + b]
                        for bit in range(8):
                            if v & (0x80 >> bit):
                                dots.append((x + col * 720 // dpi, round(y + (b * 8 + bit) * pin)))
                x += cnt * 720 // dpi
                i += cnt * n
            else:
                sys.exit('unknown escape %r at %d' % (k, i))
        elif c == 13:
            x, i = 0, i + 1
        elif c == 10:
            y, i = y + spacing, i + 1
        elif c == 12:
            flush()
            i += 1
        else:
            sys.exit('unexpected byte %02x at %d' % (c, i))
    if dots:
        flush()
        print('(no form feed after the last page)')


main()
