/**
 * @file marshal.c
 * @brief Storages and streams for other tasks: the same object there, as all
 *        memory is, with files of that task's own. The packet has the object's
 *        address, and the ILockBytes the file is on, if it is on one.
 */
#include "stg.h"

#define TRY(x)  do { HR h_ = (x); if (BAD(h_)) return h_; } while (0)
#define STRONG  1uL
#define WEAK    2uL

static const GUID clsid_unmarshal = { 0x30B, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID iid_factory = { 1, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

struct packet {
    GUID iid;
    u32 flags;
    struct ticket FAR *t;
};
/** What a packet stands for; it is in shared memory until the packet is given
 * back. */
struct ticket {
    u32 check;
    struct node FAR *n;
    u32 flags;
    u8  lb;                             /* an ILockBytes is behind it */
    u8  lbused;                         /* whose own packet has been read, and given back */
};
#define TICKET 0x54363153uL

static struct node FAR *node_of(u8 FAR *p)
{
    struct node FAR *n = (struct node FAR *)(p - OFFVMAR);
    return LIVE(n) ? n : (struct node FAR *)0;
}

static HR  METHOD a_query(u8 FAR *p, RGUID iid, void FAR * FAR *pp) { return node_query((struct node FAR *)(p - OFFVMAR), iid, pp); }
static u32 METHOD a_addref(u8 FAR *p) { return node_addref((struct node FAR *)(p - OFFVMAR)); }
static u32 METHOD a_release(u8 FAR *p) { return node_release((struct node FAR *)(p - OFFVMAR)); }

static HR METHOD a_class(u8 FAR *p, RGUID iid, void FAR *pv, u32 ctx, void FAR *pctx, u32 flags, GUID FAR *out)
{
    (void)p; (void)iid; (void)pv; (void)flags;
    if (!WPTR(out, 16))
        return E_POINTER;
    if (ctx || pctx)
        return E_FLAG;
    *out = clsid_unmarshal;
    return OK;
}

static HR METHOD a_size(u8 FAR *p, RGUID iid, void FAR *pv, u32 ctx, void FAR *pctx, u32 flags, u32 FAR *out)
{
    struct node FAR *n = node_of(p);
    (void)iid; (void)pv; (void)flags;
    if (!WPTR(out, 4))
        return E_POINTER;
    *out = 0;
    if (ctx || pctx)
        return E_FLAG;
    if (!n)
        return E_HANDLE;
    if (n->dead)
        return E_REVERTED;
    *out = sizeof(struct packet) + (n->r->f->kind == F_LB ? 256 : 0);
    return OK;
}

static HR METHOD a_marshal(u8 FAR *p, STM FAR *to, RGUID iid, void FAR *pv, u32 ctx, void FAR *pctx, u32 flags)
{
    struct node FAR *n = node_of(p);
    struct packet k;
    struct ticket FAR *t;
    LB FAR *lb;
    u32 got;
    HR h;
    (void)pv;
    if (!RPTR(to, 4) || !RPTR(iid, 16))
        return E_POINTER;
    if (ctx || pctx || flags > WEAK)
        return E_FLAG;
    if (!n)
        return E_HANDLE;
    if (n->dead)
        return E_REVERTED;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, n->kind == K_STREAM ? &iid_stream : &iid_storage))
        return E_NOIFACE;
    lb = file_lock_bytes(n->r->f);
    k.iid = *iid;
    k.flags = flags;
    k.t = t = (struct ticket FAR *)mem_get(sizeof *t);
    if (!t)
        return E_MEMORY;
    t->check = TICKET;
    t->n = n;
    t->flags = flags;
    t->lb = lb != 0;
    h = to->v->Write(to, &k, sizeof k, &got);
    if (!BAD(h) && got != sizeof k)
        h = E_FULL;
    if (!BAD(h) && lb)
        h = COMARSHALINTERFACE(to, &iid_lockbytes, (UNK FAR *)lb, ctx, pctx, flags);
    if (BAD(h)) {
        t->check = 0;
        mem_free(t);
    } else if (flags != WEAK)
        n->refs++;                          /* the packet's */
    return h;
}

static HR packet_in(STM FAR *from, struct packet FAR *k)
{
    u32 got = 0;
    if (!RPTR(from, 4))
        return E_POINTER;
    TRY(from->v->Read(from, k, sizeof *k, &got));
    if (got != sizeof *k)
        return E_READFAULT;
    return RPTR(k->t, sizeof *k->t) && k->t->check == TICKET && LIVE(k->t->n) ? OK : E_HANDLE;
}

/** @brief The packet's own reference stays: COMPOBJ.DLL has it given back
 * (ReleaseMarshalData) when it was good for one only. */
static HR METHOD a_unmarshal(u8 FAR *p, STM FAR *from, RGUID iid, void FAR * FAR *pp)
{
    struct packet k;
    struct node FAR *n;
    LB FAR *lb = 0;
    HR h;
    (void)p;
    OUT0(pp);
    if (!RPTR(iid, 16))
        return E_POINTER;
    TRY(packet_in(from, &k));
    n = k.t->n;
    if (k.t->lb) {
        TRY(COUNMARSHALINTERFACE(from, &iid_lockbytes, (void FAR * FAR *)&lb));
        k.t->lbused = !k.t->flags;
    }
    h = n->dead ? E_REVERTED : file_here(n->r->f, lb);
    if (lb)
        lb->v->Release(lb);                 /* (file_here has its own reference) */
    if (!BAD(h)) {
        h = node_query(n, iid, pp);
        file_ref(n->r->f, 0);               /* (not wanted after all? then no file either) */
    }
    return h;
}

static HR METHOD a_drop(u8 FAR *p, STM FAR *from)
{
    struct packet k;
    (void)p;
    TRY(packet_in(from, &k));
    if (k.t->lb && !k.t->lbused)
        CORELEASEMARSHALDATA(from);
    if (k.t->flags != WEAK)
        node_unref(k.t->n, 0);
    k.t->check = 0;
    mem_free(k.t);
    return OK;
}

static HR METHOD a_disconnect(u8 FAR *p, u32 r)
{
    (void)p; (void)r;
    return OK;
}

#define F(f) ((const void FAR *)(f))
const void FAR *const mar_v[] = { F(a_query), F(a_addref), F(a_release), F(a_class), F(a_size), F(a_marshal), F(a_unmarshal), F(a_drop), F(a_disconnect) };

/* ---- the class that reads packets: one object, and its factory, for ever ---- */

static HR METHOD u_query(const void FAR * FAR *p, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!RPTR(iid, 16))
        return E_POINTER;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_marshal))
        return E_NOIFACE;
    *pp = (void FAR *)p;
    return OK;
}
static u32 METHOD u_one(void FAR *p) { (void)p; return 1; }
static HR METHOD u_class(u8 FAR *p, RGUID iid, void FAR *pv, u32 ctx, void FAR *pctx, u32 flags, GUID FAR *out)
{
    (void)p; (void)iid; (void)pv; (void)ctx; (void)pctx; (void)flags; (void)out;
    return E_FUNCTION;
}
static const void FAR *const un_v[] = { F(u_query), F(u_one), F(u_one), F(u_class), F(u_class), F(u_class), F(a_unmarshal), F(a_drop), F(a_disconnect) };
static const void FAR *const FAR *un = un_v;

static HR METHOD c_query(const void FAR * FAR *p, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!RPTR(iid, 16))
        return E_POINTER;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_factory))
        return E_NOIFACE;
    *pp = (void FAR *)p;
    return OK;
}
static HR METHOD c_create(void FAR *p, UNK FAR *outer, RGUID iid, void FAR * FAR *pp)
{
    (void)p;
    OUT0(pp);
    if (outer)
        return E_AGGREGATE;
    if (!RPTR(iid, 16))
        return E_POINTER;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_marshal))
        return E_NOIFACE;
    *pp = (void FAR *)&un;
    return OK;
}
static HR METHOD c_lock(void FAR *p, BOOL on) { (void)p; (void)on; return OK; }
static const void FAR *const fac_v[] = { F(c_query), F(u_one), F(u_one), F(c_create), F(c_lock) };
static const void FAR *const FAR *fac = fac_v;

/** @brief STORAGE.103 */
HR API DLLGETCLASSOBJECT(RGUID id, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!RPTR(id, 16) || !RPTR(iid, 16))
        return E_POINTER;
    if (!same_guid(id, &clsid_unmarshal))
        return E_PARAM;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_factory))
        return E_NOIFACE;
    *pp = (void FAR *)&fac;
    return OK;
}
