/**
 * @file hw.c
 * @brief NDIS.386: interrupts, timers, waiting, memory (ndis.h).
 */
#include "ndis.h"

void __cdecl vmm_schedule_global(struct vregs *r);
void __cdecl vmm_create_sem(struct vregs *r);
void __cdecl vmm_destroy_sem(struct vregs *r);
void __cdecl vmm_wait_sem(struct vregs *r);
void __cdecl vmm_signal_sem(struct vregs *r);
void __cdecl vmm_time_slice(struct vregs *r);
void __cdecl vmm_time_out(struct vregs *r);
void __cdecl vmm_cancel_time_out(struct vregs *r);
void __cdecl vmm_time(struct vregs *r);
vu32 __cdecl vmm_heap_alloc(vu32 n, vu32 flags);
vu32 __cdecl vmm_heap_free(vu32 p, vu32 flags);
vu32 __cdecl vmm_page_free(vu32 handle, vu32 flags);
vu32 __cdecl vmm_page_table(vu32 page, vu32 n, vu32 *to, vu32 flags);
vu32 __cdecl vmm_phys_linear(vu32 phys, vu32 n, vu32 flags);
vu32 __cdecl page_run(vu32 n, vu32 maxpage, vu32 *phys);
void __cdecl vpicd_virtualize(struct vregs *r);
void __cdecl vpicd_eoi(struct vregs *r);
void __cdecl vpicd_mask(struct vregs *r);
void __cdecl vpicd_unmask(struct vregs *r);
void __cdecl vpicd_default(struct vregs *r);
extern vu32 p_ndis_irq, p_ndis_dpc, p_ndis_tmr;

#ifdef NDIS_TRACE
int outp(int port, int v);
int inp(int port);
#pragma intrinsic(outp, inp)
static void ch(char c) { while (!(inp(0x3FD) & 0x20)) ; outp(0x3F8, c); }
static void hex(vu32 v, int d) { while (d--) ch("0123456789ABCDEF"[v >> 4 * d & 15]); }
void trace(const char *f, ...)
{
    const vu32 *a = (const vu32 *)(&f + 1);
    for (; *f; f++) {
        if (*f != '%') { if (*f == '\n') ch('\r'); ch(*f); continue; }
        if (*++f == 'x') hex(*a++, 8);
        else if (*f == 's') { const char *s = (const char *)*a++; int n = 0; if (!s) s = "(0)"; while (*s && n++ < 60) ch(*s >= ' ' ? *s++ : (s++, '~')); }
        else { const vu8 *p = (const vu8 *)*a++; int i; for (i = 0; p && i < 16; i++) { hex(p[i], 2); ch(' '); } }
    }
}
#endif
/* ---- memory ---- */

void *alloc(vu32 n) { vu32 f = lock(), p = vmm_heap_alloc(n, 1); flags_back(f); return (void *)p; }    /* 1: zeroed */
void mfree(void *p) { vu32 f = lock(); vmm_heap_free((vu32)p, 0); flags_back(f); }

/** pages in one piece, for a card that reads memory itself */
struct run { struct run *next; vu32 va, phys; };
static struct run *runs;
static vu32 run_new(vu32 n, vu32 highest, vu32 *phys)
{
    struct run *r = alloc(sizeof *r);
    if (!r) return 0;
    r->va = page_run(n + 4095 >> 12, highest >> 12, &r->phys);
    if (!r->va) { mfree(r); return 0; }
    r->next = runs; runs = r;
    if (phys) *phys = r->phys;
    return r->va;
}
static void run_free(vu32 va)
{
    struct run *r, **p;
    for (p = &runs; (r = *p) != 0; p = &r->next) if (r->va == va) { *p = r->next; vmm_page_free(va, 0); mfree(r); return; }
}
/** @param flags bit 0: in one piece, below highest @return NDIS's status */
STATUS __cdecl NdisAllocateMemory(void **va, vu32 n, vu32 flags, vu32 highest)
{
    *va = flags & 1 ? (void *)run_new(n, highest, 0) : alloc(n);
    return *va ? ST_OK : ST_RESOURCES;
}
void __cdecl NdisFreeMemory(void *va, vu32 n, vu32 flags) { (void)n; if (flags & 1) run_free((vu32)va); else mfree(va); }
void __cdecl NdisAllocateSharedMemory(void *a, vu32 n, vu32 cached, void **va, vu32 *phys) { (void)a; (void)cached; *phys = 0; *va = (void *)run_new(n, 0xFFFFFF, phys); }
void __cdecl NdisFreeSharedMemory(void *a, vu32 n, vu32 cached, void *va, vu32 phys) { (void)a; (void)n; (void)cached; (void)phys; run_free((vu32)va); }
/** @brief Where a buffer is in the machine's memory: a piece for each stretch. */
void __cdecl NdisGetBufferPhysicalAddress(struct buffer *b, vu32 *arr, vu32 *n)
{
    vu32 at = (vu32)b->va, left = b->len, k, pte, room = *n;
    *n = 0;
    while (left) {
        k = 4096 - (at & 4095); if (k > left) k = left;
        pte = 0;
        vmm_page_table(at >> 12, 1, &pte, 0);
        pte = (pte & ~4095u) | (at & 4095);
        if (*n && arr[2 * *n - 2] + arr[2 * *n - 1] == pte) arr[2 * *n - 1] += k;
        else { if (*n < room) { arr[2 * *n] = pte; arr[2 * *n + 1] = k; } else return; ++*n; }
        at += k; left -= k;
    }
}
void __cdecl NdisMapIoSpace(STATUS *st, vu32 *va, void *a, vu32 phys, vu32 n) { (void)a; *va = vmm_phys_linear(phys, n, 0); *st = *va == 0xFFFFFFFF ? ST_FAILURE : ST_OK; }
void __cdecl NdisUnmapIoSpace(void *a, void *va, vu32 n) { (void)a; (void)va; (void)n; }

/* DMA by the machine's controller: no card's driver of ours or of those
   tried asks for it */
void __cdecl NdisAllocateDmaChannel(STATUS *st, void **dma, void *a, void *desc, vu32 most) { (void)a; (void)desc; (void)most; *dma = 0; *st = ST_RESOURCES; }
void __cdecl NdisSetupDmaTransfer(STATUS *st, void *dma, void *b, vu32 off, vu32 n, vu32 wr) { (void)dma; (void)b; (void)off; (void)n; (void)wr; *st = ST_FAILURE; }
void __cdecl NdisCompleteDmaTransfer(STATUS *st, void *dma, void *b, vu32 off, vu32 n, vu32 wr) { (void)dma; (void)b; (void)off; (void)n; (void)wr; *st = ST_FAILURE; }
vu32 __cdecl NdisReadDmaCounter(void *dma) { (void)dma; return 0; }
void __cdecl NdisFreeDmaChannel(void *dma) { (void)dma; }

/* ---- spin locks: semaphores, not for interrupt time ---- */

void __cdecl NdisAllocateSpinLock(vu32 *l) { struct vregs r; zero(&r, sizeof r); r.ecx = 1; svc(vmm_create_sem, &r); *l = r.eflags & VF_CF ? 0 : r.eax; }
void __cdecl NdisFreeSpinLock(vu32 *l) { struct vregs r; zero(&r, sizeof r); r.eax = *l; if (*l) svc(vmm_destroy_sem, &r); *l = 0; }
void __cdecl NdisAcquireSpinLock(vu32 *l) { struct vregs r; zero(&r, sizeof r); r.eax = *l; r.ecx = 1; svc(vmm_wait_sem, &r); }    /* 1: interrupts are served */
void __cdecl NdisReleaseSpinLock(vu32 *l) { struct vregs r; zero(&r, sizeof r); r.eax = *l; svc(vmm_signal_sem, &r); }

/* ---- time ---- */

static vu32 clock(void) { struct vregs r; zero(&r, sizeof r); svc(vmm_time, &r); return r.eax; }
static vu32 per_ms = 20000;             /* turns of spin() */
void spin(vu32 n);
#pragma aux spin = "x: dec eax" "jnz x" parm [eax] modify exact [eax];

#define SOON 1                          /* a timer of 0 ms: an event, no time-out */
/** @brief A timer's time has come. (One of 0 ms that was cancelled comes too.) */
void __cdecl ndis_timed(struct timer *t)
{
    if (!t->handle) return;
    t->handle = 0;
    t->fn(0, t->ctx, 0, 0);
}
void __cdecl NdisCancelTimer(struct timer *t, vu8 *cancelled)
{
    struct vregs r;
    vu32 f = lock(), h = t->handle;
    t->handle = 0;
    if (h && h != SOON) { zero(&r, sizeof r); r.esi = h; svc(vmm_cancel_time_out, &r); }
    flags_back(f);
    if (cancelled) *cancelled = 1;      /* (always, as Microsoft's) */
}
void __cdecl NdisSetTimer(struct timer *t, vu32 ms)
{
    struct vregs r;
    vu32 f = lock();
    vu8 c;
    if (t->handle) NdisCancelTimer(t, &c);
    zero(&r, sizeof r);
    r.edx = (vu32)t; r.esi = p_ndis_tmr;
    if (ms) { r.eax = ms; svc(vmm_time_out, &r); t->handle = r.esi; }
    else { t->handle = SOON; svc(vmm_schedule_global, &r); }
    flags_back(f);
}
void __cdecl NdisStallExecution(vu32 us)
{
    struct vregs r;
    vu32 t;
    if (us < 10000) { if (us) spin(us * (per_ms / 1000 + 1)); return; }
    if (ending) { for (us /= 1000; us--; ) spin(per_ms); return; }      /* (the clock may stand still) */
    for (t = clock(); clock() - t <= us / 1000; ) if (started) { zero(&r, sizeof r); svc(vmm_time_slice, &r); }
}
/** @brief How fast this machine is. */
void hw_init(void)
{
    vu32 t, n = 0, k, i;
    vu32 f = lock();
    flags_back(f | VF_IF);              /* (the clock is to go on) */
    for (t = clock(), i = 0; clock() == t && i < 100000; i++) spin(1000);
    for (t = clock(), i = 0; i < 100000 && (k = clock() - t) < 20; i++) { spin(1000); n++; }
    if (i < 100000 && n && k) per_ms = n * 1000 / k + 1;
    flags_back(f);
}

/* ---- interrupts ---- */

static struct { struct intr *first; vu32 handle; } lines[16];
static struct vid desc[16];

static void pic(void (__cdecl *f)(struct vregs *), vu32 handle) { struct vregs r; zero(&r, sizeof r); r.eax = handle; svc(f, &r); }
/** @brief From VPICD: a card's interrupt. Its driver looks what it is about;
 *         the rest is done by an event, with interrupts on. */
void __cdecl ndis_interrupt(struct vregs *r)
{
    struct intr *i;
    struct vregs e;
    vu32 n, any = 0, shared = 0;
    for (n = 0; n < 16 && !(lines[n].first && lines[n].handle == r->eax); n++) ;
    if (n == 16) { r->eflags |= VF_CF; return; }
    for (i = lines[n].first; i; i = i->next) {
        if (i->flags & INT_SHARED) shared = 1;
        if (!(i->isr(i->ctx) & 0xFF)) continue;
        any = 1;
        if (i->flags & INT_PENDING) continue;
        i->flags |= INT_PENDING;
        zero(&e, sizeof e);
        e.esi = p_ndis_dpc; e.edx = (vu32)i;
        svc(vmm_schedule_global, &e);
    }
    pic(vpicd_eoi, r->eax);
    if (any || !shared) r->eflags &= ~VF_CF; else r->eflags |= VF_CF;
}
void __cdecl ndis_deferred(struct intr *i)
{
    if (!(i->flags & INT_PENDING)) return;      /* (removed meanwhile) */
    i->flags &= ~INT_PENDING;
    i->dpc(i->ctx, i->ctx, i->ctx, i->ctx);
}
void __cdecl NdisInitializeInterrupt(STATUS *st, struct intr *i, void *a, vu32 (__cdecl *isr)(void *), void *ctx, PROC dpc, vu32 irq, vu32 level, vu32 shared, vu32 mode)
{
    struct vregs r;
    struct intr **p;
    vu32 f;
    (void)a; (void)level; (void)mode;
    *st = ST_FAILURE;
    if (irq > 15) return;
    if (irq == 2) irq = 9;
    shared &= 0xFF;
    if (lines[irq].first && (!shared || !(lines[irq].first->flags & INT_SHARED))) return;
    i->flags = (vu16)(shared ? INT_SHARED : 0); i->ctx = ctx; i->isr = isr; i->dpc = dpc; i->next = 0; i->irq = irq;
    f = lock();
    for (p = &lines[irq].first; *p; p = &(*p)->next) ;
    *p = i;
    if (lines[irq].first == i) {
        desc[irq].irq = (vu16)irq; desc[irq].options = (vu16)(shared ? 2 : 0);
        desc[irq].hw_int_proc = p_ndis_irq; desc[irq].iret_time_out = 500;
        zero(&r, sizeof r); r.edi = (vu32)&desc[irq];
        svc(vpicd_virtualize, &r);
        if (r.eflags & VF_CF) { lines[irq].first = 0; flags_back(f); return; }
        lines[irq].handle = r.eax;
        pic(vpicd_unmask, r.eax);
    }
    flags_back(f);
    *st = ST_OK;
    trace("interrupt %x shared %x\n", irq, shared);
}
void __cdecl NdisRemoveInterrupt(struct intr *i)
{
    struct intr **p;
    vu32 f = lock(), irq = i->irq & 15;
    i->flags = 0;
    for (p = &lines[irq].first; *p && *p != i; p = &(*p)->next) ;
    if (*p) {
        *p = i->next;
        if (!lines[irq].first) { pic(vpicd_mask, lines[irq].handle); pic(vpicd_default, lines[irq].handle); }
    }
    flags_back(f);
}
/** @brief A procedure during which its card's interrupt does not come. */
vu32 __cdecl NdisSynchronizeWithInterrupt(struct intr *i, vu32 (__cdecl *fn)(void *), void *ctx)
{
    vu32 h = lines[i->irq & 15].handle, r;
    pic(vpicd_mask, h);
    r = fn(ctx);
    pic(vpicd_unmask, h);
    return r;
}
