/* w32s.c - w16's W32S, Win32s's device (002Dh): a replacement for Win32s
 * 1.30c's W32S.386 on w16's WIN386, a module of WIN386.EXE's W3 table
 * (ARCHITECTURE.md 12.20). The loader loads it for a SYSTEM.INI device=
 * line naming W32S.386 ([w16] W32SReplace=0: Microsoft's file instead).
 *
 * Win32s's 16-bit side (WIN32S16.DLL) and its 32-bit kernel (W32SKRNL.DLL,
 * through a 16-bit thunk) reach the device only through its PM API
 * (INT 2Fh AX=1684h BX=002Dh), the function in AX. What each function
 * takes and gives was observed under Windows 3.1 with Microsoft's
 * W32S.386 (VXY.386's API, page table, service and fault logs; black box:
 * registers, memory and the VMM-visible effects, never its code) and is
 * listed in ARCHITECTURE.md 12.20. This file answers that contract with
 * w16's own memory management:
 *   - Win32 memory lives in page tables of the device's own, in page
 *     directory entries past the VMM's window (the VMM's link, w16vxd.h),
 *     every committed page a physical page of the VMM's, present at once
 *     (Microsoft's maps them on first touch from pageable memory of the
 *     VMM's arena; w16's are not paged yet).
 *   - The flat selectors Win32 code runs with have base FFFF0000h (made
 *     by WIN32S16.DLL): a Win32 address is the linear one + 10000h, and
 *     the API's addresses are linear ones.
 *   - An image's sections are read from its file (DOS, nested execution
 *     in the System VM) when the client asks for them (function 02h);
 *     Microsoft's reads each page when it is first touched.
 * Functions not yet answered are logged (W32STrace) and fail with carry.
 */
#include "w16vxd.h"

#define NULL ((void *)0)

struct w32s_link w32s_link = { W32S_LINK_MAGIC };
#define L (&w32s_link)

void __cdecl vmm_begin_nest_exec(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_end_nest_exec(struct vregs *r);
void __cdecl vmm_save_client_state(struct vregs *r);
void __cdecl vmm_restore_client_state(struct vregs *r);
void __cdecl vmm_hook_pm_fault(struct vregs *r);
void __cdecl vmm_get_profile_hex(struct vregs *r);
vu32 __cdecl vmm_heap_alloc(vu32 n, vu32 flags);
vu32 __cdecl vmm_heap_free(vu32 p, vu32 flags);
void __cdecl vmm_get_sys_vm(struct vregs *r);
vu32 __cdecl vmm_demand_info(vu32 *info, vu32 flags);
#define NPF 11                          /* the faults hooked */
extern vu32 w32s_pf_prev[NPF];          /* w32sddb.asm */
extern vu32 w32s_pf_entry[NPF];

static void vclear(void *p, vu32 n)
{
    vu8 *d = p;
    while (n--) *d++ = 0;
}
static void vcopy(void *d, const void *s, vu32 n)
{
    vu8 *a = d;
    const vu8 *b = s;
    while (n--) *a++ = *b++;
}

/* ---- the trace ([w16] vmmtrace, [386Enh] W32STrace=1) ---- */
static vu32 trace_on;
static char tbuf[200];
static vu32 tlen;
static void tput(const char *s) { while (*s && tlen < sizeof tbuf - 2) tbuf[tlen++] = *s++; }
static void thex(vu32 v)
{
    int i;
    for (i = 28; i >= 0; i -= 4) if (tlen < sizeof tbuf - 2) tbuf[tlen++] = "0123456789ABCDEF"[(v >> i) & 15];
}
static void tend(void)
{
    tbuf[tlen++] = '\n';
    tbuf[tlen] = 0;
    if (trace_on) L->log(tbuf);
    tlen = 0;
}

/* ---- page tables ----
 * A page table entry of Win32s's memory: the 386's bits, and two of the
 * three the processor leaves to the system: W_RES the page belongs to a
 * reservation, W_COM it is committed (its frame is a physical page of
 * ours, also while not present: PAGE_NOACCESS). */
#define PAGE    4096u
#define PTE_P   0x001u
#define PTE_W   0x002u
#define PTE_U   0x004u
#define PTE_D   0x040u          /* written (the processor's) */
#define W_RES   0x200u
#define W_COM   0x400u
#define W_EXEC  0x800u          /* the protection was an EXECUTE one */
static vu8 owned_pde[1024];     /* the page directory entries we made */
static vu32 arena_pde;          /* where reservations without an address go */

static vu32 *pte_of(vu32 lin, int make)
{
    vu32 i = lin >> 22, pde = L->pdir_get(i), phys;
    if (!(pde & PTE_P)) {
        if (!make || i < 2) return NULL;
        phys = L->page_alloc();
        if (!phys) return NULL;
        L->pdir_set(i, phys | PTE_P | PTE_W | PTE_U);
        owned_pde[i] = 1;
        pde = L->pdir_get(i);
    } else if (!owned_pde[i])
        return NULL;                    /* the VMM's */
    return (vu32 *)L->phys_lin(pde & ~0xFFFu) + ((lin >> 12) & 0x3FF);
}

/* the PTE bits for a Win32 protection; *ok 0 for one not known */
static vu32 prot_bits(vu32 prot, int *ok)
{
    *ok = 1;
    switch (prot & 0xFF) {
    case 0x01: return 0;                                /* PAGE_NOACCESS */
    case 0x02: return PTE_P | PTE_U;                    /* PAGE_READONLY */
    case 0x04: return PTE_P | PTE_U | PTE_W;            /* PAGE_READWRITE */
    case 0x08: return PTE_P | PTE_U | PTE_W;            /* PAGE_WRITECOPY */
    case 0x10: return PTE_P | PTE_U | W_EXEC;           /* PAGE_EXECUTE */
    case 0x20: return PTE_P | PTE_U | W_EXEC;           /* PAGE_EXECUTE_READ */
    case 0x40: return PTE_P | PTE_U | PTE_W | W_EXEC;   /* PAGE_EXECUTE_READWRITE */
    case 0x80: return PTE_P | PTE_U | PTE_W | W_EXEC;   /* PAGE_EXECUTE_WRITECOPY */
    }
    *ok = 0;
    return 0;
}
/* the protection a PTE stands for */
static vu32 pte_prot(vu32 e)
{
    if (!(e & W_COM)) return 0;
    if (!(e & PTE_P)) return 0x01;
    if (e & W_EXEC) return e & PTE_W ? 0x40 : 0x20;
    return e & PTE_W ? 0x04 : 0x02;
}

/* ---- reservations ---- */
#define NREG 512
struct region {
    vu32 base, size, prot, sys;
    vu32 view;                          /* a view of a file mapping (its struct fobj):
                                           its pages are the mapping's, kept when it goes */
    vu32 voff;                          /* where in the mapping the view starts */
    vu32 priv;                          /* a view with pages of its own (copy-on-write) */
    vu32 owner;                         /* the caller's number for who asked; 0 anybody's */
    vu32 grow;                          /* a stack: committed as it is touched (100000h) */
    vu32 keep;                          /* a 16-bit program's own (1Dh, not from Win32s):
                                           stays when Win32s starts again */
};
static struct region reg[NREG];
static vu32 nreg;

static struct region *region_of(vu32 lin)
{
    vu32 i;
    for (i = 0; i < nreg; i++)
        if (lin >= reg[i].base && lin - reg[i].base < reg[i].size) return &reg[i];
    return NULL;
}

/* where a reservation's 64 KB end: its size is in pages, but nothing else
 * goes into the rest of them (TK105) */
static vu32 region_end(const struct region *g) { return (g->base + g->size + 0xFFFFu) & ~0xFFFFu; }

/* is [lin, lin + n) free: no reservation, page tables ours or none */
static int range_free(vu32 lin, vu32 n)
{
    vu32 i, a;
    if (!n || lin + n < lin || lin < 0x400000u) return 0;
    for (i = 0; i < nreg; i++)
        if (lin < region_end(&reg[i]) && reg[i].base < lin + n) return 0;
    for (a = lin & ~0x3FFFFFu; a < lin + n; a += 0x400000u) {
        vu32 e = L->pdir_get(a >> 22);
        if ((e & PTE_P) && !owned_pde[a >> 22]) return 0;
        if (a + 0x400000u < a) break;
    }
    return 1;
}

/* a reservation of n bytes (64 KB granularity) at lin, or anywhere in
 * the arena; 0 if none. As on Windows 3.1 (W32M's "fixed": a reservation
 * at Win32 20000000h failed with ERROR_NOT_ENOUGH_MEMORY) an address
 * asked for must lie in the arena, from its base (88000000h there with
 * 16 MB) up to FFFE0000h, where nothing of the VMM's is; without one the
 * search ends at the VMs' high linear windows (C0000000h). The memory of
 * the system (80000000h in the type) comes from below the arena (3.1
 * gives it pages of the VMM's own arena, below 88000000h), so that the
 * arena holds Win32 reservations only, as 3.1's does */
#define ARENA_TOP   0xC0000000u
#define ARENA_END   0xFFFE0000u
#define SYS_SPAN    0x2000000u          /* the memory of the system: 32 MB below the arena */
static vu32 reserve(vu32 lin, vu32 n, vu32 prot, vu32 sys)
{
    vu32 a, i, e, lo, hi;
    if (n > 0x7FFF0000u) return 0;
    n = (n + PAGE - 1) & ~(PAGE - 1);
    if (!n || nreg == NREG) return 0;
    lo = sys ? (arena_pde << 22) - SYS_SPAN : arena_pde << 22;
    hi = sys ? arena_pde << 22 : ARENA_TOP;
    if (lin) {
        lin &= ~0xFFFFu;
        if (lin < arena_pde << 22 || lin + n > ARENA_END || lin + n < lin || !range_free(lin, n)) return 0;
        a = lin;
    } else {
        for (a = lo; ; a += 0x10000u) {
            if (a + n > hi || a + n < a) return 0;
            if (range_free(a, n)) break;
        }
    }
    for (i = 0; i < n; i += PAGE) {
        vu32 *p = pte_of(a + i, 1);
        if (!p) return 0;               /* (UNVERIFIED: no memory for a table) */
        *p = W_RES;
    }
    e = nreg++;
    reg[e].base = a;
    reg[e].size = n;
    reg[e].prot = prot;
    reg[e].sys = sys;
    reg[e].view = 0;
    reg[e].keep = 0;
    reg[e].voff = 0;
    reg[e].priv = 0;
    reg[e].owner = 0;
    reg[e].grow = 0;
    return a;
}

/* commit [lin, lin + n) with prot: each page not committed gets a zeroed
 * physical page; committed ones keep theirs and get the protection. 0 if
 * a page is outside a reservation or memory ran out */
/* [lin, lin + n) does not wrap, nor reach the last page (whose end would:
 * before, a size near 4 GB made the page loops below run no times and
 * succeed) */
static int range_ok(vu32 lin, vu32 n)
{
    return lin + n >= lin && lin + n <= 0xFFFFF000u;
}

/* An uncommitted page's entry is W_RES alone (its frame bits 0): commit
 * first gives each such page a frame there, still not committed, so that
 * memory running out takes back the frames it gave and leaves the range
 * as it was (before, the pages committed until then stayed committed,
 * and the protection changes made stayed without a TLB flush) */
static int commit(vu32 lin, vu32 n, vu32 prot)
{
    vu32 a, end, bits;
    int ok;
    bits = prot_bits(prot, &ok);
    if (!ok || !range_ok(lin, n)) return 0;
    end = (lin + n + PAGE - 1) & ~(PAGE - 1);
    for (a = lin & ~(PAGE - 1); a < end; a += PAGE)
        if (!region_of(a) || !pte_of(a, 0)) return 0;
    for (a = lin & ~(PAGE - 1); a < end; a += PAGE) {
        vu32 *p = pte_of(a, 0), f;
        if (*p & W_COM) continue;
        if (!(f = L->page_alloc())) {
            vu32 b;
            for (b = lin & ~(PAGE - 1); b < a; b += PAGE) {
                p = pte_of(b, 0);
                if (!(*p & W_COM) && (*p & ~0xFFFu)) { L->page_free(*p & ~0xFFFu); *p = W_RES; }
            }
            return 0;
        }
        *p = f | W_RES;
    }
    for (a = lin & ~(PAGE - 1); a < end; a += PAGE) {
        vu32 *p = pte_of(a, 0);
        *p = (*p & ~0xFFFu) | W_RES | W_COM | bits;
    }
    L->flush();
    return 1;
}

static void unlock_pages(vu32 lin, vu32 n);
static void decommit(vu32 lin, vu32 n)
{
    vu32 a, end;
    if (!range_ok(lin, n)) return;
    end = (lin + n + PAGE - 1) & ~(PAGE - 1);
    unlock_pages(lin, n);
    for (a = lin & ~(PAGE - 1); a < end; a += PAGE) {
        struct region *g = region_of(a);
        vu32 *p = g ? pte_of(a, 0) : NULL;
        if (!p) continue;
        if ((*p & W_COM) && (!g->view || g->priv)) L->page_free(*p & ~0xFFFu);
        *p = W_RES;
    }
    L->flush();
}

static int release(vu32 base)
{
    struct region *r = region_of(base);
    vu32 a;
    if (!r || r->base != base) return 0;
    decommit(r->base, r->size);
    for (a = r->base; a < r->base + r->size; a += PAGE) {
        vu32 *p = pte_of(a, 0);
        if (p) *p = 0;
    }
    *r = reg[--nreg];
    L->flush();
    return 1;
}

/* the pages from a on (64 KB of them) of a reservation given back: its end */
static void release_tail(struct region *g, vu32 a)
{
    vu32 e = g->base + g->size, b;
    decommit(a, e - a);
    for (b = a; b < e; b += PAGE) {
        vu32 *p = pte_of(b, 0);
        if (p) *p = 0;
    }
    g->size = a - g->base;
    L->flush();
}

#define ST_INVALID_PARAMETER    0xC000000Du
#define ST_NO_MEMORY            0xC0000017u
#define ST_CONFLICTING          0xC0000018u
#define ST_NOT_MAPPED_VIEW      0xC0000019u
#define ST_UNABLE_TO_FREE       0xC000001Au
#define ST_INVALID_VIEW_SIZE    0xC000001Fu
#define ST_NOT_LOCKED           0xC000002Au
#define ST_NOT_COMMITTED        0xC000002Du
#define ST_INVALID_HANDLE       0xC0000008u
#define ST_ACCESS_VIOLATION     0xC0000005u
#define ST_SECTION_PROTECTION   0xC000004Eu
#define ST_FREE_VM_NOT_AT_BASE  0xC000009Fu
#define ST_NOT_ALLOCATED        0xC00000A0u
#define ST_WORKING_SET_QUOTA    0xC00000A1u
#define ST_MAPPED_FILE_SIZE_0   0xC000011Eu
#define ST_INVALID_FILE         0xC000011Fu
#define ST_OBJECT_NAME_EXISTS   0x40000000u
#define ST_WAS_LOCKED           0x80000008u

/**
 * @brief VirtualAlloc (functions 06h and, from 16-bit code, 1Dh).
 * flAllocationType: MEM_COMMIT 1000h, MEM_RESERVE 2000h, and Win32s's own
 * 100000h (a stack: 32 KB at a time committed as it is touched) and
 * 80000000h (the memory of the system, which Microsoft's takes from the
 * VMM's arena). Every status as TK105 saw it on 3.1.
 * @param owner whose it is; only the owner commits in it
 * @param lin the address asked for, 0 for any
 * @param out the address; written on success, and with the page asked for
 *        when pages were to be committed where they cannot be
 * @return an NT status
 */
static vu32 virtual_alloc(vu32 owner, vu32 lin, vu32 n, vu32 type, vu32 prot, vu32 *out)
{
    vu32 sys = (type & 0x80000000u) != 0, a;
    struct region *g;
    int ok;
    if (!n) return ST_INVALID_PARAMETER;
    prot_bits(prot, &ok);
    if (!ok) return ST_INVALID_PARAMETER;
    if ((type & 0x2000) || !lin) {
        a = reserve(lin, n + (lin & 0xFFFFu), prot, sys);
        if (!a) return lin ? ST_CONFLICTING : ST_NO_MEMORY;
        if ((type & 0x1000) && !commit(lin ? lin : a, n, prot)) { release(a); return ST_NO_MEMORY; }
        g = region_of(a);
        g->owner = owner;
        g->grow = (type & 0x100000u) != 0;
        *out = lin && (type & 0x1000) ? lin & ~(PAGE - 1) : a;
        return 0;
    }
    *out = lin & ~(PAGE - 1);
    g = region_of(lin);
    if (!g || g->owner != owner || g->view || !range_ok(lin, n) ||
        ((lin + n + PAGE - 1) & ~(PAGE - 1)) > g->base + g->size) return ST_CONFLICTING;
    return commit(lin, n, prot) ? 0 : ST_NO_MEMORY;
}

/**
 * @brief VirtualFree (functions 07h and 1Eh). A reservation goes whole from
 *        its base, or loses its end: size bytes up to it (TK105).
 * @param type 4000h MEM_DECOMMIT (size 0: the whole reservation) or 8000h
 *        MEM_RELEASE
 * @param ok 1 on success, 0 where nothing is; else left as it was
 * @return an NT status
 */
static vu32 virtual_free(vu32 owner, vu32 lin, vu32 n, vu32 type, vu32 *ok)
{
    struct region *g = region_of(lin);
    vu32 end;
    if (type != 0x4000 && type != 0x8000) return ST_INVALID_PARAMETER;
    if (!g) { *ok = 0; return ST_NOT_ALLOCATED; }
    if (g->view) return ST_UNABLE_TO_FREE;
    if (g->owner && g->owner != owner) return ST_CONFLICTING;
    end = g->base + g->size;
    if (!n) {
        if (lin != g->base) return ST_FREE_VM_NOT_AT_BASE;
        n = g->size;
    }
    if (!range_ok(lin, n)) return ST_INVALID_PARAMETER;
    n = ((lin + n + PAGE - 1) & ~(PAGE - 1)) - (lin & ~(PAGE - 1));
    lin &= ~(PAGE - 1);
    if (type == 0x4000) {
        if (lin + n > end) return ST_UNABLE_TO_FREE;    /* (UNVERIFIED which) */
        decommit(lin, n);
    } else if (lin + n < end) {
        return lin == g->base ? ST_INVALID_PARAMETER : ST_FREE_VM_NOT_AT_BASE;
    } else if (lin == g->base) {
        release(lin);
    } else {
        if (lin & 0xFFFFu) return ST_FREE_VM_NOT_AT_BASE;       /* (UNVERIFIED) */
        release_tail(g, lin);
    }
    *ok = 1;
    return 0;
}

/* ---- VirtualLock and VirtualUnlock (functions 18h, 19h, 1Fh) ----
 * Every committed page is in memory for good here, so a lock is only
 * counted: against the quota (30 pages, 1Fh), a page once, its owner's. */
struct lockrec { vu32 page, owner; };
static struct lockrec *lockt;
static vu32 nlock, maxlock = 30, lockroom;

static struct lockrec *lock_of(vu32 page)
{
    vu32 i;
    for (i = 0; i < nlock; i++) if (lockt[i].page == page) return &lockt[i];
    return NULL;
}
static void unlock_pages(vu32 lin, vu32 n)
{
    vu32 i;
    lin &= ~(PAGE - 1);
    for (i = nlock; i-- > 0; )
        if (lockt[i].page >= lin && lockt[i].page - lin < n) lockt[i] = lockt[--nlock];
}
/* room for n locks in the table: 0 without memory */
static int lock_room(vu32 n)
{
    struct lockrec *t;
    vu32 i;
    if (n <= lockroom) return 1;
    if (n > 0x40000u || !(t = (struct lockrec *)vmm_heap_alloc(n * sizeof *t, 0))) return 0;
    for (i = 0; i < nlock; i++) t[i] = lockt[i];
    if (lockt) vmm_heap_free((vu32)lockt, 0);
    lockt = t;
    lockroom = n;
    return 1;
}
/**
 * @brief VirtualLock (lock 1) and VirtualUnlock (0) of [lin, lin + n).
 * @return an NT status; none of the pages changes unless it is 0
 */
static vu32 virtual_lock(vu32 owner, vu32 lin, vu32 n, int lock)
{
    struct region *g;
    struct lockrec *k;
    vu32 a, end;
    if (!n) return 0;
    if (!range_ok(lin, n)) return ST_INVALID_PARAMETER;
    end = (lin + n + PAGE - 1) & ~(PAGE - 1);
    lin &= ~(PAGE - 1);
    g = region_of(lin);
    if (!g || g->view || end > g->base + g->size) return ST_INVALID_PARAMETER;
    for (a = lin; a < end; a += PAGE) {
        k = lock_of(a);
        if (lock && k) return ST_WAS_LOCKED;
        if (!lock && (!k || k->owner != owner)) return ST_NOT_LOCKED;
    }
    if (!lock) { unlock_pages(lin, end - lin); return 0; }
    if (nlock + ((end - lin) >> 12) > maxlock) return ST_WORKING_SET_QUOTA;
    if (!lock_room(maxlock)) return ST_NO_MEMORY;
    for (a = lin; a < end; a += PAGE) {
        lockt[nlock].page = a;
        lockt[nlock++].owner = owner;
    }
    return 0;
}

/* ---- module images (function 04h) and their sections (02h) ---- */
struct image {
    vu32 base, size;                    /* linear */
    vu32 delta;                         /* where it is (Win32) - its preferred base */
    vu32 roff, rsize;                   /* its base relocations in the file */
    vu8 *rel;                           /* them, read at the first section (heap) */
    char path[128];
};
/* the images, a table in the VMM's heap that doubles when full (before,
 * 32 in a fixed one, and the 33rd image took the first's place while the
 * first was still loaded) */
static struct image *img;
static vu32 nimg;

static int img_grow(void)
{
    vu32 n = nimg ? nimg * 2 : 32, i;
    struct image *t = (struct image *)vmm_heap_alloc(n * sizeof(struct image), 0);
    if (!t) return 0;
    vclear(t, n * sizeof(struct image));
    for (i = 0; i < nimg; i++) t[i] = img[i];
    if (img) vmm_heap_free((vu32)img, 0);
    img = t;
    nimg = n;
    return 1;
}

static struct image *image_of(vu32 lin)
{
    vu32 i;
    for (i = 0; i < nimg; i++)
        if (img[i].size && lin >= img[i].base && lin - img[i].base < img[i].size) return &img[i];
    return NULL;
}

/* An image's base relocations applied to the section just read at
 * [sva, sva + n) (RVAs): Win32s's 32-bit kernel places an image where the
 * device gives it room and puts the difference from its preferred base in
 * the image's record (04h's [7]) but writes no fixup itself; on Windows
 * 3.1 the device's pages come in relocated (W32M and Freecell run at
 * 88xxxxxxh there). The relocations are read from the file once (the
 * .reloc section need not be loaded) and kept until the image goes. */
static int file_read(const char *path, vu32 off, vu32 n, vu32 to);
static void relocate(struct image *m, vu32 sva, vu32 n)
{
    vu32 o, k;
    if (!m->delta || !m->rsize) return;
    if (!m->rel) {
        m->rel = (vu8 *)vmm_heap_alloc(m->rsize, 0);
        if (!m->rel) return;
        vclear(m->rel, m->rsize);
        if (!file_read(m->path, m->roff, m->rsize, (vu32)m->rel)) {
            vmm_heap_free((vu32)m->rel, 0);
            m->rel = NULL;
            return;
        }
    }
    for (o = 0; o + 8 <= m->rsize; ) {
        const vu32 *blk = (const vu32 *)(m->rel + o);
        vu32 page = blk[0], len = blk[1];
        if (len < 8 || o + len > m->rsize) break;
        if (page + 0x1000u > sva && page < sva + n)
            for (k = 8; k + 2 <= len; k += 2) {
                vu32 e = *(const vu16 *)(m->rel + o + k), rva = page + (e & 0xFFF), w = e >> 12 == 3 ? 4 : 2;
                vu8 *at = (vu8 *)(m->base + rva);
                if (rva < sva || rva >= sva + n) continue;
                /* a fixup in the section's last bytes that runs past them:
                 * only onto a page that is there (before, a malformed image
                 * made the device write into a reserved page, a fault in
                 * the VMM) */
                if (rva + w > sva + n) {
                    vu32 *p = pte_of(m->base + rva + w - 1, 0);
                    if (!p || (*p & (W_COM | PTE_P)) != (W_COM | PTE_P)) continue;
                }
                switch (e >> 12) {
                case 3: *(vu32 *)at += m->delta; break;                     /* HIGHLOW */
                case 2: *(vu16 *)at += (vu16)m->delta; break;               /* LOW */
                case 1: *(vu16 *)at += (vu16)(m->delta >> 16); break;       /* HIGH */
                }
            }
        o += len;
    }
}

/* ---- selectors: a selector's base from the GDT or the current LDT ---- */
static void sgdt_(void *p);
static vu32 sldt_(void);
#pragma aux sgdt_ = "sgdt [eax]" parm [eax] modify exact [];
#pragma aux sldt_ = "sldt ax" "movzx eax, ax" value [eax] modify exact [eax];
#pragma pack(1)
struct dtr { vu16 lim; vu32 base; };
#pragma pack()
static vu32 d_base(const vu32 *d) { return d[0] >> 16 | (d[1] & 0xFF) << 16 | (d[1] & 0xFF000000u); }

static vu32 d_limit(const vu32 *d)
{
    vu32 l = (d[0] & 0xFFFF) | (d[1] & 0xF0000);
    return d[1] & 0x800000 ? l << 12 | 0xFFF : l;
}
/* sel's base in *base; 0 for a null selector, one past its table's
 * limit (the LDT's too) or one not present. (Before, any selector was
 * looked up wherever its index pointed, past the tables' ends too) */
static int sel_base_ok(vu32 sel, vu32 *base)
{
    struct dtr g;
    const vu32 *t;
    vu32 lim, i;
    sel &= 0xFFFF;
    i = sel >> 3;
    if (!(sel & ~3u)) return 0;
    sgdt_(&g);
    t = (const vu32 *)g.base;
    lim = g.lim;
    if (sel & 4) {
        vu32 l = sldt_();
        if (!(l & ~7u) || (l | 7) > lim || !(t[(l >> 3 << 1) + 1] & 0x8000)) return 0;
        lim = d_limit(t + (l >> 3 << 1));
        t = (const vu32 *)d_base(t + (l >> 3 << 1));
    }
    if ((i << 3 | 7) > lim || !(t[(i << 1) + 1] & 0x8000)) return 0;
    *base = d_base(t + (i << 1));
    return 1;
}

/* ---- DOS from the device: nested execution in the System VM ----
 * The API call's client registers (cur) are the VM's: they are saved,
 * set for the call, and put back. DS and ES are given a GDT selector, so
 * that the VMM's Exec_Int hands V86 mode the transfer buffer's segment
 * (vxd.c); DX is an offset in it. */
static struct client_regs *cur;
static struct client_regs saved;
static vu32 cur_bx, cur_dx;             /* BX, DX of the last DOS call */

static vu32 dos(vu32 ax, vu32 bx, vu32 cx, vu32 dx, vu32 *out_ax)
{
    struct vregs v;
    vu32 cf;
    vclear(&v, sizeof v);
    v.edi = (vu32)&saved;
    vmm_save_client_state(&v);
    vclear(&v, sizeof v);
    vmm_begin_nest_exec(&v);
    cur->eax = ax;
    cur->ebx = bx;
    cur->ecx = cx;
    cur->edx = dx;
    cur->ds = cur->es = 0x10;
    cur->eflags &= ~VF_CF;
    vclear(&v, sizeof v);
    v.eax = 0x21;
    vmm_exec_int(&v);
    if (out_ax) *out_ax = cur->eax & 0xFFFF;
    cur_bx = cur->ebx & 0xFFFF;
    cur_dx = cur->edx & 0xFFFF;
    cf = cur->eflags & VF_CF;
    vclear(&v, sizeof v);
    vmm_end_nest_exec(&v);
    vclear(&v, sizeof v);
    v.esi = (vu32)&saved;
    vmm_restore_client_state(&v);
    return !cf;
}

/* bytes [off, off + n) of the open DOS handle h into linear address to */
static void handle_read(vu32 h, vu32 off, vu32 n, vu32 to)
{
    vu32 xb = L->xbuf_lin(), xs = L->xbuf_size(), chunk, got;
    if (xs < 0x400 || !dos(0x4200, h, off >> 16, off & 0xFFFF, NULL)) return;
    chunk = (xs - 0x200) & ~0x1FFu;
    if (chunk > 0x8000) chunk = 0x8000;
    while (n) {
        vu32 k = n < chunk ? n : chunk;
        if (!dos(0x3F00, h, k, 0x200, &got)) break;
        vcopy((void *)to, (const void *)(xb + 0x200), got);
        to += got;
        n -= got;
        if (got < k) break;
    }
}

/* file bytes [off, off + n) of path into linear address to: 1 if read
 * (a short file reads short; the rest stays as it was) */
static int file_read(const char *path, vu32 off, vu32 n, vu32 to)
{
    vu32 xb = L->xbuf_lin(), xs = L->xbuf_size(), h, got, chunk, i;
    if (!n) return 1;
    if (xs < 0x400) return 0;
    for (i = 0; path[i] && i < 0x1FF; i++) ((char *)xb)[i] = path[i];
    ((char *)xb)[i] = 0;
    if (!dos(0x3D40, 0, 0, 0, &h)) {    /* open: read, deny none */
        tput("W32S: cannot open ");
        tput(path);
        tend();
        return 0;
    }
    if (!dos(0x4200, h, off >> 16, off & 0xFFFF, NULL)) {
        dos(0x3E00, h, 0, 0, NULL);
        return 0;
    }
    chunk = (xs - 0x200) & ~0x1FFu;
    if (chunk > 0x8000) chunk = 0x8000;
    while (n) {
        vu32 k = n < chunk ? n : chunk;
        if (!dos(0x3F00, h, k, 0x200, &got)) break;
        vcopy((void *)to, (const void *)(xb + 0x200), got);
        to += got;
        n -= got;
        if (got < k) break;
    }
    dos(0x3E00, h, 0, 0, NULL);
    return 1;
}

/* ---- file mappings (functions 0Dh to 13h) ----
 * As Windows 3.1's W32S.386 answers them (TK105, W32M): 0Dh makes a
 * mapping and gives it the lowest free number, or finds the one of that
 * name (an atom); 0Eh opens one by name and 10h one by number, each one
 * reference more; 0Fh takes one away. 11h maps a view, 13h writes a view's
 * changed pages to the file, 12h unmaps it. A mapping goes with its last
 * reference and view. Every view of it shows the same memory. w16's keeps
 * a mapping's contents in pages of its own (a reservation), filled from
 * the file when the mapping is made (3.1 reads each page when it is first
 * touched), and a view's page table entries name those pages. Changed
 * pages are written up to the mapping's size (3.1 writes them whole: a
 * file grows to the page's end), and when a view goes too (3.1's lost a
 * change made just before that). */
#define NFILE 256
#define STORE_OWNER 0xFFFFFFFFu
struct fobj {
    vu32 used, dos, size;               /* dos: the duplicate handle, 0 for the paging file */
    vu32 store;                         /* its contents (linear) */
    vu32 nviews, refs, name, prot;
};
static struct fobj fobj[NFILE];

static vu32 task_psp_in(void);
static void task_psp_out(vu32 old);

static void fobj_free(struct fobj *f)
{
    if (f->dos) {
        vu32 psp = task_psp_in();
        dos(0x3E00, f->dos, 0, 0, NULL);
        task_psp_out(psp);
        f->dos = 0;
    }
    if (f->store) release(f->store);
    f->used = 0;
    f->store = 0;
}
static struct fobj *fobj_of(vu32 id)
{
    return id && id <= NFILE && fobj[id - 1].used ? &fobj[id - 1] : NULL;
}
static struct fobj *fobj_named(vu32 name)
{
    vu32 i;
    for (i = 0; name && i < NFILE; i++)
        if (fobj[i].used && fobj[i].refs && fobj[i].name == name) return &fobj[i];
    return NULL;
}

/* the place in the open DOS handle h (a duplicate moves the program's
 * with it: it is put back); seek_back undoes it */
static vu32 seek_get(vu32 h)
{
    vu32 ax;
    return dos(0x4201, h, 0, 0, &ax) ? cur_dx << 16 | ax : 0;
}
static void seek_back(vu32 h, vu32 pos) { dos(0x4200, h, pos >> 16, pos & 0xFFFF, NULL); }

/* n bytes (a page at most) at linear address from into the open DOS
 * handle h at off */
static void page_write(vu32 h, vu32 off, vu32 from, vu32 n)
{
    vu32 xb = L->xbuf_lin(), xs = L->xbuf_size(), chunk, k, i, got;
    if (xs < 0x400 || !dos(0x4200, h, off >> 16, off & 0xFFFF, NULL)) return;
    chunk = (xs - 0x200) & ~0x1FFu;
    for (i = 0; i < n; i += k) {
        k = n - i < chunk ? n - i : chunk;
        vcopy((void *)(xb + 0x200), (const void *)(from + i), k);
        /* (an error is not told, as 3.1's) */
        if (!dos(0x4000, h, k, 0x200, &got) || got < k) return;
    }
}
/* a view's written pages to its file */
static void view_flush(struct region *g)
{
    struct fobj *f = (struct fobj *)g->view;
    vu32 a, psp = 0, pos = 0, any = 0;
    if (!f->dos || g->priv) return;
    for (a = 0; a < g->size; a += PAGE) {
        vu32 *p = pte_of(g->base + a, 0);
        if (!p || !(*p & PTE_D)) continue;
        if (!any) { any = 1; psp = task_psp_in(); pos = seek_get(f->dos); }
        *p &= ~PTE_D;
        L->flush();
        /* (no further than the mapping's own size: 3.1 writes the whole
         * page, and a file of 16 bytes grew to 4096 with zeros) */
        if (g->voff + a < f->size) {
            vu32 left = f->size - (g->voff + a);
            page_write(f->dos, g->voff + a, f->store + g->voff + a, left < PAGE ? left : PAGE);
        }
    }
    if (any) { seek_back(f->dos, pos); task_psp_out(psp); }
}
static void view_free(struct region *g)
{
    struct fobj *f = (struct fobj *)g->view;
    view_flush(g);
    release(g->base);
    if (f->nviews) f->nviews--;
    if (!f->refs && !f->nviews) fobj_free(f);
}

/**
 * @brief CreateFileMapping (function 0Dh).
 * @param b the block: [0] -> the number, [2] the name's atom or 0, [3] ->
 *        the size (64 bits) or 0, [4] the protection, [5] SEC_ flags, [6]
 *        the program's DOS handle or FFFFFFFFh (the paging file), [7] its
 *        PSP's selector
 * @return an NT status; [0]'s number is written when it is not an error
 */
static vu32 map_create(const vu32 *b)
{
    vu32 i, size = b[3] ? *(const vu32 *)b[3] : 0, dup = 0, ax, psp, pos, h = b[6], n, len, st = 0;
    struct fobj *f = fobj_named(b[2]);
    if (f) {
        f->refs++;
        *(vu32 *)b[0] = (vu32)(f - fobj) + 1;
        return ST_OBJECT_NAME_EXISTS;
    }
    if (h == 0xFFFFFFFFu && !size) return ST_MAPPED_FILE_SIZE_0;
    for (i = 0; i < NFILE && fobj[i].used; i++) ;
    if (i == NFILE) return ST_NO_MEMORY;
    f = &fobj[i];
    vclear(f, sizeof *f);
    if (h != 0xFFFFFFFFu) {
        psp = task_psp_in();
        if (!dos(0x4500, h, 0, 0, &dup)) { task_psp_out(psp); return ST_INVALID_FILE; }
        pos = seek_get(dup);
        len = dos(0x4202, dup, 0, 0, &ax) ? cur_dx << 16 | ax : 0;
        if (!size) size = len;
        n = (size + PAGE - 1) & ~(PAGE - 1);
        /* a file's pages are the system's (3.1: the first NLS view where
         * the next reservation would have gone), the paging file's Win32
         * memory (W32M's views came after the mapping's size) */
        if (!size) st = ST_MAPPED_FILE_SIZE_0;
        else if (!(st = virtual_alloc(STORE_OWNER, 0, n, 0x80003000u, 0x04, &f->store)))
            handle_read(dup, 0, size < len ? size : len, f->store);
        seek_back(dup, pos);
        if (st) dos(0x3E00, dup, 0, 0, NULL);
        task_psp_out(psp);
    } else
        st = virtual_alloc(STORE_OWNER, 0, size, 0x3000u, 0x04, &f->store);
    if (st) return st;
    f->used = f->refs = 1;
    f->dos = dup;
    f->size = size;
    f->name = b[2];
    f->prot = b[4];
    *(vu32 *)b[0] = i + 1;
    if (trace_on) {
        tput("W32S: mapping "); thex(i + 1);
        tput(" handle "); thex(h);
        tput(" size "); thex(size);
        tend();
    }
    return 0;
}

/**
 * @brief MapViewOfFile (function 11h).
 * @param b the block: [0] the mapping's number, [1] the owner, [2] -> the
 *        address, asked for (0: any) and given, [5] -> the offset (64
 *        bits), [6] -> the size, asked for (0: the mapping's) and given,
 *        [9] the protection
 * @return an NT status
 */
static vu32 map_view(const vu32 *b)
{
    struct fobj *f = fobj_of(b[0]);
    vu32 off, n, top, a, i, bits;
    struct region *g;
    int ok;
    if (!f) return ST_INVALID_HANDLE;
    bits = prot_bits(b[9], &ok);
    if (!ok || (b[9] & 0x80)) return ST_INVALID_PARAMETER;
    if ((f->prot & 0xFF) == 0x02 && (bits & PTE_W) && b[9] != 0x08) return ST_SECTION_PROTECTION;       /* (UNVERIFIED) */
    top = (f->size + PAGE - 1) & ~(PAGE - 1);
    off = *(const vu32 *)b[5];
    n = *(const vu32 *)b[6];
    if (!n) n = f->size;
    if (((const vu32 *)b[5])[1] || off >= top || n > top - off) return ST_INVALID_VIEW_SIZE;
    n = (n + (off & (PAGE - 1)) + PAGE - 1) & ~(PAGE - 1);
    off &= ~(PAGE - 1);
    a = reserve(*(const vu32 *)b[2], n, b[9], 0);
    if (!a) return *(const vu32 *)b[2] ? ST_CONFLICTING : ST_NO_MEMORY;
    g = region_of(a);
    g->owner = b[1];
    g->view = (vu32)f;
    g->voff = off;
    /* a copy-on-write view (FILE_MAP_COPY): pages of its own, as the
     * mapping's are now; what is written there goes nowhere. Microsoft's
     * device refuses it (C000000Dh, TK105); w16's always took it */
    g->priv = b[9] == 0x08;
    if (g->priv) {
        if (!commit(a, n, 0x04)) { release(a); return ST_NO_MEMORY; }
        vcopy((void *)a, (const void *)(f->store + off), n);
    } else for (i = 0; i < n; i += PAGE)
        *pte_of(a + i, 0) = (*pte_of(f->store + off + i, 0) & ~0xFFFu) | W_RES | W_COM | bits;
    L->flush();
    f->nviews++;
    *(vu32 *)b[2] = a;
    *(vu32 *)b[6] = n;
    return 0;
}

/* ---- the client's state ---- */
static vu32 k_entry, k_entry2, k_flatsel, k_proc, k_curtdb;  /* function 01h */
static vu32 dos_block;                  /* function 16h: WIN32S16's DOS block (seg:sel) */

static void trace_call(const char *what, const struct client_regs *c)
{
    if (!trace_on) return;
    tput("W32S ");
    tput(what);
    tput(" a "); thex(c->eax);
    tput(" b "); thex(c->ebx);
    tput(" c "); thex(c->ecx);
    tput(" d "); thex(c->edx);
    tput(" si "); thex(c->esi);
    tput(" di "); thex(c->edi);
    tput(" f "); thex(c->eflags);
    tend();
    tput("W32S  bp "); thex(c->ebp);
    tput(" sp "); thex(c->ss); tput(":"); thex(c->esp);
    tput(" cs:ip "); thex(c->cs); tput(":"); thex(c->eip);
    tput(" ds "); thex(c->ds); tput(" es "); thex(c->es);
    tput(" fs "); thex(c->fs); tput(" gs "); thex(c->gs);
    tend();
    if (c->edx >= 0x400000u && L->user_ok(c->edx, 8 * 4, 0)) {
        /* a 32-bit call's block: its first 8 dwords */
        const vu32 *b = (const vu32 *)c->edx;
        int i;
        tput("W32S  blk");
        for (i = 0; i < 8; i++) { tput(" "); thex(b[i]); }
        tend();
    }
}

/* DOS's current PSP made the current task's (CurTDB through 01h's EDI,
 * the TDB's PDB at 60h, in conventional memory) for the client's DOS
 * handles, as it is on Windows 3.1 while the program runs (w16's KERNEL
 * sets it lazily, at the task's next INT 21h); the PSP before is
 * returned, to be put back. 0: not done */
static vu32 task_psp_in(void)
{
    vu32 a, tdb, pdb, base, old;
    if (!k_curtdb || !sel_base_ok(k_curtdb >> 16, &a)) return 0;
    a += k_curtdb & 0xFFFF;
    if (!L->user_ok(a, 2, 0)) return 0;
    tdb = *(const vu16 *)a;
    if (!tdb || !sel_base_ok(tdb, &a) || !L->user_ok(a + 0x60, 2, 0)) return 0;
    pdb = *(const vu16 *)(a + 0x60);
    if (!pdb || !sel_base_ok(pdb, &base) || base >= 0x100000 || (base & 15)) return 0;
    if (!dos(0x5100, 0, 0, 0, NULL)) return 0;
    old = cur_bx;
    dos(0x5000, base >> 4, 0, 0, NULL);
    return old;
}
static void task_psp_out(vu32 old)
{
    if (old) dos(0x5000, old, 0, 0, NULL);
}

/* the debug registers */
static vu32 get_dr0(void);
static vu32 get_dr1(void);
static vu32 get_dr2(void);
static vu32 get_dr3(void);
static vu32 get_dr6(void);
static vu32 get_dr7(void);
#pragma aux get_dr0 = "mov eax, dr0" value [eax] modify exact [eax];
#pragma aux get_dr1 = "mov eax, dr1" value [eax] modify exact [eax];
#pragma aux get_dr2 = "mov eax, dr2" value [eax] modify exact [eax];
#pragma aux get_dr3 = "mov eax, dr3" value [eax] modify exact [eax];
/* (bit 12 is none of the processor's: 0) */
#pragma aux get_dr6 = "mov eax, dr6" "and eax, 0FFFFEFFFh" value [eax] modify exact [eax];
#pragma aux get_dr7 = "mov eax, dr7" value [eax] modify exact [eax];
static void set_dr0(vu32 v);
static void set_dr1(vu32 v);
static void set_dr2(vu32 v);
static void set_dr3(vu32 v);
static void set_dr6(vu32 v);
static void set_dr7(vu32 v);
#pragma aux set_dr0 = "mov dr0, eax" parm [eax] modify exact [];
#pragma aux set_dr1 = "mov dr1, eax" parm [eax] modify exact [];
#pragma aux set_dr2 = "mov dr2, eax" parm [eax] modify exact [];
#pragma aux set_dr3 = "mov dr3, eax" parm [eax] modify exact [];
#pragma aux set_dr6 = "mov dr6, eax" parm [eax] modify exact [];
#pragma aux set_dr7 = "mov dr7, eax" parm [eax] modify exact [];

#define CF_SET(c)   ((c)->eflags |= VF_CF)
#define CF_CLR(c)   ((c)->eflags &= ~VF_CF)
#define BLK(c)      ((vu32 *)(c)->edx)    /* a 32-bit call's block (linear) */
#define W32LIN(a)   ((a) - 0x10000u)      /* a Win32 address's linear one */
/* The client's pointers (linear) are its own to give: what ring 3 could
 * not read or write there fails the call, EAX STATUS_ACCESS_VIOLATION and
 * carry (UNVERIFIED: what Microsoft's W32S.386 does; before, the device
 * read and wrote them in ring 0 as given, a pointer into the VMM or into
 * nothing too) */
#define RD(p, n)    L->user_ok((vu32)(p), (n), 0)
#define WR(p, n)    L->user_ok((vu32)(p), (n), 1)
#define STATUS_ACCESS_VIOLATION 0xC0000005u
#define BAD(c)      ((c)->eax = STATUS_ACCESS_VIOLATION, CF_SET(c))

/* Win32s starting again (function 1Ah, once per start of WIN32S.EXE):
 * what the last run left goes. Win32s ends with its last Win32 program
 * (0Bh, then 01h with all 0) and starts again for the next, asking for
 * W32SKRNL's image at B0090000h again (1Dh); w16's device still had the
 * last run's reservation there, refused it (8), and the next Win32
 * program after 7-Zip's installer did not start ("requires Win32s, which
 * is not installed": WinExec gave 21). Views go first: their pages are
 * their mappings'. The DOS handles of the mappings were the ended
 * program's (its PSP gone with it). */
static vu32 s_cs;                       /* the code Win32s started from (1Ah's caller) */

static void session_reset(void)
{
    vu32 i;
    for (i = nreg; i-- > 0; )
        if (reg[i].view) release(reg[i].base);
    for (i = nreg; i-- > 0; )
        if (!reg[i].keep) release(reg[i].base);
    for (i = 0; i < NFILE; i++) {
        fobj[i].used = 0;
        fobj[i].store = 0;
        fobj[i].dos = 0;
    }
    nlock = 0;
    maxlock = 30;
    for (i = 0; i < nimg; i++) {
        if (img[i].rel) vmm_heap_free((vu32)img[i].rel, 0);
        img[i].rel = NULL;
        img[i].size = 0;
    }
    k_entry = k_entry2 = k_flatsel = k_proc = k_curtdb = 0;
}

void __cdecl w32s_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 fn = c->eax & 0xFFFF, *b;
    struct vregs v;
    vclear(&v, sizeof v);
    vmm_get_sys_vm(&v);
    if (r->ebx != v.ebx || fn > 0x1F) { CF_SET(c); return; }    /* (EAX as it came: TK105) */
    cur = c;
    trace_call("in ", c);
    CF_CLR(c);
    switch (fn) {
    case 0x00:                          /* the device 2.00, Win32s 1.30, its build 172 */
        L->ldt_user();                  /* (WIN32S16 reads the LDT next) */
        c->eax = 0x00C8011Eu;
        c->ebx = 172;
        c->ecx = c->edx = 0;
        c->edi = 1;
        break;
    case 0x16:                          /* WIN32S16's DOS block: its size, then the block */
        if (!c->ebx) c->edx = 0x80;
        else dos_block = c->ebx;
        break;
    case 0x1A:                          /* the arena's base; EDX as Microsoft's */
        /* a session starts with EBX the DOS block 16h was given; Win32s
           asks again later with other values (GetSystemInfo: 20F0h), and
           then nothing may be reset (every mapping went: the next access
           faulted, and GetSystemInfo hung; W32ALL on QEMU) */
        if (c->ebx == dos_block) {
            session_reset();
            s_cs = c->cs & 0xFFFF;
        }
        c->ecx = arena_pde << 22;
        c->edx = 0xFFFDFFFFu;
        break;
    case 0x1D:                          /* VirtualAlloc from 16-bit code: EDX SP:SS, a far
                                           pointer (offset high) to address, size, type,
                                           protection */
        {
            vu32 base;
            if (!sel_base_ok(c->edx & 0xFFFF, &base) || !RD(base + (c->edx >> 16), 16)) { BAD(c); break; }
            b = (vu32 *)(base + (c->edx >> 16));
        }
        {
            vu32 a = 0;
            if (trace_on) {
                tput("W32S: 1Dh address "); thex(b[0]); tput(" size "); thex(b[1]);
                tput(" type "); thex(b[2]); tput(" prot "); thex(b[3]);
                tend();
            }
            c->eax = virtual_alloc(c->ecx, b[0], b[1], b[2], b[3], &a);
            c->edx = c->eax ? 0 : a;
        }
        /* OLE 2's COMPOBJ reserves memory here too, through W32SYS's
         * ordinal 11, for 16-bit programs that have nothing to do with
         * Win32s: theirs must not go when a Win32 program starts Win32s */
        if (c->edx && !b[0] && (c->cs & 0xFFFF) != s_cs) {
            struct region *g = region_of(c->edx);
            if (g) g->keep = 1;
        }
        break;
    case 0x1E: {                        /* VirtualFree from 16-bit code: EDX as 1Dh's, to
                                           address, size, type; EDX 1 or 0 back */
        vu32 base, ok = 0;
        if (!sel_base_ok(c->edx & 0xFFFF, &base) || !RD(base + (c->edx >> 16), 12)) { BAD(c); break; }
        b = (vu32 *)(base + (c->edx >> 16));
        c->eax = virtual_free(c->ecx, b[0], b[1], b[2], &ok);
        c->edx = ok;
        break;
    }
    case 0x01:                          /* W32SKRNL's: EBX its exception buffer (linear),
                                           EDX its exception entry (Win32), ECX the flat
                                           DS:CS (to_win32s); all 0: it is gone */
        k_entry = c->ebx;
        k_flatsel = c->ecx;
        k_entry2 = c->edx;
        k_proc = c->esi;
        k_curtdb = c->edi;
        c->eax = 0;
        break;
    case 0x06:                          /* VirtualAlloc: ECX the owner; [0] -> the result,
                                           [1] address [2] size [3] type [4] protection */
        b = BLK(c);
        if (!RD(b, 5 * 4) || !WR(b[0], 4)) { BAD(c); break; }
        c->eax = virtual_alloc(c->ecx, b[1], b[2], b[3], b[4], (vu32 *)b[0]);
        break;
    case 0x08: {                        /* VirtualProtect: [0] -> 1 or 0, [1] address
                                           [2] size [3] protection [4] -> the first page's
                                           old one (all linear) */
        vu32 a, end, *p, bits, st = 0;
        struct region *g;
        int ok;
        b = BLK(c);
        if (!RD(b, 5 * 4) || !WR(b[0], 4) || (b[4] && !WR(b[4], 4))) { BAD(c); break; }
        *(vu32 *)b[0] = 0;
        bits = prot_bits(b[3], &ok);
        g = region_of(b[1]);
        end = (b[1] + b[2] + PAGE - 1) & ~(PAGE - 1);
        if (!ok || !b[2] || !range_ok(b[1], b[2])) st = ST_INVALID_PARAMETER;
        else if (!g || end > g->base + g->size) st = ST_CONFLICTING;
        for (a = b[1] & ~(PAGE - 1); !st && a < end; a += PAGE)
            if (!(p = pte_of(a, 0)) || !(*p & W_COM)) st = ST_NOT_COMMITTED;
        if (!st) {
            if (b[4]) *(vu32 *)b[4] = pte_prot(*pte_of(b[1], 0));
            for (a = b[1] & ~(PAGE - 1); a < end; a += PAGE) {
                p = pte_of(a, 0);
                *p = (*p & ~(PTE_P | PTE_W | PTE_U | W_EXEC)) | bits;
            }
            L->flush();
            *(vu32 *)b[0] = 1;
        }
        c->eax = st;
        break;
    }
    case 0x09: {                        /* VirtualQuery: [1] address [2] a MEMORY_BASIC_
                                           INFORMATION (linear) [3] its size; the result
                                           (bytes written) at [0]; Win32 addresses in it */
        vu32 a, *mbi, e, st, pr, run;
        struct region *g;
        b = BLK(c);
        if (!RD(b, 4 * 4) || !WR(b[0], 4)) { BAD(c); break; }
        a = b[1] & ~(PAGE - 1);
        mbi = (vu32 *)b[2];
        if (b[3] < 0x1C) { *(vu32 *)b[0] = 0; break; }
        if (!WR(mbi, 0x1C)) { BAD(c); break; }
        g = region_of(a);
        if (!g) {
            /* free: up to the next reservation */
            vu32 i, next = 0xFFFF0000u;
            for (i = 0; i < nreg; i++)
                if (reg[i].base > a && reg[i].base < next) next = reg[i].base;
            mbi[0] = a + 0x10000u;
            mbi[1] = 0;
            mbi[2] = 0;
            mbi[3] = next - a;
            mbi[4] = 0x10000;           /* MEM_FREE */
            mbi[5] = 0x01;              /* PAGE_NOACCESS */
            mbi[6] = 0;
        } else {
            vu32 *p = pte_of(a, 0);
            e = p ? *p : 0;
            st = e & W_COM ? 0x1000 : 0x2000;
            pr = e & W_COM ? pte_prot(e) : 0;
            for (run = a; run < g->base + g->size; run += PAGE) {
                vu32 *q = pte_of(run, 0), f = q ? *q : 0;
                if ((f & W_COM ? 0x1000u : 0x2000u) != st || (f & W_COM ? pte_prot(f) : 0) != pr) break;
            }
            mbi[0] = a + 0x10000u;
            mbi[1] = g->base + 0x10000u;
            mbi[2] = g->prot;
            mbi[3] = run - a;
            mbi[4] = st;
            mbi[5] = pr;
            mbi[6] = image_of(a) ? 0x1000000u : g->view ? 0x40000u : 0x20000u;  /* MEM_IMAGE,
                                                                     MEM_MAPPED, MEM_PRIVATE */
        }
        *(vu32 *)b[0] = 0x1C;
        c->eax = 0;
        break;
    }
    case 0x07:                          /* VirtualFree: ECX the owner; [0] -> 1 or 0, [1]
                                           address [2] size [3] type */
        b = BLK(c);
        if (!RD(b, 4 * 4) || !WR(b[0], 4)) { BAD(c); break; }
        c->eax = virtual_free(c->ecx, b[1], b[2], b[3], (vu32 *)b[0]);
        break;
    case 0x05: {                        /* an image gone: EDX its linear base, EDI its number */
        struct image *m = image_of(c->edx);
        if (m) {
            m->size = 0;
            if (m->rel) vmm_heap_free((vu32)m->rel, 0);
            m->rel = NULL;
        }
        c->eax = 1;
        break;
    }
    case 0x0D:                          /* CreateFileMapping (map_create) */
        b = BLK(c);
        if (!RD(b, 8 * 4) || !WR(b[0], 4) || (b[3] && !RD(b[3], 4))) { BAD(c); break; }
        c->eax = map_create(b);
        break;
    case 0x0E: {                        /* OpenFileMapping: [0] -> the number, [2] the name */
        struct fobj *f;
        b = BLK(c);
        if (!RD(b, 3 * 4) || !WR(b[0], 4)) { BAD(c); break; }
        c->eax = ST_INVALID_PARAMETER;
        if ((f = fobj_named(b[2])) != NULL) {
            f->refs++;
            *(vu32 *)b[0] = (vu32)(f - fobj) + 1;
            c->eax = 0;
        }
        break;
    }
    case 0x10: {                        /* one more reference to mapping [0] */
        struct fobj *f;
        b = BLK(c);
        if (!RD(b, 4)) { BAD(c); break; }
        f = fobj_of(b[0]);
        if (f) f->refs++;
        c->eax = f ? 0 : ST_INVALID_HANDLE;
        break;
    }
    case 0x11:                          /* MapViewOfFile (map_view) */
        b = BLK(c);
        if (!RD(b, 10 * 4) || !WR(b[2], 4) || !RD(b[5], 8) || !WR(b[6], 4)) { BAD(c); break; }
        c->eax = map_view(b);
        break;
    case 0x13: {                        /* FlushViewOfFile: [0] the owner, [1] -> an address
                                           in the view, [2] -> the size (0: all of it); both
                                           come back as what was looked at */
        struct region *g;
        b = BLK(c);
        if (!RD(b, 3 * 4) || !WR(b[1], 4) || !WR(b[2], 4)) { BAD(c); break; }
        g = region_of(*(vu32 *)b[1]);
        if (!g || !g->view) { c->eax = ST_NOT_MAPPED_VIEW; break; }
        if (!*(vu32 *)b[2]) *(vu32 *)b[2] = g->base + g->size - *(vu32 *)b[1];
        view_flush(g);                  /* (all its changed pages) */
        c->eax = 0;
        break;
    }
    case 0x12: {                        /* UnmapViewOfFile: [0] the owner, [1] the view */
        struct region *g;
        b = BLK(c);
        if (!RD(b, 2 * 4)) { BAD(c); break; }
        g = region_of(b[1]);
        if (!g || !g->view || g->base != b[1]) c->eax = ST_NOT_MAPPED_VIEW;
        else if (g->owner && g->owner != b[0]) c->eax = ST_INVALID_HANDLE;
        else { view_free(g); c->eax = 0; }
        break;
    }
    case 0x0F: {                        /* a reference to mapping [0] gone; [1] -> its name's
                                           atom with the last one, else 0 */
        struct fobj *f;
        b = BLK(c);
        if (!RD(b, 2 * 4) || (b[1] && !WR(b[1], 4))) { BAD(c); break; }
        f = fobj_of(b[0]);
        if (!f) { c->eax = ST_INVALID_HANDLE; break; }
        if (b[1]) *(vu32 *)b[1] = f->refs == 1 ? f->name : 0;
        if (f->refs) f->refs--;
        if (!f->refs && !f->nviews) fobj_free(f);
        c->eax = 0;
        break;
    }
    case 0x18: case 0x19: {             /* VirtualLock, VirtualUnlock: ECX the owner; [0] ->
                                           1 or 0, [1] address [2] size */
        b = BLK(c);
        if (!RD(b, 3 * 4) || !WR(b[0], 4)) { BAD(c); break; }
        c->eax = virtual_lock(c->ecx, b[1], b[2], fn == 0x18);
        *(vu32 *)b[0] = !c->eax;
        break;
    }
    case 0x1F: {                        /* the pages that may be locked: ECX -> them; EDX 0
                                           gets, else sets */
        vu32 *n = (vu32 *)c->ecx;
        if (!WR(n, 4)) { BAD(c); break; }
        c->eax = 0;
        if (!c->edx) *n = maxlock;
        else if (*n < nlock) c->eax = ST_INVALID_PARAMETER;
        else if (!lock_room(*n)) c->eax = ST_NO_MEMORY;
        else maxlock = *n;
        break;
    }
    case 0x1B: {                        /* the memory there is: ESI -> physical pages, those
                                           free, linear pages, those free, the arena's bytes,
                                           those free */
        static vu32 info[16];
        vu32 *m = (vu32 *)c->esi, i, base = arena_pde << 22;
        if (!WR(m, 6 * 4)) { BAD(c); break; }
        vclear(info, sizeof info);
        vmm_demand_info(info, 0);
        m[0] = info[1]; m[1] = info[2]; m[2] = info[0]; m[3] = info[5];
        m[4] = m[5] = ARENA_END - base;
        for (i = 0; i < nreg; i++)
            if (reg[i].base >= base) m[5] -= region_end(&reg[i]) - reg[i].base;
        break;
    }
    case 0x0C:                          /* (nothing: 3.1's) */
        c->edx = 0;
        break;
    case 0x17: case 0x1C:               /* (17h: a debugger's break, not done) */
        break;
    case 0x14:                          /* a thread's debug registers for a CONTEXT (Win32s
                                           builds an exception's context: ESI the CONTEXT,
                                           Win32; EDX its Dr0 (linear), ECX 0 to get them
                                           (3.1: Dr0-Dr3 0, Dr6 FFFF0FF0h, Dr7 400h, the
                                           processor's), 1 to set them (UNVERIFIED: kept) */
        {
            vu32 *d = (vu32 *)c->edx;
            if (!(c->ecx ? RD(d, 6 * 4) : WR(d, 6 * 4))) { BAD(c); break; }
            if (c->ecx) {
                /* (DR7's general detection and the VMM's own addresses are
                 * not a program's to ask for) */
                vu32 i;
                for (i = 0; i < 4; i++)
                    if (d[i] >= 0x80000000u && d[i] < arena_pde << 22) break;
                if (i < 4) break;
                set_dr7(0x400);
                set_dr0(d[0]); set_dr1(d[1]); set_dr2(d[2]); set_dr3(d[3]);
                set_dr6(d[4]); set_dr7((d[5] & 0xFFFFDFFFu) | 0x400);
            } else {
                d[0] = get_dr0(); d[1] = get_dr1(); d[2] = get_dr2(); d[3] = get_dr3();
                d[4] = get_dr6(); d[5] = get_dr7();
            }
        }
        break;                          /* (EAX as it came) */
    case 0x15:                          /* coprocessor errors to Win32s or not (EDX): nothing
                                           in memory (TK105; the FloatSave of a CONTEXT is
                                           Win32s's kernel's to fill) */
        break;
    case 0x0A: {                        /* the reservation at EDX gets the owner ECX */
        struct region *g = region_of(c->edx);
        if (g && g->base == c->edx) g->owner = c->ecx;
        break;
    }
    case 0x0B: {                        /* everything of owner ECX goes (a process's end) */
        vu32 i;
        if (!c->ecx) break;             /* (0 is nobody's: UNVERIFIED) */
        for (i = nreg; i-- > 0; )
            if (i < nreg && reg[i].owner == c->ecx) {
                if (reg[i].view) view_free(&reg[i]);
                else release(reg[i].base);
                i = nreg;               /* (the table changed) */
            }
        break;
    }
    case 0x04: {                        /* an image: ESI its record (Win32: [1] the PE
                                           header, [3] the path, [5] the base, all Win32),
                                           EDI the PE header, ECX its number; EDX the
                                           process's record */
        vu32 i, j, rva, nsec;
        const char *path;
        const vu32 *rec = (const vu32 *)W32LIN(c->esi);
        const vu8 *pe = (const vu8 *)W32LIN(c->edi), *sec;
        if (!RD(rec, 6 * 4) || !RD(pe, 0xA8)) { BAD(c); break; }
        nsec = *(const vu16 *)(pe + 6);
        sec = pe + 0x18 + *(const vu16 *)(pe + 0x14);
        if (!RD(sec, nsec * 40)) { BAD(c); break; }
        for (i = 0; i < nimg && img[i].size; i++) ;
        if (i == nimg && !img_grow()) { c->eax = 0; CF_SET(c); break; }   /* (no memory: UNVERIFIED) */
        if (img[i].rel) vmm_heap_free((vu32)img[i].rel, 0);
        img[i].rel = NULL;
        img[i].base = W32LIN(rec[5]);
        img[i].size = *(const vu32 *)(pe + 0x50);                   /* SizeOfImage */
        img[i].delta = rec[5] - *(const vu32 *)(pe + 0x34);         /* - ImageBase */
        /* the base relocations' directory (entry 5) and its place in the file */
        img[i].roff = img[i].rsize = 0;
        rva = *(const vu32 *)(pe + 0x74) > 5 ? *(const vu32 *)(pe + 0xA0) : 0;
        for (j = 0; rva && j < nsec; j++, sec += 40) {
            vu32 va = *(const vu32 *)(sec + 12), raw = *(const vu32 *)(sec + 16);
            if (rva >= va && rva - va < raw) {
                img[i].roff = *(const vu32 *)(sec + 20) + (rva - va);
                img[i].rsize = *(const vu32 *)(pe + 0xA4);
                if (img[i].rsize > raw - (rva - va)) img[i].rsize = raw - (rva - va);
                break;
            }
        }
        path = (const char *)W32LIN(rec[3]);
        for (j = 0; j < sizeof img[i].path - 1 && RD(path + j, 1) && path[j]; j++) img[i].path[j] = path[j];
        img[i].path[j] = 0;
        if (trace_on) {
            tput("W32S: image ");
            thex(img[i].base);
            tput(" size ");
            thex(img[i].size);
            tput(" delta ");
            thex(img[i].delta);
            tput(" relocs ");
            thex(img[i].rsize);
            tput(" ");
            tput(img[i].path);
            tend();
        }
        c->eax = i + 1;
        break;
    }
    case 0x02: {                        /* a section: EDX its linear address, ECX its virtual
                                           size, EDI its raw size, ESI its header (Win32) */
        struct image *m = image_of(c->edx);
        if (!m) {                       /* other memory gets a protection: EBX the page
                                           bits (2 no access, 4 read, 6 write); EAX the
                                           pages not done */
            vu32 a, n = (c->ecx + (c->edx & (PAGE - 1)) + PAGE - 1) >> 12, *p;
            static const vu32 pb[4] = { 0, 0, PTE_P | PTE_U, PTE_P | PTE_U | PTE_W };
            for (a = c->edx & ~(PAGE - 1); n && range_ok(a, PAGE); a += PAGE, n--) {
                p = region_of(a) ? pte_of(a, 0) : NULL;
                if (!p || !(*p & W_COM)) break;
                *p = (*p & ~(PTE_P | PTE_W | PTE_U | W_EXEC)) | pb[c->ebx >> 1 & 3];
            }
            L->flush();
            c->eax = n;
            break;
        }
        {
        const vu32 *sh = (const vu32 *)W32LIN(c->esi);
        vu32 raw = c->edi;
        int why = raw && !RD(sh, 6 * 4) ? 4 : !commit(c->edx, c->ecx > raw ? c->ecx : raw, 0x04) ? 2
                  : raw && sh[5] && !file_read(m->path, sh[5], raw, c->edx) ? 3 : 0;
                                        /* PointerToRawData (0: nothing in the file, zeros) */
        if (why) {
            if (trace_on) {
                tput("W32S: section not loaded ");
                thex(why);
                tend();
            }
            c->eax = 1;
            CF_SET(c);
            break;
        }
        relocate(m, c->edx - m->base, c->ecx > raw ? c->ecx : raw);
        c->eax = 0;
        }
        break;
    }
    default:
        trace_call("??? ", c);
        c->eax = 0;
        CF_SET(c);
        break;
    }
    trace_call("out", c);
}

/* Protected-mode faults (Hook_PM_Fault, w32sddb.asm's stubs: arg 0 the
 * page fault): a page fault on a reserved page of a reservation whose
 * next page up is committed commits it, with that page's protection, and
 * the client goes on: a thread's stack growing down (Windows 3.1's W32S.386
 * commits the reserved pages below a stack's committed top when they are
 * touched; a reservation with nothing committed faults: W32M). A fault
 * in Win32 code the device does not resolve goes to Win32s (to_win32s);
 * anything else goes on to the previous handler (carry). */
static vu32 get_cr2(void);
#pragma aux get_cr2 = "mov eax, cr2" value [eax] modify exact [eax];

/* The faults hooked (w32sddb.asm's stubs) */
static const vu32 fault_vec[NPF] = { 0x0E, 0x0D, 0x00, 0x06, 0x01, 0x03, 0x04, 0x05, 0x07, 0x0C, 0x10 };

/* A fault in Win32 code (the flat code selector of function 01h's ECX)
 * that the device does not resolve goes to Win32s's kernel, as Windows
 * 3.1's W32S.386 sends it (observed with VXY's fault hook in front of it
 * and its VXYFaultsAfter log behind it, 7-Zip's installer and Freecell;
 * black box): at the linear address function 01h gave in EBX it writes
 * the fault's number (a dword) and right after it the client registers
 * as the VMM's fault handlers get them (the DDK's Client_Reg_Struc: EDI,
 * ESI, EBP, ESP of ring 0, EBX, EDX, ECX, EAX, the error code, EIP, CS,
 * EFLAGS, ESP, SS, ES, DS, FS, GS and the VM's V86 registers, 6Ch
 * bytes), then CR2 (the page fault's address: Win32s's heap commits that
 * page) and DR6, and the client goes on at function 01h's EDX (a Win32
 * address) with every other register as it was. Win32s's kernel then builds the exception
 * (functions 14h and 15h) and runs the program's handlers. Without this a
 * fault Win32 code takes for granted went on to KERNEL: 7-Zip's installer
 * touches a reserved page (Win32s's heap commits it from its exception
 * handler) and ended in KERNEL's error box. */
static int to_win32s(struct client_regs *c, vu32 vec)
{
    vu32 *rec = (vu32 *)k_entry;
    if (!k_entry || !k_entry2 || (c->cs & 0xFFFF) != (k_flatsel & 0xFFFF)) return 0;
    if (!L->user_ok(k_entry, 4 + sizeof *c + 8, 1)) return 0;
    /* INT 3 and INTO come as general protection faults: the breakpoint and
     * the overflow they are */
    if (vec == 0x0D && L->user_ok(W32LIN(c->eip), 1, 0)) {
        vu8 op = *(const vu8 *)W32LIN(c->eip);
        if (op == 0xCC) vec = 3;
        else if (op == 0xCE) vec = 4;
    }
    rec[0] = vec;
    vcopy(rec + 1, c, sizeof *c);
    rec[1 + sizeof *c / 4] = get_cr2();
    rec[2 + sizeof *c / 4] = get_dr6();
    if (trace_on) {
        /* where it faulted and the top of its stack (values only) */
        tput("W32S: fault cs:eip "); thex(c->cs); tput(":"); thex(c->eip);
        tput(" ss:esp "); thex(c->ss); tput(":"); thex(c->esp);
        tput(" ebp "); thex(c->ebp);
        tend();
        if ((c->ss & 0xFFFF) == (c->ds & 0xFFFF) && c->esp >= 0x400000u) {   /* (a flat stack) */
            int i, j;
            for (j = 0; j < 4; j++) {
                vu32 a = c->esp + j * 32;
                if (!L->user_ok(a, 32, 0)) break;
                tput("W32S  stk "); thex(a);
                for (i = 0; i < 8; i++) { tput(" "); thex(((const vu32 *)a)[i]); }
                tend();
            }
        }
    }
    c->eip = k_entry2;
    if (trace_on) {
        tput("W32S: fault ");
        thex(vec);
        tput(" at ");
        thex(rec[1 + 9]);
        tput(" to Win32s at ");
        thex(k_entry2);
        tput(" cr2 ");
        thex(rec[1 + sizeof *c / 4]);
        tend();
        trace_call("flt", c);
    }
    return 1;
}

/* a page fault at page a that the device resolves itself (1: done, the
 * client goes on) */
static int page_fault(vu32 a, const struct client_regs *c)
{
    vu32 *p, *up;
    struct region *g;
    vu32 prot;
    g = region_of(a);
    if (trace_on) {
        p = pte_of(a, 0);
        tput("W32S: fault at ");
        thex(get_cr2());
        tput(" eip ");
        thex(c->eip);
        tput(" region ");
        thex(g ? g->base : 0);
        tput(" view ");
        thex(g ? g->view : 0);
        tput(" pte ");
        thex(p ? *p : 0);
        tend();
    }
    if (!g) return 0;
    p = pte_of(a, 0);
    up = a + PAGE < g->base + g->size ? pte_of(a + PAGE, 0) : NULL;
    if (!p || (*p & W_COM)) return 0;
    if (g->grow) {                      /* the 32 KB it is in (TK105) */
        vu32 b = a & ~0x7FFFu, e = b + 0x8000u;
        if (e > g->base + g->size) e = g->base + g->size;
        for (; b < e; b += PAGE)
            if (!(p = pte_of(b, 0)) || (!(*p & W_COM) && !commit(b, PAGE, g->prot))) break;
        return (*pte_of(a, 0) & W_COM) != 0;
    }
    if (up && (*up & W_COM))
        prot = pte_prot(*up) == 0x01 ? 0x04 : pte_prot(*up);    /* a stack's next page */
    else if ((g->prot & 0xFF) != 0x01)
        prot = g->prot;                 /* reserved with access: committed when touched */
    else
        return 0;
    if (!commit(a, PAGE, prot)) return 0;
    if (trace_on) {
        tput("W32S: stack page committed at ");
        thex(a);
        tend();
    }
    return 1;
}

void __cdecl w32s_fault(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 n = r->arg;
    r->eflags |= VF_CF;
    if (n >= NPF) return;
    if ((n == 0 && page_fault(get_cr2() & ~(PAGE - 1), c)) || to_win32s(c, fault_vec[n]))
        r->eflags &= ~VF_CF;
}

void __cdecl w32s_service(struct vregs *r)
{
    if (r->arg == 0) {                  /* the version of Win32s, 1.30 */
        r->eax = 0x011E;
        r->eflags &= ~VF_CF;
    } else
        r->eflags |= VF_CF;
}

void __cdecl w32s_control(struct vregs *r)
{
    if (r->eax == DEVICE_INIT) {
        /* 16 entries past the VMM's window, at least 220h: Windows 3.1's
         * W32S.386 put it at 88000000h with 16 MB (16 entries past the
         * first free one after the system arena's); the same address
         * keeps W32M's log comparable */
        arena_pde = L->window_end_pde + 16;
        if (arena_pde < 0x220) arena_pde = 0x220;
        trace_on = L->trace != 0;
        tput("W32S: w16's device, arena at ");
        thex(arena_pde << 22);
        tend();
    }
    if (r->eax == INIT_COMPLETE) {
        /* Hook_PM_Fault: the processor's faults (Win32 code's go to Win32s) */
        struct vregs v;
        int i;
        for (i = 0; i < NPF; i++) {
            vclear(&v, sizeof v);
            v.eax = fault_vec[i];
            v.esi = w32s_pf_entry[i];
            vmm_hook_pm_fault(&v);
            w32s_pf_prev[i] = (v.eflags & VF_CF) ? 0 : v.esi;
        }
    }
    r->eflags &= ~VF_CF;
}

