/**
 * @file browser.c
 * @brief VSERVER.386: the browser, which keeps the workgroup's list of
 * servers (ARCHITECTURE.md 12.28).
 *
 * VREDIR does the announcing and has the names: this computer's
 * announcement goes out with the kinds given to its service 2, it adds
 * WORKGROUP<1Dh> and __MSBROWSE__ for a master (service 6), and hands every
 * message to \\MAILSLOT\\BROWSE on (service 5). What is decided here: which
 * computer is the master (elections), the master's lists of servers and
 * workgroups, which others keep a copy (backups), being such a one, and
 * NetServerEnum2 out of the lists. Each network (LANA) has all this for
 * itself.
 *
 * The messages and what they mean are the published browser protocol's; when
 * they are sent, and the order of things, as Windows for Workgroups 3.11's
 * server was seen to do on a network of its own (tests/smb/lan.py).
 *
 * VREDIR's calls only put what they bring in a queue; the server's loop
 * works it off (browser_work).
 */
#include "srv.h"

vu32 __cdecl vredir_versions(vu32 server, vu32 browser);
vu32 __cdecl vredir_type(vu32 clear, vu32 set, vu32 lana);
vu32 __cdecl vredir_changed(vu32 lana);
vu32 __cdecl vredir_announce(vu32 lana, vu32 ms);
vu32 __cdecl vredir_hooks(vu32 state, vu32 packet, vu32 list);
vu32 __cdecl vredir_master(vu32 lana, vu32 what);

/* kinds of servers (the announcements' bits) */
#define T_SERVER    0x00000002
#define T_WFW       0x00002001          /* a workstation, Windows for Workgroups */
#define T_POTENTIAL 0x00010000
#define T_BACKUP    0x00020000
#define T_MASTER    0x00040000
#define T_DOMAIN    0x80000000

/* the messages (their first byte) */
#define M_HOST      1
#define M_REQUEST   2
#define M_ELECTION  8
#define M_GETLIST   9
#define M_LIST      10
#define M_BACKUP    11
#define M_GROUP     12
#define M_RESET     14
#define M_LOCAL     15
#define M_STATE     0xF0                /* (ours: VREDIR's state call) */

#define NNODE   512                     /* servers and workgroups known */
#define NPKT    32
#define PKTMAX  160
#define NDGRAM  8

/** @brief A server or a workgroup of a list. */
struct node {
    vu8 used;                           /* 1 a server, 2 a workgroup */
    vu8 lana, major, minor;
    vu8 asked, bad;                     /* told to become a backup; checks it failed */
    char name[16];
    vu32 type, expires;                 /* expires: seconds since 1970 */
    char comment[44];
};

/** @brief The browser on one network. */
static struct bnet {
    vu8 up, potential, backup, master, electing, tries, finds;
    vu32 started, find, elect, hold, upkeep;    /* times (ticks): when it came up, the next of each */
    vu32 uptime;                        /* as this election's messages have it */
    char boss[17];                      /* the master, "" none known */
    vu8 copied;                         /* a backup that has its lists */
    vu32 fetch, errors;                 /* a backup's lists: when again, how often it went wrong */
} nets[NNET] = { 1 };

static struct pkt {
    vu32 lana, n;
    char from[16], to[16];
    vu8 d[PKTMAX];
} pkts[NPKT] = { 1 };
static vu32 pin = 0, pout = 0;

static struct dgram {
    struct ncb n;
    vu32 done, busy;
    vu8 d[86 + PKTMAX];
} dgrams[NDGRAM] = { 1 };

/**
 * @brief The one question under way to another server, over a session of
 * its own: its lists (a backup asks the master) or only how long they are
 * (the master sees whether a backup works).
 */
static struct {
    struct ncb n;
    vu32 done;
    vu32 step;                          /* 0 none; what is awaited (ASK_*) */
    vu32 lana, begun;
    int what;                           /* 1 servers, 2 workgroups, 3 the count */
    char who[17];
    vu8 lsn, ok;
    vu16 tid;
    vu32 np, gotp;                      /* the request's parameters, the answer's that came */
    vu32 rlen, dlen, total;             /* the answer's data: come, to come; the list's entries */
    vu32 n_, conv;
} ask = { 0 };
#define ASK_CALL    1
#define ASK_SENT    2                   /* (and 3 to 6: which request was sent) */
#define ASK_REPLY   3
#define ASK_HANGUP  4
static vu32 asked = 0;                  /* the request: 0 negotiate, 1 session, 2 tree, 3 list */
static vu8 *abuf = 0, *adata = 0;
#define ABUF    0x1100
#define ADATA   0x6000                  /* the longest list: 24 KB */

static struct node *nodes = 0;
static vu32 before = 0;                 /* who had VREDIR's packets before us */
static vu32 maintain = 0;               /* 0 no, 1 when needed, 2 yes ([network] MaintainServerList) */
static vu32 seed = 0;

/** @brief A number from 0 to n - 1. */
static vu32 chance(vu32 n)
{
    seed = seed * 0x41C64E6D + 0x3039 + ticks();
    return (seed >> 16) % n;
}

/* ---- sending ---- */

/** @brief A message to a mailslot of a NetBIOS name. @param kind the name's
 * last byte */
static void say(vu32 l, const char *name, vu32 kind, const vu8 *data, vu32 n)
{
    struct dgram *g = 0;
    int i;
    vu8 *p;
    static vu8 ipx[86 + PKTMAX] = { 1 };
    for (i = 0; i < NDGRAM; i++)
        if (!dgrams[i].busy || dgrams[i].done) {
            g = &dgrams[i];
            break;
        }
    if (!g || n > PKTMAX)
        return;                         /* (a datagram may get lost) */
    zero(g, sizeof *g);
    p = l == NIPX ? ipx : g->d;
    if (l == NIPX)
        zero(p, 86);
    copy(p, "\xFFSMB\x25", 5);
    p[32] = 17;
    w16(p + 35, n);                     /* TRANSACTION: data only, one part */
    w16(p + 55, n);
    w16(p + 57, 86);
    p[59] = 3;
    w16(p + 61, 1);                     /* write to a mailslot, priority, class 2 */
    w16(p + 65, 2);
    w16(p + 67, 17 + n);
    copy(p + 69, "\\MAILSLOT\\BROWSE", 17);
    copy(p + 86, data, n);
    if (l == NIPX) {
        nw_say(name, kind, p, 86 + n);
        return;
    }
    g->n.cmd = 0xA0;
    g->n.num = (vu8)lana_name(l);
    g->n.lana = (vu8)l;
    g->n.buf = (vu32)p;
    g->n.len = (vu16)(86 + n);
    for (i = 0; i < 15; i++)
        g->n.call[i] = *name ? *name++ : ' ';
    g->n.call[15] = (char)kind;
    g->busy = 1;
    ncb_submit(&g->n, &g->done);
}

/** @brief Asks for announcements: a master's when sent to <1Dh>. */
static void request(vu32 l, vu32 kind)
{
    static vu8 d[20] = { 1 };
    d[0] = M_REQUEST;
    d[1] = 0;
    copys((char *)d + 2, own_name(), 16);
    say(l, workgroup, kind, d, 3 + len((char *)d + 2));
}

static vu32 count(vu32 l, int kind, vu32 type);

static vu32 criteria(const struct bnet *b)
{
    return 0x01030B00 | (b->master ? 2 : b->backup ? 1 : 0) | (maintain == 2 && !b->copied && count(b - nets, 1, 0) ? 4 : 0);
}

/** @brief An election's message; nothing: criteria 0, which any computer
 * beats. */
static void vote(vu32 l, int nothing)
{
    struct bnet *b = &nets[l];
    static vu8 d[34] = { 1 };
    zero(d, sizeof d);
    d[0] = M_ELECTION;
    d[1] = 1;
    if (!nothing) {
        w32(d + 2, criteria(b));
        w32(d + 6, b->uptime);
    }
    copys((char *)d + 14, own_name(), 16);
    say(l, workgroup, 0x1E, d, 15 + len((char *)d + 14));
}

/* ---- the lists ---- */

static struct node *find_node(vu32 l, int kind, const char *name)
{
    int i;
    for (i = 0; i < NNODE; i++)
        if (nodes[i].used == kind && nodes[i].lana == l && same(nodes[i].name, name))
            return &nodes[i];
    return 0;
}

/** @brief An announcement's server or workgroup put in the list. @param ttl
 * seconds it stays without another */
static struct node *put_node(vu32 l, int kind, const char *name, vu32 major, vu32 minor, vu32 type,
                             const char *text, vu32 ttl)
{
    struct node *n = find_node(l, kind, name);
    int i, fresh = !n;
    if (!name[0])
        return 0;
    if (!n) {
        for (i = 0; i < NNODE && nodes[i].used; i++) ;
        if (i == NNODE)
            return 0;
        n = &nodes[i];
        zero(n, sizeof *n);
        n->used = (vu8)kind;
        n->lana = (vu8)l;
        copys(n->name, name, 16);
    }
    n->major = (vu8)major;
    n->minor = (vu8)minor;
    n->type = type;
    copys(n->comment, text, 44);
    n->expires = now() + ttl;
    if (fresh && nets[l].master)
        vredir_changed(l);
    return n;
}

/** @brief A network's list forgotten. */
static void forget(vu32 l)
{
    int i;
    for (i = 0; i < NNODE; i++)
        if (nodes[i].lana == l)
            nodes[i].used = 0;
}

static vu32 count(vu32 l, int kind, vu32 type)
{
    vu32 n = 0;
    int i;
    for (i = 0; i < NNODE; i++)
        n += nodes[i].used == kind && nodes[i].lana == l && (!type || (nodes[i].type & type));
    return n;
}

/* ---- what this computer is ---- */

static void become_backup(vu32 l)
{
    struct bnet *b = &nets[l];
    if (b->backup || b->master)
        return;
    b->backup = 1;                      /* (announced once it has the lists) */
    b->copied = 0;
    b->fetch = ticks();
    b->errors = 0;
}

static void no_backup(vu32 l)
{
    if (nets[l].backup) {
        nets[l].backup = nets[l].copied = 0;
        vredir_type(T_BACKUP, 0, l);
        forget(l);
    }
}

/** @brief The election is won: VREDIR gets the master's names; its state
 * call says when it has them. */
static void become_master(vu32 l)
{
    struct bnet *b = &nets[l];
    dbg("SRV browser: master\r\n");
    b->electing = 0;
    b->master = 1;
    b->upkeep = ticks() + 90000;
    b->backup = b->copied = 0;          /* (its copy is what is known; still announced as one) */
    copys(b->boss, own_name(), 17);
    vredir_type(T_MASTER, T_MASTER, l);
    vredir_master(l, 1);
}

/** @brief Not master any more. @param tell VREDIR has to give the names up */
static void resign(vu32 l, int tell)
{
    struct bnet *b = &nets[l];
    if (!b->master)
        return;
    dbg("SRV browser: resigned\r\n");
    b->master = 0;
    b->boss[0] = 0;
    b->find = ticks() + 14000;
    b->finds = 0;
    if (tell)
        vredir_master(l, 0);
    vredir_type(T_MASTER | T_BACKUP, 0, l);
    vredir_announce(l, 1000);
    forget(l);
    if (maintain == 2)
        become_backup(l);
}

/** @brief The master's housekeeping, every 90 seconds: servers not heard of
 * for three times their period go, and a backup is made for every 32
 * computers from the fourth on. */
static int ask_begin(vu32 l, const char *who, int what);

static void upkeep(vu32 l)
{
    vu32 t = now(), n;
    static vu32 probe = 0;
    static vu8 d[17] = { 1 };
    int i;
    for (i = 0; i < NNODE; i++)
        if (nodes[i].used && nodes[i].lana == l && (int)(t - nodes[i].expires) > 0)
            nodes[i].used = 0;
    n = count(l, 1, 0);
    for (i = 0; i < NNODE; i++, probe++) {      /* one backup after the other: does it work? */
        struct node *x = &nodes[probe % NNODE];
        if (x->used == 1 && x->lana == l && (x->type & T_BACKUP) && !same(x->name, own_name())) {
            ask_begin(l, x->name, 3);
            probe++;
            break;
        }
    }
    if (n < 4 || (n >> 5) + 1 <= count(l, 1, T_BACKUP))
        return;
    for (i = 0; i < NNODE; i++) {
        struct node *x = &nodes[i];
        if (x->used != 1 || x->lana != l || x->asked || (x->type & (T_POTENTIAL | T_BACKUP | T_MASTER)) != T_POTENTIAL)
            continue;
        x->asked = 1;
        d[0] = M_BACKUP;
        copys((char *)d + 1, x->name, 16);
        say(l, workgroup, 0x1E, d, 2 + len(x->name));
        return;
    }
}

/* ---- asking another server ---- */

/** @brief Sends request number asked. */
static void ask_send(void)
{
    static const vu8 cmds[4] = { 0x72, 0x73, 0x70, 0x25 };
    vu8 *p = abuf, *q;
    vu32 n;
    zero(p, 256);
    copy(p, "\xFFSMB", 4);
    p[4] = cmds[asked];
    w16(p + 24, ask.tid);
    w16(p + 26, 0x5342);
    w16(p + 30, asked + 1);
    if (asked == 0) {
        q = p + 35;
        copy(q, "\2PC NETWORK PROGRAM 1.0\0\2LANMAN1.0", 35);
        n = 35;
        w16(p + 33, n);
        n += 35;
    } else if (asked == 1) {            /* SESSION SETUP: no password, our name */
        p[32] = 10;
        p[33] = 0xFF;
        w16(p + 37, ask.lana == NIPX ? IPXBUF : ABUF - 256);
        w16(p + 39, 1);
        q = p + 55;
        copys((char *)q, own_name(), 17);
        n = len((char *)q) + 1;
        w16(p + 53, n);
        n += 55;
    } else if (asked == 2) {            /* TREE CONNECT \\WHO\IPC$ */
        q = p + 35;
        *q++ = 4;
        copys((char *)q, "\\\\", 3);
        copys((char *)q + 2, ask.who, 16);
        q += len((char *)q);
        copys((char *)q, "\\IPC$", 6);
        q += 6;
        *q++ = 4;
        *q++ = 0;
        *q++ = 4;
        copys((char *)q, "IPC", 4);
        q += 4;
        n = q - p;
        w16(p + 33, n - 35);
    } else {                            /* NetServerEnum2 */
        vu32 at, np;
        p[32] = 14;
        q = p + 63;
        copy(q, "\\PIPE\\LANMAN", 13);
        q += 13;
        at = q - p;
        w16(q, 104);
        copy(q + 2, "WrLehDz\0B16BBDz", 16);
        q += 18;
        w16(q, 1);
        w16(q + 2, ask.what == 3 ? 0 : ADATA);
        w32(q + 4, ask.what == 2 ? T_DOMAIN : 0xFFFFFFFF);
        copys((char *)q + 8, workgroup, 16);
        q += 8 + len(workgroup) + 1;
        np = q - p - at;
        ask.np = np;
        ask.gotp = 0;
        w16(p + 33, np);
        w16(p + 37, 8);
        w16(p + 39, ask.what == 3 ? 0 : ADATA);
        w16(p + 51, np);
        w16(p + 53, at);
        n = q - p;
        w16(p + 61, n - 63);
        ask.rlen = 0;
        ask.dlen = 0xFFFFFFFF;
    }
    zero(&ask.n, sizeof ask.n);
    if (ask.lana == NIPX) {             /* (sent until the reply is there) */
        nw_ask_send(p, n, ABUF);
        ask.step = ASK_REPLY;
        return;
    }
    ask.n.cmd = 0x94;
    ask.n.lsn = ask.lsn;
    ask.n.lana = (vu8)ask.lana;
    ask.n.num = (vu8)lana_name(ask.lana);
    ask.n.buf = (vu32)p;
    ask.n.len = (vu16)n;
    ask.step = ASK_SENT;
    ncb_submit(&ask.n, &ask.done);
}

static void ask_receive(void)
{
    zero(&ask.n, sizeof ask.n);
    if (ask.lana == NIPX) {             /* (each part is asked for, with how much has come) */
        vu8 *p = abuf;
        zero(p, 52);
        copy(p, "\xFFSMB\x26", 5);
        w16(p + 24, ask.tid);
        w16(p + 26, 0x5342);
        w16(p + 30, asked + 1);
        p[32] = 8;
        w16(p + 33, ask.np);
        w16(p + 41, ask.gotp);
        w16(p + 47, ask.rlen);
        nw_ask_send(p, 51, ABUF);
        ask.step = ASK_REPLY;
        return;
    }
    ask.n.cmd = 0x95;
    ask.n.lsn = ask.lsn;
    ask.n.lana = (vu8)ask.lana;
    ask.n.num = (vu8)lana_name(ask.lana);
    ask.n.buf = (vu32)abuf;
    ask.n.len = ABUF;
    ask.step = ASK_REPLY;
    ncb_submit(&ask.n, &ask.done);
}

static void ask_hangup(void)
{
    zero(&ask.n, sizeof ask.n);
    if (ask.lana == NIPX) {             /* (nothing to end) */
        nw_ask_end();
        ask.step = ASK_HANGUP;
        ask.done = 1;
        wake();
        return;
    }
    ask.n.cmd = 0x92;
    ask.n.lsn = ask.lsn;
    ask.n.lana = (vu8)ask.lana;
    ask.step = ASK_HANGUP;
    ncb_submit(&ask.n, &ask.done);
}

/** @brief Begins a question; nothing when one is under way. */
static int ask_begin(vu32 l, const char *who, int what)
{
    int i, k;
    if (ask.step)
        return 0;
    if (!abuf && !(abuf = (vu8 *)_HeapAllocate(ABUF, 0)))
        return 0;
    if (!adata && !(adata = (vu8 *)_HeapAllocate(ADATA, 0)))
        return 0;
    zero(&ask, sizeof ask);
    ask.lana = l;
    ask.what = what;
    ask.begun = ticks();
    copys(ask.who, who, 17);
    asked = 0;
    ask.n.cmd = 0x90;                   /* CALL WHO<20h> */
    ask.n.lana = (vu8)l;
    ask.n.num = (vu8)lana_name(l);
    for (i = 0, k = 0; i < 15; i++)
        ask.n.call[i] = who[k] ? who[k++] : ' ';
    ask.n.call[15] = 0x20;
    copy(ask.n.name, computer, 15);
    ask.n.name[15] = 0x20;
    ask.n.rto = ask.n.sto = 20;         /* ten seconds */
    ask.step = ASK_CALL;
    if (l == NIPX)
        nw_ask(ask.n.call, &ask.n, &ask.done);
    else
        ncb_submit(&ask.n, &ask.done);
    return 1;
}

/** @brief A list has come: it is the backup's from here. */
static void ask_store(void)
{
    vu32 i, z;
    int k;
    if (ask.what == 1)                  /* the old one goes with the new one's first half */
        forget(ask.lana);
    for (i = 0; i < ask.n_ && 26 * (i + 1) <= ask.rlen; i++) {
        vu8 *r = adata + 26 * i;
        static char name[17] = { 1 };
        copys(name, (char *)r, 16);
        z = r16(r + 22) - ask.conv & 0xFFFF;
        for (k = z; k < (int)ask.rlen && adata[k]; k++) ;
        put_node(ask.lana, ask.what, name, r[16], r[17], r32(r + 18),
                 z && k < (int)ask.rlen ? (char *)adata + z : "", 2700);
    }
}

/** @brief The answer to the list request, a part of it. @return 1 all there,
 * 0 more to come, -1 none */
static int ask_part(void)
{
    vu8 *p = abuf;
    vu32 np = r16(p + 39), op = r16(p + 41), nd = r16(p + 45), od = r16(p + 47), dd = r16(p + 49), k = ask.n.len;
    if (p[32] < 10 || op + np > k || od + nd > k || dd + nd > ADATA)
        return -1;
    if (np >= 8 && !r16(p + 43)) {
        vu32 status = r16(p + op);
        ask.conv = r16(p + op + 2);
        ask.n_ = r16(p + op + 4);
        ask.total = r16(p + op + 6);
        if (status && status != 234)
            return -1;
    }
    ask.dlen = r16(p + 35);
    ask.gotp += np;
    copy(adata + dd, p + od, nd);
    ask.rlen += nd;
    return ask.rlen >= ask.dlen;
}

/** @brief The question is over. */
static void ask_end(void)
{
    struct bnet *b = &nets[ask.lana];
    vu32 l = ask.lana;
    ask.step = 0;
    dbg("SRV browser asked "); dbg(ask.who); dbg(" "); dbgx(ask.ok); dbgx(ask.total); dbg("\r\n");
    if (ask.what == 3) {
        struct node *n = find_node(l, 1, ask.who);
        if (n && b->master) {
            if (ask.ok)
                n->bad = 0;
            else if (n->bad < 2)
                n->bad++;               /* (twice: no client is sent to it) */
        }
        return;
    }
    if (!b->backup)
        return;
    if (ask.ok) {
        if (!b->copied) {
            dbg("SRV browser: backup\r\n");
            b->copied = 1;
            vredir_type(T_BACKUP, T_BACKUP, l);
            vredir_announce(l, 1000);
            b->fetch = ticks() + 45000; /* (others are still coming) */
        } else
            b->fetch = ticks() + 720000;
        if (b->errors)
            b->errors--;
    } else {
        b->errors += 2;
        b->fetch = ticks() + (b->errors > 6 ? 1800000 : 30000);
        if (b->errors > 6)
            b->errors = 0;
        if (!ask.lsn && !b->electing) { /* not there at all: somebody has to be */
            b->boss[0] = 0;
            b->finds = 4;
            b->find = ticks();
        }
    }
}

/** @brief The question's next step. */
static void ask_work(void)
{
    int k;
    if (!ask.step)
        return;
    if (!ask.done) {
        if (ask.step != ASK_HANGUP && ticks() - ask.begun > 40000 && ask.step != ASK_CALL)
            ask_hangup();               /* (what is under way ends with it) */
        return;
    }
    ask.done = 0;
    if (ask.n.ret && ask.step != ASK_HANGUP) {
        if (ask.step == ASK_CALL)
            ask_end();
        else
            ask_hangup();
        return;
    }
    switch (ask.step) {
    case ASK_CALL:
        ask.lsn = ask.lana == NIPX ? 1 : ask.n.lsn;
        ask_send();
        return;
    case ASK_SENT:
        ask_receive();
        return;
    case ASK_HANGUP:
        ask_end();
        return;
    case ASK_REPLY:
        if (ask.n.len < 35 || r32(abuf) != 0x424D53FF || abuf[5]) {
            ask_hangup();
            return;
        }
        if (asked == 0 && r16(abuf + 33) == 0)
            asked = 1;                  /* the core protocol only: no session set up */
        if (asked == 2)
            ask.tid = (vu16)(abuf[32] >= 2 ? r16(abuf + 35) : r16(abuf + 24));
        if (asked < 3) {
            asked++;
            ask_send();
            return;
        }
        k = ask_part();
        if (!k) {
            ask_receive();
            return;
        }
        if (k > 0) {
            if (ask.what < 3)
                ask_store();
            if (ask.what == 1) {        /* then the workgroups */
                ask.what = 2;
                ask_send();
                return;
            }
            ask.ok = 1;
        }
        ask_hangup();
        return;
    }
}

/** @brief An NCB of ours has ended (any context). */
int browser_post(struct ncb *n)
{
    int i;
    if (n == &ask.n) {
        ask.done = 1;
        wake();
        return 1;
    }
    for (i = 0; i < NDGRAM; i++)
        if (n == &dgrams[i].n) {
            dgrams[i].done = 1;
            return 1;
        }
    return 0;
}

/* ---- messages ---- */

/** @brief Somebody's vote: silent when it is better than ours. */
static void election(vu32 l, const struct pkt *p)
{
    struct bnet *b = &nets[l];
    vu32 c = r32(p->d + 2), up_ = r32(p->d + 6), mine = criteria(b), now_ = b->electing ? b->uptime : ticks();
    const char *name = (const char *)p->d + 14;
    const char *me = own_name();
    int i, win;
    if (same(name, me) || !b->potential)
        return;
    if (p->d[1] != 1)
        win = 1 > p->d[1];
    else if (c != mine)
        win = mine > c;
    else if (up_ != now_)
        win = now_ > up_;
    else {
        for (i = 0; me[i] && me[i] == name[i]; i++) ;
        win = me[i] < name[i];
    }
    if (win) {
        if (b->electing || (int)(ticks() - b->hold) < 0)
            return;
        b->electing = 1;
        b->tries = 0;
        b->uptime = ticks();
        b->elect = ticks() + (b->master ? 100 : b->backup ? 200 + chance(400) : 800 + chance(2200));
        return;
    }
    b->electing = 0;
    b->hold = ticks() + 14000;
    if (b->master)
        resign(l, 1);
    b->boss[0] = 0;
    b->finds = 0;
    b->find = ticks() + 14000;          /* (it will tell who it is) */
}

/** @brief Who keeps lists here, for a client: the master and the backups. */
static void tell_backups(vu32 l, const struct pkt *p)
{
    static vu8 d[PKTMAX] = { 1 };
    static char to[17] = { 1 };
    vu32 n = 6, k = 0, want = p->d[1];
    int i;
    zero(d, sizeof d);
    d[0] = M_LIST;
    copy(d + 2, p->d + 2, 4);           /* its token */
    for (i = 0; i < NNODE && k + 1 < want; i++)
        if (nodes[i].used == 1 && nodes[i].lana == l && (nodes[i].type & T_BACKUP) && !nodes[i].bad
                && !same(nodes[i].name, own_name()) && n + 34 < PKTMAX) {
            copys((char *)d + n, nodes[i].name, 16);
            n += len(nodes[i].name) + 1;
            k++;
        }
    copys((char *)d + n, own_name(), 16);
    n += len(own_name()) + 1;
    d[1] = (vu8)(k + 1);
    copys(to, p->from, 16);
    say(l, to, 0, d, n);
}

/** @brief One message or state call. */
static void message(struct pkt *p)
{
    vu32 l = p->lana, op = p->d[0];
    struct bnet *b;
    static char name[17] = { 1 };
    if (l >= NNET || !nets[l].up || !p->n)
        return;
    b = &nets[l];
    if (op >= M_STATE) {
        dbg("SRV browser state "); dbgx(op); dbgx(l); dbg("\r\n");
        if (op == M_STATE + 1 && b->master) {   /* it has the names: who is there? */
            request(l, 0x1E);
            put_node(l, 2, workgroup, 0, 0, T_DOMAIN, own_name(), 0x3FFFFFFF);
        }
        else if (op == M_STATE + 2)
            resign(l, 0);
        return;
    }
    p->d[p->n < PKTMAX ? p->n : PKTMAX - 1] = 0;
    switch (op) {
    case M_HOST: case M_LOCAL: case M_GROUP:
        if (p->n < 32)
            return;
        copys(name, (char *)p->d + 6, 16);
        if (op == M_LOCAL && !r32(p->d + 24)) {     /* the master goes */
            if (same(b->boss, name) && !b->master)
                b->boss[0] = 0, b->finds = 0, b->find = ticks() + 0x40000000;
            return;                     /* (3.11 waits until a client wants one) */
        }
        if (op == M_LOCAL && !same(name, own_name())) {
            copys(b->boss, name, 17);
            b->electing = 0;
            if (b->master) {            /* two of them: one too many */
                vote(l, 1);
                return;
            }
        }
        if (!b->master)
            return;
        if (op == M_GROUP)
            put_node(l, 2, name, p->d[22], p->d[23], T_DOMAIN, (char *)p->d + 32, 3 * (r32(p->d + 2) / 1000));
        else if (!r32(p->d + 24) || !r32(p->d + 2)) {   /* it goes */
            struct node *n = find_node(l, 1, name);
            if (n)
                n->used = 0;
        } else
            put_node(l, 1, name, p->d[22], p->d[23], r32(p->d + 24), (char *)p->d + 32,
                     3 * (r32(p->d + 2) / 1000));
        return;
    case M_ELECTION:
        if (p->n >= 15)
            election(l, p);
        return;
    case M_GETLIST:
        if (b->master && p->n >= 6)
            tell_backups(l, p);
        return;
    case M_BACKUP:
        if (b->potential && same((char *)p->d + 1, own_name()))
            become_backup(l);
        return;
    case M_RESET:
        if (p->n >= 2 && (p->d[1] & 1))
            resign(l, 1);
        if (p->n >= 2 && (p->d[1] & 2)) {   /* all forgotten, begun again */
            resign(l, 1);
            no_backup(l);
            b->boss[0] = 0;
            b->finds = 0;
            b->find = ticks();
        }
        return;
    }
}

/** @brief What time brings on one network. */
static void timed(vu32 l)
{
    struct bnet *b = &nets[l];
    vu32 t = ticks();
    if (!maintain)
        return;
    if (!b->potential && t - b->started >= 60000) {
        b->potential = 1;               /* (said only while no master is known) */
        if (maintain == 2 || (!b->boss[0] && (int)(t - b->hold) >= 0)) {
            vredir_type(T_POTENTIAL, T_POTENTIAL, l);
            vredir_announce(l, 1000);
        }
        if (maintain == 2)
            become_backup(l);
    }
    if (b->electing) {
        if ((int)(t - b->elect) < 0)
            return;
        if (b->tries < 4) {
            vote(l, 0);
            b->tries++;
            b->elect = t + 1000;
        } else
            become_master(l);
        return;
    }
    if (b->master) {
        if ((int)(t - b->upkeep) >= 0) {
            b->upkeep = t + 90000;
            upkeep(l);
        }
        return;
    }
    if (b->backup && b->boss[0] && (int)(t - b->fetch) >= 0) {
        b->fetch = t + 30000;
        ask_begin(l, b->boss, 1);
    }
    if (!b->boss[0] && (int)(t - b->find) >= 0) {   /* no master known: asked for, */
        if (b->finds < 4) {
            b->finds++;
            b->find = t + 10000;
            request(l, 0x1D);
        } else {                        /* then one is elected */
            b->finds = 0;
            vote(l, 1);
            b->electing = 1;
            b->tries = 0;
            b->uptime = t;
            b->elect = t + 1000;
        }
    }
}

/** @brief Called by the server's loop, a few times a second at least. */
void browser_work(void)
{
    int l;
    while (pout != pin) {
        message(&pkts[pout % NPKT]);
        pout++;
    }
    ask_work();
    for (l = 0; l < NNET; l++)
        if (nets[l].up)
            timed(l);
}

/* ---- NetServerEnum2 ---- */

/**
 * @brief The next entry of a network's list.
 * @param l the network
 * @param type the kinds wanted; T_DOMAIN alone: workgroups
 * @param at where to go on, 0 at first
 * @return the record: name, version, kind, comment; 0 at the end
 */
int browser_next(vu32 l, vu32 type, int *at, const char **name, vu32 *version, vu32 *kind, const char **text)
{
    int want = type == T_DOMAIN ? 2 : 1;
    while (*at < NNODE) {
        struct node *n = &nodes[(*at)++];
        if (n->used != want || n->lana != l || !(n->type & type))
            continue;
        *name = n->name;
        *version = n->major | n->minor << 8;
        *kind = n->type;
        *text = n->comment;
        return 1;
    }
    return 0;
}

/** @brief Does this computer have a network's lists? */
int browser_has(vu32 l) { return l < NNET && nodes && (nets[l].master || nets[l].copied); }

/* ---- VREDIR's calls (any context) ---- */

static void queue(vu32 l, const vu8 *d, vu32 n, const vu8 *names)
{
    struct pkt *p = &pkts[pin % NPKT];
    if (pin - pout >= NPKT)
        return;
    zero(p, sizeof *p);
    p->lana = l & 0xFF;
    p->n = n < PKTMAX ? n : PKTMAX - 1;
    copy(p->d, d, p->n);
    if (names) {
        copy(p->from, names, 16);
        copy(p->to, names + 16, 16);
    }
    pin++;
    wake();
}

/** @brief A network's state: 0 at the start, 1 the master's names are ours,
 * 2 they are not (any more). */
static vu32 __cdecl on_state(vu32 l, vu32 what)
{
    vu8 op = (vu8)(M_STATE + what);
    if (what)
        queue(l, &op, 1, 0);
    return 0;
}

/** @brief A message to \\MAILSLOT\\BROWSE: its data and length, the LANA, the
 * sender's and the receiver's name (16 bytes each). */
static vu32 __cdecl on_packet(const vu8 *d, vu32 n, vu32 l, const vu8 *names, vu32 a, vu32 b)
{
    queue(l, d, n & 0xFFFF, names);
    return before ? ((vu32 (__cdecl *)(const vu8 *, vu32, vu32, const vu8 *, vu32, vu32))before)(d, n, l, names, a, b)
                  : 0;
}

/**
 * @brief This computer itself wants a list: NetServerEnum2 without a
 * network. @param b the workgroup, kinds, where the number there and the
 * number given go, the buffer's size (word) and address, the level (word)
 * @return 0 or an error; 32h: ask over the network
 */
static vu32 __cdecl on_list(const vu8 *b, vu32 l)
{
    vu32 size = r16(b + 16), level = r16(b + 22), type = r32(b + 4), n = 0, all = 0, at, rec = level ? 26 : 16;
    vu8 *d = (vu8 *)r32(b + 18);
    const char *group = (const char *)r32(b), *name, *text;
    vu32 version, kind;
    int i = 0;
    l &= 0xFF;
    if (!browser_has(l) || level > 1 || (group && group[0] && !same(group, workgroup)))
        return 0x32;
    at = size;                          /* (the comments from the buffer's end down) */
    while (browser_next(l, type, &i, &name, &version, &kind, &text)) {
        vu32 k = level ? len(text) + 1 : 0;
        if (n == all++ && rec * (n + 1) + k <= at) {
            vu8 *r = d + rec * n++;
            zero(r, rec);
            copys((char *)r, name, 16);
            if (level) {
                at -= k;
                copy(d + at, text, k);
                w16(r + 16, version);
                w32(r + 18, kind);
                w32(r + 22, (vu32)d + at);
            }
        }
    }
    w16((vu8 *)r32(b + 8), all);
    w16((vu8 *)r32(b + 12), n);
    return n < all ? 234 : 0;
}

/* ---- start ---- */

void browser_init(vu32 want)
{
    zero(nets, sizeof nets);
    zero(pkts, sizeof pkts);
    zero(dgrams, sizeof dgrams);
    maintain = want;
    if (!(nodes = (struct node *)_HeapAllocate(NNODE * sizeof *nodes, HEAPZERO)))
        maintain = 0;
    if (maintain)
        before = vredir_hooks((vu32)on_state, (vu32)on_packet, (vu32)on_list);
    vredir_versions(0x3301, 0x30B);     /* 1.51, the browser's 3.11 */
}

/** @brief Windows ends: a master gives its names up, all sign off. */
void browser_end(void)
{
    int l;
    for (l = 0; l < NNET; l++)
        if (nets[l].up && nets[l].master)
            resign(l, 1);
}

/** @brief The server's name is on a network: it announces itself. */
void browser_up(vu32 l)
{
    struct bnet *b = &nets[l];
    zero(b, sizeof *b);
    b->up = 1;
    b->started = ticks();
    b->find = b->started + 45000;
    b->hold = b->started;
    vredir_type(T_WFW, T_WFW, l);
    vredir_type(T_SERVER, T_SERVER, l);
    vredir_announce(l, 1000);
}
