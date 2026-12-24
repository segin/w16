/**
 * @file tdi.c
 * @brief VTCP.386: the transport interface "MSTCP" (ARCHITECTURE.md 12.33):
 * addresses, connections, events, questions. The functions have the C
 * calling convention; a request's completion is called when they return
 * T_PENDING, perhaps before they do.
 */
#include "tcp.h"

#define NCONN 512
#define NADDR 256

struct addr *addrs;
static struct conn *conns[NCONN];
static vu16 aserial = 1;
static vu8 cserial = 1;
static vu32 naddr, nconn;
static vu16 nextport = 1025;

/* ---- addresses ---- */

/** @brief The next address object a packet is for: those of just that
 *         address before those of any. @param after the one before, or 0 */
struct addr *addr_find(vu32 want, vu16 port, vu32 proto, struct addr *after)
{
    struct addr *a;
    if (want && (!after || after->ip)) {
        for (a = after ? after->next : addrs; a; a = a->next)
            if (a->valid && a->ip == want && a->port == port && a->proto == proto) return a;
        after = 0;
    }
    for (a = after ? after->next : addrs; a; a = a->next)
        if (a->valid && !a->ip && a->port == port && a->proto == proto) return a;
    return 0;
}
/** @brief An address object by its handle. */
static struct addr *addr_of(vu32 handle)
{
    struct addr *a;
    for (a = addrs; a && a->handle != handle; a = a->next) ;
    return a && a->valid ? a : 0;
}
/** @brief A connection object by its handle. */
static struct conn *conn_of(vu32 handle)
{
    struct conn *c;
    if ((handle & 0xFFFFFF) >= NCONN) return 0;
    c = conns[handle & 0xFFFFFF];
    return c && c->handle == handle ? c : 0;
}
/** @brief A free connection object by its client's name for it. */
struct conn *conn_find(struct addr *ao, void *ctx)
{
    vu32 i;
    for (i = 0; i < NCONN; i++) if (conns[i] && conns[i]->ao == ao && conns[i]->ctx == ctx && !conns[i]->t) return conns[i];
    return 0;
}
/** @brief A transport address. */
void taddr(TADDR *a, vu32 addr, vu16 port)
{
    zero(a, TADDR_SIZE);
    a->count = 1; a->len = 14; a->type = 2; a->port = port; a->ip = addr;
}
/** @brief Who the other side is, for a client that wants to know. */
void info_fill(TINFO *i, vu32 addr, vu16 port)
{
    if (!i) return;
    i->datalen = 0; i->optlen = 0;
    if (i->addr && i->addrlen >= TADDR_SIZE) { taddr(i->addr, addr, port); i->addrlen = TADDR_SIZE; }
}

/** @brief Is a port in use? One of any address and one of a certain address
 *         go together. @param pick for a port we pick they do not */
static int inuse(vu32 addr, vu16 port, vu32 proto, int pick)
{
    struct addr *a;
    for (a = addrs; a; a = a->next)
        if (a->valid && a->proto == proto && a->port == port && (a->ip == addr || pick && (!a->ip || !addr))) return 1;
    return 0;
}

/** @brief TDI: open an address. @param where it @param proto 6 or 17
 *  @param opt bytes to a 0: 1 the port may be shared, 2 DHCP's */
vu32 __cdecl tdi_openaddr(TREQ *r, TADDR *where, vu32 proto, vu8 *opt)
{
    struct addr *a, **pa;
    vu32 f, i;
    vu16 port;
    if (!where || where->count < 1 || where->type != 2 || where->len < 14) return T_BADADDR;
    if (where->ip && ip.addrtype(where->ip)) return T_BADADDR;
    a = alloc(sizeof *a);
    if (!a) return T_NOMEM;
    for (; opt && *opt; opt++) { if (*opt == 1) a->reuse = 1; else if (*opt == 2) a->dhcp = 1; }
    ip.initopts(&a->opt);
    a->ip = where->ip; a->proto = (vu8)proto; a->ttl = a->opt.ttl; a->mttl = 1; a->xsum = 1; a->valid = 1;
    port = where->port;
    f = lock();
    if (naddr >= NADDR) { unlock(f); mfree(a); return T_NOMEM; }
    if (!port) {
        for (i = 0; i < 3976; i++) {
            port = swap16(nextport);
            nextport = nextport == 5000 ? 1025 : nextport + 1;
            if (!inuse(a->ip, port, proto, 1)) break;
        }
        if (i == 3976) { unlock(f); mfree(a); return T_NOADDR; }
    } else if (!a->reuse && !a->dhcp && inuse(a->ip, port, proto, 0)) { unlock(f); mfree(a); return T_INUSE; }
    a->port = port;
    /* the handle: a number, and which use of it this is */
    for (i = 0; ; i++) { struct addr *x; for (x = addrs; x && (x->handle & 0xFFFF) != i; x = x->next) ; if (!x) break; }
    a->handle = (vu32)aserial << 16 | i;
    if (!++aserial) aserial = 1;
    for (pa = &addrs; *pa; pa = &(*pa)->next) ;         /* (the first to come is the first served) */
    *pa = a; naddr++;
    if (proto == 17) udpstats[us_addrs]++;
    r->handle = a->handle;
    unlock(f);
    return T_OK;
}

/** @brief A client's requests at an address end. Locked. */
static void addr_end(struct addr *a, vu32 status)
{
    struct dreq *q;
    struct conn *c;
    while ((q = a->rcvq) != 0) { a->rcvq = q->next; later(q->done, q->ctx, status, 0); mfree(q); }
    while ((c = a->listens) != 0) { a->listens = c->nextlisten; c->listenflags = 0; later(c->req.done, c->req.ctx, status, 0); c->req.done = 0; }
}
/** @brief TDI: close an address: its connections are cut off. */
vu32 __cdecl tdi_closeaddr(TREQ *r)
{
    struct addr *a, **pa;
    struct mcast *m;
    vu32 f = lock(), i;
    if (!(a = addr_of(r->handle))) {
        /* (one whose IP address went away is there to be closed all the same) */
        for (a = addrs; a && a->handle != r->handle; a = a->next) ;
        if (!a) { unlock(f); return T_ADDRINV; }
    }
    for (pa = &addrs; *pa != a; pa = &(*pa)->next) ;
    *pa = a->next; naddr--;
    if (a->proto == 17 && a->valid) udpstats[us_addrs]--;
    addr_end(a, 7);
    for (i = 0; i < NCONN; i++) if (conns[i] && conns[i]->ao == a) {
        if (conns[i]->t) tcb_abort(conns[i]->t, 7);
        conns[i]->ao = 0;
    }
    work(f);
    while ((m = a->groups) != 0) { a->groups = m->next; ip.setmcast(m->group, m->ifc, 0); mfree(m); }
    ip.freeopts(&a->opt);
    mfree(a);
    return T_OK;
}
/** @brief An IP address is gone: what was bound to it. */
void addr_deleted(vu32 which)
{
    vu32 f = lock();
    struct addr *a;
    for (a = addrs; a; a = a->next) if (a->valid && a->ip && a->ip == which) {
        a->valid = 0;
        if (a->proto == 17) udpstats[us_addrs]--;
        addr_end(a, T_ADDRINV);
    }
    work(f);
}

/* ---- connections ---- */

/** @brief TDI: open a connection object. @param ctx the client's name for it */
vu32 __cdecl tdi_openconn(TREQ *r, void *ctx)
{
    struct conn *c = alloc(sizeof *c);
    static vu32 at;
    vu32 f, i;
    if (!c) return T_NOMEM;
    f = lock();
    if (nconn >= NCONN) { unlock(f); mfree(c); return T_NOMEM; }
    for (i = at; conns[i]; i = (i + 1) % NCONN) ;
    at = (i + 1) % NCONN;               /* (not the same number again at once) */
    c->handle = (vu32)cserial << 24 | i; c->ctx = ctx;
    if (!++cserial) cserial = 1;
    conns[i] = c; nconn++;
    r->handle = c->handle;
    unlock(f);
    return T_OK;
}
/** @brief Take a connection object's listen back. Locked. */
static void unlisten(struct conn *c, vu32 status)
{
    struct conn **pc;
    if (!c->ao) return;
    for (pc = &c->ao->listens; *pc && *pc != c; pc = &(*pc)->nextlisten) ;
    if (*pc) { *pc = c->nextlisten; later(c->req.done, c->req.ctx, status, 0); c->req.done = 0; }
}
/** @brief TDI: close one: what it does is cut off, but a connection that
 *         both sides are done with ends in peace. */
vu32 __cdecl tdi_closeconn(TREQ *r)
{
    vu32 f = lock(), res = T_OK;
    struct conn *c = conn_of(r->handle);
    struct tcb *t;
    if (!c) { unlock(f); return T_NOCONN; }
    unlisten(c, 0x11);
    if ((t = c->t) != 0) {
        if (t->finq && !t->reqdone && !t->sendq && !t->rcvq) { t->c = 0; t->discsaid = 1; }
        else { tcb_abort(t, T_ABORTED); res = T_PENDING; }
        c->t = 0;
    }
    conns[c->handle & 0xFFFFFF] = 0; nconn--;
    if (res == T_PENDING) later(r->done, r->ctx, T_OK, 0);
    work(f);
    mfree(c);
    return res;
}
/** @brief TDI: a connection object gets an address, or loses it. */
vu32 __cdecl tdi_assoc(TREQ *r, vu32 handle)
{
    vu32 f = lock(), res = T_OK;
    struct conn *c = conn_of(r->handle);
    struct addr *a = addr_of(handle);
    if (!a) res = T_ADDRINV;
    else if (!c) res = T_NOCONN;
    else if (c->ao) res = T_ASSOC;
    else c->ao = a;
    unlock(f);
    return res;
}
vu32 __cdecl tdi_disassoc(TREQ *r)
{
    vu32 f = lock(), res = T_OK;
    struct conn *c = conn_of(r->handle);
    if (!c) res = T_NOCONN;
    else if (!c->ao) res = T_NOTASSOC;
    else if (c->t) res = T_ACTIVE;
    else { unlisten(c, T_NOTASSOC); c->ao = 0; }
    work(f);
    return res;
}

/** @brief A time a request may take. @param ms 0 or -1 for ever @return ticks */
static vu32 patience(vu32 *ms) { return ms && *ms && *ms != 0xFFFFFFFF ? *ms / 100 + 1 : 0; }

/** @brief TDI: connect. */
vu32 __cdecl tdi_connect(TREQ *r, vu32 *ms, TINFO *to, TINFO *back)
{
    vu32 f, res;
    struct conn *c;
    if (!to || !to->addr || to->addrlen < 14 || to->addr->type != 2 || to->addr->len < 14 || !to->addr->port
        || ip.addrtype(to->addr->ip) & A_NOTONE) return T_BADADDR;
    f = lock();
    c = conn_of(r->handle);
    res = !c ? T_NOCONN : !c->ao ? T_NOTASSOC : c->t || c->req.done ? T_ACTIVE : T_OK;
    if (res != T_OK) { unlock(f); return res; }
    res = tcp_connect(c, to, patience(ms), r, back);    /* (locked, may unlock) */
    work(f);
    return res;
}
/** @brief TDI: disconnect. @param flags D_ABORT or D_RELEASE */
vu32 __cdecl tdi_disconnect(TREQ *r, vu32 *ms, vu32 flags, TINFO *info, TINFO *back)
{
    vu32 f = lock(), res;
    struct conn *c = conn_of(r->handle);
    (void)info; (void)back;
    if (!c || !c->t) { unlock(f); return T_NOCONN; }
    res = tcp_disconnect(c->t, flags, patience(ms), r);
    work(f);
    return res;
}
/** @brief TDI: wait for a connection to this address. @param flags 1: ask
 *         with tdi_accept */
vu32 __cdecl tdi_listen(TREQ *r, vu32 flags, TINFO *from, TINFO *back)
{
    vu32 f = lock(), res;
    struct conn *c = conn_of(r->handle), **pc;
    (void)from;
    res = !c ? T_NOCONN : !c->ao ? T_NOTASSOC : c->t || c->req.done ? T_ACTIVE : T_PENDING;
    if (res == T_PENDING) {
        c->req = *r; c->listeninfo = back; c->listenflags = (vu16)flags; c->nextlisten = 0;
        for (pc = &c->ao->listens; *pc; pc = &(*pc)->nextlisten) ;
        *pc = c;
    }
    unlock(f);
    return res;
}
/** @brief TDI: take the connection a listen with 1 told of. */
vu32 __cdecl tdi_accept(TREQ *r, TINFO *info, TINFO *back)
{
    vu32 f = lock(), res = T_PENDING;
    struct conn *c = conn_of(r->handle);
    (void)info;
    if (!c || !c->t) res = T_NOCONN;
    else if (c->t->state != S_SYNRCVD || c->t->askconn != 2) res = T_STATE;
    else tcp_accept(c->t, c, r->done, r->ctx, back);
    work(f);
    return res;
}
/** @brief TDI: receive. @param flags R_NORMAL, R_URGENT @param n room, got */
vu32 __cdecl tdi_receive(TREQ *r, vu16 *flags, vu32 *n, NBUF *b)
{
    vu32 f = lock(), res;
    struct conn *c = conn_of(r->handle);
    res = c && c->t ? tcp_receive(c->t, flags, n, b, r) : T_NOCONN;
    work(f);
    return res;
}
/** @brief TDI: send. @param flags R_NORMAL, 20h: urgent */
vu32 __cdecl tdi_send(TREQ *r, vu32 flags, vu32 n, NBUF *b)
{
    vu32 f = lock(), res;
    struct conn *c = conn_of(r->handle);
    res = c && c->t ? tcp_send(c->t, flags, n, b, r) : T_NOCONN;
    work(f);
    return res;
}

/** @brief TDI: whom an address's events go to. @param proc 0: nobody */
vu32 __cdecl tdi_setevent(vu32 handle, vu32 type, void *proc, void *ctx)
{
    vu32 f, res = T_OK;
    struct addr *a;
    if (type >= NEV) return T_BADEVENT;
    f = lock();
    if (!(a = addr_of(handle))) res = T_ADDRINV;
    else { a->ev[type].proc = (ANYFN)proc; a->ev[type].ctx = ctx; }
    unlock(f);
    return res;
}

/* ---- questions ---- */

/** @brief An answer into a client's buffers. @param size room, then how much */
static vu32 answer(NBUF *b, vu32 *size, const void *p, vu32 n)
{
    vu32 k = bufs_put(b, 0, p, n < *size ? n : *size);
    *size = k;
    return k < n ? T_OVERFLOW : T_OK;
}
/** @brief TDI: ask. @param type 2 the transport, 3 an address, 4 a
 *         connection, 5 its counts @param isconn the handle is a connection's */
vu32 __cdecl tdi_query(TREQ *r, vu32 type, NBUF *b, vu32 *size, vu32 isconn)
{
    static vu8 d[192];
    vu32 f, res, *w = (vu32 *)d;
    if (type == 3) {
        struct { vu32 count; TADDR a; vu8 room[4]; } x;
        struct conn *c = 0;
        struct addr *a;
        f = lock();
        if (isconn) { c = conn_of(r->handle); a = c ? c->ao : 0; } else a = addr_of(r->handle);
        if (!a) { unlock(f); return isconn ? T_NOCONN : T_ADDRINV; }
        x.count = 1;
        taddr(&x.a, c && c->t ? c->t->laddr : a->ip, a->port);
        unlock(f);
        return answer(b, size, &x, 26);
    }
    if (type != 2 && type != 4 && type != 5) return T_QUERY;
    f = lock();
    zero(d, sizeof d);
    if (type == 2) {
        w[0] = 0x100; w[1] = 0xFFFFFFFF; w[3] = 0xFFF7; w[5] = 0x9AF; w[6] = 1; w[7] = 0xFFFF; w[8] = starttime;
        res = answer(b, size, d, 40);
    } else if (type == 4) {
        struct conn *c = conn_of(r->handle);
        if (!c) { unlock(f); return T_NOCONN; }
        w[0] = c->t ? c->t->state + 1u : 1;
        res = answer(b, size, d, 49);
    } else { w[0] = 0x100; res = answer(b, size, d, 192); }
    unlock(f);
    return res;
}
/** @brief TDI: what nobody has. */
vu32 __cdecl tdi_none(void) { return T_REQUEST; }

/** @brief TDI: ask of a thing in the network. @param ctx 16 bytes to go on
 *         from where the last answer was full */
vu32 __cdecl tdi_query_ex(TREQ *r, TID *id, NBUF *b, vu32 *size, void *ctx)
{
    vu32 f, n, k, res, at, i, room = *size, rec[5];
    vu32 *go = ctx;
    if (id->entity == 0) {
        if (id->class != 0x100 || id->type != 0x100 || id->id) return T_PARAM;
        if (room < nelist * 8) return T_SMALL;
        return answer(b, size, elist, nelist * 8);
    }
    if (id->entity != 0x400 && id->entity != 0x401) return ip.qinfo(id, b, size, ctx);
    if (id->instance) return T_REQUEST;
    if (id->class == 0x100) {
        if (id->type != 0x100 || id->id != 1) return T_PARAM;
        if (room < 4) return T_SMALL;
        k = id->entity == 0x400 ? 0x404 : 0x403;
        return answer(b, size, &k, 4);
    }
    if (id->class != 0x200) return T_PARAM;
    if (id->type == 0x300 && id->id == 5 && id->entity == 0x400) {      /* is urgent data next? */
        struct conn *c;
        if (room < 8) return T_SMALL;
        f = lock();
        c = conn_of(r->handle);
        if (!c || !c->t) { unlock(f); return T_NOCONN; }
        rec[0] = c->t->urgq ? 1 : 0; rec[1] = 0;
        if (c->t->urgq && BEFORE(c->t->rcvnxt - c->t->pending, c->t->urgq->seq))
            rec[1] = c->t->urgq->seq - (c->t->rcvnxt - c->t->pending);
        unlock(f);
        return answer(b, size, rec, 8);
    }
    if (id->type != 0x100) return T_PARAM;
    if (id->id == 1) {
        n = id->entity == 0x400 ? 60 : 20;
        if (room < n) return T_SMALL;
        return answer(b, size, id->entity == 0x400 ? tcpstats : udpstats, n);
    }
    if (id->id != 0x101) return T_PARAM;
    /* the connections (not who waits for some: as Microsoft's), or the UDP
       ports: from the one numbered go[0] on */
    at = go ? go[0] : 0; k = 0; i = 0; res = T_OK;
    f = lock();
    if (id->entity == 0x400) {
        int h;
        struct tcb *t;
        for (h = 0; h < 32 && res == T_OK; h++) for (t = tcbs[h]; t; t = t->next) {
            if (i++ < at) continue;
            if (k + 20 > room) { res = T_OVERFLOW; break; }
            rec[0] = t->closing ? 1 : t->state + 1u;
            rec[1] = t->laddr; rec[2] = t->lport; rec[3] = t->raddr; rec[4] = t->rport;
            bufs_put(b, k, (vu8 *)rec, 20); k += 20;
        }
        if (go) go[0] = at + k / 20;
    } else {
        struct addr *a;
        for (a = addrs; a; a = a->next) if (a->valid && a->proto == 17) {
            if (i++ < at) continue;
            if (k + 8 > room) { res = T_OVERFLOW; break; }
            rec[0] = a->ip; rec[1] = a->port;
            bufs_put(b, k, (vu8 *)rec, 8); k += 8;
        }
        if (go) go[0] = at + k / 8;
    }
    unlock(f);
    *size = k;
    return res;
}

/** @brief An address object's option. @param id its number @param p the value
 *  @param n its size */
static vu32 addr_option(TREQ *r, vu32 id, vu8 *p, vu32 n)
{
    struct addr *a;
    struct mcast *m, **pm;
    vu32 f, res = T_OK, size = id == 1 || id == 2 || id == 4 ? 1 : id == 3 ? 4 : id == 6 || id == 7 ? 8 : 0;
    if (id < 1 || id > 7 || n < size) return T_PARAM;
    f = lock();
    a = addr_of(r->handle);
    if (!a) { unlock(f); return T_ADDRINV; }
    if (id == 1) a->ttl = *p;
    else if (id == 2) a->mttl = *p;
    else if (id == 4) a->xsum = *p != 0;
    else if (id == 3) { vu32 v = *(vu32 *)p; if (v && ip.addrtype(v)) res = T_ADDRINV; else a->mif = v; }
    else if (id == 5) {
        IPOPT o;
        zero(&o, sizeof o);
        if (n && ip.copyopts(p, n, &o)) res = T_PARAM;
        else { ip.freeopts(&a->opt); a->opt.options = o.options; a->opt.len = o.len; a->opt.hop = o.hop; }
    } else {
        vu32 g = ((vu32 *)p)[0], i = ((vu32 *)p)[1];
        for (pm = &a->groups; (m = *pm) != 0; pm = &m->next) if (m->group == g && m->ifc == i) break;
        if (id == 6) {
            if (m) res = T_PARAM;
            else if (!(m = alloc(sizeof *m))) res = T_NOMEM;
            else if (ip.setmcast(g, i, 1)) { mfree(m); res = T_ADDRINV; }
            else { m->group = g; m->ifc = i; m->next = a->groups; a->groups = m; }
        } else if (!m) res = T_ADDRINV;
        else { *pm = m->next; ip.setmcast(g, i, 0); mfree(m); }
    }
    unlock(f);
    return res;
}

/** @brief TDI: set something: an address's or a connection's options, a
 *         connection's end (state 12, by NETSTAT's kind of program). */
vu32 __cdecl tdi_set_ex(TREQ *r, TID *id, void *buf, vu32 size)
{
    vu32 f, v;
    struct conn *c;
    struct tcb *t;
    if (id->entity != 0x400 && id->entity != 0x401) return ip.setinfo(id, buf, size);
    if (id->instance) return T_REQUEST;
    if (id->class != 0x200) return T_PARAM;
    if (id->type == 0x200) return addr_option(r, id->id, buf, size);
    if (id->type == 0x100 && id->id == 0x101 && id->entity == 0x400) {
        vu32 *w = buf;
        if (size < 20 || w[0] != 12) return T_PARAM;
        f = lock();
        t = tcb_find(w[1], (vu16)w[2], w[3], (vu16)w[4]);
        if (t) tcb_abort(t, T_RESET);
        work(f);
        return t ? T_OK : T_PARAM;
    }
    if (id->type != 0x300 || id->entity != 0x400 || size < 4) return T_PARAM;
    v = *(vu32 *)buf;
    f = lock();
    c = conn_of(r->handle); t = c ? c->t : 0;
    if (!t) { unlock(f); return T_NOCONN; }
    switch (id->id) {
    case 1: t->nodelay = v != 0; if (v) { t->needout = 1; workon(t); } break;
    case 2: t->keepalive = v != 0; t->kacount = 0; t->alive = tick; break;
    case 3: t->inlin = v != 0; break;
    case 4: t->bsdurg = v != 0; break;
    case 6: if (v > 0xFFFF) { unlock(f); return T_PARAM; } t->defwin = v; t->winset = 1; window_update(t); break;
    default: unlock(f); return T_PARAM;
    }
    work(f);
    return T_OK;
}

static void *table[20] = {
    tdi_openaddr, tdi_closeaddr, tdi_openconn, tdi_closeconn, tdi_assoc, tdi_disassoc, tdi_connect, tdi_disconnect,
    tdi_listen, tdi_accept, tdi_receive, tdi_send, tdi_senddg, tdi_recvdg, tdi_setevent, tdi_query, tdi_none, tdi_none,
    tdi_query_ex, tdi_set_ex };

/** @brief The transport is known from now on. @return 0: there is one already */
vu32 tdi_init(void) { return td_register("MSTCP", table); }
