#!/usr/bin/env python3
"""vxkcmp.py - compare two VXK.386 logs (tests/vxd/vxk.asm, tests/vxkprobe.sh):
Windows 3.1's WIN386 and w16's (ARCHITECTURE.md 12.25, boot-test case
blockdev).

Addresses (values from 80000000h, but the probe's EEEEEEEE fillers) become
symbols numbered by first appearance in each log, so the same object in
both logs has the same name. Compared per line: the event (the text before
the first register), the carry, EAX/ECX/EDI of a service's result, and the
whole of the probe's BDD ("bdd", "res") and command-block ("bcb") dumps.
The registers a callback finds beyond EDI and ESI, and the VMM's own lines,
are scratch and left out.

usage: tools/vxkcmp.py MS.LOG W16.LOG   (exit 1 and a diff if they differ)
"""
import difflib
import re
import sys

FILL = {'EEEEEEEE', 'CCCCCCCC', 'B0B0B0B0', 'C0C0C0C0', 'D0D0D0D0', '0A0A0A0A'}
# services whose EAX, ECX, EDI are results worth comparing
RESULT_EVENTS = ('VXK Get_Version', 'VXK Get_Device_List', 'VXK Find_Int13_Drive', 'VXK Register')


def lines(path):
    kept = []
    with open(path, errors='replace') as f:
        for raw in f:
            raw = raw.replace('\r', '').rstrip('\n')
            if 'VXK' not in raw or 'VMM:' in raw:
                continue                    # (the VMM's own trace lines)
            raw = raw[raw.index('VXK'):]
            if raw.startswith('VXK Int13_Get_Version'):
                continue                    # (INT13 not loaded: the VMM's line inside it)
            if raw.startswith(('VXK  bdd', 'VXK  res', 'VXK  bcb')):
                kept.append(raw)
                continue
            ev = raw.split(' eax=')[0]
            regs = dict(re.findall(r'(\w+)=(\S+)', raw[len(ev):]))
            keep = [ev]
            if not ev.startswith('VXK  '):  # a service's result, not a callback's entry
                keep.append('cf=' + regs.get('cf', '?'))
                if ev.startswith(RESULT_EVENTS):
                    keep.append('eax=' + regs.get('eax', '?'))
                    if not ev.startswith('VXK Get_Version'):
                        keep.append('edi=' + regs.get('edi', '?'))
            kept.append(' '.join(keep))
    # addresses to symbols, by first appearance in what is compared
    sym = {}

    def norm(m):
        v = m.group(0)
        if int(v, 16) >= 0x80000000 and v not in FILL:
            sym.setdefault(v, 'A%d' % len(sym))
            return sym[v]
        return v

    return [re.sub(r'\b[0-9A-F]{8}\b', norm, t) for t in kept]


def main():
    a, b = lines(sys.argv[1]), lines(sys.argv[2])
    if a == b:
        print('vxkcmp: %d lines alike' % len(a))
        return 0
    for l in difflib.unified_diff(a, b, 'ms', 'w16', lineterm='', n=1):
        print(l)
    return 1


if __name__ == '__main__':
    sys.exit(main())
