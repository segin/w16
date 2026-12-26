/*
 * local.c - local heap (LocalInit, LocalAlloc and friends).
 *
 * A local heap lives inside one segment (normally a task's or DLL's
 * automatic data segment) and is addressed with near pointers. The Local*
 * APIs work on the heap in the caller's DS; kentry.asm's LOCALAPI wrappers
 * pass that DS to the C functions here as their first argument.
 *
 * Everything below was observed black-box on Windows 3.1 (Standard and
 * 386 Enhanced mode agree) with tests/apps/tk3.c, by looking at the
 * program's own data segment after the calls. Field names follow published
 * descriptions of the heap (e.g. Pietrek, "Windows Internals"); offsets and
 * values are what was observed. ARCHITECTURE.md 9.2 lists the findings.
 *
 * Instance data: word 06h of the segment points to the heap information
 * block (pHeap).
 *
 * Arenas: the heap is a doubly linked list of 4-aligned arenas, from a
 * first to a last sentinel. Every arena starts with
 *     +0  prev arena | flags (bit 0 busy, bit 1 moveable)
 *     +2  next arena (the size of an arena is next - this)
 * A free arena continues with
 *     +4  size, +6 previous free arena, +8 next free arena
 * and the free list runs in address order from the first sentinel to the
 * last. The sentinels are busy fixed arenas of size 0Ah whose free-list
 * links close the list (first: prev free = itself, last: next free =
 * itself). Fixed blocks start at arena+4, so their handle is their near
 * pointer (always a multiple of 4). Moveable blocks keep their handle at
 * arena+4 and start at arena+6.
 *
 * Arena sizes: max(0Ch, round4(n + 4)) for fixed and max(0Ch,
 * round4(n + 6)) for moveable blocks; LocalSize returns the arena size
 * less 4 or 6. A free arena is split only if at least 14h bytes remain;
 * otherwise the block gets all of it. Fixed blocks are taken from the
 * lowest free arena that fits, moveable blocks from the top of the highest
 * one. Freed arenas merge with free neighbours; freed memory keeps its
 * contents except for the free-arena fields.
 *
 * The information block is itself the data of a busy fixed arena of size
 * 30h right after the first sentinel (see LI_* below).
 *
 * Moveable handles point into handle tables: fixed blocks of a count word
 * (hdelta = 20h entries), the 4-byte entries, and a word linking to the
 * previously made table (htable is the newest). Handles are therefore
 * 2 mod 4. An entry is
 *     +0  near address of the data (0 when discarded)
 *     +2  flags byte (LMEM_DISCARDABLE >> 8 bits, 40h discarded),
 *     +3  lock count
 * A free entry holds the next free entry and FFFFh; a new table's entries
 * are chained in ascending order, freed handles are pushed on the front.
 * The handle is taken (and a table made) before the block is allocated.
 *
 * Growing: when a request does not fit, the segment is reallocated to
 * round32(GlobalSize + arena size + extra + 18h) and the new space joins
 * the heap end. (That 18h is the observed slack; any value in 15h..18h
 * gives the same sizes, since arenas are multiples of 4.) Observed with
 * KRNL286 too (tests/apps/tk3.c): the segment grows by the same amount,
 * so the formula starts from GlobalSize rounded down to 32 (KRNL286's
 * sizes are odd multiples of 10h).
 */
#include "kernel.h"

/* ---- heap information block (offsets from pHeap) ----
   KRNL286's layout (tests/apps/tk53.c, Windows 3.1 under KRNL286: the
   block after LocalInit, and which word Microsoft's TOOLHELP checks:
   GlobalEntry's wHeapPresent goes to 0 when the word at 22h, "LH", is
   zeroed and for no other one). w16 had KRNL386's (first and last
   sentinels and the discard total as dwords, the signature at 28h), and
   TOOLHELP found no local heap anywhere (US14's heap walk). */
#ifdef KRNL386
/* KRNL386's (tests/apps/tk53.c under Microsoft's KRNL386: "LH" at 28h is
   the word TOOLHELP checks there; the block after LocalInit as dumped:
   first sentinel 06h, last 0Ah and the discard total 10h dwords, handle
   table 14h, free handle 16h, delta 18h (20h), a KERNEL near pointer 1Ah,
   notify 1Eh, lock 22h, growth 24h (200h), minimum 26h; 2Ah bytes) */
#define LI_CHECK        0x00
#define LI_FREEZE       0x02
#define LI_ITEMS        0x04    /* number of arenas */
#define LI_FIRST        0x06    /* first sentinel (dword) */
#define LI_LAST         0x0A    /* last sentinel (dword) */
#define LI_NCOMPACT     0x0E    /* byte */
#define LI_DISLEVEL     0x0F    /* byte */
#define LI_DISTOTAL     0x10    /* dword */
#define LI_HTABLE       0x14    /* newest handle table */
#define LI_HFREE        0x16    /* first free handle */
#define LI_HDELTA       0x18    /* entries per new handle table */
#define LI_EXPAND       0x1A    /* (3.1: a near procedure in KERNEL) */
#define LI_PSTATS       0x1C
#define LI_NOTIFY       0x1E    /* far pointer, LocalNotify procedure */
#define LI_LOCK         0x22
#define LI_EXTRA        0x24    /* extra bytes when growing */
#define LI_MINSIZE      0x26    /* last - first + 0Ah */
#define LI_MAGIC        0x28
#define LI_SIZE         0x2A
#else
#define LI_CHECK        0x00
#define LI_FREEZE       0x02
#define LI_ITEMS        0x04    /* number of arenas */
#define LI_FIRST        0x06    /* first sentinel */
#define LI_LAST         0x08    /* last sentinel */
#define LI_NCOMPACT     0x0A    /* byte */
#define LI_DISLEVEL     0x0B    /* byte */
#define LI_DISTOTAL     0x0C
#define LI_HTABLE       0x0E    /* newest handle table */
#define LI_HFREE        0x10    /* first free handle */
#define LI_HDELTA       0x12    /* entries per new handle table */
#define LI_EXPAND       0x14    /* (3.1: a near procedure in KERNEL) */
#define LI_PSTATS       0x16
#define LI_NOTIFY       0x18    /* far pointer, LocalNotify procedure */
#define LI_LOCK         0x1C
#define LI_EXTRA        0x1E    /* extra bytes when growing */
#define LI_MINSIZE      0x20    /* last - first + 0Ah */
#define LI_MAGIC        0x22
#define LI_SIZE         0x24
#endif

#define LH_MAGIC        0x484C  /* "LH" */
#define LH_HDELTA       0x0020
#define LH_EXTRA        0x0200

/* ---- arenas ---- */
#define LA_BUSY         0x0001
#define LA_MOVEABLE     0x0002
#define LA_FLAGS        0x0003
#define LA_PREV         0
#define LA_NEXT         2
#define LA_SIZE         4       /* free arenas */
#define LA_FREEPREV     6
#define LA_FREENEXT     8
#define LA_HANDLE       4       /* moveable arenas */

#define SENTINEL_SIZE   0x000A
#define MIN_ARENA       0x000C
#define SPLIT_MIN       0x0014  /* smallest remainder that is split off */
#define GROW_SLOP       0x0018

/* ---- handle table entries ---- */
#define HE_ADDR         0
#define HE_FLAGS        2       /* byte */
#define HE_LOCK         3       /* byte */
#define HE_FREE         0xFFFF  /* word at +2 of a free entry */
#define HF_DISCARDABLE  0x0F
#define HF_DISCARDED    0x40

#define LMEM_FIXED      0x0000
#define LMEM_MOVEABLE   0x0002
#define LMEM_NOCOMPACT  0x0010
#define LMEM_NODISCARD  0x0020
#define LMEM_ZEROINIT   0x0040
#define LMEM_MODIFY     0x0080
#define LMEM_DISCARDABLE 0x0F00

/* A local heap's segment grows to at most 64K less 16 bytes (Pietrek,
   LocalNotifyDefault: "If this wraps around the 64K limit, then 64K minus
   16 is used as the new size of the global block"). A full 64K would take
   paras_for's 1002h paragraphs, two selector tiles: GlobalReAlloc would
   move the block to a new selector run (grow_tiles), freeing the selector
   the heap, its owner's DS and fixups like KEYBOARD's call into USER
   still use. */
#define SEG_MAX         0xFFF0UL

typedef struct lheap {
    u16 seg;
    u16 info;                   /* pHeap */
} lheap;

#define W(s, o)  (*(u16 FAR *)MK_FP((s), (o)))
#define B(s, o)  (*(u8 FAR *)MK_FP((s), (o)))
#define I(hp, f) W((hp)->seg, (hp)->info + (f))

/* limit of a selector (LSL); returns 0 if it is not accessible */

/* (string instructions: they were C loops a byte at a time, the second
   KERNEL audit, performance 7) */
static void mback(u16 seg, u16 to, u16 from, u16 n);
#pragma aux mback = \
    "push ds" \
    "mov ds, ax" \
    "mov es, ax" \
    "std" \
    "rep movsb" \
    "cld" \
    "pop ds" \
    parm [ax] [di] [si] [cx] modify exact [es si di cx];

static void kmemmove(u16 seg, u16 to, u16 from, u16 n)
{
    if (!n)
        return;
    if (to < from)
        kmemcpy(MK_FP(seg, to), MK_FP(seg, from), n);
    else
        mback(seg, to + n - 1, from + n - 1, n);
}

static int heap_of(u16 seg, lheap *hp)
{
    u16 info, lim;
    if (!seg || (lim = sel_lim16(seg)) < 0x0F)      /* (one LSL: the second */
        return 0;                                   /* KERNEL audit, perf 13) */
    info = W(seg, 6);
    if (!info || (u32)info + LI_SIZE > (u32)lim + 1)
        return 0;
    hp->seg = seg;
    hp->info = info;
    return I(hp, LI_MAGIC) == LH_MAGIC;
}

/* ---- arena helpers ---- */

static u16 a_prev(const lheap *hp, u16 a) { return W(hp->seg, a + LA_PREV) & ~LA_FLAGS; }
static u16 a_next(const lheap *hp, u16 a) { return W(hp->seg, a + LA_NEXT); }
static u16 a_flags(const lheap *hp, u16 a) { return W(hp->seg, a + LA_PREV) & LA_FLAGS; }
static u16 a_size(const lheap *hp, u16 a) { return a_next(hp, a) - a; }
static int a_free(const lheap *hp, u16 a) { return !(a_flags(hp, a) & LA_BUSY); }

static void set_prev(const lheap *hp, u16 a, u16 prev, u16 flags)
{
    W(hp->seg, a + LA_PREV) = prev | flags;
}

/* Is `a` the start of an arena of this heap (structurally consistent)? */
static int is_arena(const lheap *hp, u16 a)
{
    u16 first = I(hp, LI_FIRST), last = I(hp, LI_LAST), n, p;
    if (a & 3 || a <= first || a >= last)
        return 0;
    n = a_next(hp, a);
    p = a_prev(hp, a);
    if (n <= a || n > last || p >= a || p < first)
        return 0;
    return a_next(hp, p) == a && a_prev(hp, n) == a;
}

static u16 arena_need(u16 n, int moveable)
{
    u32 s = ((u32)n + (moveable ? 6 : 4) + 3) & ~3UL;
    if (s < MIN_ARENA)
        s = MIN_ARENA;
    return s > 0xFFF0UL ? 0 : (u16)s;
}

/* free list, address ordered, closed by the sentinels */
static void fl_unlink(const lheap *hp, u16 a)
{
    u16 p = W(hp->seg, a + LA_FREEPREV), n = W(hp->seg, a + LA_FREENEXT);
    W(hp->seg, p + LA_FREENEXT) = n;
    W(hp->seg, n + LA_FREEPREV) = p;
}

static void fl_link_after(const lheap *hp, u16 p, u16 a)
{
    u16 n = W(hp->seg, p + LA_FREENEXT);
    W(hp->seg, a + LA_FREEPREV) = p;
    W(hp->seg, a + LA_FREENEXT) = n;
    W(hp->seg, p + LA_FREENEXT) = a;
    W(hp->seg, n + LA_FREEPREV) = a;
}

/* the nearest free arena below `a`, or the first sentinel */
static u16 free_below(const lheap *hp, u16 a)
{
    u16 first = I(hp, LI_FIRST);
    do
        a = a_prev(hp, a);
    while (a != first && !a_free(hp, a));
    return a;
}

/* Turn busy arena `a` into a free one and merge it with free neighbours.
   Returns the resulting free arena. */
static u16 release(const lheap *hp, u16 a)
{
    u16 n = a_next(hp, a), p = a_prev(hp, a);

    set_prev(hp, a, p, 0);
    fl_link_after(hp, free_below(hp, a), a);
    if (a_free(hp, n) && n != I(hp, LI_LAST)) {
        fl_unlink(hp, n);
        W(hp->seg, a + LA_NEXT) = a_next(hp, n);
        set_prev(hp, a_next(hp, n), a, a_flags(hp, a_next(hp, n)));
        I(hp, LI_ITEMS)--;
    }
    if (a_free(hp, p) && p != I(hp, LI_FIRST)) {
        fl_unlink(hp, a);
        W(hp->seg, p + LA_NEXT) = a_next(hp, a);
        set_prev(hp, a_next(hp, a), p, a_flags(hp, a_next(hp, a)));
        I(hp, LI_ITEMS)--;
        a = p;
    }
    W(hp->seg, a + LA_SIZE) = a_size(hp, a);
    return a;
}

/* Split busy arena `a` so that it keeps `keep` bytes, if enough remains. */
static void trim(const lheap *hp, u16 a, u16 keep)
{
    u16 rest, n;
    if (a_size(hp, a) - keep < SPLIT_MIN)
        return;
    n = a_next(hp, a);
    rest = a + keep;
    W(hp->seg, rest + LA_NEXT) = n;
    set_prev(hp, rest, a, LA_BUSY);
    set_prev(hp, n, rest, a_flags(hp, n));
    W(hp->seg, a + LA_NEXT) = rest;
    I(hp, LI_ITEMS)++;
    release(hp, rest);
}

/* Take `need` bytes from free arena `f`: fixed from its bottom, moveable
   from its top. Returns the new busy arena. Observed in the data of new
   blocks: the free arena is first split in two (the lower part's size
   becomes its new size, the upper part is linked into the free list after
   it), then the part wanted is unlinked; its free-arena fields stay. */
static u16 take(const lheap *hp, u16 f, u16 need, int moveable)
{
    u16 size = a_size(hp, f), at, n, a;
    u16 fl = LA_BUSY | (moveable ? LA_MOVEABLE : 0);

    if (size - need >= SPLIT_MIN) {
        at = moveable ? f + size - need : f + need;
        n = a_next(hp, f);
        set_prev(hp, at, f, 0);
        W(hp->seg, at + LA_NEXT) = n;
        set_prev(hp, n, at, a_flags(hp, n));
        W(hp->seg, f + LA_NEXT) = at;
        W(hp->seg, f + LA_SIZE) = at - f;
        W(hp->seg, at + LA_SIZE) = n - at;
        fl_link_after(hp, f, at);
        I(hp, LI_ITEMS)++;
        a = moveable ? at : f;
    } else {
        a = f;
    }
    fl_unlink(hp, a);
    set_prev(hp, a, a_prev(hp, a), fl);
    return a;
}

/* find a free arena of at least `need` bytes */
static u16 fit(const lheap *hp, u16 need, int moveable)
{
    u16 first = I(hp, LI_FIRST), last = I(hp, LI_LAST), f;
    if (!moveable) {
        for (f = W(hp->seg, first + LA_FREENEXT); f != last; f = W(hp->seg, f + LA_FREENEXT))
            if (a_size(hp, f) >= need)
                return f;
    } else {
        for (f = W(hp->seg, last + LA_FREEPREV); f != first; f = W(hp->seg, f + LA_FREEPREV))
            if (a_size(hp, f) >= need)
                return f;
    }
    return 0;
}

static u16 largest_free(const lheap *hp)
{
    u16 first = I(hp, LI_FIRST), last = I(hp, LI_LAST), f, m = 0;
    for (f = W(hp->seg, first + LA_FREENEXT); f != last; f = W(hp->seg, f + LA_FREENEXT))
        if (a_size(hp, f) > m)
            m = a_size(hp, f);
    return m;
}

static u16 h_lock(const lheap *hp, u16 h) { return B(hp->seg, h + HE_LOCK); }
static u16 h_flags(const lheap *hp, u16 h) { return B(hp->seg, h + HE_FLAGS); }

/* ---- the heap's LocalNotify procedure (tests/apps/tk54.c, Windows 3.1
   under KRNL286 and KRNL386 alike): KERNEL calls it, Pascal (wMsg, hMem,
   wArg), with DS = the heap's segment, DI = its information block and CX
   = wArg (TK106):
     LN_OUTOFMEM (0) when a request does not fit after compacting and
       discarding, wArg = the arena bytes it needs (1000 fixed: 3ECh);
       TRUE: KERNEL tries again (and asks again if it still does not fit),
       FALSE: the request fails. KERNEL's own procedure grows the heap's
       segment: with a procedure of the program's that answers FALSE the
       heap does not grow at all.
     LN_MOVE (1) when compaction has moved a moveable block: hMem its
       handle, wArg its old address.
     LN_DISCARD (2) before a discardable block is discarded: hMem its
       handle, wArg its flags byte (0Fh for LMEM_DISCARDABLE); FALSE keeps
       it (LocalCompact(FFFFh) then discards nothing).
   For LN_OUTOFMEM hMem is the largest free block's size (TK106).
   UNVERIFIED: whether the answer to LN_MOVE matters (w16: ignored) ---- */
#define LN_OUTOFMEM     0
#define LN_MOVE         1
#define LN_DISCARD      2

extern void __far __pascal notify_default_entry(void);   /* khook.asm */
extern u16 __cdecl lnotify_call(u16 ds, u32 proc, u16 msg, u16 h, u16 arg, u16 info);

static u16 notify(const lheap *hp, u16 msg, u16 h, u16 arg)
{
    u32 proc = *(u32 FAR *)MK_FP(hp->seg, hp->info + LI_NOTIFY);
    if (!proc)
        return msg != LN_OUTOFMEM;      /* UNVERIFIED: no procedure */
    return lnotify_call(hp->seg, proc, msg, h, arg, hp->info);
}

/* a procedure of the program's (not KERNEL's, which moves nothing for
   LN_MOVE): what it did to the heap is not known */
static int notify_own(const lheap *hp)
{
    u32 proc = *(u32 FAR *)MK_FP(hp->seg, hp->info + LI_NOTIFY);
    return proc && proc != (u32)(void __far *)notify_default_entry;
}

static int grow(const lheap *hp, u16 need);

/* KERNEL's procedure (khook.asm notify_default_entry, with the heap's
   DS): grows the heap for LN_OUTOFMEM, lets every block be discarded */
u16 KAPI LNDEFAULT(u16 ds, u16 msg, u16 h, u16 arg)
{
    lheap hp;
    (void)h;
    if (msg == LN_OUTOFMEM)
        return heap_of(ds, &hp) && grow(&hp, arg);
    return msg == LN_DISCARD;
}

/* the highest free arena above `a` of at least `need` bytes, else 0 */
static u16 fit_above(const lheap *hp, u16 a, u16 need)
{
    u16 first = I(hp, LI_FIRST), last = I(hp, LI_LAST), f;
    for (f = W(hp->seg, last + LA_FREEPREV); f != first && f > a; f = W(hp->seg, f + LA_FREEPREV))
        if (a_size(hp, f) >= need)
            return f;
    return 0;
}

/* Move unlocked moveable blocks up into free space directly above them
   (observed: LocalCompact moves a block into the hole above it); a block
   whose upper neighbour is in use goes to the highest free arena above
   it that holds it, past locked and fixed blocks (observed on 3.1, TK86
   "lcompact", both kernels: a block below a locked one went to the hole
   above it; w16 left it: the second KERNEL audit, H1).
   UNVERIFIED: the order in which Windows visits blocks. */
static void compact(const lheap *hp)
{
    u16 first = I(hp, LI_FIRST), a, f, s, fs, n, p, h, t;
    int moved;

    do {
        moved = 0;
        for (a = a_prev(hp, I(hp, LI_LAST)); a != first; a = a_prev(hp, a)) {
            if (a_flags(hp, a) != (LA_BUSY | LA_MOVEABLE))
                continue;
            f = a_next(hp, a);
            h = W(hp->seg, a + LA_HANDLE);
            if (h_lock(hp, h))
                continue;
            s = a_size(hp, a);
            p = a_prev(hp, a);
            if (!a_free(hp, f)) {
                f = fit_above(hp, a, s);
                if (!f)
                    continue;
                t = take(hp, f, s, 1);
                /* the handle word and the data (the arena's own header
                   stays) */
                kmemmove(hp->seg, t + LA_HANDLE, a + LA_HANDLE, s - LA_HANDLE);
                W(hp->seg, h + HE_ADDR) = t + 6;
                release(hp, a);
                notify(hp, LN_MOVE, h, a + 6);
                moved = 1;
                /* a program's procedure may have freed or moved blocks:
                   the arenas noted are no guide, the walk starts again */
                if (notify_own(hp))
                    break;
                /* on from the arena below the one that moved (now free,
                   perhaps merged with it) */
                a = a_next(hp, p);
                continue;
            }
            fs = a_size(hp, f);
            n = a_next(hp, f);
            fl_unlink(hp, f);
            kmemmove(hp->seg, a + fs, a, s);
            /* block now at a + fs, a free arena of fs bytes below it */
            set_prev(hp, a + fs, a, LA_BUSY | LA_MOVEABLE);
            W(hp->seg, a + fs + LA_NEXT) = n;
            set_prev(hp, n, a + fs, a_flags(hp, n));
            W(hp->seg, h + HE_ADDR) = a + fs + 6;
            set_prev(hp, a, p, LA_BUSY);
            W(hp->seg, a + LA_NEXT) = a + fs;
            release(hp, a);
            notify(hp, LN_MOVE, h, a + 6);
            moved = 1;
            if (notify_own(hp))
                break;                  /* (as above) */
            a = a + fs;
        }
    } while (moved);
}

static void discard_block(const lheap *hp, u16 h)
{
    u16 addr = W(hp->seg, h + HE_ADDR);
    if (addr)
        release(hp, addr - 6);
    W(hp->seg, h + HE_ADDR) = 0;
    B(hp->seg, h + HE_FLAGS) |= HF_DISCARDED;
}

/* discard the unlocked discardable blocks the notify procedure lets go
   (LN_DISCARD, asked once for each); returns whether any was.
   UNVERIFIED: whether Windows stops once the request would fit.
   Observed (TK62 "lcompact"): LocalCompact(-1) discards all 48 of 48
   blocks; w16 took 32 at most (KERNEL audit, L4): the candidates are
   taken NDISC at a time, each batch below the last one's lowest arena
   (discarding frees arenas above it only, and the arena where the scan
   stopped keeps its address when a freed one merges with it). */
#define NDISC 32
static int valid_handle(const lheap *hp, u16 h);

static int discard_all(const lheap *hp)
{
    u16 first = I(hp, LI_FIRST), a, h, cand[NDISC], n, i, low = 0xFFFF;
    int any = 0;
again:
    n = 0;
    /* the candidates first (discarding merges arenas), at most NDISC */
    for (a = a_prev(hp, I(hp, LI_LAST)); a != first && n < NDISC; a = a_prev(hp, a)) {
        if (a >= low || a_flags(hp, a) != (LA_BUSY | LA_MOVEABLE))
            continue;
        h = W(hp->seg, a + LA_HANDLE);
        if ((h_flags(hp, h) & HF_DISCARDABLE) && !h_lock(hp, h)) {
            cand[n++] = h;
            low = a;
        }
    }
    for (i = 0; i < n; i++) {
        h = cand[i];
        if (!W(hp->seg, h + HE_ADDR) || h_lock(hp, h))
            continue;
        if (!notify(hp, LN_DISCARD, h, h_flags(hp, h)))
            continue;
        /* (the procedure may have locked it, made it not discardable,
           or freed it and made another block under its handle) */
        if (valid_handle(hp, h) && W(hp->seg, h + HE_ADDR) && !h_lock(hp, h) &&
            (h_flags(hp, h) & HF_DISCARDABLE)) {
            discard_block(hp, h);
            any = 1;
        }
    }
    if (n == NDISC)
        goto again;
    return any;
}

/* Grow the heap's segment so that `need` more bytes fit (see top). */
static int grow(const lheap *hp, u16 need)
{
    u16 h = (u16)GlobalHandle(hp->seg);
    u32 old = GlobalSize(h), size;
    u16 last = I(hp, LI_LAST), nl, p, room;

    if (!h || !old)
        return 0;
    size = ((old & ~31UL) + need + I(hp, LI_EXTRA) + GROW_SLOP + 31) & ~31UL;
    if (size > SEG_MAX)
        size = SEG_MAX;
    nl = (u16)((size - 1 - SENTINEL_SIZE) & ~3UL);
    /* what the request will find: the new space and a free arena before
       the old last sentinel, which it joins (tests/apps/tk3.c "full":
       3.1 fills the heap up to the cap, KRNL286 to GlobalSize FFF0h) */
    room = nl > last ? nl - last : 0;
    p = a_prev(hp, last);
    if (!(a_flags(hp, p) & LA_BUSY))
        room += last - p;
    if (size <= old || nl <= last || room < need || !global_grow_heap(h, size))
        return 0;
    /* the heap ends at the segment's end, which is what GlobalSize says
       (KRNL286 gives 10h more than asked) */
    size = GlobalSize(h);
    if (size > SEG_MAX)
        size = SEG_MAX;
    nl = (u16)((size - 1 - SENTINEL_SIZE) & ~3UL);
    /* the old last sentinel becomes an arena; a new one ends the heap */
    p = W(hp->seg, last + LA_FREEPREV);
    set_prev(hp, nl, last, LA_BUSY);
    W(hp->seg, nl + LA_NEXT) = nl;
    W(hp->seg, nl + LA_SIZE) = SENTINEL_SIZE;
    W(hp->seg, nl + LA_FREEPREV) = p;
    W(hp->seg, nl + LA_FREENEXT) = nl;
    W(hp->seg, p + LA_FREENEXT) = nl;
    W(hp->seg, last + LA_NEXT) = nl;
    I(hp, LI_LAST) = nl;
    I(hp, LI_ITEMS)++;
    set_prev(hp, last, a_prev(hp, last), LA_BUSY);
    release(hp, last);
    return 1;
}

/* Allocate an arena of `need` bytes, compacting, discarding and growing
   as needed. UNVERIFIED: Windows' exact order of these steps; growing
   (verified) was observed only where nothing could be compacted. */
static u16 arena_alloc(const lheap *hp, u16 need, int moveable, u16 flags)
{
    u16 f;
    for (;;) {
        f = fit(hp, need, moveable);
        if (!f && !(flags & LMEM_NOCOMPACT)) {
            compact(hp);
            f = fit(hp, need, moveable);
        }
        /* (LMEM_NOCOMPACT: no discarding either, as the SDK has it; the
           discard and the compaction after it ran anyway) */
        if (!f && !(flags & (LMEM_NODISCARD | LMEM_NOCOMPACT)) && discard_all(hp)) {
            compact(hp);
            f = fit(hp, need, moveable);
        }
        /* the notify procedure; KERNEL's grows the heap (TK54) */
        if (f || !notify(hp, LN_OUTOFMEM, largest_free(hp), need))
            break;
    }
    return f ? take(hp, f, need, moveable) : 0;
}

/* ---- handles ---- */

static int valid_handle(const lheap *hp, u16 h)
{
    u16 addr;
    if ((h & 3) != 2 || h <= I(hp, LI_FIRST) || h >= I(hp, LI_LAST))
        return 0;
    if (W(hp->seg, h + HE_FLAGS) == HE_FREE)
        return 0;
    addr = W(hp->seg, h + HE_ADDR);
    if (!addr)
        return (h_flags(hp, h) & HF_DISCARDED) != 0;
    return (addr & 3) == 2 && is_arena(hp, addr - 6) &&
           a_flags(hp, addr - 6) == (LA_BUSY | LA_MOVEABLE) &&
           W(hp->seg, addr - 6 + LA_HANDLE) == h;
}

static int valid_fixed(const lheap *hp, u16 p)
{
    return !(p & 3) && is_arena(hp, p - 4) && a_flags(hp, p - 4) == LA_BUSY;
}

static u16 new_handle(const lheap *hp, u16 flags)
{
    u16 h = I(hp, LI_HFREE);
    if (!h) {
        u16 n = I(hp, LI_HDELTA), t, i;
        /* (a delta of 3FFFh or more wrapped the table's size, and the
           handles were written past it: KERNEL audit, H6) */
        u16 need = n < 0x3FF0 ? arena_need(2 + 4 * n + 2, 0) : 0;
        if (!n || !need || !(t = arena_alloc(hp, need, 0, flags)))
            return 0;
        t += 4;
        W(hp->seg, t) = n;
        for (i = 0; i < n; i++) {
            W(hp->seg, t + 2 + 4 * i + HE_ADDR) = i + 1 < n ? t + 2 + 4 * (i + 1) : 0;
            W(hp->seg, t + 2 + 4 * i + HE_FLAGS) = HE_FREE;
        }
        W(hp->seg, t + 2 + 4 * n) = I(hp, LI_HTABLE);
        I(hp, LI_HTABLE) = t;
        h = t + 2;
    }
    I(hp, LI_HFREE) = W(hp->seg, h + HE_ADDR);
    return h;
}

static void free_handle(const lheap *hp, u16 h)
{
    W(hp->seg, h + HE_ADDR) = I(hp, LI_HFREE);
    W(hp->seg, h + HE_FLAGS) = HE_FREE;
    I(hp, LI_HFREE) = h;
}

/* ---- LocalInit ---- */

/* Observed: start is rounded up to 4; the last sentinel goes at
   (end - 0Ah) & ~3; with start 0 the heap is the last `end` bytes of the
   segment. The first sentinel (0Ch bytes), the information arena (30h)
   and one free arena follow each other. */
static u16 local_init(u16 seg, u16 start, u16 end)
{
    lheap hp;
    u16 first, last, ia, fr;
    u32 segsize = (u32)sel_lim16(seg) + 1;

    if (!seg || segsize < 0x10)
        return 0;
    if (start == 0) {
        if (end > segsize)
            return 0;                   /* UNVERIFIED */
        start = (u16)(segsize - end);
        end = (u16)(segsize - 1);
    }
    first = (start + 3) & ~3;
    /* observed on 3.1 (TK66I "linit end=size", "end>size", both kernels,
       both modes): LocalInit(sel, 22h, 1000h) and (sel, 22h, 1001h) on
       a 1000h-byte block both make the heap, its last sentinel at FF4h,
       inside the block. Microsoft's COMPOBJ.DLL (OLE 2) makes its task
       allocator's heap so; w16 refused an end of the block's size, and
       CoInitialize failed with E_OUTOFMEMORY (StarOffice 3.1: "Error
       initializing object-system."). The limit is now the last
       sentinel's place: it must lie inside the segment. UNVERIFIED:
       what 3.1 does with an end further past the block (w16: 0) */
    if (end < SENTINEL_SIZE || first < start ||
        (u32)((end - SENTINEL_SIZE) & ~3) + SENTINEL_SIZE > segsize)
        return 0;
    /* observed on 3.1 (TK66 "linit", both kernels): with start 1, 4 or 8
       the first sentinel is at 0Ch, clear of the words before it (the
       heap pointer at 6); w16 put it at the start, and the heap pointer
       went over it (KERNEL audit, medium 6). UNVERIFIED: LocalInit(seg,
       0, 0) on a 64K segment (3.1's first arena wraps round to FFFCh;
       w16's is at 0Ch too) */
    if (first < 0x0C)
        first = 0x0C;
    last = (end - SENTINEL_SIZE) & ~3;
    ia = first + MIN_ARENA;
    fr = ia + 4 + ((LI_SIZE + 3) & ~3);
    /* UNVERIFIED: Windows 3.1 faulted on a heap this small instead */
    if (last < first || last - first < (fr - first) + MIN_ARENA)
        return 0;

    hp.seg = seg;
    hp.info = ia + 4;
    kmemset(MK_FP(seg, first), 0, fr + LA_FREENEXT + 2 - first);
    /* first sentinel */
    set_prev(&hp, first, first, LA_BUSY);
    W(seg, first + LA_NEXT) = ia;
    W(seg, first + LA_SIZE) = SENTINEL_SIZE;
    W(seg, first + LA_FREEPREV) = first;
    W(seg, first + LA_FREENEXT) = fr;
    /* information block */
    set_prev(&hp, ia, first, LA_BUSY);
    W(seg, ia + LA_NEXT) = fr;
    I(&hp, LI_ITEMS) = 4;
    I(&hp, LI_FIRST) = first;
    I(&hp, LI_LAST) = last;
    I(&hp, LI_HDELTA) = LH_HDELTA;
    *(u32 FAR *)MK_FP(seg, hp.info + LI_NOTIFY) = (u32)(void __far *)notify_default_entry;
    I(&hp, LI_EXTRA) = LH_EXTRA;
    I(&hp, LI_MINSIZE) = last - first + SENTINEL_SIZE;
    I(&hp, LI_MAGIC) = LH_MAGIC;
    /* the free arena */
    set_prev(&hp, fr, ia, 0);
    W(seg, fr + LA_NEXT) = last;
    W(seg, fr + LA_SIZE) = last - fr;
    W(seg, fr + LA_FREEPREV) = first;
    W(seg, fr + LA_FREENEXT) = last;
    /* last sentinel */
    set_prev(&hp, last, fr, LA_BUSY);
    W(seg, last + LA_NEXT) = last;
    W(seg, last + LA_SIZE) = SENTINEL_SIZE;
    W(seg, last + LA_FREEPREV) = fr;
    W(seg, last + LA_FREENEXT) = last;

    W(seg, 6) = hp.info;
    return 1;
}

/* InitTask: the task's heap is the last `heap` bytes of its data segment
   (observed: the same layout as LocalInit(DS, 0, heap)). */
int local_init_task(u16 ds, u16 heap)
{
    return local_init(ds, 0, heap);
}

/* ---- API (called through LOCALAPI in kentry.asm; seg = caller's DS) ---- */

u16 KAPI LInit(u16 ds, u16 seg, u16 start, u16 end)          /* KERNEL.4 */
{
    return local_init(seg ? seg : ds, start, end);
}

u16 KAPI LAlloc(u16 ds, u16 flags, u16 n)                     /* KERNEL.5 */
{
    lheap hp;
    u16 need, a, h;
    int moveable = (flags & LMEM_MOVEABLE) != 0;

    local_heap_check("LocalAlloc", ds);
    if (!heap_of(ds, &hp))
        return 0;
    need = arena_need(n, moveable);
    if (!need)
        return 0;
    if (!moveable) {
        if (!n)                         /* observed: fails */
            return 0;
        a = arena_alloc(&hp, need, 0, flags);
        if (!a)
            return 0;
        if (flags & LMEM_ZEROINIT)
            kmemset(MK_FP(ds, a + 4), 0, a_size(&hp, a) - 4);
        return a + 4;
    }
    h = new_handle(&hp, flags);
    if (!h)
        return 0;
    W(ds, h + HE_ADDR) = 0;
    B(ds, h + HE_FLAGS) = (u8)((flags & LMEM_DISCARDABLE) >> 8);
    B(ds, h + HE_LOCK) = 0;
    if (!n) {                           /* observed: a discarded block */
        B(ds, h + HE_FLAGS) |= HF_DISCARDED;
        return h;
    }
    a = arena_alloc(&hp, need, 1, flags);
    if (!a) {
        free_handle(&hp, h);
        return 0;
    }
    W(ds, a + LA_HANDLE) = h;
    W(ds, h + HE_ADDR) = a + 6;
    if (flags & LMEM_ZEROINIT)
        kmemset(MK_FP(ds, a + 6), 0, a_size(&hp, a) - 6);
    return h;
}

/* Resize busy arena `a` in place if possible; returns whether it is now
   at least `need` bytes. */
static int resize_in_place(const lheap *hp, u16 a, u16 need)
{
    u16 n = a_next(hp, a);
    if (a_size(hp, a) >= need) {
        trim(hp, a, need);
        return 1;
    }
    if (!a_free(hp, n) || n == I(hp, LI_LAST) || a_size(hp, a) + a_size(hp, n) < need)
        return 0;
    fl_unlink(hp, n);
    W(hp->seg, a + LA_NEXT) = a_next(hp, n);
    set_prev(hp, a_next(hp, n), a, a_flags(hp, a_next(hp, n)));
    I(hp, LI_ITEMS)--;
    trim(hp, a, need);
    return 1;
}

u16 KAPI LReAlloc(u16 ds, u16 h, u16 n, u16 flags)            /* KERNEL.6 */
{
    lheap hp;
    u16 a, b, need, old;

    local_heap_check("LocalReAlloc", ds);
    if (!heap_of(ds, &hp))
        return 0;
    if (h & 2) {
        if (!valid_handle(&hp, h))
            return 0;
        if (flags & LMEM_MODIFY) {
            /* UNVERIFIED: whether MODIFY without DISCARDABLE clears it */
            B(ds, h + HE_FLAGS) = (u8)((h_flags(&hp, h) & ~HF_DISCARDABLE) |
                                       ((flags & LMEM_DISCARDABLE) >> 8));
            return h;
        }
        if (!n) {
            /* observed: discards any unlocked moveable block, but only
               when LMEM_MOVEABLE is given */
            if (!(flags & LMEM_MOVEABLE) || h_lock(&hp, h))
                return 0;
            discard_block(&hp, h);
            return h;
        }
        need = arena_need(n, 1);
        if (!need)
            return 0;
        a = W(ds, h + HE_ADDR);
        if (!a) {                       /* discarded: allocate again */
            b = arena_alloc(&hp, need, 1, flags);
            if (!b)
                return 0;
            W(ds, b + LA_HANDLE) = h;
            W(ds, h + HE_ADDR) = b + 6;
            B(ds, h + HE_FLAGS) &= ~HF_DISCARDED;
            if (flags & LMEM_ZEROINIT)  /* UNVERIFIED */
                kmemset(MK_FP(ds, b + 6), 0, a_size(&hp, b) - 6);
            return h;
        }
        a -= 6;
        old = a_size(&hp, a);
        /* observed: a moveable block moves when it cannot grow in place,
           even while locked and without LMEM_MOVEABLE. The new place is
           found while the old block still exists. */
        if (!resize_in_place(&hp, a, need)) {
            /* UNVERIFIED: compaction during this allocation may move
               the block being resized; re-read its address afterwards.
               A discardable block may be discarded by it: then it stays
               discarded and the call fails (observed, tests/apps/tk3.c
               "full": 3.1 returned 0 with the block discarded; w16 copied
               from FFFAh, KERNEL audit #7). */
            b = arena_alloc(&hp, need, 1, flags);
            /* (or freed meanwhile by a LocalNotify procedure: its address
               word then holds the free list's link, which was taken as
               the block's address) */
            if (b && (!valid_handle(&hp, h) || !W(ds, h + HE_ADDR))) {
                release(&hp, b);        /* UNVERIFIED: 3.1 had no room */
                b = 0;
            }
            if (!b)
                return 0;
            a = W(ds, h + HE_ADDR) - 6;
            kmemcpy(MK_FP(ds, b + 6), MK_FP(ds, a + 6), old - 6);
            W(ds, b + LA_HANDLE) = h;
            W(ds, h + HE_ADDR) = b + 6;
            release(&hp, a);
            a = b;
        }
        if ((flags & LMEM_ZEROINIT) && a_size(&hp, a) > old)
            kmemset(MK_FP(ds, a + old), 0, a_size(&hp, a) - old);
        return h;
    }

    if (!valid_fixed(&hp, h))
        return 0;
    if (flags & LMEM_MODIFY)            /* observed: no effect on fixed */
        return h;
    a = h - 4;
    if (!n) {
        if (flags & LMEM_MOVEABLE)      /* observed: frees the block */
            release(&hp, a);
        return 0;
    }
    need = arena_need(n, 0);
    if (!need)
        return 0;
    old = a_size(&hp, a);
    if (!resize_in_place(&hp, a, need)) {
        if (!(flags & LMEM_MOVEABLE))   /* observed: fails */
            return 0;
        b = arena_alloc(&hp, need, 0, flags);
        if (!b)
            return 0;
        kmemcpy(MK_FP(ds, b + 4), MK_FP(ds, a + 4), old - 4);
        release(&hp, a);
        a = b;
    }
    if ((flags & LMEM_ZEROINIT) && a_size(&hp, a) > old)
        kmemset(MK_FP(ds, a + old), 0, a_size(&hp, a) - old);
    return a + 4;
}

/* Observed: returns 0 whether or not the handle was valid, and frees
   locked blocks too. */
u16 KAPI LFree(u16 ds, u16 h)                                 /* KERNEL.7 */
{
    lheap hp;
    local_heap_check("LocalFree", ds);
    if (!heap_of(ds, &hp))
        return 0;
    if (h & 2) {
        if (valid_handle(&hp, h)) {
            if (W(ds, h + HE_ADDR))
                release(&hp, W(ds, h + HE_ADDR) - 6);
            free_handle(&hp, h);
        }
    } else if (valid_fixed(&hp, h)) {
        release(&hp, h - 4);
    }
    return 0;
}

/* Observed: the lock count stops at FFh and then stays there. */
u16 KAPI LLock(u16 ds, u16 h)                                 /* KERNEL.8 */
{
    lheap hp;
    if (!heap_of(ds, &hp))
        return 0;
    if (h & 2) {
        if (!valid_handle(&hp, h) || !W(ds, h + HE_ADDR))
            return 0;
        if (h_lock(&hp, h) < 0xFF)
            B(ds, h + HE_LOCK)++;
        return W(ds, h + HE_ADDR);
    }
    return valid_fixed(&hp, h) ? h : 0;
}

/* Observed: returns the new lock count (0 for fixed blocks). */
u16 KAPI LUnlock(u16 ds, u16 h)                               /* KERNEL.9 */
{
    lheap hp;
    u16 l;
    if (!heap_of(ds, &hp) || !(h & 2) || !valid_handle(&hp, h))
        return 0;
    l = h_lock(&hp, h);
    if (l && l < 0xFF)
        B(ds, h + HE_LOCK) = (u8)--l;
    return l;
}

u16 KAPI LSize(u16 ds, u16 h)                                 /* KERNEL.10 */
{
    lheap hp;
    if (!heap_of(ds, &hp))
        return 0;
    if (h & 2) {
        if (!valid_handle(&hp, h) || !W(ds, h + HE_ADDR))
            return 0;
        return a_size(&hp, W(ds, h + HE_ADDR) - 6) - 6;
    }
    return valid_fixed(&hp, h) ? a_size(&hp, h - 4) - 4 : 0;
}

/* Observed: the handle for a block's address; 0 for anything else
   (including a moveable handle itself). */
u16 KAPI LHandle(u16 ds, u16 p)                               /* KERNEL.11 */
{
    lheap hp;
    u16 h;
    if (!heap_of(ds, &hp))
        return 0;
    if (p & 2) {
        if ((p & 3) != 2 || p < 2 || p > sel_lim16(ds))
            return 0;                   /* (past the segment: audit, medium 5) */
        h = W(ds, p - 2);
        return valid_handle(&hp, h) && W(ds, h + HE_ADDR) == p ? h : 0;
    }
    return valid_fixed(&hp, p) ? p : 0;
}

/* Observed: flags byte in the high byte, lock count in the low one;
   0 for fixed blocks. */
u16 KAPI LFlags(u16 ds, u16 h)                                /* KERNEL.12 */
{
    lheap hp;
    if (!heap_of(ds, &hp) || !(h & 2) || !valid_handle(&hp, h))
        return 0;
    return ((u16)h_flags(&hp, h) << 8) | h_lock(&hp, h);
}

/* Observed: moves unlocked moveable blocks up; discards unlocked
   discardable blocks only if the largest free arena is still smaller
   than requested; returns the largest free arena less 6. The bytes at
   +0Eh/+0Fh read 00h/10h after a call whose request was met without
   discarding and FFh/00h after one that was not (even with nothing to
   discard). UNVERIFIED: what they mean. */
u16 KAPI LCompact(u16 ds, u16 want)                           /* KERNEL.13 */
{
    lheap hp;
    u16 m;
    int discarding;

    if (!heap_of(ds, &hp))
        return 0;
    compact(&hp);
    m = largest_free(&hp);
    discarding = (m < 6 ? 0 : m - 6) < want;
    if (discarding && discard_all(&hp)) {
        compact(&hp);
        m = largest_free(&hp);
    }
    B(ds, hp.info + LI_NCOMPACT) = discarding ? 0xFF : 0x00;
    B(ds, hp.info + LI_DISLEVEL) = discarding ? 0x00 : 0x10;
    return m < 6 ? 0 : m - 6;
}

/* ---- for the Windows boot (Microsoft's GDI and USER import these;
   ARCHITECTURE.md 9.4). UNVERIFIED against Windows 3.1: the SDK's
   descriptions only. ---- */

static u16 count_free(const lheap *hp)
{
    u16 first = I(hp, LI_FIRST), last = I(hp, LI_LAST), f, n = 0;
    for (f = W(hp->seg, first + LA_FREENEXT); f != last; f = W(hp->seg, f + LA_FREENEXT))
        n += a_size(hp, f);
    return n;
}

/* free and total bytes of the local heap in seg: HIWORD total (last
   sentinel - first), LOWORD free; 0 without a heap */
u32 local_spaces(u16 seg)
{
    lheap hp;
    if (!heap_of(seg, &hp))
        return 0;
    return ((u32)(I(&hp, LI_LAST) - I(&hp, LI_FIRST)) << 16) | count_free(&hp);
}

/* LocalCountFree (KERNEL.161): free bytes in the caller's heap */
u16 KAPI LCountFree(u16 ds)
{
    return (u16)local_spaces(ds);
}

/* LocalHeapSize (KERNEL.162): bytes the caller's heap spans */
u16 KAPI LHeapSize(u16 ds)
{
    return (u16)(local_spaces(ds) >> 16);
}

/* LocalShrink (KERNEL.121): the heap in hseg (0: the caller's DS)
   compacted and its segment made smaller. Observed (tests/apps/tk54.c,
   3.1 under KRNL286 and KRNL386 alike; a heap made by LocalInit(sel, 16,
   511) in a 512-byte block, grown to FF0h, everything freed): the new end
   is first + max(cb, the heap's minimum size, info 20h) + 2, the last
   sentinel at (end - 0Ah) & ~3 as LocalInit puts it, the segment
   reallocated to end bytes (back to 210h under KRNL286 for cb 0; 430h for
   cb 400h), and the result is last - first + 0Ah (1EEh, 402h). A block
   still in use keeps its place: the heap does not end below it.
   UNVERIFIED: hseg as a handle (w16: or 1, the selector), discarding. */
u16 KAPI LShrink(u16 ds, u16 hseg, u16 cb)
{
    lheap hp;
    u16 first, last, top, p, q, nl, h;
    u32 end;
    if (hseg)
        ds = hseg | 1;
    if (!heap_of(ds, &hp))
        return 0;
    compact(&hp);
    first = I(&hp, LI_FIRST);
    last = I(&hp, LI_LAST);
    p = a_prev(&hp, last);
    top = a_free(&hp, p) ? p : last;    /* the end of the blocks in use */
    end = (u32)first + (cb > I(&hp, LI_MINSIZE) ? cb : I(&hp, LI_MINSIZE)) + 2;
    nl = end - SENTINEL_SIZE > 0xFFFFUL ? last : (u16)((end - SENTINEL_SIZE) & ~3UL);
    if (nl < top)
        nl = top;
    if (nl > top && nl - top < MIN_ARENA)
        nl = top;                       /* no free arena that small */
    if (nl >= last)
        return last - first + SENTINEL_SIZE;
    /* the free arena below the last sentinel shrinks or becomes it */
    q = W(hp.seg, last + LA_FREEPREV);  /* the free arena before the sentinel */
    if (nl == p) {
        q = W(hp.seg, p + LA_FREEPREV);
        I(&hp, LI_ITEMS)--;
    } else {
        W(hp.seg, p + LA_NEXT) = nl;
        W(hp.seg, p + LA_SIZE) = nl - p;
    }
    set_prev(&hp, nl, nl == p ? a_prev(&hp, p) : p, LA_BUSY);
    W(hp.seg, nl + LA_NEXT) = nl;
    W(hp.seg, nl + LA_SIZE) = SENTINEL_SIZE;
    W(hp.seg, nl + LA_FREEPREV) = q;
    W(hp.seg, nl + LA_FREENEXT) = nl;
    W(hp.seg, q + LA_FREENEXT) = nl;
    I(&hp, LI_LAST) = nl;
    h = (u16)GlobalHandle(hp.seg);
    if (h)
        GlobalReAlloc(h, (u32)nl + SENTINEL_SIZE, 0);
    return nl - first + SENTINEL_SIZE;
}

/* LocalHandleDelta (KERNEL.310, SDK): the number of handles a new handle
   table of the caller's heap gets; a nonzero argument sets it first.
   Returns the value in effect. (Write asks for it with GetProcAddress
   and faulted when w16 did not export it.) UNVERIFIED: limits. */
u16 KAPI LHDelta(u16 ds, u16 n)
{
    lheap hp;
    if (!heap_of(ds, &hp))
        return 0;
    if (n)
        I(&hp, LI_HDELTA) = n;
    return I(&hp, LI_HDELTA);
}

/* LocalNotify (KERNEL.14, Windows 2.x SDK): the heap's notification
   procedure, in the information block; returns the previous one.
   Observed on 3.1 (tests/apps/tk50.c): KRNL286 keeps it at 18h of its
   information block (w16 keeps it there too), the
   default is a procedure in KERNEL (here notify_default_entry, which
   grows the heap). How KERNEL calls it: the notify section above (TK54). */
u32 KAPI LNotify(u16 ds, u32 proc)
{
    lheap hp;
    u32 FAR *p, old;
    if (!heap_of(ds, &hp))
        return 0;
    p = (u32 FAR *)MK_FP(hp.seg, hp.info + LI_NOTIFY);
    old = *p;
    *p = proc;
    return old;
}

/* ---- [w16] heapcheck=1: the local heap of segment seg checked whole
   (global.c's heap_check calls it for every DGROUP). Returns 0 if
   consistent, else a description, with *at the offending arena. ---- */
const char *local_check(u16 seg, u16 *at)
{
    lheap hp;
    u16 first, last, a, n, items = 0, lim, f, pf;
    *at = 0;
    if (!heap_of(seg, &hp))
        return 0;                       /* no heap (yet): nothing to check */
    lim = sel_lim16(seg);
    first = I(&hp, LI_FIRST);
    last = I(&hp, LI_LAST);
    if (first & 3 || last & 3 || last <= first || (u32)last + SENTINEL_SIZE > (u32)lim + 1)
        return "local heap: bad first/last";
    for (a = first; a != last; a = n) {
        *at = a;
        n = a_next(&hp, a);
        if (n <= a || n > last || n & 3)
            return "local heap: bad next";
        if (a_prev(&hp, n) != a)
            return "local heap: next's prev is not this arena";
        if (a != first && a_flags(&hp, a) & LA_BUSY && a_flags(&hp, a) & LA_MOVEABLE) {
            u16 h = W(seg, a + LA_HANDLE);
            if ((h & 3) != 2 || (u32)h + 4 > (u32)lim + 1 || W(seg, h + HE_ADDR) != a + 6)
                return "local heap: moveable arena and its handle disagree";
        }
        if (++items == 0)
            return "local heap: no end";
    }
    /* the free list, in address order */
    pf = first;
    for (f = W(seg, first + LA_FREENEXT); f != last; f = W(seg, f + LA_FREENEXT)) {
        *at = f;
        if (f <= pf || f > last || f & 3 || !is_arena(&hp, f) || !a_free(&hp, f))
            return "local heap: bad free list";
        if (W(seg, f + LA_SIZE) != a_size(&hp, f) || W(seg, f + LA_FREEPREV) != pf)
            return "local heap: free arena's size or link";
        pf = f;
    }
    *at = 0;
    return 0;
}
