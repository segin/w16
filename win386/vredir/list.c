/**
 * @file list.c
 * @brief VREDIR.386: the list of servers, NetServerEnum (ARCHITECTURE.md
 * 12.29): who has the lists of a workgroup is asked of its master browser,
 * then one of those for the list, on every LANA; the lists are made one.
 */
#include "vr.h"

#define LISTROOM 0x4000                 /* a list as it comes from a browser */
#define MAXLIST 512

/** @brief A workgroup's browsers on a LANA, as last heard. */
static struct known {
    char group[17];
    vu8 lana;
    vu8 used, n;
    vu32 when;                          /* ticks */
    char name[NBACKUP][17];
} known[8] = { 1 };
#define KNOWN_FOR 300000                /* believed for five minutes */

static vu32 token = 0;

/** @brief Asks the master browser of a workgroup, on all LANAs, who has its
 * lists: up to six times, half a second each. If none answers there may be
 * no master: an election is called.
 * @return how many LANAs had one */
static vu32 find(const char *group)
{
    vu8 d[17];
    char to[16];
    vu32 l, try, t, got = 0, i;
    struct known *k, *o;
    zero(d, sizeof d);
    for (try = 0; try < (browsers[NIPX].master[0] && !lana_mask ? 1 : 6) && !got; try++) {
        if (!++token)
            token = 1;
        d[0] = 9;
        d[1] = 4;
        w32(d + 2, token);
        nb_name16(to, group, 0x1D);
        for (l = 0; l < NNET; l++) {
            browsers[l].answered = 0;
            browsers[l].token = token;
            mail_send(l, to, "\\MAILSLOT\\BROWSE", d, 7);
        }
        t = ticks();
        while (ticks() - t < 500 && started) {
            for (l = 0, got = 0; l < NNET; l++)
                got += browsers[l].answered;
            if (got)
                break;
            ifs_block(browsers);        /* (woken twice a second, too) */
        }
    }
    if (!browsers[NIPX].answered && browsers[NIPX].master[0]) {  /* (over IPX the master is asked itself) */
        browsers[NIPX].answered = 1;
        browsers[NIPX].nbackup = 1;
        copys(browsers[NIPX].backup[0], browsers[NIPX].master, 17);
        got++;
    }
    for (l = 0; l < NNET; l++) {
        browsers[l].token = 0;
        if (!browsers[l].answered || !browsers[l].nbackup)
            continue;
        for (k = o = known; k < known + 8; k++) {
            if (k->used && k->lana == l && same(k->group, group)) {
                o = k;
                break;
            }
            if (!k->used || (o->used && k->when < o->when))
                o = k;
        }
        o->used = 1;
        o->lana = (vu8)l;
        copys(o->group, group, 17);
        o->when = ticks();
        o->n = (vu8)browsers[l].nbackup;
        for (i = 0; i < o->n; i++)
            copy(o->name[i], browsers[l].backup[i], 17);
    }
    if (!got) {
        zero(d, sizeof d);
        d[0] = 8;
        nb_name16(to, group, 0x1E);
        for (l = 0; l < NNET; l++)
            mail_send(l, to, "\\MAILSLOT\\BROWSE", d, 15);
    }
    return got;
}

/** @brief One browser's list. @param b room for LISTROOM bytes
 * @param group the workgroup, 0 its own @param conv back: what is to be taken off its strings' offsets
 * @return NetServerEnum2's status, or DOS's error; the entries in *n, all it has in *total */
static vu32 ask(struct ioreq *p, const char *server, vu32 level, vu32 kinds, const char *group,
                vu8 *b, vu32 *size, vu32 *conv, vu32 *n, vu32 *total)
{
    vu8 par[64], rp[8], *q = par;
    struct trans t;
    struct res *res;
    vu32 e;
    zero(par, sizeof par);
    zero(rp, sizeof rp);
    w16(q, 104);
    copy(q + 2, group ? "WrLehDz" : "WrLehDO", 8);
    q += 10;
    copy(q, level ? "B16BBDz" : "B16", level ? 8 : 4);
    q += level ? 8 : 4;
    w16(q, level);
    w16(q + 2, *size);
    w32(q + 4, kinds);
    q += 8;
    if (group) {
        copys((char *)q, group, 17);
        q += 1 + len(group);
    }
    zero(&t, sizeof t);
    t.cmd = 0x25;
    t.name = "\\PIPE\\LANMAN";
    t.par = par;
    t.np = q - par;
    t.rp = rp;
    t.maxp = 8;
    t.rd = b;
    t.maxd = *size;
    t.timeout = 5000;
    res = ipc_get(server, 0, &e);
    if (!res)
        return e;
    e = transact(res, p, &t);
    res->pins--;
    if (e)
        return e;
    if (t.maxp < 8)
        return E_BADREPLY;
    *conv = r16(rp + 2);
    *n = r16(rp + 4);
    *total = r16(rp + 6);
    *size = t.maxd;
    return r16(rp);
}

/**
 * @brief NetServerEnum: the servers of a workgroup, or the workgroups.
 * @param p a request block
 * @param level 0 names, 1 with version, kind and comment
 * @param out the program's buffer of size bytes, base its far address
 * @param kinds which servers (80000000h: workgroups) @param group 0: ours
 * @param n back: entries there @param total entries there would be
 * @return DOS's error
 */
vu32 server_list(struct ioreq *p, vu32 level, vu8 *out, vu32 size, vu32 base, vu32 kinds, const char *group,
                 vu32 *n, vu32 *total)
{
    vu32 rec = level ? 26 : 16, e = 0x17E6, i, j, k, used = 0, room = size, cut = 0, any = 0, found = 0;
    vu8 *b;
    const char *given = group && group[0] ? group : 0;
    *n = *total = 0;
    if (level > 1)
        return 0x7C;
    if (!group || !group[0])
        group = set.workgroup;
    if (len(group) > 15 || !(b = alloc(LISTROOM)))
        return len(group) > 15 ? E_PARAM : E_NOMEM;
    for (i = 0; i < 8; i++)
        found += known[i].used && same(known[i].group, group) && ticks() - known[i].when < KNOWN_FOR;
    if (!found)
        find(group);
    for (i = 0; i < 8; i++) {
        struct known *w = &known[i];
        vu32 at, cnt, all, conv, bs = 0, r = 1;
        if (!w->used || !same(w->group, group) || ticks() - w->when >= KNOWN_FOR)
            continue;
        for (k = 0; k < w->n; k++) {    /* (not always the same one) */
            bs = LISTROOM;
            r = ask(p, w->name[(k + token) % w->n], level, kinds, given, b, &bs, &conv, &cnt, &all);
            if (!r || r == 234)
                break;
            e = r;
        }
        if (r && r != 234) {
            w->used = 0;                /* (none of them: asked for anew next time) */
            continue;
        }
        any = 1;
        if (cnt > bs / rec)
            cnt = bs / rec;
        for (at = 0; at < cnt * rec; at += rec) {
            char *text = "";
            vu32 tl;
            b[at + 15] = 0;
            for (j = 0; j < used && !same((char *)out + j * rec, (char *)b + at); j++) ;
            if (j < used)
                continue;
            if (level) {                /* its comment, within what came */
                vu32 off = (r16(b + at + 22) - conv) & 0xFFFF;
                for (j = off; j < bs && b[j]; j++) ;
                if (j < bs)
                    text = (char *)b + off;
            }
            tl = level ? len(text) + 1 : 0;
            ++*total;
            if (cut || (used + 1) * rec + tl > room) {
                cut = 1;
                continue;
            }
            copy(out + used * rec, b + at, rec);
            if (level) {
                room -= tl;
                copy(out + room, text, tl);
                w32(out + used * rec + 22, base + room);
            }
            used++;
        }
    }
    mfree(b);
    if (!any)
        return e == E_NOSERVER || e == E_DEVGONE ? 0x17E6 : e;
    if (level && used) {                /* the comments right behind the entries */
        k = room - used * rec;
        for (i = 0; i < size - room; i++)
            out[used * rec + i] = out[room + i];
        for (i = 0; i < used; i++)
            w32(out + i * rec + 22, r32(out + i * rec + 22) - k);
    }
    *n = used;
    return cut ? 234 : 0;
}

/**
 * @brief 5F88h: one server's list, for SERVER, which is a backup browser and
 * asks its master (through IFSMGR's service 0Ah). Its block: +00 the
 * workgroup, +04 kinds, +08 and +0Ch where the number given and the number
 * there go, +10h the room (word), +12h where to, +16h the level, +18h the
 * server; all addresses are ring 0's. A program's block is another kind of
 * thing (its addresses are far): such a call is refused, where Microsoft's
 * ends Windows.
 * @return the server's status, or DOS's error
 */
vu32 list_of(struct ioreq *p, vu8 *b)
{
    vu32 size, conv, n = 0, all = 0, e, i, rec, level;
    char server[17];
    const char *s;
    vu8 *d;
#define RING0(a) ((a) >= 0x80000000)
    if (!RING0((vu32)b) || !RING0(r32(b + 0x12)) || !RING0(r32(b + 0x18)) || (r32(b) && !RING0(r32(b)))
            || (r32(b + 8) && !RING0(r32(b + 8))) || (r32(b + 0x0C) && !RING0(r32(b + 0x0C))))
        return E_FUNC;
    s = (const char *)r32(b + 0x18);
    while (*s == '\\')
        s++;
    copys(server, s, sizeof server);
    d = (vu8 *)r32(b + 0x12);
    size = r16(b + 0x10);
    level = r16(b + 0x16);
    e = ask(p, server, level, r32(b + 4), (const char *)r32(b), d, &size, &conv, &n, &all);
    if (e && e != 234 && e != 0x84B)
        return e;
    rec = level ? 26 : 16;
    if (n > size / rec)
        n = size / rec;
    for (i = 0; level && i < n; i++) {  /* the comments' addresses */
        vu32 off = (r32(d + i * rec + 22) & 0xFFFF) - conv & 0xFFFF;
        w32(d + i * rec + 22, off < size ? (vu32)d + off : 0);
    }
    if (r32(b + 8))
        w16((vu8 *)r32(b + 8), n);
    if (r32(b + 0x0C))
        w16((vu8 *)r32(b + 0x0C), all);
    p->len = size;
    return e;
}

void list_start(void) { zero(known, sizeof known); }
