#!/usr/bin/env python3
"""tk74nt.py OUT - TK74's name table (resource type 15, RT_NAMETABLE).

The entries as Windows 3.0's resource compiler wrote them (seen in the
Entertainment Pack's setup program's file, read as data): a word with the
entry's length, the resource type (an integer), the resource's id (with
8000h for an integer id), then a NUL-terminated type name and the
NUL-terminated resource name; a zero length word ends the table. TK74
(tests/apps/tk74.c) asks FindResource for these names.
"""
import struct
import sys

ENTRIES = [
    (10, 0x8001, b'', b'FIRST'),      # RCDATA 1
    (10, 0x8002, b'', b'second'),     # lower case in the table
    (10, 0x0003, b'', b'NOBIT'),      # id without 8000h
    (4, 0x8001, b'', b'MENUONLY'),    # another type
    (10, 0x8001, b'XYZ', b'TNAMED'),  # a type name with an integer type
    (10, 0x8002, b'', b'REAL'),       # also a named RCDATA in the file
    (10, 0x8009, b'', b'MISSING'),    # no RCDATA 9
    (5, 0x8001, b'', b'DLGNAME'),     # DIALOG 1
    # types that have a name only here (GitHub issue 5: Gemstorm's "DATA")
    (32513, 0x8001, b'DATA', b'LEVELS'),
    (32513, 0x8002, b'data', b'lower'),
    (32513, 0x8002, b'OTHER', b'SECOND2'),   # another name for the same number
    (32514, 0x8001, b'WAVE', b'POP'),
    (32514, 0x8001, b'MYTYPE', b'THING'),    # there is a real type of this name
    (32513, 0x8009, b'DATA', b'GONE'),       # no such resource
    (32515, 0x8001, b'NOTYPE', b'LOST'),     # no such type
    # the same with 8000h in the type, as Gemstorm's table has it
    (0xFF01, 0x8001, b'BDATA', b'BLEVELS'),
    (0xFF01, 0x8002, b'bdata', b'blower'),
    (0xFF01, 0x8002, b'BOTHER', b'BSECOND'),
    (0xFF02, 0x8001, b'BWAVE', b'BPOP'),
    (0xFF02, 0x8001, b'MYTYPE', b'BTHING'),
    (0xFF01, 0x8009, b'BDATA', b'BGONE'),
    (0xFF03, 0x8001, b'BNOTYPE', b'BLOST'),
    (0xFF01, 0x0001, b'BDATA', b'BNOBIT'),   # the id without 8000h
    (0x800A, 0x8001, b'BRC', b'BRCDATA'),    # RCDATA, by another name
    # numbers asked for with a named type
    (0xFF04, 0x8001, b'CTYPE', b'C1'),
    (0xFF04, 0x8002, b'CTYPE', b'C2'),       # (3 is not in the table)
    (0xFF05, 0x8001, b'dtype', b'D1'),       # lower case
    (0xFF05, 0x8002, b'DTYPE', b'd2'),
    (0xFF04, 0x8001, b'ETYPE', b'E1'),       # the first entry is another type's
    (0xFF05, 0x8002, b'ETYPE', b'E2'),
]

out = b''
for typ, rid, tname, name in ENTRIES:
    body = struct.pack('<HH', typ, rid) + tname + b'\0' + name + b'\0'
    out += struct.pack('<H', 2 + len(body)) + body
out += b'\0\0'
with open(sys.argv[1], 'wb') as f:
    f.write(out)
