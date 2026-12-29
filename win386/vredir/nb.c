/**
 * @file nb.c
 * @brief VREDIR.386's transport, NetBIOS (ARCHITECTURE.md 12.29): the
 * names, the calls to servers, messages sent and received.
 *
 * An NCB's POST may come at interrupt time: it only puts the NCB into a
 * list, and a global event then does what is to be done, in the order they
 * ended. A session always has a RECEIVE under way, so that whatever a
 * server sends is taken in the order it came: replies, the bare data that
 * answers a READ RAW, an oplock that is broken.
 */
#include "vr.h"

vu32 lana_mask = 0;
static vu32 pending = 0;                /* names being added */
static struct xncb *first = 0, *last = 0;
static vu32 scheduled = 0;

/** @brief A LANA's names. */
static struct lana {
    vu8 num[NAMES];                     /* 0: not there */
    vu8 r[3];
    struct xncb x[NAMES];               /* being added */
    void (*fn[NAMES])(vu32 lana, vu32 which, vu32 ret);
} lanas[NNET] = { 1 };

/** @brief The global event is to come (never at once). Interrupts are off. */
static void schedule(void)
{
    struct vregs q;
    if (scheduled)
        return;
    scheduled = 1;
    zero(&q, sizeof q);
    q.esi = p_nb_event;
    vmm_call_global_event(&q);
}

/** @brief An NCB has ended (its POST: EBX the NCB). */
void __cdecl nb_post(struct vregs *r)
{
    struct xncb *x = (struct xncb *)r->ebx;
    if (x->ended)
        return;
    x->ended = 1;
    x->next = 0;
    if (last)
        last->next = x;
    else
        first = x;
    last = x;
    schedule();
}

/** @brief The global event: here the services may be used.
 *
 * What is called may wake somebody, and the VMM goes to his VM at once: this
 * one, whichever it is, may not run again for long, or not before he has what
 * is next in the list. So another event is on its way whenever there is more. */
void __cdecl nb_event(struct vregs *r)
{
    struct xncb *x;
    vu32 f;
    (void)r;
    scheduled = 0;
    for (;;) {
        f = cli_();
        x = first;
        if (x && !(first = x->next))
            last = 0;
        if (first)
            schedule();
        sti_(f);
        if (!x)
            return;
        x->fn(x);
    }
}

/** @brief Hands an NCB to the transport. One refused at once ends as if by
 * its POST. */
void submit(struct xncb *x)
{
    struct vregs r;
    vu32 f;
    x->ended = 0;
    x->n.post = p_nb_post;
    x->n.ret = x->n.done = 0xFF;
    zero(&r, sizeof r);
    r.ebx = (vu32)x;
    vnetbios_submit(&r);
    f = cli_();
    if ((r.eax & 0xFF) && !x->ended) {
        x->n.ret = (vu8)r.eax;
        r.ebx = (vu32)x;
        nb_post(&r);
    }
    sti_(f);
}

/** @brief NetBIOS's error as DOS's. */
vu32 nrc_error(vu32 nrc)
{
    static const vu8 t[][2] = {
        { 0x05, 0x36 }, { 0x06, 0x3A }, { 0x08, 0x37 }, { 0x09, 0x36 }, { 0x0A, 0x37 }, { 0x0D, 0x34 },
        { 0x11, 0x45 }, { 0x12, 0x33 }, { 0x14, 0x35 }, { 0x16, 0x34 }, { 0x18, 0x37 }, { 0x19, 0x34 },
        { 0x1A, 0x3C }, { 0x21, 0x36 }, { 0x22, 0x38 }
    };
    int i;
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        if (t[i][0] == nrc)
            return t[i][1];
    return E_NETERR;
}

/** @brief A NetBIOS name: 15 characters, blanks after them, its kind. */
void nb_name16(char *d, const char *name, vu32 kind)
{
    int i;
    for (i = 0; i < 15; i++)
        d[i] = *name ? up(*name++) : ' ';
    d[15] = (char)kind;
}

/* ---- names ---- */

/** @brief One of our names (NAME_*), 16 bytes to d. */
void nb_name(vu32 which, char *d)
{
    static const vu8 kinds[] = { 0, 0, 0x1D, 0x1E, 0, 3, 3 };
    char user[21], pw[17];
    if (which == NAME_USER) {
        user[0] = 0;
        net_user(0, user, pw);
        zero(pw, sizeof pw);
        nb_name16(d, user, 3);
    } else if (which == NAME_BROWSE)
        copy(d, "\1\2__MSBROWSE__\2\1", 16);
    else
        nb_name16(d, which == NAME_COMPUTER || which == NAME_MESSAGE ? set.computer : set.workgroup, kinds[which]);
}

vu8 nb_num(vu32 l, vu32 which) { return l < NNET ? lanas[l].num[which] : 0; }

static void name_done(struct xncb *x)
{
    vu32 l = x->n.lana, which = (vu32)x->ctx;
    dbg("VR name "); dbgx(l); dbgx(which); dbgx(x->n.ret); dbg("\r\n");
    if (!x->n.ret)
        lanas[l].num[which] = x->n.num;
    if (which <= NAME_GROUP && !--pending)
        ifs_wakeup(&pending);
    if (!x->n.ret && which >= NAME_MESSAGE)
        message_listen(l, which);
    else if (!x->n.ret)
        mail_listen(l, which);
    if (lanas[l].fn[which])
        lanas[l].fn[which](l, which, x->n.ret);
}

/** @brief Adds a name on a LANA; fn, if any, hears how it went. */
void nb_add_name(vu32 l, vu32 which, void (*fn)(vu32 lana, vu32 which, vu32 ret))
{
    struct xncb *x = &lanas[l].x[which];
    if (l == NIPX) {                    /* (IPX has no names: they are only looked at) */
        lanas[l].num[which] = 1;
        if (fn)
            fn(l, which, 0);
        return;
    }
    zero(x, sizeof *x);
    lanas[l].fn[which] = fn;
    x->n.cmd = which == NAME_COMPUTER || which == NAME_MASTER || which >= NAME_MESSAGE ? 0xB0 : 0xB6;
    x->n.lana = (vu8)l;
    nb_name(which, x->n.name);
    x->fn = name_done;
    x->ctx = (void *)which;
    if (which <= NAME_GROUP)
        pending++;
    submit(x);
}

static void forget_ncb(struct xncb *x) { mfree(x); }
static vu32 dropping = 0;
static void name_gone(struct xncb *x)
{
    dropping--;
    mfree(x);
}

void nb_drop_name(vu32 l, vu32 which)
{
    struct xncb *x;
    if (l == NIPX)
        lanas[l].num[which] = 0;
    if (!nb_num(l, which) || !(x = alloc(sizeof *x)))
        return;
    lanas[l].num[which] = 0;
    x->n.cmd = 0xB1;
    x->n.lana = (vu8)l;
    nb_name(which, x->n.name);
    x->fn = name_gone;
    dropping++;
    submit(x);
}

/** @brief The LANAs, our names on them. @return 0: no transport */
int nb_start(void)
{
    struct vregs r;
    int i;
    zero(&r, sizeof r);
    vnetbios_enum(&r);
    lana_mask = r.eax & 0xFF;
    zero(lanas, sizeof lanas);
    for (i = 0; i < NLANA; i++)
        if (lana_mask >> i & 1) {
            nb_add_name(i, NAME_COMPUTER, 0);
            nb_add_name(i, NAME_GROUP, 0);
            nb_add_name(i, NAME_MESSAGE, 0);
        }
    if (nw_ready)
        lanas[NIPX].num[NAME_COMPUTER] = lanas[NIPX].num[NAME_GROUP] = lanas[NIPX].num[NAME_MESSAGE] = 1;
    dbg("VR lanas "); dbgx(lana_mask); dbg("\r\n");
    return lana_mask != 0 || nw_ready;
}

/** @brief The LANAs as [network] PrefTrans has them, then the others.
 * @param lana NLANA of them */
static void in_order(vu8 *lana)
{
    vu32 i, k;
    for (i = 0; i < NLANA; i++) {
        for (k = i; k && rank[lana[k - 1]] > rank[i]; k--)
            lana[k] = lana[k - 1];
        lana[k] = (vu8)i;
    }
}

/** @brief The transports for INT 21h AX=5F81h, the preferred first: LANA,
 * error, 80h, our name's number there. @return how many */
vu32 nb_list(vu8 *rec)
{
    vu32 i, k, n = 0;
    vu8 order[NLANA];
    in_order(order);
    if (nw_ready) {
        zero(rec, 6);
        w16(rec, NIPX);
        rec[4] = 0x82;
        rec += 6;
        n++;
    }
    for (k = 0; k < NLANA; k++) {
        i = order[k];
        if (lana_mask >> i & 1) {
            w16(rec, i);
            w16(rec + 2, 0);
            rec[4] = 0x80;
            rec[5] = lanas[i].num[0];
            rec += 6;
            n++;
        }
    }
    return n;
}

/* ---- sessions ---- */

static void received(struct xncb *x);

static void receive(struct vc *vc)
{
    struct req *q = vc->rawq;
    struct xncb *x = &vc->rxn;
    zero(&x->n, sizeof x->n);
    x->fn = received;
    x->ctx = vc;
    x->n.cmd = 0x95;
    x->n.lana = vc->lana;
    x->n.lsn = vc->lsn;
    x->n.num = lanas[vc->lana].num[0];
    x->n.buf = (vu32)vc->rx;
    x->n.len = RXSIZE;
    if (q && q->rawgot && q->rawgot < q->rawmax) {      /* the rest of a raw reply */
        x->n.buf = (vu32)(q->raw + q->rawgot);
        x->n.len = (vu16)(q->rawmax - q->rawgot);
    }
    vc->rxbusy = 1;
    submit(x);
}

/** @brief A message has come, or a part (error 6), or the session is over. */
static void received(struct xncb *x)
{
    struct vc *vc = (struct vc *)x->ctx;
    vu32 ret = x->n.ret, n = x->n.len;
    vc->rxbusy = 0;
    if (vc->state == VC_UP && x->n.lsn == vc->lsn && (!ret || ret == 6)) {
        vc_message(vc, (vu8 *)x->n.buf, n, ret == 6);
        if (vc->state == VC_UP) {
            receive(vc);
            return;
        }
    } else if (vc->state == VC_UP)
        nb_drop(vc, nrc_error(ret));
    ifs_wakeup(vc);
}

static void hung_up(struct xncb *x)
{
    struct vc *vc = (struct vc *)x->ctx;
    vc->hangbusy = 0;
    ifs_wakeup(vc);
}
static void hangup(struct xncb *x, vu32 lana, vu32 lsn)
{
    zero(&x->n, sizeof x->n);
    x->n.cmd = 0x92;
    x->n.lana = (vu8)lana;
    x->n.lsn = (vu8)lsn;
    submit(x);
}

/** @brief The session ends; the requests on it with the error err. */
void nb_drop(struct vc *vc, vu32 err)
{
    if (vc->state != VC_UP)
        return;
    dbg("VR drop "); dbg(vc->server); dbgx(err); dbg("\r\n");
    vc->state = VC_NONE;
    vc->gen++;
    vc->dialect = DIA_NONE;
    vc->uid[0] = vc->uid[1] = 0xFFFF;
    if (vc->ipx)
        nw_drop(vc);
    else {
        vc->hangbusy = 1;
        vc->hang.fn = hung_up;
        vc->hang.ctx = vc;
        hangup(&vc->hang, vc->lana, vc->lsn);
    }
    cache_lost(vc);
    vc_requests_end(vc, err);
}

void nb_settle(struct vc *vc)
{
    vu32 f = cli_();
    while (vc->rxbusy || vc->hangbusy)
        ifs_block(vc);
    sti_(f);
}

static void hang_extra(struct xncb *x)
{
    x->fn = forget_ncb;
    hangup(x, x->n.lana, x->n.lsn);
}

/** @brief The session a CALL has made is vc's. */
static void take(struct vc *vc, struct xncb *x)
{
    vc->state = VC_UP;
    vc->lana = x->n.lana;
    vc->lsn = x->n.lsn;
    vc->dialect = DIA_NONE;
    vc->ipx = 0;
    receive(vc);
    mfree(x);
}

/** @brief The time to answer straight over IPX is up, or it was used: what a
 * CALL has made meanwhile is taken, or hung up. */
void nb_held(struct vc *vc)
{
    struct xncb *x = vc->held;
    if (!x)
        return;
    vc->held = 0;
    if (vc->state == VC_CALLING)
        take(vc, x);
    else
        hang_extra(x);
    ifs_wakeup(vc);
}

/** @brief Is a LANA still being called on that [network] PrefTrans prefers to this one? */
static int better(struct vc *vc, vu32 lana)
{
    vu32 i;
    for (i = 0; i < NLANA; i++)
        if ((vc->calling >> i & 1) && rank[i] < rank[lana])
            return 1;
    return 0;
}

/** @brief The time for a preferred way is up. */
static void __cdecl grace_over(struct event *e, struct ioreq *p)
{
    struct vc *vc = (struct vc *)e->ctx;
    (void)p;
    vc->gracing = 0;
    if (vc->held && vc->state == VC_CALLING)
        nw_found(vc);
    nb_held(vc);
}

/** @brief A CALL has ended: the first that got through is the session; but
 * the way straight over IPX is preferred, when the server answers there within
 * a moment. */
static void called(struct xncb *x)
{
    struct vc *vc = (struct vc *)x->ctx;
    vu32 e;
    vc->calls--;
    vc->calling &= ~(1 << x->n.lana);
    dbg("VR called "); dbgx(x->n.lana); dbgx(x->n.ret); dbg("\r\n");
    if (!x->n.ret) {
        if (vc->state == VC_CALLING && !vc->held && (nw_asking(vc) || better(vc, x->n.lana))) {
            vc->held = x;
            if (!vc->gracing) {         /* (one still under way from a call before comes sooner) */
                vc->gracing = 1;
                ifs_sched_event(&vc->grace, GRACE);
            }
        } else if (vc->state == VC_CALLING && vc->held && rank[x->n.lana] < rank[vc->held->n.lana]) {
            hang_extra(vc->held);       /* (a preferred one after all) */
            vc->held = x;
            if (!nw_asking(vc) && !better(vc, x->n.lana))
                nb_held(vc);
        } else if (vc->state == VC_CALLING && !vc->held) {
            nw_found(vc);
            take(vc, x);
        } else
            hang_extra(x);
        ifs_wakeup(vc);
        return;
    } else {
        e = nrc_error(x->n.ret);
        if (!vc->callerr || vc->callerr == E_NOSERVER)
            vc->callerr = e;
    }
    mfree(x);
    ifs_wakeup(vc);
}

/** @brief Calls vc's server on all LANAs. The caller has vc->busy. */
vu32 nb_call(struct vc *vc)
{
    vu32 i, k, f;
    vu8 order[NLANA];
    in_order(order);
    f = cli_();
    while (pending)
        ifs_block(&pending);
    sti_(f);
    nb_settle(vc);
    if (!vc->rx && !(vc->rx = alloc(RXSIZE)))
        return E_NOMEM;
    vc->state = VC_CALLING;
    vc->callerr = 0;
    vc->calling = 0;
    vc->grace.fn = grace_over;
    vc->grace.ctx = vc;
    nw_find(vc);
    for (k = 0; k < NLANA; k++) {
        struct xncb *x;
        i = order[k];
        if (!lanas[i].num[0] || !(x = alloc(sizeof *x)))
            continue;
        x->fn = called;
        x->ctx = vc;
        x->n.cmd = 0x90;
        x->n.lana = (vu8)i;
        x->n.num = lanas[i].num[0];
        nb_name16(x->n.call, vc->server, 0x20);
        nb_name(NAME_COMPUTER, x->n.name);
        vc->calls++;
        vc->calling |= 1 << i;
        submit(x);
    }
    f = cli_();
    while (vc->state == VC_CALLING && (vc->calls || vc->held))
        ifs_block(vc);
    sti_(f);
    if (vc->state == VC_UP)
        return 0;
    vc->state = VC_NONE;
    return vc->callerr ? vc->callerr : E_NOSERVER;
}

/** @brief A request's message has gone, or cannot. */
static void sent(struct xncb *x)
{
    struct req *q = (struct req *)x->ctx;
    if (x->n.ret) {
        if (q->vc->gen == q->gen)
            nb_drop(q->vc, nrc_error(x->n.ret));
        q->replied = 1;
        if (!q->err)
            q->err = nrc_error(x->n.ret);
    }
    if (q->noreply)
        q->replied = 1;
    q->sent = 1;
    rq_over(q);
}

/** @brief Sends n bytes at buf on q's session. */
void nb_send(struct req *q, vu8 *buf, vu32 n)
{
    struct vc *vc = q->vc;
    zero(&q->n.n, sizeof q->n.n);
    q->n.fn = sent;
    q->n.ctx = q;
    q->sent = 0;
    q->gen = vc->gen;
    if (vc->state != VC_UP) {
        q->sent = q->replied = 1;
        q->err = E_DEVGONE;
        rq_over(q);
        return;
    }
    if (vc->ipx) {
        nw_send(q);
        return;
    }
    q->n.n.cmd = 0x94;
    q->n.n.lana = vc->lana;
    q->n.n.lsn = vc->lsn;
    q->n.n.num = lanas[vc->lana].num[0];
    q->n.n.buf = (vu32)buf;
    q->n.n.len = (vu16)n;
    submit(&q->n);
}

/** @brief Windows ends: the sessions, then the names. */
void nb_stop(void)
{
    struct vc *vc;
    vu32 i, t = ticks(), left;
    for (vc = vcs; vc; vc = vc->next)
        nb_drop(vc, E_DEVGONE);
    for (i = 0; i < NLANA; i++)
        for (left = 0; left < NAMES; left++)
            nb_drop_name(i, left);
    do {                                /* (what is under way has its NCB in our memory) */
        ifs_yield();
        left = pending + dropping;
        for (vc = vcs; vc; vc = vc->next)
            left += vc->rxbusy + vc->hangbusy + vc->calls;
    } while (left && ticks() - t < 3000);
    dbg("VR stopped "); dbgx(left); dbg("\r\n");
}
