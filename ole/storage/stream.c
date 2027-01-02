/**
 * @file stream.c
 * @brief IStream.
 */
#include "stg.h"

#define ME      struct node FAR *n = (struct node FAR *)p
#define ALIVE   do { if (!LIVE(n)) return E_HANDLE; if (n->dead) return E_REVERTED; } while (0)
#define TRY(x)  do { HR h_ = (x); if (BAD(h_)) return h_; } while (0)

/**
 * @brief Looks up a stream's length.
 * @param n the stream
 * @param size receives the length
 * @return OK or an error
 */
static HR size_of(struct node FAR *n, u32 FAR *size)
{
    struct info i;
    TRY(n->s->op->get(n->s, n->e, &i));
    *size = i.size;
    return OK;
}

/**
 * @brief How much of a piece of memory can be done at a time: what is in one
 * segment, 31 KB at most.
 * @param p the memory
 * @param n its bytes
 * @return the bytes that can be done
 */
static u32 piece(const void FAR *p, u32 n)
{
    u32 most = 0x10000uL - LOWORD((DWORD)p);
    if (most > 0x7C00)
        most = 0x7C00;
    return n < most ? n : most;
}

/**
 * @brief IStream's QueryInterface.
 * @param p the stream
 * @param iid the interface asked for
 * @param pp receives the interface
 * @return as node_query
 */
static HR  METHOD m_query(STM FAR *p, RGUID iid, void FAR * FAR *pp) { return node_query((struct node FAR *)p, iid, pp); }
/**
 * @brief IStream's AddRef.
 * @param p the stream
 * @return the new count
 */
static u32 METHOD m_addref(STM FAR *p) { return node_addref((struct node FAR *)p); }
/**
 * @brief IStream's Release.
 * @param p the stream
 * @return the new count
 */
static u32 METHOD m_release(STM FAR *p) { return node_release((struct node FAR *)p); }

/**
 * @brief IStream's Read.
 * @param p the stream, whose position goes on
 * @param buf receives the data, can be larger than a segment
 * @param count how many bytes are wanted
 * @param pgot receives how many there were, may be 0
 * @return OK, also at the end, E_ACCESS when it is open to write only, or
 *         another error
 */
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

/**
 * @brief IStream's Write. The stream is made longer when it has to be.
 * @param p the stream, whose position goes on
 * @param buf the data, can be larger than a segment
 * @param count how many bytes
 * @param pgot receives how many were written, may be 0
 * @return OK, E_ACCESS when it is open to read only, E_FULL, or another error
 */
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

/**
 * @brief IStream's Seek. The position can be behind the end.
 * @param p the stream
 * @param lo how far to go, the low 32 bits
 * @param hi the high 32 bits
 * @param from 0 from the start, 1 from where it is, 2 from the end
 * @param out receives the new position, 64 bits, may be 0
 * @return OK, or E_FUNCTION for a place before the start or another from
 */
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

/**
 * @brief IStream's SetSize. What is new is zeros; the position stays.
 * @param p the stream
 * @param lo the length it is to have
 * @param hi the high 32 bits, must be 0
 * @return OK, E_ACCESS when it is open to read only, E_FULL, or another error
 */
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

/**
 * @brief Copies data within a stream. The two places may lie over each other.
 * @param n the stream
 * @param from the place to copy from
 * @param to the place to copy to
 * @param count how many bytes, all there
 * @param b a buffer of COPY bytes
 * @return OK or an error
 */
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

/**
 * @brief IStream's CopyTo: copies from the position on into another stream, at
 * its position.
 * @param p the stream, whose position goes on
 * @param to the other stream, can be the same or anybody's
 * @param count how many bytes
 * @param hi the high 32 bits; not 0 for all there are
 * @param pr receives how many were read, 64 bits, may be 0
 * @param pw receives how many were written, 64 bits, may be 0
 * @return OK, E_ACCESS, E_FULL, or another error
 */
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

/**
 * @brief IStream's Commit. Streams have no transactions; when the file has none
 * either, what is not in it yet is written.
 * @param p the stream
 * @param flags STGC_; 4 not to have the disk's buffers written
 * @return OK, E_FLAG, or another error
 */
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

/**
 * @brief IStream's Revert. There is nothing to be done, as streams have no
 * transactions.
 * @param p the stream
 * @return OK, E_REVERTED or E_HANDLE
 */
static HR METHOD m_revert(STM FAR *p)
{
    ME;
    ALIVE;
    return OK;
}

/**
 * @brief IStream's LockRegion and UnlockRegion, which compound files do not
 * have.
 * @param p the stream
 * @param a not used
 * @param ah not used
 * @param b not used
 * @param bh not used
 * @param type not used
 * @return E_FUNCTION, E_REVERTED or E_HANDLE
 */
static HR METHOD m_lock(STM FAR *p, u32 a, u32 ah, u32 b, u32 bh, u32 type)
{
    ME;
    (void)a; (void)ah; (void)b; (void)bh; (void)type;
    ALIVE;
    return E_FUNCTION;
}

/**
 * @brief IStream's Stat.
 * @param p the stream
 * @param st receives its length, mode and name
 * @param flags 1 to leave out the name, else the caller frees it
 * @return OK, E_MEMORY, or another error
 */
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

/**
 * @brief IStream's Clone: another object for the same stream, with a position
 * of its own.
 * @param p the stream
 * @param pp receives the new one, or 0
 * @return OK, E_MEMORY, or another error
 */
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
