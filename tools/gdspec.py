#!/usr/bin/env python3
"""gdspec - compare the logs of the GDI probes GD18, GD19 and GD20
(tests/apps/gdspec.h) with Windows 3.1's (ARCHITECTURE.md 11.17).

usage: tools/gdspec.py ref LOG > tests/gdi/gd18ref.txt
       tools/gdspec.py cmp [-v] REF LOG [KNOWN]
       tools/gdspec.py pic LOG SECTION.NNN [LOG2]

ref: the observations of a log of 3.1's, one a line. cmp: the observations
that differ, and those one of the two lacks; exit 1 when there are any but
those KNOWN lists (lines "SECTION.NNN reason", or "SECTION.* reason"; an
entry that no longer differs is named, so that the list stays true). pic:
the picture before an observation, with LOG2 both beside each other.
"""
import re
import sys
import zlib


def outlines_summed(lines):
    """A glyph's outline (lines "SECTION.NNN word XX=VVVV", as GetGlyphOutline
    gave its words) as one line with a checksum, "SECTION.NNN words=CCCC", NNN
    the first word's: the points are the font's, not for the repository."""
    first, words = None, []
    for line in lines:
        m = re.match(r'(?:OBS )?([a-z0-9]+\.\d{3}) word ([0-9A-F]+)=([0-9A-F]{4})\s*$', line)
        if first and (not m or int(m[2], 16) == 0):
            yield '%s words=%04X\n' % (first, zlib.crc32(' '.join(words).encode()) & 0xFFFF)
            first, words = None, []
        if m:
            first = first or m[1]
            words.append(m[3])
        else:
            yield line
    if first:
        yield '%s words=%04X\n' % (first, zlib.crc32(' '.join(words).encode()) & 0xFFFF)


def read(path):
    """The log's observations: {section.nnn + suffix: (text, value)}, in order;
    a printer driver's calls ("DRV" lines) numbered under the observation
    they follow."""
    obs, last, k = {}, '', 0
    for line in outlines_summed(open(path, encoding='latin-1')):
        if line.startswith('DRV '):
            k += 1
            obs['%s drv%d' % (last, k)] = ('%s DRV %d' % (last, k), line[4:].strip())
            continue
        m = re.match(r'(?:OBS )?([a-z0-9]+\.\d{3})( .*)=([0-9A-F]{4})\s*$', line)
        if m:
            part = re.search(r' (lo|hi|l|t|r|b)$', m[2])
            last, k = m[1], 0
            obs[m[1] + (part[0] if part else '')] = (m[1] + m[2], m[3])
    return obs


def pictures(path):
    """{section.nnn: rows} of the pictures printed before each observation."""
    pics, rows = {}, []
    for line in open(path, encoding='latin-1'):
        line = line.rstrip()
        if line.startswith('ROW '):
            rows.append(line[4:])
        elif line.startswith('OBS '):
            if rows:
                pics[line[4:].split(' ', 1)[0]] = rows
            rows = []
    return pics


def cmp(args):
    verbose = '-v' in args
    args = [a for a in args if a != '-v']
    ref, log = read(args[0]), read(args[1])
    known = {}
    if len(args) > 2:
        for line in open(args[2]):
            line = line.split('#')[0].strip()
            if line:
                known[line.split(None, 1)[0]] = line
    bad, used = 0, set()
    for key in list(ref) + [k for k in log if k not in ref]:
        r, w = ref.get(key), log.get(key)
        if r and w and r == w:
            continue
        num = key.split(' ')[0]
        k = num if num in known else num.split('.')[0] + '.*'
        if k in known:
            used.add(k)
            if not verbose:
                continue
        else:
            bad += 1
        print('%s%s: 3.1 %s, here %s' % ('known ' if k in known else '', (r or w)[0],
                                        r[1] if r else 'none', w[1] if w else 'none'))
    for k in known:
        if k not in used:
            print('no longer different: %s' % known[k])
    print('%d observations, %d differ, %d known entries' % (len(ref), bad, len(used)))
    return 1 if bad else 0


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    what, args = sys.argv[1], sys.argv[2:]
    if what == 'ref':
        for text, value in read(args[0]).values():
            print('DRV ' + value if ' DRV ' in text else '%s=%s' % (text, value))
    elif what == 'cmp':
        sys.exit(cmp(args))
    elif what == 'pic':
        a = dict((r.split()[0], r.split()[1]) for r in pictures(args[0]).get(args[1], []))
        b = dict((r.split()[0], r.split()[1]) for r in pictures(args[2]).get(args[1], [])) if len(args) > 2 else {}
        for y in sorted(set(a) | set(b)):
            wide = max(len(v) for v in list(a.values()) + list(b.values()))
            x, z = a.get(y, '.' * wide), b.get(y, '.' * wide)
            print(y, x, z if b else '', '' if not b or x == z else '<')
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
