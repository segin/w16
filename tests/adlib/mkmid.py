#!/usr/bin/env python3
"""mkmid - tunes for ADLIB.DRV's test (tests/adlib/adlib.sh).

usage: mkmid.py scale|programs|drums|bend OUT.MID
scale: notes 36 to 96 in steps of 5, half a second each, program 80; programs: A4 with each of the 128 programs;
drums: every key of channel 10; bend: A4, bent a tone up, down, then an octave by its range.
"""
import struct
import sys


def var(n):
    b = [n & 127]
    while n > 127:
        n >>= 7
        b.insert(0, n & 127 | 128)
    return bytes(b)


ev = []                                 # (tick, bytes); 480 a second
kind = sys.argv[1]
t = 480
if kind == 'scale':
    ev.append((0, bytes([0xC0, 80])))
    for n in range(36, 97, 5):
        ev += [(t, bytes([0x90, n, 110])), (t + 200, bytes([0x80, n, 0]))]
        t += 240
elif kind == 'programs':
    for p in range(128):
        ev += [(t - 1, bytes([0xC0, p])), (t, bytes([0x90, 69, 110])), (t + 200, bytes([0x80, 69, 0]))]
        t += 240
elif kind == 'drums':
    for n in range(35, 82):
        ev += [(t, bytes([0x99, n, 110])), (t + 100, bytes([0x89, n, 0]))]
        t += 240
elif kind == 'bend':
    ev += [(0, bytes([0xC0, 80])), (t, bytes([0x90, 69, 110])), (t + 240, bytes([0xE0, 0x7F, 0x7F])), (t + 480, bytes([0xE0, 0, 0])),
           (t + 700, bytes([0xB0, 101, 0])), (t + 700, bytes([0xB0, 100, 0])), (t + 700, bytes([0xB0, 6, 12])),
           (t + 720, bytes([0xE0, 0x7F, 0x7F])), (t + 960, bytes([0x80, 69, 0]))]
    t += 960
ev.append((t + 480, b'\xFF\x2F\0'))
trk, at = b'\0\xFF\x51\x03' + (1000000).to_bytes(3, 'big'), 0
for tick, b in sorted(ev, key=lambda e: e[0]):
    trk += var(tick - at) + b
    at = tick
open(sys.argv[2], 'wb').write(b'MThd' + struct.pack('>IHHH', 6, 0, 1, 480) + b'MTrk' + struct.pack('>I', len(trk)) + trk)
