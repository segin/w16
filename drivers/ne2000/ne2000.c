/**
 * @file ne2000.c
 * @brief NE2000.DOS: a card driver of NDIS 2.0.1 for DOS (ARCHITECTURE.md 15.33): NE2000 cards and those that
 * work like one, the DP8390 with 16 KB of memory behind one port. Functions run on others' stacks and at interrupt
 * time: no near address of anything on them.
 */
#include "../protman/ndis2.h"

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))
#define SEGMENT(p) ((u16)((u32)(void far *)(p) >> 16))
#define OFFSET(p) ((u16)(u32)(void far *)(p))

extern u8 inp(u16 port);
#pragma aux inp = "in al, dx" parm [dx] value [al];
extern u16 inpw(u16 port);
#pragma aux inpw = "in ax, dx" parm [dx] value [ax];
extern void outp(u16 port, u8 v), outpw(u16 port, u16 v);
#pragma aux outp = "out dx, al" parm [dx] [al];
#pragma aux outpw = "out dx, ax" parm [dx] [ax];
extern u16 call_far(void far *entry, const u16 far *words, int n), disable(void);
extern void restore(u16 flags), say(const char *text), in_words(u16 port, void far *to, u16 words), out_words(u16 port, const void far *from, u16 words);
#pragma aux in_words parm [ax] [cx bx] [dx] modify [ax bx cx dx];
#pragma aux out_words parm [ax] [cx bx] [dx] modify [ax bx cx dx];
extern void far d_system(void), far d_request(void), far d_transmit(void), far d_transfer(void), far d_release(void), far d_on(void), far d_off(void), far irq(void);
extern u8 slave;
/* (drivers/protman/text.c) */
extern void copy(void far *to, const void far *from, u16 n), clear(void far *p, u16 n);
extern int same_name(const char far *a, const char far *b);

/* the chip's registers: page 0 unless said */
enum { CR = 0, PSTART = 1, PSTOP = 2, BNRY = 3, TSR = 4, TPSR = 4, TBCR0 = 5, TBCR1 = 6, ISR = 7, RSAR0 = 8, RSAR1 = 9, RBCR0 = 10, RBCR1 = 11,
    RCR = 12, TCR = 13, DCR = 14, IMR = 15, P1_PAR = 1, P1_CURR = 7, P1_MAR = 8, DATA = 16, RESET = 31 };
enum { C_STOP = 0x21, C_START = 0x22, C_SEND = 0x26, C_READ = 0x0A, C_WRITE = 0x12, C_PAGE1 = 0x40 };
enum { I_RX = 1, I_TX = 2, I_RXE = 4, I_TXE = 8, I_OVER = 0x10, I_CNT = 0x20, I_DMA = 0x40, I_RST = 0x80, I_ALL = 0x3F };
/* its memory, in pages of 256: two frames to send, then the ring of those that came */
enum { TX0 = 0x40, TXPAGES = 6, RX0 = 0x4C, RXEND = 0x80 };
#define FRAME 1514
#define GROUPS 16
#define QUEUE 3

static u16 port, level;
#define OUT(r, v) outp(port + (r), (u8)(v))
#define IN(r) ((u8)inp(port + (r)))

/* ---- the tables others see ---- */

static struct { u16 most, count; u8 a[GROUPS][16]; } groups = { GROUPS, 0 };
static struct { u16 size, version; u32 misaligned, r1, overrun, r2, deferred, collided16, r3, late, one, more, heartbeat, r4, no_carrier, r5, underrun; } counts802 =
    { 64, 1, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0, 0, 0, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0 };
static struct {
    u16 size;
    char kind[16];
    u16 naddress;
    u8 burnt[16], now[16];
    u32 functional;
    void far *groups;
    u32 speed, can;
    u16 longest;
    u32 tx_room;
    u16 tx_block;
    u32 rx_room;
    u16 rx_block;
    u8 vendor[3], adapter;
    const char far *text;
    u16 irq, queue, blocks;
} facts = { sizeof facts, "802.3", 6, { 0 }, { 0 }, 0, &groups, 10000000, 0x843B, FRAME, 2L * TXPAGES * 256, 256, (RXEND - RX0) * 256L, 256,
    { 0xFF, 0xFF, 0xFF }, 0, "NE2000 (w16)", 0, 1, 8 };     /* can: all, groups, everything, another address, counts are current, reset, several transfers */
static struct {
    u16 size;
    u32 diagnosed, state;
    u16 filter;
    void far *more;
    u32 cleared, got, bad_crc, got_bytes, no_room, got_groups, got_all, r[5], got_error, sent, sent_bytes, sent_groups, sent_all, r2[2], timed_out, not_sent;
} state = { sizeof state, 0xFFFFFFFF, 0x10, 0, &counts802, 0xFFFFFFFF, 0, 0, 0, 0, 0, 0, { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF },
    0, 0, 0, 0, 0, { 0xFFFFFFFF, 0xFFFFFFFF }, 0xFFFFFFFF, 0 };
extern struct common ours;
static struct card_entries above = { &ours, d_request, d_transmit, d_transfer, d_release, d_on, d_off };
struct common ours = { sizeof ours, { 2, 0 }, 0, { 1, 0 }, 1, "", 1, 1, 0, 0, 0, 0, d_system, (u8 far *)&facts, (u8 far *)&state, &above, 0, { 0, 0 } };

static struct protocol_entries far *to;
static u16 to_ds;

/* ---- the chip ---- */

static u8 off, busy, indicated, running;        /* indications are off so often; the card's interrupt is worked on */
static volatile u8 dma;                 /* somebody moves data: the card has only one port for that */
static u8 look_at_most = 0;             /* (in words of 2 bytes: 256 fit) */
static struct { u8 full; u16 n; } tx[2];
static int sending = -1, fill;
static struct { volatile u8 full; u16 n; u8 d[FRAME]; } queue[QUEUE];
static u8 q_first;

static void address_dma(u16 at, u16 n, u8 command)
{
    OUT(CR, C_START);
    OUT(ISR, I_DMA);
    OUT(RBCR0, n); OUT(RBCR1, n >> 8);
    OUT(RSAR0, at); OUT(RSAR1, at >> 8);
    OUT(CR, command);
}

static void dma_over(void)
{
    u16 i;
    for (i = 0; i < 1000 && !(IN(ISR) & I_DMA); i++) ;
    OUT(ISR, I_DMA);
}

/** @brief From the card's memory, any place and any length; it moves words from even places */
static void fetch(u16 at, u8 far *p, u16 n)
{
    u16 odd = at & 1, w;
    if (!n) return;
    address_dma(at - odd, n + odd + 1 & 0xFFFE, C_READ);
    if (odd) { *p++ = inpw(port + DATA) >> 8; n--; }
    if (n > 1) { in_words(port + DATA, p, n >> 1); p += n & 0xFFFE; }
    if (n & 1) { w = inpw(port + DATA); *p = (u8)w; }
    dma_over();
}

/** @brief The same from the ring of frames, which begins anew at its end */
static void ring(u16 at, u8 far *p, u16 n)
{
    u16 k;
    if (at >= RXEND * 256) at -= (RXEND - RX0) * 256;
    k = RXEND * 256 - at;
    if (n > k) { fetch(at, p, k); p += k; n -= k; at = RX0 * 256; }
    fetch(at, p, n);
}

static void pause(void) { int i; for (i = 0; i < 1000; i++) inp(0x61); }        /* (a millisecond, about) */

static int chip_reset(void)
{
    int i;
    OUT(RESET, IN(RESET));
    for (i = 0; i < 20 && !(IN(ISR) & I_RST); i++) pause();
    OUT(CR, C_STOP);
    pause();
    if (i == 20 || (IN(CR) & 0x3F) != C_STOP) return 0;
    OUT(DCR, 0x49);                     /* words */
    OUT(RBCR0, 0); OUT(RBCR1, 0);
    OUT(RCR, 0x20); OUT(TCR, 2);        /* nothing in, nothing out yet */
    OUT(IMR, 0); OUT(ISR, 0xFF);
    return 1;
}

/** @brief The chip's bit for a group's address: the upper six bits of its check sum */
static u8 group_bit(const u8 *a)
{
    u16 hi = 0xFFFF, lo = 0xFFFF, i, k, b, c;
    for (i = 0; i < 6; i++)
        for (b = a[i], k = 0; k < 8; k++, b >>= 1) {
            c = hi >> 15 ^ b & 1;
            hi = hi << 1 | lo >> 15;
            lo <<= 1;
            if (c) { hi ^= 0x04C1; lo ^= 0x1DB7; }
        }
    return hi >> 10;
}

static void set_filter(void)
{
    static u8 bits[8];
    u16 i, f;
    u8 n, rcr = 0;
    clear(bits, 8);
    for (i = 0; i < groups.count; i++) { n = group_bit(groups.a[i]); bits[n >> 3] |= 1 << (n & 7); }
    if (state.filter & 4) { rcr = 0x1C; for (i = 0; i < 8; i++) bits[i] = 0xFF; }
    if (state.filter & 2) rcr |= 4;
    if (state.filter & 1 && groups.count) rcr |= 8;
    f = disable();
    n = IN(CR) & 7;
    OUT(CR, n & 3 | 0x20 | C_PAGE1);
    for (i = 0; i < 8; i++) OUT(P1_MAR + i, bits[i]);
    OUT(CR, n & 3 | 0x20);
    OUT(RCR, state.filter ? rcr : 0x20);
    restore(f);
}

static void chip_start(void)
{
    u16 i, f = disable();
    OUT(CR, C_STOP);
    OUT(PSTART, RX0); OUT(PSTOP, RXEND); OUT(BNRY, RX0);
    OUT(CR, C_STOP | C_PAGE1);
    for (i = 0; i < 6; i++) OUT(P1_PAR + i, facts.now[i]);
    OUT(P1_CURR, RX0 + 1);
    OUT(CR, C_STOP);
    OUT(ISR, 0xFF);
    OUT(CR, C_START); OUT(TCR, 0);
    tx[0].full = tx[1].full = 0;
    sending = -1;
    fill = 0;
    running = 1;
    restore(f);
    set_filter();
}

static void listen(void) { if (running && !off && !busy && !dma) OUT(IMR, I_ALL); }

/* ---- sending ---- */

/** @brief The next filled frame onto the wire, if that is free. Interrupts off. */
static void launch(void)
{
    int i = fill;
    if (sending >= 0) return;
    if (!tx[i].full) i ^= 1;            /* (the older one first) */
    if (!tx[i].full) return;
    sending = i;
    OUT(CR, C_START);
    OUT(TPSR, TX0 + i * TXPAGES); OUT(TBCR0, tx[i].n); OUT(TBCR1, tx[i].n >> 8);
    OUT(CR, C_SEND);
}

static u8 carry, carried;
static void put(const u8 far *p, u16 n)
{
    u16 k;
    if (!n) return;
    if (carried) { outpw(port + DATA, carry | *p++ << 8); carried = 0; n--; }
    k = n >> 1;
    if (k) { out_words(port + DATA, p, k); p += k * 2; }
    if (n & 1) { carry = *p; carried = 1; }
}

static void count_sent(const u8 far *d, u16 n)
{
    state.sent_bytes += n;
    if (d[0] & 1) { if (d[0] == 0xFF) state.sent_all++; else state.sent_groups++; }
}

/** @brief A frame in pieces (a transmit descriptor), or whole (p), into the card's free buffer. We have the port. */
static void load(const u8 far *t, const u8 far *p, u16 n)
{
    u16 whole = n < 60 ? 60 : n, i, k, f;
    int b = fill;
    address_dma((TX0 + b * TXPAGES) * 256, whole + 1 & 0xFFFE, C_WRITE);
    carried = 0;
    if (t) {
        put(*(const u8 far * far *)(t + 2), W(t));
        for (i = 0, k = W(t + 6), t += 8; i < k; i++, t += 8) put(*(const u8 far * far *)(t + 4), W(t + 2));
    } else put(p, n);
    for (; n < 60; n++) put((const u8 far *)"", 1);
    if (carried) outpw(port + DATA, carry);
    dma_over();
    f = disable();
    tx[b].n = whole;
    tx[b].full = 1;
    fill = b ^ 1;
    launch();
    restore(f);
}

/** @brief What waited for the port or for room in the card. Whoever gives one of them back calls it. */
static void drain(void)
{
    u16 f;
    u8 i;
    for (;;) {
        f = disable();
        i = q_first;
        if (dma || !running || tx[fill].full || !queue[i].full) { restore(f); return; }
        dma = 1;
        OUT(IMR, 0);
        q_first = i + 1 == QUEUE ? 0 : i + 1;
        restore(f);
        load(0, queue[i].d, queue[i].n);
        queue[i].full = 0;
        dma = 0;
    }
}

/** @brief TransmitChain: our segment, the descriptor, a handle, who. Always copied at once. */
u16 transmit(const u16 far *a)
{
    const u8 far *t = *(const u8 far * far *)(a + 1), far *d;
    u16 n = W(t), i, k, f;
    const u8 far *q = t + 8;
    u8 far *p;
    for (i = 0, k = W(t + 6); i < k; i++, q += 8) n += W(q + 2);
    if (n < 14 || n > FRAME) return BAD_PARAMETER;
    if (!running) return HARDWARE_ERROR;
    d = W(t) ? *(const u8 far * far *)(t + 2) : *(const u8 far * far *)(t + 12);
    f = disable();
    if (!dma && !tx[fill].full && !queue[q_first].full) {
        dma = 1;
        OUT(IMR, 0);                    /* (the card's interrupt would want the port) */
        restore(f);
        count_sent(d, n);
        load(t, 0, n);
        dma = 0;
        drain();
        f = disable();
        listen();
        restore(f);
        return DONE;
    }
    for (i = 0, k = q_first; i < QUEUE && queue[k].full; i++) k = k + 1 == QUEUE ? 0 : k + 1;
    if (i == QUEUE) { restore(f); return OUT_OF_RESOURCE; }
    count_sent(d, n);                   /* (with interrupts off: the queue keeps its order) */
    p = queue[k].d;
    copy(p, *(const u8 far * far *)(t + 2), W(t));
    p += W(t);
    for (i = W(t + 6), q = t + 8; i; i--, q += 8) { copy(p, *(const u8 far * far *)(q + 4), W(q + 2)); p += W(q + 2); }
    queue[k].n = n;
    queue[k].full = 1;
    restore(f);
    return DONE;
}

static void frame_out(void)
{
    u8 st = IN(TSR), n;
    u16 f;
    if (st & 0x38) {                    /* 16 collisions, no carrier, too slow */
        state.not_sent++;
        if (st & 8) counts802.collided16++;
        if (st & 0x10) counts802.no_carrier++;
        if (st & 0x20) counts802.underrun++;
    } else {
        state.sent++;
        if (st & 4) { n = IN(TBCR0) & 15; if (n == 1) counts802.one++; else counts802.more++; }
    }
    if (st & 0x80) counts802.late++;
    f = disable();
    if (sending >= 0) tx[sending].full = 0;
    sending = -1;
    launch();
    restore(f);
}

/* ---- receiving ---- */

static u8 seen[256];
static u16 frame_at, frame_n, frame_seen;       /* the frame that is shown just now */

/** @brief TransferData: our segment, a descriptor, where from, where the length goes */
u16 transfer(const u16 far *a)
{
    const u8 far *t = *(const u8 far * far *)(a + 1);
    u16 at = a[3], k = W(t), n, all = 0;
    if (!frame_n) return GENERAL_FAILURE;
    if (at > frame_seen) return BAD_PARAMETER;
    dma = 1;
    for (t += 2; k && at < frame_n; k--, t += 8) {
        n = W(t + 2);
        if (n > frame_n - at) n = frame_n - at;
        ring(frame_at + at, *(u8 far * far *)(t + 4), n);
        at += n;
        all += n;
    }
    dma = 0;
    **(u16 far * far *)(a + 4) = all;
    return DONE;
}

static void show(void)
{
    static u8 flag;
    static u16 w[8];
    u16 most = look_at_most ? look_at_most * 2 : 64;
    if (look_at_most == 128) most = 256;
    frame_seen = frame_n < most ? frame_n : most;
    dma = 1;
    ring(frame_at, seen, frame_seen);
    dma = 0;
    state.got++;
    state.got_bytes += frame_n;
    if (seen[0] & 1) { if (seen[0] == 0xFF) state.got_all++; else state.got_groups++; }
    if (!to) return;
    flag = 0xFF;
    off++;
    w[0] = ours.id; w[1] = frame_n; w[2] = frame_seen; w[3] = SEGMENT(seen); w[4] = OFFSET(seen); w[5] = SEGMENT(&flag); w[6] = OFFSET(&flag); w[7] = to_ds;
    indicated = 1;
    call_far(to->lookahead, w, 8);
    if (flag) off--;                    /* (0: it calls IndicationOn when it can take more) */
}

/** @brief All frames that came are shown, unless nobody wants to see any just now. @return is one left? */
static int frames_in(void)
{
    static u8 h[4];
    u8 page, now;
    u16 n, f;
    for (;;) {
        f = disable();
        OUT(CR, IN(CR) & 2 | 0x20 | C_PAGE1 | 2);
        now = IN(P1_CURR);
        OUT(CR, 0x22);
        restore(f);
        page = IN(BNRY) + 1;
        if (page >= RXEND) page = RX0;
        if (page == now) return 0;
        if (off) return 1;
        dma = 1;
        ring(page << 8, h, 4);          /* its state, the next one's page, its length with 4 bytes of these */
        dma = 0;
        n = h[2] | h[3] << 8;
        if (h[1] < RX0 || h[1] >= RXEND || n < 64 || n > FRAME + 8) {   /* out of step */
            state.got_error++;
            OUT(CR, C_STOP);
            pause(); pause();
            chip_start();
            return 0;
        }
        if (h[0] & 1) {
            frame_at = (page << 8) + 4;
            frame_n = n - 4;
            show();
            frame_n = 0;
        } else state.got_error++;
        OUT(BNRY, h[1] == RX0 ? RXEND - 1 : h[1] - 1);
        drain();                        /* (answers) */
    }
}

/** @brief The ring was full: stopped, emptied, started, as the chip's makers say */
static void overrun(void)
{
    u8 was = IN(CR) & 4, again;
    counts802.overrun++;
    state.no_room++;
    OUT(CR, C_STOP);
    pause(); pause();
    OUT(RBCR0, 0); OUT(RBCR1, 0);
    again = was && !(IN(ISR) & (I_TX | I_TXE));
    OUT(TCR, 2); OUT(CR, C_START);
    frames_in();
    OUT(ISR, I_OVER);
    OUT(TCR, 0);
    if (again) OUT(CR, C_SEND);
}

/** @brief Is it the card's interrupt, and nobody at it yet? Then the card is masked. */
u16 isr_ours(void)
{
    if (busy || !running || !(IN(ISR) & I_ALL)) return 0;
    OUT(IMR, 0);
    if (dma) return 0;                  /* (whoever has the port lets it speak again) */
    busy = 1;
    return 1;
}

void work(void)
{
    u8 st, rounds, left = 0;
    for (rounds = 0; rounds < 40; rounds++) {
        st = IN(ISR) & I_ALL;
        if (left) st &= ~(I_RX | I_RXE | I_OVER);       /* (nobody wants frames now: they wait in the ring) */
        if (!st) break;
        if (st & I_OVER) { if (off) left = 1; else overrun(); continue; }
        if (st & (I_TX | I_TXE)) { OUT(ISR, I_TX | I_TXE); frame_out(); drain(); }
        if (st & (I_RX | I_RXE)) {
            if (off) { left = 1; continue; }
            OUT(ISR, I_RX | I_RXE);
            frames_in();
        }
        if (st & I_CNT) OUT(ISR, I_CNT);
        if (st & (I_CNT | I_RXE)) { counts802.misaligned += IN(TCR); state.bad_crc += IN(DCR); state.no_room += IN(IMR); }
    }
}

/** @brief After an interrupt, on the stack that was interrupted: the protocol may work now */
void finish(void)
{
    u16 w[2], f;
    for (;;) {
        if (indicated && to) {
            indicated = 0;
            w[0] = ours.id;
            w[1] = to_ds;
            call_far(to->done, w, 2);
        }
        f = disable();
        busy = 0;
        drain();
        listen();
        restore(f);
        return;
    }
}

/** @brief IndicationOn (1) and IndicationOff; interrupts are off afterwards, as published */
u16 indications(const u16 far *a, int on)
{
    u16 f = disable();
    (void)a;
    (void)f;
    if (!on) { off++; OUT(IMR, 0); return DONE; }
    if (off && !--off) {
        /* frames that were left in the ring: the card says so again */
        listen();
    }
    return DONE;
}

/* ---- requests ---- */

static void tell(u16 what, u16 word)
{
    static u8 flag;
    static u16 w[6];
    flag = 0xFF;
    off++;
    w[0] = ours.id; w[1] = word; w[2] = SEGMENT(&flag); w[3] = OFFSET(&flag); w[4] = what; w[5] = to_ds;
    call_far(to->status, w, 6);
    if (flag) off--;
}

/** @brief Our segment, what, an address, a word, a handle, who */
u16 general(const u16 far *a)
{
    const u8 far *p = *(const u8 far * far *)(a + 2);
    u16 word = a[4], i, k, f;
    switch (a[1]) {
    case 3:                             /* another address of its own */
        copy(facts.now, p, 6);
        chip_start();
        return DONE;
    case RESET_MAC:
        if (!to) return BAD_FUNCTION;
        f = disable();
        OUT(IMR, 0);
        restore(f);
        tell(3, 0);
        running = 0;
        for (i = 0; i < QUEUE; i++) queue[i].full = 0;
        i = chip_reset();
        if (i) chip_start();
        else state.state = state.state & ~7L | 3;
        tell(5, i ? DONE : HARDWARE_FAILURE);
        {
            static u16 w[2];
            w[0] = ours.id;
            w[1] = to_ds;
            call_far(to->done, w, 2);
        }
        f = disable();
        listen();
        restore(f);
        return i ? DONE : HARDWARE_FAILURE;
    case SET_FILTER:
        if (word & ~7) return GENERAL_FAILURE;
        state.filter = word;
        set_filter();
        return DONE;
    case ADD_MULTICAST: case DELETE_MULTICAST:
        if (!(*p & 1)) return BAD_PARAMETER;
        for (i = 0; i < groups.count; i++) {
            for (k = 0; k < 6 && groups.a[i][k] == p[k]; k++) ;
            if (k == 6) break;
        }
        if (a[1] == ADD_MULTICAST) {
            if (i < groups.count) return BAD_PARAMETER;
            if (i == GROUPS) return OUT_OF_RESOURCE;
            copy(groups.a[i], p, 6);
            groups.count++;
        } else {
            if (i == groups.count) return BAD_PARAMETER;
            for (groups.count--; i < groups.count; i++) copy(groups.a[i], groups.a[i + 1], 16);
        }
        set_filter();
        return DONE;
    case UPDATE_STATISTICS: return DONE;
    case CLEAR_STATISTICS:
        f = disable();
        state.got = state.bad_crc = state.got_bytes = state.no_room = state.got_groups = state.got_all = state.got_error = 0;
        state.sent = state.sent_bytes = state.sent_groups = state.sent_all = state.not_sent = 0;
        counts802.misaligned = counts802.overrun = counts802.collided16 = counts802.late = counts802.one = counts802.more = counts802.no_carrier = counts802.underrun = 0;
        restore(f);
        return DONE;
    case SET_LOOKAHEAD:
        if (!word || word > 256) return BAD_PARAMETER;
        if ((word + 1) / 2 > look_at_most) look_at_most = (word + 1) / 2;
        if (look_at_most < 32) look_at_most = 32;
        return DONE;
    }
    return BAD_FUNCTION;
}

extern void number(u8 digit);
extern void set_vector(u8 n, void far *p);
#pragma aux set_vector = "push ds" "mov ds, dx" "mov dx, bx" "mov ah, 25h" "int 21h" "pop ds" parm [al] [dx bx] modify [ax dx];

/** @brief The Protocol Manager's requests, or a protocol's: our segment, what, 0, where our table's address goes, its table */
u16 system(const u16 far *a)
{
    struct common far *p = *(struct common far * far *)(a + 5);
    u16 mask;
    if (a[1] != BIND) return BAD_FUNCTION;
    if (to) return GENERAL_FAILURE;     /* (only one: a vector, when there are more) */
    if (!chip_reset()) { state.state = 2; return NO_HARDWARE; }
    to = p->below;
    to_ds = p->ds;
    set_vector(level < 8 ? level + 8 : level + 0x68, irq);
    slave = level > 7;
    chip_start();
    mask = slave ? 0xA1 : 0x21;
    outp(mask, inp(mask) & ~(1 << (level & 7)));
    if (slave) outp(0x21, inp(0x21) & ~4);
    state.state |= 8 | 7;
    OUT(IMR, I_ALL);
    *(struct common far * far *)*(void far * far *)(a + 3) = &ours;
    return DONE;
}

/* ---- loading ---- */

extern int open_file(const char *path);
#pragma aux open_file = "mov ax, 3D00h" "int 21h" "jnc ok" "mov ax, -1" "ok:" parm [dx] value [ax];
extern int protman(int f, struct protman *q);
#pragma aux protman = "mov ax, 4402h" "mov cx, 14" "int 21h" "sbb ax, ax" parm [bx] [dx] value [ax] modify [cx];
extern void close_file(int f);
#pragma aux close_file = "mov ah, 3Eh" "int 21h" parm [bx] modify [ax];

static u8 far *value(u8 far *section, const char *name)
{
    u8 far *k;
    for (k = section + 24; k; k = *(u8 far * far *)k) if (same_name((char far *)k + 8, name) && W(k + 24)) return k + 26;
    return 0;
}

static u16 failed(const char *what) { say("NE2000.DOS: "); say(what); say(".\r\n"); return 0; }

u16 init(u8 far *request)
{
    static struct protman q;
    static u8 prom[32];
    static char device[9] = "MS2000$";
    u8 far *m, far *v;
    int f, i;
    (void)request;
    for (i = '2'; (f = open_file(device)) != -1; i++) {         /* it is there: this one is for the next card */
        close_file(f);
        if (i > '9') return failed("there are too many of these cards");
        device[6] = i;
        device[7] = '$';
        number(i);
    }
    if ((f = open_file("PROTMAN$")) == -1) return failed("there is no Protocol Manager");
    q.what = 1;
    if (protman(f, &q) || q.status) { close_file(f); return failed("the Protocol Manager does not give PROTOCOL.INI"); }
    for (m = q.one; m; m = *(u8 far * far *)m) {
        v = value(m, "DRIVERNAME");
        if (v && W(v) == 1 && same_name((char far *)v + 4, device)) break;
    }
    if (!m) { close_file(f); say("NE2000.DOS: PROTOCOL.INI has no section with DRIVERNAME="); say(device); say("\r\n"); return 0; }
    copy(ours.name, m + 8, 16);
    port = (v = value(m, "IOBASE")) != 0 && !W(v) ? W(v + 4) : 0x300;
    level = (v = value(m, "INTERRUPT")) != 0 && !W(v) ? W(v + 4) : 3;
    if (level == 2) level = 9;
    if (port & 31 || port < 0x200 || level < 3 || level > 15) { close_file(f); return failed("IOBASE= or INTERRUPT= in PROTOCOL.INI is wrong"); }
    if (!chip_reset()) { close_file(f); return failed("there is no such card at IOBASE="); }
    OUT(CR, C_START);
    fetch(0, prom, 32);                 /* its address, each byte twice */
    OUT(CR, C_STOP);
    for (i = 0; i < 6; i++) facts.burnt[i] = facts.now[i] = prom[2 * i];
    facts.vendor[0] = prom[0]; facts.vendor[1] = prom[2]; facts.vendor[2] = prom[4];
    if ((v = value(m, "NETADDRESS")) != 0 && W(v) == 1 && W(v + 2) == 13)       /* another address: 12 digits */
        for (i = 0; i < 12; i++) {
            u8 c = v[4 + i], n = c >= '0' && c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
            if (n > 15) break;
            facts.now[i / 2] = i & 1 ? facts.now[i / 2] << 4 | n : n;
        }
    facts.irq = level;
    ours.ds = SEGMENT(&ours);
    q.what = 2;
    q.one = &ours;
    q.two = 0;
    i = protman(f, &q) || q.status;
    close_file(f);
    return i ? failed("the Protocol Manager does not take it") : 1;
}
