/**
 * @file query.c
 * @brief VIP.386: what NETSTAT, ARP, ROUTE, IPCONFIG and DHCP ask and set: the
 * MIB's tables (ARCHITECTURE.md 12.33). Numbers are the machine's, addresses
 * the network's.
 */
#include "ip.h"

/** where an answer goes: a client's buffers, so many bytes at most */
struct out { NBUF *b; vu32 at, room; };

/** @brief More of an answer. @return 0: it does not fit */
static int put(struct out *o, const void *p, vu32 n)
{
    const vu8 *s = p;
    vu32 at = o->at, k;
    NBUF *b;
    if (o->at + n > o->room) return 0;
    o->at += n;
    for (b = o->b; b && n; b = b->next) {
        if (at >= b->size) { at -= b->size; continue; }
        k = b->size - at; if (k > n) k = n;
        copy(b->data + at, s, k); s += k; n -= k; at = 0;
    }
    return 1;
}

/** @brief The things there are to ask of. @param list pairs (kind, which)
 *  @param count how many there are, then with ours */
vu32 __cdecl ip_getelist(vu32 *list, vu32 *count)
{
    vu32 n = *count, i;
    list[n * 2] = 0x301; list[n * 2 + 1] = 0; n++;
    list[n * 2] = 0x380; list[n * 2 + 1] = 0; n++;
    for (i = 0; i < nlinks && n < 31; i++) {
        list[n * 2] = 0x200; list[n * 2 + 1] = i; n++;
        if (i && n < 32) { list[n * 2] = 0x280; list[n * 2 + 1] = i; n++; }
    }
    *count = n;
    return 1;
}

/** @brief A route as the MIB has it, 12 numbers. */
static void routerec(struct route *r, vu32 *w)
{
    w[0] = r->dest; w[1] = (vu32)(r->a->link - links) + 1; w[2] = r->metric; w[3] = w[4] = w[5] = ALLONES;
    w[6] = r->gw ? r->gw : r->a->ip; w[7] = r->gw ? 4 : 3; w[8] = r->proto; w[9] = secs - r->made; w[10] = r->mask; w[11] = ALLONES;
}

/** @brief Ask. @param size room, then how much there is @param ctx 16 bytes:
 *         where a long table goes on, 0 at its start */
vu32 __cdecl ip_query(TID *id, NBUF *b, vu32 *size, void *ctx)
{
    struct out o;
    vu32 *go = ctx, w[26], i, j, k = 0, at = go ? go[0] : 0, f, res = OK;
    struct link *l = 0;
    o.b = b; o.at = 0; o.room = *size;
    *size = 0;
    if (id->entity == 0x200 && id->instance < nlinks) l = &links[id->instance];
    else if (id->entity == 0x280 && id->instance && id->instance < nlinks) l = &links[id->instance];
    else if (id->entity != 0x301 && id->entity != 0x380 || id->instance) return T_REQUEST;
    if (id->class == 0x100) {
        if (id->type != 0x100 || id->id != 1) return T_PARAM;
        w[0] = id->entity == 0x200 ? 0x202 : id->entity == 0x301 ? 0x303 : id->entity;
        return put(&o, w, 4) ? OK : T_SMALL;            /* (the size stays 0: Microsoft's way) */
    }
    if (id->type != 0x100) return T_PARAM;
    if (id->class == 0x300 && id->entity == 0x280) {    /* addresses we answer for: none */
        if (id->id == 1) { w[0] = 0; if (!put(&o, w, 4)) return T_SMALL; *size = o.at; return OK; }
        return id->id == 0x101 ? OK : T_PARAM;
    }
    if (id->class != 0x200) return T_PARAM;
    if (id->id == 1) {
        if (id->entity == 0x380) {
            if (o.room < 104) return T_SMALL;
            put(&o, icmpin, 52); put(&o, icmpout, 52);
        } else if (id->entity == 0x301) {
            if (o.room < 92) return T_SMALL;
            ipstats[ip_nif] = nlinks; ipstats[ip_naddr] = naddrs; ipstats[ip_nroute] = 0;  /* (DHCP goes by it) */
            for (i = 0; i < NHASH; i++) { struct route *r; for (r = routes[i]; r; r = r->next) ipstats[ip_nroute]++; }
            put(&o, ipstats, 92);
        } else if (id->entity == 0x280) {
            struct arp *a;
            if (o.room < 8) return T_SMALL;
            w[0] = 0; w[1] = (vu32)(l - links) + 1;
            f = lock(); for (i = 0; i < NHASH; i++) for (a = l->arps[i]; a; a = a->next) w[0]++; unlock(f);
            put(&o, w, 8);
        } else {                                        /* an interface: 92 bytes, its name behind them */
            if (o.room < 92) return T_SMALL;
            zero(w, sizeof w);
            w[0] = (vu32)(l - links) + 1; w[1] = l->bind ? 6 : 24; w[2] = l->mtu + 20; w[3] = l->speed; w[4] = l->bind ? 6 : 0;
            copy(&w[5], l->mac, 6); w[7] = l->admin; w[8] = l->oper; w[9] = 0;
            copy(&w[10], &l->st, sizeof l->st);         /* in: bytes, one, several, dropped, wrong, unknown; out the same */
            w[21] = 0; w[22] = l->descrlen;
            put(&o, w, 92);
            if (l->descrlen && !put(&o, l->descr, l->descrlen)) res = T_OVERFLOW;
        }
        *size = o.at;
        return res;
    }
    f = lock();
    if (id->entity == 0x301 && id->id == 0x101) {       /* routes */
        struct route *r;
        for (i = 0; i < NHASH && res == OK; i++) for (r = routes[i]; r; r = r->next) {
            if (k++ < at) continue;
            routerec(r, w);
            if (!put(&o, w, 48)) { res = T_OVERFLOW; k--; break; }
        }
    } else if (id->entity == 0x301 && id->id == 0x102) {        /* our addresses, the cards' first */
        for (j = 1; j <= naddrs; j++) {
            struct addr *a = &addrs[j == naddrs ? 0 : j];
            if (k++ < at) continue;
            w[0] = a->ip; w[1] = (vu32)(a->link - links) + 1; w[2] = a->mask; w[3] = !a->zerobcast; w[4] = 0xFFFF; w[5] = a->context;
            if (!put(&o, w, 24)) { res = T_OVERFLOW; k--; break; }
        }
    } else if (id->entity == 0x301 && id->id == 0x103) {        /* the card of one of them */
        struct addr *a = go ? addr_of(go[0]) : 0;
        if (!a) { unlock(f); return T_PARAM; }
        w[0] = 0; w[1] = a->mtu; w[2] = a->link->speed; w[3] = a->link->bind ? 6 : 0;
        if (!put(&o, w, 16) || !put(&o, a->link->mac, w[3])) { unlock(f); return T_SMALL; }
        unlock(f);
        *size = o.at;
        return OK;
    } else if (id->entity == 0x280 && id->id == 0x101) {        /* neighbours */
        struct arp *a;
        for (i = 0; i < NHASH && res == OK; i++) for (a = l->arps[i]; a; a = a->next) {
            if (k++ < at) continue;
            zero(w, 24);
            w[0] = (vu32)(l - links) + 1; w[1] = 6; copy(&w[2], a->mac, 6); w[4] = a->ip; w[5] = a->state == 2 ? 4 : a->state ? 3 : 2;
            if (!put(&o, w, 24)) { res = T_OVERFLOW; k--; break; }
        }
    } else { unlock(f); return T_PARAM; }
    unlock(f);
    if (go) go[0] = k;
    *size = o.at;
    return res;
}

/** @brief Set: a route, a neighbour, what an interface is to do. */
vu32 __cdecl ip_set(TID *id, void *buf, vu32 size)
{
    vu32 *w = buf, f, i;
    struct link *l;
    if (id->entity == 0x301) {
        if (id->instance) return T_REQUEST;
        if (id->class != 0x200 || id->type != 0x100) return T_PARAM;
        if (id->id == 1) {
            if (size < 8 || w[0] != 1 && w[0] != 2 || w[1] > 255) return T_PARAM;
            if (w[0] == 1) return T_REQUEST;            /* (to pass packets on is not in here) */
            if (w[1]) { set_ttl = w[1]; ipstats[ip_ttl] = w[1]; }
            return OK;
        }
        if (id->id == 0x16D) {                          /* w16's own: an address's largest packet (VDHCP) */
            struct addr *a;
            if (size < 8 || !(a = addr_of(w[0])) || w[1] < 68) return T_PARAM;
            a->mtu = w[1] - 20 > a->link->mtu ? a->link->mtu : w[1] - 20;
            f = lock();
            for (i = 0; i < NHASH; i++) { struct route *r; for (r = routes[i]; r; r = r->next) if (r->a == a) r->mtu = a->mtu; }
            unlock(f);
            return OK;
        }
        if (id->id == 0x101) {
            struct addr *a = 0;
            vu32 gw, m;
            if (size < 48) return T_PARAM;
            m = w[10]; gw = w[6];
            /* a card's own routes stay: ROUTE -f asks for all to go (as Microsoft's) */
            if (w[7] == 2 && route_own(w[0], m, gw)) return T_PARAM;
            if (w[7] == 2) return route_del(w[0], m, w[7] == 2 && addr_of(gw) ? 0 : gw, 0) ? OK : T_PARAM;
            if (w[7] != 3 && w[7] != 4 || w[0] & ~m) return T_PARAM;
            if (!w[1] || w[1] > nlinks) return T_PARAM;
            /* by way of which of our addresses: the one whose network the gateway is in */
            for (i = 0; i < naddrs; i++) if (addrs[i].valid && addrs[i].link == &links[w[1] - 1]
                && (!a || !((addrs[i].ip ^ gw) & addrs[i].mask))) a = &addrs[i];
            if (!a) return T_PARAM;
            if (addr_of(gw)) gw = 0;
            else if (addr_type(gw) != A_REMOTE) return T_PARAM;
            return route_add(w[0], m, gw, a, w[2], w[8] ? w[8] : 3) ? OK : 1;
        }
        return T_PARAM;
    }
    if (id->entity == 0x280 && id->instance && id->instance < nlinks) {
        struct arp *a, **pa;
        l = &links[id->instance];
        if (id->class == 0x300) return T_PARAM;
        if (id->class != 0x200 || id->type != 0x100 || id->id != 0x101 || size < 24) return T_PARAM;
        f = lock();
        for (pa = &l->arps[w[4] >> 24 & 31]; (a = *pa) != 0 && a->ip != w[4]; pa = &a->next) ;
        if (w[5] == 2) {
            if (!a) { unlock(f); return T_PARAM; }
            *pa = a->next;
            if (a->held) pkt_free(a->held);
            mfree(a);
        } else {
            struct pkt *p;
            if (w[1] != 6 || addr_type(w[4]) & 1) { unlock(f); return T_PARAM; }
            if (!a) {
                if (!(a = alloc(sizeof *a))) { unlock(f); return 1; }
                a->ip = w[4]; *pa = a;
            }
            copy(a->mac, &w[2], 6); a->state = w[5] == 4 ? 2 : 1; a->made = a->used = secs;
            p = a->held; a->held = 0;
            unlock(f);
            if (p) arp_out(p);
            return OK;
        }
        unlock(f);
        return OK;
    }
    if (id->entity == 0x200 && id->instance < nlinks) {
        if (id->class != 0x200 || id->type != 0x100 || id->id != 1 || size < 32) return T_PARAM;
        if (w[7] < 1 || w[7] > 3) return T_PARAM;
        l = &links[id->instance];
        l->admin = w[7]; l->oper = w[7] == 1 ? 1 : 2;
        return OK;
    }
    return T_REQUEST;
}
