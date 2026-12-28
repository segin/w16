/**
 * @file message.c
 * @brief VREDIR.386: messages from one user to another, as NET SEND and
 * WinPopup know them (ARCHITECTURE.md 12.29).
 *
 * A name with 03h at its end stands for the one who is to get it: the
 * computer's and, once logged on, the user's. The sender calls it, sends the
 * text as one request (SMBsends, up to 128 bytes) or in parts, and hangs
 * up. What has come goes to the mailslot MESSNGR of this computer: the
 * sender, the receiver, the text, a NUL after each. A message to all of a
 * workgroup (NAME*, ** for ours) goes to that mailslot of theirs.
 */
#include "vr.h"

#define TEXTMAX 1600
#define MSGBUF  256

/** @brief A session that brings a message; one listens for each name. */
struct taker {
    struct xncb x;
    vu8 lana, which, lsn, op;           /* op: TK_* */
    vu16 id;
    vu32 n;                             /* the text so far */
    char from[17], to[17];
    vu8 b[MSGBUF];
    vu8 text[TEXTMAX + 2];
};
#define TK_LISTEN 0
#define TK_RECEIVE 1
#define TK_REPLY  2
#define TK_HANGUP 3

/** @brief A message being sent. */
struct sender {
    struct xncb x[NLANA];
    vu32 left, lsn, lana, up, err;      /* left: calls that have not ended */
    vu32 done, ipx;                     /* ipx: it goes by nw.c */
    vu8 b[MSGBUF];
};

static vu16 next_id = 1;

/* ---- receiving ---- */

static void taker_step(struct xncb *x);

static void taker_go(struct taker *t, int op)
{
    zero(&t->x.n, sizeof t->x.n);
    t->x.fn = taker_step;
    t->x.ctx = t;
    t->op = (vu8)op;
    t->x.n.lana = t->lana;
    t->x.n.lsn = t->lsn;
    t->x.n.num = nb_num(t->lana, t->which);
    switch (op) {
    case TK_LISTEN:
        t->n = 0;
        t->id = 0;
        t->from[0] = t->to[0] = 0;
        t->x.n.cmd = 0x91;
        t->x.n.call[0] = '*';
        nb_name(t->which, t->x.n.name);
        t->x.n.rto = 60;                /* (30 s: a caller that says nothing) */
        t->x.n.sto = 60;
        break;
    case TK_RECEIVE:
        t->x.n.cmd = 0x95;
        t->x.n.buf = (vu32)t->b;
        t->x.n.len = MSGBUF;
        break;
    case TK_REPLY:
        t->x.n.cmd = 0x94;
        t->x.n.buf = (vu32)t->b;
        t->x.n.len = (vu16)(35 + 2 * t->b[32]);
        break;
    case TK_HANGUP:
        t->x.n.cmd = 0x92;
        break;
    }
    submit(&t->x);
}

/** @brief Listens for messages to one of our names (NAME_USER, NAME_WHO). */
void message_listen(vu32 l, vu32 which)
{
    struct taker *t = alloc(sizeof *t);
    if (!t)
        return;
    t->lana = (vu8)l;
    t->which = (vu8)which;
    taker_go(t, TK_LISTEN);
}

/** @brief A whole message: to the program that shows them. */
static void deliver(struct taker *t)
{
    vu32 a = len(t->from) + 1, b = len(t->to) + 1;
    vu8 *d;
    char from[16];
    if (t->n && !t->text[t->n - 1])     /* (the sender's NUL) */
        t->n--;
    d = alloc(a + b + t->n + 1);
    if (!d)
        return;
    copy(d, t->from, a);
    copy(d + a, t->to, b);
    copy(d + a + b, t->text, t->n);
    nb_name16(from, t->from, 3);
    ifs_write_mailslot("MESSNGR", d, a + b + t->n + 1, t->lana, from, 0);
    mfree(d);
}

/** @brief A name (04h, characters, NUL) from a message. @return what follows, 0: bad */
static vu8 *name4(vu8 *p, vu8 *end, char *d)
{
    vu32 n = 0;
    if (p >= end || *p++ != 4)
        return 0;
    for (; p < end && *p; p++)
        if (n < 16)
            d[n++] = *p;
    d[n] = 0;
    return p < end ? p + 1 : 0;
}

/** @brief Text (01h, length, characters). @return 0: bad, or too long */
static int text(struct taker *t, vu8 *p, vu8 *end)
{
    vu32 n;
    if (!p || p + 3 > end || *p != 1)
        return 0;
    n = r16(p + 1);
    if (p + 3 + n > end || t->n + n > TEXTMAX + 1)
        return 0;
    copy(t->text + t->n, p + 3, n);
    t->n += n;
    return 1;
}

/** @brief A request on a message's session. @return 0: it makes no sense */
static int request(struct taker *t, vu32 n)
{
    vu8 *b = t->b, *p, *end;
    vu32 nw;
    if (n < 35 || r32(b) != 0x424D53FF)
        return 0;
    nw = b[32];
    p = b + 35 + 2 * nw;
    if (35 + 2 * nw > n)
        return 0;
    end = p + r16(p - 2);
    if (end > b + n)
        end = b + n;
    b[32] = 0;
    switch (b[4]) {
    case 0xD0:                          /* one message, whole */
        if (!(p = name4(p, end, t->from)) || !(p = name4(p, end, t->to)) || !text(t, p, end))
            return 0;
        deliver(t);
        t->n = 0;
        break;
    case 0xD5:                          /* a longer one begins: it gets a number */
        if (!(p = name4(p, end, t->from)) || !name4(p, end, t->to))
            return 0;
        t->n = 0;
        t->id = next_id++;
        if (!next_id)
            next_id = 1;
        b[32] = 1;
        w16(b + 33, t->id);
        break;
    case 0xD7:                          /* a part of it */
        if (nw < 1 || !t->id || r16(b + 33) != t->id || !text(t, p, end))
            return 0;
        break;
    case 0xD6:                          /* its end */
        if (nw < 1 || !t->id || r16(b + 33) != t->id)
            return 0;
        deliver(t);
        t->n = 0;
        t->id = 0;
        break;
    default:
        return 0;
    }
    b[9] |= 0x80;
    w16(b + 33 + 2 * b[32], 0);
    return 1;
}

static void taker_step(struct xncb *x)
{
    struct taker *t = (struct taker *)x->ctx;
    vu32 ret = x->n.ret;
    if (!started || !nb_num(t->lana, t->which)) {       /* the name has gone */
        if (t->op == TK_RECEIVE && !ret) {
            taker_go(t, TK_HANGUP);
            return;
        }
        mfree(t);
        return;
    }
    switch (t->op) {
    case TK_LISTEN:
        if (ret) {
            mfree(t);                   /* (no room in the transport: messages are not essential) */
            return;
        }
        t->lsn = x->n.lsn;
        taker_go(t, TK_RECEIVE);
        return;
    case TK_RECEIVE:
        if (!ret && request(t, x->n.len)) {
            taker_go(t, TK_REPLY);
            return;
        }
        taker_go(t, TK_HANGUP);
        return;
    case TK_REPLY:
        taker_go(t, ret ? TK_HANGUP : TK_RECEIVE);
        return;
    }
    taker_go(t, TK_LISTEN);
}

/* ---- over IPX (nw.c) ---- */

/** @brief Messages under way that come over IPX: who sends them, and the
 * last answer, in case it got lost. */
static struct comer {
    vu8 used, addr[12];
    vu16 cid, seq;
    vu32 when, len;
    struct taker *t;
} comers[4] = { 0 };
#define COMER_FOR 40000

/** @brief Is a name (16 bytes) one messages to us are sent to? */
int message_ours(const char *name)
{
    char own[16];
    vu32 w, i;
    for (w = NAME_MESSAGE; w <= NAME_USER; w++) {
        if (!nb_num(NIPX, w))
            continue;
        nb_name(w, own);
        for (i = 0; i < 16 && own[i] == name[i]; i++) ;
        if (i == 16)
            return 1;
    }
    return 0;
}

static void comer_end(struct comer *c)
{
    mfree(c->t);
    c->t = 0;
    c->used = 0;
}

/** @brief A packet of a message. @param d n bytes, the answer goes there
 * @param from its sender's address (12) @return the answer's length, 0 none */
vu32 message_packet(vu8 *d, vu32 n, const vu8 *from)
{
    struct comer *c, *o = 0;
    vu32 i, k, cid = r16(d + 18), seq = r16(d + 20), t = ticks();
    for (i = 0; i < 4; i++) {
        c = &comers[i];
        if (c->used && t - c->when > COMER_FOR)
            comer_end(c);
        if (!c->used) {
            o = c;
            continue;
        }
        for (k = 0; k < 12 && c->addr[k] == from[k]; k++) ;
        if (k == 12 && c->cid == cid)
            break;
    }
    if (i == 4) {
        if (d[32] == 0xF5 || seq != 1 || !o || (d[4] != 0xD0 && d[4] != 0xD5) || !(o->t = alloc(sizeof *o->t)))
            return 0;
        c = o;
        c->used = 1;
        copy(c->addr, from, 12);
        c->t->lana = NIPX;
        c->cid = (vu16)cid;
        c->seq = 0;
    }
    c->when = t;
    if (d[32] == 0xF5) {                /* that was all */
        comer_end(c);
        return 0;
    }
    if (seq == c->seq + 1) {
        if (n > MSGBUF)
            n = MSGBUF;
        copy(c->t->b, d, n);
        if (!request(c->t, n)) {
            comer_end(c);
            return 0;
        }
        c->seq = (vu16)seq;
        c->len = 35 + 2 * c->t->b[32];
    } else if (seq != c->seq)
        return 0;
    copy(d, c->t->b, c->len);
    return c->len;
}

/* ---- sending ---- */

static void sender_done(struct xncb *x)
{
    struct sender *s = (struct sender *)x->ctx;
    s->done = 1;
    ifs_wakeup(s);
}

static void sender_called(struct xncb *x)
{
    struct sender *s = (struct sender *)x->ctx;
    s->left--;
    if (x->n.cmd == 0x92) {             /* (one too many has been hung up) */
        ifs_wakeup(s);
        return;
    }
    if (!x->n.ret && !s->up) {
        s->up = 1;
        s->lsn = x->n.lsn;
        s->lana = x->n.lana;
    } else if (!x->n.ret) {             /* (another LANA was first) */
        s->left++;
        x->n.cmd = 0x92;
        submit(x);
        return;
    } else if (!s->err || s->err == E_NOSERVER)
        s->err = nrc_error(x->n.ret);
    ifs_wakeup(s);
}

/** @brief One operation on the message's session, waited for. @return its NetBIOS error */
static vu32 op(struct sender *s, vu32 cmd, vu32 n)
{
    struct xncb *x = &s->x[s->lana];
    zero(x, sizeof *x);
    x->fn = sender_done;
    x->ctx = s;
    x->n.cmd = (vu8)cmd;
    x->n.lana = (vu8)s->lana;
    x->n.lsn = (vu8)s->lsn;
    x->n.num = nb_num(s->lana, 0);
    x->n.buf = (vu32)s->b;
    x->n.len = (vu16)n;
    s->done = 0;
    submit(x);
    while (!s->done)
        ifs_block(s);
    return x->n.ret;
}

/** @brief A request and its answer. @param w its word, or -1 for none
 * @return DOS's error */
static vu32 ask(struct sender *s, vu32 cmd, int w, const vu8 *d, vu32 n)
{
    vu32 k = 33, got;
    zero(s->b, 35);
    w32(s->b, 0x424D53FF);
    s->b[4] = (vu8)cmd;
    if (w >= 0) {
        s->b[32] = 1;
        w16(s->b + 33, w);
        k = 35;
    }
    w16(s->b + k, n);
    copy(s->b + k + 2, d, n);
    if (s->ipx) {
        got = nw_user_ask(s->b, k + 2 + n, MSGBUF);
        if (!got)
            return E_NETERR;
    } else {
        if (op(s, 0x94, k + 2 + n) || op(s, 0x95, MSGBUF))
            return E_NETERR;
        got = s->x[s->lana].n.len;
    }
    if (got < 35 || r32(s->b) != 0x424D53FF || s->b[4] != cmd)
        return E_BADREPLY;
    return s->b[5] ? E_NETERR : 0;
}

/**
 * @brief NetMessageBufferSend.
 * @param to a user's or computer's name; NAME* a workgroup, ** ours
 * @param d the text @param n its length
 * @return DOS's error
 */
vu32 message_send(const char *to, const vu8 *d, vu32 n)
{
    char name[17], from[21], pw[17], who[16];
    vu8 *b;
    struct sender *s;
    int nw;
    vu32 i, k, e;
    if (n > TEXTMAX)
        return E_PARAM;
    copys(name, to, 17);
    i = len(name);
    if (!i || len(to) > 16 || (i == 1 && *name == '*'))
        return E_PARAM;
    if (n && !d[n - 1])
        n--;
    from[0] = 0;
    if (!net_user(0, from, pw))
        copys(from, set.computer, 17);
    zero(pw, sizeof pw);
    from[16] = 0;
    b = alloc(40 + 2 * (n + 8));
    if (!b)
        return E_NOMEM;
    if (name[i - 1] == '*') {           /* to all of them */
        char dest[16];
        name[i - 1] = 0;
        if (!name[0] || name[0] == '*')
            copys(name, set.workgroup, 17);
        k = len(from) + 1;
        copy(b, from, k);
        copy(b + k, name, len(name) + 1);
        k += len(name) + 1;
        if (n > 128)
            n = 128;
        copy(b + k, d, n);
        b[k + n] = 0;
        nb_name16(dest, name, 0);
        for (i = 0; i < NNET; i++)
            mail_send(i, dest, "\\MAILSLOT\\MESSNGR", b, k + n + 1);
        mfree(b);
        return 0;
    }
    if (same(name, set.computer)) {
        mfree(b);
        return E_ACCESS;
    }
    s = alloc(sizeof *s);
    if (!s) {
        mfree(b);
        return E_NOMEM;
    }
    nb_name16(who, name, 3);
    nw = nw_user_find(who, s);          /* (the first way that gets through is taken) */
    s->left = 1;
    for (i = 0; i < NLANA; i++)
        if (nb_num(i, 0)) {
            struct xncb *x = &s->x[i];
            x->fn = sender_called;
            x->ctx = s;
            x->n.cmd = 0x90;
            x->n.lana = (vu8)i;
            x->n.num = nb_num(i, 0);
            nb_name16(x->n.call, name, 3);
            nb_name(0, x->n.name);
            s->left++;
            submit(x);
        }
    s->left--;
    while (!s->up && (s->left || (nw && !nw_user_state()))) {
        if (nw && nw_user_state() > 0)
            break;
        ifs_block(s);
    }
    if (!s->up && nw && nw_user_state() > 0)
        s->up = s->ipx = 1;             /* (a call that gets through now is hung up) */
    if (nw && !s->ipx)
        nw_user_end();
    if (s->up) {
        vu8 *text = b + 40 + n + 8;     /* (with a NUL, as Microsoft's sends it) */
        copy(text, d, n++);
        d = text;
        b[0] = 4;
        copy(b + 1, from, k = len(from) + 1);
        b[++k] = 4;
        copy(b + k + 1, name, len(name) + 1);
        k += 2 + len(name);
        b[k] = 1;
        w16(b + k + 1, n);
        if (n <= 128) {
            copy(b + k + 3, d, n);
            e = ask(s, 0xD0, -1, b, k + 3 + n);
        } else {
            e = ask(s, 0xD5, -1, b, k);
            if (!e) {
                vu32 id = s->b[32] ? r16(s->b + 33) : 0, at;
                for (at = 0; at < n && !e; at += i) {
                    i = n - at > 128 ? 128 : n - at;
                    b[0] = 1;
                    w16(b + 1, i);
                    copy(b + 3, d + at, i);
                    e = ask(s, 0xD7, id, b, 3 + i);
                }
                if (!e)
                    e = ask(s, 0xD6, id, b, 0);
            }
        }
        if (s->ipx)
            nw_user_end();
        else
            op(s, 0x92, 0);
    } else
        e = s->err ? s->err : E_NOSERVER;
    while (s->left)                     /* (all of them: the memory is theirs) */
        ifs_block(s);
    mfree(s);
    mfree(b);
    return e;
}
