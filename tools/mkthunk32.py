#!/usr/bin/env python3
"""mkthunk32.py - the generated part of a w16 Win32s thunk DLL (USER32,
GDI32; ARCHITECTURE.md 12.23a): from a spec, a C file of 32-bit functions
that convert their arguments and call a 16-bit procedure (win32s/common/
thunk32.c), stubs as Win32s's own are, and the wlink export lines.

Spec lines (# to the end of a line is a comment):
  module NAME              the 16-bit module of the lines that follow
  NAME RET [MOD.]NAME16 ARG...   a thunk
  local NAME               written by hand (its export line only)
  local57 NAME             written by hand as NAME__; NAME generated around
                           it: 0 or -1 back sets the last error 57h
  stub NAME                Win32s's own stub: last error 78h, result 0
  stubr NAME               one that returns its error (the registry's): 78h
  fail R E NAME            a function Win32s fails: result R, last error E
                           (hex; E - for none), as observed on 3.1

RET: w the 16-bit result zero-extended, i sign-extended, l DX:AX,
  t TRUE (void in 16 bits), v 0 (void). A "z" after the letter: a
  first argument 0 fails at once (0, 57h: Win32s's MoveWindow and the
  like, FindExecutableA). A 0 result (w, i, l; and -1 for
  i) sets the last error 57h, as Win32s's do; w0, i0, l0 set none.
ARG (each takes one Win32 argument unless said):
  w   a word (handles, UINT, int)
  l   a dword
  s   a string (an integer name, HIWORD 0, as it is)
  bK  K bytes at the pointer, the same layout (a 16:16 pointer over them)
  b@N the same, the size Win32 argument N's (0-based); b@N*K N's times K
  r   RECT, in and out (RECT16)       R  RECT, in
  p   POINT or SIZE, in and out       P  POINT by value (two Win32 args)
  a@N POINTs, in and out, N's count   A@N ints, in (shorts), N's count
  n   an int, out (16-bit int, sign-extended)
  m   MSG, in (MSG16)
  D   DEVMODE (dmSize + dmDriverExtra bytes)
  I   the instance (no Win32 argument)   J  the instance (one ignored)

The argument bytes of each export (the _Name@N decoration) come from
OpenWatcom's import library; a thunk's arguments must add up to them, and
every 16-bit name must be in docs/exports/MODULE.txt. Each export goes at
Win32s's ordinal for it when docs/exports32/DLLNAME.txt has one
(tools/exports32.py: programs import OLEAUT32 and others by ordinal).

usage: tools/mkthunk32.py SPEC DLLNAME OUT.c OUT.lnk   (WATCOM)
"""
import os
import re
import subprocess
import sys
import tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def lib_bytes(dll):
    wat = os.environ.get('WATCOM', '/opt/watcom')
    with tempfile.TemporaryDirectory() as d:
        lst = os.path.join(d, 'l.lst')
        env = dict(os.environ, WATCOM=wat,
                   PATH=os.path.join(wat, 'binl64') + ':' + os.environ['PATH'])
        subprocess.run(['wlib', '-q', '-l=' + lst,
                        os.path.join(wat, 'lib386', 'nt', dll.lower() + '.lib')],
                       env=env, check=True, stdout=subprocess.DEVNULL)
        out = {}
        for line in open(lst, encoding='latin-1'):
            m = re.match(r'_([A-Za-z_][A-Za-z0-9_]*)@(\d+)\.', line)
            if m:
                out[m.group(1)] = int(m.group(2))
    return out


def exports16(mod):
    p = os.path.join(root, 'docs', 'exports', mod.upper() + '.txt')
    names = set()
    for line in open(p, encoding='latin-1'):
        f = line.split()
        if len(f) >= 5 and f[0].isdigit() and f[1] == 'yes':
            names.add(f[4])
    return names


def consumed(arg):
    return 2 if arg == 'P' else 0 if arg == 'I' else 1


def gen_thunk(name, ret, mod, n16, args, nbytes, quiet=False, nz=False):
    nw = nbytes // 4
    params = ', '.join('u32 a%d' % i for i in range(nw)) or 'void'
    o = ['%su32 __stdcall %s%s(%s)' % ('static ' if nz else '', name, '_z' if nz else '', params), '{']
    o.append('    static u32 f;')
    o.append('    T16ARGS c;')
    o.append('    u32 ret;')
    decl, pre, post = [], [], []
    i = 0
    for k, a in enumerate(args):
        if a == 'w':
            pre.append('    t32_w(&c, a%d);' % i)
        elif a == 'l':
            pre.append('    t32_d(&c, a%d);' % i)
        elif a == 'I':
            pre.append('    t32_w(&c, t32_inst16());')
        elif a == 'J':
            pre.append('    (void)a%d;' % i)
            pre.append('    t32_w(&c, t32_inst16());')
        elif a == 's':
            decl.append('    u32 s%d = t32_str((const char *)a%d);' % (k, i))
            pre.append('    t32_d(&c, s%d);' % k)
            post.append('    t32_unstr(s%d, (const char *)a%d);' % (k, i))
        elif a.startswith('b'):
            m = re.match(r'^b(?:(\d+)|@(\d+)(?:\*(\d+))?)$', a)
            if not m:
                sys.exit('%s: bad argument %s' % (name, a))
            if m.group(1):
                size = m.group(1)
            else:
                size = 'a%s' % m.group(2)
                if m.group(3):
                    size = '(%s * %s)' % (size, m.group(3))
            decl.append('    u32 p%d = a%d ? t32_ptr((const void *)a%d, %s) : 0;' % (k, i, i, size))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
        elif a in ('r', 'R'):
            decl.append('    RECT16 r%d; u32 p%d = 0;' % (k, k))
            pre.append('    if (a%d) { t32_rect_in(&r%d, a%d); p%d = t32_ptr(&r%d, 8); }'
                       % (i, k, i, k, k))
            pre.append('    t32_d(&c, p%d);' % k)
            if a == 'r':
                post.append('    if (a%d) { t32_rect_out(a%d, &r%d); t32_free(p%d); }' % (i, i, k, k))
            else:
                post.append('    t32_free(p%d);' % k)
        elif a == 'p':
            decl.append('    POINT16 q%d; u32 p%d = 0;' % (k, k))
            pre.append('    if (a%d) { t32_pt_in(&q%d, a%d); p%d = t32_ptr(&q%d, 4); }'
                       % (i, k, i, k, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    if (a%d) { t32_pt_out(a%d, &q%d); t32_free(p%d); }' % (i, i, k, k))
        elif a == 'P':
            pre.append('    t32_d(&c, ((a%d & 0xFFFFu) << 16) | (a%d & 0xFFFFu));' % (i + 1, i))
        elif a == 'n':
            decl.append('    s16 n%d = 0; u32 p%d = 0;' % (k, k))
            pre.append('    if (a%d) { n%d = (s16)*(s32 *)a%d; p%d = t32_ptr(&n%d, 2); }'
                       % (i, k, i, k, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    if (a%d) { *(s32 *)a%d = n%d; t32_free(p%d); }' % (i, i, k, k))
        elif a == 'm':
            decl.append('    MSG16 m%d; u32 p%d = 0;' % (k, k))
            pre.append('    if (a%d) { t32_msg_in(&m%d, a%d); p%d = t32_ptr(&m%d, sizeof m%d); }'
                       % (i, k, i, k, k, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
        elif a == 'D':
            decl.append('    u32 p%d = a%d ? t32_ptr((const void *)a%d, '
                        '(u32)((u16 *)a%d)[18] + ((u16 *)a%d)[19]) : 0;' % (k, i, i, i, i))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
        elif re.match(r'^[aA]@\d+$', a):
            cnt = 'a%s' % a[2:]
            if a[0] == 'a':
                decl.append('    POINT16 *v%d = 0; u32 p%d = 0, j%d;' % (k, k, k))
                pre.append('    if (a%d && %s) { v%d = (POINT16 *)t32_alloc(%s * 4);'
                           ' for (j%d = 0; j%d < %s; j%d++) t32_pt_in(&v%d[j%d], a%d + j%d * 8);'
                           ' p%d = t32_ptr(v%d, %s * 4); }'
                           % (i, cnt, k, cnt, k, k, cnt, k, k, k, i, k, k, k, cnt))
                post.append('    if (v%d) { for (j%d = 0; j%d < %s; j%d++) t32_pt_out(a%d + j%d * 8, &v%d[j%d]);'
                            ' t32_free(p%d); t32_mfree(v%d); }'
                            % (k, k, k, cnt, k, i, k, k, k, k, k))
            else:
                decl.append('    s16 *v%d = 0; u32 p%d = 0, j%d;' % (k, k, k))
                pre.append('    if (a%d && %s) { v%d = (s16 *)t32_alloc(%s * 2);'
                           ' for (j%d = 0; j%d < %s; j%d++) v%d[j%d] = (s16)((s32 *)a%d)[j%d];'
                           ' p%d = t32_ptr(v%d, %s * 2); }'
                           % (i, cnt, k, cnt, k, k, cnt, k, k, k, i, k, k, k, cnt))
                post.append('    if (v%d) { t32_free(p%d); t32_mfree(v%d); }' % (k, k, k))
            pre.append('    t32_d(&c, p%d);' % k)
        else:
            sys.exit('%s: bad argument %s' % (name, a))
        i += 0 if a == 'I' else 2 if a == 'P' else 1
    if i != nw:
        sys.exit('%s: %d Win32 arguments in the spec, %d in the import library' % (name, i, nw))
    o += decl
    o.append('    if (!f)')
    o.append('        f = t32_proc("%s", "%s");' % (mod, n16))
    o.append('    c.n = 0;')
    o += pre
    o.append('    ret = t32_call(f, &c);')
    o += post
    # Win32s's thunks fail with ERROR_INVALID_PARAMETER (57h) when the
    # 16-bit function does (W32ALL on 3.1: 0, and -1 for int results); a
    # result written with "0" after it (w0, i0, l0) sets none
    if ret in 'wil' and not quiet:
        z = {'w': 'ret & 0xFFFFu', 'i': '(s16)ret', 'l': 'ret'}[ret]
        extra = {'w': '', 'i': ' || (s16)ret == -1',
                 'l': ' || ret == 0xFFFFFFFFu || ret == 0x80000000u'}[ret]   # (CLR_INVALID)
        o.append('    if (!(%s)%s)' % (z, extra))
        o.append('        SetLastError(0x57);')
    o.append({'w': '    return ret & 0xFFFFu;',
              'i': '    return (u32)(s32)(s16)ret;',
              'l': '    return ret;',
              't': '    (void)ret;\n    return 1;',
              'v': '    (void)ret;\n    return 0;'}[ret])
    o.append('}')
    if nz:                              # checked before any argument is copied
        o += ['', 'u32 __stdcall %s(%s)' % (name, params), '{',
              '    if (!a0) {', '        SetLastError(0x57);', '        return 0;', '    }',
              '    return %s_z(%s);' % (name, ', '.join('a%d' % k for k in range(nw)) or ''), '}']
    return '\n'.join(o) + '\n'


def ordinals32(dll):
    """@brief Win32s's ordinals for a DLL's exports.
    @param dll the DLL's name (OLEAUT32)
    @return {name: ordinal} from docs/exports32/DLL.txt, {} without it"""
    p = os.path.join(root, 'docs', 'exports32', dll.upper() + '.txt')
    out = {}
    if os.path.exists(p):
        for line in open(p):
            line = line.split('#', 1)[0].split()
            if len(line) == 2:
                out[line[1]] = int(line[0])
    return out


def main():
    spec, dll, outc, outlnk = sys.argv[1:5]
    nb = lib_bytes(dll)
    mod = None
    known = {}
    c = ['/* generated by tools/mkthunk32.py from %s: do not edit */' % os.path.relpath(spec, root),
         '#include "thunk32.h"', '',
         'void __stdcall SetLastError(u32);', '']
    exports = []
    for ln, line in enumerate(open(spec), 1):
        line = line.split('#', 1)[0].split()
        if not line:
            continue
        where = '%s:%d' % (spec, ln)
        if line[0] == 'module':
            mod = line[1]
            continue
        if line[0] == 'fail':
            fres, ferr, line = line[1], line[2], ['fail', line[3]]
        name = line[1] if line[0] in ('local', 'local57', 'stub', 'stubr', 'fail') else line[0]
        if name not in nb:
            sys.exit('%s: %s is not in %s.lib' % (where, name, dll))
        if name in [e for e in exports]:
            sys.exit('%s: %s twice' % (where, name))
        exports.append(name)
        if line[0] == 'local':
            continue
        if line[0] == 'local57':
            nw = nb[name] // 4
            params = ', '.join('u32 a%d' % i for i in range(nw)) or 'void'
            args = ', '.join('a%d' % i for i in range(nw))
            c.append('u32 __stdcall %s__(%s);' % (name, params))
            c.append('u32 __stdcall %s(%s)' % (name, params))
            c.append('{')
            c.append('    u32 r = %s__(%s);' % (name, args))
            c.append('    if (!r || r == 0xFFFFFFFFu)')
            c.append('        SetLastError(0x57);')
            c.append('    return r;')
            c.append('}')
            c.append('')
            continue
        if line[0] == 'stubr':
            nw = nb[name] // 4
            c.append('u32 __stdcall %s(%s)' % (name, ', '.join('u32 a%d' % i for i in range(nw)) or 'void'))
            c.append('{')
            for i in range(nw):
                c.append('    (void)a%d;' % i)
            c.append('    return 0x78;                 /* ERROR_CALL_NOT_IMPLEMENTED, as its result */')
            c.append('}')
            c.append('')
            continue
        if line[0] == 'fail':
            nw = nb[name] // 4
            c.append('u32 __stdcall %s(%s)' % (name, ', '.join('u32 a%d' % i for i in range(nw)) or 'void'))
            c.append('{')
            for i in range(nw):
                c.append('    (void)a%d;' % i)
            if ferr != '-':
                c.append('    SetLastError(0x%XU);' % int(ferr, 16))
            c.append('    return 0x%XU;' % (int(fres, 16) & 0xFFFFFFFF if not fres.startswith('-')
                                           else (-int(fres[1:], 16)) & 0xFFFFFFFF))
            c.append('}')
            c.append('')
            continue
        if line[0] == 'stub':
            nw = nb[name] // 4
            c.append('u32 __stdcall %s(%s)' % (name, ', '.join('u32 a%d' % i for i in range(nw)) or 'void'))
            c.append('{')
            for i in range(nw):
                c.append('    (void)a%d;' % i)
            c.append('    SetLastError(0x78);          /* ERROR_CALL_NOT_IMPLEMENTED */')
            c.append('    return 0;')
            c.append('}')
            c.append('')
            continue
        ret, target, args = line[1], line[2], line[3:]
        m16 = mod
        if '.' in target:
            m16, target = target.split('.', 1)
        if m16 not in known:
            known[m16] = exports16(m16)
        if target not in known[m16]:
            sys.exit('%s: %s.%s is not exported by Windows 3.1' % (where, m16, target))
        quiet = '0' in ret[1:]
        nz = 'z' in ret[1:]
        if len(ret) > 1 + quiet + nz:
            sys.exit('%s: bad result %s' % (where, ret))
        ret = ret[0]
        if ret not in 'wiltv':
            sys.exit('%s: bad result %s' % (where, ret))
        c.append(gen_thunk(name, ret, m16, target, args, nb[name], quiet, nz))
    open(outc, 'w').write('\n'.join(c))
    ords = ordinals32(dll)
    with open(outlnk, 'w') as f:
        f.write('# generated by tools/mkthunk32.py: do not edit\n')
        for e in exports:
            f.write("export %s%s='_%s@%d'\n" % (e, '.%d' % ords[e] if e in ords else '', e, nb[e]))


if __name__ == '__main__':
    main()
