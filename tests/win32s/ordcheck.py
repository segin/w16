#!/usr/bin/env python3
"""ordcheck.py - w16's own Win32s DLLs export each function at Win32s's
ordinal for it (docs/exports32/NAME.txt, tools/exports32.py): programs
import OLEAUT32, COMCTL32 and others by ordinal (Photoshop 4.0.1 imports
OLEAUT32's LoadTypeLib as 161), and a DLL whose ordinals differ fails
their loading (error 7Fh).

usage: tests/win32s/ordcheck.py [DIR]   (DIR: the built DLLs, build/dos)
Prints each DLL's count of exports at another ordinal; exit 1 if any.
"""
import os
import sys

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(root, 'tools'))
import exports32  # noqa: E402


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, 'build', 'dos')
    tdir = os.path.join(root, 'docs', 'exports32')
    bad = 0
    for t in sorted(os.listdir(tdir)):
        name = t[:-4]
        ms = {}
        for line in open(os.path.join(tdir, t)):
            line = line.split('#', 1)[0].split()
            if len(line) == 2:
                ms[line[1]] = int(line[0])
        dll = [f for f in os.listdir(d) if os.path.splitext(f)[0].upper() == name
               and os.path.splitext(f)[1].upper() in ('.DLL', '.DRV')]
        if not dll:
            print('%-9s not built' % name)
            continue
        ours = dict((n, o) for o, n in exports32.exports(os.path.join(d, dll[0])))
        wrong = [n for n in ours if n in ms and ours[n] != ms[n]]
        print('%-9s %3d exports, %3d at another ordinal%s' % (name, len(ours), len(wrong),
              (': ' + ' '.join(wrong[:6])) if wrong else ''))
        bad += len(wrong)
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
