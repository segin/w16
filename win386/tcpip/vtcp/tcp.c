/**
 * @file tcp.c
 * @brief VTCP.386: TCP connections (ARCHITECTURE.md 12.33): the state
 * machine, sending and receiving. RFC 793 and 1122, with the habits of the
 * one it stands in for where the other side or a client can see them.
 *
 * Everything here runs locked but for what tcb_work() calls out to.
 * Sequence numbers are kept in the machine's byte order, addresses and
 * ports in the network's.
 */
#include "tcp.h"

struct tcb *tcbs[32];
static vu32 ntcb;

#define MAXRTO 2400
#define MINRTO 3
#define TWAIT  2400                     /* TIME_WAIT, and FIN_WAIT_2 without a client */
#define TDELACK 2
#define TPUSH   5
#define TSWS    50

static vu32 bucket(vu32 a) { return ((a & 0xFF) + (a >> 8 & 0xFF) + (a >> 16 & 0xFF) + (a >> 24)) & 31; }
static vu32 least(vu32 a, vu32 b) { return a < b ? a : b; }
static vu32 most(vu32 a, vu32 b) { return a > b ? a : b; }

/** @brief The connection between two ports. */
struct tcb *tcb_find(vu32 laddr, vu16 lport, vu32 raddr, vu16 rport)
{
    struct tcb *t;
    for (t = tcbs[bucket(raddr)]; t; t = t->next)
        if (t->raddr == raddr && t->rport == rport && t->lport == lport && t->laddr == laddr) return t;
    return 0;
}

/** @brief Out of the table. */
static void unlink(struct tcb *t)
{
    struct tcb **pt;
    for (pt = &tcbs[bucket(t->raddr)]; *pt && *pt != t; pt = &(*pt)->next) ;
    if (*pt) { *pt = t->next; ntcb--; tcpstats[ts_conns]--; }
}
/** @brief A chain of kept data, away. */
static void drop(struct dblk *d) { struct dblk *n; for (; d; d = n) { n = d->next; mfree(d); } }
/** @brief One user less; a closed connection goes with its last. */
void tcb_unref(struct tcb *t)
{
    if (--t->refs || !t->closing) return;
    if (t->rce) ip.closerce(t->rce);
    ip.freeopts(&t->opt);
    drop(t->pend); drop(t->reasm); drop(t->urgq);
    mfree(t);
}

/** @brief A new connection, in the table. @return it, or 0 */
static struct tcb *tcb_new(vu32 laddr, vu16 lport, vu32 raddr, vu16 rport)
{
    struct tcb *t, *old = 0, *x, **pt;
    int i;
    if (ntcb >= 10) {                   /* (many: the oldest that only waits makes room) */
        for (i = 0; i < 32; i++) for (x = tcbs[i]; x; x = x->next)
            if (x->state == S_TIMEWAIT && !x->closing && (!old || x->trexmit < old->trexmit)) old = x;
        if (old && ntcb >= set_maxconn) tcb_close(old, T_OK, 0);
    }
    if (ntcb >= set_maxconn || !(t = alloc(sizeof *t))) return 0;
    t->laddr = laddr; t->lport = lport; t->raddr = raddr; t->rport = rport; t->refs = 1;
    ip.initopts(&t->opt);
    t->iss = first_seq(laddr, raddr, (vu32)lport << 16 | rport); t->una = t->nxt = t->max = t->end = t->iss;
    t->remmss = 536; t->mss = 536; t->ssthresh = 0xFFFFFFFF;
    t->rttvar = 60; t->rto = 30;
    t->bsdurg = set_bsdurg != 0;
    for (pt = &tcbs[bucket(raddr)]; *pt; pt = &(*pt)->next) ;
    *pt = t;
    ntcb++; tcpstats[ts_conns]++;
    return t;
}

/** @brief The way there: IP's route, our address, the segment size.
 *  @return 0: none */
static int route(struct tcb *t)
{
    vu16 mtu = 0;
    vu8 type = 0;
    vu32 src;
    RCE *r = 0;
    if (t->rce) { ip.closerce(t->rce); t->rce = 0; }
    src = ip.openrce(t->raddr, t->laddr, &r, &type, &mtu, &t->opt);
    if (!src) return 0;
    t->rce = r;
    if (!t->laddr) t->laddr = src;
    if (set_pmtu) t->opt.flags |= IPF_DF;
    else if (type & A_REMOTE && mtu > 556) mtu = 556;
    if (mtu < 88) mtu = 576;
    t->pathmss = (vu32)mtu - 20 - t->opt.len;
    t->mss = least(t->pathmss, t->remmss);
    return 1;
}
/** @brief The segment size we ask the other side for. */
static vu32 ourmss(struct tcb *t)
{
    vu16 mtu = 0;
    if (!ip.localmtu(t->laddr, &mtu) || mtu < 88) mtu = 576;
    return mtu - 20u;
}
/** @brief The window from now on: segments of the size agreed on. */
static void firstwindow(struct tcb *t)
{
    vu32 w = set_window;
    if (t->winset) return;
    if (!w) {
        w = 8192;
        if (w < 4 * t->mss) w = 4 * t->mss;
        w = (w + t->mss - 1) / t->mss * t->mss;
        while (w > 0xFFFF) w -= t->mss;
    }
    t->defwin = w;
}

/* ---- packets out ---- */

/** @brief The window to tell the other side: it never shrinks, and grows
 *         by steps worth telling. */
static vu32 window(struct tcb *t)
{
    vu32 room = t->defwin > t->pending ? t->defwin - t->pending : 0, now = t->adv - t->rcvnxt;
    if (BEFORE(t->adv, t->rcvnxt)) now = 0;
    if (room >= now + least(t->mss, t->defwin / 2)) now = room;
    t->adv = t->rcvnxt + now;
    return now > 0xFFFF ? 0xFFFF : now;
}
/** @brief Is there news about the window? Then it is told. */
void window_update(struct tcb *t)
{
    vu32 room = t->defwin > t->pending ? t->defwin - t->pending : 0, now = t->adv - t->rcvnxt;
    if (BEFORE(t->adv, t->rcvnxt)) now = 0;
    if (t->state < S_ESTAB || t->state > S_FIN2 || t->gotfin) return;
    if (room >= now + least(2 * t->mss, t->defwin / 2)) { t->needack = 1; workon(t); }
}

/** @brief A segment goes to IP. Comes and goes unlocked. @param p with its
 *         header in the machine's order but for the ports @param hl its size
 *  @param n of data */
static void segment(struct pkt *p, vu32 hl, vu32 n, vu32 dest, vu32 src, IPOPT *o, RCE *r)
{
    struct tcphdr *h = (struct tcphdr *)pkt_hdr(p);
    h->seq = swap32(h->seq); h->ack = swap32(h->ack); h->win = swap16(h->win); h->urg = swap16(h->urg);
    h->off = (vu8)(hl << 2); h->sum = 0;
    h->sum = (vu16)~cksum_end(cksum(h, hl + n, pseudo(src, dest, 6, hl + n)));
    if (ip.transmit(prot_tcp, p, p->b, hl + n, dest, src, o, r) != IP_PENDING) pkt_free(p);
}

/** @brief One segment of a connection, if there is a reason for one: data
 *         that may go, a SYN, a FIN, an acknowledgement. @return 0: nothing */
static int output(struct tcb *t, vu32 f)
{
    struct pkt *p;
    struct tcphdr *h;
    struct sreq *q;
    vu32 seq = t->nxt, n = 0, hl = 20, fl = ACK, win, usable, avail, fin = 0, k, at;
    IPOPT o;
    RCE *r;
    if (t->closing || t->state == S_CLOSED || t->state == S_LISTEN) return 0;
    if (t->rce && !t->rce->valid) route(t);
    if (t->state == S_SYNSENT || t->state == S_SYNRCVD) {
        if (t->nxt != t->iss) {
            if (!t->needack || t->state == S_SYNSENT) return 0;
            goto acknowledge;                       /* (a duplicate: ours said again) */
        }
        fl = t->state == S_SYNSENT ? SYN : SYN | ACK;
        hl = 24;
    } else if (t->state >= S_ESTAB && t->state != S_TIMEWAIT) {
        avail = BEFORE(t->nxt, t->end) ? t->end - t->nxt : 0;
        win = least(t->wnd, t->cwnd);
        usable = t->nxt - t->una < win ? win - (t->nxt - t->una) : 0;
        if (avail && t->needout) {
            n = least(least(avail, usable), t->mss);
            if (n < t->mss && n < avail && n < t->maxwnd / 2 && !t->force) {
                if (n) t->tsws = t->tsws ? t->tsws : TSWS;      /* (a silly window: later) */
                n = 0;
            } else if (n && n < t->mss && !t->nodelay && !t->force && t->nxt != t->una
                       && !(t->upvalid && BEFORE(t->nxt, t->up))) n = 0;        /* (Nagle's rule) */
            if (!n && t->force) n = 1;
            if (!n && !t->wnd && t->nxt == t->una && !t->trexmit) { t->probing = 1; t->trexmit = t->rto; }
        }
        t->force = 0;
        if (t->finq && t->nxt + n == t->end && t->needout && (n || t->nxt == t->end)) fin = FIN;
        if (!n && !fin) {
            t->needout = 0;
            if (!t->needack) return 0;
        }
    } else if (!t->needack) return 0;
acknowledge:
    p = pkt_new(hl, n);
    if (!p) { if (!t->trexmit) t->trexmit = t->rto; t->needout = 0; return 0; }    /* (again when the time is up) */
    h = (struct tcphdr *)pkt_hdr(p);
    if (hl == 24) {
        vu32 m = ourmss(t);
        vu8 *opt = (vu8 *)(h + 1);
        opt[0] = 2; opt[1] = 4; opt[2] = (vu8)(m >> 8); opt[3] = (vu8)m;
    }
    if (n) {
        for (q = t->sendq, k = 0; q && k < n; q = q->next) {
            if (UPTO(q->seq + q->size, seq + k)) continue;
            at = seq + k - q->seq;
            k += bufs_get(q->buf, at, pkt_data(p) + k, least(n - k, q->size - at));
        }
        if (seq + n == t->end) fl |= PSH;
        if (t->nxt != t->max && BEFORE(t->nxt, t->max)) tcpstats[ts_retrans]++;
        t->alive = tick; t->kacount = 0;
    }
    if (n || fin || !(fl & SYN)) { t->needack = 0; t->tdelack = 0; }
    h->sport = t->lport; h->dport = t->rport; h->seq = n || fin || fl & SYN ? seq : t->nxt; h->ack = fl & ACK ? t->rcvnxt : 0;
    h->urg = 0;
    if (t->upvalid && BEFORE(seq, t->up) && !(fl & SYN)) {
        fl |= URG;
        h->urg = (vu16)(t->up - seq - (t->bsdurg ? 0 : 1));
    }
    h->flags = (vu8)(fl | fin);
    h->win = (vu16)(fl & SYN ? least(t->defwin, 0xFFFF) : window(t));
    if (fl & SYN) t->adv = t->rcvnxt + h->win;
    if (n || fin || fl & SYN) {
        t->nxt = seq + n + (fin ? 1 : 0) + (fl & SYN ? 1 : 0);
        if (!t->rtt && !(fl & SYN) && !BEFORE(seq, t->max)) {  /* (a SYN's way is not measured) */
            t->rtt = tick ? tick : 1; t->rttseq = seq; }
        if (BEFORE(t->max, t->nxt)) t->max = t->nxt;
        if (!t->trexmit || t->probing) { t->probing = 0; t->trexmit = t->rto; }
        if (fin) {
            if (t->state == S_ESTAB) t->state = S_FIN1;
            else if (t->state == S_CLOSEWAIT) t->state = S_LASTACK;
        }
        if (fl & SYN) t->end = most(t->end - t->iss, 1) + t->iss;
    }
    tcpstats[ts_out]++;
    o = t->opt; r = t->rce;
    { vu32 d = t->raddr, s = t->laddr; unlock(f); segment(p, hl, n, d, s, &o, r); lock(); }
    return 1;
}

/** @brief A reset, for a segment nobody wants. Locked, unlocked while it
 *         goes. @param h the segment's header, in the machine's order
 *  @param len what it takes up of the sequence */
static void reset(vu32 dest, vu32 src, struct tcphdr *in, vu32 len, vu32 f)
{
    struct pkt *p;
    struct tcphdr *h;
    IPOPT o;
    RCE *r = 0;
    vu8 type;
    vu16 mtu;
    if (in->flags & RST) return;
    p = pkt_new(20, 0);
    if (!p) return;
    h = (struct tcphdr *)pkt_hdr(p);
    zero(h, sizeof *h);
    h->sport = in->dport; h->dport = in->sport; h->flags = RST;
    if (in->flags & ACK) h->seq = in->ack; else { h->ack = in->seq + len; h->flags |= ACK; }
    tcpstats[ts_rst]++; tcpstats[ts_out]++;
    unlock(f);
    ip.initopts(&o);
    if (ip.openrce(src, dest, &r, &type, &mtu, &o)) segment(p, 20, 0, src, dest, &o, r); else pkt_free(p);
    if (r) ip.closerce(r);
    lock();
}
/** @brief A reset of our own for a connection. Locked. */
static void reset_out(struct tcb *t, vu32 f)
{
    struct pkt *p;
    struct tcphdr *h;
    IPOPT o = t->opt;
    RCE *r = t->rce;
    vu32 d = t->raddr, s = t->laddr;
    if (!(p = pkt_new(20, 0))) return;
    h = (struct tcphdr *)pkt_hdr(p);
    zero(h, sizeof *h);
    h->sport = t->lport; h->dport = t->rport; h->seq = t->nxt; h->ack = t->rcvnxt; h->flags = RST | ACK;
    tcpstats[ts_rst]++; tcpstats[ts_out]++;
    unlock(f); segment(p, 20, 0, d, s, &o, r); lock();
}

/* ---- a connection's end ---- */

/** @brief It is over: the client's requests with a result, and the event if
 *         it was not the client that ended it. @param status for the requests
 *  @param ev the event's flags, 0 none */
void tcb_close(struct tcb *t, vu32 status, vu32 ev)
{
    struct sreq *s;
    struct rreq *r;
    if (t->closing) return;
    if (t->state == S_SYNSENT || t->state == S_SYNRCVD) tcpstats[ts_fails]++;
    else if (t->state == S_ESTAB || t->state == S_CLOSEWAIT) { tcpstats[ts_estab]--; if (status != T_OK) tcpstats[ts_resets]++; }
    t->closing = 1; t->trexmit = t->tsws = t->tpush = t->tdelack = t->treq = 0;
    if (t->reqdone) {
        if (t->finq && status == T_OK) later(t->reqdone, t->reqctx, T_OK, 0);
        else later(t->reqdone, t->reqctx, status, 0);
        t->reqdone = 0; ev = t->finq ? ev : 0;  /* (a connection that never was has no end) */
    }
    while ((s = t->sendq) != 0) { t->sendq = s->next; later(s->done, s->ctx, status == T_OK ? T_ABORTED : status, 0); mfree(s); }
    while ((r = t->rcvq) != 0) { t->rcvq = r->next; later(r->done, r->ctx, status == T_OK ? T_ABORTED : status, r->got); mfree(r); }
    if (ev && !t->discsaid && t->c) { t->discev = (vu8)ev; }
    unlink(t);
    if (t->c && !t->discev) { t->c->t = 0; t->c = 0; }
    workon(t);
    t->refs--;                          /* (the table's) */
}
/** @brief Cut off, by the client: the other side gets a reset. */
void tcb_abort(struct tcb *t, vu32 status)
{
    if (t->closing) return;
    if (t->state >= S_SYNRCVD && t->state != S_TIMEWAIT && t->askconn != 1) t->dying = 1;       /* (tcb_work sends it) */
    if (t->c) { t->c->t = 0; t->c = 0; }
    t->discsaid = 1;
    tcb_close(t, status, 0);
}

/* ---- the client's requests ---- */

/** @brief Connect. @param ticks 0 for ever @return T_PENDING or an error */
vu32 tcp_connect(struct conn *c, TINFO *to, vu32 ticks, TREQ *r, TINFO *back)
{
    struct tcb *t;
    vu32 dest = to->addr->ip;
    vu16 port = to->addr->port;
    if (c->ao->ip && tcb_find(c->ao->ip, c->ao->port, dest, port)) return T_INUSE;
    t = tcb_new(c->ao->ip, c->ao->port, dest, port);
    if (!t) return T_NOMEM;
    t->defwin = set_window ? set_window : 8192;
    t->opt = c->ao->opt; t->opt.ttl = c->ao->ttl; t->opt.options = 0; t->opt.len = 0;
    if (!route(t) || (!c->ao->ip && tcb_find(t->laddr, t->lport, dest, port) != t)) {
        vu32 res = t->rce ? T_INUSE : T_UNREACH;
        t->discsaid = 1; tcb_close(t, res, 0);
        return res;
    }
    t->c = c; c->t = t; t->cctx = c->ctx;
    t->state = S_SYNSENT; t->cwnd = t->mss; t->needout = 1;
    t->reqdone = r->done; t->reqctx = r->ctx; t->reqinfo = back; t->treq = ticks;
    tcpstats[ts_active]++;
    workon(t);
    return T_PENDING;
}
/** @brief Disconnect. */
vu32 tcp_disconnect(struct tcb *t, vu32 flags, vu32 ticks, TREQ *r)
{
    if (t->closing) return T_NOCONN;
    if (flags & D_ABORT || !(flags & D_RELEASE) || t->state < S_ESTAB) { tcb_abort(t, T_ABORTED); return T_OK; }
    if (t->finq) return t->reqdone ? T_STATE : T_NOCONN;
    if (t->state != S_ESTAB && t->state != S_CLOSEWAIT) return T_STATE;
    tcpstats[ts_estab]--;
    t->finq = 1; t->needout = 1;
    t->reqdone = r->done; t->reqctx = r->ctx; t->reqinfo = 0; t->treq = ticks;
    workon(t);
    return T_PENDING;
}
/** @brief Send. @param flags 20h: urgent */
vu32 tcp_send(struct tcb *t, vu32 flags, vu32 n, NBUF *b, TREQ *r)
{
    struct sreq *s;
    if (t->closing) return T_NOCONN;
    if (t->finq || t->state != S_ESTAB && t->state != S_CLOSEWAIT) return T_STATE;
    if (!n) return T_OK;
    if (!(s = alloc(sizeof *s))) return T_NOMEM;
    s->buf = b; s->size = n; s->seq = t->end; s->done = r->done; s->ctx = r->ctx;
    if (t->sendq) t->sendlast->next = s; else t->sendq = s;
    t->sendlast = s;
    t->end += n;
    if (flags & 0x20) { t->up = t->end; t->upvalid = 1; }
    t->needout = 1;
    workon(t);
    return T_PENDING;
}
/** @brief Receive: it waits its turn. */
vu32 tcp_receive(struct tcb *t, vu16 *flags, vu32 *n, NBUF *b, TREQ *r)
{
    struct rreq *q, **pq;
    if (t->closing) return T_NOCONN;
    if (flags && *flags & R_URGENT && !(*flags & R_NORMAL)) {
        struct dblk *d = t->urgq;
        vu32 k;
        if (!d) return T_STATE;
        k = bufs_put(b, 0, (vu8 *)(d + 1), least(d->len, *n));
        t->urgq = d->next; mfree(d);
        *n = k; *flags = R_URGENT | R_ENTIRE;
        return T_OK;
    }
    if (t->gotfin && !t->pend) return T_STATE;
    if (!(q = alloc(sizeof *q))) return T_NOMEM;
    q->buf = b; q->size = *n; q->done = r->done; q->ctx = r->ctx; q->flags = flags;
    for (pq = &t->rcvq; *pq; pq = &(*pq)->next) ;
    *pq = q;
    workon(t);
    return T_PENDING;
}
/** @brief An incoming connection is taken. @param back who it is */
void tcp_accept(struct tcb *t, struct conn *c, DONE done, void *ctx, TINFO *back)
{
    t->c = c; c->t = t; t->cctx = c->ctx;
    t->reqdone = done; t->reqctx = ctx; t->reqinfo = back;
    t->askconn = 0; t->needout = 1;
    workon(t);
}

/* ---- received data ---- */

/** @brief A receive request is done with. */
static void rcv_done(struct tcb *t)
{
    struct rreq *r = t->rcvq;
    t->rcvq = r->next; t->tpush = 0;
    if (r->flags) *r->flags = 0;
    later(r->done, r->ctx, T_OK, r->got);
    mfree(r);
}
/** @brief Data in order, kept until the client takes it. @return 0: no room */
static int keep(struct tcb *t, RBUF *b, struct dblk *from, vu32 at, vu32 n, int push)
{
    struct dblk *d = alloc(sizeof *d + n);
    if (!d) return 0;
    if (b) rbuf_get(b, at, (vu8 *)(d + 1), n); else copy(d + 1, (vu8 *)(from + 1) + at, n);
    d->len = n; d->push = push != 0; d->seq = t->rcvnxt;
    if (t->pend) t->pendlast->next = d; else t->pend = d;
    t->pendlast = d; t->pending += n;
    return 1;
}
/** @brief Data in order: straight to a request that waits, else kept; one
 *         urgent byte goes its own way. @return how much was taken */
static vu32 inorder(struct tcb *t, RBUF *b, struct dblk *from, vu32 at, vu32 n, int push)
{
    vu32 took = 0, k, urg = n;
    if (t->rupvalid && !t->inlin && n && UPTO(t->rcvnxt, t->rup) && BEFORE(t->rup, t->rcvnxt + n)) urg = t->rup - t->rcvnxt;
    while (took < n) {
        if (took == urg) {
            struct dblk *d = alloc(sizeof *d + 1), **pd;
            if (!d) break;
            if (b) rbuf_get(b, at + took, (vu8 *)(d + 1), 1); else *(vu8 *)(d + 1) = ((vu8 *)(from + 1))[at + took];
            d->len = 1; d->seq = t->rcvnxt; d->urg = 1;
            for (pd = &t->urgq; *pd; pd = &(*pd)->next) ;
            *pd = d;
            t->rupvalid = 0; urg = n; took++; t->rcvnxt++;
            continue;
        }
        k = (urg > took ? urg : n) - took;
        if (!t->pend && t->rcvq && !t->delivering && b) {
            struct rreq *r = t->rcvq;
            RBUF *x = b;
            vu32 o = at + took, left = least(k, r->size - r->got), m;
            for (; x && o >= x->size; x = x->next) o -= x->size;
            m = x ? least(x->size - o, left) : 0;
            if (!m) break;
            m = bufs_put(r->buf, r->got, x->data + o, m);
            if (!m) { r->size = r->got; rcv_done(t); continue; }
            r->got += m; took += m; t->rcvnxt += m;
            if (r->got == r->size || push && took == n) rcv_done(t);
            else t->tpush = TPUSH;
            continue;
        }
        if (!keep(t, b, from, at + took, k, push && took + k == n)) break;
        took += k; t->rcvnxt += k;
    }
    return took;
}

/** @brief What is kept goes to the client: into its requests, or it is told.
 *         Locked, unlocked while the client is asked. */
static void deliver(struct tcb *t, vu32 f)
{
    struct dblk *d;
    t->delivering = 1;
    run_done(f);
    while ((d = t->urgq) != 0 && !d->fin && t->c && !t->closing) {
        ANYFN proc = t->c->ao ? t->c->ao->ev[EV_URGENT].proc : 0;
        void *ectx = proc ? t->c->ao->ev[EV_URGENT].ctx : 0, *cctx = t->cctx;
        ERECV e;
        vu32 taken = 0, s;
        vu8 c = *(vu8 *)(d + 1);
        d->fin = 1;                     /* (told of) */
        if (!proc) break;
        zero(&e, sizeof e);
        unlock(f);
        s = proc(ectx, cctx, R_COPY | R_ENTIRE | R_URGENT, 1, 1, &taken, &c, &e);
        lock();
        if (s == T_MORE) later(e.done, e.ctx, T_OK, bufs_put(e.buf, 0, &c, 1));
        if ((s == T_MORE || s == T_OK && taken) && t->urgq == d) { t->urgq = d->next; mfree(d); }
        else break;
    }
    while ((d = t->pend) != 0) {
        struct rreq *r = t->rcvq;
        vu32 n = d->len - d->off;
        if (r) {
            vu32 m = bufs_put(r->buf, r->got, (vu8 *)(d + 1) + d->off, least(n, r->size - r->got));
            int push = d->push && m == n;
            r->got += m; d->off += m; t->pending -= m; d->fin = 0;      /* (the rest is told of again) */
            if (d->off == d->len) { t->pend = d->next; mfree(d); }
            if (!m || r->got == r->size || push) { rcv_done(t); run_done(f); }
            else t->tpush = TPUSH;
            continue;
        }
        if (t->closing || !t->c || !t->c->ao || !t->c->ao->ev[EV_RECEIVE].proc || t->askconn || d->fin) break;
        {
            ANYFN proc = t->c->ao->ev[EV_RECEIVE].proc;
            void *ectx = t->c->ao->ev[EV_RECEIVE].ctx, *cctx = t->cctx;
            ERECV e;
            vu32 taken = 0, s, all = t->pending, last = t->pendlast->push;
            zero(&e, sizeof e);
            unlock(f);
            s = proc(ectx, cctx, R_NORMAL | R_COPY | R_NOW | (last ? R_ENTIRE : 0), n, all, &taken, (vu8 *)(d + 1) + d->off, &e);
            lock();
            /* (only this one takes from the front while delivering is set) */
            if (s == T_OK || s == T_MORE) {
                taken = least(taken, n);
                d->off += taken; t->pending -= taken;
                if (d->off == d->len) { t->pend = d->next; mfree(d); }
            }
            if (s == T_MORE) {
                struct rreq *q = alloc(sizeof *q);
                if (!q) { later(e.done, e.ctx, T_NOMEM, 0); break; }
                q->buf = e.buf; q->size = e.size; q->done = e.done; q->ctx = e.ctx;
                q->next = t->rcvq; t->rcvq = q;
                continue;
            }
            if (s == T_OK && taken) continue;
            if (t->rcvq) continue;      /* (one came while it was asked) */
            if (t->pend) t->pend->fin = 1;      /* (told of: until it asks) */
            break;
        }
    }
    t->delivering = 0;
    window_update(t);
}

/* ---- work() ---- */

/** @brief An incoming connection: does the client want it? Locked, unlocked
 *         while it is asked. */
static void ask(struct tcb *t, vu32 f)
{
    struct addr *a = addr_find(t->laddr, t->lport, 6, 0);
    struct conn *c;
    t->askconn = 3;                     /* (being asked) */
    while (a && !a->listens && !a->ev[EV_CONNECT].proc) a = addr_find(t->laddr, t->lport, 6, a);
    if (a && (c = a->listens) != 0) {
        a->listens = c->nextlisten;
        if (c->listenflags & 1) {
            t->c = c; c->t = t; t->cctx = c->ctx; t->askconn = 2;
            info_fill(c->listeninfo, t->raddr, t->rport);
            later(c->req.done, c->req.ctx, T_OK, 0);
        } else tcp_accept(t, c, c->req.done, c->req.ctx, c->listeninfo);
        c->req.done = 0;
        return;
    }
    if (a) {
        ANYFN proc = a->ev[EV_CONNECT].proc;
        void *ectx = a->ev[EV_CONNECT].ctx, *cctx = 0;
        vu32 handle = a->handle, s;
        TADDR from;
        ECONN e;
        taddr(&from, t->raddr, t->rport);
        zero(&e, sizeof e);
        unlock(f);
        s = proc(ectx, TADDR_SIZE, &from, 0, 0, 0, 0, &cctx, &e);
        lock();
        for (a = addrs; a && a->handle != handle; a = a->next) ;
        if (s == T_MORE && a && (c = conn_find(a, cctx)) != 0 && !t->closing) { tcp_accept(t, c, e.done, e.ctx, e.info); return; }
        if (s == T_MORE) later(e.done, e.ctx, T_NOCONN, 0);
    }
    t->askconn = 0; t->opt.flags &= ~IPF_DF;
    tcb_abort(t, T_REFUSED);
}

/** @brief A connection's turn: segments, the client's events. Locked,
 *         unlocked for what is called. @param f the interrupt flag then */
void tcb_work(struct tcb *t, vu32 f)
{
    if (t->askconn == 1) ask(t, f);
    if (t->askconn) return;
    if (t->dying) { t->dying = 0; reset_out(t, f); }
    while (output(t, f)) ;
    if (!t->delivering && (t->pend || t->urgq)) {
        deliver(t, f);
        while (output(t, f)) ;
    }
    /* the end is told of when the data before it is taken */
    run_done(f);
    if (t->discev && !t->discsaid && !t->delivering && (!t->pend || t->discev & D_ABORT)) {
        ANYFN proc = t->c && t->c->ao ? t->c->ao->ev[EV_DISC].proc : 0;
        void *ectx = proc ? t->c->ao->ev[EV_DISC].ctx : 0, *cctx = t->cctx;
        vu32 fl = t->discev;
        t->discsaid = 1;
        if (t->closing && t->c) { t->c->t = 0; t->c = 0; }
        if (proc) { unlock(f); proc(ectx, cctx, 0, 0, 0, 0, fl); lock(); }
    } else if (t->closing && t->c && t->discsaid) { t->c->t = 0; t->c = 0; }
}

/* ---- packets in ---- */

/** @brief The connection is made. */
static void established(struct tcb *t)
{
    t->state = t->finq ? S_FIN1 : S_ESTAB;
    t->cwnd = t->mss; t->tries = 0; t->treq = 0; t->alive = tick;
    if (!t->finq) tcpstats[ts_estab]++;
    if (t->reqdone && !t->finq) {
        info_fill(t->reqinfo, t->raddr, t->rport);
        later(t->reqdone, t->reqctx, T_OK, 0);
        t->reqdone = 0;
    }
    if (t->nxt != t->end || t->finq) t->needout = 1;
}

/** @brief They have everything before ack. */
static void acked(struct tcb *t, vu32 ack)
{
    struct sreq *s;
    vu32 n = ack - t->una;
    if (t->rtt && BEFORE(t->rttseq, ack)) {     /* a round trip measured */
        int err = (int)(tick - t->rtt) - (int)(t->srtt >> 3);
        t->srtt += err;
        if (err < 0) err = -err;
        t->rttvar += err - (int)(t->rttvar >> 3);
        t->rto = ((t->srtt >> 2) + t->rttvar) >> 1;
        t->rto = least(most(t->rto, MINRTO), MAXRTO);
        t->rtt = 0;
    }
    if (n && t->state >= S_ESTAB) t->cwnd += t->cwnd < t->ssthresh ? t->mss : most(t->mss * t->mss / t->cwnd, 1);
    if (t->cwnd > 0x10000) t->cwnd = 0x10000;
    t->una = ack; t->tries = 0; t->bhprobes = 0; t->probing = 0;
    if (BEFORE(t->nxt, ack)) t->nxt = ack;
    t->trexmit = t->una == t->max ? 0 : t->rto;
    if (t->upvalid && !BEFORE(ack, t->up)) t->upvalid = 0;
    while ((s = t->sendq) != 0 && UPTO(s->seq + s->size, ack)) {
        t->sendq = s->next;
        later(s->done, s->ctx, T_OK, s->size);
        mfree(s);
    }
    if (t->nxt != t->end) t->needout = 1;
}

/** @brief TIME_WAIT begins, or again. */
static void timewait(struct tcb *t)
{
    t->state = S_TIMEWAIT; t->trexmit = TWAIT; t->rtt = 0;
}

/** @brief A segment that comes too early is kept. @param b its data at @param at */
static void early(struct tcb *t, RBUF *b, vu32 at, vu32 seq, vu32 n, int push, int fin)
{
    struct dblk *d, **pd;
    vu32 cut;
    for (pd = &t->reasm; (d = *pd) != 0 && UPTO(d->seq + d->len, seq); pd = &d->next) ;
    if (d && UPTO(d->seq, seq)) {                       /* its start is there already */
        cut = d->seq + d->len - seq;
        if (cut >= n) { if (!fin || d->fin) return; cut = n; }
        seq += cut; at += cut; n -= cut;
        pd = &d->next;
    }
    while ((d = *pd) != 0 && UPTO(d->seq + d->len, seq + n)) { *pd = d->next; fin |= d->fin; mfree(d); }  /* those it covers */
    if (d && BEFORE(d->seq, seq + n)) { n = d->seq - seq; push = fin = 0; }
    if (!n && !fin) return;
    if (!(d = alloc(sizeof *d + n))) return;
    d->seq = seq; d->len = n; d->push = push != 0; d->fin = fin != 0;
    rbuf_get(b, at, (vu8 *)(d + 1), n);
    d->next = *pd; *pd = d;
}

/** @brief The other side sends no more. */
static void gotfin(struct tcb *t)
{
    t->gotfin = 1; t->rcvnxt++; t->adv++; t->needack = 1;      /* (the window keeps its size) */
    if (t->rcvq && !t->pend) while (t->rcvq) rcv_done(t);
    if (!t->discsaid) t->discev = D_RELEASE;
    switch (t->state) {
    case S_SYNRCVD: case S_ESTAB: t->state = S_CLOSEWAIT; break;
    case S_FIN1: t->state = S_CLOSING; break;
    case S_FIN2: timewait(t); break;
    }
}

/** @brief The options of a SYN: its segment size. */
static void synopts(struct tcb *t, vu8 *o, vu32 n)
{
    while (n && *o) {
        if (*o == 1) { o++; n--; continue; }
        if (n < 2 || o[1] < 2 || o[1] > n) return;
        if (*o == 2 && o[1] == 4 && (o[2] || o[3])) t->remmss = (vu32)o[2] << 8 | o[3];
        n -= o[1]; o += o[1];
    }
}

/** @brief IP has a segment. */
vu32 __cdecl tcp_rcv(void *ctx, vu32 dest, vu32 src, vu32 local, RBUF *b, vu32 size, vu8 bcast, vu8 proto, IPOPT *o)
{
    vu8 hb[60];
    struct tcphdr *h = (struct tcphdr *)hb;
    struct tcb *t;
    RBUF *x;
    vu32 f, hl, n, at, seq, end, sum, left, odd, len;
    int fl;
    (void)ctx; (void)proto; (void)o;
    tcpstats[ts_in]++;
    if (bcast || size < 20 || ip.addrtype(src) & A_NOTONE) { tcpstats[ts_inerr]++; return 0; }
    (void)local;
    rbuf_get(b, 0, hb, least(size, 60));
    stir(*(vu32 *)&h->sum ^ src);
    hl = (h->off >> 4) * 4u;
    /* the checksum, over pieces that may have odd lengths */
    sum = pseudo(src, dest, 6, size); odd = 0;
    for (x = b, left = size; x && left; x = x->next) {
        vu32 k = least(x->size, left), s = cksum_end(cksum(x->data, k, 0));
        if (odd) s = s >> 8 | (s & 0xFF) << 8;
        sum = cksum_end(sum) + s; odd ^= k & 1; left -= k;
    }
    if (hl < 20 || hl > size || left || cksum_end(sum) != 0xFFFF) { tcpstats[ts_inerr]++; return 0; }
    n = size - hl; at = hl;
    h->seq = swap32(h->seq); h->ack = swap32(h->ack); h->win = swap16(h->win); h->urg = swap16(h->urg);
    fl = h->flags; seq = h->seq;
    len = n + (fl & SYN ? 1 : 0) + (fl & FIN ? 1 : 0);

    f = lock();
    t = tcb_find(dest, h->dport, src, h->sport);
    if (t && t->state == S_TIMEWAIT && fl & SYN && !(fl & (ACK | RST)) && BEFORE(t->rcvnxt, seq)) {
        tcb_close(t, T_OK, 0); t = 0;   /* (the same ports for a new connection) */
    }
    if (!t) {
        struct addr *a = addr_find(dest, h->dport, 6, 0);
        while (a && !a->listens && !a->ev[EV_CONNECT].proc) a = addr_find(dest, h->dport, 6, a);
        if (fl & RST) { work(f); return 0; }
        if (!a || fl & ACK || !(fl & SYN) || !(t = tcb_new(dest, h->dport, src, h->sport))) {
            if (!a || fl & ACK || !(fl & SYN)) reset(dest, src, h, len, f);
            work(f);
            return 0;
        }
        t->opt.ttl = a->ttl;
        t->state = S_SYNRCVD; t->askconn = 1;
        synopts(t, hb + 20, hl - 20);
        if (!route(t)) { t->askconn = 0; t->discsaid = 1; tcb_close(t, T_UNREACH, 0); work(f); return 0; }
        t->irs = seq; t->rcvnxt = seq + 1; t->adv = t->rcvnxt;
        t->wnd = t->maxwnd = h->win; t->wl1 = seq; t->wl2 = 0; t->cwnd = t->mss;
        firstwindow(t);
        tcpstats[ts_passive]++;
        workon(t);
        work(f);
        return 0;
    }
    t->refs++;
    if (t->askconn) goto done;          /* (the client has not said yet; it comes again) */

    if (t->state == S_SYNSENT) {
        if (fl & ACK && (UPTO(h->ack, t->iss) || BEFORE(t->max, h->ack))) { reset(dest, src, h, len, f); goto done; }
        if (fl & RST) {
            /* (refused: tried again, half a second later, as often as without an answer) */
            if (fl & ACK) { if (t->tries >= set_synretries) tcb_close(t, T_REFUSED, 0); else { t->trexmit = 5; t->softerr = T_REFUSED; } }
            goto done;
        }
        if (!(fl & SYN)) goto done;
        synopts(t, hb + 20, hl - 20);
        t->mss = least(t->pathmss, t->remmss);
        firstwindow(t);
        t->irs = seq; t->rcvnxt = seq + 1; t->adv = t->rcvnxt + t->defwin;
        t->wnd = t->maxwnd = h->win; t->wl1 = seq; t->wl2 = h->ack;
        if (!(fl & ACK)) {              /* both at once */
            t->state = S_SYNRCVD; t->nxt = t->iss; t->trexmit = 0; t->needout = 1; workon(t);
            goto done;
        }
        acked(t, h->ack);
        established(t);
        t->needack = 1;
        workon(t);
        seq++; fl &= ~SYN;
    } else {
        /* is it in the window? */
        vu32 win = BEFORE(t->rcvnxt, t->adv) ? t->adv - t->rcvnxt : 0;
        end = seq + len;
        if (len ? !(BEFORE(t->rcvnxt, end) && (win ? BEFORE(seq, t->rcvnxt + win) : seq == t->rcvnxt))
                : !(win ? UPTO(t->rcvnxt, seq) && UPTO(seq, t->rcvnxt + win) : seq == t->rcvnxt)) {
            if (fl & RST) goto done;
            if (t->state == S_TIMEWAIT && fl & FIN) t->trexmit = TWAIT;
            t->needack = 1; workon(t);
            if (!(fl & ACK) || BEFORE(end, t->rcvnxt)) goto done;
            n = 0; fl &= ~(FIN | SYN | URG);    /* (what it acknowledges counts) */
            seq = t->rcvnxt;
        }
        if (fl & RST) {
            if (t->state == S_SYNRCVD && t->c && t->reqdone) tcb_close(t, T_REFUSED, 0);
            else tcb_close(t, T_RESET, t->state == S_TIMEWAIT ? 0 : D_ABORT);
            goto done;
        }
        if (fl & SYN) {
            if (seq == t->irs && t->state == S_SYNRCVD) { t->needack = 1; workon(t); goto done; }
            if (!BEFORE(seq, t->rcvnxt)) { reset(dest, src, h, len, f); tcb_close(t, T_RESET, D_ABORT); goto done; }
            seq++; fl &= ~SYN;
        }
        if (BEFORE(seq, t->rcvnxt)) {   /* its start is known */
            vu32 cut = least(t->rcvnxt - seq, n);
            if (fl & URG && h->urg) { if (h->urg > t->rcvnxt - seq) h->urg = (vu16)(h->urg - (t->rcvnxt - seq)); else fl &= ~URG; }
            at += cut; n -= cut; seq += cut;
            if (!n && !(fl & FIN)) { t->needack = 1; workon(t); }
        }
        if (n > win) { n = win; fl &= ~FIN; if (!n) { t->needack = 1; workon(t); } }     /* (asked: the window) */
    }

    if (!(fl & ACK)) goto done;
    if (t->state == S_SYNRCVD) {
        if (UPTO(h->ack, t->una) || BEFORE(t->max, h->ack)) { reset(dest, src, h, len, f); goto done; }
        t->wnd = t->maxwnd = h->win; t->wl1 = seq; t->wl2 = h->ack;
        acked(t, h->ack);
        established(t);
        workon(t);
    } else {
        if (BEFORE(t->max, h->ack)) { t->needack = 1; workon(t); goto done; }
        if (BEFORE(t->una, h->ack)) { acked(t, h->ack); workon(t); }
        if (!BEFORE(h->ack, t->una) && (BEFORE(t->wl1, seq) || t->wl1 == seq && UPTO(t->wl2, h->ack))) {
            if (h->win != t->wnd) {
                /* (open again: a byte sent to ask was not taken, so from it on) */
                if (!t->wnd) { t->nxt = t->una; t->rtt = 0; t->trexmit = 0; t->probing = 0; t->tries = 0; }
                t->needout = 1; workon(t);
            }
            t->wnd = h->win; t->maxwnd = most(t->maxwnd, h->win); t->wl1 = seq; t->wl2 = h->ack;
        }
    }
    t->alive = tick; t->kacount = 0;
    /* our FIN is acknowledged: the client's part is over */
    if (t->finq && t->una == t->end + 1) {
        if (t->reqdone) { later(t->reqdone, t->reqctx, T_OK, 0); t->reqdone = 0; t->treq = 0; }
        if (t->state == S_FIN1) { t->state = S_FIN2; t->trexmit = 0; if (!t->c) t->trexmit = TWAIT; }
        else if (t->state == S_CLOSING) timewait(t);
        else if (t->state == S_LASTACK) { tcb_close(t, T_OK, 0); goto done; }
    }

    if (t->state >= S_ESTAB && !t->gotfin) {
        if (fl & URG && h->urg) {
            vu32 u = seq + h->urg - (t->bsdurg ? 1 : 0);
            if (!BEFORE(u, t->rcvnxt)) { t->rup = u; t->rupvalid = 1; }
        }
        if (n || fl & FIN) {
            if (!t->c && n) {           /* (nobody is there to read it) */
                reset(dest, src, h, len, f); tcb_close(t, T_RESET, 0); goto done;
            }
            if (seq == t->rcvnxt) {
                struct dblk *d;
                vu32 took = n ? inorder(t, b, 0, at, n, fl & (PSH | FIN)) : 0;
                if (took < n) fl &= ~FIN;
                if (fl & FIN) gotfin(t);
                while (!t->gotfin && (d = t->reasm) != 0 && UPTO(d->seq, t->rcvnxt)) {  /* what was early */
                    vu32 skip = t->rcvnxt - d->seq;
                    if (skip < d->len && inorder(t, 0, d, skip, d->len - skip, d->push || d->fin) < d->len - skip) break;
                    t->reasm = d->next;
                    if (d->fin) gotfin(t);
                    mfree(d);
                    t->needack = 1;
                }
                if (n) { if (t->tdelack || t->reasm) t->needack = 1; else t->tdelack = TDELACK; }
            } else {
                early(t, b, at, seq, n, fl & PSH, fl & FIN);
                t->needack = 1;
            }
            workon(t);
        }
    }
done:
    tcb_unref(t);
    work(f);
    return 0;
}

/* ---- IP's news ---- */

/** @brief An error about a segment of ours, or a change of an address. */
void __cdecl tcp_status(vu8 type, vu32 code, vu32 dest, vu32 src, vu32 from, vu32 param, void *data)
{
    struct tcb *t, *next;
    struct tcphdr *h = data;
    vu32 f, i, seq, m;
    (void)from;
    f = lock();
    if (type) {
        for (i = 0; i < 32; i++) for (t = tcbs[i]; t; t = next) {
            next = t->next;
            if (t->laddr != dest) continue;
            if (code == IP_ADDR_DELETED) {
                tcb_close(t, T_ABORTED, D_ABORT);
                next = tcbs[i];         /* (the list changed) */
            } else if (code == IP_MTU_CHANGE && param > 88) { t->pathmss = param - 20 - t->opt.len; t->mss = least(t->pathmss, t->remmss); }
        }
        work(f);
        return;
    }
    t = h ? tcb_find(src, h->sport, dest, h->dport) : 0;
    if (t) {
        seq = swap32(h->seq);
        if (code == IP_PROT_UNREACH) tcb_close(t, T_UNREACH, D_ABORT);
        else if (code == IP_QUENCH) { t->ssthresh = most(least(t->wnd, t->cwnd) / 2, 2 * t->mss); t->cwnd = t->mss; }
        else if (code == IP_SPEC_MTU && param > 88) {
            m = least(param - 20 - t->opt.len, t->remmss);
            if (t->mss >= m && UPTO(t->una, seq) && BEFORE(seq, t->max)) {
                t->mss = t->pathmss = m; t->nxt = seq; t->cwnd = most(m, t->nxt - t->una + m); t->rtt = 0; t->needout = 1;
                workon(t);
            }
        } else if (code >= IP_NET_UNREACH && code <= 0x2B07) t->softerr = T_UNREACH;
    }
    work(f);
}

/** @brief Its time was up without an answer: again, or enough. */
static void resend(struct tcb *t)
{
    vu32 limit = t->state == S_SYNSENT ? set_synretries : set_retries;
    if (t->state == S_TIMEWAIT || t->state == S_FIN2) { tcb_close(t, T_OK, 0); return; }
    if (++t->tries > limit) {
        vu32 why = t->softerr == T_REFUSED && t->state == S_SYNSENT ? T_REFUSED : t->state < S_ESTAB ? T_TIMEOUT : T_ABORTED;
        tcb_close(t, why, D_ABORT);
        return;
    }
    if (t->tries == (limit + 1) / 2) {          /* is the gateway dead? are large packets lost? */
        if (set_deadgw) ip.checkroute(t->raddr, t->laddr);
        if (set_blackhole && t->opt.flags & IPF_DF && t->max - t->una > 8 && t->bhprobes < 2) {
            t->bhprobes++; t->tries--; t->opt.flags &= ~IPF_DF;
            if (t->bhprobes == 2) t->opt.flags |= IPF_DF;
        }
    }
    t->rtt = 0;
    t->rto = least(t->rto * 2, MAXRTO);
    if (t->probing) { t->force = 1; t->trexmit = 0; }
    else if (t->state >= S_ESTAB) { t->ssthresh = most(least(t->wnd, t->cwnd) / 2, 2 * t->mss); t->cwnd = t->mss; }
    t->nxt = t->una;
    t->needout = 1;
    if (t->state == S_SYNSENT || t->state == S_SYNRCVD) tcpstats[ts_retrans]++;
    workon(t);
}

/** @brief Every 100 ms: the connections' clocks. Locked. */
void tcp_tick(void)
{
    struct tcb *t, *next;
    int i;
    for (i = 0; i < 32; i++) for (t = tcbs[i]; t; t = next) {
        next = t->next;
        if (t->askconn) continue;
        if (t->trexmit && !--t->trexmit) resend(t);
        if (t->closing) continue;
        if (t->tsws && !--t->tsws) { t->force = 1; t->needout = 1; workon(t); }
        if (t->tpush && !--t->tpush && t->rcvq && t->rcvq->got && !t->delivering) rcv_done(t);
        if (t->tdelack && !--t->tdelack) { t->needack = 1; workon(t); }
        if (t->keepalive && t->state == S_ESTAB && t->una == t->max && tick - t->alive > set_katime
            && t->kacount * set_kaint < tick - t->alive - set_katime) {
            if (t->kacount >= set_retries) { tcb_close(t, T_ABORTED, D_ABORT); continue; }
            t->kacount++;
            t->needack = 1; workon(t);
        }
        if (t->treq && !--t->treq) {
            if (t->finq && t->reqdone) { later(t->reqdone, t->reqctx, T_TIMEOUT, 0); t->reqdone = 0; tcb_abort(t, T_TIMEOUT); }
            else if (t->reqdone) tcb_close(t, T_TIMEOUT, 0);
        }
    }
}
