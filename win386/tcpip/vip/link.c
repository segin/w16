/**
 * @file link.c
 * @brief VIP.386: network cards by way of NDIS 3.0 (Ethernet; what comes with
 * SNAP is understood too), ARP, the loopback (ARCHITECTURE.md 12.33).
 */
#include "ip.h"

#define OID_LOOKAHEAD   0x0001010F
#define OID_FILTER      0x0001010E
#define OID_FRAME       0x00010106
#define OID_SPEED       0x00010107
#define OID_VENDOR      0x0001010D
#define OID_ADDRESS     0x01010102
#define OID_GROUPS      0x01010103
#define FILTER          0x0B            /* to us, groups, all */

struct link links[MAXIF];
vu32 nlinks;
static vu32 protocol;                   /* NDIS's handle for us */
static const vu8 everybody[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static const vu8 snap[6] = { 0xAA, 0xAA, 3, 0, 0, 0 };

#pragma pack(1)
struct ndreq { vu32 mac[4], type, oid; void *buf; vu32 len, done, needed; };
#pragma pack()

/* ---- what NDIS calls: the first argument is the link ---- */

static void __cdecl opened(struct link *l, vu32 st, vu32 err) { (void)err; td_signal(l->block, st); }
static void __cdecl closed(struct link *l, vu32 st) { td_signal(l->block, st); }
static void __cdecl asked(struct link *l, struct ndreq *q, vu32 st)
{
    if (q->oid == OID_GROUPS) { mfree(q); return; }     /* (nobody waits for that one) */
    td_signal(l->block, st);
}
static void __cdecl nothing(void) { }
/** @brief A packet is sent. */
static void __cdecl sent(struct link *l, vu8 *nd, vu32 st)
{
    struct pkt *p = *(struct pkt **)(nd + 0x38);
    if (st) l->st.outerrors++;
    pkt_free(p);
}
static void arp_input(struct link *l, struct arphdr *h, vu32 n);
/** @brief The rest of a large packet is there. */
static void __cdecl fetched(struct link *l, vu8 *nd, vu32 st, vu32 n)
{
    struct pkt *p = *(struct pkt **)(nd + 0x38);
    if (!st && n >= p->n) ip_input(l, PAYLOAD(p), p->n, p->bcast);
    else l->st.indiscards++;
    pkt_free(p);
}
/** @brief A packet came. @param mac NDIS's name for it @param h the card's
 *         header @param look the beginning behind it @param n of these
 *         @param all of the packet's behind the header @return 0 ours, 10001h not */
static vu32 __cdecl received(struct link *l, void *mac, vu8 *h, vu32 hn, vu8 *look, vu32 n, vu32 all)
{
    vu32 type, off = 0, st = 1, got = 0;
    int bcast;
    struct pkt *p;
    if (hn < 14 || l->oper != 1) return 0x10001;
    l->st.inoctets += all;              /* (without the card's header, as Microsoft's) */
    type = (vu32)h[12] << 8 | h[13];
    if (type <= 1500) {
        if (type < 8 || n < 8 || !same(look, snap, 6)) { l->st.inunknown++; return 0x10001; }
        type = (vu32)look[6] << 8 | look[7]; off = 8;
    }
    if (type != 0x800 && type != 0x806) { l->st.inunknown++; return 0x10001; }
    bcast = h[0] & 1;
    if (bcast) l->st.innucast++; else l->st.inucast++;
    if (type == 0x806) {
        if (n >= off + sizeof(struct arphdr)) arp_input(l, (struct arphdr *)(look + off), n - off);
        return 0;
    }
    if (n < all && n >= off + 20) {     /* (padding need not be fetched) */
        vu32 len = (vu32)look[off + 2] << 8 | look[off + 3];
        if (len + off <= all) all = len + off;
    }
    if (n >= all) { ip_input(l, look + off, all - off, bcast); return 0; }
    if (all - off > sizeof p->data - HEADROOM || !(p = pkt_new())) { l->st.indiscards++; ipstats[ip_indisc]++; return 0; }
    p->tx = 0; p->link = l; p->n = all - off; p->bcast = (vu8)bcast;
    p->b.next = 0; p->b.data = PAYLOAD(p); p->b.offset = 0; p->b.size = sizeof p->data - HEADROOM;
    nd_reinit(p->ndis);
    nd_chain(p->ndis, &p->b);
    nd_transfer(&st, l->bind, mac, off, p->n, p->ndis, &got);
    if (st != ND_PENDING) fetched(l, p->ndis, st, got);
    return 0;
}
/** @brief These were all for now: the protocols above are told. */
static void __cdecl alldone(struct link *l)
{
    vu32 i;
    (void)l;
    for (i = 0; i < nprots; i++) if (prots[i].used && prots[i].rcvdone) prots[i].rcvdone();
}

/** @brief Known to NDIS from now on. @return 0: it does not want us */
int ndis_start(void)
{
    static vu8 chars[0x36];
    static char name[] = "MSTCP";
    static void *proc[10] = { opened, closed, sent, fetched, nothing, asked, received, alldone, nothing, nothing };
    vu32 st = 1;
    chars[0] = 3;
    copy(chars + 6, proc, sizeof proc);
    *(vu16 *)(chars + 0x2E) = *(vu16 *)(chars + 0x30) = 6;
    *(char **)(chars + 0x32) = name;
    nd_register(&st, &protocol, chars, sizeof chars);
    return !st;
}

/** @brief Ask a card or set something, and wait for it. Start-up only.
 *  @return NDIS's status */
static vu32 ask(struct link *l, vu32 set, vu32 oid, void *buf, vu32 n, vu32 *needed)
{
    struct ndreq q;
    vu32 st = 1;
    zero(&q, sizeof q);
    q.type = set; q.oid = oid; q.buf = buf; q.len = n;
    l->block[0] = l->block[1] = 0;
    nd_request(&st, l->bind, &q);
    if (st == ND_PENDING) st = td_block(l->block);
    if (needed) *needed = q.needed;
    return st;
}

/** @brief A card, by its name. @return 0: not to be used */
int link_open(struct link *l, const char *binding)
{
    static vu32 media[1] = { 0 };       /* 802.3 */
    struct { vu16 len, room; const char *p; } name;
    vu32 st = 1, err = 0, medium = 0, v, need = 0;
    for (v = 0; binding[v]; v++) ;
    name.len = name.room = (vu16)(v + 1); name.p = binding;
    l->block[0] = l->block[1] = 0;
    nd_open(&st, &err, &l->bind, &medium, media, 1, protocol, l, &name, 0, 0);
    if (st == ND_PENDING) st = td_block(l->block);
    if (st) { l->bind = 0; return 0; }
    if (ask(l, 0, OID_ADDRESS, l->mac, 6, 0) || ask(l, 0, OID_FRAME, &v, 4, 0)) { link_stop(l); return 0; }
    if (set_snap) v -= 8;
    if (v > 1500) v = 1500;
    if (v < 88) { link_stop(l); return 0; }
    l->mtu = v - 20; l->snap = (vu8)set_snap;
    if (!ask(l, 0, OID_SPEED, &v, 4, 0)) l->speed = v * 100;
    ask(l, 0, OID_VENDOR, 0, 0, &need);
    if (need && need < 256 && (l->descr = alloc(need + 1)) != 0) {
        if (ask(l, 0, OID_VENDOR, l->descr, need, 0)) { mfree(l->descr); l->descr = 0; }
        else l->descrlen = need;
    }
    l->admin = 1; l->oper = 2;
    return 1;
}
/** @brief Packets come from now on. */
int link_start(struct link *l)
{
    vu32 look = 128, st;
    l->filter = FILTER;
    l->oper = 1;                        /* (they may come before NDIS is back) */
    if ((st = ask(l, 1, OID_LOOKAHEAD, &look, 4, 0)) == 0) st = ask(l, 1, OID_FILTER, &l->filter, 4, 0);
    if (st) l->oper = 2;
    return !st;
}
/** @brief No more of this card. */
void link_stop(struct link *l)
{
    vu32 st = 1, b = l->bind;
    if (!b) return;
    l->oper = 2; l->bind = 0;
    l->block[0] = l->block[1] = 0;
    nd_close(&st, b);
    if (st == ND_PENDING) td_block(l->block);
}

/** @brief The card is to take the groups we are in. Nobody waits for it. */
void link_groups(struct link *l)
{
    struct ndreq *q;
    struct group *g;
    vu8 *d;
    vu32 i, n = 0, st = 1, f;
    if (!l->bind) return;
    q = alloc(sizeof *q + 32 * 6);
    if (!q) return;
    d = (vu8 *)(q + 1);
    f = lock();
    for (i = 1; i < naddrs; i++) if (addrs[i].link == l) for (g = addrs[i].groups; g && n < 32; g = g->next, n++) {
        vu8 *a = (vu8 *)&g->ip;
        d[n * 6] = 1; d[n * 6 + 1] = 0; d[n * 6 + 2] = 0x5E; d[n * 6 + 3] = a[1] & 0x7F; d[n * 6 + 4] = a[2]; d[n * 6 + 5] = a[3];
    }
    unlock(f);
    q->type = 1; q->oid = OID_GROUPS; q->buf = d; q->len = n * 6;
    nd_request(&st, l->bind, q);
    if (st != ND_PENDING) mfree(q);
}

/* ---- out ---- */

/** @brief A packet goes to a card. @param mac to whom @param type 800h, 806h */
void raw_out(struct pkt *p, const vu8 *mac, vu32 type)
{
    struct link *l = p->link;
    vu32 hn = l->snap ? 22 : 14, st = 1;
    vu8 *h = PAYLOAD(p) - hn;
    if (!l->bind || l->oper != 1) { l->st.outdiscards++; pkt_free(p); return; }
    copy(h, mac, 6); copy(h + 6, l->mac, 6);
    if (l->snap) { h[12] = (vu8)((p->n + 8) >> 8); h[13] = (vu8)(p->n + 8); copy(h + 14, snap, 6); }
    h[hn - 2] = (vu8)(type >> 8); h[hn - 1] = (vu8)type;
    p->tx = 1;
    p->b.next = 0; p->b.data = h; p->b.offset = 0; p->b.size = hn + p->n;
    l->st.outoctets += hn + p->n;
    if (mac[0] & 1) l->st.outnucast++; else l->st.outucast++;
    nd_reinit(p->ndis);
    nd_chain(p->ndis, &p->b);
    nd_send(&st, l->bind, p->ndis);
    if (st != ND_PENDING) { if (st == 0xC000009A) l->st.outdiscards++; sent(l, p->ndis, st == 0xC000009A ? 0 : st); }
}

/* ---- ARP ---- */

/** @brief An ARP packet. @param op 1 asks, 2 answers */
static void arp_send(struct link *l, vu32 op, const vu8 *to, const vu8 *sha, vu32 spa, const vu8 *tha, vu32 tpa)
{
    struct pkt *p = pkt_new();
    struct arphdr *h;
    if (!p) return;
    h = (struct arphdr *)PAYLOAD(p);
    zero(h, sizeof *h);
    h->htype = swap16(l->snap ? 6 : 1); h->ptype = 8; h->hlen = 6; h->plen = 4; h->op = swap16((vu16)op);
    copy(h->sha, sha, 6); h->spa = spa; if (tha) copy(h->tha, tha, 6); h->tpa = tpa;
    p->link = l; p->n = sizeof *h;
    raw_out(p, to, 0x806);
}
/** @brief What is known of a neighbour. */
struct arp *arp_find(struct link *l, vu32 want)
{
    struct arp *a;
    for (a = l->arps[want >> 24 & 31]; a && a->ip != want; a = a->next) ;
    return a;
}
/** @brief Forget one. Locked. */
static void arp_drop(struct link *l, struct arp *a)
{
    struct arp **pa;
    for (pa = &l->arps[a->ip >> 24 & 31]; *pa && *pa != a; pa = &(*pa)->next) ;
    if (*pa) *pa = a->next;
    if (a->held) pkt_free(a->held);
    mfree(a);
}
/** @brief Forget all but what was set for ever. */
void arp_flush(struct link *l)
{
    vu32 i, f = lock();
    struct arp *a, *n;
    for (i = 0; i < NHASH; i++) for (a = l->arps[i]; a; a = n) { n = a->next; if (a->state != 2) arp_drop(l, a); }
    unlock(f);
}
/** @brief A new one. Locked. */
static struct arp *arp_new(struct link *l, vu32 which)
{
    struct arp *a = alloc(sizeof *a);
    if (!a) return 0;
    a->ip = which; a->made = a->used = secs;
    a->next = l->arps[which >> 24 & 31]; l->arps[which >> 24 & 31] = a;
    return a;
}
/** @brief Our address on a link, to ask with. @param there the one whose
 *         network this is, if there is one */
static vu32 ouraddr(struct link *l, vu32 there)
{
    vu32 i, any = 0;
    for (i = 1; i < naddrs; i++) if (addrs[i].link == l && addrs[i].valid) {
        if (!((addrs[i].ip ^ there) & addrs[i].mask)) return addrs[i].ip;
        if (!any) any = addrs[i].ip;
    }
    return any;
}
/** @brief An IP packet to a neighbour: sent when its card is known. Only the
 *         last one waits meanwhile. */
void arp_out(struct pkt *p)
{
    struct link *l = p->link;
    struct arp *a;
    vu8 mac[6];
    vu32 f, hop = p->nexthop;
    struct pkt *old = 0;
    if (p->bcast) { raw_out(p, everybody, 0x800); return; }
    if ((hop & 0xF0) == 0xE0) {
        vu8 *x = (vu8 *)&hop;
        mac[0] = 1; mac[1] = 0; mac[2] = 0x5E; mac[3] = x[1] & 0x7F; mac[4] = x[2]; mac[5] = x[3];
        raw_out(p, mac, 0x800);
        return;
    }
    f = lock();
    a = arp_find(l, hop);
    if (a && a->state) { a->used = secs; copy(mac, a->mac, 6); unlock(f); raw_out(p, mac, 0x800); return; }
    if (a) { old = a->held; a->held = p; unlock(f); if (old) { l->st.outdiscards++; pkt_free(old); } return; }
    a = arp_new(l, hop);
    if (!a) { unlock(f); pkt_free(p); return; }
    a->held = p;
    unlock(f);
    arp_send(l, 1, everybody, l->mac, ouraddr(l, hop), 0, hop);
}
/** @brief This address is ours: said to all, and heard whether anybody
 *         minds. */
void arp_claim(struct addr *a)
{
    if (!a->link->bind) return;
    a->claiming = 3;
    arp_send(a->link, 1, everybody, a->link->mac, a->ip, 0, a->ip);
}
/** @brief An ARP packet came. */
static void arp_input(struct link *l, struct arphdr *h, vu32 n)
{
    struct arp *a;
    struct pkt *p = 0;
    struct addr *us;
    vu32 f, op = swap16(h->op), spa = h->spa, tpa = h->tpa;
    vu8 sha[6];
    (void)n;
    if (h->ptype != 8 || h->hlen != 6 || h->plen != 4 || op != 1 && op != 2) return;
    copy(sha, h->sha, 6);
    if (same(sha, l->mac, 6)) return;           /* (our own, come back) */
    us = addr_of(spa);
    if (us && us->link == l) {                  /* somebody else has our address */
        if (us->claiming && op == 2) {          /* and had it before: we give way */
            l->oper = 2;
            say("The IP address ", spa, sha, ". The network is not used until Windows is started again with another address.");
            l->oper = 1; arp_send(l, 1, everybody, sha, spa, 0, spa); l->oper = 2;
        } else {
            if (op == 1) arp_send(l, 2, sha, l->mac, spa, sha, spa);
            say("The IP address ", spa, sha, ".");
        }
        return;
    }
    us = addr_of(tpa);
    if (us && us->link != l) us = 0;
    f = lock();
    a = arp_find(l, spa);
    if (!a && us && spa) a = arp_new(l, spa);
    if (a && a->state != 2) {
        copy(a->mac, sha, 6); a->state = 1; a->made = a->used = secs;
        p = a->held; a->held = 0;
    }
    unlock(f);
    if (op == 1 && us) arp_send(l, 2, sha, l->mac, tpa, sha, spa);
    if (p) raw_out(p, sha, 0x800);
}
/** @brief Every second: what is too old, who did not answer. */
void arp_second(void)
{
    vu32 i, k, f;
    struct arp *a, *n;
    for (k = 1; k < nlinks; k++) {
        f = lock();
        for (i = 0; i < NHASH; i++) for (a = links[k].arps[i]; a; a = n) {
            n = a->next;
            if (a->state == 0 && secs - a->made > 1 || a->state == 1 && (secs - a->used > 120 || secs - a->made > 600)) arp_drop(&links[k], a);
        }
        unlock(f);
    }
}

/* ---- the loopback ---- */

static struct pkt *loopq, *looplast;
static vu32 loopevent[6];
/** @brief What was sent to ourselves comes in, from an event. */
static void __cdecl looped(void *e, vu32 arg)
{
    struct pkt *p;
    vu32 f, i;
    (void)e; (void)arg;
    for (;;) {
        f = lock();
        if ((p = loopq) != 0) loopq = p->next;
        unlock(f);
        if (!p) break;
        links[0].st.inoctets += p->n; links[0].st.inucast++;
        ip_input(&links[0], PAYLOAD(p), p->n, p->bcast);
        pkt_free(p);
    }
    for (i = 0; i < nprots; i++) if (prots[i].used && prots[i].rcvdone) prots[i].rcvdone();
}
/** @brief A packet to ourselves. */
void loop_out(struct pkt *p)
{
    vu32 f = lock();
    links[0].st.outoctets += p->n; links[0].st.outucast++;
    p->next = 0;
    if (loopq) looplast->next = p; else loopq = p;
    looplast = p;
    unlock(f);
    loopevent[1] = (vu32)looped;
    td_schedule(loopevent, 0);
}
