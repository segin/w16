/**
 * @file storage.c
 * @brief IStorage, IRootStorage, IEnumSTATSTG.
 */
#include "stg.h"

#define ME(p)   struct node FAR *n = (struct node FAR *)(p)
/* the object is one, and its storage has not been reverted or closed */
#define ALIVE   do { if (!LIVE(n)) return E_HANDLE; if (n->dead) return E_REVERTED; } while (0)
#define TRY(x)  do { HR h_ = (x); if (BAD(h_)) return h_; } while (0)

/**
 * @brief Looks whether a name is one an element can have: 31 characters at
 * most, and none of \ / : !
 * @param s the name
 * @return OK or E_NAME
 */
static HR name_check(const char FAR *s)
{
    int len;
    if (!s || IsBadStringPtr(s, NAMELEN + 1))
        return E_NAME;
    len = lstrlen(s);
    if (len >= NAMELEN)
        return E_NAME;
    for (; *s; s = AnsiNext(s))
        if (*s == '\\' || *s == '/' || *s == ':' || *s == '!')
            return E_NAME;
    return OK;
}

/**
 * @brief Looks whether a mode is one an element can be opened in: exclusively
 * only, and streams without transactions.
 * @param mode the mode, STGM_
 * @param stream 1 for a stream, 0 for a storage
 * @return OK, E_FLAG, or E_FUNCTION
 */
static HR sub_mode(u32 mode, int stream)
{
    TRY(mode_check(mode));
    if ((mode & M_SHARE) != M_EXCLUSIVE || (mode & (M_PRIORITY | M_DELETE)) ||
        (stream && (mode & (M_TRANSACTED | M_CONVERT))))
        return E_FUNCTION;
    return OK;
}

/**
 * @brief Makes the objects through which an element is open useless, as it is
 * to be replaced or deleted: who has them finds them reverted.
 * @param n the storage the element is in
 * @param e the element
 */
static void close_kids(struct node FAR *n, eid e)
{
    struct node FAR *k, FAR * FAR *p;
    for (p = &n->kids; (k = *p) != 0; )
        if (k->kind != K_ENUM && k->outer == e) {
            *p = k->next;
            node_kill(k);
            if (k->t) {
                trans_close(k->t);
                mem_free(k->t);
                k->t = 0;
            }
            k->dead = 1;
            k->next = k->up = 0;
            k->r = 0;
        } else
            p = &k->next;
}

/**
 * @brief Is an element open?
 * @param n the storage it is in
 * @param e the element
 * @return 1 when it is, else 0
 */
static int is_open(struct node FAR *n, eid e)
{
    struct node FAR *k;
    for (k = n->kids; k; k = k->next)
        if (k->kind != K_ENUM && k->outer == e)
            return 1;
    return 0;
}

/**
 * @brief Makes an object for an element.
 * @param n the storage it is in
 * @param e the element
 * @param kind K_STORAGE or K_STREAM
 * @param mode how it is opened, STGM_
 * @param pp receives the object, with one reference
 * @return OK, E_MEMORY, or another error
 */
static HR give(struct node FAR *n, eid e, int kind, u32 mode, void FAR * FAR *pp)
{
    struct node FAR *k = node_new(n, n->r, kind, mode);
    HR h = OK;
    if (!k)
        return E_MEMORY;
    k->s = n->s;
    k->e = k->outer = e;
    if (kind == K_STORAGE && (mode & M_TRANSACTED))
        h = node_trans(k);
    if (BAD(h)) {
        k->wr = 0;
        node_release(k);
        return h;
    }
    *pp = k;
    return OK;
}

/**
 * @brief Makes a storage out of a stream: what the stream had is in the storage
 * then, as CONTENTS.
 * @param s the tree
 * @param dir the storage the stream is in
 * @param name its name, which the new storage gets
 * @param was the stream
 * @param e receives the new storage
 * @return OK or an error
 */
static HR to_storage(struct store FAR *s, eid dir, const char FAR *name, eid was, eid FAR *e)
{
    static const char temp[] = "!new", contents[] = "CONTENTS";
    void FAR *b = mem_get(4096);
    u32 at, got;
    eid c;
    HR h = b ? s->op->create(s, dir, temp, T_STORAGE, e) : E_MEMORY;
    if (!BAD(h))
        h = s->op->create(s, *e, contents, T_STREAM, &c);
    for (at = 0; !BAD(h); at += got) {
        h = s->op->read(s, was, at, b, 4096, &got);
        if (BAD(h) || !got)
            break;
        h = s->op->write(s, c, at, b, got);
    }
    mem_free(b);
    if (!BAD(h))
        h = s->op->remove(s, dir, was);
    if (!BAD(h))
        h = s->op->rename(s, dir, *e, name);
    return h;
}

/**
 * @brief Makes an element and opens it, for CreateStream and CreateStorage.
 * @param n the storage it is to be in
 * @param name its name
 * @param mode STGM_; STGM_CREATE to replace one that is there, STGM_CONVERT to
 *         put it into the new storage
 * @param kind K_STORAGE or K_STREAM
 * @param pp receives the object
 * @return OK, S_CONVERTED, E_EXISTS or E_ACCESS when it is there and neither
 *         flag is given, or another error
 */
static HR create(struct node FAR *n, const char FAR *name, u32 mode, int kind, void FAR * FAR *pp)
{
    struct store FAR *s;
    eid e;
    int type = kind == K_STREAM ? T_STREAM : T_STORAGE, converted = 0;
    HR h;
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    s = n->s;
    h = s->op->create(s, n->e, name, type, &e);
    if (h == E_EXISTS) {
        TRY(s->op->find(s, n->e, name, &e));
        if (!(mode & (M_CREATE | M_CONVERT)))
            return is_open(n, e) ? E_ACCESS : E_EXISTS;
    }
    if (h == E_EXISTS) {
        struct info i;
        TRY(s->op->get(s, e, &i));
        if ((mode & M_CONVERT) && i.type != T_STREAM)
            return E_EXISTS;
        close_kids(n, e);
        if (mode & M_CONVERT) {
            eid was = e;
            h = to_storage(s, n->e, name, was, &e);
            converted = 1;
        } else {
            TRY(s->op->remove(s, n->e, e));
            h = s->op->create(s, n->e, name, type, &e);
        }
    }
    TRY(h);
    node_touch(n);
    TRY(give(n, e, kind, mode, pp));
    return converted ? S_CONVERTED : OK;
}

/**
 * @brief Opens an element, for OpenStream and OpenStorage.
 * @param n the storage it is in
 * @param name its name
 * @param mode STGM_
 * @param kind K_STORAGE or K_STREAM
 * @param pp receives the object
 * @return OK, E_NOTFOUND when there is none of this kind, E_ACCESS when it is
 *         open already or the storage's mode does not allow it, or another
 *         error
 */
static HR open(struct node FAR *n, const char FAR *name, u32 mode, int kind, void FAR * FAR *pp)
{
    struct info i;
    eid e;
    ALIVE;
    TRY(n->s->op->find(n->s, n->e, name, &e));
    if (is_open(n, e))
        return E_ACCESS;
    TRY(n->s->op->get(n->s, e, &i));
    if ((i.type == T_STREAM) != (kind == K_STREAM))
        return E_NOTFOUND;
    if ((mode & M_ACCESS) && !(n->mode & M_ACCESS))
        return n->t ? E_ACCESS : E_FLAG;
    if ((mode & M_ACCESS) != M_WRITE && !n->rd)
        return E_ACCESS;
    return give(n, e, kind, mode, pp);
}

/**
 * @brief IStorage's QueryInterface.
 * @param p the storage
 * @param iid the interface asked for
 * @param pp receives the interface
 * @return as node_query
 */
static HR  METHOD s_query(STG FAR *p, RGUID iid, void FAR * FAR *pp) { return node_query((struct node FAR *)p, iid, pp); }
/**
 * @brief IStorage's AddRef.
 * @param p the storage
 * @return the new count
 */
static u32 METHOD s_addref(STG FAR *p) { return node_addref((struct node FAR *)p); }
/**
 * @brief IStorage's Release.
 * @param p the storage
 * @return the new count
 */
static u32 METHOD s_release(STG FAR *p) { return node_release((struct node FAR *)p); }

/**
 * @brief IStorage's CreateStream.
 * @param p the storage
 * @param name the new stream's name
 * @param mode STGM_
 * @param r1 0
 * @param r2 0
 * @param pp receives the stream, or 0
 * @return as create, or an error of the arguments
 */
static HR METHOD s_create_stream(STG FAR *p, const char FAR *name, u32 mode, u32 r1, u32 r2, STM FAR * FAR *pp)
{
    OUT0(pp);
    TRY(name_check(name));
    if (r1 || r2)
        return E_PARAM;
    TRY(sub_mode(mode, 1));
    return create((struct node FAR *)p, name, mode, K_STREAM, (void FAR * FAR *)pp);
}

/**
 * @brief IStorage's OpenStream.
 * @param p the storage
 * @param name the stream's name
 * @param r1 0
 * @param mode STGM_
 * @param r2 0
 * @param pp receives the stream, or 0
 * @return as open, or an error of the arguments
 */
static HR METHOD s_open_stream(STG FAR *p, const char FAR *name, void FAR *r1, u32 mode, u32 r2, STM FAR * FAR *pp)
{
    OUT0(pp);
    TRY(name_check(name));
    if (r1 || r2)
        return E_PARAM;
    TRY(sub_mode(mode, 1));
    if (mode & M_CREATE)
        return E_FLAG;
    return open((struct node FAR *)p, name, mode, K_STREAM, (void FAR * FAR *)pp);
}

/**
 * @brief IStorage's CreateStorage.
 * @param p the storage
 * @param name the new storage's name
 * @param mode STGM_
 * @param r1 0
 * @param r2 0
 * @param pp receives the new storage, or 0
 * @return as create, or an error of the arguments
 */
static HR METHOD s_create_storage(STG FAR *p, const char FAR *name, u32 mode, u32 r1, u32 r2, STG FAR * FAR *pp)
{
    OUT0(pp);
    TRY(name_check(name));
    if (r1 || r2)
        return E_PARAM;
    TRY(sub_mode(mode, 0));
    return create((struct node FAR *)p, name, mode, K_STORAGE, (void FAR * FAR *)pp);
}

/**
 * @brief IStorage's OpenStorage.
 * @param p the storage
 * @param name the name of the storage in it
 * @param pri must be 0: priority is for files only
 * @param mode STGM_
 * @param snb must be 0, too
 * @param r 0
 * @param pp receives the storage, or 0
 * @return as open, or an error of the arguments
 */
static HR METHOD s_open_storage(STG FAR *p, const char FAR *name, STG FAR *pri, u32 mode, SNBP snb, u32 r, STG FAR * FAR *pp)
{
    OUT0(pp);
    TRY(name_check(name));
    if (r)
        return E_PARAM;
    TRY(sub_mode(mode, 0));
    if (pri || snb)
        return E_FUNCTION;
    if (mode & (M_CREATE | M_CONVERT))
        return E_FLAG;
    return open((struct node FAR *)p, name, mode, K_STORAGE, (void FAR * FAR *)pp);
}

/* ---- copies, into storages of anybody's ---- */

/**
 * @brief Copies all of a stream's data into another one, which can be
 * anybody's.
 * @param s the tree the stream is in
 * @param e the stream
 * @param to the other one, written to at its position
 * @param b a buffer of 4,096 bytes
 * @return OK, E_FULL, or another error
 */
static HR copy_stream(struct store FAR *s, eid e, STM FAR *to, void FAR *b)
{
    u32 at, got, done;
    for (at = 0; ; at += got) {
        TRY(s->op->read(s, e, at, b, 4096, &got));
        if (!got)
            return OK;
        TRY(to->v->Write(to, b, got, &done));
        if (done != got)
            return E_FULL;
    }
}

/**
 * @brief Is a name in a list of names?
 * @param snb the list, with a 0 at the end, or 0 for none
 * @param name the name
 * @return 1 when it is, else 0
 */
static int listed(SNBP snb, const char FAR *name)
{
    if (snb)
        for (; *snb; snb++)
            if (!name_cmp(*snb, name))
                return 1;
    return 0;
}

#define NO_STREAMS  1
#define NO_STORAGES 2

/**
 * @brief Copies what is in a storage into another one, which can be anybody's.
 * Streams of the same name are replaced; storages get the new elements beside
 * what they have.
 * @param s the tree the storage is in
 * @param dir the storage
 * @param snb the names of elements that are left out, or 0; for this storage
 *         only, not for those in it
 * @param no what else is left out: NO_STREAMS, NO_STORAGES
 * @param to the other storage
 * @param b a buffer of 4,096 bytes
 * @return OK or an error
 */
static HR copy_all(struct store FAR *s, eid dir, SNBP snb, int no, STG FAR *to, void FAR *b)
{
    struct info FAR *i = (struct info FAR *)mem_get(sizeof *i);
    const u32 mode = M_READWRITE | M_EXCLUSIVE;
    eid e;
    int first = 1;
    HR h;
    if (!i)
        return E_MEMORY;
    for (;;) {
        h = s->op->after(s, dir, first ? (const char FAR *)0 : i->name, &e);
        if (h == E_NOTFOUND) {
            h = OK;
            break;
        }
        first = 0;
        if (!BAD(h))
            h = s->op->get(s, e, i);
        if (BAD(h))
            break;
        if (listed(snb, i->name))
            continue;
        if (i->type == T_STREAM) {
            STM FAR *m;
            if (no & NO_STREAMS)
                continue;
            h = to->v->CreateStream(to, i->name, mode | M_CREATE, 0, 0, &m);
            if (!BAD(h)) {
                h = copy_stream(s, e, m, b);
                m->v->Release(m);
            }
        } else {
            STG FAR *g;
            if (no & NO_STORAGES)
                continue;
            h = to->v->CreateStorage(to, i->name, mode, 0, 0, &g);
            if (h == E_EXISTS)
                h = to->v->OpenStorage(to, i->name, 0, mode, 0, 0, &g);
            if (!BAD(h)) {
                h = copy_all(s, e, 0, no, g, b);
                if (!BAD(h))
                    h = g->v->SetClass(g, (RGUID)i->clsid);
                if (!BAD(h))
                    h = g->v->SetStateBits(g, i->bits, 0xFFFFFFFFuL);
                g->v->Release(g);
            }
        }
        if (BAD(h))
            break;
    }
    mem_free(i);
    return h;
}

/**
 * @brief IStorage's CopyTo: copies what is in the storage, its class and its
 * state bits.
 * @param p the storage
 * @param count how many identifiers there are in no
 * @param no interfaces whose elements are left out: IStream, IStorage
 * @param snb the names of elements that are left out, or 0
 * @param to the storage to copy to
 * @return OK, E_ACCESS, or another error
 */
static HR METHOD s_copy(STG FAR *p, u32 count, RGUID no, SNBP snb, STG FAR *to)
{
    ME(p);
    struct info FAR *i;
    void FAR *b;
    int skip = 0;
    HR h;
    if (!RPTR(to, 4) || !RPTR(to->v, sizeof *to->v))
        return E_POINTER;
    if (count && !RPTR(no, count * 16))
        return E_POINTER;
    ALIVE;
    if (!n->rd)
        return E_ACCESS;
    while (count--) {
        if (same_guid(no, &iid_stream)) skip |= NO_STREAMS;
        if (same_guid(no, &iid_storage)) skip |= NO_STORAGES;
        no++;
    }
    b = mem_get(4096 + sizeof *i);
    if (!b)
        return E_MEMORY;
    i = (struct info FAR *)((u8 FAR *)b + 4096);
    h = copy_all(n->s, n->e, snb, skip, to, b);
    if (!BAD(h))
        h = n->s->op->get(n->s, n->e, i);
    if (!BAD(h))
        h = to->v->SetClass(to, (RGUID)i->clsid);
    if (!BAD(h))
        h = to->v->SetStateBits(to, i->bits, 0xFFFFFFFFuL);
    mem_free(b);
    return h;
}

/**
 * @brief IStorage's MoveElementTo: copies an element into another storage, and
 * deletes it here if it is to be moved.
 * @param p the storage
 * @param name the element's name
 * @param to the other storage
 * @param newname its name there
 * @param flags 0 to move it, 1 to copy it
 * @return OK, E_NOTFOUND, E_ACCESS when it is open, or another error
 */
static HR METHOD s_move(STG FAR *p, const char FAR *name, STG FAR *to, const char FAR *newname, u32 flags)
{
    ME(p);
    struct store FAR *s;
    struct info i;
    void FAR *b;
    struct node FAR *k;
    const u32 mode = M_READWRITE | M_EXCLUSIVE;
    eid e;
    HR h;
    TRY(name_check(name));
    TRY(name_check(newname));
    if (!RPTR(to, 4) || !RPTR(to->v, sizeof *to->v))
        return E_POINTER;
    if (flags > 1)
        return E_FLAG;
    ALIVE;
    if (!n->rd || (!flags && !n->wr))
        return E_ACCESS;
    s = n->s;
    TRY(s->op->find(s, n->e, name, &e));
    if (is_open(n, e))
        return E_ACCESS;
    TRY(s->op->get(s, e, &i));
    b = mem_get(4096);
    if (!b)
        return E_MEMORY;
    /* open meanwhile: not to be replaced by its own copy */
    k = node_new(n, n->r, K_STREAM, 0);
    if (k)
        k->outer = e;
    if (i.type == T_STREAM) {
        STM FAR *m;
        h = to->v->CreateStream(to, newname, mode, 0, 0, &m);
        if (!BAD(h)) {
            h = copy_stream(s, e, m, b);
            m->v->Release(m);
            if (BAD(h))
                to->v->DestroyElement(to, newname);
        }
    } else {
        STG FAR *g;
        h = to->v->CreateStorage(to, newname, mode, 0, 0, &g);
        if (!BAD(h)) {
            h = copy_all(s, e, 0, 0, g, b);
            if (!BAD(h))
                h = g->v->SetClass(g, (RGUID)i.clsid);
            if (!BAD(h))
                h = g->v->SetStateBits(g, i.bits, 0xFFFFFFFFuL);
            g->v->Release(g);
            if (BAD(h))
                to->v->DestroyElement(to, newname);
            else
                to->v->SetElementTimes(to, newname, 0, 0, i.mtime);
        }
    }
    mem_free(b);
    if (k)
        node_release(k);
    if (!BAD(h) && !flags) {
        h = s->op->remove(s, n->e, e);
        node_touch(n);
    }
    return h;
}

/* ---- commit, revert ---- */

/**
 * @brief IStorage's Commit: writes the changes of a transacted storage into the
 * storage it was opened from, or a root's into the file. For a direct root,
 * what is not in the file yet is written.
 * @param p the storage
 * @param flags STGC_ (root_commit)
 * @return OK, E_ACCESS when it is open to read only, E_NOTCURRENT, or another
 *         error
 */
static HR METHOD s_commit(STG FAR *p, u32 flags)
{
    ME(p);
    struct info i;
    HR h = OK;
    if (flags & ~7uL)
        return E_FLAG;
    ALIVE;
    if (n->touched && n->wr) {
        time_now(i.mtime);
        TRY(n->s->op->set(n->s, n->e, &i, I_MTIME));
    }
    if (n->t) {
        if (!n->t->changed && n->up)
            return OK;
        if (!(n->mode & M_ACCESS))
            return E_ACCESS;
        if (n->up) {
            h = trans_commit(n->t);
            trans_settle(n->t, !BAD(h));
            node_touch(n->up);
        } else
            h = root_commit(n->r, flags);
    } else if (n->up)
        node_touch(n->touched ? n->up : (struct node FAR *)0);
    else
        h = n->wr ? cfb_flush(n->r->c, !(flags & 4)) : E_ACCESS;
    if (!BAD(h))
        n->touched = 0;
    return h;
}

/**
 * @brief IStorage's Revert: gives up the changes since the last commit. What
 * was opened from a transacted storage is useless afterwards.
 * @param p the storage
 * @return OK, E_REVERTED or E_HANDLE
 */
static HR METHOD s_revert(STG FAR *p)
{
    ME(p);
    ALIVE;
    if (n->t) {
        node_kill(n);
        trans_revert(n->t);
        n->touched = 0;
    }
    return OK;
}

/* ---- elements ---- */

/**
 * @brief IStorage's DestroyElement: deletes an element, with all that is in it.
 * Who has it open finds it reverted.
 * @param p the storage
 * @param name the element's name
 * @return OK, E_NOTFOUND, E_ACCESS, or another error
 */
static HR METHOD s_destroy(STG FAR *p, const char FAR *name)
{
    ME(p);
    eid e;
    TRY(name_check(name));
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    TRY(n->s->op->find(n->s, n->e, name, &e));
    close_kids(n, e);
    node_touch(n);
    return n->s->op->remove(n->s, n->e, e);
}

/**
 * @brief IStorage's RenameElement.
 * @param p the storage
 * @param name the element's name
 * @param newname the name it is to have
 * @return OK, E_NOTFOUND, E_EXISTS, E_ACCESS when it is open, or another error
 */
static HR METHOD s_rename(STG FAR *p, const char FAR *name, const char FAR *newname)
{
    ME(p);
    eid e;
    TRY(name_check(name));
    TRY(name_check(newname));
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    TRY(n->s->op->find(n->s, n->e, name, &e));
    if (is_open(n, e))
        return E_ACCESS;
    node_touch(n);
    return n->s->op->rename(n->s, n->e, e, newname);
}

/**
 * @brief IStorage's SetElementTimes: the times of a storage in this one.
 * Streams have none.
 * @param p the storage
 * @param name the element's name
 * @param ct the time it was made, or 0 to leave it
 * @param at the time of the last access, which is not kept
 * @param mt the time of the last change, or 0 to leave it
 * @return OK, E_NOTFOUND, also for a stream, E_ACCESS when it is open, or
 *         another error
 */
static HR METHOD s_times(STG FAR *p, const char FAR *name, const u32 FAR *ct, const u32 FAR *at, const u32 FAR *mt)
{
    ME(p);
    struct info i;
    eid e;
    int what = 0;
    (void)at;
    TRY(name_check(name));
    if ((ct && !RPTR(ct, 8)) || (mt && !RPTR(mt, 8)))
        return E_POINTER;
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    TRY(n->s->op->find(n->s, n->e, name, &e));
    TRY(n->s->op->get(n->s, e, &i));
    if (i.type == T_STREAM)
        return E_NOTFOUND;
    if (is_open(n, e))
        return E_ACCESS;
    if (ct) { i.ctime[0] = ct[0]; i.ctime[1] = ct[1]; what |= I_CTIME; }
    if (mt) { i.mtime[0] = mt[0]; i.mtime[1] = mt[1]; what |= I_MTIME; }
    return what ? n->s->op->set(n->s, e, &i, what) : OK;
}

/**
 * @brief IStorage's SetClass: the class the storage's data belongs to.
 * @param p the storage
 * @param id the class
 * @return OK, E_ACCESS, or another error
 */
static HR METHOD s_class(STG FAR *p, RGUID id)
{
    ME(p);
    struct info i;
    if (!RPTR(id, 16))
        return E_POINTER;
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    fcopy(i.clsid, id, 16);
    node_touch(n);
    return n->s->op->set(n->s, n->e, &i, I_CLSID);
}

/**
 * @brief IStorage's SetStateBits.
 * @param p the storage
 * @param bits the new values
 * @param mask which bits are to be changed
 * @return OK, E_ACCESS, or another error
 */
static HR METHOD s_bits(STG FAR *p, u32 bits, u32 mask)
{
    ME(p);
    struct info i;
    ALIVE;
    if (!n->wr)
        return E_ACCESS;
    TRY(n->s->op->get(n->s, n->e, &i));
    i.bits = (i.bits & ~mask) | (bits & mask);
    node_touch(n);
    return n->s->op->set(n->s, n->e, &i, I_BITS);
}

/**
 * @brief Fills in an element's STATSTG.
 * @param i what is known of the element
 * @param flags 1 to leave out the name, else it is in the running task's memory
 *         and the caller's to free
 * @param st receives it
 * @return OK or E_MEMORY
 */
static HR stat_of(const struct info FAR *i, u32 flags, STAT FAR *st)
{
    fzero(st, sizeof *st);
    st->type = i->type == T_STREAM ? 2 : 1;
    st->size = i->size;
    fcopy(st->mtime, i->mtime, 8);
    fcopy(st->ctime, i->ctime, 8);
    fcopy(st->atime, i->mtime, 8);
    fcopy(&st->clsid, i->clsid, 16);
    st->bits = i->bits;
    if (!(flags & 1)) {
        st->name = task_string(i->name);
        if (!st->name)
            return E_MEMORY;
    }
    return OK;
}

/**
 * @brief IStorage's Stat. A root has the file's name.
 * @param p the storage
 * @param st receives what is known of it
 * @param flags 1 to leave out the name, else the caller frees it
 * @return OK, E_MEMORY, or another error
 */
static HR METHOD s_stat(STG FAR *p, STAT FAR *st, u32 flags)
{
    ME(p);
    struct info i;
    if (!WPTR(st, sizeof *st))
        return E_POINTER;
    fzero(st, sizeof *st);
    if (flags > 1)
        return E_FLAG;
    ALIVE;
    TRY(n->s->op->get(n->s, n->e, &i));
    TRY(stat_of(&i, n->up ? flags : 1, st));
    if (!n->up && !flags && n->r->f->path[0]) {     /* the file's name */
        st->name = task_string(n->r->f->path);
        if (!st->name)
            return E_MEMORY;
    }
    st->mode = n->mode;
    return OK;
}

/* ---- IEnumSTATSTG: it knows the last name it gave, no more ---- */

/**
 * @brief IStorage's EnumElements: an enumerator for the elements in the
 * storage.
 * @param p the storage
 * @param r1 0
 * @param r2 0
 * @param r3 0
 * @param pp receives the enumerator, or 0
 * @return OK, E_ACCESS when the storage is open to write only, or another error
 */
static HR METHOD s_enum(STG FAR *p, u32 r1, void FAR *r2, u32 r3, void FAR * FAR *pp)
{
    ME(p);
    struct node FAR *k;
    OUT0(pp);
    if (r1 || r2 || r3)
        return E_PARAM;
    ALIVE;
    if (!n->rd)
        return E_ACCESS;
    k = node_new(n, n->r, K_ENUM, 0);
    if (!k)
        return E_MEMORY;
    k->s = n->s;
    k->e = n->e;
    *pp = k;
    return OK;
}

/**
 * @brief IEnumSTATSTG's QueryInterface.
 * @param n the enumerator
 * @param iid the interface asked for
 * @param pp receives the interface
 * @return as node_query
 */
static HR  METHOD e_query(struct node FAR *n, RGUID iid, void FAR * FAR *pp) { return node_query(n, iid, pp); }
/**
 * @brief IEnumSTATSTG's AddRef.
 * @param n the enumerator
 * @return the new count
 */
static u32 METHOD e_addref(struct node FAR *n) { return node_addref(n); }
/**
 * @brief IEnumSTATSTG's Release.
 * @param n the enumerator
 * @return the new count
 */
static u32 METHOD e_release(struct node FAR *n) { return node_release(n); }

/**
 * @brief Goes on to the next element. The enumerator knows only the last name
 * it gave, so elements may come and go meanwhile.
 * @param n the enumerator
 * @param i receives what is known of the element
 * @return OK, E_NOTFOUND behind the last one, or another error
 */
static HR step(struct node FAR *n, struct info FAR *i)
{
    eid e;
    TRY(n->s->op->after(n->s, n->e, n->pos ? n->last : (const char FAR *)0, &e));
    TRY(n->s->op->get(n->s, e, i));
    lstrcpy(n->last, i->name);
    n->pos = 1;
    return OK;
}

/**
 * @brief IEnumSTATSTG's Next.
 * @param n the enumerator
 * @param count how many elements are wanted
 * @param st receives them; the caller frees the names
 * @param got receives how many there were; may be 0 when count is 1
 * @return OK, S_FALSE_ when there were fewer, or an error
 */
static HR METHOD e_next(struct node FAR *n, u32 count, STAT FAR *st, u32 FAR *got)
{
    struct info i;
    u32 k;
    HR h = OK;
    if (got) {
        if (!WPTR(got, 4))
            return E_POINTER;
        *got = 0;
    } else if (count != 1)
        return E_PARAM;
    if (count > 900 || !WPTR(st, count * sizeof *st))
        return E_POINTER;
    fzero(st, (unsigned)(count * sizeof *st));
    ALIVE;
    for (k = 0; k < count; k++) {
        h = step(n, &i);
        if (!BAD(h))
            h = stat_of(&i, 0, st + (unsigned)k);
        if (BAD(h))
            break;
    }
    if (got)
        *got = k;
    return h == E_NOTFOUND ? S_FALSE_ : h;
}

/**
 * @brief IEnumSTATSTG's Skip.
 * @param n the enumerator
 * @param count how many elements to leave out
 * @return OK, S_FALSE_ when there were fewer, or an error
 */
static HR METHOD e_skip(struct node FAR *n, u32 count)
{
    struct info i;
    HR h = OK;
    ALIVE;
    while (count-- && !BAD(h))
        h = step(n, &i);
    return h == E_NOTFOUND ? S_FALSE_ : h;
}

/**
 * @brief IEnumSTATSTG's Reset: begins again with the first element.
 * @param n the enumerator
 * @return OK, E_REVERTED or E_HANDLE
 */
static HR METHOD e_reset(struct node FAR *n)
{
    ALIVE;
    n->pos = 0;
    return OK;
}

/**
 * @brief IEnumSTATSTG's Clone: another enumerator that is at the same place.
 * @param n the enumerator
 * @param pp receives the new one, or 0
 * @return OK, E_MEMORY, or another error
 */
static HR METHOD e_clone(struct node FAR *n, void FAR * FAR *pp)
{
    struct node FAR *k;
    OUT0(pp);
    ALIVE;
    k = node_new(n->up, n->r, K_ENUM, 0);
    if (!k)
        return E_MEMORY;
    k->s = n->s;
    k->e = n->e;
    k->pos = n->pos;
    fcopy(k->last, n->last, NAMELEN);
    *pp = k;
    return OK;
}

/* ---- IRootStorage ---- */

/**
 * @brief IRootStorage's QueryInterface.
 * @param p the IRootStorage
 * @param iid the interface asked for
 * @param pp receives the interface
 * @return as node_query
 */
static HR  METHOD r_query(u8 FAR *p, RGUID iid, void FAR * FAR *pp) { return node_query((struct node FAR *)(p - OFFVROOT), iid, pp); }
/**
 * @brief IRootStorage's AddRef.
 * @param p the IRootStorage
 * @return the new count
 */
static u32 METHOD r_addref(u8 FAR *p) { return node_addref((struct node FAR *)(p - OFFVROOT)); }
/**
 * @brief IRootStorage's Release.
 * @param p the IRootStorage
 * @return the new count
 */
static u32 METHOD r_release(u8 FAR *p) { return node_release((struct node FAR *)(p - OFFVROOT)); }

/**
 * @brief IRootStorage's SwitchToFile: the storage goes on in a copy of its
 * file, which is made new. The old file is left as it is.
 * @param p the IRootStorage
 * @param name the new file's name; what is in such a file already is lost
 * @return OK, E_NOTFILE when the storage is not a file's root, E_NAME, or
 *         another error
 */
static HR METHOD r_switch(u8 FAR *p, const char FAR *name)
{
    struct node FAR *n = (struct node FAR *)(p - OFFVROOT);
    struct root FAR *r;
    struct file FAR *f;
    HR h;
    if (!name || IsBadStringPtr(name, 260))
        return E_NAME;
    ALIVE;
    r = n->r;
    if (n->up || r->f->kind != F_PATH)
        return E_NOTFILE;
    if (!n->t && n->wr)
        TRY(cfb_flush(r->c, 0));
    h = file_open(name, M_READWRITE | M_EXCLUSIVE, 1, &f);
    if (BAD(h) && h != E_EXISTS)
        return h;
    h = file_access(f, r->mode & ~M_PRIORITY);
    if (!BAD(h))
        h = f->io.resize(&f->io, 0);
    if (!BAD(h))
        h = file_copy(r->f, f);
    if (BAD(h)) {
        file_close(f);
        return h;
    }
    if (r->c->io == &r->f->io)
        r->c->io = &f->io;
    f->temp = r->f->temp;
    file_close(r->f);
    r->f = f;
    return OK;
}

const struct STGV stg_v = {
    s_query, s_addref, s_release, s_create_stream, s_open_stream, s_create_storage, s_open_storage, s_copy, s_move,
    s_commit, s_revert, s_enum, s_destroy, s_rename, s_times, s_class, s_bits, s_stat
};
#define F(f) ((const void FAR *)(f))
const void FAR *const root_v[] = { F(r_query), F(r_addref), F(r_release), F(r_switch) };
const void FAR *const enum_v[] = { F(e_query), F(e_addref), F(e_release), F(e_next), F(e_skip), F(e_reset), F(e_clone) };
