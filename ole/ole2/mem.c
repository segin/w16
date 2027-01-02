/**
 * @file mem.c
 * @brief IStream and ILockBytes on global memory, also of two tasks.
 *
 * What they share is a small shared block: how much there is, where it is, how
 * many use it. Each object, in each task, is a pointer to it and a position; to
 * give one to another task means to give it that block's handle.
 */
#include "o2.h"

typedef struct BLOCK {                  /* in a shared global block of its own */
    DWORD size, refs;
    HGLOBAL mem;
    WORD  pad;
    BOOL  owned;                        /* mem goes with the last user */
    BOOL  win32;
} BLOCK;
typedef struct MEM {
    const void FAR *v;
    DWORD refs;
    HGLOBAL h;                          /* the block's */
    DWORD pos;
} MEM;
typedef struct PACKER {                 /* IMarshal; of 0: reads packets only */
    const void FAR *v;
    DWORD refs;
    MEM FAR *of;
    BOOL  bytes;
} PACKER;

static const void FAR *const stream_v[14], FAR *const bytes_v[10], FAR *const packer_v[9];
#define SHARED  (GMEM_MOVEABLE | GMEM_DDESHARE)

/* The blocks are small and never locked for long: a protected-mode selector's
 * memory stays addressable, and a movable block's handle gives it each time. */
/**
 * @brief The address of a shared block. It stays good without a lock, as the
 * blocks are small and a selector goes with its memory when that is moved.
 * @param h the block's handle
 * @return the block, or 0 for a bad handle
 */
static BLOCK FAR *block(HGLOBAL h)
{
    BLOCK FAR *b = (BLOCK FAR *)GlobalLock(h);
    if (b)
        GlobalUnlock(h);
    return b;
}

/**
 * @brief Makes the shared block that stands for a piece of global memory. It
 * has no users yet.
 * @param mem the memory
 * @param size how much of it there is to read
 * @param owned TRUE when the memory is to be freed with the last user
 * @return the block's handle, or 0 when there is no memory
 */
static HGLOBAL block_new(HGLOBAL mem, DWORD size, BOOL owned)
{
    HGLOBAL h = GlobalAlloc(SHARED | GMEM_ZEROINIT, sizeof(BLOCK));
    BLOCK FAR *b;
    if (!h)
        return 0;
    b = block(h);
    b->size = size;
    b->mem = mem;
    b->owned = owned;
    return h;
}

/**
 * @brief Counts a user of a shared block less. With the last one the block
 * goes, and its memory if that is owned.
 * @param h the block's handle
 * @param keep TRUE to leave the memory in any case
 */
static void block_drop(HGLOBAL h, BOOL keep)
{
    BLOCK FAR *b = block(h);
    if (!b || --b->refs)
        return;
    if (b->owned && !keep)
        GlobalFree(b->mem);
    GlobalFree(h);
}

/**
 * @brief Frees the memory of a shared block whose handle USER has: it frees the
 * block itself when the clipboard is emptied.
 * @param h the block's handle
 */
void block_hollow(HGLOBAL h)
{
    BLOCK FAR *b = block(h);
    if (!b)
        return;
    if (b->owned && b->mem)
        GlobalFree(b->mem);
    b->mem = 0;
    b->size = 0;
    b->owned = FALSE;
}

/**
 * @brief Makes an IStream or an ILockBytes of the running task's on a shared
 * block.
 * @param h the block's handle
 * @param bytes TRUE for an ILockBytes, FALSE for an IStream
 * @return the object, with one reference and at position 0, or 0
 */
static MEM FAR *mem_new(HGLOBAL h, BOOL bytes)
{
    MEM FAR *m;
    BLOCK FAR *b = h ? block(h) : (BLOCK FAR *)0;
    if (!b)
        return 0;
    m = (MEM FAR *)task_new(sizeof *m);
    if (!m)
        return 0;
    m->v = bytes ? bytes_v : stream_v;
    m->refs = 1;
    m->h = h;
    b->refs++;
    return m;
}

/**
 * @brief Makes the memory of a shared block longer or shorter.
 * @param b the block
 * @param n the bytes it is to have
 * @return OK, or E_MEMORY: then it is as it was
 */
static HRES resize(BLOCK FAR *b, DWORD n)
{
    HGLOBAL h = GlobalReAlloc(b->mem, n ? n : 1, SHARED);
    if (!h)
        return E_MEMORY;
    b->mem = h;
    b->size = n;
    return OK;
}

/**
 * @brief Copies bytes between a buffer and the memory, either of which can be
 * larger than a segment.
 * @param to where to
 * @param from where from
 * @param n how many
 */
static void move(BYTE FAR *to, const BYTE FAR *from, DWORD n)
{
    while (n) {
        DWORD a = 0x10000L - LOWORD((DWORD)to), b = 0x10000L - LOWORD((DWORD)from), k = a < b ? a : b;
        if (k > 0xFFF0)
            k = 0xFFF0;
        if (k > n)
            k = n;
        hmemcpy(to, from, k);
        to = (BYTE FAR *)MAKELP(HIWORD((DWORD)to) + HIWORD(LOWORD((DWORD)to) + k) * 8, LOWORD(LOWORD((DWORD)to) + k));
        from = (const BYTE FAR *)MAKELP(HIWORD((DWORD)from) + HIWORD(LOWORD((DWORD)from) + k) * 8, LOWORD(LOWORD((DWORD)from) + k));
        n -= k;
    }
}
/**
 * @brief An address in memory that can be larger than a segment.
 * @param p the memory's start
 * @param n how many bytes further
 * @return the address there
 */
static BYTE FAR *at(BYTE FAR *p, DWORD n)
{
    return (BYTE FAR *)MAKELP(HIWORD((DWORD)p) + HIWORD(n) * 8, LOWORD(n));
}

/**
 * @brief Reads from the memory. A position behind the end gives nothing;
 * Microsoft's stream counts on from there, into memory that is not its own.
 * @param m the object
 * @param pos the position
 * @param buf receives the bytes
 * @param n how many are wanted
 * @param got receives how many there were
 * @return OK or E_MEMORY
 */
static HRES get(MEM FAR *m, DWORD pos, void FAR *buf, DWORD n, DWORD FAR *got)
{
    BLOCK FAR *b = block(m->h);
    BYTE FAR *p;
    /* (a position behind the end: nothing. Microsoft's stream counts on from
     * there, into memory that is not its own) */
    if (pos >= b->size)
        n = 0;
    else if (n > b->size - pos)
        n = b->size - pos;
    if (n) {
        p = (BYTE FAR *)GlobalLock(b->mem);
        if (!p)
            return E_MEMORY;
        move((BYTE FAR *)buf, at(p, pos), n);
        GlobalUnlock(b->mem);
    }
    *got = n;
    return OK;
}

/**
 * @brief Writes to the memory, which is made longer when it has to be.
 * @param m the object
 * @param pos the position
 * @param buf the bytes
 * @param n how many
 * @return OK, or E_MEMORY: then nothing is written
 */
static HRES put(MEM FAR *m, DWORD pos, const void FAR *buf, DWORD n)
{
    BLOCK FAR *b = block(m->h);
    BYTE FAR *p;
    if (!n)
        return OK;
    if (pos + n < pos)
        return E_MEMORY;
    if (pos + n > b->size)
        TRY(resize(b, pos + n));
    p = (BYTE FAR *)GlobalLock(b->mem);
    if (!p)
        return E_MEMORY;
    move(at(p, pos), (const BYTE FAR *)buf, n);
    GlobalUnlock(b->mem);
    return OK;
}

/* ---- both ---- */

/**
 * @brief QueryInterface of both: IUnknown, IStream or ILockBytes as the object
 * is one, and IMarshal, which is an object of its own.
 * @param m the object
 * @param iid the interface asked for
 * @param pp receives the interface, counted for the caller, or 0
 * @return OK, E_NOIFACE, E_ARG or E_MEMORY
 */
static HRES METHOD m_query(MEM FAR *m, RGUID iid, void FAR * FAR *pp)
{
    BOOL bytes = m->v == (const void FAR *)bytes_v;
    PACKER FAR *k;
    OUT0(pp);
    if (!ISVALIDIID(iid))
        return E_ARG;
    if (same_guid(iid, &iid_marshal)) {
        k = (PACKER FAR *)task_new(sizeof *k);
        if (!k)
            return E_MEMORY;
        k->v = packer_v;
        k->refs = 1;
        k->of = m;
        k->bytes = bytes;
        m->refs++;
        *pp = k;
        return OK;
    }
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, bytes ? &iid_lockbytes : &iid_stream))
        return E_NOIFACE;
    m->refs++;
    *pp = m;
    return OK;
}
/**
 * @brief AddRef of both.
 * @param m the object
 * @return the new count
 */
static DWORD METHOD m_addref(MEM FAR *m) { return ++m->refs; }
/**
 * @brief Release of both: with the last one the object goes, and its part in
 * the shared block.
 * @param m the object
 * @return the new count
 */
static DWORD METHOD m_release(MEM FAR *m)
{
    DWORD n = --m->refs;
    if (!n) {
        block_drop(m->h, FALSE);
        task_free(m);
    }
    return n;
}

/**
 * @brief Stat of both: the length only. The type is left 0, as Microsoft's
 * does.
 * @param m the object
 * @param st receives a STATSTG
 * @param flags not used, as there is no name
 * @return OK or E_ARG
 */
static HRES METHOD m_stat(MEM FAR *m, STAT FAR *st, DWORD flags)
{
    BYTE FAR *p = (BYTE FAR *)st;
    WORD i;
    (void)flags;
    if (!WPTR(st, sizeof *st))
        return E_ARG;
    for (i = 0; i < sizeof *st; i++)
        p[i] = 0;
    st->size = block(m->h)->size;       /* (and no type, as Microsoft's) */
    return OK;
}
/**
 * @brief IStream's Revert and ILockBytes' Flush. There is nothing to be done.
 * @param m the object, not used
 * @return OK
 */
static HRES METHOD m_ok(MEM FAR *m) { (void)m; return OK; }
/**
 * @brief LockRegion and UnlockRegion of both. An ILockBytes says that it was
 * done, a stream that it cannot be.
 * @param m the object
 * @param a not used
 * @param ah not used
 * @param n not used
 * @param nh not used
 * @param type not used
 * @return OK for an ILockBytes, E_FUNCTION for a stream
 */
static HRES METHOD m_lock(MEM FAR *m, DWORD a, DWORD ah, DWORD n, DWORD nh, DWORD type)
{
    (void)a; (void)ah; (void)n; (void)nh; (void)type;
    return m->v == (const void FAR *)bytes_v ? OK : E_FUNCTION;
}

/**
 * @brief SetSize of both.
 * @param m the object
 * @param lo the bytes there are to be
 * @param hi the high 32 bits, must be 0
 * @return OK, E_FAIL or E_MEMORY
 */
static HRES METHOD m_setsize(MEM FAR *m, DWORD lo, DWORD hi)
{
    return hi ? E_FAIL : resize(block(m->h), lo);
}

/* ---- IStream ---- */

/**
 * @brief IStream's Read.
 * @param m the stream, whose position goes on
 * @param buf receives the bytes, can be larger than a segment
 * @param n how many are wanted
 * @param pgot receives how many there were, may be 0
 * @return OK, also at the end, E_ARG or E_MEMORY
 */
static HRES METHOD s_read(MEM FAR *m, void FAR *buf, DWORD n, DWORD FAR *pgot)
{
    DWORD got = 0;
    HRES h;
    if (pgot) {
        if (!WPTR(pgot, 4))
            return E_ARG;
        *pgot = 0;
    }
    if (n && (!buf || IsBadHugeWritePtr(buf, n)))
        return E_ARG;
    h = get(m, m->pos, buf, n, &got);
    m->pos += got;
    if (pgot)
        *pgot = got;
    return h;
}

/**
 * @brief IStream's Write. The memory is made longer when it has to be.
 * @param m the stream, whose position goes on
 * @param buf the bytes, can be larger than a segment
 * @param n how many
 * @param pgot receives how many were written, may be 0
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD s_write(MEM FAR *m, const void FAR *buf, DWORD n, DWORD FAR *pgot)
{
    if (pgot) {
        if (!WPTR(pgot, 4))
            return E_ARG;
        *pgot = 0;
    }
    if (n && (!buf || IsBadHugeReadPtr(buf, n)))
        return E_ARG;
    TRY(put(m, m->pos, buf, n));
    m->pos += n;
    if (pgot)
        *pgot = n;
    return OK;
}

/**
 * @brief IStream's Seek. The position can be behind the end.
 * @param m the stream
 * @param lo how far to go, negative for back
 * @param hi the high 32 bits, not looked at
 * @param from 0 from the start, 1 from where it is, 2 from the end
 * @param out receives the new position, 64 bits, may be 0
 * @return OK, E_ARG, or E_FAIL for a place before the start or another from
 */
static HRES METHOD s_seek(MEM FAR *m, DWORD lo, DWORD hi, DWORD from, DWORD FAR *out)
{
    long to;
    (void)hi;
    if (out) {
        if (!WPTR(out, 8))
            return E_ARG;
        out[0] = out[1] = 0;
    }
    if (from > 2)
        return E_FAIL;
    to = (long)lo + (long)(from == 0 ? 0 : from == 1 ? m->pos : block(m->h)->size);
    if (to < 0)
        return E_FAIL;
    m->pos = (DWORD)to;
    if (out)
        out[0] = m->pos;
    return OK;
}

/**
 * @brief IStream's CopyTo, which these streams do not have.
 * @param m not used
 * @param to not used
 * @param n not used
 * @param nh not used
 * @param pr not used
 * @param pw not used
 * @return E_NOTIMPL
 */
static HRES METHOD s_copy(MEM FAR *m, STM FAR *to, DWORD n, DWORD nh, DWORD FAR *pr, DWORD FAR *pw)
{
    (void)m; (void)to; (void)n; (void)nh; (void)pr; (void)pw;
    return E_NOTIMPL;
}
/**
 * @brief IStream's Commit. There is nothing to be done.
 * @param m the stream, not used
 * @param flags not used
 * @return OK
 */
static HRES METHOD s_commit(MEM FAR *m, DWORD flags) { (void)m; (void)flags; return OK; }

/**
 * @brief IStream's Clone: another stream on the same memory, with a position of
 * its own.
 * @param m the stream
 * @param pp receives the new one, or 0
 * @return OK, E_MEMORY, or an error for a bad pp
 */
static HRES METHOD s_clone(MEM FAR *m, void FAR * FAR *pp)
{
    MEM FAR *n;
    OUT0(pp);
    n = mem_new(m->h, FALSE);
    if (!n)
        return E_MEMORY;
    n->pos = m->pos;
    *pp = n;
    return OK;
}

/* ---- ILockBytes ---- */

/**
 * @brief ILockBytes' ReadAt.
 * @param m the ILockBytes
 * @param pos the position
 * @param hi its high 32 bits; there is nothing when they are not 0
 * @param buf receives the bytes, can be larger than a segment
 * @param n how many are wanted
 * @param pgot receives how many there were, may be 0
 * @return OK, also at the end, E_ARG or E_MEMORY
 */
static HRES METHOD b_read(MEM FAR *m, DWORD pos, DWORD hi, void FAR *buf, DWORD n, DWORD FAR *pgot)
{
    DWORD got = 0;
    HRES h;
    if (pgot) {
        if (!WPTR(pgot, 4))
            return E_ARG;
        *pgot = 0;
    }
    if (n && (!buf || IsBadHugeWritePtr(buf, n)))
        return E_ARG;
    h = get(m, hi ? 0xFFFFFFFFL : pos, buf, n, &got);
    if (pgot)
        *pgot = got;
    return h;
}

/**
 * @brief ILockBytes' WriteAt. The memory is made longer when it has to be.
 * @param m the ILockBytes
 * @param pos the position
 * @param hi its high 32 bits, must be 0
 * @param buf the bytes, can be larger than a segment
 * @param n how many
 * @param pgot receives how many were written, may be 0
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD b_write(MEM FAR *m, DWORD pos, DWORD hi, const void FAR *buf, DWORD n, DWORD FAR *pgot)
{
    if (pgot) {
        if (!WPTR(pgot, 4))
            return E_ARG;
        *pgot = 0;
    }
    if (hi || (n && (!buf || IsBadHugeReadPtr(buf, n))))
        return E_ARG;
    TRY(put(m, pos, buf, n));
    if (pgot)
        *pgot = n;
    return OK;
}

#define F(f) ((const void FAR *)(f))
static const void FAR *const stream_v[14] = {
    F(m_query), F(m_addref), F(m_release), F(s_read), F(s_write), F(s_seek), F(m_setsize), F(s_copy), F(s_commit), F(m_ok),
    F(m_lock), F(m_lock), F(m_stat), F(s_clone)
};
static const void FAR *const bytes_v[10] = {
    F(m_query), F(m_addref), F(m_release), F(b_read), F(b_write), F(m_ok), F(m_setsize), F(m_lock), F(m_lock), F(m_stat)
};

/* ---- IMarshal: a packet is the block's handle ---- */

/**
 * @brief IMarshal's QueryInterface. One that belongs to a stream or an
 * ILockBytes gives out that one's interfaces as well.
 * @param k the IMarshal
 * @param iid the interface asked for
 * @param pp receives the interface, counted for the caller, or 0
 * @return OK, E_NOIFACE, E_ARG or E_MEMORY
 */
static HRES METHOD k_query(PACKER FAR *k, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!ISVALIDIID(iid))
        return E_ARG;
    if (k->of && !same_guid(iid, &iid_marshal))
        return m_query(k->of, iid, pp);
    if (!same_guid(iid, &iid_marshal) && !same_guid(iid, &iid_unknown))
        return E_NOIFACE;
    k->refs++;
    *pp = k;
    return OK;
}
/**
 * @brief IMarshal's AddRef.
 * @param k the IMarshal
 * @return the new count
 */
static DWORD METHOD k_addref(PACKER FAR *k) { return ++k->refs; }
/**
 * @brief IMarshal's Release: with the last one it goes, and its reference to
 * the stream or ILockBytes.
 * @param k the IMarshal
 * @return the new count
 */
static DWORD METHOD k_release(PACKER FAR *k)
{
    DWORD n = --k->refs;
    if (!n) {
        if (k->of)
            m_release(k->of);
        task_free(k);
    }
    return n;
}
/**
 * @brief IMarshal's GetUnmarshalClass: the class that reads the packet, which
 * is this library's, too.
 * @param k the IMarshal
 * @param iid not used
 * @param pv not used
 * @param ctx where the packet goes: 0, this computer
 * @param pctx not used
 * @param flags not used
 * @param out receives the class
 * @return OK, E_ARG, or E_FAIL for another ctx
 */
static HRES METHOD k_class(PACKER FAR *k, RGUID iid, void FAR *pv, DWORD ctx, void FAR *pctx, DWORD flags, GUID FAR *out)
{
    (void)iid; (void)pv; (void)pctx; (void)flags;
    if (!WPTR(out, 16))
        return E_ARG;
    if (ctx)
        return E_FAIL;
    *out = iid_unknown;
    out->d1 = k->bytes ? 0x302 : 0x301;
    return OK;
}
/**
 * @brief IMarshal's GetMarshalSizeMax: the packet is a handle, 2 bytes.
 * @param k not used
 * @param iid not used
 * @param pv not used
 * @param ctx not used
 * @param pctx not used
 * @param flags not used
 * @param out receives 2
 * @return OK or E_ARG
 */
static HRES METHOD k_size(PACKER FAR *k, RGUID iid, void FAR *pv, DWORD ctx, void FAR *pctx, DWORD flags, DWORD FAR *out)
{
    (void)k; (void)iid; (void)pv; (void)ctx; (void)pctx; (void)flags;
    if (!WPTR(out, 4))
        return E_ARG;
    *out = 2;
    return OK;
}
/**
 * @brief IMarshal's MarshalInterface: writes the shared block's handle into a
 * stream. The packet counts as a user of the block.
 * @param k the IMarshal
 * @param to the stream
 * @param iid not used
 * @param pv not used
 * @param ctx where the packet goes: 0, this computer
 * @param pctx not used
 * @param flags not used
 * @return OK, E_FAIL for another ctx or an IMarshal that only reads packets, or
 *         the stream's error
 */
static HRES METHOD k_marshal(PACKER FAR *k, STM FAR *to, RGUID iid, void FAR *pv, DWORD ctx, void FAR *pctx, DWORD flags)
{
    (void)iid; (void)pv; (void)pctx; (void)flags;
    if (!k->of || ctx)
        return E_FAIL;
    TRY(stm_write(to, &k->of->h, 2));
    block(k->of->h)->refs++;            /* the packet's */
    return OK;
}
/**
 * @brief IMarshal's UnmarshalInterface: makes an object of the running task's
 * on the memory the packet stands for.
 * @param k the IMarshal
 * @param from the stream the packet is in
 * @param iid the interface wanted
 * @param pp receives the interface, counted for the caller, or 0
 * @return OK, E_NOIFACE, E_MEMORY, or the stream's error
 */
static HRES METHOD k_unmarshal(PACKER FAR *k, STM FAR *from, RGUID iid, void FAR * FAR *pp)
{
    HGLOBAL h;
    MEM FAR *m;
    HRES r;
    OUT0(pp);
    TRY(stm_read(from, &h, 2));
    m = mem_new(h, k->bytes);
    if (!m)
        return E_MEMORY;
    r = m_query(m, iid, pp);
    m_release(m);
    return r;
}
/**
 * @brief IMarshal's ReleaseMarshalData: the packet is no user of the block any
 * more.
 * @param k the IMarshal, not used
 * @param from the stream, positioned at the packet
 * @return OK or the stream's error
 */
static HRES METHOD k_drop(PACKER FAR *k, STM FAR *from)
{
    HGLOBAL h;
    (void)k;
    TRY(stm_read(from, &h, 2));
    block_drop(h, FALSE);
    return OK;
}
/**
 * @brief IMarshal's DisconnectObject. There is nothing to be done, as no
 * connections are kept.
 * @param k not used
 * @param r not used
 * @return OK
 */
static HRES METHOD k_disconnect(PACKER FAR *k, DWORD r) { (void)k; (void)r; return OK; }
static const void FAR *const packer_v[9] = {
    F(k_query), F(k_addref), F(k_release), F(k_class), F(k_size), F(k_marshal), F(k_unmarshal), F(k_drop), F(k_disconnect)
};

/**
 * @brief Makes an IMarshal that belongs to no object and only reads packets.
 * @param bytes TRUE for packets of an ILockBytes, FALSE for those of a stream
 * @param iid the interface wanted
 * @param pp receives it, counted for the caller, or 0
 * @return OK, E_NOIFACE, E_ARG or E_MEMORY
 */
HRES reader_new(BOOL bytes, RGUID iid, void FAR * FAR *pp)
{
    PACKER FAR *k;
    HRES h;
    *pp = 0;
    k = (PACKER FAR *)task_new(sizeof *k);
    if (!k)
        return E_MEMORY;
    k->v = packer_v;
    k->refs = 1;
    k->bytes = bytes;
    h = k_query(k, iid, pp);
    k_release(k);
    return h;
}

/* ---- the functions ---- */

/**
 * @brief Makes an IStream or an ILockBytes on global memory.
 * @param mem the memory, or 0 for new memory, empty at first
 * @param owned TRUE when it is to be freed with the last user
 * @param pp receives the object, or 0
 * @param bytes TRUE for an ILockBytes, FALSE for an IStream
 * @return OK, E_ARG for a bad handle, or E_MEMORY
 */
static HRES on_memory(HGLOBAL mem, BOOL owned, void FAR * FAR *pp, BOOL bytes)
{
    DWORD size = 0;
    HGLOBAL h;
    BOOL made = !mem;
    OUT0(pp);
    if (made)
        mem = GlobalAlloc(SHARED, 0);
    else {
        size = GlobalSize(mem);
        if (size) {
            if (!GlobalLock(mem))
                return E_ARG;
            GlobalUnlock(mem);
        }
    }
    h = mem ? block_new(mem, size, owned) : 0;
    if (h && (*pp = mem_new(h, bytes)) != 0)
        return OK;
    if (h)
        GlobalFree(h);
    if (made && mem)
        GlobalFree(mem);
    return E_MEMORY;
}

/**
 * @brief OLE2.84, CreateStreamOnHGlobal: makes an IStream on global memory.
 * @param mem the memory, or 0 for new memory, empty at first
 * @param owned TRUE when it is to be freed with the last user
 * @param pp receives the stream, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATESTREAMONHGLOBAL(HGLOBAL mem, BOOL owned, void FAR * FAR *pp) { return on_memory(mem, owned, pp, FALSE); }
/**
 * @brief OLE2.54, CreateILockBytesOnHGlobal: makes an ILockBytes on global
 * memory.
 * @param mem the memory, or 0 for new memory, empty at first
 * @param owned TRUE when it is to be freed with the last user
 * @param pp receives the ILockBytes, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATEILOCKBYTESONHGLOBAL(HGLOBAL mem, BOOL owned, void FAR * FAR *pp) { return on_memory(mem, owned, pp, TRUE); }

/**
 * @brief OLE2.85, GetHGlobalFromStream: the memory a stream of
 * CreateStreamOnHGlobal's is on.
 * @param m the stream
 * @param out receives the memory's handle, which stays the stream's; left as it
 *         was after an error
 * @return OK, or E_ARG when it is another kind of stream
 */
HRES API GETHGLOBALFROMSTREAM(MEM FAR *m, HGLOBAL FAR *out)
{
    if (!VALID(m) || !WPTR(out, 2) || m->v != (const void FAR *)stream_v)
        return E_ARG;
    *out = block(m->h)->mem;
    return OK;
}
/**
 * @brief OLE2.55, GetHGlobalFromILockBytes: the memory an ILockBytes of
 * CreateILockBytesOnHGlobal's is on.
 * @param m the ILockBytes
 * @param out receives the memory's handle, which stays the ILockBytes', or 0
 * @return OK, or E_ARG when it is another kind of ILockBytes
 */
HRES API GETHGLOBALFROMILOCKBYTES(MEM FAR *m, HGLOBAL FAR *out)
{
    if (!VALID(m) || !WPTR(out, 2))
        return E_ARG;
    *out = 0;
    if (m->v != (const void FAR *)bytes_v)
        return E_ARG;
    *out = block(m->h)->mem;
    return OK;
}

/**
 * @brief OLE2.101, CreateMemStm: makes a stream on new memory, which others can
 * have a part in by the handle of its shared block.
 * @param n the bytes of memory
 * @param ph receives the block's handle, for which the caller counts as a user
 *         until ReleaseMemStm; may be 0
 * @return the stream, or 0 when there is no memory
 */
void FAR *API CREATEMEMSTM(DWORD n, HGLOBAL FAR *ph)
{
    HGLOBAL mem = GlobalAlloc(SHARED, n), h;
    MEM FAR *m;
    if (ph)
        *ph = 0;
    h = mem ? block_new(mem, n, TRUE) : 0;
    m = h ? mem_new(h, FALSE) : (MEM FAR *)0;
    if (!m) {
        if (h)
            GlobalFree(h);
        if (mem)
            GlobalFree(mem);
        return 0;
    }
    if (ph) {
        block(h)->refs++;
        *ph = h;
    }
    return m;
}
/**
 * @brief OLE2.166, CloneMemStm: makes another stream on the memory of a shared
 * block.
 * @param h the block's handle, from CreateMemStm
 * @return the stream, or 0
 */
void FAR *API CLONEMEMSTM(HGLOBAL h) { return mem_new(h, FALSE); }
/**
 * @brief OLE2.96, makes an ILockBytes on the memory of a shared block.
 * @param h the block's handle, from CreateMemStm
 * @return the ILockBytes, or 0
 */
void FAR *API CREATEMEMBYTES(HGLOBAL h) { return mem_new(h, TRUE); }
/**
 * @brief OLE2.165, ReleaseMemStm: gives up the caller's part in a shared block.
 * @param ph the block's handle, which becomes 0
 * @param keep TRUE to leave the memory there even when this was the last user
 */
void API RELEASEMEMSTM(HGLOBAL FAR *ph, BOOL keep)
{
    if (*ph)
        block_drop(*ph, keep);
    *ph = 0;
}
/**
 * @brief OLE2.73, makes the IMarshal that reads the packets of streams on
 * memory.
 * @return the IMarshal, counted for the caller, or 0 when there is no memory
 */
void FAR *API CMEMSTMUNMARSHAL(void)
{
    void FAR *p;
    return BAD(reader_new(FALSE, &iid_marshal, &p)) ? (void FAR *)0 : p;
}
