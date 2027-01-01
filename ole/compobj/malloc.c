/**
 * @file malloc.c
 * @brief Memory: the standard IMalloc of a task and the shared one, and the
 *        helpers that go by a context.
 *
 * An allocator has arenas: global blocks with a local heap in each, so that a
 * far pointer names its arena by its selector. An arena grows as KERNEL grows a
 * local heap; what fits in none gets a new one. A task's arenas are the task's
 * and go with it; the shared ones are the library's.
 */
#include "co.h"

#define SIGNATURE   0x4D445453L         /* "STDM" */
#define HDR_AT      0x10                /* the header's offset in the arena */
#define HEAP_AT     0x22                /* and the heap's */
#define ARENA       0x1000              /* an arena's size at first */
#define ARENA_EXTRA 0x80                /* what one for a big block has besides */
#define MOST        0xFF7EL             /* the biggest block (3.1's) */
#define LINEAR_BASE 0x10000L            /* Win32s's linear addresses count from here */

#pragma pack(push, 1)
typedef struct ARENAHDR {
    DWORD sig;
    HTASK owner;                        /* 0: shared */
    struct ARENAHDR FAR *next;
    DWORD linear, limit;
} ARENAHDR;
#pragma pack(pop)
typedef ARENAHDR FAR *LPARENA;

/** An allocator, in its own first arena. */
typedef struct MAL {
    const IMALVTBL FAR *v;
    DWORD refs;
    DWORD ctx;
    LPARENA arenas;
} MAL;
typedef MAL FAR *LPSTD;

static LPMAL shared;                    /* the library holds one reference */

/** @brief Makes an arena. @param room what one block in it needs @return its
 *         header, or NULL */
static LPARENA arena_new(DWORD ctx, WORD room)
{
    WORD size = room < ARENA - ARENA_EXTRA ? ARENA : room + ARENA_EXTRA;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | (ctx == CTX_SHARED ? GMEM_DDESHARE : 0), size);
    LPARENA a;
    WORD seg;
    if (!h)
        return NULL;
    seg = SELECTOROF(GlobalLock(h));
    if (!seg || !seg_init(seg, HEAP_AT, size - 1)) {
        GlobalUnlock(h);
        GlobalFree(h);
        return NULL;
    }
    GlobalFix(h);                       /* (its linear address is told: SHRALLOC) */
    a = MAKELP(seg, HDR_AT);
    a->sig = SIGNATURE;
    a->owner = ctx == CTX_SHARED ? 0 : GetCurrentTask();
    a->next = NULL;
    a->linear = GetSelectorBase(seg) + LINEAR_BASE;
    a->limit = GetSelectorLimit(seg);
    return a;
}

static void arena_free(LPARENA a)
{
    HGLOBAL h = (HGLOBAL)LOWORD(GlobalHandle(SELECTOROF(a)));
    a->sig = 0;
    GlobalUnfix(h);
    GlobalUnlock(h);
    GlobalFree(h);
}

/** @brief The arena a block is from. @return NULL if it is none of m's */
static LPARENA arena_of(LPSTD m, const void FAR *p)
{
    LPARENA a;
    if (OFFSETOF(p) <= HEAP_AT)
        return NULL;
    for (a = m->arenas; a; a = a->next)
        if (SELECTOROF(a) == SELECTOROF(p))
            return a;
    return NULL;
}

static HRES METHOD mal_query(LPMAL t, RGUID iid, void FAR * FAR *pp)
{
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    if (!ISEQUALGUID(iid, &IID_IUNKNOWN) && !ISEQUALGUID(iid, &IID_IMALLOC))
        return E_NOINTERFACE;
    *pp = t;
    t->v->AddRef(t);
    return S_OK;
}

static DWORD METHOD mal_addref(LPMAL t)
{
    return ++((LPSTD)t)->refs;
}

static DWORD METHOD mal_release(LPMAL t)
{
    LPSTD m = (LPSTD)t;
    LPARENA a = m->arenas, next, own = NULL;
    if (--m->refs)
        return m->refs;
    /* its own arena last */
    for (; a; a = next) {
        next = a->next;
        if (SELECTOROF(a) == SELECTOROF(m))
            own = a;
        else
            arena_free(a);
    }
    if (own)
        arena_free(own);
    return 0;
}

static void FAR *METHOD mal_alloc(LPMAL t, DWORD cb)
{
    LPSTD m = (LPSTD)t;
    LPARENA a;
    WORD p;
    if (cb > MOST)
        return NULL;
    if (cb < 2)
        cb = 2;                         /* (Alloc(0) gives a block) */
    for (a = m->arenas; a; a = a->next) {
        p = seg_alloc(SELECTOROF(a), (WORD)cb);
        if (p)
            return MAKELP(SELECTOROF(a), p);
    }
    a = arena_new(m->ctx, (WORD)cb);
    if (!a)
        return NULL;
    a->next = m->arenas;
    m->arenas = a;
    p = seg_alloc(SELECTOROF(a), (WORD)cb);
    return p ? MAKELP(SELECTOROF(a), p) : NULL;
}

static void METHOD mal_free(LPMAL t, void FAR *p)
{
    if (p && arena_of((LPSTD)t, p))
        seg_free(SELECTOROF(p), OFFSETOF(p));
}

static DWORD METHOD mal_getsize(LPMAL t, void FAR *p)
{
    if (!p)
        return 0xFFFFFFFFL;
    return arena_of((LPSTD)t, p) ? seg_size(SELECTOROF(p), OFFSETOF(p)) : 0;
}

static void FAR *METHOD mal_realloc(LPMAL t, void FAR *p, DWORD cb)
{
    void FAR *to;
    WORD h, had;
    if (!p)
        return mal_alloc(t, cb);
    if (!cb) {
        mal_free(t, p);
        return NULL;
    }
    if (cb > MOST || !arena_of((LPSTD)t, p))
        return NULL;
    h = seg_realloc(SELECTOROF(p), OFFSETOF(p), (WORD)cb);
    if (h)
        return MAKELP(SELECTOROF(p), h);
    to = mal_alloc(t, cb);
    if (!to)
        return NULL;
    had = seg_size(SELECTOROF(p), OFFSETOF(p));
    mem_copy(to, p, had < (WORD)cb ? had : (WORD)cb);
    mal_free(t, p);
    return to;
}

static int METHOD mal_didalloc(LPMAL t, void FAR *p)
{
    if (!p)
        return -1;
    return arena_of((LPSTD)t, p) && seg_size(SELECTOROF(p), OFFSETOF(p)) != 0;
}

static void METHOD mal_minimize(LPMAL t)
{
    (void)t;
}

static const IMALVTBL mal_vtbl = {
    mal_query, mal_addref, mal_release, mal_alloc, mal_realloc, mal_free, mal_getsize, mal_didalloc, mal_minimize
};

/** @brief COMPOBJ.71: an allocator of one's own. */
HRES API COCREATESTANDARDMALLOC(DWORD ctx, LPMAL FAR *pp)
{
    LPARENA a;
    LPSTD m;
    WORD p;
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    if (ctx != CTX_TASK && ctx != CTX_SHARED)
        return E_INVALIDARG;
    a = arena_new(ctx, 0);
    if (!a)
        return E_OUTOFMEMORY;
    p = seg_alloc(SELECTOROF(a), sizeof *m);
    if (!p) {
        arena_free(a);
        return E_OUTOFMEMORY;
    }
    m = MAKELP(SELECTOROF(a), p);
    m->v = &mal_vtbl;
    m->refs = 1;
    m->ctx = ctx;
    m->arenas = a;
    *pp = (LPMAL)m;
    return S_OK;
}

/** @brief The shared allocator, made when first asked for. */
LPMAL shared_malloc(void)
{
    if (!shared)
        COCREATESTANDARDMALLOC(CTX_SHARED, &shared);
    return shared;
}

/** @brief The library goes. */
void malloc_exit(void)
{
    if (shared)
        shared->v->Release(shared);
    shared = NULL;
}

/** @brief An allocator by its context, not counted. @return NULL: none */
static LPMAL by_ctx(DWORD ctx)
{
    LPETASK t;
    if (ctx == CTX_SHARED)
        return shared_malloc();
    t = ctx == CTX_TASK ? task_rec() : NULL;
    return t ? t->task : NULL;
}

/** @brief COMPOBJ.4. The caller releases it. */
HRES API COGETMALLOC(DWORD ctx, LPMAL FAR *pp)
{
    LPMAL m;
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    if (ctx != CTX_TASK && ctx != CTX_SHARED)
        return E_INVALIDARG;
    m = by_ctx(ctx);
    if (!m)
        return ctx == CTX_SHARED ? E_OUTOFMEMORY : CO_E_NOTINITIALIZED;
    m->v->AddRef(m);
    *pp = m;
    return S_OK;
}

/** @brief COMPOBJ.150: whose memory a pointer is. */
DWORD API COMEMCTXOF(const void FAR *p)
{
    LPETASK t = task_rec();
    if (!p)
        return CTX_UNKNOWN;
    if (t && t->task->v->DidAlloc(t->task, (void FAR *)p) == 1)
        return CTX_TASK;
    if (shared && shared->v->DidAlloc(shared, (void FAR *)p) == 1)
        return CTX_SHARED;
    return CTX_UNKNOWN;
}

/** @brief COMPOBJ.151. @param same for CTX_SAME, a block whose context it is */
void FAR *API COMEMALLOC(DWORD cb, DWORD ctx, const void FAR *same)
{
    LPMAL m = by_ctx(ctx == CTX_SAME ? COMEMCTXOF(same) : ctx);
    return m ? m->v->Alloc(m, cb) : NULL;
}

/** @brief COMPOBJ.152. */
void API COMEMFREE(void FAR *p, DWORD ctx)
{
    LPMAL m;
    if (!p)
        return;
    m = by_ctx(ctx == CTX_UNKNOWN || ctx == CTX_SAME ? COMEMCTXOF(p) : ctx);
    if (m)
        m->v->Free(m, p);
}

/** @brief COMPOBJ.149, 158 and 166: operator new and delete. */
void API DELETE16(void FAR *p)
{
    COMEMFREE(p, CTX_UNKNOWN);
}

void FAR *API OPNEW16(DWORD cb)
{
    return COMEMALLOC(cb, CTX_TASK, NULL);
}

void API OPDELETE16(void FAR *p)
{
    COMEMFREE(p, CTX_TASK);
}

/* ---- the shared allocator for 32-bit programs: blocks by their linear address
   as Win32s counts it; 0 a bad one, FFFFFFFFh stands for NULL ---- */

#define SHR_NULL 0xFFFFFFFFL

static DWORD to_linear(const void FAR *p)
{
    return p ? GetSelectorBase(SELECTOROF(p)) + LINEAR_BASE + OFFSETOF(p) : 0;
}

/** @brief The block at a linear address. @return NULL if the allocator has no
 *         arena there */
static void FAR *from_linear(LPMAL m, DWORD at)
{
    LPARENA a;
    for (a = ((LPSTD)m)->arenas; a; a = a->next) {
        DWORD base = GetSelectorBase(SELECTOROF(a)) + LINEAR_BASE;
        if (at >= base && at - base <= GetSelectorLimit(SELECTOROF(a)))
            return MAKELP(SELECTOROF(a), (WORD)(at - base));
    }
    return NULL;
}

LPMAL API SHRCREATE(void)
{
    LPMAL m = shared_malloc();
    if (m)
        m->v->AddRef(m);
    return m;
}

void API SHRDESTROY(LPMAL m)
{
    (void)m;
}

DWORD API SHRADDREF(LPMAL m)
{
    return m->v->AddRef(m);
}

DWORD API SHRRELEASE(LPMAL m)
{
    return m->v->Release(m);
}

DWORD API SHRALLOC(LPMAL m, DWORD cb)
{
    return to_linear(m->v->Alloc(m, cb));
}

DWORD API SHRREALLOC(LPMAL m, DWORD at, DWORD cb)
{
    void FAR *p = at == SHR_NULL ? NULL : from_linear(m, at);
    if (!p && at != SHR_NULL)
        return 0;
    return to_linear(m->v->Realloc(m, p, cb));
}

void API SHRFREE(LPMAL m, DWORD at)
{
    if (at != SHR_NULL)
        m->v->Free(m, from_linear(m, at));
}

DWORD API SHRGETSIZE(LPMAL m, DWORD at)
{
    void FAR *p = at == SHR_NULL ? NULL : from_linear(m, at);
    return !p && at != SHR_NULL ? 0 : m->v->GetSize(m, p);
}

int API SHRDIDALLOC(LPMAL m, DWORD at)
{
    void FAR *p = at == SHR_NULL ? NULL : from_linear(m, at);
    return !p && at != SHR_NULL ? 0 : m->v->DidAlloc(m, p);
}

/* ---- blocks for the packets between tasks: a global block each, its handle
   before it ---- */

/** @brief COMPOBJ.167. */
void FAR *API LRPC_SHAREDMEMALLOC(DWORD cb)
{
    HGLOBAL h = cb > 0xFFF0L ? 0 : GlobalAlloc(GMEM_DDESHARE | GHND, cb + 2);
    WORD FAR *p;
    if (!h)
        return NULL;
    GlobalFix(h);
    p = (WORD FAR *)GlobalLock(h);
    *p = (WORD)h;
    return p + 1;
}

/** @brief COMPOBJ.170. */
void API LRPC_SHAREDMEMFREE(void FAR *p)
{
    HGLOBAL h;
    if (!p)
        return;
    h = (HGLOBAL)((WORD FAR *)p)[-1];
    GlobalUnfix(h);
    GlobalUnlock(h);
    GlobalFree(h);
}

/** @brief COMPOBJ.116. @return NULL if it cannot be; the block is then as it was */
void FAR *API LRPC_SHAREDMEMREALLOC(void FAR *p, DWORD cb)
{
    HGLOBAL h, to;
    WORD FAR *q;
    if (!p || cb > 0xFFF0L)
        return NULL;
    h = (HGLOBAL)((WORD FAR *)p)[-1];
    GlobalUnfix(h);
    GlobalUnlock(h);
    to = GlobalReAlloc(h, cb + 2, GHND);
    q = (WORD FAR *)GlobalLock(to ? to : h);
    GlobalFix(to ? to : h);
    if (!to)
        return NULL;
    *q = (WORD)to;
    return q + 1;
}
