/**
 * @file mac.c
 * @brief NETBEUI.EXE: a protocol of NDIS 2.0.1 (Microsoft and 3Com, "LAN Manager
 * Network Driver Interface Specification"): its table for PROTMAN, the binding to the card's
 * driver, frames in and out. The functions called at interrupt time have other stacks than
 * ours: no near address of anything on them.
 */
#include <dos.h>
#include <i86.h>
#include <string.h>
#include "nbf.h"

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))

struct frame frames[FRAMES];
static volatile u8 first = 0xFF, last = 0xFF;   /* what has come and was not looked at */
u8 macs[CARDS][6], lan, bound, timer_1c;
volatile u8 lans;
u16 link_speed, lana_base, ask_again = 2, ask_every = 10, link_tries = 5;

/* ---- the tables ---- */

extern void far up_system(void), far up_confirm(void), far up_sent(void), far up_look(void), far up_done(void), far up_chain(void), far up_status(void);

static struct { u16 size; char text[16]; } own_facts = { 18, "" };
static struct { void far *common; u32 what; void (far *confirm)(void), (far *sent)(void), (far *look)(void), (far *done)(void), (far *chain)(void), (far *status)(void); } lower =
    { 0, 6, up_confirm, up_sent, up_look, up_done, up_chain, up_status };       /* all of 802.2's frames, whatever their address in it */
/* (its name is not NETBEUI: NDISHLP.SYS has registered that) */
static struct common {
    u16 size;
    u8 level[2];
    u16 reserved;
    u8 version[2];
    u32 what;                           /* 2: it binds at its lower side */
    char name[16];
    u8 upper, upper_kind, lower, lower_kind;
    u16 id, ds;
    void (far *system)(void);
    void far *facts, far *status, far *above, far *below;
    u32 reserved2[2];
} common = { 64, { 2, 0 }, 0, { 1, 0 }, 2, "W16NBF", 5, 0, 1, 1, 0, 0, up_system, &own_facts, 0, 0, &lower, { 0, 0 } };

/* the cards' */
static struct card {
    struct common far *c;
    u16 id, ds;
    void far *request, far *transmit, far *transfer;
    /* for a frame that is fetched: one card's interrupt may come while another's is worked on */
    u16 got, w[6];
    struct { u16 n; struct { u8 kind, zero; u16 length; void far *p; } one[1]; } where;
} cards[CARDS];
static u16 words[12];

/* ---- PROTMAN ---- */

static struct { u16 what, status; void far *one, far *two; u16 word; } ask;
static struct { u16 n; char name[CARDS][16]; } bindings;

static int protman(int f, u16 what)
{
    static union REGS r;
    static struct SREGS s;
    ask.what = what;
    ask.status = 0xFFFF;
    segread(&s);
    r.x.ax = 0x4402;
    r.x.bx = f;
    r.x.cx = sizeof ask;
    r.x.dx = (u16)&ask;
    intdosx(&r, &r, &s);
    return r.x.cflag ? 1 : ask.status;
}

static int same(const char far *a, const char *b)
{
    int i;
    for (i = 0; b[i]; i++) if ((a[i] & ~0x20) != (b[i] & ~0x20)) return 0;
    return !a[i] || a[i] == ' ';
}

/** @brief A setting's first value, 0: it is not there */
static const u8 far *value(const u8 far *module, const char *key)
{
    const u8 far *k;                    /* next, before, name, how many, then each: its kind, length, itself */
    for (k = module + 24; k; k = *(u8 far * far *)k)
        if (same((char far *)k + 8, key) && W(k + 24)) return k + 26;
    return 0;
}

int mac_register(void)
{
    const u8 far *m, far *v;
    static int f;
    int e;
    u16 n;
    if (_dos_open("PROTMAN$", 0, &f)) return 1;
    e = protman(f, 1);
    if (e) { _dos_close(f); return 3; }
    for (m = ask.one; m; m = *(u8 far * far *)m) {
        v = value(m, "DRIVERNAME");
        if (v && same((char far *)v + 4, "NETBEUI$")) break;
    }
    if (!m || !(v = value(m, "BINDINGS"))) { _dos_close(f); return 2; }
    for (n = W(v - 2); n-- && bindings.n < CARDS; v += 4 + W(v + 2)) _fmemcpy(bindings.name[bindings.n++], v + 4, 15);
    if ((v = value(m, "LANABASE")) != 0) lana_base = W(v + 4);
    if ((v = value(m, "TIMER_1C")) != 0) timer_1c = W(v + 4) != 0;
    if ((v = value(m, "NETBIOSRETRIES")) != 0 && W(v + 4) >= 1 && W(v + 4) <= 50) ask_again = W(v + 4);
    if ((v = value(m, "NETBIOSTIMEOUT")) != 0 && W(v + 4) >= 500 && W(v + 4) <= 10000) ask_every = W(v + 4) / 55 + 1;
    if ((v = value(m, "DLCRETRIES")) != 0 && W(v + 4)) link_tries = W(v + 4) > 200 ? 200 : W(v + 4);
    common.ds = FP_SEG((void far *)&common);
    lower.common = &common;
    ask.one = &common;
    ask.two = &bindings;
    e = protman(f, 2);
    _dos_close(f);
    return e ? 3 : 0;
}

/** @brief PROTMAN's requests: to bind, once for each card. @param a the arguments, the last one first: our segment, what, a word, two far addresses */
u16 bind(u16 far *a)
{
    static void far *table, far *system;
    static u8 far *above;
    struct card *k = cards + lans;
    u16 what = a[1];
    if (what != 1) return what == 2 ? 9 : 0;    /* (nobody binds to us from above) */
    if (lans == CARDS) return 6;
    k->c = *(struct common far * far *)(a + 3);
    k->ds = k->c->ds;
    k->id = k->c->id;
    system = (void far *)k->c->system;
    table = 0;
    words[0] = FP_SEG((void far *)&common);     /* our table; where the card's is to go; 0; bind; its segment */
    words[1] = FP_OFF((void far *)&common);
    words[2] = FP_SEG((void far *)&table);
    words[3] = FP_OFF((void far *)&table);
    words[4] = 0;
    words[5] = 2;
    words[6] = k->ds;
    what = call_far(&system, words, 7);
    if (what) return what;
    if (table) { k->c = table; k->ds = k->c->ds; }      /* (PROTMAN may put itself between) */
    above = k->c->above;
    k->request = *(void far * far *)(above + 4);
    k->transmit = *(void far * far *)(above + 8);
    k->transfer = *(void far * far *)(above + 12);
    lans++;
    bound = 1;
    return 0;
}

static volatile u16 answered;

/** @brief A request that was put off is done: ... its result is the third word */
u16 asked(u16 far *a)
{
    answered = a[2];
    return 0;
}

static u16 request(u16 what, u16 word, void far *address)
{
    u16 e;
    u16 from = *(volatile u16 far *)MK_FP(0x40, 0x6C);
    answered = 0xFFFF;
    words[0] = common.id;
    words[1] = 1;
    words[2] = word;
    words[3] = FP_SEG(address);
    words[4] = FP_OFF(address);
    words[5] = what;
    words[6] = cards[lan].ds;
    e = call_far(&cards[lan].request, words, 7);
    if (e != 2) return e;
    while (answered == 0xFFFF && *(volatile u16 far *)MK_FP(0x40, 0x6C) - from < 90) ;   /* (it answers later) */
    return answered;
}

int mac_open(void)
{
    static u8 far *facts;
    static u8 all[6] = { 3, 0, 0, 0, 0, 1 };
    if (!bound) return 1;
    facts = cards[lan].c->facts;                /* size, kind (16), address (16), its present one (16), ... */
    _fmemcpy(my_mac, facts + 2 + 16 + 2 + 16, 6);
    link_speed = (u16)(D(facts + 2 + 16 + 2 + 16 + 16 + 4 + 2 + 2) / 100000);
    request(4, 0, 0);               /* open it (it may be open already) */
    request(14, 128, 0);            /* so much of a frame is shown before it is fetched */
    request(8, 0, all);             /* the address NetBIOS's questions go to */
    return request(7, 3, 0);            /* what is for us, and what is for all */
}

/* ---- in ---- */

extern u16 lock(void);
#pragma aux lock = "pushf" "pop ax" "cli" value [ax];
extern void unlock(u16 flags);
#pragma aux unlock = "push ax" "popf" parm [ax];

/** @brief Whose frame is it? @param id the card's number at PROTMAN @return CARDS: nobody's we know */
static u8 card_of(u16 id)
{
    u8 c;
    if (lans == 1) return 0;
    for (c = 0; c < lans && cards[c].id != id; c++) ;
    return c < lans ? c : CARDS;
}

/** @brief A buffer for a frame, FRAMES: none is free */
static u8 take_buffer(void)
{
    u16 flags = lock();
    u8 i;
    for (i = 0; i < FRAMES && frames[i].used; i++) ;
    if (i < FRAMES) frames[i].used = 1;
    unlock(flags);
    return i;
}

/** @brief It is full now */
static void has_come(u8 i, u8 c, u16 n)
{
    u16 flags = lock();
    frames[i].length = n;
    frames[i].lan = c;
    frames[i].next = 0xFF;
    if (last == 0xFF) first = i; else frames[last].next = i;
    last = i;
    again = 1;
    unlock(flags);
}

/** @brief A frame is there (at interrupt time). @param a our segment, its flag, its beginning, how much of it that is, its whole length, the card */
u16 come_in(u16 far *a)
{
    const u8 far *d = *(const u8 far * far *)(a + 3);
    u16 n = a[6], here = a[5];
    u8 i, c = card_of(a[7]);
    struct card *k = cards + c;
    if (!n) n = here;
    if (c == CARDS || here < 17 || d[14] != 0xF0 || d[12] > 5 || n > sizeof frames[0].d || n < 17) return 3;  /* (not ours) */
    if ((i = take_buffer()) == FRAMES) return 4;        /* no room: it will come again */
    if (here >= n) _fmemcpy(frames[i].d, d, n);
    else {
        k->where.n = 1;
        k->where.one[0].kind = 2;
        k->where.one[0].zero = 0;
        k->where.one[0].length = n;
        k->where.one[0].p = frames[i].d;
        k->w[0] = FP_SEG((void far *)&k->got);
        k->w[1] = FP_OFF((void far *)&k->got);
        k->w[2] = 0;
        k->w[3] = FP_SEG((void far *)&k->where);
        k->w[4] = FP_OFF((void far *)&k->where);
        k->w[5] = k->ds;
        if (call_far(&k->transfer, k->w, 6) || k->got != n) { frames[i].used = 0; return 4; }
    }
    has_come(i, c, n);
    return 0;
}

/** @brief The same from a card that has the whole frame in its own memory: our segment, its flag, a list of pieces, a number, the length, the card */
u16 chain_in(u16 far *a)
{
    const u8 far *l = *(const u8 far * far *)(a + 3);
    const u8 far *d = *(const u8 far * far *)(l + 4);
    u16 n = a[6], at = 0, k, pieces = W(l);
    u8 i, c = card_of(a[7]);
    if (c == CARDS || n < 17 || W(l + 2) < 15 || d[14] != 0xF0 || d[12] > 5 || n > sizeof frames[0].d) return 3;
    if ((i = take_buffer()) == FRAMES) return 4;
    for (l += 2; pieces--; l += 6) {
        k = W(l);
        if (at + k > n) k = n - at;
        _fmemcpy(frames[i].d + at, *(const u8 far * far *)(l + 2), k);
        at += k;
    }
    has_come(i, c, n);
    return 0;
}

u8 frame_next(void)
{
    u8 n;
    disable();
    n = first;
    if (n != 0xFF && (first = frames[n].next) == 0xFF) last = 0xFF;
    enable();
    return n;
}

u8 frame_claim(void)
{
    u8 i, n = 0xFF;
    disable();
    for (i = 0; i < FRAMES; i++) if (!frames[i].used) { frames[n = i].used = 1; frames[i].lan = lan; break; }
    enable();
    return n;
}

void frame_put(u8 n)
{
    disable();
    frames[n].next = 0xFF;
    if (last == 0xFF) first = n; else frames[last].next = n;
    last = n;
    again = 1;
    enable();
}

void frame_free(u8 n) { frames[n].used = 0; }

int frames_left(void)
{
    int i, n = 0;
    for (i = 0; i < FRAMES; i++) n += !frames[i].used;
    return n;
}

/* ---- out ---- */

#define OUTS 6
static struct {
    volatile u8 used;
    u16 nhead;
    void far *head;
    u16 n;
    struct { u8 kind, zero; u16 length; const u8 far *p; } piece[2];
    u8 h[64];
} outs[OUTS];

u16 sent(u16 far *a)
{
    u16 n = a[2];
    if (n >= 1 && n <= OUTS) outs[n - 1].used = 0;
    return 0;
}

int mac_send(const u8 *head, u16 nhead, const u8 far *a, u16 na, const u8 far *b, u16 nb)
{
    static u16 w[6];
    u16 all = nhead - 14 + na + nb, e;
    int i, k = 0;
    for (i = 0; i < OUTS && outs[i].used; i++) ;
    if (i == OUTS) return 0;            /* (as if the cable had lost it) */
    outs[i].used = 1;
    memcpy(outs[i].h, head, nhead);
    outs[i].h[12] = all >> 8;
    outs[i].h[13] = (u8)all;
    outs[i].nhead = nhead;
    outs[i].head = outs[i].h;
    if (na) { outs[i].piece[k].kind = 2; outs[i].piece[k].zero = 0; outs[i].piece[k].length = na; outs[i].piece[k++].p = a; }
    if (nb) { outs[i].piece[k].kind = 2; outs[i].piece[k].zero = 0; outs[i].piece[k].length = nb; outs[i].piece[k++].p = b; }
    outs[i].n = k;
    w[0] = common.id;
    w[1] = i + 1;
    w[2] = FP_SEG((void far *)&outs[i].nhead);
    w[3] = FP_OFF((void far *)&outs[i].nhead);
    w[4] = cards[lan].ds;
    e = call_far(&cards[lan].transmit, w, 5);
    if (e != 2) outs[i].used = 0;
    return e == 0 || e == 2;
}
