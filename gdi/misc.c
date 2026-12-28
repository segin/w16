/**
 * @file misc.c
 * @brief GDI's initialisation, MulDiv, the priority queue and the small
 *        services for USER.
 */
#include "gdi.h"

HINSTANCE gdi_inst;

/**
 * @brief GDI's initialisation, from LibMain (entry.asm).
 * @param hinst GDI's instance
 * @return 1
 */
int __cdecl __far gdi_init(WORD hinst)
{
    gdi_inst = hinst;
    /* [w16] ExtendedGdiHeap (gdi.h): read once, before the first object */
    gdi_extended = GetPrivateProfileInt("w16", "ExtendedGdiHeap", 0, "SYSTEM.INI") != 0;
    xheap_init();
    font_init();
    stock_init();
    return 1;
}

/**
 * @brief MulDiv (SDK): a * b / c, rounded.
 * @return -32768 for c 0, or when it does not fit (UNVERIFIED)
 */
int GDIAPI MulDiv(int a, int b, int c)                             /* GDI.128 */
{
    long p = (long)a * b, q;
    if (!c)
        return -32768;
    q = (p < 0) != (c < 0) ? (p - c / 2) / c : (p + c / 2) / c;
    if (q > 32767 || q < -32768)
        return -32768;
    return (int)q;
}

/* ---- a small priority queue (GDI.230-235; Schulman) ----

   As GD18 ("pq") saw it: a queue is made for so many entries, each a tag
   and a key; the least key's tag is looked at (MinPQ) or taken out
   (ExtractPQ), -1 when there is none; InsertPQ answers the queue, -1 when
   it is full; SizePQ makes room for so many more and answers 0. */

typedef struct { int tag, key; } PQENTRY;
typedef struct {
    int n, max;
    PQENTRY e[1];
} PQ;
#define PQ_MAX 0x3FF0                   /* entries one block holds */
#define PQ_SIZE(max) (sizeof(PQ) + (max) * sizeof(PQENTRY))

/** @brief Locks a queue. @param h the queue @return it, or NULL */
static PQ NEAR *pq_of(HANDLE h)
{
    if (!h)
        return 0;
    return (PQ NEAR *)LocalLock(h);
}

/** @brief CreatePQ. @param max the entries it has room for @return the queue, or 0 */
HANDLE GDIAPI CreatePQ(int max)                                    /* GDI.230 */
{
    HANDLE h;
    PQ NEAR *q;
    if (max < 0 || max > PQ_MAX)
        return 0;
    h = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, PQ_SIZE(max));
    q = pq_of(h);
    if (q) {
        q->max = max;
        LocalUnlock(h);
    }
    return h;
}

/**
 * @brief The least key's tag.
 * @param h    the queue
 * @param take take the entry out
 * @return the tag, -1 for an empty queue
 */
static int pq_min(HANDLE h, BOOL take)
{
    PQ NEAR *q = pq_of(h);
    PQENTRY NEAR *e, NEAR *least;
    int i, tag = -1;
    if (!q)
        return -1;
    if (q->n) {
        least = e = q->e;
        for (i = q->n - 1; i > 0; i--)
            if ((++e)->key < least->key)
                least = e;
        tag = least->tag;
        if (take) {                     /* the last entry takes its place */
            *least = *e;
            q->n--;
        }
    }
    LocalUnlock(h);
    return tag;
}

/** @brief MinPQ: the least key's tag, left in. @return -1 when there is none */
int GDIAPI MinPQ(HANDLE h)                                         /* GDI.231 */
{
    return pq_min(h, FALSE);
}

/** @brief ExtractPQ: the least key's tag, taken out. @return -1 when there is none */
int GDIAPI ExtractPQ(HANDLE h)                                     /* GDI.232 */
{
    return pq_min(h, TRUE);
}

/** @brief InsertPQ. @return the queue, -1 when it is full */
int GDIAPI InsertPQ(HANDLE h, int tag, int key)                    /* GDI.233 */
{
    PQ NEAR *q = pq_of(h);
    int r = -1;
    if (!q)
        return -1;
    if (q->n < q->max) {
        PQENTRY NEAR *e = &q->e[q->n++];
        e->tag = tag;
        e->key = key;
        r = h;
    }
    LocalUnlock(h);
    return r;
}

/**
 * @brief SizePQ.
 * @param h    the queue
 * @param more the entries to make room for (negative: fewer, but for those in it)
 * @return 0, or -1: no memory
 */
int GDIAPI SizePQ(HANDLE h, int more)                              /* GDI.234 */
{
    PQ NEAR *q = pq_of(h);
    int max;
    if (!q)
        return -1;
    max = max(q->max + more, q->n);
    LocalUnlock(h);
    if (max > PQ_MAX || !LocalReAlloc(h, PQ_SIZE(max), LMEM_MOVEABLE))
        return -1;
    q = pq_of(h);
    q->max = max;
    LocalUnlock(h);
    return 0;
}

/** @brief DeletePQ. @return 0 when it is gone */
BOOL GDIAPI DeletePQ(HANDLE h)                                     /* GDI.235 */
{
    return LocalFree(h) != 0;
}

/* ---- for USER ---- */

/** @brief FinalGdiInit: USER's last initialisation call, with the desktop's brush (Schulman);
 *         nothing to do here. */
void GDIAPI FinalGdiInit(HBRUSH h)                                 /* GDI.405 */
{
    (void)h;
}

/** @brief ShrinkGdiHeap: compacts DGROUP's heap. @return its largest free block */
WORD GDIAPI ShrinkGdiHeap(void)                                    /* GDI.354 */
{
    return LocalCompact(0xFFFF);
}

/* ---- TrueType's state ---- */

#define TT_AVAILABLE 1
#define TT_ENABLED 2
#define LANG_US 0x0409

/**
 * @brief GetRasterizerCaps: a RASTERIZER_STATUS. GD5 on 3.1: nSize is 6 and
 *        the language 0409h, n bytes of it are written; wFlags TT_AVAILABLE |
 *        TT_ENABLED. w16's: TT_ENABLED only with WIN.INI [TrueType] TTEnable
 *        on (UNVERIFIED: 3.1's flags then).
 * @param p receives it, or NULL
 * @param n its bytes
 * @return 0 for no room (US50), else 0409h (GD13 on 3.1: not 1; the
 *         language?)
 */
WORD GDIAPI GetRasterizerCaps(void __far *p, int n)               /* GDI.313 */
{
    short rs[3];                        /* nSize, wFlags, nLanguageID */
    if (n <= 0)
        return 0;
    rs[0] = sizeof rs;
    rs[1] = tt_enabled ? TT_AVAILABLE | TT_ENABLED : TT_AVAILABLE;
    rs[2] = LANG_US;
    if (p)
        mem_copy(p, rs, min(n, sizeof rs));
    return LANG_US;
}
