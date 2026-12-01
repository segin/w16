#!/usr/bin/env python3
"""cases.py - the boot-test cases a change can affect (TESTING.md, "Running
only the cases a change touches").

  tools/cases.py [--why] PATH...          the cases for these changed paths
  tools/cases.py [--why] --changed BASE [HEAD]
                                          the cases for `git diff BASE..HEAD`
                                          (HEAD: default the work tree,
                                          uncommitted changes included)
  tools/cases.py --check                  validate tests/boottest.paths (make
                                          test): exit 1 when a line names no
                                          case or a source directory has no
                                          line; unmapped cases are a warning

Prints the case names, in tests/boottest.sh's order, on one line (nothing
when no case is affected). --why prints, for each changed path, the cases
it picked and why, to standard error.

How a changed path picks cases:
  - tests/boottest.paths's lines whose PATH matches it (case names, globs of
    them, "=FILE": the cases whose commands name FILE, "*", "-");
  - a file under tests/ or tools/: the cases whose commands name it, or name
    a script that names it (scripts are followed to any depth); a probe's
    source (tests/apps/tk56.c, tests/vxd/vxc.asm) the cases that name its
    build output (TK56.EXE, VXC.386);
  - tests/boottest.sh itself: the cases whose code the change touches
    (their branch of runcase, caseparts or partsummary, or a function only
    they call); a change to its shared code picks every case, one to its
    header comments none;
  - anything else (a path no line maps and no case names): every case.
A case no line of the map picks ("unmapped", e.g. one just added by another
branch) is picked for every change and named on standard error, so that
it is never skipped until it has a line.
"""
import fnmatch
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOOTTEST = 'tests/boottest.sh'
MAP = 'tests/boottest.paths'
PATHTOK = re.compile(r'((?:tests|tools|build)/[A-Za-z0-9_.@*/+-]+)')
ASSIGN = re.compile(r'\b([A-Za-z_][A-Za-z0-9_]*)=["\']?\$\{?root\}?/([^\s"\';)|&]+)')
VARREF = re.compile(r'\$\{?([A-Za-z_][A-Za-z0-9_]*)\}?')
EXE = re.compile(r'\b([A-Za-z0-9_]{1,8})\.(EXE|COM|DLL|DRV|386|MOD|TSK|CPL|SCR|FON|2GR|3GR)\b', re.I)
SCRIPT_EXT = ('.sh', '.py')


def read(rel):
    try:
        with open(os.path.join(ROOT, rel), errors='replace') as f:
            return f.read()
    except OSError:
        return ''


# the job pool's and the reference cache's functions: every case's, not
# any one's (a change to them is a change to shared code)
HARNESS = {'runcase', 'refrun', 'refkey', 'refkey2', 'refok', 'refkeep', 'codeof', 'retried',
           'partdone', 'partsummary', 'caseparts', 'flush', 'running', 'quarantined'}


class BootTest:
    """tests/boottest.sh taken apart: the default cases, each case's code
    (with the functions it calls), and which lines belong to which case"""

    def __init__(self, text):
        self.lines = text.split('\n')
        m = re.search(r'^cases=\$\{\*:-([^}]*)\}', text, re.M)
        self.cases = m.group(1).split() if m else []
        self.funcs = {}         # name -> (first line, last line), 0-based
        self.branches = []      # (first, last, [labels], function)
        self.header_end = 0
        L = self.lines
        for i, ln in enumerate(L):
            if ln.startswith('set -eu'):
                self.header_end = i
                break
        i = 0
        while i < len(L):
            m = re.match(r'^([a-z_][a-z0-9_]*)\(\)\s*\{', L[i])
            if m:
                j = i
                if not L[i].rstrip().endswith('}'):
                    j = i + 1
                    while j < len(L) and not L[j].startswith('}'):
                        j += 1
                self.funcs[m.group(1)] = (i, j)
                i = j + 1
                continue
            i += 1
        # case branches: "    a|b)" at four spaces inside a function, up
        # to the next such label or the function's esac
        for fn, (a, b) in self.funcs.items():
            cur = None
            for k in range(a + 1, b + 1):
                ln = L[k]
                m = re.match(r'^    ([a-z0-9|*]+)\)', ln)
                if m and not ln.startswith('     '):
                    if cur:
                        self.branches.append((cur[0], k - 1, cur[1], fn))
                    labels = [x for x in m.group(1).split('|') if x != '*']
                    cur = (k, labels) if labels else None
                elif re.match(r'^    esac', ln):
                    if cur:
                        self.branches.append((cur[0], k - 1, cur[1], fn))
                    cur = None
            if cur:
                self.branches.append((cur[0], b, cur[1], fn))
        # variables set at the top level (user=$root/build/dos/USER.EXE):
        # a case's own assignments come from its code (case_assign)
        inside = set()
        for a, b in self.funcs.values():
            inside.update(range(a, b + 1))
        self.assign = assignments('\n'.join(l for i, l in enumerate(L) if i not in inside))

    def parts(self):
        """case -> the part names its caseparts branch lists by name
        ($1@NAME, for v in A B C)"""
        out = {}
        for a, b, labels, fn in self.branches:
            if fn != 'caseparts':
                continue
            t = self.text(a, b)
            names = set(re.findall(r'\$1@([A-Za-z0-9_+-]+)', t))
            for m in re.finditer(r'\bfor v in ([^;$]*);', t):
                names |= set(m.group(1).split())
            for c in labels:
                out.setdefault(c, set()).update(names)
        return out

    def text(self, a, b):
        return '\n'.join(self.lines[a:b + 1])

    def case_code(self, case):
        """the case's branches and the functions they call, transitively"""
        parts = [self.text(a, b) for a, b, labels, _ in self.branches if case in labels]
        seen = set()
        todo = list(parts)
        while todo:
            t = todo.pop()
            for name in re.findall(r'\b([a-z_][a-z0-9_]*)\b', t):
                if name in self.funcs and name not in seen and name not in HARNESS:
                    seen.add(name)
                    a, b = self.funcs[name]
                    ft = self.text(a, b)
                    parts.append(ft)
                    todo.append(ft)
        return '\n'.join(parts), seen

    def owners(self, lineno):
        """the cases a line of the file belongs to: [] for the header,
        None for shared code (every case)"""
        if lineno <= self.header_end:
            return []
        for a, b, labels, _ in self.branches:
            if a <= lineno <= b:
                return labels
        for name, (a, b) in self.funcs.items():
            if a <= lineno <= b:
                users = [c for c in self.cases if name in self.case_funcs(c)]
                return users if users and len(users) < len(self.cases) else None
        return None

    def case_funcs(self, case):
        if not hasattr(self, '_cf'):
            self._cf = {}
        if case not in self._cf:
            self._cf[case] = self.case_code(case)[1]
        return self._cf[case]


# directories too general to stand for what is in them: a path under one
# of these is named only by its own name
GENERIC = {'build', 'build/dos', 'build/w16', 'build/win386', 'build/fonts', 'tests', 'tests/scripts',
           'tests/scripts/input', 'tests/apps', 'tools', 'tests/dos', 'tests/vxd', 'tests/gdi', 'tests/user'}


def code_only(text):
    """the text without its comment lines (which name scripts they do not
    run)"""
    return '\n'.join(l for l in text.split('\n') if not l.lstrip().startswith('#'))


def assignments(text):
    out = {}
    for m in ASSIGN.finditer(text):
        out.setdefault(m.group(1), set()).add(m.group(2))
    return out


def tokens(text, assign):
    """the repository paths a piece of shell or Python names"""
    text = code_only(text)
    out = set(PATHTOK.findall(text))
    for v in VARREF.findall(text):
        for p in assign.get(v, ()):
            out.add(p)
    for m in EXE.finditer(text):
        out.add('@' + m.group(1).upper() + '.' + m.group(2).upper())
    return {t.rstrip('.') for t in out}


def script_refs(rel, cache):
    """the paths a script names, its siblings ($here/x.sh, import x) too"""
    if rel in cache:
        return cache[rel]
    cache[rel] = set()
    text = code_only(read(rel))
    d = os.path.dirname(rel)
    refs = tokens(text, assignments(text))
    # a sibling through a variable or $0's directory ("$t/thscen.sh",
    # "$(dirname "$0")/x.sh"): any such name that is a file beside it
    for m in re.finditer(r'(?:\$\{?[A-Za-z_][A-Za-z0-9_]*\}?|dirname "?\$0"?\)"?)/([A-Za-z0-9_.-]+\.(?:sh|py|txt))', text):
        sib = os.path.join(d, m.group(1))
        if os.path.isfile(os.path.join(ROOT, sib)):
            refs.add(sib)
    if rel.endswith('.py'):
        for m in re.finditer(r'^\s*(?:from|import)\s+([A-Za-z0-9_]+)', text, re.M):
            sib = os.path.join(d, m.group(1) + '.py')
            if os.path.isfile(os.path.join(ROOT, sib)):
                refs.add(sib)
    cache[rel] = refs
    return refs


def closure(start, cache):
    out, todo = set(), list(start)
    while todo:
        t = todo.pop()
        if t in out:
            continue
        out.add(t)
        if t.endswith(SCRIPT_EXT) and '*' not in t and t != BOOTTEST and os.path.isfile(os.path.join(ROOT, t)):
            todo.extend(script_refs(t, cache))
    return out


class Picker:
    def __init__(self):
        self.bt = BootTest(read(BOOTTEST))
        self.cases = self.bt.cases
        cache = {}
        self.uses, self.texts = {}, {}
        for c in self.cases:
            code, _ = self.bt.case_code(c)
            assign = dict(self.bt.assign)
            assign.update(assignments(code))
            self.uses[c] = closure(tokens(code, assign), cache)
            self.texts[c] = code_only(code) + '\n'.join(
                code_only(read(t)) for t in sorted(self.uses[c])
                if t.endswith(SCRIPT_EXT) and t not in (BOOTTEST, 'tests/dropin.sh', 'tests/inputrun.sh'))
        self.partnames = self.bt.parts()
        self.rules = []
        for n, ln in enumerate(read(MAP).split('\n'), 1):
            ln = ln.split('#', 1)[0].strip() if not ln.lstrip().startswith('#') else ''
            if not ln:
                continue
            f = ln.split()
            self.rules.append((f[0], f[1:], n))

    # -- matching
    @staticmethod
    def pathmatch(pat, path):
        if pat.endswith('/'):
            return path.startswith(pat)
        if '/' not in pat:
            return fnmatch.fnmatchcase(os.path.basename(path), pat)
        rx = '^' + re.escape(pat).replace(r'\*\*', '.*').replace(r'\*', '[^/]*').replace(r'\?', '[^/]') + '$'
        return re.match(rx, path) is not None

    def expand(self, pats):
        """case names for map patterns; '*' -> None (every case)"""
        out = set()
        for p in pats:
            if p == '*':
                return None
            if p == '-':
                continue
            if p.startswith('='):
                out |= self.naming(p[1:])
                continue
            out |= {c for c in self.cases if fnmatch.fnmatchcase(c, p)}
        return out

    def naming(self, path):
        """the cases whose commands name PATH (or a directory above it, or
        a glob matching it)"""
        out = set()
        for c, toks in self.uses.items():
            for t in toks:
                if t.startswith('@'):
                    continue
                t = t.rstrip('/')
                if t == path or (t not in GENERIC and path.startswith(t + '/')) or \
                   ('*' in t and fnmatch.fnmatchcase(path, t)):
                    out.add(c)
                    break
        return out

    def probe_outputs(self, path):
        """a probe's source (tests/apps/tk56.c) -> the cases naming
        TK56.EXE and the like"""
        stem = os.path.splitext(os.path.basename(path))[0].upper()
        out = set()
        if len(stem) > 8:
            return out
        for c, toks in self.uses.items():
            if any(t.startswith('@' + stem + '.') for t in toks):
                out.add(c)
        return out

    def pick_path(self, path, why):
        """(cases or None for every case) for one changed path"""
        hit, cases = False, set()
        for pat, pats, n in self.rules:
            if self.pathmatch(pat, path):
                hit = True
                e = self.expand(pats)
                if e is None:
                    why.append('%s: every case (%s line %d)' % (path, MAP, n))
                    return None
                if e:
                    why.append('%s: %s (%s line %d)' % (path, ' '.join(sorted(e)), MAP, n))
                cases |= e
        if path.startswith(('tests/', 'tools/')):
            n = self.naming(path)
            if path.startswith('tests/'):
                n |= self.probe_outputs(path)
                # a script or input named after a case or one of its
                # parts (tests/scripts/input/kbtype.txt: kbd@kbtype)
                stem = os.path.splitext(os.path.basename(path))[0].lower()
                n |= {c for c in self.cases if c == stem or stem in self.partnames.get(c, ())}
            if not n and path.startswith('tests/'):
                # named only in part (pm$x.txt): its name as a word in the
                # code of a case or of a script it runs
                stem = os.path.splitext(os.path.basename(path))[0]
                if len(stem) >= 3:
                    rx = re.compile(r'(?<![A-Za-z0-9_])' + re.escape(stem) + r'(?![A-Za-z0-9_])')
                    n = {c for c in self.cases if rx.search(self.texts[c])}
            if n:
                why.append('%s: %s (named by their commands)' % (path, ' '.join(sorted(n))))
                return cases | n
            if hit:
                return cases
            if path.startswith('tests/'):
                why.append('%s: no case (no case of the boot test uses it)' % path)
                return cases
        if not hit:
            why.append('%s: every case (no line of %s maps it)' % (path, MAP))
            return None
        return cases

    def pick_boottest(self, base, head, why):
        """tests/boottest.sh's changed lines -> their cases"""
        args = ['git', '-C', ROOT, 'diff', '-U0', base] + ([head] if head else []) + ['--', BOOTTEST]
        diff = subprocess.run(args, capture_output=True, text=True).stdout
        if head:
            cur = subprocess.run(['git', '-C', ROOT, 'show', '%s:%s' % (head, BOOTTEST)],
                                 capture_output=True, text=True).stdout
            bt = BootTest(cur)
        else:
            bt = self.bt
        old = BootTest(subprocess.run(['git', '-C', ROOT, 'show', '%s:%s' % (base, BOOTTEST)],
                                      capture_output=True, text=True).stdout)
        out = set()
        for m in re.finditer(r'^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@', diff, re.M):
            start, cnt = int(m.group(1)), int(m.group(2) if m.group(2) is not None else 1)
            lines = range(start - 1, start - 1 + max(cnt, 1))
            for ln in lines:
                ln = min(ln, len(bt.lines) - 1)
                if bt.lines[ln].startswith('cases=${*:-'):
                    # the default list: the cases added to it
                    out |= set(bt.cases) - set(old.cases)
                    continue
                o = bt.owners(ln)
                if o is None:
                    why.append('%s line %d: every case (shared code)' % (BOOTTEST, ln + 1))
                    return None
                out |= {c for c in o if c in self.cases}
        new = set(bt.cases) - set(self.cases) if bt is not self.bt else set()
        out |= new
        why.append('%s: %s (the code changed)' % (BOOTTEST, ' '.join(sorted(out)) or 'no case'))
        return out

    def pick_makefile(self, path, base, head, why):
        """a Makefile's changed lines -> the paths they name, as if those
        had changed; a line naming none (flags, variables): every case"""
        args = ['git', '-C', ROOT, 'diff', '-U0', base] + ([head] if head else []) + ['--', path]
        diff = subprocess.run(args, capture_output=True, text=True).stdout
        names = set()
        for ln in diff.split('\n'):
            if not ln.startswith(('+', '-')) or ln.startswith(('+++', '---')):
                continue
            body = ln[1:].strip()
            if not body or body.startswith('#'):
                continue
            toks = re.findall(r'(?<![A-Za-z0-9_])((?:[a-z0-9_]+/)+[A-Za-z0-9_.-]+)', body)
            toks = [t for t in toks if not t.startswith(('build/', '$('))]
            if not toks:
                why.append('%s: every case (a changed line names no source: %s)' % (path, body[:60]))
                return None
            names.update(toks)
        out = set()
        for n in sorted(names):
            r = self.pick_path(n, why)
            if r is None:
                return None
            out |= r
        return out

    def unmapped(self):
        """cases no line of the map picks"""
        got = set()
        for pat, pats, _ in self.rules:
            e = self.expand(pats)
            if e is not None:
                got |= e
        return [c for c in self.cases if c not in got]

    def pick(self, paths, base=None, head=None, why=None):
        why = why if why is not None else []
        out = set()
        for p in paths:
            if p == BOOTTEST and base:
                r = self.pick_boottest(base, head, why)
            elif os.path.basename(p) == 'Makefile' and base:
                r = self.pick_makefile(p, base, head, why)
            else:
                r = self.pick_path(p, why)
            if r is None:
                return list(self.cases)
            out |= r
        if out or paths:
            um = [c for c in self.unmapped() if c not in out]
            if um:
                why.append('unmapped (picked for every change until %s maps them): %s' % (MAP, ' '.join(um)))
                out |= set(um)
        return [c for c in self.cases if c in out]

    # -- validation
    def check(self):
        bad = 0
        um = self.unmapped()
        if um:
            # (not an error: a case another branch has just added; until it
            # has a line, every change picks it)
            print('warning: unmapped cases (no line of %s picks them, so every change does): %s'
                  % (MAP, ' '.join(um)))
        for pat, pats, n in self.rules:
            for p in pats:
                if p in ('*', '-'):
                    continue
                if p.startswith('='):
                    if not self.naming(p[1:]):
                        print('%s line %d: no case names %s' % (MAP, n, p[1:]))
                        bad += 1
                elif not any(fnmatch.fnmatchcase(c, p) for c in self.cases) and '*' not in p:
                    print('%s line %d: no case %s' % (MAP, n, p))
                    bad += 1
        files = subprocess.run(['git', '-C', ROOT, 'ls-files'], capture_output=True, text=True).stdout.split()
        if not files:
            # (a copy without git, as tools/remote-test.sh's run directory)
            for d, sub, fs in os.walk(ROOT):
                sub[:] = [s for s in sub if not s.startswith('.') and not (d == ROOT and s == 'build')]
                files += [os.path.relpath(os.path.join(d, f), ROOT) for f in fs]
        dirs = sorted({os.path.dirname(f) + '/' for f in files
                       if not f.startswith(('tests/', 'tools/')) and '/' in f})
        for d in dirs:
            probe = d + 'x.c'
            if not any(self.pathmatch(pat, probe) or self.pathmatch(pat, d) or pat.startswith(d)
                       for pat, _, _ in self.rules):
                print('no line of %s for %s (a change there runs every case)' % (MAP, d))
                bad += 1
        labels = {l for _, _, ls, fn in self.bt.branches if fn == 'runcase' for l in ls}
        extra = sorted(labels - set(self.cases))
        if extra:
            print('note: cases of runcase not in the default list (never picked): %s' % ' '.join(extra))
        print('%s: %d cases, %d lines; %s' % (MAP, len(self.cases), len(self.rules),
                                             'ok' if not bad else '%d problem(s)' % bad))
        return 1 if bad else 0


def changed(base, head):
    if head:
        args = ['git', '-C', ROOT, 'diff', '--name-only', '%s..%s' % (base, head)]
    else:
        args = ['git', '-C', ROOT, 'diff', '--name-only', base]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stderr)
        sys.exit(2)
    paths = r.stdout.split()
    if not head:
        # untracked files too (a new probe, a new script)
        u = subprocess.run(['git', '-C', ROOT, 'ls-files', '--others', '--exclude-standard'],
                           capture_output=True, text=True).stdout.split()
        # only those in a directory the repository already has: a scratch
        # directory of the user's (capture/, say) is not part of the build
        tops = {f.split('/', 1)[0] for f in subprocess.run(
            ['git', '-C', ROOT, 'ls-files'], capture_output=True, text=True).stdout.split() if '/' in f}
        paths += [f for f in u if '/' in f and f.split('/', 1)[0] in tops]
    return sorted(set(paths))


def main():
    a = sys.argv[1:]
    why = '--why' in a
    a = [x for x in a if x != '--why']
    if a[:1] == ['--check']:
        return Picker().check()
    base = head = None
    if a[:1] == ['--changed']:
        if len(a) not in (2, 3):
            sys.stderr.write(__doc__)
            return 2
        base = a[1]
        head = a[2] if len(a) == 3 else None
        paths = changed(base, head)
    elif a and not a[0].startswith('-'):
        paths = a
    else:
        sys.stderr.write(__doc__)
        return 2
    P = Picker()
    w = []
    picked = P.pick(paths, base, head, w)
    if why:
        for x in w:
            sys.stderr.write(x + '\n')
        sys.stderr.write('%d of %d cases\n' % (len(picked), len(P.cases)))
    print(' '.join(picked))
    return 0


if __name__ == '__main__':
    sys.exit(main())
