/**
 * @file name.c
 * @brief VNBT.386: names (nbt.h). Ours: made known, defended, given up.
 * Others': asked for by broadcast, at WINS servers, in LMHOSTS and at DNS, and
 * kept for a while. And an adapter's status, ours and others'.
 */
#include "nbt.h"

#define OP_QUERY    0
#define OP_REGISTER 5
#define OP_RELEASE  6
#define OP_WACK     7
#define OP_REFRESH  8
#define F_ANSWER    0x8000
#define F_AA        0x0400
#define F_RD        0x0100
#define F_RA        0x0080
#define F_BCAST     0x0010
#define Q_NAME      0x20
#define Q_STATUS    0x21

struct known *knowns;
static vu32 nextid;

/** a question under way */
struct query { struct query *next; struct dev *d; char name[16]; vu32 stage, tries, timer, id, where, due, proxy, waited, down; struct asker *askers; };
static struct query *queries;
/** another adapter's status, or a name's place, for a command */
struct stask { struct stask *next; struct dev *d; struct ncb *n; struct asker a; vu32 ip, id, tries, timer; vu8 *buf; vu32 len; char name[16]; };
static struct stask *stasks;

/* ---- names on the wire ---- */

vu32 name_encode(vu8 *to, const char *name)
{
    vu32 i;
    *to++ = 32;
    for (i = 0; i < 16; i++) { *to++ = (vu8)('A' + ((vu8)name[i] >> 4)); *to++ = (vu8)('A' + (name[i] & 15)); }
    copy(to, scope, scopelen);
    to[scopelen] = 0;
    return 34 + scopelen;
}
vu32 name_decode(const vu8 *p, vu32 n, vu32 at, char *name, vu32 *ours)
{
    vu32 i, end = 0, s = 0, good = 1;
    vu8 c;
    if (at < n && (p[at] & 0xC0) == 0xC0) {             /* elsewhere in the packet */
        if (at + 2 > n) return 0;
        end = at + 2;
        at = (p[at] & 0x3F) << 8 | p[at + 1];
    }
    if (at + 34 > n || p[at] != 32) return 0;
    for (i = 0; i < 16; i++) {
        vu8 a = (vu8)(p[at + 1 + 2 * i] - 'A'), b = (vu8)(p[at + 2 + 2 * i] - 'A');
        if (a > 15 || b > 15) return 0;
        name[i] = (char)(a << 4 | b);
    }
    /* the scope: ours, letter for letter but for large and small ones */
    for (at += 33; at < n && p[at]; at += c + 1) {
        c = p[at];
        if (c > 63 || at + c + 1 >= n) return 0;
        for (i = 0; i <= c; i++, s++) {
            vu8 x = p[at + i], y = s < scopelen ? (vu8)scope[s] : 0;
            if (x != y && (x | 32) != (y | 32)) good = 0;
        }
    }
    if (at >= n) return 0;
    if (ours) *ours = good && s == scopelen;
    return end ? end : at + 1;
}
static vu16 nbflags(int group)
{
    /* (a proxy says it is a B node, as Microsoft's) */
    return (vu16)((group ? 0x8000 : 0) | (set_proxy ? 0 : nodetype == 2 ? 0x2000 : nodetype == 4 ? 0x4000 : nodetype == 8 ? 0x6000 : 0));
}
/** @brief A packet with one question, and our address if l is given. */
static void ask_packet(struct dev *d, vu32 flags, vu32 id, const char *name, vu32 type, const struct lname *l, vu32 ttl, vu32 to)
{
    struct pkt *p = pkt_new(12 + 38 + scopelen + 18);
    struct nshdr *h;
    vu8 *q;
    if (!p) return;
    h = (struct nshdr *)PDATA(p);
    h->id = swap16((vu16)id); h->flags = swap16((vu16)flags); h->qd = swap16(1);
    q = (vu8 *)(h + 1);
    q += name_encode(q, name);
    q[0] = 0; q[1] = (vu8)type; q[2] = 0; q[3] = 1; q += 4;
    if (l) {
        h->ar = swap16(1);
        q[0] = 0xC0; q[1] = 12; q[2] = 0; q[3] = Q_NAME; q[4] = 0; q[5] = 1;
        *(vu32 *)(q + 6) = swap32(ttl);
        q[10] = 0; q[11] = 6;
        *(vu16 *)(q + 12) = swap16(nbflags(l->group));
        *(vu32 *)(q + 14) = d->ip;
        q += 18;
    }
    p->n = (vu32)(q - PDATA(p));
    pkt_send(p, d->h137, to, (vu16)(set_nsport ? set_nsport : 137));
}
/** @brief An answer: one record. */
static void answer(struct dev *d, vu32 ip, vu16 port, vu32 id, vu32 flags, const char *name, vu32 type, vu32 ttl, const vu8 *data, vu32 n)
{
    struct pkt *p = pkt_new(12 + 34 + scopelen + 10 + n);
    struct nshdr *h;
    vu8 *q;
    if (!p) return;
    h = (struct nshdr *)PDATA(p);
    h->id = swap16((vu16)id); h->flags = swap16((vu16)flags); h->an = swap16(1);
    q = (vu8 *)(h + 1);
    q += name_encode(q, name);
    q[0] = 0; q[1] = (vu8)type; q[2] = 0; q[3] = 1;
    *(vu32 *)(q + 4) = swap32(ttl);
    *(vu16 *)(q + 8) = swap16((vu16)n);
    copy(q + 10, data, n);
    pkt_send(p, d->h137, ip, swap16(port));
}
static vu32 newid(void) { if (!nextid) nextid = chance() & 0x7FFF; nextid = (nextid + 1) & 0x7FFF; return nextid; }

/* ---- whom to ask or tell ---- */

/** @brief The stages of a node's kind. @param to what is asked then, the
 *         address @param kind the node's: nodetype, or 2 for others
 *         @param down ask the second WINS server though the first is down
 *         @return 0: no more; 1 a WINS server, 2 by broadcast; 3: a
 *         WINS server there is not (now) */
static vu32 stage_of(struct dev *d, vu32 kind, vu32 s, vu32 *to, vu32 down)
{
    static const char *plan[4] = { "b", "12", "b12", "12b" };
    const char *p = plan[kind == 2 ? 1 : kind == 4 ? 2 : kind == 8 ? 3 : 0];
    while (s && *p) p++, s--;
    if (!*p) return 0;
    if (*p == 'b') { *to = d->bcast; return 2; }
    *to = d->wins[*p - '1'];
    return *to && (!d->windown || down && *p == '2') ? 1 : 3;
}
static vu32 stage(struct dev *d, vu32 s, vu32 *to) { return stage_of(d, nodetype, s, to, 0); }

/* ---- our names ---- */

struct lname *name_find(struct dev *d, const char *name)
{
    vu32 i;
    for (i = 0; i < NNAMES; i++) if (d->names[i] && samename(d->names[i]->name, name)) return d->names[i];
    return 0;
}
struct lname *name_num(struct dev *d, vu32 num)
{
    vu32 i;
    if (!num) return 0;
    for (i = 0; i < NNAMES; i++) if (d->names[i] && d->names[i]->num == num) return d->names[i];
    return 0;
}
static void forget(struct dev *d, struct lname *l)
{
    vu32 i;
    for (i = 0; i < NNAMES; i++) if (d->names[i] == l) d->names[i] = 0;
    mfree(l);
}
/** @brief It is ours: a number for it, the next one that is free. */
static void registered(struct dev *d, struct lname *l)
{
    struct ncb *n = l->add;
    l->state = L_OURS; l->timer = 0; l->add = 0;
    /* (no WINS server has it: offered again) */
    l->refresh = l->ttl ? l->ttl / 2 : nodetype != 1 && d->wins[0] && !l->told ? TICKS(set_refresh / 8) : 0;
    while (!l->num) {
        if (!d->nextname || d->nextname > 254) d->nextname = 1;
        if (!name_num(d, d->nextname)) l->num = (vu8)d->nextname;
        d->nextname++;
    }
    if (n) { n->num = l->num; complete(n, NR_OK); }
}
/** @brief Tell the next one, or once more. */
static void tell(struct dev *d, struct lname *l)
{
    vu32 to, k;
    if (!l->tries) {                    /* the next stage */
        for (;;) {
            k = stage(d, l->stage++, &to);
            if (!k) {                   /* nobody objects */
                if (l->silent) d->windown = TICKS(set_down);    /* (nor do the servers answer) */
                registered(d, l);
                return;
            }
            if (k != 3) break;
        }
        l->tries = (vu8)(k == 2 ? set_bcount + 1 : set_scount);
    } else k = stage(d, l->stage - 1u, &to);
    if (k == 3 || !k) { l->tries = 0; l->timer = 1; return; }   /* (the servers were given up meanwhile) */
    l->tries--;
    ask_packet(d, OP_REGISTER << 11 | (k == 2 && !l->tries ? 0 : F_RD) | (k == 2 ? F_BCAST : 0), l->id, l->name, Q_NAME, l, 300000, to);
    l->timer = TICKS(k == 2 ? set_btime : set_stime);
}
static void begin(struct dev *d, struct lname *l)
{
    l->state = L_REGISTERING; l->stage = 0; l->tries = 0; l->ttl = 0; l->refreshing = 0; l->silent = 0; l->told = 0;
    l->id = (vu16)newid();
    if (d->open) tell(d, l); else registered(d, l);     /* (without an address: told later) */
}
void name_all(struct dev *d)
{
    vu32 i;
    for (i = 0; i < NNAMES; i++) if (d->names[i] && d->names[i]->state != L_LEAVING) begin(d, d->names[i]);
}
vu32 name_add(struct dev *d, struct ncb *n, int group)
{
    struct lname *l;
    vu32 i, k = 0;
    if (n->name[0] == '*' || !n->name[0]) return NR_NAME;
    if ((l = name_find(d, n->name)) != 0) return l->state == L_CONFLICT ? NR_CONFLICT : NR_DUPNAME;
    for (i = 0; i < NNAMES; i++) if (d->names[i]) k++;
    if (k >= set_names || !(l = alloc(sizeof *l))) return NR_NAMFUL;
    for (i = 0; d->names[i]; i++) ;
    d->names[i] = l;
    copy(l->name, n->name, 16); l->group = (vu8)group; l->add = n;
    n->num = 0;
    begin(d, l);
    return NR_PENDING;
}
/** @brief A name goes: who waits for something with it is told. */
void name_drop(struct dev *d, struct lname *l, vu32 err, int say)
{
    vu32 i, to, flags = OP_RELEASE << 11;
    end_list(&l->listens, err); end_list(&l->dgs, err); end_list(&l->bcasts, err); end_list(&l->any, err);
    if (l->add) { complete(l->add, err); l->add = 0; }
    if (say && d->open && l->state != L_CONFLICT) {
        /* (Microsoft's says nothing; the servers would keep the name for days) */
        for (i = 0; i < 2; i++) if (nodetype != 1 && d->wins[i] && !d->windown) ask_packet(d, flags, newid(), l->name, Q_NAME, l, 0, d->wins[i]);
        if (nodetype != 2 && stage(d, nodetype == 8 ? 2 : 0, &to) == 2) ask_packet(d, flags | F_BCAST, newid(), l->name, Q_NAME, l, 0, to);
    }
    if (l->del) { complete(l->del, NR_OK); l->del = 0; }
    forget(d, l);
}
vu32 name_delete(struct dev *d, struct ncb *n)
{
    struct lname *l;
    if (n->name[0] == '*' || !(l = name_find(d, n->name))) return NR_NAME;
    if (l->state == L_LEAVING) return NR_ACTSES;
    if (l->state == L_REGISTERING && !l->num) return NR_NAME;
    end_list(&l->listens, NR_DELETED); end_list(&l->dgs, NR_DELETED); end_list(&l->bcasts, NR_DELETED); end_list(&l->any, NR_DELETED);
    if (l->sessions) { l->state = L_LEAVING; complete(n, NR_ACTSES); return NR_PENDING; }
    name_drop(d, l, NR_DELETED, 1);
    complete(n, NR_OK);
    return NR_PENDING;
}
void name_gone(struct dev *d, struct lname *l) { if (l->state == L_LEAVING && !l->sessions) name_drop(d, l, NR_DELETED, 1); }

/** @brief Somebody else has it. */
static void conflict(struct dev *d, struct lname *l)
{
    if (l->add) {                       /* not ours, then */
        struct ncb *n = l->add;
        l->add = 0;
        l->state = L_CONFLICT;
        complete(n, NR_CONFLICT);
        forget(d, l);
    } else { l->state = L_CONFLICT; l->timer = l->refresh = 0; }
}
/** @brief How long a WINS server keeps a name, in ticks. @param s seconds; it
 *         is taken for 5 minutes at least @return 0: for good */
static vu32 keeps(vu32 s) { return s > 4000000 ? 0 : (s < 300 ? 300 : s) * (1000 / TICK); }
/** @brief An answer to what we told. */
static void told(struct dev *d, struct lname *l, vu32 from, vu32 rcode, vu32 ttl)
{
    int wins = from == d->wins[0] || from == d->wins[1];
    if (l->refreshing) {
        l->refreshing = 0;
        if (rcode >= 6) conflict(d, l);
        else { l->timer = 0; if (ttl) l->ttl = keeps(ttl); l->refresh = l->ttl / 2; }
        return;
    }
    if (l->state != L_REGISTERING) return;
    if (rcode >= 6) { conflict(d, l); return; }
    if (rcode) { l->tries = 0; tell(d, l); return; }    /* (it cannot: the next one) */
    if (wins) {
        if (ttl) l->ttl = keeps(ttl);
        if (from == d->wins[1]) { d->wins[1] = d->wins[0]; d->wins[0] = from; }
        stat_regw++; l->told = 1;
    }
    registered(d, l);
}
void name_tick(struct dev *d)
{
    struct lname *l;
    vu32 i, was = d->windown;
    if (was) d->windown--;
    if (!d->open) return;
    for (i = 0; i < NNAMES; i++) {
        if (!(l = d->names[i])) continue;
        if (l->timer && !--l->timer) {
            if (l->refreshing) {
                vu32 w = d->wins[0];
                if (l->tries) { l->tries--; ask_packet(d, set_refreshop << 11, l->id, l->name, Q_NAME, l, 300000, w); l->timer = TICKS(set_stime); }
                else { l->refreshing = 0; l->refresh = TICKS(set_refresh / 8); if (d->wins[1]) { d->wins[0] = d->wins[1]; d->wins[1] = w; } }
            } else if (l->state == L_REGISTERING) {
                vu32 to, k = l->stage ? stage(d, l->stage - 1u, &to) : 0;
                if (!l->tries && k == 2) stat_regb++;
                if (!l->tries && k == 1) l->silent = 1;
                tell(d, l);
            }
        } else if (l->state == L_OURS && l->refresh && !--l->refresh && d->wins[0] && nodetype != 1) {
            l->refreshing = 1; l->tries = (vu8)set_scount; l->id = (vu16)newid(); l->timer = 1;
        }
    }
}

/* ---- others' names ---- */

struct known *known_find(const char *name)
{
    struct known *k;
    for (k = knowns; k && !samename(k->name, name); k = k->next) ;
    return k;
}
struct known *known_new(const char *name, vu32 life)
{
    struct known *k = known_find(name);
    if (!k) {
        if (!(k = alloc(sizeof *k))) return 0;
        copy(k->name, name, 16);
        k->next = knowns; knowns = k;
    } else { k->n = k->group = 0; }
    k->life = life;
    return k;
}
void known_purge(int preset)
{
    struct known *k, **p;
    for (p = &knowns; (k = *p) != 0; ) if (!k->preset || preset) { *p = k->next; mfree(k); } else p = &k->next;
}
/** @brief A question is answered, or nobody knows. */
static void answered(struct query *q, struct known *k)
{
    struct query **p;
    struct asker *a, *next;
    for (p = &queries; *p != q; p = &(*p)->next) ;
    *p = q->next;
    a = q->askers;
    mfree(q);
    for (; a; a = next) { next = a->next; a->fn(a, k); }
}
/** @brief The next one asked, or once more. */
static void inquire(struct query *q)
{
    struct dev *d = q->d;
    struct known *k;
    vu32 to, s;
    while (!q->tries) {
        s = q->stage++;
        q->where = 0;
        if (s < 8) {
            if (!d->open || !(q->where = stage_of(d, q->proxy ? 2 : nodetype, s, &to, q->down))) {
                if (q->proxy) { answered(q, 0); return; }
                q->stage = 8;
            }
            else if (q->where != 3) q->tries = q->where == 2 ? set_bcount : set_scount;
        } else if (s == 8) {            /* LMHOSTS, HOSTS */
            struct known x;
            if (!q->waited && files_want()) {   /* (some are on servers) */
                q->waited = 1; q->stage = 8; q->where = 5; q->timer = TICKS(set_lmtime);
                return;
            }
            zero(&x, sizeof x);
            if (files_find(q->name, &x) && (k = known_new(q->name, TICKS(set_cache))) != 0) {
                copy(k->ip, x.ip, sizeof x.ip); k->n = x.n; k->group = x.group;
                answered(q, k);
                return;
            }
        } else {                        /* DNS: each suffix, each server */
            struct pkt *p;
            vu32 n;
            if (!set_dns || !d->open || !(p = pkt_new(300))) { answered(q, 0); return; }
            n = dns_ask(PDATA(p), q->name, s - 9, q->id);
            if (!n) { mfree(p); answered(q, 0); return; }
            q->tries = set_scount; q->where = 4;
            mfree(p);
        }
    }
    q->tries--;
    q->timer = TICKS(q->where == 2 ? set_btime : set_stime);
    if (q->where == 4) {
        struct pkt *p = pkt_new(300);
        if (!p) return;
        p->n = dns_ask(PDATA(p), q->name, q->stage - 10, q->id);
        if (p->n) pkt_send(p, d->h137, dns_server(q->stage - 10), (vu16)set_dnsport); else mfree(p);
        return;
    }
    stage_of(d, q->proxy ? 2 : nodetype, q->stage - 1, &to, q->down);
    ask_packet(d, F_RD | (q->where == 2 ? F_BCAST : 0), q->id, q->name, Q_NAME, 0, 0, to);
}
void files_done(void) { struct query *q; for (q = queries; q; q = q->next) if (q->where == 5) q->timer = 1; }
void ask_name(struct dev *d, const char *name, struct asker *a)
{
    struct query *q;
    struct lname *l = name_find(d, name);
    struct known *k;
    a->next = 0;
    if (l && name[15] != 0x1C && (l->state == L_OURS || l->state == L_LEAVING)) {       /* ours; a domain is more than us */
        static struct known us;
        copy(us.name, name, 16); us.n = 1; us.ip[0] = l->group ? d->bcast : d->ip; us.group = l->group;
        a->fn(a, &us);
        return;
    }
    if ((k = known_find(name)) != 0) { a->fn(a, k); return; }
    for (q = queries; q; q = q->next) if (q->d == d && !q->proxy && samename(q->name, name)) { a->next = q->askers; q->askers = a; return; }
    if (!(q = alloc(sizeof *q))) { a->fn(a, 0); return; }
    q->d = d; copy(q->name, name, 16); q->askers = a; q->id = newid();
    q->next = queries; queries = q;
    inquire(q);
}
/** @brief The WINS proxy (EnableProxy): somebody who knows no WINS server asks
 *  all for a name that is not ours, or takes it. A name not known yet is only
 *  asked for at the WINS server; the answer goes to whoever asks again. One on
 *  this network speaks for itself.
 *  @param reg it is being taken (EnableProxyRegCheck) @param group by a group */
static void for_others(struct dev *d, vu32 ip, vu16 port, vu32 id, vu32 flags, const char *name, int reg, int group)
{
    struct known *k = known_find(name);
    struct query *q;
    vu32 i = 0;
    vu8 own[6];
    if (k) {
        if (!k->n || !k->group && !((k->ip[0] ^ d->ip) & d->mask) || reg && (k->ip[0] == ip || k->group && group)) return;
        *(vu16 *)own = swap16((vu16)(k->group ? 0x8000 : 0)); *(vu32 *)(own + 2) = k->ip[0];
        if (reg) answer(d, ip, port, id, F_ANSWER | OP_REGISTER << 11 | F_AA | F_RD | F_RA | 6, name, Q_NAME, 0, own, 6);
        else answer(d, ip, port, id, F_ANSWER | F_AA | (flags & F_RD), name, Q_NAME, 300000, own, 6);
        return;
    }
    if (!d->wins[0] || d->windown) return;
    for (q = queries; q; q = q->next, i++) if (q->d == d && samename(q->name, name)) return;
    if (i >= 32 || !(q = alloc(sizeof *q))) return;     /* (so many at once: they ask again) */
    q->d = d; copy(q->name, name, 16); q->id = newid(); q->proxy = 1;
    q->next = queries; queries = q;
    inquire(q);
}
/** @brief The address to give out for a name of ours: this card's, or with
 *  RandomAdapter any one's that has the name (Microsoft's: also one's that has
 *  it not). */
static vu32 our_ip(struct dev *d, const struct lname *l)
{
    struct lname *x;
    vu32 i, n = 0, ip = d->ip;
    if (!set_random) return ip;
    for (i = 0; i < ndevs; i++) if (devs[i].open && (x = name_find(&devs[i], l->name)) != 0 && x->state == L_OURS && !((chance() >> 4 & 0xFFFF) % ++n)) ip = devs[i].ip;
    return ip;
}
void ask_tick(void)
{
    struct query *q;
    struct stask *s, *snext;
    struct known *k, **p;
    for (q = queries; q; q = q->next) if (q->timer && !--q->timer) q->due = 1;
    for (;;) {                          /* (whoever is told may ask anew) */
        for (q = queries; q && !q->due; q = q->next) ;
        if (!q) break;
        q->due = 0;
        if (!q->tries && q->where == 1 && !q->down) { q->d->windown = TICKS(set_down); q->down = 1; }
        inquire(q);
    }
    for (s = stasks; s; s = snext) {
        snext = s->next;
        if (!s->timer || --s->timer) continue;
        if (s->tries) { s->tries--; s->timer = TICKS(set_stime); ask_packet(s->d, 0, s->id, s->name, Q_STATUS, 0, 0, s->ip); }
        else { struct ncb *n = s->n; status_cancel(n); complete(n, NR_TIMEOUT); break; }
    }
    for (p = &knowns; (k = *p) != 0; )
        if (!k->preset && !--k->life) { *p = k->next; mfree(k); } else p = &k->next;
}

/* ---- an adapter's status ---- */

/** @brief ADAPTER_STATUS of ours. @param kind 0 with our names, 1 without
 *  @param n so much was written @return NR_INCOMP: not all of it */
vu32 status_write(struct dev *d, vu8 *b, vu32 room, vu32 kind, vu32 *n)
{
    vu8 h[60];
    struct lname *l;
    vu32 i, k = 0, all = 0, num;
    zero(h, sizeof h);
    copy(h, d->card, 6);
    h[6] = 3; h[8] = 0xFE;
    *(vu16 *)(h + 48) = 512; *(vu16 *)(h + 50) = (vu16)d->nsess; *(vu16 *)(h + 52) = (vu16)set_sess; *(vu16 *)(h + 54) = (vu16)set_sess;
    *(vu16 *)(h + 56) = 0xFFFF;
    if (!kind) for (num = 0; num < 255; num++) for (i = 0; i < NNAMES; i++) {
        if (!(l = d->names[i]) || l->num != num) continue;
        all++;
        if (60 + 18 * (k + 1) > room) continue;
        copy(b + 60 + 18 * k, l->name, 16);
        b[76 + 18 * k] = l->num;
        b[77 + 18 * k] = (vu8)((l->group ? 0x80 : 0) | (l->state == L_OURS ? 4 : l->state == L_CONFLICT ? 6 : l->state == L_LEAVING ? 5 : 0));
        k++;
    }
    *(vu16 *)(h + 58) = (vu16)k;
    if (room < 60) { copy(b, h, room); *n = room; return NR_INCOMP; }
    copy(b, h, 60);
    *n = 60 + 18 * k;
    return k < all ? NR_INCOMP : NR_OK;
}
static void send_status(struct stask *s) { s->tries = set_scount - 1; s->timer = TICKS(set_stime); ask_packet(s->d, 0, s->id, s->name, Q_STATUS, 0, 0, s->ip); }
/** @brief The name's place is known, or it is not. */
static void located(struct asker *a, struct known *k)
{
    struct stask *s = (struct stask *)((vu8 *)a - (vu32)&((struct stask *)0)->a);
    struct ncb *n = s->n;
    vu32 i, m;
    vu8 *b = s->buf;
    if (!k) { status_cancel(n); complete(n, NR_TIMEOUT); return; }
    if ((n->cmd & 0x7F) == 0x33) { s->ip = k->ip[0]; send_status(s); return; }
    /* FIND NAME: a head of 4 bytes, 33 for each address */
    m = k->n; if (4 + 33 * m > s->len) m = s->len < 37 ? 0 : (s->len - 4) / 33;
    zero(b, m ? 4 + 33 * m : 0);
    if (m) {
        *(vu16 *)b = (vu16)m; b[3] = k->group ? 0x80 : 0;
        for (i = 0; i < m; i++) { *(vu32 *)(b + 9 + 33 * i) = s->d->ip; *(vu32 *)(b + 15 + 33 * i) = k->ip[i]; }
    }
    n->len = (vu16)(m ? m * 33 + 4 : 0);
    m = m < k->n ? NR_INCOMP : NR_OK;
    status_cancel(n);
    complete(n, m);
}
vu32 status_ask(struct dev *d, struct ncb *n, vu32 ip, const char *name)
{
    struct stask *s = alloc(sizeof *s);
    if (!s) return NR_NORES;
    s->d = d; s->n = n; s->ip = ip; s->id = newid(); s->a.fn = located; s->buf = n->buf; s->len = n->len; copy(s->name, name, 16);
    s->next = stasks; stasks = s;
    if (ip) send_status(s); else ask_name(d, s->name, &s->a);
    return NR_PENDING;
}
int status_cancel(struct ncb *n)
{
    struct stask *s, **p;
    struct query *q;
    struct asker **a;
    for (p = &stasks; (s = *p) != 0 && s->n != n; p = &s->next) ;
    if (!s) return 0;
    *p = s->next;
    for (q = queries; q; q = q->next) for (a = &q->askers; *a; ) if (*a == &s->a) *a = s->a.next; else a = &(*a)->next;
    mfree(s);
    return 1;
}
/** @brief Another computer's answer. */
static void status_came(vu32 id, const vu8 *b, vu32 n)
{
    struct stask *s;
    struct ncb *c;
    vu8 h[60], *to;
    vu32 k, m, err, room;
    for (s = stasks; s && (s->id != id || !s->ip); s = s->next) ;
    if (!s || !n || 1 + 18u * b[0] > n) return;
    c = s->n; k = b[0]; to = s->buf; room = s->len;
    zero(h, sizeof h);
    if (1 + 18 * k + 6 <= n) copy(h, b + 1 + 18 * k, 6);
    h[6] = 3; h[8] = 0xFE;
    m = room < 60 ? 0 : (room - 60) / 18;
    err = m < k || room < 60 ? NR_INCOMP : NR_OK;
    if (m > k) m = k;
    *(vu16 *)(h + 58) = (vu16)m;
    copy(to, h, room < 60 ? room : 60);
    for (k = 0; k < m; k++) {
        const vu8 *e = b + 1 + 18 * k;
        copy(to + 60 + 18 * k, e, 16);
        to[76 + 18 * k] = (vu8)(k + 1);
        to[77 + 18 * k] = (vu8)((e[16] & 0x80) | (e[16] & 8 ? 6 : e[16] & 0x10 ? 5 : 4));
    }
    if (room >= 60) c->len = (vu16)(60 + 18 * m);
    status_cancel(c);
    complete(c, err);
}
/** @brief Somebody asks for our status. */
static void send_ours(struct dev *d, vu32 ip, vu16 port, vu32 id, const char *name)
{
    static vu8 b[1 + 18 * 32 + 46];
    struct lname *l;
    vu32 i, k = 0;
    zero(b, sizeof b);
    for (i = 0; i < NNAMES && k < 32; i++) if ((l = d->names[i]) != 0 && l->num) {
        vu8 *e = b + 1 + 18 * k++;
        copy(e, l->name, 16);
        *(vu16 *)(e + 16) = swap16((vu16)(nbflags(l->group) | 0x0400 | (l->state == L_CONFLICT ? 0x0800 : l->state == L_LEAVING ? 0x1000 : 0)));
    }
    b[0] = (vu8)k;
    copy(b + 1 + 18 * k, d->card, 6);
    answer(d, ip, port, id, F_ANSWER | F_AA, name, Q_STATUS, 0, b, 1 + 18 * k + 46);
}

/* ---- packets ---- */

void name_packet(struct dev *d, vu32 ip, vu16 port, vu8 *p, vu32 n)
{
    struct nshdr *h = (struct nshdr *)p;
    char name[16];
    struct lname *l;
    struct query *q;
    vu32 f, at, flags, id, op, ours = 1, type, ttl, len, i, rcode;
    vu8 own[6];
    if (n < 12 || !d->open) return;
    flags = swap16(h->flags); id = swap16(h->id); op = flags >> 11 & 15; rcode = flags & 15;
    if (swap16(port) == set_dnsport && flags & F_ANSWER) {      /* (DNS's, to our port 137) */
        f = lock();
        for (q = queries; q && !(q->where == 4 && q->id == id); q = q->next) ;
        if (q && (ip == dns[0] || ip == dns[1])) {
            struct known *k;
            dns_answer(p, n, &i);
            if (i && (k = known_new(q->name, TICKS(set_cache))) != 0) { k->ip[0] = i; k->n = 1; stat_byw++; answered(q, k); }
            else { q->tries = 0; inquire(q); }
        }
        work(f);
        return;
    }
    if (flags & F_BCAST) for (i = 0; i < ndevs; i++) if (devs[i].open && ip == devs[i].ip) return;      /* our own */
    if (!(at = name_decode(p, n, 12, name, &ours)) || !ours) return;
    if (!(flags & F_ANSWER)) {
        if (h->qd != swap16(1) || at + 4 > n) return;
        type = swap16(*(vu16 *)(p + at)); at += 4;
        f = lock();
        l = name_find(d, name);
        if (l && (!l->num || l->state == L_LEAVING)) l = l->state == L_REGISTERING ? l : 0;
        if (op == OP_QUERY && type == Q_STATUS) { if (l || name[0] == '*') send_ours(d, ip, port, id, name); }
        else if (op == OP_QUERY && type == Q_NAME) {
            if (l && l->num && l->state != L_CONFLICT) {
                *(vu16 *)own = swap16(nbflags(l->group)); *(vu32 *)(own + 2) = our_ip(d, l);
                answer(d, ip, port, id, F_ANSWER | F_AA | (flags & F_RD), name, Q_NAME, 300000, own, 6);
            } else if (flags & F_BCAST) { if (set_proxy && !l && name[0] != '*' && ip != d->ip) for_others(d, ip, port, id, flags, name, 0, 0); }
            else {                      /* (another address of ours has it: nothing) */
                for (i = 0; i < ndevs && !name_find(&devs[i], name); i++) ;
                if (i == ndevs || l) answer(d, ip, port, id, F_ANSWER | F_AA | (flags & F_RD) | 3, name, 0x0A, 0, own, 0);
            }
        } else if ((op == OP_REGISTER || op == OP_REFRESH || op == 9 || op == 15) && ip != d->ip) {
            /* somebody takes a name: not one of ours */
            char x[16];
            if (!(at = name_decode(p, n, at, x, 0)) || at + 16 > n) goto out;
            i = swap16(*(vu16 *)(p + at + 10));
            if (l && l->state != L_CONFLICT && (!l->group || !(i & 0x8000))) {
                *(vu16 *)own = swap16(nbflags(l->group)); *(vu32 *)(own + 2) = d->ip;
                if (l->state == L_REGISTERING && !l->num) conflict(d, l);
                else answer(d, ip, port, id, F_ANSWER | OP_REGISTER << 11 | F_AA | F_RD | F_RA | 6, name, Q_NAME, 0, own, 6);
            } else if (!l && set_proxy && set_regcheck && op == OP_REGISTER && flags & F_BCAST) for_others(d, ip, port, id, flags, name, 1, (i & 0x8000) != 0);
        } else if (op == OP_RELEASE) {
            struct known *k, **pk;
            char x[16];
            if (!(at = name_decode(p, n, at, x, 0)) || at + 16 > n) goto out;
            copy(&i, p + at + 12, 4);
            for (pk = &knowns; (k = *pk) != 0; pk = &k->next)
                if (!k->preset && !k->group && samename(k->name, name) && k->ip[0] == i) { *pk = k->next; mfree(k); break; }
            /* (a name of ours is not given up because somebody says so, as Microsoft's is) */
            if (!(flags & F_BCAST)) answer(d, ip, port, id, F_ANSWER | OP_RELEASE << 11 | F_AA | (l ? 6 : 3), name, Q_NAME, 0, p + at + 10, 6);
        }
    out:
        work(f);
        return;
    }
    /* an answer */
    if (at + 10 > n) return;
    type = swap16(*(vu16 *)(p + at)); ttl = swap32(*(vu32 *)(p + at + 4)); len = swap16(*(vu16 *)(p + at + 8)); at += 10;
    if (at + len > n) return;
    f = lock();
    if (op == OP_QUERY && type == Q_STATUS) status_came(id, p + at, len);
    else if (op == OP_QUERY) {
        struct known *k;
        for (q = queries; q && !(q->id == id && samename(q->name, name)); q = q->next) ;
        if (q && !rcode && type == Q_NAME && len >= 6) {
            if ((k = known_new(name, TICKS(set_cache))) != 0) {
                k->group = p[at] >> 7;
                k->n = 0;
                for (i = 0; i + 6 <= len && k->n < (k->group ? NIPS : 1); i += 6) copy(&k->ip[k->n++], p + at + i + 2, 4);
                if (!k->group && len > 6) for (i = 6; i + 6 <= len; i += 6) {   /* several: one on our network */
                    copy(&ttl, p + at + i + 2, 4);
                    if ((ttl & d->mask) == (d->ip & d->mask) && (k->ip[0] & d->mask) != (d->ip & d->mask)) k->ip[0] = ttl;
                }
                if (ip == d->wins[1] && q->down) { d->wins[1] = d->wins[0]; d->wins[0] = ip; d->windown = 0; }     /* (this one is there) */
                if (q->where == 2) { stat_byb++; copy(stat_names[stat_at & 7], name, 16); stat_at++; } else stat_byw++;
            }
            answered(q, k);
        } else if (q && q->where == 1 && (ip == d->wins[0] || ip == d->wins[1])) { q->tries = 0; inquire(q); }
    } else if ((l = name_find(d, name)) != 0 && l->id == id) {
        if (op == OP_WACK) { if (l->state == L_REGISTERING) l->timer = TICKS((ttl > 600 ? 600 : ttl) * 1000 + set_btime); }
        else if (op == OP_REGISTER || op == OP_REFRESH || op == 9 || op == 15) told(d, l, ip, rcode, ttl);
    }
    work(f);
}
