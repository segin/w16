/**
 * @file wstcp.c
 * @brief w16's WSTCP.386 (WSTCP, device 0495h): TCP and UDP for WSOCK.386
 * (ARCHITECTURE.md 12.37). It makes VTCP.386's addresses and connections
 * (TDI, "MSTCP") into sockets: data received is kept here until a program
 * asks for it, data sent until it is acknowledged.
 *
 * VTCP calls the event and completion procedures at interrupt time. What they
 * touch is changed with interrupts off; programs' own memory, which may not
 * be present, only with them on. A connection's and an address's record are
 * used again but never given back: VTCP may just be on its way to one.
 */
#include "ws.h"

/* TDI: VTCP's */
#define T_OK        0
#define T_REFUSED   0x0E
#define T_NOTTAKEN  0x17
#define T_MORE      0x18
#define T_PENDING   0xFF
#define EV_CONNECT  0
#define EV_DISC     1
#define EV_RECEIVE  3
#define EV_DGRAM    4
#define EV_URGENT   5
#define D_ABORT     2
#define D_RELEASE   4
#define NBUF_SIG    0x4655424E
#define BIGGEST     65507               /* a datagram */
#define ASKFOR      4380                /* how much is asked for once there is room again */

typedef void (__cdecl *DONE)(void *ctx, vu32 status, vu32 bytes);
#pragma pack(1)
typedef struct ndisbuf { vu32 sig; struct ndisbuf *next; vu8 *data; vu32 offset, size; } NBUF;
typedef struct { vu32 count; vu16 len, type, port; vu32 ip; vu8 zero[8]; } TADDR;
typedef struct { vu32 handle; DONE done; void *ctx; vu32 status; } TREQ;
typedef struct { vu32 datalen; void *data; vu32 optlen; void *opt; vu32 addrlen; TADDR *addr; } TINFO;
typedef struct { vu32 entity, instance, class, type, id; } TID;
typedef struct { DONE done; void *ctx; TINFO *accept, *info; } ECONN;
/** where an event's data is to go that did not come with it */
typedef struct { NBUF *buf; vu32 size; DONE done; void *ctx; vu16 *flags; } ERECV;
struct tdi {
    vu32 (__cdecl *openaddr)(TREQ *r, TADDR *where, vu32 proto, vu8 *opt);
    vu32 (__cdecl *closeaddr)(TREQ *r);
    vu32 (__cdecl *openconn)(TREQ *r, void *ctx);
    vu32 (__cdecl *closeconn)(TREQ *r);
    vu32 (__cdecl *assoc)(TREQ *r, vu32 addr);
    vu32 (__cdecl *disassoc)(TREQ *r);
    vu32 (__cdecl *connect)(TREQ *r, vu32 *ms, TINFO *to, TINFO *back);
    vu32 (__cdecl *disconnect)(TREQ *r, vu32 *ms, vu32 flags, TINFO *info, TINFO *back);
    void *listen, *accept;
    vu32 (__cdecl *receive)(TREQ *r, vu16 *flags, vu32 *n, NBUF *b);
    vu32 (__cdecl *send)(TREQ *r, vu32 flags, vu32 n, NBUF *b);
    vu32 (__cdecl *senddg)(TREQ *r, TINFO *to, vu32 n, vu32 *sent, NBUF *b);
    void *recvdg;
    vu32 (__cdecl *setevent)(vu32 handle, vu32 type, void *proc, void *ctx);
    vu32 (__cdecl *query)(TREQ *r, vu32 type, NBUF *b, vu32 *size, vu32 isconn);
    void *none[2];
    vu32 (__cdecl *query_ex)(TREQ *r, TID *id, NBUF *b, vu32 *size, void *ctx);
    vu32 (__cdecl *set_ex)(TREQ *r, TID *id, void *buf, vu32 size);
};
#pragma pack()

void __cdecl vtdi_version(struct vregs *r);
void __cdecl vip_version(struct vregs *r);
void __cdecl wsock_version(struct vregs *r);
void __cdecl wsock_register(struct vregs *r);
struct tdi *__cdecl td_lookup(const char *name);
vu32 __cdecl vip_echo(void *req, vu32 *reqn, void *rep, vu32 *repn);
void __cdecl ws_signal(struct sock *s, vu32 ev, vu32 error);

/** some data, its bytes behind it */
struct data { struct data *next; vu32 size, len, off; struct conn *c; NBUF b; TREQ r; struct sockaddr from; struct ao *ao; ERECV e; vu16 flags; };
#define BYTES(d) ((vu8 *)((d) + 1))
struct queue { struct data *first, *last; vu32 bytes; };

/** an address: a socket's, and those of the connections it took */
struct ao { struct ao *next; vu32 refs, handle, ip, proto; vu16 port; struct tsock *s; };
/** a connection */
struct conn {
    struct conn *next;
    struct tsock *s;                    /* 0: not a program's (yet, any more) */
    struct ao *ao;
    vu32 refs;                          /* what is under way, and whether it is open */
    vu32 handle;
    vu8 open, up, fin, reset, refused, asking;
    vu8 leaving;                        /* closed: until all is sent */
    vu8 wantend;                        /* our side's end: once all sent is acknowledged */
    vu32 endtime;
    vu8 ending;                         /* our side's end: 1 on its way, 2 there */
    struct queue q, oob;
    vu32 sending;                       /* bytes not acknowledged */
    struct sockaddr remote, local;
    struct data *room;                  /* asked for */
};
/** a socket: WSOCK's part first */
struct tsock {
    struct sock w;
    struct sockaddr local, remote;
    struct ao *ao;
    struct conn *c;
    struct conn *idle, *ready;          /* a listener's */
    struct queue q;                     /* datagrams */
    vu32 flags, mttl, mif;
    vu8 listens;
    vu8 blocked;                        /* no room for data to send was there */
};
/** (Microsoft's WSOCK keeps the 0 a program gave for the protocol) */
#define PROTO(w) ((w)->type == 1 ? 6u : 17u)
#define TF_1234     1
#define TF_NODELAY  8

static struct tdi *tdi;
static struct ao *aos, *freeaos;
static struct conn *freeconns;

static vu32 least(vu32 a, vu32 b) { return a < b ? a : b; }
static void zero(void *d, vu32 n) { vu8 *p = d; while (n--) *p++ = 0; }
void movs(void *d, const void *s, vu32 n);
#pragma aux movs = "mov eax, ecx" "shr ecx, 2" "rep movsd" "mov ecx, eax" "and ecx, 3" "rep movsb" \
    parm [edi] [esi] [ecx] modify exact [eax ecx esi edi];
static void *alloc(vu32 n) { void *p = ifs_getheap(n); if (p) zero(p, n); return p; }
/* Buffers kept ready: at interrupt time IFSMGR has little to give. */
static const vu32 roomof[3] = { 128, 1536, ASKFOR };
static struct { struct data *first; vu32 n, want; } ready[3];
static vu32 nsocks;

static void data_free(struct data *d)
{
    vu32 k = d->size, f;
    if (k < 3) {
        f = lock();
        if (ready[k].n < 2 * ready[k].want) { d->next = ready[k].first; ready[k].first = d; ready[k].n++; d = 0; }
        unlock(f);
    }
    if (d) ifs_retheap(d);
}
static struct data *data_new(vu32 n)
{
    struct data *d = 0;
    vu32 k, f;
    for (k = 0; k < 3 && n > roomof[k]; k++) ;
    if (k < 3) {
        f = lock();
        if ((d = ready[k].first) != 0) { ready[k].first = d->next; ready[k].n--; }
        unlock(f);
    }
    if (!d) d = ifs_getheap(sizeof *d + (k < 3 ? roomof[k] : n));
    if (d) {
        zero(d, sizeof *d);
        d->len = n; d->size = k;
        d->b.sig = NBUF_SIG; d->b.data = BYTES(d); d->b.size = n;
    }
    return d;
}
/** @brief Buffers made ready again, as many as the sockets may need. Not at
 *         interrupt time. */
static void data_ready(void)
{
    static const vu32 base[3] = { 16, 12, 2 }, each[3] = { 4, 4, 1 }, most[3] = { 128, 96, 16 };
    struct data *d;
    vu32 k, w, any = 0;
    for (k = 0; k < 3; k++) {
        w = base[k] + each[k] * nsocks;
        ready[k].want = w < most[k] ? w : most[k];
        while (ready[k].n < ready[k].want) {
            ifs_fillspare();
            if (!(d = ifs_getheap(sizeof *d + roomof[k]))) return;
            d->size = k;
            data_free(d);
            any = 1;
        }
    }
    if (any) ifs_fillspare();           /* (VTCP needs of it too) */
}
static void put(struct queue *q, struct data *d)
{
    d->next = 0;
    if (q->first) q->last->next = d; else q->first = d;
    q->last = d; q->bytes += d->len - d->off;
}
static void drain(struct queue *q)
{
    struct data *d;
    vu32 f = lock();
    while ((d = q->first) != 0) { q->first = d->next; data_free(d); }
    q->bytes = 0;
    unlock(f);
}
/** @brief TDI's result as Windows Sockets' error. */
static vu32 error(vu32 t)
{
    static const vu16 e[0x23] = { 0, ENOBUFS, EADDRINUSE, EADDRNOTAVAIL, ENOBUFS, EINVAL, EADDRNOTAVAIL, EINVAL, EINVAL,
        EMSGSIZE, EINVAL, EINVAL, EINVAL, EINVAL, ECONNREFUSED, EINVAL, EINVAL, EINVAL, EINVAL, ECONNABORTED, ECONNRESET,
        ETIMEDOUT, 10101, EINVAL, EINVAL, EINVAL, EINVAL, ENETUNREACH, EHOSTUNREACH, ENETUNREACH, 10071, EINVAL,
        ETIMEDOUT, EFAULT, EINTR };     /* (20h, a connection nobody answered: Microsoft's says EINTR) */
    return t < 0x23 ? e[t] : t == 0x23 ? EMSGSIZE : EINVAL;
}
static void __cdecl nothing(void *ctx, vu32 status, vu32 bytes) { (void)ctx; (void)status; (void)bytes; }
static void request(TREQ *r, vu32 handle, DONE done, void *ctx) { r->handle = handle; r->done = done; r->ctx = ctx; r->status = 0; }
static void address(TADDR *a, struct sockaddr *s)
{
    zero(a, sizeof *a);
    a->count = 1; a->len = 14; a->type = 2; a->port = s->port; a->ip = s->ip;
}
/** @brief The address VTCP gave an address or a connection. */
static void whatis(vu32 handle, vu32 isconn, struct sockaddr *s)
{
    struct { vu32 count; TADDR a; vu8 more[8]; } x;
    NBUF b;
    TREQ r;
    vu32 n = 26;
    zero(&x, sizeof x);
    b.sig = NBUF_SIG; b.next = 0; b.data = (vu8 *)&x; b.offset = 0; b.size = n;
    request(&r, handle, nothing, 0);
    if (tdi->query(&r, 3, &b, &n, isconn) == T_OK) { s->family = 2; s->port = x.a.port; s->ip = x.a.ip; }
}
static void tcp_option(struct conn *c, vu32 id, vu32 v)
{
    TID t;
    TREQ r;
    t.entity = 0x400; t.instance = 0; t.class = 0x200; t.type = 0x300; t.id = id;
    request(&r, c->handle, nothing, 0);
    tdi->set_ex(&r, &t, &v, 4);
}
/** @brief A new connection gets what the program had set before. */
static void tcp_options(struct tsock *s, struct conn *c)
{
    if (s->flags & TF_NODELAY) tcp_option(c, 1, 1);
    if (s->w.options & OPT_KEEPALIVE) tcp_option(c, 2, 1);
    if (s->w.options & OPT_OOBINLINE) tcp_option(c, 3, 1);
    if (s->w.rcvbuf != 0x2000) tcp_option(c, 6, s->w.rcvbuf);
}

/* ---- addresses and connections ---- */

static void ao_release(struct ao *a)
{
    struct ao **p;
    TREQ r;
    vu32 f = lock();
    if (--a->refs) { unlock(f); return; }
    for (p = &aos; *p != a; p = &(*p)->next) ;
    *p = a->next;
    unlock(f);
    request(&r, a->handle, nothing, 0);
    tdi->closeaddr(&r);
    f = lock(); a->next = freeaos; freeaos = a; unlock(f);
}
/** @brief Something about a connection is over. */
static void conn_release(struct conn *c)
{
    struct ao *a;
    vu32 f = lock();
    if (--c->refs) { unlock(f); return; }
    a = c->ao;
    unlock(f);
    drain(&c->q); drain(&c->oob);
    if (a) ao_release(a);
    f = lock(); c->next = freeconns; freeconns = c; unlock(f);
}
static struct conn *conn_new(struct ao *a)
{
    struct conn *c;
    TREQ r;
    vu32 f = lock(), h;
    if ((c = freeconns) != 0) freeconns = c->next;
    unlock(f);
    if (c) zero(c, sizeof *c);
    else if (!(c = alloc(sizeof *c))) return 0;
    request(&r, 0, nothing, 0);
    if (tdi->openconn(&r, c) != T_OK) { f = lock(); c->next = freeconns; freeconns = c; unlock(f); return 0; }
    h = c->handle = r.handle;
    c->refs = 1; c->open = 1;
    f = lock(); c->ao = a; a->refs++; unlock(f);
    request(&r, h, nothing, 0);
    tdi->assoc(&r, a->handle);
    return c;
}
/** @brief VTCP's connection closed: cut off, if it is still there. */
static void conn_close(struct conn *c)
{
    TREQ r;
    vu32 f = lock();
    if (!c->open) { unlock(f); return; }
    c->open = 0; c->s = 0;
    unlock(f);
    request(&r, c->handle, nothing, 0);
    tdi->closeconn(&r);
    conn_release(c);
}

/** the socket that has this connection; a listener's are nobody's until accept */
#define OWNER(c) ((c)->s && (c)->s->c == (c) ? (c)->s : 0)

/* ---- VTCP's events: at interrupt time ---- */

/** @brief The rest of some data is there. */
static void __cdecl data_rest(struct data *d, vu32 status, vu32 bytes)
{
    struct conn *c = d->c;
    vu32 f = lock();
    (void)status;
    d->len = d->off + bytes; d->off = 0;
    if (d->len && c->open && !c->leaving) {
        put(&c->q, d);
        if (OWNER(c)) ws_signal(&c->s->w, FD_READ, 0);
        d = 0;
    }
    unlock(f);
    if (d) data_free(d);
    conn_release(c);
}
/** @brief Data. @param n so much is here @param all so much there is @return
 *         T_OK: taken; T_MORE: the rest into what e says; T_NOTTAKEN: asked
 *         for later */
static vu32 __cdecl ev_receive(void *ctx, struct conn *c, vu32 flags, vu32 n, vu32 all, vu32 *taken, vu8 *p, ERECV *e)
{
    struct data *d;
    vu32 f = lock(), r = T_OK;
    (void)ctx; (void)flags;
    if (all < n) all = n;
    if (!c->open || c->leaving || OWNER(c) && c->s->w.options & OPT_NORECV) *taken = n;     /* (nobody wants it) */
    else if (c->q.bytes > (c->s ? c->s->w.rcvbuf : 0x2000) || !(d = data_new(all))
             && !(d = data_new(all = n < ASKFOR ? least(all, ASKFOR) : n))) { c->refused = 1; r = T_NOTTAKEN; }
    else {
        movs(BYTES(d), p, n);
        *taken = n;
        if (n < all) {
            d->off = n; d->c = c; c->refs++;    /* (off: how much is here, until data_rest()) */
            d->b.data = BYTES(d) + n; d->b.size = all - n;
            e->buf = &d->b; e->size = all - n; e->done = (DONE)data_rest; e->ctx = d; e->flags = 0;
            r = T_MORE;
        } else {
            put(&c->q, d);
            if (OWNER(c)) ws_signal(&c->s->w, FD_READ, 0);
        }
    }
    unlock(f);
    return r;
}
/** @brief A byte of urgent data. */
static vu32 __cdecl ev_urgent(void *ctx, struct conn *c, vu32 flags, vu32 n, vu32 all, vu32 *taken, vu8 *p, void *e)
{
    struct data *d;
    vu32 f = lock();
    (void)ctx; (void)flags; (void)all; (void)e;
    *taken = n;
    if (c->open && !c->leaving && (d = data_new(n)) != 0) {
        movs(BYTES(d), p, n);
        put(&c->oob, d);
        if (OWNER(c)) ws_signal(&c->s->w, FD_OOB, 0);
    }
    unlock(f);
    return T_OK;
}
/** @brief The end is told of when all before it is read. Locked. */
static void ended(struct conn *c)
{
    if (!OWNER(c)) return;
    if (c->reset) {
        c->s->w.errors |= 1; c->s->w.state = ST_ENDED;
        ws_signal(&c->s->w, FD_CLOSE, ECONNRESET);
    } else if (c->fin && !c->q.first) ws_signal(&c->s->w, FD_CLOSE, 0);
}
static vu32 __cdecl ev_disconnect(void *ctx, struct conn *c, vu32 n, void *data, vu32 optn, void *opt, vu32 flags)
{
    vu32 f = lock(), over = 0;
    (void)ctx; (void)n; (void)data; (void)optn; (void)opt;
    if (c->open) {
        if (flags & D_ABORT) c->reset = 1; else c->fin = 1;
        ended(c);
        over = c->leaving && (c->reset || c->ending == 2);
    }
    unlock(f);
    if (over) conn_close(c);
    return T_OK;
}
/** @brief A datagram, complete, for a socket if it wants it. Locked. */
static void datagram(struct ao *a, struct data *d)
{
    struct tsock *s = a->s;
    if (s && !(s->w.options & OPT_NORECV) && s->q.bytes <= s->w.rcvbuf
        && (s->w.state != ST_CONNECTED || d->from.ip == s->remote.ip && d->from.port == s->remote.port)) {
        put(&s->q, d);
        ws_signal(&s->w, FD_READ, 0);
    } else data_free(d);
}
/** @brief The rest of a datagram is there. */
static void __cdecl datagram_rest(struct data *d, vu32 status, vu32 bytes)
{
    vu32 f = lock();
    if (status != T_OK && !bytes) data_free(d);
    else datagram(d->ao, d);
    unlock(f);
}
/** @brief A datagram, or its beginning. @param n so much is here @param all
 *         so much it is @return T_MORE: the rest into what more says */
static vu32 __cdecl ev_datagram(struct ao *a, vu32 fromlen, TADDR *from, vu32 optlen, void *opt, vu32 flags, vu32 n,
    vu32 all, vu32 *taken, vu8 *p, ERECV **more)
{
    struct data *d;
    vu32 f, r = T_OK;
    (void)fromlen; (void)optlen; (void)opt; (void)flags;
    *taken = n;
    if (!a->s || !(d = data_new(all))) return T_OK;
    movs(BYTES(d), p, n);
    d->from.family = 2; d->from.port = from->port; d->from.ip = from->ip;
    f = lock();
    if (n < all) {
        d->ao = a;
        d->b.data = BYTES(d) + n; d->b.size = all - n;
        d->e.buf = &d->b; d->e.size = all - n; d->e.done = (DONE)datagram_rest; d->e.ctx = d; d->e.flags = 0;
        *more = &d->e;
        r = T_MORE;
    } else datagram(a, d);
    unlock(f);
    return r;
}
/** @brief One more connection for a listener to take. */
static int stock(struct tsock *s, struct ao *a)
{
    struct conn *c = conn_new(a);
    vu32 f;
    if (!c) return 0;
    f = lock();
    if (a->s == s) { c->s = s; c->next = s->idle; s->idle = c; unlock(f); return 1; }
    unlock(f);
    conn_close(c);
    return 0;
}
/** @brief A listener's connection is there, or not after all. */
static void __cdecl accepted(struct conn *c, vu32 status, vu32 bytes)
{
    struct conn **p;
    struct tsock *s;
    vu32 f = lock();
    (void)bytes;
    c->asking = 0;
    s = c->open ? c->s : 0;
    if (s) {
        for (p = &s->idle; *p && *p != c; p = &(*p)->next) ;
        if (*p) *p = c->next;
        c->next = 0;
        if (status == T_OK) {
            for (p = &s->ready; *p; p = &(*p)->next) ;
            *p = c;
            s->w.pending++; c->up = 1;
            ws_signal(&s->w, FD_ACCEPT, 0);
        }
    }
    unlock(f);
    if (s && status != T_OK) { stock(s, c->ao); conn_close(c); }
    conn_release(c);
}
/** @brief Somebody wants a connection. @return T_MORE: yes, with cctx */
static vu32 __cdecl ev_connect(struct ao *a, vu32 fromlen, TADDR *from, vu32 n, void *data, vu32 optn, void *opt,
    struct conn **cctx, ECONN *e)
{
    struct conn *c = 0;
    vu32 f = lock();
    (void)fromlen; (void)n; (void)data; (void)optn; (void)opt;
    if (a->s && a->s->w.state == ST_LISTEN) for (c = a->s->idle; c && c->asking; c = c->next) ;
    if (c) {
        c->asking = 1; c->refs++;
        c->remote.family = 2; c->remote.port = from->port; c->remote.ip = from->ip;
        *cctx = c;
        e->done = (DONE)accepted; e->ctx = c; e->accept = e->info = 0;
    }
    unlock(f);
    return c ? T_MORE : T_NOTTAKEN;
}

/* ---- completions ---- */

static void __cdecl connected(struct conn *c, vu32 status, vu32 bytes)
{
    struct sockaddr a;
    struct tsock *s;
    vu32 f;
    (void)bytes;
    zero(&a, sizeof a);
    if (status == T_OK && c->open) {
        whatis(c->handle, 1, &a);
        if (c->s) tcp_options(c->s, c);
    }
    f = lock();
    if (c->open && (s = c->s) != 0) {
        if (status == T_OK) {
            s->w.state = ST_CONNECTED; c->up = 1;
            if (a.family) s->local = a;
            s->w.remote = (struct sockaddr *)&s->remote; s->w.remotelen = 16;
        } else s->w.state = ST_BOUND;
        s->w.disabled = status == T_OK ? 0 : s->w.disabled & ~FD_CONNECT;
        ws_signal(&s->w, FD_CONNECT, error(status));
        if (status == T_OK) {
            ws_signal(&s->w, FD_WRITE, 0);
            if (c->q.first) ws_signal(&s->w, FD_READ, 0);
            if (c->fin || c->reset) ended(c);
        }
    }
    unlock(f);
    conn_release(c);
}
static void leave(struct conn *c, vu32 ms);
static void __cdecl sent(struct data *d, vu32 status, vu32 bytes)
{
    struct conn *c = d->c;
    vu32 f = lock(), end = 0;
    (void)status; (void)bytes;
    c->sending -= d->len;
    if (!c->sending && c->wantend && c->open) { c->wantend = 0; end = 1; }
    if (OWNER(c) && c->s->blocked && c->sending <= c->s->w.sndbuf) { c->s->blocked = 0; ws_signal(&c->s->w, FD_WRITE, 0); }
    unlock(f);
    data_free(d);
    if (end) leave(c, c->endtime);
    conn_release(c);
}
static void __cdecl datagram_sent(struct data *d, vu32 status, vu32 bytes) { (void)status; (void)bytes; data_free(d); }
/** @brief What was refused once has come after all. */
static void __cdecl received(struct conn *c, vu32 status, vu32 bytes)
{
    struct data *d;
    vu32 f = lock();
    (void)status;
    d = c->room; c->room = 0;
    if (d && bytes && c->open && !c->leaving) {
        d->len = bytes;
        put(&c->q, d);
        d = 0;
        if (OWNER(c)) ws_signal(&c->s->w, FD_READ, 0);
    }
    unlock(f);
    if (d) data_free(d);
    conn_release(c);
}
/** @brief Our side's end has arrived, or never will. */
static void __cdecl left(struct conn *c, vu32 status, vu32 bytes)
{
    (void)bytes;
    c->ending = 2;
    if (c->leaving && (c->fin || c->reset || status != T_OK)) conn_close(c);    /* (else with the other side's end) */
    conn_release(c);
}
/** @brief Our side of a connection ends once all is sent: left() is told. */
static void leave(struct conn *c, vu32 ms)
{
    TREQ r;
    vu32 f = lock();
    c->ending = 1; c->endtime = ms;
    if (c->sending) { c->wantend = 1; unlock(f); return; }      /* (sent() comes back here) */
    c->refs++;
    unlock(f);
    request(&r, c->handle, (DONE)left, c);
    if (tdi->disconnect(&r, ms ? &ms : 0, D_RELEASE, 0, 0) != T_PENDING) left(c, T_OK, 0);
}
/** @brief Room again: VTCP asked for what it had to keep. */
static void ask(struct conn *c)
{
    struct data *d;
    TREQ r;
    vu32 f;
    if (!c->refused || c->room || c->q.bytes > c->s->w.rcvbuf || !(d = data_new(ASKFOR))) return;
    d->flags = 0x20; d->e.size = ASKFOR;        /* (ordinary data; both are written to at the end) */
    f = lock();
    c->refused = 0; c->room = d; c->refs++;
    unlock(f);
    request(&r, c->handle, (DONE)received, c);
    if (tdi->receive(&r, &d->flags, &d->e.size, &d->b) != T_PENDING) received(c, T_OK, 0);
}

/* ---- the procedures for WSOCK ---- */

/** @brief Something may be told of again: Microsoft's WSOCK leaves that to
 *         us, and tells nothing that is so already. Locked. */
static void again(struct sock *w, vu32 ev) { w->disabled &= ~ev; w->active &= ~ev; }


static vu32 __cdecl p_knows(vu32 af, vu32 type, vu32 proto)
{
    if (!af && !type && (proto == 6 || proto == 17)) return 0;
    if (af != 2 && (af || proto != 6 && proto != 17)) return EAFNOSUPPORT;
    if (type > 2) return ESOCKTNOSUPPORT;
    if (proto && proto != 6 && proto != 17) return EPROTONOSUPPORT;
    if (type == 1 && proto == 17 || type == 2 && proto == 6) return EPROTOTYPE;
    return type || proto ? 0 : EINVAL;
}
/** @brief WSOCK's list of who waits: empty as Microsoft's wants it. */
static void no_notes(struct sock *w) { w->notes = (struct note *)&w->notes; w->notes2 = (vu32)&w->notes; }
/** @brief A socket more: IFSMGR's heap made to grow now, by using and giving
 *         back a piece. What a program does not read at once VTCP has to keep,
 *         a window full for each connection, and only gets free memory then. */
static void heap_ready(void)
{
    void *p;
    vu32 n = 0x4000 + 0x2400 * (nsocks < 8 ? nsocks : 8);
    data_ready();
    ifs_fillspare();
    if ((p = ifs_getheap(n)) != 0) ifs_retheap(p);
    ifs_fillspare();
}
static struct sock *__cdecl p_create(void)
{
    struct tsock *s = alloc(sizeof *s);
    if (!s) return 0;
    nsocks++;
    heap_ready();
    s->w.sndbuf = s->w.rcvbuf = 0x2000;
    s->w.local = &s->local; s->w.remote = &s->remote;
    s->local.family = s->remote.family = 2;
    s->mttl = 1;
    no_notes(&s->w);
    return &s->w;
}
/** @brief A connection no program has any more: ended in order, or cut off if
 *         there is data nobody read. */
static void conn_end(struct conn *c, vu32 cut, vu32 ms)
{
    vu32 f = lock(), begin = 0;
    c->s = 0;
    if (!c->up || c->reset || c->q.first || c->refused || c->ending == 2 && c->fin) cut = 1;
    if (!cut) { c->leaving = 1; begin = !c->ending; }   /* (left() or ev_disconnect() closes it) */
    unlock(f);
    if (cut) conn_close(c);
    else if (begin) leave(c, ms);
}
static vu32 __cdecl p_close(struct sock *w)
{
    struct tsock *s = (struct tsock *)w;
    struct conn *c, *n, *idle, *ready;
    struct ao *a = s->ao;
    vu32 f, listens;
    f = lock();
    listens = a && a->s == s && s->listens;     /* (the state may be WSOCK's for closed already) */
    if (a && a->s == s) a->s = 0;
    idle = s->idle; ready = s->ready;
    for (n = idle; n; n = n->next) n->s = 0;
    unlock(f);
    if (listens) tdi->setevent(a->handle, EV_CONNECT, 0, 0);
    for (c = idle; c; c = n) { n = c->next; conn_close(c); }
    for (c = ready; c; c = n) { n = c->next; conn_end(c, 0, 0); }
    if (s->c) conn_end(s->c, w->linger && !w->lingertime, w->linger ? (vu32)w->lingertime * 1000 : 0);
    drain(&s->q);
    if (a) ao_release(a);
    ifs_retheap(s);
    nsocks--;
    return 0;
}
/** @brief An address for a socket. @return an error, 0: bound */
static vu32 __cdecl p_bind(struct sock *w, struct sockaddr *at, vu32 len)
{
    struct tsock *s = (struct tsock *)w;
    struct sockaddr where;
    struct ao *a;
    vu32 st, f;
    vu8 opt[2];
    TADDR t;
    TREQ r;
    if (w->state != ST_OPEN) return EINVAL;
    if (!at || len < 16) return EFAULT;
    if (at->family != 2) return EAFNOSUPPORT;
    where = *at;
    f = lock();
    if (!(w->options & OPT_REUSE) && where.port)
        for (a = aos; a; a = a->next)
            if (a->proto == PROTO(w) && a->port == where.port && a->ip == where.ip) { unlock(f); return EADDRINUSE; }
    if ((a = freeaos) != 0) freeaos = a->next;
    unlock(f);
    if (a) zero(a, sizeof *a);
    else if (!(a = alloc(sizeof *a))) return ENOBUFS;
    address(&t, &where);
    opt[0] = 1; opt[1] = 0;             /* (used twice? that was looked at above) */
    request(&r, 0, nothing, 0);
    if ((st = tdi->openaddr(&r, &t, PROTO(w), opt)) != T_OK) {
        f = lock(); a->next = freeaos; freeaos = a; unlock(f);
        return error(st);
    }
    a->handle = r.handle; a->refs = 1; a->ip = where.ip; a->port = where.port; a->proto = PROTO(w); a->s = s;
    whatis(a->handle, 0, &where);
    a->port = where.port;
    zero(&s->local, sizeof s->local);
    s->local.family = 2; s->local.port = where.port; s->local.ip = a->ip;
    w->local = &s->local; w->locallen = 16;
    s->ao = a;
    f = lock(); a->next = aos; aos = a; w->state = ST_BOUND; unlock(f);
    if (w->type == 2) tdi->setevent(a->handle, EV_DGRAM, ev_datagram, a);
    else {
        tdi->setevent(a->handle, EV_DISC, ev_disconnect, a);
        tdi->setevent(a->handle, EV_RECEIVE, ev_receive, a);
        tdi->setevent(a->handle, EV_URGENT, ev_urgent, a);
    }
    return 0;
}
static vu32 bound(struct sock *w)
{
    struct sockaddr any;
    if (w->state != ST_OPEN) return 0;
    zero(&any, sizeof any);
    any.family = 2;
    return p_bind(w, &any, 16);
}
static vu32 __cdecl p_accept(struct sock *w, struct sock **made, vu32 handle)
{
    struct tsock *s = (struct tsock *)w, *n;
    struct conn *c;
    struct sockaddr a;
    vu32 f;
    if (!s->ready) return EWOULDBLOCK;
    if (!(n = alloc(sizeof *n))) return ENOBUFS;
    nsocks++;
    heap_ready();
    f = lock();
    c = s->ready; s->ready = c->next; c->next = 0;
    if (w->pending) w->pending--;
    unlock(f);
    a = s->local;
    whatis(c->handle, 1, &a);
    n->w = *w;
    n->w.next = n->w.prev = 0; no_notes(&n->w);
    n->w.local = &n->local; n->w.remote = &n->remote; n->w.locallen = n->w.remotelen = 16;
    n->w.state = ST_CONNECTED; n->w.active = 0; n->w.disabled = 0; n->w.errors = 0; n->w.pending = 0;
    n->w.handle = handle;
    n->flags = s->flags; n->mttl = 1;
    n->local = a; n->remote = c->remote;
    n->ao = s->ao;
    f = lock(); n->ao->refs++; n->c = c; c->s = n; c->up = 1; unlock(f);
    tcp_options(n, c);
    stock(s, s->ao);
    f = lock();
    ws_signal(&n->w, FD_WRITE, 0);
    if (c->q.first) ws_signal(&n->w, FD_READ, 0);
    if (c->oob.first) ws_signal(&n->w, FD_OOB, 0);
    if (c->fin || c->reset) ended(c);
    again(w, FD_ACCEPT);
    if (s->ready) ws_signal(w, FD_ACCEPT, 0);
    unlock(f);
    ifs_fillspare();
    *made = &n->w;
    return 0;
}
static vu32 __cdecl p_connect(struct sock *w, struct sockaddr *to, vu32 len)
{
    struct tsock *s = (struct tsock *)w;
    struct sockaddr a;
    struct conn *c;
    struct data *d, **p;
    TADDR t;
    TINFO i;
    TREQ r;
    vu32 st, f;
    if (w->state == ST_LISTEN) return EINVAL;
    if (w->type == 1 && w->state != ST_OPEN && w->state != ST_BOUND) return EISCONN;
    if (!to || len < 16) return EFAULT;
    a = *to;
    zero(a.zero, 8);
    if (a.family != 2) return EAFNOSUPPORT;
    if ((st = bound(w)) != 0) return st;
    if (w->type == 2) {                 /* only whom it talks to */
        if (!a.ip && !a.port) { w->state = ST_BOUND; return 0; }
        if (!a.ip || !a.port) return EADDRNOTAVAIL;
        f = lock();
        s->remote = a; w->remote = &s->remote; w->remotelen = 16; w->state = ST_CONNECTED;
        for (p = &s->q.first, s->q.last = 0; (d = *p) != 0; )
            if (d->from.ip != a.ip || d->from.port != a.port) { *p = d->next; s->q.bytes -= d->len; data_free(d); }
            else { s->q.last = d; p = &d->next; }
        if (!s->q.first) w->active &= ~FD_READ;
        unlock(f);
        return 0;
    }
    if (s->c) { c = s->c; s->c = 0; conn_close(c); }    /* (one that did not come about) */
    if (!(c = conn_new(s->ao))) return ENOBUFS;
    s->remote = a;
    f = lock(); c->s = s; s->c = c; c->refs++; w->state = ST_CONNECTING; unlock(f);
    address(&t, &a);
    zero(&i, sizeof i); i.addrlen = sizeof t; i.addr = &t;
    request(&r, c->handle, (DONE)connected, c);
    st = tdi->connect(&r, 0, &i, 0);
    ifs_fillspare();
    if (st == T_PENDING) return EWOULDBLOCK;
    if (st == T_OK) { connected(c, T_OK, 0); return 0; }
    w->state = ST_BOUND; s->c = 0;
    conn_close(c); conn_release(c);
    return error(st);
}
static vu32 __cdecl p_listen(struct sock *w, vu32 backlog)
{
    struct tsock *s = (struct tsock *)w;
    vu32 i, n = 0, f;
    if (!s->ao) return EINVAL;
    if (!backlog || backlog > 0x7FFF) backlog = 1;
    s->ao->s = s;
    for (i = 0; i < backlog && stock(s, s->ao); i++) n++;
    if (!n) return ENOBUFS;
    f = lock();
    w->backlog = n; w->state = ST_LISTEN; s->listens = 1; w->disabled = 0x37; w->active &= ~FD_WRITE;
    unlock(f);
    tdi->setevent(s->ao->handle, EV_CONNECT, ev_connect, s->ao);
    return 0;
}
/** @brief A stream's data taken out. The program's memory is touched with
 *         interrupts on; only we take from the front. */
static vu32 take(struct queue *q, vu8 *buf, vu32 len, int peek)
{
    struct data *d = q->first;
    vu32 got = 0, n, f;
    while (d && got < len) {
        n = d->len - d->off;
        if (n > len - got) n = len - got;
        movs(buf + got, BYTES(d) + d->off, n);
        got += n;
        if (peek) { d = d->next; continue; }
        f = lock();
        d->off += n; q->bytes -= n;
        if (d->off == d->len) { q->first = d->next; data_free(d); }
        d = q->first;
        unlock(f);
    }
    return got;
}
static vu32 __cdecl p_recv(struct sock *w, vu8 *buf, vu32 len, vu32 flags, struct sockaddr *from, vu32 *fromlen, vu32 *got)
{
    struct tsock *s = (struct tsock *)w;
    struct conn *c = s->c;
    struct data *d;
    vu32 f, r = 0, n;
    *got = 0;
    data_ready();
    if (w->type == 2) {
        if (w->state == ST_OPEN) return EINVAL;
        if (w->options & OPT_NORECV) return ESHUTDOWN;
        if (flags & 1) return EOPNOTSUPP;
        if (from && *fromlen < 16) return EFAULT;
        if (!(d = s->q.first)) return EWOULDBLOCK;
        n = d->len < len ? d->len : len;
        movs(buf, BYTES(d), n);
        if (from) { *from = d->from; *fromlen = 16; }
        *got = n;
        if (d->len > len) r = EMSGSIZE;
        f = lock();
        if (!(flags & 2)) { s->q.first = d->next; s->q.bytes -= d->len; data_free(d); }
        again(w, FD_READ);
        if (s->q.first) ws_signal(w, FD_READ, 0); else w->active &= ~FD_READ;
        unlock(f);
        return r;
    }
    if (!c || w->state != ST_CONNECTED && w->state != ST_ENDED) return w->errors & 1 ? ECONNRESET : ENOTCONN;
    if (w->options & OPT_NORECV) return ESHUTDOWN;
    if (flags & 1) {
        if (w->options & OPT_OOBINLINE) return EINVAL;
        *got = take(&c->oob, buf, len, flags & 2);
        f = lock();
        again(w, FD_OOB);
        if (c->oob.first) ws_signal(w, FD_OOB, 0);
        unlock(f);
        return *got || !len ? 0 : c->reset ? ECONNRESET : c->fin ? 0 : EWOULDBLOCK;
    }
    *got = take(&c->q, buf, len, flags & 2);
    if (from && fromlen && *fromlen >= 16) { *from = s->remote; *fromlen = 16; }
    f = lock();
    again(w, FD_READ);
    if (c->q.first) ws_signal(w, FD_READ, 0);
    unlock(f);
    ask(c);                             /* (what comes now is told of only if nothing was) */
    ifs_fillspare();
    f = lock();
    if (!c->q.first) {
        if (!*got && len) r = c->reset ? ECONNRESET : c->fin ? 0 : EWOULDBLOCK;
        else if (c->fin && !c->reset && !(w->active & FD_CLOSE)) ended(c);
    }
    unlock(f);
    return r;
}
static vu32 __cdecl p_send(struct sock *w, vu8 *buf, vu32 len, vu32 flags, struct sockaddr *to, vu32 tolen, vu32 *done)
{
    struct tsock *s = (struct tsock *)w;
    struct conn *c = s->c;
    struct data *d;
    struct sockaddr a;
    TREQ *r;
    vu32 st, f, n;
    *done = 0;
    if (w->options & OPT_NOSEND) return ESHUTDOWN;
    if (w->type == 2) {
        TADDR t;
        TINFO i;
        if (flags & 1) return EOPNOTSUPP;
        if (to) {
            if (w->state == ST_CONNECTED) return EISCONN;
            if (tolen < 16) return EFAULT;
            a = *to;
            if (a.family != 2) return EAFNOSUPPORT;
            if (a.ip == 0xFFFFFFFF && !(w->options & OPT_BROADCAST)) return EACCES;
        } else if (w->state != ST_CONNECTED) return ENOTCONN;
        else a = s->remote;
        if (len > BIGGEST) return EMSGSIZE;
        if ((st = bound(w)) != 0) return st;
        if (!(d = data_new(len))) return ENOBUFS;
        movs(BYTES(d), buf, len);
        address(&t, &a);
        zero(&i, sizeof i); i.addrlen = sizeof t; i.addr = &t;
        r = &d->r;
        request(r, s->ao->handle, (DONE)datagram_sent, d);
        st = tdi->senddg(r, &i, len, &n, &d->b);
        if (st != T_PENDING) data_free(d);
        if (st != T_PENDING && st != T_OK) return error(st);
        *done = len;
        return 0;
    }
    if (w->errors & 1) return ECONNRESET;
    if (!c || w->state != ST_CONNECTED) return ENOTCONN;
    if (!len) return 0;
    f = lock();
    if (c->sending > w->sndbuf) { s->blocked = 1; w->disabled &= ~FD_WRITE; w->active &= ~FD_WRITE; unlock(f); return EWOULDBLOCK; }
    unlock(f);
    if (!(d = data_new(len))) return ENOBUFS;
    movs(BYTES(d), buf, len);
    d->c = c;
    f = lock(); c->sending += len; c->refs++; unlock(f);
    r = &d->r;
    request(r, c->handle, (DONE)sent, d);
    st = tdi->send(r, flags & 1 ? 0x20 : 0, len, &d->b);
    ifs_fillspare();
    if (st != T_PENDING) sent(d, st, 0);
    if (st != T_PENDING && st != T_OK) return w->errors & 1 ? ECONNRESET : error(st);
    *done = len;
    return 0;
}
static vu32 __cdecl p_unused(void) { return 0; }

/** @brief An option of an address (multicasts). */
static vu32 address_option(struct tsock *s, vu32 id, vu8 *val, vu32 len)
{
    TID t;
    TREQ r;
    t.entity = 0x401; t.instance = 0; t.class = 0x200; t.type = 0x200; t.id = id;
    request(&r, s->ao->handle, nothing, 0);
    return error(tdi->set_ex(&r, &t, val, len));
}
static vu32 __cdecl p_getopt(struct sock *w, vu32 level, vu32 name, vu8 *val, vu32 *len)
{
    struct tsock *s = (struct tsock *)w;
    vu32 v, n;
    if (level == 6 && name == 1) {
        if (w->type != 1) return ENOPROTOOPT;
        v = (s->flags & TF_NODELAY) != 0; n = 1;
    } else if (level == 0) {
        if (w->type != 2 || name < 2 || name > 4) return ENOPROTOOPT;
        v = name == 2 ? s->mif : name == 3 ? s->mttl : 0; n = name == 3 ? 1 : 4;
    } else return level == 6 ? ENOPROTOOPT : EINVAL;
    if (*len < n) return EFAULT;
    if (n == 1 && *len >= 2) n = 2;     /* (a number for who wants one) */
    movs(val, &v, n);
    *len = n;
    return 0;
}
static vu32 __cdecl p_setopt(struct sock *w, vu32 level, vu32 name, vu8 *val, vu32 len)
{
    struct tsock *s = (struct tsock *)w;
    vu32 v = len >= 4 ? *(vu32 *)val : len >= 2 ? *(vu16 *)val : len ? *val : 0, group[2], st;
    vu8 b;
    int there = s->c && w->state == ST_CONNECTED;
    if (level == SOL_SOCKET) switch (name) {
    case SO_SNDBUF: w->sndbuf = v; return 0;
    case SO_RCVBUF:
        w->rcvbuf = v > 0xFF00 ? 0xFF00 : v;
        if (there) { tcp_option(s->c, 6, w->rcvbuf); ask(s->c); }
        return 0;
    case SO_KEEPALIVE: if (there) tcp_option(s->c, 2, (w->options & OPT_KEEPALIVE) != 0); return 0;
    case SO_OOBINLINE: if (there) tcp_option(s->c, 3, (w->options & OPT_OOBINLINE) != 0); return 0;
    case SO_DEBUG: case SO_ACCEPTCONN: case SO_REUSEADDR: case SO_DONTROUTE: case SO_BROADCAST: case SO_LINGER:
    case SO_DONTLINGER: case SO_SNDTIMEO: case SO_RCVTIMEO: case SO_ERROR: case SO_TYPE: return 0;
    case 0x8000:
        if (len < 4 || v != 1234) return ENOPROTOOPT;
        s->flags |= TF_1234;
        return 0;
    default: return EINVAL;
    }
    if (level == 6) {
        if (name != 1 || w->type != 1) return ENOPROTOOPT;
        if (v & 0xFFFF) s->flags |= TF_NODELAY; else s->flags &= ~TF_NODELAY;
        if (there) tcp_option(s->c, 1, (v & 0xFFFF) != 0);
        return 0;
    }
    if (level != 0) return EINVAL;
    if (w->type != 2 || name != 2 && name != 3 && name != 5 && name != 6) return ENOPROTOOPT;
    if (w->state == ST_OPEN) return EINVAL;
    if (name == 3) {
        if (len < 4) v &= 0xFFFF;
        if (v > 255) return EINVAL;
        b = (vu8)v;
        if ((st = address_option(s, 2, &b, 1)) == 0) s->mttl = v;
        return st;
    }
    if (name == 2) {
        if (len < 4) return EFAULT;
        if ((st = address_option(s, 3, (vu8 *)&v, 4)) == 0) s->mif = v;
        return st;
    }
    if (len < 8) return EINVAL;
    movs(group, val, 8);
    return address_option(s, name == 5 ? 6 : 7, (vu8 *)group, 8);
}
static vu32 __cdecl p_ioctl(struct sock *w, vu32 cmd, vu32 *arg)
{
    struct tsock *s = (struct tsock *)w;
    vu32 at[2], n = 8, st;
    TID t;
    TREQ r;
    NBUF b;
    if (cmd == FIONREAD) {
        if (w->type == 2) n = s->q.first ? s->q.first->len : 0;
        else { n = s->c ? s->c->q.bytes : 0; if (n > w->rcvbuf) n = w->rcvbuf; }
        *arg = n;
        return 0;
    }
    if (cmd != SIOCATMARK || w->type != 1 || !(w->options & OPT_OOBINLINE)) return EINVAL;
    if (!s->c) return ENOTCONN;
    at[0] = at[1] = 0;
    b.sig = NBUF_SIG; b.next = 0; b.data = (vu8 *)at; b.offset = 0; b.size = 8;
    t.entity = 0x400; t.instance = 0; t.class = 0x200; t.type = 0x300; t.id = 5;
    request(&r, s->c->handle, nothing, 0);
    st = tdi->query_ex(&r, &t, &b, &n, 0);
    if (st != T_OK) return error(st);
    *arg = !at[0] || !at[1] && !s->c->q.first;  /* (no urgent data is before us) */
    return 0;
}
static vu32 __cdecl p_shutdown(struct sock *w, vu32 how)
{
    struct tsock *s = (struct tsock *)w;
    struct conn *c = s->c;
    vu32 f;
    if (how > 2) return EINVAL;
    if (w->type == 1 && (!c || w->state != ST_CONNECTED && w->state != ST_ENDED)) return ENOTCONN;
    if (how != 1) {
        f = lock(); w->options |= OPT_NORECV; unlock(f);
        if (w->type == 2) drain(&s->q);
        else if (c->q.first || c->refused) {    /* data lost: the other side is to know */
            f = lock(); s->c = 0; w->state = ST_ENDED; w->options |= OPT_NOSEND; unlock(f);
            conn_close(c);
            ws_signal(w, FD_CLOSE, ECONNABORTED);
            return 0;
        }
    }
    if (how) {
        w->options |= OPT_NOSEND;       /* (Microsoft's WSOCK has done that already) */
        if (w->type == 1 && !c->reset && !c->ending) leave(c, 0);
    }
    return 0;
}
/** @brief WsControl: questions to the transport, settings, an echo request. */
static vu32 __cdecl p_control(vu32 action, vu8 *in, vu32 *inlen, vu8 *out, vu32 *outlen)
{
    TREQ r;
    NBUF b;
    TID t;
    vu32 ctx[4], n;
    if (action > 2) return EINVAL;
    if (!in || action != 1 && !out) return 0x57;
    if (action == 2) return vip_echo(in, inlen, out, outlen);
    if (*inlen < (action ? 24u : 36u)) return 0x57;
    request(&r, 0, nothing, 0);
    movs(&t, in, sizeof t);
    if (action) {
        n = *(vu32 *)(in + 20);
        return n > *inlen - 24 ? 0x57 : tdi->set_ex(&r, &t, in + 24, n);
    }
    movs(ctx, in + 20, 16);
    b.sig = NBUF_SIG; b.next = 0; b.data = out; b.offset = 0; b.size = *outlen;
    return tdi->query_ex(&r, &t, &b, outlen, ctx);
}

static struct provider table = {
    p_knows, p_create, p_close, p_bind, p_accept, p_connect, p_listen, p_recv, p_send, p_unused, p_getopt, p_setopt,
    p_ioctl, p_shutdown, p_control };

static int has(void (__cdecl *version)(struct vregs *r))
{
    struct vregs v;
    zero(&v, sizeof v);
    v.eflags = VF_CF;
    version(&v);
    return !(v.eflags & VF_CF);
}
/** @brief The control messages. @param r EAX the message; carry: failed */
void __cdecl wstcp_control(struct vregs *r)
{
    struct vregs v;
    r->eflags &= ~VF_CF;
    if (r->eax != DEVICE_INIT) return;
    if (has(vtdi_version) && has(vip_version) && has(ifs_version) && has(wsock_version) && (tdi = td_lookup("MSTCP")) != 0) {
        zero(&v, sizeof v);
        v.eax = 0x495; v.ebx = 1; v.ecx = (vu32)&table;
        wsock_register(&v);
        if (v.eax) { ifs_fillspare(); return; }
    }
    r->eflags |= VF_CF;
}
