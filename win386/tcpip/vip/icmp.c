/**
 * @file icmp.c
 * @brief VIP.386: ICMP, echoes for PING, groups by IGMP version 1
 * (ARCHITECTURE.md 12.33).
 */
#include "ip.h"

#define ECHOID 0x1601
/** which counter a type is: icmpin[], icmpout[] */
enum { ic_msgs, ic_errors, ic_unreach, ic_time, ic_param, ic_quench, ic_redirect, ic_echo, ic_echorep, ic_stamp, ic_stamprep, ic_mask, ic_maskrep };

static struct echo *echoes;
static vu16 echoseq;

/** @brief An echo is over: its waiter goes on. @param st how it went */
static void over(struct echo *e, vu32 st)
{
    struct vregs r;
    if (e->done) return;
    e->status = st; e->done = 1;
    zero(&r, sizeof r); r.eax = e->sem;
    vmm_signal_sem(&r);
}
/** @brief Count a message. */
static void count(vu32 *c, vu32 type)
{
    static const vu8 which[19] = { ic_echorep, 0, 0, ic_unreach, ic_quench, ic_redirect, 0, 0, ic_echo, 0, 0, ic_time, ic_param,
                                   ic_stamp, ic_stamprep, 0, 0, ic_mask, ic_maskrep };
    c[ic_msgs]++;
    if (type < 19 && which[type]) c[which[type]]++;
}

/** @brief Tell a packet's sender what is wrong with it. @param packet its IP
 *         header and at least 8 bytes behind @param n bytes there are
 *  @param param for 12: where @param from our address */
void icmp_error(vu8 *packet, vu32 n, vu32 type, vu32 code, vu32 param, vu32 from)
{
    struct iphdr *h = (struct iphdr *)packet;
    vu8 m[8 + 68];
    vu32 hl = (h->verlen & 15) * 4u, k = hl + 8;
    IPOPT o;
    if (addr_type(h->src) & 1 || !h->src || addr_type(h->dst) & 1 || swap16(h->frag) & 0x1FFF) return;
    if (k > n) k = n;
    if (h->proto == 1 && packet[hl] != 8 && packet[hl] != 0 && packet[hl] != 13 && packet[hl] != 17) return;
    zero(m, 8);
    m[0] = (vu8)type; m[1] = (vu8)code; if (type == 12) m[4] = (vu8)param;
    copy(m + 8, packet, k);
    *(vu16 *)(m + 2) = sum16(m, k + 8);
    count(icmpout, type);
    zero(&o, sizeof o); o.ttl = (vu8)set_ttl;
    ip_send(1, m, k + 8, h->src, from, &o);
}

/** @brief An error about a packet of ours. @param d the message */
static void about(vu32 src, vu8 *d, vu32 n)
{
    static const vu16 unreach[6] = { S_NET, S_HOST, S_PROT, S_PORT, S_SPECMTU, S_BADROUTE };
    struct iphdr *q = (struct iphdr *)(d + 8);
    struct echo *e;
    struct route *r;
    struct addr *a;
    vu32 hl, code, param = *(vu32 *)(d + 4), f;
    if (n < 8 + 28) return;
    hl = (q->verlen & 15) * 4u;
    if (hl < 20 || n < 8 + hl + 8 || !(a = addr_of(q->src))) return;
    code = d[0] == 3 ? (d[1] < 6 ? unreach[d[1]] : S_HOST) : d[0] == 4 ? S_QUENCH : d[0] == 11 ? (d[1] ? S_REASM : S_TTL) : S_PARAM;
    if (code == S_SPECMTU) {
        static const vu16 steps[] = { 32000, 17914, 8166, 4352, 2002, 1492, 1006, 508, 296, 68, 0 };
        vu32 mtu = (vu32)d[6] << 8 | d[7], len = swap16(q->len), i;
        if (!set_pmtu) return;
        if (mtu < 68 || mtu >= len) { for (i = 0; steps[i] && steps[i] >= len; i++) ; mtu = steps[i]; }
        if (mtu < 68) return;
        param = mtu - 20;
        r = route_find(q->dst, a);
        if (r && r->mtu > param) {
            if (r->mask != ALLONES || r->proto != 4) r = route_add(q->dst, ALLONES, r->gw, r->a, r->metric, 4);
            if (r) { r->mtu = param; f = lock(); rce_stale(); unlock(f); }
        }
    }
    if (q->proto == 1) {                                /* an echo of ours */
        struct icmphdr *i = (struct icmphdr *)((vu8 *)q + hl);
        if (i->type != 8 || i->id != ECHOID) return;
        f = lock();
        for (e = echoes; e && e->seq != i->seq; e = e->next) ;
        if (e && !e->done) { e->from = src; e->told = 1; e->rtt = now_ms() - e->sent; over(e, code); }
        unlock(f);
        return;
    }
    tell(0, code, q->dst, q->src, src, param, (vu8 *)q + hl, q->proto);
}

/** @brief A better way, says a gateway. */
static void redirect(struct addr *a, vu32 src, vu8 *d, vu32 n)
{
    struct iphdr *q = (struct iphdr *)(d + 8);
    struct route *r;
    vu32 gw = *(vu32 *)(d + 4);
    if (n < 8 + 28 || !gw || (gw & 0xFF) == 127 || addr_type(gw) != A_REMOTE || !a->valid || (gw ^ a->ip) & a->mask) return;
    r = route_find(q->dst, addr_of(q->src));
    if (!r || !r->gw || r->gw != src || r->gw == gw) return;
    route_add(q->dst, ALLONES, gw, r->a, 1, 4);
}

/** @brief A message came. @param opt the header's options */
void icmp_input(struct addr *a, vu32 dest, vu32 src, vu8 *d, vu32 n, int bcast, vu8 ttl, vu8 tos, vu8 *opt, vu32 optlen)
{
    struct icmphdr *h = (struct icmphdr *)d;
    struct echo *e;
    vu8 *m;
    vu32 f;
    IPOPT o;
    if (n < 8 || cksum_end(cksum(d, n, 0)) != 0xFFFF) { icmpin[ic_msgs]++; icmpin[ic_errors]++; return; }
    count(icmpin, h->type);
    if (bcast) return;                  /* (no answers to what everybody hears) */
    zero(&o, sizeof o); o.ttl = (vu8)set_ttl; o.tos = tos;
    switch (h->type) {
    case 8:
        if (!(m = alloc(n))) return;
        copy(m, d, n); m[0] = 0; m[2] = m[3] = 0;
        *(vu16 *)(m + 2) = sum16(m, n);
        o.flags = ((struct iphdr *)(opt - 20))->frag & 0x40 ? F_DF : 0;
        count(icmpout, 0);
        ip_send(1, m, n, src, dest, &o);
        mfree(m);
        break;
    case 17: {
        vu8 x[12];
        if (n < 8) return;
        copy(x, d, 8); x[0] = 18; x[1] = x[2] = x[3] = 0; *(vu32 *)(x + 8) = a->mask;
        *(vu16 *)(x + 2) = sum16(x, 12);
        count(icmpout, 18);
        ip_send(1, x, 12, src, dest, &o);
        break; }
    case 0:
        if (h->id != ECHOID) return;
        m = n > 8 ? alloc(n - 8) : 0;
        if (m) copy(m, d + 8, n - 8);
        f = lock();
        for (e = echoes; e && e->seq != h->seq; e = e->next) ;
        if (e && !e->done) {
            e->from = src; e->rtt = now_ms() - e->sent; e->ttl = ttl; e->tos = tos; e->n = n - 8; e->data = m; m = 0;
            e->optlen = optlen; copy(e->opt, opt, optlen);
            over(e, OK);
        }
        unlock(f);
        mfree(m);
        break;
    case 3: case 4: case 11: case 12: about(src, d, n); break;
    case 5: redirect(a, src, d, n); break;
    }
}

/** @brief An echo, waited for. @param e to be filled @param ms patience
 *  @return OK or why not */
vu32 echo(struct echo *e, vu32 dest, vu32 ms, const vu8 *data, vu32 n, IPOPT *o)
{
    struct echo **pe;
    struct icmphdr *h;
    struct vregs r;
    vu32 f, st;
    vu8 kind = addr_type(dest);
    if (kind & 1) return kind == A_INVALID ? S_BADREQ + 7 : S_HOST;     /* (2B0Ah: no such destination) */
    if (n > 0xFFFF - 100) return S_TOOBIG;
    if (!(h = alloc(n + 8))) return S_NOMEM;
    zero(&r, sizeof r); vmm_create_sem(&r);
    if (r.eflags & VF_CF) { mfree(h); return S_NOMEM; }
    e->sem = r.eax;
    h->type = 8; h->id = ECHOID;
    copy(h + 1, data, n);
    f = lock();
    e->seq = ++echoseq; h->seq = e->seq;
    e->sent = now_ms(); e->due = e->sent + ms; e->from = dest;
    e->next = echoes; echoes = e;
    unlock(f);
    h->sum = sum16(h, n + 8);
    count(icmpout, 8);
    st = ip_send(1, h, n + 8, dest, 0, o);
    mfree(h);
    if (st == OK) {
        r.eax = e->sem; r.ecx = 5;      /* (interrupts go on: Block_Svc_Ints, Block_Enable_Ints) */
        vmm_wait_sem(&r);
        st = e->status;
    }
    f = lock();
    for (pe = &echoes; *pe && *pe != e; pe = &(*pe)->next) ;
    if (*pe) *pe = e->next;
    e->done = 1;
    unlock(f);
    r.eax = e->sem; vmm_destroy_sem(&r);
    return st;
}

/* ---- groups ---- */

/** @brief Say that we are in a group. */
static void report(struct addr *a, vu32 group)
{
    vu8 m[8];
    IPOPT o;
    zero(&o, sizeof o); o.ttl = 1;
    m[0] = 0x12; m[1] = m[2] = m[3] = 0; *(vu32 *)(m + 4) = group;
    *(vu16 *)(m + 2) = sum16(m, 8);
    ip_send(2, m, 8, group, a->ip, &o);
}
/** @brief Is anybody on this card in a group? */
int in_group(struct link *l, vu32 which)
{
    vu32 i;
    struct group *g;
    for (i = 1; i < naddrs; i++) if (addrs[i].link == l) for (g = addrs[i].groups; g; g = g->next) if (g->ip == which) return 1;
    return 0;
}
/** @brief Join a group, or leave it. @param ifaddr our address there, 0 any
 *  @return OK or S_... */
vu32 __cdecl set_mcast(vu32 group, vu32 ifaddr, vu32 add)
{
    struct addr *a = 0;
    struct group *g, **pg;
    vu32 i, f;
    if ((group & 0xF0) != 0xE0 || (ifaddr & 0xFF) == 127 || !set_igmp) return S_BADREQ;
    for (i = 1; i < naddrs && !a; i++) if (addrs[i].valid && (!ifaddr || addrs[i].ip == ifaddr)) a = &addrs[i];
    if (!a) return S_BADREQ;
    f = lock();
    for (pg = &a->groups; (g = *pg) != 0 && g->ip != group; pg = &g->next) ;
    if (add) {
        if (g) { g->refs++; unlock(f); return OK; }
        if (!(g = alloc(sizeof *g))) { unlock(f); return S_NOMEM; }
        g->ip = group; g->refs = 1; g->next = a->groups; a->groups = g;
        if (group != ALLHOSTS && set_igmp == 2) g->timer = 1 + now_ms() / 55 % 20;
        unlock(f);
        link_groups(a->link);
        if (group != ALLHOSTS && set_igmp == 2) report(a, group);
        return OK;
    }
    if (!g) { unlock(f); return S_BADREQ; }
    if (--g->refs) { unlock(f); return OK; }
    *pg = g->next;
    unlock(f);
    mfree(g);
    link_groups(a->link);
    return OK;
}
/** @brief An address goes: out of all its groups. */
void leave_all(struct addr *a)
{
    struct group *g;
    vu32 f;
    for (;;) {
        f = lock();
        if ((g = a->groups) != 0) a->groups = g->next;
        unlock(f);
        if (!g) break;
        mfree(g);
    }
    link_groups(a->link);
}
/** @brief IGMP: a router asks who is in what (11h), somebody else is in the
 *         same (12h). */
void igmp_input(struct addr *a, vu32 src, vu8 *d, vu32 n)
{
    struct group *g;
    vu32 f;
    if (n < 8 || addr_of(src) ||        /* (our own, by the loopback) */
        set_igmp != 2 || cksum_end(cksum(d, n, 0)) != 0xFFFF) return;
    f = lock();
    for (g = a->groups; g; g = g->next) {
        if (d[0] == 0x11 && g->ip != ALLHOSTS && !g->timer) g->timer = 1 + (now_ms() / 55 + (g->ip >> 24)) % 20;
        if (d[0] == 0x12 && *(vu32 *)(d + 4) == g->ip) g->timer = 0;
    }
    unlock(f);
}
/** @brief Every 500 ms: reports that are due, echoes that nobody answered. */
void icmp_tick(void)
{
    struct echo *e;
    struct group *g;
    vu32 f, i, now = now_ms(), due;
    f = lock();
    for (e = echoes; e; e = e->next) if (!e->done && (int)(now - e->due) >= 0) over(e, S_TIMEOUT);
    unlock(f);
    for (i = 1; i < naddrs; i++) for (;;) {
        due = 0;
        f = lock();
        for (g = addrs[i].groups; g && !due; g = g->next) if (g->timer == 1) { g->timer = 0; due = g->ip; }
        if (!due) for (g = addrs[i].groups; g; g = g->next) if (g->timer) g->timer--;
        unlock(f);
        if (!due) break;
        report(&addrs[i], due);
    }
}
