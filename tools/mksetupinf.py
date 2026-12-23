#!/usr/bin/env python3
"""mksetupinf - SETUP.INF for w16's Setup: assets/setup/SETUP.INF with the
files' sizes in place of '@' and Program Manager's default groups
(assets/progman/*.txt, as tools/mkgrp.py reads them) at the end.

usage: mksetupinf.py TEMPLATE W16TREE GROUP.txt... > SETUP.INF
"""
import os
import re
import sys


def size_of(line, tree):
    """@brief The bytes of the files a line names (0 for one not built yet:
    FILES.TXT is made last).
    @param line it @param tree the install tree @return the sum"""
    return sum(os.path.getsize(os.path.join(tree, f)) if os.path.exists(os.path.join(tree, f)) else 0
               for f in re.findall(r'1:([\w.]+)', line))


def main():
    template, tree, *groups = sys.argv[1:]
    out = []
    for line in open(template, encoding='ascii').read().split('\n'):
        out.append(line.replace(', @,', ', %d,' % size_of(line, tree)))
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
