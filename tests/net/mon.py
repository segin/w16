#!/usr/bin/env python3
"""mon.py SOCKET COMMAND...: QEMU's monitor asked; the answers without its echo."""
import re
import socket
import sys
import time
s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
s.settimeout(1)


def read():
    b = b''
    while True:
        try:
            d = s.recv(65536)
        except socket.timeout:
            return b.decode(errors='replace')
        if not d:
            return b.decode(errors='replace')
        b += d


read()
for c in sys.argv[2:]:
    s.sendall(c.encode() + b'\n')
    t = read()
    print(re.sub(r'\x1b\[[KD]', '', t.split('\n', 1)[-1]).replace('(qemu) ', ''))
