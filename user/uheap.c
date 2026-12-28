/**
 * @file uheap.c
 * @brief USER's heaps besides DGROUP and the menu heaps (ARCHITECTURE.md
 *        10.3, "USER's other heaps").
 *
 * Windows 3.1 keeps little in USER's DGROUP beyond what tools read there:
 * probe US15 found window text and the global atom table (which holds the
 * properties' string names) in a heap of their own, a 100h-byte local heap
 * at start (US14's "unknown" heap), apart from DGROUP and the two menu
 * heaps, and GetFreeSystemResources does not count it (US15: with that heap
 * full of window titles, GFSR_USERRESOURCES still said 44%). w16 goes
 * further, with three such heaps, each a moveable global block of its own
 * made a local heap with LocalInit (as menu.c's):
 *   - the global atom heap (GlobalAddAtom & co., properties' names), as
 *     3.1's; its atom table is made with InitAtomTable in it;
 *   - the string heaps: window text (more made as they fill), class menu
 *     names (in the first);
 *   - the object heap: what applications never reach directly - property
 *     lists, hooks, the DC cache, scroll-bar state, window placements, the
 *     list box items and strings.
 * None of them is counted by GetFreeSystemResources, which keeps 3.1's
 * rule over the heaps 3.1 has (DGROUP and the two menu heaps; init.c).
 *
 * Blocks are fixed (LMEM_FIXED: a handle is the block's offset) and
 * reached as MK_FP(heap selector, handle) through UH_PTR; the Local*
 * calls go through uentry.asm's lh_* and the atom calls through at_*.
 * A heap's selector is taken again after each allocation in it (the
 * segment grows and could get a new one), and no far pointer into a heap
 * is kept across a call that allocates in it or sends a message. Nothing
 * here may be touched at interrupt time.
 */
#include "user.h"

/** The atom heap's size at the start and its atom table's: 3.1's, the table
 *  using 98h bytes (US14, US15). */
#define ATOMHEAP_SIZE 0x100
#define ATOM_BUCKETS  37
/** The other heaps' size at the start. */
#define HEAP_SIZE     0x418
/** Where a heap starts in its segment (LocalInit). */
#define HEAP_START    0x12

UHEAP uhAtoms, uhStrs[NSTRHEAPS], uhObj;
/** How many of uhStrs there are. */
static int nstrheaps;
WORD ext_user_heap;             /* [w16] ExtendedUserHeap (win.c) */

/**
 * @brief Takes a heap's selector again, after what may have grown it.
 * @param hp the heap; one that was never made gets 0
 */
static void retake_sel(UHEAP *hp)
{
    hp->sel = hp->h ? HIWORD(GlobalHandle((UINT)hp->h)) : 0;
}

/**
 * @brief Makes a heap.
 * @param hp   receives it; left as it was on failure
 * @param size its size at the start, in bytes
 * @return FALSE if there is no memory
 */
static BOOL make(UHEAP *hp, WORD size)
{
    UHEAP heap;
    heap.h = GlobalAlloc(GMEM_DDESHARE | GMEM_MOVEABLE | GMEM_ZEROINIT, size);
    if (!heap.h)
        return FALSE;
    retake_sel(&heap);
    if (!LocalInit(heap.sel, HEAP_START, size - 1)) {
        GlobalFree(heap.h);
        return FALSE;
    }
    retake_sel(&heap);
    *hp = heap;
    return TRUE;
}

/** @brief Makes the heaps: user_init, before anything is allocated in them. */
void uheaps_init(void)
{
    if (make(&uhAtoms, ATOMHEAP_SIZE)) {
        at_init(uhAtoms.sel, ATOM_BUCKETS);
        retake_sel(&uhAtoms);
    }
    if (make(&uhStr, HEAP_SIZE))
        nstrheaps = 1;
    make(&uhObj, HEAP_SIZE);
    ext_user_heap = GetPrivateProfileInt("w16", "ExtendedUserHeap", 0, "SYSTEM.INI") != 0;
}

/* ---- blocks ---- */

/**
 * @brief Allocates a fixed block.
 * @param hp    the heap
 * @param flags LMEM_ flags; LMEM_MOVEABLE is taken out
 * @param n     its size in bytes
 * @return its handle, which is its offset; 0 if there is no room
 */
WORD uh_alloc(UHEAP *hp, UINT flags, UINT n)
{
    WORD r;
    if (!hp->sel)
        return 0;
    r = lh_alloc(hp->sel, flags & ~LMEM_MOVEABLE, n);
    retake_sel(hp);
    return r;
}

/**
 * @brief Changes a block's size; new bytes are 0.
 * @param hp the heap
 * @param h  the block; 0 for a new one
 * @param n  its new size in bytes
 * @return its handle, a new one if it had to move; 0 if there is no room (h
 *         is then as it was)
 */
WORD uh_realloc(UHEAP *hp, WORD h, UINT n)
{
    WORD r;
    if (!h)
        return uh_alloc(hp, LMEM_FIXED | LMEM_ZEROINIT, n);
    /* LMEM_MOVEABLE: a fixed block may move to grow (its handle with it) */
    r = lh_realloc(hp->sel, h, n, LMEM_MOVEABLE | LMEM_ZEROINIT);
    retake_sel(hp);
    return r;
}

/**
 * @brief Frees a block.
 * @param hp the heap
 * @param h  the block; 0 is let pass
 */
void uh_free(UHEAP *hp, WORD h)
{
    if (h && hp->sel)
        lh_free(hp->sel, h);
}

/**
 * @brief A block's size.
 * @param hp the heap
 * @param h  the block
 * @return its size in bytes, 0 for no block
 */
UINT uh_size(UHEAP *hp, WORD h)
{
    return h && hp->sel ? lh_size(hp->sel, h) : 0;
}

/* ---- strings ---- */

/**
 * @brief Copies bytes to a new block.
 * @param hp the heap
 * @param s  the bytes, not in hp (it may move)
 * @param n  how many
 * @return the block; 0 if there is no room
 */
static WORD copy_in(UHEAP *hp, LPCSTR s, WORD n)
{
    WORD r = uh_alloc(hp, LMEM_FIXED, n);
    if (r)
        fmemcpy(UH_PTR(hp, r), s, n);
    return r;
}

/**
 * @brief Copies a string to a heap.
 * @param hp the heap
 * @param s  the string, not in hp; or NULL
 * @return the copy; 0 for NULL, or if there is no room
 */
WORD uh_strdup_in(UHEAP *hp, LPCSTR s)
{
    return s ? copy_in(hp, s, lstr_len(s) + 1) : 0;
}

/**
 * @brief Copies a string to the first string heap.
 * @param s the string, not in that heap; or NULL
 * @return the copy; 0 for NULL, or if there is no room
 */
WORD uh_strdup(LPCSTR s)
{
    return uh_strdup_in(&uhStr, s);
}

/**
 * @brief Copies a window's text to the first string heap with room; a new
 *        one is made when none has.
 *
 * With up to NSTRHEAPS of them, window text has room beyond one 64K heap,
 * where 3.1's CreateWindow fails once its text heap is full (US15).
 * @param s    the text, not in a string heap
 * @param heap receives the heap's place in uhStrs (0 on failure)
 * @return the copy; 0 if there is no room anywhere
 */
WORD uh_text(LPCSTR s, WORD *heap)
{
    WORD i, r, n = lstr_len(s) + 1;
    for (i = 0; i < NSTRHEAPS; i++) {
        if (i == nstrheaps) {
            if (!make(&uhStrs[i], HEAP_SIZE))
                break;
            nstrheaps++;
        }
        r = copy_in(&uhStrs[i], s, n);
        if (r) {
            *heap = i;
            return r;
        }
    }
    *heap = 0;
    return 0;
}

/* ---- the global atom table (USER.268-271; properties' names) ---- */

/**
 * @brief GlobalAddAtom.
 * @param s the name, or a number (MAKEINTATOM)
 * @return the atom; 0 on failure
 */
ATOM ga_add(LPCSTR s)
{
    ATOM a;
    if (!uhAtoms.sel)
        return 0;
    a = at_add(uhAtoms.sel, s);
    retake_sel(&uhAtoms);
    return a;
}

/**
 * @brief GlobalFindAtom.
 * @param s the name, or a number (MAKEINTATOM)
 * @return the atom; 0 if there is none
 */
ATOM ga_find(LPCSTR s)
{
    return uhAtoms.sel ? at_find(uhAtoms.sel, s) : 0;
}

/**
 * @brief GlobalDeleteAtom: one use less.
 * @param a the atom
 * @return 0; a on failure
 */
ATOM ga_delete(ATOM a)
{
    return uhAtoms.sel ? at_delete(uhAtoms.sel, a) : a;
}

/**
 * @brief GlobalGetAtomName.
 * @param a   the atom
 * @param buf receives its name
 * @param n   buf's size
 * @return the name's length; 0 if there is no such atom
 */
UINT ga_name(ATOM a, LPSTR buf, int n)
{
    return uhAtoms.sel ? at_name(uhAtoms.sel, a, buf, n) : 0;
}
