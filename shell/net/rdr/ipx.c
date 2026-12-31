/**
 * @file ipx.c
 * @brief NETRDR.EXE: message blocks straight over IPX, without NetBIOS (ARCHITECTURE.md 12.29, 15.28), through
 * whatever IPX there is (Novell's published interface, INT 2Fh AX=7A00h). A server's address is asked for by its name
 * (F3h to socket 0551h of everyone, answered with F4h); requests go to its socket 0550h. A packet may get lost: a
 * request is sent again until its answer comes. Bytes 18 (the connection, which the server gives) and 20 (a number,
 * one more each time) of a message's header tell the server a repeated one from a new one; what does no harm twice
 * has the number 0. Mailslots' messages go to socket 0553h of everyone.
 */
#include <dos.h>
#include <i86.h>
#include <string.h>
#include "rdr.h"

#define W(p) (*(u16 *)(p))
#define D(p) (*(u32 *)(p))

/* sockets, as they lie in memory */
enum { S_SMB = 0x5005, S_NAME = 0x5105, S_CLIENT = 0x5205, S_MAIL = 0x5305 };
#define PACKET 1430                     /* a message's size */
#define ROUTED 546                      /* behind a router */

struct ecb {
    void far *link, far *event;
    volatile u8 busy, result;
    u16 socket;
    u8 work[16], next[6];               /* next: the station it comes from or goes to on this cable */
    u16 pieces;
    void far *head;
    u16 nhead;
    void far *data;
    u16 n;
};
struct head { u16 sum; u8 length[2], hops, kind, to[12], from[12]; };  /* network (4), station (6), socket (2) */

static void (far *entry)(void);
extern u8 call(u16 what, u16 ax, u16 dx, void far *e);
#pragma aux call = "push bp" "call dword ptr entry" "pop bp" parm [bx] [ax] [dx] [es si] value [al] modify exact [ax bx cx dx si di es];

static struct in { struct ecb e; struct head h; u8 d[PACKET]; } in[2];
static struct ecb out;
static struct head out_head;
static u8 own[10], question;
static u16 message;                     /* the last request's MID */
u8 ipx_there;

static u16 ticks(void) { return *(volatile u16 far *)MK_FP(0x40, 0x6C); }

static void listen(struct ecb *e, struct head *h, u8 *d, u16 n, u16 socket)
{
    memset(e, 0, sizeof *e);
    e->socket = socket;
    e->pieces = 2;
    e->head = h;
    e->nhead = sizeof *h;
    e->data = d;
    e->n = n;
    call(4, 0, 0, e);
}

/** @brief Sends, and waits until it has gone. @param to 12 bytes, 0: everyone, at this socket */
static void put(const u8 *to, const u8 *next, u16 to_socket, u16 socket, u8 kind, u8 *d, u16 n)
{
    u16 from = ticks();
    memset(&out, 0, sizeof out);
    memset(&out_head, 0, sizeof out_head);
    out.socket = socket;
    out.pieces = 2;
    out.head = &out_head;
    out.nhead = sizeof out_head;
    out.data = d;
    out.n = n;
    out_head.kind = kind;
    if (to) memcpy(out_head.to, to, 10); else memset(out_head.to + 4, 0xFF, 6);
    if (to) memcpy(out.next, next, 6); else memset(out.next, 0xFF, 6);
    W(out_head.to + 10) = to_socket;
    call(3, 0, 0, &out);
    while (out.busy && ticks() - from < 18) call(10, 0, 0, 0);
    if (out.busy) call(6, 0, 0, &out);
}

static void padded(u8 *to, const char *name, char last)
{
    int i;
    for (i = 0; i < 15 && name[i]; i++) to[i] = name[i];
    for (; i < 15; i++) to[i] = ' ';
    to[15] = last;
}

/** @brief Waits for a packet. @param left ticks @return 0: none came */
static struct in *wait(u16 from, u16 left)
{
    int i;
    do {
        _enable();
        call(10, 0, 0, 0);
        for (i = 0; i < 2; i++) if (!in[i].e.busy) return in + i;
    } while (ticks() - from < left);
    return 0;
}

static u16 length(struct head *h) { u16 n = h->length[0] << 8 | h->length[1]; return n < 30 ? 0 : n - 30; }

static void again(struct in *i) { listen(&i->e, &i->h, i->d, PACKET, S_CLIENT); }

int ipx_call(struct server *s, int times)
{
    static u8 d[68], want[16];
    struct in *i;
    u16 from;
    int t, good;
    if (!ipx_there) return E_NOPATH;
    padded(want, s->name, 0x20);
    memset(d, 0, sizeof d);
    d[32] = 0xF3;
    d[33] = 1;
    d[34] = ++question;
    memcpy(d + 36, want, 16);
    padded(d + 52, my_name, 0);
    for (t = 0; t < times; t++) {
        put(0, 0, S_NAME, S_CLIENT, t ? 0x14 : 4, d, sizeof d);     /* (14h: routers pass it on) */
        for (from = ticks(); (i = wait(from, 9)) != 0; again(i)) {
            good = !i->e.result && length(&i->h) >= 68 && D(i->d) != 0x424D53FF && i->d[32] == 0xF4 && i->d[34] == question && !memcmp(i->d + 36, want, 15);
            if (!good) continue;
            memcpy(s->station, i->h.from, 10);
            memcpy(s->next, i->e.next, 6);
            again(i);
            s->adapter = IPX;
            s->cid = s->sequence = 0;
            return 0;
        }
    }
    return E_NOPATH;
}

/** @brief Not numbered are attributes, READ, WRITE, CHECK DIRECTORY, SEEK, IOCTL, the room on a disk and SEARCH (a server
 * refuses them with a number). */
static int numbered(u8 command)
{
    static const u8 without[] = { 8, 9, 0x0A, 0x0B, 0x10, 0x12, 0x1B, 0x27, 0x80, 0x81 };
    return !memchr(without, command, sizeof without);
}

int ipx_ask(struct server *s, u8 *m, u16 length_, u16 *n)
{
    struct in *i;
    u16 from, got, left;
    int tries = 0, e = E_GONE;
    u8 *a;
    W(m + 18) = s->cid;
    W(m + 20) = numbered(m[4]) ? ++s->sequence ? s->sequence : ++s->sequence : 0;
    W(m + 22) = 0;
    if (m[4] != 0x26 && !++message) message = 1;       /* (more of an answer is asked for by the same one) */
    W(m + 30) = message;
    if (!s->cid) {                      /* the first: both names behind it */
        padded(m + length_, my_name, 0);
        padded(m + length_ + 16, s->name, 0x20);
        length_ += 32;
    }
    while (tries < 10) {
        put(s->station, s->next, S_SMB, S_CLIENT, 4, m, length_);
        left = tries < 2 ? 5 << tries : 18;
        tries++;
        for (from = ticks(); (i = wait(from, left)) != 0; again(i)) {
            a = i->d;
            got = length(&i->h);
            if (i->e.result || got < 35 || D(a) != 0x424D53FF || !(a[9] & 0x80) || memcmp(i->h.from, s->station, 10) || W(i->h.from + 10) != S_SMB) continue;
            if (W(a + 30) != message || a[4] != m[4] && !(m[4] == 0x26 && a[4] == 0x25) || numbered(m[4]) && W(a + 20) != W(m + 20)) continue;
            if (a[5] == 2 && W(a + 7) == 17) {          /* it is at work on it */
                tries = 1;
                from = ticks();
                left = 18;
                continue;
            }
            if (a[5] == 2 && W(a + 7) == 16) { again(i); return e; }    /* it does not know us: started again */
            if (!s->cid) s->cid = W(a + 18);
            if (got > *n) got = *n;
            memcpy(m, a, got);
            *n = got;
            again(i);
            return 0;
        }
    }
    return e;
}

u16 ipx_size(struct server *s) { return D(s->station) && D(s->station) != D(own) ? ROUTED : PACKET; }

#ifdef FULL
static struct { struct ecb e; struct head h; u8 d[68 + 576]; } mail[2];

static void mail_again(int k) { listen(&mail[k].e, &mail[k].h, mail[k].d, sizeof mail[k].d - 1, S_MAIL); }

/** @brief A message for a mailslot of a computer or of all of a workgroup. @param master it is its master's affair */
void ipx_mail(const char *to, int master, const u8 *m, u16 n)
{
    static u8 d[68 + 576];
    if (!ipx_there || n > 576) return;
    memset(d, 0, 68);
    d[32] = 0xFC;
    d[33] = master ? 2 : 1;
    padded(d + 36, to, 0);
    padded(d + 52, my_name, 0);
    memcpy(d + 68, m, n);
    put(0, 0, S_MAIL, S_MAIL, 0x14, d, 68 + n);
}

/** @brief Messages that have come are given out. */
void ipx_mail_in(void)
{
    static u8 me[16], group[16];
    int k;
    u16 n;
    if (!ipx_there) return;
    call(10, 0, 0, 0);
    padded(me, my_name, 0);
    padded(group, my_group, 0);
    for (k = 0; k < 2; k++) {
        if (mail[k].e.busy) continue;
        n = length(&mail[k].h);
        if (!mail[k].e.result && n > 68 && n < sizeof mail[k].d && mail[k].d[32] == 0xFC && memcmp(mail[k].h.from + 4, own + 4, 6) &&
            (!memcmp(mail[k].d + 36, me, 15) || (mail[k].d[33] & 0x7F) == 1 && !memcmp(mail[k].d + 36, group, 15))) mail_in(mail[k].d + 68, n - 68);
        mail_again(k);
    }
}
#endif

/** @brief @return is there IPX, and its socket free? */
int ipx_start(void)
{
    union REGS r;
    struct SREGS s;
    int i;
    segread(&s);
    r.x.ax = 0x7A00;
    int86x(0x2F, &r, &r, &s);
    if (r.h.al != 0xFF) return 0;
    entry = MK_FP(s.es, r.x.di);
    if (call(0, 0xFF, S_CLIENT, 0)) return 0;           /* (FFh: it stays open when this program has ended its start) */
    call(9, 0, 0, own);
    for (i = 0; i < 2; i++) again(in + i);
#ifdef FULL
    if (!call(0, 0xFF, S_MAIL, 0)) for (i = 0; i < 2; i++) mail_again(i);
    else for (i = 0; i < 2; i++) mail[i].e.busy = 1;
#endif
    question = (u8)ticks();
    return ipx_there = 1;
}

void ipx_stop(void)
{
    if (!ipx_there) return;
    ipx_there = 0;
    call(1, 0, S_CLIENT, 0);            /* (what listens there ends) */
#ifdef FULL
    if (mail[0].e.socket) call(1, 0, S_MAIL, 0);
#endif
}
