#!/usr/bin/env python3
"""ttfstub.py OUT FULLNAME: a TrueType file with only a 'name' table (name
ID 4, the full name, Microsoft Unicode, US English): Control Panel's Add
Fonts lists it by that name, but GDI has nothing to make a font of
(tests/cplscenarios.sh, ;! ttfstub). From the TrueType specification's
table directory and 'name' table layouts. w16's own code, CC0 1.0."""
import struct
import sys

out, name = sys.argv[1], ' '.join(sys.argv[2:])
s = name.encode('utf-16-be')
# 'name': format 0, one record (platform 3, encoding 1, language 0x409,
# name ID 4), the strings after the record
table = struct.pack('>HHH', 0, 1, 6 + 12) + struct.pack('>HHHHHH', 3, 1, 0x409, 4, len(s), 0) + s
table += b'\0' * (-len(table) % 4)
check = sum(struct.unpack('>%dI' % (len(table) // 4), table)) & 0xFFFFFFFF
head = struct.pack('>IHHHH', 0x00010000, 1, 16, 0, 0)
entry = b'name' + struct.pack('>III', check, 12 + 16, len(table))
with open(out, 'wb') as f:
    f.write(head + entry + table)
