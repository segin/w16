#!/usr/bin/env python3
"""mkhelp - a w16 program's help file (.HLP) from a plain text, through
OpenWatcom's help compiler (whc).

usage: mkhelp.py TEXT.txt OUT.HLP

The text, one paragraph a line (a line that starts with a blank goes on
with the one before; # comments):
  title: TITLE              the help window's
  == name [N ...] : Title [: keyword;keyword]
                            a topic, its context numbers; the first one is
                            the contents
  * text                    an item of a list
  1. text                   a step
  [Topic's title](name)     a jump; [term]{name} a pop-up
  **bold**
  -- heading
"""
import os
import re
import subprocess
import sys
import tempfile


def esc(s):
    return re.sub(r'([\\{}])', r'\\\1', s)


def inline(s):
    out, pos = '', 0
    for m in re.finditer(r'\[([^]]+)\]\((\w+)\)|\[([^]]+)\]\{(\w+)\}|\*\*(.+?)\*\*', s):
        out += esc(s[pos:m.start()])
        pos = m.end()
        if m[1]:
            out += '{\\uldb %s}{\\v %s}' % (esc(m[1]), m[2])
        elif m[3]:
            out += '{\\ul %s}{\\v %s}' % (esc(m[3]), m[4])
        else:
            out += '{\\b %s}' % esc(m[5])
    return out + esc(s[pos:])


def main():
    src, dst = sys.argv[1:]
    title, topics, paras = 'Help', [], []
    for line in open(src, encoding='ascii'):
        line = line.rstrip('\n')
        if line.startswith('#') or not line.strip():
            continue
        if line[0] == ' ' and paras:
            paras[-1] += ' ' + line.strip()
        elif line.startswith('title:'):
            title = line[6:].strip()
        elif line.startswith('== '):
            head = [p.strip() for p in line[3:].split(' : ')]
            paras = []
            topics.append((head[0].split(), head[1], head[2] if len(head) > 2 else head[1], paras))
        else:
            paras.append(line)
    names = {t[0][0] for t in topics}
    rtf = ['{\\rtf1\\ansi\\deff0', '{\\fonttbl{\\f0\\fswiss Helv;}}']
    maps = []
    for ids, head, keys, paras in topics:
        name = ids[0]
        maps += ['%s %s' % (name, ids[1])] if len(ids) > 1 else []
        rtf += ['#{\\footnote %s}' % name] + ['${\\footnote %s}' % esc(head)] + ['K{\\footnote %s}' % esc(keys)]
        # (one name has one number: the others are aliases of it)
        for n in ids[2:]:
            rtf.append('#{\\footnote %s_%s}' % (name, n))
            maps.append('%s_%s %s' % (name, n, n))
        rtf.append('\\keepn\\sb60\\sa120\\f0\\fs24\\b %s\\b0\\par' % esc(head))
        for p in paras:
            for ref in re.findall(r'[)\]][({](\w+)[)}]', p.replace('](', ')(').replace(']{', '){')):
                if ref not in names:
                    sys.exit('%s: no topic %s' % (src, ref))
            m = re.match(r'(\*|\d+\.) +(.*)', p)
            if p.startswith('-- '):
                rtf.append('\\pard\\sb120\\sa60\\f0\\fs20\\b %s\\b0\\par' % esc(p[3:]))
            elif m:
                rtf.append('\\pard\\li360\\fi-360\\tx360\\sa60\\f0\\fs20 %s\\tab %s\\par' %
                           ('-' if m[1] == '*' else m[1], inline(m[2])))
            else:
                rtf.append('\\pard\\sa100\\f0\\fs20 %s\\par' % inline(p))
        rtf.append('\\page')
    rtf.append('}')
    hpj = ['[OPTIONS]', 'TITLE=' + title, 'COMPRESS=true', 'CONTENTS=' + topics[0][0][0],
           '[FILES]', 'h.rtf', '[MAP]'] + maps
    whc = os.path.join(os.environ.get('WATCOM', '/opt/watcom'), 'binl64', 'whc')
    with tempfile.TemporaryDirectory() as d:
        for n, t in (('h.rtf', rtf), ('h.hpj', hpj)):
            with open(os.path.join(d, n), 'w', encoding='ascii') as f:
                f.write('\n'.join(t) + '\n')
        r = subprocess.run([whc, '/q', 'h.hpj'], cwd=d, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        out = os.path.join(d, 'h.hlp')
        if r.stdout.strip() or not os.path.exists(out):
            sys.exit('mkhelp: %s: %s' % (src, r.stdout.strip() or 'whc made no file'))
        with open(out, 'rb') as f, open(dst, 'wb') as g:
            g.write(f.read())


if __name__ == '__main__':
    main()
