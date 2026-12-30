/**
 * @file vector.c
 * @brief PROTMAN.DOS: a vector stands between a card and its protocols: to the card it is one protocol, to each
 * protocol the card. A frame goes to one after the other until one of them takes it.
 * Called at interrupt time, on the callers' stacks.
 */
#include "protman.h"

#define VECTORS 4
#define SLOTS 4

struct slot {
    struct common far *protocol;        /* 0: the slot is free */
    struct protocol_entries far *to;
    u16 ds, id, filter;
    u8 off, indicated, wants_interrupt; /* off: what it has left of its "indications are off again" byte */
};
static struct vector {
    struct common c;                    /* what the protocols see */
    struct card_entries above;
    struct common mine;                 /* what the card sees */
    struct protocol_entries below;
    struct common far *card;
    struct card_entries far *entries;
    u16 ds, id;
    u16 off;                            /* how often indications are off */
    struct slot slots[SLOTS];
    u8 used;
} vectors[VECTORS];

extern struct { u16 ds; void far *transmit, far *transfer, far *release; } forward[VECTORS];
extern void far *entries[VECTORS][7];

u16 system_request(struct common far *m, u16 what, struct common far *other, u16 word)
{
    u16 w[7];
    w[0] = w[1] = 0;
    w[2] = SEGMENT(other);
    w[3] = OFFSET(other);
    w[4] = word;
    w[5] = what;
    w[6] = m->ds;
    return call_far(m->system, w, 7);
}

/* ---- binding ---- */

struct common far *vector_for(struct common far *card, u16 *error)
{
    struct vector *v, *free = 0;
    static struct common far *theirs;
    static u16 w[7];
    int n;
    *error = 0;
    for (v = vectors; v < vectors + VECTORS; v++) {
        if (v->used && v->card == card) return &v->c;
        if (!v->used && !free) free = v;
    }
    if (!free) { *error = GENERAL_FAILURE; return 0; }
    v = free;
    n = v - vectors;
    clear(v, sizeof *v);
    v->mine.size = sizeof v->mine;
    v->mine.level[0] = 2;
    v->mine.version[0] = 1;
    v->mine.what = 3;
    copy(v->mine.name, "VECTOR", 7);
    v->mine.upper = v->mine.lower = 1;
    v->mine.lower_kind = 1;
    v->mine.ds = SEGMENT(&v->mine);
    v->mine.system = entries[n][0];
    v->mine.facts = v->mine.status = (u8 far *)&v->mine.reserved2;
    v->mine.below = &v->below;
    v->below.common = &v->mine;
    v->below.what = 7;
    v->below.request_confirm = up_request;
    v->below.transmit_confirm = up_transmit;
    v->below.lookahead = up_look;
    v->below.done = up_done;
    v->below.chain = up_chain;
    v->below.status = up_status;
    theirs = card;
    w[0] = SEGMENT(&v->mine);
    w[1] = OFFSET(&v->mine);
    w[2] = SEGMENT(&theirs);
    w[3] = OFFSET(&theirs);
    w[4] = 0;
    w[5] = BIND;
    w[6] = card->ds;
    v->card = card;
    v->id = card->id;                   /* (frames may come from now on) */
    v->used = 1;
    if ((*error = call_far(card->system, w, 7)) != 0) { v->used = 0; return 0; }
    v->entries = card->above;
    v->ds = card->ds;
    copy(&v->c, card, sizeof v->c);
    v->c.size = sizeof v->c;
    copy(v->c.name, v->mine.name, 16);
    v->c.system = entries[n][0];
    v->c.ds = SEGMENT(&v->c);
    v->c.above = &v->above;
    v->above.common = &v->c;
    v->above.request = entries[n][1];
    v->above.transmit = entries[n][2];
    v->above.transfer = entries[n][3];
    v->above.release = entries[n][4];
    v->above.on = entries[n][5];
    v->above.off = entries[n][6];
    forward[n].ds = v->ds;
    forward[n].transmit = v->entries->transmit;
    forward[n].transfer = v->entries->transfer;
    forward[n].release = v->entries->release;
    return &v->c;
}

struct common far *vector_of(struct common far *card)
{
    struct vector *v;
    for (v = vectors; v < vectors + VECTORS; v++) if (v->used && v->card == card) return &v->c;
    return card;
}

/** @brief A system request to a vector: a protocol binds, or leaves. The arguments, the last one first */
u16 vec_system(const u16 far *a, int n)
{
    struct vector *v = vectors + n;
    struct common far *p = *(struct common far * far *)(a + 5);
    int i;
    if (a[1] == UNBIND) { vector_forget(p); return DONE; }
    if (a[1] != BIND) return BAD_FUNCTION;
    for (i = 0; i < SLOTS && v->slots[i].protocol; i++) ;
    if (i == SLOTS) return GENERAL_FAILURE;
    v->slots[i].to = p->below;
    v->slots[i].ds = p->ds;
    v->slots[i].id = p->id;
    v->slots[i].filter = 0;
    v->slots[i].indicated = v->slots[i].wants_interrupt = 0;
    v->slots[i].protocol = p;
    *(struct common far * far *)*(void far * far *)(a + 3) = &v->c;
    return DONE;
}

static u8 rank(struct common far *p)
{
    u8 i;
    for (i = 0; i < PRIORITIES && !(priority[i][0] && same_name(priority[i], p->name)); i++) ;
    return i;
}

/** @brief Is slot a to come after slot b? */
static int after(struct slot *a, struct slot *b)
{
    u8 x, y;
    if (!b->protocol) return 0;
    if (!a->protocol) return 1;
    x = rank(a->protocol);
    y = rank(b->protocol);
    return x != y ? x > y : a->to->what < b->to->what;
}

void vectors_sort(void)
{
    static struct slot t;
    struct vector *v;
    int i, j;
    u16 flags;
    for (v = vectors; v < vectors + VECTORS; v++) {
        if (!v->used) continue;
        flags = disable();
        for (i = 1; i < SLOTS; i++)     /* (equal ones stay as they came) */
            for (j = i; j && after(v->slots + j - 1, v->slots + j); j--) {
                t = v->slots[j];
                v->slots[j] = v->slots[j - 1];
                v->slots[j - 1] = t;
            }
        restore(flags);
    }
}

void vector_forget(struct common far *protocol)
{
    struct vector *v;
    int i;
    u16 flags;
    for (v = vectors; v < vectors + VECTORS; v++)
        for (i = 0; v->used && i < SLOTS; i++)
            if (v->slots[i].protocol == protocol) {
                flags = disable();
                v->slots[i].protocol = 0;
                restore(flags);
            }
    vectors_sort();
}

/* ---- the card's calls ---- */

static struct vector *of_card(u16 id)
{
    struct vector *v;
    for (v = vectors; v < vectors + VECTORS; v++) if (v->used && v->id == id) return v;
    return 0;
}

static struct slot *of_protocol(struct vector *v, u16 id)
{
    struct slot *s;
    for (s = v->slots; s < v->slots + SLOTS; s++) if (s->protocol && s->id == id) return s;
    return 0;
}

/** @brief A result goes to who has asked. The arguments: our segment, the request, its result, the handle, the card, the protocol */
u16 request_confirm(const u16 far *a)
{
    struct vector *v = of_card(a[4]);
    struct slot *s = v ? of_protocol(v, a[5]) : 0;
    u16 w[6];
    if (!s) return BAD_PARAMETER;
    if (a[1] == SET_FILTER && a[2]) s->filter = 0;
    w[0] = a[5]; w[1] = a[4]; w[2] = a[3]; w[3] = a[2]; w[4] = a[1]; w[5] = s->ds;
    return call_far(s->to->request_confirm, w, 6);
}

u16 transmit_confirm(const u16 far *a)
{
    struct vector *v = of_card(a[3]);
    struct slot *s = v ? of_protocol(v, a[4]) : 0;
    u16 w[5];
    if (!s) return BAD_PARAMETER;
    w[0] = a[4]; w[1] = a[3]; w[2] = a[2]; w[3] = a[1]; w[4] = s->ds;
    return call_far(s->to->transmit_confirm, w, 5);
}

/** @brief A frame, whole or its beginning: both have the same arguments but for one word. Our segment, the flag's address,
 * the data's, a word, the length, the card */
static u16 frame(const u16 far *a, int whole)
{
    struct vector *v = of_card(a[7]);
    struct slot *s;
    u16 w[8], e = GENERAL_FAILURE;
    if (!v) return NOT_RECOGNIZED;
    w[0] = a[7]; w[1] = a[6]; w[2] = a[5]; w[3] = a[4]; w[4] = a[3];
    for (s = v->slots; s < v->slots + SLOTS && s->protocol; s++) {
        if (!s->filter) continue;
        s->off = 0xFF;
        s->indicated = 1;
        w[5] = SEGMENT(&s->off);
        w[6] = OFFSET(&s->off);
        w[7] = s->ds;
        e = call_far(whole ? s->to->chain : s->to->lookahead, w, 8);
        if (!s->off) {                  /* (it will say when it wants more) */
            u16 flags = disable();
            v->off++;
            restore(flags);
            **(u8 far * far *)(a + 1) = 0;
        }
        if (e != NOT_RECOGNIZED && e != FORWARD) return e;
    }
    return e;
}

u16 lookahead(const u16 far *a) { return frame(a, 0); }
u16 chain(const u16 far *a) { return frame(a, 1); }

u16 received(const u16 far *a)
{
    struct vector *v = of_card(a[1]);
    struct slot *s;
    u16 w[2], e, most = 0;
    for (s = v ? v->slots : 0; s && s < v->slots + SLOTS; s++)
        if (s->protocol && s->indicated) {
            s->indicated = 0;
            w[0] = a[1];
            w[1] = s->ds;
            e = call_far(s->to->done, w, 2);
            if (e > most) most = e;
        }
    return most;
}

/** @brief Our segment, what it is, the flag's address, a word, the card */
u16 status(const u16 far *a)
{
    struct vector *v = of_card(a[5]);
    struct slot *s;
    u16 w[6];
    for (s = v ? v->slots : 0; s && s < v->slots + SLOTS; s++) {
        if (!s->protocol || a[1] == 4 && !s->wants_interrupt) continue;
        s->off = 0xFF;
        s->indicated = 1;
        w[0] = a[5]; w[1] = a[4]; w[2] = SEGMENT(&s->off); w[3] = OFFSET(&s->off); w[4] = a[1]; w[5] = s->ds;
        call_far(s->to->status, w, 6);
        if (!s->off) {
            u16 flags = disable();
            v->off++;
            restore(flags);
            **(u8 far * far *)(a + 2) = 0;
        }
    }
    return DONE;
}

/* ---- the protocols' calls ---- */

/** @brief A general request: the segment, what, an address, a word, the handle, the protocol */
u16 general(const u16 far *a, int n)
{
    struct vector *v = vectors + n;
    struct slot *s = of_protocol(v, a[6]), *t;
    u16 w[7], e, i;
    for (i = 0; i < 6; i++) w[i] = a[6 - i];
    w[6] = v->ds;
    switch (a[1]) {
    case SET_FILTER:
        if (!s) return BAD_PARAMETER;
        s->filter = a[4];
        for (w[2] = 0, t = v->slots; t < v->slots + SLOTS; t++) if (t->protocol) w[2] |= t->filter;
        e = call_far(v->entries->request, w, 7);
        if (e && e != QUEUED) s->filter = 0;
        return e;
    case OPEN_ADAPTER:
        if (!(D(v->card->facts + 2 + 16 + 2 + 16 + 16 + 4 + 4 + 4) & 0x800)) return NOT_SUPPORTED;
        if (D(v->card->status + 6) & 0x10) return DONE;         /* (it is open) */
        break;
    case RESET_MAC: v->off = 0; break;
    case INTERRUPT_ME: if (s) s->wants_interrupt = 1; break;
    }
    return call_far(v->entries->request, w, 7);
}

/** @brief Indications on (100h in n) or off: the card hears the first and the last of them. */
u16 indications(const u16 far *a, int n)
{
    struct vector *v = vectors + (n & 0xFF);
    u16 w[1], e = DONE, flags = disable();
    (void)a;
    w[0] = v->ds;
    if (n & 0x100) {
        if (v->off && !--v->off) e = call_far(v->entries->on, w, 1);
    } else if (!v->off++) e = call_far(v->entries->off, w, 1);
    restore(flags);
    return e;
}
