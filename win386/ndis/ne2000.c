/**
 * @file ne2000.c
 * @brief NE2000.386: w16's driver for NE2000 network cards and those that
 * work like one (the DP8390 and 16 KB of memory behind a port), for NDIS.386
 * (ARCHITECTURE.md 12.41).
 *
 * An interrupt only says no to more of them; what it was about is done by
 * NDIS's event. All of the card's memory goes through one port, a piece at a
 * time ("dma"): whoever wants to send meanwhile is put into a queue.
 */
#include "ndis.h"

/* NDIS's */
void __cdecl ndis_version(struct vregs *r);
void __cdecl nd_open_config(STATUS *st, void **cfg, struct where *w);
void __cdecl nd_read_config(STATUS *st, struct param **p, void *cfg, struct str *key, vu32 type);
void __cdecl nd_close_config(void *cfg);
STATUS __cdecl nd_alloc(void *va, vu32 n, vu32 flags, vu32 highest);
void __cdecl nd_free(void *va, vu32 n, vu32 flags);
void __cdecl nd_set_timer(struct timer *t, vu32 ms);
void __cdecl nd_cancel_timer(struct timer *t, vu8 *cancelled);
void __cdecl nd_stall(vu32 us);
void __cdecl nd_interrupt(STATUS *st, struct intr *i, void *adapter, void *isr, void *ctx, void *dpc, vu32 irq, vu32 level, vu32 shared, vu32 mode);
void __cdecl nd_no_interrupt(struct intr *i);
void __cdecl nd_wrapper(void **w, void *a, void *b, void *c);
void __cdecl nd_register_mac(STATUS *st, void **mac, void *w, void *ctx, struct mac_chars *c, vu32 len);
STATUS __cdecl nd_register_adapter(void **a, void *mac, void *ctx, struct where *w, struct str *name, void *info);
STATUS __cdecl nd_deregister_adapter(void *a);
void __cdecl nd_sent(void *bind, struct packet *p, STATUS st);
void __cdecl nd_receive(STATUS *st, void *bind, void *rx, void *head, vu32 nhead, void *look, vu32 nlook, vu32 all);
void __cdecl nd_received(void *bind);
void __cdecl nd_status(void *bind, STATUS what, void *buf, vu32 n);
void __cdecl nd_status_done(void *bind);
void __cdecl nd_network_address(STATUS *st, vu8 **addr, vu32 *n, void *cfg);
void __cdecl nd_log(void *a, vu32 code, vu32 n, vu32 v);
void __cdecl ins_w(vu32 port, void *to, vu32 words);
void __cdecl outs_w(vu32 port, const void *from, vu32 words);
int outp(int port, int v);
int inp(int port);
#pragma intrinsic(outp, inp)

#define ST_LENGTH       0xC0010014
#define ST_OID          0xC0010017
#define ST_UNSUPPORTED  0xC00000BB
#define ST_MULTIFULL    0xC0010009
#define ST_RESET_START  0x40010004
#define ST_RESET_END    0x40010005

/* the chip's registers: page 0 unless said */
#define CR      0
#define PSTART  1
#define PSTOP   2
#define BNRY    3
#define TSR     4                       /* read; written: where to send from */
#define TPSR    4
#define TBCR0   5
#define TBCR1   6
#define ISR     7
#define RSAR0   8
#define RSAR1   9
#define RBCR0   10
#define RBCR1   11
#define RCR     12
#define TCR     13                      /* read: frames not aligned */
#define DCR     14                      /* read: check sums that were wrong */
#define IMR     15                      /* read: frames missed */
#define P1_PAR  1                       /* page 1: its address, */
#define P1_CURR 7                       /* where the next frame comes, */
#define P1_MAR  8                       /* groups */
#define DATA    16
#define RESET   31
#define C_STOP  0x21
#define C_START 0x22
#define C_SEND  0x26
#define C_READ  0x0A
#define C_WRITE 0x12
#define C_PAGE1 0x40
#define I_RX    0x01
#define I_TX    0x02
#define I_RXE   0x04
#define I_TXE   0x08
#define I_OVER  0x10
#define I_CNT   0x20
#define I_DMA   0x40
#define I_RST   0x80
#define I_ALL   0x3F
/* its memory, in pages of 256 */
#define TX0     0x40                    /* two frames to send, 6 pages each */
#define TXPAGES 6
#define RX0     0x4C
#define RXEND   0x80
#define LOOK    238                     /* so much a protocol sees at once */
#define FRAME   1514
#define NSELF   8                       /* so many own frames may be on their way back */

/** a protocol on the card */
struct bind { struct bind *next; struct card *card; void *ctx; vu32 filter, look, got, ngroups; vu8 (*groups)[6]; };
struct card {
    struct card *next;
    void *ndis;                         /* NDIS's handle */
    vu32 port, irq;
    vu8 own[6], mac[6];                 /* burnt in, in use */
    struct intr intr;
    struct timer watch;
    struct bind *binds;
    vu32 maxgroups, filter;
    vu8 on, dma, busy, missed;          /* busy: frames are given to protocols; missed: an interrupt's second part meanwhile */
    /* sending */
    struct packet *first, *last;        /* wait: mac[0] the next, mac[1] its binding */
    struct { vu8 full; vu32 n; } tx[2];
    int sending, fill;                  /* the frame on the wire, -1: none; the next to be filled */
    vu32 since;                         /* the watch has seen it so often */
    /* own frames that protocols here want too, on their way back */
    struct timer back;
    vu32 backin, backout;
    struct { vu32 n; vu8 b[FRAME + 6]; } self[NSELF];
    /* the frame that is being given to protocols */
    vu32 rxat, rxn, rxhave;
    vu8 rx[FRAME + 6], out[FRAME + 6];
    vu32 st_sent, st_got, st_senderr, st_goterr, st_nobuf, st_align, st_one, st_more;
};
static struct card *cards;
static void *mac;
static const char descr[] = "NE2000 compatible";

void zero(void *d, vu32 n) { vu8 *a = d; while (n--) *a++ = 0; }
void copy(void *d, const void *s, vu32 n) { vu8 *a = d; const vu8 *b = s; while (n--) *a++ = *b++; }
static int same(const vu8 *a, const vu8 *b) { return *(vu32 *)a == *(vu32 *)b && *(vu16 *)(a + 4) == *(vu16 *)(b + 4); }
#define OUT(r, v) outp((int)(c->port + (r)), (int)(v))
#define IN(r) ((vu32)inp((int)(c->port + (r))) & 0xFF)

/* ---- the chip ---- */

/** @brief Its memory to ours or back; n is made even. */
static void move(struct card *c, vu32 at, void *p, vu32 n, int wr)
{
    vu32 i;
    n = n + 1 & ~1u;
    OUT(CR, C_START); OUT(ISR, I_DMA);
    OUT(RBCR0, n); OUT(RBCR1, n >> 8); OUT(RSAR0, at); OUT(RSAR1, at >> 8);
    OUT(CR, wr ? C_WRITE : C_READ);
    if (wr) outs_w(c->port + DATA, p, n / 2); else ins_w(c->port + DATA, p, n / 2);
    for (i = 0; i < 1000 && !(IN(ISR) & I_DMA); i++) ;
    OUT(ISR, I_DMA);
}
/** @brief From the ring of frames, which begins anew at its end. */
static void ring(struct card *c, vu32 at, vu8 *to, vu32 n)
{
    vu32 k;
    if (at >= RXEND * 256) at -= (RXEND - RX0) * 256;
    k = RXEND * 256 - at;
    if (n > k) { move(c, at, to, k, 0); to += k; n -= k; at = RX0 * 256; }
    move(c, at, to, n, 0);
}
/** @brief Reset. @return 0: there is no such card */
static int chip_reset(struct card *c)
{
    vu32 i;
    OUT(RESET, IN(RESET));
    for (i = 0; i < 20 && !(IN(ISR) & I_RST); i++) nd_stall(200);
    OUT(CR, C_STOP);
    nd_stall(100);
    if (i == 20 || (IN(CR) & 0x3F) != C_STOP) return 0;
    OUT(DCR, 0x49);                     /* words, FIFO of 8 bytes */
    OUT(RBCR0, 0); OUT(RBCR1, 0);
    OUT(RCR, 0x20); OUT(TCR, 2);        /* nothing in, nothing out yet */
    OUT(IMR, 0); OUT(ISR, 0xFF);
    return 1;
}
/** @brief Which frames the card takes: what any protocol wants. */
static void chip_filter(struct card *c)
{
    struct bind *b;
    vu8 hash[8];
    vu32 i, k, crc, f, rcr = 0;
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
    if (c->filter & 8) rcr |= 4;
    if (c->filter & 0x26) rcr |= 8;
    if (c->filter & 0x20) rcr |= 0x10;
    f = lock();                         /* (the interrupt must find page 0) */
    k = IN(CR) & 7;
    OUT(CR, k & ~4u | 0x20 | C_PAGE1);
    for (i = 0; i < 8; i++) OUT(P1_MAR + i, hash[i]);
    OUT(CR, k & ~4u | 0x20);
    OUT(RCR, c->filter ? rcr : 0x20);
    flags_back(f);
}
static void chip_start(struct card *c)
{
    vu32 i, f = lock();
    OUT(CR, C_STOP);
    OUT(PSTART, RX0); OUT(PSTOP, RXEND); OUT(BNRY, RX0);
    OUT(CR, C_STOP | C_PAGE1);
    for (i = 0; i < 6; i++) OUT(P1_PAR + i, c->mac[i]);
    OUT(P1_CURR, RX0 + 1);
    OUT(CR, C_STOP);
    OUT(ISR, 0xFF);
    OUT(CR, C_START); OUT(TCR, 0);
    c->tx[0].full = c->tx[1].full = 0; c->sending = -1; c->fill = 0; c->since = 0;
    c->on = 1;
    flags_back(f);
    chip_filter(c);
    OUT(IMR, I_ALL);
}
static void chip_stop(struct card *c)
{
    vu32 f = lock();
    c->on = 0;
    OUT(CR, C_STOP); OUT(IMR, 0); OUT(ISR, 0xFF);
    flags_back(f);
}

/* ---- sending ---- */

/** @brief The next filled frame onto the wire, if that is free. Interrupts off. */
static void launch(struct card *c)
{
    int i = c->fill;
    if (c->sending >= 0) return;
    if (!c->tx[i].full) i ^= 1;         /* (the older one first) */
    if (!c->tx[i].full) return;
    c->sending = i; c->since = 0;
    OUT(CR, C_START);
    OUT(TPSR, TX0 + i * TXPAGES); OUT(TBCR0, c->tx[i].n); OUT(TBCR1, c->tx[i].n >> 8);
    OUT(CR, C_SEND);
}
static int wants(struct card *c, struct bind *b, const vu8 *to);
static void __cdecl ne_dpc(struct card *c);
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
/** @brief A packet into the card's memory; that must be free for it. */
static void load(struct card *c, struct packet *p, int i)
{
    struct buffer *b;
    vu32 n = 0, k, f;
    for (b = p->head; b && n < FRAME; b = b->next) {
        k = b->len; if (k > FRAME - n) k = FRAME - n;
        copy(c->out + n, b->va, k); n += k;
    }
    come_back(c, n);
    while (n < 60) c->out[n++] = 0;
    move(c, (TX0 + (vu32)i * TXPAGES) * 256, c->out, n, 1);
    f = lock();
    c->tx[i].n = n; c->tx[i].full = 1; c->fill = i ^ 1;
    launch(c);
    flags_back(f);
}
/** @brief Is there room for a frame, and nobody else at the port? It is ours then. */
static int room(struct card *c)
{
    vu32 f = lock(), ok = c->on && !c->dma && !c->tx[c->fill].full;
    if (ok) c->dma = 1;
    flags_back(f);
    return (int)ok;
}
/** @brief What waits is sent as far as there is room. */
static void pump(struct card *c)
{
    struct packet *p;
    vu32 f;
    while (c->first && room(c)) {
        f = lock();
        if ((p = c->first) != 0 && !(c->first = (struct packet *)p->mac[0])) c->last = 0;
        flags_back(f);
        if (p) load(c, p, c->fill);
        c->dma = 0;
        if (p) nd_sent((void *)p->mac[1], p, ST_OK);
    }
}
static STATUS __cdecl ne_send(struct bind *b, struct packet *p)
{
    struct card *c = b->card;
    vu32 f;
    if (p->total > FRAME || p->total < 14) return ST_LENGTH;
    if (!c->first && room(c)) {         /* at once: the packet is its owner's again */
        load(c, p, c->fill);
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
/** @brief A frame is out, or could not be sent. */
static void frame_out(struct card *c)
{
    vu32 st = IN(TSR), f;
    if (st & 0x38) c->st_senderr++;     /* (16 collisions, no carrier, FIFO empty) */
    else {
        c->st_sent++;
        if (st & 4) { if ((IN(TBCR0) & 15) == 1) c->st_one++; else c->st_more++; }
    }
    f = lock();
    if (c->sending >= 0) c->tx[c->sending].full = 0;
    c->sending = -1;
    launch(c);
    flags_back(f);
}

/* ---- receiving ---- */

/** @brief So much of the frame is in our memory then. */
static void fetch(struct card *c, vu32 n)
{
    if (n > c->rxn) n = c->rxn;
    if (n <= c->rxhave) return;
    c->dma = 1;
    ring(c, c->rxat + c->rxhave, c->rx + c->rxhave, n - c->rxhave);
    c->rxhave = n + 1 & ~1u;            /* (it came in words) */
    c->dma = 0;
}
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
static STATUS __cdecl ne_transfer(struct bind *b, void *rx, vu32 off, vu32 n, struct packet *p, vu32 *got)
{
    struct card *c = b->card;
    struct buffer *q = p->head;
    vu32 at = 0, k, done = 0;
    (void)rx;
    off += 14;
    if (off > c->rxn) { *got = 0; return ST_FAILURE; }
    if (n > c->rxn - off) n = c->rxn - off;
    fetch(c, off + n);
    while (n && q) {
        if (at >= q->len) { at = 0; q = q->next; continue; }
        k = q->len - at; if (k > n) k = n;
        copy(q->va + at, c->rx + off, k);
        at += k; off += k; n -= k; done += k;
    }
    *got = done;
    return ST_OK;
}
/** @brief The frame in c->rx, or its beginning, to the protocols that want it. */
static void deliver(struct card *c)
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
/** @brief These were all for now. */
static void delivered(struct card *c)
{
    struct bind *b, *next;
    for (b = c->binds; b; b = next) { next = b->next; if (b->got) { b->got = 0; nd_received(b->ctx); } }
}
/** @brief Own frames come back. (busy is the caller's) */
static void own_in(struct card *c)
{
    if (c->backin == c->backout) return;
    while (c->on && c->backin != c->backout) {
        vu32 i = c->backout % NSELF;
        copy(c->rx, c->self[i].b, c->self[i].n);
        c->rxn = c->rxhave = c->self[i].n;
        c->backout++;
        deliver(c);
    }
    delivered(c);
}
static void __cdecl ne_back(void *none, struct card *c)
{
    (void)none;
    if (c->busy) return;                /* (whoever is busy does it) */
    c->busy = 1;
    own_in(c);
    c->busy = 0;
    if (c->missed) { c->missed = 0; ne_dpc(c); }
}
/** @brief All frames that came go to the protocols that want them. */
static void frames_in(struct card *c)
{
    vu8 h[4];
    vu32 page, curr, f, n;
    for (;;) {
        f = lock();
        OUT(CR, IN(CR) & 2 | 0x20 | (c->on ? 2 : 1) | C_PAGE1);
        curr = IN(P1_CURR);
        OUT(CR, 0x20 | (c->on ? 2 : 1));
        flags_back(f);
        page = IN(BNRY) + 1;
        if (page >= RXEND) page = RX0;
        if (page == curr || !c->on) break;
        c->dma = 1;
        ring(c, page * 256, h, 4);      /* its state, the next one's page, its length with 4 bytes of these */
        c->dma = 0;
        n = h[2] | (vu32)h[3] << 8;
        if (h[1] < RX0 || h[1] >= RXEND || n < 64 || n > FRAME + 4 + 4) {       /* out of step */
            c->st_goterr++;
            chip_stop(c); chip_start(c);
            break;
        }
        if (h[0] & 1) {
            c->rxat = page * 256 + 4; c->rxn = n - 4; c->rxhave = 0;
            if (c->rxn > FRAME) c->rxn = FRAME;
            fetch(c, 14 + LOOK);
            c->st_got++;
            deliver(c);
        } else c->st_goterr++;
        OUT(BNRY, h[1] == RX0 ? RXEND - 1 : h[1] - 1);
        if (c->first) pump(c);          /* (answers) */
    }
    delivered(c);
}
/** @brief The ring was full: stopped, emptied, started, as the chip's makers say. */
static void overrun(struct card *c)
{
    vu32 was = IN(CR) & 4, again;
    c->st_nobuf++;
    OUT(CR, C_STOP);
    nd_stall(1600);
    OUT(RBCR0, 0); OUT(RBCR1, 0);
    again = was && !(IN(ISR) & (I_TX | I_TXE));
    OUT(TCR, 2); OUT(CR, C_START);
    frames_in(c);
    OUT(ISR, I_OVER);
    OUT(TCR, 0);
    if (again) OUT(CR, C_SEND);
}

/* ---- interrupts and the watch ---- */

/** @brief At interrupt time. @return 1: it is ours; no more until ne_dpc() */
static vu32 __cdecl ne_isr(struct card *c)
{
    if (!c->on || !(IN(ISR) & I_ALL)) return 0;
    OUT(IMR, 0);
    return 1;
}
static void __cdecl ne_dpc(struct card *c)
{
    vu32 st, rounds = 0;
    if (c->busy) { c->missed = 1; return; }
    c->busy = 1;
    while (c->on && (st = IN(ISR) & I_ALL) != 0 && rounds++ < 50) {
        if (st & I_OVER) { overrun(c); continue; }
        if (st & (I_TX | I_TXE)) { OUT(ISR, I_TX | I_TXE); frame_out(c); }
        if (st & (I_RX | I_RXE)) { OUT(ISR, I_RX | I_RXE); frames_in(c); }
        if (st & I_CNT) { OUT(ISR, I_CNT); }
        if (st & (I_CNT | I_RXE)) { c->st_align += IN(TCR); c->st_goterr += IN(DCR); c->st_nobuf += IN(IMR); }
        if (c->first) pump(c);
        own_in(c);
    }
    own_in(c);
    c->busy = 0;
    if (c->on) OUT(IMR, I_ALL);
}
/** @brief Every second: is a frame stuck? */
static void __cdecl ne_watch(void *none, struct card *c)
{
    (void)none;
    if (c->on && !c->busy && !c->dma) {
        if (c->sending >= 0 && c->since++ >= 2) { c->st_senderr++; chip_stop(c); if (chip_reset(c)) chip_start(c); }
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
    case 0x00010107: v = 100000; break;                 /* 10 Mbit/s */
    case 0x00010108: v = 2 * TXPAGES * 256; break;
    case 0x00010109: v = (RXEND - RX0) * 256; break;
    case 0x0001010A: case 0x0001010B: v = 256; break;
    case 0x0001010D: p = descr; n = sizeof descr; break;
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
static STATUS __cdecl ne_statistics(struct card *c, struct request *q) { return query(c, 0, q); }
static STATUS __cdecl ne_request(struct bind *b, struct request *q)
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
        chip_filter(c);
        return ST_OK;
    }
    if (q->oid != 0x0001010E && q->oid != 0x0001010F && q->oid != 0x00010112) return ST_OID;
    if (q->len < 4) { q->needed = 4; q->done = 0; return ST_LENGTH; }
    v = *(vu32 *)q->buf;
    if (q->oid == 0x0001010E) {
        if (v & 0xF050) return ST_UNSUPPORTED;
        b->filter = v;
        chip_filter(c);
    } else if (q->oid == 0x0001010F) {
        if (v > LOOK) return ST_LENGTH;
        b->look = v;
    }
    q->done = 4;
    return ST_OK;
}

/* ---- protocols come and go ---- */

static STATUS __cdecl ne_open(STATUS *err, struct bind **bind, vu32 *medium, const vu32 *media, vu32 n, void *ctx, struct card *c, vu32 opts, void *info)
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
static STATUS __cdecl ne_close(struct bind *b)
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
    chip_filter(c);
    nd_free(b, sizeof *b + c->maxgroups * 6, 0);
    return ST_OK;
}
static STATUS __cdecl ne_reset(struct bind *b)
{
    struct card *c = b->card;
    struct bind *x;
    if (c->busy || c->dma) return ST_FAILURE;
    for (x = c->binds; x; x = x->next) { nd_status(x->ctx, ST_RESET_START, 0, 0); nd_status_done(x->ctx); }
    chip_stop(c);
    if (chip_reset(c)) chip_start(c);
    for (x = c->binds; x; x = x->next) { nd_status(x->ctx, ST_RESET_END, 0, 0); nd_status_done(x->ctx); }
    pump(c);
    return ST_OK;
}

/* ---- cards ---- */

/** @brief A number from the card's section of PROTOCOL.INI. */
static vu32 setting(void *cfg, const char *key, vu32 hex, vu32 def)
{
    struct str s;
    struct param *p = 0;
    STATUS st = 1;
    for (s.len = 0; key[s.len]; s.len++) ;
    s.max = ++s.len; s.p = (char *)key;
    nd_read_config(&st, &p, cfg, &s, hex);
    return st || !p ? def : p->u.n;
}
static STATUS __cdecl ne_add(void *ctx, struct where *w, struct str *name)
{
    static vu8 prom[32];
    struct card *c;
    void *cfg;
    vu8 *addr;
    vu32 i, n;
    STATUS st = 1;
    (void)ctx;
    if (nd_alloc(&c, sizeof *c, 0, 0xFFFFFFFF)) return ST_RESOURCES;
    zero(c, sizeof *c);
    nd_open_config(&st, &cfg, w);
    if (st) { nd_free(c, sizeof *c, 0); return st; }
    c->port = setting(cfg, "IOBASE", 1, 0x300);
    c->irq = setting(cfg, "INTERRUPT", 0, 3);
    c->maxgroups = setting(cfg, "MAXMULTICAST", 0, 16);
    if (c->maxgroups < 1 || c->maxgroups > 256) c->maxgroups = 16;
    if ((st = nd_register_adapter(&c->ndis, mac, c, w, name, 0)) != 0) { nd_close_config(cfg); nd_free(c, sizeof *c, 0); return st; }
    st = ST_FAILURE;
    if (c->port & 31 || c->port < 0x100 || !chip_reset(c)) { nd_log(c->ndis, 0xAA000004, 1, c->port); goto no; }
    OUT(CR, C_START);
    move(c, 0, prom, 32, 0);            /* its address, each byte twice */
    OUT(CR, C_STOP);
    for (i = 0; i < 6; i++) c->mac[i] = c->own[i] = prom[2 * i];
    if (!(*(vu32 *)c->own | *(vu16 *)(c->own + 4)) || c->own[0] & 1) { nd_log(c->ndis, 0xAA000004, 1, c->port); goto no; }
    n = 0; st = 1;
    nd_network_address(&st, &addr, &n, cfg);
    if (!st && n == 6 && !(addr[0] & 1)) copy(c->mac, addr, 6);
    nd_interrupt(&st, &c->intr, c->ndis, ne_isr, c, ne_dpc, c->irq, c->irq, 0, 1);
    if (st) { nd_log(c->ndis, 0xAA000005, 1, c->irq); goto no; }
    nd_close_config(cfg);
    c->next = cards; cards = c;
    c->back.fn = (PROC)ne_back; c->back.ctx = c;
    c->watch.handle = 0; c->watch.fn = (PROC)ne_watch; c->watch.ctx = c;
    chip_start(c);
    nd_set_timer(&c->watch, 1000);
    return ST_OK;
no: nd_close_config(cfg);
    nd_deregister_adapter(c->ndis);
    nd_free(c, sizeof *c, 0);
    return ST_FAILURE;
}
static void __cdecl ne_remove(struct card *c)
{
    struct card **p;
    vu8 x;
    chip_stop(c);
    nd_cancel_timer(&c->watch, &x); nd_cancel_timer(&c->back, &x);
    nd_no_interrupt(&c->intr);
    for (p = &cards; *p && *p != c; p = &(*p)->next) ;
    if (*p) *p = c->next;
    nd_deregister_adapter(c->ndis);
    nd_free(c, sizeof *c, 0);
}
static void __cdecl ne_unload(void *ctx) { (void)ctx; }

void __cdecl ne_control(struct vregs *r)
{
    static struct mac_chars c;
    static char name[] = "NE2000";      /* PROTOCOL.INI: [NE2000] Adapters= */
    struct vregs v;
    struct card *k;
    void *w;
    STATUS st = 1;
    vu32 msg = r->eax;
    r->eflags &= ~VF_CF;
    if (msg == SYSTEM_EXIT) for (k = cards; k; k = k->next) chip_stop(k);
    if (msg != DEVICE_INIT) return;
    zero(&v, sizeof v); v.eflags = VF_CF;
    ndis_version(&v);
    if (v.eflags & VF_CF || !v.eax) { r->eflags |= VF_CF; return; }
    c.major = 3;
    c.open = (SPROC)ne_open; c.close = (SPROC)ne_close; c.send = (SPROC)ne_send; c.transfer = (SPROC)ne_transfer; c.reset = (SPROC)ne_reset;
    c.request = (SPROC)ne_request; c.statistics = (SPROC)ne_statistics; c.unload = (PROC)ne_unload; c.add = (SPROC)ne_add; c.remove = (PROC)ne_remove;
    c.name.len = c.name.max = sizeof name; c.name.p = name;
    nd_wrapper(&w, 0, 0, 0);
    flags_back(lock() | VF_IF);         /* (waiting needs the clock) */
    nd_register_mac(&st, &mac, w, 0, &c, sizeof c);
    if (st || !cards) r->eflags |= VF_CF;
}
