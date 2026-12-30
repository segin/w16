/**
 * @file pmprobe.c
 * @brief PMPROBE.EXE SCENARIO: what a Protocol Manager (PROTMAN.DOS) does, asked by a pretended card and pretended
 * protocols of its own (tests/protman.sh): each answer, and what each module is called with. To standard output.
 *   i  the image of PROTOCOL.INI
 *   s  static: two protocols on one card      1  static: one protocol, an empty list
 *   d  dynamic: two generations                u  static: a binding that is not there
 */
#include <dos.h>
#include <fcntl.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

#include "../../drivers/protman/ndis2.h"

#define UP u16 __far __pascal __loadds

static struct { u16 n; char name[2][16]; } list_a = { 1, { "TMAC" } }, list_b = { 1, { "TMAC" } };
static struct { u16 size; char kind[16]; u16 naddr; u8 a[32]; u32 functional; void far *multicast; u32 speed, flags; u16 most; u8 rest[32]; } facts;
static struct { u16 size; u32 date; u32 state; u8 rest[60]; } state;
static struct card_entries card_above, seen[3];
static struct common card, prot[3];
static u16 answers[3] = { NOT_RECOGNIZED, DONE, DONE }, clears;
static struct common far *lower[3];
static int f;

/* The modules are called on whatever stack: they only note what happens, and it is printed later. */
static struct { const char *form; u16 a[7]; } notes[64];
static int nnotes;

static void note(const char *form, u16 a, u16 b, u16 c, u16 d, u16 e, u16 g, u16 h)
{
    if (nnotes == 64) return;
    notes[nnotes].form = form;
    notes[nnotes].a[0] = a; notes[nnotes].a[1] = b; notes[nnotes].a[2] = c; notes[nnotes].a[3] = d;
    notes[nnotes].a[4] = e; notes[nnotes].a[5] = g; notes[nnotes++].a[6] = h;
}

static int flush(void)
{
    int i;
    for (i = 0; i < nnotes; i++) printf(notes[i].form, notes[i].a[0], notes[i].a[1], notes[i].a[2], notes[i].a[3], notes[i].a[4], notes[i].a[5], notes[i].a[6]);
    nnotes = 0;
    return 0;
}
#define N0(f) note(f, 0, 0, 0, 0, 0, 0, 0)
#define N1(f, a) note(f, (u16)(a), 0, 0, 0, 0, 0, 0)
#define N2(f, a, b) note(f, (u16)(a), (u16)(b), 0, 0, 0, 0, 0)
#define N3(f, a, b, c) note(f, (u16)(a), (u16)(b), (u16)(c), 0, 0, 0, 0)
#define N4(f, a, b, c, d) note(f, (u16)(a), (u16)(b), (u16)(c), (u16)(d), 0, 0, 0)
#define N5(f, a, b, c, d, e) note(f, (u16)(a), (u16)(b), (u16)(c), (u16)(d), (u16)(e), 0, 0)
#define N6(f, a, b, c, d, e, g) note(f, (u16)(a), (u16)(b), (u16)(c), (u16)(d), (u16)(e), (u16)(g), 0)

/** @brief A module's name; with a * it is not the module's own table: a vector's */
static const char *who(struct common far *c)
{
    static char t[64][20];
    static int i;
    int n;
    if (!c) return "-";
    i = (i + 1) & 63;
    for (n = 0; n < 15 && c->name[n]; n++) t[i][n] = c->name[n];
    if (FP_SEG(c) != FP_SEG(&card)) t[i][n++] = '*';
    t[i][n] = 0;
    return t[i];
}

/* ---- the card ---- */

UP card_system(void far *one, void far *two, u16 word, u16 what, u16 ds)
{
    (void)ds;
    N3("  card: system %u from %s, %u\n", what, who(one), word);
    if (what != BIND) return BAD_FUNCTION;
    *(void far * far *)two = &card;
    return DONE;
}
static struct protocol_entries far *up;
static u16 up_ds;
UP card_bind_seen(void far *one, void far *two, u16 word, u16 what, u16 ds)
{
    struct common far *c = one;
    (void)ds;
    N5("  card: system %u, level %u kind %u, functions %u, %u\n", what, c->upper, c->lower, (u16)c->what, word);
    if (what != BIND) return BAD_FUNCTION;
    up = c->below;
    up_ds = c->ds;
    *(void far * far *)two = &card;
    return DONE;
}
UP card_request(u16 id, u16 handle, u16 word, void far *p, u16 what, u16 ds)
{
    (void)p; (void)ds;
    N4("  card: request %u of module %u, handle %u, word %x\n", what, id, handle, word);
    return DONE;
}
UP card_transmit(u16 id, u16 handle, void far *p, u16 ds) { (void)p; N3("  card: transmit of %u, handle %u, %s\n", id, handle, ds == card.ds ? "its segment" : "another segment"); return QUEUED; }
UP card_transfer(void far *n, u16 at, void far *p, u16 ds) { (void)n; (void)p; N2("  card: transfer from %u, %s\n", at, ds == card.ds ? "its segment" : "another segment"); return DONE; }
UP card_release(u16 handle, u16 ds) { (void)ds; N1("  card: release %u\n", handle); return DONE; }
UP card_on(u16 ds) { N1("  card: indications on, %s\n", ds == card.ds ? "its segment" : "another segment"); return DONE; }
UP card_off(u16 ds) { (void)ds; N0("  card: indications off\n"); return DONE; }

/* ---- the protocols ---- */

static u16 system_of(int n, void far *two, u16 word, u16 what)
{
    static void far *table;
    struct common far *c = two;
    u16 e;
    N4("  protocol %d: system %u, %s, last %u\n", n + 1, what, who(c), word);
    if (what == INITIATE_UNBIND) return DONE;
    if (what != INITIATE_BIND) return BAD_FUNCTION;
    if (!c) return DONE;
    table = 0;
    e = ((UP (*)(void far *, void far *, u16, u16, u16))c->system)(&prot[n], &table, 0, BIND, c->ds);
    N3("  protocol %d: bound, %x, to %s\n", n + 1, e, who(table));
    if (!e) lower[n] = table;
    return e;
}
UP system_1(void far *one, void far *two, u16 word, u16 what, u16 ds) { (void)one; (void)ds; return system_of(0, two, word, what); }
UP system_2(void far *one, void far *two, u16 word, u16 what, u16 ds) { (void)one; (void)ds; return system_of(1, two, word, what); }
UP system_3(void far *one, void far *two, u16 word, u16 what, u16 ds) { (void)one; (void)ds; return system_of(2, two, word, what); }

#define PROTOCOL(n) \
UP confirm_##n(u16 id, u16 card_id, u16 handle, u16 e, u16 what, u16 ds) { (void)ds; N6("  protocol %d: request %u confirmed, %u, card %u, handle %u, %x\n", n, what, id, card_id, handle, e); return DONE; } \
UP sent_##n(u16 id, u16 card_id, u16 handle, u16 e, u16 ds) { (void)ds; N5("  protocol %d: sent, %u, card %u, handle %u, %x\n", n, id, card_id, handle, e); return DONE; } \
UP look_##n(u16 card_id, u16 size, u16 here, u8 far *d, u8 far *flag, u16 ds) { (void)ds; N6("  protocol %d: a frame, card %u, %u of %u bytes, first %02x, flag %02x\n", n, card_id, here, size, *d, *flag); if (clears & 1 << n) *flag = 0; return answers[n - 1]; } \
UP done_##n(u16 card_id, u16 ds) { (void)ds; N2("  protocol %d: frames done, card %u\n", n, card_id); return DONE; } \
UP chain_##n(u16 card_id, u16 size, u16 handle, void far *d, u8 far *flag, u16 ds) { (void)ds; (void)d; (void)flag; N4("  protocol %d: a whole frame, card %u, %u bytes, handle %u\n", n, card_id, size, handle); return answers[n - 1]; } \
UP state_##n(u16 card_id, u16 word, u8 far *flag, u16 what, u16 ds) { (void)ds; (void)flag; N4("  protocol %d: status %u, card %u, %u\n", n, what, card_id, word); return DONE; }
PROTOCOL(1)
PROTOCOL(2)
PROTOCOL(3)
#define ENTRIES(n) { &prot[n - 1], 7, confirm_##n, sent_##n, look_##n, done_##n, chain_##n, state_##n }
static struct protocol_entries below[3] = { ENTRIES(1), ENTRIES(2), ENTRIES(3) };

/* ---- the Protocol Manager ---- */

#define printf flush(), printf


static struct protman q;
static char errors[32];

static u16 length = 14;
static u16 ioctl(u16 what, void far *one, void far *two, u16 word)
{
    static union REGS r;
    static struct SREGS s;
    q.what = what;
    q.status = 0x5555;
    q.one = one;
    q.two = two;
    q.word = word;
    r.x.ax = 0x4402;
    r.x.bx = f;
    r.x.cx = length;
    r.x.dx = FP_OFF(&q);
    segread(&s);
    s.ds = FP_SEG(&q);
    intdosx(&r, &r, &s);
    if (r.x.cflag) printf("(error %x of DOS) ", r.x.ax);
    return q.status;
}

static u16 far_call(u16 what, void far *one, void far *two, u16 word)
{
    static void far *entry;
    static u16 ds;
    u16 e;
    if (!entry) {
        if (ioctl(4, 0, 0, 0)) return 0xEEEE;
        entry = q.one;
        ds = q.word;
    }
    q.what = what;
    q.status = 0x5555;
    q.one = one;
    q.two = two;
    q.word = word;
    e = ((UP (*)(struct protman far *, u16))entry)(&q, ds);
    if (what == 3) printf("(AX %x) ", e);
    return q.status;
}

static void text(const u8 far *p, int n)
{
    int i;
    for (i = 0; i < n && p[i]; i++) printf("%c", p[i]);
}

static void image(void)
{
    u8 far *m, far *k, far *p, far *b;
    u16 e = ioctl(1, 0, 0, 0), i;
    printf("image: %x, version %04x\n", e, q.word);
    if (e) return;
    for (m = q.one, b = 0; m; b = m, m = *(u8 far * far *)m) {
        printf(" [%.16Fs]%s\n", m + 8, *(u8 far * far *)(m + 4) == b ? "" : " (the one before is wrong)");
        for (k = m + 24; k; k = *(u8 far * far *)k) {
            printf("  %.16Fs %u:", k + 8, *(u16 far *)(k + 24));
            for (i = 0, p = k + 26; i < *(u16 far *)(k + 24); i++, p += 4 + *(u16 far *)(p + 2)) {
                printf(" %u/%u ", *(u16 far *)p, *(u16 far *)(p + 2));
                if (*(u16 far *)p) { printf("\""); text(p + 4, 255); printf("\""); } else printf("%ld", *(long far *)(p + 4));
            }
            printf("\n");
        }
    }
    m = q.one;
    m[8] ^= 1;
    printf("a changed byte: %x\n", ioctl(1, 0, 0, 0));
    m[8] ^= 1;
    printf("changed back: %x\n", ioctl(1, 0, 0, 0));
}

static void module(struct common *c, const char *name, int level, void far *system)
{
    memset(c, 0, sizeof *c);
    c->size = sizeof *c;
    c->level[0] = 2;
    c->version[0] = 1;
    strcpy(c->name, name);
    c->upper = level;
    c->upper_kind = c->lower_kind = 1;
    c->lower = level > 1;
    c->what = level > 1 ? 2 : 1;
    c->ds = FP_SEG(c);
    c->system = system;
    c->facts = (u8 far *)&facts;
    c->status = (u8 far *)&state;
}

static u16 enter(struct common *c, void far *list)
{
    u16 e = ioctl(2, c, list, 0);
    printf("register %s: %x, number %u\n", c->name, e, c->id);
    return e;
}

static void bind(void)
{
    u16 e;
    memset(errors, 0, sizeof errors);
    e = far_call(3, errors, 0, 0);
    printf("bind: %x \"%.16s\" \"%.16s\"\n", e, errors, errors + 16);
}

static u16 ask(int n, u16 what, u16 word)
{
    struct card_entries far *t = lower[n]->above;
    u16 e = ((UP (*)(u16, u16, u16, void far *, u16, u16))t->request)(prot[n].id, 40 + n, word, 0, what, lower[n]->ds);
    printf("protocol %d asks %u, word %x: %x\n", n + 1, what, word, e);
    return e;
}

static void a_frame(int whole)
{
    static u8 d[20] = { 0xAB };
    static u8 flag;
    u16 e;
    flag = 0xFF;
    printf("a frame%s\n", whole ? ", whole" : "");
    if (whole) e = ((UP (*)(u16, u16, u16, void far *, u8 far *, u16))up->chain)(card.id, 20, 7, d, &flag, up_ds);
    else e = ((UP (*)(u16, u16, u16, void far *, u8 far *, u16))up->lookahead)(card.id, 20, 16, d, &flag, up_ds);
    printf(" taken: %x, flag %02x\n", e, flag);
    e = ((UP (*)(u16, u16))up->done)(card.id, up_ds);
    printf(" done: %x\n", e);
}

static void traffic(void)
{
    struct card_entries far *t = lower[0]->above, far *t2 = lower[1]->above;
    u16 e;
    a_frame(0);
    ask(0, SET_FILTER, 1);
    a_frame(0);
    ask(1, SET_FILTER, 2);
    a_frame(0);
    a_frame(1);
    answers[1] = NOT_RECOGNIZED;
    a_frame(0);
    answers[0] = answers[1] = FORWARD;
    a_frame(0);
    answers[1] = REJECTED;
    a_frame(0);
    clears = 2;
    answers[0] = answers[1] = NOT_RECOGNIZED;
    a_frame(0);
    e = ((UP (*)(u16))t->on)(lower[0]->ds);
    printf("on: %x\n", e);
    clears = 6;
    a_frame(0);
    e = ((UP (*)(u16))t->on)(lower[0]->ds);
    printf("on: %x\n", e);
    e = ((UP (*)(u16))t2->on)(lower[1]->ds);
    printf("on: %x\n", e);
    clears = 0;
    e = ((UP (*)(u16))t->off)(lower[0]->ds);
    e = ((UP (*)(u16))t2->off)(lower[1]->ds);
    e = ((UP (*)(u16))t->on)(lower[0]->ds);
    e = ((UP (*)(u16))t2->on)(lower[1]->ds);
    e = ((UP (*)(u16, u16, void far *, u16))t2->transmit)(prot[1].id, 77, &facts, lower[1]->ds);
    printf("transmit: %x\n", e);
    e = ((UP (*)(u16, u16, u16, u16, u16))up->transmit_confirm)(prot[1].id, card.id, 77, 0, up_ds);
    printf("confirmed: %x\n", e);
    e = ((UP (*)(u16, u16, u16, u16, u16))up->transmit_confirm)(9, card.id, 77, 0, up_ds);
    printf("confirmed to nobody: %x\n", e);
    e = ((UP (*)(void far *, u16, void far *, u16))t->transfer)(&e, 14, &facts, lower[0]->ds);
    printf("transfer: %x\n", e);
    e = ((UP (*)(u16, u16))t->release)(5, lower[0]->ds);
    printf("release: %x\n", e);
    ask(0, OPEN_ADAPTER, 0);
    facts.flags = 0x800;
    ask(0, OPEN_ADAPTER, 0);
    state.state = 0x10;
    ask(0, OPEN_ADAPTER, 0);
    ask(1, SET_LOOKAHEAD, 128);
    ask(1, ADD_MULTICAST, 0);
    {
        static u8 flag;
        flag = 0xFF;
        e = ((UP (*)(u16, u16, u8 far *, u16, u16))up->status)(card.id, 3, &flag, 1, up_ds);
        printf("status 1: %x\n", e);
        e = ((UP (*)(u16, u16, u8 far *, u16, u16))up->status)(card.id, 3, &flag, 4, up_ds);
        printf("status 4: %x\n", e);
        ask(0, INTERRUPT_ME, 0);
        e = ((UP (*)(u16, u16, u8 far *, u16, u16))up->status)(card.id, 3, &flag, 4, up_ds);
        printf("status 4: %x\n", e);
    }
    e = ((UP (*)(u16, u16, u16, u16, u16, u16))up->request_confirm)(prot[0].id, card.id, 40, 5, SET_FILTER, up_ds);
    printf("confirmed: %x\n", e);
    answers[0] = answers[1] = DONE;
    a_frame(0);
    ask(1, SET_FILTER, 0);
    a_frame(0);
}

static void after(void)
{
    static char path[90];
    printf("bind through the IOCTL: %x\n", ioctl(3, 0, 0, 0));
    printf("bind again: %x\n", far_call(3, errors, 0, 0));
    printf("where is the entry: %x\n", ioctl(4, 0, 0, 0));
    printf("image: %x\n", ioctl(1, 0, 0, 0));
    printf("register: %x\n", ioctl(2, &prot[2], 0, 0));
    printf("directory: %x\n", ioctl(5, path, 0, 0));
    printf("is TMAC there: %x\n", ioctl(10, 0, "tmac", 0));
    printf("the end: %x\n", far_call(8, errors, 0, 0));
}

static void tree(void)
{
    struct node { struct common far *c; struct node far *child, far *next; } far *n, far *m;
    u16 e = ioctl(9, 0, 0, 0);
    printf("who is bound: %x\n", e);
    if (e) return;
    for (n = q.one; n; n = n->next) {
        printf(" %s:", who(n->c));
        for (m = n->child; m; m = m->next) printf(" %s", who(m->c));
        printf("\n");
    }
}

int main(int argc, char **argv)
{
    static char path[90];
    char what = argc > 1 ? argv[1][0] : 's';
    setvbuf(stdout, 0, _IONBF, 0);
    if (_dos_open("PROTMAN$", O_RDONLY, &f)) { printf("PROTMAN$ is not there\n"); return 1; }
    card_above.common = &card;
    card_above.request = card_request;
    card_above.transmit = card_transmit;
    card_above.transfer = card_transfer;
    card_above.release = card_release;
    card_above.on = card_on;
    card_above.off = card_off;
    module(&card, "TMAC", 1, card_bind_seen);
    facts.size = sizeof facts;
    state.size = sizeof state;
    card.above = &card_above;
    module(&prot[0], "PROT1", 5, system_1);
    module(&prot[1], "PROT2", 2, system_2);
    module(&prot[2], "PROT3", 3, system_3);
    prot[0].below = &below[0];
    prot[1].below = &below[1];
    prot[2].below = &below[2];
    image();
    if (what == 'i') return 0;
    if (what == 'd') prot[0].what = prot[1].what = prot[2].what = 6;
    printf("directory: %x ", ioctl(5, path, 0, 0));
    printf("\"%s\"\n", path);
    length = 129;
    printf("directory, another length: %x\n", ioctl(5, path, 0, 0));
    length = 14;
    printf("functions 0, 7, 11: %x %x", ioctl(0, 0, 0, 0), ioctl(7, 0, 0, 0));
    printf(" %x\n", ioctl(11, 0, 0, 0));
    printf("bind through the IOCTL: %x\n", ioctl(3, 0, 0, 0));
    enter(&card, 0);
    printf("is TMAC there: %x\n", ioctl(10, 0, "tmac", 0));
    printf("is TMAX there: %x\n", ioctl(10, 0, "TMAX", 0));
    printf("is nothing there: %x\n", ioctl(10, 0, 0, 0));
    if (what == '1') {
        static u16 none = 0;
        enter(&prot[0], &none);
        bind();
        after();
        tree();
        return 0;
    }
    if (what == 'u') {
        strcpy(list_b.name[1], "NOWHERE");
        list_b.n = 2;
        enter(&prot[0], &list_a);
        enter(&prot[1], &list_b);
        bind();
        tree();
        return 0;
    }
    prot[1].what |= 4;                  /* (one that may come and go) */
    if (what == 's') enter(&prot[1], &list_a);
    if (what == 's') prot[1].what = 2;
    enter(&prot[0], &list_a);
    enter(&prot[0], &list_a);
    if (what == 'd') {
        bind();
        tree();
        ask(0, SET_FILTER, 1);
        a_frame(0);
        enter(&prot[1], &list_b);
        strcpy(list_b.name[0], "NOWHERE");
        enter(&prot[2], &list_b);
        strcpy(list_b.name[0], "TMAC");
        bind();
        printf("is PROT3 there: %x\n", ioctl(10, 0, "PROT3", 0));
        tree();
        prot[2].what = 2;
        enter(&prot[2], &list_b);
        printf("the end: %x\n", far_call(8, errors, 0, 0));
        printf("numbers: %u %u %u\n", prot[0].id, prot[1].id, prot[2].id);
        printf("is PROT2 there: %x\n", ioctl(10, 0, "PROT2", 0));
        a_frame(0);
        enter(&prot[1], &list_b);
        bind();
        printf("image: %x\n", ioctl(1, 0, 0, 0));
        printf("the end: %x\n", far_call(8, errors, 0, 0));
        printf("the end: %x\n", far_call(8, errors, 0, 0));
        printf("numbers: %u %u %u\n", prot[0].id, prot[1].id, prot[2].id);
        return 0;
    }
    enter(&prot[1], &list_b);
    tree();
    bind();
    traffic();
    after();
    tree();
    flush();
    return 0;
}
