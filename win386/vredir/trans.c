/**
 * @file trans.c
 * @brief VREDIR.386: transactions, and the named pipes made of them
 * (ARCHITECTURE.md 12.29).
 *
 * A transaction has parameters and data, both ways, in as many messages as
 * they need. The parts of an answer are put together as they come
 * (tr_part, in an event) in memory of ours, and given to the program when
 * all are there.
 */
#include "vr.h"

/** @brief An answer being put together. */
struct answer {
    vu8 *p, *d;
    vu32 maxp, maxd;                    /* their sizes */
    vu32 np, nd;                        /* the highest byte that came */
    vu32 gotp, gotd;                    /* how many came */
    vu32 sentp, sentd;                  /* how many the request had */
};

/**
 * @brief A message in answer to transaction q, checked, taken over.
 * @param q the request @param m the message @param n its length
 * @return 1: the answer is complete (or an error); 0: more is to come
 */
int tr_part(struct req *q, vu8 *m, vu32 n)
{
    struct answer *a = q->tr;
    vu32 nw = m[32], pc, po, pd, dc, doff, dd, k;
    vu8 *w = m + 33;
    if (m[5])                           /* an error: rq_wait finds it */
        return 1;
    if (!nw)                            /* the server is ready for the rest of the request */
        return 1;
    if (nw < 10 || 35 + nw * 2 > n)
        goto bad;
    pc = r16(w + 6); po = r16(w + 8); pd = r16(w + 10);
    dc = r16(w + 12); doff = r16(w + 14); dd = r16(w + 16);
    if (pc && po + pc > n || dc && doff + dc > n)
        goto bad;
    /* (more than there is room for is left out) */
    k = pd >= a->maxp ? 0 : pd + pc > a->maxp ? a->maxp - pd : pc;
    copy(a->p + pd, m + po, k);
    if (k && pd + k > a->np)
        a->np = pd + k;
    k = dd >= a->maxd ? 0 : dd + dc > a->maxd ? a->maxd - dd : dc;
    copy(a->d + dd, m + doff, k);
    if (k && dd + k > a->nd)
        a->nd = dd + k;
    a->gotp += pc;
    a->gotd += dc;
    if (!pc && !dc && (r16(w) > a->gotp || r16(w + 2) > a->gotd))
        goto bad;                       /* (never done) */
    return a->gotp >= r16(w) && a->gotd >= r16(w + 2);
bad:
    q->err = E_BADREPLY;
    return 1;
}

/** @brief Over IPX a server sends one part of an answer for each request:
 * q becomes one for the next, without anything new in it. */
void tr_more(struct req *q)
{
    struct answer *a = q->tr;
    rq_again(q, q->cmd + 1);
    rq_w(q, a->sentp);
    rq_w(q, a->sentd);
    rq_d(q, 0);
    rq_w(q, a->gotp);
    rq_d(q, 0);
    rq_w(q, a->gotd);
    if (q->cmd == 0x32)
        rq_w(q, 0xFFFF);
    rq_ready(q);
}

/** @brief Parameters and data from *pat and *dat on, as many as fit, put
 * into q, whose words for their counts and places start at at. */
static void put_parts(struct req *q, vu32 at, int second, const struct trans *t, vu32 *pat, vu32 *dat)
{
    vu32 most = q->vc->maxbuf, n;
    vu8 *w = q->tx + at;
    if (most > TXSIZE)
        most = TXSIZE;
    n = t->np - *pat;
    if (n > most - q->txlen)
        n = most - q->txlen;
    w16(w, n);
    w16(w + 2, q->txlen);
    if (second)
        w16(w + 4, *pat);
    w += second ? 6 : 4;
    rq_put(q, t->par + *pat, n);
    *pat += n;
    if (t->nd > *dat && *pat == t->np)
        while (q->txlen & 3)
            q->tx[q->txlen++] = 0;
    n = *pat < t->np ? 0 : t->nd - *dat;
    if (n > most - q->txlen)
        n = most - q->txlen;
    w16(w, n);
    w16(w + 2, n ? q->txlen : 0);
    if (second)
        w16(w + 4, *dat);
    rq_put(q, t->data + *dat, n);
    *dat += n;
}

/**
 * @brief A transaction.
 * @param res the connection @param p IFSMGR's request
 * @param t what goes out and where the answer goes: t->maxp and t->maxd are
 * its rooms, and how much came then
 * @return DOS's error
 */
vu32 transact(struct res *res, struct ioreq *p, struct trans *t)
{
    struct answer *a;
    struct req *q;
    vu32 e = 0, i, at, pat, dat, try;
    a = alloc(sizeof *a + t->maxp + t->maxd);
    if (!a)
        return E_NOMEM;
    a->p = (vu8 *)(a + 1);
    a->d = a->p + t->maxp;
    a->maxp = t->maxp;
    a->maxd = t->maxd;
    a->sentp = t->np;
    a->sentd = t->nd;
    for (try = 0; try < 2; try++) {
        q = rq_begin(res, p, t->cmd, &e);
        if (!q)
            break;
        if (t->gen && t->gen != q->gen) {       /* (about a file of an ended session) */
            rq_free(q);
            e = E_DEVGONE;
            break;
        }
        a->np = a->nd = a->gotp = a->gotd = pat = dat = 0;
        rq_w(q, t->np);
        rq_w(q, t->nd);
        rq_w(q, t->maxp);
        rq_w(q, t->maxd);
        rq_w(q, 0);
        rq_w(q, 0);
        rq_d(q, t->timeout);
        rq_w(q, 0);
        at = q->txlen;
        rq_d(q, 0);
        rq_d(q, 0);
        rq_w(q, t->ns);
        for (i = 0; i < t->ns; i++)
            rq_w(q, t->setup[i]);
        rq_bytes(q);
        rq_str(q, t->name);
        put_parts(q, at, 0, t, &pat, &dat);
        q->tr = a;
        q->patient = t->patient;
        rq_send(q);
        while (pat < t->np || dat < t->nd) {    /* the rest, once the server is ready */
            vu32 p0 = pat, d0 = dat;
            if (rq_wait(q) || a->gotp || a->gotd)
                break;
            q->replied = q->sent = 0;
            q->rxlen = 0;
            rq_again(q, t->cmd + 1);
            rq_w(q, t->np);
            rq_w(q, t->nd);
            at = q->txlen;
            for (i = 0; i < 6; i++)
                rq_w(q, 0);
            if (t->cmd == 0x32)
                rq_w(q, 0xFFFF);
            rq_bytes(q);
            put_parts(q, at, 1, t, &pat, &dat);
            if (pat == p0 && dat == d0) {
                q->err = E_BADREPLY;
                q->sent = q->replied = 1;
                break;
            }
            if ((pat < t->np || dat < t->nd) && !q->vc->ipx)    /* (only the last is answered) */
                q->replied = 1;
            rq_send(q);
        }
        e = rq_wait(q);
        q->tr = 0;
        rq_free(q);
        if (t->gen || (e != 54 && e != E_DEVGONE && e != E_NETNAME))
            break;
    }
    if (!e || e == 234) {
        copy(t->rp, a->p, a->np);
        copy(t->rd, a->d, a->nd);
        t->maxp = a->np;
        t->maxd = a->nd;
    }
    mfree(a);
    return e;
}

/* ---- named pipes ---- */

/** @brief Reads from a pipe: what is there, at most n bytes. */
static int __cdecl pipe_read(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    struct req *q;
    struct reply r;
    vu32 e, k, at, n = p->len;
    if ((f->mode & 7) == 1)
        return done(p, E_ACCESS);
    q = begin_file(p, f, 0x2E, &e);
    if (!q)
        return done(p, e);
    k = (f->res->vc->ipx ? nw_size(f->res->vc) : MSGSIZE) - 60;
    if (k > n)
        k = n;
    rq_w(q, 0xFF);
    rq_w(q, 0);
    rq_w(q, f->fid);
    rq_d(q, 0);
    rq_w(q, k);
    rq_w(q, k);
    rq_d(q, 0xFFFFFFFF);
    rq_w(q, n);
    q->patient = 1;
    e = rq_call(q);
    p->len = 0;
    if (!e || e == 234) {               /* (234: the message is longer) */
        e = rq_reply(q, 7, &r);
        if (!e) {
            k = r16(r.w + 10);
            at = r16(r.w + 12);
            if (at + k > q->rxlen || k > n)
                e = E_BADREPLY;
            else {
                copy(p->data, q->rx + at, k);
                p->len = k;
            }
        }
    }
    rq_free(q);
    return done(p, e);
}

/** @brief Writes to a pipe; for a pipe of messages all of it is one. */
static int __cdecl pipe_write(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    struct vc *vc = f->res->vc;
    struct req *q;
    struct reply r;
    const vu8 *d = p->data;
    vu32 e = 0, k, n = p->len, most, sent = 0, first;
    if (!(f->mode & 7))
        return done(p, E_ACCESS);
    if (n > vc->maxbuf - 64 && n <= RAWSIZE && set.raw_write && (vc->caps & CAP_WRAW)) {
        e = write_raw(p, f, 0, d, n, &k);
        if (e < 0xFA || e > 0xFC) {
            p->len = e ? 0 : k;
            return done(p, e);
        }
    }
    do {
        q = begin_file(p, f, 0x2F, &e);
        if (!q)
            break;
        most = vc->maxbuf - 64;
        first = !sent && n > most && (f->pipe_state & 0x400);   /* the start of a long message: its length too */
        k = n > most ? most : n;
        rq_w(q, 0xFF);
        rq_w(q, 0);
        rq_w(q, f->fid);
        rq_d(q, 0);
        rq_d(q, 0xFFFFFFFF);
        rq_w(q, first ? 0x0C : sent ? 0x04 : 0);
        rq_w(q, n);
        rq_w(q, 0);
        rq_w(q, first ? k + 2 : k);
        rq_w(q, 60);
        rq_bytes(q);
        rq_put(q, "", 1);
        if (first)
            rq_w(q, p->len);
        rq_put(q, d, k);
        q->patient = 1;
        e = rq_call(q);
        if (!e)
            e = rq_reply(q, 3, &r);
        rq_free(q);
        if (e)
            break;
        d += k;
        n -= k;
        sent += k;
    } while (n);
    p->len = sent;
    return done(p, sent ? 0 : e);
}

/** @brief The pipe functions of INT 21h, by p->flags: LAN Manager's numbers. */
static int __cdecl pipe_request(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    struct trans t;
    vu16 setup[2], par[4];
    vu32 e;
    zero(&t, sizeof t);
    zero(par, sizeof par);
    t.cmd = 0x25;
    t.setup = setup;
    t.ns = 2;
    t.name = "\\PIPE\\";
    t.rp = (vu8 *)par;
    setup[0] = p->flags;
    if (p->flags == 0x53 || p->flags == 0x54) {         /* WaitNmPipe, CallNmPipe: by name */
        setup[1] = 0;
        t.name = p->path;
        t.timeout = p->aux2;
        t.patient = 1;
        if (p->flags == 0x54) {
            t.data = (vu8 *)p->aux1;
            t.nd = p->pos;
            t.rd = p->data;
            t.maxd = p->len;
        }
        e = transact((struct res *)p->rh, p, &t);
        if (p->flags == 0x54)
            p->len = e && e != 234 ? 0 : t.maxd;
        return done(p, e);
    }
    e = file_ok(f);
    if (e)
        return done(p, e);
    setup[1] = f->fid;
    t.gen = f->gen;
    switch (p->flags) {
    case 0x21:                          /* QNmPHandState */
        p->options = (vu16)f->pipe_state;
        return done(p, 0);
    case 0x01:                          /* SetNmPHandState */
        par[0] = p->options;
        t.par = (vu8 *)par;
        t.np = 2;
        e = transact(f->res, p, &t);
        if (!e)
            f->pipe_state = f->pipe_state & 0x7EFF | p->options & 0x8100;
        return done(p, e);
    case 0x22:                          /* QNmPipeInfo */
        par[0] = p->options;
        t.par = (vu8 *)par;
        t.np = 2;
        t.rd = p->data;
        t.maxd = p->len;
        t.maxp = 6;
        e = transact(f->res, p, &t);
        p->len = e ? 0 : t.maxd;
        return done(p, e);
    case 0x23:                          /* PeekNmPipe */
        t.rd = p->data;
        t.maxd = p->len;
        t.maxp = 6;
        e = transact(f->res, p, &t);
        if (e && e != 234)
            return done(p, e);
        p->len = t.maxd;
        p->pos = par[0];
        p->aux2 = par[1];
        p->options = par[2];
        return done(p, 0);
    case 0x26:                          /* TransactNmPipe */
        t.data = (vu8 *)p->aux1;
        t.nd = p->pos;
        t.rd = p->data;
        t.maxd = p->len;
        t.patient = 1;
        e = transact(f->res, p, &t);
        p->len = e && e != 234 ? 0 : t.maxd;
        return done(p, e);
    }
    return done(p, E_NOTSUPP);
}

/** @brief How long a pipe collects what is written: kept, not used. */
static int __cdecl pipe_info(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    if (p->options != 1 || p->len < 6)
        return done(p, 0x7C);
    if (p->flags & 1) {
        f->pipe_timeout = r32(p->data);
        f->pipe_size = (vu16)r16(p->data + 4);
    } else {
        w32(p->data, f->pipe_timeout);
        w16(p->data + 4, f->pipe_size);
    }
    return done(p, 0);
}

struct proctable pipe_misc = {
    0x07010314, { nothing, vr_close, nothing, unsupported, unsupported, pipe_request, pipe_info }
};
ifsproc pipe_procs[4] = { pipe_read, pipe_write, pipe_request, 0 };
