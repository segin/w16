#!/usr/bin/env python3
"""pwlset.py IN OUT USER PASSWORD NAME=V...: other values, as long as the old ones, in a list
of passwords: the administrator's rules in a WFWSYS.CFG (SYSTEM, 23skidoo; each rule is
one digit). For tests; the format: ARCHITECTURE.md 15.27, pwldump.py."""
import struct
import sys

from pwldump import key, rc4

d = bytearray(open(sys.argv[1], 'rb').read())
k = key(sys.argv[4])
head = rc4(k, d[0x208:0x23E])
assert head[:20].rstrip(b'\0').decode() == sys.argv[3], 'another password'
at = struct.unpack('<17H', head[20:])
for a in sys.argv[5:]:
    name, value = (x.encode() + b'\0' for x in a.split('='))
    done = False
    for i in range(16):
        b = rc4(k, d[at[i]:at[i + 1]])
        p = 0
        while p + 2 <= len(b) and b[p:p + 2] != b'\0\0':
            size, n, m = struct.unpack_from('<HHH', b, p)
            if b[p + 8:p + 8 + n] == name:
                assert m == len(value), 'the length is another'
                for j in range(m):
                    d[at[i] + p + 8 + n + j] ^= b[p + 8 + n + j] ^ value[j]
                done = True
            p += size
    assert done, 'no such rule: ' + a
open(sys.argv[2], 'wb').write(d)
