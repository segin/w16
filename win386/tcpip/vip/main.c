/**
 * @file main.c
 * @brief VIP.386: start-up, settings, memory, our addresses, the services for
 * other drivers and the API for PING (ARCHITECTURE.md 12.33).
 */
#include "ip.h"

struct prot prots[4];
vu32 nprots;
struct addr addrs[MAXADDR];
vu32 naddrs;
struct addr *dhcp_addr;
vu32 set_deadgw, set_pmtu, set_igmp, set_ttl, set_tos, set_snap, secs;
vu32 ipstats[23], icmpin[13], icmpout[13];
static int running;

static vu32 flags_cli(void);
static void flags_back(vu32 f);
#pragma aux flags_cli = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
#pragma aux flags_back = "push eax" "popfd" "cld" parm [eax] modify exact [];

/** @brief Interrupts off. @return how they were, for unlock */
vu32 lock(void) { return flags_cli(); }
/** @brief Interrupts as they were. @param f lock's */
void unlock(vu32 f) { flags_back(f); }
/** @brief Memory. @param n bytes @return it, zeroed, or 0 */
void *alloc(vu32 n)
{
    void *p = ifs_getheap(n);
    if (p) zero(p, n);
    return p;
}
/** @brief Memory back. @param p alloc's, or 0 */
void mfree(void *p) { if (p) ifs_retheap(p); }
/** @brief Milliseconds since Windows started. @return them */
vu32 now_ms(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    vmm_time(&r);
    return r.eax;
}
/** @brief Are so many bytes the same? */
int same(const void *a, const void *b, vu32 n)
{
    const vu8 *p = a, *q = b;
    while (n--) if (*p++ != *q++) return 0;
    return 1;
}

/* ---- packets ---- */

#define PKTGROW 16
#define PKTMAX  256
static struct pkt *pkts;
static vu32 npkts, pool;

/** @brief More packets. Not at interrupt time only by the timer's care:
 *         some are always kept in store. */
static void pkt_grow(void)
{
    vu32 st = 1, i, f;
    struct pkt *p;
    if (npkts >= PKTMAX) return;
    nd_alloc_pool(&st, &pool, PKTGROW, 8);
    if (st) return;
    for (i = 0; i < PKTGROW; i++) {
        if (!(p = alloc(sizeof *p))) return;
        st = 1;
        nd_alloc_packet(&st, &p->ndis, pool);
        if (st) { mfree(p); return; }
        *(struct pkt **)(p->ndis + 0x38) = p;           /* (the protocol's room in it) */
        p->b.sig = NBUF_SIG;
        f = lock(); p->next = pkts; pkts = p; npkts++; unlock(f);
    }
}
/** @brief A packet. @return it, or 0 */
struct pkt *pkt_new(void)
{
    vu32 f = lock();
    struct pkt *p = pkts;
    if (p) pkts = p->next;
    unlock(f);
    if (!p) { pkt_grow(); f = lock(); if ((p = pkts) != 0) pkts = p->next; unlock(f); }
    if (p) { p->next = 0; p->link = 0; p->n = 0; p->bcast = 0; }
    return p;
}
/** @brief A packet back. */
void pkt_free(struct pkt *p)
{
    vu32 f = lock();
    p->next = pkts; pkts = p;
    unlock(f);
}

/* ---- settings ---- */

/** @brief A setting's text in SYSTEM.INI. @return it, or 0 */
static const char *text(const char *section, const char *key)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.esi = (vu32)section; r.edi = (vu32)key; r.edx = 0;
    vmm_profile_string(&r);
    return r.eflags & VF_CF || !r.edx ? 0 : (const char *)r.edx;
}
/** @brief A number. @param def when there is none, or it is no number */
static vu32 number(const char *section, const char *key, vu32 def)
{
    const char *s = text(section, key);
    vu32 v = 0;
    if (!s) return def;
    while (*s == ' ') s++;
    if (*s < '0' || *s > '9') return def;
    while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0';
    return v;
}
/** @brief Yes or no: 1 yes true on, 0 no false off. */
static vu32 yesno(const char *section, const char *key, vu32 def)
{
    const char *s = text(section, key);
    char c, d;
    if (!s) return def;
    while (*s == ' ') s++;
    c = *s | 0x20; d = c ? s[1] | 0x20 : 0;
    if (*s == '1' || c == 'y' || c == 't' || c == 'o' && d == 'n') return 1;
    if (*s == '0' || c == 'n' || c == 'f' || c == 'o' && d == 'f') return 0;
    return def;
}
/** @brief An address from text. @param s it, then behind it @return 0: none */
static int dotted(const char **s, vu32 *ip)
{
    const char *p = *s;
    vu8 a[4];
    int i;
    while (*p == ' ' || *p == ',' || *p == '\t') p++;
    for (i = 0; i < 4; i++) {
        vu32 v = 0;
        if (*p < '0' || *p > '9') return 0;
        while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0';
        if (v > 255) return 0;
        a[i] = (vu8)v;
        if (i < 3) { if (*p != '.') return 0; p++; }
    }
    *ip = *(vu32 *)a; *s = p;
    return 1;
}

/* ---- our addresses ---- */

/** @brief The address object of an address of ours. */
struct addr *addr_of(vu32 want)
{
    vu32 i;
    if ((want & 0xFF) == 127) return &addrs[0];
    for (i = 1; i < naddrs; i++) if (addrs[i].valid && addrs[i].ip == want) return &addrs[i];
    return 0;
}
/** @brief The mask of an address's class. */
static vu32 classmask(vu32 a) { return !(a & 0x80) ? 0xFF : !(a & 0x40) ? 0xFFFF : 0xFFFFFF; }

/** @brief What kind of address is this? @return A_... (AL alone counts for
 *         the transports) */
vu8 __cdecl addr_type(vu32 a)
{
    vu32 i, m = classmask(a);
    if (a == ALLONES) return A_BCAST;
    if ((a & 0xF0) == 0xE0) {
        if (!set_igmp) return A_INVALID;
        for (i = 1; i < naddrs; i++) if (addrs[i].valid && in_group(addrs[i].link, a)) return A_MCAST;
        return A_REMMCAST;
    }
    if (!a || (a & 0xF0) == 0xF0) return A_INVALID;
    if (addr_of(a)) return A_LOCAL;
    for (i = 1; i < naddrs; i++) {
        struct addr *x = &addrs[i];
        vu32 ones;
        if (!x->valid) continue;
        ones = x->zerobcast ? 0 : ALLONES;
        if (((a ^ x->ip) & x->mask) == 0) {
            if ((a & ~x->mask) == (ones & ~x->mask)) return A_SNBCAST;
            if (!(a & ~x->mask)) return A_INVALID;
        }
        if (((a ^ x->ip) & m) == 0 && (a & ~m) == (ones & ~m)) return A_BCAST;
    }
    if ((a & ~m) == ~m) return A_REMBCAST;
    return A_REMOTE;
}

/** @brief An address begins or ends. @return 1 done */
static int address(struct addr *a, vu32 to, vu32 mask)
{
    vu32 f, old;
    if (!to) {
        if (!a->valid) return 1;
        old = a->ip;
        leave_all(a);
        f = lock(); a->valid = 0; a->claiming = 0; a->ip = a->mask = 0; unlock(f);
        routes_of(a, 0);
        tell(1, S_DELETED, old, 0, 0, 0, 0, 0);
        arp_flush(a->link);
        return 1;
    }
    if (a->valid) return 0;             /* (it has to be taken away first) */
    if ((to & 0xE0) == 0xE0) return 0;
    f = lock(); a->ip = to; a->mask = mask; a->valid = 1; unlock(f);
    routes_of(a, 1);
    if (running) {
        arp_claim(a);
        if (set_igmp == 2) set_mcast(ALLHOSTS, to, 1);
    }
    return 1;
}

/* ---- the timer ---- */

static vu32 timer[6];
static int half;
/** @brief 500 ms went by. */
static void __cdecl ticked(void *t, vu32 arg)
{
    vu32 i;
    (void)arg;
    td_start(t, 500, ticked, 0);
    ifs_fillspare();
    icmp_tick();
    if ((half ^= 1) != 0) return;
    secs++;
    for (i = 1; i < naddrs; i++) if (addrs[i].claiming) addrs[i].claiming--;
    arp_second();
    ip_second();
}

/* ---- messages ---- */

static char message[320];
static int saying;
static vu32 sayevent[6];
extern vu32 p_said;

/** @brief The box was answered. */
void __cdecl said(struct vregs *r) { (void)r; saying = 0; }
/** @brief The box, from an event: a card's procedure is no place for it. */
static void __cdecl saynow(void *e, vu32 arg)
{
    struct vregs r;
    (void)e; (void)arg;
    zero(&r, sizeof r);
    vmm_sys_vm(&r);
    r.eax = 0xC0000030; r.ecx = (vu32)message; r.edi = (vu32)"TCP/IP"; r.esi = p_said; r.edx = 0;
    shell_message(&r);
    if (r.eflags & VF_CF) saying = 0;
}
static char *put(char *d, const char *s) { while (*s) *d++ = *s++; return d; }
/** @brief Tell the user something about an address and a card; one box at a
 *         time. @param a before the address @param b behind the card */
void say(const char *a, vu32 which, const vu8 *mac, const char *b)
{
    char *d = message;
    vu32 f = lock(), i, v;
    if (saying) { unlock(f); return; }
    saying = 1;
    unlock(f);
    d = put(d, a);
    for (i = 0; i < 4; i++) {
        v = (which >> i * 8) & 0xFF;
        if (i) *d++ = '.';
        if (v > 99) *d++ = (char)('0' + v / 100);
        if (v > 9) *d++ = (char)('0' + v / 10 % 10);
        *d++ = (char)('0' + v % 10);
    }
    d = put(d, " is also used by the computer with the network card ");
    for (i = 0; i < 6; i++) {
        if (i) *d++ = ':';
        *d++ = "0123456789ABCDEF"[mac[i] >> 4]; *d++ = "0123456789ABCDEF"[mac[i] & 15];
    }
    d = put(d, b);
    *d = 0;
    sayevent[1] = (vu32)saynow;
    td_schedule(sayevent, 0);
}

/* ---- start-up ---- */

/** @brief Is a device there? */
static int there(void (__cdecl *get)(struct vregs *))
{
    struct vregs r;
    zero(&r, sizeof r); r.eflags = VF_CF;
    get(&r);
    return !(r.eflags & VF_CF);
}

/** @brief One of the interfaces SYSTEM.INI names. @param name its section
 *  @return 0: a setting it cannot do without is missing */
static int interface(const char *name)
{
    struct addr *a = &addrs[naddrs];
    const char *s;
    char binding[64];
    vu32 i, v;
    struct link *l = 0;
    if (naddrs == MAXADDR) return 1;
    if (!(s = text(name, "Binding"))) return 0;
    for (i = 0; i < sizeof binding - 1 && s[i] && s[i] != ' '; i++) binding[i] = s[i];
    binding[i] = 0;
    if (!(s = text(name, "IPAddress")) || !dotted(&s, &a->ip)) return 0;
    if (!(s = text(name, "IPMask")) || !dotted(&s, &a->mask)) return 0;
    a->zerobcast = (vu8)yesno(name, "ZeroBroadcast", 0);
    v = number(name, "MaxMTU", 0xFFFF);
    s = text(name, "DefaultGateway");
    while (s && a->ngw < MAXGW && dotted(&s, &a->gw[a->ngw])) if (a->gw[a->ngw]) a->ngw++;
    /* the same card again: one more address on it */
    for (i = 1; i < nlinks; i++) if (same(links[i].name, binding, sizeof binding)) l = &links[i];
    if (!l) {
        if (nlinks == MAXIF) return 1;
        l = &links[nlinks];
        copy(l->name, binding, sizeof binding);
        if (!link_open(l, binding)) { zero(l, sizeof *l); a->ngw = 0; return 1; }
        nlinks++;
    }
    a->link = l;
    a->mtu = v < 68 ? 68 : v > l->mtu ? l->mtu : v;
    a->context = (vu16)(naddrs - 1);
    naddrs++;
    return 1;
}

/** @brief Start. @return 1 when there is a network */
static int start(void)
{
    static char list[512];
    const char *s;
    char *p, *q;
    vu32 i, v;
    if (!there(vtdi_version) || !there(ifs_version)) return 0;
    set_deadgw = yesno("MSTCP", "DeadGWDetect", 1);
    set_pmtu = yesno("MSTCP", "PMTUDiscovery", 1);
    set_igmp = number("MSTCP", "IGMPLevel", 2); if (set_igmp > 2) set_igmp = 0;
    set_ttl = number("MSTCP", "DefaultTTL", 32); if (set_ttl > 255) set_ttl = 255;
    set_tos = number("MSTCP", "DefaultTOS", 0) & 0xFC;
    set_snap = yesno("MSTCP", "EthernetSNAP", 0);
    ipstats[ip_fwd] = 2; ipstats[ip_ttl] = set_ttl; ipstats[ip_rtmo] = 60;
    if (!(s = text("MSTCP", "Interfaces"))) return 0;
    for (i = 0; s[i] && i < sizeof list - 1; i++) list[i] = s[i];
    /* the loopback */
    links[0].mtu = 1500 - 20; links[0].speed = 10000000; links[0].admin = links[0].oper = 1;
    links[0].descr = "MS TCP Loopback interface"; links[0].descrlen = 26;
    nlinks = 1; naddrs = 1;
    addrs[0].link = &links[0]; addrs[0].ip = LOCALHOST; addrs[0].mask = 0xFF; addrs[0].mtu = links[0].mtu; addrs[0].valid = 1;
    addrs[0].context = 0xFFFF;
    route_add(0x7F, 0xFF, 0, &addrs[0], 1, 2);
    if (!ndis_start()) return 0;
    pkt_grow(); pkt_grow();
    for (p = list; *p; p = q) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        for (q = p; *q && *q != ',' && *q != ' ' && *q != '\t'; q++) ;
        if (q == p) break;
        if (*q) *q++ = 0;
        if (!interface(p)) return 0;
    }
    if (naddrs == 1) return 0;
    for (i = 1; i < naddrs; i++) {
        v = addrs[i].ip; addrs[i].ip = 0;
        if (v) address(&addrs[i], v, addrs[i].mask);
    }
    td_start(timer, 500, ticked, 0);
    running = 1;
    for (i = 1; i < nlinks; i++) link_start(&links[i]);
    for (i = 1; i < naddrs; i++) if (addrs[i].valid) {
        arp_claim(&addrs[i]);
        if (set_igmp == 2) set_mcast(ALLHOSTS, addrs[i].ip, 1);
    }
    return 1;
}

/** @brief The control messages. @param r EAX the message; carry: failed */
void __cdecl vip_control(struct vregs *r)
{
    vu32 i;
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT && !start()) {
        for (i = 1; i < nlinks; i++) link_stop(&links[i]);
        r->eflags |= VF_CF;
    }
    if (r->eax == SYS_VM_TERMINATE) for (i = 1; i < nlinks; i++) link_stop(&links[i]);
}

/* ---- the services ---- */

/** @brief Options as they are without any. */
static void __cdecl initopts(IPOPT *o) { o->options = 0; o->hop = 0; o->len = 0; o->ttl = (vu8)set_ttl; o->tos = (vu8)set_tos; o->flags = 0; }
/** @brief Options away. */
static vu32 __cdecl freeopts(IPOPT *o) { mfree(o->options); o->options = 0; o->len = 0; o->hop = 0; return OK; }
/** @brief Options from a program, checked. @param raw they @param n bytes */
static vu32 __cdecl copyopts(vu8 *raw, vu32 n, IPOPT *o)
{
    vu32 i = 0, m = (n + 3) & ~3;
    vu8 *p;
    o->options = 0; o->len = 0; o->hop = 0;
    if (n > 40) return S_BADOPT;
    if (!n) return OK;
    while (i < n && raw[i]) {
        if (raw[i] == 1) { i++; continue; }
        if (i + 1 >= n || raw[i + 1] < 2 || i + raw[i + 1] > n) return S_BADOPT;
        /* a route written down or to go by: room for one address or more */
        if ((raw[i] == 7 || raw[i] == 0x83 || raw[i] == 0x89) && (raw[i + 1] < 7 || (raw[i + 1] - 3) % 4)) return S_BADOPT;
        i += raw[i + 1];
    }
    if (!(p = alloc(m))) return S_NOMEM;
    copy(p, raw, n);
    /* a way to go by, its end last: the header names the first stop, which
       leaves the list; what is behind moves up (seen in Microsoft's packets) */
    for (i = 0; i < n && p[i]; i += p[i] == 1 ? 1 : p[i + 1])
        if (p[i] == 0x83 || p[i] == 0x89) {
            vu32 k, cut = p[i + 1] == 7 ? 7 : 4;        /* (the only stop: no list) */
            o->hop = *(vu32 *)(p + i + 3);
            if (p[i] == 0x89) o->flags |= 0x80;
            if (cut == 4) p[i + 1] -= 4;
            for (k = cut == 4 ? i + 3 : i; k + cut < m; k++) p[k] = p[k + cut];
            for (; k < m; k++) p[k] = 0;
            m = (n - cut + 3) & ~3;
            break;
        }
    if (!m) { mfree(p); return OK; }
    o->options = p; o->len = (vu8)m;
    return OK;
}
/** @brief The answer's options are what came: we send none of them back. */
static vu32 __cdecl updateopts(IPOPT *n, IPOPT *old, vu32 dest) { (void)n; (void)dest; freeopts(old); return OK; }
/** @brief An address of ours: how much goes into a packet. */
static vu8 __cdecl localmtu(vu32 which, vu16 *mtu)
{
    struct addr *a = addr_of(which);
    if (!a) return 0;
    *mtu = (vu16)a->mtu;
    return 1;
}

/** @brief Service 2: a protocol above, or its end (no procedures).
 *  @return its entry, 0: there are four already */
void *__cdecl svc_register(vu32 proto, void *rcv, void *sent, void *status, void *rcvdone)
{
    vu32 i, f = lock();
    for (i = 0; i < nprots && prots[i].proto != (vu8)proto; i++) ;
    if (i == nprots) { if (nprots == 4) { unlock(f); return 0; } nprots++; }
    prots[i].proto = (vu8)proto; prots[i].used = rcv != 0;
    prots[i].rcv = rcv; prots[i].sent = sent; prots[i].status = status; prots[i].rcvdone = rcvdone;
    unlock(f);
    return &prots[i];
}
/** @brief Service 1: our functions for a transport. @param t 72 bytes */
vu32 __cdecl svc_getinfo(vu32 *t, vu32 n)
{
    static void *f[18] = { (void *)1, (void *)20, ip_transmit, svc_register, ip_openrce, ip_closerce, addr_type, localmtu, ip_getpinfo,
        ip_checkroute, initopts, updateopts, copyopts, freeopts, ip_query, ip_set, ip_getelist, set_mcast };
    if (n < sizeof f) return S_SMALL;
    copy(t, f, sizeof f);
    return OK;
}
/** @brief Service 3: another maker's card driver: none is known to be. */
vu32 __cdecl svc_arpdriver(void *name, void *init) { (void)name; (void)init; return 0; }
/** @brief Service 4: DHCP gives an address, or takes it (0). */
vu32 __cdecl svc_setaddr(vu32 context, vu32 to, vu32 mask)
{
    vu32 i;
    for (i = 1; i < naddrs; i++) if (addrs[i].context == (vu16)context) return address(&addrs[i], to, mask);
    return 0;
}
/** @brief Service 6: the address DHCP sends for while it has none. */
vu32 __cdecl svc_dhcp(vu32 context)
{
    vu32 i;
    if (context > 0xFFFF) { dhcp_addr = 0; return 1; }
    for (i = 1; i < naddrs; i++) if (addrs[i].context == context) { dhcp_addr = &addrs[i]; return 1; }
    return 0;
}

#pragma pack(1)
/** service 5's request and answer; what lies behind them by its offset */
struct ereq { vu32 dest, ms; vu16 at, n; vu8 hasopt, ttl, tos, flags; vu16 optat; vu8 optn; };
struct erep { vu32 from, status, rtt; vu16 n, count; vu32 at; vu8 ttl, tos, flags, optn; vu32 optat; };
/** the API's: PING's */
struct vreq { vu16 func; vu32 dest, ms; vu16 data[2], n, rep[2], repn[2], opt[2], ropt[2]; };
struct vopt { vu8 ttl, tos, flags, n; vu16 data[2]; };
#pragma pack()

/** @brief Service 5: an echo, waited for. @param req @param reqn its size
 *  @param rep the answer's room @param repn its size, then how much there is */
vu32 __cdecl svc_echo(struct ereq *req, vu32 *reqn, struct erep *rep, vu32 *repn)
{
    struct echo *e;
    IPOPT o;
    vu32 st, n;
    if (*reqn < sizeof *req || *repn < sizeof *rep) return S_SMALL;
    if ((vu32)req->at + req->n > *reqn || req->hasopt && (vu32)req->optat + req->optn > *reqn) return S_FAILED;
    initopts(&o); o.tos = 0; o.ttl = 32;
    if (req->hasopt) {
        if (req->optn && (st = copyopts((vu8 *)req + req->optat, req->optn, &o)) != OK) return st;
        o.ttl = req->ttl; o.tos = req->tos; o.flags = (vu8)(o.flags | req->flags);
    }
    if (!(e = alloc(sizeof *e))) { freeopts(&o); return S_NOMEM; }
    st = echo(e, req->dest, req->ms, (vu8 *)req + req->at, req->n, &o);
    freeopts(&o);
    n = *repn - sizeof *rep;
    zero(rep, sizeof *rep);
    rep->from = e->from; rep->rtt = e->rtt; rep->count = 1; rep->ttl = (vu8)e->ttl; rep->tos = (vu8)e->tos;
    rep->at = sizeof *rep; rep->status = st;
    *repn = sizeof *rep;
    if (st == OK) {
        if (e->n > n) rep->status = S_SMALL;
        else { copy(rep + 1, e->data, e->n); rep->n = (vu16)e->n; *repn += e->n; }
    }
    mfree(e->data); mfree(e);
    return OK;
}

/** @brief A program's far pointer. @param vm its VM */
static void *flat(vu32 vm, vu16 *p)
{
    vu32 *cb = (vu32 *)vm, a;
    if (!p[0] && !p[1]) return 0;
    if (cb[0] & 0x20) {                 /* VMStat_PM_Exec */
        a = vmm_sel_flat(vm, p[1], 0);
        return a == ALLONES ? 0 : (void *)(a + p[0]);
    }
    return (void *)(cb[1] + ((vu32)p[1] << 4) + p[0]);
}
/** @brief The API (INT 2Fh AX=1684h, BX=0489h): the request is on the
 *         program's stack; the status in DX:AX. @param r EBP the program's registers */
void __cdecl vip_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs v;
    struct vreq *q;
    struct echo *e = 0;
    IPOPT o;
    vu32 vm, st = S_BADREQ;
    zero(&v, sizeof v); vmm_cur_vm(&v); vm = v.ebx;
    v.eax = 0x3430; v.ebp = r->ebp; v.ebx = vm; vmm_map_flat(&v);
    q = (struct vreq *)v.eax;
    if (q && q != (struct vreq *)ALLONES && !q->func) {
        struct vopt *so = flat(vm, q->opt), *ro = flat(vm, q->ropt);
        vu8 *data = flat(vm, q->data), *rep = flat(vm, q->rep);
        vu16 *repn = flat(vm, q->repn);
        initopts(&o);
        st = OK;
        if (so) {
            vu8 *d = flat(vm, so->data);
            if (so->n && d) st = copyopts(d, so->n, &o);
            o.ttl = so->ttl; o.tos = so->tos; o.flags = (vu8)(o.flags | so->flags);
            if (!o.ttl && st == OK) st = S_BADOPT;      /* (as Microsoft's) */
        }
        if (st == OK && !(e = alloc(sizeof *e))) st = S_NOMEM;
        if (st == OK) {
            st = echo(e, q->dest, q->ms, data, data ? q->n : 0, &o);
            if (st == OK && repn) {
                if (e->n > *repn) st = S_SMALL;
                else { if (rep) copy(rep, e->data, e->n); *repn = (vu16)e->n; }
            } else if (repn) {          /* an error: who told of it, four bytes, or nothing */
                if (e->told && rep && *repn >= 4) { copy(rep, (vu8 *)&e->from, 4); *repn = 4; }
                else *repn = 0;
            }
            if (ro) {
                vu8 *d = flat(vm, ro->data);
                ro->ttl = (vu8)e->ttl; ro->tos = (vu8)e->tos; ro->flags = 0;
                if (d && e->optlen && ro->n >= e->optlen) copy(d, e->opt, e->optlen);
                ro->n = (vu8)e->optlen;
            }
        }
        freeopts(&o);
        if (e) { mfree(e->data); mfree(e); }
    }
    *(vu16 *)&c->eax = (vu16)st; *(vu16 *)&c->edx = (vu16)(st >> 16);
}
