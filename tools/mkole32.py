#!/usr/bin/env python3
"""mkole32.py - w16's OLE32 (win32s/ole32/; ARCHITECTURE.md 12.23a): the
interface proxies' code from win32s/ole32/ifaces.spec.

  usage: tools/mkole32.py ifaces.spec funcs.spec gen_if.c gen_fn.c

funcs.spec, line by line: NAME RET MODULE.NAME16 ARG...: the Win32
function NAME calling 16-bit OLE 2's MODULE.NAME16, the arguments as an
interface method's (RET W: a BOOL; z: an argument passed as 0).

The spec, line by line:
  iface NAME [BASE] IID     an interface (BASE's methods first; IUnknown's
                            QueryInterface, AddRef, Release are implied)
  METHOD RET ARG...         its next method
RET: H (HRESULT), U (ULONG), D (another DWORD), V (void), W (a 16-bit
int: BOOL, UINT; sign-extended), Y (a 16-bit handle: zero-extended), X
(not crossed: E_NOTIMPL both ways).
ARG kinds (the 16-bit side's words in brackets):
  l      a DWORD or LONG [2]
  w      a 16-bit UINT, WORD, BOOL, CLIPFORMAT, unsigned [1]; i signed;
         h a handle (HWND, HDC, HMENU, HOLEMENU...)
  q      LARGE_INTEGER or ULARGE_INTEGER by value [4]
  G      a GUID's address (REFIID, CLSID *, in or out: the same bytes) [2]
  s      LPCOLESTR in (Unicode / ANSI) [2]
  so     LPOLESTR * out, allocated by the callee's task allocator [2]
  I:X    interface X in [2];  O:X  X ** out [2]
  Q:N    void ** out, the interface named by GUID argument N [2]
  p4     DWORD * (or LONG *, ULONG *, SIZEL...) in or out [2]
  p2     UINT * out: a WORD in 16 bits [2]
  pq     ULARGE_INTEGER * [2];  bN  N bytes of the same layout [2]
  bi:N   a buffer of argument N's bytes (in or out) [2]
  r      const RECT * in;  ro  RECT * out;  rio  both [2]
  m      MSG * in [2]
  stat   STATSTG * out;  fmt  const FORMATETC * in;  fmto  FORMATETC *
         out;  med  STGMEDIUM * out;  medi:F  STGMEDIUM * in, F the
         fRelease argument;  oifi  OLEINPLACEFRAMEINFO * in/out [2]
  aunk:X:N:F, astr:N:F, astat:N:F, afmt:N:F, adata:N:F, averb:N:F
         an enumerator's array of N elements out, F the count fetched [2]
  fn     a callback (passed as 0) [2]
  snb    SNB (a list of strings) in;  giid:N  argument N's IIDs [2]
  medh   STGMEDIUM * the caller's, filled (GetDataHere);  medr  STGMEDIUM *
         in, the callee's to read only (OnDataChange) [2]
  pal    const LOGPALETTE *;  td  const DVTARGETDEVICE * [2]
  sz     SIZE by value: two LONGs in Win32, two ints in 16 bits [2]
"""
import sys

WORDS = {'l': 2, 'w': 1, 'i': 1, 'h': 1, 'q': 4, 'sz': 2}


def words(k):
    return WORDS.get(k.split(':')[0], 2)


def guid(s):
    s = s.strip('{}')
    p = s.split('-')
    b = bytes.fromhex(p[0])[::-1] + bytes.fromhex(p[1])[::-1] + bytes.fromhex(p[2])[::-1] + \
        bytes.fromhex(p[3]) + bytes.fromhex(p[4])
    assert len(b) == 16, s
    return ', '.join('0x%02X' % x for x in b)


STRUCT16 = {'stat': ('STATSTG16_SIZE', 72), 'afmt': ('FORMATETC16_SIZE', 20),
            'astat': ('STATSTG16_SIZE', 72), 'adata': ('STATDATA16_SIZE', 32),
            'averb': ('OLEVERB16_SIZE', 16)}


def gen32(ifn, idx, m, ret, args, func=None):
    """the P32 method: Win32 arguments -> the 16-bit object's method (or,
    with func (MODULE, NAME16), the Win32 function NAME -> 16-bit OLE 2's)"""
    params, decl, early, pre, post = ([] if func else ['void *th']), [], [], [], []
    names = {}
    for k, a in enumerate(args):
        kind = a.split(':')
        names_k = 'a%d' % k
        if kind[0] == 'q':
            params += ['u32 a%d_lo' % k, 'u32 a%d_hi' % k]
        elif kind[0] == 'sz':
            params += ['u32 a%d_cx' % k, 'u32 a%d_cy' % k]
        else:
            params.append('u32 a%d' % k)
        names[k] = names_k
    argn = lambda n: 'a%d' % int(n)
    if ret == 'X':
        body = ['    (void)th;'] + ['    (void)a%d;' % k if args[k].split(':')[0] not in ('q', 'sz')
                                    else '    (void)a%d_%s; (void)a%d_%s;' % (
                                        (k, 'lo', k, 'hi') if args[k][0] == 'q' else (k, 'cx', k, 'cy'))
                                    for k in range(len(args))]
        return 'static u32 __stdcall %s_%s_32(%s)\n{\n%s\n    return E_NOTIMPL;\n}\n' % (
            ifn, m, ', '.join(params), '\n'.join(body))
    marks = []
    for k, a in enumerate(args):
        kind = a.split(':')
        t, x = kind[0], 'a%d' % k
        marks.append(len(pre))
        if t == 'l':
            pre.append('    t32_d(&c, %s);' % x)
        elif t in ('w', 'i', 'h'):
            pre.append('    t32_w(&c, %s);' % x)
        elif t == 'q':
            pre.append('    t32_d(&c, %s_hi);' % x)
            pre.append('    t32_d(&c, %s_lo);' % x)
        elif t in ('G', 'p4', 'pq') or (t[0] == 'b' and t[1:].isdigit()) or t == 'bi':
            n = {'G': '16', 'p4': '4', 'pq': '8'}.get(t, t[1:] if t != 'bi' else
                                                      '(%s ? %s : 1)' % (argn(kind[1]), argn(kind[1])))
            decl.append('    u32 p%d = %s ? t32_ptr((const void *)%s, %s) : 0;' % (k, x, x, n))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
        elif t == 's':
            decl.append('    char *s%d = w2a((const wchar *)%s);' % (k, x))
            decl.append('    u32 p%d = s%d ? t32_ptr(s%d, t32_slen(s%d) + 1) : 0;' % (k, k, k, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    t32_mfree(s%d);' % k)
        elif t == 'so':
            decl.append('    u32 v%d = 0, p%d = %s ? t32_ptr(&v%d, 4) : 0;' % (k, k, x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    if (%s)\n        *(wchar **)%s = s32_from16(v%d);' % (x, x, k))
        elif t == 'I':
            decl.append('    void *t%d;' % k)
            decl.append('    u32 p%d = in16((void *)%s, &if_%s, &t%d);' % (k, x, kind[1], k))
            early.append('    if (%s && !p%d)\n        return E_INVALIDARG;   /* (no object) */' % (x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    in16_done(t%d);' % k)
        elif t in ('O', 'Q'):
            d = '&if_%s' % kind[1] if t == 'O' else 'd%d' % k
            if t == 'Q':
                decl.append('    const IFDESC *d%d = if_by_iid((const void *)%s);' % (k, argn(kind[1])))
                early.append('    if (!d%d) {\n        if (%s)\n            *(void **)%s = 0;\n'
                             '        return %s ? E_NOINTERFACE : E_INVALIDARG;\n    }' % (k, x, x, argn(kind[1])))
            decl.append('    u32 v%d = 0, p%d = %s ? t32_ptr(&v%d, 4) : 0;' % (k, k, x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    if (%s)\n        *(void **)%s = (r & 0x80000000u) ? 0 : p32_get(v%d, %s);'
                        % (x, x, k, d))
        elif t == 'p2':
            decl.append('    u16 v%d = 0;' % k)
            decl.append('    u32 p%d = %s ? t32_ptr(&v%d, 2) : 0;' % (k, x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    if (%s)\n        *(u32 *)%s = v%d;' % (x, x, k))
        elif t in ('r', 'ro', 'rio'):
            decl.append('    RECT16 r%d;' % k)
            decl.append('    u32 p%d = %s ? t32_ptr(&r%d, 8) : 0;' % (k, x, k))
            if t != 'ro':
                pre.append('    if (%s)\n        t32_rect_in(&r%d, %s);' % (x, k, x))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            if t != 'r':
                post.append('    if (%s)\n        t32_rect_out(%s, &r%d);' % (x, x, k))
        elif t == 'm':
            decl.append('    MSG16 m%d;' % k)
            decl.append('    u32 p%d = %s ? t32_ptr(&m%d, sizeof m%d) : 0;' % (k, x, k, k))
            pre.append('    if (%s)\n        t32_msg_in(&m%d, %s);' % (x, k, x))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
        elif t in ('stat', 'fmto', 'med'):
            size, fn = {'stat': ('72', 'STATSTG_to32'), 'fmto': ('20', 'FORMATETC_out32'),
                        'med': ('12', 'STGMEDIUM_out32')}[t]
            decl.append('    u8 b%d[%s];' % (k, size))
            decl.append('    u32 p%d = %s ? t32_ptr(b%d, %s) : 0;' % (k, x, k, size))
            pre.append('    t32_zero(b%d, sizeof b%d);' % (k, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    if (%s && !(r & 0x80000000u))\n        %s((void *)%s, b%d);' % (x, fn, x, k))
        elif t == 'fmt':
            decl.append('    u8 b%d[20];' % k)
            decl.append('    void *t%d = 0;' % k)
            decl.append('    u32 p%d = %s ? t32_ptr(b%d, 18) : 0;' % (k, x, k))
            pre.append('    if (%s)\n        FORMATETC_in16(b%d, (const void *)%s, &t%d);' % (x, k, x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    struct_done(t%d);' % k)
        elif t == 'medi':
            decl.append('    u8 b%d[12];' % k)
            decl.append('    void *t%d = 0;' % k)
            decl.append('    u32 p%d = %s ? t32_ptr(b%d, 12) : 0;' % (k, x, k))
            pre.append('    if (%s)\n        STGMEDIUM_in16(b%d, (const void *)%s, 0, &t%d);' % (x, k, x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    medium_after16(t%d, !(r & 0x80000000u) && %s, (void *)%s);'
                        % (k, argn(kind[1]), x))
        elif t == 'oifi':
            decl.append('    u8 b%d[10];' % k)
            decl.append('    u32 p%d = %s ? t32_ptr(b%d, 10) : 0;' % (k, x, k))
            pre.append('    if (%s)\n        OIFI_to16(b%d, (const void *)%s);' % (x, k, x))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    if (%s)\n        OIFI_to32((void *)%s, b%d);' % (x, x, k))
        elif t in ('aunk', 'astr', 'astat', 'afmt', 'adata', 'averb'):
            if t == 'aunk':
                d, n, f = '&if_%s' % kind[1], argn(kind[2]), argn(kind[3])
            else:
                d, n, f = '0', argn(kind[1]), argn(kind[2])
            size16 = {'aunk': '4', 'astr': '4', 'astat': 'STATSTG16_SIZE', 'afmt': 'FORMATETC16_SIZE',
                      'adata': 'STATDATA16_SIZE', 'averb': 'OLEVERB16_SIZE'}[t]
            decl.append('    u8 *b%d = %s && %s ? (u8 *)t32_alloc(%s * %s) : 0;' % (k, x, n, n, size16))
            decl.append('    u32 p%d = b%d ? t32_ptr(b%d, %s * %s) : 0;' % (k, k, k, n, size16))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            post.append('    if (b%d) {\n        array_to32("%s", (void *)%s, b%d, '
                        '%s ? *(u32 *)%s : (r == 0 ? %s : 0), %s);\n        t32_mfree(b%d);\n    }'
                        % (k, t, x, k, f, f, n, d, k))
        elif t in ('pal', 'td', 'giid'):
            n = {'pal': '4u + 4u * ((const u16 *)%s)[1]' % x, 'td': '*(const u32 *)%s' % x,
                 'giid': '(%s ? %s * 16u : 1u)' % (argn(kind[1]), argn(kind[1])) if t == 'giid' else ''}[t]
            decl.append('    u32 p%d = %s ? t32_ptr((const void *)%s, %s) : 0;' % (k, x, x, n))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
        elif t == 'snb':
            decl.append('    void *t%d = 0;' % k)
            decl.append('    u32 p%d = snb16((const void *)%s, &t%d);' % (k, x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    struct_done(t%d);' % k)
        elif t in ('medh', 'medr'):
            decl.append('    u8 b%d[12];' % k)
            decl.append('    void *t%d = 0;' % k)
            decl.append('    u32 p%d = %s ? t32_ptr(b%d, 12) : 0;' % (k, x, k))
            pre.append('    if (%s)\n        STGMEDIUM_in16(b%d, (const void *)%s, 0, &t%d);' % (x, k, x, k))
            pre.append('    t32_d(&c, p%d);' % k)
            post.append('    t32_free(p%d);' % k)
            if t == 'medh':
                post.append('    if (%s && !(r & 0x80000000u))\n        STGMEDIUM_back32((void *)%s, b%d);'
                            % (x, x, k))
            post.append('    medium_after16(t%d, 0, (void *)%s);' % (k, x))
        elif t == 'sz':
            pre.append('    t32_w(&c, a%d_cy);' % k)
            pre.append('    t32_w(&c, a%d_cx);' % k)
        elif t in ('fn', 'z'):
            pre.append('    (void)%s;' % x)
            pre.append('    t32_d(&c, 0);')
        else:
            sys.exit('%s::%s: bad argument %s' % (ifn, m, a))
    if func:
        # an outer function: 16-bit OLE 2 there (else CO_E_DLLNOTFOUND)
        # before anything is converted
        pnames = [x.split()[-1] for x in params]
        fail = {'H': '0x800401F8u'}.get(ret, '0')
        outer = ['static u32 f_%s;' % m,
                 'static u32 __stdcall %s_i(%s);' % (m, ', '.join(params) or 'void'),
                 'u32 __stdcall %s(%s)' % (m, ', '.join(params) or 'void'), '{',
                 '    if (!ole16("%s", "%s", &f_%s))' % (func[0], func[1], m)]
        if pnames:
            outer += ['    {'] + ['        (void)%s;' % x for x in pnames] + ['        return %s;' % fail, '    }']
        else:
            outer += ['        return %s;' % fail]
        outer += ['    return %s_i(%s);' % (m, ', '.join(pnames)), '}', '']
        o = outer + ['static u32 __stdcall %s_i(%s)' % (m, ', '.join(params) or 'void'), '{']
        o.append('    u32 r;')
    else:
        o = ['static u32 __stdcall %s_%s_32(%s)' % (ifn, m, ', '.join(params)), '{']
        o.append('    u32 i16 = P32_I16(th), r;')
    o.append('    T16ARGS c;')
    o += decl
    o += early
    o.append('    c.n = 0;')
    if func:
        o += pre
        o.append('    r = t32_call(f_%s, &c);' % m)
        if ret == 'H':
            o.append('    r = hr32(r);')
    else:
        # a method: cdecl, the last argument pushed first, this last
        marks.append(len(pre))
        for k in range(len(args) - 1, -1, -1):
            o += pre[marks[k]:marks[k + 1]]
        o.append('    t32_d(&c, i16);')
        o.append('    r = call16m(i16, %d, &c);' % idx)
        if ret == 'H':
            o.append('    r = hr32(r);')
    o += post
    o.append({'H': '    return r;', 'U': '    return r;', 'D': '    return r;',
              'V': '    (void)r;\n    return 0;', 'W': '    return (u32)(s32)(s16)r;',
              'Y': '    return r & 0xFFFFu;'}[ret])
    o.append('}')
    return '\n'.join(o) + '\n'


def gen16(ifn, idx, m, ret, args):
    """the P16 handler: the 16-bit caller's words -> the Win32 object's method"""
    nw = 2 + sum(words(a) for a in args)
    params = ['u32 w%d' % i for i in range(nw)]
    if ret == 'X':
        return ('static u32 __stdcall %s_%s_16(%s)\n{\n%s\n    return 0x80000001u;  /* (E_NOTIMPL, 16-bit) */\n}\n'
                % (ifn, m, ', '.join(params), '\n'.join('    (void)w%d;' % i for i in range(nw))), nw)
    decl, early, pre, post, call = [], [], [], [], []
    # cdecl: the caller pushed the last argument first, this last; the
    # stub hands over the words in push order
    wi = 0
    pos = {}
    for k in range(len(args) - 1, -1, -1):
        pos[k] = wi
        wi += words(args[k])
    tw = wi
    far = lambda k: '((w%d << 16) | w%d)' % (pos[k], pos[k] + 1)
    flat = lambda k: 't32_flat%s' % far(k)
    for k, a in enumerate(args):
        kind = a.split(':')
        t = kind[0]
        w = pos[k]
        if t == 'l':
            call.append(far(k))
        elif t in ('w', 'h'):
            call.append('w%d' % w)
        elif t == 'i':
            call.append('(u32)(s32)(s16)w%d' % w)
        elif t == 'q':
            call.append('((w%d << 16) | w%d)' % (w + 2, w + 3))
            call.append('((w%d << 16) | w%d)' % (w, w + 1))
        elif t in ('G', 'p4', 'pq', 'bi') or (t[0] == 'b' and t[1:].isdigit()):
            call.append(flat(k))
        elif t == 's':
            decl.append('    wchar *s%d = a2w((const char *)%s);' % (k, flat(k)))
            call.append('(u32)s%d' % k)
            post.append('    t32_mfree(s%d);' % k)
        elif t == 'so':
            decl.append('    wchar *v%d = 0;' % k)
            decl.append('    u32 *o%d = (u32 *)%s;' % (k, flat(k)))
            call.append('o%d ? (u32)&v%d : 0' % (k, k))
            post.append('    if (o%d) {\n        *o%d = s16_from32(v%d);\n        CoTaskMemFree(v%d);\n    }'
                        % (k, k, k, k))
        elif t == 'I':
            decl.append('    void *t%d;' % k)
            decl.append('    void *v%d = in32(%s, &if_%s, &t%d);' % (k, far(k), kind[1], k))
            call.append('(u32)v%d' % k)
            post.append('    in32_done(t%d);' % k)
        elif t in ('O', 'Q'):
            d = '&if_%s' % kind[1] if t == 'O' else 'd%d' % k
            decl.append('    void *v%d = 0;' % k)
            decl.append('    u32 *o%d = (u32 *)%s;' % (k, flat(k)))
            if t == 'Q':
                decl.append('    const IFDESC *d%d = if_by_iid((const void *)%s);' % (k, flat(int(kind[1]))))
                early.append('    if (!d%d) {\n        if (o%d)\n            *o%d = 0;\n'
                             '        return hr16(E_NOINTERFACE);\n    }' % (k, k, k))
            call.append('o%d ? (u32)&v%d : 0' % (k, k))
            post.append('    if (o%d)\n        *o%d = (r & 0x80000000u) ? 0 : out16(v%d, %s);' % (k, k, k, d))
        elif t == 'p2':
            decl.append('    u32 v%d = 0;' % k)
            decl.append('    u16 *o%d = (u16 *)%s;' % (k, flat(k)))
            call.append('o%d ? (u32)&v%d : 0' % (k, k))
            post.append('    if (o%d)\n        *o%d = (u16)v%d;' % (k, k, k))
        elif t in ('r', 'ro', 'rio'):
            decl.append('    s16 *q%d = (s16 *)%s;' % (k, flat(k)))
            decl.append('    s32 v%d[4];' % k)
            if t != 'ro':
                pre.append('    if (q%d) {\n        v%d[0] = q%d[0]; v%d[1] = q%d[1]; v%d[2] = q%d[2]; '
                           'v%d[3] = q%d[3];\n    }' % ((k,) * 9))
            call.append('q%d ? (u32)v%d : 0' % (k, k))
            if t != 'r':
                post.append('    if (q%d) {\n        q%d[0] = (s16)v%d[0]; q%d[1] = (s16)v%d[1]; '
                            'q%d[2] = (s16)v%d[2]; q%d[3] = (s16)v%d[3];\n    }' % ((k,) * 9))
        elif t == 'm':
            decl.append('    u32 q%d = %s, v%d[7];' % (k, far(k), k))
            pre.append('    if (q%d)\n        t32_msg_out((u32)v%d, (const MSG16 *)t32_flat(q%d));'
                       % (k, k, k))
            call.append('q%d ? (u32)v%d : 0' % (k, k))
        elif t in ('stat', 'fmto', 'med'):
            fn = {'stat': 'STATSTG_to16', 'fmto': 'FORMATETC_out16', 'med': 'STGMEDIUM_out16'}[t]
            decl.append('    u8 b%d[72];' % k)
            decl.append('    void *q%d = (void *)%s;' % (k, flat(k)))
            pre.append('    t32_zero(b%d, sizeof b%d);' % (k, k))
            call.append('q%d ? (u32)b%d : 0' % (k, k))
            post.append('    if (q%d && !(r & 0x80000000u))\n        %s(q%d, b%d);' % (k, fn, k, k))
        elif t == 'fmt':
            decl.append('    u8 b%d[20];' % k)
            decl.append('    void *t%d = 0, *q%d = (void *)%s;' % (k, k, flat(k)))
            pre.append('    if (q%d)\n        FORMATETC_in32(b%d, q%d, &t%d);' % (k, k, k, k))
            call.append('q%d ? (u32)b%d : 0' % (k, k))
            post.append('    struct_done(t%d);' % k)
        elif t == 'medi':
            decl.append('    u8 b%d[12];' % k)
            decl.append('    void *t%d = 0, *q%d = (void *)%s;' % (k, k, flat(k)))
            pre.append('    if (q%d)\n        STGMEDIUM_in32(b%d, q%d, 0, &t%d);' % (k, k, k, k))
            call.append('q%d ? (u32)b%d : 0' % (k, k))
            fr = args[int(kind[1])]
            frv = 'w%d' % pos[int(kind[1])] if words(fr) == 1 else far(int(kind[1]))
            post.append('    medium_after32(t%d, !(r & 0x80000000u) && %s, q%d);' % (k, frv, k))
        elif t == 'oifi':
            decl.append('    u8 b%d[20];' % k)
            decl.append('    void *q%d = (void *)%s;' % (k, flat(k)))
            pre.append('    if (q%d)\n        OIFI_to32(b%d, q%d);' % (k, k, k))
            call.append('q%d ? (u32)b%d : 0' % (k, k))
            post.append('    if (q%d)\n        OIFI_to16(q%d, b%d);' % (k, k, k))
        elif t in ('aunk', 'astr', 'astat', 'afmt', 'adata', 'averb'):
            if t == 'aunk':
                d, n, f = '&if_%s' % kind[1], int(kind[2]), int(kind[3])
            else:
                d, n, f = '0', int(kind[1]), int(kind[2])
            nv = far(n) if words(args[n]) == 2 else 'w%d' % pos[n]
            size32 = {'aunk': '4', 'astr': '4', 'astat': '72', 'afmt': '20', 'adata': '32', 'averb': '16'}[t]
            decl.append('    void *q%d = (void *)%s;' % (k, flat(k)))
            decl.append('    u32 n%d = %s;' % (k, nv))
            decl.append('    u8 *b%d = q%d && n%d ? (u8 *)t32_alloc(n%d * %s) : 0;' % (k, k, k, k, size32))
            decl.append('    u32 f%d = 0;' % k)
            call.append('(u32)b%d' % k)
            post.append('    if (b%d) {\n        f%d = (%s) ? *(u32 *)t32_flat%s : (r == 0 ? n%d : 0);\n'
                        '        array_to16("%s", q%d, b%d, f%d, %s);\n        t32_mfree(b%d);\n    }'
                        % (k, k, far(f), far(f), k, t, k, k, k, d, k))
        elif t in ('pal', 'td', 'giid'):
            call.append(flat(k))
        elif t == 'snb':
            decl.append('    void *t%d = 0;' % k)
            decl.append('    void *v%d = snb32(%s, &t%d);' % (k, far(k), k))
            call.append('(u32)v%d' % k)
            post.append('    struct_done(t%d);' % k)
        elif t in ('medh', 'medr'):
            decl.append('    u8 b%d[12];' % k)
            decl.append('    void *t%d = 0, *q%d = (void *)%s;' % (k, k, flat(k)))
            pre.append('    if (q%d)\n        STGMEDIUM_in32(b%d, q%d, 0, &t%d);' % (k, k, k, k))
            call.append('q%d ? (u32)b%d : 0' % (k, k))
            if t == 'medh':
                post.append('    if (q%d && !(r & 0x80000000u))\n        STGMEDIUM_back16(q%d, b%d);' % (k, k, k))
            post.append('    medium_after32(t%d, 0, q%d);' % (k, k))
        elif t == 'sz':
            call.append('(u32)(s32)(s16)w%d' % (w + 1))
            call.append('(u32)(s32)(s16)w%d' % w)
        elif t == 'fn':
            call.append('0')
        else:
            sys.exit('%s::%s: bad argument %s' % (ifn, m, a))
    o = ['static u32 __stdcall %s_%s_16(%s)' % (ifn, m, ', '.join(params)), '{']
    o.append('    void *o = p16_this(w%d, w%d);' % (tw, tw + 1))
    o.append('    u32 r;')
    o += decl
    o += [ '    (void)w%d;' % i for i in range(nw) ]
    o += early
    o += pre
    sig = ', '.join(['void *'] + ['u32'] * len(call))
    o.append('    r = ((u32 (__stdcall *)(%s))((u32 *)*(u32 *)o)[%d])(%s);'
             % (sig, idx, ', '.join(['o'] + call)))
    o += post
    o.append({'H': '    return hr16(r);', 'U': '    return r;', 'D': '    return r;',
              'V': '    (void)r;\n    return 0;', 'W': '    return r & 0xFFFFu;',
              'Y': '    return r & 0xFFFFu;'}[ret])
    o.append('}')
    return '\n'.join(o) + '\n', nw


def main():
    spec, fspec, outc, outf = sys.argv[1:5]
    ifaces, order = {}, []
    cur = None
    for ln, line in enumerate(open(spec), 1):
        line = line.split('#', 1)[0].strip()
        if not line:
            continue
        f = line.split()
        if f[0] == 'iface':
            name = f[1]
            base, iid = (f[2], f[3]) if len(f) == 4 else (None, f[2])
            meths = list(ifaces[base]['meths']) if base else []
            cur = ifaces[name] = {'iid': iid, 'meths': meths}
            order.append(name)
        else:
            if cur is None:
                sys.exit('%s:%d: a method before an interface' % (spec, ln))
            cur['meths'].append((f[0], f[1], f[2:]))
    out = ['/* generated by tools/mkole32.py from %s: do not edit */' % spec,
           '#include "ole32i.h"', '']
    out += ['extern IFDESC if_%s;' % n for n in order]
    out.append('')
    for n in order:
        it = ifaces[n]
        vt, h16, w16 = ['(FP)p32_QueryInterface', '(FP)p32_AddRef', '(FP)p32_Release'], \
            ['(FP)p16_QueryInterface', '(FP)p16_AddRef', '(FP)p16_Release'], ['6', '2', '2']
        for i, (m, ret, args) in enumerate(it['meths']):
            idx = 3 + i
            out.append(gen32(n, idx, m, ret, args))
            code, nw = gen16(n, idx, m, ret, args)
            out.append(code)
            vt.append('(FP)%s_%s_32' % (n, m))
            h16.append('(FP)%s_%s_16' % (n, m))
            w16.append(str(nw))
        nm = len(vt)
        out.append('static const FP vt_%s[%d] = {\n    %s\n};' % (n, nm, ',\n    '.join(vt)))
        out.append('static const FP h16_%s[%d] = {\n    %s\n};' % (n, nm, ',\n    '.join(h16)))
        out.append('static const u8 w16_%s[%d] = { %s };' % (n, nm, ', '.join(w16)))
        out.append('IFDESC if_%s = { "%s", { %s }, %d, vt_%s, h16_%s, w16_%s, 0 };\n'
                   % (n, n, guid(it['iid']), nm, n, n, n))
    out.append('IFDESC *const ole_ifaces[] = {\n    %s\n};' % ',\n    '.join('&if_%s' % n for n in order))
    out.append('const u32 ole_nifaces = %d;' % len(order))
    open(outc, 'w').write('\n'.join(out) + '\n')
    out = ['/* generated by tools/mkole32.py from %s: do not edit */' % fspec,
           '#include "ole32i.h"', '']
    out += ['extern IFDESC if_%s;' % n for n in order]
    out.append('')
    for ln, line in enumerate(open(fspec), 1):
        line = line.split('#', 1)[0].strip()
        if not line:
            continue
        f = line.split()
        mod, n16 = f[2].split('.', 1)
        out.append(gen32(None, 0, f[0], f[1], f[3:], (mod, n16)))
    open(outf, 'w').write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
