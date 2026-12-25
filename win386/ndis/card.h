/**
 * @file card.h
 * @brief What w16's own drivers for network cards share (ARCHITECTURE.md
 * 12.41): card.c talks to NDIS.386 (protocols, their questions, the queue of
 * what is to be sent, frames given to whoever wants them), a file for each
 * chip does the rest: the chip_ functions below, of which each driver has
 * its own. Of NDIS's own ndis.h the structures are used.
 */
#ifndef W16_CARD_H
#define W16_CARD_H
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
int outp(int port, int v);
int inp(int port);
unsigned outpw(int port, unsigned v);
unsigned inpw(int port);
unsigned long outpd(int port, unsigned long v);
unsigned long inpd(int port);
#pragma intrinsic(outp, inp, outpw, inpw, outpd, inpd)

/* what NdisWriteErrorLogEntry is told */
#define LOG_MEMORY      0xAA000001
#define LOG_NOCARD      0xAA000004
#define LOG_INTERRUPT   0xAA000005

#define LOOK    238                     /* so much a protocol sees at once */
#define FRAME   1514
#define NSELF   8                       /* so many own frames may be on their way back */

/** a protocol on the card */
struct bind { struct bind *next; struct card *card; void *ctx; vu32 filter, look, got, ngroups; vu8 (*groups)[6]; };
/** a card; a chip's own fields follow (chip.size is all of it) */
struct card {
    struct card *next;
    void *ndis;                         /* NDIS's handle */
    vu32 port, irq;
    vu8 own[6], mac[6];                 /* burnt in, in use */
    struct intr intr;
    struct timer watch;
    struct bind *binds;
    vu32 maxgroups, filter;             /* filter: what any protocol wants */
    vu8 on, dma, busy, missed;          /* dma: out[] or the port is in use; busy: frames are given to protocols; missed: an interrupt's second part meanwhile */
    /* sending */
    struct packet *first, *last;        /* wait: mac[0] the next, mac[1] its binding */
    /* own frames that protocols here want too, on their way back */
    struct timer back;
    vu32 backin, backout;
    struct { vu32 n; vu8 b[FRAME + 6]; } self[NSELF];
    /* the frame that is being given to protocols; rxhave bytes of it are there */
    vu8 *rx;
    vu32 rxn, rxhave;
    vu8 out[FRAME + 6];                 /* the frame to be sent */
    vu32 st_sent, st_got, st_senderr, st_goterr, st_nobuf, st_align, st_one, st_more;
};

/** what a chip's driver says of itself */
struct chip {
    char *name;                         /* PROTOCOL.INI: [name] Adapters= */
    const char *descr;
    vu32 size;                          /* its struct, which begins with a card */
    vu32 shared;                        /* its interrupt may be another card's too */
    vu32 txspace, rxspace, txblock, rxblock;    /* what protocols are told of its memory */
};
extern const struct chip chip;

/** @brief Finds the card of a section, resets it: port, irq, own[]. @return 0, else what to log */
vu32 chip_find(struct card *c, void *cfg, vu32 *info);
/** @brief Gives back what chip_find took. */
void chip_drop(struct card *c);
/** @brief It takes and sends frames from now on, with c->mac. Sets on. */
void chip_start(struct card *c);
/** @brief It does nothing more, not even into memory. Clears on. */
void chip_stop(struct card *c);
/** @brief Reset. @return 0: it does not answer */
int chip_reset(struct card *c);
/** @brief Which frames it takes: c->filter; hash: the groups. */
void chip_filter(struct card *c, const vu8 *hash);
/** @brief Is there room for a frame? Interrupts off. */
int chip_room(struct card *c);
/** @brief c->out, n bytes (60 or more), goes out. */
void chip_send(struct card *c, vu32 n);
/** @brief The first n bytes of the frame are wanted, more than rxhave. */
void chip_fetch(struct card *c, vu32 n);
/** @brief At interrupt time. @return 1: it is ours; no more until chip_ready() */
int chip_isr(struct card *c);
/** @brief What the interrupt was about. */
void chip_work(struct card *c);
void chip_ready(struct card *c);
/** @brief Every second. @return 1: it is stuck */
int chip_stuck(struct card *c);
/** @brief In 100 bits/s. */
vu32 chip_speed(struct card *c);

/* card.c, for the chips */
/** @brief A number from the card's section of PROTOCOL.INI. */
vu32 setting(void *cfg, const char *key, vu32 hex, vu32 def);
/** @brief What waits is sent as far as there is room. */
void pump(struct card *c);
/** @brief The frame c->rx, rxn long, to the protocols that want it. */
void deliver(struct card *c);
/** @brief These were all for now. */
void delivered(struct card *c);
/** @brief Own frames come back. (From chip_work) */
void own_in(struct card *c);
/** @brief chip_filter with what the protocols want. */
void card_filter(struct card *c);
extern struct card *cards;

/* pci.c */
/** a function on the PCI bus */
struct pci { vu32 at; vu16 vendor, device; };
/** @brief The nth function (from 0) that is one of ids (vendor | device << 16, 0 at the end). @return 0: none */
int pci_find(struct pci *p, const vu32 *ids, vu32 nth);
vu32 pci_read(const struct pci *p, vu32 reg);
void pci_write(const struct pci *p, vu32 reg, vu32 v);
/** @brief Awake, answers at its ports and memory, may use the machine's memory. */
void pci_enable(const struct pci *p);
#endif
