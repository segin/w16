/**
 * @file rtl8139.c
 * @brief RTL8139.386: the chip's part (card.h) of w16's driver for PCI
 * network cards with Realtek's RTL8139, 10 and 100 Mbit/s (ARCHITECTURE.md
 * 12.49).
 *
 * The card reads and writes the machine's memory itself: one ring of 32 KB
 * for what comes, a frame that reaches its end written on past it (so each
 * is in one piece and given to protocols where it is), and four places for
 * frames to be sent, used in turn.
 */
#include "card.h"

void __cdecl nd_alloc_shared(void *a, vu32 n, vu32 cached, void **va, vu32 *phys);
void __cdecl nd_free_shared(void *a, vu32 n, vu32 cached, void *va, vu32 phys);

/* the chip's registers */
#define IDR     0x00                    /* its address, 6 bytes */
#define MAR     0x08                    /* groups, 8 bytes */
#define TSD     0x10                    /* four times: a frame's length and state */
#define TSAD    0x20                    /* four times: where it is */
#define RBSTART 0x30
#define CR      0x37
#define CAPR    0x38                    /* read up to here, less 16 */
#define IMR     0x3C
#define ISR     0x3E
#define TCR     0x40
#define RCR     0x44
#define MPC     0x4C                    /* frames missed */
#define CR9346  0x50                    /* C0h: the CONFIG registers and IDR can be written */
#define CONFIG1 0x52
#define MSR     0x58
#define HLTCLK  0x5B
#define MULINT  0x5C
#define C_EMPTY 0x01                    /* CR: nothing came */
#define C_TE    0x04
#define C_RE    0x08
#define C_RST   0x10
#define I_ROK   0x0001
#define I_RER   0x0002
#define I_TOK   0x0004
#define I_TER   0x0008
#define I_OVER  0x0010                  /* the ring is full */
#define I_PUN   0x0020                  /* the cable came or went (or the ring was read wrongly) */
#define I_FOVER 0x0040                  /* its own FIFO is */
#define I_SERR  0x8000
#define I_ALL   (I_ROK | I_RER | I_TOK | I_TER | I_OVER | I_PUN | I_FOVER | I_SERR)
#define T_UNDER 0x00004000
#define T_OK    0x00008000
#define T_ABORT 0x40000000
#define TCR_SET 0x03000600              /* the usual gap between frames, 1 KB at a time */
#define RCR_SET 0x0000F68E              /* own, groups, all; begins when a frame is whole, 32 KB, 1 KB at a time, past the end */
/* our memory for it */
#define RING    0x8000
#define RINGALL 0x8800                  /* 16 bytes and a frame more */
#define TXSIZE  0x600
#define NTX     4
#define MEMALL  (RINGALL + NTX * TXSIZE)

struct rtl {
    struct card c;
    struct pci pci;
    vu8 *mem;                           /* the ring, the frames to be sent */
    vu32 phys;
    vu32 at;                            /* the next frame in the ring */
    vu32 in, out;                       /* frames given to it, frames it is done with: ever growing */
    vu32 since;                         /* the watch has seen the oldest so often */
    vu32 all;                           /* 1: every frame there is */
    vu32 starts;                        /* so often it was started: the ring is another then */
    vu32 early;                         /* sending begins with so many 32 bytes in its FIFO */
};
#define RTL(c) ((struct rtl *)(c))
const struct chip chip = { "RTL8139", "RTL8139 compatible", sizeof(struct rtl), 1, NTX * TXSIZE, RING, TXSIZE, 4 };

#define OUT(r, v) outp((int)(c->port + (r)), (int)(v))
#define OUTW(r, v) outpw((int)(c->port + (r)), (unsigned)(v))
#define OUTD(r, v) outpd((int)(c->port + (r)), (v))
#define IN(r) ((vu32)inp((int)(c->port + (r))) & 0xFF)
#define INW(r) ((vu32)inpw((int)(c->port + (r))) & 0xFFFF)
#define IND(r) inpd((int)(c->port + (r)))

/* vendor | device << 16: Realtek's own and cards under other names */
static const vu32 ids[] = { 0x813910EC, 0x813810EC, 0x12111113, 0x13001186, 0x13401186, 0x13601500, 0x13604033, 0xAB0613D1, 0xA1171259, 0xA11E1259, 0 };

/* ---- the chip ---- */

int chip_reset(struct card *c)
{
    vu32 i;
    OUTW(IMR, 0);
    OUT(CR, C_RST);
    for (i = 0; i < 100 && IN(CR) & C_RST; i++) nd_stall(100);
    if (i == 100) return 0;
    OUTW(IMR, 0); OUTW(ISR, 0xFFFF);
    return 1;
}
/** @brief RCR stays what it is, but for "all frames": writing it can set the
 *         ring back to its beginning (QEMU's does). What nobody asked for is
 *         left out by card.c. */
void chip_filter(struct card *c, const vu8 *hash)
{
    struct rtl *r = RTL(c);
    vu32 all = c->filter >> 5 & 1, f, i;
    if (all != r->all) {
        for (i = 0; i < 50 && r->in != r->out && !(IND(TSD + 4 * ((r->in - 1) % NTX)) & (T_OK | T_UNDER | T_ABORT)); i++) nd_stall(100);
        r->all = all;
        chip_stop(c); chip_start(c);
    }
    f = lock();
    OUTD(MAR, *(const vu32 *)hash); OUTD(MAR + 4, *(const vu32 *)(hash + 4));
    flags_back(f);
}
void chip_start(struct card *c)
{
    struct rtl *r = RTL(c);
    vu32 i, f = lock();
    OUT(CR9346, 0xC0);                  /* (its address: 4 bytes at a time) */
    OUTD(IDR, *(vu32 *)c->mac); OUTD(IDR + 4, *(vu16 *)(c->mac + 4));
    OUT(CR9346, 0);
    OUTD(RBSTART, r->phys);
    for (i = 0; i < NTX; i++) OUTD(TSAD + 4 * i, r->phys + RINGALL + i * TXSIZE);
    r->at = r->in = r->out = r->since = 0;
    r->starts++;
    OUT(CR, C_TE | C_RE);               /* (TCR and RCR keep only what is written after this) */
    OUTD(TCR, TCR_SET); OUTD(RCR, RCR_SET | r->all);
    OUTD(MPC, 0); OUTW(MULINT, 0);
    OUTW(CAPR, 0xFFF0);
    OUTW(ISR, 0xFFFF);
    c->on = 1;
    OUTW(IMR, I_ALL);
    flags_back(f);
}
void chip_stop(struct card *c)
{
    vu32 f = lock();
    c->on = 0;
    OUTW(IMR, 0);
    OUT(CR, 0);
    OUTW(ISR, 0xFFFF);
    flags_back(f);
    chip_reset(c);                      /* (nothing goes into memory any more) */
}

/* ---- sending ---- */

int chip_room(struct card *c) { return RTL(c)->in - RTL(c)->out < NTX; }
void chip_send(struct card *c, vu32 n)
{
    struct rtl *r = RTL(c);
    vu32 i = r->in % NTX, f;
    copy(r->mem + RINGALL + i * TXSIZE, c->out, n);
    f = lock();
    if (r->in == r->out) r->since = 0;
    r->in++;
    OUTD(TSD + 4 * i, r->early << 16 | n);
    flags_back(f);
}
/** @brief Frames that are out, or could not be sent, in the order they were given. */
static void frames_out(struct card *c)
{
    struct rtl *r = RTL(c);
    vu32 st, k;
    while (r->out != r->in) {
        st = IND(TSD + 4 * (r->out % NTX));
        if (!(st & (T_OK | T_UNDER | T_ABORT))) break;
        if (st & T_ABORT) {             /* 16 collisions */
            c->st_senderr++;
            OUTD(TCR, TCR_SET | 1);     /* on with the next */
        } else {
            if (st & T_UNDER && r->early < 0x30) r->early += 8;         /* memory was too slow */
            if (st & T_OK) {
                c->st_sent++;
                k = st >> 24 & 15;
                if (k == 1) c->st_one++; else if (k) c->st_more++;
            } else c->st_senderr++;
        }
        r->since = 0;
        r->out++;
    }
}

/* ---- receiving ---- */

/** @brief Never needed: a frame is all there. */
void chip_fetch(struct card *c, vu32 n) { (void)c; (void)n; }
/** @brief All frames that came go to the protocols that want them. */
static void frames_in(struct card *c)
{
    struct rtl *r = RTL(c);
    vu32 h, n, starts = r->starts;
    while (c->on && !(IN(CR) & C_EMPTY)) {
        h = *(volatile vu32 *)(r->mem + r->at);         /* its state; its length with 4 bytes check sum */
        n = h >> 16;
        if (n == 0xFFF0) break;         /* (still on its way in) */
        if (!(h & 1) || n < 64 || n > FRAME + 4 + 4) {  /* a bad one, or out of step: anew */
            c->st_goterr++;
            if (h & 2) c->st_align++;
            chip_stop(c); chip_start(c); card_filter(c);
            break;
        }
        c->rx = r->mem + r->at + 4;
        c->rxn = n - 4; if (c->rxn > FRAME) c->rxn = FRAME;
        c->rxhave = c->rxn;
        c->st_got++;
        deliver(c);
        if (!c->on || r->starts != starts) break;
        r->at = (r->at + n + 4 + 3 & ~3u) % RING;
        OUTW(CAPR, r->at - 16);
        if (c->first) pump(c);          /* (answers) */
    }
    delivered(c);
}

/* ---- interrupts ---- */

int chip_isr(struct card *c)
{
    vu32 st = INW(ISR);
    if (!(st & I_ALL) || st == 0xFFFF) return 0;        /* (FFFFh: the card is gone) */
    OUTW(IMR, 0);
    return 1;
}
void chip_ready(struct card *c) { OUTW(IMR, I_ALL); }
void chip_work(struct card *c)
{
    vu32 st, rounds = 0;
    while (c->on && (st = INW(ISR) & I_ALL) != 0 && rounds++ < 50) {
        OUTW(ISR, st & ~(vu32)(I_OVER | I_FOVER));
        if (st & (I_TOK | I_TER)) frames_out(c);
        if (st & (I_ROK | I_RER | I_OVER | I_FOVER)) frames_in(c);
        if (st & (I_OVER | I_FOVER)) {  /* (said only when there is room again) */
            c->st_nobuf += IND(MPC) & 0xFFFFFF; OUTD(MPC, 0);
            OUTW(ISR, I_OVER | I_FOVER | I_ROK);
            frames_in(c);               /* (what came before that) */
        }
        if (c->first) pump(c);
        own_in(c);
    }
}
int chip_stuck(struct card *c)
{
    if (RTL(c)->in == RTL(c)->out) return 0;
    if (RTL(c)->since++ < 2) return 0;
    return 1;
}
vu32 chip_speed(struct card *c) { return IN(MSR) & 8 ? 100000 : 1000000; }

/* ---- the card ---- */

vu32 chip_find(struct card *c, void *cfg, vu32 *info)
{
    struct rtl *r = RTL(c);
    struct card *k;
    vu32 nth = setting(cfg, "CARD", 0, 0), i;
    *info = nth;
    do {                                /* the CARDth that no other section has */
        if (!pci_find(&r->pci, ids, nth++)) return LOG_NOCARD;
        for (k = cards; k && RTL(k)->pci.at != r->pci.at; k = k->next) ;
    } while (k);
    pci_enable(&r->pci);
    i = pci_read(&r->pci, 0x10);
    c->port = i & 0xFFFC;
    c->irq = setting(cfg, "INTERRUPT", 0, pci_read(&r->pci, 0x3C) & 0xFF);
    *info = i;
    if (!(i & 1) || !c->port) return LOG_NOCARD;
    *info = c->irq;
    if (!c->irq || c->irq > 15) return LOG_INTERRUPT;   /* (the BIOS gave it none) */
    OUT(HLTCLK, 'R');                   /* awake: the oldest */
    OUT(CR9346, 0xC0); OUT(CONFIG1, IN(CONFIG1) & ~3u); OUT(CR9346, 0);
    *info = c->port;
    if (!chip_reset(c)) return LOG_NOCARD;
    for (i = 0; i < 6; i++) c->own[i] = (vu8)IN(IDR + i);
    r->early = 8;                       /* 256 bytes */
    nd_alloc_shared(c->ndis, MEMALL, 1, (void **)&r->mem, &r->phys);
    *info = MEMALL;
    return r->mem ? 0 : LOG_MEMORY;
}
void chip_drop(struct card *c)
{
    if (RTL(c)->mem) nd_free_shared(c->ndis, MEMALL, 1, RTL(c)->mem, RTL(c)->phys);
    RTL(c)->mem = 0;
}
