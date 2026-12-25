#!/usr/bin/env python3
"""neframe - give GDI's exported C procedures the entry Adobe Type
Manager 3.01 can hook (ARCHITECTURE.md 11.13, the interoperability
interface; observed at run time only).

Open Watcom's Windows prologue of an exported far procedure that is also
__loadds (GDIAPI, gdi/gdi.h) is

    +0  push ds / pop ax / nop   KERNEL makes it mov ax, DGROUP at load
    +3  inc bp
    +4  push bp
    +5  mov bp, sp               89 E5
    +7  push ds
    +8  mov ds, ax
    +10 push ds / mov ax, DGROUP / mov ds, ax   (__loadds)

Two things are rewritten after linking, each to an instruction that does
the same for any caller entering at +0:

- +5: `mov bp, sp` as 8B EC, its other encoding, the one Windows 3.1's
  procedures have. ATM 3.01 (Acrobat Reader 2.0's) moves the instructions
  from +3 on to hook a function and decodes them with a table that knows
  8B EC but not 89 E5: with 89 E5 it gave up on GDI ("Cannot install ATM
  system hooks.").
- +8: `mov ds, ax` as `mov ax, ax` (8B C0). ATM calls the procedures it
  hooked through its copy of the instructions from +3, which jumps back
  to +8, without the `mov ax, DGROUP` at +0: AX then holds what ATM's
  code left there (from CreateDC's hook, the new DC's handle, and loading
  it into DS faulted). DS is GDI's own from +10 on anyway (__loadds), so
  the procedure no longer depends on AX; the epilogue restores the caller's
  DS from the push at +7 as before.

Each entry point of the entry table that is in a code segment is looked
at; one that does not begin so is left alone (atm.asm's CreateDC, the
stubs of tools/mkgdiexp.py, which have their own frame already).

Entry points that begin with that frame alone (inc bp, push bp, mov bp,sp:
GDI's far procedures it calls from its other segments) get the same
8B EC.

The functions ATM hooks must lie in at most two code segments: with them in
three (2026-12-25) it gave up on GDI before it hooked anything, whatever
their entries looked like. The linker packs the object files in the order
the Makefile names them; a layout ATM cannot take is an error here.

usage: neframe.py FILE  (prints how many exported entries it changed)
"""
import struct
import sys

# what ATM hooks (by name there; GDI's ordinals)
HOOKED = {33: 'TextOut', 38: 'Escape', 45: 'SelectObject', 53: 'CreateDC', 70: 'EnumFonts', 91: 'GetTextExtent',
          330: 'EnumFontFamilies', 350: 'GetCharWidth', 351: 'ExtTextOut', 376: 'ResetDC', 377: 'StartDoc',
          378: 'EndDoc', 379: 'StartPage', 380: 'EndPage', 381: 'SetAbortProc', 382: 'AbortDoc',
          471: 'GetTextExtentPoint'}

PRE = (b'\x1e\x58\x90', b'\x8c\xd8\x90')        # (KERNEL patches both)


def entries(d, ne):
    """{ordinal: (segment, offset)} of the entry points in a segment"""
    p = ne + struct.unpack_from('<H', d, ne + 0x04)[0]
    end = p + struct.unpack_from('<H', d, ne + 0x06)[0]
    out, ordinal = {}, 0
    while p < end:
        n, kind = d[p], d[p + 1]
        p += 2
        if n == 0:
            break
        for _ in range(n):
            ordinal += 1
            if kind == 0:
                continue
            if kind == 0xFF:
                seg, off = d[p + 3], struct.unpack_from('<H', d, p + 4)[0]
                p += 6
            else:
                seg, off = kind, struct.unpack_from('<H', d, p + 1)[0]
                p += 3
            if kind != 0xFE:
                out[ordinal] = (seg, off)
    return out


def main(path):
    with open(path, 'r+b') as f:
        d = bytearray(f.read())
    ne = struct.unpack_from('<I', d, 0x3C)[0]
    if d[ne:ne + 2] != b'NE':
        sys.exit('%s: no NE header' % path)
    nseg = struct.unpack_from('<H', d, ne + 0x1C)[0]
    segtab = ne + struct.unpack_from('<H', d, ne + 0x22)[0]
    shift = struct.unpack_from('<H', d, ne + 0x32)[0]
    segs = [struct.unpack_from('<4H', d, segtab + i * 8) for i in range(nseg)]
    changed = 0
    table = entries(d, ne)
    where = {}
    for o, name in HOOKED.items():
        if o in table:
            where.setdefault(table[o][0], []).append(name)
    if len(where) > 2:
        sys.exit("%s: Adobe Type Manager's functions are in %d code segments, it takes two (the order of GOBJS "
                 'in the Makefile): %s' % (path, len(where), '; '.join('%d: %s' % (k, ' '.join(v)) for k, v in sorted(where.items()))))
    for seg, off in sorted(set(table.values())):
        sect, _, flags, _ = segs[seg - 1]
        if flags & 1 or not sect:               # a data segment
            continue
        a = (sect << shift) + off
        c = d[a:a + 16]
        if (bytes(c[0:3]) in PRE and c[3:5] == b'\x45\x55' and
                c[5:7] in (b'\x89\xe5', b'\x8b\xec') and c[7:10] == b'\x1e\x8e\xd8' and
                c[10:12] == b'\x1e\xb8' and c[14:16] == b'\x8e\xd8'):
            d[a + 5:a + 7] = b'\x8b\xec'
            d[a + 8:a + 10] = b'\x8b\xc0'
            changed += 1
        elif c[0:4] == b'\x45\x55\x89\xe5':
            # (a far procedure GDI calls between its segments through the
            # entry table, not exported: its frame alike, for uniformity)
            d[a + 2:a + 4] = b'\x8b\xec'
    with open(path, 'r+b') as f:
        f.write(d)
    print('%s: %d exported entries' % (path, changed))


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
