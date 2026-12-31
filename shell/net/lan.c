/**
 * @file lan.c
 * @brief NET.EXE: what is asked of the redirector (INT 21h AH=5Fh, INT 2Fh
 * AH=11h), of other computers through it (the Remote Administration Protocol)
 * and of NetBIOS. The numbers returned are errors, 0 for none.
 */
#include <ctype.h>
#include <dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "lan.h"

#ifdef POPUP
#define MOST_ROOM 4096                  /* what does not fit is not shown */
#else
#define MOST_ROOM 16384
#endif

static union REGS r;
static struct SREGS s;

/** @brief INT 21h with r; DS and ES are the program's own. @return DOS's error */
static int dos(void)
{
    int86x(0x21, &r, &r, &s);
    return r.x.cflag ? r.x.ax : 0;
}

/** @brief DS:SI and DS:DX point to one thing, ES:DI to another (r's other registers: 0). */
static void point(const void far *a, const void far *b)
{
    memset(&r, 0, sizeof r);
    segread(&s);
    s.ds = FP_SEG(a);
    r.x.si = r.x.dx = FP_OFF(a);
    s.es = FP_SEG(b);
    r.x.di = FP_OFF(b);
}

int computer_info(int what, char *to, int size)
{
    *to = 0;
    point("", to);
    r.x.ax = 0x1184;
    r.x.bx = what;
    r.x.cx = size;
    r.x.cflag = 1;
    int86x(0x2F, &r, &r, &s);
    return r.x.cflag ? ERR_NOT_SUPPORTED : 0;
}

int set_user(const char *name, const char *password, const char *group)
{
    static char all[64];
    char *p = all;
    memset(all, 0, sizeof all);
    p = strcpy(p, name) + strlen(name) + 1;
    p = strcpy(p, password) + strlen(password) + 1;
    point(all, "");
    r.x.ax = 0x1181;
    r.x.cflag = 1;
    int86x(0x2F, &r, &r, &s);
    memset(all, 0, sizeof all);
    if (r.x.cflag) return r.x.ax && r.x.ax != 0x1181 ? r.x.ax : ERR_NOT_SUPPORTED;
    if (*group) {
        point(group, group);
        r.x.ax = 0x118E;
        r.x.bx = FP_OFF(group);
        int86x(0x2F, &r, &r, &s);
    }
    return 0;
}

void keep_password(const char *password)
{
    static char text[16];
    memset(text, 0, sizeof text);
    strncpy(text, password, 14);
    point("", text);
    r.x.ax = 0x1184;
    r.x.bx = 13;
    r.x.cx = strlen(text) + 1;
    int86x(0x2F, &r, &r, &s);
}

int kept_password(char *to, int size)
{
    memset(to, 0, size);
    point("", to);
    r.x.ax = 0x1184;
    r.x.bx = 14;
    r.x.cx = 15;
    r.x.cflag = 1;
    int86x(0x2F, &r, &r, &s);
    return r.x.cflag;
}

int redirector_version(void)
{
    point("", "");
    r.x.ax = 0x5F30;
    return dos() ? 0 : r.x.ax;
}

/* ---- connections ---- */

int use_get(int number, struct use *u)
{
    int e;
    memset(u, 0, sizeof *u);
    point(u->local, u->remote);
    r.x.ax = 0x5F05;
    r.x.bx = number;
    e = dos();
    if (e && e != 18) {                 /* (a redirector that knows only the older one) */
        point(u->local, u->remote);
        r.x.ax = 0x5F02;
        r.x.bx = number;
        e = dos();
    }
    if (e) return e;
    u->status = r.h.bh;
    u->type = r.h.bl;
    return 0;
}

int use_find(const char *local, struct use *u)
{
    int i;
    for (i = 0; !use_get(i, u); i++)
        if (!stricmp(u->local, local)) return 1;
    return 0;
}

/** @brief A connection as the redirector's functions 5F47h and 5F49h have it */
struct use_info {
    char local[9], pad;
    char far *remote, far *password;
    unsigned status, type, opens, connections;
};

static int flags;                       /* what the redirector says of the last connection */

int use_was_for_server(void) { return flags & 1; }

static int add(const char *local, const char *remote, const char *password, int later)
{
    static struct use_info u;
    static char both[160];
    int e;
    memset(&u, 0, sizeof u);
    strcpy(u.local, local);
    u.remote = (char far *)remote;
    u.password = (char far *)password;
    u.type = !*local ? 0xFFFF : local[1] == ':' ? later : 1 | later;
    point(NULL, &u);                    /* (NULL: the connection is this computer's) */
    r.x.ax = 0x5F47;
    r.x.bx = 1;
    r.x.cx = sizeof u;
    flags = 0;
    e = dos();
    if (!e) flags = r.x.ax;
    if (e != ERR_NOT_SUPPORTED && e != 1) return e;
    sprintf(both, "%s%c%s", remote, 0, password);
    point(local, both);
    r.x.ax = 0x5F03;
    r.x.bx = *local && local[1] != ':' ? 3 : 4;
    return dos();
}

int use_add(const char *local, const char *remote, const char *password) { return add(local, remote, password, 0); }

int use_add_later(const char *local, const char *remote, const char *password)
{
    int e = add(local, remote, password, 0x80);
    return e == 87 ? add(local, remote, password, 0) : e;
}

int use_delete(const char *name, int force)
{
    int e;
    point("", name);
    r.x.ax = 0x5F48;
    r.x.bx = force;
    e = dos();
    if (e != ERR_NOT_SUPPORTED && e != 1) return e;
    point(name, "");
    r.x.ax = 0x5F04;
    return dos();
}

int use_info(const char *name, struct use *u)
{
    static char buffer[512];
    struct use_info *i = (struct use_info *)buffer;
    struct { const char far *name; unsigned level; char far *buffer; unsigned size; unsigned more[2]; } ask;
    int e;
    memset(&ask, 0, sizeof ask);
    ask.name = name;
    ask.level = 1;
    ask.buffer = buffer;
    ask.size = sizeof buffer;
    point(&ask, "");
    r.x.ax = 0x5F49;
    e = dos();
    if (e == ERR_NOT_SUPPORTED || e == 1) {     /* (what the list has) */
        int n;
        for (n = 0; !use_get(n, u); n++)
            if (!stricmp(name, *name == '\\' ? u->remote : u->local) && (*name != '\\' || !*u->local)) {
                u->opens = u->connections = -1;
                return 0;
            }
        return ERR_NO_CONNECTION;
    }
    if (e) return e;
    memset(u, 0, sizeof *u);
    strncpy(u->local, i->local, 8);
    _fstrncpy(u->remote, i->remote, sizeof u->remote - 1);
    u->status = i->status;
    u->type = i->type == 1 ? 3 : 4;
    u->opens = i->opens;
    u->connections = i->connections;
    return 0;
}

int drive_kind(int letter)
{
    point("", "");
    r.x.ax = 0x4409;
    r.x.bx = letter - '@';
    if (dos()) return DRIVE_NONE;
    return r.x.dx & 0x1000 ? DRIVE_NETWORK : DRIVE_LOCAL;
}

/* ---- other computers ---- */

static struct answer { unsigned status, convert, w[2]; } reply;

/**
 * @brief Calls a function on another computer.
 * @param server "\\COMPUTER"
 * @param par,data,more the descriptors of its parameters, its data, the data's further structures (NULL: none)
 * @param words,n the parameters (the length of the answer's room is among them)
 * @param to,size where the answer goes
 * @return an error, of the network or the other computer
 */
static int remote(const char *server, int function, const char *par, const char *data, const char *more,
                  const void *words, int n, void *to, unsigned size)
{
    static struct {
        char far *name; char far *user;
        char far *par, far *data, far *setup;
        char far *rpar, far *rdata;
        unsigned npar, ndata, maxpar, maxdata, nsetup, flags;
        unsigned long ms;
        unsigned zero[4];
    } t;
    static char name[40], ask[128];
    char *p = ask;
    int e;
    sprintf(name, "%s\\PIPE\\LANMAN", server);
    strupr(name);
    *(int *)p = function;
    p = strcpy(p + 2, par) + strlen(par) + 1;
    p = strcpy(p, data) + strlen(data) + 1;
    memcpy(p, words, n);
    p += n;
    if (more) p = strcpy(p, more) + strlen(more) + 1;
    memset(&t, 0, sizeof t);
    memset(&reply, 0, sizeof reply);
    t.name = name;
    t.par = ask;
    t.rpar = (char far *)&reply;
    t.rdata = to;
    t.npar = p - ask;
    t.maxpar = sizeof reply;
    t.maxdata = size;
    t.ms = 5000;
    point(&t, "");
    r.x.ax = 0x5F3D;
    r.x.bx = 0xFFFF;
    e = dos();
    if (e == 64 || e == 67) e = 2141;
    return e ? e : reply.status;
}

/** @brief A text the answer points to. @param at its place, as the other computer counts */
static char *text_at(char *data, unsigned size, unsigned long at)
{
    unsigned n = (unsigned)at - reply.convert;
    return at && n < size ? data + n : "";
}

/** @brief Room for an answer; it is made larger until everything fits. */
static char *room;
static unsigned room_size;

static int need(unsigned size)
{
#ifdef POPUP                            /* (resident: no memory can be asked for) */
    static char fixed[4097];
    room = fixed;
    room_size = size;
    memset(fixed, 0, sizeof fixed);
    return size > 4096 ? 8 : 0;
#else
    char *p = realloc(room, size + 1);
    if (!p) return 8;
    room = p;
    room_size = size;
    memset(room, 0, size + 1);          /* (texts end, whatever comes) */
    return 0;
#endif
}

static int is_short(int e) { return e == 234 || e == 2123; }

static int by_name(const void *a, const void *b) { return stricmp(((struct item *)a)->name, ((struct item *)b)->name); }

static struct item *items;
static int nitems;

static int make_items(int n)
{
#ifdef POPUP
    static struct item fixed[64];
    items = fixed;
    memset(fixed, 0, sizeof fixed);
    nitems = 0;
    return n > 64 ? 8 : 0;
#else
    free(items);
    nitems = 0;
    items = calloc(n + 1, sizeof *items);
    return items ? 0 : 8;
#endif
}

/** @brief The answer's structures as items: a name at the start, a word or two after, a text at the end
 * @param one a structure's size @param text where its text is, 0: none */
static int take_items(int n, int one, int kind, int text)
{
    int i, e;
    struct item *t;
    if (n > room_size / one) n = room_size / one;
#ifdef POPUP
    if (n > 64) n = 64;
#endif
    if ((e = make_items(n)) != 0) return e;
    for (i = 0, t = items; i < n; i++, t++) {
        char *p = room + i * one;
        strncpy(t->name, p, 16);
        t->kind = kind ? *(unsigned *)(p + kind) : 0;
        t->text = text ? text_at(room, room_size, *(unsigned long *)(p + text)) : "";
    }
    nitems = n;
    qsort(items, n, sizeof *items, by_name);
    return 0;
}

int list_shares(const char *server, struct item **list, int *n)
{
    unsigned words[2], size;
    int e = 0;
    for (size = 4096; size <= MOST_ROOM; size *= 2) {
        if ((e = need(size)) != 0) return e;
        words[0] = 1;
        words[1] = size;
        e = remote(server, 0, "WrLeh", "B13BWz", NULL, words, sizeof words, room, size);
        if (!is_short(e)) break;
    }
    if (e && !is_short(e)) return e;
    e = take_items(reply.w[0], 20, 14, 16);
    *list = items;
    *n = nitems;
    return e;
}

/* ---- NetBIOS: which computer keeps a workgroup's list ---- */

struct ncb {
    unsigned char command, result, session, number;
    char far *buffer;
    unsigned length;
    char to[16], name[16];
    unsigned char receive, send;
    void far *post;
    unsigned char adapter, done;
    char reserved[14];
};

static int netbios(struct ncb *n)
{
    point("", n);
    r.x.ax = 0x100;
    r.x.bx = FP_OFF(n);
    int86x(0x5C, &r, &r, &s);
    return n->result;
}

/** @brief Finds the computer that has a workgroup's name of the one who keeps the list.
 * @param adapter the first adapter to ask @param server gets "\\COMPUTER" @return the adapter, or -1 */
static int list_keeper(const char *group, int adapter, char *server)
{
    static struct ncb n;
    static struct { char head[58]; unsigned count; struct { char name[16]; unsigned char number, flags; } names[24]; } state;
    int i, k;
    if (!_dos_getvect(0x5C)) return -1;
    for (; adapter < 8; adapter++) {
        memset(&n, 0, sizeof n);
        n.command = 0x33;
        n.buffer = (char far *)&state;
        n.length = sizeof state;
        n.adapter = adapter;
        memset(n.to, ' ', 15);
        for (i = 0; group[i] && i < 15; i++) n.to[i] = toupper(group[i]);
        n.to[15] = 0x1D;
        n.name[0] = '*';
        memset(&state, 0, sizeof state);
        i = netbios(&n);
        if (i && i != 6) continue;      /* (6: there are more names than fit) */
        for (k = 0; k < state.count && k < 24; k++)
            if (!(state.names[k].flags & 0x80) && (state.names[k].name[15] == 0 || state.names[k].name[15] == 0x20)) {
                strcpy(server, "\\\\");
                strncat(server, state.names[k].name, 15);
                for (i = strlen(server); server[i - 1] == ' '; i--) ;
                server[i] = 0;
                return adapter;
            }
    }
    return -1;
}

/* ---- the same over IPX: everyone is asked at socket 0553h, the workgroup's master answers with who has its list
 * (the browser's messages 9 and 0Ah, as over NetBIOS) ---- */

static struct ecb {
    void far *link, far *event;
    volatile unsigned char busy, result;
    unsigned socket;
    char work[16];
    unsigned char next[6];
    unsigned pieces;
    void far *head;
    unsigned nhead;
    void far *data;
    unsigned n;
} ecb_out, ecb_in;
static struct { unsigned sum; unsigned char length[2], hops, kind, to[12], from[12]; } head_out, head_in;
static void (far *ipx_entry)(void);
extern unsigned ipx(unsigned what, unsigned ax, unsigned dx, void far *e);
#pragma aux ipx = "push bp" "call dword ptr ss:ipx_entry" "pop bp" "xor ah,ah" parm [bx] [ax] [dx] [es si] value [ax] modify [ax bx cx dx si di es];
extern unsigned ipx_open(void);         /* a socket that is free, 0: none */
#pragma aux ipx_open = "xor bx,bx" "xor ax,ax" "xor dx,dx" "push bp" "call dword ptr ss:ipx_entry" "pop bp" "or al,al" "jz good" "xor dx,dx" "good:" value [dx] modify [ax bx cx si di es];

static unsigned long clock_ticks(void) { return *(volatile unsigned long far *)MK_FP(0x40, 0x6C); }

static void ipx_block(struct ecb *e, unsigned socket, void far *head, void far *data, unsigned n)
{
    memset(e, 0, sizeof *e);
    e->socket = socket;
    e->pieces = 2;
    e->head = head;
    e->nhead = 30;
    e->data = data;
    e->n = n;
}

static void padded(char *to, const char *name)
{
    int i;
    for (i = 0; i < 15; i++) to[i] = *name ? toupper(*name++) : ' ';
    to[15] = 0;
}

static int list_keeper_ipx(const char *group, char *server)
{
    /* 32 bytes of nothing, FCh, 2 for the master, whom and who, a message block: a transaction with a mailslot */
    static char q[68 + 86 + 50], a[68 + 250], here[20];
    unsigned long from;
    unsigned socket;
    int i, t, found = 0;
    r.x.ax = 0x7A00;
    segread(&s);
    int86x(0x2F, &r, &r, &s);
    if (r.h.al != 0xFF) return 0;
    ipx_entry = MK_FP(s.es, r.x.di);
    if (computer_info(INFO_COMPUTER, here, sizeof here) || !(socket = ipx_open())) return 0;
    memset(q, 0, sizeof q);
    q[32] = 0xFC;
    q[33] = 2;
    padded(q + 36, group);
    padded(q + 52, here);
    memcpy(q + 68, "\xFFSMB\x25", 5);
    q[68 + 32] = 17;
    q[68 + 35] = 7;                     /* so much data; no answer; where they are; write, of the second class */
    q[68 + 43] = 2;
    q[68 + 53] = 86;
    q[68 + 55] = 7;
    q[68 + 57] = 86;
    q[68 + 59] = 3;
    q[68 + 61] = 1;
    q[68 + 63] = 1;
    q[68 + 65] = 2;
    q[68 + 67] = 50 + 17;               /* (as long as Microsoft's) */
    strcpy(q + 68 + 69, "\\MAILSLOT\\BROWSE");
    q[68 + 86] = 9;                     /* who has the list? two computers will do; a number that comes back */
    q[68 + 87] = 2;
    q[68 + 88] = 1;
    ipx_block(&ecb_in, socket, &head_in, a, sizeof a - 1);
    ipx(4, 0, 0, &ecb_in);
    for (t = 0; t < 3 && !found; t++) {
        memset(&head_out, 0, sizeof head_out);
        memset(head_out.to + 4, 0xFF, 6);
        head_out.to[10] = 5;
        head_out.to[11] = 0x53;
        head_out.kind = 0x14;
        ipx_block(&ecb_out, socket, &head_out, q, sizeof q);
        memset(ecb_out.next, 0xFF, 6);
        ipx(3, 0, 0, &ecb_out);
        for (from = clock_ticks(); clock_ticks() - from < 18 && !found; ) {
            ipx(10, 0, 0, NULL);
            if (ecb_in.busy) continue;
            i = (head_in.length[0] << 8 | head_in.length[1]) - 30;
            if (!ecb_in.result && i > 68 + 86 + 6 && a[32] == (char)0xFC && !memcmp(a + 68, "\xFFSMB\x25", 5)) {
                unsigned at = *(unsigned *)(a + 68 + 57);
                a[i < sizeof a ? i : sizeof a - 1] = 0;
                if (at < sizeof a - 68 - 24 && a[68 + at] == 0x0A && a[68 + at + 1]) {
                    sprintf(server, "\\\\%.15s", a + 68 + at + 6);
                    found = server[2] != 0;
                }
            }
            if (!found) {
                ipx_block(&ecb_in, socket, &head_in, a, sizeof a - 1);
                ipx(4, 0, 0, &ecb_in);
            }
        }
    }
    ipx(1, 0, socket, NULL);            /* (closed: nothing listens there any more) */
    return found;
}

int list_computers(const char *group, unsigned long kinds, struct item **list, int *n)
{
    static char server[20], asked[24];
    struct { unsigned level, size; unsigned long kinds; char group[16]; } words;
    int adapter, e = ERR_NO_LIST;
    unsigned size;
    memset(&words, 0, sizeof words);
    words.level = 1;
    words.kinds = kinds;
    strncpy(words.group, group, 15);
    strupr(words.group);
    *n = 0;
    for (adapter = 0; e && adapter < 9; adapter++) {    /* (the last is IPX) */
        if (adapter < 8 && (adapter = list_keeper(group, adapter, server)) < 0) adapter = 8;
        if (adapter == 8 && !list_keeper_ipx(group, server)) break;
        if (!strcmp(server, asked)) continue;           /* (the same one on another adapter) */
        strcpy(asked, server);
        for (size = 4096; size <= MOST_ROOM; size *= 2) {
            if (need(size)) return 8;
            words.size = size;
            e = remote(server, 104, "WrLehDz", "B16BBDz", NULL, &words, 8 + strlen(words.group) + 1, room, size);
            if (!is_short(e)) break;
        }
        if (is_short(e)) e = 0;
    }
    if (e) return e == ERR_NOT_SUPPORTED ? e : ERR_NO_LIST;
    e = take_items(reply.w[0], 26, 0, 22);
    *list = items;
    *n = nitems;
    return e;
}

int remote_clock(const char *server, struct clock *c)
{
    static struct {
        unsigned long since, ms;
        unsigned char hour, minute, second, hundredth;
        int zone;
        unsigned interval;
        unsigned char day, month;
        unsigned year;
        unsigned char weekday;
    } t;
    unsigned size = sizeof t;
    int e = remote(server, 91, "rL", "DDBBBBWWBBWB", NULL, &size, 2, &t, sizeof t);
    if (e) return e;
    c->year = t.year;
    c->month = t.month;
    c->day = t.day;
    c->hour = t.hour;
    c->minute = t.minute;
    c->second = t.second;
    c->hundredth = t.hundredth == 255 ? 0 : t.hundredth;
    if (c->month < 1 || c->month > 12 || c->day < 1 || c->day > 31 || c->hour > 23) return 58;
    return 0;
}

#ifndef POPUP
/* ---- domains: the formats are those of the CIFS logon draft (Leach and Naik, 1997) and of MS-RAP ---- */

/** @brief Asks in a domain which computer checks its logons.
 * @param user the one who logs on, or NULL: the domain's first computer is asked for
 * @param server gets "\\\\COMPUTER" */
int find_domain(const char *domain, const char *user, char *server)
{
    static char box[512], text[96], to[48], here[20];
    static struct { unsigned long ms; void far *text; } what;
    const char *mail = user ? "\\MAILSLOT\\TEMP\\NETLOGON" : "\\MAILSLOT\\NET\\GETDC000";
    char *p;
    int e, slot, i, n, found = 0;
    if ((e = computer_info(INFO_COMPUTER, here, sizeof here)) != 0) return e;
    point(mail, box);
    r.x.ax = 0x5F4D;
    r.x.bx = 128;                       /* the longest message, and the room for all */
    r.x.cx = sizeof box;
    if ((e = dos()) != 0) return e;
    slot = r.x.ax;
    sprintf(to, "\\\\%s\\MAILSLOT\\NET\\NETLOGON", domain);
    for (i = 0; i < 3 && !found; i++) {
        *(int *)text = user ? 0 : 7;
        p = strcpy(text + 2, here) + strlen(here) + 1;
        if (user) p = strcpy(p, user) + strlen(user) + 1;
        p = strcpy(p, mail) + strlen(mail) + 1;
        if (user) {                     /* how often it was asked, what we are */
            *p++ = i;
            *(int *)p = 1;
            *(int *)(p + 2) = -1;
            p += 4;
        }
        what.ms = 1000;
        what.text = text;
        point(to, &what);
        r.x.ax = 0x5F52;
        r.x.bx = 2;
        r.x.cx = p - text;
        r.x.dx = 1;
        if ((e = dos()) != 0) break;
        for (n = 0; n < 4 && !found; n++) {     /* (another's answer may come, too) */
            static char answer[132];
            memset(answer, 0, sizeof answer);
            point("", answer);
            r.x.ax = 0x5F50;
            r.x.bx = slot;
            r.x.cx = 1500;
            r.x.dx = 0;
            if (dos()) break;
            p = answer + 2;
            if (user ? *answer != 6 && *answer != 1 : *answer != 0x0C && *answer != 0x12) continue;
            if (!user && answer[1]) p--;                /* (the draft has one byte before the name) */
            while (*p == '\\') p++;
            if (!*p || strlen(p) > 15) continue;
            sprintf(server, "\\\\%s", p);
            found = 1;
        }
    }
    point("", "");
    r.x.ax = 0x5F4E;
    r.x.bx = slot;
    dos();
    return e ? e : found ? 0 : ERR_NO_SERVER;
}

/** @brief A logon is checked by a domain's computer: it knows our user from the session.
 * @param rights gets 0 guest, 1 user, 2 administrator */
int domain_logon(const char *server, const char *user, int *rights)
{
    static struct { unsigned level; char user[22], password[16], computer[16]; unsigned size, room; } words;
    static char answer[512];
    int e;
    memset(&words, 0, sizeof words);
    words.level = 1;
    strncpy(words.user, user, 20);
    if ((e = computer_info(INFO_COMPUTER, words.computer, sizeof words.computer)) != 0) return e;
    words.size = 54;
    words.room = sizeof answer;
    memset(answer, 0, sizeof answer);
    e = remote(server, 132, "OOWb54WrLh", "WB21BWDWWDDDDDDDzzzD", NULL, &words, sizeof words, answer, sizeof answer);
    *rights = *(int *)(answer + 24);
    return e ? e : *(int *)answer;
}

/** @brief The end of it, for the domain's records */
int domain_logoff(const char *server, const char *user)
{
    static struct { unsigned level; char user[22], computer[16]; unsigned size, room; } words;
    static char answer[16];
    memset(&words, 0, sizeof words);
    words.level = 1;
    strncpy(words.user, user, 20);
    computer_info(INFO_COMPUTER, words.computer, sizeof words.computer);
    words.size = 38;
    words.room = sizeof answer;
    return remote(server, 133, "OOWb38WrLh", "WDW", NULL, &words, sizeof words, answer, sizeof answer);
}

/** @brief A user's home directory, "" if there is none */
int home_directory(const char *server, const char *user, char *to, int size)
{
    static char words[32], answer[1024];
    char *p;
    int e;
    *to = 0;
    if (strlen(user) > 20) return 2202;
    p = strcpy(words, user) + strlen(user) + 1;
    *(int *)p = 11;
    *(int *)(p + 2) = sizeof answer - 1;
    memset(answer, 0, sizeof answer);
    e = remote(server, 56, "zWrLh", "B21BzzzWDDzzDDWWzWzDWb21W", NULL, words, p + 4 - words, answer, sizeof answer - 1);
    if (!e) strncat(to, text_at(answer, sizeof answer - 1, *(unsigned long *)(answer + 44)), size - 1);
    return e;
}
#endif

int remote_password(const char *server, const char *name, const char *old, const char *new)
{
    static char words[64];
    char *p = words;
    memset(words, 0, sizeof words);
    if (strlen(name) > 20) return 2202;
    p = strcpy(p, name) + strlen(name) + 1;
    strcpy(p, old);                     /* (16 bytes each, not encrypted) */
    strcpy(p + 16, new);
    *(int *)(p + 34) = strlen(new);
    return remote(server, 115, "zb16b16WW", "", NULL, words, p + 36 - words, NULL, 0);
}

/* ---- printers ---- */

#define QUEUE "B13BWWWzzzzzWN"          /* a queue: 44 bytes */
#define JOB "WB21BB16B10zWWzDDz"        /* a job in it: 74 bytes */

int list_queues(const char *server, const char *queue, int (*each)(const struct queue *, void *), void *with)
{
    static char words[40];
    unsigned size, at, count;
    int e = 0, k;
    struct queue q;
    for (size = 4096; size <= MOST_ROOM; size *= 2) {
        char *p = words;
        if ((e = need(size)) != 0) return e;
        if (queue) p = strcpy(p, queue) + strlen(queue) + 1;
        *(unsigned *)p = 2;
        *(unsigned *)(p + 2) = size;
        e = queue ? remote(server, 70, "zWrLh", QUEUE, JOB, words, p + 4 - words, room, size)
                  : remote(server, 69, "WrLeh", QUEUE, JOB, words, p + 4 - words, room, size);
        if (!is_short(e)) break;
    }
    if (e && !is_short(e)) return e == 124 && queue ? ERR_NO_QUEUE : e;
    count = queue ? 1 : reply.w[0];
    for (at = 0; count-- && at + 44 <= size; at += q.njobs * 74) {
        char *p = room + at;
        strncpy(q.name, p, 13);
        q.name[13] = 0;
        q.status = *(unsigned *)(p + 40);
        q.njobs = *(unsigned *)(p + 42);
        at += 44;
        if (q.njobs > (size - at) / 74) q.njobs = (size - at) / 74;
#ifdef POPUP
        {
            static struct job fixed[24];
            if (q.njobs > 24) q.njobs = 24;
            memset(fixed, 0, sizeof fixed);
            q.jobs = fixed;
        }
#else
        if ((q.jobs = calloc(q.njobs + 1, sizeof *q.jobs)) == NULL) return 8;
#endif
        for (k = 0; k < q.njobs; k++) {
            struct job *j = q.jobs + k;
            p = room + at + k * 74;
            j->number = *(unsigned *)p;
            strncpy(j->user, p + 2, 20);
            strncpy(j->notify, p + 24, 15);
            strncpy(j->kind, p + 40, 9);
            j->parameters = text_at(room, size, *(unsigned long *)(p + 50));
            j->status = *(unsigned *)(p + 56);
            j->size = *(unsigned long *)(p + 66);
            j->comment = text_at(room, size, *(unsigned long *)(p + 70));
        }
        e = each(&q, with);
#ifndef POPUP
        free(q.jobs);
#endif
        if (e) return 0;
    }
    return 0;
}

int job_change(const char *server, unsigned job, int function)
{
    return remote(server, function, "W", "", NULL, &job, 2, NULL, 0);
}
