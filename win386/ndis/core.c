/**
 * @file core.c
 * @brief NDIS.386: cards, protocols, and what connects them; packets and
 * buffers (ndis.h). What goes from one to the other goes straight through:
 * nothing is kept, filtered or given back here.
 */
#include "ndis.h"

static struct mac *macs;
static struct adapter *adapters;
static struct protocol *protocols;

/* ---- odds and ends ---- */

void svc(void (__cdecl *f)(struct vregs *), struct vregs *r) { vu32 fl = lock(); f(r); flags_back(fl); }
void copy(void *d, const void *s, vu32 n) { vu8 *a = d; const vu8 *b = s; while (n--) *a++ = *b++; }
void zero(void *d, vu32 n) { vu8 *a = d; while (n--) *a++ = 0; }
char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
int samestr(const char *a, const char *b) { while (*a && up(*a) == up(*b)) a++, b++; return up(*a) == up(*b); }
void upper(char *to, const char *from, vu32 size) { while (--size && *from) *to++ = up(*from++); *to = 0; }

/* ---- cards ---- */

void __cdecl NdisInitializeWrapper(vu32 *wrap, void *a, void *b, void *c) { (void)a; (void)b; (void)c; *wrap = (vu32)&macs; }
void __cdecl NdisTerminateWrapper(vu32 wrap, void *a) { (void)wrap; (void)a; }

/** @brief A card's driver. It is told of its cards at once: those its section
 *         of PROTOCOL.INI names ([name] Adapters=), else one of its own name. */
void __cdecl NdisRegisterMac(STATUS *st, struct mac **mac, vu32 wrap, void *ctx, struct mac_chars *c, vu32 len)
{
    struct mac *m;
    char *list = 0, *p;
    const char *v;
    struct str name;
    struct where w;
    (void)wrap;
    trace("mac %s len %x: %b\n", c->name.p, len, &c->name);
    if (len < sizeof *c) { *st = ST_CHARS; return; }
    if (c->major != 3 || c->minor) { *st = ST_VERSION; return; }
    if (!(m = alloc(sizeof *m))) { *st = ST_RESOURCES; return; }
    m->c = *c; m->ctx = ctx;
    m->next = macs; macs = m;
    *mac = m;                           /* (its cards are registered with it meanwhile) */
    *st = ST_OK;
    if ((v = config_get(c->name.p, "ADAPTERS")) != 0) list = words(v);
    p = list && *list ? list : c->name.p;
    do {
        for (name.len = 0; p[name.len]; name.len++) ;
        name.max = ++name.len; name.p = p;
        w.section = &name; w.none = 0;
        { STATUS s = m->c.add(ctx, &w, &name); (void)s; trace("add %s: %x\n", p, s); }    /* (what its settings are found by: NdisOpenConfiguration) */
        p += name.len;
    } while (list && *list && *p);
    if (list) mfree(list);
}
void __cdecl NdisDeregisterMac(STATUS *st, struct mac *m)
{
    struct mac **p;
    *st = ST_OK;
    for (p = &macs; *p && *p != m; p = &(*p)->next) ;
    if (!*p) { *st = ST_FAILURE; return; }
    if (m->adapters) return;            /* (it goes with its last card) */
    *p = m->next;
    if (m->c.unload) m->c.unload(m->ctx);
    mfree(m);
}
STATUS __cdecl NdisRegisterAdapter(struct adapter **ad, struct mac *m, void *ctx, struct where *cfg, struct str *name, void *info)
{
    struct adapter *a = alloc(sizeof *a), **p;
    (void)cfg;
    trace("adapter %s: %b\n", name->p, name);
    if (!a) return ST_RESOURCES;
    upper(a->name, name->p, sizeof a->name);
    a->mac = m; a->ctx = ctx; a->info = info;
    for (p = &adapters; *p; p = &(*p)->next) ;
    *p = a;
    a->sibling = m->adapters; m->adapters = a;
    *ad = a;
    return ST_OK;
}
STATUS __cdecl NdisDeregisterAdapter(struct adapter *a)
{
    struct adapter **p;
    struct open *o, *next;
    for (p = &adapters; *p && *p != a; p = &(*p)->next) ;
    if (!*p) return ST_FAILURE;
    for (o = a->opens; o; o = next) {   /* its protocols are told */
        next = o->anext;
        if (o->closing) continue;
        o->prot->c.status(o->ctx, ST_CLOSING, 0, 0);
        o->prot->c.status_done(o->ctx);
    }
    if (a->opens) return ST_PENDING;
    *p = a->next;
    for (p = &a->mac->adapters; *p && *p != a; p = &(*p)->sibling) ;
    if (*p) *p = a->sibling;
    mfree(a);
    return ST_OK;
}
void __cdecl NdisRegisterAdapterShutdownHandler(struct adapter *a, void *ctx, PROC fn) { a->shutctx = ctx; a->shutdown = fn; }
void __cdecl NdisDeregisterAdapterShutdownHandler(struct adapter *a) { a->shutdown = 0; }

/* ---- protocols ---- */

void __cdecl NdisRegisterProtocol(STATUS *st, struct protocol **prot, struct prot_chars *c, vu32 len)
{
    struct protocol *p;
    trace("protocol %s len %x: %b\n", c->name.p, len, &c->name);
    if (len < sizeof *c) { *st = ST_CHARS; return; }
    if (c->major != 3 || c->minor) { *st = ST_VERSION; return; }
    if (!(p = alloc(sizeof *p))) { *st = ST_RESOURCES; return; }
    p->c = *c;
    p->next = protocols; protocols = p;
    *prot = p;
    *st = ST_OK;
}
/** @brief A binding goes. */
static void unlink(struct open *o)
{
    struct open **p;
    vu32 f = lock();
    for (p = &o->adapter->opens; *p && *p != o; p = &(*p)->anext) ;
    if (*p) *p = o->anext;
    for (p = &o->prot->opens; *p && *p != o; p = &(*p)->pnext) ;
    if (*p) *p = o->pnext;
    flags_back(f);
}
void __cdecl NdisCloseAdapter(STATUS *st, struct open *o)
{
    if (o->closing) { *st = ST_CLOSING; return; }
    o->closing = 1;
    if ((*st = o->mac->c.close(o->macbind)) == ST_PENDING) return;
    unlink(o);
    mfree(o);
}
void __cdecl NdisCompleteCloseAdapter(struct open *o, STATUS st)
{
    struct protocol *p = o->prot;
    void *ctx = o->ctx;
    unlink(o);
    mfree(o);
    p->c.closed(ctx, st);
}
void __cdecl NdisDeregisterProtocol(STATUS *st, struct protocol *prot)
{
    struct protocol **p;
    struct open *o, *next;
    STATUS s;
    for (p = &protocols; *p && *p != prot; p = &(*p)->next) ;
    if (!*p) { *st = ST_FAILURE; return; }
    for (o = prot->opens; o; o = next) { next = o->pnext; if (!o->closing) NdisCloseAdapter(&s, o); }
    if (prot->opens) { *st = ST_PENDING; return; }
    *p = prot->next;
    mfree(prot);
    *st = ST_OK;
}
/** @brief A protocol and a card: by the card's name, its section in
 *         PROTOCOL.INI. The card's driver says which kind of network it has. */
void __cdecl NdisOpenAdapter(STATUS *st, STATUS *err, struct open **bind, vu32 *medium, vu32 *media, vu32 nmedia, struct protocol *prot, void *ctx,
    struct str *name, vu32 opts, struct str *info)
{
    struct adapter *a;
    struct open *o;
    vu32 f;
    for (a = adapters; a && !samestr(a->name, name->p); a = a->next) ;
    trace("open %s (%b): %x\n", name->p, name, a);
    if (!a) { *st = ST_NOADAPTER; return; }
    if (!(o = alloc(sizeof *o))) { *st = ST_RESOURCES; return; }
    o->mac = a->mac; o->adapter = a; o->prot = prot; o->ctx = ctx;
    f = lock();
    o->anext = a->opens; a->opens = o;
    o->pnext = prot->opens; prot->opens = o;
    flags_back(f);
    *bind = o;                          /* (the driver may answer before it returns) */
    *st = a->mac->c.open(err, &o->macbind, medium, media, nmedia, o, a->ctx, opts, info);
    trace("opened: %x\n", *st);
    if (*st == ST_OK || *st == ST_PENDING) return;
    *st = ST_OPENFAILED;
    unlink(o);
    mfree(o);
}
void __cdecl NdisCompleteOpenAdapter(struct open *o, STATUS st, STATUS err)
{
    struct protocol *p = o->prot;
    void *ctx = o->ctx;
    if (st) { unlink(o); mfree(o); }
    p->c.opened(ctx, st, err);
}

/* ---- straight through ---- */

void __cdecl NdisSend(STATUS *st, struct open *o, struct packet *p) { *st = o->mac->c.send(o->macbind, p); }
void __cdecl NdisTransferData(STATUS *st, struct open *o, void *rx, vu32 off, vu32 n, struct packet *p, vu32 *got) { *st = o->mac->c.transfer(o->macbind, rx, off, n, p, got); }
void __cdecl NdisReset(STATUS *st, struct open *o) { *st = o->mac->c.reset(o->macbind); }
/** @brief Type 8 asks for the card's statistics, not the binding's. */
void __cdecl NdisRequest(STATUS *st, struct open *o, struct request *q)
{
    *st = q->type == 8 ? o->mac->c.statistics(o->adapter->ctx, q) : o->mac->c.request(o->macbind, q);
    trace("request %x %x: %x\n", q->type, q->oid, *st);
}
void __cdecl NdisCompleteSend(struct open *o, struct packet *p, STATUS st) { o->prot->c.sent(o->ctx, p, st); }
void __cdecl NdisCompleteTransferData(struct open *o, struct packet *p, STATUS st, vu32 n) { o->prot->c.transferred(o->ctx, p, st, n); }
void __cdecl NdisCompleteReset(struct open *o, STATUS st) { o->prot->c.reset(o->ctx, st); }
void __cdecl NdisCompleteRequest(struct open *o, struct request *q, STATUS st) { o->prot->c.requested(o->ctx, q, st); }
void __cdecl NdisIndicateReceive(STATUS *st, struct open *o, void *rx, void *head, vu32 nhead, void *look, vu32 nlook, vu32 all)
{
    *st = o->prot->c.receive(o->ctx, rx, head, nhead, look, nlook, all);
}
void __cdecl NdisIndicateReceiveComplete(struct open *o) { o->prot->c.received(o->ctx); }
void __cdecl NdisIndicateStatus(struct open *o, STATUS what, void *buf, vu32 n) { o->prot->c.status(o->ctx, what, buf, n); }
void __cdecl NdisIndicateStatusComplete(struct open *o) { o->prot->c.status_done(o->ctx); }

/** a question for statistics that is not answered yet */
static struct { struct adapter *a; struct request *q; PROC done; } asked[16];
void __cdecl NdisQueryGlobalStatistics(STATUS *st, struct adapter *a, struct request *q, PROC done)
{
    vu32 i, f = lock();
    for (i = 0; i < 16 && asked[i].q; i++) ;
    if (i < 16) { asked[i].a = a; asked[i].q = q; asked[i].done = done; }
    flags_back(f);
    if (i == 16) { *st = ST_RESOURCES; return; }
    if ((*st = a->mac->c.statistics(a->ctx, q)) != ST_PENDING) asked[i].q = 0;
}
void __cdecl NdisCompleteQueryStatistics(struct adapter *a, struct request *q, STATUS st)
{
    vu32 i;
    for (i = 0; i < 16; i++) if (asked[i].q == q && asked[i].a == a) {
        PROC done = asked[i].done;
        asked[i].q = 0;
        if (done) done(a, q, st);
        return;
    }
}

/* ---- packets and buffers ---- */

/** @brief n pieces of so many bytes, all free. */
static struct pool *pool_new(vu32 n, vu32 size)
{
    struct pool *p = alloc(sizeof *p + n * size);
    vu8 *b;
    if (!p) return 0;
    p->size = size;
    for (b = (vu8 *)(p + 1) + n * size; n--; ) { b -= size; ((vu32 *)b)[3] = (vu32)p->free; p->free = b; }
    return p;
}
/** @brief One of them. (Its fourth DWORD leads to the next free one.) */
static void *take(struct pool *p)
{
    vu32 f = lock(), *b = p->free;
    if (b) p->free = (void *)b[3];
    flags_back(f);
    return b;
}
static void give(struct pool *p, void *b)
{
    vu32 f = lock();
    ((vu32 *)b)[3] = (vu32)p->free; p->free = b;
    flags_back(f);
}
void __cdecl NdisAllocatePacketPool(STATUS *st, struct pool **pool, vu32 n, vu32 reserved)
{
    *pool = pool_new(n, sizeof(struct packet) + reserved + 3 & ~3u);
    *st = *pool ? ST_OK : ST_RESOURCES;
}
void __cdecl NdisAllocateBufferPool(STATUS *st, struct pool **pool, vu32 n) { *pool = pool_new(n, sizeof(struct buffer)); *st = *pool ? ST_OK : ST_RESOURCES; }
STATUS __cdecl NdisFreePacketPool(struct pool *p) { if (!p) return ST_FAILURE; mfree(p); return ST_OK; }
STATUS __cdecl NdisFreeBufferPool(struct pool *p) { return NdisFreePacketPool(p); }
void __cdecl NdisReinitializePacket(struct packet *p) { if (p) { p->pages = p->total = p->count = 0; p->head = p->tail = 0; } }
void __cdecl NdisAllocatePacket(STATUS *st, struct packet **pkt, struct pool *pool)
{
    struct packet *p = take(pool);
    *pkt = p;
    if (!p) { *st = ST_RESOURCES; return; }
    zero(p, sizeof *p);
    p->pool = pool;
    *st = ST_OK;
}
void __cdecl NdisFreePacket(struct packet *p) { if (p) give(p->pool, p); }
void __cdecl NdisAllocateBuffer(STATUS *st, struct buffer **buf, struct pool *pool, void *va, vu32 n)
{
    struct buffer *b = take(pool);
    *buf = b;
    if (!b) { *st = ST_RESOURCES; return; }
    b->none = 0; b->next = 0; b->va = va; b->pool = pool; b->len = n;
    *st = ST_OK;
}
void __cdecl NdisCopyBuffer(STATUS *st, struct buffer **buf, struct pool *pool, vu8 **desc, vu32 off, vu32 n) { NdisAllocateBuffer(st, buf, pool, *desc + off, n); }
void __cdecl NdisFreeBuffer(struct buffer *b) { if (b) give(b->pool, b); }
void __cdecl NdisQueryBuffer(struct buffer *b, void **va, vu32 *n) { if (va) *va = b->va; if (n) *n = b->len; }
void __cdecl NdisGetNextBuffer(struct buffer *b, struct buffer **next) { *next = b ? b->next : 0; }
static vu32 pages(const struct buffer *b) { return b->len ? ((vu32)b->va + b->len - 1 >> 12) - ((vu32)b->va >> 12) + 1 : 0; }
/** @brief A chain of buffers is counted. @return its last one */
static struct buffer *counted(struct packet *p, struct buffer *b)
{
    for (;; b = b->next) { p->count++; p->total += b->len; p->pages += pages(b); if (!b->next) return b; }
}
void __cdecl NdisChainBufferAtFront(struct packet *p, struct buffer *b)
{
    struct buffer *last;
    if (!p || !b) return;
    last = counted(p, b);
    if (!p->head) p->tail = last;
    last->next = p->head;
    p->head = b;
}
void __cdecl NdisChainBufferAtBack(struct packet *p, struct buffer *b)
{
    struct buffer *last;
    if (!p || !b) return;
    last = counted(p, b);
    if (p->head) p->tail->next = b; else p->head = b;
    p->tail = last;
}
static void uncount(struct packet *p, struct buffer *b) { p->count--; p->total -= b->len; p->pages -= pages(b); b->next = 0; }
void __cdecl NdisUnchainBufferAtFront(struct packet *p, struct buffer **buf)
{
    struct buffer *b = p ? p->head : 0;
    *buf = b;
    if (!b) return;
    if (!(p->head = b->next)) p->tail = 0;
    uncount(p, b);
}
void __cdecl NdisUnchainBufferAtBack(struct packet *p, struct buffer **buf)
{
    struct buffer *b = p ? p->head : 0, *before = 0;
    *buf = 0;
    if (!b) return;
    while (b->next) { before = b; b = b->next; }
    if (before) before->next = 0; else p->head = 0;
    p->tail = before;
    uncount(p, b);
    *buf = b;
}
void __cdecl NdisQueryPacket(struct packet *p, vu32 *npages, vu32 *n, struct buffer **first, vu32 *total)
{
    if (npages) *npages = p->pages;
    if (n) *n = p->count;
    if (first) *first = p->head;
    if (total) *total = p->total;
}
void __cdecl NdisCopyFromPacketToPacket(struct packet *to, vu32 toff, vu32 n, struct packet *from, vu32 off, vu32 *copied)
{
    struct buffer *a = to->head, *b = from->head;
    vu32 k;
    *copied = 0;
    while (a && toff >= a->len) { toff -= a->len; a = a->next; }
    while (b && off >= b->len) { off -= b->len; b = b->next; }
    while (n && a && b) {
        k = a->len - toff < b->len - off ? a->len - toff : b->len - off;
        if (k > n) k = n;
        copy(a->va + toff, b->va + off, k);
        *copied += k; n -= k; toff += k; off += k;
        while (a && toff >= a->len) { toff = 0; a = a->next; }
        while (b && off >= b->len) { off = 0; b = b->next; }
    }
}
vu8 __cdecl NdisEqualString(struct str *a, struct str *b, vu32 anycase)
{
    vu32 i;
    if (a->len != b->len) return 0;
    for (i = 0; i < a->len; i++) if (a->p[i] != b->p[i] && (!(vu8)anycase || up(a->p[i]) != up(b->p[i]))) return 0;
    return 1;
}

/* ---- the API and the messages ---- */

/** @brief Statistics programs ask here for cards and their numbers: not done,
 *         they get 0. */
void __cdecl ndis_call(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    c->eax &= 0xFFFF0000; c->edx &= 0xFFFF0000;
}
/** @brief Windows ends: the cards are stopped. */
static void ended(void)
{
    struct adapter *a, *next;
    for (a = adapters; a; a = next) {
        next = a->next;
        if (a->shutdown) { a->shutdown(a->shutctx); a->shutdown = 0; }
        if (!a->opens && a->mac->c.remove) a->mac->c.remove(a->ctx);
    }
}
void __cdecl ndis_control(struct vregs *r)
{
    vu32 msg = r->eax;
    r->eflags &= ~VF_CF;
    switch (msg) {
    case DEVICE_INIT:
        hw_init();
        log_line(0);
        if (!config_read()) r->eflags |= VF_CF;
        break;
    case INIT_COMPLETE: started = 1; break;
    case SYS_VM_TERMINATE: ending = 1; break;
    case SYS_CRITICAL_EXIT: ended(); break;
    }
}
