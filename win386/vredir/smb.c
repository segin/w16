/**
 * @file smb.c
 * @brief VREDIR.386: requests and their replies, sessions with servers,
 * connections to shares (ARCHITECTURE.md 12.29).
 *
 * A session (struct vc) is made when a request needs one, with whatever a
 * connection was given (its password) used again: a server that went away
 * and came back is found again without the user. While it is made, vc->busy
 * keeps others out. A struct res knows by the session's generation whether
 * its tree connection is still good.
 */
#include "vr.h"

struct vc *vcs = 0;
struct res *ress = 0;
static struct req *reqs = 0;
static vu32 nreqs = 0;

static const char dialects[] =
    "\x02PC NETWORK PROGRAM 1.0\0\x02MICROSOFT NETWORKS 3.0\0\x02" "DOS LM1.2X002\0"
    "\x02" "DOS LANMAN2.1\0\x02Windows for Workgroups 3.1a";
static const vu8 dialect_caps[] = {
    CAP_COREOPEN | CAP_CORE, CAP_COREOPEN | CAP_LM, CAP_LM | CAP_LM12, CAP_LM | CAP_LM12 | CAP_LM21, CAP_LM
};
#define NDIALECT 5
static const char *const devices[] = { "?????", "A:", "LPT1:", "COMM", "IPC" };

/* ---- requests ---- */

/** @brief A free request, on session vc. The caller has made sure that vc
 * takes one more. @return 0: no memory */
struct req *rq_new(struct vc *vc, vu32 cmd, vu32 pid)
{
    struct req *q;
    struct reqmem { struct req q; vu8 tx[TXSIZE], rx[RXSIZE]; } *m;
    for (;;) {
        for (q = reqs; q && q->used; q = q->next) ;
        if (q || nreqs < MAXREQ)
            break;
        ifs_block(&reqs);
    }
    if (!q) {
        m = alloc(sizeof *m);
        if (!m)
            return 0;
        q = &m->q;
        q->tx = m->tx;
        q->rx = m->rx;
        q->next = reqs;
        reqs = q;
        nreqs++;
    }
    q->used = 1;
    q->vc = vc;
    q->gen = vc->gen;
    q->res = 0;
    q->cmd = (vu8)cmd;
    q->tr = 0;
    q->patient = 0;
    q->user = 0;
    q->sent = q->replied = q->noreply = q->forget = 0;
    q->err = q->rxlen = q->limit = 0;
    q->raw = 0;
    q->fin = 0;
    q->f = 0;
    q->rawmax = q->rawgot = q->rawat = 0;
    vc->nreq++;
    vc->refs++;
    do
        vc->mid++;
    while (vc->mid == 0 || vc->mid == 0xFFFF);
    q->mid = vc->mid;
    zero(q->tx, 33);
    w32(q->tx, 0x424D53FF);
    q->tx[4] = (vu8)cmd;
    w16(q->tx + 26, pid);
    w16(q->tx + 30, q->mid);
    q->wat = 33;
    q->bat = 0;
    q->txlen = 33;
    return q;
}

void rq_free(struct req *q)
{
    struct vc *vc = q->vc;
    if (vc->rawq == q)
        vc->rawq = 0;
    if (q->res)
        q->res->pins--;
    q->used = 0;
    vc->nreq--;
    vc->refs--;
    vc->used = ticks();
    ifs_wakeup(vc);
    ifs_wakeup(&reqs);
}

/** @brief Bytes that still fit into q. */
static vu32 room(struct req *q) { return TXSIZE - q->txlen; }

void rq_w(struct req *q, vu32 v)
{
    w16(q->tx + q->txlen, v);
    q->txlen += 2;
}
void rq_d(struct req *q, vu32 v)
{
    w32(q->tx + q->txlen, v);
    q->txlen += 4;
}
void rq_bytes(struct req *q)
{
    q->tx[q->wat - 1] = (vu8)((q->txlen - q->wat) / 2);
    q->txlen += 2;
    q->bat = q->txlen;
}
/** @brief The byte count of the part being put together. */
static void finish(struct req *q)
{
    if (!q->bat)
        rq_bytes(q);
    w16(q->tx + q->bat - 2, q->txlen - q->bat);
}
/** @brief A chained command follows; the words before start with an AndX block. */
static void rq_next(struct req *q, vu32 cmd)
{
    finish(q);
    q->tx[q->wat] = (vu8)cmd;
    w16(q->tx + q->wat + 2, q->txlen);
    q->wat = ++q->txlen;
    q->bat = 0;
}
void rq_put(struct req *q, const void *p, vu32 n)
{
    if (n > room(q))
        n = room(q);
    copy(q->tx + q->txlen, p, n);
    q->txlen += n;
}
void rq_str(struct req *q, const char *s) { rq_put(q, s, len(s) + 1); }
void rq_buf4(struct req *q, const char *s)
{
    rq_put(q, "\x04", 1);
    rq_str(q, s);
}

/** @brief q's message has gone: another one of the same request, with cmd. */
void rq_again(struct req *q, vu32 cmd)
{
    q->tx[4] = (vu8)cmd;
    q->wat = q->txlen = 33;
    q->bat = 0;
}

void rq_ready(struct req *q)
{
    finish(q);
    w16(q->tx + 24, q->res ? q->res->tid : 0);
    if (q->vc->uid[q->user] != 0xFFFF)
        w16(q->tx + 28, q->vc->uid[q->user]);
}

void rq_send(struct req *q)
{
    struct vc *vc = q->vc;
    rq_ready(q);
    q->limit = 0;
    if (!q->noreply && !q->patient)
        q->limit = ticks() + set.timeout * 1000;
    if (vc->gen != q->gen) {
        q->sent = q->replied = 1;
        q->err = E_DEVGONE;
        rq_over(q);
        return;
    }
    nb_send(q, q->tx, q->txlen);
}

/** @brief A server's error as DOS's; what it says about the connection is kept. */
static vu32 smb_error(struct req *q)
{
    static const vu8 srv[][2] = {
        { 0x02, 0x56 }, { 0x04, 0x41 }, { 0x05, 0x40 }, { 0x06, 0x43 }, { 0x07, 0x42 }, { 0x31, 0x3D },
        { 0x32, 0x3E }, { 0x33, 0x3F }, { 0x51, 0x46 }, { 0x59, 0x47 }, { 0x5B, 0x37 },
        { 0xFA, 0xFA }, { 0xFB, 0xFB }, { 0xFC, 0xFC }
    };
    vu32 cls = q->rx[5], code = r16(q->rx + 7);
    int i;
    if (!cls)
        return 0;
    if (cls == 1)
        return code ? code : E_BADREPLY;
    if (cls == 3)
        return code <= 12 ? code + 19 : code;
    if (cls != 2)
        return E_BADREPLY;
    if (code == 5 && q->res)
        q->res->flags &= ~RF_CONN;
    if (code == 0x5B)
        q->vc->uid[q->user] = 0xFFFF;
    for (i = 0; i < sizeof srv / sizeof srv[0]; i++)
        if (srv[i][0] == code)
            return srv[i][1];
    return E_BADREPLY;
}

/** @brief q's message has gone or its answer has come (or never will): who
 * waits is told; one nobody waits for ends when both have happened. */
void rq_over(struct req *q)
{
    if (!q->forget) {
        ifs_wakeup(q);
        return;
    }
    if (!q->sent || !q->replied)
        return;
    if (!q->err && q->rxlen)
        q->err = smb_error(q);
    if (q->fin)
        q->fin(q);
    rq_free(q);
}

vu32 rq_wait(struct req *q)
{
    vu32 f = cli_();
    while (!q->sent || !q->replied)
        ifs_block(q);
    sti_(f);
    if (!q->err && q->rxlen)
        q->err = smb_error(q);
    return q->err;
}
vu32 rq_call(struct req *q)
{
    rq_send(q);
    return rq_wait(q);
}

/** @brief The part of a reply that starts at off. @return 0 or an error */
static vu32 part(struct req *q, vu32 off, vu32 words, struct reply *r)
{
    vu32 left;
    if (off < 32 || off + 3 > q->rxlen)
        return E_BADREPLY;
    r->nw = q->rx[off];
    r->w = q->rx + off + 1;
    if (r->nw < words || off + 3 + r->nw * 2 > q->rxlen)
        return E_BADREPLY;
    r->b = r->w + r->nw * 2 + 2;
    r->nb = r16(r->b - 2);
    left = q->rxlen - (r->b - q->rx);
    if (r->nb > left)
        r->nb = left;
    return 0;
}
vu32 rq_reply(struct req *q, vu32 words, struct reply *r) { return part(q, 32, words, r); }

/** @brief The reply to a chained command. */
static vu32 rq_reply2(struct req *q, vu32 cmd, vu32 words, struct reply *r)
{
    vu32 e = part(q, 32, 2, r);
    if (e)
        return e;
    if (r->w[0] != cmd)
        return E_BADREPLY;
    return part(q, r16(r->w + 2), words, r);
}

/* ---- what comes ---- */

void vc_requests_end(struct vc *vc, vu32 err)
{
    struct req *q;
    vc->rawq = 0;
    for (q = reqs; q; q = q->next)
        if (q->used && q->vc == vc && !q->replied) {
            q->replied = 1;
            if (!q->err)
                q->err = err;
            rq_over(q);
        }
}

/** @brief A message of n bytes at m has come from vc's server; more: a part
 * of a longer one. */
void vc_message(struct vc *vc, vu8 *m, vu32 n, int more)
{
    struct req *q = vc->rawq;
    int smb = n >= 35 && r32(m) == 0x424D53FF, notice = smb && m[4] == 0x24 && r16(m + 30) == 0xFFFF;
    if (q && !(notice && n == 51)) {    /* bare data */
        vu32 k = q->rawmax - q->rawgot;
        if (n < k)
            k = n;
        if (m != q->raw + q->rawgot)
            copy(q->raw + q->rawgot, m, k);
        q->rawgot += k;
        if (n > k || (more && q->rawgot == q->rawmax)) {
            nb_drop(vc, E_BADREPLY);    /* more than was asked for */
            return;
        }
        if (!more) {
            vc->rawq = 0;
            q->replied = 1;
            ifs_wakeup(q);
        }
        return;
    }
    if (more || !smb) {
        dbg("VR no reply "); dbgx(n); dbgx(more); dbg("\r\n");
        nb_drop(vc, E_DEVGONE);         /* (what was asked is asked again) */
        return;
    }
    if (notice) {
        file_break(vc, m, n);
        return;
    }
    for (q = reqs; q; q = q->next)
        if (q->used && q->vc == vc && !q->replied && q->mid == r16(m + 30)
                && (q->cmd == m[4] || (q->cmd == 0x1D && m[4] == 0x20) || (q->tr && m[4] == q->cmd + 1)))
            break;
    if (!q)
        return;
    copy(q->rx, m, n);
    q->rxlen = n;
    if (q->tr && !tr_part(q, m, n))
        return;
    q->replied = 1;
    rq_over(q);
}

/* ---- sessions ---- */

/** @brief The session with a server, made when there is none. It may not be
 * connected. Given back with vc_put. */
struct vc *vc_get(const char *server)
{
    struct vc *vc;
    for (vc = vcs; vc && !same(vc->server, server); vc = vc->next) ;
    if (!vc) {
        vc = alloc(sizeof *vc);
        if (!vc)
            return 0;
        copys(vc->server, server, sizeof vc->server);
        vc->dialect = DIA_NONE;
        vc->uid[0] = vc->uid[1] = 0xFFFF;
        vc->maxmpx = 1;
        vc->next = vcs;
        vcs = vc;
    }
    vc->refs++;
    return vc;
}
void vc_put(struct vc *vc) { vc->refs--; }

/** @brief Takes vc for connecting or logging on. */
static void vc_lock(struct vc *vc)
{
    while (vc->busy || vc->excl)
        ifs_block(vc);
    vc->busy = 1;
}
static void vc_unlock(struct vc *vc)
{
    vc->busy = 0;
    ifs_wakeup(vc);
}
void vc_alone(struct vc *vc)
{
    while (vc->busy || vc->excl)
        ifs_block(vc);
    vc->excl = 1;
    while (vc->nreq)
        ifs_block(vc);
}
void vc_shared(struct vc *vc)
{
    vc->excl = 0;
    ifs_wakeup(vc);
}

void vc_new_user(vu32 user)
{
    struct vc *vc;
    for (vc = vcs; vc; vc = vc->next)
        if (vc->caps & CAP_LM)
            vc->uid[user] = 0xFFFF;
}

static vu32 negotiate(struct vc *vc)
{
    struct req *q = rq_new(vc, 0x72, 0);
    struct reply r;
    vu32 e, k;
    if (!q)
        return E_NOMEM;
    rq_bytes(q);
    rq_put(q, dialects, sizeof dialects);
    e = rq_call(q);
    if (!e)
        e = rq_reply(q, 1, &r);
    if (!e && (k = r16(r.w)) >= NDIALECT)
        e = E_NOTSUPP;                  /* (0xFFFF: none of ours) */
    if (!e && k && r.nw < 13)
        e = E_BADREPLY;
    if (!e) {
        vc->caps = dialect_caps[k];
        vc->sec = 0;
        vc->maxbuf = 0xFFFF;
        vc->maxmpx = 1;
        vc->sesskey = 0;
        if (k) {
            vc->sec = r.w[2];
            vc->maxbuf = r16(r.w + 4);
            vc->maxmpx = r16(r.w + 6);
            vc->caps |= r.w[10] & 3;
            vc->sesskey = r32(r.w + 12);
            if (!vc->maxmpx)
                vc->maxmpx = 1;
            if ((vc->sec & 2) && r.nb >= 8)
                copy(vc->key, r.b, 8);
            else
                vc->sec &= ~2;
        } else
            vc->uid[0] = vc->uid[1] = 1;
        if (vc->maxbuf < 0x100)
            e = E_BADREPLY;
        vc->srvmpx = (vu16)vc->maxmpx;
        if (vc->maxmpx > MAXREQ / 2)
            vc->maxmpx = MAXREQ / 2;
        if (vc->maxbuf > TXSIZE)
            vc->maxbuf = TXSIZE;
        vc->nompx = 0;
        if (vc->ipx) {                  /* (one thing at a time, in packets) */
            vc->maxmpx = 1;
            vc->caps &= ~(CAP_RRAW | CAP_WRAW);
            if (vc->maxbuf > nw_size(vc))
                vc->maxbuf = nw_size(vc);
        }
        if (!e)
            vc->dialect = (vu8)k;
    }
    rq_free(q);
    dbg("VR negotiated "); dbgx(e); dbgx(vc->dialect); dbgx(vc->sec); dbgx(vc->maxbuf); dbg("\r\n");
    return e;
}

/** @brief A password as the server wants it. @return its bytes at d (24 of 160) */
static vu32 password(struct vc *vc, const char *pw, vu8 *d, int crypt)
{
    char p[16];
    vu32 i;
    if (crypt && (vc->sec & 2)) {
        zero(p, sizeof p);
        for (i = 0; i < 14 && pw[i]; i++)
            p[i] = up(pw[i]);
        vnetsup_answer((vu32)vc->key, (vu32)p, (vu32)d);
        return 24;
    }
    i = len(pw) + 1;
    copy(d, pw, i);
    return i;
}

/** @brief SESSION SETUP's part of a request. */
static void put_setup(struct req *q, struct vc *vc, vu32 user, vu8 *buf)
{
    char name[21], pw[17];
    vu32 n = 1;
    q->tx[9] = 0x10;
    name[0] = pw[0] = 0;
    buf[0] = 0;
    if (net_user(user, name, pw) && (vc->sec & 1))
        n = password(vc, pw, buf, 1);
    rq_w(q, 0xFF);
    rq_w(q, 0);
    rq_w(q, vc->ipx ? nw_size(vc) : MSGSIZE);
    rq_w(q, vc->srvmpx);
    rq_w(q, 0);
    rq_d(q, vc->sesskey);
    rq_w(q, n);
    rq_d(q, 0);
    rq_bytes(q);
    rq_put(q, buf, n);
    rq_str(q, name);
    if (vc->caps & CAP_LM21) {
        rq_str(q, user_domain);
        rq_str(q, "Windows 3.1");
        rq_str(q, "Windows For Workgroups 1.0");
    }
}

/** @brief Logs on when need be and connects res to its share. */
static vu32 logon_and_tree(struct vc *vc, struct res *res, vu32 user, vu32 pid)
{
    struct req *q;
    struct reply r;
    vu32 e, n, i, setup = (vc->caps & CAP_LM) && vc->uid[user] == 0xFFFF;
    int conn = (res->flags & RF_CONN) && res->gen == vc->gen;
    char path[80];
    vu8 *buf;
    path[0] = path[1] = '\\';
    copys(path + 2, vc->server, 17);
    n = len(path);
    path[n] = '\\';
    copys(path + n + 1, res->share, 46);
    q = rq_new(vc, setup ? 0x73 : vc->caps & CAP_LM ? 0x75 : 0x70, pid);
    if (!q)
        return E_NOMEM;
    buf = alloc(256);
    if (!buf) {
        rq_free(q);
        return E_NOMEM;
    }
    q->user = (vu8)user;
    if (setup)
        put_setup(q, vc, user, buf);
    if (!conn && (vc->caps & CAP_LM)) {
        if (setup)
            rq_next(q, 0x75);
        if (vc->sec & 1 && !res->password[0]) {
            buf[0] = 0;                 /* (the user's is enough) */
            n = 1;
        } else if (res->type == RT_IPC) {
            buf[0] = ' ';
            buf[1] = 0;
            n = 2;
        } else
            n = password(vc, res->password, buf, 1);
        rq_w(q, 0xFF);
        rq_w(q, 0);
        rq_w(q, 0);
        rq_w(q, n);
        rq_bytes(q);
        rq_put(q, buf, n);
        rq_str(q, path);
        rq_str(q, devices[res->type]);
    } else if (!conn) {
        rq_bytes(q);
        rq_buf4(q, path);
        rq_buf4(q, res->password[0] ? res->password : " ");
        rq_buf4(q, devices[res->type]);
    }
    zero(buf, 256);
    mfree(buf);
    e = rq_call(q);
    zero(q->tx + 32, q->txlen - 32);    /* (passwords) */
    if (setup && q->rxlen && !rq_reply(q, 2, &r)) {     /* (logged on, though the rest may have failed) */
        vc->uid[user] = (vu16)r16(q->rx + 28);
        if (vc->uid[user] == 0xFFFF)
            vc->uid[user] = 0;
    }
    if (!e && !conn) {
        if (vc->caps & CAP_LM) {
            e = setup ? rq_reply2(q, 0x75, 2, &r) : rq_reply(q, 2, &r);
            res->tid = (vu16)r16(q->rx + 24);
            if (!e) {
                for (i = 0; i < r.nb && r.b[i]; i++) ;
                for (n = 1; i < r.nb && n < 5; n++)
                    if (same((char *)r.b, devices[n]))
                        res->type = (vu8)n;
            }
        } else if (!(e = rq_reply(q, 2, &r))) {
            n = r16(r.w);
            if (n >= 0x100 && n < vc->maxbuf)
                vc->maxbuf = n;
            res->tid = (vu16)r16(r.w + 2);
        }
        if (!e) {
            res->flags |= RF_CONN;
            res->gen = vc->gen;
        }
    }
    if (e && (vc->caps & CAP_CORE)) {   /* (as Microsoft's says it of these servers) */
        if (e == E_PASSWORD)
            e = 0x963;
        else if ((e == E_DEVTYPE || e == E_NOSHARE) && res->type >= RT_COMM)
            e = E_NOTSUPP;
    }
    rq_free(q);
    return e;
}

/** @brief Is everything there for a request on res by user? */
static int ready(struct res *res, vu32 user)
{
    struct vc *vc = res->vc;
    return vc->state == VC_UP && vc->dialect != DIA_NONE && (res->flags & RF_CONN) && res->gen == vc->gen
        && vc->uid[user] != 0xFFFF;
}

vu32 res_connect(struct res *res, vu32 user)
{
    struct vc *vc = res->vc;
    vu32 e = 0;
    if (ready(res, user))
        return 0;
    vc_lock(vc);
    if (!ready(res, user)) {
        if (vc->state != VC_UP)
            e = nb_call(vc);
        if (!e && vc->dialect == DIA_NONE && (e = negotiate(vc)) != 0)
            nb_drop(vc, e);
        if (!e)
            e = logon_and_tree(vc, res, user, 0);
    }
    vc_unlock(vc);
    return e;
}

/** @brief A request on a connection, which is connected (again) if need be.
 * @param res the connection @param p IFSMGR's request @param cmd the command
 * @param err DOS's error when there is none @return the request or 0 */
struct req *rq_begin(struct res *res, struct ioreq *p, vu32 cmd, vu32 *err)
{
    struct vc *vc = res->vc;
    struct req *q;
    vu32 user = user_of(p);
    if (user > 1) {
        *err = E_ACCESS;
        return 0;
    }
    for (;;) {
        *err = res_connect(res, user);
        if (*err)
            return 0;
        if (!vc->busy && !vc->excl && vc->nreq < vc->maxmpx + vc->urgent && ready(res, user))
            break;
        if (vc->busy || vc->excl || vc->nreq >= vc->maxmpx + vc->urgent)
            ifs_block(vc);
    }
    q = rq_new(vc, cmd, p ? p->pid : 0);
    if (!q) {
        *err = E_NOMEM;
        return 0;
    }
    q->user = (vu8)user;
    q->res = res;
    res->pins++;
    return q;
}

/* ---- connections ---- */

struct res *res_find(struct vc *vc, const char *share, vu32 type)
{
    struct res *r;
    for (r = ress; r; r = r->next)
        if (r->vc == vc && !(r->flags & RF_DEAD) && same(r->share, share)
                && (type == RT_ANY || r->type == RT_ANY || r->type == type))
            return r;
    return 0;
}
struct res *res_make(struct vc *vc, const char *share, vu32 type)
{
    struct res *r = alloc(sizeof *r);
    if (!r)
        return 0;
    r->vc = vc;
    vc->refs++;
    r->type = (vu8)type;
    copys(r->share, share, sizeof r->share);
    r->next = ress;
    ress = r;
    return r;
}

/** @brief Tells the server that res is not used any more, without waiting
 * for its answer, and forgets res. */
void res_drop(struct res *res)
{
    struct res **pp;
    struct req *q;
    struct vc *vc = res->vc;
    if (res->pins) {
        res->flags |= RF_DEAD;          /* (smb_tick comes back to it) */
        return;
    }
    if (vc->state == VC_UP && (res->flags & RF_CONN) && res->gen == vc->gen && (q = rq_new(vc, 0x71, 0)) != 0) {
        q->res = res;
        q->user = 0;
        q->noreply = q->forget = 1;
        rq_send(q);
        q->res = 0;
    }
    for (pp = &ress; *pp && *pp != res; pp = &(*pp)->next) ;
    if (*pp)
        *pp = res->next;
    vc->refs--;
    vc->used = ticks();
    mfree(res);
}

/** @brief Twice a second: requests that got no answer, connections and
 * sessions nobody uses. Runs in an event: nothing here may wait. */
void smb_tick(void)
{
    struct vc *vc, **pp;
    struct res *res, *next;
    struct req *q;
    vu32 t = ticks();
    mail_tick(t);
    for (vc = vcs; vc; vc = vc->next)   /* (over IPX a server forgets who says nothing for ten minutes) */
        if (vc->ipx && vc->state == VC_UP && vc->dialect != DIA_NONE && !vc->busy && !vc->nreq
                && t - vc->used > 240000 && (vc->caps & CAP_LM) && (q = rq_new(vc, 0x2B, 0)) != 0) {
            rq_w(q, 1);
            rq_bytes(q);
            rq_d(q, 0);
            q->forget = 1;
            rq_send(q);
        }
    cache_tick(t);
    for (q = reqs; q; q = q->next)
        if (q->used && !q->replied && q->limit && (int)(t - q->limit) >= 0) {
            dbg("VR no answer "); dbgx(q->cmd); dbg("\r\n");
            nb_drop(q->vc, E_DEVGONE);
        }
    for (res = ress; res; res = next) {
        next = res->next;
        if (!res->pins && !res->files && (res->flags & RF_DEAD || (res->expire && (int)(t - res->expire) >= 0)))
            res_drop(res);
    }
    for (pp = &vcs; (vc = *pp) != 0; ) {
        if (!vc->refs && !vc->nreq && !vc->busy && vc->state != VC_CALLING) {
            nb_drop(vc, E_DEVGONE);
            if (!vc->calls && !vc->gracing && !vc->rxbusy && !vc->hangbusy && !nw_busy(vc)) {
                *pp = vc->next;
                mfree(vc->nw);
                mfree(vc->rx);
                mfree(vc);
                continue;
            }
        }
        pp = &vc->next;
    }
}
