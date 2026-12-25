/**
 * @file card.c
 * @brief The part of w16's network card drivers that is the same for all of
 * them (card.h; ARCHITECTURE.md 12.41): what NDIS.386 calls.
 *
 * An interrupt only says no to more of them; what it was about is done by
 * NDIS's event. A frame is sent at once if the card has room, else it waits
 * in a queue.
 */
#include "card.h"

#define ST_LENGTH       0xC0010014
#define ST_OID          0xC0010017
#define ST_UNSUPPORTED  0xC00000BB
#define ST_MULTIFULL    0xC0010009
#define ST_RESET_START  0x40010004
#define ST_RESET_END    0x40010005

struct card *cards;
static void *mac;

void zero(void *d, vu32 n) { vu8 *a = d; while (n--) *a++ = 0; }
void copy(void *d, const void *s, vu32 n) { vu8 *a = d; const vu8 *b = s; while (n--) *a++ = *b++; }
static int same(const vu8 *a, const vu8 *b) { return *(vu32 *)a == *(vu32 *)b && *(vu16 *)(a + 4) == *(vu16 *)(b + 4); }

void card_filter(struct card *c)
{
    struct bind *b;
    vu8 hash[8];
    vu32 i, k, crc;
    c->filter = 0;
    zero(hash, sizeof hash);
    for (b = c->binds; b; b = b->next) {
        c->filter |= b->filter;
        if (b->filter & 2) for (i = 0; i < b->ngroups; i++) {
            for (crc = 0xFFFFFFFF, k = 0; k < 48; k++) {
                vu32 bit = crc >> 31 ^ b->groups[i][k / 8] >> k % 8 & 1;
                crc = crc << 1 ^ (bit ? 0x04C11DB7 : 0);
            }
            hash[crc >> 29] |= (vu8)(1 << (crc >> 26 & 7));
        }
    }
    if (c->filter & 0x24) for (i = 0; i < 8; i++) hash[i] = 0xFF;       /* all groups */
    chip_filter(c, hash);
}

/* ---- sending ---- */

static int wants(struct card *c, struct bind *b, const vu8 *to);
static void __cdecl card_dpc(struct card *c);
/** @brief A frame sent to all, to a group or to ourselves: the card does not
 *         hear it, so it is given to the protocols here by an event. */
static void come_back(struct card *c, vu32 n)
{
    struct bind *b;
    vu32 f;
    for (b = c->binds; b && !wants(c, b, c->out); b = b->next) ;
    if (!b) return;
    if (c->backin - c->backout >= NSELF) { c->st_nobuf++; return; }
    copy(c->self[c->backin % NSELF].b, c->out, n);
    c->self[c->backin % NSELF].n = n;
    f = lock(); c->backin++; flags_back(f);
    if (!c->back.handle) nd_set_timer(&c->back, 0);
}
/** @brief A packet goes out; the card must have room for it. */
static void load(struct card *c, struct packet *p)
{
    struct buffer *b;
    vu32 n = 0, k;
    for (b = p->head; b && n < FRAME; b = b->next) {
        k = b->len; if (k > FRAME - n) k = FRAME - n;
        copy(c->out + n, b->va, k); n += k;
    }
    come_back(c, n);
    while (n < 60) c->out[n++] = 0;
    chip_send(c, n);
}
/** @brief Is there room for a frame, and nobody else at it? It is ours then. */
static int room(struct card *c)
{
    vu32 f = lock(), ok = c->on && !c->dma && chip_room(c);
    if (ok) c->dma = 1;
    flags_back(f);
    return (int)ok;
}
void pump(struct card *c)
{
    struct packet *p;
    vu32 f;
    while (c->first && room(c)) {
        f = lock();
        if ((p = c->first) != 0 && !(c->first = (struct packet *)p->mac[0])) c->last = 0;
        flags_back(f);
        if (p) load(c, p);
        c->dma = 0;
        if (p) nd_sent((void *)p->mac[1], p, ST_OK);
    }
}
static STATUS __cdecl card_send(struct bind *b, struct packet *p)
{
    struct card *c = b->card;
    vu32 f;
    if (p->total > FRAME || p->total < 14) return ST_LENGTH;
    if (!c->first && room(c)) {         /* at once: the packet is its owner's again */
        load(c, p);
        c->dma = 0;
        if (c->first) pump(c);
        return ST_OK;
    }
    f = lock();
    p->mac[0] = 0; p->mac[1] = (vu32)b->ctx;
    if (c->last) c->last->mac[0] = (vu32)p; else c->first = p;
    c->last = p;
    flags_back(f);
    return ST_PENDING;
}
/* ---- receiving ---- */

static int wants(struct card *c, struct bind *b, const vu8 *to)
{
    vu32 i;
    if (b->filter & 0x20) return 1;
    if (!(to[0] & 1)) return b->filter & 1 && same(to, c->mac);
    if (*(vu32 *)to == 0xFFFFFFFF && *(vu16 *)(to + 4) == 0xFFFF) return (b->filter & 8) != 0;
    if (b->filter & 4) return 1;
    if (b->filter & 2) for (i = 0; i < b->ngroups; i++) if (same(to, b->groups[i])) return 1;
    return 0;
}
static STATUS __cdecl card_transfer(struct bind *b, void *rx, vu32 off, vu32 n, struct packet *p, vu32 *got)
{
    struct card *c = b->card;
    struct buffer *q = p->head;
    vu32 at = 0, k, done = 0;
    (void)rx;
    off += 14;
    if (off > c->rxn) { *got = 0; return ST_FAILURE; }
    if (n > c->rxn - off) n = c->rxn - off;
    if (off + n > c->rxhave) chip_fetch(c, off + n);
    while (n && q) {
        if (at >= q->len) { at = 0; q = q->next; continue; }
        k = q->len - at; if (k > n) k = n;
        copy(q->va + at, c->rx + off, k);
        at += k; off += k; n -= k; done += k;
    }
    *got = done;
    return ST_OK;
}
void deliver(struct card *c)
{
    struct bind *b, *next;
    vu32 look = c->rxn - 14;
    STATUS st;
    if (look > LOOK) look = LOOK;
    for (b = c->binds; b; b = next) {
        next = b->next;
        if (!wants(c, b, c->rx)) continue;
        nd_receive(&st, b->ctx, c, c->rx, 14, c->rx + 14, look, c->rxn - 14);
        b->got = 1;
    }
}
void delivered(struct card *c)
{
    struct bind *b, *next;
    for (b = c->binds; b; b = next) { next = b->next; if (b->got) { b->got = 0; nd_received(b->ctx); } }
}
void own_in(struct card *c)
{
    if (c->backin == c->backout) return;
    while (c->on && c->backin != c->backout) {
        vu32 i = c->backout % NSELF;
        c->rx = c->self[i].b;
        c->rxn = c->rxhave = c->self[i].n;
        deliver(c);
        c->backout++;
    }
    delivered(c);
}
static void __cdecl card_back(void *none, struct card *c)
{
    (void)none;
    if (c->busy) return;                /* (whoever is busy does it) */
    c->busy = 1;
    own_in(c);
    c->busy = 0;
    if (c->missed) { c->missed = 0; card_dpc(c); }
}
/* ---- interrupts and the watch ---- */

static vu32 __cdecl card_isr(struct card *c) { return c->on && chip_isr(c); }
static void __cdecl card_dpc(struct card *c)
{
    if (c->busy) { c->missed = 1; return; }
    c->busy = 1;
    chip_work(c);
    own_in(c);
    c->busy = 0;
    if (c->on) chip_ready(c);
}
/** @brief Every second: is a frame stuck? */
static void __cdecl card_watch(void *none, struct card *c)
{
    (void)none;
    if (c->on && !c->busy && !c->dma) {
        if (chip_stuck(c)) { c->st_senderr++; chip_stop(c); if (chip_reset(c)) { chip_start(c); card_filter(c); } }
        if (c->first) pump(c);
    }
    nd_set_timer(&c->watch, 1000);
}

/* ---- questions and settings ---- */

static const vu32 oids[] = { 0x00010101, 0x00010102, 0x00010103, 0x00010104, 0x00010105, 0x00010106, 0x00010107, 0x00010108, 0x00010109, 0x0001010A,
    0x0001010B, 0x0001010D, 0x0001010E, 0x0001010F, 0x00010110, 0x00010111, 0x00010112, 0x00010113, 0x01010101, 0x01010102, 0x01010103, 0x01010104,
    0x00020101, 0x00020102, 0x00020103, 0x00020104, 0x00020105, 0x01020101, 0x01020102, 0x01020103 };
#define NOIDS 22                        /* a protocol's; the others are the card's */
static STATUS query(struct card *c, struct bind *b, struct request *q)
{
    const void *p;
    vu32 v = 0, n = 4;
    p = &v;
    switch (q->oid) {
    case 0x00010101: p = oids; n = b ? NOIDS * 4 : sizeof oids; break;
    case 0x00010102: v = c->on ? 0 : 2; break;
    case 0x00010103: case 0x00010104: break;            /* Ethernet */
    case 0x00010105: v = LOOK; break;
    case 0x00010106: v = 1500; break;
    case 0x00010107: v = chip_speed(c); break;
    case 0x00010108: v = chip.txspace; break;
    case 0x00010109: v = chip.rxspace; break;
    case 0x0001010A: v = chip.txblock; break;
    case 0x0001010B: v = chip.rxblock; break;
    case 0x0001010D: p = chip.descr; for (n = 1; chip.descr[n - 1]; n++) ; break;
    case 0x0001010E: v = b ? b->filter : c->filter; break;
    case 0x0001010F: v = b ? b->look : LOOK; break;
    case 0x00010110: v = 0x300; n = 2; break;
    case 0x00010111: v = FRAME; break;
    case 0x00010113: v = 0x0F; break;                   /* the first bytes may be copied; one frame at a time; whole at once; own frames do not come back */
    case 0x01010101: p = c->own; n = 6; break;
    case 0x01010102: p = c->mac; n = 6; break;
    case 0x01010103: if (!b) return ST_UNSUPPORTED; p = b->groups; n = b->ngroups * 6; break;
    case 0x01010104: v = c->maxgroups; break;
    case 0x00020101: v = c->st_sent; break;
    case 0x00020102: v = c->st_got; break;
    case 0x00020103: v = c->st_senderr; break;
    case 0x00020104: v = c->st_goterr; break;
    case 0x00020105: v = c->st_nobuf; break;
    case 0x01020101: v = c->st_align; break;
    case 0x01020102: v = c->st_one; break;
    case 0x01020103: v = c->st_more; break;
    default: return ST_UNSUPPORTED;
    }
    if (q->len < n) { q->needed = n; q->done = 0; return ST_LENGTH; }
    copy(q->buf, p, n);
    q->done = n; q->needed = 0;
    return ST_OK;
}
static STATUS __cdecl card_statistics(struct card *c, struct request *q) { return query(c, 0, q); }
static STATUS __cdecl card_request(struct bind *b, struct request *q)
{
    struct card *c = b->card;
    vu32 v = 0;
    if (q->type == 0) return query(c, b, q);
    if (q->type != 1) return ST_UNSUPPORTED;
    if (q->oid == 0x01010103) {         /* groups */
        if (q->len % 6) { q->done = q->needed = 0; return ST_LENGTH; }
        if (q->len / 6 > c->maxgroups) return ST_MULTIFULL;
        copy(b->groups, q->buf, q->len);
        b->ngroups = q->len / 6;
        q->done = q->len;
        card_filter(c);
        return ST_OK;
    }
    if (q->oid != 0x0001010E && q->oid != 0x0001010F && q->oid != 0x00010112) return ST_OID;
    if (q->len < 4) { q->needed = 4; q->done = 0; return ST_LENGTH; }
    v = *(vu32 *)q->buf;
    if (q->oid == 0x0001010E) {
        if (v & 0xF050) return ST_UNSUPPORTED;
        b->filter = v;
        card_filter(c);
    } else if (q->oid == 0x0001010F) {
        if (v > LOOK) return ST_LENGTH;
        b->look = v;
    }
    q->done = 4;
    return ST_OK;
}

/* ---- protocols come and go ---- */

static STATUS __cdecl card_open(STATUS *err, struct bind **bind, vu32 *medium, const vu32 *media, vu32 n, void *ctx, struct card *c, vu32 opts, void *info)
{
    struct bind *b;
    vu32 i, f;
    (void)opts; (void)info;
    *err = 0;
    for (i = 0; i < n && media[i]; i++) ;       /* (Ethernet is 0) */
    if (i == n) return 0xC0010019;              /* the kind is not ours */
    if (nd_alloc(&b, sizeof *b + c->maxgroups * 6, 0, 0xFFFFFFFF)) return ST_RESOURCES;
    zero(b, sizeof *b + c->maxgroups * 6);
    *medium = i;
    b->card = c; b->ctx = ctx; b->look = LOOK; b->groups = (vu8 (*)[6])(b + 1);
    *bind = b;
    f = lock(); b->next = c->binds; c->binds = b; flags_back(f);
    return ST_OK;
}
static STATUS __cdecl card_close(struct bind *b)
{
    struct card *c = b->card;
    struct bind **p;
    struct packet *q, *before = 0, *next;
    vu32 f = lock();
    for (p = &c->binds; *p && *p != b; p = &(*p)->next) ;
    if (*p) *p = b->next;
    flags_back(f);
    /* what it wanted to send yet is given back */
    for (q = c->first; q; q = next) {
        next = (struct packet *)q->mac[0];
        if (q->mac[1] != (vu32)b->ctx) { before = q; continue; }
        f = lock();
        if (before) before->mac[0] = (vu32)next; else c->first = next;
        if (!next) c->last = before;
        flags_back(f);
        nd_sent(b->ctx, q, ST_FAILURE);
    }
    card_filter(c);
    nd_free(b, sizeof *b + c->maxgroups * 6, 0);
    return ST_OK;
}
static STATUS __cdecl card_reset(struct bind *b)
{
    struct card *c = b->card;
    struct bind *x;
    if (c->busy || c->dma) return ST_FAILURE;
    for (x = c->binds; x; x = x->next) { nd_status(x->ctx, ST_RESET_START, 0, 0); nd_status_done(x->ctx); }
    chip_stop(c);
    if (chip_reset(c)) { chip_start(c); card_filter(c); }
    for (x = c->binds; x; x = x->next) { nd_status(x->ctx, ST_RESET_END, 0, 0); nd_status_done(x->ctx); }
    pump(c);
    return ST_OK;
}

/* ---- cards ---- */

vu32 setting(void *cfg, const char *key, vu32 hex, vu32 def)
{
    struct str s;
    struct param *p = 0;
    STATUS st = 1;
    for (s.len = 0; key[s.len]; s.len++) ;
    s.max = ++s.len; s.p = (char *)key;
    nd_read_config(&st, &p, cfg, &s, hex);
    return st || !p ? def : p->u.n;
}
static STATUS __cdecl card_add(void *ctx, struct where *w, struct str *name)
{
    struct card *c;
    void *cfg;
    vu8 *addr;
    vu32 n, why, info = 0;
    STATUS st = 1;
    (void)ctx;
    if (nd_alloc(&c, chip.size, 0, 0xFFFFFFFF)) return ST_RESOURCES;
    zero(c, chip.size);
    nd_open_config(&st, &cfg, w);
    if (st) { nd_free(c, chip.size, 0); return st; }
    c->maxgroups = setting(cfg, "MAXMULTICAST", 0, 16);
    if (c->maxgroups < 1 || c->maxgroups > 256) c->maxgroups = 16;
    if ((st = nd_register_adapter(&c->ndis, mac, c, w, name, 0)) != 0) { nd_close_config(cfg); nd_free(c, chip.size, 0); return st; }
    if ((why = chip_find(c, cfg, &info)) != 0) { nd_log(c->ndis, why, 1, info); goto no; }
    if (!(*(vu32 *)c->own | *(vu16 *)(c->own + 4)) || c->own[0] & 1) { nd_log(c->ndis, LOG_NOCARD, 1, c->port); goto drop; }
    copy(c->mac, c->own, 6);
    n = 0; st = 1;
    nd_network_address(&st, &addr, &n, cfg);
    if (!st && n == 6 && !(addr[0] & 1)) copy(c->mac, addr, 6);
    nd_interrupt(&st, &c->intr, c->ndis, card_isr, c, card_dpc, c->irq, c->irq, chip.shared, !chip.shared);
    if (st) { nd_log(c->ndis, LOG_INTERRUPT, 1, c->irq); goto drop; }
    nd_close_config(cfg);
    c->next = cards; cards = c;
    c->back.fn = (PROC)card_back; c->back.ctx = c;
    c->watch.handle = 0; c->watch.fn = (PROC)card_watch; c->watch.ctx = c;
    chip_start(c);
    card_filter(c);
    nd_set_timer(&c->watch, 1000);
    return ST_OK;
drop: chip_drop(c);
no: nd_close_config(cfg);
    nd_deregister_adapter(c->ndis);
    nd_free(c, chip.size, 0);
    return ST_FAILURE;
}
static void __cdecl card_remove(struct card *c)
{
    struct card **p;
    vu8 x;
    chip_stop(c);
    nd_cancel_timer(&c->watch, &x); nd_cancel_timer(&c->back, &x);
    nd_no_interrupt(&c->intr);
    chip_drop(c);
    for (p = &cards; *p && *p != c; p = &(*p)->next) ;
    if (*p) *p = c->next;
    nd_deregister_adapter(c->ndis);
    nd_free(c, chip.size, 0);
}
static void __cdecl card_unload(void *ctx) { (void)ctx; }

void __cdecl card_control(struct vregs *r)
{
    static struct mac_chars c;
    struct vregs v;
    struct card *k;
    void *w;
    STATUS st = 1;
    vu32 msg = r->eax;
    r->eflags &= ~VF_CF;
    if (msg == SYSTEM_EXIT || msg == SYS_CRITICAL_EXIT) for (k = cards; k; k = k->next) if (k->on) chip_stop(k);
    if (msg != DEVICE_INIT) return;
    zero(&v, sizeof v); v.eflags = VF_CF;
    ndis_version(&v);
    if (v.eflags & VF_CF || !v.eax) { r->eflags |= VF_CF; return; }
    c.major = 3;
    c.open = (SPROC)card_open; c.close = (SPROC)card_close; c.send = (SPROC)card_send; c.transfer = (SPROC)card_transfer; c.reset = (SPROC)card_reset;
    c.request = (SPROC)card_request; c.statistics = (SPROC)card_statistics; c.unload = (PROC)card_unload; c.add = (SPROC)card_add; c.remove = (PROC)card_remove;
    for (c.name.len = 1; chip.name[c.name.len - 1]; c.name.len++) ;
    c.name.max = c.name.len; c.name.p = chip.name;
    nd_wrapper(&w, 0, 0, 0);
    flags_back(lock() | VF_IF);         /* (waiting needs the clock) */
    nd_register_mac(&st, &mac, w, 0, &c, sizeof c);
    if (st || !cards) r->eflags |= VF_CF;
}
