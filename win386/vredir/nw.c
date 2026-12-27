/**
 * @file nw.c
 * @brief VREDIR.386's other transport: server message blocks straight over
 * IPX, without NetBIOS (ARCHITECTURE.md 12.27, 12.29), through NWLINK.386,
 * whose service 1 is the IPX programming interface.
 *
 * It counts as a LANA of its own (NIPX). Socket 0552h: a server's address is
 * asked for by its name (F3h to socket 0551h of everyone, answered F4h), then
 * requests go to its socket 0550h, one at a time. A packet may get lost: a
 * request is sent again until its answer comes. Bytes 18 (the connection,
 * given by the server) and 20 (a number, one more each time) of a message's
 * header let the server tell a repeated request from a new one; what does no
 * harm twice (reads and writes at a given place, searches) has the number 0.
 * Socket 0553h: messages to mailslots, to everyone. Socket 0554h: messages
 * to users (message.c).
 *
 * NWLINK calls back at interrupt time; as for NCBs (nb.c) that only puts the
 * packet into the list a global event works off.
 */
#include "vr.h"

#define SOCK_SMB    0x5005              /* 0550h, as it lies in memory */
#define SOCK_NAME   0x5105
#define SOCK_CLIENT 0x5205
#define SOCK_MAIL   0x5305
#define SOCK_USER   0x5405
#define PACKET      1500
#define NRECV       10                  /* packets received ahead: replies, */
#define NMAIL       4                   /* mailslots, */
#define NUSER       3                   /* messages to users */
#define MSGNW       0x0596              /* a message's size */
#define MSGROUTED   0x0222              /* the same behind a router */
#define TICK        50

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

/** @brief A packet: x first, for nb.c's list; the data right after the header. */
struct pkt {
    struct xncb x;
    struct ecb e;
    struct ipx h;
};
struct inpkt {
    struct pkt p;
    vu8 d[PACKET];
};
struct outpkt {
    struct pkt p;
    vu8 d[600];
};
#pragma pack()

/** @brief A session's part here. */
struct link {
    struct pkt tx;
    struct vc *vc;
    vu8 addr[12], imm[6];
    vu8 calling, id;                    /* the address is asked for; the question's number */
    vu8 busy;                           /* tx is under way */
    vu16 cid, seq;
    struct req *cur, *txq, *wait;       /* the one being asked, the one tx belongs to, those that wait */
    struct req *more;                   /* a transaction with more to come */
    vu32 n, tries, due, since;          /* due: when to send again; since: when the address was asked for */
    vu32 part, parts;                   /* of a WRITE MULTIPLEXED: which of how many in this round, */
    vu32 set;                           /* a bit for each of the write's parts that is in it */
    vu8 again;                          /* not the first round: those that got lost */
};

int nw_ready = 0;
static struct inpkt *in = 0;
static vu8 own[10] = { 1 };
static vu8 next_id = 1;
static vu32 ticking = 0;
static const vu8 all[12] = { 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 5, 0x51 };

static void __cdecl tick(struct event *e, struct ioreq *p);
static struct event tick_event = { 0, 0, 0, tick, 0, 0 };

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

static int eq(const vu8 *a, const vu8 *b, vu32 n)
{
    while (n && *a == *b)
        a++, b++, n--;
    return !n;
}

/** @brief A packet has come or gone (EAX its event control block; at
 * interrupt time). */
void __cdecl nw_esr(struct vregs *r)
{
    struct vregs q;
    q.ebx = r->eax - (vu32)&((struct pkt *)0)->e;
    nb_post(&q);
}

static void start_tick(void)
{
    if (ticking || !nw_ready)
        return;
    ticking = 1;
    ifs_sched_event(&tick_event, TICK);
}

static void listen(struct inpkt *i, vu32 socket)
{
    i->p.x.ended = 0;
    zero(&i->p.e, sizeof i->p.e);
    i->p.e.esr = p_nw_esr;
    i->p.e.socket = (vu16)socket;
    i->p.e.nfrag = 1;
    i->p.e.at = (vu32)&i->p.h;
    i->p.e.n = sizeof i->p.h + PACKET;
    nw(4, 0, 0, &i->p.e);
}

/** @brief Sends n bytes at d. @param to network, node, socket @param imm the
 * next machine @param type 4, or 14h to pass routers */
static void put(struct pkt *p, vu32 socket, const vu8 *to, const vu8 *imm, vu32 type, const vu8 *d, vu32 n)
{
    p->x.ended = 0;
    zero(&p->e, sizeof p->e);
    zero(&p->h, sizeof p->h);
    p->h.type = (vu8)type;
    copy(p->h.to, to, 12);
    copy(p->e.imm, imm, 6);
    p->e.esr = p_nw_esr;
    p->e.socket = (vu16)socket;
    p->e.nfrag = 2;
    p->e.at = (vu32)&p->h;
    p->e.n = sizeof p->h;
    p->e.at2 = (vu32)d;
    p->e.n2 = (vu16)n;
    nw(3, 0, 0, &p->e);
}

static void gone(struct xncb *x) { mfree(x); }

/** @brief Sends a packet of its own. */
static void put_copy(vu32 socket, const vu8 *to, const vu8 *imm, vu32 type, const vu8 *d, vu32 n)
{
    struct outpkt *o;
    if (n > sizeof o->d || !(o = alloc(sizeof *o)))
        return;
    o->p.x.fn = gone;
    copy(o->d, d, n);
    put(&o->p, socket, to, imm, type, o->d, n);
}

/** @brief A question for a name (F3h), or its answer (F4h). @param want,
 * from names, 16 bytes each */
static void name_packet(vu32 socket, const vu8 *to, const vu8 *imm, vu32 type, vu32 op, vu32 id, const char *want,
                        const char *from)
{
    vu8 d[68];
    zero(d, sizeof d);
    d[32] = (vu8)op;
    d[33] = 1;
    d[34] = (vu8)id;
    copy(d + 36, want, 16);
    copy(d + 52, from, 16);
    put_copy(socket, to, imm, type, d, sizeof d);
}

static vu32 new_id(void)
{
    if (!++next_id)
        next_id = 1;
    return next_id;
}

/* ---- sessions: calling a server ---- */

static void ask_name(struct link *l)
{
    char want[16], from[16];
    nb_name16(want, l->vc->server, 0x20);
    nb_name(NAME_COMPUTER, from);
    name_packet(SOCK_CLIENT, all, all + 4, l->tries ? 0x14 : 4, 0xF3, l->id, want, from);
    l->tries++;
    l->due = ticks() + 500;
    start_tick();
}

static void sent_part(struct xncb *x);

/** @brief Looks for vc's server, along with nb_call's NetBIOS calls. */
void nw_find(struct vc *vc)
{
    struct link *l = vc->nw;
    if (!nw_ready || (!l && !(l = alloc(sizeof *l))))
        return;
    vc->nw = l;
    l->vc = vc;
    l->tx.x.fn = sent_part;
    l->tx.x.ctx = l;
    l->id = (vu8)new_id();
    l->calling = 1;
    l->since = ticks();
    l->tries = 0;
    vc->calls++;
    ask_name(l);
}

#define GRACE 150                       /* ms a server has to be preferred */
int nw_asking(struct vc *vc)
{
    return vc->nw && vc->nw->calling && ticks() - vc->nw->since < GRACE;
}

/** @brief The question is over. */
void nw_found(struct vc *vc)
{
    if (vc->nw && vc->nw->calling) {
        vc->nw->calling = 0;
        vc->calls--;
        ifs_wakeup(vc);
    }
}

/** @brief A server has answered: that is the session, unless there is one. */
static void answer(const struct inpkt *i)
{
    struct vc *vc;
    struct link *l;
    char want[16];
    for (vc = vcs; vc; vc = vc->next) {
        l = vc->nw;
        if (!l || !l->calling || l->id != i->d[34])
            continue;
        nb_name16(want, vc->server, 0x20);
        if (!eq(i->d + 36, (vu8 *)want, 15))
            continue;
        if (vc->state == VC_CALLING) {
            copy(l->addr, i->p.h.from, 10);
            *(vu16 *)(l->addr + 10) = SOCK_SMB;
            copy(l->imm, i->p.e.imm, 6);
            l->cid = l->seq = 0;
            l->cur = l->wait = l->more = 0;
            vc->state = VC_UP;
            vc->ipx = 1;
            vc->lana = NIPX;
            vc->dialect = DIA_NONE;
            dbg("VR ipx "); dbg(vc->server); dbg("\r\n");
        }
        nw_found(vc);
        nb_held(vc);
        return;
    }
}

/** @brief The largest message for vc's server. */
vu32 nw_size(struct vc *vc)
{
    return r32(vc->nw->addr) && r32(vc->nw->addr) != r32(own) ? MSGROUTED : MSGNW;
}

/* ---- requests ---- */

/** @brief Has a request a number of its own? Not what may be done twice:
 * attributes, READ, WRITE, CHECK DIRECTORY, SEEK, READ MULTIPLEXED, IOCTL, disk
 * space, SEARCH; a server refuses those with one. */
static int numbered(vu32 cmd)
{
    static const vu8 without[] = { 0x08, 0x09, 0x0A, 0x0B, 0x10, 0x12, 0x1B, 0x27, 0x80, 0x81 };
    int i;
    for (i = 0; i < sizeof without; i++)
        if (without[i] == cmd)
            return 0;
    return 1;
}
static void next_number(struct link *l)
{
    if (!++l->seq)
        l->seq = 1;
}

/** @brief The write's part that is number k of this round. */
static vu32 part_of(struct link *l, vu32 k)
{
    vu32 i;
    for (i = 0; i < 31; i++)
        if (l->set >> i & 1 && !k--)
            break;
    return i;
}

/** @brief Puts part l->part of a WRITE MULTIPLEXED together. Every part but
 * the last has a bit; the last one's answer has those that came. (In a round
 * for lost ones the last has a bit, too: as Microsoft's.) */
static void write_part(struct link *l, struct req *q)
{
    vu32 room = q->vc->maxbuf - 60, at = part_of(l, l->part) * room, n = q->rawmax - at;
    vu8 *t = q->tx, *w = t + 33;
    int last = l->part + 1 == l->parts;
    if (n > room)
        n = room;
    t[32] = 12;
    zero(w, 27);
    w16(w, q->want);                    /* the file */
    w16(w + 2, q->rawmax);
    w32(w + 6, q->rawat + at);
    w16(w + 14, 0x80);
    w32(w + 16, last && !l->again ? 0 : 1 << l->part);
    w16(w + 20, n);
    w16(w + 22, 60);
    w16(w + 24, n + 1);
    copy(t + 60, q->raw + at, n);
    w16(t + 20, last ? l->seq : 0);
    l->n = 60 + n;
}

/** @brief The answer to a round: which parts came.
 * @return 0: all; else another round, for the rest, is ready */
static int lost_parts(struct link *l, vu32 came)
{
    vu32 k, set = 0, n = 0;
    for (k = 0; k < l->parts; k++)      /* (the numbered one came: it was answered) */
        if (k + 1 < l->parts && !(came >> k & 1)) {
            set |= 1 << part_of(l, k);
            n++;
        }
    if (!n)
        return 0;
    l->set = set;
    l->parts = n;
    l->part = 0;
    l->again = 1;
    next_number(l);
    return 1;
}

/** @brief Sends the request (once more). */
static void transmit(struct link *l)
{
    struct req *q = l->cur;
    if (l->busy)
        return;                         /* (it will be looked at when that has gone) */
    if (l->parts)
        write_part(l, q);
    q->sent = 0;
    l->txq = q;
    l->busy = 1;
    put(&l->tx, SOCK_CLIENT, l->addr, l->imm, 4, q->tx, l->n);
}

/** @brief The next request, when there is nothing under way. */
static void go(struct link *l)
{
    struct req *q = l->more ? l->more : l->wait;
    vu8 *m;
    if (l->cur || l->busy || !q)
        return;
    if (q == l->more) {
        l->more = 0;
        tr_more(q);
    } else
        l->wait = q->wait;
    l->cur = q;
    m = q->tx;
    l->n = q->txlen;
    w16(m + 18, l->cid);
    if (numbered(q->cmd))
        next_number(l);
    w16(m + 20, numbered(q->cmd) ? l->seq : 0);
    w16(m + 22, 0);
    if (!l->cid && l->n + 32 <= TXSIZE) {       /* the first: both names behind it */
        nb_name(NAME_COMPUTER, (char *)m + l->n);
        nb_name16((char *)m + l->n + 16, l->vc->server, 0x20);
        l->n += 32;
    }
    l->part = l->parts = 0;
    l->again = 0;
    if (q->cmd == 0x1E) {
        l->parts = (q->rawmax + l->vc->maxbuf - 61) / (l->vc->maxbuf - 60);
        l->set = (1 << l->parts) - 1;
    }
    l->tries = 0;
    l->due = ticks() + 250;
    transmit(l);
    start_tick();
}

/** @brief A request's message goes out, after those before it have been answered. */
void nw_send(struct req *q)
{
    struct link *l = q->vc->nw;
    struct req **pp;
    q->noreply = 0;                     /* (everything is answered here) */
    q->sent = 0;
    q->wait = 0;
    for (pp = &l->wait; *pp; pp = &(*pp)->wait) ;
    *pp = q;
    go(l);
}

/** @brief A packet of l's has gone. */
static void sent_part(struct xncb *x)
{
    struct link *l = (struct link *)x->ctx;
    struct req *q = l->txq;
    l->busy = 0;
    l->txq = 0;
    if (q && q == l->cur && l->part + 1 < l->parts) {
        l->part++;
        transmit(l);
        return;
    }
    if (q) {
        q->sent = 1;
        rq_over(q);
    }
    go(l);
}

/** @brief The session is over: what waited has not gone and will not. */
void nw_drop(struct vc *vc)
{
    struct link *l = vc->nw;
    struct req *q;
    vc->ipx = 0;
    if (l->cur && l->cur != l->txq)
        l->cur->sent = 1;
    for (q = l->wait; q; q = q->wait)
        q->sent = 1;
    if (l->more)
        l->more->sent = 1;
    l->cur = l->wait = l->more = 0;
    l->part = l->parts = 0;
}

int nw_busy(struct vc *vc) { return vc->nw && vc->nw->busy; }

/** @brief A part of what a READ MULTIPLEXED asked for. Those that come in
 * order are taken; after one that is missing the rest is asked for anew.
 * @return 1: all is here, m says so in place of an answer */
static int read_part(struct link *l, struct req *q, vu8 *m, vu32 *n)
{
    vu32 at, total, k, off;
    if (m[5])
        return 1;
    if (m[32] < 8 || *n < 51)
        return 1;                       /* (rq_reply finds that) */
    at = r32(m + 33) - q->rawat;
    total = r16(m + 37);
    k = r16(m + 45);
    off = r16(m + 47);
    if (off + k > *n)
        return 0;
    if (total > q->rawmax)
        total = q->rawmax;
    if (at <= q->rawgot && at + k > q->rawgot && at + k <= q->rawmax) {
        copy(q->raw + at, m + off, k);
        q->rawgot = at + k;
    }
    l->tries = 0;
    l->due = ticks() + 250;
    if (q->rawgot < total)
        return 0;
    *n = 51;                            /* (the words are enough) */
    return 1;
}

/** @brief An answer from a server. */
static void reply(struct inpkt *i, vu32 n)
{
    struct vc *vc;
    struct link *l = 0;
    struct req *q;
    vu8 *m = i->d;
    int tr;
    if (n < 35 || r32(m) != 0x424D53FF || !(m[9] & 0x80))
        return;
    for (vc = vcs; vc; vc = vc->next)
        if (vc->state == VC_UP && vc->ipx && eq(vc->nw->addr, i->p.h.from, 12)
                && (!vc->nw->cid || vc->nw->cid == r16(m + 18) || (m[5] == 2 && r16(m + 7) == 16)))
            break;
    if (!vc)
        return;
    l = vc->nw;
    q = l->cur;
    if (!q || q->mid != r16(m + 30) || q->cmd != m[4] && !(q->tr && m[4] == q->cmd + 1)
            || (numbered(q->cmd) && r16(m + 20) != l->seq))
        return;                         /* (one that came twice) */
    if (m[5] == 2 && r16(m + 7) == 17) {        /* it is at work on it */
        l->tries = 0;
        l->due = ticks() + 500;
        return;
    }
    if (m[5] == 2 && r16(m + 7) == 16) {        /* it does not know us: started again */
        nb_drop(vc, E_DEVGONE);
        return;
    }
    if (!l->cid)
        l->cid = (vu16)r16(m + 18);
    if (q->cmd == 0x1B && !read_part(l, q, m, &n))
        return;
    if (q->cmd == 0x1E && !m[5] && m[32] >= 2 && lost_parts(l, r32(m + 33))) {
        l->tries = 0;
        l->due = ticks() + 250;
        transmit(l);
        return;
    }
    l->cur = 0;
    l->part = l->parts = 0;
    tr = q->tr != 0;                    /* (such a one is not gone after this: somebody waits for it) */
    vc_message(vc, m, n, 0);
    if (tr && !q->replied && vc->state == VC_UP)
        l->more = q;
    if (vc->state == VC_UP && vc->ipx)
        go(l);
}

/** @brief Now and then while something is awaited: what got no answer is
 * sent again, less and less often. */
static void user_tick(vu32 t);
static int user_waits(void);
static void __cdecl tick(struct event *e, struct ioreq *p)
{
    struct vc *vc;
    vu32 t = ticks(), k;
    int more = 0;
    (void)p;
    ticking = 0;
    if (!nw_ready)
        return;
    for (vc = vcs; vc; vc = vc->next) {
        struct link *l = vc->nw;
        if (!l)
            continue;
        if (vc->held && !nw_asking(vc)) {
            nw_found(vc);
            nb_held(vc);
        } else if (l->calling && (int)(t - l->due) >= 0) {
            if (l->tries < 5)
                ask_name(l);
            else {
                if (!vc->callerr)
                    vc->callerr = E_NOSERVER;
                nw_found(vc);
            }
        } else if (l->cur && !l->calling && (int)(t - l->due) >= 0) {
            struct req *q = l->cur;
            if (q->cmd == 0x1B && q->rawgot) {  /* (what is here is taken) */
                l->cur = 0;
                q->replied = 1;
                rq_over(q);
                go(l);
            } else if (++l->tries > 10) {
                dbg("VR ipx no answer "); dbgx(q->cmd); dbg("\r\n");
                nb_drop(vc, E_DEVGONE);
            } else {
                k = l->tries < 3 ? 250 << l->tries : 1000;
                l->due = t + k;
                if (!l->busy) {         /* (of a write the numbered part only: Microsoft's server
                                         * does not get over the others coming twice) */
                    if (l->parts)
                        l->part = l->parts - 1;
                    transmit(l);
                }
            }
        }
        more |= l->calling || l->cur;
    }
    user_tick(t);
    if (more || user_waits())
        start_tick();
    (void)e;
}

/* ---- mailslots ---- */

/** @brief A datagram to a NetBIOS name, as everyone gets it.
 * @param to the name (16 bytes) @param m the message block, n bytes */
void nw_mail(const char *to, const vu8 *m, vu32 n)
{
    vu8 *d, dest[12];
    vu32 kind = (vu8)to[15];
    if (!nw_ready || !(d = alloc(68 + n)))
        return;
    d[32] = 0xFC;
    d[33] = (vu8)(kind == 0x1D ? 2 : kind == 0x1E ? 3 : 1);
    copy(d + 36, to, 15);
    nb_name(NAME_COMPUTER, (char *)d + 52);
    copy(d + 68, m, n);
    copy(dest, all, 12);
    *(vu16 *)(dest + 10) = SOCK_MAIL;
    put_copy(SOCK_MAIL, dest, dest + 4, 0x14, d, 68 + n);
    mfree(d);
}

/** @brief A datagram: ours, when it is to this computer or its workgroup. */
static void mail(struct inpkt *i, vu32 n)
{
    char name[16];
    vu32 which, kind = i->d[33];
    if (n < 68 + 80 || i->d[32] != 0xFC || eq(i->p.h.from, own, 10))
        return;
    if (i->d[34] & 0x80)                /* (SERVER counts from 1, the redirector from 2) */
        kind++;
    nb_name(NAME_COMPUTER, name);
    which = NAME_COMPUTER;
    if (!eq(i->d + 36, (vu8 *)name, 15)) {
        nb_name(NAME_GROUP, name);
        if (!eq(i->d + 36, (vu8 *)name, 15))
            return;
        which = kind == 2 ? NAME_MASTER : kind == 3 ? NAME_ELECT : NAME_GROUP;
        if (!nb_num(NIPX, which))
            return;
    }
    mail_datagram(NIPX, which, i->d + 68, n - 68, (char *)i->d + 52);
}

/* ---- messages to users ---- */

/** @brief The one message being sent. */
static struct {
    vu32 busy, stage;                   /* US_* */
    char name[16];
    vu8 addr[12], imm[6], id;
    vu16 cid, seq;
    vu8 *b;
    vu32 n, room, tries, due;
    void *key;
} user = { 0 };
#define US_NONE     0
#define US_FIND     1
#define US_FOUND    2
#define US_ASK      3
#define US_ANSWER   4
#define US_FAILED   5

static int user_waits(void) { return user.stage == US_FIND || user.stage == US_ASK; }

static void user_send(void)
{
    if (user.stage == US_FIND) {
        char from[16];
        vu8 to[12];
        copy(to, all, 12);
        *(vu16 *)(to + 10) = SOCK_USER;
        nb_name(NAME_MESSAGE, from);
        name_packet(SOCK_USER, to, to + 4, user.tries ? 0x14 : 4, 0xF3, user.id, user.name, from);
    } else
        put_copy(SOCK_USER, user.addr, user.imm, 4, user.b, user.n);
    user.tries++;
    user.due = ticks() + (user.stage == US_FIND ? 500 : 2000);
}
static void user_tick(vu32 t)
{
    if (!user_waits() || (int)(t - user.due) < 0)
        return;
    if (user.tries < 5)
        user_send();
    else {
        user.stage = US_FAILED;
        ifs_wakeup(&user);
        ifs_wakeup(user.key);
    }
}

/** @brief Looks for a user or computer to send a message to. The caller
 * looks at nw_user_state, and ends it with nw_user_end in any case.
 * @param name 16 bytes @param key woken when it is known @return 0: there is no IPX */
int nw_user_find(const char *name, void *key)
{
    if (!nw_ready)
        return 0;
    while (user.busy)
        ifs_block(&user);
    user.busy = 1;
    user.key = key;
    copy(user.name, name, 16);
    user.id = (vu8)new_id();
    user.cid = (vu16)(0x100 | user.id);
    user.seq = 0;
    user.tries = 0;
    user.stage = US_FIND;
    user_send();
    start_tick();
    return 1;
}
int nw_user_state(void)
{
    return user.stage == US_FOUND ? 1 : user.stage == US_FIND && nw_ready ? 0 : -1;
}
/** @brief A request (n bytes at b) and its answer, there too.
 * @return its length, 0 none came */
vu32 nw_user_ask(vu8 *b, vu32 n, vu32 room)
{
    w16(b + 18, user.cid);
    w16(b + 20, ++user.seq);
    user.b = b;
    user.n = n;
    user.room = room;
    user.tries = 0;
    user.stage = US_ASK;
    user_send();
    start_tick();
    while (user.stage == US_ASK && nw_ready)
        ifs_block(&user);
    return user.stage == US_ANSWER ? user.n : 0;
}
/** @brief The message is over (F5h, when one was begun). */
void nw_user_end(void)
{
    if (user.seq) {
        vu8 d[33];
        zero(d, sizeof d);
        w32(d, 0x424D53FF);
        d[4] = 0xD0;
        w16(d + 18, user.cid);
        w16(d + 20, user.seq + 1);
        d[32] = 0xF5;
        put_copy(SOCK_USER, user.addr, user.imm, 4, d, sizeof d);
    }
    user.stage = US_NONE;
    user.busy = 0;
    ifs_wakeup(&user);
}

/** @brief A packet for users' messages: a question for a name, the answer to
 * ours, a request, its answer. */
static void user_packet(struct inpkt *i, vu32 n)
{
    vu8 *d = i->d;
    if (eq(i->p.h.from, own, 10))
        return;
    if (n >= 68 && r32(d) != 0x424D53FF) {
        if (d[32] == 0xF3 && message_ours((char *)d + 36))
            name_packet(SOCK_USER, i->p.h.from, i->p.e.imm, 4, 0xF4, d[34], (char *)d + 36, (char *)d + 52);
        else if (d[32] == 0xF4 && user.stage == US_FIND && d[34] == user.id && eq(d + 36, (vu8 *)user.name, 16)) {
            copy(user.addr, i->p.h.from, 12);
            copy(user.imm, i->p.e.imm, 6);
            user.stage = US_FOUND;
            ifs_wakeup(user.key);
        }
        return;
    }
    if (n < 33 || r32(d) != 0x424D53FF)
        return;
    if (n >= 35 && (d[9] & 0x80)) {
        if (user.stage == US_ASK && eq(i->p.h.from, user.addr, 12) && r16(d + 18) == user.cid && r16(d + 20) == user.seq) {
            user.n = n < user.room ? n : user.room;
            copy(user.b, d, user.n);
            user.stage = US_ANSWER;
            ifs_wakeup(&user);
        }
        return;
    }
    n = message_packet(d, n, i->p.h.from);
    if (n)
        put_copy(SOCK_USER, i->p.h.from, i->p.e.imm, 4, d, n);
}

/* ---- start and end ---- */

/** @brief A packet has come (an event). */
static void came(struct xncb *x)
{
    struct inpkt *i = (struct inpkt *)x;
    vu32 n = i->p.h.len[0] << 8 | i->p.h.len[1], socket = (vu32)x->ctx;
    if (!nw_ready)
        return;
    if (!i->p.e.done && n >= 30 + 33 && n <= 30 + PACKET) {
        n -= 30;
        if (socket == SOCK_MAIL)
            mail(i, n);
        else if (socket == SOCK_USER)
            user_packet(i, n);
        else if (n >= 68 && i->d[32] == 0xF4 && r32(i->d) != 0x424D53FF)
            answer(i);
        else
            reply(i, n);
    }
    listen(i, socket);
}

/** @brief At Init_Complete: the sockets. @return 0: there is no IPX here */
int nw_start(void)
{
    static const vu16 sockets[] = { SOCK_CLIENT, SOCK_MAIL, SOCK_USER };
    struct vregs r;
    int i;
    nw_ready = 0;
    ticking = 0;
    zero(&user, sizeof user);
    if (up(*setting("DirectHost", "yes")) == 'N')
        return 0;
    zero(&r, sizeof r);
    nwlink_version(&r);
    if ((r.eflags & VF_CF) || !(r.eax & 0xFFFF))
        return 0;                       /* no NWLINK.386 */
    in = alloc((NRECV + NMAIL + NUSER) * sizeof *in);
    if (!in)
        return 0;
    for (i = 0; i < 3; i++)
        if (nw(0, 0xFF, sockets[i], 0)) {
            dbg("VR ipx sockets\r\n");
            while (i--)
                nw(1, 0, sockets[i], 0);
            mfree(in);
            return 0;
        }
    nw(9, 0, 0, own);                   /* our network and node */
    nw_ready = 1;
    for (i = 0; i < NRECV + NMAIL + NUSER; i++) {
        vu32 s = sockets[i < NRECV ? 0 : i < NRECV + NMAIL ? 1 : 2];
        in[i].p.x.fn = came;
        in[i].p.x.ctx = (void *)s;
        listen(&in[i], s);
    }
    dbg("VR ipx\r\n");
    return 1;
}

/** @brief Windows ends. */
void nw_stop(void)
{
    if (!nw_ready)
        return;
    nw_ready = 0;
    nw(1, 0, SOCK_CLIENT, 0);           /* close: what listens there is cancelled */
    nw(1, 0, SOCK_MAIL, 0);
    nw(1, 0, SOCK_USER, 0);
}
