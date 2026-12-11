/*
 * typeinfo.c - w16's OLEAUT32 for its own Win32s (ARCHITECTURE.md 12.23a):
 * type descriptions between 16-bit TYPELIB and Win32. TYPEATTR, FUNCDESC,
 * VARDESC and TLIBATTR are the callee's, given back with Release*: the
 * Win32 copy is one block with a header holding the 16-bit original and
 * its owner, and the copies of what it points to (TYPEDESC chains,
 * ELEMDESC arrays, SCODEs, a constant's VARIANT). In 16 bits an enum is
 * an int and a TYPEDESC 6 bytes ({union; VARTYPE}), an IDLDESC 6, an
 * ELEMDESC 12 (UNVERIFIED: 16-bit OLE 2's packing; W32A compares the
 * results with 3.1's Win32s); in Win32 enums are DWORDs and those 8, 8, 16.
 * Also the name lists of GetIDsOfNames.
 */
#include "../ole32/ole32i.h"
#include "oleauti.h"

#define D32(p, o) (*(u32 *)((u8 *)(p) + (o)))
#define W16(p, o) (*(u16 *)((u8 *)(p) + (o)))

/* ---- a copy's block: header, the description, then what it points to ---- */

#define MAGIC 0x31445354u               /* "TSD1" */

typedef struct BLK {
    u32 magic, p16, owner16;
    struct BLK *more;                   /* further blocks (TYPEDESC chains) */
} BLK;

static void *blk_new(u32 size, u32 p16, u32 owner16)
{
    BLK *b = (BLK *)t32_alloc(sizeof(BLK) + size);
    if (!b)
        return 0;
    b->magic = MAGIC;
    b->p16 = p16;
    b->owner16 = owner16;
    b->more = 0;
    return b + 1;
}

static void *blk_more(void *base, u32 size)
{
    BLK *b = (BLK *)base - 1, *m = (BLK *)t32_alloc(sizeof(BLK) + size);
    if (!m)
        return 0;
    m->magic = 0;
    m->more = b->more;
    b->more = m;
    return m + 1;
}

/* the 16-bit original of a copy, the copy freed */
u32 desc16_release(void *p)
{
    BLK *b, *m, *n;
    u32 p16;
    if (!p)
        return 0;
    b = (BLK *)p - 1;
    if (b->magic != MAGIC)
        return 0;
    p16 = b->p16;
    for (m = b->more; m; m = n) {
        n = m->more;
        t32_mfree(m);
    }
    b->magic = 0;
    t32_mfree(b);
    return p16;
}

/* ---- TYPEDESC: 16-bit {union; vt} 6 bytes, Win32 8 ---- */

#define VT_PTR 26
#define VT_SAFEARRAY 27
#define VT_CARRAY 28

static void typedesc32(void *base, void *d, const void *s16)
{
    u16 vt = W16(s16, 4);
    u32 u = D32(s16, 0);
    W16(d, 4) = vt;
    W16(d, 6) = 0;
    D32(d, 0) = u;
    if (vt == VT_PTR || vt == VT_SAFEARRAY) {
        void *t = blk_more(base, 8);
        const void *s = (const void *)t32_flat(u);
        if (t && s)
            typedesc32(base, t, s);
        D32(d, 0) = (u32)t;
    } else if (vt == VT_CARRAY) {
        /* ARRAYDESC: {TYPEDESC; USHORT cDims; bounds[]}: 16-bit 8 + 8n, Win32 12 + 8n */
        const u8 *s = (const u8 *)t32_flat(u);
        u16 dims = s ? W16(s, 6) : 0;
        u8 *a = (u8 *)blk_more(base, 12 + 8u * dims);
        if (a && s) {
            typedesc32(base, a, s);
            W16(a, 8) = dims;
            t32_copy(a + 12, s + 8, 8u * dims);
        }
        D32(d, 0) = (u32)a;
    }
}

/* ELEMDESC: 16-bit {TYPEDESC 6; IDLDESC {bstr 4; flags 2}} 12, Win32 16 */
static void elemdesc32(void *base, void *d, const void *s16)
{
    typedesc32(base, d, s16);
    D32(d, 8) = 0;                      /* (bstrIDLInfo: reserved) */
    W16(d, 12) = W16(s16, 10);
    W16(d, 14) = 0;
}

/* ---- TYPEATTR: 16-bit 70 bytes, Win32 76 ---- */

void *typeattr32(u32 p16, u32 owner16)
{
    const u8 *s = (const u8 *)t32_flat(p16);
    u8 *d;
    if (!s)
        return 0;
    d = (u8 *)blk_new(76, p16, owner16);
    if (!d)
        return 0;
    t32_copy(d, s, 40);                 /* guid .. cbSizeInstance */
    D32(d, 32) = (u32)s32_lpstr(D32(s, 32));
    D32(d, 40) = W16(s, 40);            /* typekind */
    t32_copy(d + 44, s + 42, 16);       /* cFuncs .. wMinorVerNum */
    typedesc32(d, d + 60, s + 58);
    D32(d, 68) = 0;
    W16(d, 72) = W16(s, 68);
    return d;
}

/* ---- FUNCDESC: 16-bit 40 bytes, Win32 52 ---- */

void *funcdesc32(u32 p16, u32 owner16)
{
    const u8 *s = (const u8 *)t32_flat(p16);
    u8 *d;
    u16 np, ns, i;
    if (!s)
        return 0;
    d = (u8 *)blk_new(52, p16, owner16);
    if (!d)
        return 0;
    np = W16(s, 18);
    ns = W16(s, 24);
    D32(d, 0) = D32(s, 0);
    if (ns && D32(s, 4)) {
        u32 *sc = (u32 *)blk_more(d, 4u * ns);
        if (sc)
            for (i = 0; i < ns; i++)
                sc[i] = hr32(((const u32 *)t32_flat(D32(s, 4)))[i]);
        D32(d, 4) = (u32)sc;
    }
    if (np && D32(s, 8)) {
        u8 *e = (u8 *)blk_more(d, 16u * np);
        const u8 *se = (const u8 *)t32_flat(D32(s, 8));
        if (e && se)
            for (i = 0; i < np; i++)
                elemdesc32(d, e + 16 * i, se + 12 * i);
        D32(d, 8) = (u32)e;
    }
    D32(d, 12) = W16(s, 12);            /* funckind */
    D32(d, 16) = W16(s, 14);            /* invkind */
    D32(d, 20) = W16(s, 16);            /* callconv */
    W16(d, 24) = np;
    W16(d, 26) = W16(s, 20);            /* cParamsOpt */
    W16(d, 28) = W16(s, 22);            /* oVft */
    W16(d, 30) = ns;
    elemdesc32(d, d + 32, s + 26);
    W16(d, 48) = W16(s, 38);            /* wFuncFlags */
    return d;
}

/* ---- VARDESC: 16-bit 28 bytes, Win32 36 ---- */

#define VAR_CONST 2

void *vardesc32(u32 p16, u32 owner16)
{
    const u8 *s = (const u8 *)t32_flat(p16);
    u8 *d;
    if (!s)
        return 0;
    d = (u8 *)blk_new(36, p16, owner16);
    if (!d)
        return 0;
    D32(d, 0) = D32(s, 0);
    D32(d, 4) = (u32)s32_lpstr(D32(s, 4));
    D32(d, 8) = D32(s, 8);
    if (W16(s, 26) == VAR_CONST && D32(s, 8)) {
        /* the constant: a copy (the 16-bit one stays the callee's) */
        u8 *v = (u8 *)blk_more(d, 16);
        const u8 *sv = (const u8 *)t32_flat(D32(s, 8));
        if (v && sv) {
            t32_copy(v, sv, 16);
            if (W16(sv, 0) == VT_BSTR)
                D32(v, 8) = (u32)bstr32_from16(D32(sv, 8), 0);
        }
        D32(d, 8) = (u32)v;
    }
    elemdesc32(d, d + 12, s + 12);
    W16(d, 28) = W16(s, 24);            /* wVarFlags */
    D32(d, 32) = W16(s, 26);            /* varkind */
    return d;
}

/* ---- TLIBATTR: 16-bit 28 bytes, Win32 32 ---- */

void *tlibattr32(u32 p16, u32 owner16)
{
    const u8 *s = (const u8 *)t32_flat(p16);
    u8 *d;
    if (!s)
        return 0;
    d = (u8 *)blk_new(32, p16, owner16);
    if (!d)
        return 0;
    t32_copy(d, s, 20);                 /* guid, lcid */
    D32(d, 20) = W16(s, 20);            /* syskind */
    t32_copy(d + 24, s + 22, 6);        /* major, minor, flags */
    return d;
}

/* ---- ITypeComp::Bind's BINDPTR, by DESCKIND ---- */

extern IFDESC if_ITypeComp;

void *bindptr32(u32 p16, u32 desckind, u32 typeinfo16)
{
    switch (desckind & 0xFFFFu) {
    case 1:                             /* DESCKIND_FUNCDESC */
        return funcdesc32(p16, typeinfo16);
    case 2:                             /* DESCKIND_VARDESC */
    case 4:                             /* DESCKIND_IMPLICITAPPOBJ */
        return vardesc32(p16, typeinfo16);
    case 3:                             /* DESCKIND_TYPECOMP */
        return p32_get(p16, &if_ITypeComp);
    }
    return 0;
}

/* a description's string (the 16-bit description's own, so a copy) */
wchar *s32_lpstr(u32 p16)
{
    const char *a = (const char *)t32_flat(p16);
    return a ? a2w(a) : 0;
}

/* ---- GetIDsOfNames' names: one block of strings ---- */

typedef struct {
    void *mem;
    u32 sel;
} NTMP;

u32 names16(const wchar *const *names, u32 n, void **tmp)
{
    NTMP *t;
    u32 i, size = n * 4, off, p16;
    u8 *b;
    *tmp = 0;
    if (!names)
        return 0;
    for (i = 0; i < n; i++)
        size += wlen(names[i]) + 1;
    b = (u8 *)t32_alloc(size);
    t = (NTMP *)t32_alloc(sizeof *t);
    if (!b || !t) {
        t32_mfree(b);
        t32_mfree(t);
        return 0;
    }
    p16 = t32_ptr(b, size);
    t->mem = b;
    t->sel = p16;
    *tmp = t;
    off = n * 4;
    for (i = 0; i < n; i++) {
        u32 k, l = wlen(names[i]);
        ((u32 *)b)[i] = p16 + off;
        for (k = 0; k < l; k++)
            b[off + k] = names[i][k] < 256 ? (u8)names[i][k] : '?';
        b[off + l] = 0;
        off += l + 1;
    }
    return p16;
}

void *names32(u32 arr16, u32 n, void **tmp)
{
    const u32 *s = (const u32 *)t32_flat(arr16);
    NTMP *t;
    wchar **v;
    u32 i;
    *tmp = 0;
    if (!s)
        return 0;
    v = (wchar **)t32_alloc(n * 4 + 4);
    t = (NTMP *)t32_alloc(sizeof *t);
    if (!v || !t) {
        t32_mfree(v);
        t32_mfree(t);
        return 0;
    }
    for (i = 0; i < n; i++)
        v[i] = a2w((const char *)t32_flat(s[i]));
    v[n] = 0;
    t->mem = v;
    t->sel = 0;
    *tmp = t;
    return v;
}

void names_done(void *tmp)
{
    NTMP *t = (NTMP *)tmp;
    if (!t)
        return;
    if (!t->sel) {                      /* (names32's: each string too) */
        wchar **v = (wchar **)t->mem;
        while (*v)
            t32_mfree(*v++);
    }
    t32_free(t->sel);
    t32_mfree(t->mem);
    t32_mfree(t);
}
