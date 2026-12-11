/*
 * version.c - w16's VERSION.DLL for its own Win32s. A 16-bit file's
 * version information comes from Windows 3.1's VER.DLL; a Win32 file's
 * (its PE resource RT_VERSION, 16) is read here, since VER.DLL knows NE
 * files only. VerQueryValueA reads both forms: the 16-bit one (ANSI keys
 * and values) through VER.DLL, the Win32 one (WCHAR keys and values) by
 * its own walk; a Win32 block's string values are given as ANSI copies
 * made in the second half of the caller's buffer, for which
 * GetFileVersionInfoSizeA asks twice the resource's size (UNVERIFIED
 * Win32s's own layout; the values are the same).
 */
#include "thunk32.h"

u32 __stdcall CreateFileA(const char *, u32, u32, void *, u32, u32, u32);
u32 __stdcall ReadFile(u32, void *, u32, u32 *, void *);
u32 __stdcall SetFilePointer(u32, s32, s32 *, u32);
u32 __stdcall CloseHandle(u32);
void __stdcall SetLastError(u32);

static u32 ver(const char *name, u32 *cache)
{
    return t32_procc("VER", name, cache);
}

/* ---- a Win32 file's version resource ---- */

static int rd(u32 h, u32 off, void *buf, u32 n)
{
    u32 got = 0;
    return SetFilePointer(h, (s32)off, 0, 0) == off && ReadFile(h, buf, n, &got, 0) && got == n;
}

/* the resource's file offset and size (0: none or not a PE file) */
static u32 pe_version(u32 h, u32 *size)
{
    u32 pe, nsec, optsz, rsrc_rva, i, root, sec_va = 0, sec_raw = 0, sec_sz = 0, off;
    u16 w[2];
    u8 nt[0xF8], sh[40];
    if (!rd(h, 0, w, 2) || w[0] != 0x5A4D || !rd(h, 0x3C, &pe, 4) || !rd(h, pe, nt, sizeof nt) ||
        *(u32 *)nt != 0x4550 || *(u16 *)(nt + 0x18) != 0x10B)
        return 0;
    nsec = *(u16 *)(nt + 6);
    optsz = *(u16 *)(nt + 0x14);
    if (*(u32 *)(nt + 0x74) <= 2)       /* NumberOfRvaAndSizes */
        return 0;
    rsrc_rva = *(u32 *)(nt + 0x88);     /* DataDirectory[2] */
    if (!rsrc_rva)
        return 0;
    for (i = 0; i < nsec; i++) {
        if (!rd(h, pe + 0x18 + optsz + i * 40, sh, 40))
            return 0;
        if (rsrc_rva >= *(u32 *)(sh + 12) &&
            rsrc_rva < *(u32 *)(sh + 12) + (*(u32 *)(sh + 8) ? *(u32 *)(sh + 8) : *(u32 *)(sh + 16))) {
            sec_va = *(u32 *)(sh + 12);
            sec_raw = *(u32 *)(sh + 20);
            sec_sz = *(u32 *)(sh + 16);
            break;
        }
    }
    if (i == nsec)
        return 0;
    root = sec_raw + (rsrc_rva - sec_va);
    /* type 16, then its first name, then its first language */
    off = root;
    {
        u32 level, want = 16;
        for (level = 0; level < 3; level++) {
            u16 cnt[2];
            u32 e[2], k, found = 0;
            if (!rd(h, off + 12, cnt, 4))
                return 0;
            for (k = 0; k < (u32)cnt[0] + cnt[1]; k++) {
                if (!rd(h, off + 16 + k * 8, e, 8))
                    return 0;
                if (level > 0 || (!(e[0] & 0x80000000u) && e[0] == want)) {
                    found = 1;
                    break;
                }
            }
            if (!found)
                return 0;
            if (level < 2) {
                if (!(e[1] & 0x80000000u))
                    return 0;
                off = root + (e[1] & 0x7FFFFFFFu);
            } else {
                u32 d[2];
                if ((e[1] & 0x80000000u) || !rd(h, root + e[1], d, 8))
                    return 0;
                *size = d[1];
                (void)sec_sz;
                return sec_raw + (d[0] - sec_va);
            }
        }
    }
    return 0;
}

u32 __stdcall GetFileVersionInfoSizeA(const char *file, u32 *handle)
{
    static u32 f;
    T16ARGS a;
    u32 h, size = 0, off, p, ph, r;
    if (handle)
        *handle = 0;
    if (!file || !*file) {              /* (3.1's Win32s: 0, 57h; VER is not called) */
        SetLastError(0x57);
        return 0;
    }
    h = CreateFileA(file, 0x80000000u, 1, 0, 3, 0x80, 0);
    if (h != 0xFFFFFFFFu) {
        off = pe_version(h, &size);
        CloseHandle(h);
        if (off && size)
            return size * 2;            /* (room for the ANSI copies) */
    }
    p = t32_str(file);
    ph = handle ? t32_ptr(handle, 4) : 0;
    a.n = 0;
    t32_d(&a, p);
    t32_d(&a, ph);
    r = t32_call(ver("GETFILEVERSIONINFOSIZE", &f), &a);
    t32_unstr(p, file);
    t32_free(ph);
    if (!r)
        SetLastError(0x57);
    return r;
}

u32 __stdcall GetFileVersionInfoA__(const char *file, u32 handle, u32 len, void *data)
{
    static u32 f;
    T16ARGS a;
    u32 h, size = 0, off, p, pd, r;
    if (!data || !len)
        return 0;
    h = CreateFileA(file, 0x80000000u, 1, 0, 3, 0x80, 0);
    if (h != 0xFFFFFFFFu) {
        off = pe_version(h, &size);
        if (off && size) {
            u32 n = size < len ? size : len;
            r = rd(h, off, data, n);
            CloseHandle(h);
            return r;
        }
        CloseHandle(h);
    }
    p = t32_str(file);
    pd = t32_ptr(data, len > 0xFFFFu ? 0xFFFFu : len);
    a.n = 0;
    t32_d(&a, p);
    t32_d(&a, handle);
    t32_d(&a, len);
    t32_d(&a, pd);
    r = t32_call(ver("GETFILEVERSIONINFO", &f), &a) & 0xFFFFu;
    t32_unstr(p, file);
    t32_free(pd);
    return r;
}

/* ---- VerQueryValue ---- */

static int wkey_eq(const u16 *k, const char *s, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) {
        char a = (char)k[i], b = s[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (!k[i] || a != b)
            return 0;
    }
    return !k[n];
}

/* a Win32 block's node: its value and the start of its children */
static const u8 *node_value(const u8 *n, const u8 **kids)
{
    const u16 *key = (const u16 *)(n + 6);
    const u8 *v;
    u32 i = 0;
    while (key[i])
        i++;
    v = (const u8 *)(key + i + 1);
    v = (const u8 *)(((u32)v + 3) & ~3u);
    if (kids) {
        u32 vlen = ((const u16 *)n)[1];
        if (((const u16 *)n)[2] == 1)
            vlen *= 2;                  /* text: WCHARs */
        *kids = (const u8 *)(((u32)(v + vlen) + 3) & ~3u);
    }
    return v;
}

static u32 query_w32(const u8 *block, const char *sub, void **out, u32 *len)
{
    const u8 *n = block, *kids, *end, *v;
    const char *p = sub;
    while (*p == '\\')
        p++;
    while (*p) {
        u32 k = 0;
        const u8 *c;
        while (p[k] && p[k] != '\\')
            k++;
        node_value(n, &kids);
        end = n + ((const u16 *)n)[0];
        for (c = kids; c < end && ((const u16 *)c)[0];
             c = (const u8 *)(((u32)(c + ((const u16 *)c)[0]) + 3) & ~3u))
            if (wkey_eq((const u16 *)(c + 6), p, k))
                break;
        if (c >= end || !((const u16 *)c)[0])
            return 0;
        n = c;
        p += k;
        while (*p == '\\')
            p++;
    }
    v = node_value(n, 0);
    if (((const u16 *)n)[2] == 1) {
        /* text: its ANSI copy in the buffer's second half */
        u32 cnt = ((const u16 *)n)[1], i, base = ((const u16 *)block)[0];
        char *a = (char *)block + base + (u32)(v - block) / 2;
        for (i = 0; i < cnt; i++)
            a[i] = (char)((const u16 *)v)[i];
        if (!cnt || a[cnt - 1])
            a[cnt] = 0;
        *out = a;
        *len = cnt;
    } else {
        *out = (void *)v;
        *len = ((const u16 *)n)[1];
    }
    return 1;
}

u32 __stdcall VerQueryValueA__(const void *block, const char *sub, void **out, u32 *len)
{
    static u32 f;
    T16ARGS a;
    const u8 *b = (const u8 *)block;
    u32 pb, ps, po, pl, r, p16 = 0;
    u16 l16 = 0;
    if (!block || !sub || !out || !len)
        return 0;
    if (b[6] == 'V' && b[7] == 0)       /* WCHAR "VS_VERSION_INFO" after wType */
        return query_w32(b, sub, out, len);
    pb = t32_ptr(block, ((const u16 *)block)[0]);
    ps = t32_str(sub);
    po = t32_ptr(&p16, 4);
    pl = t32_ptr(&l16, 2);
    a.n = 0;
    t32_d(&a, pb);
    t32_d(&a, ps);
    t32_d(&a, po);
    t32_d(&a, pl);
    r = t32_call(ver("VERQUERYVALUE", &f), &a) & 0xFFFFu;
    if (r && p16)
        *out = (void *)((const u8 *)block + (p16 & 0xFFFFu));   /* (the block's selector, offset 0) */
    *len = l16;
    t32_free(pb);
    t32_unstr(ps, sub);
    t32_free(po);
    t32_free(pl);
    return r;
}

/* VerFindFile and VerInstallFile: their lengths are WORDs in 16 bits */
u32 __stdcall VerFindFileA__(u32 flags, const char *file, const char *windir, const char *appdir,
                           char *cur, u32 *ncur, char *dest, u32 *ndest)
{
    static u32 f;
    T16ARGS a;
    u16 c16 = ncur ? (u16)*ncur : 0, d16 = ndest ? (u16)*ndest : 0;
    u32 pf, pw, pa, pc, pnc, pd, pnd, r;
    if (!file || !ncur || !ndest)       /* (3.1's Win32s: 0, 57h: local57) */
        return 0;
    pf = t32_str(file);
    pw = t32_str(windir);
    pa = t32_str(appdir);
    pc = t32_ptr(cur, c16);
    pnc = t32_ptr(&c16, 2);
    pd = t32_ptr(dest, d16);
    pnd = t32_ptr(&d16, 2);
    a.n = 0;
    t32_w(&a, flags);
    t32_d(&a, pf);
    t32_d(&a, pw);
    t32_d(&a, pa);
    t32_d(&a, pc);
    t32_d(&a, pnc);
    t32_d(&a, pd);
    t32_d(&a, pnd);
    r = t32_call(ver("VERFINDFILE", &f), &a) & 0xFFFFu;
    t32_unstr(pf, file);
    t32_unstr(pw, windir);
    t32_unstr(pa, appdir);
    t32_free(pc);
    t32_free(pnc);
    t32_free(pd);
    t32_free(pnd);
    if (ncur)
        *ncur = c16;
    if (ndest)
        *ndest = d16;
    return r;
}

u32 __stdcall VerInstallFileA(u32 flags, const char *src, const char *dst, const char *srcdir,
                              const char *dstdir, const char *curdir, char *tmp, u32 *ntmp)
{
    static u32 f;
    T16ARGS a;
    u16 t16 = ntmp ? (u16)*ntmp : 0;
    u32 p1, p2, p3, p4, p5, pt, pn, r;
    if (!src || !dst || !srcdir || !dstdir || !ntmp)
        return 0x10000u;                /* VIF_CANNOTREADSRC, no last error (3.1's Win32s) */
    p1 = t32_str(src);
    p2 = t32_str(dst);
    p3 = t32_str(srcdir);
    p4 = t32_str(dstdir);
    p5 = t32_str(curdir);
    pt = t32_ptr(tmp, t16);
    pn = t32_ptr(&t16, 2);
    a.n = 0;
    t32_w(&a, flags);
    t32_d(&a, p1);
    t32_d(&a, p2);
    t32_d(&a, p3);
    t32_d(&a, p4);
    t32_d(&a, p5);
    t32_d(&a, pt);
    t32_d(&a, pn);
    r = t32_call(ver("VERINSTALLFILE", &f), &a);
    t32_unstr(p1, src);
    t32_unstr(p2, dst);
    t32_unstr(p3, srcdir);
    t32_unstr(p4, dstdir);
    t32_unstr(p5, curdir);
    t32_free(pt);
    t32_free(pn);
    if (ntmp)
        *ntmp = t16;
    return r;
}

u32 __stdcall version_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1)
        return t32_init();
    return 1;
}
