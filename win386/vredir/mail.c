/**
 * @file mail.c
 * @brief VREDIR.386: mailslots, the browser's part, and the services other
 * devices call (ARCHITECTURE.md 12.29).
 *
 * A message to a mailslot is a datagram to a NetBIOS name. Those to ours are
 * received here on every LANA, two at a time for each name, and given to
 * IFSMGR, which has the programs' mailslots; \\MAILSLOT\\BROWSE is ours.
 *
 * The browser is shared with SERVER: this computer's announcements are made
 * here, with the kinds SERVER gives (service 2), at the times below; the
 * master's names are added and given up here (service 6); all that comes to
 * \\MAILSLOT\\BROWSE is handed on (service 5). Who the master of a network is
 * and which computers have the lists is remembered from those messages, for
 * NetServerEnum (net.c).
 */
#include "vr.h"

#define DGSIZE  0x20C                   /* the longest datagram */
#define T_MASTER 0x00040000

/** @brief A datagram on its way out. */
struct outgram {
    struct xncb x;
    vu8 d[DGSIZE];
};
/** @brief A place for one that comes. */
struct ingram {
    struct xncb x;
    vu8 which;
    vu8 d[DGSIZE];
};

/** @brief This computer's announcements on a LANA. */
static struct beacon {
    vu32 kinds;                         /* what it is; 0: nothing is announced */
    vu32 due, pulse;                    /* when the next (ticks), how many went */
    vu8 on, count, master, pending;     /* count: of changes; pending: the master's names being added */
    vu8 failed, r1, r2, r3;
} beacons[NNET] = { 1 };

/** @brief What is known of the browsers of a LANA. */
struct browsers browsers[NNET] = { 1 };

static vu32 windows_version = 0x3301, browser_version = 0x30B;
static vu32 (__cdecl *state_proc)(vu32 lana, vu32 what, vu32 ret) = 0;
static vu32 (__cdecl *packet_proc)(vu8 *d, vu32 n, vu32 lana, vu8 *names) = 0;
static vu32 list_procs = 0;

void mail_start(void)
{
    zero(beacons, sizeof beacons);
    zero(browsers, sizeof browsers);
}

/* ---- out ---- */

static void gone(struct xncb *x) { mfree(x); }

/**
 * @brief A message to a mailslot, on one LANA.
 * @param lana the LANA @param to a NetBIOS name (16 bytes)
 * @param slot the mailslot, with \\MAILSLOT\\ @param d the message @param n its length
 * @param copy_here 1: our own \\MAILSLOT\\BROWSE is to have it, too
 */
void mail_send(vu32 lana, const char *to, const char *slot, const vu8 *d, vu32 n)
{
    struct outgram *g;
    vu32 k = len(slot) + 1;
    vu8 *p;
    if (!nb_num(lana, 0) || 69 + k + n > DGSIZE)
        return;
    g = alloc(sizeof *g);
    if (!g)
        return;
    p = g->d;
    w32(p, 0x424D53FF);
    p[4] = 0x25;
    p[32] = 17;
    w16(p + 35, n);                     /* data only, in one part */
    w16(p + 55, n);
    w16(p + 57, 69 + k);
    p[59] = 3;
    w16(p + 61, 1);                     /* write to a mailslot, priority 1, class 2 */
    w16(p + 63, 1);
    w16(p + 65, 2);
    w16(p + 67, k + n);
    copy(p + 69, slot, k);
    copy(p + 69 + k, d, n);
    if (lana == NIPX) {
        nw_mail(to, p, 69 + k + n);
        mfree(g);
        return;
    }
    g->x.fn = gone;
    g->x.n.cmd = 0xA0;
    g->x.n.num = nb_num(lana, 0);
    g->x.n.lana = (vu8)lana;
    copy(g->x.n.call, to, 16);
    g->x.n.buf = (vu32)p;
    g->x.n.len = (vu16)(69 + k + n);
    submit(&g->x);
}

/* ---- the announcements ---- */

/** @brief One announcement. @param op 1 a computer, 15 a master, 12 its workgroup */
static void browse(vu32 l, vu8 *d, vu32 n, vu8 *names);
static void announce(vu32 l, struct beacon *b, vu32 every, vu32 op)
{
    static vu8 d[32 + 49] = { 1 };
    char to[16];
    vu32 kinds = b->kinds;
    const char *text = set.comment;
    zero(d, sizeof d);
    d[0] = (vu8)op;
    d[1] = b->count;
    w32(d + 2, every);
    if (op == 12) {
        copys((char *)d + 6, set.workgroup, 16);
        kinds = 0x80000000;
        text = set.computer;
        d[1] = 0;
        nb_name(NAME_BROWSE, to);
    } else {
        copys((char *)d + 6, set.computer, 16);
        nb_name(op == 15 ? NAME_ELECT : NAME_MASTER, to);
        w16(d + 22, windows_version);
        w32(d + 28, 0xAA550000 | browser_version);
    }
    w32(d + 24, kinds);
    copys((char *)d + 32, text, 49);
    mail_send(l, to, "\\MAILSLOT\\BROWSE", d, 33 + len(text));
    if (l == NIPX && op == 15) {        /* (NetBIOS brings it to us, too) */
        vu8 names[32];
        nb_name(NAME_COMPUTER, (char *)names);
        copy(names + 16, to, 16);
        browse(l, d, 33 + len(text), names);
    }
}

/** @brief The announcement LAN Manager 1.0 knew, to the computers of the
 * workgroup ([network] LMAnnounce). The time is in milliseconds, its low word. */
static void announce_old(vu32 l, struct beacon *b, vu32 every)
{
    vu8 d[11 + 17 + 49];
    char to[16];
    vu32 n = len(set.computer) + 1;
    w16(d, 1);
    w32(d + 2, b->kinds);
    d[6] = (vu8)windows_version;
    d[7] = (vu8)(windows_version >> 8);
    w16(d + 8, every);
    copy(d + 10, set.computer, n);
    copys((char *)d + 10 + n, set.comment, 49);
    nb_name(NAME_GROUP, to);
    mail_send(l, to, "\\MAILSLOT\\LANMAN", d, 10 + n + len(set.comment) + 1);
}

/** @brief A number from 0 to n - 1. */
static vu32 chance(vu32 n)
{
    static vu32 seed = 1;
    seed = seed * 0x41C64E6D + 0x3039 + ticks();
    return (seed >> 16) % n;
}

/** @brief Twice a second: announcements that are due: one a minute at first,
 * one in five later, a little early or late. A master announces itself and
 * its workgroup in turn, each as often. */
void mail_tick(vu32 t)
{
    vu32 l, k, items, now_;
    ifs_wakeup(browsers);               /* (list.c waits there) */
    for (l = 0; l < NNET; l++) {
        struct beacon *b = &beacons[l];
        if (!b->on || !b->kinds || (int)(t - b->due) < 0 || !nb_num(l, 0))
            continue;
        k = b->pulse < 6 ? 60000 : 300000;
        /* (over IPX only the computer is announced) */
        items = l == NIPX ? 1 : 1 + b->master + (set.lm_announce != 0);
        now_ = b->pulse % items;
        if (!now_)
            announce(l, b, k * items, b->master ? 15 : 1);
        else if (now_ == 1 && b->master)
            announce(l, b, k * items, 12);
        else
            announce_old(l, b, k * items);
        k /= items;
        if (b->master && b->pulse < 2)
            k /= 2;
        b->pulse++;
        b->due = t + k - k / 8 + chance(k / 4);
    }
}

/** @brief Windows ends: others are told that this computer goes (an
 * announcement of no kind, with no time). */
void mail_stop(void)
{
    vu32 l;
    for (l = 0; l < NNET; l++)
        if (beacons[l].on && beacons[l].kinds) {
            beacons[l].kinds = 0;
            announce(l, &beacons[l], 0, 1);
            if (set.lm_announce && l != NIPX)
                announce_old(l, &beacons[l], 0);
            beacons[l].on = 0;
        }
    state_proc = 0;
    packet_proc = 0;
}

/* ---- in ---- */

/** @brief A message to \\MAILSLOT\\BROWSE. @param names the sender's and the
 * receiver's NetBIOS names, 16 bytes each */
static void browse(vu32 l, vu8 *d, vu32 n, vu8 *names)
{
    struct browsers *w = &browsers[l];
    struct beacon *b = &beacons[l];
    vu32 i, k;
    if (!n)
        return;
    switch (d[0]) {
    case 15:                            /* the master of a workgroup says it is there */
        if (n >= 32 && names[31] == 0x1E) {
            d[21] = 0;
            copys(w->master, (char *)d + 6, 17);
        }
        break;
    case 14:
    case 8:                             /* an election: no master for now */
        w->master[0] = 0;
        break;
    case 10:                            /* who has the lists: the answer to list.c's question */
        if (n < 7 || r32(d + 2) != w->token)
            break;
        d[n - 1] = 0;
        for (i = 6, k = 0; i < n && k < NBACKUP && k < d[1]; i += len((char *)d + i) + 1)
            if (d[i])
                copys(w->backup[k++], (char *)d + i, 17);
        w->nbackup = k;
        w->answered = 1;
        ifs_wakeup(browsers);
        break;
    case 2:                             /* all are to announce themselves */
        if (b->on && b->master && names[17] != 2)
            b->due = ticks() + 100;
        return;                         /* (Microsoft's SERVER does not live through one) */
    }
    if (packet_proc)
        packet_proc(d, n, l, names);
}

/** @brief A datagram has come to one of our names. */
void mail_datagram(vu32 l, vu32 which, vu8 *p, vu32 n, const char *from)
{
    vu32 at, cnt, i;
    char *slot = (char *)p + 69;
    vu8 names[32];
    if (n < 80 || r32(p) != 0x424D53FF || p[4] != 0x25 || p[32] != 17 || r16(p + 61) != 1)
        return;
    cnt = r16(p + 55);
    at = r16(p + 57);
    for (i = 69; i < n && p[i]; i++) ;
    if (i == n || at + cnt > n || at <= i || i - 69 < 11)
        return;
    for (i = 0; i < 10; i++)
        if (up(slot[i]) != "\\MAILSLOT\\"[i])
            return;
    copy(names, from, 16);
    nb_name(which, (char *)names + 16);
    if (same(slot + 10, "BROWSE"))
        browse(l, p + at, cnt, names);
    else
        ifs_write_mailslot(slot + 10, p + at, cnt, l, names, 0);
}

static void post(vu32 l, struct ingram *g);

static void came(struct xncb *x)
{
    struct ingram *g = (struct ingram *)x;
    vu32 l = x->n.lana;
    if (x->n.ret && x->n.ret != 6) {    /* (the name has gone) */
        mfree(g);
        return;
    }
    if (!x->n.ret)
        mail_datagram(l, g->which, g->d, x->n.len, x->n.call);
    if (nb_num(l, g->which) && started)
        post(l, g);
    else
        mfree(g);
}

static void post(vu32 l, struct ingram *g)
{
    zero(&g->x.n, sizeof g->x.n);
    g->x.fn = came;
    g->x.n.cmd = 0xA1;
    g->x.n.num = nb_num(l, g->which);
    g->x.n.lana = (vu8)l;
    g->x.n.buf = (vu32)g->d;
    g->x.n.len = DGSIZE;
    submit(&g->x);
}

/** @brief A name of ours is on a LANA: what is sent to it is received. */
void mail_listen(vu32 l, vu32 which)
{
    int i;
    for (i = 0; i < 2; i++) {
        struct ingram *g = alloc(sizeof *g);
        if (!g)
            return;
        g->which = (vu8)which;
        post(l, g);
    }
}

/* ---- IFSMGR's side ---- */

/** @brief Flags 2: a program writes p->pos bytes at p->data to a mailslot of
 * another computer, or of all of a workgroup: \\\\NAME\\MAILSLOT\\...,
 * \\\\*\\MAILSLOT\\... (one of our own hears it at once, and once more from
 * every LANA, as with Microsoft's). */
int __cdecl vr_mailslot(struct ioreq *p)
{
    char name[17], slot[70], to[16], from[16], *s = p->path;
    vu32 l, n, k, sent = 0;
    if (p->flags != 2)                  /* (0, 1: one of this computer's made, removed) */
        return done(p, 0);
    if (!s || s[0] != '\\' || s[1] != '\\')
        return done(p, E_NOPATH);
    for (s += 2, n = 0; *s && *s != '\\'; s++)
        if (n < 16)
            name[n++] = up(*s);
    name[n] = 0;
    k = len(s);
    n = p->pos;
    if (!name[0] || k < 11 || k >= sizeof slot || 70 + k + n > DGSIZE)
        return done(p, k < 11 ? E_NOPATH : E_PARAM);
    copy(slot, s, k + 1);
    if (name[0] == '*' && !name[1])
        copys(name, set.workgroup, 17);
    nb_name16(to, name, 0);
    if (same(name, set.computer) || same(name, set.workgroup)) {
        nb_name(NAME_COMPUTER, from);
        ifs_write_mailslot(slot + 10, p->data, n, 0, from, 0);
    }
    for (l = 0; l < NNET; l++)
        if (nb_num(l, 0)) {
            mail_send(l, to, slot, p->data, n);
            sent = 1;
        }
    if (!sent)
        return done(p, E_NETERR);
    p->path = s + 10;
    p->len = n;
    return done(p, 0);
}

/* ---- the services ---- */

/** @brief Service 1: Windows' version and the browser's, for announcements. */
vu32 __cdecl vr_service1(vu32 windows, vu32 browser)
{
    windows_version = windows & 0xFFFF;
    browser_version = browser & 0xFFFF;
    return 0;
}

/** @brief Service 2: what this computer is (kinds to take away, to add) on a LANA. */
vu32 __cdecl vr_service2(vu32 clear, vu32 on, vu32 lana)
{
    struct beacon *b;
    vu32 k, t = ticks();
    lana &= 0xFF;
    if (lana >= NNET)
        return E_PARAM;
    b = &beacons[lana];
    k = b->kinds & ~clear | on;
    if (k == b->kinds)
        return 0;
    b->kinds = k;
    b->count++;
    if (!b->on) {
        b->on = 1;
        b->due = t + 1000;
    } else if (b->pulse >= 2 && (int)(b->due - t) > 60000)
        b->due = t + 60000;
    return 0;
}

/** @brief Service 3: something announced has changed. */
vu32 __cdecl vr_service3(vu32 lana)
{
    lana &= 0xFF;
    if (lana < NNET && !++beacons[lana].count)
        beacons[lana].count = 1;
    return 0;
}

/** @brief Service 4: announce again in ms milliseconds, and often at first. */
vu32 __cdecl vr_service4(vu32 lana, vu32 ms)
{
    lana &= 0xFF;
    if (lana < NNET) {
        beacons[lana].on = 1;
        beacons[lana].pulse = 0;
        beacons[lana].due = ticks() + ms;
    }
    return 0;
}

/** @brief The name for elections is there: the browser can begin. */
static void election_name(vu32 l, vu32 which, vu32 ret)
{
    (void)which;
    if (state_proc)
        state_proc(l, 0, ret);
}

/** @brief Service 5: the browser's procedures, called when the master's
 * names come and go and for every message. @return the packets' one before */
vu32 __cdecl vr_service5(vu32 state, vu32 packet, vu32 list)
{
    vu32 old = (vu32)packet_proc, l;
    state_proc = (vu32 (__cdecl *)(vu32, vu32, vu32))state;
    packet_proc = (vu32 (__cdecl *)(vu8 *, vu32, vu32, vu8 *))packet;
    list_procs = list;
    for (l = 0; l < NNET; l++)
        if (nb_num(l, NAME_COMPUTER) || (l < NLANA && lana_mask >> l & 1))
            nb_add_name(l, NAME_ELECT, election_name);
    return old;
}

/** @brief A name of the master's has been added, or not. */
static void master_name(vu32 l, vu32 which, vu32 ret)
{
    struct beacon *b = &beacons[l];
    if (ret)
        b->failed = 1;
    if (--b->pending)
        return;
    if (b->failed) {
        nb_drop_name(l, NAME_MASTER);
        nb_drop_name(l, NAME_BROWSE);
    }
    b->master = !b->failed;
    if (b->master) {
        b->pulse = 0;                   /* (at once) */
        b->due = ticks();
    }
    if (state_proc)
        state_proc(l, b->failed ? 2 : 1, ret);
    (void)which;
}

/** @brief Service 6: 1 takes the master browser's names, 0 gives them up, 2
 * asks whether they could be taken. */
vu32 __cdecl vr_service6(vu32 lana, vu32 cmd)
{
    struct beacon *b;
    lana &= 0xFF;
    if (lana >= NNET)
        return cmd ? 1 : 0;
    b = &beacons[lana];
    switch (cmd) {
    case 0:
        if (b->master) {
            b->master = 0;
            nb_drop_name(lana, NAME_MASTER);
            nb_drop_name(lana, NAME_BROWSE);
        }
        return 0;
    case 1:
        if (b->pending || b->master)
            return b->pending != 0;
        b->pending = 2;
        b->failed = 0;
        nb_add_name(lana, NAME_MASTER, master_name);
        nb_add_name(lana, NAME_BROWSE, master_name);
        return 0;
    }
    return !b->pending;
}

/** @brief Service 7: a message sent to another computer. @return DOS's error */
vu32 __cdecl vr_service7(vu32 buf, vu32 n, vu32 target, vu32 fn, vu32 ctx, vu32 lana)
{
    (void)buf;
    (void)n;
    (void)target;
    (void)fn;
    (void)ctx;
    (void)lana;
    return E_ACCESS;
}

/** @brief Service 8: a command for remote debugging. There is none here. @return 1: not taken */
vu32 __cdecl vr_service8(vu32 name, vu32 fn)
{
    (void)name;
    (void)fn;
    return 1;
}
