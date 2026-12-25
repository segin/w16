#!/usr/bin/env python3
"""recdump - a Recorder file (.REC) as text: its macros and their events.

usage: recdump.py FILE.REC [-t]
  -t   for comparing two recordings of the same input: no times, no switch
       to another window at the end (Alt+Tab, how the recording was ended:
       3.1's Recorder leaves it in, w16's does not)
"""
import struct
import sys


def main():
    b = open(sys.argv[1], 'rb').read()
    plain = '-t' not in sys.argv
    magic, version, at, n = struct.unpack_from('<HHIH', b)
    if (magic, version) != (0x1776, 6) or struct.unpack_from('<H', b, at)[0] != 0x1969:
        sys.exit('not a Recorder file')
    for i in range(n):
        key, flags, cb, code, cbt, text, cx, cy, name = struct.unpack_from('<BHHIHIHH41s', b, at + 2 + 60 * i)
        assert struct.unpack_from('<H', b, code)[0] == 0x1789
        e = b[code + 2:code + 2 + cb]
        count = struct.unpack_from('<H', e, 2)[0]
        print('macro key %02X flags %04X screen %dx%d name %s' % (key, flags, cx, cy, name.split(b'\0')[0].decode('latin-1')))
        if cbt:
            print(' text ' + repr(b[text + 2:text + 2 + cbt].rstrip(b'\0')))
        ev = [struct.unpack_from('<HHHHH', e, 10 * k) for k in range(1, count)]
        if not plain:
            down = [k for k, x in enumerate(ev) if x[0] == 0x104 and x[1] & 0xFF == 0x12]
            if down and all(x[0] < 0x200 and x[1] & 0xFF in (0x12, 0x10, 9) for x in ev[down[-1]:]):
                ev = ev[:down[-1]]
        for m, lo, hi, t, w in ev:
            win = e[w:e.index(b'\0', w)].decode('latin-1')
            print(' %04X %04X %04X %s%s' % (m, lo, hi, '%d ' % t if plain else '', win.strip() or '(desktop)'))


main()
