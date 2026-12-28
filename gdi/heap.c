/**
 * @file heap.c
 * @brief GDI's own heaps: local heaps in global segments of GDI's, for what
 *        programs never reach through a GDI handle (gdi.h, "GDI's own heaps";
 *        ARCHITECTURE.md 11.7).
 *
 * 3.1 keeps nearly all of GDI in its DGROUP local heap (Schulman ch. 8; GD4: every
 * object's block, the DCs' regions, realized pens and brushes, saved DCs; the palette
 * entries only were not in DGROUP), and that 64K heap is what GetFreeSystemResources'
 * GDI percentage measures. w16 keeps the objects' blocks there, where TOOLHELP and
 * programs expect them, and everything else here, so more objects fit in DGROUP.
 *
 * A heap is made as USER's menu heaps are (Pietrek, Windows Internals ch. 1,
 * LoadWindows: a moveable, shared global block made a local heap with LocalInit), and
 * grown by KERNEL's LocalAlloc up to FFF0h bytes. Blocks are LMEM_FIXED (the handle is
 * the offset). More heaps are made as they fill; a heap that refused a size is skipped
 * for that size and larger ones until a block in it is freed; a heap other than the
 * first that becomes empty is given back to KERNEL.
 */
#include "gdi.h"

/** The most heaps: x 64K, more than any machine has. */
#define XH_MAX          200
/** A new heap's segment, in bytes. */
#define XH_FIRST        0x0800
/** The LocalInit start of a heap: what is before it in the segment is KERNEL's. */
#define XH_START        0x12
/** No size was refused. */
#define NONE_REFUSED    0xFFFF
/** A size past this that an empty heap refuses can never fit in 64K. */
#define NEVER_FITS      0xF000
/** The most that a block may grow to. */
#define GROW_MAX        0xFF00

/** A heap. */
typedef struct {
    HGLOBAL h;                  /* 0: a free slot */
    WORD    sel;                /* its selector now */
    WORD    refused;            /* the smallest size refused since the last free */
    WORD    count;              /* the blocks in use */
} XHEAP;

static XHEAP heaps[XH_MAX];
static WORD nheaps;             /* the slots used so far */
static WORD cur;                /* the heap that had room last */
/** The smallest size that even an empty heap refused for good. */
static WORD toobig = NONE_REFUSED;

/** @brief Takes a heap's selector again: growing may have moved it. */
static void take_sel(XHEAP *x)
{
    x->sel = HIWORD(GlobalHandle(x->h));
}

/** @brief Makes a heap, in the first free slot. @return its number, -1 without memory */
static int new_heap(void)
{
    XHEAP *x = heaps;
    WORD i;
    for (i = 0; i < nheaps && x->h; i++, x++)
        ;
    if (i >= XH_MAX)
        return -1;
    x->h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, XH_FIRST);
    if (!x->h)
        return -1;
    take_sel(x);
    if (!LocalInit(x->sel, XH_START, XH_FIRST - 1)) {
        GlobalFree(x->h);
        x->h = 0;
        return -1;
    }
    x->refused = NONE_REFUSED;
    x->count = 0;
    if (i == nheaps)
        nheaps++;
    return i;
}

/** @brief Gives an empty heap back to KERNEL; the first one stays. */
static void drop_heap(int i)
{
    if (!i)
        return;
    GlobalFree(heaps[i].h);
    heaps[i].h = 0;
    if (cur == i)
        cur = 0;
}

/** @brief Makes the first heap: gdi_init. */
void xheap_init(void)
{
    if (!nheaps)
        new_heap();
}

/** @brief Gets a block in one heap. @return 0 if it has no room */
static XP try_heap(int i, WORD size)
{
    XHEAP *x = &heaps[i];
    WORD off;
    if (!x->h || size >= x->refused)
        return 0;
    off = lh_alloc(x->sel, LMEM_FIXED | LMEM_ZEROINIT, size);
    take_sel(x);
    if (!off) {
        x->refused = size;
        return 0;
    }
    cur = i;
    x->count++;
    return MAKELONG(off, i + 1);
}

/** @brief A block's heap. @return its number, -1 for what is no block */
static int heap_of(XP p)
{
    WORD i = HIWORD(p);
    return i && i <= nheaps && heaps[i - 1].h ? i - 1 : -1;
}

/**
 * @brief Gets a block, zeroed: in the heap that had room last, in another, or in a new
 *        one.
 *
 * A size not even an empty heap takes, and that cannot fit in 64K, is not tried again (a
 * smaller one failed for want of global memory, which may come back).
 * @return 0 without room
 */
XP xalloc(WORD size)
{
    WORD i;
    int n;
    XP p;
    if (!size)
        size = 2;
    if (size >= toobig)
        return 0;
    if (nheaps && (p = try_heap(cur, size)) != 0)
        return p;
    for (i = 0; i < nheaps; i++)
        if (i != cur && (p = try_heap(i, size)) != 0)
            return p;
    n = new_heap();
    if (n < 0)
        return 0;
    p = try_heap(n, size);
    if (!p) {
        if (size > NEVER_FITS)
            toobig = size;
        drop_heap(n);
    }
    return p;
}

/** @brief A block's address: good until something is allocated in GDI's heaps, or
 *         called out (gdi.h). @return NULL for what is no block */
void __far *xptr(XP p)
{
    int i = heap_of(p);
    return i < 0 ? (void __far *)0 : MAKELP(heaps[i].sel, LOWORD(p));
}

/** @brief A block's size, 0 for what is no block. */
WORD xsize(XP p)
{
    int i = heap_of(p);
    return i < 0 ? 0 : lh_size(heaps[i].sel, LOWORD(p));
}

/** @brief Frees a block; nothing happens to what is none. */
void xfree(XP p)
{
    int i = heap_of(p);
    XHEAP *x;
    if (i < 0)
        return;
    x = &heaps[i];
    lh_free(x->sel, LOWORD(p));
    x->refused = NONE_REFUSED;
    if (!--x->count)
        drop_heap(i);
}

/** @brief Changes a block's size, in its heap or, without room there, in another.
 *         @param p the block, 0 for a new one @return the block, perhaps elsewhere; 0
 *         without room, p kept */
XP xrealloc(XP p, WORD size)
{
    int i = heap_of(p);
    WORD off, old;
    XP q;
    if (!p)
        return xalloc(size);
    if (i < 0 || size > GROW_MAX)
        return 0;
    off = lh_realloc(heaps[i].sel, LOWORD(p), size, LMEM_MOVEABLE);
    take_sel(&heaps[i]);
    if (off)
        return MAKELONG(off, i + 1);
    q = xalloc(size);
    if (!q)
        return 0;
    old = xsize(p);
    mem_copy(xptr(q), xptr(p), min(old, size));
    xfree(p);
    return q;
}

/** @brief For the log and tests. @return high word: how many heaps; low word: the
 *         kilobytes of segments they have */
DWORD xheap_stats(void)
{
    DWORD used = 0;
    WORD i, n = 0;
    for (i = 0; i < nheaps; i++)
        if (heaps[i].h) {
            used += GlobalSize(heaps[i].h);
            n++;
        }
    return MAKELONG((WORD)(used >> 10), n);
}
