/**
 * @file ne2000.c
 * @brief NE2000.386: the chip's part (card.h) of w16's driver for NE2000
 * network cards and those that work like one: the DP8390 and 16 KB of memory
 * behind a port (ARCHITECTURE.md 12.41).
 *
 * All of the card's memory goes through one port, a piece at a time ("dma"):
 * whoever wants to send meanwhile is put into the queue.
 */
#include "card.h"

void __cdecl ins_w(vu32 port, void *to, vu32 words);
void __cdecl outs_w(vu32 port, const void *from, vu32 words);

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

struct ne {
    struct card c;
    struct { vu8 full; vu32 n; } tx[2];
    int sending, fill;                  /* the frame on the wire, -1: none; the next to be filled */
    vu32 since;                         /* the watch has seen it so often */
    vu32 rxat;                          /* the frame, in the card's memory */
    vu8 buf[FRAME + 6];                 /* and in ours */
};
#define NE(c) ((struct ne *)(c))
const struct chip chip = { "NE2000", "NE2000 compatible", sizeof(struct ne), 0, 2 * TXPAGES * 256, (RXEND - RX0) * 256, 256, 256 };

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
int chip_reset(struct card *c)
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
void chip_filter(struct card *c, const vu8 *hash)
{
    vu32 i, k, f, rcr = 0;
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
void chip_start(struct card *c)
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
    NE(c)->tx[0].full = NE(c)->tx[1].full = 0; NE(c)->sending = -1; NE(c)->fill = 0; NE(c)->since = 0;
    c->on = 1;
    flags_back(f);
    OUT(IMR, I_ALL);
}
void chip_stop(struct card *c)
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
    int i = NE(c)->fill;
    if (NE(c)->sending >= 0) return;
    if (!NE(c)->tx[i].full) i ^= 1;         /* (the older one first) */
    if (!NE(c)->tx[i].full) return;
    NE(c)->sending = i; NE(c)->since = 0;
    OUT(CR, C_START);
    OUT(TPSR, TX0 + i * TXPAGES); OUT(TBCR0, NE(c)->tx[i].n); OUT(TBCR1, NE(c)->tx[i].n >> 8);
    OUT(CR, C_SEND);
}
int chip_room(struct card *c) { return !NE(c)->tx[NE(c)->fill].full; }
void chip_send(struct card *c, vu32 n)
{
    int i = NE(c)->fill;
    vu32 f;
    move(c, (TX0 + (vu32)i * TXPAGES) * 256, c->out, n, 1);
    f = lock();
    NE(c)->tx[i].n = n; NE(c)->tx[i].full = 1; NE(c)->fill = i ^ 1;
    launch(c);
    flags_back(f);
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
    if (NE(c)->sending >= 0) NE(c)->tx[NE(c)->sending].full = 0;
    NE(c)->sending = -1;
    launch(c);
    flags_back(f);
}

/* ---- receiving ---- */

void chip_fetch(struct card *c, vu32 n)
{
    if (n > c->rxn) n = c->rxn;
    if (n <= c->rxhave) return;
    c->dma = 1;
    ring(c, NE(c)->rxat + c->rxhave, c->rx + c->rxhave, n - c->rxhave);
    c->rxhave = n + 1 & ~1u;            /* (it came in words) */
    c->dma = 0;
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
            chip_stop(c); chip_start(c); card_filter(c);
            break;
        }
        if (h[0] & 1) {
            NE(c)->rxat = page * 256 + 4; c->rxn = n - 4; c->rxhave = 0;
            if (c->rxn > FRAME) c->rxn = FRAME;
            c->rx = NE(c)->buf;
            chip_fetch(c, 14 + LOOK);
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

/* ---- interrupts ---- */

int chip_isr(struct card *c)
{
    if (!(IN(ISR) & I_ALL)) return 0;
    OUT(IMR, 0);
    return 1;
}
void chip_ready(struct card *c) { OUT(IMR, I_ALL); }
void chip_work(struct card *c)
{
    vu32 st, rounds = 0;
    while (c->on && (st = IN(ISR) & I_ALL) != 0 && rounds++ < 50) {
        if (st & I_OVER) { overrun(c); continue; }
        if (st & (I_TX | I_TXE)) { OUT(ISR, I_TX | I_TXE); frame_out(c); }
        if (st & (I_RX | I_RXE)) { OUT(ISR, I_RX | I_RXE); frames_in(c); }
        if (st & I_CNT) { OUT(ISR, I_CNT); }
        if (st & (I_CNT | I_RXE)) { c->st_align += IN(TCR); c->st_goterr += IN(DCR); c->st_nobuf += IN(IMR); }
        if (c->first) pump(c);
        own_in(c);
    }
}
int chip_stuck(struct card *c) { return NE(c)->sending >= 0 && NE(c)->since++ >= 2; }
vu32 chip_speed(struct card *c) { (void)c; return 100000; }

vu32 chip_find(struct card *c, void *cfg, vu32 *info)
{
    static vu8 prom[32];
    vu32 i;
    *info = c->port = setting(cfg, "IOBASE", 1, 0x300);
    c->irq = setting(cfg, "INTERRUPT", 0, 3);
    if (c->port & 31 || c->port < 0x100 || !chip_reset(c)) return LOG_NOCARD;
    OUT(CR, C_START);
    move(c, 0, prom, 32, 0);            /* its address, each byte twice */
    OUT(CR, C_STOP);
    for (i = 0; i < 6; i++) c->own[i] = prom[2 * i];
    return 0;
}
void chip_drop(struct card *c) { (void)c; }
