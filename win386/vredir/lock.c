/**
 * @file lock.c
 * @brief VREDIR.386: locks in files (ARCHITECTURE.md 12.29).
 *
 * Every lock is remembered here. While nobody else can have the file open (an
 * oplock, or opened so) the server need not know of one: it is told when it
 * takes the oplock back. Where it knows, an unlock is sent without waiting for
 * the answer: that the lock was there is known already.
 */
#include "vr.h"

/** @brief A lock. */
struct lock {
    struct lock *next;
    vu32 pid, at, last;                 /* whose; its first and last byte */
    vu8 there;                          /* the server knows of it */
};
#define PERMSG 46                       /* so many in one message */

static vu32 last_of(vu32 at, vu32 n) { return at + n - 1 < at ? 0xFFFFFFFF : at + n - 1; }

int lock_hit(struct file *f, vu32 pid, vu32 at, vu32 n)
{
    struct lock *l;
    vu32 last = last_of(at, n);
    if (n)
        for (l = f->locks; l; l = l->next)
            if (l->pid != pid && at <= l->last && l->at <= last)
                return 1;
    return 0;
}

/** @brief One lock or unlock at the server. @param wait 0: its answer is not
 * waited for, where the server can have two requests at once @return DOS's error */
static vu32 tell(struct ioreq *p, struct file *f, int un, vu32 pid, vu32 at, vu32 n, int wait)
{
    struct req *q;
    int x = f->res->vc->caps & CAP_LM12;
    vu32 e;
    q = begin_file(p, f, x ? 0x24 : un ? 0x0D : 0x0C, &e);
    if (!q)
        return e;
    if (x) {
        rq_w(q, 0xFF);
        rq_w(q, 0);
        rq_w(q, f->fid);
        rq_w(q, 0);
        rq_d(q, 0);
        rq_w(q, un);
        rq_w(q, !un);
        rq_bytes(q);
        rq_w(q, pid);
        rq_d(q, at);
        rq_d(q, n);
    } else {
        w16(q->tx + 26, pid);
        rq_w(q, f->fid);
        rq_d(q, n);
        rq_d(q, at);
    }
    if (!wait && f->res->vc->maxmpx > 1) {
        q->forget = 1;
        rq_send(q);
        return 0;
    }
    e = rq_call(q);
    rq_free(q);
    return e;
}

/** @brief Flags 0: aux2 bytes at pos are locked; 1: unlocked. */
int __cdecl vr_lock(struct ioreq *p)
{
    struct file *f = (struct file *)p->fh;
    struct lock *l, **pp;
    vu32 e, at = p->pos, n = p->aux2, last = last_of(at, n);
    e = file_ok(f);
    if (e)
        return done(p, e);
    file_lock(f);
    if (!f->keep_write) {               /* (others may read it from now on, or no longer) */
        if ((f->ndirty || f->behind) && (e = cache_flush(p, f)) != 0)
            f->late = (vu16)e;
        f->nread = 0;
    }
    if (!n)                             /* (nothing: as the server sees it) */
        e = tell(p, f, p->flags & 1, p->pid, at, n, 1);
    else if (p->flags & 1) {
        for (pp = &f->locks; (l = *pp) != 0 && (l->pid != p->pid || l->at != at || l->last != last); pp = &l->next) ;
        e = E_LOCKED;                   /* there is no such lock */
        if (l) {
            *pp = l->next;
            e = l->there ? tell(p, f, 1, p->pid, at, n, 0) : 0;
            mfree(l);
        }
    } else {
        for (l = f->locks; l && (at > l->last || l->at > last); l = l->next) ;
        e = E_LOCKED;
        if (!l) {
            l = alloc(sizeof *l);
            e = l ? 0 : E_NOMEM;
            if (l && !f->keep_write) {
                e = tell(p, f, 0, p->pid, at, n, 1);
                l->there = 1;
            }
            if (!e) {
                l->pid = p->pid;
                l->at = at;
                l->last = last;
                l->next = f->locks;
                f->locks = l;
            } else
                mfree(l);
        }
    }
    file_unlock(f);
    if (e == 158)
        e = E_LOCKED;
    return done(p, e);
}

/** @brief A process closes f, which others still have: its locks end. */
void lock_release(struct ioreq *p, struct file *f)
{
    struct lock *l, **pp;
    file_lock(f);
    for (pp = &f->locks; (l = *pp) != 0; ) {
        if (l->pid != p->pid) {
            pp = &l->next;
            continue;
        }
        *pp = l->next;
        if (l->there)
            tell(p, f, 1, l->pid, l->at, l->last - l->at + 1, 0);
        mfree(l);
        pp = &f->locks;                 /* (the list may have changed) */
    }
    file_unlock(f);
}

/** @brief The server hears of the locks only we know. The caller has f to
 * itself; nothing is waited for. @param back the oplock is given back, too */
void lock_give(struct file *f, int back)
{
    struct lock *l = f->locks;
    struct req *q;
    vu32 n, most = (f->res->vc->maxbuf - 64) / 10;
    if (most > PERMSG)
        most = PERMSG;
    if (file_ok(f))
        return;
    do {
        vu8 *w;
        if (!(q = rq_new(f->res->vc, 0x24, f->pid)))
            return;
        q->res = f->res;
        f->res->pins++;
        q->user = user_slot(f->user) & 1;
        q->forget = 1;
        rq_w(q, 0xFF);
        rq_w(q, 0);
        rq_w(q, f->fid);
        w = q->tx + q->txlen;           /* kind, time (4), how many unlocked, locked */
        rq_w(q, 0);
        rq_d(q, 0);
        rq_w(q, 0);
        rq_w(q, 0);
        rq_bytes(q);
        for (n = 0; l && n < most; l = l->next) {
            if (l->there)
                continue;
            l->there = 1;
            rq_w(q, l->pid);
            rq_d(q, l->at);
            rq_d(q, l->last - l->at + 1);
            n++;
        }
        while (l && l->there)
            l = l->next;
        w16(w + 8, n);
        if (back && !l)
            w[0] = 2;
        q->noreply = !n;                /* (an oplock alone is not answered) */
        rq_send(q);
    } while (l);
}

void lock_free(struct file *f)
{
    struct lock *l;
    while ((l = f->locks) != 0) {
        f->locks = l->next;
        mfree(l);
    }
}
