/**
 * @file dhcp.c
 * @brief VDHCP.386: the protocol (RFC 2131, 2132; ARCHITECTURE.md 12.33).
 * Beyond Microsoft's: more options asked for, and all that come kept; long
 * options in parts (RFC 3396) and in the sname and file fields; classless
 * static routes (RFC 3442); two messages instead of four when the server can
 * (RFC 4039).
 */
#include "dhcp.h"

/* the fixed part, then the magic number and the options */
#define P_OPTS 240
static const vu8 magic[4] = { 0x63, 0x82, 0x53, 0x63 };
/* what we ask for; 121 has to come before 3 and 33 (RFC 3442) */
static const vu8 wishes[] = { O_MASK, O_CLASSLESS, O_MSCLASSLESS, O_STATIC, O_ROUTER, O_DOMAIN, O_DNS, 44, 46, 47, 28, O_VENDOR,
    O_TTL, O_MTU, 2, 42, 119 };

/* ---- options ---- */

/** @brief An option the server gave. @param len its length @return its data, 0: none */
const vu8 *opt_find(struct nic *n, vu32 tag, vu32 *len)
{
    vu32 i, k;
    for (i = 0; i + 3 <= n->optn; i += 3 + k) {
        k = *(vu16 *)(n->opts + i + 1);
        if (n->opts[i] == tag) { *len = k; return n->opts + i + 3; }
    }
    *len = 0;
    return 0;
}
/** @brief Keep an option in place of an old one. @return 0: no room */
int opt_set(struct nic *n, vu32 tag, const vu8 *d, vu32 len)
{
    vu32 i, k;
    if (!n->opts && !(n->opts = alloc(OPTROOM))) return 0;
    for (i = 0; i + 3 <= n->optn; i += 3 + k) {
        k = *(vu16 *)(n->opts + i + 1);
        if (n->opts[i] == tag) {
            copy(n->opts + i, n->opts + i + 3 + k, n->optn - i - 3 - k);
            n->optn -= 3 + k;
            break;
        }
    }
    if (n->optn + 3 + len > OPTROOM) return 0;
    n->opts[n->optn] = (vu8)tag; *(vu16 *)(n->opts + n->optn + 1) = (vu16)len;
    copy(n->opts + n->optn + 3, d, len);
    n->optn += 3 + len;
    return 1;
}

/** @brief One area of a packet's options searched. @param to an option's
 *         parts one behind the other, or 0 @return how many bytes it has */
static vu32 area(const vu8 *p, vu32 n, vu32 tag, vu8 *to, vu32 room, vu32 have, int *found)
{
    vu32 i = 0, k;
    while (i < n && p[i] != 255) {
        if (!p[i]) { i++; continue; }
        if (i + 2 > n || i + 2 + (k = p[i + 1]) > n) break;
        if (p[i] == tag) {
            *found = 1;
            if (have + k <= room) { copy(to + have, p + i + 2, k); have += k; }
        }
        i += 2 + k;
    }
    return have;
}
/** @brief An option of a packet. @param to room for it @return its length,
 *         -1: it is not there */
static int option(struct rx *r, vu32 tag, void *to, vu32 room)
{
    vu8 over = 0;
    int found = 0;
    vu32 n;
    area(r->d + P_OPTS, r->n - P_OPTS, O_OVERLOAD, &over, 1, 0, &found);
    found = 0;
    n = area(r->d + P_OPTS, r->n - P_OPTS, tag, to, room, 0, &found);
    if (over & 1) n = area(r->d + 108, 128, tag, to, room, n, &found);
    if (over & 2) n = area(r->d + 44, 64, tag, to, room, n, &found);
    return found ? (int)n : -1;
}
/** @brief One of four bytes, as it is in the packet. @param def if there is none */
static vu32 four(struct rx *r, vu32 tag, vu32 def)
{
    vu32 v = 0;
    return option(r, tag, &v, 4) == 4 ? v : def;
}
static vu32 four_number(struct rx *r, vu32 tag, vu32 def)
{
    vu32 v = 0;
    return option(r, tag, &v, 4) == 4 ? swap32(v) : def;
}

/* ---- sending ---- */

static vu8 out[600];

static vu8 *put(vu8 *p, vu32 tag, const void *d, vu32 n)
{
    *p++ = (vu8)tag; *p++ = (vu8)n;
    copy(p, d, n);
    return p + n;
}
/** @brief Send a message for a card in the state it is in. @param type M_... */
static void send(struct nic *n, vu32 type)
{
    vu8 *p = out + P_OPTS, b[17];
    vu32 to = ALLONES, s = (halves - n->since) / 2, len;
    vu8 t = (vu8)type;
    static const vu8 vendor[4] = { 0x37, 2, 0, 0 };
    static const vu16 maxsize = 0xC005;                 /* 1472, in the network's order */
    zero(out, sizeof out);
    out[0] = 1; out[1] = n->hwtype; out[2] = n->hwlen;
    *(vu32 *)(out + 4) = n->xid;
    *(vu16 *)(out + 8) = swap16((vu16)(s > 0xFFFF ? 0xFFFF : s));
    copy(out + 28, n->hw, n->hwlen);
    copy(out + 236, magic, 4);
    p = put(p, O_TYPE, &t, 1);
    b[0] = n->hwtype; copy(b + 1, n->hw, n->hwlen);
    p = put(p, O_ID, b, n->hwlen + 1u);
    if (type == M_RELEASE) {
        *(vu32 *)(out + 12) = n->ip;
        p = put(p, O_SERVER, &n->server, 4);
        if (n->server) to = n->server;
    } else {
        if (type == M_DISCOVER) {
            if (n->wanted) p = put(p, O_WANTED, &n->wanted, 4);
            p = put(p, O_RAPID, 0, 0);
        } else if (n->state == N_REQUESTING) {
            p = put(p, O_WANTED, &n->offer, 4);
            p = put(p, O_SERVER, &n->offerfrom, 4);
        } else if (n->state == N_REBOOTING) p = put(p, O_WANTED, &n->ip, 4);
        else {                                          /* renewing: from its server, later from any */
            *(vu32 *)(out + 12) = n->ip;
            if (clock() < n->t2 && n->server) to = n->server;
        }
        p = put(p, O_MAXSIZE, &maxsize, 2);
        for (len = 0; hostname[len]; len++) ;
        if (len) p = put(p, O_NAME, hostname, len);
        p = put(p, O_LIST, wishes, sizeof wishes);
        if (type == M_REQUEST) p = put(p, O_VENDOR, vendor, sizeof vendor);
    }
    *p++ = 255;
    len = (vu32)(p - out);
    sock_send(n, to, out, len < 300 ? 300 : len);
}
/** @brief Half seconds to wait for an answer: 4, 8, 16... seconds, give or
 *         take one, so that a room full of computers does not ask in step. */
static vu32 patience(vu32 tries) { return (8u << (tries > 3 ? 3 : tries)) - 2 + chance() % 5; }

/* ---- what a card goes through ---- */

/** @brief Whoever waits for the card goes on. @param r R_... */
static void result(struct nic *n, vu32 r)
{
    n->result = r;
    if (n->waiting) { n->waiting = 0; n->block[0] = r; n->block[1] = 1; }
}
/** @brief Only one card at a time can send without an address (VIP has room
 *         for one): is it another's turn? */
static int others_turn(struct nic *n)
{
    vu32 i;
    for (i = 0; i < nnics; i++) if (&nics[i] != n && nics[i].state >= N_SELECTING && nics[i].state <= N_REBOOTING) return 1;
    return 0;
}
/** @brief The next number that names what belongs together. */
static void fresh(struct nic *n) { n->xid = chance() ^ *(vu32 *)(n->hw + 2); n->since = halves; n->tries = 0; }

/** @brief Its address is gone. */
static void unbind(struct nic *n)
{
    vu32 old = n->ip;
    if (n->up) {
        sock_close(n);
        n->up = 0;
        set_address(n, 0, 0);
        notify(n, old, 0, 0);
    }
    n->ip = n->lease = 0; n->dirty = 1;
}
/** @brief No luck. @param r R_... @param s half seconds until the next try */
static void giveup(struct nic *n, vu32 r, vu32 s)
{
    sock_close(n);
    n->state = N_IDLE; n->wait = s;
    if (!n->first) {
        n->first = 1;
        tell("No DHCP server gave this computer a network address (TCP/IP). It goes on asking every five minutes.  "
             "Show such messages in future?");
    }
    result(n, r);
}
/** @brief Look for a server. */
static void discover(struct nic *n)
{
    if (others_turn(n)) { n->state = N_WAIT; n->wait = 1; return; }
    fresh(n);
    n->offer = 0;
    n->state = N_SELECTING;
    if (!sock_open(n, 0)) { giveup(n, R_TIMEOUT, 600); return; }
    send(n, M_DISCOVER);
    n->wait = patience(0);
}
/** @brief Half seconds until a time on the clock, not less than so many
 *         seconds. */
static vu32 until(vu32 when, vu32 least)
{
    vu32 now = clock(), s = when > now ? when - now : 0;
    if (when == FOREVER) return FOREVER;
    if (s < least) s = least;
    return s > 0x7FFFFFF0 / 2 ? 0x7FFFFFF0 : s * 2;
}
/** @brief The card has its address: tell VIP and the others.
 *  @return 0: VIP does not take it */
static int bind(struct nic *n)
{
    vu32 ip = n->ip, r = 1;
    sock_close(n);
    if (!n->up) {
        r = set_address(n, ip, n->mask);
        if (r) { n->up = 1; notify(n, 0, ip, n->mask); }
    }
    if (!r) { n->ip = 0; giveup(n, R_REFUSED, 600); return 0; }
    set_routes(n);
    n->state = N_BOUND; n->wanted = ip; n->stopped = 0;
    if (n->first) {
        n->first = 0;
        tell("A DHCP server gave this computer a network address (TCP/IP): the network can be used now.  "
             "Show such messages in future?");
    }
    n->wait = until(n->t1, 5);
    result(n, R_OK);
    return 1;
}
/** @brief The mask of an address's class. */
static vu32 classmask(vu32 a) { return !(a & 0x80) ? 0xFF : !(a & 0x40) ? 0xFFFF : 0xFFFFFF; }

/** @brief The server agreed. @param r its message */
static void agreed(struct nic *n, struct rx *r)
{
    static vu8 b[OPTROOM];
    vu32 ip = *(vu32 *)(r->d + 16), mask, t, now = clock(), s, tag;
    int k;
    if (!ip) ip = n->ip;
    if (!ip) return;
    mask = four(r, O_MASK, classmask(ip));
    if (n->up && (ip != n->ip || mask != n->mask)) unbind(n);
    n->ip = ip; n->mask = mask;
    n->server = four(r, O_SERVER, r->from);
    n->lease = four_number(r, O_LEASE, 3600);
    n->got = now;
    if (n->lease == FOREVER) n->t1 = n->t2 = n->ends = FOREVER;
    else {
        vu32 t1, t2;
        s = n->lease > 0x3FFFFFFF ? 0x3FFFFFFF : n->lease;
        t2 = four_number(r, O_T2, 0); if (!t2 || t2 > s) t2 = s - s / 8;
        t1 = four_number(r, O_T1, 0); if (!t1 || t1 > t2) t1 = s / 2 < t2 ? s / 2 : t2;
        n->t1 = now + t1; n->t2 = now + t2; n->ends = now + s;
    }
    /* all that is not about the lease is kept, for whoever asks */
    n->optn = 0;
    for (tag = 1; tag < 255; tag++) {
        if (tag >= O_WANTED && tag <= O_ID && tag != 60 || tag == O_RAPID || tag == 82) continue;
        k = option(r, tag, b, sizeof b);
        if (k > 0) opt_set(n, tag, b, (vu32)k);
    }
    if (!opt_find(n, O_MASK, &t)) opt_set(n, O_MASK, (vu8 *)&mask, 4);
    n->dirty = 1;
    bind(n);
}
/** @brief Ask for what was offered. */
static void request(struct nic *n)
{
    n->state = N_REQUESTING; n->tries = 0;
    send(n, M_REQUEST);
    n->wait = patience(0);
}

/** @brief Get an address, or renew the one there is. */
void begin(struct nic *n)
{
    n->stopped = 0;
    if (n->up) {
        fresh(n);
        n->state = N_RENEWING;
        sock_open(n, n->ip);
        send(n, M_REQUEST);
        n->wait = patience(0);
    } else if (n->ip && clock() < n->ends) {            /* the one of last time: may we go on with it? */
        if (others_turn(n)) { n->state = N_WAIT; n->wait = 1; return; }
        fresh(n);
        n->state = N_REBOOTING;
        if (!sock_open(n, 0)) { giveup(n, R_TIMEOUT, 600); return; }
        send(n, M_REQUEST);
        n->wait = patience(0);
    } else discover(n);
}
/** @brief Give the address back, for good (until the user asks again). */
void release(struct nic *n)
{
    n->since = halves;
    n->xid = chance();
    if (!n->open) sock_open(n, n->ip);
    send(n, M_RELEASE);
    n->wanted = n->ip;
    unbind(n);
    n->state = N_IDLE; n->wait = FOREVER; n->stopped = 1;
}

/** @brief Nobody answered in time, or something is due. */
static void due(struct nic *n)
{
    vu32 now = clock();
    n->tries++;
    switch (n->state) {
    case N_IDLE:
    case N_WAIT:
        begin(n);
        return;
    case N_SELECTING:
        if (n->offer) { request(n); return; }
        /* (Windows' start is not kept waiting for a minute) */
        if (n->tries >= (booting ? 3 : 4)) { giveup(n, R_TIMEOUT, 600); return; }
        send(n, M_DISCOVER);
        break;
    case N_REQUESTING:
        if (n->tries >= 3) { giveup(n, R_TIMEOUT, booting ? 20 : 600); return; }
        send(n, M_REQUEST);
        break;
    case N_REBOOTING:
        if (n->tries >= 2) {                            /* the lease is still good: used, but asked about soon */
            if (bind(n)) { n->state = N_RENEWING; n->tries = 9; n->wait = 120; }
            return;
        }
        send(n, M_REQUEST);
        break;
    case N_BOUND:
        begin(n);
        return;
    case N_RENEWING:
        if (n->ends != FOREVER && now >= n->ends) {
            tell("This computer's network address (TCP/IP) has run out, and no DHCP server renewed it. Connections are cut off.  "
                 "Show such messages in future?");
            n->first = 1;
            unbind(n);
            result(n, R_TIMEOUT);
            discover(n);
            return;
        }
        if (n->tries >= 10) { fresh(n); sock_open(n, n->ip); send(n, M_REQUEST); break; }
        if (n->tries >= 2) {                            /* again after half of what is left */
            vu32 end = now < n->t2 ? n->t2 : n->ends;
            result(n, R_TIMEOUT);
            sock_close(n);
            n->tries = 9;
            n->wait = now < n->t1 ? until(n->t1, 60) : until(now + (end - now) / 2, 60);
            if (end != FOREVER && n->wait > until(end, 0)) n->wait = until(end, 1);
            return;
        }
        send(n, M_REQUEST);
        break;
    }
    n->wait = patience(n->tries);
}
/** @brief Time went by. @param h half seconds */
void tick(struct nic *n, vu32 h)
{
    if (n->wait == FOREVER) return;
    if (n->wait > h) { n->wait -= h; return; }
    n->wait = 1;
    due(n);
}

/** @brief A message came. */
void packet(struct rx *r)
{
    struct nic *n = 0;
    vu8 type = 0;
    vu32 i, ip;
    if (r->n < P_OPTS + 3 || r->d[0] != 2 || !same(r->d + 236, magic, 4)) return;
    for (i = 0; i < nnics && !n; i++)
        if (nics[i].xid == *(vu32 *)(r->d + 4) && nics[i].hwlen == r->d[2] && same(nics[i].hw, r->d + 28, nics[i].hwlen)) n = &nics[i];
    if (!n || option(r, O_TYPE, &type, 1) != 1) return;
    ip = *(vu32 *)(r->d + 16);
    switch (n->state) {
    case N_SELECTING:
        if (type == M_ACK && ip && option(r, O_RAPID, &i, 0) >= 0) { agreed(n, r); return; }
        if (type != M_OFFER || !ip || (i = four(r, O_SERVER, 0)) == 0) return;
        /* the first one will do, but the address we had is worth a moment */
        if (!n->offer || ip == n->wanted) { n->offer = ip; n->offerfrom = i; }
        if (!n->wanted || ip == n->wanted || ((ip ^ n->wanted) & four(r, O_MASK, classmask(ip))) || n->tries >= 2) request(n);
        else if (n->wait > 2) n->wait = 2;
        return;
    case N_REQUESTING:
        if (type == M_ACK && ip == n->offer) agreed(n, r);
        else if (type == M_NAK) { n->state = N_IDLE; n->wanted = 0; n->wait = 4; }
        return;
    case N_REBOOTING:
    case N_RENEWING:
        if (type == M_ACK) agreed(n, r);
        else if (type == M_NAK) {                       /* it does not belong here (any more) */
            unbind(n);
            n->wanted = 0;
            discover(n);
        }
        return;
    }
}
