/*
 * ole32.c - w16's OLE32.DLL for its own Win32s (ARCHITECTURE.md 12.23a):
 * the functions that are not calls to 16-bit OLE 2 (gen_fn.c has those):
 * the Win32 task allocator, GUIDs and their strings, file times, streams
 * and lock bytes on Win32 global memory, class objects (32-bit
 * InprocServer32 DLLs first, then 16-bit OLE 2), media, icons.
 * W32ALL on 3.1 (W32ALL_LIBS=OLE32) gave the answers to bad arguments.
 */
#include "ole32i.h"

u32 __stdcall GetProcessHeap(void);
void *__stdcall HeapAlloc(u32, u32, u32);
void *__stdcall HeapReAlloc(u32, u32, void *, u32);
int __stdcall HeapFree(u32, u32, void *);
u32 __stdcall HeapSize(u32, u32, const void *);
u32 __stdcall GlobalAlloc(u32, u32);
u32 __stdcall GlobalReAlloc(u32, u32, u32);
u32 __stdcall GlobalFree(u32);
void *__stdcall GlobalLock(u32);
u32 __stdcall GlobalUnlock(u32);
u32 __stdcall GlobalSize(u32);
void __stdcall GetSystemTime(void *);
u32 __stdcall SystemTimeToFileTime(const void *, void *);
u32 __stdcall DosDateTimeToFileTime(u32, u32, void *);
u32 __stdcall FileTimeToDosDateTime(const void *, u16 *, u16 *);
u32 __stdcall LoadLibraryA(const char *);
u32 __stdcall FreeLibrary(u32);
void *__stdcall GetProcAddress(u32, const char *);
u32 __stdcall RegQueryValueA(u32, const char *, char *, s32 *);
u32 __stdcall DeleteObject(u32);
u32 __stdcall DeleteMetaFile(u32);
u32 __stdcall CopyMetaFileA(u32, const char *);

static const u8 IID_IUnknown[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const u8 IID_IClassFactory[16] = { 1, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const u8 IID_IMalloc[16] = { 2, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const u8 IID_IStream[16] = { 0xC, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const u8 IID_ILockBytes[16] = { 0xA, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };

static int guid_eq(const void *a, const void *b)
{
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    u32 i;
    for (i = 0; i < 16; i++)
        if (x[i] != y[i])
            return 0;
    return 1;
}

typedef u32 (__stdcall *M0)(void *);
#define VCALL0(o, i) ((M0)((void **)*(void **)(o))[i])(o)

/* ---- versions (3.1's Win32s: 23.730) ---- */

u32 __stdcall CoBuildVersion(void) { return 0x001702DAu; }
u32 __stdcall OleBuildVersion(void) { return 0x001702DAu; }

/* ---- the Win32 task allocator ---- */

void *__stdcall CoTaskMemAlloc(u32 n)
{
    return HeapAlloc(GetProcessHeap(), 0, n ? n : 1);
}

void __stdcall CoTaskMemFree(void *p)
{
    if (p)
        HeapFree(GetProcessHeap(), 0, p);
}

void *__stdcall CoTaskMemRealloc(void *p, u32 n)
{
    if (!p)
        return CoTaskMemAlloc(n);
    if (!n) {
        CoTaskMemFree(p);
        return 0;
    }
    return HeapReAlloc(GetProcessHeap(), 0, p, n);
}

/* IMalloc: QueryInterface, AddRef, Release, Alloc, Realloc, Free,
   GetSize, DidAlloc, HeapMinimize */
static u32 __stdcall m_qi(void *t, const void *iid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    if (iid && (guid_eq(iid, IID_IUnknown) || guid_eq(iid, IID_IMalloc))) {
        *ppv = t;
        return S_OK;
    }
    *ppv = 0;
    return E_NOINTERFACE;
}
static u32 __stdcall m_addref(void *t) { (void)t; return 1; }
static u32 __stdcall m_release(void *t) { (void)t; return 1; }
static void *__stdcall m_alloc(void *t, u32 n) { (void)t; return CoTaskMemAlloc(n); }
static void *__stdcall m_realloc(void *t, void *p, u32 n) { (void)t; return CoTaskMemRealloc(p, n); }
static void __stdcall m_free(void *t, void *p) { (void)t; CoTaskMemFree(p); }
static u32 __stdcall m_getsize(void *t, void *p) { (void)t; return p ? HeapSize(GetProcessHeap(), 0, p) : 0xFFFFFFFFu; }
static s32 __stdcall m_didalloc(void *t, void *p) { (void)t; return p ? -1 : 0; }
static void __stdcall m_heapmin(void *t) { (void)t; }

static const FP malloc_vt[9] = {
    (FP)m_qi, (FP)m_addref, (FP)m_release, (FP)m_alloc, (FP)m_realloc,
    (FP)m_free, (FP)m_getsize, (FP)m_didalloc, (FP)m_heapmin
};
static const FP *const task_malloc = malloc_vt;

u32 __stdcall CoGetMalloc(u32 ctx, void **pm)
{
    if (!pm)
        return E_INVALIDARG;
    if (ctx != 1) {                     /* MEMCTX_TASK only (0: E_INVALIDARG, 3.1's Win32s) */
        *pm = 0;
        return E_INVALIDARG;
    }
    *pm = (void *)&task_malloc;
    return S_OK;
}

/* ---- GUIDs and their strings: {XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX} ---- */

static void guid_str(const u8 *g, wchar *w)
{
    static const char hx[] = "0123456789ABCDEF";
    static const signed char order[16] = { 3, 2, 1, 0, -1, 5, 4, -1, 7, 6, -1, 8, 9, -1, 10, 11 };
    u32 i, k = 0;
    w[k++] = '{';
    for (i = 0; i < 16; i++) {
        if (order[i] < 0) {
            w[k++] = '-';
            continue;
        }
        w[k++] = hx[g[order[i]] >> 4];
        w[k++] = hx[g[order[i]] & 15];
    }
    for (i = 12; i < 16; i++) {
        w[k++] = hx[g[i] >> 4];
        w[k++] = hx[g[i] & 15];
    }
    w[k++] = '}';
    w[k] = 0;
}

static int hexv(wchar c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int str_guid(const wchar *w, u8 *g)
{
    static const u8 pos[16] = { 7, 5, 3, 1, 12, 10, 17, 15, 20, 22, 25, 27, 29, 31, 33, 35 };
    u32 i;
    if (wlen(w) != 38 || w[0] != '{' || w[9] != '-' || w[14] != '-' || w[19] != '-' ||
        w[24] != '-' || w[37] != '}')
        return 0;
    for (i = 0; i < 16; i++) {
        int h = hexv(w[pos[i]]), l = hexv(w[pos[i] + 1]);
        if (h < 0 || l < 0)
            return 0;
        g[i] = (u8)(h << 4 | l);
    }
    return 1;
}

s32 __stdcall StringFromGUID2(const void *g, wchar *buf, s32 cch)
{
    if (!g || !buf || cch < 39)
        return 0;
    guid_str((const u8 *)g, buf);
    return 39;
}

u32 __stdcall StringFromCLSID(const void *g, wchar **out)
{
    wchar *w;
    if (!g || !out)
        return E_INVALIDARG;
    w = (wchar *)CoTaskMemAlloc(39 * 2);
    if (!w) {
        *out = 0;
        return E_OUTOFMEMORY;
    }
    guid_str((const u8 *)g, w);
    *out = w;
    return S_OK;
}

u32 __stdcall StringFromIID(const void *g, wchar **out)
{
    return StringFromCLSID(g, out);
}

#define CO_E_CLASSSTRING 0x800401F3u

u32 __stdcall CLSIDFromProgID(const wchar *, void *);

u32 __stdcall CLSIDFromString(const wchar *s, void *g)
{
    if (!s || !g)
        return E_INVALIDARG;
    if (s[0] == '{')
        return str_guid(s, (u8 *)g) ? S_OK : CO_E_CLASSSTRING;
    return CLSIDFromProgID(s, g);       /* (a ProgID, as OLE 2 takes too) */
}

u32 __stdcall IIDFromString(const wchar *s, void *g)
{
    if (!s || !g)
        return E_INVALIDARG;
    return str_guid(s, (u8 *)g) ? S_OK : 0x800401F4u;  /* CO_E_IIDSTRING (3.1's Win32s) */
}

/* ---- file times ---- */

u32 __stdcall CoFileTimeNow(void *ft)
{
    u16 st[8];
    if (!ft)
        return E_INVALIDARG;
    GetSystemTime(st);
    SystemTimeToFileTime(st, ft);
    return S_OK;
}

u32 __stdcall CoDosDateTimeToFileTime(u32 date, u32 time, void *ft)
{
    return DosDateTimeToFileTime(date & 0xFFFFu, time & 0xFFFFu, ft);
}

u32 __stdcall CoFileTimeToDosDateTime(const void *ft, u16 *date, u16 *time)
{
    if (!ft || !date || !time)
        return 0;
    return FileTimeToDosDateTime(ft, date, time);
}

/* ---- streams and lock bytes on Win32 global memory ---- */

typedef struct {
    u32 h;                              /* the HGLOBAL */
    u32 size;                           /* the logical size */
    u32 refs;
    u32 del;                            /* free h with the last object */
} BLOCK;

typedef struct {
    const FP *vt;
    u32 refs;
    BLOCK *b;
    u32 pos;
} HSTM;

static BLOCK *block_new(u32 h, u32 del)
{
    BLOCK *b = (BLOCK *)t32_alloc(sizeof *b);
    if (!b)
        return 0;
    if (!h) {
        h = GlobalAlloc(0x2042, 0);     /* GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT */
        b->size = 0;
    } else
        b->size = GlobalSize(h);
    if (!h) {
        t32_mfree(b);
        return 0;
    }
    b->h = h;
    b->refs = 1;
    b->del = del;
    return b;
}

static void block_release(BLOCK *b)
{
    if (--b->refs)
        return;
    if (b->del)
        GlobalFree(b->h);
    t32_mfree(b);
}

static int block_room(BLOCK *b, u32 n)
{
    u32 h;
    if (GlobalSize(b->h) >= n)
        return 1;
    h = GlobalReAlloc(b->h, n, 2);      /* GMEM_MOVEABLE */
    if (!h)
        return 0;
    b->h = h;
    return 1;
}

static u32 block_read(BLOCK *b, u32 off, void *pv, u32 cb)
{
    u8 *p;
    if (off >= b->size)
        return 0;
    if (cb > b->size - off)
        cb = b->size - off;
    p = (u8 *)GlobalLock(b->h);
    if (p)
        t32_copy(pv, p + off, cb);
    GlobalUnlock(b->h);
    return p ? cb : 0;
}

static int block_write(BLOCK *b, u32 off, const void *pv, u32 cb)
{
    u8 *p;
    if (!block_room(b, off + cb))
        return 0;
    p = (u8 *)GlobalLock(b->h);
    if (!p)
        return 0;
    if (off > b->size)
        t32_zero(p + b->size, off - b->size);
    t32_copy(p + off, pv, cb);
    GlobalUnlock(b->h);
    if (off + cb > b->size)
        b->size = off + cb;
    return 1;
}

static int block_setsize(BLOCK *b, u32 n)
{
    if (!block_room(b, n))
        return 0;
    if (n > b->size) {
        u8 *p = (u8 *)GlobalLock(b->h);
        if (p)
            t32_zero(p + b->size, n - b->size);
        GlobalUnlock(b->h);
    }
    b->size = n;
    return 1;
}

static const FP hstm_vt[14];

static void *hstm_new(BLOCK *b)
{
    HSTM *s = (HSTM *)t32_alloc(sizeof *s);
    if (!s)
        return 0;
    s->vt = hstm_vt;
    s->refs = 1;
    s->b = b;
    s->pos = 0;
    return s;
}

static u32 __stdcall s_qi(HSTM *t, const void *iid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    if (iid && (guid_eq(iid, IID_IUnknown) || guid_eq(iid, IID_IStream))) {
        *ppv = t;
        t->refs++;
        return S_OK;
    }
    *ppv = 0;
    return E_NOINTERFACE;
}
static u32 __stdcall s_addref(HSTM *t) { return ++t->refs; }
static u32 __stdcall s_release(HSTM *t)
{
    u32 r = --t->refs;
    if (!r) {
        block_release(t->b);
        t32_mfree(t);
    }
    return r;
}
static u32 __stdcall s_read(HSTM *t, void *pv, u32 cb, u32 *pcb)
{
    u32 n = pv ? block_read(t->b, t->pos, pv, cb) : 0;
    t->pos += n;
    if (pcb)
        *pcb = n;
    return pv ? S_OK : E_POINTER;
}
static u32 __stdcall s_write(HSTM *t, const void *pv, u32 cb, u32 *pcb)
{
    if (pcb)
        *pcb = 0;
    if (!pv)
        return E_POINTER;
    if (!block_write(t->b, t->pos, pv, cb))
        return 0x80030070u;             /* STG_E_MEDIUMFULL */
    t->pos += cb;
    if (pcb)
        *pcb = cb;
    return S_OK;
}
static u32 __stdcall s_seek(HSTM *t, u32 lo, u32 hi, u32 origin, u32 *newpos)
{
    s32 base = origin == 0 ? 0 : origin == 1 ? (s32)t->pos : origin == 2 ? (s32)t->b->size : -1;
    s32 to = base + (s32)lo;
    if (base < 0)
        return 0x80030001u;             /* STG_E_INVALIDFUNCTION */
    if (to < 0 || (hi && hi != 0xFFFFFFFFu))
        return 0x80030019u;             /* STG_E_SEEKERROR */
    t->pos = (u32)to;
    if (newpos) {
        newpos[0] = t->pos;
        newpos[1] = 0;
    }
    return S_OK;
}
static u32 __stdcall s_setsize(HSTM *t, u32 lo, u32 hi)
{
    if (hi || !block_setsize(t->b, lo))
        return 0x80030070u;
    return S_OK;
}
static u32 __stdcall s_copyto(HSTM *t, void *dst, u32 lo, u32 hi, u32 *rd, u32 *wr)
{
    u8 buf[512];
    u32 left = hi ? 0xFFFFFFFFu : lo, nr = 0, nw = 0, r = S_OK;
    if (!dst)
        return E_POINTER;
    while (left) {
        u32 n = block_read(t->b, t->pos, buf, left < sizeof buf ? left : sizeof buf), w = 0;
        if (!n)
            break;
        t->pos += n;
        nr += n;
        left -= n;
        r = ((u32 (__stdcall *)(void *, const void *, u32, u32 *))((void **)*(void **)dst)[4])(dst, buf, n, &w);
        nw += w;
        if (r & 0x80000000u)
            break;
    }
    if (rd)
        rd[0] = nr, rd[1] = 0;
    if (wr)
        wr[0] = nw, wr[1] = 0;
    return r;
}
static u32 __stdcall s_commit(HSTM *t, u32 f) { (void)t; (void)f; return S_OK; }
static u32 __stdcall s_revert(HSTM *t) { (void)t; return S_OK; }
static u32 __stdcall s_lock(HSTM *t, u32 a, u32 b, u32 c, u32 d, u32 e)
{
    (void)t; (void)a; (void)b; (void)c; (void)d; (void)e;
    return 0x80030001u;                 /* STG_E_INVALIDFUNCTION: no locking */
}
static u32 __stdcall s_stat(HSTM *t, u32 *st, u32 flag)
{
    (void)flag;
    if (!st)
        return E_POINTER;
    t32_zero(st, 72);                   /* (the type 0, as 3.1's Win32s gives it) */
    st[2] = t->b->size;
    return S_OK;
}
static u32 __stdcall s_clone(HSTM *t, void **out)
{
    HSTM *c;
    if (!out)
        return E_POINTER;
    c = (HSTM *)hstm_new(t->b);
    *out = c;
    if (!c)
        return E_OUTOFMEMORY;
    t->b->refs++;
    c->pos = t->pos;
    return S_OK;
}

static const FP hstm_vt[14] = {
    (FP)s_qi, (FP)s_addref, (FP)s_release, (FP)s_read, (FP)s_write, (FP)s_seek,
    (FP)s_setsize, (FP)s_copyto, (FP)s_commit, (FP)s_revert, (FP)s_lock, (FP)s_lock,
    (FP)s_stat, (FP)s_clone
};

u32 __stdcall CreateStreamOnHGlobal(u32 h, u32 del, void **out)
{
    BLOCK *b;
    if (!out)
        return E_INVALIDARG;
    b = block_new(h, del);
    *out = b ? hstm_new(b) : 0;
    if (!*out) {
        if (b)
            block_release(b);
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

u32 __stdcall GetHGlobalFromStream(void *s, u32 *h)
{
    if (!s || !h || *(const FP **)s != hstm_vt)
        return E_INVALIDARG;
    *h = ((HSTM *)s)->b->h;
    return S_OK;
}

/* ILockBytes: QueryInterface, AddRef, Release, ReadAt, WriteAt, Flush,
   SetSize, LockRegion, UnlockRegion, Stat */
typedef struct {
    const FP *vt;
    u32 refs;
    BLOCK *b;
} HLB;

static u32 __stdcall l_qi(HLB *t, const void *iid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    if (iid && (guid_eq(iid, IID_IUnknown) || guid_eq(iid, IID_ILockBytes))) {
        *ppv = t;
        t->refs++;
        return S_OK;
    }
    *ppv = 0;
    return E_NOINTERFACE;
}
static u32 __stdcall l_addref(HLB *t) { return ++t->refs; }
static u32 __stdcall l_release(HLB *t)
{
    u32 r = --t->refs;
    if (!r) {
        block_release(t->b);
        t32_mfree(t);
    }
    return r;
}
static u32 __stdcall l_readat(HLB *t, u32 lo, u32 hi, void *pv, u32 cb, u32 *pcb)
{
    u32 n = pv && !hi ? block_read(t->b, lo, pv, cb) : 0;
    if (pcb)
        *pcb = n;
    return pv ? S_OK : E_POINTER;
}
static u32 __stdcall l_writeat(HLB *t, u32 lo, u32 hi, const void *pv, u32 cb, u32 *pcb)
{
    if (pcb)
        *pcb = 0;
    if (!pv)
        return E_POINTER;
    if (hi || !block_write(t->b, lo, pv, cb))
        return 0x80030070u;
    if (pcb)
        *pcb = cb;
    return S_OK;
}
static u32 __stdcall l_flush(HLB *t) { (void)t; return S_OK; }
static u32 __stdcall l_setsize(HLB *t, u32 lo, u32 hi)
{
    return hi || !block_setsize(t->b, lo) ? 0x80030070u : S_OK;
}
static u32 __stdcall l_lock(HLB *t, u32 a, u32 b, u32 c, u32 d, u32 e)
{
    (void)t; (void)a; (void)b; (void)c; (void)d; (void)e;
    return 0x80030001u;
}
static u32 __stdcall l_stat(HLB *t, u32 *st, u32 flag)
{
    (void)flag;
    if (!st)
        return E_POINTER;
    t32_zero(st, 72);
    st[1] = 3;                          /* STGTY_LOCKBYTES */
    st[2] = t->b->size;
    return S_OK;
}

static const FP hlb_vt[10] = {
    (FP)l_qi, (FP)l_addref, (FP)l_release, (FP)l_readat, (FP)l_writeat, (FP)l_flush,
    (FP)l_setsize, (FP)l_lock, (FP)l_lock, (FP)l_stat
};

u32 __stdcall CreateILockBytesOnHGlobal(u32 h, u32 del, void **out)
{
    HLB *l;
    BLOCK *b;
    if (!out)
        return E_INVALIDARG;
    *out = 0;
    b = block_new(h, del);
    if (!b)
        return E_OUTOFMEMORY;
    l = (HLB *)t32_alloc(sizeof *l);
    if (!l) {
        block_release(b);
        return E_OUTOFMEMORY;
    }
    l->vt = hlb_vt;
    l->refs = 1;
    l->b = b;
    *out = l;
    return S_OK;
}

u32 __stdcall GetHGlobalFromILockBytes(void *l, u32 *h)
{
    if (!l || !h || *(const FP **)l != hlb_vt)
        return E_INVALIDARG;
    *h = ((HLB *)l)->b->h;
    return S_OK;
}

/* ---- class objects: a 32-bit InprocServer32 DLL first (Win32s: Win32
   objects in Win32 DLLs), then 16-bit OLE 2 (its servers, and the class
   objects Win32 programs registered: twins come back as themselves) ---- */

u32 __stdcall CoGetClassObject16(const void *, u32, u32, const void *, void **);
void __stdcall CoFreeAllLibraries16(void);
void __stdcall CoFreeUnusedLibraries16(void);

typedef struct DLL {
    u32 h;
    struct DLL *next;
} DLL;

static DLL *dlls;

static u32 inproc32(const void *clsid, const void *iid, void **ppv)
{
    typedef u32 (__stdcall *GCO)(const void *, const void *, void **);
    char key[64], path[260];
    wchar w[40];
    s32 n = sizeof path;
    u32 i, h;
    GCO gco;
    DLL *d;
    guid_str((const u8 *)clsid, w);
    t32_copy(key, "CLSID\\", 6);
    for (i = 0; i < 38; i++)
        key[6 + i] = (char)w[i];
    t32_copy(key + 44, "\\InprocServer32", 16);
    if (RegQueryValueA(0x80000000u, key, path, &n) || !path[0])
        return 0x80040154u;             /* REGDB_E_CLASSNOTREG */
    h = LoadLibraryA(path);
    if (!h)
        return 0x800401F9u;             /* CO_E_ERRORINDLL */
    gco = (GCO)GetProcAddress(h, "DllGetClassObject");
    if (!gco) {
        FreeLibrary(h);
        return 0x800401F9u;
    }
    for (d = dlls; d && d->h != h; d = d->next)
        ;
    if (!d && (d = (DLL *)t32_alloc(sizeof *d)) != 0) {
        d->h = h;
        d->next = dlls;
        dlls = d;
    } else if (d)
        FreeLibrary(h);                 /* (loaded already: one reference kept) */
    return gco(clsid, iid, ppv);
}

u32 __stdcall CoGetClassObject(const void *clsid, u32 ctx, void *reserved, const void *iid, void **ppv)
{
    u32 r;
    (void)reserved;
    if (!clsid || !iid || !ppv)
        return E_INVALIDARG;
    *ppv = 0;
    if (ctx & 1) {                      /* CLSCTX_INPROC_SERVER */
        r = inproc32(clsid, iid, ppv);
        if (!(r & 0x80000000u))
            return r;
    }
    return CoGetClassObject16(clsid, ctx, 0, iid, ppv);
}

u32 __stdcall CoCreateInstance(const void *clsid, void *outer, u32 ctx, const void *iid, void **ppv)
{
    typedef u32 (__stdcall *CI)(void *, void *, const void *, void **);
    void *cf = 0;
    u32 r;
    if (!clsid || !iid || !ppv)
        return E_INVALIDARG;
    *ppv = 0;
    r = CoGetClassObject(clsid, ctx, 0, IID_IClassFactory, &cf);
    if (r & 0x80000000u)
        return r;
    r = ((CI)((void **)*(void **)cf)[3])(cf, outer, iid, ppv);
    VCALL0(cf, 2);
    return r;
}

u32 __stdcall CoLoadLibrary(const wchar *name, u32 autofree)
{
    char *a = w2a(name);
    u32 h = LoadLibraryA(a);
    (void)autofree;
    t32_mfree(a);
    return h;
}

void __stdcall CoFreeLibrary(u32 h)
{
    if (h)
        FreeLibrary(h);
}

void __stdcall CoFreeAllLibraries(void)
{
    DLL *d, *n;
    for (d = dlls; d; d = n) {
        n = d->next;
        FreeLibrary(d->h);
        t32_mfree(d);
    }
    dlls = 0;
    CoFreeAllLibraries16();
}

void __stdcall CoFreeUnusedLibraries(void)
{
    typedef u32 (__stdcall *CU)(void);
    DLL **pp = &dlls, *d;
    while ((d = *pp) != 0) {
        CU cu = (CU)GetProcAddress(d->h, "DllCanUnloadNow");
        if (cu && cu() == S_OK) {
            *pp = d->next;
            FreeLibrary(d->h);
            t32_mfree(d);
        } else
            pp = &d->next;
    }
    CoFreeUnusedLibraries16();
}

/* ---- what Win32s answers without 16-bit OLE 2 (W32ALL on 3.1) ---- */

u32 __stdcall CoGetStandardMarshal(const void *iid, void *unk, u32 dest, void *pv, u32 fl, void **out)
{
    (void)dest; (void)pv; (void)fl;
    if (!iid || !unk || !out)
        return E_INVALIDARG;
    *out = 0;
    return E_NOTIMPL;                   /* (no IMarshal crosses: UNVERIFIED Win32s's) */
}

u32 __stdcall CoCreateFreeThreadedMarshaler(void *a, void **b) { (void)a; (void)b; return E_NOTIMPL; }
u32 __stdcall CoGetInterfaceAndReleaseStream(void *a, const void *b, void **c) { (void)a; (void)b; (void)c; return E_NOTIMPL; }
u32 __stdcall CoMarshalInterThreadInterfaceInStream(const void *a, void *b, void **c) { (void)a; (void)b; (void)c; return E_NOTIMPL; }

/* ---- media ---- */

u32 __stdcall ReleaseStgMedium(void *m)
{
    u32 *s = (u32 *)m, ty, u, unk;
    if (!s)
        return 0;
    ty = s[0];
    u = s[1];
    unk = s[2];
    switch (ty) {
    case 1:                             /* TYMED_HGLOBAL */
        if (!unk && u)
            GlobalFree(u);
        break;
    case 2:                             /* TYMED_FILE */
        if (!unk)
            CoTaskMemFree((void *)u);
        break;
    case 4:                             /* TYMED_ISTREAM */
    case 8:                             /* TYMED_ISTORAGE */
        if (u)
            VCALL0((void *)u, 2);
        break;
    case 16:                            /* TYMED_GDI */
        if (!unk && u)
            DeleteObject(u);
        break;
    case 32:                            /* TYMED_MFPICT */
        if (!unk && u) {
            u32 *p = (u32 *)GlobalLock(u);
            if (p)
                DeleteMetaFile(p[3]);
            GlobalUnlock(u);
            GlobalFree(u);
        }
        break;
    }
    if (unk)
        VCALL0((void *)unk, 2);
    s[0] = 0;
    s[1] = 0;
    s[2] = 0;
    return 0;
}

u32 __stdcall OleDuplicateData(u32 h, u32 cf, u32 flags)
{
    u32 n, d;
    void *s, *p;
    if (!h)
        return 0;
    if (cf == 2 || cf == 9 || cf == 0x82)
        return 0;                       /* (bitmaps, palettes: UNVERIFIED Win32s's) */
    n = GlobalSize(h);
    d = GlobalAlloc(flags ? flags : 0x2042, n);
    s = GlobalLock(h);
    p = d ? GlobalLock(d) : 0;
    if (s && p)
        t32_copy(p, s, n);
    if (p)
        GlobalUnlock(d);
    GlobalUnlock(h);
    if (d && cf == 3) {                 /* CF_METAFILEPICT: the metafile too */
        u32 *m = (u32 *)GlobalLock(d);
        if (m)
            m[3] = CopyMetaFileA(m[3], 0);
        GlobalUnlock(d);
    }
    return d;
}

/* ---- icons: 16-bit OLE 2's METAFILEPICT blocks made Win32's ---- */

u32 __stdcall OleGetIconOfClass16(const void *, const wchar *, u32);
u32 __stdcall OleGetIconOfFile16(const wchar *, u32);
u32 __stdcall OleMetafilePictFromIconAndLabel16(u32, const wchar *, const wchar *, u32);

static u32 mfp32(u32 h16)
{
    u32 h = t32_mfp32_from16(h16);
    t32_g16_free(h16);
    return h;
}

u32 __stdcall OleGetIconOfClass(const void *clsid, const wchar *label, u32 usetype)
{
    return mfp32(OleGetIconOfClass16(clsid, label, usetype));
}

u32 __stdcall OleGetIconOfFile(const wchar *file, u32 uselabel)
{
    return mfp32(OleGetIconOfFile16(file, uselabel));
}

u32 __stdcall OleMetafilePictFromIconAndLabel(u32 icon, const wchar *label, const wchar *src, u32 idx)
{
    return mfp32(OleMetafilePictFromIconAndLabel16(icon, label, src, idx));
}

/* ---- what Win32s checks before 16-bit OLE 2 sees it (W32ALL on 3.1:
   null arguments) ---- */

void __stdcall SetLastError(u32);
u32 __stdcall OleSaveToStream16(void *, void *);
u32 __stdcall GetClassFile16(const wchar *, void *);
u32 __stdcall RevokeDragDrop16(u32);

u32 __stdcall OleSaveToStream(void *ps, void *stm)
{
    if (!ps || !stm)
        return E_INVALIDARG;            /* (16-bit OLE2 faults on them) */
    return OleSaveToStream16(ps, stm);
}

u32 __stdcall GetClassFile(const wchar *name, void *clsid)
{
    if (!name || !clsid) {
        SetLastError(0x57);
        return E_INVALIDARG;
    }
    return GetClassFile16(name, clsid);
}

u32 __stdcall RevokeDragDrop(u32 hwnd)
{
    if (!hwnd)
        SetLastError(0x57);
    return RevokeDragDrop16(hwnd);
}

/* ---- OLE 1 streams (OleConvert*): the program's OLESTREAM given a
   16-bit twin {vtable16; Get; Put; the Win32 stream} for the call, its
   Get and Put PASCAL (OLE 1's callbacks, as OLECLI32's) ---- */

extern IFDESC if_IStorage;

typedef struct {
    u32 vtbl16;
    u32 get16, put16;
    u32 s32;
} OSTM;

typedef u32 (__stdcall *STMIO)(u32, void *, u32);

static u32 ostm_io(u32 shi, u32 slo, u32 bhi, u32 blo, u32 nhi, u32 nlo, int put)
{
    OSTM *s = (OSTM *)t32_flat((shi << 16) | slo);
    if (!s || !s->s32)
        return 0;
    return ((STMIO)((u32 *)*(u32 *)s->s32)[put])(s->s32, (void *)t32_flat((bhi << 16) | blo),
                                                (nhi << 16) | nlo);
}

static u32 __stdcall ostm_get(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { return ostm_io(a, b, c, d, e, f, 0); }
static u32 __stdcall ostm_put(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { return ostm_io(a, b, c, d, e, f, 1); }

static u32 ostm16(OSTM *s, u32 s32)
{
    static u32 g, p;
    u32 p16;
    if (!g) {
        g = t32_cb((u32)ostm_get, 6, T32_CB_WORDS);
        p = t32_cb((u32)ostm_put, 6, T32_CB_WORDS);
    }
    p16 = t32_ptr(s, sizeof *s);
    s->vtbl16 = p16 + 4;
    s->get16 = g;
    s->put16 = p;
    s->s32 = s32;
    return p16;
}

u32 __stdcall OleConvertIStorageToOLESTREAM(void *stg, u32 stream)
{
    static u32 f;
    T16ARGS a;
    OSTM os;
    void *t;
    u32 p, ps, r;
    if (!stg || !stream)
        return E_INVALIDARG;
    if (!OLE2("OLECONVERTISTORAGETOOLESTREAM", &f))
        return E_NOTIMPL;
    p = in16(stg, &if_IStorage, &t);
    if (!p)
        return E_INVALIDARG;
    ps = ostm16(&os, stream);
    a.n = 0;
    t32_d(&a, p);
    t32_d(&a, ps);
    r = hr32(t32_call(f, &a));
    t32_free(ps);
    in16_done(t);
    return r;
}

u32 __stdcall OleConvertOLESTREAMToIStorage(u32 stream, void *stg, const u32 *td)
{
    static u32 f;
    T16ARGS a;
    OSTM os;
    void *t;
    u32 p, ps, pt = 0, r;
    if (!stream || !stg)
        return E_INVALIDARG;
    if (!OLE2("OLECONVERTOLESTREAMTOISTORAGE", &f))
        return E_NOTIMPL;
    p = in16(stg, &if_IStorage, &t);
    if (!p)
        return E_INVALIDARG;
    ps = ostm16(&os, stream);
    if (td)
        pt = t32_ptr(td, td[0] ? td[0] : 4);
    a.n = 0;
    t32_d(&a, ps);
    t32_d(&a, p);
    t32_d(&a, pt);
    r = hr32(t32_call(f, &a));
    t32_free(pt);
    t32_free(ps);
    in16_done(t);
    return r;
}

u32 __stdcall OleConvertIStorageToOLESTREAMEx(void *stg, u32 cf, s32 w, s32 h, u32 size, void *med,
                                              u32 stream)
{
    static u32 f;
    T16ARGS a;
    OSTM os;
    u8 m16[12];
    void *t, *mt = 0;
    u32 p, ps, pm = 0, r;
    if (!stg || !stream)
        return E_INVALIDARG;
    if (!OLE2("OLECONVERTISTORAGETOOLESTREAMEX", &f))
        return E_NOTIMPL;
    p = in16(stg, &if_IStorage, &t);
    if (!p)
        return E_INVALIDARG;
    ps = ostm16(&os, stream);
    if (med) {
        STGMEDIUM_in16(m16, med, 0, &mt);
        pm = t32_ptr(m16, 12);
    }
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, cf);
    t32_d(&a, w);
    t32_d(&a, h);
    t32_d(&a, size);
    t32_d(&a, pm);
    t32_d(&a, ps);
    r = hr32(t32_call(f, &a));
    t32_free(pm);
    if (med)
        medium_after16(mt, 0, med);
    t32_free(ps);
    in16_done(t);
    return r;
}

u32 __stdcall OleConvertOLESTREAMToIStorageEx(u32 stream, void *stg, u16 *cf, s32 *w, s32 *h,
                                              u32 *size, void *med)
{
    static u32 f;
    T16ARGS a;
    OSTM os;
    u8 m16[12];
    void *t;
    u32 p, ps, pc, pw, ph, pz, pm, r;
    if (!stream || !stg)
        return E_INVALIDARG;
    if (!OLE2("OLECONVERTOLESTREAMTOISTORAGEEX", &f))
        return E_NOTIMPL;
    p = in16(stg, &if_IStorage, &t);
    if (!p)
        return E_INVALIDARG;
    ps = ostm16(&os, stream);
    t32_zero(m16, 12);
    pc = cf ? t32_ptr(cf, 2) : 0;
    pw = w ? t32_ptr(w, 4) : 0;
    ph = h ? t32_ptr(h, 4) : 0;
    pz = size ? t32_ptr(size, 4) : 0;
    pm = med ? t32_ptr(m16, 12) : 0;
    a.n = 0;
    t32_d(&a, ps);
    t32_d(&a, p);
    t32_d(&a, pc);
    t32_d(&a, pw);
    t32_d(&a, ph);
    t32_d(&a, pz);
    t32_d(&a, pm);
    r = hr32(t32_call(f, &a));
    t32_free(pc);
    t32_free(pw);
    t32_free(ph);
    t32_free(pz);
    t32_free(pm);
    if (med && !(r & 0x80000000u))
        STGMEDIUM_out32(med, m16);
    t32_free(ps);
    in16_done(t);
    return r;
}

/* ---- the DLL's entry ---- */
u32 __stdcall ole32_entry(u32 inst, u32 reason, u32 reserved)
{
    (void)inst; (void)reason; (void)reserved;
    return 1;
}
