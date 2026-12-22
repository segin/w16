#!/usr/bin/env python3
"""vxnread.py LOG [-n COUNT] [NUMBER...]: the probe VxD VXN.386's log
(tests/vxd/vxn.c; run/com1.txt of a tests/smb/smbrun.sh run with
SMBRUN_PROBE=1) made readable.

A NUMBER is a function of SERVER's protected-mode API (two hexadecimal
digits) or a service (eight, device and service); without any, all. The
first COUNT calls (3) of each are shown with their data before and after,
then how often each was called."""
import re
import sys


def dump(when, name, data):
    b = bytes.fromhex(data)
    for i in range(0, len(b), 32):
        c = b[i:i + 32]
        if any(c):
            print('    %-3s %-5s %02x  %-80s %s' % (when, name, i, c.hex(' ', 2),
                  ''.join(chr(x) if 32 <= x < 127 else '.' for x in c)))


def main():
    args = sys.argv[1:]
    count = 3
    if '-n' in args:
        i = args.index('-n')
        count = int(args[i + 1])
        del args[i:i + 2]
    log, want = args[0], {a.upper() for a in args[1:]}
    seen, shown, cur = {}, {}, ''
    for l in open(log, errors='replace'):
        l = l.rstrip()
        m = re.match(r'VXN pm +(\w+) (in|out) vm \w+ eax (\w+) (.*)', l)
        if m:
            if m[2] == 'in':
                cur = m[3][-2:]
                seen[cur] = seen.get(cur, 0) + 1
            if (not want or cur in want) and seen[cur] <= count:
                print('API %s %-3s ax %s %s' % (cur, m[2], m[3][-4:], m[4]))
                shown['80' + m[1][2:]] = 1
            else:
                shown.pop('80' + m[1][2:], 0)
            continue
        m = re.match(r'VXN call (\w+) svc (\w+) (.*)', l)
        if m:
            seen[m[2]] = seen.get(m[2], 0) + 1
            if (not want or m[2] in want) and seen[m[2]] <= count:
                shown[m[1]] = 1
                print('%s %s' % (m[2], m[3]))
            continue
        m = re.match(r'VXN ret +(\w+) svc \w+ (.*)', l)
        if m and m[1] in shown:
            print('    ret %s' % m[2])
            continue
        m = re.match(r'VXN mem (\w+) (\w+) (\S+) \w+ (\w+)$', l)
        if m and m[1] in shown:
            dump(m[2], m[3], m[4])
    print('calls: ' + ' '.join('%s:%d' % k for k in sorted(seen.items())))


main()
