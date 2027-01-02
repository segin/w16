/**
 * @file trans.c
 * @brief A tree with changes of its own over another one, which gets them, all
 *        at once, when they are committed: a transacted storage.
 *
 * What is open or changed has an entry in memory; a stream that is written to
 * is copied into a scratch file first, as a whole. What is under it can be a
 * file (cfb.c) or a tree like this one.
 */
#include "cfb.h"

#define TRY(x)  do { HR h_ = (x); if (BAD(h_)) return h_; } while (0)
#define COPYBUF 4096

struct ent {
    struct ent FAR *next, FAR *kids, FAR *up;   /* kids: in the order of their names */
    eid under, newunder;
    u8  has;            /* it is in the tree below (under) */
    u8  gone;           /* there, but not here any more */
    u8  renamed;
    u8  loaded;         /* its kids are here */
    u8  own;            /* its data are in the scratch file */
    u8  what;           /* of its info, what is not what it is below */
    struct chain data;
    struct info i;
};
#define ENT(e)  ((struct ent FAR *)(e))

/**
 * @brief Gives up the copy of a stream's data in the scratch file, if it has
 * one.
 * @param t the transaction
 * @param e the stream's entry
 * @return OK or the scratch file's error
 */
static HR data_drop(struct trans FAR *t, struct ent FAR *e)
{
    HR h = OK;
    if (e->own && e->i.size)
        h = cfb_length(t->scratch, &e->data, e->i.size, 0, 0);
    e->own = 0;
    return h;
}

/**
 * @brief Frees the entries of everything in a storage, and their data in the
 * scratch file. It finds its way back through the entries' next, instead of
 * calling itself, as programs' stacks are small.
 * @param t the transaction
 * @param e the storage's entry, which stays
 */
static void kids_drop(struct trans FAR *t, struct ent FAR *e)
{
    struct ent FAR *k, FAR *x;
    for (x = e; ; ) {                       /* (without recursion) */
        k = x->kids;
        if (k) {
            x->kids = k->next;
            k->next = x;                    /* the way back */
            x = k;
            continue;
        }
        if (x == e)
            break;
        k = x;
        x = x->next;
        data_drop(t, k);
        mem_free(k);
    }
    e->loaded = 0;
}

/**
 * @brief Puts an entry into its storage's list, at the place its name gives it.
 * @param dir the storage's entry
 * @param k the entry
 */
static void link_in(struct ent FAR *dir, struct ent FAR *k)
{
    struct ent FAR * FAR *p;
    for (p = &dir->kids; *p && name_cmp((*p)->i.name, k->i.name) < 0; p = &(*p)->next) ;
    k->next = *p;
    k->up = dir;
    *p = k;
}
/**
 * @brief Takes an entry out of its storage's list. It is not freed.
 * @param k the entry
 */
static void link_out(struct ent FAR *k)
{
    struct ent FAR * FAR *p;
    for (p = &k->up->kids; *p && *p != k; p = &(*p)->next) ;
    if (*p)
        *p = k->next;
}

/**
 * @brief Makes entries for everything in a storage of the tree below, if that
 * has not been done yet.
 * @param t the transaction
 * @param d the storage's entry
 * @return OK, E_MEMORY, or the error of the tree below: then there are none
 */
static HR load(struct trans FAR *t, struct ent FAR *d)
{
    struct store FAR *u = t->under;
    struct ent FAR *k, FAR * FAR *end = &d->kids;
    const char FAR *last = 0;
    eid e;
    HR h;
    if (d->loaded || !d->has) {
        d->loaded = 1;
        return OK;
    }
    for (;;) {
        h = u->op->after(u, d->under, last, &e);
        if (h == E_NOTFOUND)
            break;
        if (!BAD(h)) {
            k = (struct ent FAR *)mem_get(sizeof *k);
            h = k ? u->op->get(u, e, &k->i) : E_MEMORY;
            if (BAD(h))
                mem_free(k);
        }
        if (BAD(h)) {
            kids_drop(t, d);
            return h;
        }
        k->under = e;
        k->has = 1;
        k->up = d;
        *end = k;
        end = &k->next;
        last = k->i.name;
    }
    d->loaded = 1;
    return OK;
}

/**
 * @brief Looks for a name among a storage's entries. Those that are deleted
 * here do not count.
 * @param d the storage's entry, which is loaded
 * @param name the name
 * @return the entry, or 0
 */
static struct ent FAR *kid(struct ent FAR *d, const char FAR *name)
{
    struct ent FAR *k;
    for (k = d->kids; k; k = k->next)
        if (!k->gone && !name_cmp(k->i.name, name))
            return k;
    return 0;
}

/**
 * @brief The store's find: looks for an element by its name.
 * @param s the transaction
 * @param dir the storage it is in
 * @param name the name
 * @param e receives the element, or 0
 * @return OK, E_NOTFOUND, or another error
 */
static HR t_find(struct store FAR *s, eid dir, const char FAR *name, eid FAR *e)
{
    struct ent FAR *k;
    TRY(load((struct trans FAR *)s, ENT(dir)));
    k = kid(ENT(dir), name);
    *e = (eid)k;
    return k ? OK : E_NOTFOUND;
}

/**
 * @brief The store's after: the next element in the order of names.
 * @param s the transaction
 * @param dir the storage
 * @param name the name the element is to come after, or 0 for the first of all
 * @param e receives the element, or 0
 * @return OK, E_NOTFOUND behind the last one, or another error
 */
static HR t_after(struct store FAR *s, eid dir, const char FAR *name, eid FAR *e)
{
    struct ent FAR *k;
    TRY(load((struct trans FAR *)s, ENT(dir)));
    for (k = ENT(dir)->kids; k; k = k->next)
        if (!k->gone && (!name || name_cmp(name, k->i.name) < 0))
            break;
    *e = (eid)k;
    return k ? OK : E_NOTFOUND;
}

/**
 * @brief Writes an entry's name.
 * @param e the entry
 * @param name the name; what is beyond 31 characters is left out
 */
static void name_set(struct ent FAR *e, const char FAR *name)
{
    int i;
    for (i = 0; i < NAMELEN - 1 && name[i]; i++)
        e->i.name[i] = name[i];
    e->i.name[i] = 0;
}

/**
 * @brief The store's create: makes an empty element, here only. A storage gets
 * the time it is now.
 * @param s the transaction
 * @param dir the storage it is to be in
 * @param name its name
 * @param type T_STORAGE or T_STREAM
 * @param e receives the element
 * @return OK, E_EXISTS, E_MEMORY, or another error
 */
static HR t_create(struct store FAR *s, eid dir, const char FAR *name, int type, eid FAR *e)
{
    struct trans FAR *t = (struct trans FAR *)s;
    struct ent FAR *k;
    TRY(load(t, ENT(dir)));
    if (kid(ENT(dir), name))
        return E_EXISTS;
    k = (struct ent FAR *)mem_get(sizeof *k);
    if (!k)
        return E_MEMORY;
    k->i.type = (u8)type;
    name_set(k, name);
    if (type == T_STREAM) {
        k->own = 1;
        k->data.start = CHAIN_END;
        k->data.sec = NONE;
    } else {
        time_now(k->i.ctime);
        k->i.mtime[0] = k->i.ctime[0];
        k->i.mtime[1] = k->i.ctime[1];
        k->loaded = 1;
    }
    link_in(ENT(dir), k);
    t->changed = 1;
    *e = (eid)k;
    return OK;
}

/**
 * @brief The store's remove: deletes an element with all that is in it, here
 * only. One that is in the tree below is marked as gone until the commit.
 * @param s the transaction
 * @param dir the storage it is in, not used
 * @param e the element
 * @return OK or an error
 */
static HR t_remove(struct store FAR *s, eid dir, eid e)
{
    struct trans FAR *t = (struct trans FAR *)s;
    struct ent FAR *k = ENT(e);
    (void)dir;
    kids_drop(t, k);
    TRY(data_drop(t, k));
    t->changed = 1;
    if (k->has)
        k->gone = 1;
    else {
        link_out(k);
        mem_free(k);
    }
    return OK;
}

/**
 * @brief The store's rename, here only.
 * @param s the transaction
 * @param dir the storage it is in
 * @param e the element
 * @param name its new name
 * @return OK, E_EXISTS when another element has the name, or another error
 */
static HR t_rename(struct store FAR *s, eid dir, eid e, const char FAR *name)
{
    struct ent FAR *k;
    TRY(load((struct trans FAR *)s, ENT(dir)));
    k = kid(ENT(dir), name);
    if (k && k != ENT(e))
        return E_EXISTS;
    k = ENT(e);
    link_out(k);
    name_set(k, name);
    k->renamed = 1;
    link_in(ENT(dir), k);
    ((struct trans FAR *)s)->changed = 1;
    return OK;
}

/**
 * @brief The store's get: what is known of an element.
 * @param s the transaction, not used
 * @param e the element
 * @param i receives it
 * @return OK
 */
static HR t_get(struct store FAR *s, eid e, struct info FAR *i)
{
    (void)s;
    fcopy(i, &ENT(e)->i, sizeof *i);
    return OK;
}

/**
 * @brief The store's set: changes what is known of an element, here only.
 * @param s the transaction
 * @param e the element
 * @param i the new values
 * @param what which of them: I_CLSID, I_BITS, I_CTIME, I_MTIME
 * @return OK
 */
static HR t_set(struct store FAR *s, eid e, const struct info FAR *i, int what)
{
    struct ent FAR *k = ENT(e);
    if (what & I_CLSID)
        fcopy(k->i.clsid, i->clsid, 16);
    if (what & I_BITS)
        k->i.bits = i->bits;
    if (what & I_CTIME)
        fcopy(k->i.ctime, i->ctime, 8);
    if (what & I_MTIME)
        fcopy(k->i.mtime, i->mtime, 8);
    k->what |= (u8)what;
    ((struct trans FAR *)s)->changed = 1;
    return OK;
}

/**
 * @brief The store's read: a stream's data, from the scratch file if it has
 * been changed, else from the tree below.
 * @param s the transaction
 * @param e the stream
 * @param at the place in it
 * @param buf receives the data
 * @param n how many bytes are wanted
 * @param got receives how many there were
 * @return OK, also at the end, or an error
 */
static HR t_read(struct store FAR *s, eid e, u32 at, void FAR *buf, u32 n, u32 FAR *got)
{
    struct trans FAR *t = (struct trans FAR *)s;
    struct ent FAR *k = ENT(e);
    if (!k->own)
        return t->under->op->read(t->under, k->under, at, buf, n, got);
    *got = 0;
    if (at >= k->i.size)
        return OK;
    if (n > k->i.size - at)
        n = k->i.size - at;
    TRY(cfb_rw(t->scratch, &k->data, at, buf, n, 0));
    *got = n;
    return OK;
}

/**
 * @brief Copies a stream's data into the scratch file before it is changed,
 * unless it is there already.
 * @param t the transaction
 * @param k the stream's entry
 * @param keep how many bytes of it will still be wanted; the stream is no
 *         longer than that afterwards
 * @return OK, E_MEMORY, or another error: then the stream is as it was
 */
static HR take(struct trans FAR *t, struct ent FAR *k, u32 keep)
{
    struct chain c;
    u32 at, n, got;
    void FAR *b;
    HR h = OK;
    t->changed = 1;
    if (k->own)
        return OK;
    c.start = CHAIN_END;
    c.index = c.mark = 0;
    c.sec = NONE;
    if (keep > k->i.size)
        keep = k->i.size;
    if (keep) {
        b = mem_get(COPYBUF);
        if (!b)
            return E_MEMORY;
        h = cfb_length(t->scratch, &c, 0, keep, 0);
        if (BAD(h)) {
            mem_free(b);
            return h;
        }
        for (at = 0; at < keep && !BAD(h); at += n) {
            n = keep - at < COPYBUF ? keep - at : COPYBUF;
            h = t->under->op->read(t->under, k->under, at, b, n, &got);
            if (!BAD(h) && got != n)
                h = E_READFAULT;
            if (!BAD(h))
                h = cfb_rw(t->scratch, &c, at, b, n, 1);
        }
        mem_free(b);
        if (BAD(h)) {
            cfb_length(t->scratch, &c, keep, 0, 0);
            return h;
        }
    }
    k->data = c;
    k->i.size = keep;
    k->own = 1;
    return OK;
}

/**
 * @brief The store's resize: changes a stream's length, here only. What is new
 * is zeros.
 * @param s the transaction
 * @param e the stream
 * @param to the length it is to have
 * @return OK or an error
 */
static HR t_resize(struct store FAR *s, eid e, u32 to)
{
    struct trans FAR *t = (struct trans FAR *)s;
    struct ent FAR *k = ENT(e);
    if (to == k->i.size)
        return OK;
    TRY(take(t, k, to));
    TRY(cfb_length(t->scratch, &k->data, k->i.size, to, to));
    k->i.size = to;
    return OK;
}

/**
 * @brief The store's write: a stream's data, here only. The stream is made
 * longer when it has to be, with zeros in between.
 * @param s the transaction
 * @param e the stream
 * @param at the place in it
 * @param buf the data
 * @param n how many bytes
 * @return OK, E_FULL, or another error
 */
static HR t_write(struct store FAR *s, eid e, u32 at, const void FAR *buf, u32 n)
{
    struct trans FAR *t = (struct trans FAR *)s;
    struct ent FAR *k = ENT(e);
    if (!n)
        return OK;
    if (at + n < at)
        return E_FULL;
    TRY(take(t, k, k->i.size));
    if (at + n > k->i.size) {
        TRY(cfb_length(t->scratch, &k->data, k->i.size, at + n, at));
        k->i.size = at + n;
    }
    return cfb_rw(t->scratch, &k->data, at, (void FAR *)buf, n, 1);
}

static const struct storeops trans_ops = {
    t_find, t_after, t_create, t_remove, t_rename, t_get, t_set, t_read, t_write, t_resize
};

/**
 * @brief Begins a transaction over a storage of another tree.
 * @param t receives the transaction
 * @param under the other tree
 * @param dir the storage in it
 * @param scratch where changed streams are kept until the commit
 * @return OK, E_MEMORY, or the other tree's error
 */
HR trans_open(struct trans FAR *t, struct store FAR *under, eid dir, struct cfb FAR *scratch)
{
    HR h;
    fzero(t, sizeof *t);
    t->s.op = &trans_ops;
    t->under = under;
    t->dir = dir;
    t->scratch = scratch;
    t->root = (struct ent FAR *)mem_get(sizeof *t->root);
    if (!t->root)
        return E_MEMORY;
    t->root->under = dir;
    t->root->has = 1;
    h = under->op->get(under, dir, &t->root->i);
    if (BAD(h)) {
        mem_free(t->root);
        t->root = 0;
    }
    return h;
}

/**
 * @brief Ends a transaction. What has not been committed is lost.
 * @param t the transaction
 */
void trans_close(struct trans FAR *t)
{
    if (t->root) {
        kids_drop(t, t->root);
        mem_free(t->root);
        t->root = 0;
    }
}

/**
 * @brief Gives up all changes since the last commit. Elements that were known
 * before are no longer.
 * @param t the transaction
 */
void trans_revert(struct trans FAR *t)
{
    kids_drop(t, t->root);
    t->under->op->get(t->under, t->dir, &t->root->i);
    t->root->what = 0;
    t->changed = 0;
}

/* ---- commit ---- */

/**
 * @brief Writes a changed stream from the scratch file into the tree below.
 * @param t the transaction
 * @param k the stream's entry
 * @param to the stream in the tree below
 * @param b a buffer of COPYBUF bytes
 * @return OK or an error
 */
static HR data_out(struct trans FAR *t, struct ent FAR *k, eid to, void FAR *b)
{
    struct store FAR *u = t->under;
    u32 at, n;
    /* (emptied first: nothing of the old data is worth being moved) */
    TRY(u->op->resize(u, to, 0));
    for (at = 0; at < k->i.size; at += n) {
        n = k->i.size - at < COPYBUF ? k->i.size - at : COPYBUF;
        TRY(cfb_rw(t->scratch, &k->data, at, b, n, 0));
        TRY(u->op->write(u, to, at, b, n));
    }
    return OK;
}

/**
 * @brief Makes a name that no program can give, as it has a ! in it, so that
 * renamed elements are not in each other's way.
 * @param name receives the name
 * @param n a number that makes it another one
 */
static void temp_name(char FAR *name, unsigned n)
{
    int i;
    name[0] = '!';
    for (i = 1; i < 6; i++, n /= 10)
        name[i] = (char)('0' + n % 10);
    name[i] = 0;
}

/**
 * @brief Writes the changes in a storage, and in those within it, into the tree
 * below: first what is deleted, then what is renamed, then what is new or
 * changed.
 * @param t the transaction
 * @param d the storage's entry
 * @param to the storage in the tree below
 * @param b a buffer of COPYBUF bytes
 * @return OK or an error; the tree below can be half changed then
 */
static HR dir_out(struct trans FAR *t, struct ent FAR *d, eid to, void FAR *b)
{
    struct store FAR *u = t->under;
    struct ent FAR *k;
    unsigned n = 0;
    char name[NAMELEN];
    for (k = d->kids; k; k = k->next) {
        if (k->gone)
            TRY(u->op->remove(u, to, k->under));
        else if (k->has && k->renamed)
            n++;
    }
    if (n > 1) {
        n = 0;
        for (k = d->kids; k; k = k->next)
            if (k->has && k->renamed && !k->gone) {
                temp_name(name, n++);
                TRY(u->op->rename(u, to, k->under, name));
            }
    }
    for (k = d->kids; k; k = k->next)
        if (k->has && k->renamed && !k->gone)
            TRY(u->op->rename(u, to, k->under, k->i.name));
    for (k = d->kids; k; k = k->next) {
        int what = k->what;
        if (k->gone)
            continue;
        k->newunder = k->under;
        if (!k->has) {
            TRY(u->op->create(u, to, k->i.name, k->i.type, &k->newunder));
            what = k->i.type == T_STREAM ? k->what : I_CLSID | I_BITS | I_CTIME | I_MTIME;
        }
        if (k->i.type == T_STREAM) {
            if (k->own && (k->has || k->i.size))
                TRY(data_out(t, k, k->newunder, b));
        } else if (k->kids)
            TRY(dir_out(t, k, k->newunder, b));
        if (what)
            TRY(u->op->set(u, k->newunder, &k->i, what));
    }
    return OK;
}

/**
 * @brief Writes all changes into the tree below. The transaction itself stays
 * as it is until trans_settle, as the tree below may still fail.
 * @param t the transaction
 * @return OK or an error; the tree below can be half changed then
 */
HR trans_commit(struct trans FAR *t)
{
    void FAR *b = mem_get(COPYBUF);
    HR h;
    if (!b)
        return E_MEMORY;
    h = dir_out(t, t->root, t->dir, b);
    if (!BAD(h) && t->root->what)
        h = t->under->op->set(t->under, t->dir, &t->root->i, t->root->what);
    mem_free(b);
    return h;
}

/**
 * @brief Notes for everything in a storage that the tree below has it now.
 * @param t the transaction
 * @param d the storage's entry
 */
static void settle(struct trans FAR *t, struct ent FAR *d)
{
    struct ent FAR *k, FAR * FAR *p;
    for (p = &d->kids; (k = *p) != 0; ) {
        if (k->gone) {
            *p = k->next;
            mem_free(k);
            continue;
        }
        k->under = k->newunder;
        k->has = 1;
        k->renamed = 0;
        k->what = 0;
        data_drop(t, k);
        if (k->kids)
            settle(t, k);
        p = &k->next;
    }
}

/**
 * @brief Ends a commit.
 * @param t the transaction
 * @param done 1 when the tree below has kept the changes: none are left here
 *         then; 0 when not: then nothing happens, and they can be committed
 *         again
 */
void trans_settle(struct trans FAR *t, int done)
{
    if (!done)
        return;
    settle(t, t->root);
    t->root->what = 0;
    t->changed = 0;
}

/* ---- */

/**
 * @brief Copies everything in a storage into another one, which has nothing of
 * the same names.
 * @param from the tree to copy from
 * @param a the storage in it
 * @param to the tree to copy to
 * @param b the storage in that
 * @return OK or an error
 */
HR copy_tree(struct store FAR *from, eid a, struct store FAR *to, eid b)
{
    struct { struct info i; } FAR *w;
    eid e, n;
    u8 FAR *buf;
    u32 at, got;
    int first = 1;
    HR h;
    w = mem_get(sizeof *w + COPYBUF);
    if (!w)
        return E_MEMORY;
    buf = (u8 FAR *)(w + 1);
    for (;;) {
        h = from->op->after(from, a, first ? (const char FAR *)0 : w->i.name, &e);
        if (h == E_NOTFOUND) {
            h = OK;
            break;
        }
        first = 0;
        if (!BAD(h))
            h = from->op->get(from, e, &w->i);
        if (!BAD(h))
            h = to->op->create(to, b, w->i.name, w->i.type, &n);
        if (!BAD(h) && w->i.type == T_STREAM)
            for (at = 0; at < w->i.size; at += got) {
                h = from->op->read(from, e, at, buf, COPYBUF, &got);
                if (!BAD(h) && !got)
                    h = E_READFAULT;
                if (!BAD(h))
                    h = to->op->write(to, n, at, buf, got);
                if (BAD(h))
                    break;
            }
        else if (!BAD(h))
            h = copy_tree(from, e, to, n);
        if (!BAD(h))
            h = to->op->set(to, n, &w->i, I_CLSID | I_BITS | I_CTIME | I_MTIME);
        if (BAD(h))
            break;
    }
    mem_free(w);
    return h;
}
