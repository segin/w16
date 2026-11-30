#!/usr/bin/env python3
"""mkbadicon - malformed icon files for Program Manager's own icon reader
(shell/progman/iconx.c: the 3.x build's fallback when SHELL cannot read
a file, the 2.x build's only reader; the second Program Manager audit).

    usage: tools/mkbadicon.py OUTDIR

Writes, all w16's own data in the published layouts (the .ICO directory;
the NE header and resource table of Microsoft's NE format):

  BADNE.EXE   an NE file whose resource table runs 0FFFDh bytes, from
              the header's own offset 2: a first type record with 5460
              entries reaches offset 0FFFAh of the table, where a second
              type with no entries ends three bytes before the table does.
              A reader testing "p + 8 <= end" in 16 bits sees p + 8 wrap
              to 2 and goes round the table for ever.
  BIGICO.ICO  an .ICO directory claiming 4097 images (4097 * 16 bytes is
              past 64K: read with a WORD count, 16 bytes of it), one real
              32 x 32 16-colour image.
"""
import os
import struct
import sys


def ne_file():
    mz = bytearray(0x40)
    mz[0:2] = b'MZ'
    struct.pack_into('<H', mz, 0x18, 0x40)          # a new-format header
    struct.pack_into('<I', mz, 0x3C, 0x40)
    size = 0xFFFD                                   # table: NE+2 .. NE+0xFFFF
    ne = bytearray(2 + size)
    ne[0:2] = b'NE'                                 # NE+2,3: 0 = the shift
    struct.pack_into('<HH', ne, 4, 0x8001, 5460)    # table+2: type, count
    struct.pack_into('<H', ne, 2 + 0xFFFA, 0x8002)  # table+0FFFAh: a type,
    ne[2 + 0xFFFC] = 0                              # its count's low byte
    struct.pack_into('<H', ne, 0x24, 2)             # resource table offset
    struct.pack_into('<H', ne, 0x26, 0xFFFF)        # resident names
    ne[0x1C] = 0                                    # (no segments)
    return bytes(mz + ne)


def ico_file():
    n = 4097
    w = h = 32
    xor = bytes(16 * 32)                            # 4 bits, 32 rows
    andm = bytes(4 * 32)
    bmi = struct.pack('<IiiHHIIiiII', 40, w, h * 2, 1, 4, 0, len(xor) + len(andm),
                      0, 0, 16, 0)
    pal = b''.join(struct.pack('<BBBB', c, c, c, 0) for c in range(0, 256, 16))
    img = bmi + pal + xor + andm
    head = struct.pack('<HHH', 0, 1, n)
    off = 6 + 16 * n
    entry = struct.pack('<BBBBHHII', w, h, 16, 0, 1, 4, len(img), off)
    return head + entry * n + img


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for name, data in (('BADNE.EXE', ne_file()), ('BIGICO.ICO', ico_file())):
        with open(os.path.join(out, name), 'wb') as f:
            f.write(data)


if __name__ == '__main__':
    main()
