/**
 * @file nwlink.c
 * @brief VSERVER.386: server message blocks straight over IPX, without
 * NetBIOS ("direct hosting": ARCHITECTURE.md 12.27 and 12.28), through
 * NWLINK.386, whose service 1 is the IPX programming interface (function in
 * BX, event control blocks with 32-bit addresses).
 *
 * Socket 0551h answers who has a name (F3h, answered F4h); at the start our
 * own is claimed there (F1h). Requests come to socket 0550h. IPX loses and
 * repeats packets, so the messages' headers have a connection's number (18)
 * and a sequence number (20): a request with the last number once more gets
 * the last reply once more, one still being worked on "busy" (2/17); number
 * 0 is outside the sequence (the parts of a WRITE MULTIPLEXED but the last,
 * READ MULTIPLEXED). The first request, NEGOTIATE, has number 1, connection
 * 0 and both names behind it.
 *
 * A session here is one of main.c's: it waits for a packet where the others
 * have a receive under way, and packets that come too early stay in their
 * event control block.
 */
#include "srv.h"

void __cdecl nwlink_call(struct vregs *r);
void __cdecl nwlink_version(struct vregs *r);
extern vu32 p_nw_event;

#define SOCK_SMB    0x5005              /* 0550h, as it lies in memory */
#define SOCK_NAME   0x5105
#define SOCK_BROWSE 0x5305
#define NRECV       12                  /* packets received ahead */
#define NNAME       2
#define NOUT        6
#define PACKET      1500

#pragma pack(1)
/** @brief An event control block. */
struct ecb {
    vu32 link, esr;
    volatile vu8 inuse;
    vu8 done;
    vu16 socket;
    vu8 work[16];
    vu8 imm[6];                         /* the next machine's address */
    vu16 nfrag;
    vu32 at; vu16 n;                    /* the header */
    vu32 at2; vu16 n2;                  /* the data */
};
/** @brief An IPX header; numbers high byte first. */
struct ipx {
    vu16 sum;
    vu8 len[2], hops, type;
    vu8 to[12], from[12];               /* network (4), node (6), socket (2) */
};
#pragma pack()

/** @brief A packet to be received: one fragment. */
struct in {
    struct ecb e;
    vu32 order;                         /* when it came (0: not yet) */
    struct ipx h;
    vu8 d[PACKET];
};
/** @brief A packet of our own that is no session's. */
struct out {
    struct ecb e;
    struct ipx h;
    vu8 d[260];
};
/** @brief A session's part here. */
static struct link {
    struct ecb e;
    struct ipx h;
    vu8 addr[12], imm[6];
    vu16 cid, seq, mid;
    vu8 used;
} links[NSESS] = { 0 };

static struct pool {
    struct in in[NRECV], name[NNAME];
    struct out out[NOUT];
} *P = 0;
static vu32 order = 0, claims = 0, claim_at = 0;
static vu8 own[10] = { 1 };
static vu32 ready = 0;

static vu32 nw(vu32 fn, vu32 ax, vu32 dx, void *e)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.ebx = fn;
    r.eax = ax;
    r.edx = dx;
    r.esi = (vu32)e;
    nwlink_call(&r);
    return r.eax & 0xFF;
}

/** @brief A packet has come or gone (EAX its block; at interrupt time). */
void __cdecl nw_event(struct vregs *r)
{
    struct ecb *e = (struct ecb *)r->eax;
    if (P && (vu8 *)e >= (vu8 *)P && (vu8 *)e < (vu8 *)&P->out[0])
        ((struct in *)e)->order = ++order;
    wake();
}

static void listen(struct in *p, vu32 socket)
{
    p->order = 0;
    p->e.esr = p_nw_event;
    p->e.socket = (vu16)socket;
    p->e.nfrag = 1;
    p->e.at = (vu32)&p->h;
    p->e.n = sizeof p->h + PACKET;
    nw(4, 0, 0, &p->e);
}

/** @brief Sends n bytes at d from a socket. @param to network, node, socket */
static void put(struct ecb *e, struct ipx *h, vu32 socket, const vu8 *to, const vu8 *imm, vu32 type,
                const vu8 *d, vu32 n)
{
    zero(e, sizeof *e);
    zero(h, sizeof *h);
    h->type = (vu8)type;
    copy(h->to, to, 12);
    copy(e->imm, imm, 6);
    e->esr = p_nw_event;
    e->socket = (vu16)socket;
    e->nfrag = 2;
    e->at = (vu32)h;
    e->n = sizeof *h;
    e->at2 = (vu32)d;
    e->n2 = (vu16)n;
    nw(3, 0, 0, e);
}

static struct out *spare(void)
{
    int i;
    for (i = 0; i < NOUT; i++)
        if (!P->out[i].e.inuse)
            return &P->out[i];
    return 0;
}

static const vu8 everyone[12] = { 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 5, 0x51 };

/** @brief A name packet: what it says (F1h claimed, F4h here), to whom, both
 * names. */
static void name_packet(vu32 from, vu32 op, const vu8 *to, const vu8 *imm, vu32 type, const vu8 *a, const vu8 *b)
{
    struct out *o = spare();
    if (!o)
        return;
    zero(o->d, 68);
    o->d[32] = (vu8)op;
    o->d[33] = 1;
    if (op == 0xF4)
        o->d[34] = 1;
    copy(o->d + 36, a, 16);
    copy(o->d + 52, b, 16);
    put(&o->e, &o->h, from, to, imm, type, o->d, 68);
}

/** @brief A browser's message to all on the network. @param kind the
 * NetBIOS name's last byte */
void nw_say(const char *name, vu32 kind, const vu8 *data, vu32 n)
{
    struct out *o;
    static vu8 to[12] = { 1 };
    int i;
    if (!ready || !(o = spare()) || n > sizeof o->d - 68)
        return;
    copy(to, everyone, 12);
    to[11] = 0x53;
    zero(o->d, 68);
    o->d[32] = 0xFC;
    o->d[33] = (vu8)(kind == 0 ? 0 : 1);
    for (i = 0; i < 15; i++)
        o->d[36 + i] = *name ? *name++ : ' ';
    copy(o->d + 52, computer, 15);
    o->d[67] = 0x20;
    copy(o->d + 68, data, n);
    put(&o->e, &o->h, SOCK_BROWSE, to, to + 4, 20, o->d, 68 + n);
}

/* ---- our own questions to another server (browser.c's) ---- */

/** @brief The question: first the name's address is asked for, then each
 * request is sent again until its reply comes. */
static struct {
    struct ecb e;
    struct ipx h;
    int stage;                          /* 0 nothing awaited, 1 the address, 2 a reply */
    vu8 name[16], addr[12], imm[6];
    vu16 cid, seq;
    vu8 *buf;
    vu32 n, room, tries, again;
    struct ncb *ncb;                    /* (whose length and code tell the end) */
    vu32 *done;
} Q = { 0 };

static void q_end(vu32 ret)
{
    Q.stage = 0;
    Q.ncb->ret = (vu8)ret;
    *Q.done = 1;
    wake();
}

/** @brief Asks for a server's address. @param name 16 bytes; the end shows in
 * n and *done, as for an NCB */
void nw_ask(const char *name, struct ncb *n, vu32 *done)
{
    copy(Q.name, name, 16);
    Q.ncb = n;
    Q.done = done;
    *done = 0;
    Q.cid = Q.seq = 0;
    Q.tries = 0;
    Q.again = ticks();
    Q.stage = 1;
    wake();
}

/** @brief Sends a request and waits for its reply, which goes to buf too. */
void nw_ask_send(vu8 *buf, vu32 n, vu32 room)
{
    Q.buf = buf;
    Q.room = room;
    Q.seq++;
    w16(buf + 18, Q.cid);
    w16(buf + 20, Q.seq);
    if (!Q.cid) {                       /* the first: both names behind it */
        copy(buf + n, computer, 15);
        buf[n + 15] = 0;
        copy(buf + n + 16, Q.name, 16);
        n += 32;
    }
    Q.n = n;
    *Q.done = 0;
    Q.tries = 0;
    Q.again = ticks();
    Q.stage = 2;
    wake();
}
/** @brief The next part of a reply is awaited. */
void nw_ask_more(void)
{
    *Q.done = 0;
    Q.tries = 9;
    Q.again = ticks() + 5000;
    Q.stage = 2;
}

/** @brief The question is over: what still comes is dropped. */
void nw_ask_end(void)
{
    Q.stage = 0;
    zero(Q.addr, 12);
}

static void q_work(void)
{
    if (!Q.stage || (int)(ticks() - Q.again) < 0 || Q.e.inuse)
        return;
    if (Q.tries++ >= (Q.stage == 1 ? 5u : 10u)) {
        q_end(5);
        return;
    }
    Q.again = ticks() + (Q.stage == 1 ? 500 : 1000);
    if (Q.stage == 1)
        name_packet(SOCK_SMB, 0xF3, everyone, everyone + 4, 20, Q.name, (vu8 *)computer);
    else
        put(&Q.e, &Q.h, SOCK_SMB, Q.addr, Q.imm, 4, Q.buf, Q.n);
}

/** @brief An answer to us. @return 0 when it came before it was waited for */
static int q_answer(const struct in *p, vu32 n)
{
    if (n >= 68 && p->d[32] == 0xF4 && r32(p->d) != 0x424D53FF) {
        if (Q.stage == 1 && same_bytes(p->d + 36, Q.name, 15)) {
            copy(Q.addr, p->h.from, 10);
            Q.addr[10] = 5;
            Q.addr[11] = 0x50;
            copy(Q.imm, p->e.imm, 6);
            q_end(0);
        }
        return 1;
    }
    if (n < 35 || !Q.done || !same_bytes(p->h.from, Q.addr, 10) || r16(p->d + 20) != Q.seq)
        return 1;
    if (p->d[5] == ERRSRV && r16(p->d + 7) == 17) {     /* busy: time given */
        Q.tries = 0;
        return 1;
    }
    if (Q.stage != 2)
        return 0;
    Q.cid = (vu16)r16(p->d + 18);
    if (n > Q.room)
        n = Q.room;
    copy(Q.buf, p->d, n);
    Q.ncb->len = (vu16)n;
    q_end(0);
    return 1;
}

/* ---- sessions ---- */

static struct link *link_of(struct sess *s) { return &links[s - T->sess]; }

/** @brief A session's message goes out. */
void nw_send(struct sess *s, const vu8 *buf, vu32 n)
{
    struct link *l = link_of(s);
    put(&l->e, &l->h, SOCK_SMB, l->addr, l->imm, 4, buf, n);
}

/** @brief A session over IPX is over. */
void nw_gone(struct sess *s)
{
    struct link *l = link_of(s);
    if (l->e.inuse)
        nw(6, 0, 0, &l->e);             /* cancel */
    l->used = 0;
    l->cid = 0;
}

/** @brief An answer that is only an error. */
static void refuse(const struct in *p, vu32 err)
{
    struct out *o = spare();
    if (!o)
        return;
    copy(o->d, p->d, 32);
    o->d[5] = (vu8)err;
    o->d[6] = 0;
    w16(o->d + 7, err >> 16);
    o->d[9] |= 0x80;
    zero(o->d + 32, 3);
    put(&o->e, &o->h, SOCK_SMB, p->h.from, p->e.imm, 4, o->d, 35);
}

static int is_us(const vu8 *name)
{
    int i;
    for (i = 0; i < 15; i++)
        if (up(name[i]) != computer[i])
            return 0;
    return 1;
}

/** @brief A NEGOTIATE without a connection: a session for it. */
static struct sess *accept(struct in *p, vu32 n)
{
    static vu8 gen = 0;
    struct sess *s;
    struct link *l;
    int i;
    if (p->d[4] != 0x72 || n < 32 + 3 + 32)
        return 0;
    if (!is_us(p->d + n - 16))
        return 0;
    for (i = 0; i < NSESS; i++)         /* the client once more: it was started again */
        if (links[i].used && same_bytes(links[i].addr, p->h.from, 12))
            hangup(&T->sess[i]);
    if (!(s = sess_new()))
        return 0;
    l = link_of(s);
    zero(l, sizeof *l);
    l->used = 1;
    gen = (vu8)(gen % 255 + 1);
    l->cid = (vu16)((s - T->sess) + 1 | gen << 8);
    copy(l->addr, p->h.from, 12);
    copy(l->imm, p->e.imm, 6);
    s->ipx = 1;
    s->lana = NIPX;
    sess_begin(s, p->d + n - 32);
    s->maxbuf = IPXBUF;
    return s;
}

/**
 * @brief A packet for a session.
 * @return 0 when it has to wait: the session is not ready for it
 */
static int request(struct in *p)
{
    vu32 n = p->h.len[0] << 8 | p->h.len[1], cid, seq;
    struct sess *s = 0;
    struct link *l = 0;
    int i;
    if (p->e.done || n < 30 + 35 || n > 30 + PACKET)
        return 1;
    n -= 30;
    if (r32(p->d) != 0x424D53FF || (p->d[9] & 0x80))
        return q_answer(p, n);
    cid = r16(p->d + 18);
    seq = r16(p->d + 20);
    for (i = 0; i < NSESS; i++) {
        l = &links[i];
        if (l->used && same_bytes(l->addr, p->h.from, 12)
                && (cid ? l->cid == cid : l->seq == seq && l->mid == r16(p->d + 30))) {
            s = &T->sess[i];
            break;
        }
    }
    if (!s) {
        if (cid) {
            refuse(p, ERR(ERRSRV, 16)); /* no such connection */
            return 1;
        }
        if (!(s = accept(p, n)))
            return 1;
        l = link_of(s);
    } else if (s->closing)
        return 1;
    else if (seq && seq == l->seq) {    /* this one again: its reply got lost, or it waits */
        if (s->op == OP_RECV && s->txlen)
            send_reply(s, s->txlen);
        else if (s->op == OP_WAIT)
            refuse(p, ERR(ERRSRV, 17));
        return 1;
    } else if (seq && seq != (l->seq + 1 & 0xFFFF) && !(l->seq == 0xFFFF && seq == 1))
        return 1;                       /* (an old one) */
    if (s->op != OP_RECV)
        return 0;
    copy(s->rx, p->d, n);
    w16(s->rx + 18, l->cid);
    if (seq) {
        l->seq = (vu16)seq;
        l->mid = (vu16)r16(p->d + 30);
        s->txlen = 0;
    }
    s->n.len = (vu16)n;
    s->n.ret = 0;
    s->done = 1;
    session_event(s);
    return 1;
}

/** @brief A question for a name. */
static void question(const struct in *p)
{
    vu32 n = p->h.len[0] << 8 | p->h.len[1];
    if (p->e.done || n < 98 || same_bytes(p->h.from, own, 10))
        return;
    if ((p->d[32] == 0xF3 || p->d[32] == 0xF1) && is_us(p->d + 36))
        name_packet(SOCK_NAME, 0xF4, p->h.from, p->e.imm, 4, p->d + 36, p->d + 52);
}

/** @brief The loop's part: what has come, in its order; what has gone. */
void nw_work(void)
{
    int i, nheld = 0;
    vu32 past = 0;
    if (!ready)
        return;
    if (claims < 5 && (int)(ticks() - claim_at) >= 0) {
        name_packet(SOCK_SMB, 0xF1, everyone, everyone + 4, 20, (vu8 *)computer, (vu8 *)computer);
        claim_at = ticks() + 500;
        if (++claims == 5)
            browser_up(NIPX);
    }
    for (i = 0; i < NSESS; i++)
        if (links[i].used && T->sess[i].op == OP_SEND && !links[i].e.inuse && links[i].e.nfrag) {
            T->sess[i].n.ret = 0;
            T->sess[i].done = 1;
            session_event(&T->sess[i]);
        }
    q_work();
    for (;;) {                          /* the oldest first */
        struct in *p = 0;
        for (i = 0; i < NRECV; i++)
            if (!P->in[i].e.inuse && P->in[i].order > past && (!p || P->in[i].order < p->order))
                p = &P->in[i];
        if (!p)
            break;
        past = p->order;
        if (request(p))
            listen(p, SOCK_SMB);
        else if (++nheld >= NRECV - 2)
            listen(p, SOCK_SMB);        /* (too many waiting: it will come again) */
    }
    for (i = 0; i < NNAME; i++)
        if (!P->name[i].e.inuse && P->name[i].order) {
            question(&P->name[i]);
            listen(&P->name[i], SOCK_NAME);
        }
}

/** @brief At Init_Complete: the sockets. */
void nw_init(void)
{
    struct vregs r;
    int i;
    zero(links, sizeof links);
    zero(&r, sizeof r);
    nwlink_version(&r);
    if ((r.eflags & VF_CF) || !(r.eax & 0xFFFF))
        return;                         /* no NWLINK.386 */
    if (!(P = (struct pool *)_HeapAllocate(sizeof *P, HEAPZERO)))
        return;
    if (nw(0, 0xFF, SOCK_SMB, 0) || nw(0, 0xFF, SOCK_NAME, 0)) {
        dbg("SRV ipx sockets\r\n");
        return;
    }
    nw(9, 0, 0, own);                   /* our network and node */
    for (i = 0; i < NRECV; i++)
        listen(&P->in[i], SOCK_SMB);
    for (i = 0; i < NNAME; i++)
        listen(&P->name[i], SOCK_NAME);
    ready = 1;
    dbg("SRV ipx\r\n");
}

/** @brief Windows ends. */
void nw_end(void)
{
    if (!ready)
        return;
    ready = 0;
    nw(1, 0, SOCK_SMB, 0);              /* close: what listens there is cancelled */
    nw(1, 0, SOCK_NAME, 0);
}
