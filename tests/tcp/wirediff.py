#!/usr/bin/env python3
"""wirediff.py A B: two logs of wire.sh compared line by line. The times
in front of the packets (+3.0, the seconds since the line before) may differ
by 0.6 s or a tenth, whichever is more; that of a connection's first packet
is the program's own, that of the very first Windows' start: they do not
count; a group report's (IGMP) is random: its time is the next line's. Prints what differs; exit code 1."""
import difflib
import re
import sys

TIME = re.compile(r'^\s*(?:\+(\d*\.\d+))?\s+(?=(?:\d+: |udp|icmp|fragment|ip |arp |dhcp |dns |nbns |nbdg ))|^\+(\d+\.\d+) ')


def load(name):
    """The lines, each as (text without its time, time)."""
    usage, again, asked = False, 0, None
    r, carry = [], 0.0          # (w16's DHCP client asks for more: another size)
    for x in open(name, errors='replace').read().split('\n'):
        # (w16's VNBT gives a name up aloud; Microsoft's says of itself that it
        # is a mixed node, and writes its refusals with bytes left over)
        if re.search(r'nbns release |^  \d+ bytes more|ary WINS Server', x):
            continue
        x = re.sub(r'(Registered By Broadcast +=).*', r'\1', x.replace(' same id', '').replace(' type a ', ' '))
        # (whether a command ended before it was back)
        x = re.sub(r'^(nb \d+ \w\w .*: )(00|06|ff)$', r'\1taken', x)
        x = re.sub(r'(Lease [OE].*: ).*', r'\1', x)
        # what a DOS program says of its own switches is w16's own wording
        if re.match(r'(Usage: |Manipulates|Displays |Asks |Shows )', x):
            usage = True
        elif re.match(r'(dos|sleep|end|socket|note)\b', x):
            usage = False
        if usage or x.startswith(' ntstatus = 0'):
            continue
        x = re.sub(r'time(<10|=\d+)ms', 'time', x)       # (PING's, TRACERT's)
        x = re.sub(r'( <10|[ \d]{4}) ms  ', ' time  ', x)
        x = x.replace('Recieved', 'Received').replace('Destination protocol unreachable', 'Destination port unreachable')
        # (Microsoft's NETSTAT -r starts ROUTE, whose lines come before its own in a file)
        if re.match(r'(\+0\.0 )?(Route Table)?$', x):
            continue
        x = re.sub(r'^(Windows|w16) IP Config', 'IP Config', re.sub(r'Novell 2000|NE2000 compatible', 'CARD', x))      # (IPCONFIG's heading, the card's name: ours)
        # (behind Microsoft's NBTSTAT there is no new line; the bytes counted: DHCP's among them)
        if re.match(r'Registered By Name Server = \d+end$', x):
            r.append((x[:-3], 0.0))
            x = 'end'
        if re.match(r'Bytes  +\d+  +\d+$', x):
            continue
        if ' names: ' in x:
            x = re.sub(r'(<\w\w> )(\w)(\w{3})', lambda k: k.group(1) + '%x' % (int(k.group(2), 16) & 8) + k.group(3), re.sub(r'rest \d+', '', x))
        x = re.sub(r'\d+ bytes(.* udp 68 to 67)', r'DHCP\1', x)
        x = re.sub(r'(dhcp \w+ to \w+ from \S+ flags=\w+) opts.*', r'\1', x)
        x = re.sub(r'error 1100[14]', 'not found', x)   # (w16's WINSOCK says which)
        x = re.sub(r'^(host .*: not found) [23]s$', r'\1 2-3s', x)     # (whole seconds)
        # (talk: a refused connection's third repetition falls at the run's end: in
        # one of four of Microsoft's logs, in some of w16's)
        if '5002: S seq 0' in x and x.endswith('again'):
            again += 1
            if again > 2:
                continue
        m = TIME.match(x)
        t = float((m.group(1) or m.group(2) or 0)) if m else 0.0
        t += carry if m else 0
        carry = t if ' igmp ' in x else 0.0 if m else carry
        # (a PING's first echo request, seen by its size and options, comes when
        # its DOS box has started: 2.0 to 3.0 s, Microsoft's too)
        q = re.search(r'proto 1, (\d+ bytes at 0).*?(opts=\w+)? icmp 8/0', x) if 'wire/ping' in name else None
        if q:
            if q.groups() != asked:
                t = 0.0
            asked = q.groups()
        # (NBTSTAT's question, PING's, TRACERT's and ARP's for a name: when the DOS box
        # had started: 8.0 to 9.5 s in Microsoft's own logs)
        r.append((x[m.end():] if m else x, 0.0 if ' igmp ' in x or '*<00> type 21' in x or x.endswith('udp to 9000: 1 bytes df=0 ttl=32') or re.search('wire/(ping|tracert|arp)', name) and x.endswith(' to 53') else t))
    return r


def sort(r):
    """Names told of at the same time: in no order."""
    i = 0
    while i < len(r):
        k = i + 1
        if r[i][0].startswith('nbns register flags'):
            while k < len(r) and r[k][0].startswith('nbns register flags') and r[k][1] < 0.45:
                k += 1
            t = [x[1] for x in r[i:k]]
            r[i:k] = [(x, y) for x, y in zip(sorted(x[0] for x in r[i:k]), t)]
        elif re.match(r'  UDP  ', r[i][0]):     # (NETSTAT's: as they lie in the driver)
            while k < len(r) and re.match(r'  UDP  ', r[k][0]):
                k += 1
            r[i:k] = sorted(r[i:k])
        elif re.match(r'\S+ *<\w\w>  (UNIQUE|GROUP) ', r[i][0]):       # (NBTSTAT's table)
            while k < len(r) and re.match(r'\S+ *<\w\w>  (UNIQUE|GROUP) ', r[k][0]):
                k += 1
            r[i:k] = sorted(r[i:k])
        i = k
    who = ''                            # (another name than the last one: when a program asks is its own)
    for i, (x, t) in enumerate(r):
        k = re.search(r'nbns (\w+) flags=\w+ (\S+)', x)
        if k and k.groups() != who:
            who, r[i] = k.groups(), (x, 0.0)
    return r


def messages(r):
    """nbsess: VNBT's messages count, not in which packets VTCP puts them (its
    own scripts look at that): no bare acknowledgements, an end by itself."""
    out, last, end = [], 0.0, None
    for x, t in r:
        if re.match(r'\d+: A seq', x):
            last += t
            continue
        if end and '  nbss' not in x:   # (behind the message that came with it)
            out.append(end)
            end = None
        k = re.match(r'(\d+): (F?P?A) seq (\d+)(?:\+(\d+))?', x)
        if k:
            if k.group(4):
                out.append(('%s: data %s+%s' % (k.group(1), k.group(3), k.group(4)), t + last))
            if 'F' in k.group(2):
                end = ('%s: end' % k.group(1), 0.0 if k.group(4) else t + last)
        else:
            out.append((x, t + last if t else 0.0))
        last = 0.0
    out += [end] if end else []
    return out


a, b = sort(load(sys.argv[1])), sort(load(sys.argv[2]))
if 'nbsess' in sys.argv[1]:
    a, b = messages(a), messages(b)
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
