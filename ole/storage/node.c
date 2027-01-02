/**
 * @file node.c
 * @brief Open elements: what storages, streams and enumerators have in common.
 *        Each hangs below the storage it was opened from, and is of no use when
 *        that is closed or reverted.
 */
#include "stg.h"

#define OLE_GUID(n) { n, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }
const GUID iid_unknown = OLE_GUID(0), iid_marshal = OLE_GUID(3), iid_lockbytes = OLE_GUID(0x0A), iid_storage = OLE_GUID(0x0B),
           iid_stream = OLE_GUID(0x0C), iid_enum = OLE_GUID(0x0D), iid_root = OLE_GUID(0x12);

/**
 * @brief Makes an open element, or an enumerator, with one reference. Where its
 * data is the caller fills in.
 * @param up the storage it is opened from, or 0 for a file's root
 * @param r the open file
 * @param kind K_STORAGE, K_STREAM or K_ENUM
 * @param mode how it is opened, STGM_
 * @return the node, or 0 when there is no memory
 */
struct node FAR *node_new(struct node FAR *up, struct root FAR *r, int kind, u32 mode)
{
    struct node FAR *n = (struct node FAR *)mem_get(sizeof *n);
    if (!n)
        return 0;
    n->v = kind == K_STORAGE ? (const void FAR *)&stg_v : kind == K_STREAM ? (const void FAR *)&stm_v : (const void FAR *)enum_v;
    n->vroot = (const void FAR *)root_v;
    n->vmar = (const void FAR *)mar_v;
    n->magic = MAGIC;
    n->refs = 1;
    n->mode = mode & ~(M_CREATE | M_CONVERT);
    n->rd = (mode & M_ACCESS) != M_WRITE;
    /* (what is transacted can be changed when it is open to read, too: the
     * changes cannot be committed) */
    n->wr = (mode & (M_ACCESS | M_TRANSACTED)) != 0;
    n->kind = (u8)kind;
    n->r = r;
    n->up = up;
    if (up) {
        n->next = up->kids;
        up->kids = n;
    }
    file_ref(r->f, 1);
    return n;
}

/**
 * @brief Ends a node's transaction, if it has one. What has not been committed
 * is lost.
 * @param n the node
 */
static void trans_end(struct node FAR *n)
{
    if (n->t) {
        trans_close(n->t);
        mem_free(n->t);
        n->t = 0;
    }
}

/**
 * @brief Begins a transaction over what a node stands for. What is opened from
 * the node afterwards is in the transaction.
 * @param n the node
 * @return OK, E_MEMORY, or another error
 */
HR node_trans(struct node FAR *n)
{
    HR h = root_scratch(n->r);
    if (BAD(h))
        return h;
    n->t = (struct trans FAR *)mem_get(sizeof *n->t);
    if (!n->t)
        return E_MEMORY;
    h = trans_open(n->t, n->s, n->e, n->r->sc);
    if (BAD(h)) {
        mem_free(n->t);
        n->t = 0;
        return h;
    }
    n->s = &n->t->s;
    n->e = TRANS_ROOT(n->t);
    return OK;
}

/**
 * @brief Makes everything that was opened from a node useless: it returns
 * STG_E_REVERTED from now on. The objects stay until their owners release them.
 * @param n the node, which itself stays as it is
 */
void node_kill(struct node FAR *n)
{
    struct node FAR *k;
    while ((k = n->kids) != 0) {
        n->kids = k->next;
        node_kill(k);
        k->next = k->up = 0;
        k->dead = 1;
        k->r = 0;
        trans_end(k);
    }
}

/**
 * @brief Notes that something in a storage has changed: it gets the time when
 * it is closed or committed.
 * @param n the storage, or 0
 */
void node_touch(struct node FAR *n)
{
    if (n)
        n->touched = 1;
}

/**
 * @brief Frees a node whose last reference is gone. A changed storage gets the
 * time; a root closes its file.
 * @param n the node
 */
void node_free(struct node FAR *n)
{
    struct node FAR * FAR *p;
    if (!n->dead) {
        node_kill(n);
        if (n->kind == K_STORAGE && n->touched && !n->t && n->wr) {
            struct info i;
            time_now(i.mtime);
            n->s->op->set(n->s, n->e, &i, I_MTIME);
            node_touch(n->up);
        }
        trans_end(n);
        if (n->up) {
            for (p = &n->up->kids; *p && *p != n; p = &(*p)->next) ;
            if (*p)
                *p = n->next;
        } else
            root_close(n->r);
    }
    n->magic = 0;
    mem_free(n);
}

/**
 * @brief AddRef for all objects of the library's.
 * @param n the node
 * @return the new count, 0 when it is no such object
 */
u32 node_addref(struct node FAR *n)
{
    if (!LIVE(n))
        return 0;
    if (n->r)
        file_ref(n->r->f, 1);
    return ++n->refs;
}

/**
 * @brief Counts a reference less, and frees the node with the last one.
 * @param n the node
 * @param mine 1 when the reference was the running task's, 0 when it was a
 *         packet's (marshal.c)
 * @return the new count
 */
u32 node_unref(struct node FAR *n, int mine)
{
    struct file FAR *f = n->r ? n->r->f : (struct file FAR *)0;
    u32 left = --n->refs;
    int root = !n->up && !n->dead;
    if (!left)
        node_free(n);
    if (f && mine && (left || !root))       /* (with the root, the file is closed) */
        file_ref(f, -1);
    return left;
}

/**
 * @brief Release for all objects of the library's.
 * @param n the node
 * @return the new count, 0 when it is no such object
 */
u32 node_release(struct node FAR *n)
{
    if (!LIVE(n))
        return 0;
    return node_unref(n, 1);
}

/**
 * @brief QueryInterface for all objects of the library's: IUnknown, the
 * object's own interface, IRootStorage for storages, and IMarshal for all but
 * enumerators.
 * @param n the node
 * @param iid the interface asked for
 * @param pp receives the interface, counted for the caller, or 0
 * @return OK, E_NOIFACE, E_REVERTED, E_HANDLE when it is no such object, or
 *         E_POINTER
 */
HR node_query(struct node FAR *n, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!RPTR(iid, 16))
        return E_POINTER;
    if (!LIVE(n))
        return E_HANDLE;
    if (n->dead)
        return E_REVERTED;
    if (same_guid(iid, &iid_unknown) ||
        same_guid(iid, n->kind == K_STORAGE ? &iid_storage : n->kind == K_STREAM ? &iid_stream : &iid_enum))
        *pp = n;
    else if (n->kind == K_STORAGE && same_guid(iid, &iid_root))
        *pp = (u8 FAR *)n + OFFVROOT;
    else if (n->kind != K_ENUM && same_guid(iid, &iid_marshal))
        *pp = (u8 FAR *)n + OFFVMAR;
    else
        return E_NOIFACE;
    n->refs++;
    file_ref(n->r->f, 1);
    return OK;
}
