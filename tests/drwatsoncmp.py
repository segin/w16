#!/usr/bin/env python3
"""drwatsoncmp - two Dr. Watsons' logs of the same failures.

usage: drwatsoncmp.py [-T] REF OUR    (tests/drwatson.sh; REF.log, REF.out)

Left out: what another run has otherwise (times, selectors, handles, bases,
amounts of memory, the bytes on the stack) and what w16 writes otherwise on
purpose (ARCHITECTURE.md 15.35). -T: ours ran on w16's own tree: its modules,
frames inside them, the sections about the system, the data segment's exact
size and the parameter errors (w16's USER and GDI report none) are left out,
too.
"""
import difflib
import os
import re
import sys

args = sys.argv[1:]
tree = args[0] == '-T'
if tree:
    args = args[1:]


def lines(name):
    try:
        t = open(name, encoding='latin-1').read().replace('\r', '')
    except OSError:
        print('drwatson: no %s' % name)
        sys.exit(1)
    # 3.1 puts a row that does not begin at 0 behind the frame's line
    t = re.sub(r'(ss:bp \w{4}:\w{4})(ss:)', r'\1\n\2', t)
    out = []
    for l in t.split('\n'):
        l = re.sub(r'\w{3} \w{3} [ \d]\d \d\d:\d\d:\d\d \d{4}', 'TIME', l)
        l = re.sub(r'^([cdefgs]s = )(\w{4})(  )( *\w+:)', lambda m: m[1] + ('0000' if m[2] == '0000' else 'SEL') + '  BASE:', l)
        l = re.sub(r'^([cdefgs]s = )(?!0000)\w{4}  $', r'\1SEL  ', l)
        l = re.sub(r'^\w{4}(:\w{4}  )', r'SEL\1', l)
        l = re.sub(r'ss:bp \w{4}:', 'ss:bp SEL:', l)
        l = re.sub(r'Handle \w{4}', 'Handle H', l)
        l = re.sub(r'Info .*', 'Info', l)
        l = re.sub(r'seg \w{4}', 'seg H', l)
        l = re.sub(r'\d+% free', 'N% free', l)
        l = re.sub(r'^(System Free Space|LargestFree|TotalLinear|TotalPages) .*', r'\1', l)
        l = re.sub(r'^(esi.*esp = )\w{8}', r'\1ESP', l)      # (3.1: the callback's own)
        l = re.sub(r'^eflag = .*', 'eflag', l)               # (the same)
        l = re.sub(r'^Windows version', 'System version', l)
        l = re.sub(r'^Windows Build', 'System Build', l)
        if re.match(r'ss:\w{4} ', l):
            l = l[:7] + re.sub(r'[0-9a-f]{2} ', 'xx ', l[7:]).rstrip()
        if l.endswith('$TIME') and not l.startswith('$tag$'):
            continue                    # (3.1: the rest of the line that sum has turned off)
        out.append(l)
    # the tasks come in KERNEL's order, which is another each time
    i = 0
    while i < len(out):
        j = i
        while j + 1 < len(out) and out[j].startswith('Task '):
            j += 2
        if j > i:
            two = sorted(zip(out[i:j:2], out[i + 1:j:2]))
            out[i:j] = [l for t in two for l in t]
        i = max(j, i + 1)
    return out


def read(name):
    out = lines(name + '.log')
    if tree:
        t = '\n'.join(out)
        t = re.sub(r'(?m)^\*{76}\nDr. Watson.*\n.*Invalid Parameter[^*]*?(?=^\*{76}|\Z)', '', t)
        t = re.sub(r'(?m)^\$param\$.*\n', '', t)
        t = re.sub(r'(?m)^([sd]s = SEL  BASE:)\w+', r'\1SIZE', t)
        keep, skip = [], False
        for l in t.split('\n'):
            if re.match(r'(System Info|System Tasks|System Modules)', l):
                skip = True
            elif not l:
                skip = False
            if not skip:
                keep.append(l)
        out = keep
    return out, lines(name + '.out')


(a, ao), (b, bo) = read(args[0]), read(args[1])
name = os.path.basename(args[0])[:-3]
d = list(difflib.unified_diff(a + ao, b + bo, 'Windows 3.1', 'w16', lineterm='', n=1))
print('%s %s: %d lines' % ('FAIL' if d else 'ok  ', name, len(a)))
print('\n'.join(d[:60]))
sys.exit(1 if d else 0)
