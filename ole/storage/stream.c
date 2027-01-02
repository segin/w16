/**
 * @file stream.c
 * @brief IStream.
 */
#include "stg.h"

#define ME      struct node FAR *n = (struct node FAR *)p
#define ALIVE   do { if (!LIVE(n)) return E_HANDLE; if (n->dead) return E_REVERTED; } while (0)
#define TRY(x)  do { HR h_ = (x); if (BAD(h_)) return h_; } while (0)

static HR size_of(struct node FAR *n, u32 FAR *size)
{
    struct info i;
    TRY(n->s->op->get(n->s, n->e, &i));
    *size = i.size;
    return OK;
}

/** @brief As much of n bytes at p as is in one segment. */
static u32 piece(const void FAR *p, u32 n)
{
    u32 most = 0x10000uL - LOWORD((DWORD)p);
    if (most > 0x7C00)
        most = 0x7C00;
    return n < most ? n : most;
}

static HR  METHOD m_query(STM FAR *p, RGUID iid, void FAR * FAR *pp) { return node_query((struct node FAR *)p, iid, pp); }
static u32 METHOD m_addref(STM FAR *p) { return node_addref((struct node FAR *)p); }
static u32 METHOD m_release(STM FAR *p) { return node_release((struct node FAR *)p); }

static HR METHOD m_read(STM FAR *p, void FAR *buf, u32 count, u32 FAR *pgot)
{
    ME;
    u8 FAR *b = (u8 FAR *)buf;
    u32 got, k;
    if (pgot) {
        if (!WPTR(pgot, 4))
            return E_POINTER;
        *pgot = 0;
    }
    if (count && (!buf || IsBadHugeWritePtr(buf, count)))
        return E_POINTER;
    ALIVE;
    if (!n->rd)
        return E_ACCESS;
    while (count) {
        k = piece(b, count);
        TRY(n->s->op->read(n->s, n->e, n->pos, b, k, &got));
        n->pos += got;
        if (pgot)
            *pgot += got;
        if (got < k)
            break;
        b = far_add((void FAR *)b, k);
        count -= k;
    }
    return OK;
}

static HR METHOD m_write(STM FAR *p, const void FAR *buf, u32 count, u32 FAR *pgot)
{
    ME;
    const u8 FAR *b = (const u8 FAR *)buf;
    u32 k;
    if (pgot) {
        if (!WPTR(pgot, 4))
            return E_POINTER;
        *pgot = 0;
    }
    if (!buf || (count && IsBadHugeReadPtr(buf, count)))
        return E_POINTER;
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    if (count)
        node_touch(n->up);
    while (count) {
        k = piece(b, count);
        TRY(n->s->op->write(n->s, n->e, n->pos, b, k));
        n->pos += k;
        if (pgot)
            *pgot += k;
        b = far_add((void FAR *)b, k);
        count -= k;
    }
    return OK;
}

static HR METHOD m_seek(STM FAR *p, u32 lo, u32 hi, u32 from, u32 FAR *out)
{
    ME;
    u32 base, to;
    if (out) {
        if (!WPTR(out, 8))
            return E_POINTER;
        out[0] = out[1] = 0;
    }
    if (from > 2)
        return E_FUNCTION;
    ALIVE;
    if (from == 0)
        to = hi ? 0xFFFFFFFFuL : lo;        /* (also for negative ones, as Microsoft's) */
    else {
        base = n->pos;
        if (from == 2)
            TRY(size_of(n, &base));
        if (hi & 0x80000000uL) {            /* back */
            u32 back = 0 - lo;
            if (hi != 0xFFFFFFFFuL || back > base || !back)
                return E_FUNCTION;
            to = base - back;
        } else
            to = hi || base + lo < base ? 0xFFFFFFFFuL : base + lo;
    }
    n->pos = to;
    if (out)
        out[0] = to;
    return OK;
}

static HR METHOD m_setsize(STM FAR *p, u32 lo, u32 hi)
{
    ME;
    if (hi)
        return E_FUNCTION;
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    node_touch(n->up);
    return n->s->op->resize(n->s, n->e, lo);
}

#define COPY 8192

/** @brief A copy within the same stream, whose ranges may lie over each other. */
static HR copy_within(struct node FAR *n, u32 from, u32 to, u32 count, void FAR *b)
{
    u32 done = 0, k, got, at;
    while (done < count) {
        k = count - done < COPY ? count - done : COPY;
        at = to > from ? count - done - k : done;       /* from the end, or the start */
        TRY(n->s->op->read(n->s, n->e, from + at, b, k, &got));
        if (got != k)
            return E_READFAULT;
        TRY(n->s->op->write(n->s, n->e, to + at, b, k));
        done += k;
    }
    return OK;
}

static HR METHOD m_copy(STM FAR *p, STM FAR *to, u32 count, u32 hi, u32 FAR *pr, u32 FAR *pw)
{
    ME;
    struct node FAR *d = (struct node FAR *)to;
    u32 size, k, got, rd = 0, wr = 0;
    void FAR *b;
    HR h = OK;
    if ((pr && !WPTR(pr, 8)) || (pw && !WPTR(pw, 8)))
        return E_POINTER;
    if (pr) pr[0] = pr[1] = 0;
    if (pw) pw[0] = pw[1] = 0;
    if (!RPTR(to, 4) || !RPTR(to->v, sizeof *to->v))
        return E_POINTER;
    ALIVE;
    if (!n->rd)
        return E_ACCESS;
    TRY(size_of(n, &size));
    size = n->pos < size ? size - n->pos : 0;
    if (hi || count > size)
        count = size;
    if (!count)
        return OK;
    b = mem_get(COPY);
    if (!b)
        return E_MEMORY;
    if (to->v == &stm_v && LIVE(d) && !d->dead && d->s == n->s && d->e == n->e) {
        u32 a = n->pos, z = d->pos;
        h = !d->wr ? E_ACCESS : z + count < z ? E_FULL : copy_within(n, a, z, count, b);
        if (!BAD(h)) {
            rd = wr = count;
            n->pos = a + count;
            d->pos = d == n ? a + count : z + count;
            node_touch(n->up);
        }
    } else
        while (rd < count) {
            k = count - rd < COPY ? count - rd : COPY;
            h = n->s->op->read(n->s, n->e, n->pos, b, k, &got);
            if (!BAD(h) && !got)
                h = E_READFAULT;
            if (BAD(h))
                break;
            n->pos += got;
            rd += got;
            k = 0;
            h = to->v->Write(to, b, got, &k);
            wr += k;
            if (!BAD(h) && k != got)
                h = E_FULL;
            if (BAD(h))
                break;
        }
    mem_free(b);
    if (pr) pr[0] = rd;
    if (pw) pw[0] = wr;
    return h;
}

/** @brief Streams are direct: in a file that is so too, what it has goes there. */
static HR METHOD m_commit(STM FAR *p, u32 flags)
{
    ME;
    if (flags & ~7uL)
        return E_FLAG;
    ALIVE;
    if (n->wr && n->s == &n->r->c->s && !(n->r->mode & M_TRANSACTED))
        return cfb_flush(n->r->c, !(flags & 4));
    return OK;
}

static HR METHOD m_revert(STM FAR *p)
{
    ME;
    ALIVE;
    return OK;
}

static HR METHOD m_lock(STM FAR *p, u32 a, u32 ah, u32 b, u32 bh, u32 type)
{
    ME;
    (void)a; (void)ah; (void)b; (void)bh; (void)type;
    ALIVE;
    return E_FUNCTION;
}

static HR METHOD m_stat(STM FAR *p, STAT FAR *st, u32 flags)
{
    ME;
    struct info i;
    if (!WPTR(st, sizeof *st))
        return E_POINTER;
    fzero(st, sizeof *st);
    if (flags > 1)
        return E_FLAG;
    ALIVE;
    TRY(n->s->op->get(n->s, n->e, &i));
    st->type = 2;
    st->size = i.size;
    st->mode = n->mode;
    if (!flags) {
        st->name = task_string(i.name);
        if (!st->name)
            return E_MEMORY;
    }
    return OK;
}

static HR METHOD m_clone(STM FAR *p, STM FAR * FAR *pp)
{
    ME;
    struct node FAR *k;
    OUT0(pp);
    ALIVE;
    k = node_new(n->up, n->r, K_STREAM, n->mode);
    if (!k)
        return E_MEMORY;
    k->s = n->s;
    k->e = n->e;
    k->outer = n->outer;
    k->pos = n->pos;
    *pp = (STM FAR *)k;
    return OK;
}

const struct STMV stm_v = {
    m_query, m_addref, m_release, m_read, m_write, m_seek, m_setsize, m_copy, m_commit, m_revert, m_lock, m_lock, m_stat, m_clone
};
