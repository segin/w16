#!/usr/bin/env python3
"""refdeps.py - what a boot-test reference run depended on (tests/boottest.sh,
refrun: the reference cache).

  refdeps.py record TRACE ROOT OUT STAMP [IGNORE...]
                                             the dependency list, from
                                             strace's logs (a file, or a
                                             directory of -ff logs), to
                                             standard output; IGNORE: files
                                             left out (the boot test itself,
                                             whose functions are keyed by
                                             their text)
  refdeps.py check DEPS ROOT OUT             exit 0 when every dependency
                                             listed is still as it was

A reference run (Microsoft's Windows 3.1 booted by tests/dropin.sh,
tests/inputrun.sh or a script calling them) runs under
`strace -f -y -e trace=<file calls>`; every file it read or looked for is a
dependency, and nothing else is: a change to a script or probe the run
never touched leaves its cached result valid. The list's lines:

  f PATH SHA256        a file of the checkout (its contents)
  t PATH HASH          a reference install under .tools/ref/NAME: the
                       listing of every file's path, size and time (as the
                       old whole-cache key had it)
  s PATH SIZE MTIME    a file outside the checkout (installers, disk
                       images under .tools, ~/Downloads/...): size and time
  a PATH               a path the run looked for and did not find; it must
                       still be missing
  o PATH SHA256        a file of the boot test's output directory that
                       existed before the run (a PIF or WIN.INI the case
                       made for it)

PATH is written with @ROOT@ (the checkout) and @OUT@ (this boot test's
output directory) in place of those, so that a list is valid in another
checkout on the same host (tools/remote-test.sh's run directories share
the cache). Left out: what the run wrote or created, the system
(/usr, /etc, /proc, /tmp, ...), home directory dotfiles (but DOSBox's own
configuration directories), .git and Python's caches, and anything the
run made itself (files written, made or copied since STAMP).
"""
import hashlib
import os
import re
import sys

SYSTEM = ('/usr/', '/etc/', '/proc/', '/sys/', '/dev/', '/tmp/', '/run/', '/var/',
          '/opt/', '/lib/', '/lib64/', '/bin/', '/sbin/', '/nix/', '/snap/', '/boot/')
# one traced call: [pid] name(args) = result
LINE = re.compile(r'^(?:\[pid\s+\d+\]\s+|\d+\s+)?(\w+)\((.*)\)\s+=\s+(-?\d+|\?)(.*)$')
STR = re.compile(r'"((?:[^"\\]|\\.)*)"')
CWD = re.compile(r'^(?:AT_FDCWD|\d+)<([^>]*)>')


def unescape(s):
    return s.encode('latin-1', 'backslashreplace').decode('unicode_escape').encode('latin-1').decode('utf-8', 'replace')


def calls(trace):
    """(path, kind) for every traced call: kind 'r' read or looked at and
    found, 'a' looked for and missing; writes and creations are left out"""
    with open(trace, errors='replace') as f:
        for ln in f:
            m = LINE.match(ln.strip())
            if not m:
                continue
            name, args, res, rest = m.groups()
            s = STR.search(args)
            if not s:
                continue
            path = unescape(s.group(1))
            if not path.startswith('/'):
                # openat(AT_FDCWD</cwd>, "rel", ...): -y gives the directory
                c = CWD.match(args)
                if not c or s.start() < c.end():
                    continue
                path = os.path.join(c.group(1), path)
            if name.startswith('open'):
                if 'O_WRONLY' in args or 'O_RDWR' in args or 'O_CREAT' in args:
                    continue
                if 'O_DIRECTORY' in args:
                    continue
            if res == '?':
                continue
            if int(res) >= 0:
                yield os.path.normpath(path), 'r'
            elif 'ENOENT' in rest or 'ENOTDIR' in rest:
                yield os.path.normpath(path), 'a'


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def treehash(top):
    """the listing the old cache key had: each file's path, size and time"""
    lines = []
    for d, _, fs in os.walk(top):
        for n in fs:
            p = os.path.join(d, n)
            try:
                st = os.stat(p)
            except OSError:
                continue
            lines.append('%s %d %.0f' % (os.path.relpath(p, top), st.st_size, st.st_mtime))
    lines.sort()
    return hashlib.sha256('\n'.join(lines).encode()).hexdigest()


class Paths:
    def __init__(self, root, out=None):
        self.root = os.path.normpath(root)
        self.out = os.path.normpath(out) if out else None
        tools = os.path.join(self.root, '.tools')
        self.tools = tools
        self.toolsreal = os.path.realpath(tools)
        self.home = os.path.normpath(os.path.expanduser('~'))

    def canon(self, p):
        """the path as the checkout names it (.tools is often a link to a
        shared copy: a program that resolved it gives the real path)"""
        if self.toolsreal != self.tools and (p == self.toolsreal or p.startswith(self.toolsreal + '/')):
            p = self.tools + p[len(self.toolsreal):]
        return p

    def entry(self, p, kind):
        """(type, path) of a dependency, or None to leave it out"""
        p = self.canon(p)
        if '/__pycache__/' in p or '/.git/' in p or p.endswith('/.git'):
            return None
        refcache = os.path.join(self.root, 'build', 'refcache')
        if p.startswith(refcache + '/'):
            return None
        if self.out and (p == self.out or p.startswith(self.out + '/')):
            return ('o', p) if kind == 'r' else None
        if p.startswith(self.tools + '/ref/'):
            parts = p[len(self.tools) + 5:].split('/')
            if parts and parts[0]:
                return ('t', os.path.join(self.tools, 'ref', parts[0]))
            return None
        if p.startswith(self.root + '/'):
            if kind == 'a':
                return ('a', p)
            if p.startswith(self.tools + '/'):
                return ('s', p)
            return ('f', p)
        if p.startswith(self.home + '/'):
            rel = p[len(self.home) + 1:]
            if rel.startswith('.') and not re.match(r'\.(dosbox|config/dosbox)', rel):
                return None
            return ('a', p) if kind == 'a' else ('s', p)
        return None

    def name(self, p):
        if self.out and (p == self.out or p.startswith(self.out + '/')):
            return '@OUT@' + p[len(self.out):]
        if p == self.root or p.startswith(self.root + '/'):
            return '@ROOT@' + p[len(self.root):]
        return p

    def path(self, n):
        if n.startswith('@ROOT@'):
            return self.root + n[6:]
        if n.startswith('@OUT@'):
            return (self.out or '') + n[5:]
        return n


def state(kind, p):
    """the dependency's current value, or None when it cannot be what a
    list says (missing, unreadable, or present where it must be missing)"""
    try:
        if kind == 'a':
            return '' if not os.path.lexists(p) else None
        if kind == 't':
            return treehash(p) if os.path.isdir(p) else None
        if not os.path.isfile(p):
            return None
        if kind == 's':
            st = os.stat(p)
            return '%d %.0f' % (st.st_size, st.st_mtime)
        return sha(p)
    except OSError:
        return None


def record(trace, root, out, stamp, *ignore):
    """TRACE: strace's log, or a directory of its -ff logs"""
    P = Paths(root, out)
    t0 = os.stat(stamp).st_mtime
    seen = {}
    skip = set(os.path.normpath(os.path.abspath(i)) for i in ignore)
    if os.path.isdir(trace):
        logs = [os.path.join(trace, n) for n in sorted(os.listdir(trace))]
    else:
        logs = [trace]
    for p, kind in (c for t in logs for c in calls(t)):
        e = None if p in skip else P.entry(p, kind)
        if e is None:
            continue
        k, q = e
        if (k, q) in seen:
            continue
        # a file found once is a dependency even if looked for again later
        if k == 'a' and any((x, q) in seen for x in 'fso'):
            continue
        if k in 'fso' and ('a', q) in seen:
            del seen[('a', q)]
        seen[(k, q)] = 1
    lines = []
    for k, q in seen:
        if k == 'a':
            # made by the run itself (a lock, an output): not a dependency
            if os.path.lexists(q):
                continue
            lines.append('a %s' % P.name(q))
            continue
        if k in 'fso':
            try:
                # a directory, or made by the run: written then, or copied
                # then (cp -a keeps the original's time, not its change
                # time: the scratch drive's copies of the reference
                # install's files read as older than the run)
                st = os.stat(q)
                if not os.path.isfile(q) or max(st.st_mtime, st.st_ctime) >= t0:
                    continue
            except OSError:
                continue
        v = state('f' if k == 'o' else k, q)
        if v is None:
            continue
        lines.append('%s %s %s' % (k, P.name(q), v))
    lines.sort()
    sys.stdout.write(''.join(l + '\n' for l in lines))


def check(deps, root, out):
    P = Paths(root, out)
    memo = {}
    with open(deps) as f:
        for ln in f:
            ln = ln.rstrip('\n')
            if not ln:
                continue
            k, rest = ln.split(' ', 1)
            # (from the right: a path may have blanks in it)
            if k == 'a':
                n, want = rest, ''
            elif k == 's':
                n, sz, mt = rest.rsplit(' ', 2)
                want = sz + ' ' + mt
            else:
                n, want = rest.rsplit(' ', 1)
            p = P.path(n)
            # (o: what the case made for the run, made again before it)
            kk = 'f' if k == 'o' else k
            if (kk, p) not in memo:
                memo[(kk, p)] = state(kk, p)
            if memo[(kk, p)] != want:
                print('changed: %s %s' % (k, n))
                return 1
            continue
    return 0


def main():
    a = sys.argv[1:]
    if len(a) >= 5 and a[0] == 'record':
        record(*a[1:])
        return 0
    if len(a) == 4 and a[0] == 'check':
        return check(a[1], a[2], a[3])
    sys.stderr.write(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main())
