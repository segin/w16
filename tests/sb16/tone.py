#!/usr/bin/env python3
"""tone.py FILE.wav HZ SECONDS - does a recording (QEMU's, whose header may
not have the length) hold a tone of HZ for SECONDS at least? Counts the
tone's upward zero crossings. Prints what it found; exit status 1 if not."""
import array
import struct
import sys

d = open(sys.argv[1], 'rb').read()
hz, need = float(sys.argv[2]), float(sys.argv[3])
at = d.find(b'data')
if d[:4] != b'RIFF' or at < 0:
    sys.exit('no recording')
ch, rate = struct.unpack('<HI', d[22:28])
s = array.array('h', d[at + 8:at + 8 + (len(d) - at - 8) // (2 * ch) * 2 * ch])[::ch]
loud = [i for i, v in enumerate(s) if abs(v) > 1000]
if not loud:
    print('silence (%.1f s)' % (len(s) / rate))
    sys.exit(1)
part = s[loud[0]:loud[-1] + 1]
secs = len(part) / rate
ups = sum(1 for a, b in zip(part, part[1:]) if a < 0 <= b)
print('%.2f s of sound, %.1f Hz' % (secs, ups / secs))
sys.exit(0 if secs >= need and abs(ups / secs - hz) < 0.03 * hz else 1)
