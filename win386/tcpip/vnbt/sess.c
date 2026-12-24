/**
 * @file sess.c
 * @brief VNBT.386: sessions, TCP port 139 (nbt.h).
 *
 * What arrives goes straight into the buffer of the command that waits for it.
 * Without one it stays with VTCP, whose window then closes; the next command
 * asks VTCP for it (stalled). A connection's record is used again but never
 * given back: VTCP may just be on its way to it.
 */
#include "nbt.h"

enum { C_IDLE, C_INBOUND, C_NAMING, C_AGAIN, C_CONNECTING, C_CALLED, C_UP, C_OVER };

/** data on its way */
struct sreq { struct sreq *next; struct conn *c; struct ncb *n; vu32 left; TREQ r; NBUF b[3]; vu8 h[4]; };
struct conn {
    struct conn *every;                 /* the next one of all records */
    struct conn *next;                  /* idle, or free */
    struct dev *d;
    vu8 state, open, fin, ending, leaving, again;
    vu32 refs, handle, haddr;           /* haddr: an address of its own (we call) */
    vu32 ip;                            /* the other side */
    vu16 port, lsn;
    struct lname *l;
    char peer[16];
    struct ncb *call;                   /* the CALL that waits */
    struct asker ask;
    vu32 timer, idle, rto, sto, in, out;
    struct req *recvs, *cur;            /* those that wait; the one being filled */
    struct sreq *sends;
    /* receiving */
    vu8 h[4], hn, inmsg, type, stalled, inrecv;
    vu32 rem, sn;                       /* of the message: still to come; kept in s */
    vu8 s[580];                         /* messages that are not data */
    NBUF b;
    TREQ r;
    vu32 rsize;
    vu16 rflags;
};
static struct conn *freeconns, *conns;

static void failed(struct conn *c, vu32 err);
static void connect(void *a, vu32 b);

/* ---- records ---- */

static void close_own(void *a, vu32 handle)
{
    TREQ r;
    (void)a;
    request(&r, handle, nothing, 0);
    tdi->closeaddr(&r);
}
static void unref(struct conn *c)
{
    if (--c->refs) return;
    if (c->haddr) later(close_own, 0, c->haddr);
    c->haddr = 0;
    c->next = freeconns; freeconns = c;
}
static struct conn *conn_new(struct dev *d)
{
    struct conn *c = freeconns;
    if (c) { freeconns = c->next; zero(&c->next, sizeof *c - 4); }
    else { if (!(c = alloc(sizeof *c))) return 0; c->every = conns; conns = c; }
    c->d = d; c->refs = 1;
    return c;
}
/** @brief VTCP's side of it: a connection at an address. Interrupts on. */
static int conn_open(struct conn *c, vu32 address)
{
    TREQ r;
    request(&r, 0, nothing, 0);
    if (tdi->openconn(&r, c) != T_OK) return 0;
    c->handle = r.handle;
    request(&r, c->handle, nothing, 0);
    tdi->assoc(&r, address);
    c->open = 1;
    return 1;
}
static void do_close(void *a, vu32 b)
{
    struct conn *c = a;
    TREQ r;
    vu32 f;
    (void)b;
    request(&r, c->handle, nothing, 0);
    tdi->closeconn(&r);
    f = lock(); unref(c); work(f);
}
/** @brief VTCP's connection closed: cut off if it is still there. Locked. */
static void cut(struct conn *c)
{
    if (!c->open) { if (c->state != C_OVER) { c->state = C_OVER; unref(c); } return; }
    c->open = 0; c->state = C_OVER;
    later(do_close, c, 0);
}
static void __cdecl left(struct conn *c, vu32 status, vu32 bytes)
{
    vu32 f = lock();
    (void)bytes;
    c->ending = 2;
    if (c->fin || status != T_OK) cut(c);       /* (else with the other side's end) */
    unref(c);
    work(f);
}
static void do_leave(void *a, vu32 b)
{
    struct conn *c = a;
    TREQ r;
    vu32 ms = 15000;
    (void)b;
    request(&r, c->handle, (DONE)left, c);
    if (!c->open || tdi->disconnect(&r, &ms, D_RELEASE, 0, 0) != T_PENDING) left(c, 1, 0);
}
/** @brief The end in order: what was sent arrives. Locked. */
static void leave(struct conn *c)
{
    if (!c->open) { cut(c); return; }
    if (c->leaving) return;
    c->leaving = 1; c->ending = 1; c->state = C_OVER; c->refs++;
    c->timer = TICKS(120000);           /* (the other side has that long to end too) */
    later(do_leave, c, 0);
}

/* ---- those who may call us ---- */

#define NIDLE 4
static void stock(void *a, vu32 b)
{
    struct dev *d = a;
    struct conn *c;
    vu32 f;
    (void)b;
    while (d->h139) {
        f = lock();
        if (d->nidle >= NIDLE || !(c = conn_new(d))) { flags_back(f); return; }
        d->nidle++;
        flags_back(f);
        if (!conn_open(c, d->h139)) { f = lock(); d->nidle--; unref(c); work(f); return; }
        f = lock(); c->next = d->idle; d->idle = c; flags_back(f);
    }
}
static void __cdecl accepted(struct conn *c, vu32 status, vu32 bytes)
{
    vu32 f = lock();
    (void)bytes;
    if (status != T_OK) cut(c);
    unref(c);
    work(f);
}
static vu32 __cdecl ev_connect(struct dev *d, vu32 fromlen, TADDR *from, vu32 n, void *data, vu32 optn, void *opt, struct conn **cctx, ECONN *e)
{
    vu32 f = lock();
    struct conn *c = d->idle;
    (void)fromlen; (void)n; (void)data; (void)optn; (void)opt;
    if (c) {
        d->idle = c->next; c->next = 0; d->nidle--;
        c->state = C_INBOUND; c->ip = from->ip; c->port = swap16(from->port);
        c->timer = TICKS(30000);        /* (to say whom it wants) */
        c->refs++;
        *cctx = c;
        e->done = (DONE)accepted; e->ctx = c; e->accept = e->info = 0;
    }
    later(stock, d, 0);
    work(f);
    return c ? T_MORE : T_NOTTAKEN;
}

/* ---- sending ---- */

static void __cdecl sent(struct sreq *s, vu32 status, vu32 bytes)
{
    struct conn *c = s->c;
    struct sreq **p;
    vu32 f = lock();
    (void)bytes;
    for (p = &c->sends; *p && *p != s; p = &(*p)->next) ;
    if (*p) *p = s->next;
    if (s->n) complete(s->n, status == T_OK ? NR_OK : c->state == C_UP ? NR_ABORTED : NR_CLOSED);
    mfree(s);
    unref(c);
    work(f);
}
static void do_send(void *a, vu32 n)
{
    struct sreq *s = a;
    vu32 st;
    request(&s->r, s->c->handle, (DONE)sent, s);
    st = s->c->open ? tdi->send(&s->r, 0, n, s->b) : 1;
    if (st != T_PENDING) sent(s, st ? st : 0, 0);
}
/** @brief A message: a head, and up to two buffers. Locked. @return 0: no memory */
static struct sreq *send(struct conn *c, vu32 type, const void *p, vu32 n, const void *q, vu32 m)
{
    struct sreq *s = alloc(sizeof *s), **e;
    NBUF *b;
    if (!s) return 0;
    s->c = c; c->refs++; c->idle = 0;
    s->h[0] = (vu8)type; s->h[1] = (vu8)((n + m) >> 16 & 1); s->h[2] = (vu8)((n + m) >> 8); s->h[3] = (vu8)(n + m);
    b = s->b;
    b->sig = NBUF_SIG; b->data = s->h; b->size = 4;
    if (n) { b->next = b + 1; b++; b->sig = NBUF_SIG; b->data = (vu8 *)p; b->size = n; }
    if (m) { b->next = b + 1; b++; b->sig = NBUF_SIG; b->data = (vu8 *)q; b->size = m; }
    for (e = &c->sends; *e; e = &(*e)->next) ;
    *e = s;
    later(do_send, s, 4 + n + m);
    return s;
}

/* ---- sessions ---- */

static struct conn *sess_of(struct dev *d, vu32 lsn) { return lsn && lsn < NNAMES ? d->sess[lsn] : 0; }
/** @brief A number for it. @return 0: there is none */
static vu32 number(struct conn *c)
{
    struct dev *d = c->d;
    vu32 k;
    for (k = 0; k < set_sess; k++) {
        vu32 v = d->nextlsn++;
        if (d->nextlsn > set_sess || d->nextlsn > 254) d->nextlsn = 1;
        if (!d->sess[v]) { d->sess[v] = c; c->lsn = (vu16)v; d->nsess++; return v; }
    }
    return 0;
}
/** @brief It is no session any more: who waits is told, the number free. */
static void over(struct conn *c, vu32 err)
{
    struct lname *l = c->l;
    struct req *q;
    if ((q = c->cur) != 0 && !c->inrecv) { c->cur = 0; q->n->len = (vu16)q->got; end_req(q, err); }
    end_list(&c->recvs, err);
    if (c->lsn) { c->d->sess[c->lsn] = 0; c->d->nsess--; c->lsn = 0; }
    c->l = 0;
    if (l) { l->sessions--; name_gone(c->d, l); }
}
/** @brief The command for data of this session: its own first, then its
 *         name's, then anybody's. */
static struct req *wanted(struct conn *c)
{
    struct req **p = c->recvs ? &c->recvs : c->l && c->l->any ? &c->l->any : &c->d->any, *q = *p;
    if (!q) return 0;
    if (p != &c->recvs) { q->n->lsn = (vu8)c->lsn; if (c->l) q->n->num = c->l->num; }
    *p = q->next; q->next = 0;
    return q;
}
static void up(struct conn *c, struct ncb *n)
{
    c->state = C_UP; c->timer = 0; c->idle = 0;
    c->rto = n->rto * (500 / TICK); c->sto = n->sto * (500 / TICK);
    n->lsn = (vu8)c->lsn;
    complete(n, NR_OK);
}
/** @brief A message that is not data: calls and their answers. */
static void control(struct conn *c)
{
    static const vu8 no80 = 0x80, no82 = 0x82, no83 = 0x83, no8f = 0x8F;
    struct dev *d = c->d;
    char to[16], from[16];
    struct lname *l;
    struct ncb *n;
    struct req *q, **p, **any = 0;
    const vu8 *no = &no8f;
    vu32 at, ours = 0, i;
    if (c->state == C_INBOUND) {
        if (c->type != 0x81 || !(at = name_decode(c->s, c->sn, 0, to, &ours)) || !name_decode(c->s, c->sn, at, from, 0)) goto refuse;
        l = ours ? name_find(d, to) : 0;
        no = &no82;
        if (!l || !l->num || l->state == L_CONFLICT) goto refuse;
        no = &no80;
        if (l->state == L_LEAVING) goto refuse;
        for (p = &l->listens; (q = *p) != 0; p = &q->next) {
            if (samename(q->call, from)) break;
            if (q->call[0] == '*' && !any) any = p;
        }
        if (!q && any) { p = any; q = *p; }
        if (!q) goto refuse;
        no = &no83;
        c->l = l;
        if (!number(c)) { c->l = 0; goto refuse; }
        l->sessions++;
        *p = q->next; n = q->n; mfree(q);
        copy(c->peer, from, 16); copy(n->call, from, 16);
        send(c, 0x82, 0, 0, 0, 0);
        up(c, n);
        return;
refuse: send(c, 0x83, no, 1, 0, 0);
        leave(c);
        return;
    }
    if (c->state != C_CALLED || !(n = c->call)) return;
    if (c->type == 0x82) {
        if (!number(c)) { failed(c, NR_SESFULL); return; }
        c->call = 0;
        up(c, n);
    } else if (c->type == 0x84 && c->sn >= 6 && !c->again) {    /* somewhere else, once */
        struct conn *e = conn_new(d);
        if (!e) { failed(c, NR_NORES); return; }
        e->again = 1; e->call = n; e->l = c->l; e->port = swap16(*(vu16 *)(c->s + 4));
        copy(&e->ip, c->s, 4); copy(e->peer, c->peer, 16);
        e->state = C_AGAIN; e->timer = 2;       /* (the first one ends before) */
        c->call = 0; c->l = 0;
        leave(c);
    } else {
        i = c->type == 0x83 && c->sn ? c->s[0] : 0;
        failed(c, i == 0x82 ? NR_NOCALL : NR_REFUSED);
    }
}

/* ---- receiving ---- */

/** @brief Bytes of the stream. Locked. @param p them, or 0: they are where
 *         aim() said already @return how many were taken; stalled is set if
 *         nobody wants the others now */
static vu32 feed(struct conn *c, const vu8 *p, vu32 n)
{
    vu32 used = 0, k;
#define TAKE(to) { if (p) copy(to, p + used, k); used += k; n -= k; }
    c->idle = 0;
    for (;;) {
        if (c->state == C_OVER) return used + n;
        if (!c->inmsg) {
            k = 4u - c->hn < n ? 4u - c->hn : n;
            TAKE(c->h + c->hn)
            c->hn = (vu8)(c->hn + k);
            if (c->hn < 4) return used;
            c->hn = 0; c->type = c->h[0]; c->sn = 0;
            c->rem = (vu32)(c->h[1] & 1) << 16 | (vu32)c->h[2] << 8 | c->h[3];
            if (c->type != 0x85 || c->rem) c->inmsg = 1;
            if (c->state == C_UP ? c->type == 0x81 : c->rem > sizeof c->s || !c->type) {        /* (nonsense, or too early) */
                if (c->state == C_INBOUND) { c->type = 0; control(c); }
                else if (c->state == C_UP) { over(c, NR_CLOSED); cut(c); } else failed(c, NR_NOCALL);
                return used + n;
            }
            continue;
        }
        if (c->state == C_UP && !c->type) {
            struct req *m = c->cur;
            if (!m) { if (!(m = c->cur = wanted(c))) { c->stalled = 1; return used; } m->got = 0; }
            k = m->len - m->got; if (k > c->rem) k = c->rem;
            if (k && !n) return used;
            if (k > n) k = n;
            TAKE(m->buf + m->got)
            m->got += k; c->rem -= k; c->in += k;
            if (c->rem && m->got < m->len) return used;
            c->cur = 0;
            m->n->len = (vu16)m->got;
            if (!c->rem) c->inmsg = 0;
            end_req(m, c->rem ? NR_INCOMP : NR_OK);
            continue;
        }
        k = c->rem < n ? c->rem : n;
        if (k > sizeof c->s - c->sn) { c->sn = 0; if (k > sizeof c->s) k = sizeof c->s; }       /* (nobody reads that) */
        if (c->rem && !k) return used;
        TAKE(c->s + c->sn)
        c->sn += k; c->rem -= k;
        if (!c->rem) { c->inmsg = 0; if (c->state != C_UP) control(c); }
    }
}
/** @brief Where the stream's next bytes go. */
static void aim(struct conn *c)
{
    c->b.sig = NBUF_SIG; c->b.next = 0; c->b.offset = 0;
    if (!c->inmsg) { c->b.data = c->h + c->hn; c->b.size = 4u - c->hn; }
    else if (c->cur) { c->b.data = c->cur->buf + c->cur->got; c->b.size = c->cur->len - c->cur->got; }
    else { if (c->sn == sizeof c->s) c->sn = 0; c->b.data = c->s + c->sn; c->b.size = sizeof c->s - c->sn; }
    if (c->inmsg && c->b.size > c->rem) c->b.size = c->rem;
    c->rsize = c->b.size; c->rflags = 0x20;
    c->inrecv = 1; c->refs++;
}
static void do_receive(void *a, vu32 b);
static void __cdecl received(struct conn *c, vu32 status, vu32 bytes)
{
    vu32 f = lock();
    (void)status;
    c->inrecv = 0;
    if (c->state == C_OVER) {
        struct req *q = c->cur;
        c->cur = 0;
        if (q) { q->n->len = (vu16)q->got; end_req(q, NR_CLOSED); }
    } else if (bytes) feed(c, 0, bytes);
    unref(c);
    work(f);
}
static void do_receive(void *a, vu32 b)
{
    struct conn *c = a;
    (void)b;
    request(&c->r, c->handle, (DONE)received, c);
    if (!c->open || tdi->receive(&c->r, &c->rflags, &c->rsize, &c->b) != T_PENDING) received(c, 1, 0);
}
/** @brief Somebody wants data now: what VTCP keeps is asked for. Locked. */
static void pull(struct conn *c)
{
    if (!c->stalled || c->inrecv) return;
    c->stalled = 0;
    feed(c, 0, 0);                      /* (takes the command; a message of 0 bytes ends it) */
    if (c->stalled || c->state != C_UP) return;
    aim(c);
    later(do_receive, c, 0);
}
static vu32 __cdecl ev_receive(void *ctx, struct conn *c, vu32 flags, vu32 n, vu32 all, vu32 *taken, vu8 *p, ERECV *e)
{
    vu32 f = lock(), r = T_OK;
    (void)ctx; (void)flags;
    if (!c->open || c->state == C_OVER) *taken = n;
    else if (c->stalled) *taken = 0;
    else {
        *taken = feed(c, p, n);
        if (*taken == n && all > n && !c->stalled && c->state != C_OVER && !c->inrecv) {
            aim(c);
            e->buf = &c->b; e->size = c->rsize; e->done = (DONE)received; e->ctx = c; e->flags = 0;
            r = T_MORE;
        }
    }
    work(f);
    return r;
}
static vu32 __cdecl ev_disconnect(void *ctx, struct conn *c, vu32 n, void *data, vu32 optn, void *opt, vu32 flags)
{
    vu32 f = lock();
    (void)ctx; (void)n; (void)data; (void)optn; (void)opt;
    if (c->open) {
        c->fin = 1;
        if (c->state == C_OVER) { if (flags & D_ABORT || c->ending == 2) cut(c); }
        else if (c->call) failed(c, NR_NOCALL);
        else { over(c, flags & D_ABORT ? NR_ABORTED : NR_CLOSED); if (flags & D_ABORT) cut(c); else leave(c); }
    }
    work(f);
    return T_OK;
}

/* ---- calling ---- */

/** @brief A call did not come about. */
static void failed(struct conn *c, vu32 err)
{
    struct ncb *n = c->call;
    struct known *k, **p;
    c->call = 0;
    if (c->state >= C_CONNECTING) for (p = &knowns; (k = *p) != 0; p = &k->next)       /* (it may have moved) */
        if (!k->preset && samename(k->name, c->peer)) { *p = k->next; mfree(k); break; }
    if (n) complete(n, err);
    over(c, err);
    if (c->state == C_CALLED && c->open) leave(c); else cut(c);
}
static void __cdecl connected(struct conn *c, vu32 status, vu32 bytes)
{
    vu32 f = lock();
    (void)bytes;
    if (c->state == C_CONNECTING) {
        if (status != T_OK) failed(c, NR_NOCALL);
        else {
            vu32 n = name_encode(c->s, c->peer);
            n += name_encode(c->s + n, c->l->name);
            c->state = C_CALLED; c->timer = TICKS(10000);
            /* (c->s is free for the answer when this is acknowledged; the answer acknowledges it) */
            if (!send(c, 0x81, c->s, n, 0, 0)) failed(c, NR_NORES);
        }
    }
    unref(c);
    work(f);
}
/** @brief Connect to c's address. Interrupts on. */
static void connect(void *a, vu32 b)
{
    struct conn *c = a;
    struct dev *d = c->d;
    TADDR t;
    TINFO i;
    TREQ r;
    vu32 f, st = 1;
    (void)b;
    address(&t, d->ip, 0);
    request(&r, 0, nothing, 0);
    if (c->state == C_CONNECTING && d->ip && tdi->openaddr(&r, &t, 6, 0) == T_OK) {
        c->haddr = r.handle;
        tdi->setevent(c->haddr, EV_DISC, ev_disconnect, d);
        tdi->setevent(c->haddr, EV_RECEIVE, ev_receive, d);
        if (conn_open(c, c->haddr)) {
            address(&t, c->ip, swap16(c->port));
            zero(&i, sizeof i); i.addrlen = sizeof t; i.addr = &t;
            c->refs++;
            request(&c->r, c->handle, (DONE)connected, c);
            st = tdi->connect(&c->r, 0, &i, 0);
            if (st != T_PENDING) connected(c, st, 0);
            return;
        }
    }
    f = lock();
    if (c->state == C_CONNECTING) failed(c, NR_NOCALL);
    work(f);
}
static void located(struct asker *a, struct known *k)
{
    struct conn *c = a->arg;
    if (c->state != C_NAMING) { unref(c); return; }
    if (!k || !k->n || k->group || !k->ip[0]) { failed(c, NR_NOCALL); unref(c); return; }
    c->ip = k->ip[0]; c->state = C_CONNECTING;
    unref(c);
    later(connect, c, 0);
}
vu32 sess_call(struct dev *d, struct ncb *n)
{
    struct lname *l = name_find(d, n->name);
    struct conn *c;
    if (!l || !l->num || l->state == L_LEAVING) return NR_NAME;
    if (n->call[0] == '*') return NR_NOCALL;
    if (l->state == L_CONFLICT) return NR_CONFLICT;
    if (d->nsess >= set_sess) return NR_SESFULL;
    if (!d->open) return NR_NOCALL;
    if (!(c = conn_new(d))) return NR_NORES;
    c->state = C_NAMING; c->call = n; c->l = l; l->sessions++;
    c->port = 139;
    copy(c->peer, n->call, 16);
    c->ask.fn = located; c->ask.arg = c; c->refs++;
    ask_name(d, n->call, &c->ask);
    return NR_PENDING;
}
vu32 sess_listen(struct dev *d, struct ncb *n)
{
    struct lname *l = name_find(d, n->name);
    if (!l || !l->num || l->state == L_LEAVING) return NR_NAME;
    if (l->state == L_CONFLICT) return NR_CONFLICT;
    if (d->nsess >= set_sess) return NR_SESFULL;
    return put_ncb(&l->listens, n) ? NR_PENDING : NR_NORES;
}
vu32 sess_hangup(struct dev *d, struct ncb *n)
{
    struct conn *c = sess_of(d, n->lsn);
    if (!c) return NR_LSN;
    if (c->cur && c->inrecv) { cut(c); over(c, NR_CLOSED); }    /* (its buffer is VTCP's until then) */
    else { leave(c); over(c, NR_CLOSED); }
    complete(n, NR_OK);
    return NR_PENDING;
}
vu32 sess_send(struct dev *d, struct ncb *n)
{
    struct conn *c = sess_of(d, n->lsn);
    struct sreq *s;
    vu32 cmd = n->cmd & 0x7F, two = cmd == 0x17 || cmd == 0x72;
    vu16 m = 0;
    vu8 *q = 0;
    if (!c) return NR_LSN;
    if (c->state != C_UP) return NR_CLOSED;
    if (two) { copy(&m, n->call, 2); copy(&q, n->call + 2, 4); }
    if (!(s = send(c, 0, n->buf, n->len, q, m))) return NR_NORES;
    s->n = n; s->left = c->sto; c->out += n->len + m;
    return NR_PENDING;
}
vu32 sess_receive(struct dev *d, struct ncb *n)
{
    struct conn *c = sess_of(d, n->lsn);
    struct req *q;
    if (!c) return NR_LSN;
    if (c->state != C_UP) return NR_CLOSED;
    if (!(q = put_ncb(&c->recvs, n))) return NR_NORES;
    q->left = c->rto;
    pull(c);
    return NR_PENDING;
}
vu32 sess_any(struct dev *d, struct ncb *n)
{
    struct lname *l = 0;
    vu32 i;
    if (n->num != 255) {
        if (!(l = name_num(d, n->num))) return NR_NUM;
        if (l->state == L_LEAVING) return NR_NAME;
    }
    if (!put_ncb(l ? &l->any : &d->any, n)) return NR_NORES;
    for (i = 1; i < NNAMES; i++) if (d->sess[i] && d->sess[i]->stalled && (!l || d->sess[i]->l == l)) { pull(d->sess[i]); break; }
    return NR_PENDING;
}

/* ---- the end of several ---- */

void sess_all(struct dev *d)
{
    vu32 i;
    struct conn *c;
    for (i = 1; i < NNAMES; i++) if ((c = d->sess[i]) != 0) { if (c->cur && c->inrecv) cut(c); else leave(c); over(c, NR_CLOSED); }
}
void sess_limit(struct dev *d, vu32 n) { (void)d; if (n > 253) n = 253; if (n > set_sess) set_sess = n; }
void sess_open(struct dev *d)
{
    TADDR a;
    TREQ r;
    address(&a, d->ip, swap16(139));
    request(&r, 0, nothing, 0);
    if (tdi->openaddr(&r, &a, 6, 0) != T_OK) return;
    d->h139 = r.handle;
    tdi->setevent(d->h139, EV_DISC, ev_disconnect, d);
    tdi->setevent(d->h139, EV_RECEIVE, ev_receive, d);
    stock(d, 0);
    tdi->setevent(d->h139, EV_CONNECT, ev_connect, d);
}
void sess_close(struct dev *d)
{
    struct conn *c;
    vu32 f = lock(), h = d->h139;
    d->h139 = 0;
    while ((c = d->idle) != 0) { d->idle = c->next; cut(c); }
    d->nidle = 0;
    if (h) later(close_own, 0, h);
    work(f);
}

/* ---- time ---- */

static void tick(struct conn *c)
{
    struct ncb *n;
    struct req *q;
    struct sreq *s;
    if (c->timer && !--c->timer) {
        if (c->state == C_AGAIN) { c->state = C_CONNECTING; later(connect, c, 0); }
        else if (c->state == C_CALLED) failed(c, NR_TIMEOUT); else cut(c);
        return;
    }
    if (c->state != C_UP) return;
    if ((q = c->recvs) != 0 && q->left && !--q->left) { c->recvs = q->next; end_req(q, NR_TIMEOUT); }
    for (s = c->sends; s; s = s->next) if (s->n && s->left && !--s->left) {
        n = s->n; s->n = 0;
        complete(n, NR_TIMEOUT);        /* (and its buffer is not ours any more: the session ends) */
        cut(c); over(c, NR_ABORTED);
        return;
    }
    if (set_keep != 0xFFFFFFFF && ++c->idle >= TICKS(set_keep)) send(c, 0x85, 0, 0, 0, 0);
}
void sess_tick(struct dev *d)
{
    struct conn *c;
    for (c = conns; c; c = c->every) if (c->refs && c->d == d && c->state != C_IDLE) tick(c);
}

/* ---- questions ---- */

vu32 sess_status(struct dev *d, struct ncb *n)
{
    struct lname *l = 0;
    struct conn *c;
    struct req *m;
    vu8 h[4], *b = n->buf, e[36];
    vu32 i, j, k = 0, all = 0;
    if (n->len < 4) return NR_BUFLEN;
    if (n->name[0] != '*' && !(l = name_find(d, n->name))) return NR_NAME;
    zero(h, 4);
    h[0] = l ? l->num : 0xFF;
    for (i = 0; i < NNAMES; i++) if (d->names[i] && (!l || d->names[i] == l)) {
        /* (LISTENs and datagrams that wait are not shown, as Microsoft's does) */
        for (m = d->names[i]->any; m; m = m->next) h[3]++;
        for (j = 1; j < NNAMES; j++) if ((c = d->sess[j]) != 0 && c->l == d->names[i]) {
        struct sreq *s;
        zero(e, 36); e[0] = (vu8)c->lsn; e[1] = 3; copy(e + 2, c->l->name, 16); copy(e + 18, c->peer, 16);
        for (m = c->recvs; m; m = m->next) e[34]++;
        for (s = c->sends; s; s = s->next) if (s->n) e[35]++;
        all++;
        if (4 + 36 * (k + 1) <= n->len) { copy(b + 4 + 36 * k, e, 36); k++; }
        }
    }
    h[1] = (vu8)k;
    copy(b, h, 4);
    n->len = (vu16)(4 + 36 * k);
    complete(n, k < all ? NR_INCOMP : NR_OK);
    return NR_PENDING;
}
vu32 sess_list(vu8 *b, vu32 room)
{
    vu32 i, j, k = 0, r = 0, max = room < 53 ? 0 : (room - 53) / 49, v;
    if (room < 4) return 9;
    for (i = 0; i < ndevs; i++) for (j = 0; j < NNAMES; j++) {
        struct lname *l = devs[i].names[j];
        struct conn *c = devs[i].sess[j];
        for (v = 0; v < 2; v++) {
            vu8 *e = b + 4 + 49 * k;
            if (!v) { if (!c) continue; } else { if (!l || !l->listens) continue; }
            if (k >= max) { r = 9; continue; }
            zero(e, 49);
            if (!v) {
                *(vu32 *)e = 7; *(vu32 *)(e + 4) = c->ip; copy(e + 8, c->l->name, 16); copy(e + 24, c->peer, 16);
                *(vu32 *)(e + 40) = c->in; *(vu32 *)(e + 44) = c->out; e[48] = c->haddr != 0;
            } else { *(vu32 *)e = 20; copy(e + 8, l->name, 16); }
            k++;
        }
    }
    *(vu32 *)b = k;
    return r;
}
vu32 sess_cancel(struct dev *d, struct ncb *n)
{
    struct ncb *t = (struct ncb *)n->buf;
    vu32 cmd = t->cmd & 0x7F;
    struct conn *c;
    struct sreq *s;
    if (cmd == 0x10) {
        for (c = conns; c; c = c->every) if (c->refs && c->call == t && c->state < C_CALLED) {
            failed(c, NR_CANCELLED);
            complete(n, NR_OK);
            return NR_PENDING;
        }
        return NR_CANNOT;
    }
    if (!(c = sess_of(d, t->lsn))) return NR_CANNOT;
    if (cmd == 0x15 && (take_ncb(&c->recvs, t) || c->cur && c->cur->n == t && !c->inrecv && take_ncb(&c->cur, t))) {
        complete(t, NR_CANCELLED);
        cut(c); over(c, NR_CLOSED);
        complete(n, NR_OK);
        return NR_PENDING;
    }
    for (s = c->sends; s; s = s->next) if (s->n == t) { cut(c); over(c, NR_CLOSED); return NR_CANNOT; }
    return NR_CANNOT;
}
