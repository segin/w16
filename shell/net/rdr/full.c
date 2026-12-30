/**
 * @file full.c
 * @brief NETFULL.EXE, the large redirector: LAN Manager's functions, INT 21h
 * AX=5F41h to 5F55h, as VREDIR.386 has them (ARCHITECTURE.md 12.29, 12.52).
 */
#include <dos.h>
#include <i86.h>
#include <string.h>
#include "rdr.h"

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))

/** @brief A program's buffer that is filled from both ends: records, and their texts */
struct pack { u8 far *buffer; u16 at, end, need, size; };

static void pack(struct pack *k, u8 far *buffer, u16 size, u16 fixed)
{
    k->buffer = buffer;
    k->at = 0;
    k->end = k->size = size;
    k->need = fixed;
    if (fixed <= size) _fmemset(buffer, 0, fixed);
}

static void put_word(struct pack *k, u16 w)
{
    if (k->at + 2 <= k->size) W(k->buffer + k->at) = w;
    k->at += 2;
}

/** @brief A far address, of a text at the buffer's end */
static void put_text(struct pack *k, const char *s, u16 fixed)
{
    u16 n = strlen(s) + 1;
    k->need += n;
    if (k->need <= k->size && k->end >= fixed + n) {
        k->end -= n;
        _fmemcpy(k->buffer + k->end, s, n);
        D(k->buffer + k->at) = (u32)(k->buffer + k->end);
    }
    k->at += 4;
}

/** @brief 5F44h: NetWkstaGetInfo, levels 0, 1 and 10 */
static int workstation(struct regs far *g)
{
    static const u16 numbers[] = { 0, 0, 0, 0, 0, 0, 0, 0, 600, 600, 6, 6, 0, 2, 0xB04, 0, 45, 0, 0, 3, 0, 0, 0, 0 };
    struct pack k;
    u16 level = g->bx, fixed = level == 0 ? 0x52 : level == 1 ? 0x5C : 0x16, i;
    if (level > 1 && level != 10) return 124;
    pack(&k, MK_FP(g->es, g->di), g->cx, fixed);
    if (fixed > g->cx) { g->dx = fixed; return 2123; }
    if (level == 10) {
        put_text(&k, my_name, fixed);
        put_text(&k, my_user, fixed);
        put_text(&k, my_group, fixed);
        put_word(&k, 0x3302);           /* 2.51 */
        put_text(&k, "", fixed);
        put_text(&k, "", fixed);
    } else {
        k.at = 6;
        put_text(&k, my_root, fixed);
        put_text(&k, my_name, fixed);
        put_text(&k, my_user, fixed);
        put_text(&k, my_group, fixed);
        put_word(&k, 0x3302);
        for (i = 0; i < sizeof numbers / 2; i++) put_word(&k, numbers[i]);
        put_text(&k, "", fixed);
        put_text(&k, "", fixed);
        put_word(&k, 1);
        if (level == 1) {
            put_text(&k, "", fixed);
            put_text(&k, "", fixed);
            put_word(&k, 3);
        }
    }
    if (k.need > g->cx) { g->dx = k.need; return 2123; }
    return 0;
}

/* ---- connections ---- */

static u16 record_size(u16 level) { return level ? 26 : 14; }

/** @brief One connection: its record, and its name before end. @return 0 or 234 */
static int record(struct conn *c, u16 level, u8 far *buffer, u16 at, u16 *end)
{
    u8 far *p = buffer + at;
    u16 n = strlen(c->remote) + 1, one = record_size(level), i;
    if (at + one + n + level > *end) return E_MORE;
    _fmemset(p, 0, one);
    _fstrcpy(p, c->local);
    *end -= n;
    _fstrcpy(buffer + *end, c->remote);
    D(p + 10) = (u32)(buffer + *end);
    if (level) {
        buffer[--*end] = 0;             /* (the password is not told) */
        D(p + 14) = (u32)(buffer + *end);
        W(p + 18) = c->on ? 0 : 2;
        W(p + 20) = c->kind == 3 ? 1 : 0;
        W(p + 22) = c->opens;
        for (i = 0, n = 0; i < CONNS; i++)
            if (conns[i].used && !strcmp(conns[i].remote, c->remote)) n++;
        W(p + 24) = n;
    }
    return 0;
}

static int list_uses(struct regs far *g)
{
    u16 given = 0, all, end = g->cx, one = record_size(g->bx);
    int e = 0;
    struct conn *c;
    if (g->bx > 1) return 124;
    for (all = 0; (c = conn_number(all)) != 0; all++)
        if (!e && !(e = record(c, g->bx, MK_FP(g->es, g->di), given * one, &end))) given++;
    g->cx = given;
    g->dx = all;
    return e;
}

static struct conn *named(const char far *p)
{
    static char name[48];
    if (!get_name(name, p, sizeof name)) return 0;
    if (name[0] == '\\') return conn_find("", name);
    port_only(name);
    return conn_find(name, "");
}

static int use_details(struct regs far *g)
{
    u8 far *p = MK_FP(g->ds, g->dx);
    u16 level = W(p + 4), end = W(p + 10);
    struct conn *c = named(*(char far * far *)p);
    int e;
    g->dx = 0;
    if (level > 1) return 124;
    if (!c) return E_NOCONN;
    if (end < record_size(level)) return 2123;
    e = record(c, level, *(u8 far * far *)(p + 6), 0, &end);
    if (!e) g->dx = record_size(level) + strlen(c->remote) + 1 + level;
    return e;
}

static int add_use(struct regs far *g)
{
    static char local[10], remote[48], password[15];
    u8 far *p = MK_FP(g->es, g->di);
    u16 kind;
    int e;
    if (g->bx != 1) return 124;
    if (g->cx < 26) return 2123;
    if (!get_name(local, (char far *)p, sizeof local) || !get_name(remote, *(char far * far *)(p + 10), sizeof remote)) return E_NONAME;
    password[0] = 0;
    if (*(char far * far *)(p + 14)) {
        if (_fstrlen(*(char far * far *)(p + 14)) >= sizeof password) return E_PASSWORD;
        _fstrcpy(password, *(char far * far *)(p + 14));
    }
    kind = W(p + 20);
    if (!*local && (kind == 0xFFFF || (kind & 0x7F) == 3)) kind = (kind & 0x7F) == 3 ? 1 : 2;
    else kind = ((kind & 0x7F) == 1 ? 3 : 4) | (kind & 0x80);
    e = connect(local, remote, password, kind);
    memset(password, 0, sizeof password);
    if (!e) { g->ax = kind & 0x80 ? 0 : last_was_user() ? 3 : 2; return -1; }
    return e;
}

int full_21(struct regs far *g)
{
    switch ((u8)g->ax) {
    case 0x44: return workstation(g);
    case 0x46: return list_uses(g);
    case 0x47: return add_use(g);
    case 0x48: {
        struct conn *c = named(MK_FP(g->es, g->di));
        return c ? disconnect(c, g->bx) : E_NOCONN;
    }
    case 0x49: return use_details(g);
    case 0x55: {                        /* all of them */
        struct conn *c;
        int e;
        if (g->bx < 2)
            for (c = conns; c < conns + CONNS; c++)
                if (c->used && c->opens) return 2401;
        while ((c = conn_number(0)) != 0)
            if ((e = disconnect(c, 3)) != 0) return e;
        return 0;
    }
    }
    if ((u8)g->ax >= 0x4D && (u8)g->ax <= 0x52) return mail_21(g, running());
    return pipe_21(g);
}
