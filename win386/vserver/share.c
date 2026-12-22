/**
 * @file share.c
 * @brief VSERVER.386: the shares, and SERVER's protected-mode API, which
 * File Manager, Net Watcher, Print Manager, WinMeter and Control Panel use
 * through WFWNET.DRV (the functions and their blocks: ARCHITECTURE.md
 * 12.27).
 *
 * The API runs in the System VM, the server in its own: here only the
 * tables are changed. What needs DOS (a file closed, a session ended) is
 * marked, and the server's loop does it.
 */
#include "srv.h"

void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_exec_time(struct vregs *r);

#define NERR_NAME   0x906               /* no such share */
#define NERR_DUP    0x846               /* there already */
#define NERR_FILE   0x90A               /* no such file open */
#define MORE        0xEA                /* the block is too small */
#define UNKNOWN     0x32

static vu32 order = 0;                  /* the shares' order of making */
static vu32 made[NSHARE] = { 1 };

struct share *share_find(const char *name)
{
    int i;
    for (i = 0; i < NSHARE; i++)
        if (T->share[i].used == 1 && same_case(T->share[i].name, name))
            return &T->share[i];
    return 0;
}

/** @brief IPC$, which is always there. */
void share_init(void)
{
    struct share *s = &T->share[0];
    zero(made, sizeof made);
    s->used = 1;
    s->type = SH_IPC;
    copys(s->name, "IPC$", 13);
    copys(s->path, " ", 130);          /* (what 3.11's lists give) */
    copys(s->remark, "Remote IPC", 49);
    s->has_ro = 1;
}

/** @brief Fills a share from an API block's record (strings: offsets from
 * the block's start). */
static void fill(struct share *s, const char *b)
{
    const vu8 *p = (const vu8 *)b;
    int n;
    s->type = p[13];
    copys(s->path, b + r16(p + 0x0E), 130);
    copys(s->remark, r16(p + 0x10) ? b + r16(p + 0x10) : "", 49);
    for (n = 0; s->path[n]; n++)
        s->path[n] = up(s->path[n]);
    s->has_full = r16(p + 0x12) != 0;
    s->has_ro = r16(p + 0x14) != 0 || !s->has_full;   /* (neither: to read, as 3.11) */
    copys(s->full, s->has_full ? b + r16(p + 0x12) : "", 9);
    copys(s->ro, r16(p + 0x14) ? b + r16(p + 0x14) : "", 9);
}

static vu32 add(const char *b)
{
    int i;
    static char name[13] = { 1 };
    copys(name, b, 13);
    if (share_find(name))
        return NERR_DUP;
    for (i = 0; i < NSHARE; i++) {
        struct share *s = &T->share[i];
        if (s->used)
            continue;
        zero(s, sizeof *s);
        copys(s->name, name, 13);
        fill(s, b);
        made[i] = ++order;
        s->used = 1;
        return 0;
    }
    return 8;
}

static vu32 del(const char *name)
{
    struct share *s = share_find(name);
    if (!s || s->type == SH_IPC)
        return NERR_NAME;
    s->used = s->users ? 2 : 0;         /* those connected keep it */
    return 0;
}

static int string_bytes(const struct share *s)
{
    return len(s->path) + 1 + len(s->remark) + 1 + (s->has_full ? len(s->full) + 1 : 0)
           + (s->has_ro ? len(s->ro) + 1 : 0);
}
/** @brief Writes a share's record at r of block b, its strings at *at. */
static void record(const struct share *s, vu8 *b, vu32 r, vu32 *at)
{
    vu8 *p = b + r;
    zero(p, 0x18);
    copys((char *)p, s->name, 13);
    p[13] = s->type;
    w16(p + 0x0E, *at);
    copys((char *)b + *at, s->path, 130);
    *at += len(s->path) + 1;
    w16(p + 0x10, *at);
    copys((char *)b + *at, s->remark, 49);
    *at += len(s->remark) + 1;
    if (s->has_full) {
        w16(p + 0x12, *at);
        copys((char *)b + *at, s->full, 9);
        *at += len(s->full) + 1;
    }
    if (s->has_ro) {
        w16(p + 0x14, *at);
        copys((char *)b + *at, s->ro, 9);
        *at += len(s->ro) + 1;
    }
}

/** @brief The next share in the order the lists have: the newest first,
 * IPC$ last. @param last the one before, or 0 */
struct share *share_older(struct share *last)
{
    vu32 below = last ? made[last - T->share] : 0xFFFFFFFF;
    struct share *best = 0;
    int i;
    for (i = 0; i < NSHARE; i++)
        if (T->share[i].used == 1 && &T->share[i] != last && made[i] < below
                && (!best || made[i] > made[best - T->share]))
            best = &T->share[i];
    return best;
}

static vu32 list(vu8 *b, vu32 size)
{
    vu32 n = 0, need = 0, at, r = 0;
    struct share *s;
    for (s = share_older(0); s; s = share_older(s)) {
        /* (3.11's server counts one with two passwords twice: the room is
           left, so that the strings are where they were) */
        n += s->has_full && s->has_ro ? 2 : 1;
        need += string_bytes(s);
    }
    at = 0x18 * (n + 1);
    if (at + need > size) {
        zero(b, size < 0x18 ? size : 0x18);
        return MORE;
    }
    zero(b, at);
    for (s = share_older(0); s; s = share_older(s), r += 0x18)
        record(s, b, r, &at);
    return 0;
}

static vu32 get(vu8 *b, vu32 size)
{
    static char name[13] = { 1 };
    struct share *s;
    vu32 at = 0x18;
    copys(name, (char *)b + 4, 13);
    if (!(s = share_find(name)))
        return NERR_NAME;
    if (0x18u + string_bytes(s) > size)
        return MORE;
    record(s, b, 0, &at);
    return 0;
}

/* ---- sessions and files ---- */

/** @brief A session's name in the lists: a number for it, never 0. */
static vu32 handle(const struct sess *s) { return (vu32)s; }

/** @brief The session a block names at p: its number and computer. */
static struct sess *named(const vu8 *p)
{
    int i, k;
    for (i = 0; i < NSESS; i++) {
        struct sess *s = &T->sess[i];
        if (handle(s) != r32(p) || !s->since || s->op == OP_FREE || s->op == OP_LISTEN || s->op == OP_IDLE)
            continue;
        for (k = 0; k < 15 && (vu8)s->client[k] == p[4 + k]; k++) ;
        if (k == 15)
            return s;
    }
    return 0;
}
static int live(const struct sess *s)
{
    int i;
    for (i = 0; i < NTREE && T->tree[i].s != s; i++) ;      /* (connected to something) */
    return i < NTREE && s->op != OP_FREE && s->op != OP_LISTEN && s->op != OP_IDLE && !s->closing;
}

static vu32 sessions(vu8 *b, vu32 size)
{
    vu32 n = 0;
    int i;
    for (i = 0; i < NSESS; i++) {
        struct sess *s = &T->sess[i];
        if (!live(s))
            continue;
        if (20 * (n + 2) > size)
            return MORE;
        w32(b + 20 * n, handle(s));
        copy(b + 20 * n + 4, s->client, 15);
        b[20 * n + 19] = 0;
        n++;
    }
    zero(b + 20 * n, 20);
    return 0;
}

static vu32 session_info(vu8 *b)
{
    struct sess *s = named(b);
    if (!s)
        return 0x908;                   /* no such computer connected */
    zero(b + 0x14, 0x22);
    copys((char *)b + 0x14, s->user[0] ? s->user : s->client, 21);
    b[0x29] = (vu8)s->proto;
    w32(b + 0x2A, s->since);
    w32(b + 0x2E, s->active);
    w32(b + 0x32, now());
    return 0;
}

/** @brief A session's connections: name, type, 1 when only to read, the
 * share's own number (14h bytes each). */
static vu32 trees(vu8 *b, vu32 size)
{
    struct sess *s = named(b + 4);
    vu32 n = 0;
    int i;
    if (!s)
        return 0x908;
    for (i = 0; i < NTREE; i++) {
        struct tree *t = &T->tree[i];
        vu8 *p = b + 0x14 * n;
        if (t->s != s)
            continue;
        if (0x14 * (n + 2) > size)
            return MORE;
        zero(p, 0x14);
        copys((char *)p, t->sh->name, 13);
        p[13] = t->sh->type;
        w16(p + 0x0E, t->full ? 0 : 1);
        w32(p + 0x10, (vu32)t->sh);
        n++;
    }
    zero(b + 0x14 * n, 0x14);
    return 0;
}

/** @brief The user of a file's session, as the lists have it. */
static const char *user_of(const struct file *f)
{
    return f->s->user[0] ? f->s->user : f->s->client;
}

/**
 * @brief Lists the files open: a session's (its name below the share's
 * directory; 0Ah bytes a record: the share, the name's place, number,
 * mode), those under a share (full path; 1Ch: user, place, number, mode)
 * or those that are one file (26h: user, share, number, mode). Names go
 * from the block's end down.
 */
static vu32 files(vu8 *b, vu32 size, struct sess *s, struct share *sh, const char *path)
{
    vu32 n = 0, at = size, rec = s ? 0x0A : sh ? 0x1C : 0x26;
    int i;
    if (size < rec)
        return 0x84B;
    for (i = 0; i < NFILE; i++) {
        struct file *f = &T->file[i];
        const char *name = f->path;
        vu8 *p = b + rec * n;
        int k = 0;
        if (!f->s || (s && f->s != s) || (sh && f->t->sh != sh) || (path && !same(f->path, path)))
            continue;
        if (s) {
            name += len(f->t->sh->path);
            if (*name == '\\')
                name++;
        }
        if (!path)
            k = len(name) + 1;
        if (rec * (n + 2) + k > at)
            return MORE;
        at -= k;
        copy(b + at, name, k);
        zero(p, rec);
        if (s) {
            w32(p, (vu32)f->t->sh);
            w16(p + 4, at);
            p += 6;
        } else {
            copys((char *)p, user_of(f), 21);
            if (sh) {
                w16(p + 0x16, at);
                p += 0x18;
            } else {
                copys((char *)p + 0x15, f->t->sh->name, 13);
                p += 0x22;
            }
        }
        w16(p, f->fid);
        w16(p + 2, f->mode);
        n++;
    }
    zero(b + rec * n, rec);
    return 0;
}

static vu32 close_one(vu32 fid)
{
    vu32 i = fid & 0xFF;
    if (i >= NFILE || !T->file[i].s || T->file[i].fid != fid)
        return NERR_FILE;
    T->file[i].kill = 1;
    wake();
    return 0;
}

static vu32 open_files(void)
{
    vu32 n = 0;
    int i;
    for (i = 0; i < NFILE; i++)
        n += T->file[i].s != 0;
    return n;
}

/** @brief One call: AX the function, ES:BX its block. @return AX */
static vu32 function(vu32 fn, vu8 *b, struct client_regs *c)
{
    static char name[13] = { 1 };
    struct share *sh;
    struct sess *s;
    vu32 size = b ? r16(b) : 0;
    switch (fn) {
    case 0x00: return add((char *)b);
    case 0x01: copys(name, (char *)b, 13); return del(name);
    case 0x02: return list(b, size);
    case 0x05: return get(b, size);
    case 0x06:
        copys(name, (char *)b, 13);
        if (!(sh = share_find(name)))
            return NERR_NAME;
        fill(sh, (char *)b);
        made[sh - T->share] = ++order;  /* (3.11's lists have it first then) */
        return 0;
    case 0x03: case 0x04: case 0x07: case 0x08:
        return spool_api(fn, (vu32)b, c);
    case 0x09: {
        static char path[130] = { 1 };
        copys(path, (char *)b + 4, 130);
        return files(b, size, 0, 0, path);
    }
    case 0x0A:
        copys(name, (char *)b + 4, 13);
        if (!(sh = share_find(name)))
            return NERR_NAME;
        return files(b, size, 0, sh, 0);
    case 0x0B:
        if (!(s = named(b + 4)))
            return 0x908;
        return files(b, size, s, 0, 0);
    case 0x0C: return close_one(r16(b));
    case 0x0D:
        copys(name, (char *)b + 2, 13);
        if (!(sh = share_find(name)))
            return NERR_NAME;
        w16(b, sh->users);
        return 0;
    case 0x0E: {                        /* WinMeter, since its last call: the System */
        static vu32 last[3] = { 0, 0, 0 };  /* VM's time, the server's, others', idle, all */
        struct vregs r;
        vu32 t = ticks();
        zero(&r, sizeof r);
        vmm_exec_time(&r);
        w32(b, r.eax - last[0]);
        w32(b + 4, cpu_server - last[1]);
        w32(b + 8, 0);
        w32(b + 12, 0);
        w32(b + 16, t - last[2]);
        last[0] = r.eax;
        last[1] = cpu_server;
        last[2] = t;
        return 0;
    }
    case 0x0F: w32(b, priority); return 0;
    case 0x10:
        if (size < 10 || size > 9000)
            return 0x57;
        priority = size;
        set_priority();
        return 0;
    case 0x11: return sessions(b, size);
    case 0x12:
        if (!(s = named(b)))
            return 0x908;
        s->kill = 1;
        wake();
        return 0;
    case 0x13: return session_info(b);
    case 0x14: return trees(b, size);
    case 0x15: w16(b, open_files()); return 0;
    case 0x16: case 0x17: case 0x18: case 0x19: case 0x1A: case 0x1B:
        return audit_api(fn, (vu32)b);
    }
    return UNKNOWN;
}

/** @brief The protected-mode API: EBP the caller's registers. */
void pm_api(struct vregs *r0)
{
    struct client_regs *c = (struct client_regs *)r0->ebp;
    struct vregs r;
    vu32 fn = c->eax & 0xFFFF, res;
    if (!T) {
        res = 0x842;                    /* the server is not started */
    } else {
        zero(&r, sizeof r);
        r.eax = 0x3810;                 /* Client_ES:Client_BX */
        r.ebx = r0->ebx;
        r.ebp = r0->ebp;
        vmm_map_flat(&r);
        res = function(fn, r.eax == 0xFFFFFFFF ? 0 : (vu8 *)r.eax, c);
    }
    c->eax = c->eax & 0xFFFF0000 | res & 0xFFFF;
}
