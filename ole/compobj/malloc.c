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

/**
 * @brief Makes an arena: a global block with a local heap in it, fixed in
 * linear memory as its linear address is told to 32-bit programs.
 * @param ctx CTX_TASK for the running task's, CTX_SHARED for one all tasks can
 *         use
 * @param room the bytes the largest block in it will need, 0 for an arena of
 *         the usual size
 * @return the arena's header, or NULL when there is no memory
 */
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

/**
 * @brief Gives an arena's global block back to KERNEL, and all blocks in it
 * with it.
 * @param a the arena's header; not usable afterwards
 */
static void arena_free(LPARENA a)
{
    HGLOBAL h = (HGLOBAL)LOWORD(GlobalHandle(SELECTOROF(a)));
    a->sig = 0;
    GlobalUnfix(h);
    GlobalUnlock(h);
    GlobalFree(h);
}

/**
 * @brief Finds the arena of an allocator that a block is in, by the block's
 * selector.
 * @param m the allocator
 * @param p the block
 * @return the arena's header, or NULL when the block is from none of this
 *         allocator's arenas
 */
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

/**
 * @brief IMalloc's QueryInterface: gives out IUnknown and IMalloc.
 * @param t the allocator
 * @param iid the interface asked for
 * @param pp receives the allocator, counted once more, or NULL
 * @return S_OK, E_NOINTERFACE, or E_INVALIDARG when pp cannot be written to
 */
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

/**
 * @brief IMalloc's AddRef: counts one more user.
 * @param t the allocator
 * @return the new count
 */
static DWORD METHOD mal_addref(LPMAL t)
{
    return ++((LPSTD)t)->refs;
}

/**
 * @brief IMalloc's Release: counts one user less, and frees all arenas with the
 * last. The arena the allocator itself is in goes last.
 * @param t the allocator
 * @return the new count, 0 when the allocator is gone
 */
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

/**
 * @brief IMalloc's Alloc: a block from the first arena that has room, or from a
 * new one.
 * @param t the allocator
 * @param cb the bytes wanted; 0 and 1 give a block of 2
 * @return the block, not cleared, or NULL when there is no memory or cb is more
 *         than one segment holds
 */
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

/**
 * @brief IMalloc's Free. A block that is not this allocator's is left alone.
 * @param t the allocator
 * @param p the block, may be NULL
 */
static void METHOD mal_free(LPMAL t, void FAR *p)
{
    if (p && arena_of((LPSTD)t, p))
        seg_free(SELECTOROF(p), OFFSETOF(p));
}

/**
 * @brief IMalloc's GetSize.
 * @param t the allocator
 * @param p the block
 * @return its bytes, 0 when it is not this allocator's, FFFFFFFFh for NULL
 */
static DWORD METHOD mal_getsize(LPMAL t, void FAR *p)
{
    if (!p)
        return 0xFFFFFFFFL;
    return arena_of((LPSTD)t, p) ? seg_size(SELECTOROF(p), OFFSETOF(p)) : 0;
}

/**
 * @brief IMalloc's Realloc: a block made larger or smaller, where it is if that
 * is possible, else in a new place with what it held copied there.
 * @param t the allocator
 * @param p the block; NULL for a new one
 * @param cb the bytes wanted; 0 frees the block
 * @return the block's address now, or NULL: then p is still as it was, unless
 *         cb is 0
 */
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

/**
 * @brief IMalloc's DidAlloc.
 * @param t the allocator
 * @param p the block
 * @return 1 when it is this allocator's, 0 when not, -1 for NULL
 */
static int METHOD mal_didalloc(LPMAL t, void FAR *p)
{
    if (!p)
        return -1;
    return arena_of((LPSTD)t, p) && seg_size(SELECTOROF(p), OFFSETOF(p)) != 0;
}

/**
 * @brief IMalloc's HeapMinimize. There is nothing to be done.
 * @param t the allocator, not used
 */
static void METHOD mal_minimize(LPMAL t)
{
    (void)t;
}

static const IMALVTBL mal_vtbl = {
    mal_query, mal_addref, mal_release, mal_alloc, mal_realloc, mal_free, mal_getsize, mal_didalloc, mal_minimize
};

/**
 * @brief COMPOBJ.71, CoCreateStandardMalloc: makes a new allocator with one
 * arena, in which the allocator itself lives too.
 * @param ctx CTX_TASK or CTX_SHARED
 * @param pp receives the allocator, with one reference that is the caller's, or
 *         NULL
 * @return S_OK, E_OUTOFMEMORY, or E_INVALIDARG for another context or a pp that
 *         cannot be written to
 */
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

/**
 * @brief The library's one allocator for memory that all tasks share, made when
 * it is first asked for.
 * @return the allocator, not counted for the caller, or NULL when there is no
 *         memory
 */
LPMAL shared_malloc(void)
{
    if (!shared)
        COCREATESTANDARDMALLOC(CTX_SHARED, &shared);
    return shared;
}

/**
 * @brief Releases the shared allocator when the library is unloaded.
 */
void malloc_exit(void)
{
    if (shared)
        shared->v->Release(shared);
    shared = NULL;
}

/**
 * @brief Finds the allocator that stands for a context.
 * @param ctx CTX_TASK or CTX_SHARED
 * @return the allocator, not counted for the caller; NULL for another context,
 *         without CoInitialize, or without memory
 */
static LPMAL by_ctx(DWORD ctx)
{
    LPETASK t;
    if (ctx == CTX_SHARED)
        return shared_malloc();
    t = ctx == CTX_TASK ? task_rec() : NULL;
    return t ? t->task : NULL;
}

/**
 * @brief COMPOBJ.4, CoGetMalloc: the running task's allocator, or the shared
 * one.
 * @param ctx CTX_TASK or CTX_SHARED
 * @param pp receives the allocator, which the caller releases, or NULL
 * @return S_OK, CO_E_NOTINITIALIZED before CoInitialize, E_OUTOFMEMORY, or
 *         E_INVALIDARG
 */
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

/**
 * @brief COMPOBJ.150, CoMemCtxOf: tells whose memory a block is.
 * @param p the block
 * @return CTX_TASK, CTX_SHARED, or CTX_UNKNOWN when it is from neither
 *         allocator or NULL
 */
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

/**
 * @brief COMPOBJ.151, CoMemAlloc: a block from the allocator of a context.
 * @param cb the bytes wanted
 * @param ctx CTX_TASK, CTX_SHARED, or CTX_SAME for the context another block is
 *         from
 * @param same that other block, for CTX_SAME only
 * @return the block, not cleared, or NULL
 */
void FAR *API COMEMALLOC(DWORD cb, DWORD ctx, const void FAR *same)
{
    LPMAL m = by_ctx(ctx == CTX_SAME ? COMEMCTXOF(same) : ctx);
    return m ? m->v->Alloc(m, cb) : NULL;
}

/**
 * @brief COMPOBJ.152, CoMemFree: frees a block.
 * @param p the block, may be NULL
 * @param ctx the context it is from; CTX_UNKNOWN or CTX_SAME to have that found
 *         out
 */
void API COMEMFREE(void FAR *p, DWORD ctx)
{
    LPMAL m;
    if (!p)
        return;
    m = by_ctx(ctx == CTX_UNKNOWN || ctx == CTX_SAME ? COMEMCTXOF(p) : ctx);
    if (m)
        m->v->Free(m, p);
}

/**
 * @brief COMPOBJ.149, C++'s operator delete for a block of any context, for
 * OLE2THK.DLL.
 * @param p the block, may be NULL
 */
void API DELETE16(void FAR *p)
{
    COMEMFREE(p, CTX_UNKNOWN);
}

/**
 * @brief COMPOBJ.158, C++'s operator new in the running task's memory, for
 * OLE2THK.DLL.
 * @param cb the bytes wanted
 * @return the block, not cleared, or NULL
 */
void FAR *API OPNEW16(DWORD cb)
{
    return COMEMALLOC(cb, CTX_TASK, NULL);
}

/**
 * @brief COMPOBJ.166, C++'s operator delete for a block of the running task's.
 * @param p the block, may be NULL
 */
void API OPDELETE16(void FAR *p)
{
    COMEMFREE(p, CTX_TASK);
}

/* ---- the shared allocator for 32-bit programs: blocks by their linear address
   as Win32s counts it; 0 a bad one, FFFFFFFFh stands for NULL ---- */

#define SHR_NULL 0xFFFFFFFFL

/**
 * @brief Changes a far address into a linear one as Win32s counts them (64 KB
 * more than the processor does).
 * @param p the address, may be NULL
 * @return the linear address, 0 for NULL
 */
static DWORD to_linear(const void FAR *p)
{
    return p ? GetSelectorBase(SELECTOROF(p)) + LINEAR_BASE + OFFSETOF(p) : 0;
}

/**
 * @brief Changes a linear address of Win32s's back into a far one, by the arena
 * it lies in.
 * @param m the allocator whose arenas are looked through
 * @param at the linear address
 * @return the far address, or NULL when the allocator has no arena there
 */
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

/**
 * @brief COMPOBJ.35, gives OLE2THK.DLL the shared allocator for 32-bit
 * programs, counted once more.
 * @return the allocator, or NULL when there is no memory
 */
LPMAL API SHRCREATE(void)
{
    LPMAL m = shared_malloc();
    if (m)
        m->v->AddRef(m);
    return m;
}

/**
 * @brief COMPOBJ.107, the counterpart of SHRCREATE. It does nothing: the users'
 * releases are what counts.
 * @param m the allocator, not used
 */
void API SHRDESTROY(LPMAL m)
{
    (void)m;
}

/**
 * @brief COMPOBJ.29, AddRef on the shared allocator, for 32-bit programs.
 * @param m the allocator
 * @return the new count
 */
DWORD API SHRADDREF(LPMAL m)
{
    return m->v->AddRef(m);
}

/**
 * @brief COMPOBJ.119, Release on the shared allocator, for 32-bit programs.
 * @param m the allocator
 * @return the new count
 */
DWORD API SHRRELEASE(LPMAL m)
{
    return m->v->Release(m);
}

/**
 * @brief COMPOBJ.137, Alloc on the shared allocator, for 32-bit programs.
 * @param m the allocator
 * @param cb the bytes wanted
 * @return the block's linear address, 0 when there is no memory
 */
DWORD API SHRALLOC(LPMAL m, DWORD cb)
{
    return to_linear(m->v->Alloc(m, cb));
}

/**
 * @brief COMPOBJ.153, Realloc on the shared allocator, for 32-bit programs.
 * @param m the allocator
 * @param at the block's linear address, SHR_NULL for none
 * @param cb the bytes wanted, 0 to free it
 * @return the block's linear address now, 0 when it cannot be done
 */
DWORD API SHRREALLOC(LPMAL m, DWORD at, DWORD cb)
{
    void FAR *p = at == SHR_NULL ? NULL : from_linear(m, at);
    if (!p && at != SHR_NULL)
        return 0;
    return to_linear(m->v->Realloc(m, p, cb));
}

/**
 * @brief COMPOBJ.157, Free on the shared allocator, for 32-bit programs.
 * @param m the allocator
 * @param at the block's linear address, SHR_NULL for none
 */
void API SHRFREE(LPMAL m, DWORD at)
{
    if (at != SHR_NULL)
        m->v->Free(m, from_linear(m, at));
}

/**
 * @brief COMPOBJ.98, GetSize on the shared allocator, for 32-bit programs.
 * @param m the allocator
 * @param at the block's linear address, SHR_NULL for none
 * @return the block's bytes, 0 for an address that is not the allocator's,
 *         FFFFFFFFh for SHR_NULL
 */
DWORD API SHRGETSIZE(LPMAL m, DWORD at)
{
    void FAR *p = at == SHR_NULL ? NULL : from_linear(m, at);
    return !p && at != SHR_NULL ? 0 : m->v->GetSize(m, p);
}

/**
 * @brief COMPOBJ.163, DidAlloc on the shared allocator, for 32-bit programs.
 * @param m the allocator
 * @param at the block's linear address, SHR_NULL for none
 * @return 1 when it is the allocator's, 0 when not, -1 for SHR_NULL
 */
int API SHRDIDALLOC(LPMAL m, DWORD at)
{
    void FAR *p = at == SHR_NULL ? NULL : from_linear(m, at);
    return !p && at != SHR_NULL ? 0 : m->v->DidAlloc(m, p);
}

/* ---- blocks for the packets between tasks: a global block each, its handle
   before it ---- */

/**
 * @brief COMPOBJ.167, allocates a packet that is to go to another task: a
 * shared, fixed global block of its own, cleared. The word before it is its
 * handle.
 * @param cb the packet's bytes
 * @return the packet, or NULL when there is no memory or cb is more than one
 *         segment holds
 */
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

/**
 * @brief COMPOBJ.170, frees a packet, whichever task made it.
 * @param p the packet, may be NULL
 */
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

/**
 * @brief COMPOBJ.116, makes a packet larger or smaller. What is new in it is 0.
 * @param p the packet
 * @param cb the bytes it is to have
 * @return the packet's address now, or NULL when it cannot be done: then the
 *         old one is as it was
 */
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
