/*
 * struct.c - w16's OLE32: OLE 2's structures between Win32 and 16 bits
 * (ole32i.h). Their 16-bit layouts are 16-bit OLE 2's: far pointers,
 * ANSI strings, CLIPFORMAT and HGLOBAL a WORD, a FORMATETC 18 bytes.
 */
#include "ole32i.h"

u32 __stdcall GlobalFree(u32);
void *__stdcall GlobalLock(u32);
u32 __stdcall GlobalUnlock(u32);
u32 __stdcall GlobalSize(u32);
u32 __stdcall GlobalReAlloc(u32, u32, u32);
u32 __stdcall DeleteObject(u32);

/* ---- what a conversion made, freed by struct_done ---- */

typedef struct TMP {
    u32 sel;                            /* a t32_ptr selector */
    void *mem;                          /* a t32_alloc block */
    struct TMP *next;
} TMP;

static void tmp_add(void **tmp, u32 sel, void *mem)
{
    TMP *t = (TMP *)t32_alloc(sizeof *t);
    if (!t)
        return;
    t->sel = sel;
    t->mem = mem;
    t->next = (TMP *)*tmp;
    *tmp = t;
}

void struct_done(void *tmp)
{
    TMP *t = (TMP *)tmp, *n;
    for (; t; t = n) {
        n = t->next;
        t32_free(t->sel);
        t32_mfree(t->mem);
        t32_mfree(t);
    }
}

#define D32(p, o) (*(u32 *)((u8 *)(p) + (o)))
#define W16(p, o) (*(u16 *)((u8 *)(p) + (o)))

/* ---- STATSTG: the same 72 bytes but the name ---- */

void STATSTG_to32(void *d32, const void *s16)
{
    t32_copy(d32, s16, 72);
    D32(d32, 0) = (u32)s32_from16(D32(s16, 0));
}

void STATSTG_to16(void *d16, const void *s32)
{
    wchar *n = (wchar *)D32(s32, 0);
    t32_copy(d16, s32, 72);
    D32(d16, 0) = s16_from32(n);
    CoTaskMemFree(n);
}

/* ---- FORMATETC: {cfFormat; ptd; dwAspect; lindex; tymed}, 20 bytes in
   Win32 (cfFormat padded), 18 in 16 bits; DVTARGETDEVICE the same bytes
   (tdSize first) ---- */

void FORMATETC_in16(void *d16, const void *s32, void **tmp)
{
    u32 ptd = D32(s32, 4), p = 0;
    W16(d16, 0) = W16(s32, 0);
    if (ptd) {
        p = t32_ptr((const void *)ptd, D32(ptd, 0) ? D32(ptd, 0) : 1);
        tmp_add(tmp, p, 0);
    }
    D32(d16, 2) = p;
    D32(d16, 6) = D32(s32, 8);
    D32(d16, 10) = D32(s32, 12);
    D32(d16, 14) = D32(s32, 16);
}

void FORMATETC_in32(void *d32, const void *s16, void **tmp)
{
    (void)tmp;
    D32(d32, 0) = W16(s16, 0);
    D32(d32, 4) = t32_flat(D32(s16, 2));
    D32(d32, 8) = D32(s16, 6);
    D32(d32, 12) = D32(s16, 10);
    D32(d32, 16) = D32(s16, 14);
}

/* a callee's FORMATETC: its target device in the other task allocator */
void FORMATETC_out32(void *d32, const void *s16)
{
    u32 ptd16 = D32(s16, 2);
    void *td = 0;
    if (ptd16) {
        const void *s = (const void *)t32_flat(ptd16);
        u32 n = D32(s, 0);
        td = CoTaskMemAlloc(n ? n : 4);
        if (td)
            t32_copy(td, s, n);
        free16(ptd16);
    }
    D32(d32, 0) = W16(s16, 0);
    D32(d32, 4) = (u32)td;
    D32(d32, 8) = D32(s16, 6);
    D32(d32, 12) = D32(s16, 10);
    D32(d32, 16) = D32(s16, 14);
}

void FORMATETC_out16(void *d16, const void *s32)
{
    u32 ptd = D32(s32, 4), p = 0;
    if (ptd) {
        void *f;
        u32 n = D32(ptd, 0);
        p = alloc16(n ? n : 4, &f);
        if (p)
            t32_copy(f, (const void *)ptd, n);
        CoTaskMemFree((void *)ptd);
    }
    W16(d16, 0) = W16(s32, 0);
    D32(d16, 2) = p;
    D32(d16, 6) = D32(s32, 8);
    D32(d16, 10) = D32(s32, 12);
    D32(d16, 14) = D32(s32, 16);
}

/* ---- STGMEDIUM: {tymed; a handle, name or interface; pUnkForRelease},
   12 bytes both ways ---- */

#define TYMED_HGLOBAL  1u
#define TYMED_FILE     2u
#define TYMED_ISTREAM  4u
#define TYMED_ISTORAGE 8u
#define TYMED_GDI      16u
#define TYMED_MFPICT   32u

extern IFDESC if_IUnknown, if_IStream, if_IStorage;

static const IFDESC *med_if(u32 tymed)
{
    return tymed == TYMED_ISTREAM ? &if_IStream : tymed == TYMED_ISTORAGE ? &if_IStorage : 0;
}

typedef struct {
    u32 tymed;
    u32 h;                              /* the copy's handle, block or name */
    void *itmp, *utmp;                  /* in16/in32's */
} MED;

static void g16_free(u32 h)
{
    t32_g16_free(h);
}

/* a Win32 medium passed in to 16 bits: a copy */
void STGMEDIUM_in16(void *d16, const void *s32, const void *fmt32, void **tmp)
{
    MED *m = (MED *)t32_alloc(sizeof *m);
    u32 ty = D32(s32, 0), u = D32(s32, 4), v = 0;
    (void)fmt32;
    *tmp = m;
    if (!m)
        return;
    m->tymed = ty;
    switch (ty) {
    case TYMED_HGLOBAL:
        v = m->h = t32_g16_from32(u);
        break;
    case TYMED_MFPICT:
        v = m->h = t32_mfp16_from32(u);
        break;
    case TYMED_FILE:
        v = m->h = s16_from32((const wchar *)u);
        break;
    case TYMED_ISTREAM:
    case TYMED_ISTORAGE:
        v = in16((void *)u, med_if(ty), &m->itmp);
        break;
    default:                            /* TYMED_GDI, TYMED_NULL */
        v = u & 0xFFFFu;
        break;
    }
    D32(d16, 0) = ty;
    D32(d16, 4) = v;
    D32(d16, 8) = in16((void *)D32(s32, 8), &if_IUnknown, &m->utmp);
}

void medium_after16(void *tmp, int given, void *orig32)
{
    MED *m = (MED *)tmp;
    if (!m)
        return;
    if (given) {
        /* the 16-bit callee owns the copy (and the twins' references):
           what was copied of the original goes */
        u32 ty = D32(orig32, 0), u = D32(orig32, 4), unk = D32(orig32, 8);
        if (ty == TYMED_HGLOBAL || ty == TYMED_MFPICT)
            GlobalFree(u);
        else if (ty == TYMED_FILE)
            CoTaskMemFree((void *)u);
        else if (ty == TYMED_ISTREAM || ty == TYMED_ISTORAGE)
            ((u32 (__stdcall *)(u32))((u32 *)*(u32 *)u)[2])(u);
        if (unk)
            ((u32 (__stdcall *)(u32))((u32 *)*(u32 *)unk)[2])(unk);
    } else {
        if (m->tymed == TYMED_HGLOBAL || m->tymed == TYMED_MFPICT)
            g16_free(m->h);
        else if (m->tymed == TYMED_FILE)
            free16(m->h);
        in16_done(m->itmp);
        in16_done(m->utmp);
    }
    t32_mfree(m);
}

/* a 16-bit medium passed in to Win32: a copy */
void STGMEDIUM_in32(void *d32, const void *s16, const void *fmt16, void **tmp)
{
    MED *m = (MED *)t32_alloc(sizeof *m);
    u32 ty = D32(s16, 0), u = D32(s16, 4), v = 0;
    (void)fmt16;
    *tmp = m;
    if (!m)
        return;
    m->tymed = ty;
    switch (ty) {
    case TYMED_HGLOBAL:
        v = m->h = t32_g32_from16(u & 0xFFFFu);
        break;
    case TYMED_MFPICT:
        v = m->h = t32_mfp32_from16(u & 0xFFFFu);
        break;
    case TYMED_FILE:
        v = m->h = (u32)a2w((const char *)t32_flat(u));
        break;
    case TYMED_ISTREAM:
    case TYMED_ISTORAGE:
        v = (u32)in32(u, med_if(ty), &m->itmp);
        break;
    default:
        v = u & 0xFFFFu;
        break;
    }
    D32(d32, 0) = ty;
    D32(d32, 4) = v;
    D32(d32, 8) = (u32)in32(D32(s16, 8), &if_IUnknown, &m->utmp);
}

static u32 rel16(u32 i16)
{
    T16ARGS a;
    a.n = 0;
    t32_d(&a, i16);
    return call16m(i16, 2, &a);
}

void medium_after32(void *tmp, int given, void *orig16)
{
    MED *m = (MED *)tmp;
    if (!m)
        return;
    if (given) {
        u32 ty = D32(orig16, 0), u = D32(orig16, 4), unk = D32(orig16, 8);
        if (ty == TYMED_HGLOBAL || ty == TYMED_MFPICT)
            g16_free(u & 0xFFFFu);
        else if (ty == TYMED_FILE)
            free16(u);
        else if (ty == TYMED_ISTREAM || ty == TYMED_ISTORAGE)
            rel16(u);
        if (unk)
            rel16(unk);
        if (m->tymed == TYMED_FILE)
            ;                           /* (the Win32 callee owns the name: CoTaskMemFree) */
    } else {
        if (m->tymed == TYMED_HGLOBAL || m->tymed == TYMED_MFPICT)
            GlobalFree(m->h);
        else if (m->tymed == TYMED_FILE)
            t32_mfree((void *)m->h);
        in32_done(m->itmp);
        in32_done(m->utmp);
    }
    t32_mfree(m);
}

/* the medium a callee filled, for its caller: copies of memory, files
   and pictures (the callee's medium released), interfaces and GDI
   handles handed over */
static u32 release16_medium(const void *s16)
{
    static u32 f;
    T16ARGS a;
    u32 p = t32_ptr(s16, 12), r;
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(OLE2("RELEASESTGMEDIUM", &f), &a);
    t32_free(p);
    return r;
}

void STGMEDIUM_out32(void *d32, const void *s16)
{
    u32 ty = D32(s16, 0), u = D32(s16, 4), unk = D32(s16, 8);
    D32(d32, 0) = ty;
    D32(d32, 8) = 0;
    switch (ty) {
    case TYMED_HGLOBAL:
    case TYMED_MFPICT:
    case TYMED_FILE:
        D32(d32, 4) = ty == TYMED_HGLOBAL ? t32_g32_from16(u & 0xFFFFu) :
                      ty == TYMED_MFPICT ? t32_mfp32_from16(u & 0xFFFFu) :
                      (u32)s32_from16(0);
        if (ty == TYMED_FILE) {
            /* (a copy; the 16-bit name is the medium's, released below) */
            const char *a = (const char *)t32_flat(u);
            u32 n = a ? t32_slen(a) : 0, i;
            wchar *w = (wchar *)CoTaskMemAlloc((n + 1) * 2);
            if (w)
                for (i = 0; i <= n; i++)
                    w[i] = (u8)a[i];
            D32(d32, 4) = (u32)w;
        }
        if (ty == TYMED_MFPICT && !unk)
            /* (the METAFILEPICT block freed, its metafile now the 32-bit
               medium's: releasing the whole 16-bit medium deleted the
               metafile the copy names, W32RO's GetData of a static
               object's picture giving a dead handle) */
            t32_g16_free(u & 0xFFFFu);
        else
            release16_medium(s16);
        break;
    case TYMED_ISTREAM:
    case TYMED_ISTORAGE:
        D32(d32, 4) = (u32)p32_get(u, med_if(ty));
        D32(d32, 8) = (u32)p32_get(unk, &if_IUnknown);
        break;
    default:
        D32(d32, 4) = u & 0xFFFFu;
        D32(d32, 8) = (u32)p32_get(unk, &if_IUnknown);
        break;
    }
}

void STGMEDIUM_out16(void *d16, const void *s32)
{
    u32 ty = D32(s32, 0), u = D32(s32, 4), unk = D32(s32, 8);
    D32(d16, 0) = ty;
    D32(d16, 8) = 0;
    switch (ty) {
    case TYMED_HGLOBAL:
        D32(d16, 4) = t32_g16_from32(u);
        ReleaseStgMedium((void *)s32);
        break;
    case TYMED_MFPICT:
        D32(d16, 4) = t32_mfp16_from32(u);
        if (!unk)
            GlobalFree(u);              /* (the picture's metafile is the copy's now) */
        else
            ((u32 (__stdcall *)(u32))((u32 *)*(u32 *)unk)[2])(unk);
        break;
    case TYMED_FILE:
        D32(d16, 4) = s16_from32((const wchar *)u);
        ReleaseStgMedium((void *)s32);
        break;
    case TYMED_ISTREAM:
    case TYMED_ISTORAGE:
        D32(d16, 4) = out16((void *)u, med_if(ty));
        D32(d16, 8) = out16((void *)unk, &if_IUnknown);
        break;
    default:
        D32(d16, 4) = u & 0xFFFFu;
        D32(d16, 8) = out16((void *)unk, &if_IUnknown);
        break;
    }
}

/* GetDataHere: the copy the callee filled, back into the caller's block */
void STGMEDIUM_back32(void *d32, const void *s16)
{
    u32 ty = D32(s16, 0);
    if (ty == TYMED_HGLOBAL) {
        u32 h = t32_g32_from16(D32(s16, 4) & 0xFFFFu), n = h ? GlobalSize(h) : 0;
        u32 dst = D32(d32, 4);
        void *s = h ? GlobalLock(h) : 0, *d;
        if (s && dst && GlobalSize(dst) < n)
            dst = GlobalReAlloc(dst, n, 2), D32(d32, 4) = dst;
        d = s && dst ? GlobalLock(dst) : 0;
        if (d) {
            t32_copy(d, s, n);
            GlobalUnlock(dst);
        }
        if (h) {
            GlobalUnlock(h);
            GlobalFree(h);
        }
    }
}

void STGMEDIUM_back16(void *d16, const void *s32)
{
    u32 ty = D32(s32, 0);
    if (ty == TYMED_HGLOBAL) {
        u32 h = t32_g16_from32(D32(s32, 4)), dst = D32(d16, 4) & 0xFFFFu, n, p16, pd;
        T16ARGS a;
        static u32 gs, gl, gu;
        void *sp, *dp;
        if (!h || !dst)
            return;
        a.n = 0; t32_w(&a, h);
        n = t32_call(t32_procc("KERNEL", "GLOBALSIZE", &gs), &a);
        a.n = 0; t32_w(&a, dst);
        if (t32_call(t32_procc("KERNEL", "GLOBALSIZE", &gs), &a) >= n) {
            a.n = 0; t32_w(&a, h);
            p16 = t32_call(t32_procc("KERNEL", "GLOBALLOCK", &gl), &a);
            a.n = 0; t32_w(&a, dst);
            pd = t32_call(t32_procc("KERNEL", "GLOBALLOCK", &gl), &a);
            sp = (void *)t32_flat(p16);
            dp = (void *)t32_flat(pd);
            if (sp && dp)
                t32_copy(dp, sp, n);
            a.n = 0; t32_w(&a, dst);
            t32_call(t32_procc("KERNEL", "GLOBALUNLOCK", &gu), &a);
            a.n = 0; t32_w(&a, h);
            t32_call(t32_procc("KERNEL", "GLOBALUNLOCK", &gu), &a);
        }
        t32_g16_free(h);
    }
}

/* ---- STATDATA: {FORMATETC; advf; pAdvSink; dwConnection}: 32 bytes
   in Win32, 30 in 16 bits ---- */

extern IFDESC if_IAdviseSink;

void STATDATA_out32(void *d32, const void *s16)
{
    FORMATETC_out32(d32, s16);
    D32(d32, 20) = D32(s16, 18);
    D32(d32, 24) = (u32)p32_get(D32(s16, 22), &if_IAdviseSink);
    D32(d32, 28) = D32(s16, 26);
}

void STATDATA_out16(void *d16, const void *s32)
{
    FORMATETC_out16(d16, s32);
    D32(d16, 18) = D32(s32, 20);
    D32(d16, 22) = out16((void *)D32(s32, 24), &if_IAdviseSink);
    D32(d16, 26) = D32(s32, 28);
}

/* ---- OLEVERB: {lVerb; lpszVerbName; fuFlags; grfAttribs}, 16 bytes
   both ways (UNVERIFIED: fuFlags a DWORD in 16-bit OLE 2) ---- */

void OLEVERB_out32(void *d32, const void *s16)
{
    t32_copy(d32, s16, 16);
    D32(d32, 4) = (u32)s32_from16(D32(s16, 4));
}

void OLEVERB_out16(void *d16, const void *s32)
{
    wchar *n = (wchar *)D32(s32, 4);
    t32_copy(d16, s32, 16);
    D32(d16, 4) = s16_from32(n);
    CoTaskMemFree(n);
}

/* ---- OLEINPLACEFRAMEINFO: {cb; fMDIApp; hwndFrame; haccel;
   cAccelEntries}: DWORDs in Win32 (20 bytes), WORDs in 16 bits (10) ---- */

void OIFI_to32(void *d32, const void *s16)
{
    u32 i;
    D32(d32, 0) = 20;
    for (i = 1; i < 5; i++)
        D32(d32, i * 4) = W16(s16, i * 2);
}

void OIFI_to16(void *d16, const void *s32)
{
    u32 i;
    W16(d16, 0) = 10;
    for (i = 1; i < 5; i++)
        W16(d16, i * 2) = (u16)D32(s32, i * 4);
}

/* ---- enumerators' arrays ---- */

static int is(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

void array_to32(const char *kind, void *d32, const u8 *s16, u32 n, const IFDESC *d)
{
    u32 i;
    for (i = 0; i < n; i++) {
        if (is(kind, "aunk"))
            ((void **)d32)[i] = p32_get(((const u32 *)s16)[i], d);
        else if (is(kind, "astr"))
            ((wchar **)d32)[i] = s32_from16(((const u32 *)s16)[i]);
        else if (is(kind, "astat"))
            STATSTG_to32((u8 *)d32 + 72 * i, s16 + 72 * i);
        else if (is(kind, "afmt"))
            FORMATETC_out32((u8 *)d32 + 20 * i, s16 + FORMATETC16_SIZE * i);
        else if (is(kind, "adata"))
            STATDATA_out32((u8 *)d32 + 32 * i, s16 + STATDATA16_SIZE * i);
        else if (is(kind, "averb"))
            OLEVERB_out32((u8 *)d32 + 16 * i, s16 + OLEVERB16_SIZE * i);
    }
}

void array_to16(const char *kind, void *d16, const u8 *s32, u32 n, const IFDESC *d)
{
    u32 i;
    for (i = 0; i < n; i++) {
        if (is(kind, "aunk"))
            ((u32 *)d16)[i] = out16(((void *const *)s32)[i], d);
        else if (is(kind, "astr")) {
            wchar *w = ((wchar *const *)s32)[i];
            ((u32 *)d16)[i] = s16_from32(w);
            CoTaskMemFree(w);
        } else if (is(kind, "astat"))
            STATSTG_to16((u8 *)d16 + 72 * i, s32 + 72 * i);
        else if (is(kind, "afmt"))
            FORMATETC_out16((u8 *)d16 + FORMATETC16_SIZE * i, s32 + 20 * i);
        else if (is(kind, "adata"))
            STATDATA_out16((u8 *)d16 + STATDATA16_SIZE * i, s32 + 32 * i);
        else if (is(kind, "averb"))
            OLEVERB_out16((u8 *)d16 + OLEVERB16_SIZE * i, s32 + 16 * i);
    }
}

/* ---- SNB: a null-ended list of names; one block, one selector ---- */

u32 snb16(const void *snb, void **tmp)
{
    const wchar *const *s = (const wchar *const *)snb;
    u32 n, i, size, p16, off;
    u8 *b;
    if (!s)
        return 0;
    for (n = 0, size = 0; s[n]; n++)
        size += wlen(s[n]) + 1;
    size += (n + 1) * 4;
    b = (u8 *)t32_alloc(size);
    if (!b)
        return 0;
    p16 = t32_ptr(b, size);
    tmp_add(tmp, p16, b);
    off = (n + 1) * 4;
    for (i = 0; i < n; i++) {
        u32 k, l = wlen(s[i]);
        ((u32 *)b)[i] = p16 + off;
        for (k = 0; k < l; k++)
            b[off + k] = s[i][k] < 256 ? (u8)s[i][k] : '?';
        b[off + l] = 0;
        off += l + 1;
    }
    ((u32 *)b)[n] = 0;
    return p16;
}

void *snb32(u32 snb, void **tmp)
{
    const u32 *s = (const u32 *)t32_flat(snb);
    u32 n, i, size, off;
    u8 *b;
    if (!s)
        return 0;
    for (n = 0, size = 0; s[n]; n++)
        size += (t32_slen((const char *)t32_flat(s[n])) + 1) * 2;
    size += (n + 1) * 4;
    b = (u8 *)t32_alloc(size);
    if (!b)
        return 0;
    tmp_add(tmp, 0, b);
    off = (n + 1) * 4;
    for (i = 0; i < n; i++) {
        const char *a = (const char *)t32_flat(s[i]);
        u32 k, l = t32_slen(a);
        ((u32 *)b)[i] = (u32)(b + off);
        for (k = 0; k <= l; k++)
            ((wchar *)(b + off))[k] = (u8)a[k];
        off += (l + 1) * 2;
    }
    ((u32 *)b)[n] = 0;
    return b;
}
