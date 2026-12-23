#!/usr/bin/env python3
"""mktree - write FILES.TXT, the tree of the files a clean install of w16
holds, from assets/files.def and the install tree itself.

Every installed file must be named in the definition and every name in it
must be installed; otherwise nothing is written, the differences are
listed and the exit status is 1 (so `make install-tree` fails until the
definition is right). The text is plain ASCII with CR LF line ends, for
Notepad and DOS alike.

usage: mktree.py DEF TREE OUT.TXT
"""
import fnmatch
import os
import sys

WIDTH = 34                              # the names' column


def read_def(path):
    """The definition: [(directory, [(group, [(names, text)])])]."""
    dirs = []
    for ln in open(path, encoding='ascii'):
        ln = ln.strip()
        if not ln or ln.startswith('#'):
            continue
        if ln.startswith('['):
            dirs.append((ln[1:-1], []))
        elif ln.startswith('='):
            dirs[-1][1].append((ln[1:].strip(), []))
        else:
            names, _, text = ln.partition('|')
            dirs[-1][1][-1][1].append((names.split(), text.strip()))
    return dirs


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.split('\n\n')[-1])
    path, tree, out = sys.argv[1:]
    have = {}
    for d, _, files in os.walk(tree):
        r = os.path.relpath(d, tree).replace(os.sep, '\\')
        have[r] = {f.upper() for f in files}
    have['.'].add('FILES.TXT')
    bad, total, lines = [], 0, []
    dirs = read_def(path)
    for d in sorted(set(have) - {d for d, _ in dirs}):
        bad += ['%s\\%s is not in %s' % (d, f, path) for f in sorted(have[d])]
    for d, groups in dirs:
        left = set(have.get(d, ()))
        n = len(left)
        total += n
        head = 'the w16 directory (C:\\W16)' if d == '.' else d
        lines += ['', '%s   %d files' % (head, n)]
        for gi, (group, rows) in enumerate(groups):
            g_end = gi == len(groups) - 1
            lines += ['|', '+-- ' + group]
            bar = '    ' if g_end else '|   '
            for names, text in rows:
                shown = []
                for name in names:
                    hit = {f for f in left if fnmatch.fnmatchcase(f, name)}
                    if not hit:
                        bad.append('%s\\%s is in %s but not installed' % (d, name, path))
                    left -= hit
                    shown.append(name if '*' not in name else '%s (%d files)' % (name, len(hit)))
                row = ''
                rows_out = []
                for s in shown:         # as many names on a line as fit
                    if row and len(row) + 2 + len(s) > WIDTH:
                        rows_out.append(row)
                        row = s
                    else:
                        row = row + '  ' + s if row else s
                rows_out.append(row)
                for i, r in enumerate(rows_out):
                    t = text if i == len(rows_out) - 1 else ''
                    lines.append((bar + '+-- ' + (r.ljust(WIDTH) + ' ' + t if t else r)).rstrip())
        bad += ['%s\\%s is not in %s' % (d, f, path) for f in sorted(left)]
    if bad:
        print('mktree: ' + '\nmktree: '.join(bad), file=sys.stderr)
        sys.exit(1)
    text = ['The files of a clean w16 install: %d files in %d directories.' % (total, len(dirs))] + lines
    data = ('\r\n'.join(text) + '\r\n').encode('ascii')
    if not os.path.exists(out) or open(out, 'rb').read() != data:
        with open(out, 'wb') as f:
            f.write(data)


if __name__ == '__main__':
    main()
