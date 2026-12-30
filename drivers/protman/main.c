/**
 * @file main.c
 * @brief PROTMAN.DOS: loading, and the requests to PROTMAN$: who is there, and binding them together.
 *   DEVICE=PROTMAN.DOS /I:DIRECTORY [/V]
 * (/M is taken and does nothing: Microsoft's gives memory back with it.)
 */
#include "protman.h"

static struct module { struct common far *c; u8 count, first, listed, generation, bad; } modules[MODULES];
static char names[NAMES][16];
static u8 nnames, started, generation = 1;
static char directory[80];
static char failing[2][16];
static struct node { struct common far *c; struct node far *child, far *next; } nodes[MODULES + 16];

extern u8 end[];                        /* where our data ends: the image begins */
#pragma aux end "_end"

/* ---- loading ---- */

static void say_error(const char *what)
{
    say("PROTMAN: ");
    say(directory);
    say(": ");
    say(what);
    say(".\r\n");
}

/** @brief INIT. @return where the memory we keep ends, 0: we do not stay */
u16 init(u8 far *request)
{
    const char far *p = *(const char far * far *)(request + 18);
    const char *e;
    int n = 0, verbose = 0;
    while (*p > ' ') p++;               /* (our own name) */
    for (;;) {
        while (*p == ' ' || *p == 9) p++;
        if (*p < ' ') break;
        if (*p != '/' && *p != '-') goto wrong;
        switch (upper_case(*++p)) {
        case 'V': verbose = 1; p++; break;
        case 'M': p++; break;
        case 'I':
            if (*++p != ':') goto wrong;
            for (p++; *p > ' '; p++) { if (n == 60) goto wrong; directory[n++] = *p; }
            break;
        default:
        wrong:
            say("PROTMAN: an option is wrong. It knows /I:DIRECTORY, /M and /V.\r\n");
            return 0;
        }
    }
    if (!n) { copy(directory, "\\LANMAN", 8); n = 7; }
    if (directory[n - 1] != '\\') directory[n++] = '\\';
    copy(directory + n, "PROTOCOL.INI", 13);
    if ((e = read_ini(directory, (u8 *)((u16)end + 15 & 0xFFF0))) != 0) { say_error(e); return 0; }
    directory[n > 1 && directory[n - 2] != ':' ? n - 1 : n] = 0;        /* (from now on the directory alone) */
    if (verbose) say("w16 Protocol Manager, NDIS 2.0.1\r\n");
    return ((u16)end + 15 & 0xFFF0) + image_length + 1;
}

/* ---- modules ---- */

static struct module *find(const char far *name)
{
    struct module *m;
    for (m = modules; m < modules + MODULES; m++) if (m->c && same_name(m->c->name, name)) return m;
    return 0;
}

static int is_card(struct module *m) { return m->c->upper == 1; }

static u16 enter(struct common far *c, const u8 far *list)
{
    struct module *m;
    u16 n = list ? W(list) : 0, i;
    if (!c) return BAD_PARAMETER;
    if (started && !(c->what & 4)) return BAD_FUNCTION;         /* (4: it may come and go) */
    if (find(c->name)) return ALREADY_REGISTERED;
    for (m = modules; m < modules + MODULES && m->c; m++) ;
    if (m == modules + MODULES || nnames + n > NAMES) return GENERAL_FAILURE;
    m->first = nnames;
    m->count = (u8)n;
    m->listed = list != 0;
    m->generation = generation;
    m->bad = 0;
    for (i = 0; i < n; i++) copy(names[nnames++], list + 2 + i * 16, 16);
    c->id = m - modules + 1;
    m->c = c;
    return DONE;
}

static void leave(struct module *m)
{
    struct module *o;
    int i;
    vector_forget(m->c);
    m->c->id = 0;
    m->c = 0;
    for (i = m->first; i + m->count < nnames; i++) copy(names[i], names[i + m->count], 16);
    for (o = modules; o < modules + MODULES; o++) if (o->c && o->first > m->first) o->first -= m->count;
    nnames -= m->count;
}

/* ---- binding ---- */

/** @brief How many protocols want this card? */
static int wanted(struct module *card)
{
    struct module *m;
    int n = 0, i;
    for (m = modules; m < modules + MODULES; m++) {
        if (!m->c || !m->listed || is_card(m)) continue;
        if (!m->count) n++;             /* (the only card, whichever that is) */
        for (i = 0; i < m->count; i++) n += same_name(names[m->first + i], card->c->name);
    }
    return n;
}

static struct module *only_card(void)
{
    struct module *m, *card = 0;
    for (m = modules; m < modules + MODULES; m++)
        if (m->c && is_card(m)) { if (card) return 0; card = m; }
    return card;
}

static u16 first;                       /* the first thing that went wrong */
static u8 bound;                        /* has the last binding bound anything? */

static void failed(u16 e, const char far *upper, const char far *lower)
{
    if (!e || first) return;
    first = e;
    copy(failing[0], upper, 16);
    if (lower) copy(failing[1], lower, 16); else clear(failing[1], 16);
}

static u16 bind_all(void)
{
    struct module *m, *t;
    struct common far *c;
    static u16 e;
    u16 level, i, last, r;
    clear(failing, sizeof failing);
    first = 0;
    bound = 0;
    for (level = 2; level < 256; level++)
        for (m = modules; m < modules + MODULES; m++) {
            if (!m->c || !m->listed || is_card(m) || m->c->upper != level || m->generation != generation) continue;
            for (i = 0; i < (m->count ? m->count : 1); i++) {
                last = i + 1 >= m->count;
                t = m->count ? find(names[m->first + i]) : dynamic ? 0 : only_card();
                if (!t && m->count) {
                    failed(INCOMPLETE, m->c->name, names[m->first + i]);
                    m->bad = 1;
                    if (!dynamic) continue;
                }
                c = t ? t->c : 0;
                if (t && is_card(t) && (dynamic || wanted(t) > 1)) {
                    c = vector_for(t->c, &e);
                    if (!c) { failed(e, m->c->name, t->c->name); m->bad = 1; continue; }
                }
                bound = 1;
                r = system_request(m->c, INITIATE_BIND, c, last);
                if (r) { failed(r, m->c->name, t ? t->c->name : 0); m->bad = 1; }
            }
        }
    vectors_sort();
    if (dynamic) for (m = modules; m < modules + MODULES; m++) if (m->c && m->bad) leave(m);
    return first ? first : bound ? DONE : NO_BINDING;
}

/** @brief The protocols that came last go. */
static u16 unbind(void)
{
    struct module *m, *t;
    int level, i;
    u16 e;
    clear(failing, sizeof failing);
    first = 0;
    generation--;
    for (level = 255; level > 1; level--)
        for (m = modules; m < modules + MODULES; m++) {
            if (!m->c || !(m->c->what & 4) || m->generation != generation || is_card(m) || m->c->upper != level) continue;
            for (i = 0; i < m->count; i++) {
                t = find(names[m->first + i]);
                e = system_request(m->c, INITIATE_UNBIND, t ? vector_of(t->c) : 0, i + 1 == m->count);
                failed(e, m->c->name, names[m->first + i]);
            }
        }
    for (m = modules; m < modules + MODULES; m++) if (m->c && m->generation == generation && m->c->what & 4) leave(m);
    return first;
}

/** @brief Who is bound to whom: the protocols, each with its cards */
static void tree(struct protman far *q)
{
    struct node *n = nodes, *top = 0, *below;
    struct module *m, *t;
    int i;
    q->one = 0;
    for (m = modules; m < modules + MODULES; m++) {
        if (!m->c || is_card(m)) continue;
        if (n == nodes + MODULES + 16) { q->status = 1; return; }
        n->c = m->c;
        n->child = n->next = 0;
        if (top) top->next = n; else q->one = n;
        top = n++;
        below = 0;
        for (i = 0; i < m->count; i++) {
            if (!(t = find(names[m->first + i]))) continue;
            if (n == nodes + MODULES + 16) { q->status = 1; return; }
            n->c = t->c;
            n->child = n->next = 0;
            if (below) below->next = n; else top->child = n;
            below = n++;
        }
    }
}

/** @brief A request. @param direct it came through the far entry, not as an IOCTL */
void request(struct protman far *q, int direct)
{
    int closed = started && !dynamic;
    q->status = DONE;
    switch (q->what) {
    case 1:
        if (closed) break;
        if (!image_good()) { q->status = NO_INFO; return; }
        q->one = image;
        q->word = 0x0102;
        return;
    case 2:
        if (closed) break;
        q->status = enter(q->one, q->two);
        return;
    case 3:
        if (!direct) break;
        if (closed) { q->status = ALREADY_STARTED; return; }
        q->status = bind_all();
        started = 1;
        if (bound) generation++;
        if (q->status && q->one) copy(q->one, failing, sizeof failing);
        return;
    case 4:
        if (closed) break;              /* (NET.EXE knows by this that all is bound) */
        q->one = entry;
        q->two = 0;
        q->word = SEGMENT(names);
        return;
    case 5:
        if (closed) break;
        for (q->word = 0; directory[q->word]; q->word++) ;
        copy(q->one, directory, q->word + 1);
        return;
    case 6:
        if (!dynamic) break;
        image = q->one;
        image_length = q->word;
        if (image) sum_image();
        return;
    case 8:
        if (!direct || !dynamic || generation < 2) break;
        q->status = unbind();
        if (q->status && q->one) copy(q->one, failing, sizeof failing);
        return;
    case 9:
        if (!bind_status) break;
        tree(q);
        return;
    case 10:
        if (closed) break;
        q->status = !q->two ? BAD_PARAMETER : find(q->two) ? ALREADY_REGISTERED : DONE;
        return;
    }
    q->status = BAD_FUNCTION;
}
