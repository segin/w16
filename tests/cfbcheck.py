#!/usr/bin/env python3
"""cfbcheck - a compound file checked against [MS-CFB], by a reader that has
nothing in common with w16's (ole/storage): every sector used once and told of
rightly, chains as long as their streams, the directory's trees in order, red
and black. Prints a line a file; exit code: how many are wrong.
  usage: cfbcheck.py [-l] FILE...    -l: loose, colours not checked"""
import struct, sys
def check(d, loose):
    bad = []; h = d[:512]; N = 0xFFFFFFFF; E = 0xFFFFFFFE
    nf, ds, sig, cut, ms, nm, dfs, nd = struct.unpack('<8I', h[0x2c:0x4c]); fs = list(struct.unpack('<109I', h[0x4c:]))
    if h[:8] != bytes.fromhex('d0cf11e0a1b11ae1') or struct.unpack('<5H', h[0x18:0x22]) != (0x3b, 3, 0xfffe, 9, 6): bad.append('header')
    if len(d) % 512: bad.append('size')
    ns = len(d) // 512 - 1; sec = lambda n: d[512 + n * 512:1024 + n * 512]; use = {}
    def take(n, who):
        if n >= ns: bad.append('%s: sector %x outside' % (who, n)); return False
        if n in use: bad.append('%s: sector %x is %s too' % (who, n, use[n])); return False
        use[n] = who; return True
    dif = []; s = dfs
    while s < 0xFFFFFFFA and take(s, 'dif'): q = struct.unpack('<128I', sec(s)); fs += q[:127]; dif.append(s); s = q[127]
    if len(dif) != nd: bad.append('dif count')
    if any(x == N for x in fs[:nf]) or any(x != N for x in fs[nf:]): bad.append('fat list')
    fs = fs[:nf]; fat = []
    for f in fs: take(f, 'fat') and fat.extend(struct.unpack('<128I', sec(f)))
    if any(fat[f] != 0xFFFFFFFD for f in fs) or any(fat[f] != 0xFFFFFFFC for f in dif): bad.append('fat marks')
    def chain(s, who, table=fat, tk=take):
        r = []
        while s < 0xFFFFFFFA and tk(s, who): r.append(s); s = table[s] if s < len(table) else 0
        if s != E: bad.append('%s ends with %x' % (who, s))
        return r
    dd = b''.join(sec(x) for x in chain(ds, 'dir')); md = [x for s in chain(ms, 'minifat') for x in struct.unpack('<128I', sec(s))]
    if len(md) != nm * 128: bad.append('minifat count')
    ent = lambda i: dd[i * 128:i * 128 + 128]; rs, rz = struct.unpack('<II', ent(0)[116:124]); rc = chain(rs, 'root') if rz else []
    if len(rc) != (rz + 511) // 512 or rz % 64: bad.append('root size %d, %d sectors' % (rz, len(rc)))
    mu = {}
    def mtake(n, who):
        if n * 64 >= rz or n in mu: bad.append('%s: piece %x' % (who, n)); return False
        mu[n] = who; return True
    seen = {0}; count = 0
    def name(e): return e[:struct.unpack('<H', e[64:66])[0] - 2]
    def key(e): n = name(e); return len(n), bytes(c - 32 if 97 <= c <= 122 else c for c in n)
    def tree(i, lo, hi, red):
        nonlocal count
        if i == N: return 1
        if i in seen or i * 128 >= len(dd): bad.append('entry %d' % i); return 1
        seen.add(i); count += 1; e = ent(i); t, col, l, r, c = struct.unpack('<BBIII', e[66:80]); k = key(e); st, sz = struct.unpack('<II', e[116:124])
        if (lo and k <= lo) or (hi and k >= hi): bad.append('order at %r' % name(e))
        if t == 2:
            n = len(chain(st, 'stream %d' % i) if sz >= 4096 else chain(st, 'small %d' % i, md, mtake)) if sz else 0
            if n != ((sz + 511) // 512 if sz >= 4096 else (sz + 63) // 64): bad.append('length of %r' % name(e))
            if c != N: bad.append('child of a stream')
        elif t == 1: top(c)
        else: bad.append('type')
        if not loose and red and col == 0: bad.append('two reds')
        a = tree(l, lo, k, col == 0); b = tree(r, k, hi, col == 0)
        if not loose and a != b: bad.append('black heights')
        return a + (col == 1)
    def top(c): tree(c, None, None, True) if c != N else 0
    top(struct.unpack('<I', ent(0)[76:80])[0])
    for i in range(len(dd) // 128):
        if (ent(i)[66] != 0) != (i in seen): bad.append('entry %d lost' % i)
    for i, v in enumerate(fat):
        if (v != N) != (i in use): bad.append('sector %x %s' % (i, 'lost' if v != N else 'free and used'))
    for i, v in enumerate(md):
        if (v != N) != (i in mu): bad.append('piece %x' % i)
    return bad, count
sys.setrecursionlimit(20000); a = sys.argv[1:]; loose = '-l' in a; fails = 0
for f in [x for x in a if x != '-l']:
    b, n = check(open(f, 'rb').read(), loose)
    print('%s %s: %d elements%s' % ('FAIL' if b else 'ok  ', f.split('/')[-1], n, ''.join('; ' + x for x in b[:6]))); fails += bool(b)
sys.exit(fails)
