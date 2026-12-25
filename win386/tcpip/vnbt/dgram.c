/**
 * @file dgram.c
 * @brief VNBT.386: datagrams, UDP port 138 (nbt.h).
 */
#include "nbt.h"

#pragma pack(1)
struct dghdr { vu8 type, flags; vu16 id; vu32 ip; vu16 port, len, off; };
#pragma pack()
static vu32 dgid;

/** a datagram that waits for its receiver's address */
struct dgwait { struct asker a; struct dev *d; struct pkt *p; };

static void go(struct dev *d, struct pkt *p, vu32 ip, int group)
{
    ((struct dghdr *)PDATA(p))->type = (vu8)(group ? 0x11 : 0x10);
    pkt_send(p, d->h138, ip, 138);
}
static void found(struct asker *a, struct known *k)
{
    struct dgwait *w = (struct dgwait *)a;
    vu32 i;
    if (!k || !k->n) mfree(w->p);
    else {
        for (i = 1; i < k->n; i++) {    /* (a group of a WINS server's: to each) */
            struct pkt *q = k->ip[i] ? pkt_new(w->p->n) : 0;
            if (q) { copy(PDATA(q), PDATA(w->p), q->n); go(w->d, q, k->ip[i], 1); }
        }
        go(w->d, w->p, k->ip[0], k->group);
    }
    mfree(w);
}
vu32 dg_send(struct dev *d, struct ncb *n, int bcast)
{
    struct lname *l = name_num(d, n->num);
    struct pkt *p;
    struct dghdr *h;
    struct dgwait *w;
    char all[16];
    vu8 *q;
    vu32 i;
    if (!l) return NR_NUM;
    if (l->state == L_LEAVING) return NR_NAME;
    if (!d->open) return NR_NORES;
    if (!(p = pkt_new(sizeof *h + 2 * (34 + scopelen) + n->len))) return NR_NORES;
    h = (struct dghdr *)PDATA(p);
    h->flags = (vu8)(2 | (nodetype == 2 ? 4 : nodetype == 4 ? 8 : nodetype == 8 ? 0xC : 0));
    h->id = swap16((vu16)dgid++); h->ip = d->ip; h->port = swap16(138);
    h->len = swap16((vu16)(n->len + 2 * (34 + scopelen)));
    q = (vu8 *)(h + 1);
    q += name_encode(q, l->name);
    for (i = 0; i < 16; i++) all[i] = ' ';       /* (as Microsoft's; RFC 1001 has zeros) */
    all[0] = '*';
    q += name_encode(q, bcast ? all : n->call);
    copy(q, n->buf, n->len);
    if (bcast) { h->type = 0x12; pkt_send(p, d->h138, d->bcast, 138); }
    else if (n->call[15] == 0x1D) go(d, p, d->bcast, 1);        /* (a master browser is on this network) */
    else {
        if (!(w = alloc(sizeof *w))) { mfree(p); return NR_NORES; }
        w->d = d; w->p = p; w->a.fn = found;
        ask_name(d, n->call, &w->a);    /* (the command ends at once all the same) */
    }
    complete(n, NR_OK);
    return NR_PENDING;
}
vu32 dg_receive(struct dev *d, struct ncb *n, int bcast)
{
    struct lname *l;
    if (n->num == 255 && !bcast) return put_ncb(&d->dgs, n) ? NR_PENDING : NR_NORES;
    if (!(l = name_num(d, n->num))) return NR_NUM;
    if (l->state == L_LEAVING) return NR_NAME;
    return put_ncb(bcast ? &l->bcasts : &l->dgs, n) ? NR_PENDING : NR_NORES;
}
/** @brief Data for a command that waits. */
static void give(struct req **list, const char *from, struct lname *l, const vu8 *p, vu32 n)
{
    struct req *q = *list;
    vu32 k;
    if (!q) return;
    *list = q->next;
    k = n < q->len ? n : q->len;
    copy(q->buf, p, k);
    copy(q->n->call, from, 16);
    q->n->num = l->num;
    q->n->len = (vu16)k;
    end_req(q, k < n ? NR_INCOMP : NR_OK);
}
void dg_packet(struct dev *d, vu32 ip, vu16 port, vu8 *p, vu32 n)
{
    struct dghdr *h = (struct dghdr *)p;
    char from[16], to[16];
    struct lname *l;
    vu32 at, f, i, ours;
    (void)ip; (void)port;
    if (n < sizeof *h + 68 || h->type < 0x10 || h->type > 0x12 || h->off || !d->open) return;
    if (!(at = name_decode(p, n, sizeof *h, from, 0)) || !(at = name_decode(p, n, at, to, &ours)) || !ours) return;
    f = lock();
    if (to[0] == '*') {                 /* everybody's: each name's own list */
        for (i = 0; i < NNAMES; i++) if ((l = d->names[i]) != 0 && l->num) give(&l->bcasts, from, l, p + at, n - at);
    } else if ((l = name_find(d, to)) != 0 && l->num && l->state != L_LEAVING)
        give(l->dgs ? &l->dgs : &d->dgs, from, l, p + at, n - at);
    work(f);
}
