/*
 * heap.c - Win32 Heap, Global and Local memory allocators and W32SKRNL's
 * internal system heap (win32s/w32skrnl/).
 *
 * All memory is backed by W32S.386 function 06h/07h:
 *   - W32SKRNL's own internal heap (sys_heap) uses W32S_MEM_SYSTEM
 *     (80000000h in flAllocationType, observed in ARCHITECTURE.md 12.20)
 *     so internal kernel records live outside the Win32 user arena.
 *   - User heaps (GetProcessHeap, HeapCreate) reserve and commit pages
 *     in the Win32 arena. Growable heaps chain segments with no fixed limit.
 *   - GlobalAlloc/LocalAlloc GMEM_FIXED returns process-heap pointers
 *     (8-byte aligned); GMEM_MOVEABLE returns a node pointer tagged with
 *     bit 1 (linked list, no fixed handle limit).
 */
#include "w32skrnl.h"

#define HEAP_MAGIC      0x48503332u /* "23PH" */
#define HEAP_BLK_MAGIC  0x424C3332u /* "23LB" */
#define GMEM_MAGIC      0x474D3332u /* "23MG" */

struct heap_blk {
    u32                 magic;
    u32                 size;       /* total bytes incl. header, 8-byte aligned */
    u32                 req_size;   /* exact requested size (for HeapSize) */
    struct heap_blk    *prev_phys;  /* previous adjacent block in segment */
    u32                 in_use;     /* 1 = allocated, 0 = free */
    u32                 pad;
};
W32_STATIC_ASSERT(heap_blk_align, (sizeof(struct heap_blk) & 7u) == 0);

struct heap_seg {
    struct heap_seg    *next;
    u32                 base;       /* Win32 base of reservation */
    u32                 reserve_sz; /* total reserved bytes */
    u32                 commit_sz;  /* committed bytes from base */
    struct heap_blk    *last_blk;   /* tail block in committed area */
};

struct w32_heap {
    u32                 magic;
    struct w32_heap    *next;
    u32                 flags;
    u32                 max_size;   /* 0 = growable */
    u32                 owner_pid;
    int                 is_sys;     /* 1 = uses W32S_MEM_SYSTEM (80000000h) */
    struct heap_seg    *segs;
};

struct gmem_node {
    u32                 magic;
    struct gmem_node   *next;
    void               *ptr;
    u32                 size;
    u32                 lock_count;
    u32                 flags;
    u32                 owner_pid;
};

static struct w32_heap  sys_heap_obj;
static struct w32_heap *heap_head;
static struct gmem_node *gmem_head;

static u32 align_up(u32 v, u32 a)
{
    return (v + a - 1u) & ~(a - 1u);
}

static u32 seg_start_off(void)
{
    return align_up(sizeof(struct heap_seg), 8u);
}

/* Allocate a virtual region directly through W32S 06h, returning Win32 address */
static u32 heap_valloc(u32 w32_addr, u32 size, u32 type, int is_sys)
{
    u32 lin_in = w32_addr ? W32_TO_LIN(w32_addr) : 0;
    u32 lin_out = 0;
    u32 fl = type | (is_sys ? W32S_MEM_SYSTEM : 0u);
    u32 prot = (type & MEM_COMMIT) ? PAGE_READWRITE : PAGE_NOACCESS;
    if (vxd_virtual_alloc(lin_in, size, fl, prot, &lin_out) != STATUS_SUCCESS || !lin_out)
        return 0;
    return LIN_TO_W32(lin_out);
}

static void heap_vfree(u32 w32_addr)
{
    u32 ok = 0;
    if (w32_addr)
        vxd_virtual_free(W32_TO_LIN(w32_addr), 0, MEM_RELEASE, &ok);
}

/* Initialize a segment's first free block covering [start_off, commit_sz). */
static void seg_init_body(struct heap_seg *s, u32 start_off)
{
    struct heap_blk *b = (struct heap_blk *)(s->base + start_off);
    b->magic = HEAP_BLK_MAGIC;
    b->size = s->commit_sz - start_off;
    b->req_size = 0;
    b->prev_phys = NULL;
    b->in_use = 0;
    b->pad = 0;
    s->last_blk = b;
}

/* Allocate a new segment and embed its struct heap_seg at the start of the
 * segment itself (so sys_heap has no bootstrap circularity). */
static struct heap_seg *seg_create(u32 reserve_sz, u32 commit_sz, int is_sys)
{
    u32 base;
    struct heap_seg *s;

    reserve_sz = align_up(reserve_sz < ALLOC_GRAN ? ALLOC_GRAN : reserve_sz, ALLOC_GRAN);
    if (commit_sz < PAGE_SIZE)
        commit_sz = PAGE_SIZE;
    commit_sz = align_up(commit_sz, PAGE_SIZE);
    if (commit_sz > reserve_sz)
        commit_sz = reserve_sz;

    base = heap_valloc(0, reserve_sz, MEM_RESERVE, is_sys);
    if (!base)
        return NULL;
    if (!heap_valloc(base, commit_sz, MEM_COMMIT, is_sys)) {
        heap_vfree(base);
        return NULL;
    }

    s = (struct heap_seg *)base;
    s->next = NULL;
    s->base = base;
    s->reserve_sz = reserve_sz;
    s->commit_sz = commit_sz;
    seg_init_body(s, seg_start_off());
    return s;
}

/* Extend a segment's committed range by at least extra bytes, growing or
 * appending a free block at the tail. Returns 1 on success. */
static int seg_grow_commit(struct heap_seg *s, u32 extra, int is_sys)
{
    u32 add = align_up(extra, PAGE_SIZE);
    u32 avail = s->reserve_sz - s->commit_sz;
    u32 new_base;
    struct heap_blk *tail;

    if (!avail)
        return 0;
    if (add > avail)
        add = avail;
    new_base = s->base + s->commit_sz;
    if (!heap_valloc(new_base, add, MEM_COMMIT, is_sys))
        return 0;

    tail = s->last_blk;
    if (tail && !tail->in_use) {
        tail->size += add;
    } else {
        struct heap_blk *nb = (struct heap_blk *)new_base;
        nb->magic = HEAP_BLK_MAGIC;
        nb->size = add;
        nb->req_size = 0;
        nb->prev_phys = tail;
        nb->in_use = 0;
        nb->pad = 0;
        s->last_blk = nb;
    }
    s->commit_sz += add;
    return 1;
}

static struct heap_blk *blk_next(struct heap_seg *s, struct heap_blk *b)
{
    u32 nxt = (u32)b + b->size;
    if (nxt >= s->base + s->commit_sz)
        return NULL;
    return (struct heap_blk *)nxt;
}

static void *heap_alloc_core(struct w32_heap *h, u32 flags, u32 bytes)
{
    u32 pay = bytes ? align_up(bytes, 8u) : 8u;
    u32 need;
    struct heap_seg *s;

    if (pay < bytes || pay > 0x7FFFF000u)
        return NULL;
    need = sizeof(struct heap_blk) + pay;

    for (;;) {
        for (s = h->segs; s; s = s->next) {
            struct heap_blk *b = (struct heap_blk *)(s->base + seg_start_off());
            while (b) {
                if (b->magic != HEAP_BLK_MAGIC)
                    return NULL;
                if (!b->in_use && b->size >= need) {
                    u32 rem = b->size - need;
                    if (rem >= sizeof(struct heap_blk) + 16u) {
                        struct heap_blk *split = (struct heap_blk *)((u32)b + need);
                        struct heap_blk *after = blk_next(s, b);
                        split->magic = HEAP_BLK_MAGIC;
                        split->size = rem;
                        split->req_size = 0;
                        split->prev_phys = b;
                        split->in_use = 0;
                        split->pad = 0;
                        b->size = need;
                        if (after)
                            after->prev_phys = split;
                        else
                            s->last_blk = split;
                    }
                    b->in_use = 1u;
                    b->req_size = bytes;
                    {
                        void *p = (void *)((u32)b + sizeof(struct heap_blk));
                        if (flags & HEAP_ZERO_MEMORY)
                            k_memset(p, 0, bytes);
                        return p;
                    }
                }
                b = blk_next(s, b);
            }
        }

        /* Try committing more pages in an existing segment first. */
        for (s = h->segs; s; s = s->next) {
            if (s->commit_sz < s->reserve_sz) {
                u32 want = need;
                if (s->last_blk && !s->last_blk->in_use && s->last_blk->size < need)
                    want = need - s->last_blk->size;
                if (seg_grow_commit(s, want, h->is_sys))
                    break;
            }
        }
        if (s)
            continue;

        /* Fixed-max heap cannot add segments. */
        if (h->max_size != 0)
            return NULL;

        /* Growable heap: add a new virtual segment (zero-one-infinity). */
        {
            u32 seg_min = seg_start_off() + need;
            u32 rsz = seg_min > ALLOC_GRAN ? align_up(seg_min, ALLOC_GRAN) : ALLOC_GRAN;
            u32 csz = align_up(seg_min, PAGE_SIZE);
            struct heap_seg *ns = seg_create(rsz, csz, h->is_sys);
            if (!ns)
                return NULL;
            ns->next = h->segs;
            h->segs = ns;
        }
    }
}

static struct heap_seg *find_seg_of(struct w32_heap *h, const void *p, struct heap_blk **out_b)
{
    u32 addr = (u32)p;
    struct heap_seg *s;

    if (!p || addr < sizeof(struct heap_blk))
        return NULL;
    for (s = h->segs; s; s = s->next) {
        u32 body = s->base + seg_start_off();
        if (addr >= body + sizeof(struct heap_blk) && addr < s->base + s->commit_sz) {
            struct heap_blk *b = (struct heap_blk *)(addr - sizeof(struct heap_blk));
            if (b->magic != HEAP_BLK_MAGIC || !b->in_use)
                return NULL;
            if (out_b)
                *out_b = b;
            return s;
        }
    }
    return NULL;
}

static int heap_free_core(struct w32_heap *h, void *p)
{
    struct heap_seg *s;
    struct heap_blk *b, *nxt, *prv, *after;

    if (!p)
        return 1;
    s = find_seg_of(h, p, &b);
    if (!s)
        return 0;
    b->in_use = 0;
    b->req_size = 0;

    /* Coalesce forward */
    nxt = blk_next(s, b);
    if (nxt && !nxt->in_use) {
        after = blk_next(s, nxt);
        b->size += nxt->size;
        if (after)
            after->prev_phys = b;
        else
            s->last_blk = b;
    }

    /* Coalesce backward */
    prv = b->prev_phys;
    if (prv && !prv->in_use) {
        after = blk_next(s, b);
        prv->size += b->size;
        if (after)
            after->prev_phys = prv;
        else
            s->last_blk = prv;
    }
    return 1;
}

/* ---- Internal system heap (uses W32S_MEM_SYSTEM) ---- */

int sys_heap_init(void)
{
    struct heap_seg *s;

    k_memset(&sys_heap_obj, 0, sizeof sys_heap_obj);
    s = seg_create(ALLOC_GRAN, PAGE_SIZE * 4u, 1);
    if (!s)
        return 0;
    sys_heap_obj.magic = HEAP_MAGIC;
    sys_heap_obj.is_sys = 1;
    sys_heap_obj.segs = s;
    return 1;
}

void sys_heap_shutdown(void)
{
    struct heap_seg *s = sys_heap_obj.segs;
    while (s) {
        struct heap_seg *nxt = s->next;
        heap_vfree(s->base);
        s = nxt;
    }
    sys_heap_obj.segs = NULL;
    sys_heap_obj.magic = 0;
}

void *sys_alloc(u32 size)
{
    if (sys_heap_obj.magic != HEAP_MAGIC)
        return NULL;
    return heap_alloc_core(&sys_heap_obj, 0, size);
}

void *sys_zalloc(u32 size)
{
    if (sys_heap_obj.magic != HEAP_MAGIC)
        return NULL;
    return heap_alloc_core(&sys_heap_obj, HEAP_ZERO_MEMORY, size);
}

void sys_free(void *p)
{
    if (sys_heap_obj.magic == HEAP_MAGIC && p)
        heap_free_core(&sys_heap_obj, p);
}

char *sys_strdup(const char *s)
{
    u32 n;
    char *d;
    if (!s)
        return NULL;
    n = k_strlen(s) + 1u;
    d = (char *)sys_alloc(n);
    if (d)
        k_memcpy(d, s, n);
    return d;
}

/* ---- Win32 Heap API ---- */

void *W32API GetProcessHeap(void)
{
    if (!w32s_cur_proc) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return w32s_cur_proc->process_heap;
}

void *W32API HeapCreate(u32 flOptions, u32 dwInitialSize, u32 dwMaximumSize)
{
    struct w32_heap *h;
    struct heap_seg *s;
    u32 rsz, csz;

    if (dwMaximumSize != 0 && dwInitialSize > dwMaximumSize) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    h = (struct w32_heap *)sys_zalloc(sizeof *h);
    if (!h) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    csz = dwInitialSize ? align_up(dwInitialSize + seg_start_off(), PAGE_SIZE) : PAGE_SIZE * 2u;
    if (dwMaximumSize != 0) {
        rsz = align_up(dwMaximumSize + seg_start_off(), ALLOC_GRAN);
        if (csz > rsz)
            csz = rsz;
    } else {
        rsz = csz > ALLOC_GRAN ? align_up(csz, ALLOC_GRAN) : ALLOC_GRAN;
    }
    s = seg_create(rsz, csz, 0);
    if (!s) {
        sys_free(h);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    h->magic = HEAP_MAGIC;
    h->flags = flOptions;
    h->max_size = dwMaximumSize;
    h->owner_pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;
    h->is_sys = 0;
    h->segs = s;
    h->next = heap_head;
    heap_head = h;
    return h;
}

static void heap_destroy_obj(struct w32_heap *h)
{
    struct w32_heap **pp;
    struct heap_seg *s;

    for (pp = &heap_head; *pp; pp = &(*pp)->next) {
        if (*pp == h) {
            *pp = h->next;
            break;
        }
    }
    s = h->segs;
    while (s) {
        struct heap_seg *nxt = s->next;
        heap_vfree(s->base);
        s = nxt;
    }
    h->magic = 0;
    sys_free(h);
}

u32 W32API HeapDestroy(void *hHeap)
{
    struct w32_heap *h = (struct w32_heap *)hHeap;
    if (!h || h->magic != HEAP_MAGIC || h->is_sys) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    if (w32s_cur_proc && h == (struct w32_heap *)w32s_cur_proc->process_heap) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    heap_destroy_obj(h);
    return 1u;
}

void *W32API HeapAlloc(void *hHeap, u32 dwFlags, u32 dwBytes)
{
    struct w32_heap *h = (struct w32_heap *)hHeap;
    void *p;

    if (!h || h->magic != HEAP_MAGIC) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    p = heap_alloc_core(h, dwFlags | h->flags, dwBytes);
    if (!p) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        if ((dwFlags | h->flags) & HEAP_GENERATE_EXCEPTIONS)
            RaiseException(STATUS_NO_MEMORY, 0, 0, NULL);
    }
    return p;
}

void *W32API HeapReAlloc(void *hHeap, u32 dwFlags, void *lpMem, u32 dwBytes)
{
    struct w32_heap *h = (struct w32_heap *)hHeap;
    struct heap_seg *s;
    struct heap_blk *b;
    u32 old_req, cur_cap;
    void *np;

    if (!h || h->magic != HEAP_MAGIC) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    if (!lpMem)
        return HeapAlloc(hHeap, dwFlags, dwBytes);
    s = find_seg_of(h, lpMem, &b);
    if (!s) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    old_req = b->req_size;
    cur_cap = b->size - sizeof(struct heap_blk);
    if (dwBytes <= cur_cap) {
        if ((dwFlags & HEAP_ZERO_MEMORY) && dwBytes > old_req)
            k_memset((u8 *)lpMem + old_req, 0, dwBytes - old_req);
        b->req_size = dwBytes;
        return lpMem;
    }

    /* Try expanding into a free physical successor in place. */
    {
        struct heap_blk *nxt = blk_next(s, b);
        u32 need = sizeof(struct heap_blk) + align_up(dwBytes, 8u);
        if (nxt && !nxt->in_use && b->size + nxt->size >= need) {
            struct heap_blk *after = blk_next(s, nxt);
            u32 combined = b->size + nxt->size;
            u32 rem = combined - need;
            if (rem >= sizeof(struct heap_blk) + 16u) {
                struct heap_blk *split = (struct heap_blk *)((u32)b + need);
                split->magic = HEAP_BLK_MAGIC;
                split->size = rem;
                split->req_size = 0;
                split->prev_phys = b;
                split->in_use = 0;
                split->pad = 0;
                b->size = need;
                if (after)
                    after->prev_phys = split;
                else
                    s->last_blk = split;
            } else {
                b->size = combined;
                if (after)
                    after->prev_phys = b;
                else
                    s->last_blk = b;
            }
            if ((dwFlags & HEAP_ZERO_MEMORY) && dwBytes > old_req)
                k_memset((u8 *)lpMem + old_req, 0, dwBytes - old_req);
            b->req_size = dwBytes;
            return lpMem;
        }
    }

    if (dwFlags & HEAP_REALLOC_IN_PLACE_ONLY) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    np = HeapAlloc(hHeap, dwFlags, dwBytes);
    if (!np)
        return NULL;
    k_memcpy(np, lpMem, old_req < dwBytes ? old_req : dwBytes);
    heap_free_core(h, lpMem);
    return np;
}

u32 W32API HeapFree(void *hHeap, u32 dwFlags, void *lpMem)
{
    struct w32_heap *h = (struct w32_heap *)hHeap;
    (void)dwFlags;
    if (!h || h->magic != HEAP_MAGIC)
        return 0;                       /* (no error set: 3.1's) */
    if (!heap_free_core(h, lpMem)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return 1u;
}

u32 W32API HeapSize(void *hHeap, u32 dwFlags, const void *lpMem)
{
    struct w32_heap *h = (struct w32_heap *)hHeap;
    struct heap_blk *b;
    (void)dwFlags;
    if (!h || h->magic != HEAP_MAGIC)
        return 0;                       /* (0, no error set: 3.1's) */
    if (!find_seg_of(h, lpMem, &b)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0xFFFFFFFFu;
    }
    return b->req_size;
}

/* (HeapValidate is a stub in Win32s: kept for the heap's own checks) */
u32 heap_validate(void *hHeap, u32 dwFlags, const void *lpMem)
{
    struct w32_heap *h = (struct w32_heap *)hHeap;
    struct heap_seg *s;
    (void)dwFlags;
    if (!h || h->magic != HEAP_MAGIC)
        return 0;
    if (lpMem)
        return find_seg_of(h, lpMem, NULL) != NULL;
    for (s = h->segs; s; s = s->next) {
        struct heap_blk *b = (struct heap_blk *)(s->base + seg_start_off());
        while (b) {
            if (b->magic != HEAP_BLK_MAGIC || b->size < sizeof(struct heap_blk))
                return 0;
            b = blk_next(s, b);
        }
    }
    return 1u;
}

/**
 * @brief W32S_SharedHeap: a heap no process owns, for the system DLLs'
 *        own tables (thunk32.c t32_alloc). Their data is one for every
 *        process: kept in the process heap of whichever process made it,
 *        it went with that process (Photoshop 4.0.1 faulted when W32UT
 *        ended after Photoshop had made a document).
 * @return the heap
 */
void *W32API W32S_SharedHeap(void)
{
    static struct w32_heap *shared;
    if (!shared) {
        shared = (struct w32_heap *)HeapCreate(0, 0, 0);
        if (shared)
            shared->owner_pid = 0;
    }
    return shared;
}

void heap_cleanup_process(struct w32_process *p)
{
    struct gmem_node **gp = &gmem_head;
    struct w32_heap *h = heap_head;

    while (*gp) {
        struct gmem_node *n = *gp;
        if (n->owner_pid == p->pid) {
            *gp = n->next;
            n->magic = 0;
            sys_free(n);
        } else {
            gp = &n->next;
        }
    }
    while (h) {
        struct w32_heap *nxt = h->next;
        if (h->owner_pid == p->pid)
            heap_destroy_obj(h);
        h = nxt;
    }
    p->process_heap = NULL;
}

/* ---- Global / Local memory (Win32 SDK flat semantics) ---- */

static struct gmem_node *gmem_decode(u32 h)
{
    struct gmem_node *n;
    if (!h || !(h & 2u))
        return NULL;
    n = (struct gmem_node *)(h & ~2u);
    if (n->magic != GMEM_MAGIC)
        return NULL;
    return n;
}

u32 W32API GlobalAlloc(u32 uFlags, u32 dwBytes)
{
    void *ph = GetProcessHeap();
    u32 hflags = (uFlags & GMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0u;

    if (!ph)
        return 0;
    if (uFlags & GMEM_MOVEABLE) {
        struct gmem_node *n = (struct gmem_node *)sys_zalloc(sizeof *n);
        if (!n) {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        if (dwBytes) {
            n->ptr = HeapAlloc(ph, hflags, dwBytes);
            if (!n->ptr) {
                sys_free(n);
                return 0;
            }
        }
        n->magic = GMEM_MAGIC;
        n->size = dwBytes;
        n->flags = uFlags & ~GMEM_LOCKCOUNT;
        n->owner_pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;
        n->next = gmem_head;
        gmem_head = n;
        return (u32)n | 2u;
    }
    return (u32)HeapAlloc(ph, hflags, dwBytes);
}

u32 W32API GlobalReAlloc(u32 hMem, u32 dwBytes, u32 uFlags)
{
    void *ph = GetProcessHeap();
    struct gmem_node *n;
    u32 hflags = (uFlags & GMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0u;

    if (!ph || !hMem) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    n = gmem_decode(hMem);
    if (n) {
        if (uFlags & GMEM_MODIFY) {
            n->flags = (n->flags & GMEM_MOVEABLE) | (uFlags & GMEM_DISCARDABLE);
            return hMem;
        }
        if (!dwBytes) {
            if (n->ptr) {
                HeapFree(ph, 0, n->ptr);
                n->ptr = NULL;
            }
            n->size = 0;
            return hMem;
        }
        {
            void *np = n->ptr ? HeapReAlloc(ph, hflags, n->ptr, dwBytes)
                              : HeapAlloc(ph, hflags, dwBytes);
            if (!np)
                return 0;
            n->ptr = np;
            n->size = dwBytes;
            return hMem;
        }
    }
    if (uFlags & GMEM_MODIFY)
        return hMem;
    if (!(uFlags & GMEM_MOVEABLE))
        hflags |= HEAP_REALLOC_IN_PLACE_ONLY;
    return (u32)HeapReAlloc(ph, hflags, (void *)hMem, dwBytes);
}

u32 W32API GlobalFree(u32 hMem)
{
    void *ph = GetProcessHeap();
    struct gmem_node *n;

    if (!hMem)
        return 0;
    if (!ph)
        return hMem;
    n = gmem_decode(hMem);
    if (n) {
        struct gmem_node **pp;
        for (pp = &gmem_head; *pp; pp = &(*pp)->next) {
            if (*pp == n) {
                *pp = n->next;
                break;
            }
        }
        if (n->ptr)
            HeapFree(ph, 0, n->ptr);
        n->magic = 0;
        sys_free(n);
        return 0;
    }
    return HeapFree(ph, 0, (void *)hMem) ? 0u : hMem;
}

void *W32API GlobalLock(u32 hMem)
{
    struct gmem_node *n;
    if (!hMem) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    n = gmem_decode(hMem);
    if (n) {
        if (!n->ptr) {
            SetLastError(ERROR_DISCARDED);
            return NULL;
        }
        n->lock_count++;
        return n->ptr;
    }
    return (void *)hMem;
}

u32 W32API GlobalUnlock(u32 hMem)
{
    struct gmem_node *n = gmem_decode(hMem);
    if (n) {
        if (!n->lock_count) {
            SetLastError(ERROR_INVALID_HANDLE);
            return 0;
        }
        n->lock_count--;
        if (!n->lock_count)
            SetLastError(ERROR_SUCCESS);
        return n->lock_count != 0;
    }
    SetLastError(ERROR_SUCCESS);
    return 0;
}

u32 W32API GlobalSize(u32 hMem)
{
    void *ph = GetProcessHeap();
    struct gmem_node *n;
    u32 sz;

    if (!hMem || !ph)
        return 0;
    n = gmem_decode(hMem);
    if (n)
        return n->size;
    sz = HeapSize(ph, 0, (const void *)hMem);
    return sz == 0xFFFFFFFFu ? 0u : sz;
}

u32 W32API GlobalFlags(u32 hMem)
{
    struct gmem_node *n = gmem_decode(hMem);
    if (!hMem)
        return GMEM_INVALID_HANDLE;
    if (n) {
        u32 f = (n->lock_count & GMEM_LOCKCOUNT) | (n->flags & GMEM_DISCARDABLE);
        if (!n->ptr)
            f |= GMEM_DISCARDED;
        return f;
    }
    return 0;
}

u32 W32API GlobalHandle(const void *pMem)
{
    struct gmem_node *n;
    if (!pMem)
        return 0;
    for (n = gmem_head; n; n = n->next)
        if (n->ptr == pMem)
            return (u32)n | 2u;
    return (u32)pMem;
}

u32 W32API LocalAlloc(u32 uFlags, u32 uBytes) { return GlobalAlloc(uFlags, uBytes); }
u32 W32API LocalReAlloc(u32 hMem, u32 uBytes, u32 uFlags) { return GlobalReAlloc(hMem, uBytes, uFlags); }
u32 W32API LocalFree(u32 hMem) { return GlobalFree(hMem); }
void *W32API LocalLock(u32 hMem) { return GlobalLock(hMem); }
u32 W32API LocalUnlock(u32 hMem) { return GlobalUnlock(hMem); }
u32 W32API LocalSize(u32 hMem) { return GlobalSize(hMem); }
u32 W32API LocalFlags(u32 hMem) { return GlobalFlags(hMem); }
u32 W32API LocalHandle(const void *pMem) { return GlobalHandle(pMem); }
