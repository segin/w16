/**
 * @file cache.c
 * @brief VREDIR.386: a file's data kept here (ARCHITECTURE.md 12.29).
 *
 * Only while nobody else can change it, or see that it has not been written
 * yet: the server has granted an oplock, or the file is open so that others
 * may not write it (then what is read is kept) or not open it at all. Each
 * open file has one page that was read, and one of small writes that follow
 * one another, which goes to the server when it is full, when something
 * else is done with the file, when another computer opens it (the server
 * breaks the oplock) and after a second or two in any case. An error met then
 * is told by the next write, commit or close.
 */
#include "vr.h"

#define PAGE 0x1000

static void __cdecl work(struct event *e, struct ioreq *p);
static struct event work_event = { 0, 0, 0, work, 0, EV_IOREQ };
static vu32 working = 0;

/** @brief Oplocks broken before the thread that opened the file had looked
 * at its answer. */
static struct { struct vc *vc; vu32 gen, when; vu16 fid; } early[8] = { 0 };
static vu32 nearly = 0;

static void start_work(void)
{
    if (working)
        return;
    working = 1;
    ifs_queue_event(&work_event);
}

/** @brief One caller at a time in a file. */
void file_lock(struct file *f)
{
    f->pins++;
    while (f->busy)
        ifs_block(f);
    f->busy = 1;
}
void file_unlock(struct file *f)
{
    f->busy = 0;
    f->pins--;
    ifs_wakeup(f);
}

/** @brief What may be kept of f, by its mode and oplock. */
static void rights(struct file *f)
{
    vu32 deny = f->mode & 0x70;
    f->keep_write = f->oplock || deny == 0x10;
    f->keep_read = f->keep_write || deny == 0x20;
}

/** @brief A file has been opened (its number is in f). @param oplock the
 * server granted one */
void cache_open(struct file *f, int oplock)
{
    vu32 i;
    f->oplock = (vu8)(oplock != 0);
    rights(f);
    for (i = 0; i < nearly; i++)
        if (early[i].vc == f->res->vc && early[i].gen == f->gen && early[i].fid == f->fid) {
            early[i] = early[--nearly];
            f->breaking = 1;
            start_work();
            break;
        }
}

/** @brief Sends what was written and is still here. @return DOS's error,
 * also one of an earlier time, once */
vu32 cache_flush(struct ioreq *p, struct file *f)
{
    vu32 put = 0, e, n = f->ndirty;
    if (n) {
        f->ndirty = 0;
        e = net_write(p, f, f->dirty, f->wbuf, n, &put);
        if (!e && put < n)
            e = 39;                     /* the disk is full */
        if (e && !f->late)
            f->late = (vu16)e;
    }
    e = f->late;
    f->late = 0;
    return e;
}

vu32 cache_read(struct ioreq *p, struct file *f, vu32 pos, vu8 *d, vu32 n, vu32 *got)
{
    vu32 e, k;
    *got = 0;
    e = file_ok(f);
    if (!e && f->ndirty && (e = cache_flush(p, f)) != 0) {
        f->late = (vu16)e;              /* (for the one who writes) */
        e = 0;
    }
    if (e)
        return e;
    if (!f->keep_read || n >= PAGE)
        return net_read(p, f, pos, d, n, got);
    if (!f->rbuf && !(f->rbuf = (vu8 *)_HeapAllocate(PAGE, 0)))
        return net_read(p, f, pos, d, n, got);
    while (n) {
        if (pos < f->rpos || pos >= f->rpos + f->nread) {
            vu32 at = pos & ~(PAGE - 1);
            f->nread = 0;
            e = net_read(p, f, at, f->rbuf, PAGE, &k);
            if (e)                      /* (part of the page is locked, say: only what is asked for) */
                return *got ? 0 : net_read(p, f, pos, d, n, got);
            f->rpos = at;
            f->nread = f->keep_read ? k : 0;
            if (pos >= at + k)
                return 0;               /* the end */
            if (!f->nread) {            /* (the oplock went meanwhile: use it this once) */
                k -= pos - at;
                if (k > n)
                    k = n;
                copy(d, f->rbuf + (pos - at), k);
                *got += k;
                return 0;
            }
        }
        k = f->rpos + f->nread - pos;
        if (k > n)
            k = n;
        copy(d, f->rbuf + (pos - f->rpos), k);
        pos += k; d += k; n -= k; *got += k;
        if (n && f->nread < PAGE)
            break;                      /* the end */
    }
    return 0;
}

vu32 cache_write(struct ioreq *p, struct file *f, vu32 pos, const vu8 *d, vu32 n, vu32 *put)
{
    vu32 e = file_ok(f);
    *put = 0;
    if (e)
        return e;
    f->nread = 0;
    if (f->late) {
        e = f->late;
        f->late = 0;
        return e;
    }
    if (f->ndirty && (!f->keep_write || !n || pos != f->dirty + f->ndirty || f->ndirty + n > PAGE)
            && (e = cache_flush(p, f)) != 0)
        return e;
    if (!f->keep_write || !n || n >= PAGE || (!f->wbuf && !(f->wbuf = (vu8 *)_HeapAllocate(PAGE, 0))))
        return net_write(p, f, pos, d, n, put);
    if (!f->ndirty) {
        f->dirty = pos;
        f->since = ticks();
    }
    copy(f->wbuf + f->ndirty, d, n);
    f->ndirty += n;
    *put = n;
    return f->ndirty == PAGE ? cache_flush(p, f) : 0;
}

/** @brief Everything written on a connection is to be seen by the server. */
void cache_flush_all(struct ioreq *p, struct res *res)
{
    struct file *f;
again:
    for (f = files; f; f = f->next)
        if (f->res == res && f->ndirty && !f->shut) {
            vu32 e;
            file_lock(f);
            e = cache_flush(p, f);
            if (e)
                f->late = (vu16)e;
            file_unlock(f);
            goto again;                 /* (the list may have changed) */
        }
}

/** @brief The server breaks an oplock (an event: nothing here may wait). */
void file_break(struct vc *vc, vu8 *m, vu32 n)
{
    struct file *f;
    vu32 fid, i;
    if (n < 51 || m[32] != 8)
        return;
    fid = r16(m + 37);
    dbg("VR break "); dbgx(fid); dbg("\r\n");
    for (f = files; f; f = f->next)
        if (f->res->vc == vc && f->gen == vc->gen && f->fid == fid && !f->shut) {
            f->breaking = 1;
            start_work();
            return;
        }
    for (i = 0; i < nearly && ticks() - early[i].when > 60000; i++)
        early[i] = early[--nearly];     /* (never asked for) */
    if (nearly < 8) {
        early[nearly].vc = vc;
        early[nearly].gen = vc->gen;
        early[nearly].fid = (vu16)fid;
        early[nearly++].when = ticks();
    }
}

/** @brief Twice a second: is anything waiting to be written for long? */
void cache_tick(vu32 t)
{
    struct file *f;
    for (f = files; f; f = f->next)
        if (f->ndirty && t - f->since > 1500 && !f->busy) {
            start_work();
            return;
        }
}

/** @brief The work that must wait for a server: oplocks given back, what has
 * been here for long written. */
static void __cdecl work(struct event *e, struct ioreq *p)
{
    struct file *f;
    struct req *q;
    static struct ioreq own = { 0 };    /* (one such event at a time) */
    vu32 err;
    (void)e;
again:
    for (f = files; f; f = f->next) {
        if (!f->breaking && !(f->ndirty && ticks() - f->since > 1500 && !f->busy))
            continue;
        own.user = f->user;
        own.pid = f->pid;
        f->res->vc->urgent += 2;        /* (whoever waits for the server may wait for this) */
        file_lock(f);
        if (f->ndirty && (err = cache_flush(&own, f)) != 0)
            f->late = (vu16)err;
        f->res->vc->urgent -= 2;
        if (f->breaking) {
            f->breaking = 0;
            f->oplock = 0;
            f->nread = 0;
            rights(f);
            if (!file_ok(f) && (q = rq_new(f->res->vc, 0x24, f->pid)) != 0) {
                q->res = f->res;
                f->res->pins++;
                q->noreply = q->forget = 1;
                rq_w(q, 0xFF);
                rq_w(q, 0);
                rq_w(q, f->fid);
                rq_w(q, 2);             /* the oplock is given back */
                rq_d(q, 0);
                rq_w(q, 0);
                rq_w(q, 0);
                rq_send(q);
            }
        }
        file_unlock(f);
        goto again;
    }
    working = 0;
    if (p)
        ifs_free_ioreq(p);
}

/** @brief f is closed: its memory. */
void cache_free(struct file *f)
{
    if (f->rbuf)
        _HeapFree((vu32)f->rbuf, 0);
    if (f->wbuf)
        _HeapFree((vu32)f->wbuf, 0);
    f->rbuf = f->wbuf = 0;
}

/** @brief A session is over: what was not written is lost, which the
 * programs must hear. */
void cache_lost(struct vc *vc)
{
    struct file *f;
    for (f = files; f; f = f->next)
        if (f->res->vc == vc) {
            f->nread = 0;
            f->breaking = f->oplock = 0;
            if (f->ndirty) {
                f->ndirty = 0;
                f->late = E_DEVGONE;
            }
        }
}
