/**
 * @file ip.c
 * @brief VIP.386: packets out and in, fragments, routes (ARCHITECTURE.md
 * 12.33).
 */
#include "ip.h"

struct route *routes[NHASH];
static RCE *rces;
static vu32 ident;

static vu32 least(vu32 a, vu32 b) { return a < b ? a : b; }

/** @brief The protocols above are told of an error or a change. @param type
 *         0 an error about a packet, 1 a change here @param proto only this
 *         one, 0 all */
void tell(vu32 type, vu32 code, vu32 dest, vu32 src, vu32 from, vu32 param, void *data, vu32 proto)
{
    vu32 i;
    for (i = 0; i < nprots; i++) if (prots[i].used && prots[i].status && (!proto || prots[i].proto == proto))
        prots[i].status(type, code, dest, src, from, param, data);
}

/* ---- routes ---- */

static vu32 bits(vu32 m) { vu32 n = 0; for (; m; m &= m - 1) n++; return n; }

/** @brief The ways chosen before are to be chosen again. Locked. */
void rce_stale(void)
{
    RCE *r;
    for (r = rces; r; r = r->next) { r->valid = 0; r->r = 0; }
}
/** @brief Where a route lies: a network by its class's network number, as
 *  Microsoft's (seen from the order ROUTE PRINT has: 10.9.0.0/24 as 10.0.0.0) */
static struct route **slot(vu32 dest, vu32 mask)
{
    if (mask != ALLONES) dest &= !(dest & 0x80) ? 0xFF : !(dest & 0x40) ? 0xFFFF : 0xFFFFFF;
    return &routes[bucket(dest)];
}
/** @brief A route, new or changed. @param gw 0: at hand @return it, or 0 */
struct route *route_add(vu32 dest, vu32 mask, vu32 gw, struct addr *a, vu32 metric, vu32 proto)
{
    struct route *r, **pr;
    vu32 f = lock();
    dest &= mask;
    for (pr = slot(dest, mask); (r = *pr) != 0; pr = &r->next)
        if (r->dest == dest && r->mask == mask && r->gw == gw && r->a == a) break;
    if (!r) {
        if (!(r = alloc(sizeof *r))) { unlock(f); return 0; }
        for (pr = slot(dest, mask); *pr && bits((*pr)->mask) >= bits(mask); pr = &(*pr)->next) ;
        r->next = *pr; *pr = r;
        r->dest = dest; r->mask = mask; r->gw = gw; r->a = a; r->mtu = a->mtu;
    }
    r->metric = metric; r->proto = proto; r->made = secs; r->dead = 0;
    rce_stale();
    unlock(f);
    return r;
}
/** @brief A route away. @param gw ALLONES any @param a 0 any @return 0: none */
int route_del(vu32 dest, vu32 mask, vu32 gw, struct addr *a)
{
    struct route *r, **pr;
    int n = 0;
    vu32 f = lock();
    for (pr = slot(dest & mask, mask); (r = *pr) != 0; )
        if (r->dest == (dest & mask) && r->mask == mask && (gw == ALLONES || r->gw == gw) && (!a || r->a == a)) {
            *pr = r->next; mfree(r); n++;
        } else pr = &r->next;
    if (n) rce_stale();
    unlock(f);
    return n;
}
/** @brief Is it a route an address of ours brought with it (routes_of), not by
 *  way of a gateway? @param gw one of our addresses, or it is none */
int route_own(vu32 dest, vu32 mask, vu32 gw)
{
    struct route *r;
    vu32 f;
    int own = 0;
    if (!addr_of(gw)) return 0;
    f = lock();
    for (r = *slot(dest & mask, mask); r; r = r->next)
        if (r->dest == (dest & mask) && r->mask == mask && !r->gw && r->proto == 2) own = 1;
    unlock(f);
    return own;
}
/** @brief The routes an address brings with it, or takes away. */
void routes_of(struct addr *a, int add)
{
    vu32 i, cm = !(a->ip & 0x80) ? 0xFF : !(a->ip & 0x40) ? 0xFFFF : 0xFFFFFF, ones = a->zerobcast ? 0 : ALLONES, f;
    struct route *r, **pr;
    if (!add) {                         /* (its own are gone by its place; those to itself lie on the loopback) */
        f = lock();
        for (i = 0; i < NHASH; i++) for (pr = &routes[i]; (r = *pr) != 0; )
            if (r->a == a || r->a == &addrs[0] && r->mask == ALLONES && !addr_of(r->dest)) { *pr = r->next; mfree(r); }
            else pr = &r->next;
        rce_stale();
        unlock(f);
        return;
    }
    route_add(a->ip, ALLONES, 0, &addrs[0], 1, 2);
    route_add(a->ip & a->mask, a->mask, 0, a, 1, 2);
    route_add(a->ip & cm | ones & ~cm, ALLONES, 0, a, 1, 2);
    route_add(ones, ALLONES, 0, a, 1, 2);
    if (set_igmp) route_add(0xE0, 0xE0, 0, a, 1, 2);
    for (i = 0; i < a->ngw; i++) route_add(0, 0, a->gw[i], a, 1, 2);
}
/** @brief The best route: the longest mask, the lowest metric. Locked or not.
 *  @param a from this address of ours, 0 any */
struct route *route_find(vu32 dest, struct addr *a)
{
    struct route *r, *best = 0;
    vu32 i, b, bb = 0;
    for (i = 0; i < NHASH; i++) for (r = routes[i]; r; r = r->next) {
        if ((dest ^ r->dest) & r->mask || !r->a->valid || r->dead) continue;
        if (r->a->link->oper != 1 && r->a != &addrs[0]) continue;
        b = bits(r->mask);
        if (!best || b > bb || b == bb && (r->metric < best->metric || r->metric == best->metric && a && r->a == a && best->a != a)) { best = r; bb = b; }
    }
    return best;
}

/** @brief The way to an address, for a transport. @param src from ours, 0:
 *         chosen @param r the way @param type what the address is @param mss
 *         what fits behind the IP header @return our address, 0: no way */
vu32 __cdecl ip_openrce(vu32 dest, vu32 src, RCE **rce, vu8 *type, vu16 *mss, IPOPT *o)
{
    struct addr *a = src ? addr_of(src) : 0;
    struct route *r;
    RCE *c;
    vu32 f, to = o && o->hop ? o->hop : dest;
    *rce = 0;
    if (src && !a) return 0;
    f = lock();
    r = route_find(to, a);
    if (!r) { unlock(f); ipstats[ip_noroute]++; return 0; }
    if (!src) src = (to & 0xFF) == 127 ? LOCALHOST : r->a == &addrs[0] ? to : r->a->ip;
    if (!(c = alloc(sizeof *c))) { unlock(f); return 0; }
    c->r = r; c->dest = dest; c->src = src; c->valid = 1; c->uses = 1;
    c->type = (vu8)(addr_type(dest) | (r->gw ? A_OFFNET : 0));
    c->next = rces; rces = c;
    if (type) *type = c->type;
    if (mss) *mss = (vu16)r->mtu;
    unlock(f);
    *rce = c;
    return src;
}
/** @brief A transport needs a way no more. */
void __cdecl ip_closerce(RCE *r)
{
    RCE **pr;
    vu32 f;
    if (!r) return;
    f = lock();
    if (--r->uses) { unlock(f); return; }
    for (pr = &rces; *pr && *pr != r; pr = &(*pr)->next) ;
    if (*pr) *pr = r->next;
    unlock(f);
    mfree(r);
}
/** @brief A way's figures. */
vu32 __cdecl ip_getpinfo(vu32 dest, vu32 src, vu32 *mtu, vu32 *speed)
{
    vu32 f = lock();
    struct route *r = route_find(dest, src ? addr_of(src) : 0);
    if (r) { if (mtu) *mtu = r->mtu; if (speed) *speed = r->a->link->speed; }
    unlock(f);
    return r ? OK : S_HOST;
}
/** @brief Nothing comes from there: is the gateway dead? Then another one;
 *         when all are, all are tried again. */
void __cdecl ip_checkroute(vu32 dest, vu32 src)
{
    struct route *r, *x;
    vu32 f, left = 0;
    if (!set_deadgw) return;
    f = lock();
    r = route_find(dest, src ? addr_of(src) : 0);
    if (r && r->gw && secs - r->made > 60) {
        if (r->proto == 4) { vu32 d = r->dest, g = r->gw; struct addr *a = r->a; unlock(f); route_del(d, ALLONES, g, a); return; }
        if (!r->mask) {
            for (x = routes[0]; x; x = x->next) if (!x->mask && !x->dead && x != r) left++;
            if (left) r->dead = 1;
            for (x = routes[0]; x; x = x->next) if (!x->mask) { if (!left) x->dead = 0; x->made = secs; }
            rce_stale();
        }
    }
    unlock(f);
}

/* ---- out ---- */

/** @brief The header, and off it goes. @param p with n bytes of IP behind
 *         the header's room @param hl the header's size */
static void finish(struct pkt *p, vu32 hl, vu32 n, vu32 frag, vu32 id, vu32 proto, vu32 dest, vu32 src, IPOPT *o)
{
    struct iphdr *h = (struct iphdr *)PAYLOAD(p);
    h->verlen = (vu8)(0x40 | hl / 4); h->tos = o->tos; h->len = swap16((vu16)(hl + n)); h->id = (vu16)id;
    h->frag = swap16((vu16)frag); h->ttl = o->ttl; h->proto = (vu8)proto; h->sum = 0; h->src = src; h->dst = o->hop ? o->hop : dest;
    h->sum = sum16(h, hl);
    p->n = hl + n;
    if (p->link == &links[0]) loop_out(p); else arp_out(p);
}
/** @brief The options that every fragment has, the others 0. @return how many */
static vu32 fragopts(vu8 *d, const vu8 *s, vu32 n)
{
    vu32 i = 0, k = 0, m;
    while (i < n && s[i]) {
        m = s[i] == 1 ? 1 : s[i + 1];
        if (!m || i + m > n) break;
        if (s[i] & 0x80) { copy(d + k, s + i, m); k += m; }
        i += m;
    }
    while (k & 3) d[k++] = 0;
    return k;
}

/** a place in a chain of buffers, to copy from on */
struct from { NBUF *b; vu32 at; const vu8 *flat; };
static void take(struct from *s, vu8 *d, vu32 n)
{
    vu32 k;
    if (s->flat) { copy(d, s->flat, n); s->flat += n; return; }
    while (n && s->b) {
        k = s->b->size - s->at;
        if (!k) { s->b = s->b->next; s->at = 0; continue; }
        if (k > n) k = n;
        copy(d, s->b->data + s->at, k); s->at += k; d += k; n -= k;
    }
}

/** @brief A datagram on one link, in as many pieces as it needs.
 *  @return OK or S_... */
static vu32 pieces(struct from s, vu32 size, vu32 dest, vu32 src, vu32 proto, IPOPT *o, struct link *l, vu32 hop, int bcast, vu32 mtu)
{
    vu32 at = 0, n, f, id, ol = o->len, room;
    struct pkt *p;
    mtu = least(mtu, l->mtu);
    f = lock(); id = ++ident; unlock(f);
    if (size + ol <= mtu) {
        if (!(p = pkt_new())) { ipstats[ip_outdisc]++; return S_NOMEM; }
        if (ol) copy(PAYLOAD(p) + 20, o->options, ol);
        take(&s, PAYLOAD(p) + 20 + ol, size);
        p->link = l; p->nexthop = hop; p->bcast = (vu8)bcast;
        finish(p, 20 + ol, size, o->flags & F_DF ? 0x4000 : 0, id, proto, dest, src, o);
        return OK;
    }
    if (o->flags & F_DF) { ipstats[ip_ffail]++; return S_TOOBIG; }
    while (at < size) {
        if (!(p = pkt_new())) { ipstats[ip_outdisc]++; return S_NOMEM; }
        if (!at) { if (ol) copy(PAYLOAD(p) + 20, o->options, ol); } else ol = fragopts(PAYLOAD(p) + 20, o->options, o->len);
        room = mtu - ol & ~7u;
        n = least(size - at, room);
        if (size - at <= mtu - ol) n = size - at;
        take(&s, PAYLOAD(p) + 20 + ol, n);
        p->link = l; p->nexthop = hop; p->bcast = (vu8)bcast;
        finish(p, 20 + ol, n, at / 8 | (at + n < size ? 0x2000 : 0), id, proto, dest, src, o);
        ipstats[ip_fnew]++;
        at += n;
    }
    ipstats[ip_fok]++;
    return OK;
}

/** @brief A datagram on its way. */
static vu32 send(struct from s, vu32 size, vu32 dest, vu32 src, vu32 proto, IPOPT *o, struct route *known)
{
    vu32 i, f, st, hop, mtu, to = o->hop ? o->hop : dest;
    struct addr *a;
    struct link *l;
    struct route *r;
    vu8 type;
    ipstats[ip_outreq]++;
    if (size > 0xFFFF - 60) return S_TOOBIG;
    if (!src && to == ALLONES && !(dhcp_addr && dhcp_addr->valid)) {    /* DHCP, before there is an address */
        if (!dhcp_addr) return S_HOST;
        return pieces(s, size, dest, src, proto, o, dhcp_addr->link, dest, 1, dhcp_addr->mtu);
    }
    type = addr_type(to);
    if (type == A_INVALID) return S_HOST;
    if (!src && type == A_BCAST) {                      /* to all, everywhere */
        st = S_HOST;
        for (i = 1; i < naddrs; i++) if (addrs[i].valid) st = pieces(s, size, dest, addrs[i].ip, proto, o, addrs[i].link, dest, 1, addrs[i].mtu);
        return st;
    }
    f = lock();
    r = known ? known : route_find(to, src ? addr_of(src) : 0);
    if (!r) { unlock(f); ipstats[ip_noroute]++; return S_HOST; }
    a = r->a; l = a->link; hop = r->gw ? r->gw : to; mtu = r->mtu; r->seen = secs;
    unlock(f);
    if (!src) src = a == &addrs[0] ? to : a->ip;
    if ((type == A_MCAST) && l != &links[0]) {          /* we are in the group: for us too */
        IPOPT lo = *o;
        lo.flags &= ~F_DF;
        pieces(s, size, dest, src, proto, &lo, &links[0], dest, 1, links[0].mtu);
    }
    return pieces(s, size, dest, src, proto, o, l, hop, type == A_BCAST || type == A_SNBCAST, mtu);
}

/** @brief A transport's datagram: 20 bytes in its first buffer are ours, its
 *         own header is behind them. All is copied: OK means that the
 *         buffers are the transport's again. */
vu32 __cdecl ip_transmit(struct prot *pr, void *ctx, NBUF *b, vu32 size, vu32 dest, vu32 src, IPOPT *o, RCE *r)
{
    struct from s;
    NBUF first = *b;
    struct route *known = 0;
    vu32 f;
    (void)ctx;
    first.data += 20;
    s.b = &first; s.at = 0; s.flat = 0;
    f = lock();
    if (r) {
        if (!r->valid && (r->r = route_find(o->hop ? o->hop : r->dest, r->src ? addr_of(r->src) : 0)) != 0) r->valid = 1;
        if (r->valid) known = r->r;
    }
    unlock(f);
    return send(s, size, dest, src, pr->proto, o, known);
}
/** @brief A datagram of our own (ICMP, IGMP). */
vu32 ip_send(vu32 proto, const void *data, vu32 n, vu32 dest, vu32 src, IPOPT *o)
{
    struct from s;
    s.b = 0; s.at = 0; s.flat = data;
    return send(s, n, dest, src, proto, o, 0);
}

/* ---- in ---- */

/** a datagram that comes in pieces */
struct piece { struct piece *next; vu32 at, n; };       /* its bytes behind it */
struct whole {
    struct whole *next;
    vu32 src, dst, size, have, left, kept;              /* size 0: the last piece is not there; left: seconds */
    struct link *l;
    vu16 id;
    vu8 proto, bcast, ttl;
    struct piece *parts;
    vu32 headn;
    vu8 head[68];                                       /* the first piece's header, 8 bytes more */
};
static struct whole *wholes;
static vu32 nwholes;
#define MAXWHOLE 32

/** @brief One of them away. Locked. */
static void whole_drop(struct whole *w)
{
    struct whole **pw;
    struct piece *p;
    for (pw = &wholes; *pw && *pw != w; pw = &(*pw)->next) ;
    if (*pw) { *pw = w->next; nwholes--; }
    while ((p = w->parts) != 0) { w->parts = p->next; mfree(p); }
    mfree(w);
}
static void deliver(struct link *l, struct iphdr *h, vu32 hl, vu8 *d, vu32 n, int bcast, struct addr *a, int parts);

/** @brief A piece came. */
static void piece(struct link *l, struct iphdr *h, vu32 hl, vu8 *d, vu32 n, int bcast, struct addr *a)
{
    vu32 frag = swap16(h->frag), at = (frag & 0x1FFF) * 8, f, end;
    struct whole *w;
    struct piece *p, **pp;
    vu8 *all;
    ipstats[ip_rreq]++;
    if (frag & 0x2000) n &= ~7;         /* (one that is not the last ends at 8 bytes) */
    if (at + n > 0xFFFF || !n) { ipstats[ip_rfail]++; return; }
    f = lock();
    for (w = wholes; w; w = w->next) if (w->id == h->id && w->src == h->src && w->dst == h->dst && w->proto == h->proto) break;
    if (!w) {
        if (nwholes >= MAXWHOLE || !(w = alloc(sizeof *w))) { unlock(f); ipstats[ip_rfail]++; return; }
        w->id = h->id; w->src = h->src; w->dst = h->dst; w->proto = h->proto; w->l = l; w->next = wholes; wholes = w; nwholes++;
        w->bcast = (vu8)(bcast != 0);
    }
    if (h->ttl + 1u > w->left) w->left = h->ttl + 1u;
    if (!at && !w->headn) { w->headn = hl + least(n, 8); copy(w->head, h, hl); copy(w->head + hl, d, least(n, 8)); w->ttl = h->ttl; }
    if (!(frag & 0x2000)) w->size = at + n;
    /* its place: what is there already stays, but for pieces it covers whole */
    end = at + n;
    for (pp = &w->parts; (p = *pp) != 0 && p->at + p->n <= at; pp = &p->next) ;
    if (p && p->at <= at) {
        vu32 cut = p->at + p->n - at;
        if (cut >= n) n = 0; else { at += cut; d += cut; n -= cut; }
        pp = &p->next;
    }
    while (n && (p = *pp) != 0 && p->at + p->n <= end) { *pp = p->next; w->have -= p->n; mfree(p); }
    if (n && p && p->at < end) n = p->at - at;
    if (n) {
        p = alloc(sizeof *p + n);
        if (!p) { whole_drop(w); unlock(f); ipstats[ip_rfail]++; return; }
        p->at = at; p->n = n; copy(p + 1, d, n); p->next = *pp; *pp = p; w->have += n;
    }
    if (!w->size || w->have < w->size || !w->headn) { unlock(f); return; }
    all = alloc(w->size);
    if (all) for (p = w->parts; p; p = p->next) if (p->at < w->size) copy(all + p->at, p + 1, least(p->n, w->size - p->at));
    n = w->size; hl = (w->head[0] & 15) * 4u;
    {
        vu8 head[68];
        copy(head, w->head, sizeof head);
        ((struct iphdr *)head)->ttl = w->ttl;
        whole_drop(w);
        unlock(f);
        if (!all) { ipstats[ip_rfail]++; return; }
        ipstats[ip_rok]++;
        deliver(l, (struct iphdr *)head, hl, all, n, bcast, a, 1);
    }
    mfree(all);
}

/** @brief A whole datagram for us. @param parts it came in pieces: the header
 *         is not in front of the data */
static void deliver(struct link *l, struct iphdr *h, vu32 hl, vu8 *d, vu32 n, int bcast, struct addr *a, int parts)
{
    vu32 i, r;
    RBUF b;
    IPOPT o;
    vu8 q[68];
    (void)l;
    ipstats[ip_deliv]++;
    if (h->proto == 1) { icmp_input(a, h->dst, h->src, d, n, bcast, h->ttl, h->tos, (vu8 *)h + 20, hl - 20); return; }
    if (h->proto == 2) { igmp_input(a, h->src, d, n); return; }
    for (i = 0; i < nprots && !(prots[i].used && prots[i].proto == h->proto); i++) ;
    b.next = 0; b.owner = 0; b.data = d; b.size = n;
    o.options = hl > 20 ? (vu8 *)h + 20 : 0; o.len = (vu8)(hl - 20); o.hop = 0; o.ttl = h->ttl; o.tos = h->tos; o.flags = 0;
    r = 0;
    if (i < nprots) r = prots[i].rcv(a, h->dst, h->src, a->ip, &b, n, bcast && h->src, h->proto, &o);  /* (from nowhere: DHCP's own) */
    else { ipstats[ip_unknown]++; ipstats[ip_deliv]--; }
    if (bcast || i < nprots && !r) return;
    if (parts) { copy(q, h, hl); copy(q + hl, d, least(n, 8)); icmp_error(q, hl + 8, 3, i < nprots ? 3 : 2, 0, a->ip); }
    else icmp_error((vu8 *)h, hl + n, 3, i < nprots ? 3 : 2, 0, a->ip);
}

/** @brief A packet came. @param d it, whole @param bcast the card had it for
 *         several */
void ip_input(struct link *l, vu8 *d, vu32 n, int bcast)
{
    struct iphdr *h = (struct iphdr *)d;
    struct addr *a = 0;
    vu32 hl, len, i, p;
    vu8 type;
    ipstats[ip_in]++;
    hl = n >= 20 ? (h->verlen & 15) * 4u : 0;
    len = n >= 20 ? swap16(h->len) : 0;
    if (hl < 20 || hl > n || cksum_end(cksum(h, hl, 0)) != 0xFFFF || h->verlen >> 4 != 4 || len <= hl || len > n) { ipstats[ip_hdrerr]++; return; }
    type = addr_type(h->dst);
    if (l == &links[0]) {
        a = (h->dst & 0xFF) == 127 ? &addrs[0] : addr_of(h->dst);
        if (!a) for (i = 1; i < naddrs && !a; i++) if (addrs[i].valid) a = &addrs[i];
        if (type == A_LOCAL) bcast = 0;
    } else {
        /* the address it came for: its own, else the first there is on this card */
        if (type == A_LOCAL && (a = addr_of(h->dst)) != 0 && a->link != l && (h->dst & 0xFF) == 127) { ipstats[ip_addrerr]++; return; }
        if (!a && dhcp_addr && dhcp_addr->link == l && !dhcp_addr->valid) { a = dhcp_addr; if (type != A_BCAST) type = A_LOCAL; }
        for (i = 1; i < naddrs && !a; i++) if (addrs[i].link == l && addrs[i].valid) a = &addrs[i];
        if (!a) { ipstats[ip_addrerr]++; return; }
    }
    if (type == A_LOCAL && bcast) { ipstats[ip_hdrerr]++; return; }
    if (type == A_INVALID && h->dst) { ipstats[ip_addrerr]++; return; }
    if (type != A_LOCAL && type != A_BCAST && type != A_SNBCAST && type != A_MCAST) {
        ipstats[ip_addrerr]++;                          /* (we pass nothing on) */
        if (!bcast) icmp_error(d, len, 3, 1, 0, a->ip);
        return;
    }
    for (p = 20; p < hl && d[p]; ) {                    /* are the options in order? */
        if (d[p] == 1) { p++; continue; }
        if (p + 1 >= hl || d[p + 1] < 2 || p + d[p + 1] > hl) {
            ipstats[ip_hdrerr]++;
            if (!bcast) icmp_error(d, len, 12, 0, p, a->ip);
            return;
        }
        if ((d[p] == 0x83 || d[p] == 0x89) && d[p + 2] <= d[p + 1]) {   /* to go on from here */
            ipstats[ip_addrerr]++;
            if (!bcast) icmp_error(d, len, 3, 5, 0, a->ip);
            return;
        }
        p += d[p + 1];
    }
    bcast = type != A_LOCAL;
    if (h->frag & 0xFF3F) { piece(l, h, hl, d + hl, len - hl, bcast, a); return; }      /* (3FFFh in our order) */
    deliver(l, h, hl, d + hl, len - hl, bcast, a, 0);
}

/** @brief Every second: pieces too old, routes a redirect or a small MTU made. */
void ip_second(void)
{
    struct whole *w, *n;
    struct route *r;
    vu32 f, i;
    f = lock();
    for (w = wholes; w; w = n) {
        n = w->next;
        if (--w->left) continue;
        ipstats[ip_rfail]++;
        if (w->headn && !w->bcast) {
            vu8 q[68];
            vu32 k = w->headn, dst = w->dst;
            struct addr *a = addr_of(dst);
            copy(q, w->head, k);
            whole_drop(w);
            unlock(f);
            if (a) icmp_error(q, k, 11, 1, 0, a->ip);
            f = lock();
            n = wholes;                 /* (the list may be another) */
        } else whole_drop(w);
    }
    if (!(secs % 60)) for (i = 0; i < NHASH; i++) for (r = routes[i]; r; r = r->next)
        if (r->proto == 4 && secs - r->made > 600) {
            vu32 d = r->dest, g = r->gw;
            struct addr *a = r->a;
            unlock(f); route_del(d, ALLONES, g, a); f = lock();
            r = 0;
            break;
        }
    unlock(f);
}
