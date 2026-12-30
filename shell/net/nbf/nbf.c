/**
 * @file nbf.c
 * @brief NETBEUI.EXE: NetBIOS's commands (INT 5Ch), its names, datagrams and
 * sessions in NetBIOS frames, over links of IEEE 802.2 (connections, modulo 128). Formats: IBM's
 * LAN Technical Reference. One frame at a time is on its way on a link, and it asks for its
 * acknowledgement at once.
 */
#include <dos.h>
#include <i86.h>
#include <string.h>
#include "nbf.h"

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))

u32 ticks;

/* NetBIOS's answers */
enum { OK = 0, BAD_LENGTH = 1, BAD_COMMAND = 3, TIMED_OUT = 5, INCOMPLETE = 6, BAD_SESSION = 8, NO_ROOM = 9, CLOSED = 0x0A, CANCELLED = 0x0B,
    HAS_NAME = 0x0D, NAMES_FULL = 0x0E, SESSIONS_FULL = 0x11, NOT_LISTENING = 0x12, BAD_NAME = 0x13, NO_ANSWER = 0x14, NO_SUCH_NAME = 0x15,
    IN_USE = 0x16, NAME_GONE = 0x17, BROKEN = 0x18, CONFLICT = 0x19, BUSY = 0x21, TOO_MANY = 0x22, BAD_ADAPTER = 0x23, WAS_DONE = 0x24, NOT_CANCELLED = 0x26, WAITS = 0xFF };

/* frames' kinds */
enum { F_GROUP = 0, F_NAME = 1, F_CONFLICT = 2, F_ASK_STATUS = 3, F_DATAGRAM = 8, F_BROADCAST = 9, F_WHERE = 0x0A, F_MINE = 0x0D, F_HERE = 0x0E, F_STATUS = 0x0F,
    F_ACK = 0x14, F_MIDDLE = 0x15, F_LAST = 0x16, F_CONFIRM = 0x17, F_END = 0x18, F_BEGIN = 0x19, F_NO_ROOM = 0x1A, F_GO_ON = 0x1B, F_CONTINUE = 0x1C, F_ALIVE = 0x1F };

/* ---- what there is ---- */

#define NAMES 18
static struct { u8 used, group, bad; char name[16]; } all_names[CARDS][NAMES];   /* its number is its place + 1 */
#define names all_names[lan]

#define ACTS 40
/* a command that waits for something */
static struct act { struct ncb far *n; u8 kind, left, lan; struct session *s; u32 due; u16 done, sequence; } acts[ACTS];
static u16 sequence;

#define LINKS 6
static struct link {
    u8 used, state, vs, vr, tries, out, their_busy, our_busy, idle, lan;       /* state: 1 asked for, 2 up; out: a frame is not acknowledged */
    u8 mac[6];
    u32 due;
    struct item *now;                   /* what is on its way */
} links[LINKS];
enum { L_ASKED = 1, L_UP = 2, L_SELF = 3 };     /* L_SELF: to this computer, without a cable */

#define SESSIONS 12
static struct session {
    u8 used, state, theirs, name, stopped, bad, lan;
    struct link *l;
    char remote[16];
    u16 most, number;                   /* data in one frame to them; the message's number */
    u8 in, in_last;                     /* frames that wait for a RECEIVE */
    struct act *sending;
    u16 answer_to;
    u32 due;
} sessions[SESSIONS];
enum { S_ASKING = 1, S_LINKING, S_BEGUN, S_EXPECTED, S_UP };

#define ITEMS 28
/* a frame for a link: its head from FFEFh on, and up to two pieces of data */
static struct item { u8 used; u32 from; struct link *l; struct session *s; u16 order; u8 h[14]; const u8 far *a, far *b; u16 na, nb; } items[ITEMS];

/* what has come in from programs */
#define LATER 32
static struct ncb far *later[LATER];
static volatile u8 later_in, later_out;

extern struct ncb far *posts[32];
extern volatile u16 nposts;

static u16 correlator;
static u8 opened[CARDS];

/* ---- commands end ---- */

static void complete(struct ncb far *n, u8 result)
{
    n->result = result;
    if (n->command & 0x80 && n->post) {
        n->done = result;
        disable();
        if (nposts < 32) posts[nposts++] = n;
        enable();
    } else
        n->done = result;
}

static struct act *wait_for(struct ncb far *n, u8 kind, struct session *s, u16 after)
{
    struct act *a;
    for (a = acts; a < acts + ACTS && a->n; a++) ;
    if (a == acts + ACTS) { complete(n, TOO_MANY); return 0; }
    a->n = n;
    a->kind = kind;
    a->lan = lan;
    a->s = s;
    a->done = 0;
    a->left = 0;
    a->due = after ? ticks + after : 0;
    a->sequence = ++sequence;
    return a;
}

static void end_act(struct act *a, u8 result)
{
    struct ncb far *n = a->n;
    a->n = 0;
    complete(n, result);
}

/** @brief A message has been acknowledged. 48h: then its second buffer waits for an answer. */
static void message_done(struct act *a)
{
    struct ncb far *n = a->n;
    if ((n->command & 0x7F) != 0x48) { end_act(a, OK); return; }
    n->length = W(n->to);
    n->buffer = *(u8 far * far *)(n->to + 2);
    if (!n->number) n->number = a->s->name;
    a->s = 0;
    a->kind = 16;
    a->done = 0;
    a->sequence = ++sequence;
}

/** @brief The oldest command of a kind for a session (or, without one, a name's number) on this adapter */
static struct act *oldest(u8 kind, struct session *s, int number)
{
    struct act *a, *best = 0;
    for (a = acts; a < acts + ACTS; a++)
        if (a->n && a->kind == kind && a->lan == lan && a->s == s && (number < 0 || a->n->number == number || a->n->number == 0xFF) &&
            (!best || (int)(a->sequence - best->sequence) < 0)) best = a;
    return best;
}

/* ---- names ---- */

static int name_far(const u8 far *a, const char *b) { int i; for (i = 0; i < 16; i++) if (a[i] != (u8)b[i]) return 0; return 1; }

/** @brief The number of a name of ours, 0: it is none */
static u8 number_of(const u8 far *name)
{
    u8 i;
    for (i = 0; i < NAMES; i++) if (names[i].used == 2 && name_far(name, names[i].name)) return i + 1;
    return 0;
}

/* sessions' numbers begin with 2, as Microsoft's do (1 works, too) */
static struct session *session_of(u8 number) { return number >= 2 && number < SESSIONS + 2 && sessions[number - 2].used && sessions[number - 2].lan == lan ? sessions + number - 2 : 0; }
static u8 number_of_session(struct session *s) { return s - sessions + 2; }

/* ---- frames without a link ---- */

static const u8 everybody[6] = { 3, 0, 0, 0, 0, 1 };
static u8 head[64];

static void unnumbered(const u8 *to, u8 what, u8 data1, u16 data2, u16 x, u16 r, const u8 far *dest, const u8 far *src, const u8 far *d, u16 n)
{
    memcpy(head, to, 6);
    memcpy(head + 6, my_mac, 6);
    head[14] = head[15] = 0xF0;
    head[16] = 3;
    W(head + 17) = 44;
    W(head + 19) = 0xEFFF;
    head[21] = what;
    head[22] = data1;
    W(head + 23) = data2;
    W(head + 25) = x;
    W(head + 27) = r;
    _fmemcpy(head + 29, dest, 16);
    _fmemcpy(head + 45, src, 16);
    if (what == F_HERE && !memcmp(to, my_mac, 6) || what == F_WHERE && number_of(dest)) {       /* (we call ourselves) */
        u8 f = frame_claim();
        if (f == 0xFF) return;
        memcpy(frames[f].d, head, 61);
        frames[f].d[12] = 0;
        frames[f].d[13] = 47;
        frames[f].length = 61;
        frame_put(f);
        return;
    }
    mac_send(head, 61, d, n, 0, 0);
}

/* ---- links ---- */

static void supervise(struct link *l, u8 ssap, u8 what, u8 second, int two)
{
    memcpy(head, l->mac, 6);
    memcpy(head + 6, my_mac, 6);
    head[14] = 0xF0;
    head[15] = ssap;
    head[16] = what;
    head[17] = second;
    mac_send(head, two ? 18 : 17, 0, 0, 0, 0);
}

/** @brief "I have had all before this number" @param final it answers a question */
static void ready(struct link *l, int final) { supervise(l, 0xF1, l->our_busy ? 5 : 1, l->vr << 1 | final, 1); }

static struct link *link_to(const u8 *mac)
{
    struct link *l, *free = 0;
    for (l = links; l < links + LINKS; l++) {
        if (l->used && l->lan == lan && !memcmp(l->mac, mac, 6)) return l;
        if (!l->used && !free) free = l;
    }
    if (free) {
        memset(free, 0, sizeof *free);
        free->used = 1;
        free->lan = lan;
        memcpy(free->mac, mac, 6);
        if (!memcmp(mac, my_mac, 6)) free->state = L_SELF;
    }
    return free;
}

/** @brief The frame that is next on a link */
static struct item *next_item(struct link *l)
{
    struct item *i, *best = 0;
    for (i = items; i < items + ITEMS; i++)
        if (i->used && i->l == l && ticks >= i->from && (!best || (int)(i->order - best->order) < 0)) best = i;
    return best;
}

static void put_out(struct link *l, struct item *i)
{
    memcpy(head, l->mac, 6);
    memcpy(head + 6, my_mac, 6);
    head[14] = head[15] = 0xF0;
    head[16] = l->vs << 1;
    head[17] = l->vr << 1 | 1;          /* (the acknowledgement at once, please) */
    memcpy(head + 18, i->h, 14);
    mac_send(head, 32, i->a, i->na, i->b, i->nb);
    l->due = ticks + 8;
}

static int numbered(struct link *l, u8 fn);

/** @brief The link to ourselves: what would go out comes in */
static void pump_self(struct link *l)
{
    struct item *i;
    struct frame *f;
    u8 n;
    while ((i = next_item(l)) != 0) {
        if (frames_left() < 3 || (n = frame_claim()) == 0xFF) return;
        f = frames + n;
        memcpy(f->d + 18, i->h, 14);
        _fmemcpy(f->d + 32, i->a, i->na);
        _fmemcpy(f->d + 32 + i->na, i->b, i->nb);
        f->length = 32 + i->na + i->nb;
        i->used = 0;
        again = 1;                      /* (it may have made room for more) */
        if (!numbered(l, n)) { frame_free(n); i->used = 1; return; }
    }
}

static void pump(struct link *l)
{
    struct item *i;
    if (l->state == L_SELF) { pump_self(l); return; }
    if (l->state != L_UP || l->out || l->their_busy || !(i = next_item(l))) return;
    l->out = 1;
    l->now = i;
    l->tries = 0;
    put_out(l, i);
}

static void link_lost(struct link *l);

/** @brief They have had all before this number. */
static void had(struct link *l, u8 number)
{
    if (l->out && number == ((l->vs + 1) & 127)) {
        l->vs = number;
        l->out = 0;
        l->now->used = 0;
    }
}

static struct item *new_item(struct link *l, struct session *s, u8 what, u8 data1, u16 data2, u16 x, u16 r)
{
    static u16 order;
    struct item *i;
    for (i = items; i < items + ITEMS && i->used; i++) ;
    if (i == items + ITEMS) return 0;
    memset(i, 0, sizeof *i);
    i->used = 1;
    i->l = l;
    i->s = s;
    i->order = ++order;
    W(i->h) = 14;
    W(i->h + 2) = 0xEFFF;
    i->h[4] = what;
    i->h[5] = data1;
    W(i->h + 6) = data2;
    W(i->h + 8) = x;
    W(i->h + 10) = r;
    i->h[12] = s->theirs;
    i->h[13] = number_of_session(s);
    if (what == F_END) i->from = ticks + 1;     /* (theirs may be on its way: then ours is not needed) */
    return i;
}

/* ---- sessions ---- */

/** @brief A session is no more: what waits for it ends with this. */
static void session_ends(struct session *s, u8 result)
{
    struct act *a;
    struct item *i;
    struct link *l = s->l;
    u8 n = number_of_session(s), f;
    for (a = acts; a < acts + ACTS; a++) if (a->n && a->s == s) end_act(a, result);
    while ((f = s->in) != 0xFF) { s->in = frames[f].next; frame_free(f); }
    for (i = items; i < items + ITEMS; i++)
        if (i->used && i->s == s && i->h[4] != F_END && !(l && l->out && i == l->now)) i->used = 0;
    s->used = 0;
    /* (a RECEIVE ANY hears of it, too) */
    if (s->state == S_UP && result != OK && (a = oldest(16, 0, s->name)) != 0) {
        a->n->session = n;
        a->n->number = s->name;
        a->n->length = 0;
        end_act(a, result);
    }
    if (l) l->idle = 0;
}

static struct session *new_session(u8 name)
{
    static u8 last_one = SESSIONS - 1;
    struct session *s;
    int i;
    /* a number comes again as late as possible: the other side's goodbye to the last session with it may
     * still be on its way, and would end the new one */
    for (i = 0; i < SESSIONS; i++) {
        last_one = last_one + 1 == SESSIONS ? 0 : last_one + 1;
        if (!sessions[last_one].used) break;
    }
    if (i == SESSIONS) return 0;
    s = sessions + last_one;
    memset(s, 0, sizeof *s);
    s->used = 1;
    s->lan = lan;
    s->name = name;
    s->in = s->in_last = 0xFF;
    s->most = 1482;
    return s;
}

static void link_lost(struct link *l)
{
    struct session *s;
    struct item *i;
    for (s = sessions; s < sessions + SESSIONS; s++) if (s->used && s->l == l) session_ends(s, s->state == S_UP ? BROKEN : NO_ANSWER);
    for (i = items; i < items + ITEMS; i++) if (i->l == l) i->used = 0;
    l->used = 0;
}

/** @brief The next frames of the message a session sends */
static void go_on(struct session *s)
{
    struct act *a = s->sending;
    struct ncb far *n;
    struct item *i;
    u16 n1, n2, at, most;
    const u8 far *p2;
    u32 all;
    int k, waiting = 0;
    if (s->state != S_UP || s->stopped) return;
    if (!a) {
        if (!(a = oldest(14, s, -1))) return;
        s->sending = a;
        s->number++;
        if (!s->number) s->number = 1;
        a->done = 0;
        a->left = 0;
    }
    if (a->left) return;                /* (all is on its way: the acknowledgement is waited for) */
    n = a->n;
    n1 = n->length;
    p2 = 0;
    n2 = 0;
    if ((n->command & 0x7F) == 0x17 || (n->command & 0x7F) == 0x72) { n2 = W(n->to); p2 = *(u8 far * far *)(n->to + 2); }
    all = (u32)n1 + n2;
    for (k = 0; k < ITEMS; k++) if (items[k].used && items[k].s == s) waiting++;
    while (waiting < 3 && !a->left) {
        at = a->done;
        most = s->most;
        if (all - at <= most) most = (u16)(all - at);
        if (!(i = new_item(s->l, s, at + (u32)most == all ? F_LAST : F_MIDDLE, 0, 0, 0, s->number))) return;
        if (at < n1) {
            i->a = n->buffer + at;
            i->na = n1 - at < most ? n1 - at : most;
            if (i->na < most) { i->b = p2; i->nb = most - i->na; }
        } else { i->a = p2 + (at - n1); i->na = most; }
        a->done += most;
        if (a->done == all) a->left = 1;
        waiting++;
    }
}

/** @brief What has come for a session goes to who waits for it. */
static void deliver(struct session *s)
{
    struct act *a;
    struct frame *f;
    u16 n, room, start;
    int last;
    while (s->in != 0xFF) {
        f = frames + s->in;
        if (!(a = oldest(15, s, -1)) && !(a = oldest(16, 0, s->name))) {
            return;
        }
        a->n->session = number_of_session(s);
        a->n->number = s->name;
        start = 32 + f->at;
        n = f->length - start;
        room = a->n->length - a->done;
        last = f->d[18 + 4] == F_LAST;
        if (n > room) n = room;
        _fmemcpy(a->n->buffer + a->done, f->d + start, n);
        a->done += n;
        f->at += n;
        if (32 + f->at < f->length) {   /* the buffer is full: the rest is for the next one */
            a->n->length = a->done;
            end_act(a, INCOMPLETE);
            continue;
        }
        if (last) {
            new_item(s->l, s, F_ACK, 0, 0, W(f->d + 18 + 10), 0);
            a->n->length = a->done;
        }
        n = s->in;
        s->in = f->next;
        if (s->in == 0xFF) s->in_last = 0xFF;
        frame_free((u8)n);
        if (last) end_act(a, OK);
        else if (a->kind == 16) {       /* (the rest of the message is for the same command) */
            a->kind = 15;
            a->s = s;
        }
    }
    if (s->l && s->l->our_busy && frames_left() > 3) {
        s->l->our_busy = 0;
        supervise(s->l, 0xF0, 9, s->l->vr << 1, 1);     /* go on from there */
    }
}

/** @brief A session's frame. @return 0: there is no room for it now */
static int numbered(struct link *l, u8 fn)
{
    struct frame *f = frames + fn;
    u8 *h = f->d + 18, what = h[4];
    struct session *s = session_of(h[12]);
    struct act *a;
    if (f->length < 32 || W(h + 2) != 0xEFFF) { frame_free(fn); return 1; }
    if (what == F_END) {
        struct item *i;
        for (i = items; i < items + ITEMS; i++)
            if (i->used && i->l == l && i->h[4] == F_END && i->h[12] == h[13] && !(l->out && l->now == i)) i->used = 0;
    }
    if (!s || s->l != l || (s->state == S_UP && s->theirs != h[13])) { frame_free(fn); return 1; }
    switch (what) {
    case F_MIDDLE: case F_LAST:
        if (s->state != S_UP) break;
        if (h[5] & 8 && what == F_LAST && s->sending && W(h + 8) == s->number && s->sending->left) {   /* (it acknowledges as well) */
            a = s->sending;
            s->sending = 0;
            message_done(a);
        }
        if (frames_left() < 2 && s->in != 0xFF) return 0;
        f->at = 0;
        f->next = 0xFF;
        if (s->in == 0xFF) s->in = fn; else frames[s->in_last].next = fn;
        s->in_last = fn;
        deliver(s);
        return 1;
    case F_ACK:
        if ((a = s->sending) != 0 && W(h + 8) == s->number) { s->sending = 0; message_done(a); }
        break;
    case F_NO_ROOM:                     /* nobody receives there: they have so much of it */
        s->stopped = 1;
        break;
    case F_GO_ON:
        s->stopped = 0;
        if (s->sending) { s->sending->done = W(h + 6); s->sending->left = 0; }
        break;
    case F_CONTINUE: break;
    case F_BEGIN:                       /* they have found our LISTEN */
        if (s->state != S_EXPECTED) break;
        s->theirs = h[13];
        if (W(h + 6) >= 64 && W(h + 6) < s->most) s->most = W(h + 6);
        new_item(l, s, F_CONFIRM, 1, 1482, W(h + 10), 0);
        s->state = S_UP;
        if ((a = oldest(11, s, -1)) != 0) {
            a->n->session = number_of_session(s);
            _fmemcpy(a->n->to, s->remote, 16);
            end_act(a, OK);
        }
        break;
    case F_CONFIRM:
        if (s->state != S_BEGUN) break;
        if (W(h + 6) >= 64 && W(h + 6) < s->most) s->most = W(h + 6);
        s->state = S_UP;
        if ((a = oldest(10, s, -1)) != 0) { a->n->session = number_of_session(s); end_act(a, OK); }
        break;
    case F_END:
        session_ends(s, CLOSED);
    }
    frame_free(fn);
    return 1;
}

/** @brief The link a session waits for is there. */
static void link_up(struct link *l)
{
    struct session *s;
    l->state = L_UP;
    l->vs = l->vr = l->out = l->tries = l->their_busy = l->our_busy = 0;
    for (s = sessions; s < sessions + SESSIONS; s++)
        if (s->used && s->l == l && s->state == S_LINKING) {
            new_item(l, s, F_BEGIN, 0x0F, 1482, s->answer_to, ++correlator);
            s->state = S_BEGUN;
            s->due = ticks + 180;
        }
}

static void on_link(u8 fn)
{
    struct frame *f = frames + fn;
    u8 *d = f->d, control = d[16], second = d[17], response = d[15] & 1;
    struct link *l;
    static u8 mac[6];
    memcpy(mac, d + 6, 6);
    for (l = links; l < links + LINKS && !(l->used && l->lan == lan && !memcmp(l->mac, mac, 6)); l++) ;
    if (l == links + LINKS) l = 0;
    if ((control & 3) == 3) {
        u8 poll = control & 0x10;
        switch (control & 0xEF) {
        case 0x6F:                      /* a link is asked for */
            if (!l) l = link_to(mac);
            if (!l) break;
            if (l->state == L_UP) {     /* (a new beginning: the old sessions are no more) */
                struct session *s;
                for (s = sessions; s < sessions + SESSIONS; s++) if (s->used && s->l == l && s->state == S_UP) session_ends(s, BROKEN);
            }
            supervise(l, 0xF1, 0x63 | poll, 0, 0);
            link_up(l);
            break;
        case 0x63:
            if (!l || l->state != L_ASKED) break;
            link_up(l);
            /* "Are you ready?", and nothing else before the answer: Windows for Workgroups's NetBEUI
             * takes the link for one of its own calls when a session's frame is the first on it */
            l->their_busy = 1;
            supervise(l, 0xF0, 1, 1, 1);
            break;
        case 0x43:
            if (l) { supervise(l, 0xF1, 0x63 | poll, 0, 0); link_lost(l); }
            break;
        case 0x0F: case 0x87: if (l) link_lost(l); break;
        }
        frame_free(fn);
        return;
    }
    if (!l || l->state != L_UP || f->length < 18) { frame_free(fn); return; }
    had(l, second >> 1);
    if (control & 1) {                  /* ready, not ready, once more */
        l->their_busy = control == 5;
        if (l->out && (control == 9 || response && second & 1) && second >> 1 == l->vs) {       /* they have not had it */
            if (++l->tries <= link_tries) put_out(l, l->now);
        }
        if (second & 1 && !response) ready(l, 1);
        frame_free(fn);
        return;
    }
    if (control >> 1 != l->vr) {
        if (((control >> 1) - l->vr & 127) < 64 && !l->our_busy) supervise(l, 0xF1, 9, l->vr << 1 | second & 1, 1);
        else ready(l, second & 1);
        frame_free(fn);
        return;
    }
    if (f->length < 18 + 14 || W(d + 18 + 6 - 6) != 14) { frame_free(fn); l->vr = l->vr + 1 & 127; ready(l, second & 1); return; }
    /* (802.3 fills short frames up: the length field says how much there is) */
    {
        u16 n = (d[12] << 8 | d[13]) + 14;
        if (n < f->length) f->length = n;
    }
    if (numbered(l, fn)) l->vr = l->vr + 1 & 127;
    else { l->our_busy = 1; frame_free(fn); }
    ready(l, second & 1);
}

/* ---- names, datagrams, state: frames for all ---- */

static struct { u8 address[6], version[4]; u16 minutes, counters1[4]; u32 sent, received; u16 counters2[2]; u8 reserved[8]; u16 free, ncbs, most, more[2], sessions, set, most_sessions, largest, count;
    struct { char name[16]; u8 number, flags; } n[NAMES]; } state;
static u32 nsent[CARDS], nreceived[CARDS];

static u16 make_state(void)
{
    int i, k = 0;
    struct act *a;
    struct session *s;
    memset(&state, 0, sizeof state);
    memcpy(state.address, my_mac, 6);
    state.version[0] = 2;
    state.version[2] = 0xFF;
    state.version[3] = 0x22;
    state.minutes = (u16)(ticks / 1092);
    state.sent = nsent[lan];
    state.received = nreceived[lan];
    state.ncbs = state.most = state.free = ACTS;
    for (a = acts; a < acts + ACTS; a++) if (a->n && a->lan == lan) state.free--;
    state.set = state.most_sessions = SESSIONS;
    for (s = sessions; s < sessions + SESSIONS; s++) if (s->used && s->lan == lan) state.sessions++;
    state.largest = 1482;
    for (i = 1; i < NAMES; i++)
        if (names[i].used == 2) {
            memcpy(state.n[k].name, names[i].name, 16);
            state.n[k].number = i + 1;
            state.n[k++].flags = names[i].group ? 0x84 : 4;
        }
    state.count = k;
    return 60 + k * 18;
}

/** @brief A datagram for a name of ours. @param broadcast 1: for all */
static void datagram(const u8 far *dest, const u8 far *from, const u8 far *d, u16 n, int broadcast)
{
    struct act *a, *next;
    u8 mine = broadcast ? 0xFF : number_of(dest);
    u16 limit = sequence;
    int any = broadcast;
    if (!mine) return;
again_any:                              /* (first who asks for this name, then who takes any) */
    for (a = acts; a < acts + ACTS; a = next) {
        next = a + 1;
        if (!a->n || a->lan != lan || (int)(a->sequence - limit) > 0 || a->kind != (broadcast ? 23 : 21) || !broadcast && a->n->number != (any ? 0xFF : mine)) continue;
        _fmemcpy(a->n->to, from, 16);
        if (!broadcast) a->n->number = mine;
        if (n > a->n->length) { _fmemcpy(a->n->buffer, d, a->n->length); end_act(a, INCOMPLETE); }
        else { _fmemcpy(a->n->buffer, d, n); a->n->length = n; end_act(a, OK); }
        if (!broadcast) return;         /* (one of them gets it) */
    }
    if (!any) { any = 1; goto again_any; }
}

static void for_all(u8 fn)
{
    struct frame *f = frames + fn;
    u8 *h = f->d + 17, what = h[4], n;
    static u8 mac[6];
    struct act *a;
    struct session *s;
    u16 length = (f->d[12] << 8 | f->d[13]) + 14;
    if (length < f->length) f->length = length;
    memcpy(mac, f->d + 6, 6);
    if (f->length < 61 || W(h + 2) != 0xEFFF || !memcmp(mac, my_mac, 6) && what != F_WHERE && what != F_HERE) return;
    switch (what) {
    case F_GROUP: case F_NAME:          /* may somebody have this name? */
        if ((n = number_of(h + 28)) != 0 && (what == F_NAME || !names[n - 1].group)) unnumbered(mac, F_MINE, 0, 0, W(h + 10), 0, h + 28, h + 28, 0, 0);
        break;
    case F_MINE:
        for (a = acts; a < acts + ACTS; a++)
            if (a->n && a->kind == 30 && a->lan == lan && name_far(h + 12, names[a->n->number - 1].name)) {
                names[a->n->number - 1].used = 0;
                end_act(a, IN_USE);
            }
        break;
    case F_WHERE:                       /* where is this name? with a number: a session is wanted */
        if (!(n = number_of(h + 12))) break;
        if (!h[6]) { unnumbered(mac, F_HERE, 0, 0, W(h + 10), 0, h + 28, h + 12, 0, 0); break; }
        for (s = sessions; s < sessions + SESSIONS; s++)        /* (asked again?) */
            if (s->used && s->lan == lan && s->state == S_EXPECTED && s->theirs == h[6] && name_far(h + 28, s->remote)) break;
        if (s == sessions + SESSIONS) {
            struct act *best = 0;
            for (a = acts; a < acts + ACTS; a++)
                if (a->n && a->kind == 11 && a->lan == lan && !a->s && a->n->number == n && (a->n->to[0] == '*' || !_fmemcmp(a->n->to, h + 28, 16)) &&
                    (!best || (int)(a->sequence - best->sequence) < 0)) best = a;
            if (!best) { unnumbered(mac, F_HERE, 0, 0, W(h + 10), 0, h + 28, h + 12, 0, 0); break; }
            if (!(s = new_session(n))) { unnumbered(mac, F_HERE, 0, 0xFF, W(h + 10), 0, h + 28, h + 12, 0, 0); break; }
            if (!(s->l = link_to(mac))) { s->used = 0; break; }
            s->state = S_EXPECTED;
            s->theirs = h[6];
            s->due = ticks + 180;
            _fmemcpy(s->remote, h + 28, 16);
            best->s = s;
            best->due = 0;
        }
        unnumbered(mac, F_HERE, 0, number_of_session(s), W(h + 10), ++correlator, h + 28, h + 12, 0, 0);
        break;
    case F_HERE:
        for (s = sessions; s < sessions + SESSIONS; s++)
            if (s->used && s->lan == lan && s->state == S_ASKING && W(h + 8) == s->number && name_far(h + 28, s->remote)) {
                if (!h[6] || h[6] == 0xFF) { s->bad = h[6] ? SESSIONS_FULL : NOT_LISTENING; break; }    /* (another adapter may do better) */
                if (!(s->l = link_to(mac))) { session_ends(s, NO_ROOM); break; }
                s->theirs = h[6];
                s->answer_to = W(h + 10);
                s->state = S_LINKING;
                s->due = ticks + 180;
                if (s->l->state >= L_UP) {
                    new_item(s->l, s, F_BEGIN, 0x0F, 1482, s->answer_to, ++correlator);
                    s->state = S_BEGUN;
                } else if (!s->l->state) {
                    s->l->state = L_ASKED;
                    s->l->tries = 0;
                    s->l->due = ticks + 9;
                    supervise(s->l, 0xF0, 0x7F, 0, 0);
                }
                break;
            }
        break;
    case F_ASK_STATUS:
        if (number_of(h + 12)) {
            u16 k = make_state();
            unnumbered(mac, F_STATUS, 1, k, W(h + 10), 0, h + 28, h + 12, (u8 far *)&state, k);
        }
        break;
    case F_STATUS:
        for (a = acts; a < acts + ACTS; a++)
            if (a->n && a->kind == 33 && a->done == W(h + 8)) {
                n = 0;
                length = f->length - 61;
                if (length > a->n->length) { length = a->n->length; n = 1; }
                _fmemcpy(a->n->buffer, f->d + 61, length);
                a->n->length = length;
                end_act(a, n ? INCOMPLETE : OK);
                break;
            }
        break;
    case F_DATAGRAM: datagram(h + 12, h + 28, f->d + 61, f->length - 61, 0); break;
    case F_BROADCAST: datagram(h + 12, h + 28, f->d + 61, f->length - 61, 1); break;
    }
}

/* ---- commands ---- */

static u8 own_name[16];

/** @brief A command begins. */
static void command(struct ncb far *n)
{
    u8 what = n->command & 0x7F, i;
    struct session *s;
    struct act *a;
    static u8 local[16];
    if (!opened[lan]) {
        if (mac_open()) { complete(n, 0x40); return; }
        opened[lan] = 1;
        memset(names, 0, sizeof names);
        names[0].used = 2;
        memcpy(names[0].name + 10, my_mac, 6);
    }
    nsent[lan]++;
    switch (what) {
    case 0x32: complete(n, OK); return; /* (its pools are what they are) */
    case 0x70: complete(n, OK); return;
    case 0x30: case 0x36:
        if (!n->name[0] || n->name[0] == '*') { complete(n, NO_SUCH_NAME); return; }
        for (i = 0; i < NAMES; i++) if (names[i].used && name_far(n->name, names[i].name)) { complete(n, HAS_NAME); return; }
        for (i = 1; i < NAMES && names[i].used; i++) ;
        if (i == NAMES) { complete(n, NAMES_FULL); return; }
        if (!(a = wait_for(n, 30, 0, ask_every))) return;
        names[i].used = 1;
        names[i].group = what == 0x36;
        _fmemcpy(names[i].name, n->name, 16);
        n->number = i + 1;
        a->left = (u8)ask_again;                    /* nobody says no in all that time: then it is ours */
        a->done = ++correlator;
        unnumbered(everybody, what == 0x36 ? F_GROUP : F_NAME, 0, 0, 0, a->done, own_name, n->name, 0, 0);
        return;
    case 0x31:
        i = number_of(n->name);
        if (i < 2) { complete(n, NO_SUCH_NAME); return; }
        for (s = sessions; s < sessions + SESSIONS; s++) if (s->used && s->lan == lan && s->name == i && s->state == S_UP) { complete(n, 0x0F); return; }
        for (a = acts; a < acts + ACTS; a++) if (a->n && a->lan == lan && a->kind != 14 && a->n->number == i) end_act(a, NAME_GONE);
        names[i - 1].used = 0;
        complete(n, OK);
        return;
    case 0x10:
        if (!(i = number_of(n->name))) { complete(n, NO_SUCH_NAME); return; }
        if (!(s = new_session(i))) { complete(n, SESSIONS_FULL); return; }
        s->state = S_ASKING;
        s->number = ++correlator;
        _fmemcpy(s->remote, n->to, 16);
        if (!(a = wait_for(n, 10, s, ask_every))) { s->used = 0; return; }
        a->left = (u8)ask_again;
        n->number = i;
        unnumbered(everybody, F_WHERE, 0, number_of_session(s), 0, s->number, n->to, n->name, 0, 0);
        return;
    case 0x11:
        if (!(i = number_of(n->name))) { complete(n, NO_SUCH_NAME); return; }
        n->number = i;
        wait_for(n, 11, 0, 0);
        return;
    case 0x12:
        if (!(s = session_of(n->session))) { complete(n, BAD_SESSION); return; }
        if (s->state == S_UP) new_item(s->l, s, F_END, 0, 0, 0, 0);
        session_ends(s, CLOSED);
        complete(n, OK);
        return;
    case 0x14: case 0x17: case 0x71: case 0x72: case 0x48:
        if (!(s = session_of(n->session)) || s->state != S_UP) { complete(n, BAD_SESSION); return; }
        wait_for(n, 14, s, 0);
        go_on(s);
        return;
    case 0x15:
        if (!(s = session_of(n->session)) || s->state != S_UP) { complete(n, BAD_SESSION); return; }
        if (wait_for(n, 15, s, n->receive * 9)) deliver(s);
        return;
    case 0x16:
        if (n->number != 0xFF && (n->number < 1 || n->number > NAMES || names[n->number - 1].used != 2)) { complete(n, BAD_NAME); return; }
        if (!wait_for(n, 16, 0, 0)) return;
        for (s = sessions; s < sessions + SESSIONS; s++) if (s->used && s->lan == lan && s->in != 0xFF) deliver(s);
        return;
    case 0x20: case 0x22:
        if (n->number < 1 || n->number > NAMES || names[n->number - 1].used != 2) { complete(n, BAD_NAME); return; }
        if (n->length > 512) { complete(n, BAD_LENGTH); return; }
        memcpy(local, names[n->number - 1].name, 16);
        unnumbered(everybody, what == 0x20 ? F_DATAGRAM : F_BROADCAST, 0, 0, 0, 0, what == 0x20 ? n->to : own_name, local, n->buffer, n->length);
        datagram(n->to, local, n->buffer, n->length, what == 0x22);     /* (whoever waits for it here has it, too) */
        complete(n, OK);
        return;
    case 0x21: case 0x23:
        if (n->number != 0xFF && (n->number < 1 || n->number > NAMES || names[n->number - 1].used != 2)) { complete(n, BAD_NAME); return; }
        wait_for(n, what == 0x21 ? 21 : 23, 0, 0);
        return;
    case 0x33:
        if (n->length < 60) { complete(n, BAD_LENGTH); return; }
        if (n->to[0] == '*' || number_of(n->to)) {
            u16 k = make_state();
            u8 e = OK;
            if (k > n->length) { k = n->length; e = INCOMPLETE; }
            _fmemcpy(n->buffer, &state, k);
            n->length = k;
            complete(n, e);
            return;
        }
        if (!(a = wait_for(n, 33, 0, ask_every))) return;
        a->left = (u8)ask_again;
        a->done = ++correlator;
        unnumbered(everybody, F_ASK_STATUS, 1, n->length, 0, a->done, n->to, names[0].name, 0, 0);
        return;
    case 0x34: {                        /* sessions of a name: number, how many, RECEIVE DATAGRAMs, RECEIVE ANYs; 36 bytes each */
        u8 far *p = n->buffer;
        u16 room = n->length, k = 4;
        if (room < 4) { complete(n, BAD_LENGTH); return; }
        i = n->name[0] == '*' ? 0xFF : number_of(n->name);
        if (!i) { complete(n, NO_SUCH_NAME); return; }
        p[0] = i;
        p[1] = p[2] = p[3] = 0;
        for (a = acts; a < acts + ACTS; a++) if (a->n && a->lan == lan && (i == 0xFF || a->n->number == i)) { p[2] += a->kind == 21; p[3] += a->kind == 16; }
        for (s = sessions; s < sessions + SESSIONS; s++) {
            if (!s->used || s->lan != lan || i != 0xFF && s->name != i) continue;
            p[1]++;
            if (k + 36 > room) continue;
            p[k] = number_of_session(s);
            p[k + 1] = s->state == S_UP ? 3 : s->state == S_EXPECTED ? 1 : 2;
            memcpy(local, names[s->name - 1].name, 16);
            _fmemcpy(p + k + 2, local, 16);
            _fmemcpy(p + k + 18, s->remote, 16);
            p[k + 34] = oldest(15, s, -1) != 0;
            p[k + 35] = oldest(14, s, -1) != 0;
            k += 36;
        }
        n->length = k;
        complete(n, p[1] * 36 + 4 > room ? INCOMPLETE : OK);
        return;
    }
    case 0x35: {
        struct ncb far *o = (struct ncb far *)n->buffer;
        for (a = acts; a < acts + ACTS && a->n != o; a++) ;
        if (a == acts + ACTS) { complete(n, o->done == 0xFF ? NOT_CANCELLED : WAS_DONE); return; }
        s = a->s;
        lan = a->lan;
        if (a->kind == 30) names[o->number - 1].used = 0;
        a->n = 0;
        if (s && (a->kind == 14 || a->kind == 10 || a->kind == 11)) {   /* (a half sent message ends its session) */
            if (s->state == S_UP) new_item(s->l, s, F_END, 0, 1, 0, 0);
            session_ends(s, BROKEN);
        }
        complete(o, CANCELLED);
        complete(n, OK);
        return;
    }
    }
    complete(n, BAD_COMMAND);
}

/** @brief A command block has been given to INT 5Ch: it is looked at at once, and done by work(). @param busy somebody is at work
 * @return 0xFF: it is for another adapter */
u8 submit(struct ncb far *n, u8 at_work)
{
    u8 what = n->command & 0x7F, i = n->adapter == 0xFF ? 0 : n->adapter;
    if (n->command <= 3 || i < lana_base || i - lana_base >= (lans ? lans : 1)) return 0xFF;
    n->result = n->done = 0xFF;
    if (!bound) { n->result = n->done = 0x34; return 0; }
    if (what == 0x7F || (n->command == 0xB2 || n->command == 0xB5)) { n->result = n->done = 3; return 0; }
    if (at_work && !(n->command & 0x80)) { n->result = n->done = BUSY; return 0; }
    disable();
    i = later_in + 1 & LATER - 1;
    if (i == later_out) { n->result = n->done = TOO_MANY; i = 0xFF; }
    else { later[later_in] = n; later_in = i; }
    enable();
    return 0;
}

/* ---- the clock ---- */

static void clock(void)
{
    struct act *a;
    struct link *l;
    struct session *s;
    for (a = acts; a < acts + ACTS; a++) {
        if (!a->n || !a->due || ticks < a->due) continue;
        a->due = ticks + ask_every;
        lan = a->lan;
        switch (a->kind) {
        case 30:
            if (a->left--) { unnumbered(everybody, names[a->n->number - 1].group ? F_GROUP : F_NAME, 0, 0, 0, a->done, own_name, a->n->name, 0, 0); break; }
            names[a->n->number - 1].used = 2;
            end_act(a, OK);
            break;
        case 33:
            if (a->left--) unnumbered(everybody, F_ASK_STATUS, 1, a->n->length, 0, a->done, a->n->to, names[0].name, 0, 0);
            else end_act(a, TIMED_OUT);
            break;
        case 10:
            s = a->s;
            if (s->state != S_ASKING) { a->due = 0; break; }
            if (s->bad || !a->left--) { session_ends(s, s->bad ? s->bad : NO_ANSWER); break; }
            unnumbered(everybody, F_WHERE, 0, number_of_session(s), 0, s->number, a->n->to, a->n->name, 0, 0);
            break;
        case 15: end_act(a, TIMED_OUT); break;
        default: a->due = 0;
        }
    }
    for (s = sessions; s < sessions + SESSIONS; s++)
        if (s->used && s->due && s->state != S_UP && s->state != S_ASKING && ticks > s->due) { lan = s->lan; session_ends(s, NO_ANSWER); }
    for (l = links; l < links + LINKS; l++) {
        if (!l->used) continue;
        lan = l->lan;
        if (l->state == L_ASKED && ticks >= l->due) {
            if (++l->tries > link_tries) { link_lost(l); continue; }
            l->due = ticks + 9;
            supervise(l, 0xF0, 0x7F, 0, 0);
        } else if (l->state == L_UP && l->out && ticks >= l->due) {
            if (++l->tries > link_tries) { link_lost(l); continue; }
            if (l->their_busy) { supervise(l, 0xF0, 1, l->vr << 1 | 1, 1); l->due = ticks + 9; }
            else put_out(l, l->now);
        } else if (l->state == L_UP && l->their_busy && !(ticks % 9)) supervise(l, 0xF0, 1, l->vr << 1 | 1, 1);
        if (l->state == L_UP && !l->out) {      /* nobody needs it any more? */
            for (s = sessions; s < sessions + SESSIONS && !(s->used && s->l == l); s++) ;
            if (s < sessions + SESSIONS || next_item(l)) l->idle = 0;
            else if (++l->idle > 90) { supervise(l, 0xF0, 0x53, 0, 0); l->used = 0; }
        }
    }
}

/** @brief Everything there is to do: called by go(), one at a time */
void work(void)
{
    struct link *l;
    struct session *s;
    u8 n;
    if (tick_due) { n = tick_due; tick_due = 0; ticks += n; clock(); }
    while (later_out != later_in) {
        struct ncb far *b = later[later_out];
        later_out = later_out + 1 & LATER - 1;
        lan = (b->adapter == 0xFF ? 0 : b->adapter) - lana_base;
        command(b);
    }
    while ((n = frame_next()) != 0xFF) {
        u8 control = frames[n].d[16];
        lan = frames[n].lan;
        nreceived[lan]++;
        if ((control & 0xEF) == 3) { for_all(n); frame_free(n); }
        else if (frames[n].d[14] == 0xF0) on_link(n);
        else frame_free(n);
    }
    for (s = sessions; s < sessions + SESSIONS; s++) if (s->used) { lan = s->lan; go_on(s); }
    for (l = links; l < links + LINKS; l++) if (l->used) { lan = l->lan; pump(l); }
}
