/**
 * @file cfb.c
 * @brief Compound files as [MS-CFB] describes them, version 3: sectors of 512
 *        bytes, the sector tables, the directory with its trees of names, the
 *        small streams in 64-byte pieces.
 *
 * Tables go through a few cached pages, a stream's data straight between the
 * file and its owner. Nothing in a file is believed: chains are followed no
 * further than the file can be long.
 *
 * Between cfb_begin and cfb_end no sector of the state the file is in is
 * written to or used again; cfb_end's write of the header makes the new state
 * the file's, in one step.
 */
#include "cfb.h"

static const u8 magic[8] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };
/* of the time before OLE 2 was released: one is read, one refused */
static const u8 magic_b2[8] = { 0x0E, 0x11, 0xFC, 0x0D, 0xD0, 0xCF, 0x11, 0xE0 };
static const u8 magic_b1[8] = { 0xD0, 0xCF, 0x11, 0xE0, 0x0E, 0x11, 0xFC, 0x0D };

#define TRY(x)  do { HR h_ = (x); if (BAD(h_)) return h_; } while (0)
#define POS(s)  (((s) + 1) * SECT)

static u32 rd32(const u8 FAR *p) { return *(const u32 FAR *)p; }
static u16 rd16(const u8 FAR *p) { return *(const u16 FAR *)p; }
static void wr32(u8 FAR *p, u32 v) { *(u32 FAR *)p = v; }
static void wr16(u8 FAR *p, u16 v) { *(u16 FAR *)p = v; }

static int same(const u8 FAR *a, const u8 FAR *b, int n)
{
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

/* ---- the file ---- */

/** @brief Bytes to the file, which grows for them. */
static HR put(struct cfb FAR *c, u32 at, const void FAR *buf, u32 n)
{
    if (at + n > c->iosize && c->io->grows && at <= c->iosize) {
        /* (DOS goes through a file's clusters from the first for each step
         * back: no longer size first, and then back to write) */
        TRY(c->io->write(c->io, at, buf, n));
        c->iosize = at + n;
        return OK;
    }
    if (at + n > c->iosize) {
        u32 to = (at + n + SECT - 1) & ~(u32)(SECT - 1);
        TRY(c->io->resize(c->io, to));
        c->iosize = to;
    }
    return c->io->write(c->io, at, buf, n);
}

static HR fetch(struct cfb FAR *c, u32 at, void FAR *buf, u32 n)
{
    u32 got = 0;
    TRY(c->io->read(c->io, at, buf, n, &got));
    return got == n ? OK : E_READFAULT;
}

/* ---- pages ---- */

static HR page_out(struct cfb FAR *c, struct page FAR *p)
{
    if (p->dirty) {
        TRY(put(c, POS(p->sec), p->buf, SECT));
        p->dirty = 0;
    }
    return OK;
}

#define P_READ  0
#define P_WRITE 1       /* it will be changed */
#define P_NEW   2       /* what is in the file does not matter */

/** @brief A table's sector in memory. It stays there until the next call only. */
static HR page(struct cfb FAR *c, u32 sec, int how, u8 FAR * FAR *buf)
{
    struct page FAR *p = 0;
    int i, old = -1;
    for (i = 0; i < PAGES; i++) {
        if (c->pg[i] && c->pg[i]->sec == sec) {
            p = c->pg[i];
            break;
        }
        if (old < 0 || !c->pg[i] || (c->pg[old] && c->pg[i]->used < c->pg[old]->used))
            if (old < 0 || c->pg[old])
                old = i;
    }
    if (!p) {
        if (sec >= SECT_MAX || sec > 0x3FFFFEuL)
            return E_READFAULT;
        if (!c->pg[old]) {
            c->pg[old] = (struct page FAR *)mem_get(sizeof(struct page));
            if (!c->pg[old])
                return E_MEMORY;
            c->pg[old]->sec = NONE;
        }
        p = c->pg[old];
        TRY(page_out(c, p));
        p->sec = NONE;
        if (how != P_NEW)
            TRY(fetch(c, POS(sec), p->buf, SECT));
        p->sec = sec;
    }
    if (how == P_NEW)
        fzero(p->buf, SECT);
    if (how != P_READ) {
        p->dirty = 1;
        c->changed = 1;
    }
    p->used = ++c->clock;
    *buf = p->buf;
    return OK;
}

/** @brief A sector's page is not needed any more. */
static void page_drop(struct cfb FAR *c, u32 sec)
{
    int i;
    for (i = 0; i < PAGES; i++)
        if (c->pg[i] && c->pg[i]->sec == sec) {
            c->pg[i]->sec = NONE;
            c->pg[i]->dirty = 0;
            c->pg[i]->used = 0;
        }
}

/* ---- the sector table ---- */

static int is_old(struct cfb FAR *c, u32 s)
{
    u8 FAR *b;
    if (!c->cow || (s >> 15) >= 128 || !(b = c->old[s >> 15]))
        return 0;
    return b[(unsigned)(s & 0x7FFF) >> 3] >> (s & 7) & 1;
}

/** @brief Where the table's sector number i is. */
static HR fat_sect(struct cfb FAR *c, u32 i, u32 FAR *s)
{
    u8 FAR *b;
    if (i >= c->nfat)
        return E_READFAULT;
    if (i < 109) {
        *s = c->fat0[(unsigned)i];
        return OK;
    }
    i -= 109;
    if (i / 127 >= c->ndif)
        return E_READFAULT;
    TRY(page(c, c->difs[(unsigned)(i / 127)], P_READ, &b));
    *s = rd32(b + (unsigned)(i % 127) * 4);
    return OK;
}

static HR fat_get(struct cfb FAR *c, u32 n, u32 FAR *v)
{
    u32 s;
    u8 FAR *b;
    TRY(fat_sect(c, n >> 7, &s));
    TRY(page(c, s, P_READ, &b));
    *v = rd32(b + (unsigned)(n & 127) * 4);
    return OK;
}

static HR fat_set(struct cfb FAR *c, u32 n, u32 v)
{
    u32 s;
    u8 FAR *b;
    TRY(fat_sect(c, n >> 7, &s));
    TRY(page(c, s, P_WRITE, &b));
    wr32(b + (unsigned)(n & 127) * 4, v);
    if (v == NONE && n < c->hint)
        c->hint = n;
    return OK;
}

/** @brief Room for the DIFAT's sector numbers. */
static HR difs_room(struct cfb FAR *c, u32 n)
{
    u32 FAR *p, i;
    if (n <= c->maxdifs)
        return OK;
    if (n > 300)                            /* (4 GB) */
        return E_FULL;
    p = (u32 FAR *)mem_get((n + 8) * 4);
    if (!p)
        return E_MEMORY;
    for (i = 0; i < c->ndif; i++)
        p[(unsigned)i] = c->difs[(unsigned)i];
    mem_free(c->difs);
    c->difs = p;
    c->maxdifs = n + 8;
    return OK;
}

/** @brief The table's sector number i is at s from now on (i at most one more
 * than there are; a DIFAT sector for it is there). */
static HR fat_place(struct cfb FAR *c, u32 i, u32 s)
{
    u8 FAR *b;
    if (i < 109) {
        c->fat0[(unsigned)i] = s;
        c->changed = 1;
        return OK;
    }
    i -= 109;
    TRY(page(c, c->difs[(unsigned)(i / 127)], P_WRITE, &b));
    wr32(b + (unsigned)(i % 127) * 4, s);
    return OK;
}

/** @brief A new DIFAT sector at s, behind those there are. */
static HR dif_add(struct cfb FAR *c, u32 s)
{
    u8 FAR *b;
    unsigned i;
    TRY(difs_room(c, c->ndif + 1));
    TRY(page(c, s, P_NEW, &b));
    for (i = 0; i < SECT; i += 4)
        wr32(b + i, NONE);
    wr32(b + 508, CHAIN_END);
    if (c->ndif) {
        TRY(page(c, c->difs[(unsigned)c->ndif - 1], P_WRITE, &b));
        wr32(b + 508, s);
    } else
        c->dif = s;
    c->difs[(unsigned)c->ndif++] = s;
    c->changed = 1;
    return OK;
}

/** @brief The table grows by a sector, the first of those it is to tell of. */
static HR fat_grow(struct cfb FAR *c)
{
    u32 s = c->nfat << 7, i = c->nfat;
    u8 FAR *b;
    unsigned k;
    int dif = i >= 109 && (i - 109) / 127 >= c->ndif;
    if (s > 0x3FFF00uL)                     /* 2 GB: DOS has no longer files */
        return E_FULL;
    TRY(page(c, s, P_NEW, &b));
    for (k = 0; k < SECT; k += 4)
        wr32(b + k, NONE);
    wr32(b, FAT_SECT);
    if (dif) {
        wr32(b + 4, DIF_SECT);
        TRY(dif_add(c, s + 1));
    }
    TRY(fat_place(c, i, s));
    c->nfat++;
    return OK;
}

/** @brief A free sector: the first. It is the end of a chain now. */
static HR sect_new(struct cfb FAR *c, u32 FAR *out)
{
    u32 n, s;
    u8 FAR *b;
    for (n = c->hint; ; ) {
        if ((n >> 7) >= c->nfat)
            TRY(fat_grow(c));
        TRY(fat_sect(c, n >> 7, &s));
        TRY(page(c, s, P_READ, &b));
        do {
            if (rd32(b + (unsigned)(n & 127) * 4) == NONE && !is_old(c, n)) {
                TRY(page(c, s, P_WRITE, &b));
                wr32(b + (unsigned)(n & 127) * 4, CHAIN_END);
                c->hint = n + 1;
                *out = n;
                return OK;
            }
        } while (++n & 127);
    }
}

/* ---- chains ---- */

/** @brief The sector at an index of a chain; CHAIN_END when it is shorter. */
static HR chain_at(struct cfb FAR *c, struct chain FAR *h, u32 index, u32 FAR *out)
{
    u32 s, i;
    if (h->sec == NONE || h->index > index) {
        if (h->mark && h->mark <= index) {
            h->index = h->mark;
            h->sec = h->msec;
        } else {
            h->index = 0;
            h->sec = h->start;
        }
    }
    s = h->sec;
    i = h->index;
    if (s >= SECT_MAX) {
        h->sec = NONE;
        *out = CHAIN_END;
        return OK;
    }
    if (s >= c->nfat << 7)                  /* (no table tells of it) */
        return E_READFAULT;
    while (i < index) {
        u32 v;
        TRY(fat_get(c, s, &v));
        if (v >= SECT_MAX) {
            h->index = i;
            h->sec = s;
            *out = CHAIN_END;
            return v == CHAIN_END ? OK : E_READFAULT;
        }
        if (++i > c->nfat << 7)             /* it goes round in circles */
            return E_READFAULT;
        s = v;
    }
    h->index = i;
    h->sec = s;
    *out = s;
    return OK;
}

/** @brief The chain from s on is free. */
static HR chain_free(struct cfb FAR *c, u32 s)
{
    u32 v, n = 0;
    c->last.start = NONE;
    while (s < SECT_MAX) {
        TRY(fat_get(c, s, &v));
        if (v == NONE || n++ > c->nfat << 7)
            return E_READFAULT;
        TRY(fat_set(c, s, NONE));
        page_drop(c, s);
        s = v;
    }
    return OK;
}

/** @brief One more sector at a chain's end, whose index is index. */
static HR chain_add(struct cfb FAR *c, struct chain FAR *h, u32 index, u32 FAR *out)
{
    u32 s, last;
    if (index) {
        TRY(chain_at(c, h, index - 1, &last));
        if (last == CHAIN_END)
            return E_READFAULT;
    }
    TRY(sect_new(c, &s));
    if (index)
        TRY(fat_set(c, last, s));
    else
        h->start = s;
    h->index = index;
    h->sec = s;
    c->changed = 1;
    *out = s;
    return OK;
}

/** @brief The sector at an index, to be written to: another in its place if
 * it is one of the state to be kept, with what is in it if keep. */
static HR chain_own(struct cfb FAR *c, struct chain FAR *h, u32 index, int keep, u32 FAR *out)
{
    u32 s, n, prev, next;
    u8 FAR *b, FAR *t;
    TRY(chain_at(c, h, index, &s));
    if (s == CHAIN_END)
        return E_READFAULT;
    if (is_old(c, s)) {
        h->mark = 0;
        if (index)
            TRY(chain_at(c, h, index - 1, &prev));
        TRY(fat_get(c, s, &next));
        TRY(sect_new(c, &n));
        if (keep) {
            t = (u8 FAR *)mem_get(SECT);
            if (!t)
                return E_MEMORY;
            {
                HR e = page(c, s, P_READ, &b);
                if (!BAD(e)) {
                    fcopy(t, b, SECT);
                    e = page(c, n, P_NEW, &b);
                    if (!BAD(e))
                        fcopy(b, t, SECT);
                }
                mem_free(t);
                TRY(e);
            }
        }
        TRY(fat_set(c, n, next));
        if (index)
            TRY(fat_set(c, prev, n));
        else
            h->start = n;
        TRY(fat_set(c, s, NONE));
        page_drop(c, s);
        h->index = index;
        h->sec = n;
        c->changed = 1;
        s = n;
    }
    *out = s;
    return OK;
}

/** @brief The sectors of n bytes at at, none of them one to be kept. */
static HR own_data(struct cfb FAR *c, struct chain FAR *h, u32 at, u32 n)
{
    u32 i, t, a = at / SECT, b = (at + n - 1) / SECT;
    int k;
    for (i = a; i <= b; i++) {
        TRY(chain_at(c, h, i, &t));
        if (t == CHAIN_END)
            return E_READFAULT;
        if (!is_old(c, t))
            continue;
        /* (the copy is made in a page: into the file, where data is) */
        TRY(chain_own(c, h, i, (i == a && at % SECT) || (i == b && (at + n) % SECT), &t));
        for (k = 0; k < PAGES; k++)
            if (c->pg[k] && c->pg[k]->sec == t)
                TRY(page_out(c, c->pg[k]));
        page_drop(c, t);
    }
    return OK;
}

/** @brief A chain's data. All of it is there (cfb_length). Its start can be
 * another afterwards, between cfb_begin and cfb_end. */
HR cfb_rw(struct cfb FAR *c, struct chain FAR *h, u32 at, void FAR *buf, u32 n, int write)
{
    u8 FAR *p = (u8 FAR *)buf;
    if (write && n && c->cow)
        TRY(own_data(c, h, at, n));
    while (n) {
        u32 i = at / SECT, s, t, run = SECT - at % SECT;
        TRY(chain_at(c, h, i, &s));
        if (s == CHAIN_END)
            return E_READFAULT;
        /* as many that follow each other as there are, up to 32 KB */
        while (run < n && run < 0x7C00) {
            TRY(chain_at(c, h, ++i, &t));
            if (t != s + i - at / SECT)
                break;
            run += SECT;
        }
        if (run > n)
            run = n;
        if (write) {
            TRY(put(c, POS(s) + at % SECT, p, run));
            c->changed = 1;
        } else
            TRY(fetch(c, POS(s) + at % SECT, p, run));
        at += run;
        n -= run;
        p = far_add(p, run);
    }
    return OK;
}

static HR zeros(struct cfb FAR *c, struct chain FAR *h, u32 from, u32 to)
{
    static const u8 zero[SECT] = { 0 };
    while (from < to) {
        u32 n = SECT - from % SECT;
        if (n > to - from)
            n = to - from;
        TRY(cfb_rw(c, h, from, (void FAR *)zero, n, 1));
        from += n;
    }
    return OK;
}

/** @brief A chain for to bytes instead of from. What is new is 0 up to clear,
 * and in the last sector behind to; the rest is for the caller to write. */
HR cfb_length(struct cfb FAR *c, struct chain FAR *h, u32 from, u32 to, u32 clear)
{
    u32 a = (from + SECT - 1) / SECT, b = (to + SECT - 1) / SECT, s, i;
    if (to > 0x7FFF0000uL)
        return E_FULL;
    if (b > a) {
        if (a) {
            TRY(chain_at(c, h, a - 1, &s));
            if (s == CHAIN_END)
                return E_READFAULT;
            h->mark = a - 1;
            h->msec = s;
        }
        for (i = a; i < b; i++) {
            HR e = chain_add(c, h, i, &s);
            if (BAD(e)) {                   /* as it was */
                if (i > a)
                    cfb_length(c, h, i * SECT, from, 0);
                return e;
            }
        }
    } else if (b < a) {
        h->mark = 0;
        if (!b) {
            s = h->start;
            h->start = CHAIN_END;
        } else {
            u32 last;
            TRY(chain_at(c, h, b - 1, &last));
            if (last == CHAIN_END)
                return E_READFAULT;
            TRY(fat_get(c, last, &s));
            TRY(fat_set(c, last, CHAIN_END));
        }
        h->index = 0;
        h->sec = NONE;
        TRY(chain_free(c, s));
    }
    if (to <= from)
        return OK;
    TRY(zeros(c, h, from, clear < to ? clear : to));
    return b > a && to % SECT ? zeros(c, h, clear < to ? to : clear, b * SECT) : OK;
}

/* ---- small streams: pieces of 64 bytes, a table of their own ---- */

static HR mini_get(struct cfb FAR *c, u32 n, u32 FAR *v)
{
    u32 s;
    u8 FAR *b;
    if ((n >> 7) >= c->nminifat)
        return E_READFAULT;
    TRY(chain_at(c, &c->mini, n >> 7, &s));
    if (s == CHAIN_END)
        return E_READFAULT;
    TRY(page(c, s, P_READ, &b));
    *v = rd32(b + (unsigned)(n & 127) * 4);
    return OK;
}

static HR mini_set(struct cfb FAR *c, u32 n, u32 v)
{
    u32 s;
    u8 FAR *b;
    TRY(chain_own(c, &c->mini, n >> 7, 1, &s));
    TRY(page(c, s, P_WRITE, &b));
    wr32(b + (unsigned)(n & 127) * 4, v);
    if (v == NONE && n < c->minihint)
        c->minihint = n;
    return OK;
}

static HR root_entry(struct cfb FAR *c);

static HR mini_new(struct cfb FAR *c, u32 FAR *out)
{
    u32 n, v, s, need;
    u8 FAR *b;
    unsigned k;
    for (n = c->minihint; ; n++) {
        if ((n >> 7) >= c->nminifat) {
            TRY(chain_add(c, &c->mini, c->nminifat, &s));
            TRY(page(c, s, P_NEW, &b));
            for (k = 0; k < SECT; k += 4)
                wr32(b + k, NONE);
            c->nminifat++;
        }
        TRY(mini_get(c, n, &v));
        if (v == NONE)
            break;
    }
    need = (n + 1) * 64;
    if (need > c->rootsize) {
        /* (the chain is as long as rootsize says, in whole sectors) */
        if ((need + SECT - 1) / SECT > (c->rootsize + SECT - 1) / SECT)
            TRY(cfb_length(c, &c->root, (c->rootsize + SECT - 1) / SECT * SECT, (need + SECT - 1) / SECT * SECT, NONE));
        c->rootsize = need;
        TRY(root_entry(c));
    }
    TRY(mini_set(c, n, CHAIN_END));
    c->minihint = n + 1;
    *out = n;
    return OK;
}

static HR mini_free(struct cfb FAR *c, u32 s)
{
    u32 v, n = 0;
    while (s < SECT_MAX) {
        TRY(mini_get(c, s, &v));
        if (v == NONE || n++ > c->nminifat << 7)
            return E_READFAULT;
        TRY(mini_set(c, s, NONE));
        s = v;
    }
    /* the stream of all small ones ends behind the last piece in use */
    for (n = c->rootsize / 64; n; n--) {
        TRY(mini_get(c, n - 1, &v));
        if (v != NONE)
            break;
    }
    if (n * 64 < c->rootsize) {
        u32 a = (c->rootsize + SECT - 1) / SECT * SECT, b = (n * 64 + SECT - 1) / SECT * SECT;
        c->rootsize = n * 64;
        if (b < a)
            TRY(cfb_length(c, &c->root, a, b, 0));
        TRY(root_entry(c));
    }
    return OK;
}

static HR mini_at(struct cfb FAR *c, u32 start, u32 index, u32 FAR *out)
{
    u32 n = 0;
    while (index-- && start < SECT_MAX) {
        TRY(mini_get(c, start, &start));
        if (n++ > c->nminifat << 7)
            return E_READFAULT;
    }
    if (start >= SECT_MAX)
        return E_READFAULT;
    *out = start;
    return OK;
}

static HR mini_rw(struct cfb FAR *c, u32 start, u32 at, u8 FAR *buf, u32 n, int write)
{
    u32 s, k, first = c->root.start;
    TRY(mini_at(c, start, at / 64, &s));
    while (n) {
        k = 64 - at % 64;
        if (k > n)
            k = n;
        if (s * 64 + at % 64 + k > c->rootsize)
            return E_READFAULT;
        TRY(cfb_rw(c, &c->root, s * 64 + at % 64, buf, k, write));
        buf += (unsigned)k;
        at += k;
        n -= k;
        if (n) {
            TRY(mini_get(c, s, &s));
            if (s >= SECT_MAX)
                return E_READFAULT;
        }
    }
    return c->root.start != first ? root_entry(c) : OK;
}

/** @brief A small stream's length changed; *start its first piece. */
static HR mini_length(struct cfb FAR *c, u32 FAR *start, u32 from, u32 to)
{
    static const u8 zero[64] = { 0 };
    u32 a = (from + 63) / 64, b = (to + 63) / 64, s, last;
    if (b > a) {
        if (a)
            TRY(mini_at(c, *start, a - 1, &last));
        for (; a < b; a++) {
            TRY(mini_new(c, &s));
            if (a)
                TRY(mini_set(c, last, s));
            else
                *start = s;
            last = s;
        }
    } else if (b < a) {
        if (!b) {
            s = *start;
            *start = CHAIN_END;
        } else {
            TRY(mini_at(c, *start, b - 1, &last));
            TRY(mini_get(c, last, &s));
            TRY(mini_set(c, last, CHAIN_END));
        }
        TRY(mini_free(c, s));
    }
    while (from < to) {
        u32 n = 64 - from % 64;
        if (n > to - from)
            n = to - from;
        TRY(mini_rw(c, *start, from, (u8 FAR *)zero, n, 1));
        from += n;
    }
    return OK;
}

/* ---- directory entries ---- */

#define D_NAME  0
#define D_CB    64
#define D_TYPE  66
#define D_COLOR 67
#define D_LEFT  68
#define D_RIGHT 72
#define D_CHILD 76
#define D_CLSID 80
#define D_BITS  96
#define D_CTIME 100
#define D_MTIME 108
#define D_START 116
#define D_SIZE  120
#define RED     0
#define BLACK   1

static HR dent(struct cfb FAR *c, u32 i, int how, u8 FAR * FAR *p)
{
    u32 s;
    u8 FAR *b;
    if (i >= c->ndir)
        return E_READFAULT;
    if (how == P_READ)
        TRY(chain_at(c, &c->dir, i >> 2, &s));
    else
        TRY(chain_own(c, &c->dir, i >> 2, 1, &s));
    if (s == CHAIN_END)
        return E_READFAULT;
    TRY(page(c, s, how, &b));
    *p = b + ((unsigned)i & 3) * 128;
    return OK;
}

static HR dent_get(struct cfb FAR *c, u32 i, int field, u32 FAR *v)
{
    u8 FAR *p;
    TRY(dent(c, i, P_READ, &p));
    *v = rd32(p + field);
    return OK;
}

static HR dent_set(struct cfb FAR *c, u32 i, int field, u32 v)
{
    u8 FAR *p;
    TRY(dent(c, i, P_READ, &p));
    if (rd32(p + field) == v)
        return OK;
    TRY(dent(c, i, P_WRITE, &p));
    wr32(p + field, v);
    return OK;
}

/** @brief The root's entry says where the small streams are. */
static HR root_entry(struct cfb FAR *c)
{
    TRY(dent_set(c, 0, D_SIZE, c->rootsize));
    return dent_set(c, 0, D_START, c->rootsize ? c->root.start : CHAIN_END);
}

static void dent_clear(u8 FAR *p)
{
    fzero(p, 128);
    wr32(p + D_LEFT, NONE);
    wr32(p + D_RIGHT, NONE);
    wr32(p + D_CHILD, NONE);
}

static HR dir_grow(struct cfb FAR *c)
{
    u32 s;
    u8 FAR *b;
    int k;
    TRY(chain_add(c, &c->dir, c->ndir >> 2, &s));
    TRY(page(c, s, P_NEW, &b));
    for (k = 0; k < 4; k++)
        dent_clear(b + k * 128);
    c->ndir += 4;
    return OK;
}

static HR dent_new(struct cfb FAR *c, u32 FAR *out)
{
    u32 i;
    u8 FAR *p;
    for (i = c->dirhint; ; i++) {
        if (i >= c->ndir)
            TRY(dir_grow(c));
        TRY(dent(c, i, P_READ, &p));
        if (!p[D_TYPE] && i)
            break;
    }
    c->dirhint = i + 1;
    *out = i;
    return OK;
}

/* ---- names ---- */

static int up(int ch) { return ch >= 'a' && ch <= 'z' ? ch - 32 : ch; }

/** @brief The order of names in a file's trees: shorter ones first, then by
 * their letters as capitals (a-z only, as Microsoft's). */
int name_cmp(const char FAR *a, const char FAR *b)
{
    int i, la, lb;
    for (la = 0; a[la]; la++) ;
    for (lb = 0; b[lb]; lb++) ;
    if (la != lb)
        return la - lb;
    for (i = 0; i < la; i++) {
        int x = up((u8)a[i]), y = up((u8)b[i]);
        if (x != y)
            return x - y;
    }
    return 0;
}

static void name_get(const u8 FAR *p, char FAR *name)
{
    int i, n = rd16(p + D_CB) / 2 - 1;
    if (n > NAMELEN - 1)
        n = NAMELEN - 1;
    for (i = 0; i < n; i++) {
        u16 ch = rd16(p + i * 2);
        if (!ch)
            break;
        name[i] = ch > 255 ? '?' : (char)ch;
    }
    name[i] = 0;
}

static void name_put(u8 FAR *p, const char FAR *name)
{
    int i;
    fzero(p, 64);
    for (i = 0; i < NAMELEN - 1 && name[i]; i++)
        wr16(p + i * 2, (u8)name[i]);
    wr16(p + D_CB, (u16)(i * 2 + 2));
}

/** @brief Name against entry i's. */
static HR cmp_entry(struct cfb FAR *c, const char FAR *name, u32 i, int FAR *r)
{
    char n[NAMELEN];
    u8 FAR *p;
    TRY(dent(c, i, P_READ, &p));
    name_get(p, n);
    *r = name_cmp(name, n);
    return OK;
}

/* ---- the trees: red and black, grown from above (Sedgewick). The
 * storage's entry stands for the tree's head, its child for the head's. ---- */

static HR side(struct cfb FAR *c, u32 dir, u32 x, const char FAR *name, int FAR *field)
{
    int r;
    if (x == dir)
        *field = D_CHILD;
    else {
        TRY(cmp_entry(c, name, x, &r));
        *field = r < 0 ? D_LEFT : D_RIGHT;
    }
    return OK;
}

static HR color_get(struct cfb FAR *c, u32 i, int FAR *col)
{
    u8 FAR *p;
    *col = BLACK;
    if (i == NONE)
        return OK;
    TRY(dent(c, i, P_READ, &p));
    *col = p[D_COLOR];
    return OK;
}

static HR color_set(struct cfb FAR *c, u32 i, int col)
{
    u8 FAR *p;
    TRY(dent(c, i, P_READ, &p));
    if (p[D_COLOR] == col)
        return OK;
    TRY(dent(c, i, P_WRITE, &p));
    p[D_COLOR] = (u8)col;
    return OK;
}

/** @brief The child of y's on name's side turned with its own. @param top which
 * is on top now */
static HR rotate(struct cfb FAR *c, u32 dir, u32 y, const char FAR *name, u32 FAR *top)
{
    u32 k, g, t;
    int fy, fk, other;
    TRY(side(c, dir, y, name, &fy));
    TRY(dent_get(c, y, fy, &k));
    TRY(side(c, dir, k, name, &fk));
    other = fk == D_LEFT ? D_RIGHT : D_LEFT;
    TRY(dent_get(c, k, fk, &g));
    TRY(dent_get(c, g, other, &t));
    TRY(dent_set(c, k, fk, t));
    TRY(dent_set(c, g, other, k));
    TRY(dent_set(c, y, fy, g));
    *top = g;
    return OK;
}

static HR balance(struct cfb FAR *c, u32 dir, u32 gg, u32 g, u32 p, u32 FAR *x, const char FAR *name)
{
    u32 k;
    int col, a, b;
    TRY(color_set(c, *x, RED));
    TRY(dent_get(c, *x, D_LEFT, &k));
    if (k != NONE)
        TRY(color_set(c, k, BLACK));
    TRY(dent_get(c, *x, D_RIGHT, &k));
    if (k != NONE)
        TRY(color_set(c, k, BLACK));
    if (p != dir) {
        TRY(color_get(c, p, &col));
        if (col == RED && g != dir) {
            TRY(color_set(c, g, RED));
            TRY(side(c, dir, g, name, &a));
            TRY(side(c, dir, p, name, &b));
            if (a != b)
                TRY(rotate(c, dir, g, name, &k));
            TRY(rotate(c, dir, gg, name, x));
            TRY(color_set(c, *x, BLACK));
        }
    }
    TRY(dent_get(c, dir, D_CHILD, &k));
    return color_set(c, k, BLACK);
}

/** @brief Entry n, which has its name, into dir's tree. */
static HR tree_add(struct cfb FAR *c, u32 dir, u32 n, const char FAR *name)
{
    u32 x = dir, p = dir, g = dir, gg = dir, k, steps = 0;
    int f, a, b;
    for (;;) {
        gg = g;
        g = p;
        p = x;
        TRY(side(c, dir, x, name, &f));
        TRY(dent_get(c, x, f, &x));
        if (x == NONE)
            break;
        if (steps++ > c->ndir)
            return E_READFAULT;
        TRY(dent_get(c, x, D_LEFT, &k));
        TRY(color_get(c, k, &a));
        TRY(dent_get(c, x, D_RIGHT, &k));
        TRY(color_get(c, k, &b));
        if (a == RED && b == RED)
            TRY(balance(c, dir, gg, g, p, &x, name));
    }
    TRY(dent_set(c, n, D_LEFT, NONE));
    TRY(dent_set(c, n, D_RIGHT, NONE));
    TRY(dent_set(c, p, f, n));
    x = n;
    return balance(c, dir, gg, g, p, &x, name);
}

/** @brief Entry n out of dir's tree. What takes its place is black; the tree is
 * not balanced again (nor is it by Microsoft's). */
static HR tree_del(struct cfb FAR *c, u32 dir, u32 n, const char FAR *name)
{
    u32 x = dir, p, l, r, take, steps = 0;
    int f, col;
    for (;;) {
        p = x;
        TRY(side(c, dir, x, name, &f));
        TRY(dent_get(c, x, f, &x));
        if (x == n)
            break;
        if (x == NONE || steps++ > c->ndir)
            return E_NOTFOUND;
    }
    TRY(dent_get(c, n, D_LEFT, &l));
    TRY(dent_get(c, n, D_RIGHT, &r));
    if (l == NONE || r == NONE) {
        take = l == NONE ? r : l;
        if (take != NONE)
            TRY(color_set(c, take, BLACK));
    } else {
        u32 q = n, k;
        take = r;
        for (steps = 0; ; steps++) {
            TRY(dent_get(c, take, D_LEFT, &k));
            if (k == NONE)
                break;
            if (steps > c->ndir)
                return E_READFAULT;
            q = take;
            take = k;
        }
        if (q != n) {
            TRY(dent_get(c, take, D_RIGHT, &k));
            TRY(dent_set(c, q, D_LEFT, k));
            if (k != NONE)
                TRY(color_set(c, k, BLACK));
            TRY(dent_set(c, take, D_RIGHT, r));
        }
        TRY(dent_set(c, take, D_LEFT, l));
        TRY(color_get(c, n, &col));
        TRY(color_set(c, take, col));
    }
    return dent_set(c, p, f, take);
}

/* ---- the store ---- */

static HR c_find(struct store FAR *s, eid dir, const char FAR *name, eid FAR *e)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    u32 x, steps = 0;
    int r;
    TRY(dent_get(c, (u32)dir, D_CHILD, &x));
    while (x != NONE) {
        if (steps++ > c->ndir)
            return E_READFAULT;
        TRY(cmp_entry(c, name, x, &r));
        if (!r) {
            *e = x;
            return OK;
        }
        TRY(dent_get(c, x, r < 0 ? D_LEFT : D_RIGHT, &x));
    }
    return E_NOTFOUND;
}

static HR c_after(struct store FAR *s, eid dir, const char FAR *name, eid FAR *e)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    u32 x, best = NONE, steps = 0;
    int r = -1;
    TRY(dent_get(c, (u32)dir, D_CHILD, &x));
    while (x != NONE) {
        if (steps++ > c->ndir)
            return E_READFAULT;
        if (name)
            TRY(cmp_entry(c, name, x, &r));
        if (r < 0)
            best = x;
        TRY(dent_get(c, x, r < 0 ? D_LEFT : D_RIGHT, &x));
    }
    if (best == NONE)
        return E_NOTFOUND;
    *e = best;
    return OK;
}

static HR c_create(struct store FAR *s, eid dir, const char FAR *name, int type, eid FAR *e)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    u32 n, t[2];
    u8 FAR *p;
    HR h = c_find(s, dir, name, e);
    if (h != E_NOTFOUND)
        return BAD(h) ? h : E_EXISTS;
    TRY(dent_new(c, &n));
    TRY(dent(c, n, P_WRITE, &p));
    dent_clear(p);
    name_put(p, name);
    p[D_TYPE] = (u8)type;
    if (type == T_STREAM)
        wr32(p + D_START, CHAIN_END);
    else {
        time_now(t);
        fcopy(p + D_CTIME, t, 8);
        fcopy(p + D_MTIME, t, 8);
    }
    h = tree_add(c, (u32)dir, n, name);
    *e = n;
    return h;
}

/** @brief An entry and what it has, free. */
static HR dent_free(struct cfb FAR *c, u32 i)
{
    u8 FAR *p;
    u32 start, size;
    TRY(dent(c, i, P_READ, &p));
    start = rd32(p + D_START);
    size = rd32(p + D_SIZE);
    if (p[D_TYPE] == T_STREAM && size)
        TRY(size < CUTOFF ? mini_free(c, start) : chain_free(c, start));
    TRY(dent(c, i, P_WRITE, &p));
    dent_clear(p);
    if (i < c->dirhint)
        c->dirhint = i;
    return OK;
}

/** @brief All in a storage, free. Without recursion, for small stacks: always
 * down to an entry with nothing below it. */
static HR c_empty(struct cfb FAR *c, u32 dir)
{
    u32 steps = 0, x, k, up;
    int f, fu;
    for (;;) {
        TRY(dent_get(c, dir, D_CHILD, &x));
        if (x == NONE)
            return OK;
        up = dir;
        fu = D_CHILD;
        for (;;) {
            static const int fields[3] = { D_LEFT, D_RIGHT, D_CHILD };
            int i;
            if (steps++ > (c->ndir + 1) * 64)
                return E_READFAULT;
            k = NONE;
            for (i = 0; i < 3 && k == NONE; i++) {
                f = fields[i];
                TRY(dent_get(c, x, f, &k));
            }
            if (k == NONE)
                break;
            up = x;
            fu = f;
            x = k;
        }
        TRY(dent_free(c, x));
        TRY(dent_set(c, up, fu, NONE));
    }
}

static HR c_remove(struct store FAR *s, eid dir, eid e)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    char name[NAMELEN];
    u8 FAR *p;
    TRY(dent(c, (u32)e, P_READ, &p));
    name_get(p, name);
    TRY(tree_del(c, (u32)dir, (u32)e, name));
    TRY(c_empty(c, (u32)e));
    return dent_free(c, (u32)e);
}

static HR c_rename(struct store FAR *s, eid dir, eid e, const char FAR *name)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    char old[NAMELEN];
    u8 FAR *p;
    eid x;
    HR h = c_find(s, dir, name, &x);
    if (h != E_NOTFOUND && (BAD(h) || x != e))
        return BAD(h) ? h : E_EXISTS;
    TRY(dent(c, (u32)e, P_READ, &p));
    name_get(p, old);
    TRY(tree_del(c, (u32)dir, (u32)e, old));
    TRY(dent(c, (u32)e, P_WRITE, &p));
    name_put(p, name);
    return tree_add(c, (u32)dir, (u32)e, name);
}

static HR c_get(struct store FAR *s, eid e, struct info FAR *i)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    u8 FAR *p;
    TRY(dent(c, (u32)e, P_READ, &p));
    i->type = p[D_TYPE];
    name_get(p, i->name);
    fcopy(i->clsid, p + D_CLSID, 16);
    i->bits = rd32(p + D_BITS);
    fcopy(i->ctime, p + D_CTIME, 8);
    fcopy(i->mtime, p + D_MTIME, 8);
    i->size = i->type == T_STREAM ? rd32(p + D_SIZE) : 0;
    return i->type ? OK : E_READFAULT;
}

static HR c_set(struct store FAR *s, eid e, const struct info FAR *i, int what)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    u8 FAR *p;
    TRY(dent(c, (u32)e, P_WRITE, &p));
    if (what & I_CLSID)
        fcopy(p + D_CLSID, i->clsid, 16);
    if (what & I_BITS)
        wr32(p + D_BITS, i->bits);
    if (what & I_CTIME)
        fcopy(p + D_CTIME, i->ctime, 8);
    if (what & I_MTIME)
        fcopy(p + D_MTIME, i->mtime, 8);
    return OK;
}

/** @brief A stream's place and length. */
static HR c_where(struct cfb FAR *c, eid e, struct chain FAR *h, u32 FAR *size)
{
    u8 FAR *p;
    TRY(dent(c, (u32)e, P_READ, &p));
    if (p[D_TYPE] != T_STREAM)
        return E_FUNCTION;
    h->start = rd32(p + D_START);
    h->sec = NONE;
    h->index = h->mark = 0;
    *size = rd32(p + D_SIZE);
    return OK;
}

/** @brief The chain of the stream used last is remembered: reading on in a long
 * one does not begin at its start each time. */
static struct chain FAR *c_last(struct cfb FAR *c, struct chain FAR *h)
{
    if (c->last.start != h->start || c->last.start >= SECT_MAX)
        c->last = *h;
    return &c->last;
}

static HR c_read(struct store FAR *s, eid e, u32 at, void FAR *buf, u32 n, u32 FAR *got)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    struct chain h;
    u32 size;
    *got = 0;
    TRY(c_where(c, e, &h, &size));
    if (at >= size)
        return OK;
    if (n > size - at)
        n = size - at;
    if (n)
        TRY(size < CUTOFF ? mini_rw(c, h.start, at, (u8 FAR *)buf, n, 0) : cfb_rw(c, c_last(c, &h), at, buf, n, 0));
    *got = n;
    return OK;
}

/** @brief A stream's length. What is new is 0, up to clear at least. */
static HR stream_length(struct store FAR *s, eid e, u32 to, u32 clear)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    struct chain h;
    u32 size, start;
    u8 FAR *t;
    HR r;
    TRY(c_where(c, e, &h, &size));
    if (size == to)
        return OK;
    if (size >= CUTOFF)
        h = *c_last(c, &h);                 /* (to add to a long one without a walk) */
    c->last.start = NONE;
    start = size ? h.start : CHAIN_END;
    if (size < CUTOFF && to < CUTOFF)
        TRY(mini_length(c, &start, size, to));
    else if ((size >= CUTOFF || !size) && (to >= CUTOFF || !to)) {
        h.start = start;
        TRY(cfb_length(c, &h, size, to, clear));
        start = h.start;
        if (to)
            c->last = h;
    } else {
        /* from the one kind to the other: through memory, as much as stays */
        u32 keep = size < to ? size : to;
        t = (u8 FAR *)mem_get(keep);
        if (!t)
            return E_MEMORY;
        r = size < CUTOFF ? mini_rw(c, start, 0, t, keep, 0) : cfb_rw(c, &h, 0, t, keep, 0);
        if (!BAD(r)) {
            struct chain n;
            u32 m = CHAIN_END;
            n.start = CHAIN_END;
            n.sec = NONE;
            n.index = n.mark = 0;
            if (to >= CUTOFF) {
                r = cfb_length(c, &n, 0, to, clear);
                if (!BAD(r) && keep)
                    r = cfb_rw(c, &n, 0, t, keep, 1);
                if (!BAD(r))
                    r = mini_free(c, start);
                start = n.start;
            } else {
                r = mini_length(c, &m, 0, to);
                if (!BAD(r))
                    r = mini_rw(c, m, 0, t, keep, 1);
                if (!BAD(r))
                    r = chain_free(c, start);
                start = m;
            }
        }
        mem_free(t);
        TRY(r);
    }
    TRY(dent_set(c, (u32)e, D_START, to ? start : CHAIN_END));
    return dent_set(c, (u32)e, D_SIZE, to);
}

static HR c_resize(struct store FAR *s, eid e, u32 to)
{
    return stream_length(s, e, to, to);
}

static HR c_write(struct store FAR *s, eid e, u32 at, const void FAR *buf, u32 n)
{
    struct cfb FAR *c = (struct cfb FAR *)s;
    struct chain h;
    u32 size;
    if (!n)
        return OK;
    TRY(c_where(c, e, &h, &size));
    if (at + n < at)
        return E_FULL;
    if (at + n > size) {
        TRY(stream_length(s, e, at + n, at));
        TRY(c_where(c, e, &h, &size));
    }
    if (size < CUTOFF)
        return mini_rw(c, h.start, at, (u8 FAR *)buf, n, 1);
    if (c->cow) {
        u32 first = h.start;
        TRY(cfb_rw(c, &h, at, (void FAR *)buf, n, 1));
        c->last.start = NONE;
        return h.start != first ? dent_set(c, (u32)e, D_START, h.start) : OK;
    }
    return cfb_rw(c, c_last(c, &h), at, (void FAR *)buf, n, 1);
}

static const struct storeops cfb_ops = {
    c_find, c_after, c_create, c_remove, c_rename, c_get, c_set, c_read, c_write, c_resize
};

/* ---- as a whole ---- */

static void init(struct cfb FAR *c, struct io FAR *io)
{
    fzero(c, sizeof *c);
    c->s.op = &cfb_ops;
    c->io = io;
    c->dir.sec = c->mini.sec = c->root.sec = c->last.sec = NONE;
    c->dir.start = c->mini.start = c->root.start = CHAIN_END;
    c->last.start = NONE;
    c->dif = CHAIN_END;
}

static void difs_drop(struct cfb FAR *c)
{
    mem_free(c->difs);
    c->difs = 0;
    c->maxdifs = c->ndif = 0;
}

static void old_drop(struct cfb FAR *c)
{
    int i;
    for (i = 0; i < 128; i++) {
        mem_free(c->old[i]);
        c->old[i] = 0;
    }
    c->cow = 0;
}

void cfb_close(struct cfb FAR *c)
{
    int i;
    for (i = 0; i < PAGES; i++) {
        mem_free(c->pg[i]);
        c->pg[i] = 0;
    }
    difs_drop(c);
    old_drop(c);
}

static HR header_out(struct cfb FAR *c)
{
    u8 FAR *b = (u8 FAR *)mem_get(SECT);
    HR h;
    int i;
    if (!b)
        return E_MEMORY;
    fcopy(b, magic, 8);
    wr16(b + 0x18, 0x3B);
    wr16(b + 0x1A, 3);
    wr16(b + 0x1C, 0xFFFE);
    wr16(b + 0x1E, 9);
    wr16(b + 0x20, 6);
    wr32(b + 0x2C, c->nfat);
    wr32(b + 0x30, c->dir.start);
    wr32(b + 0x34, c->sig);
    wr32(b + 0x38, CUTOFF);
    wr32(b + 0x3C, c->nminifat ? c->mini.start : CHAIN_END);
    wr32(b + 0x40, c->nminifat);
    wr32(b + 0x44, c->ndif ? c->dif : CHAIN_END);
    wr32(b + 0x48, c->ndif);
    for (i = 0; i < 109; i++)
        wr32(b + 0x4C + i * 4, c->fat0[i]);
    h = put(c, 0, b, SECT);
    mem_free(b);
    return h;
}

HR cfb_create(struct cfb FAR *c, struct io FAR *io)
{
    u8 FAR *p;
    int i;
    init(c, io);
    for (i = 0; i < 109; i++)
        c->fat0[i] = NONE;
    c->changed = 1;
    TRY(io->resize(io, 3 * SECT));
    c->iosize = 3 * SECT;
    TRY(dir_grow(c));                       /* (the table first, for it) */
    TRY(dent(c, 0, P_WRITE, &p));
    name_put(p, "Root Entry");
    p[D_TYPE] = T_ROOT;
    wr32(p + D_START, CHAIN_END);
    c->dirhint = 1;
    return OK;
}

/** @brief The header, the DIFAT, the directory's length and its root. */
static HR load(struct cfb FAR *c)
{
    u8 FAR *b = (u8 FAR *)mem_get(SECT), FAR *p;
    u32 s, n;
    int i;
    HR h;
    if (!b)
        return E_MEMORY;
    h = c->io->size(c->io, &c->iosize);
    if (!BAD(h)) {
        n = 0;
        h = c->io->read(c->io, 0, b, SECT, &n);
        if (!BAD(h) && n != SECT)
            h = E_HEADER;
    }
    if (!BAD(h)) {
        if (same(b, magic_b1, 8))
            h = E_OLDFORMAT;
        else if (!same(b, magic, 8) && !same(b, magic_b2, 8))
            h = E_HEADER;
        else if (rd16(b + 0x1A) > 3)
            h = E_OLDDLL;
        else if (rd16(b + 0x1E) != 9 || rd16(b + 0x20) != 6)
            h = E_HEADER;
    }
    if (BAD(h)) {
        mem_free(b);
        return h;
    }
    c->nfat = rd32(b + 0x2C);
    c->dir.start = rd32(b + 0x30);
    c->sig = rd32(b + 0x34);
    c->mini.start = rd32(b + 0x3C);
    c->nminifat = rd32(b + 0x40);
    s = c->dif = rd32(b + 0x44);
    n = rd32(b + 0x48);
    for (i = 0; i < 109; i++)
        c->fat0[i] = rd32(b + 0x4C + i * 4);
    mem_free(b);
    c->dir.sec = c->mini.sec = c->root.sec = NONE;
    c->dir.mark = c->mini.mark = c->root.mark = 0;
    c->last.start = NONE;
    c->hint = c->minihint = 0;
    c->dirhint = 1;
    if (c->nfat > 0x8000uL || n > 300 || c->nfat > 109 + n * 127)
        return E_HEADER;
    TRY(difs_room(c, n));
    while (c->ndif < n) {
        if (s >= SECT_MAX)
            return E_READFAULT;
        c->difs[(unsigned)c->ndif++] = s;
        TRY(page(c, s, P_READ, &p));
        s = rd32(p + 508);
    }
    /* as many entries as its chain has room for */
    for (n = 0; ; n++) {
        TRY(chain_at(c, &c->dir, n, &s));
        if (s == CHAIN_END)
            break;
    }
    if (!n)
        return E_READFAULT;
    c->ndir = n * 4;
    TRY(dent(c, 0, P_READ, &p));
    c->root.start = rd32(p + D_START);
    c->rootsize = rd32(p + D_SIZE);
    if (!c->rootsize)
        c->root.start = CHAIN_END;
    return OK;
}

HR cfb_open(struct cfb FAR *c, struct io FAR *io)
{
    HR h;
    init(c, io);
    h = load(c);
    if (BAD(h))
        cfb_close(c);
    return h;
}

/** @brief The file ends behind the last sector in use. */
static HR trim(struct cfb FAR *c)
{
    u32 n, v, to;
    for (n = c->nfat << 7; n; n--) {
        TRY(fat_get(c, n - 1, &v));
        if (v != NONE || is_old(c, n - 1))
            break;
    }
    to = (n + 1) * SECT;
    if (to != c->iosize) {
        TRY(c->io->resize(c->io, to));
        c->iosize = to;
    }
    return OK;
}

static HR pages_out(struct cfb FAR *c)
{
    for (;;) {                              /* in the file's order: disks like it */
        struct page FAR *p = 0;
        int i;
        for (i = 0; i < PAGES; i++)
            if (c->pg[i] && c->pg[i]->dirty && (!p || c->pg[i]->sec < p->sec))
                p = c->pg[i];
        if (!p)
            return OK;
        TRY(page_out(c, p));
    }
}

HR cfb_flush(struct cfb FAR *c, int hard)
{
    if (c->changed) {
        TRY(pages_out(c));
        TRY(trim(c));
        TRY(header_out(c));
        c->changed = 0;
    }
    return hard ? c->io->flush(c->io) : OK;
}

static void pages_drop(struct cfb FAR *c)
{
    int i;
    for (i = 0; i < PAGES; i++)
        if (c->pg[i]) {
            c->pg[i]->sec = NONE;
            c->pg[i]->dirty = 0;
            c->pg[i]->used = 0;
        }
}

/**
 * @brief From now on changes are made beside the state the file is in.
 *
 * The sectors of that state are noted; the sector table and the DIFAT move at
 * once, as a whole, to free sectors, so that they can be written to without
 * asking. Everything else moves when it is written to (chain_own).
 */
HR cfb_begin(struct cfb FAR *c)
{
    u32 i, k, n, s, v, avail = 0, total, d, need, have;
    u32 FAR *loc;
    u8 FAR *b, FAR *t;
    HR h = OK;
    TRY(cfb_flush(c, 0));
    have = c->nfat << 7;
    for (i = 0; i < have; i++) {
        unsigned w = (unsigned)(i >> 15);
        TRY(fat_get(c, i, &v));
        if (v == NONE) {
            avail++;
            continue;
        }
        if (!c->old[w] && !(c->old[w] = (u8 FAR *)mem_get(4096))) {
            old_drop(c);
            return E_MEMORY;
        }
        c->old[w][(unsigned)(i & 0x7FFF) >> 3] |= 1 << (i & 7);
    }
    /* as long as it is, or longer when there is no room in what it tells of */
    for (total = c->nfat; ; total++, avail += 128) {
        d = total > 109 ? (total - 109 + 126) / 127 : 0;
        need = total + d;
        if (need <= avail)
            break;
    }
    t = (u8 FAR *)mem_get(SECT);
    loc = need < 16000 ? (u32 FAR *)mem_get(need * 4) : 0;
    if (!t || !loc) {
        mem_free(t);
        mem_free(loc);
        old_drop(c);
        return E_MEMORY;
    }
    c->cow = 1;
    for (i = k = 0; k < need; i++)
        if (i >= have || !is_old(c, i))
            loc[(unsigned)k++] = i;
    for (i = k = 0; i < total && !BAD(h); i++) {
        for (n = 0; n < SECT; n += 4)
            wr32(t + (unsigned)n, NONE);
        if (i < c->nfat) {
            h = fat_sect(c, i, &s);
            if (!BAD(h))
                h = page(c, s, P_READ, &b);
            if (BAD(h))
                break;
            for (n = 0; n < SECT; n += 4) {
                v = rd32(b + (unsigned)n);
                if (v != FAT_SECT && v != DIF_SECT)
                    wr32(t + (unsigned)n, v);
            }
        }
        for (; k < need && loc[(unsigned)k] >> 7 == i; k++)
            wr32(t + (unsigned)(loc[(unsigned)k] & 127) * 4, k < total ? FAT_SECT : DIF_SECT);
        h = put(c, POS(loc[(unsigned)i]), t, SECT);
    }
    for (i = 0; i < d && !BAD(h); i++) {
        for (n = 0; n < 127; n++) {
            k = 109 + i * 127 + n;
            wr32(t + (unsigned)n * 4, k < total ? loc[(unsigned)k] : NONE);
        }
        wr32(t + 508, i + 1 < d ? loc[(unsigned)(total + i + 1)] : CHAIN_END);
        h = put(c, POS(loc[(unsigned)(total + i)]), t, SECT);
    }
    if (!BAD(h))
        h = difs_room(c, d);
    if (!BAD(h)) {
        pages_drop(c);
        for (i = 0; i < 109; i++)
            c->fat0[(unsigned)i] = i < total ? loc[(unsigned)i] : NONE;
        for (i = 0; i < d; i++)
            c->difs[(unsigned)i] = loc[(unsigned)(total + i)];
        c->nfat = total;
        c->ndif = d;
        c->dif = d ? loc[(unsigned)total] : CHAIN_END;
        c->hint = 0;
        c->changed = 1;
    }
    mem_free(t);
    mem_free(loc);
    if (BAD(h))
        cfb_abort(c);
    return h;
}

HR cfb_end(struct cfb FAR *c, int hard)
{
    TRY(pages_out(c));
    if (hard)
        TRY(c->io->flush(c->io));
    TRY(header_out(c));
    /* Done: nothing that fails now changes that. The sectors that were kept are free, where nothing has them now */
    pages_drop(c);
    old_drop(c);
    c->hint = 0;
    c->changed = 0;
    if (hard)
        c->io->flush(c->io);
    trim(c);
    return OK;
}

HR cfb_abort(struct cfb FAR *c)
{
    pages_drop(c);
    old_drop(c);
    difs_drop(c);
    TRY(load(c));
    c->changed = 0;
    return trim(c);
}
