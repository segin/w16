#!/usr/bin/env python3
"""wirediff.py A B: two logs of wire.sh compared line by line. The times
in front of the packets (+3.0, the seconds since the line before) may differ
by 0.6 s or a tenth, whichever is more; that of a connection's first packet
is the program's own, that of the very first Windows' start: they do not
count; a group report's (IGMP) is random: its time is the next line's. Prints what differs; exit code 1."""
import difflib
import re
import sys

TIME = re.compile(r'^\s*(?:\+(\d*\.\d+))?\s+(?=(?:\d+: |udp|icmp|fragment|ip |arp |dhcp |dns ))|^\+(\d+\.\d+) ')


def load(name):
    """The lines, each as (text without its time, time)."""
    r, carry = [], 0.0          # (w16's DHCP client asks for more: another size)
    for x in open(name, errors='replace').read().split('\n'):
        x = re.sub(r'\d+ bytes(.* udp 68 to 67)', r'DHCP\1', x)
        x = re.sub(r'(dhcp \w+ to \w+ from \S+ flags=\w+) opts.*', r'\1', x)
        x = re.sub(r'error 1100[14]', 'not found', x)   # (w16's WINSOCK says which)
        m = TIME.match(x)
        t = float((m.group(1) or m.group(2) or 0)) if m else 0.0
        t += carry if m else 0
        carry = t if ' igmp ' in x else 0.0 if m else carry
        r.append((x[m.end():] if m else x, 0.0 if ' igmp ' in x else t))
    return r


a, b = load(sys.argv[1]), load(sys.argv[2])
bad, started = 0, False
for op, i, j, k, m in difflib.SequenceMatcher(None, [x[0] for x in a], [x[0] for x in b], False).get_opcodes():
    if op == 'equal':
        for x, y in zip(a[i:j], b[k:m]):
            first = ': S seq 0' in x[0] and not x[0].endswith('again')
            if x[1] and not started:
                started = first = True
            if not first and abs(x[1] - y[1]) > max(0.6, 0.1 * max(x[1], y[1])):
                print('< +%.1f %s\n> +%.1f %s' % (x[1], x[0], y[1], y[0]))
                bad = 1
    else:
        for x in a[i:j]:
            print('< +%.1f %s' % (x[1], x[0]))
        for x in b[k:m]:
            print('> +%.1f %s' % (x[1], x[0]))
        bad = 1
sys.exit(bad)
