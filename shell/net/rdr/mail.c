/**
 * @file mail.c
 * @brief NETFULL.EXE: mailslots, INT 21h AX=5F4Dh to 5F52h: short messages to
 * names on the network, by datagrams (ARCHITECTURE.md 12.52). What comes is put into the
 * buffer of the program that made the mailslot, at interrupt time.
 */
#include <dos.h>
#include <i86.h>
#include <string.h>
#include "rdr.h"

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))
#define SLOTS 8
#define LANAS 2                         /* adapters that are listened to */

/* a mailslot: in its buffer the messages one after the other, each with its length before it */
static struct slot { char name[32]; u16 handle, psp, largest, room, used, count; u8 far *buffer; } slots[SLOTS];
static u16 last;

static struct one { struct ncb n; u8 data[576], number; } come[LANAS * 2];
static void listen(struct one *c);

extern void far mail_post(void);        /* rdra.asm: comes back to mail_arrived() */

static struct slot *find(const char *name)
{
    struct slot *s;
    for (s = slots; s < slots + SLOTS; s++)
        if (s->handle && !strcmp(s->name, name)) return s;
    return 0;
}

/** @brief A message for a mailslot here. @return an error */
static int put(const char *name, const u8 far *d, u16 n)
{
    struct slot *s = find(name);
    int e = 0;
    if (!s) return E_FILE;
    _disable();
    if (n + 2 > s->room - s->used) e = 121;
    else {
        W(s->buffer + s->used) = n;
        _fmemcpy(s->buffer + s->used + 2, d, n);
        s->used += n + 2;
        s->count++;
    }
    _enable();
    return e;
}

/** @brief Our name for "\MAILSLOT\NAME": what follows, in capitals; 0: it is none */
static char *here(char *name)
{
    if (*name == '\\') name++;
    return !memcmp(name, "MAILSLOT\\", 9) && name[9] ? name + 9 : 0;
}

void mail_in(u8 *m, u16 n)
{
    static char name[48];
    u8 *w = m + 33, *p;
    u16 at, count;
    if (n > 33 + 34 && *(u32 *)m == 0x424D53FF && m[4] == 0x25 && m[32] >= 17 && *(u16 *)(w + 28) == 1) {
        count = *(u16 *)(w + 22);
        at = *(u16 *)(w + 24);
        p = w + m[32] * 2 + 2;
        m[n] = 0;
        if (strlen(p) < sizeof name && at + count <= n && get_name(name, p, sizeof name) && here(name)) put(here(name), m + at, count);
    }
}

/** @brief A datagram has come (at interrupt time). @param n its command block */
void mail_arrived(struct ncb *n)
{
    if (!n->result) mail_in((u8 *)n + sizeof *n, n->length);
    if (n->result != 0x0B && n->result != 0x17 && n->result != 0x15) listen((struct one *)n);
}

/** @brief Listens for one of our two names on an adapter: not for any, other programs have names of their own */
static void listen(struct one *c)
{
    if (!c->n.command || !c->number) return;
    c->n.command = 0xA1;                /* (it goes on by itself) */
    c->n.number = c->number;
    c->n.buffer = c->data;
    c->n.length = sizeof c->data - 1;
    c->n.post = mail_post;
    int_5c(&c->n);
}

void mail_start(void)
{
    int a, i = 0, k;
    for (a = 0; a < 8 && i < LANAS * 2; a++)
        if (adapters & 1 << a)
            for (k = 0; k < 2; k++, i++) {
                come[i].n.adapter = a;
                come[i].n.command = 0xA1;
                come[i].number = k ? group_number[a] : number[a];
                listen(come + i);
            }
}

void mail_stop(void)
{
    static struct ncb n;
    int i;
    for (i = 0; i < LANAS * 2; i++)
        if (come[i].n.command) {
            memset(&n, 0, sizeof n);
            n.command = 0x35;
            n.adapter = come[i].n.adapter;
            n.buffer = &come[i].n;
            come[i].n.command = 0;      /* (and not listened to again) */
            int_5c(&n);
        }
}

/** @brief A program has ended: its mailslots are gone, and its memory with them. */
void mail_program_ends(u16 psp)
{
    struct slot *s;
    for (s = slots; s < slots + SLOTS; s++)
        if (s->handle && s->psp == psp) s->handle = 0;
}

static u32 ticks(void) { return *(volatile u32 far *)MK_FP(0x40, 0x6C); }

int mail_21(struct regs far *g, u16 psp)
{
    static char name[64];
    u8 al = (u8)g->ax;
    struct slot *s = 0;
    char *p;
    u16 n;
    int e;
    ipx_mail_in();
    if (al == 0x4D || al == 0x52) {
        if (!get_name(name, MK_FP(g->ds, g->si), sizeof name)) return E_NOPATH;
    } else {
        for (s = slots; s < slots + SLOTS && (!s->handle || s->handle != g->bx); s++) ;
        if (s == slots + SLOTS) return E_HANDLE;
    }
    switch (al) {
    case 0x4D:                          /* made: BX the longest message, CX the buffer's size, ES:DI it */
        if (!(p = here(name))) return E_NOPATH;
        if (find(p)) return E_EXISTS;
        if (!g->bx || g->bx >= g->cx || strlen(p) >= sizeof s->name) return E_PARAM;
        for (s = slots; s < slots + SLOTS && s->handle; s++) ;
        if (s == slots + SLOTS) return E_MEMORY;
        strcpy(s->name, p);
        s->psp = psp;
        s->largest = g->bx;
        s->room = g->cx - 1;
        s->buffer = MK_FP(g->es, g->di);
        s->used = s->count = 0;
        if (++last & 0x8000 || !last) last = 1;
        s->handle = last;
        g->ax = last;
        return -1;
    case 0x4E: s->handle = 0; return 0;
    case 0x4F:
        g->ax = s->largest;
        g->bx = s->room;
        g->cx = s->count ? W(s->buffer) : 0;
        g->dx = 0;
        g->si = s->count;
        return -1;
    case 0x50: case 0x51: {             /* read, and looked at: CX and DX how long to wait, in milliseconds */
        u32 from = ticks(), most = al == 0x51 ? 0 : ((u32)g->dx << 16 | g->cx) / 55 + 1;
        while (!s->count && (g->cx || g->dx) && al == 0x50 && (g->dx == 0xFFFF || ticks() - from < most)) ipx_mail_in();
        if (!s->count) return 121;
        n = W(s->buffer);
        if (n > s->largest) return 122;
        _fmemcpy(MK_FP(g->es, g->di), s->buffer + 2, n);
        g->ax = n;
        _disable();
        if (al == 0x50) {
            s->used -= n + 2;
            _fmemmove(s->buffer, s->buffer + n + 2, s->used);
            s->count--;
        }
        g->cx = s->count ? W(s->buffer) : 0;
        _enable();
        g->dx = 0;
        return -1;
    }
    case 0x52: {                        /* sent: CX bytes; ES:DI the time it may take, and where they are */
        u8 far *d = MK_FP(g->es, g->di);
        if (name[0] == '\\' && name[1] == '\\') {
            if (!(p = strchr(name + 2, '\\')) || !here(p)) return E_NOPATH;
            *p = 0;
            e = strlen(name + 2) > 15 ? E_NOPATH : smb_mail(!strcmp(name + 2, "*") ? my_group : name + 2, p + 1, *(u8 far * far *)(d + 4), g->cx, g->dx, g->bx);
            return e;
        }
        return (p = here(name)) != 0 ? put(p, *(u8 far * far *)(d + 4), g->cx) : E_NOPATH;
    }
    }
    return E_NOTSUPP;
}
