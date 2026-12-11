/*
 * proxy.c - w16's OLE32: the proxies between Win32 and 16-bit OLE 2
 * interfaces (ole32i.h), and strings between the two.
 */
#include "ole32i.h"

/* ---- 16-bit addressable memory: chunks of one selector each, for the
   twins and their 16-bit vtables ---- */

#define CHUNK_SIZE 0xFFF0u
typedef struct CHUNK {
    u8 *base;
    u32 p16;                            /* the chunk's 16:16 address */
    u32 used;
    struct CHUNK *next;
} CHUNK;

static CHUNK *chunks;

static void *arena_alloc(u32 n, u32 *p16)
{
    CHUNK *c;
    n = (n + 3u) & ~3u;
    for (c = chunks; c; c = c->next)
        if (c->used + n <= CHUNK_SIZE)
            break;
    if (!c) {
        c = (CHUNK *)t32_alloc(sizeof *c);
        if (!c)
            return 0;
        c->base = (u8 *)t32_alloc(CHUNK_SIZE);
        c->p16 = c->base ? t32_ptr(c->base, CHUNK_SIZE) : 0;
        if (!c->p16) {
            t32_mfree(c->base);
            t32_mfree(c);
            return 0;
        }
        c->next = chunks;
        chunks = c;
    }
    *p16 = c->p16 + c->used;
    c->used += n;
    return c->base + (*p16 - c->p16);
}

static int in_arena(u32 p16)
{
    CHUNK *c;
    for (c = chunks; c; c = c->next)
        if ((p16 >> 16) == (c->p16 >> 16))
            return 1;
    return 0;
}

/* ---- interfaces: OLE32's, and the tables other DLLs add (OLEAUT32's:
   W32sOleAddInterfaces) ---- */

typedef struct TABLE {
    IFDESC *const *list;
    u32 n;
    struct TABLE *next;
} TABLE;

static TABLE own_table, *tables;

static TABLE *first_table(void)
{
    if (!own_table.list) {
        own_table.list = ole_ifaces;
        own_table.n = ole_nifaces;
        own_table.next = tables;
        tables = &own_table;
    }
    return tables;
}

void __stdcall W32sOleAddInterfaces(IFDESC *const *list, u32 n)
{
    TABLE *t = (TABLE *)t32_alloc(sizeof *t);
    first_table();
    if (!t)
        return;
    t->list = list;
    t->n = n;
    t->next = tables;
    tables = t;
}

const IFDESC *if_by_iid(const void *iid)
{
    u32 i, k;
    const u8 *g = (const u8 *)iid;
    TABLE *t;
    if (!g)
        return 0;
    for (t = first_table(); t; t = t->next)
        for (i = 0; i < t->n; i++) {
            for (k = 0; k < 16 && t->list[i]->iid[k] == g[k]; k++)
                ;
            if (k == 16)
                return t->list[i];
        }
    return 0;
}

const IFDESC *if_by_name(const char *name)
{
    u32 i, k;
    TABLE *t;
    for (t = first_table(); t; t = t->next)
        for (i = 0; i < t->n; i++) {
            const char *n = t->list[i]->name;
            for (k = 0; n[k] && n[k] == name[k]; k++)
                ;
            if (!n[k] && !name[k])
                return t->list[i];
        }
    return 0;
}

/* a 16-bit object's method idx: cdecl, the words built last argument
   first, this last */
u32 call16m(u32 i16, u32 idx, const T16ARGS *a)
{
    u32 vt = *(const u32 *)t32_flat(i16);
    return t32_callc(((const u32 *)t32_flat(vt))[idx], a);
}

static u32 call16_this(u32 i16, u32 idx)
{
    T16ARGS a;
    a.n = 0;
    t32_d(&a, i16);
    return call16m(i16, idx, &a);
}

/* ---- P32: a Win32 object standing for a 16-bit interface ---- */

typedef struct P32 {
    const FP *vt;
    u32 i16;
    const IFDESC *d;
    u32 refs;
    struct P32 *next;
} P32;

static P32 *p32s[64];
#define H16(p) ((((p) >> 16) ^ (p)) & 63u)

static int is_p32(const void *p)
{
    u32 i;
    TABLE *t;
    const FP *vt;
    if (!p)
        return 0;
    vt = *(const FP *const *)p;
    for (t = first_table(); t; t = t->next)
        for (i = 0; i < t->n; i++)
            if (t->list[i]->vt32 == vt)
                return 1;
    return 0;
}

static P32 *p32_find(u32 i16, const IFDESC *d)
{
    P32 *p;
    for (p = p32s[H16(i16)]; p; p = p->next)
        if (p->i16 == i16 && p->d == d)
            return p;
    return 0;
}

static P32 *p32_new(u32 i16, const IFDESC *d)
{
    P32 *p = (P32 *)t32_alloc(sizeof *p);
    if (!p)
        return 0;
    p->vt = d->vt32;
    p->i16 = i16;
    p->d = d;
    p->refs = 0;
    p->next = p32s[H16(i16)];
    p32s[H16(i16)] = p;
    return p;
}

static void p32_unlink(P32 *t)
{
    P32 **pp;
    for (pp = &p32s[H16(t->i16)]; *pp; pp = &(*pp)->next)
        if (*pp == t) {
            *pp = t->next;
            break;
        }
    t32_mfree(t);
}

/* ---- P16: a 16-bit object (a twin) standing for a Win32 interface ---- */

typedef struct P16 {
    u32 vtbl16;
    u32 i32;
    const IFDESC *d;
    u32 refs;
    u32 self16;
    struct P16 *next;                   /* (the hash chain) */
    struct P16 *free;                   /* (free twins, reused) */
} P16;

static P16 *p16s[64];
static P16 *p16free;
#define H32(p) ((((p) >> 4) ^ ((p) >> 12)) & 63u)

static u32 vt16_of(IFDESC *d)
{
    u32 i, p16, *v;
    if (d->vt16)
        return d->vt16;
    v = (u32 *)arena_alloc(d->n * 4u, &p16);
    if (!v)
        return 0;
    for (i = 0; i < d->n; i++)
        v[i] = t32_cb((u32)d->h16[i], d->w16[i], T32_CB_WORDS | T32_CB_CDECL);
    d->vt16 = p16;
    return p16;
}

static P16 *p16_find(u32 i32, const IFDESC *d)
{
    P16 *p;
    for (p = p16s[H32(i32)]; p; p = p->next)
        if (p->i32 == i32 && p->d == d)
            return p;
    return 0;
}

static P16 *p16_new(u32 i32, const IFDESC *d)
{
    P16 *p;
    u32 p16;
    u32 vt = vt16_of((IFDESC *)d);
    if (!vt)
        return 0;
    if (p16free) {
        p = p16free;
        p16free = p->free;
        p16 = p->self16;
    } else {
        p = (P16 *)arena_alloc(sizeof *p, &p16);
        if (!p)
            return 0;
    }
    p->vtbl16 = vt;
    p->i32 = i32;
    p->d = d;
    p->refs = 0;
    p->self16 = p16;
    p->free = 0;
    p->next = p16s[H32(i32)];
    p16s[H32(i32)] = p;
    return p;
}

static void p16_unlink(P16 *t)
{
    P16 **pp;
    for (pp = &p16s[H32(t->i32)]; *pp; pp = &(*pp)->next)
        if (*pp == t) {
            *pp = t->next;
            break;
        }
    t->i32 = 0;
    t->vtbl16 = 0;
    t->free = p16free;
    p16free = t;
}

typedef u32 (__stdcall *M0)(u32);
typedef u32 (__stdcall *M2)(u32, const void *, void **);

static u32 i32_call0(u32 i32, u32 idx)
{
    return ((M0)((u32 *)*(u32 *)i32)[idx])(i32);
}

void *p16_this(u32 hi, u32 lo)
{
    P16 *t = (P16 *)t32_flat((hi << 16) | lo);
    return t ? (void *)t->i32 : 0;
}

/* ---- crossings ---- */

/* a 16-bit pointer the 16-bit side handed out (its reference is ours) */
void *p32_get(u32 i16, const IFDESC *d)
{
    P32 *p;
    if (!i16 || !d)
        return 0;
    if (in_arena(i16)) {
        /* our own twin come back: the Win32 object, the twin's reference
           passed on with it */
        P16 *t = (P16 *)t32_flat(i16);
        void *o = (void *)t->i32;
        if (t->refs && !--t->refs)
            p16_unlink(t);
        return o;
    }
    p = p32_find(i16, d);
    if (!p && !(p = p32_new(i16, d)))
        return 0;
    p->refs++;
    return p;
}

int __stdcall IsBadReadPtr(const void *, u32);

/* an object Win32s would take: its vtable readable, with QueryInterface,
   AddRef and Release (3.1's Win32s: E_INVALIDARG for a zeroed one) */
static int valid_obj(const void *o)
{
    const u32 *vt;
    if (IsBadReadPtr(o, 4))
        return 0;
    vt = *(const u32 *const *)o;
    return vt && !IsBadReadPtr(vt, 12) && vt[0] && vt[1] && vt[2];
}

/* a Win32 pointer passed in to 16 bits: a twin for the call (a reference
   of its own, dropped after: in16_done); 0 for one that is no object */
u32 in16(void *i32, const IFDESC *d, void **tmp)
{
    P16 *t;
    *tmp = 0;
    if (!i32 || !d || !valid_obj(i32))
        return 0;
    if (is_p32(i32))
        return ((P32 *)i32)->i16;
    t = p16_find((u32)i32, d);
    if (!t && !(t = p16_new((u32)i32, d)))
        return 0;
    i32_call0((u32)i32, 1);             /* AddRef */
    t->refs++;
    *tmp = t;
    return t->self16;
}

void in16_done(void *tmp)
{
    P16 *t = (P16 *)tmp;
    u32 o;
    if (!t)
        return;
    o = t->i32;
    if (!--t->refs)
        p16_unlink(t);
    i32_call0(o, 2);                    /* Release */
}

/* a 16-bit pointer passed in to Win32 */
void *in32(u32 i16, const IFDESC *d, void **tmp)
{
    P32 *p;
    *tmp = 0;
    if (!i16 || !d)
        return 0;
    if (in_arena(i16))
        return (void *)((P16 *)t32_flat(i16))->i32;
    p = p32_find(i16, d);
    if (!p && !(p = p32_new(i16, d)))
        return 0;
    call16_this(i16, 1);                /* AddRef */
    p->refs++;
    *tmp = p;
    return p;
}

void in32_done(void *tmp)
{
    if (tmp)
        p32_Release(tmp);
}

/* a Win32 pointer handed out to 16 bits (its reference passed on) */
u32 out16(void *i32, const IFDESC *d)
{
    P16 *t;
    if (!i32 || !d)
        return 0;
    if (is_p32(i32)) {
        P32 *p = (P32 *)i32;
        u32 i16 = p->i16;
        if (!--p->refs)
            p32_unlink(p);
        return i16;
    }
    t = p16_find((u32)i32, d);
    if (!t && !(t = p16_new((u32)i32, d)))
        return 0;
    t->refs++;
    return t->self16;
}

/* ---- IUnknown, both ways ---- */

u32 __stdcall p32_QueryInterface(void *th, const void *iid, void **ppv)
{
    P32 *t = (P32 *)th;
    const IFDESC *d;
    T16ARGS a;
    u8 g[16];
    u32 v = 0, pg, pv, r;
    if (!ppv)
        return E_POINTER;
    *ppv = 0;
    if (!iid)
        return E_INVALIDARG;
    d = if_by_iid(iid);
    if (!d)
        return E_NOINTERFACE;           /* (no proxy for it) */
    t32_copy(g, iid, 16);
    pg = t32_ptr(g, 16);
    pv = t32_ptr(&v, 4);
    a.n = 0;
    t32_d(&a, pv);
    t32_d(&a, pg);
    t32_d(&a, t->i16);
    r = hr32(call16m(t->i16, 0, &a));
    t32_free(pg);
    t32_free(pv);
    if (!(r & 0x80000000u) && v)
        *ppv = p32_get(v, d);
    return r;
}

u32 __stdcall p32_AddRef(void *th)
{
    P32 *t = (P32 *)th;
    u32 r = call16_this(t->i16, 1);
    t->refs++;
    return r;
}

u32 __stdcall p32_Release(void *th)
{
    P32 *t = (P32 *)th;
    u32 r = call16_this(t->i16, 2);
    if (!--t->refs)
        p32_unlink(t);
    return r;
}

u32 __stdcall p16_QueryInterface(u32 ph, u32 pl, u32 ih, u32 il, u32 th, u32 tl)
{
    P16 *t = (P16 *)t32_flat((th << 16) | tl);
    const void *iid = (const void *)t32_flat((ih << 16) | il);
    u32 *out = (u32 *)t32_flat((ph << 16) | pl);
    const IFDESC *d = if_by_iid(iid);
    void *v = 0;
    u32 r;
    if (!out)
        return E_POINTER;
    *out = 0;
    if (!d)
        return hr16(E_NOINTERFACE);
    r = ((M2)((u32 *)*(u32 *)t->i32)[0])(t->i32, iid, &v);
    if (!(r & 0x80000000u) && v)
        *out = out16(v, d);
    return hr16(r);
}

u32 __stdcall p16_AddRef(u32 th, u32 tl)
{
    P16 *t = (P16 *)t32_flat((th << 16) | tl);
    u32 r = i32_call0(t->i32, 1);
    t->refs++;
    return r;
}

u32 __stdcall p16_Release(u32 th, u32 tl)
{
    P16 *t = (P16 *)t32_flat((th << 16) | tl);
    u32 o = t->i32, r;
    if (!--t->refs)
        p16_unlink(t);
    r = i32_call0(o, 2);
    return r;
}

/* ---- HRESULTs: 16-bit OLE 2.0's general codes (80000001h-80000009h)
   and Win32's, the rest the same; Win32s gives Win32's (W32ALL on 3.1:
   a null argument E_INVALIDARG 80070057h where 16-bit OLE 2 answers
   80000003h) ---- */

static const u32 hr_w32[10] = {
    0, 0x80004001u, 0x8007000Eu, 0x80070057u, 0x80004002u, 0x80004003u,
    0x80070006u, 0x80004004u, 0x80004005u, 0x80070005u
};

u32 hr32(u32 r)
{
    if (r >= 0x80000001u && r <= 0x80000009u)
        return hr_w32[r - 0x80000000u];
    return r;
}

u32 hr16(u32 r)
{
    u32 i;
    for (i = 1; i < 10; i++)
        if (r == hr_w32[i])
            return 0x80000000u + i;
    return r;
}

/* ---- strings ---- */

u32 wlen(const wchar *w)
{
    u32 n = 0;
    if (w)
        while (w[n])
            n++;
    return n;
}

/* (Latin-1 both ways: a character over FFh becomes '?') */
char *w2a(const wchar *w)
{
    u32 n, i;
    char *a;
    if (!w)
        return 0;
    n = wlen(w);
    a = (char *)t32_alloc(n + 1);
    if (!a)
        return 0;
    for (i = 0; i < n; i++)
        a[i] = w[i] < 256 ? (char)w[i] : '?';
    a[n] = 0;
    return a;
}

wchar *a2w(const char *a)
{
    u32 n, i;
    wchar *w;
    if (!a)
        return 0;
    n = t32_slen(a);
    w = (wchar *)t32_alloc((n + 1) * 2);
    if (!w)
        return 0;
    for (i = 0; i <= n; i++)
        w[i] = (u8)a[i];
    return w;
}

/* a 16-bit OLE 2 procedure: in its module, else in the others */
u32 ole16(const char *module, const char *name, u32 *cache)
{
    static const char *const mods[6] = { "COMPOBJ", "OLE2", "STORAGE", "OLE2DISP", "TYPELIB", "OLE2NLS" };
    u32 i;
    if (*cache)
        return *cache;
    *cache = t32_proc(module, name);
    for (i = 0; !*cache && i < 6; i++)
        *cache = t32_proc(mods[i], name);
    return *cache;
}

/* the 16-bit task allocator (COMPOBJ's CoGetMalloc(MEMCTX_TASK)) */
static u32 malloc16(void)
{
    static u32 m, f;
    T16ARGS a;
    u32 p;
    if (m)
        return m;
    p = t32_ptr(&m, 4);
    a.n = 0;
    t32_d(&a, 1);                       /* MEMCTX_TASK */
    t32_d(&a, p);
    t32_call(COMPOBJ("COGETMALLOC", &f), &a);
    t32_free(p);
    return m;
}

u32 alloc16(u32 n, void **flat)
{
    T16ARGS a;
    u32 m = malloc16(), r;
    *flat = 0;
    if (!m)
        return 0;
    a.n = 0;
    t32_d(&a, n);
    t32_d(&a, m);
    r = call16m(m, 3, &a);              /* IMalloc::Alloc */
    if (r)
        *flat = (void *)t32_flat(r);
    return r;
}

void free16(u32 p16)
{
    T16ARGS a;
    u32 m;
    if (!p16 || !(m = malloc16()))
        return;
    a.n = 0;
    t32_d(&a, p16);
    t32_d(&a, m);
    call16m(m, 5, &a);                  /* IMalloc::Free */
}

u32 s16_from32(const wchar *w)
{
    char *a, *d;
    u32 n, p;
    if (!w)
        return 0;
    a = w2a(w);
    if (!a)
        return 0;
    n = t32_slen(a) + 1;
    p = alloc16(n, (void **)&d);
    if (p)
        t32_copy(d, a, n);
    t32_mfree(a);
    return p;
}

wchar *s32_from16(u32 p16)
{
    const char *a;
    wchar *w;
    u32 n, i;
    if (!p16)
        return 0;
    a = (const char *)t32_flat(p16);
    n = t32_slen(a);
    w = (wchar *)CoTaskMemAlloc((n + 1) * 2);
    if (w)
        for (i = 0; i <= n; i++)
            w[i] = (u8)a[i];
    free16(p16);
    return w;
}
