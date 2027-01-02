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

static void trans_end(struct node FAR *n)
{
    if (n->t) {
        trans_close(n->t);
        mem_free(n->t);
        n->t = 0;
    }
}

/** @brief A transaction over what the node stands for; its elements are in it now. */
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

/** @brief Something in it has changed: it gets the time when it is closed or
 * committed. */
void node_touch(struct node FAR *n)
{
    if (n)
        n->touched = 1;
}

/** @brief The last reference is gone. */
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

u32 node_addref(struct node FAR *n)
{
    if (!LIVE(n))
        return 0;
    if (n->r)
        file_ref(n->r->f, 1);
    return ++n->refs;
}

/** @brief A reference less: the running task's, or a packet's (marshal.c). */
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

u32 node_release(struct node FAR *n)
{
    if (!LIVE(n))
        return 0;
    return node_unref(n, 1);
}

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
