#!/usr/bin/env python3
"""mkfloppy - a blank, formatted 1.44 MB floppy image (FAT12, as DOS's
FORMAT lays it out: 512-byte sectors, 18 per track, 2 heads, 80 tracks,
2 FATs of 9 sectors, 224 root entries, media byte F0h), for DOSBox's
imgmount (tests/sysprobe.sh).

usage: mkfloppy.py [--pattern] [--fullroot] IMAGE
--pattern: every sector past the root directory (33 on) holds its own
number as a word, then the bytes (n + i) & FFh (the DOSX audit's probe
DX9, tests/dosxtest.sh, reads them back through INT 13h)
--fullroot: all 224 root entries taken by empty files FULL000.TXT ...
FULL223.TXT, so that nothing more can be created in the root (the VER
probe, tests/ver/vrp.c section c)
"""
import struct
import sys

SECT = 512
TOTAL = 2880
boot = bytearray(SECT)
boot[0:3] = b'\xEB\x3C\x90'
boot[3:11] = b'W16     '
struct.pack_into('<HBHBHHBHHHII', boot, 11,
                 SECT, 1, 1, 2, 224, TOTAL, 0xF0, 9, 18, 2, 0, 0)
struct.pack_into('<BBBI11s8s', boot, 36, 0, 0, 0x29, 0x16161616, b'NO NAME    ', b'FAT12   ')
boot[510:512] = b'\x55\xAA'
args = sys.argv[1:]
pattern = '--pattern' in args
fullroot = '--fullroot' in args
args = [a for a in args if a not in ('--pattern', '--fullroot')]
img = bytearray(TOTAL * SECT)
if pattern:
    for n in range(33, TOTAL):
        sec = bytearray((n + i) & 0xFF for i in range(SECT))
        struct.pack_into('<H', sec, 0, n)
        img[n * SECT:(n + 1) * SECT] = sec
img[0:SECT] = boot
for f in range(2):
    off = SECT * (1 + 9 * f)
    img[off:off + 3] = b'\xF0\xFF\xFF'
if fullroot:
    for i in range(224):
        e = struct.pack('<8s3sB10sHHHI', (b'FULL%03d' % i).ljust(8), b'TXT', 0x20, b'\0' * 10,
                        0, 0x1CCF, 0, 0)     # 15 June 1992, cluster 0, 0 bytes
        img[19 * SECT + 32 * i:19 * SECT + 32 * (i + 1)] = e
open(args[0], 'wb').write(img)
