#!/usr/bin/env python3
"""mksetupinf - SETUP.INF for w16's Setup: assets/setup/SETUP.INF with
Program Manager's default groups (assets/progman/*.txt, as tools/mkgrp.py
reads them) at the end.

usage: mksetupinf.py TEMPLATE GROUP.txt... > SETUP.INF
"""
import os
import sys


def main():
    template, *groups = sys.argv[1:]
    out = open(template, encoding='ascii').read().split('\n')
    names, sections = [], []
    for g in groups:
        key = 'group.' + os.path.splitext(os.path.basename(g))[0].lower()
        name = show = None
        items = []
        for line in open(g, encoding='ascii'):
            line = line.strip()
            if line.startswith('name '):
                name = line[5:]
            elif line.startswith('show '):
                show = line[5:]
            elif line.startswith('item '):
                title, cmd, icon = (f.strip() for f in line[5:].split('|'))
                file, _, n = icon.partition(' ')
                items.append('%s, %s, %s, %s' % (title, cmd, file, n or '0'))
        names.append('%s = %s, %s' % (key, name, show))
        sections += ['[%s]' % key] + items
    out += ['; section = group, how it is shown (1 as a window, 2 as an icon)', '[progman.groups]'] + names
    out += ['; title, command, icon file, its number'] + sections + ['']
    sys.stdout.write('\r\n'.join(out))


if __name__ == '__main__':
    main()
