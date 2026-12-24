/**
 * @file ncb.c
 * @brief VNBT.386: NetBIOS's commands, from VNETBIOS (nbt.h). A command is
 * refused at once (its result is AL's, no POST), or taken: then complete()
 * ends it, perhaps before it is out of here again.
 */
#include "nbt.h"

void __cdecl call_post(vu32 proc, struct ncb *n);
void __cdecl td_signal(void *block, vu32 result);
vu32 __cdecl td_block(void *block);

/** a command somebody waits in */
struct waiter { struct waiter *next; struct ncb *n; vu32 block[2]; };
static struct waiter *waiters;
/** a command on its way in: its result, should it end before that */
struct entry { struct entry *next; struct ncb *n; vu32 ret; };
static struct entry *entries;

static void do_post(void *a, vu32 b) { call_post(b, a); }
static void do_signal(void *a, vu32 b) { td_signal(a, b); }

void complete(struct ncb *n, vu32 err)
{
    struct waiter *w;
    struct entry *e;
    vu32 cmd = n->cmd & 0x7F;
    for (e = entries; e; e = e->next) if (e->n == n) { e->ret = err; e->n = 0; break; }
    n->ret = n->done = (vu8)err;
    for (w = waiters; w; w = w->next) if (w->n == n) { w->n = 0; later(do_signal, w->block, err); return; }
    if (n->cmd & 0x80 && n->post && cmd != 0x32 && cmd != 0x35 && cmd != 0x70) later(do_post, n, n->post);
}
struct req *put_ncb(struct req **list, struct ncb *n)
{
    struct req *q = alloc(sizeof *q);
    if (!q) return 0;
    q->n = n; q->buf = n->buf; q->len = n->len; q->num = n->num;
    copy(q->call, n->call, 32);
    while (*list) list = &(*list)->next;
    *list = q;
    return q;
}
int take_ncb(struct req **list, struct ncb *n)
{
    struct req *q;
    for (; (q = *list) != 0; list = &q->next) if (q->n == n) { *list = q->next; mfree(q); return 1; }
    return 0;
}
void end_req(struct req *q, vu32 err) { complete(q->n, err); mfree(q); }
void end_list(struct req **list, vu32 err)
{
    struct req *q;
    while ((q = *list) != 0) { *list = q->next; end_req(q, err); }
}

/** @brief CANCEL: the command in the buffer. */
static vu32 cancel(struct dev *d, struct ncb *n)
{
    struct ncb *t = (struct ncb *)n->buf;
    struct lname *l;
    vu32 i, c, r;
    if (!t) return NR_CANNOT;
    c = t->cmd & 0x7F;
    if (t->lana != n->lana) return NR_LANA;
    if (c == 0x30 || c == 0x36 || c == 0x31 || c == 0x32 || c == 0x35 || c == 0x20 || c == 0x22 || c == 0x34 || c == 0x70) return NR_CANCEL;
    if (c == 0x33 && status_cancel(t)) { complete(t, NR_CANCELLED); complete(n, NR_OK); return NR_PENDING; }
    r = take_ncb(&d->any, t) || take_ncb(&d->dgs, t);
    for (i = 0; !r && i < NNAMES; i++) if ((l = d->names[i]) != 0)
        r = take_ncb(&l->listens, t) || take_ncb(&l->any, t) || take_ncb(&l->dgs, t) || take_ncb(&l->bcasts, t);
    if (r) { complete(t, NR_CANCELLED); complete(n, NR_OK); return NR_PENDING; }
    return sess_cancel(d, n);
}
/** @brief RESET: everything as it was at the start. */
static vu32 reset(struct dev *d, struct ncb *n)
{
    vu32 i;
    end_list(&d->any, NR_CLOSED); end_list(&d->dgs, NR_DELETED);
    sess_all(d);
    for (i = 1; i < NNAMES; i++) if (d->names[i]) name_drop(d, d->names[i], NR_DELETED, 1);
    d->nextname = d->nextlsn = 1;
    sess_limit(d, n->lsn ? n->lsn : 6);
    complete(n, NR_OK);
    return NR_PENDING;
}
/** @brief One command. Locked. @return a result that refuses it, or
 *         NR_PENDING: taken */
static vu32 dispatch(struct ncb *n)
{
    struct dev *d = dev_of(n->lana);
    vu32 used;
    if (!d) return NR_LANA;
    switch (n->cmd & 0x7F) {
    case 0x10: return sess_call(d, n);
    case 0x11: return sess_listen(d, n);
    case 0x12: return sess_hangup(d, n);
    case 0x14: case 0x17: case 0x71: case 0x72: return sess_send(d, n);
    case 0x15: return sess_receive(d, n);
    case 0x16: return sess_any(d, n);
    case 0x20: return dg_send(d, n, 0);
    case 0x22: return dg_send(d, n, 1);
    case 0x21: return dg_receive(d, n, 0);
    case 0x23: return dg_receive(d, n, 1);
    case 0x30: return name_add(d, n, 0);
    case 0x36: return name_add(d, n, 1);
    case 0x31: return name_delete(d, n);
    case 0x32: return reset(d, n);
    case 0x33:
        if (n->call[0] != '*') return status_ask(d, n, 0, n->call);
        used = 0;
        {   vu32 r = status_write(d, n->buf, n->len, 0, &used);
            n->len = (vu16)used;
            complete(n, r); }
        return NR_PENDING;
    case 0x34: return sess_status(d, n);
    case 0x35: return cancel(d, n);
    case 0x70: case 0x79: complete(n, NR_OK); return NR_PENDING;
    case 0x78: return status_ask(d, n, 0, n->call);
    }
    return NR_BADCMD;
}
/** @brief Until a command that was taken ends. @return its result */
vu32 ncb_wait(struct ncb *n)
{
    struct waiter w, **p;
    vu32 f = lock(), r;
    if (n->ret != 0xFF) { r = n->ret; flags_back(f); return r; }
    zero(&w, sizeof w);
    w.n = n; w.next = waiters; waiters = &w;
    flags_back(f);
    td_block(w.block);
    f = lock();
    for (p = &waiters; *p && *p != &w; p = &(*p)->next) ;
    if (*p) *p = w.next;
    r = n->ret;
    flags_back(f);
    return r;
}
/** @brief A command, waited for if it says so. @return AL: why it was refused,
 *         0 taken (VNETBIOS takes anything else for the end of it), or what
 *         became of one that was waited for */
vu32 ncb_command(struct ncb *n)
{
    struct waiter w, **p;
    struct entry e, **q;
    vu32 f, r, waits = !(n->cmd & 0x80);
    n->ret = n->done = 0xFF;
    zero(&w, sizeof w);
    e.n = n; e.ret = NR_PENDING;
    f = lock();
    if (waits) { w.n = n; w.next = waiters; waiters = &w; }
    e.next = entries; entries = &e;
    r = dispatch(n);
    if (r != NR_PENDING) { n->ret = n->done = (vu8)r; e.n = 0; }        /* refused */
    work(f);
    f = lock();
    for (q = &entries; *q && *q != &e; q = &(*q)->next) ;
    if (*q) *q = e.next;
    flags_back(f);
    if (!waits) return r == NR_PENDING ? 0 : r; /* (n may be gone, if it has ended) */
    if (r == NR_PENDING) r = e.ret;
    if (r == NR_PENDING) { td_block(w.block); r = n->ret; }
    f = lock();
    for (p = &waiters; *p && *p != &w; p = &(*p)->next) ;
    if (*p) *p = w.next;
    flags_back(f);
    return r;
}
/** @brief From VNETBIOS. @param r EBX the command; AL its result */
void __cdecl vnbt_ncb(struct vregs *r)
{
    struct ncb *n = (struct ncb *)r->ebx;
    vu32 st = n ? ncb_command(n) : 0x39;
    r->eax = r->eax & ~0xFFu | st;
}
