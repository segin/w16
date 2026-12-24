/**
 * @file udp.c
 * @brief VTCP.386: datagrams (ARCHITECTURE.md 12.33).
 */
#include "tcp.h"

/** @brief The client takes a datagram, or part of it. Locked, unlocked while
 *         the client is asked. @param a the address @param d the data @param n
 *  @return 1 if somebody took it */
static int deliver(struct addr *a, vu32 src, vu16 port, vu8 *d, vu32 n, vu8 bcast, IPOPT *o, vu32 f)
{
    struct dreq *q, **pq;
    ANYFN proc = a->ev[EV_DGRAM].proc;
    void *ctx = a->ev[EV_DGRAM].ctx;
    (void)bcast;
    for (pq = &a->rcvq; (q = *pq) != 0; pq = &q->next)
        if ((!q->ip || q->ip == src) && (!q->port || q->port == port)) break;
    if (q) {
        vu32 k;
        *pq = q->next;
        k = bufs_put(q->buf, 0, d, n < q->size ? n : q->size);
        info_fill(q->info, src, port);
        if (q->got) *q->got = k;
        later(q->done, q->ctx, T_OK, k);
        mfree(q);
        udpstats[us_in]++;
        return 1;
    }
    if (proc) {
        TADDR from;
        vu32 taken = 0, s;
        ERECV *e = 0;
        taddr(&from, src, port);
        udpstats[us_in]++;
        unlock(f);
        s = proc(ctx, TADDR_SIZE, &from, o ? (vu32)o->len : 0, o && o->len ? o->options : 0, R_COPY, n, n, &taken, d, &e);
        lock();
        if (s == T_MORE && e) {
            vu32 k = 0;
            if (taken < n) k = bufs_put(e->buf, 0, d + taken, n - taken < e->size ? n - taken : e->size);
            later(e->done, e->ctx, T_OK, k);
        }
        return 1;
    }
    return 0;
}

/** @brief IP has a datagram. @return not 0: nobody is at that port */
vu32 __cdecl udp_rcv(void *ctx, vu32 dest, vu32 src, vu32 local, RBUF *b, vu32 size, vu8 bcast, vu8 proto, IPOPT *o)
{
    struct udphdr h;
    struct addr *a, *next;
    vu32 n, f, any = 0, taken = 0;
    vu8 *d;
    (void)ctx; (void)proto;
    if (size < sizeof h || (ip.addrtype(src) & A_NOTONE && !(bcast && !src))) { udpstats[us_inerr]++; return 0; }
    rbuf_get(b, 0, (vu8 *)&h, sizeof h);
    stir(*(vu32 *)&h.len ^ src);
    n = swap16(h.len);
    if (n < sizeof h || n > size) { udpstats[us_inerr]++; return 0; }
    d = alloc(n + 4);
    if (!d) { udpstats[us_inerr]++; return 0; }
    rbuf_get(b, 0, d, n);
    if (h.sum && cksum_end(cksum(d, n, pseudo(src, dest, 17, n))) != 0xFFFF) { udpstats[us_inerr]++; mfree(d); return 0; }
    f = lock();
    /* one for a datagram to us: the address itself before "any"; all for a broadcast */
    for (a = addr_find(bcast ? local : dest, h.dport, 17, 0); a; a = next) {
        vu32 handle;
        any = 1;
        handle = a->handle;
        taken |= deliver(a, src, h.sport, d + sizeof h, n - sizeof h, bcast, o, f);
        if (!bcast) break;
        /* (the client may have closed addresses meanwhile: found again by its handle) */
        for (next = addrs; next && next->handle != handle; next = next->next) ;
        if (!next) break;
        next = addr_find(local, h.dport, 17, next);
    }
    if (!any && src) udpstats[us_noport]++;             /* (from nowhere, DHCP's: an error) */
    else if (!any || !taken) udpstats[us_inerr]++;
    work(f);
    mfree(d);
    return any || bcast ? 0 : IP_NOPORT;
}

/** @brief IP tells of an address that is gone (errors of datagrams nobody
 *         is told). */
void __cdecl udp_status(vu8 type, vu32 code, vu32 dest, vu32 src, vu32 from, vu32 param, void *data)
{
    (void)src; (void)from; (void)param; (void)data;
    if (type && code == IP_ADDR_DELETED) addr_deleted(dest);
}

/** @brief A TDI handle's address object. Locked. */
static struct addr *ao(vu32 handle)
{
    struct addr *a;
    for (a = addrs; a && a->handle != handle; a = a->next) ;
    return a && a->valid && a->proto == 17 ? a : 0;
}

/** @brief TDI: send a datagram. @param to where to @param n bytes */
vu32 __cdecl tdi_senddg(TREQ *r, TINFO *to, vu32 n, vu32 *sent, NBUF *b)
{
    struct addr *a;
    struct pkt *p;
    struct udphdr *h;
    RCE *rce = 0;
    IPOPT o;
    vu32 f, s, src, sum, dest;
    vu16 mss;
    vu8 type, dhcp;
    if (n > 0xFFF7) return T_TOOBIG;
    if (!to || !to->addr || to->addrlen < TADDR_SIZE - 8 || to->addr->type != 2 || to->addr->len < 14 || !to->addr->port) return T_BADADDR;
    dest = to->addr->ip;
    p = pkt_new(8, n);
    if (!p) return T_NOMEM;
    if (n) bufs_get(b, 0, pkt_data(p), n);
    f = lock();
    a = ao(r->handle);
    if (!a) { unlock(f); pkt_free(p); return T_ADDRINV; }
    o = a->opt; o.ttl = a->ttl;
    src = a->ip;
    if ((dest & 0xF0) == 0xE0) {        /* a multicast */
        o.ttl = a->mttl;
        if (a->mif) src = a->mif;
    }
    h = (struct udphdr *)pkt_hdr(p);
    h->sport = a->port; h->dport = to->addr->port; h->len = swap16((vu16)(n + 8)); h->sum = 0;
    s = a->xsum;
    dhcp = a->dhcp;                     /* (before there is an address) */
    if (dhcp) src = 0;
    unlock(f);
    if (!dhcp) {
        src = ip.openrce(dest, src, &rce, &type, &mss, &o);
        if (!src) { pkt_free(p); return T_UNREACH; }
    }
    if (s) {
        sum = ~cksum_end(cksum(h, n + 8, pseudo(src, dest, 17, n + 8))) & 0xFFFF;
        h->sum = sum ? (vu16)sum : 0xFFFF;
    }
    udpstats[us_out]++;
    if (ip.transmit(prot_udp, p, p->b, n + 8, dest, src, &o, rce) != IP_PENDING) pkt_free(p);
    if (rce) ip.closerce(rce);
    if (sent) *sent = n;
    f = lock();
    later(r->done, r->ctx, T_OK, n);
    work(f);
    return T_PENDING;
}

/** @brief TDI: receive one. @param from only from there @param back whose it was */
vu32 __cdecl tdi_recvdg(TREQ *r, TINFO *from, TINFO *back, vu32 n, vu32 *got, NBUF *b)
{
    struct dreq *q = alloc(sizeof *q), **pq;
    struct addr *a;
    vu32 f;
    if (!q) return T_NOMEM;
    if (from && from->addrlen && from->addr) {
        if (from->addr->type != 2 || from->addr->len < 14) { mfree(q); return T_BADADDR; }
        q->ip = from->addr->ip; q->port = from->addr->port;
    }
    q->info = back; q->buf = b; q->size = n; q->got = got; q->done = r->done; q->ctx = r->ctx;
    f = lock();
    if (!(a = ao(r->handle))) { unlock(f); mfree(q); return T_ADDRINV; }
    for (pq = &a->rcvq; *pq; pq = &(*pq)->next) ;
    *pq = q;
    unlock(f);
    return T_PENDING;
}
