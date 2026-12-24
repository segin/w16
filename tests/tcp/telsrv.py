#!/usr/bin/env python3
"""telsrv.py - a telnet server with a fixed part, one connection on stdin and
stdout (tests/tcp/telnetrun.sh): options, a screen that shows what the
terminal can, then what is typed is written down.

usage: telsrv.py LOG
LOG: all that came, bytes that do not show as [xx]; "closed" at the end.
"""
import os
import select
import sys
import time

log = open(sys.argv[1], 'w', buffering=1)


def got(secs):
    """what comes within so many seconds, written down"""
    end = time.time() + secs
    line = ''
    while time.time() < end:
        r, _, _ = select.select([0], [], [], max(0, end - time.time()))
        if not r:
            break
        d = os.read(0, 4096)
        if not d:
            log.write(line + '\nclosed\n')
            sys.exit(0)
        line += ''.join(chr(c) if 33 <= c < 127 and chr(c) not in '[]' else '[%02x]' % c for c in d)
    log.write(line + '\n')


def say(s):
    os.write(1, s.encode('latin-1'))


log.write('first: ')
got(1.5)
say('\xff\xfd\x18\xff\xfd\x1f\xff\xfb\x01\xff\xfb\x03\xff\xfd\x63\xff\xfb\x05')
log.write('options: ')
got(1.5)
say('\xff\xfb\x01\xff\xfa\x18\x01\xff')
time.sleep(0.3)                         # (in two pieces)
say('\xf0')
log.write('terminal type: ')
got(1.5)
say('\x1b[2J\x1b[Hw16 telnet test\r\n\r\n')
say('\x1b[1mbold\x1b[0m \x1b[4munderlined\x1b[0m \x1b[7mreverse\x1b[0m \x1b[31mred \x1b[32mgreen \x1b[34mblue\x1b[0m \x1b[1;33;44myellow on blue\x1b[0m\r\n\r\n')
say('\x1b(0lqqqqwqqqqk\r\nx    x    x\r\ntqqqqnqqqqu\r\nx aa x `f x\r\nmqqqqvqqqqj\x1b(B\r\n\r\n')
say('Gr\xfc\xdfe: \xe4\xf6\xfc \xff\xff\r\n')
say('0123456789' * 9 + '\r\n')
say('\x1b[20;10Hrow 20, column 10\x1b[25;80HX\x1b[24;1H\x1b[6nlogin: ')
log.write('where: ')
got(1.5)
log.write('keys: ')
got(12)
for i in range(1, 41):
    say('\r\nline %d' % i)
log.write('after 40 lines: ')
got(6)
say('\r\nbye\r\n')
log.write('end\n')
