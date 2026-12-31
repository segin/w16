/**
 * @file file.c
 * @brief VREDIR.386: what IFSMGR asks for: connections (network drives,
 * printers, UNC names), files, directories (ARCHITECTURE.md 12.29).
 *
 * IFSMGR calls the mount procedure with a UNC name and gets the table of
 * the connection's procedures; one of them opens files and gives IFSMGR
 * the procedures for the file. Each gets the request block and returns
 * DOS's error, which it also stores there.
 */
#include "vr.h"

/** @brief Entries of a search read ahead. */
struct search {
    struct search *next;
    struct res *res;
    vu32 count, at, used;               /* at: the entry given last; used: ticks */
    vu8 e[20][43];
};
struct file *files = 0;
static struct search *searches = 0;
static vu32 nsearch = 0;

int done(struct ioreq *p, vu32 e)
{
    if (set.debug > 1) {                /* (RedirDebug=2) */
        dbg("VR did "); dbgx(p->flags); dbgx(p->options); dbgx(p->rh); dbgx(p->fh); dbgx(e); dbg("\r\n");
    }
    p->error = (vu16)e;
    return (int)e;
}
int __cdecl unsupported(struct ioreq *p) { return done(p, E_ACCESS); }
int __cdecl nothing(struct ioreq *p) { return done(p, 0); }

/** @brief Is an error the end of the session, after which a request that
 * does not depend on it is worth another try? */
static int lost(vu32 e) { return e == 54 || e == E_DEVGONE || e == E_NETNAME; }

/**
 * @brief A request about names: sent, and once more when the session was
 * found to be over.
 * @param p IFSMGR's request @param cmd the command @param w its words, nw of them
 * @param a a name, 0 none @param b another, 0 none
 * @param out where the request goes (to be freed) for its reply; 0: not wanted
 * @return 0 or DOS's error (nothing to free then)
 */
static vu32 simple(struct ioreq *p, vu32 cmd, const vu16 *w, vu32 nw, const char *a, const char *b, struct req **out)
{
    struct req *q;
    vu32 e = 0, i, try;
    for (try = 0; try < 2; try++) {
        q = rq_begin((struct res *)p->rh, p, cmd, &e);
        if (!q)
            return e;
        for (i = 0; i < nw; i++)
            rq_w(q, w[i]);
        rq_bytes(q);
        if (a)
            rq_buf4(q, a);
        if (b)
            rq_buf4(q, b);
        e = rq_call(q);
        if (!e && out) {
            *out = q;
            return 0;
        }
        rq_free(q);
        if (!lost(e))
            break;
    }
    return e;
}

/* ---- files ---- */

vu32 file_ok(struct file *f)
{
    struct res *r = f->res;
    if (f->shut)
        return E_HANDLE;
    return r->vc->state == VC_UP && f->gen == r->vc->gen ? 0 : E_DEVGONE;
}

/** @brief A request about an open file, with its number as the first word.
 * A file does not outlive its session. */
struct req *begin_file(struct ioreq *p, struct file *f, vu32 cmd, vu32 *e)
{
    struct req *q;
    *e = file_ok(f);
    if (*e)
        return 0;
    q = rq_begin(f->res, p, cmd, e);
    if (q && (*e = file_ok(f)) != 0) {
        rq_free(q);
        return 0;
    }
    return q;
}

/** @brief READ RAW: n bytes at pos to d. @return DOS's error; *got 0 with
 * no error: the server did not send any (the end, or it cannot) */
static vu32 read_raw(struct ioreq *p, struct file *f, vu32 pos, vu8 *d, vu32 n, vu32 *got)
{
    struct vc *vc = f->res->vc;
    struct req *q;
    vu8 *buf;
    vu32 e;
    *got = 0;
    buf = (vu8 *)_HeapAllocate(n, 0);
    if (!buf)
        return 0;
    vc_alone(vc);
    e = file_ok(f);
    if (!e && (q = rq_new(vc, 0x1A, p->pid)) != 0) {
        q->res = f->res;
        f->res->pins++;
        q->user = user_of(p) & 1;
        rq_w(q, f->fid);
        rq_d(q, pos);
        rq_w(q, n);
        rq_w(q, 0);
        rq_d(q, 0);
        rq_w(q, 0);
        q->raw = buf;
        q->rawmax = n;
        vc->rawq = q;
        e = rq_call(q);
        if (!e)
            *got = q->rawgot;
        rq_free(q);
    }
    vc_shared(vc);
    copy(d, buf, *got);
    _HeapFree((vu32)buf, 0);
    return e;
}

/** @brief WRITE RAW: n bytes at pos, the first of them with the request, the
 * rest bare. @return DOS's error (FAh to FCh: another way should be taken); *put how many */
vu32 write_raw(struct ioreq *p, struct file *f, vu32 pos, const vu8 *d, vu32 n, vu32 *put)
{
    struct vc *vc = f->res->vc;
    struct req *q;
    struct reply r;
    vu8 *buf;
    vu32 e, first = vc->maxbuf - 60;
    *put = 0;
    if (first > TXSIZE - 60)
        first = TXSIZE - 60;
    buf = (vu8 *)_HeapAllocate(n - first, 0);
    if (!buf)
        return 0xFB;
    copy(buf, d + first, n - first);
    vc_alone(vc);
    e = file_ok(f);
    if (!e && (q = rq_new(vc, 0x1D, p->pid)) == 0)
        e = E_NOMEM;
    if (!e) {
        q->res = f->res;
        f->res->pins++;
        q->user = user_of(p) & 1;
        rq_w(q, f->fid);
        rq_w(q, n);
        rq_w(q, 0);
        rq_d(q, pos);
        rq_d(q, 0);
        rq_w(q, 1);                     /* (answered when it is written) */
        rq_d(q, 0);
        rq_w(q, first);
        rq_w(q, 60);
        rq_bytes(q);
        rq_put(q, "", 1);
        rq_put(q, d, first);
        e = rq_call(q);
        if (!e && q->rx[4] == 0x1D) {   /* the server is ready for the rest */
            q->replied = 0;
            q->rxlen = 0;
            q->limit = ticks() + set.timeout * 1000;
            nb_send(q, buf, n - first);
            e = rq_wait(q);
        }
        if (!e && !(e = rq_reply(q, 1, &r))) {
            *put = r16(r.w);
            if (*put > n)
                *put = n;
        }
        rq_free(q);
    }
    vc_shared(vc);
    _HeapFree((vu32)buf, 0);
    return e;
}

/** @brief READ or WRITE MULTIPLEXED over IPX: up to MPXSIZE bytes in several
 * packets, answered or asked for once.
 * @return DOS's error (FAh to FCh: another way should be taken); *got how many */
#define MPXSIZE 0x1000
static vu32 mpx(struct ioreq *p, struct file *f, vu32 cmd, vu32 pos, vu8 *d, vu32 n, vu32 *got)
{
    struct req *q;
    vu32 e;
    vu8 *buf = (vu8 *)_HeapAllocate(n, 0);
    *got = 0;
    if (!buf)
        return E_NOMEM;
    if (cmd == 0x1E)
        copy(buf, d, n);
    q = begin_file(p, f, cmd, &e);
    if (q) {
        q->raw = buf;
        q->rawmax = n;
        q->rawat = pos;
        q->want = f->fid;
        if (cmd == 0x1B) {
            rq_w(q, f->fid);
            rq_d(q, pos);
            rq_w(q, n);
            rq_w(q, n);
            rq_d(q, 0);
            rq_w(q, 0);
        }                               /* (a write is put together by nw.c, packet by packet) */
        e = rq_call(q);
        if (!e)
            *got = cmd == 0x1E ? n : q->rawgot;
        rq_free(q);
        if (cmd == 0x1B)
            copy(d, buf, *got);
    }
    _HeapFree((vu32)buf, 0);
    return e;
}

/** @brief Reads n bytes at pos from the server. @return DOS's error */
vu32 net_read(struct ioreq *p, struct file *f, vu32 pos, vu8 *d, vu32 n, vu32 *got)
{
    struct vc *vc = f->res->vc;
    struct req *q;
    struct reply r;
    vu32 e = 0, k, m, room = vc->ipx ? nw_size(vc) - 48 : MSGSIZE - 48;
    *got = 0;
    while (n) {
        if (n > room && vc->ipx && !vc->nompx) {
            m = n > MPXSIZE ? MPXSIZE : n;
            e = mpx(p, f, 0x1B, pos, d, m, &k);
            if (e >= 0xFA && e <= 0xFC) {
                vc->nompx = 1;
                continue;
            }
            if (e)
                return e;
            pos += k; d += k; n -= k; *got += k;
            if (!k || (k < m && pos >= f->size))
                break;
            continue;
        }
        /* (raw only where there is something to read: the empty answer at a
           file's end can get lost, ARCHITECTURE.md 12.29) */
        if (n > room && pos < f->size && set.raw_read && (vc->caps & CAP_RRAW)) {
            m = n > RAWSIZE ? RAWSIZE : n;
            e = read_raw(p, f, pos, d, m, &k);
            if (e)
                return e;
            pos += k; d += k; n -= k; *got += k;
            if (k == m)
                continue;
            if (!n || (k && pos >= f->size))
                break;
        }
        m = n > room ? room : n;
        q = begin_file(p, f, 0x0A, &e);
        if (!q)
            return e;
        rq_w(q, f->fid);
        rq_w(q, m);
        rq_d(q, pos);
        rq_w(q, n > 0xFFFF ? 0xFFFF : n);
        e = rq_call(q);
        k = 0;
        if (!e && !(e = rq_reply(q, 1, &r))) {
            k = r16(r.w);
            if (r.nb < 3 || k > r.nb - 3)
                k = r.nb < 3 ? 0 : r.nb - 3;
            if (k > m)
                k = m;
            copy(d, r.b + 3, k);
        }
        rq_free(q);
        if (e)
            return e;
        pos += k; d += k; n -= k; *got += k;
        if (!k || (k < m && pos >= f->size))    /* (some send less than they could) */
            break;
    }
    return 0;
}

static int __cdecl vr_read(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    vu32 got = 0, e;
    if ((f->mode & 7) == 1)
        return done(p, E_ACCESS);
    if (lock_hit(f, p->pid, p->pos, p->len)) {
        p->len = 0;
        return done(p, E_LOCKED);
    }
    file_lock(f);
    e = cache_read(p, f, p->pos, p->data, p->len, &got);
    if (got)
        e = 0;                          /* (what was read is delivered; the error comes again) */
    p->len = got;
    p->pos += got;
    p->data += got;
    if (p->pos > f->size)
        f->size = p->pos;
    file_unlock(f);
    return done(p, e);
}

/** @brief Writes n bytes at pos; n 0: the file ends at pos. */
vu32 net_write(struct ioreq *p, struct file *f, vu32 pos, const vu8 *d, vu32 n, vu32 *put)
{
    struct vc *vc = f->res->vc;
    struct req *q;
    struct reply r;
    vu32 e = 0, k, m, most;
    *put = 0;
    do {
        if (n > vc->maxbuf - 48 && vc->ipx && !vc->nompx && !f->print) {
            m = n > MPXSIZE ? MPXSIZE : n;
            e = mpx(p, f, 0x1E, pos, (vu8 *)d, m, &k);
            if (e < 0xFA || e > 0xFC) {
                if (e == 39)
                    return 0;
                if (e)
                    return e;
                pos += k; d += k; n -= k; *put += k;
                continue;
            }
            vc->nompx = 1;
        }
        if (n > vc->maxbuf && set.raw_write && (vc->caps & CAP_WRAW) && !f->print) {
            m = n > RAWSIZE ? RAWSIZE : n;
            e = write_raw(p, f, pos, d, m, &k);
            if (!e || e == 39) {
                pos += k; d += k; n -= k; *put += k;
                if (e || k < m)
                    return 0;
                continue;
            }
            if (e < 0xFA || e > 0xFC)
                return e;
            vc->caps &= ~CAP_WRAW;      /* (not for this file, or not now) */
        }
        q = begin_file(p, f, f->print ? 0xC1 : 0x0B, &e);
        if (!q)
            return e;
        most = vc->maxbuf - 48;
        m = n > most ? most : n;
        rq_w(q, f->fid);
        if (q->cmd == 0x0B) {
            rq_w(q, m);
            rq_d(q, pos);
            rq_w(q, n > 0xFFFF ? 0xFFFF : n);
        }
        rq_bytes(q);
        q->tx[q->txlen++] = 1;
        rq_w(q, m);
        rq_put(q, d, m);
        e = rq_call(q);
        k = m;
        if (!e && q->cmd == 0x0B && !(e = rq_reply(q, 1, &r)) && (k = r16(r.w)) > m)
            k = m;
        rq_free(q);
        if (e == 39)                    /* the disk is full: fewer written */
            return 0;
        if (e)
            return e;
        pos += k; d += k; n -= k; *put += k;
    } while (n && k == m);              /* (k and m are the same after the other ways) */
    return 0;
}

static int __cdecl vr_write(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    vu32 put = 0, e;
    if (!(f->mode & 7))
        return done(p, E_ACCESS);
    if (lock_hit(f, p->pid, p->pos, p->len)) {
        p->len = 0;
        return done(p, E_LOCKED);
    }
    f->wrote = 1;
    file_lock(f);
    e = cache_write(p, f, p->pos, p->data, p->len, &put);
    if (put)
        e = 0;
    if (!e && !p->len)
        f->size = p->pos;
    p->len = put;
    p->pos += put;
    p->data += put;
    if (p->pos > f->size)
        f->size = p->pos;
    file_unlock(f);
    return done(p, e);
}

/** @brief A file's place: from its start IFSMGR knows it; from its end (2)
 * the server does. */
static int __cdecl vr_seek(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    struct req *q;
    struct reply r;
    vu32 e;
    if (p->flags != 2)
        return done(p, 0);
    if (f->keep_read && !file_ok(f) && (int)(f->size + p->pos) >= 0) {
        p->pos += f->size;              /* (nobody else changes it) */
        return done(p, 0);
    }
    file_lock(f);
    e = cache_flush(p, f);
    if (e)
        f->late = (vu16)e;
    file_unlock(f);
    q = begin_file(p, f, 0x12, &e);
    if (!q)
        return done(p, e);
    rq_w(q, f->fid);
    rq_w(q, 2);
    rq_d(q, p->pos);
    e = rq_call(q);
    if (!e && !(e = rq_reply(q, 2, &r)))
        p->pos = r32(r.w);
    rq_free(q);
    return done(p, e);
}

static int __cdecl vr_commit(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    struct req *q;
    vu32 e, late;
    file_lock(f);
    late = cache_flush(p, f);
    file_unlock(f);
    q = begin_file(p, f, 0x05, &e);
    if (!q)
        return done(p, e);
    rq_w(q, f->fid);
    e = rq_call(q);
    rq_free(q);
    return done(p, late ? late : e);
}

/** @brief Forgets a file. */
static void file_free(struct file *f)
{
    struct file **pp;
    for (pp = &files; *pp && *pp != f; pp = &(*pp)->next) ;
    if (*pp)
        *pp = f->next;
    while (f->pins || f->behind)        /* (cache.c's event) */
        ifs_block(f);
    if (!f->parked)
        f->res->files--;
    f->res->pins--;
    cache_free(f);
    lock_free(f);
    mfree(f);
}

/** @brief Closes f at the server and forgets it. @return DOS's error, also
 * one of a write */
static vu32 shut(struct ioreq *p, struct file *f)
{
    struct req *q;
    vu32 e, late;
    file_lock(f);
    late = cache_flush(p, f);
    file_unlock(f);
    q = begin_file(p, f, f->print ? 0xC2 : 0x04, &e);
    if (q) {
        rq_w(q, f->fid);
        if (q->cmd == 0x04)
            rq_d(q, f->timeset ? dos_to_unix(f->time) : f->wrote ? now() : 0xFFFFFFFF);
        e = rq_call(q);
        rq_free(q);
    }
    file_free(f);
    return late ? late : e;
}

/* ---- files closed here, not yet at the server ---- */

#define NPARK 10
static vu32 ending = 0;                 /* being closed now */

/** @brief The end of a parked file (f->parked is PARK_ENDS). */
void file_end(struct ioreq *p, struct file *f)
{
    ending++;
    shut(p, f);
    ending--;
    ifs_wakeup(&ending);
}

/** @brief Closes the parked files of a connection.
 * @param path only the one of that name; 0: all */
void file_unpark(struct ioreq *p, struct res *res, const char *path)
{
    struct file *f;
    vu32 fl;
again:
    for (f = files; f; f = f->next)
        if (f->parked == PARK_YES && f->res == res && (!path || same(f->path, path))) {
            f->parked = PARK_ENDS;
            file_end(p, f);
            goto again;
        }
    fl = cli_();
    while (ending)
        ifs_block(&ending);
    sti_(fl);
}

/** @brief A file's last handle is closed: may it stay open at the server?
 * Only what was read, with an oplock (others who want it are waited for).
 * @return 1: it does */
static int park(struct ioreq *p, struct file *f)
{
    struct file *o, *old = 0;
    vu32 n = 0;
    if (!f->oplock || f->breaking || f->wrote || f->timeset || f->late || f->locks || !f->nread || f->busy
            || f->ndirty || f->behind || f->shut || file_ok(f))
        return 0;
    f->parked = PARK_YES;
    f->idle = ticks();
    f->res->files--;
    for (o = files; o; o = o->next)
        if (o->parked == PARK_YES) {
            n++;
            if (!old || (int)(o->idle - old->idle) < 0)
                old = o;
        }
    if (n > NPARK) {
        old->parked = PARK_ENDS;
        file_end(p, old);
    }
    return 1;
}

/** @brief The parked file that serves an open of p's, 0 none. */
static struct file *unpark(struct ioreq *p, struct res *res)
{
    struct file *f;
    if (p->options != 1)
        return 0;
    for (f = files; f; f = f->next)
        if (f->parked == PARK_YES && f->res == res && f->mode == p->flags && f->user == p->user && !f->breaking
                && same(f->path, p->path) && !file_ok(f)) {
            f->parked = PARK_NO;
            f->pid = p->pid;
            res->files++;
            return f;
        }
    return 0;
}

/** @brief Flags 2: the last handle of a file is closed; 1: one process' last. */
int __cdecl vr_close(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    if (p->flags != 2) {
        if (p->flags && f->locks)
            lock_release(p, f);
        return f->wrote ? vr_commit(p) : done(p, 0);
    }
    p->fh = 0;
    if (f->shut || (file_ok(f) && !f->wrote)) { /* (deleted or renamed meanwhile) */
        file_free(f);
        return done(p, 0);
    }
    if (park(p, f))
        return done(p, 0);
    return done(p, shut(p, f));
}

/** @brief Flags 0: the file's date and time; 1: they are set (told to the
 * server when the file is closed). */
static int __cdecl vr_times(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    if (p->flags) {
        f->time = p->aux2;
        f->timeset = 1;
    } else
        p->aux2 = f->time;
    return done(p, 0);
}

static struct proctable file_misc = {
    0x07010314, { vr_seek, vr_close, vr_commit, vr_lock, vr_times, unsupported, unsupported }
};
static struct proctable print_misc = {
    0x07010314, { nothing, vr_close, nothing, unsupported, vr_times, unsupported, unsupported }
};

/** @brief Opens name by the core protocol. @return DOS's error, or 0 with
 * f's number, attributes, size and time, and what was done in *did */
static vu32 open_core(struct ioreq *p, struct file *f, const char *name, vu32 act, vu32 *did)
{
    struct req *q;
    struct reply r;
    vu16 w[3];
    vu32 e = E_NOFILE;
    *did = 1;
    if (act & 3) {                      /* one that is there */
        w[0] = f->mode;
        w[1] = 0x16;
        if ((act & 3) == 2 && (act & 0x10) && (f->mode & 0x77) == 2)
            goto create;                /* (CREATE does both) */
        e = simple(p, 0x02, w, 2, name, 0, &q);
        if (!e) {
            if (!(e = rq_reply(q, 6, &r))) {
                f->fid = (vu16)r16(r.w);
                f->attr = (vu16)(r16(r.w + 2) & 0x3F);
                f->time = unix_to_dos(r32(r.w + 4));
                f->size = r32(r.w + 8);
            }
            rq_free(q);
            f->gen = f->res->vc->gen;
            if (!e && (act & 3) == 2) {
                vu32 n;
                *did = 3;
                f->size = 0;
                e = net_write(p, f, 0, 0, 0, &n);
            }
            return e;
        }
        if (e != E_NOFILE || !(act & 0x10))
            return e;
    }
create:
    w[0] = (vu16)(p->len & 0x27);
    w[1] = w[2] = 0;
    e = simple(p, act & 3 ? 0x03 : 0x0F, w, 3, name, 0, &q);
    if (e)
        return e;
    if (!(e = rq_reply(q, 1, &r)))
        f->fid = (vu16)r16(r.w);
    rq_free(q);
    *did = 2;
    f->gen = f->res->vc->gen;
    f->attr = (vu16)(p->len & 0x27 | 0x20);
    f->time = unix_to_dos(now());
    f->size = 0;
    if (!e && (f->mode & 0x77) != 2) {  /* (it is open for all: again, as asked) */
        q = begin_file(p, f, 0x04, &e);
        if (q) {
            rq_w(q, f->fid);
            rq_d(q, 0);
            rq_call(q);
            rq_free(q);
            w[0] = f->mode;
            w[1] = 0x16;
            e = simple(p, 0x02, w, 2, name, 0, &q);
            if (!e) {
                if (!(e = rq_reply(q, 1, &r)))
                    f->fid = (vu16)r16(r.w);
                rq_free(q);
                f->gen = f->res->vc->gen;
            }
        }
    }
    return e;
}

/** @brief The same with OPEN AND X. */
static vu32 open_x(struct ioreq *p, struct file *f, const char *name, vu32 act, vu32 *did, int *oplock)
{
    struct req *q;
    struct reply r;
    vu32 e = 0, try;
    for (try = 0; try < 2; try++) {
        q = rq_begin(f->res, p, 0x2D, &e);
        if (!q)
            return e;
        rq_w(q, 0xFF);
        rq_w(q, 0);
        /* (size, time and attributes in the answer; an oplock for a file,
         * one that may outlast its closing) */
        rq_w(q, set.cache && f->res->type == RT_DISK && !f->res->vc->ipx ? 7 : 1);
        rq_w(q, f->mode);
        rq_w(q, 0x16);
        rq_w(q, p->len & 0x27);
        rq_d(q, now());
        rq_w(q, act);
        rq_d(q, 0);
        rq_d(q, 0);
        rq_d(q, 0);
        rq_bytes(q);
        rq_str(q, name);
        e = rq_call(q);
        if (!e && !(e = rq_reply(q, 12, &r))) {
            f->fid = (vu16)r16(r.w + 4);
            f->attr = (vu16)(r16(r.w + 6) & 0x3F);
            f->time = unix_to_dos(r32(r.w + 8));
            f->size = r32(r.w + 12);
            *did = r16(r.w + 22) & 3;
            *oplock = r16(r.w + 22) >> 15;
            f->pipe_state = r16(r.w + 20);
            f->gen = q->gen;
        }
        rq_free(q);
        if (!lost(e))
            break;
    }
    if (e == E_NOFILE && act == 0x10)
        e = E_EXISTS;
    return e;
}

/** @brief A file is opened: +04 how, +18 what to do (1 open, 2 empty it,
 * 10h make it), +00 the attributes of a new one, +10 where the addresses of
 * its procedures go. Back: attributes, what was done, the file, size, time. */
static int __cdecl vr_open(struct ioreq *p)
{
    struct res *res = (struct res *)p->rh;
    struct file *f;
    ifsproc *t = (ifsproc *)p->aux1;
    vu32 e, did = 1, n = len(p->path);
    int oplock = 0;
    if (set.debug > 1)
        dbg("VR open\r\n");
    if (p->len & 8)
        return done(p, E_ACCESS);       /* a volume label */
    if (res->type == RT_DISK && (f = unpark(p, res)) != 0)
        goto opened;
    file_unpark(p, res, p->path);
    f = alloc(sizeof *f + n);
    if (!f)
        return done(p, E_NOMEM);
    f->res = res;
    f->mode = p->flags;
    f->user = p->user;
    f->pid = p->pid;
    copy(f->path, p->path, n + 1);
    e = res_connect(res, user_of(p) & 1);
    if (e) {
        mfree(f);
        return done(p, e);
    }
    if (res->type == RT_PRINT && (res->vc->caps & CAP_COREOPEN)) {
        vu16 w[2];
        struct req *q;
        struct reply r;
        w[0] = 0;
        w[1] = 1;
        e = simple(p, 0xC0, w, 2, set.computer, 0, &q);
        if (!e) {
            if (!(e = rq_reply(q, 1, &r)))
                f->fid = (vu16)r16(r.w);
            f->gen = q->gen;
            rq_free(q);
        }
        f->mode = 1;
        f->print = 1;
        f->time = unix_to_dos(now());
    } else if (res->type == RT_IPC && (res->vc->caps & CAP_COREOPEN))
        e = E_NOTSUPP;
    else if (!(res->vc->caps & CAP_COREOPEN))
        e = open_x(p, f, p->path, p->options, &did, &oplock);
    else
        e = open_core(p, f, p->path, p->options, &did);
    if (e) {
        mfree(f);
        return done(p, e);
    }
    res->files++;
    res->pins++;
    f->next = files;
    files = f;
    if (res->type == RT_PRINT)
        f->keep_write = 1;
    else if (res->type == RT_DISK && set.cache)
        cache_open(f, oplock);
opened:
    t[0] = vr_read;
    t[1] = vr_write;
    if (res->type == RT_IPC) {
        t[0] = pipe_procs[0];
        t[1] = pipe_procs[1];
        f->pipe = 1;
        f->pipe_timeout = 500;
        f->pipe_size = 64;
        t[2] = (ifsproc)&pipe_misc;
    } else
        t[2] = res->type == RT_PRINT ? (ifsproc)&print_misc : (ifsproc)&file_misc;
    p->len = f->attr;
    p->options = (vu16)did;
    p->fh = (vu32)f;
    p->pos = f->size;
    p->aux2 = f->time;
    return done(p, 0);
}

/* ---- names ---- */

/** @brief A file is to be deleted or renamed. The same program may still
 * have it open, in compatibility mode: DOS's files allow that, so it is
 * closed at the server first. @return DOS's error */
static vu32 let_go(struct ioreq *p)
{
    struct file *f;
    struct req *q;
    vu32 e;
    file_unpark(p, (struct res *)p->rh, 0);
again:
    for (f = files; f; f = f->next) {
        if (f->res != (struct res *)p->rh || f->shut || !same(f->path, p->path))
            continue;
        if (((f->mode & 0x70) != 0 && (f->mode & 0x70) != 0x70) || f->pid != p->pid)
            return E_SHARE;
        f->pins++;                      /* (it may be closed meanwhile) */
        file_lock(f);
        if ((f->ndirty || f->behind) && (e = cache_flush(p, f)) != 0)
            f->late = (vu16)e;
        file_unlock(f);
        q = begin_file(p, f, 0x04, &e);
        f->shut = 1;
        if (q) {
            rq_w(q, f->fid);
            rq_d(q, 0xFFFFFFFF);
            rq_call(q);
            rq_free(q);
        }
        f->pins--;
        ifs_wakeup(f);
        goto again;
    }
    return 0;
}

static int __cdecl vr_delete(struct ioreq *p)
{
    vu16 w = (vu16)p->len;
    vu32 e;
    if (w & 8)
        return done(p, E_ACCESS);
    e = let_go(p);
    return done(p, e ? e : simple(p, 0x06, &w, 1, p->path, 0, 0));
}

static int __cdecl vr_rename(struct ioreq *p)
{
    vu16 w = (vu16)p->len;
    vu32 e;
    if (w & 8)
        return done(p, E_ACCESS);
    e = let_go(p);
    return done(p, e ? e : simple(p, 0x07, &w, 1, p->path, (char *)p->aux1, 0));
}

/** @brief Flags 0: a directory made, 1: removed, 2: is it one? */
static int __cdecl vr_dir(struct ioreq *p)
{
    vu32 op = p->flags;
    if (op == 1)
        file_unpark(p, (struct res *)p->rh, 0);
    if (op >= 2 && (!p->path[0] || (p->path[0] == '\\' && !p->path[1])))
        return done(p, 0);
    return done(p, simple(p, op == 0 ? 0x00 : op == 1 ? 0x01 : 0x10, 0, 0, p->path, 0, 0));
}

/** @brief Flags 0: a file's attributes (and size, time); 1: they are set. */
static int __cdecl vr_attrib(struct ioreq *p)
{
    static const vu16 z[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    vu16 w[8];
    struct req *q;
    struct reply r;
    vu32 e;
    if (p->flags) {
        copy(w, z, sizeof w);
        w[0] = (vu16)p->len;
        file_unpark(p, (struct res *)p->rh, p->path);
        return done(p, simple(p, 0x09, w, 8, p->path, "", 0));
    }
    cache_flush_all(p, (struct res *)p->rh);
    e = simple(p, 0x08, 0, 0, p->path, 0, &q);
    if (e)
        return done(p, e);
    if (!(e = rq_reply(q, 5, &r))) {
        p->len = r16(r.w) & 0x3F;
        p->time = r32(r.w + 2);
        p->pos = r32(r.w + 6);
    }
    rq_free(q);
    return done(p, e);
}

static int __cdecl vr_disk(struct ioreq *p)
{
    struct req *q;
    struct reply r;
    vu32 e = simple(p, 0x80, 0, 0, 0, 0, &q);
    if (e)
        return done(p, e);
    if (!(e = rq_reply(q, 4, &r))) {
        p->pos = r16(r.w);
        p->options = (vu16)r16(r.w + 2);
        p->len = r16(r.w + 4);
        p->aux2 = r16(r.w + 6);
    }
    rq_free(q);
    return done(p, e);
}

/* ---- searches ---- */

static void search_free(struct search *s)
{
    struct search **pp;
    for (pp = &searches; *pp && *pp != s; pp = &(*pp)->next) ;
    if (*pp) {
        *pp = s->next;
        nsearch--;
    }
    mfree(s);
}
static void searches_end(struct res *res)
{
    struct search *s, *n;
    for (s = searches; s; s = n) {
        n = s->next;
        if (s->res == res)
            search_free(s);
    }
}

/** @brief Asks for up to 20 entries: the first of a search (key 0), or those
 * after the one with the key. @return DOS's error; s->count at least 1 */
static vu32 search_more(struct ioreq *p, struct search *s, const char *path, vu32 attr, const vu8 *key)
{
    struct req *q;
    struct reply r;
    vu32 e = 0, n, try;
    s->count = 0;
    for (try = 0; try < 2; try++) {
        q = rq_begin(s->res, p, 0x81, &e);
        if (!q)
            return e;
        rq_w(q, 20);
        rq_w(q, attr);
        rq_bytes(q);
        rq_buf4(q, path);
        rq_put(q, "\x05", 1);
        rq_w(q, key ? 21 : 0);
        if (key)
            rq_put(q, key, 21);
        e = rq_call(q);
        if (!e && !(e = rq_reply(q, 1, &r))) {
            n = r16(r.w);
            if (r.nb < 3 || n > (r.nb - 3) / 43)
                n = r.nb < 3 ? 0 : (r.nb - 3) / 43;
            if (n > 20)
                n = 20;
            copy(s->e, r.b + 3, n * 43);
            s->count = n;
            if (!n)
                e = E_NOMORE;
        }
        rq_free(q);
        if (key || !lost(e))            /* (a search does not outlive its session) */
            break;
    }
    return e;
}

/** @brief Entry i of s for IFSMGR: 43 bytes at p->data. Its first byte, which
 * IFSMGR uses itself, is kept at 11h, one of the client's own. */
static void entry_out(struct ioreq *p, struct search *s, vu32 i)
{
    vu8 *d = p->data;
    copy(d, s->e[i], 43);
    d[0x11] = d[0];
    d[42] = 0;
    s->at = i;
    s->used = ticks();
}

static int same_key(const vu8 *e, const vu8 *key)
{
    vu32 k;
    for (k = 1; k < 0x11 && e[k] == key[k]; k++) ;
    return k == 0x11;
}

/** @brief Flags 0: the first entry p->path matches; 1: the next one after
 * the entry whose key is at p->data. */
static int __cdecl vr_search(struct ioreq *p)
{
    struct res *res = (struct res *)p->rh;
    struct search *s, *o;
    vu8 key[21];
    vu32 e, i;
    if (!(p->flags & 1)) {
        s = 0;
        cache_flush_all(p, res);        /* (sizes) */
        if (nsearch >= 16) {            /* the one not used for longest */
            for (o = s = searches; o; o = o->next)
                if ((int)(o->used - s->used) < 0)
                    s = o;
            search_free(s);
        }
        s = alloc(sizeof *s);
        if (!s)
            return done(p, E_NOMEM);
        s->res = res;
        s->used = ticks();
        s->next = searches;
        searches = s;
        nsearch++;
        e = search_more(p, s, p->path, p->len, 0);
        if (e) {
            search_free(s);
            return done(p, e);
        }
        entry_out(p, s, 0);
        return done(p, 0);
    }
    copy(key, p->data, 21);
    key[0] = key[0x11];
    for (s = searches; s; s = s->next) {
        if (s->res != res)
            continue;
        if (s->at < s->count && same_key(s->e[i = s->at], key))
            break;
        for (i = 0; i < s->count && !same_key(s->e[i], key); i++) ;
        if (i < s->count)
            break;
    }
    if (s && i + 1 < s->count) {
        entry_out(p, s, i + 1);
        return done(p, 0);
    }
    if (!s) {                           /* (a program going back to an old one) */
        s = alloc(sizeof *s);
        if (!s)
            return done(p, E_NOMEM);
        s->res = res;
        s->next = searches;
        searches = s;
        nsearch++;
    }
    e = search_more(p, s, "", 0, key);
    if (e) {
        search_free(s);
        return done(p, e);
    }
    entry_out(p, s, 0);
    return done(p, 0);
}

/* ---- connections ---- */

/** @brief What a connection is: its name at p->path; with p->options also
 * whether it still works (an ECHO). */
static int __cdecl vr_query(struct ioreq *p)
{
    struct res *res = (struct res *)p->rh;
    struct vc *vc = res->vc;
    struct req *q;
    vu32 e = 0, n;
    if (p->path) {
        p->path[0] = p->path[1] = '\\';
        copys(p->path + 2, vc->server, 17);
        n = len(p->path);
        p->path[n] = '\\';
        copys(p->path + n + 1, res->share, 46);
    }
    if (p->options) {
        p->options = 0;
        if (vc->state == VC_UP && (res->flags & RF_CONN) && res->gen == vc->gen) {
            if ((vc->caps & CAP_LM) && (q = rq_begin(res, p, 0x2B, &e)) != 0) {
                rq_w(q, 1);
                rq_bytes(q);
                rq_buf4(q, "Hello");
                e = rq_call(q);
                rq_free(q);
            }
        } else
            e = 1;
        if (e)
            p->options = 2;             /* the session is lost */
        p->flags = res->type;
        *((vu8 *)&p->sfn) = 2;
        p->size = MSGSIZE;
        p->r38 = res->tid;
        p->r3c = e ? 0 : 1;
    }
    p->fh = res->ifs;
    return done(p, 0);
}

/** @brief IFSMGR is done with a connection. One made by a UNC name stays for
 * a while: the next such name finds it. */
static int __cdecl vr_disconnect(struct ioreq *p)
{
    struct res *res = (struct res *)p->rh;
    searches_end(res);
    file_unpark(p, res, 0);
    res->ifs = 0;                       /* (IFSMGR frees its own block now) */
    if ((res->flags & RF_UNC) && set.keep)
        res->expire = ticks() + (res->type == RT_IPC ? 2000 : set.keep * 1000);
    else
        res_drop(res);
    return done(p, 0);
}

/** @brief A pipe function by name (trans.c). */
static int __cdecl pipe_function(struct ioreq *p)
{
    if (((struct res *)p->rh)->type != RT_IPC)
        return done(p, E_NOTSUPP);
    return pipe_procs[2](p);
}

/** @brief The connection to a server's IPC$. @return it, pinned, or 0 */
struct res *ipc_get(const char *server, vu32 user, vu32 *err)
{
    struct vc *vc = vc_get(server);
    struct res *res;
    *err = E_NOMEM;
    if (!vc)
        return 0;
    res = res_find(vc, "IPC$", RT_IPC);
    if (!res && (res = res_make(vc, "IPC$", RT_IPC)) != 0)
        res->flags |= RF_UNC;
    vc_put(vc);
    if (!res)
        return 0;
    res->pins++;
    *err = res_connect(res, user);
    if (!res->ifs)                      /* (IFSMGR does not know it) */
        res->expire = ticks() + 2000;
    if (!*err)
        return res;
    res->pins--;
    return 0;
}

static struct { vu32 head; ifsproc f[13]; } volume = {
    0x0D010314, { vr_delete, vr_dir, vr_attrib, nothing, vr_disk, vr_open, vr_rename, vr_search,
                  vr_query, vr_disconnect, pipe_function, unsupported, unsupported }
};

/** @brief The mount procedure: a connection to \\SERVER\SHARE. +04 its type
 * (0 any), +18 2 for a drive or device, 1 for a UNC name, 10h to look for a
 * connection only (Microsoft's IFSMGR for NetUseGetInfo), +28 a password,
 * +20 IFSMGR's number. Back: the rest of the name, the procedures, us at +1C. */
int __cdecl vr_mount(struct ioreq *p)
{
    char server[17], share[46], *s = p->path, *rest;
    struct vc *vc;
    struct res *res;
    vu32 type = p->flags, e, n;
    int unc = !(p->options & 2), later = p->options & 0x20, made = 0;  /* (later: at its first use) */
    if (!started)
        return done(p, E_NOSERVER);
    if (user_of(p) > 1)
        return done(p, E_ACCESS);
    if (s[0] != '\\' || s[1] != '\\')
        return done(p, E_NOSERVER);
    s += 2;
    for (n = 0; *s && *s != '\\'; s++)
        if (n < 16)
            server[n++] = up(*s);
    server[n] = 0;
    if (!n || n > 15 || *s != '\\')
        return done(p, E_NOSERVER);
    rest = s++;
    for (n = 0; *s && *s != '\\'; s++)
        if (n < 45)
            share[n++] = up(*s);
    share[n] = 0;
    if (!n)
        return done(p, E_NOSHARE);
    if (p->options & 0x10) {            /* only one that is there: nothing is made or asked for */
        if (*s)
            return done(p, E_PARAM);
        for (vc = vcs; vc && !same(vc->server, server); vc = vc->next) ;
        if (!vc || !res_find(vc, share, type))
            return done(p, E_NOUSE);
    }
    if (unc && (same(share, "PIPE") || same(share, "MAILSLOT"))) {
        copys(share, "IPC$", sizeof share);
        type = RT_IPC;
        s = rest;
    }
    if (!unc && *s)                     /* (a drive is a whole share) */
        return done(p, E_PARAM);
    if (type > RT_IPC)
        return done(p, E_DEVTYPE);
    if (same(server, set.computer) && !same(share, "IPC$"))
        return done(p, 0x83A);
    vc = vc_get(server);
    if (!vc)
        return done(p, E_NOMEM);
    res = res_find(vc, share, type);
    if (!res) {
        res = res_make(vc, share, type);
        made = 1;
    }
    vc_put(vc);
    if (!res)
        return done(p, E_NOMEM);
    if (made && unc)
        res->flags |= RF_UNC;
    if (!unc) {
        const char *pw = (const char *)p->aux2;
        if (pw && *pw) {
            copys(res->password, pw, sizeof res->password);
            res->flags |= RF_PASS;
        }
    }
    e = 0;
    if (!later) {
        res->pins++;
        e = res_connect(res, user_of(p) & 1);
        res->pins--;
    }
    if (e) {
        if (made)
            res_drop(res);
        return done(p, e);
    }
    if (!unc)
        res->flags &= ~RF_UNC;
    res->expire = 0;
    if (res->ifs)
        p->fh = res->ifs;
    else
        res->ifs = p->fh;
    p->flags = res->type;
    *((vu8 *)&p->sfn) = 2;
    p->path = s;
    p->aux1 = (vu32)&volume;
    p->options = 2;
    p->rh = (vu32)res;
    return done(p, 0);
}
