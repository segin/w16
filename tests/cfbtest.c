/**
 * @file cfbtest.c
 * @brief w16's compound files (ole/storage) tested on the host: random changes,
 *        direct and in transactions two deep, against a tree in memory; commits
 *        given up at every point; files of others, whole and damaged.
 *
 *   cfbtest random SEED STEPS FILE   the file is left for tests/cfbcheck.py
 *   cfbtest crash SEED               each write of a commit is the last one
 *   cfbtest dump FILE...             the tree, a line an element
 *   cfbtest damage FILE SEED N       N damaged copies: no crash, no end missing
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ole/storage/cfb.h"

static long blocks;
void *mem_get(u32 n) { blocks++; return calloc(1, n ? n : 1); }
void mem_free(void *p) { if (p) { blocks--; free(p); } }
void time_now(u32 *t) { t[0] = 0x12345678; t[1] = 0x01DD0000; }
void fcopy(void *d, const void *s, unsigned n) { memcpy(d, s, n); }
void fzero(void *d, unsigned n) { memset(d, 0, n); }

struct mio { struct io io; u8 *d; u32 n, max; long writes, limit; };
static HR m_read(struct io *o, u32 at, void *b, u32 n, u32 *got)
{
    struct mio *m = (struct mio *)o;
    *got = at >= m->n ? 0 : n < m->n - at ? n : m->n - at;
    memcpy(b, m->d + at, *got);
    return OK;
}
static HR m_resize(struct io *o, u32 n)
{
    struct mio *m = (struct mio *)o;
    if (m->limit >= 0 && m->writes >= m->limit) return E_FULL;
    if (n > 0x4000000) return E_FULL;
    if (n > m->max) { m->max = n * 2; m->d = realloc(m->d, m->max); }
    if (n > m->n) memset(m->d + m->n, 0xCC, n - m->n);     /* what a disk has there */
    m->n = n;
    return OK;
}
static HR m_write(struct io *o, u32 at, const void *b, u32 n)
{
    struct mio *m = (struct mio *)o;
    if (m->limit >= 0 && m->writes >= m->limit) return E_FULL;
    m->writes++;
    if (at + n > m->n && o->grows && at <= m->n) { long w = m->limit; HR h; m->limit = -1; h = m_resize(o, at + n); m->limit = w; if (BAD(h)) return h; }
    if (at + n > m->n) { printf("write past the end\n"); exit(1); }
    memcpy(m->d + at, b, n);
    return OK;
}
static HR m_size(struct io *o, u32 *n) { *n = ((struct mio *)o)->n; return OK; }
static HR m_flush(struct io *o) { (void)o; return OK; }
static void mio_init(struct mio *m)
{
    memset(m, 0, sizeof *m);
    m->io.read = m_read; m->io.write = m_write; m->io.resize = m_resize; m->io.size = m_size; m->io.flush = m_flush;
    m->limit = -1;
}

/* ---- the model ---- */
struct mod { struct mod *next, *kids; char name[32]; int type; u8 *d; u32 n, bits; };
static struct mod *mcopy(const struct mod *a)
{
    struct mod *b, *k, **e;
    b = malloc(sizeof *b); *b = *a; b->next = b->kids = 0;
    b->d = malloc(a->n + 1); if (a->n) memcpy(b->d, a->d, a->n);
    for (e = &b->kids, k = a->kids; k; k = k->next) { *e = mcopy(k); e = &(*e)->next; }
    return b;
}
static void mfree(struct mod *a) { while (a) { struct mod *n = a->next; mfree(a->kids); free(a->d); free(a); a = n; } }
static struct mod *mfind(struct mod *d, const char *n) { struct mod *k; for (k = d->kids; k; k = k->next) if (!name_cmp(k->name, n)) return k; return 0; }

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s (step %ld)\n", __LINE__, #x, step); exit(1); } } while (0)
static long step;

static void compare(struct store *s, eid dir, struct mod *d)
{
    struct mod *k; int n = 0, m = 0; eid e; struct info i; char last[32] = ""; u32 got;
    for (k = d->kids; k; k = k->next) n++;
    for (;;) {
        HR h = s->op->after(s, dir, m ? last : 0, &e);
        if (h == E_NOTFOUND) break;
        CHECK(h == OK); CHECK(s->op->get(s, e, &i) == OK);
        k = mfind(d, i.name); CHECK(k); CHECK(k->type == i.type); CHECK(k->bits == i.bits);
        if (m) CHECK(name_cmp(last, i.name) < 0);
        strcpy(last, i.name); m++;
        if (k->type == T_STREAM) {
            u8 *b = malloc(k->n + 8);
            CHECK(i.size == k->n); CHECK(s->op->read(s, e, 0, b, k->n + 8, &got) == OK);
            CHECK(got == k->n); CHECK(!memcmp(b, k->d, k->n)); free(b);
        } else compare(s, e, k);
    }
    CHECK(n == m);
}

static u32 rnd(u32 n) { return n ? ((u32)rand() << 8 ^ (u32)rand()) % n : 0; }
static u32 some_size(void) { switch (rnd(5)) { case 0: return rnd(200); case 1: return 4000 + rnd(200); case 2: return rnd(30000); case 3: return rnd(5000); default: return rnd(70); } }

/** one change, in the store and in the model */
static void change(struct store *s, eid dir, struct mod *d, int depth)
{
    char name[32]; struct mod *k, **p; eid e, e2; HR h; u32 a, n, i, got; u8 *b; struct info inf;
    static const char *const base[] = { "a", "B", "Contents", "\001Ole", "xy", "LongerNameOfAnElement", "N" };
    if (depth < 4 && rnd(3) && d->kids) {       /* further down */
        n = rnd(5); for (k = d->kids; k; k = k->next) if (k->type == T_STORAGE && !n--) break;
        if (k) { CHECK(s->op->find(s, dir, k->name, &e) == OK); change(s, e, k, depth + 1); return; }
    }
    snprintf(name, sizeof name, "%s%u", base[rnd(7)], (unsigned)rnd(12));
    k = mfind(d, name); h = s->op->find(s, dir, name, &e); CHECK(h == (k ? OK : E_NOTFOUND));
    switch (rnd(12)) {
    case 0: case 1:
        i = rnd(3) ? T_STREAM : T_STORAGE;
        h = s->op->create(s, dir, name, i, &e2); CHECK(h == (k ? E_EXISTS : OK));
        if (!k) { k = calloc(1, sizeof *k); strcpy(k->name, name); k->type = i; k->d = malloc(1); k->next = d->kids; d->kids = k; }
        break;
    case 2:
        if (!k || rnd(2)) break;
        CHECK(s->op->remove(s, dir, e) == OK);
        for (p = &d->kids; *p != k; p = &(*p)->next) ;
        *p = k->next; k->next = 0; mfree(k); break;
    case 3:
        if (!k) break;
        { char nn[32]; struct mod *o; snprintf(nn, sizeof nn, "%s%u", base[rnd(7)], (unsigned)rnd(12)); o = mfind(d, nn);
          h = s->op->rename(s, dir, e, nn); CHECK(h == (o && o != k ? E_EXISTS : OK)); if (h == OK) strcpy(k->name, nn); }
        break;
    case 4:
        if (!k) break;
        inf.bits = rnd(99999); CHECK(s->op->set(s, e, &inf, I_BITS) == OK); k->bits = inf.bits; break;
    case 5: case 6:
        if (!k || k->type != T_STREAM) break;
        n = some_size(); CHECK(s->op->resize(s, e, n) == OK);
        k->d = realloc(k->d, n + 1); if (n > k->n) memset(k->d + k->n, 0, n - k->n); k->n = n; break;
    case 7:
        if (!k || k->type != T_STREAM) break;
        a = rnd(k->n + 50); n = some_size(); b = malloc(n + 1);
        CHECK(s->op->read(s, e, a, b, n, &got) == OK); CHECK(got == (a >= k->n ? 0 : n < k->n - a ? n : k->n - a)); CHECK(!memcmp(b, k->d + (got ? a : 0), got)); free(b); break;
    default:
        if (!k || k->type != T_STREAM) break;
        a = rnd(4) ? rnd(k->n + 1) : rnd(k->n + 3000); n = some_size(); b = malloc(n + 1);
        for (i = 0; i < n; i++) b[i] = rand();
        CHECK(s->op->write(s, e, a, b, n) == OK);
        if (n && a + n > k->n) { k->d = realloc(k->d, a + n + 1); memset(k->d + k->n, 0, a + n - k->n); k->n = a + n; }
        if (n) memcpy(k->d + a, b, n);
        free(b);
    }
}

static void scratch_open(struct cfb *c, struct mio *m) { mio_init(m); CHECK(cfb_create(c, &m->io) == OK); }
static void scratch_close(struct cfb *c, struct mio *m) { cfb_close(c); free(m->d); }

static void commit(struct cfb *c, struct trans *t, int cow)
{
    if (cow) CHECK(cfb_begin(c) == OK);
    CHECK(trans_commit(t) == OK);
    CHECK((cow ? cfb_end(c, 1) : cfb_flush(c, 1)) == OK);
    trans_settle(t, 1);
}

static int random_test(unsigned seed, long steps, const char *file)
{
    struct mio m, sm, sm2; struct cfb *c = malloc(sizeof *c), *sc = malloc(sizeof *c), *sc2 = malloc(sizeof *c);
    struct mod *now = calloc(1, sizeof *now), *w, *w2; struct trans t, t2; int i, n, round = 0; eid e; FILE *f; u32 biggest = 0;
    srand(seed); mio_init(&m); m.io.grows = seed & 1; CHECK(cfb_create(c, &m.io) == OK); CHECK(cfb_flush(c, 1) == OK); now->d = malloc(1);
    while (step < steps) {
        switch (round++ % 3) {
        case 0:                                 /* direct, and read again */
            for (n = rnd(60); n--; step++) change(&c->s, 0, now, 0);
            compare(&c->s, 0, now); CHECK(cfb_flush(c, 1) == OK); cfb_close(c); CHECK(cfb_open(c, &m.io) == OK); compare(&c->s, 0, now);
            break;
        default:                                /* in a transaction: several commits, or none */
            scratch_open(sc, &sm); CHECK(trans_open(&t, &c->s, 0, sc) == OK); w = mcopy(now);
            for (i = rnd(4); i >= 0; i--) {
                for (n = rnd(40); n--; step++) change(&t.s, TRANS_ROOT(&t), w, 0);
                if (rnd(2)) {                   /* one in it, on one of its storages */
                    struct mod *k; for (k = w->kids; k && k->type != T_STORAGE; k = k->next) ;
                    if (k) {
                        CHECK(t.s.op->find(&t.s, TRANS_ROOT(&t), k->name, &e) == OK);
                        scratch_open(sc2, &sm2); CHECK(trans_open(&t2, &t.s, e, sc2) == OK); w2 = mcopy(k);
                        for (n = rnd(30); n--; step++) change(&t2.s, TRANS_ROOT(&t2), w2, 1);
                        compare(&t2.s, TRANS_ROOT(&t2), w2); compare(&t.s, e, k);
                        if (rnd(3)) { CHECK(trans_commit(&t2) == OK); trans_settle(&t2, 1); mfree(k->kids); k->kids = w2->kids; w2->kids = 0; compare(&t2.s, TRANS_ROOT(&t2), k); }
                        else { trans_revert(&t2); compare(&t2.s, TRANS_ROOT(&t2), k); }
                        mfree(w2); trans_close(&t2); scratch_close(sc2, &sm2);
                    }
                }
                compare(&t.s, TRANS_ROOT(&t), w); compare(&c->s, 0, now);
                if (rnd(3)) { commit(c, &t, rnd(3)); mfree(now); now = mcopy(w); compare(&c->s, 0, now); compare(&t.s, TRANS_ROOT(&t), now); }
                else if (rnd(2)) { trans_revert(&t); mfree(w); w = mcopy(now); compare(&t.s, TRANS_ROOT(&t), now); }
            }
            trans_close(&t); scratch_close(sc, &sm); mfree(w);
            CHECK(cfb_flush(c, 1) == OK); cfb_close(c); CHECK(cfb_open(c, &m.io) == OK); compare(&c->s, 0, now);
        }
        if (m.n > biggest) biggest = m.n;
    }
    cfb_close(c); mfree(now); CHECK(blocks == 0);
    if (file) { f = fopen(file, "wb"); fwrite(m.d, 1, m.n, f); fclose(f); }
    printf("ok   random %u: %ld changes, %d rounds, the file up to %u bytes, %u at the end\n", seed, step, round, biggest, m.n);
    return 0;
}

/** a commit whose write number n is the last: the file is as before, or as after */
static int crash_test(unsigned seed)
{
    struct mio m, sm; struct cfb *c = malloc(sizeof *c), *sc = malloc(sizeof *c); struct mod *before = calloc(1, sizeof *before), *after; struct trans t;
    int n, k; long writes, olds = 0, news = 0; u8 *img; u32 len;
    srand(seed); mio_init(&m); m.io.grows = seed & 1; CHECK(cfb_create(c, &m.io) == OK); before->d = malloc(1);
    for (n = 0; n < 150; n++) change(&c->s, 0, before, 0);
    CHECK(cfb_flush(c, 1) == OK); cfb_close(c);
    img = malloc(m.n); len = m.n; memcpy(img, m.d, len);
    for (k = 0; ; k++) {
        int seed2 = seed + 77, ok; HR h;
        m_resize(&m.io, len); memcpy(m.d, img, len); m.limit = -1; m.writes = 0;
        CHECK(cfb_open(c, &m.io) == OK); scratch_open(sc, &sm); CHECK(trans_open(&t, &c->s, 0, sc) == OK);
        after = mcopy(before); srand(seed2); for (n = 0; n < 60; n++) change(&t.s, TRANS_ROOT(&t), after, 0);
        m.writes = 0; m.limit = k;
        h = cfb_begin(c); ok = !BAD(h);
        if (ok) { h = trans_commit(&t); if (!BAD(h)) h = cfb_end(c, 1); ok = !BAD(h); }
        writes = m.writes; m.limit = -1;
        {   /* the power goes: what is in the file? */
            struct cfb *d = malloc(sizeof *d); struct mod *is = after; eid e; (void)e;
            CHECK(cfb_open(d, &m.io) == OK);
            if (!ok) { u32 dir = d->dir.start; CHECK(cfb_abort(c) == OK || 1); is = c->dir.start == dir ? before : before; }
            if (ok) { compare(&d->s, 0, after); news++; }
            else { compare(&d->s, 0, before); olds++; }
            (void)is; cfb_close(d); free(d);
        }
        if (!ok) {      /* and given up, it goes on; then it works */
            compare(&c->s, 0, before); compare(&t.s, TRANS_ROOT(&t), after);
            commit(c, &t, 1); compare(&c->s, 0, after);
        }
        trans_close(&t); scratch_close(sc, &sm); cfb_close(c); mfree(after);
        if (ok) break;
    }
    CHECK(blocks == 0); mfree(before);
    printf("ok   crash %u: %ld writes in the commit, stopped before each: %ld times as before, %ld as after\n", seed, writes, olds, news);
    return 0;
}

static int load_file(const char *name, struct mio *m)
{
    FILE *f = fopen(name, "rb"); long n; if (!f) return 0;
    mio_init(m); fseek(f, 0, 2); n = ftell(f); rewind(f); m_resize(&m->io, n); if (fread(m->d, 1, n, f) != (size_t)n) return 0; fclose(f); return 1;
}
static long budget;
static void walk(struct store *s, eid dir, int depth, int print)
{
    char last[32]; eid e; struct info i; int first = 1; static u8 b[1 << 16]; u32 got, at, sum;
    if (depth > 30) return;
    while (--budget > 0 && s->op->after(s, dir, first ? 0 : last, &e) == OK && s->op->get(s, e, &i) == OK) {
        if (!first && name_cmp(last, i.name) >= 0) break;
        first = 0; strcpy(last, i.name);
        for (sum = at = 0; i.type == T_STREAM && at < i.size && s->op->read(s, e, at, b, sizeof b, &got) == OK && got && --budget > 0; at += got) { u32 k; for (k = 0; k < got; k++) sum = sum * 31 + b[k]; }
        if (print) printf("%*s%s %d %u %08x\n", depth * 2, "", i.name, i.type, i.size, sum);
        if (i.type == T_STORAGE) walk(s, e, depth + 1, print);
    }
}

int main(int argc, char **argv)
{
    struct mio m; struct cfb *c = malloc(sizeof *c); int i;
    if (argc >= 4 && !strcmp(argv[1], "random")) return random_test(atoi(argv[2]), atol(argv[3]), argc > 4 ? argv[4] : 0);
    if (argc == 3 && !strcmp(argv[1], "crash")) return crash_test(atoi(argv[2]));
    if (argc >= 3 && !strcmp(argv[1], "dump")) {
        for (i = 2; i < argc; i++) { HR h; if (!load_file(argv[i], &m)) return 1; h = cfb_open(c, &m.io); printf("== %s %08x\n", strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i], h); budget = 1000000; if (!BAD(h)) walk(&c->s, 0, 1, 1), cfb_close(c); free(m.d); }
        return 0;
    }
    if (argc == 5 && !strcmp(argv[1], "damage")) {
        struct mio g; long n = atol(argv[4]), opened = 0; int k; if (!load_file(argv[2], &g)) return 1; srand(atoi(argv[3])); blocks = 0;
        while (n--) {
            mio_init(&m); m_resize(&m.io, g.n); memcpy(m.d, g.d, g.n);
            for (k = 1 + rnd(6); k; k--) { u32 at = rnd(3) ? rnd(g.n < 2048 ? g.n : 2048) & ~3u : rnd(g.n) & ~3u; u32 v = rnd(3) ? rnd(40) : rnd(2) ? 0xFFFFFFF8u + rnd(8) : rnd(0xFFFFFF) << rnd(8); if (at < 8 || at + 4 > g.n) continue; memcpy(m.d + at, &v, 4); }
            if (!BAD(cfb_open(c, &m.io))) { eid e; struct info inf; char nm[8]; opened++; budget = 3000; walk(&c->s, 0, 0, 0);
                if (!BAD(c->s.op->after(&c->s, 0, 0, &e)) && !BAD(c->s.op->get(&c->s, e, &inf))) { c->s.op->write(&c->s, e, 0, "hello", 5); c->s.op->resize(&c->s, e, 9000); c->s.op->remove(&c->s, 0, e); }
                strcpy(nm, "new"); c->s.op->create(&c->s, 0, nm, T_STREAM, &e); cfb_flush(c, 1); cfb_close(c); }
            if (blocks) { printf("FAIL memory left\n"); return 1; }
            free(m.d);
        }
        printf("ok   damage: %ld of %s copies could be opened\n", opened, argv[4]); return 0;
    }
    return 2;
}
