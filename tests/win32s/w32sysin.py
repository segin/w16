#!/usr/bin/env python3
"""w32sysin.py OUTDIR - the files probe TK104 (tests/apps/tk104.c) asks
W32SYS.DLL about: small PE images (tools/mkpe.py) with resources of every
kind and language, and files that are none or are damaged.
w32sysin.py -mask LOG: in TK104's log, a resource table's four bytes after
its last type made zero (they are any on 3.1)."""
import os
import re
import struct
import sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(0, os.path.join(root, 'tools'))
import mkpe
import mkver



def mask(m):
    b = bytearray.fromhex(re.sub(r'\s', '', m.group(2)))
    o = 2
    while o + 8 <= len(b) and struct.unpack_from('<H', b, o)[0]:
        o += 8 + 12 * struct.unpack_from('<H', b, o + 2)[0]
    b[o + 2:o + 6] = bytes(4)
    h = bytes(b).hex().upper()
    return m.group(1) + ''.join('  %s\n' % h[i:i + 64] for i in range(0, len(h), 64))


if sys.argv[1] == '-mask':
    with open(sys.argv[2]) as f:
        t = f.read()
    with open(sys.argv[2], 'w') as f:
        f.write(re.sub(r'(table [^\n]* size \d+\n)((?:  [0-9A-F]+\n)+)', mask, t))
    sys.exit()

out = sys.argv[1]
os.makedirs(out, exist_ok=True)


def put(name, data):
    with open(os.path.join(out, name), 'wb') as f:
        f.write(data)


def lang(n, *langs):
    return [(10, n, b'data %d in %04X.' % (n, l), l) for l in langs]


STRINGS = [('CompanyName', 'w16 project'), ('FileDescription', 'VER.DLL test file'), ('FileVersion', '3.10')]
ver = mkpe.versioninfo32(mkver.fixed('3.10.0.103', type=2), [('040904E4', STRINGS)], tabletext=True)
icon = struct.pack('<IiiHHIIiiII', 40, 32, 64, 1, 4, 0, 640, 0, 0, 0, 0) + bytes(range(64)) + bytes(640)
group = struct.pack('<HHH', 0, 1, 1) + struct.pack('<BBBBHHIH', 32, 32, 16, 0, 1, 4, len(icon), 1)
res = (lang(1, 0, 0x407, 0x409) + lang(2, 0x407, 0x409) + lang(3, 0x407, 0x809) + lang(4, 0x407, 0x40C) + lang(5, 0x407) +
       lang(6, 0x409, 0x809) + lang(7, 0x007, 0x009) + lang(8, 0x40C, 0x409, 0x410) +
       lang(9, 0x409, 0x809, 0xC09) + lang(11, 0x807, 0xC09, 0x40C) + lang(12, 0, 0x809) +
       [(4, 1, b'menu bytes 1', 0x409), (5, 1, b'dialog bytes', 0x409), (9, 1, b'accelerators', 0x409),
        (6, 1, 'string'.encode('utf-16-le'), 0x409), (3, 1, icon, 0x409), (14, 1, group, 0x409),
        ('FOO', 'BAR', b'named resource', 0x409), (16, 1, ver, 0x409)])
good = mkpe.pe(res, dll=False)
pe = struct.unpack_from('<I', good, 0x3C)[0]


def patched(off, fmt, v, src=good):
    b = bytearray(src)
    struct.pack_into(fmt, b, off, v)
    return bytes(b)


put('GOOD.EXE', good)
put('GOOD.DLL', mkpe.pe(res))
put('NORES.EXE', patched(pe + 24 + 96 + 16, '<Q', 0))
put('TEXT.EXE', b'A text file, not a program.\r\n' * 40)
put('EMPTY.EXE', b'')
put('STUB.EXE', mkpe._stub())
put('SHORT.EXE', good[:pe + 100])
put('MACH.EXE', patched(pe + 4, '<H', 0x1F0))
put('SIG.EXE', patched(pe + 2, '<H', 1))
put('MAGIC.EXE', patched(pe + 24, '<H', 0x107))
put('OPT0.EXE', patched(pe + 20, '<H', 0))
put('SUBSYS.EXE', patched(pe + 24 + 68, '<H', 9))
with open(os.path.join(root, 'build', 'dos', 'TK104.EXE'), 'rb') as f:
    put('NE.EXE', f.read())
put('VER.EXE', mkpe.pe([(16, 1, ver, 0x409)], dll=False))
