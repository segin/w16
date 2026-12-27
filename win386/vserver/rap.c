/**
 * @file rap.c
 * @brief VSERVER.386: remote administration, the LAN Manager calls that
 * come as a TRANSACTION to \PIPE\LANMAN: the shares, the server, the
 * workstation, the time, print queues and jobs (ARCHITECTURE.md 12.28).
 *
 * A request's parameters: the call's number, a descriptor of its
 * arguments, one of the records wanted, the arguments. Only the calls and
 * levels below are known, each with its one record layout; pointers in
 * the records are offsets into the reply's data (the converter is 0).
 * What Microsoft's server sends beyond its answer (unused memory) this one
 * does not.
 */
#include "srv.h"

#define XPARM 1024                      /* a request's parameters and data */
#define XDATA 4096
#define RDATA 0xF000                    /* the most a reply's data can be */

/** @brief A transaction under way. */
struct xact {
    vu32 np, nd, gotp, gotd;            /* to come, come */
    vu32 maxp, maxd;
    vu8 parm[XPARM], data[XDATA];
    vu8 rp[16];                         /* the reply's parameters */
    vu32 nrp, nrd, sentp, sentd;
    vu8 *rd;
    vu32 room;                          /* the client's buffer */
};

/* remote APIs other drivers registered (SERVER's service 1): kept, not
 * called: how they are called is not known. VREDIR's 3Fh is answered here */
static struct { vu32 api, desc; } extra[7] = { 1 };
int rap_register(vu32 api, vu32 desc)
{
    int i;
    for (i = 0; i < 7; i++)
        if (!extra[i].desc) {
            extra[i].api = api;
            extra[i].desc = desc;
            return 1;
        }
    return 0;
}

void trans_free(struct sess *s)
{
    if (s->x) {
        if (s->x->rd)
            _HeapFree((vu32)s->x->rd, 0);
        _HeapFree((vu32)s->x, 0);
        s->x = 0;
    }
}

/* ---- the reply's records ---- */

static vu8 *B = 0;                      /* the data; fixed parts from its start */
static vu32 at = 0, str = 0, size = 0;  /* the next field; the next string; room */

static void begin(struct xact *x, vu32 fixed)
{
    B = x->rd;
    at = 0;
    str = fixed;
    size = x->room;
}
static void f_name(const char *s, int n)
{
    zero(B + at, n);
    copys((char *)B + at, s, n);
    at += n;
}
static void f_byte(vu32 v) { B[at++] = (vu8)v; }
static void f_word(vu32 v) { w16(B + at, v); at += 2; }
static void f_long(vu32 v) { w32(B + at, v); at += 4; }
static void f_str(const char *s)
{
    vu32 n = s ? len(s) + 1 : 0;
    if (!s || str + n > size) {         /* (none) */
        f_long(0);
        return;
    }
    copy(B + str, s, n);
    f_long(str);
    str += n;
}

/** @brief The computer's name without its blanks. */
const char *own_name(void)
{
    static char n[17] = { 1 };
    int i;
    copys(n, computer, 16);
    for (i = len(n); i && n[i - 1] == ' '; i--)
        n[i - 1] = 0;
    return n;
}

/** @brief The answer's status and counts. */
static void answer(struct xact *x, vu32 status, vu32 a, vu32 b, vu32 words)
{
    zero(x->rp, 16);
    w16(x->rp, status);
    w16(x->rp + 4, a);
    w16(x->rp + 6, b);
    x->nrp = 4 + 2 * words;
    x->nrd = status == 0 || status == 234 ? str : 0;
}

static vu32 share_enum(struct xact *x, vu32 level)
{
    static const vu16 types[4] = { 0, 1, 2, 3 };
    vu32 n = 0, all = 0, need, room = x->room;
    struct share *s;
    int i;
    if (level != 1)
        return 124;
    for (i = 0; i < NSHARE; i++)
        all += T->share[i].used == 1;
    need = 20 * all;
    begin(x, need > room ? 0 : need);
    if (need > room) {
        str = 0;
        for (i = 0; i < NSHARE; i++)    /* (one with two passwords counts as two here) */
            all += T->share[i].used == 1 && T->share[i].has_full && T->share[i].has_ro;
        answer(x, 234, 0, all, 2);
        return 0;
    }
    for (s = share_older(0); s; s = share_older(s)) {
        f_name(s->name, 13);
        f_byte(0);
        f_word(types[s->type & 3]);
        f_str(s->remark);
        n++;
    }
    answer(x, 0, n, all, 2);
    return 0;
}

/** @brief NetServerEnum2: the browser's list of the network the client is
 * on. */
static vu32 server_enum(struct sess *s, struct xact *x, vu32 level, vu32 type, const char *domain)
{
    vu32 n = 0, all = 0, used = 0, version, kind, rec = level ? 26 : 16;
    const char *name, *text;
    int at_ = 0;
    if (level > 1)
        return 124;
    if ((type & 0x80000000) && type != 0xFFFFFFFF && type != 0x80000000)
        return 1;
    if (!browser_has(s->lana))
        return 50;
    if (domain && domain[0] && !same(domain, workgroup))
        return 2320;                    /* no such domain here */
    while (browser_next(s->lana, type, &at_, &name, &version, &kind, &text)) {
        used += rec + (level ? len(text) + 1 : 0);
        if (n == all++ && used <= x->room)
            n++;                        /* (as many as fit, comments and all) */
    }
    begin(x, n * rec);
    for (at_ = 0, used = n; used--; ) {
        browser_next(s->lana, type, &at_, &name, &version, &kind, &text);
        f_name(name, 16);
        if (level) {
            f_byte(version);
            f_byte(version >> 8);
            f_long(kind);
            f_str(text);
        }
    }
    answer(x, n < all ? 234 : 0, n, all, 2);
    return 0;
}

static vu32 server_info(struct xact *x, vu32 level)
{
    if (level != 1)
        return 124;
    if (x->room < 26) {
        answer(x, 234, 26, 0, 1);
        return 0;
    }
    begin(x, 26);
    f_name(own_name(), 16);
    f_byte(1);
    f_byte(0x33);
    f_long(0x2003);                     /* workstation, server, WfW */
    f_str(comment);
    answer(x, 0, str, 0, 1);
    return 0;
}

static vu32 wksta_info(struct xact *x, vu32 level)
{
    if (level != 10)
        return 124;
    if (x->room < 22) {
        answer(x, 234, 22, 0, 1);
        return 0;
    }
    begin(x, 22);
    f_str(own_name());
    f_str("");
    f_str(workgroup);
    f_byte(2);                          /* (LAN Manager's versions: 2.51) */
    f_byte(0x33);
    f_str("");
    f_str("");
    answer(x, 0, str, 0, 1);
    return 0;
}

static vu32 time_of_day(struct xact *x)
{
    vu32 t = now(), d = unix_to_dos(t), days = t / 86400;
    if (x->room < 21)
        return 0x84B;
    begin(x, 21);
    f_long(t);
    f_long(ticks());
    f_byte(t / 3600 % 24);
    f_byte(t / 60 % 60);
    f_byte(t % 60);
    f_byte(ticks() / 10 % 100);
    f_word(0xFFFF);                     /* the time zone: not known */
    f_word(1000);
    f_byte(d >> 16 & 31);
    f_byte(d >> 21 & 15);
    f_word((d >> 25) + 1980);
    f_byte((days + 4) % 7);
    answer(x, 0, 0, 0, 0);
    return 0;
}

/* ---- print queues ---- */

/** @brief The offset o in Print Manager's queue memory q as a string. */
static const char *qstr(const vu8 *q, vu32 o) { return o && o < 0xFF00 ? (const char *)q + o : ""; }

static vu32 jobs_of(const struct share *s)
{
    const vu8 *q = spool_queue(s);
    vu32 n = q ? r16(q + 8) : 0;
    int i;
    if (n > 200)
        n = 0;
    for (i = 0; i < NJOB; i++)
        n += jobs[i].used && jobs[i].sh == s;
    return n;
}
/** @brief A job's record (level 2). */
static void job_rec(vu32 id, const char *user, const char *client, vu32 pos, vu32 status, const char *text,
                    vu32 when, vu32 bytes, const char *name)
{
    f_word(id);
    f_name(user, 21);
    f_byte(0);
    f_name(client, 16);
    f_name("", 10);
    f_str(0);
    f_word(pos);
    f_word(status);
    f_str(text);
    f_long(when);
    f_long(bytes);
    f_str(name);
}
/** @brief One queue's record: its name; at level 1 and 2 its state; at 2
 * its jobs behind it: Print Manager's, then those it has not got yet. */
static void queue(const struct share *s, vu32 level)
{
    const vu8 *q = spool_queue(s);
    vu32 i, k = 0, n = q && r16(q + 8) <= 200 ? r16(q + 8) : 0;
    f_name(s->name, 13);
    if (!level)
        return;
    f_byte(0);
    f_word(0);                          /* priority, start, until */
    f_word(0);
    f_word(0);
    f_long(0);                          /* no separator page or processor; */
    f_long(0);
    f_str(q ? qstr(q, r16(q + 4)) : "");    /* where it goes: LPT1, */
    f_long(0);                          /* no parameters; the comment */
    f_str(q && r16(q + 2) ? qstr(q, r16(q + 2)) : s->remark);
    f_word(q ? r16(q + 6) : 0);
    f_word(jobs_of(s));
    if (level != 2)
        return;
    for (i = 0; i < n; i++) {
        const vu8 *e = q + 12 + 28 * i;
        k = r16(e + 4) + 1;
        job_rec(r16(e), qstr(q, r16(e + 2)), "", k - 1, r16(e + 6), qstr(q, r16(e + 0x18)), r32(e + 8),
                r32(e + 12), qstr(q, r16(e + 0x14)));
    }
    for (i = 0; i < NJOB; i++) {
        const struct job *j = &jobs[i];
        if (j->used && j->sh == s)
            job_rec(j->id, j->user[0] ? j->user : j->client, "", k++, j->used == 1 ? 2 : 0, 0,
                    j->when, j->size, j->name);
    }
}
#define JOBREC 74

static vu32 print_queues(struct xact *x, vu32 level, const char *name)
{
    static const vu32 fixed[3] = { 13, 44, 44 };
    vu32 n = 0, need = 0;
    int i;
    if (level > 2)
        return 124;
    for (i = 0; i < NSHARE; i++) {
        struct share *s = &T->share[i];
        if (s->used != 1 || s->type != SH_PRINT || (name && !same(name, s->name)))
            continue;
        n++;
        need += fixed[level] + (level == 2 ? JOBREC * jobs_of(s) : 0);
    }
    if (name && !n)
        return 0x866;                   /* no such queue */
    begin(x, need);
    if (need > x->room) {
        str = 0;
        if (name)
            answer(x, 234, need, 0, 1);
        else
            answer(x, 234, 0, n, 2);
        return 0;
    }
    for (i = 0; i < NSHARE; i++) {
        struct share *s = &T->share[i];
        if (s->used == 1 && s->type == SH_PRINT && (!name || same(name, s->name)))
            queue(s, level);
    }
    if (name)
        answer(x, 0, str, 0, 1);
    else
        answer(x, 0, n, n, 2);
    return 0;
}

/** @brief Is it this client's job? (blanks at the end do not count) */
static int owner(const struct sess *s, const char *user)
{
    const char *me = s->user[0] ? s->user : s->client;
    while (*me && *me != ' ' && up(*me) == up(*user))
        me++, user++;
    return (!*me || *me == ' ') && (!*user || *user == ' ');
}

/** @brief Holds (2), lets go on (3), deletes (4) or moves (5, to place arg)
 * one of the client's own jobs. Those Print Manager has not got yet can
 * only be deleted; nobody's job is moved up. */
static vu32 job_op(struct sess *s, vu32 id, vu32 op, vu32 arg)
{
    vu32 i, k;
    for (i = 0; i < NJOB; i++) {
        struct job *j = &jobs[i];
        if (!j->used || j->id != id)
            continue;
        if (!owner(s, j->user[0] ? j->user : j->client))
            return 5;
        if (op != 4)
            return 0x867;
        spool_drop(j);
        return 0;
    }
    for (i = 0; i < NSHARE; i++) {
        const vu8 *q = T->share[i].used == 1 ? spool_queue(&T->share[i]) : 0;
        for (k = 0; q && k < r16(q + 8) && k < 200; k++)
            if (r16(q + 12 + 28 * k) == id) {
                if (!owner(s, qstr(q, r16(q + 12 + 28 * k + 2))) || (op == 5 && arg < r16(q + 12 + 28 * k + 4)))
                    return 5;
                return spool_op(id, op, arg);
            }
    }
    return 0x867;                       /* no such job */
}

/** @brief DosPrintJobSetInfo: a job's comment (parameter 11; one Print
 * Manager has not got yet) or its place (6; one it has, 1 the first). */
static vu32 job_set(struct sess *s, vu32 id, vu32 parm, const vu8 *d, vu32 n)
{
    int i;
    if (parm == 6 && n >= 2)
        return job_op(s, id, 5, r16(d) - 1 & 0xFFFF);
    if (parm != 11 || !n)
        return 87;
    for (i = 0; i < NJOB; i++) {
        struct job *j = &jobs[i];
        if (!j->used || j->id != id)
            continue;
        if (!owner(s, j->user[0] ? j->user : j->client))
            return 5;
        copys(j->name, (const char *)d, 49);
        return 0;
    }
    return 0x867;
}

/* ---- the calls ---- */

/** @brief The request, whole: done. @return an error status */
static vu32 dispatch(struct sess *s, struct xact *x)
{
    vu8 *p = x->parm, *end = p + x->np;
    vu32 api, level;
    const char *name = 0;
    str = 0;
    if (x->np < 6)
        return 87;
    x->parm[x->np < XPARM ? x->np : XPARM - 1] = 0;
    api = r16(p);
    p += 2;
    {
        const char *d = (const char *)p;
        while (p < end && *p) p++;      /* the arguments' descriptor */
        p++;
        while (p < end && *p) p++;      /* the record's */
        p++;
        if (p > end)
            return 87;
        if (*d == 'z') {                /* a name first */
            name = (const char *)p;
            while (p < end && *p) p++;
            p++;
            d++;
        }
        if (p + 2 > end)
            return 87;
        level = r16(p);
        if (*d == 'W' && d[1] == 'r' && p + 4 <= end)
            x->room = r16(p + 2);
        else if (*d == 'r')
            x->room = r16(p);
    }
    if (x->room > x->maxd)
        x->room = x->maxd;
    if (x->room > RDATA)
        x->room = RDATA;
    if (!(x->rd = (vu8 *)_HeapAllocate(x->room + 256, HEAPZERO)))
        return 8;
    switch (api) {
    case 0: return share_enum(x, level);
    case 13: return server_info(x, level);
    case 63: return wksta_info(x, level);
    case 69: return print_queues(x, level, 0);
    case 70: return print_queues(x, level, name ? name : "");
    case 81: case 82: case 83:          /* delete, hold, go on */
        level = job_op(s, level, api == 81 ? 4 : api - 80, 0);
        if (!level)
            answer(x, 0, 0, 0, 0);
        return level;
    case 147:                           /* the job, a level, what, its length */
        if (p + 8 > end)
            return 87;
        x->data[x->nd < XDATA ? x->nd : XDATA - 1] = 0;
        level = job_set(s, level, r16(p + 4), x->data, x->nd);
        if (!level)
            answer(x, 0, 0, 0, 0);
        return level;
    case 91: return time_of_day(x);
    case 104:                           /* level, length, kinds, a workgroup */
        if (p + 8 > end)
            return 87;
        return server_enum(s, x, level, r32(p + 4), p + 8 < end ? (const char *)p + 8 : 0);
    }
    return 50;
}

/** @brief The next part of the reply; over IPX the client asks for each
 * (trans_request). @return 0 when all has gone */
static int part(struct sess *s)
{
    struct xact *x = s->x;
    vu8 *p = s->tx;
    vu32 room, np, nd, o = 32 + 1 + 20 + 2 + 1, first;
    if (!x)
        return 0;
    first = !x->sentp && !x->sentd && !x->maxp;
    if (!first && x->sentp == x->nrp && x->sentd == x->nrd) {
        trans_free(s);
        return 0;
    }
    x->maxp = 1;                        /* (begun) */
    room = s->maxbuf < TXSIZE ? s->maxbuf : TXSIZE;
    room -= o + 4;
    np = x->nrp - x->sentp;
    if (np > room)
        np = room;
    nd = x->nrd - x->sentd;
    if (nd > room - np)
        nd = room - np & ~1u;
    copy(p, s->rx, 32);
    p[4] = 0x25;
    p[5] = p[6] = p[7] = p[8] = 0;
    p[9] |= 0x80;
    zero(p + 32, o - 32);
    p[32] = 10;
    w16(p + 33, x->nrp);
    w16(p + 35, x->nrd);
    w16(p + 39, np);
    w16(p + 41, o);
    w16(p + 43, x->sentp);
    w16(p + 45, nd);
    w16(p + 47, o + np);
    w16(p + 49, x->sentd);
    w16(p + 53, 1 + np + nd);
    copy(p + o, x->rp + x->sentp, np);
    if (nd)
        copy(p + o + np, x->rd + x->sentd, nd);
    x->sentp += np;
    x->sentd += nd;
    s->more = s->ipx ? 0 : part;
    send_reply(s, o + np + nd);
    return 1;
}

/** @brief A bare reply: an error, or "go on" for the rest of a request. */
static void bare(struct sess *s, vu32 err)
{
    copy(s->tx, s->rx, 32);
    s->tx[5] = (vu8)err;
    s->tx[6] = 0;
    w16(s->tx + 7, err >> 16);
    s->tx[9] |= 0x80;
    zero(s->tx + 32, 3);
    send_reply(s, 35);
}

/** @brief TRANSACTION and TRANSACTION SECONDARY (s->rx, its words checked). */
void trans_request(struct sess *s)
{
    vu8 *h = s->rx, *w = h + 33;
    vu32 more = h[4] == 0x26, np, op, dp, nd, od, dd, e;
    struct xact *x;
    if (!more) {
        trans_free(s);
        if (r16(w) > XPARM || r16(w + 2) > XDATA || w[26]) {
            bare(s, E_ERROR);
            return;
        }
        s->x = (struct xact *)_HeapAllocate(sizeof *s->x, HEAPZERO);
        if (!s->x) {
            bare(s, ERR(ERRSRV, 1));
            return;
        }
        s->x->np = r16(w);
        s->x->nd = r16(w + 2);
        s->x->maxd = r16(w + 6);
        np = r16(w + 18), op = r16(w + 20), dp = 0;
        nd = r16(w + 22), od = r16(w + 24), dd = 0;
    } else {
        np = r16(w + 4), op = r16(w + 6), dp = r16(w + 8);
        nd = r16(w + 10), od = r16(w + 12), dd = r16(w + 14);
    }
    x = s->x;
    if (more && s->ipx && x && x->maxp) {       /* the next part of the reply: what has come so far */
        if (dp > x->nrp || dd > x->nrd || (dp == x->nrp && dd == x->nrd)) {
            bare(s, 0);
            return;
        }
        x->sentp = dp;
        x->sentd = dd;
        part(s);
        return;
    }
    if (!x || op + np > s->rxlen || (nd && od + nd > s->rxlen) || dp + np > x->np || dd + nd > x->nd) {
        trans_free(s);
        bare(s, E_ERROR);
        return;
    }
    copy(x->parm + dp, h + op, np);
    copy(x->data + dd, h + od, nd);
    x->gotp += np;
    x->gotd += nd;
    if (x->gotp < x->np || x->gotd < x->nd) {
        if (!more || s->ipx)
            bare(s, 0);                 /* the rest, please */
        return;                         /* (a later part is not answered on a session) */
    }
    e = dispatch(s, x);
    if (e) {
        zero(x->rp, 16);
        w16(x->rp, e);
        x->nrp = 8;
        x->nrd = 0;
    }
    x->maxp = 0;
    part(s);
}
