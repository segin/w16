/**
 * @file main.c
 * @brief VDHCP.386: start-up, the clock, DHCP.BIN, messages, what the
 * protocol needs of VIP and MSTCP, the services and the API (ARCHITECTURE.md
 * 12.33).
 */
#include "dhcp.h"

typedef vu32 (__cdecl *ANYFN)(void *, ...);

#pragma pack(1)
typedef struct ndisbuf { vu32 sig; struct ndisbuf *next; vu8 *data; vu32 offset, size; } NBUF;
#define NBUF_SIG 0x4655424E
typedef struct { vu32 count; vu16 len, type, port; vu32 ip; vu8 zero[8]; } TADDR;
#define TADDR_SIZE 0x16
typedef struct { vu32 handle; void *done; void *ctx; vu32 status; } TREQ;
typedef struct { vu32 datalen; void *data; vu32 optlen; void *opt; vu32 addrlen; TADDR *addr; } TINFO;
typedef struct { vu32 entity, instance, class, type, id; } TID;
/** a place in DHCP.BIN; options up to FFFFh follow */
struct place {
    vu16 sig, version;
    vu32 ip, mask, server, wanted, lease, got, t1, t2, ends, hwlen;
    vu8 hwtype, hw[6];
};
#pragma pack()
#define PLACE_SIG 0x8C8E
/* MSTCP's procedures */
enum { T_OPENADDR = 0, T_CLOSEADDR = 1, T_SENDDG = 12, T_SETEVENT = 14, T_QUERYEX = 18, T_SETEX = 19 };

vu32 __cdecl td_start(void *t, vu32 ms, void *proc, vu32 arg);
vu32 __cdecl td_schedule(void *e, vu32 arg);
vu32 __cdecl td_block(void *b);
ANYFN *__cdecl td_lookup(const char *name);
vu32 __cdecl ip_setaddr(vu32 context, vu32 ip, vu32 mask);
vu32 __cdecl ip_setdhcp(vu32 context);
void *__cdecl ifs_getheap(vu32 n);
void __cdecl ifs_retheap(void *p);
void __cdecl ifs_fillspare(void);
vu32 __cdecl vmm_sel_flat(vu32 vm, vu32 sel, vu32 flags);
vu32 __cdecl vmm_alloc_global_v86(vu32 n, vu32 flags);
void __cdecl vmm_cur_vm(struct vregs *r);
void __cdecl vmm_sys_vm(struct vregs *r);
void __cdecl vmm_enable_ints(struct vregs *r);
void __cdecl vmm_disable_ints(struct vregs *r);
void __cdecl vmm_begin_crit(struct vregs *r);
void __cdecl vmm_end_crit(struct vregs *r);
void __cdecl vmm_time(struct vregs *r);
void __cdecl vmm_nest_v86(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_nest_end(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
void __cdecl vmm_profile_string(struct vregs *r);
void __cdecl vmm_config_dir(struct vregs *r);
void __cdecl vtd_real_time(struct vregs *r);
void __cdecl dosmgr_indos(struct vregs *r);
void __cdecl shell_message(struct vregs *r);
void __cdecl ifs_version(struct vregs *r);
void __cdecl vtdi_version(struct vregs *r);

struct nic nics[MAXNIC];
vu32 nnics;
struct rx rxs[NRX];
vu32 halves, booting = 1, set_ttl;
char hostname[64];
static ANYFN *tdi;
static vu32 started;                    /* Windows is up */

/* ---- small things ---- */

static vu32 flags_cli(void);
static void flags_back(vu32 f);
#pragma aux flags_cli = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
#pragma aux flags_back = "push eax" "popfd" "cld" parm [eax] modify exact [];

/** @brief Interrupts off. @return how they were, for unlock */
vu32 lock(void) { return flags_cli(); }
/** @brief Interrupts as they were. @param f lock's */
void unlock(vu32 f) { flags_back(f); }
/** @brief Copy; upwards, so that data may move down in place. */
void copy(void *d, const void *s, vu32 n) { vu8 *p = d; const vu8 *q = s; while (n--) *p++ = *q++; }
/** @brief Zeros. */
void zero(void *d, vu32 n) { vu8 *p = d; while (n--) *p++ = 0; }
/** @brief Are so many bytes the same? */
int same(const void *a, const void *b, vu32 n)
{
    const vu8 *p = a, *q = b;
    while (n--) if (*p++ != *q++) return 0;
    return 1;
}
/** @brief Memory. @param n bytes @return it, zeroed, or 0 */
void *alloc(vu32 n)
{
    void *p = ifs_getheap(n);
    if (p) zero(p, n);
    return p;
}
/** @brief Memory back. @param p alloc's, or 0 */
void mfree(void *p) { if (p) ifs_retheap(p); }
/** @brief Milliseconds since Windows started. */
static vu32 now_ms(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    vmm_time(&r);
    return r.eax;
}
/** @brief A number that is another each time, from the timer chip's count. */
vu32 chance(void)
{
    static vu32 seed = 0x9E3779B9;
    struct vregs r;
    zero(&r, sizeof r);
    vtd_real_time(&r);
    seed = (seed ^ r.eax) * 1664525 + 1013904223;
    seed ^= seed >> 15;
    return seed >> 1;
}

/* ---- DOS ---- */

static vu32 v86buf;                     /* linear, below 1 MB: a sector and a file name */
#define BUFSIZE 512
static char path[128];
static vu8 clientsave[256];

/** @brief DOS calls from here on, in the current VM. @return its registers,
 *         0: DOS is busy in it */
static struct client_regs *dos_begin(void)
{
    struct vregs r;
    vu32 vm;
    zero(&r, sizeof r); vmm_cur_vm(&r); vm = r.ebx;
    r.eax = 0; r.ecx = 0; vmm_begin_crit(&r);
    if (started) {
        zero(&r, sizeof r); dosmgr_indos(&r);
        if (*(vu16 *)(r.eax + CB_HIGH_LINEAR(vm))) { vmm_end_crit(&r); return 0; }
    }
    zero(&r, sizeof r); r.edi = (vu32)clientsave; r.ebx = vm; r.ebp = CB_CLIENT(vm);
    vmm_save_client(&r);
    vmm_nest_v86(&r);
    return (struct client_regs *)CB_CLIENT(vm);
}
/** @brief No more DOS calls. */
static void dos_end(void)
{
    struct vregs r;
    zero(&r, sizeof r); vmm_cur_vm(&r); r.ebp = CB_CLIENT(r.ebx);
    vmm_nest_end(&r);
    r.esi = (vu32)clientsave; vmm_restore_client(&r);
    vmm_end_crit(&r);
}
/** @brief INT 21h. @param dx an offset in our buffer (DS:DX) @return AX, -1: an error */
static int dos(struct client_regs *c, vu32 ax, vu32 bx, vu32 cx, vu32 dx)
{
    struct vregs r;
    c->eax = ax; c->ebx = bx; c->ecx = cx; c->edx = dx;
    c->ds = c->es = (vu16)(v86buf >> 4);
    c->eflags = c->eflags & ~0x401u | 0x200;
    zero(&r, sizeof r);
    vmm_cur_vm(&r); r.eax = 0x21; r.ebp = (vu32)c;
    vmm_exec_int(&r);
    return c->eflags & 1 ? -1 : (int)(c->eax & 0xFFFF);
}

/* ---- the clock ---- */

static vu32 base;                       /* seconds since 1980 at halves = 0 */

/** @brief The time of day, from DOS; from then on we count. */
static void clock_set(void)
{
    static const vu16 days[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    struct client_regs *c = dos_begin();
    vu32 y, m, d;
    if (!c) return;
    dos(c, 0x2A00, 0, 0, 0);
    y = (c->ecx & 0xFFFF) - 1980; m = (c->edx >> 8 & 0xFF) - 1; d = (c->edx & 0xFF) - 1;
    d += y * 365 + (y + 3) / 4 + days[m % 12] + (m > 1 && !(y & 3));
    dos(c, 0x2C00, 0, 0, 0);
    base = ((d * 24 + (c->ecx >> 8 & 0xFF)) * 60 + (c->ecx & 0xFF)) * 60 + (c->edx >> 8 & 0xFF) - halves / 2;
    dos_end();
}
/** @brief Seconds since 1980, local time. */
vu32 clock(void) { return base + halves / 2; }

/* ---- DHCP.BIN: the leases, for the next start ---- */

/** @brief Read it: each card gets its lease of last time. */
static void leases_read(void)
{
    struct client_regs *c = dos_begin();
    struct place *p = (struct place *)v86buf;
    vu8 *o;
    int h;
    vu32 i, k, used = 0;
    if (!c) return;
    copy((char *)v86buf, path, sizeof path);
    h = dos(c, 0x3D00, 0, 0, 0);
    if (h >= 0) {
        for (i = 0; i < 2 * MAXNIC; i++) {
            struct nic *n = 0;
            zero(p, BUFSIZE);
            if (dos(c, 0x3F00, (vu32)h, BUFSIZE, 0) < (int)sizeof *p) break;
            if (p->sig != PLACE_SIG || p->version != 1) continue;
            for (k = 0; k < nnics && !n; k++)
                if (nics[k].slot == FOREVER && p->hwlen == nics[k].hwlen && same(p->hw, nics[k].hw, p->hwlen > 6 ? 6 : p->hwlen)) n = &nics[k];
            if (!n) { if (p->ip && p->ends > clock()) used |= 1u << i; continue; }
            n->slot = i; used |= 1u << i;
            n->wanted = p->ip ? p->ip : p->wanted;
            if (!p->ip || p->ends <= clock() || p->got > clock() + 86400) continue;
            n->ip = p->ip; n->mask = p->mask; n->server = p->server;
            n->lease = p->lease; n->got = p->got; n->t1 = p->t1; n->t2 = p->t2; n->ends = p->ends;
            for (o = (vu8 *)(p + 1); o + 2 < (vu8 *)p + BUFSIZE && *(vu16 *)o != 0xFFFF && o + 2 + o[1] <= (vu8 *)p + BUFSIZE; o += 2 + o[1])
                opt_set(n, o[0], o + 2, o[1]);
        }
        dos(c, 0x3E00, (vu32)h, 0, 0);
    }
    dos_end();
    /* the others: the first places nobody needs */
    for (k = 0; k < nnics; k++) if (nics[k].slot == FOREVER) {
        for (i = 0; i < 31 && used >> i & 1; i++) ;
        used |= 1u << i; nics[k].slot = i;
    }
}
/** @brief Write what changed. When DOS is busy: another time. */
static void leases_write(void)
{
    static const vu8 first[] = { 1, 3, 15, 6, 44, 46, 47 };     /* Microsoft's VDHCP knows these */
    struct client_regs *c;
    struct place *p = (struct place *)v86buf;
    const vu8 *d;
    vu8 *o;
    int h;
    vu32 i, k, len, tag;
    for (i = 0; i < nnics && !nics[i].dirty; i++) ;
    if (i == nnics || !(c = dos_begin())) return;
    copy((char *)v86buf, path, sizeof path);
    h = dos(c, 0x3D02, 0, 0, 0);
    if (h < 0) h = dos(c, 0x3C00, 0, 0, 0);
    for (i = 0; i < nnics; i++) {
        struct nic *n = &nics[i];
        if (!n->dirty) continue;
        n->dirty = 0;
        if (h < 0) continue;
        zero(p, BUFSIZE);
        p->sig = PLACE_SIG; p->version = 1;
        p->ip = n->ip; p->mask = n->mask; p->server = n->server; p->wanted = n->ip ? n->ip : n->wanted;
        p->lease = n->lease; p->got = n->got; p->t1 = n->t1; p->t2 = n->t2; p->ends = n->ends;
        p->hwlen = n->hwlen; p->hwtype = n->hwtype; copy(p->hw, n->hw, n->hwlen > 6 ? 6 : n->hwlen);
        o = (vu8 *)(p + 1);
        if (n->ip) for (k = 0; k < sizeof first + 254; k++) {
            tag = k < sizeof first ? first[k] : k - sizeof first + 1;
            if (k >= sizeof first && (tag == 1 || tag == 3 || tag == 6 || tag == 15 || tag == 44 || tag == 46 || tag == 47)) continue;
            if (!(d = opt_find(n, tag, &len)) || len > 255 || o + 4 + len > (vu8 *)p + BUFSIZE) continue;
            *o++ = (vu8)tag; *o++ = (vu8)len; copy(o, d, len); o += len;
        }
        *(vu16 *)o = 0xFFFF;
        dos(c, 0x4200, (vu32)h, 0, n->slot * BUFSIZE);
        dos(c, 0x4000, (vu32)h, BUFSIZE, 0);
    }
    if (h >= 0) dos(c, 0x3E00, (vu32)h, 0, 0);
    dos_end();
}

/* ---- messages ---- */

static const char *message;
static int saying, quiet = 1;
extern vu32 p_said;

/** @brief The box was answered. @param r EAX: 7 No */
void __cdecl said(struct vregs *r) { if (r->eax == 7) quiet = 1; saying = 0; }
/** @brief Tell the user something, once Windows can. Only with SYSTEM.INI
 *         [MSTCP] DHCPMessages=1, though Microsoft's always does: Windows
 *         shows a driver's message on a screen of its own and stands still
 *         until somebody presses a key. */
void tell(const char *text) { if (!quiet) message = text; }
/** @brief The box, if there is something to say. */
static void saynow(void)
{
    struct vregs r;
    if (!message || saying || !started) return;
    zero(&r, sizeof r);
    vmm_sys_vm(&r);
    r.eax = 0x34; r.ecx = (vu32)message; r.edi = (vu32)"TCP/IP"; r.esi = p_said;
    saying = 1;
    shell_message(&r);
    if (r.eflags & VF_CF) saying = 0; else message = 0;
}

/* ---- MSTCP and VIP ---- */

static TREQ treq;
static TADDR toaddr;
static TINFO toinfo;
static NBUF txbuf;
static vu8 txdata[600];
static vu32 txbusy;

static void __cdecl sent(void *ctx, vu32 st, vu32 n) { (void)ctx; (void)st; (void)n; txbusy = 0; }

static vu32 rxevent[6], busy;
/** @brief Packets that came, in an event. */
static void __cdecl packets(void *e, vu32 arg)
{
    vu32 i;
    (void)e; (void)arg;
    if (busy) return;                   /* (the tick sees to them) */
    busy = 1;
    for (i = 0; i < NRX; i++) if (rxs[i].full == 2) { packet(&rxs[i]); rxs[i].full = 0; }
    busy = 0;
}
/** @brief MSTCP has a datagram for port 68: kept for the event. */
static vu32 __cdecl received(void *ctx, vu32 fromlen, TADDR *from, vu32 optlen, void *opt, vu32 flags, vu32 n, vu32 all, vu32 *taken, vu8 *d, void **e)
{
    vu32 i, f;
    (void)ctx; (void)optlen; (void)opt; (void)flags; (void)e;
    if (taken) *taken = n;
    if (fromlen < TADDR_SIZE - 8 || from->port != 0x4300 || n < all) return 0;
    f = lock();
    for (i = 0; i < NRX && rxs[i].full; i++) ;
    if (i < NRX) rxs[i].full = 1;
    unlock(f);
    if (i == NRX) return 0;
    if (n > sizeof rxs[i].d) n = sizeof rxs[i].d;
    copy(rxs[i].d, d, n);
    rxs[i].n = n; rxs[i].from = from->ip; rxs[i].full = 2;
    rxevent[1] = (vu32)packets;
    td_schedule(rxevent, 0);
    return 0;
}

/** @brief A card's port 68. @param ip its address, 0: it has none yet @return 1 */
int sock_open(struct nic *n, vu32 ip)
{
    static vu8 opts[2];
    TREQ r;
    TADDR a;
    sock_close(n);
    zero(&r, sizeof r); zero(&a, sizeof a);
    a.count = 1; a.len = 14; a.type = 2; a.port = 0x4400; a.ip = ip;         /* (open only while it is needed) */
    opts[0] = ip ? 1 : 2; opts[1] = 0;          /* (shared; or DHCP's, which sends from 0.0.0.0) */
    if (tdi[T_OPENADDR](&r, &a, 17, opts)) return 0;
    n->sock = r.handle; n->sockip = ip; n->open = 1;
    tdi[T_SETEVENT]((void *)r.handle, 4, received, n);
    if (!ip) ip_setdhcp(n->context);
    return 1;
}
/** @brief It is not needed any more. */
void sock_close(struct nic *n)
{
    TREQ r;
    if (!n->open) return;
    zero(&r, sizeof r); r.handle = n->sock; r.done = sent;
    n->open = 0;
    if (!n->sockip) ip_setdhcp(ALLONES);
    tdi[T_CLOSEADDR](&r);
}
/** @brief Send to port 67. @param to the server, or all @return 1 */
int sock_send(struct nic *n, vu32 to, const vu8 *d, vu32 len)
{
    vu32 st;
    if (!n->open || txbusy) return 0;
    txbusy = 1;
    copy(txdata, d, len);
    txbuf.sig = NBUF_SIG; txbuf.next = 0; txbuf.data = txdata; txbuf.offset = 0; txbuf.size = len;
    zero(&toaddr, sizeof toaddr);
    toaddr.count = 1; toaddr.len = 14; toaddr.type = 2; toaddr.port = 0x4300; toaddr.ip = to;
    zero(&toinfo, sizeof toinfo);
    toinfo.addrlen = TADDR_SIZE; toinfo.addr = &toaddr;
    treq.handle = n->sock; treq.done = sent; treq.ctx = n;
    if (!n->sockip) ip_setdhcp(n->context);
    st = tdi[T_SENDDG](&treq, &toinfo, len, 0, &txbuf);
    if (st != 0xFF) txbusy = 0;
    return st == 0 || st == 0xFF;
}
/** @brief A question to MSTCP. @param size the room, then how much there is */
static int ask(TID *id, void *d, vu32 *size, vu32 *ctx)
{
    TREQ r;
    NBUF b;
    zero(&r, sizeof r);
    b.sig = NBUF_SIG; b.next = 0; b.data = d; b.offset = 0; b.size = *size;
    return tdi[T_QUERYEX](&r, id, &b, size, ctx) == 0;
}
/** @brief Something set at IP. */
static int set(vu32 id, void *d, vu32 n)
{
    TREQ r;
    TID t;
    zero(&r, sizeof r);
    t.entity = 0x301; t.instance = 0; t.class = 0x200; t.type = 0x100; t.id = id;
    return tdi[T_SETEX](&r, &t, d, n) == 0;
}
/** @brief VIP gets a card's address, or loses it (0). */
int set_address(struct nic *n, vu32 ip, vu32 mask) { return ip_setaddr(n->context, ip, mask) != 0; }

/** @brief One route. @param gw the way there; 0: the network is at hand */
static void route(struct nic *n, vu32 dest, vu32 mask, vu32 gw)
{
    vu32 w[12];
    zero(w, sizeof w);
    w[0] = dest & mask; w[1] = n->ifindex; w[2] = 1; w[3] = w[4] = w[5] = w[11] = ALLONES;
    w[6] = gw ? gw : n->ip; w[7] = gw ? 4 : 3; w[8] = 2; w[10] = mask;
    if (!set(0x101, w, sizeof w) && gw) { w[7] = 3; set(0x101, w, sizeof w); }
}
/** @brief The routes the server gave, and what else concerns IP. */
void set_routes(struct nic *n)
{
    vu32 len, i, k, m;
    const vu8 *d = opt_find(n, O_CLASSLESS, &len);
    if (!d) d = opt_find(n, O_MSCLASSLESS, &len);
    if (d) {                            /* these alone count then (RFC 3442) */
        for (i = 0; i < len; i += 5 + k) {
            vu32 dest = 0;
            k = (d[i] + 7u) / 8;
            if (d[i] > 32 || i + 5 + k > len) break;
            copy(&dest, d + i + 1, k);
            m = d[i] ? swap32(ALLONES << (32 - d[i])) : 0;
            route(n, dest, m, *(vu32 *)(d + i + 1 + k));
        }
    } else {
        d = opt_find(n, O_ROUTER, &len);
        for (i = 0; i + 4 <= len; i += 4) if (*(vu32 *)(d + i)) route(n, 0, 0, *(vu32 *)(d + i));
        d = opt_find(n, O_STATIC, &len);
        for (i = 0; i + 8 <= len; i += 8) {
            m = *(vu32 *)(d + i);       /* (by class; a computer when there is more than a network) */
            k = !(m & 0x80) ? 0xFF : !(m & 0x40) ? 0xFFFF : 0xFFFFFF;
            if (m) route(n, m, m & ~k ? ALLONES : k, *(vu32 *)(d + i + 4));
        }
    }
    /* hops, unless SYSTEM.INI says how many */
    d = opt_find(n, O_TTL, &len);
    if (d && len == 1 && *d && !set_ttl) { vu32 w[2]; w[0] = 2; w[1] = *d; set(1, w, 8); }
    /* the largest packet: w16's VIP alone knows this one */
    d = opt_find(n, O_MTU, &len);
    if (d && len == 2) {
        vu32 w[2];
        w[0] = n->ip; w[1] = swap16(*(vu16 *)d);
        if (w[1] >= 576) set(0x16D, w, 8);
    }
}

/* ---- who wants to know ---- */

struct listener { struct listener *next; vu32 ip; void (__cdecl *proc)(void *ctx, vu32 old, vu32 now, vu32 mask); void *ctx; };
static struct listener *listeners;

/** @brief Tell the drivers that asked: an address came or went. */
void notify(struct nic *n, vu32 old, vu32 now, vu32 mask)
{
    struct listener *l, *next;
    vu32 ours = old ? old : now, k;
    (void)n;
    for (l = listeners; l; l = next) {
        next = l->next;
        for (k = 0; l->ip && l->ip != ours && k < nnics; k++) if (&nics[k] == n && nics[k].wanted == l->ip) break;
        if (l->ip && l->ip != ours && k == nnics) continue;
        if (l->ip) l->ip = ours;
        l->proc(l->ctx, old, now, mask);
    }
}
/** @brief Service 1: an option of an adapter's. @param ip its address,
 *  FFFFFFFFh any @param tag the option; 2Bh: also the part of it in bits
 *  8-15 @param size the room, then how long it is */
vu32 __cdecl svc_query(vu32 ip, vu32 tag, vu8 *to, vu32 *size)
{
    vu32 i, k, len, room = *size;
    const vu8 *d = 0;
    if (!ip) return 0x1A;
    for (i = 0; i < nnics && !d; i++) {
        struct nic *n = &nics[i];
        if (ip != ALLONES && n->ip != ip || !n->up && !n->optn) continue;
        d = opt_find(n, tag & 0xFF, &len);
        if (d && (tag & 0xFF) == O_VENDOR && tag >> 8 & 0xFF) {
            const vu8 *v = d;
            for (k = 0, d = 0; k + 2 <= len && v[k] != 255; k += v[k] ? 2u + v[k + 1] : 1u)
                if (v[k] == (tag >> 8 & 0xFF) && k + 2 + v[k + 1] <= len) { d = v + k + 2; len = v[k + 1]; break; }
        }
    }
    if (!d) return 0x1A;
    *size = len;
    if (!room) return 0x21;
    if (len > room) { copy(to, d, room); return 9; }
    copy(to, d, len);
    zero(to + len, room - len);
    return 0;
}
/** @brief Service 2: 1 tell me of changes, 2 an option set for the card with
 *  this hardware address. */
vu32 __cdecl svc_request(vu32 op, vu32 ip, vu32 *b, vu32 size)
{
    struct listener *l;
    vu32 i;
    if (op == 1) {
        if (size != 8 || !b || !b[0]) return 0x1A;
        for (i = 0; ip && i < nnics && nics[i].ip != ip; i++) ;
        if (ip && i == nnics) return 3;
        if (!(l = alloc(sizeof *l))) return 1;
        l->ip = ip; *(vu32 *)&l->proc = b[0]; l->ctx = (void *)b[1];
        l->next = listeners; listeners = l;
        return 0;
    }
    if (op != 2 || !b || size < 28 || b[0] > 16 || size - 28 < b[6] || b[6] > OPTROOM) return 0x1A;
    for (i = 0; i < nnics; i++) if (nics[i].hwlen == b[0] && same(nics[i].hw, b + 1, b[0])) {
        nics[i].ip = ip;
        return opt_set(&nics[i], b[5] & 0xFF, (vu8 *)(b + 7), b[6]) ? 0 : 1;
    }
    return 0x1A;
}

/* ---- the API ---- */

/** @brief Function 1: all adapters, for IPCONFIG and WINSOCK. */
static vu32 api_info(vu8 *b, vu32 room)
{
    vu32 i, need = 4 + 0x2C * nnics, at = need, len, *w;
    const vu8 *d;
    for (i = 0; i < nnics; i++) {
        need += nics[i].hwlen;
        opt_find(&nics[i], O_DNS, &len); need += len;
        opt_find(&nics[i], O_DOMAIN, &len); need += len;
    }
    if (room < need) { if (room >= 4) *(vu32 *)b = need; return R_SMALL; }
    *(vu32 *)b = nnics;
    for (i = 0; i < nnics; i++) {
        struct nic *n = &nics[i];
        w = (vu32 *)(b + 4 + 0x2C * i);
        w[0] = at; w[1] = n->hwlen; copy(b + at, n->hw, n->hwlen); at += n->hwlen;
        w[2] = n->up ? n->ip : 0; w[3] = n->lease; w[4] = n->got; w[5] = n->ends; w[6] = n->server;
        d = opt_find(n, O_DNS, &len); w[7] = len; w[8] = at; copy(b + at, d, len); at += len;
        d = opt_find(n, O_DOMAIN, &len); w[9] = len; w[10] = at; copy(b + at, d, len); at += len;
    }
    return R_OK;
}
/** @brief The API (INT 2Fh AX=1684h, BX=049Ah): AX 1 what there is, 2 renew,
 *  3 release; ES:BX a buffer, CX its size; AX the result. */
void __cdecl vdhcp_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs v;
    vu32 vm, a, *w, i, func = c->eax & 0xFFFF, size = c->ecx & 0xFFFF, st;
    struct nic *n = 0;
    zero(&v, sizeof v); vmm_cur_vm(&v); vm = v.ebx;
    if (*(vu32 *)vm & 0x20) {           /* VMStat_PM_Exec */
        a = vmm_sel_flat(vm, c->es, 0);
        if (a == ALLONES) { *(vu16 *)&c->eax = 0xFFFF; return; }
        a += c->ebx & 0xFFFF;
    } else a = CB_HIGH_LINEAR(vm) + ((vu32)c->es << 4) + (c->ebx & 0xFFFF);
    w = (vu32 *)a;
    if (func == 1) st = api_info((vu8 *)a, size);
    else if (func == 2 || func == 3) {
        st = R_NONE;
        if (size >= 8 && w[0] <= size && w[1] <= size - w[0])
            for (i = 0; i < nnics && !n; i++) if (nics[i].hwlen == w[1] && same(nics[i].hw, (vu8 *)a + w[0], w[1])) n = &nics[i];
        if (n && func == 3 && n->up) { busy = 1; release(n); busy = 0; st = R_OK; }
        if (n && func == 2) {
            n->block[0] = n->block[1] = 0; n->waiting = 1;
            if (n->state == N_IDLE || n->state == N_BOUND || n->state == N_RENEWING) { busy = 1; begin(n); busy = 0; }
            st = td_block(n->block);
        }
    } else st = R_PARAM;
    *(vu16 *)&c->eax = (vu16)st;
}

/* ---- start-up ---- */

static vu32 timer[6], work[6], lastms;
/** @brief Half a second went by (more, when Windows was busy): what is due.
 *         In an event of the system VM: DOS can be called there. */
static void __cdecl half(void *e, vu32 arg)
{
    vu32 i, h = (now_ms() - lastms) / 500;
    (void)e; (void)arg;
    if (!h) return;
    lastms += h * 500; halves += h;
    ifs_fillspare();
    packets(0, 0);
    if (busy) return;
    busy = 1;
    for (i = 0; i < nnics; i++) {
        tick(&nics[i], h);
        if (booting && halves > 90 && nics[i].waiting) { nics[i].waiting = 0; nics[i].block[0] = R_TIMEOUT; nics[i].block[1] = 1; }
    }
    if (started) { leases_write(); saynow(); }
    busy = 0;
}
/** @brief The timer: it may come in any VM, at any point. */
static void __cdecl ticked(void *t, vu32 arg)
{
    (void)arg;
    td_start(t, 500, ticked, 0);
    work[1] = (vu32)half;
    td_schedule(work, 0);
}

/** @brief Is a device there? */
static int there(void (__cdecl *get)(struct vregs *))
{
    struct vregs r;
    zero(&r, sizeof r); r.eflags = VF_CF;
    get(&r);
    return !(r.eflags & VF_CF);
}
/** @brief The cards whose address is DHCP's business: VIP has 0.0.0.0 for them. */
static void cards(void)
{
    static vu32 list[64], table[6 * 20], e[64];
    vu32 n = sizeof list, m, i, j, ctx[4];
    TID id;
    zero(&id, sizeof id); id.class = id.type = 0x100;
    zero(ctx, sizeof ctx);
    if (!ask(&id, list, &n, ctx)) return;
    id.entity = 0x301; id.class = 0x200; id.id = 0x102; m = sizeof table;
    zero(ctx, sizeof ctx);
    if (!ask(&id, table, &m, ctx)) return;
    for (i = 0; i < m / 24 && nnics < MAXNIC; i++) {
        vu32 *a = table + 6 * i;
        struct nic *c = &nics[nnics];
        if (a[0]) continue;
        for (j = 0; j < n / 8; j++) {
            vu32 size = sizeof e;
            if (list[2 * j] != 0x200) continue;
            id.entity = 0x200; id.instance = list[2 * j + 1]; id.id = 1;
            zero(ctx, sizeof ctx);
            if (!ask(&id, e, &size, ctx) || e[0] != a[1]) continue;
            c->context = (vu16)a[5]; c->ifindex = e[0]; c->instance = id.instance;
            c->hwtype = e[1] == 6 ? 1 : e[1] == 9 || e[1] == 15 ? 6 : 7;
            c->hwlen = (vu8)(e[4] > 8 ? 8 : e[4]); copy(c->hw, &e[5], c->hwlen);
            c->slot = FOREVER; c->wait = FOREVER;
            if (c->hwlen == 6 && same(c->hw, "DEST\0", 6)) break;       /* (the dial-up adapter: not by DHCP) */
            nnics++;
            break;
        }
    }
}
/** @brief A setting's text in SYSTEM.INI. @return it, or 0 */
static const char *text(const char *section, const char *key)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.esi = (vu32)section; r.edi = (vu32)key; r.edx = 0;
    vmm_profile_string(&r);
    return r.eflags & VF_CF || !r.edx ? 0 : (const char *)r.edx;
}
/** @brief Start: every card gets its address, if there is a server.
 *  @return 0: there is no TCP/IP */
static int start(void)
{
    struct vregs r;
    const char *s;
    vu32 i, k, ints;
    if (!there(vtdi_version) || !there(ifs_version) || !(tdi = td_lookup("MSTCP"))) return 0;
    ifs_fillspare();                    /* (IFSMGR has little memory at hand this early) */
    zero(&r, sizeof r); vmm_config_dir(&r);
    s = (const char *)r.edx;
    for (i = 0; s && s[i] && i < sizeof path - 10; i++) path[i] = s[i];
    copy(path + i, "DHCP.BIN", 9);
    v86buf = vmm_alloc_global_v86(BUFSIZE + 16, 0);
    if (!v86buf) return 0;
    v86buf = (v86buf + 15) & ~15;
    s = text("Network", "ComputerName");
    for (i = 0; s && s[i] && s[i] != ' ' && i < sizeof hostname - 1; i++) hostname[i] = s[i];
    set_ttl = text("MSTCP", "DefaultTTL") != 0;
    s = text("MSTCP", "DHCPMessages");
    if (s && (*s == '1' || (*s | 0x20) == 'y' || (*s | 0x20) == 't')) quiet = 0;
    zero(&r, sizeof r); vmm_cur_vm(&r);
    ints = ((struct client_regs *)CB_CLIENT(r.ebx))->eflags & 0x200;
    lastms = now_ms();
    clock_set();
    cards();
    leases_read();
    vmm_enable_ints(&r);
    td_start(timer, 500, ticked, 0);
    for (k = 0; k < nnics; k++) { nics[k].waiting = 1; begin(&nics[k]); }
    for (k = 0; k < nnics; k++) td_block(nics[k].block);
    booting = 0;
    leases_write();
    if (!ints) { zero(&r, sizeof r); vmm_cur_vm(&r); vmm_disable_ints(&r); }
    return 1;
}
/** @brief The control messages. @param r EAX the message; carry: failed */
void __cdecl vdhcp_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT && !start()) r->eflags |= VF_CF;
    if (r->eax == INIT_COMPLETE) started = 1;
    if (r->eax == SYS_VM_TERMINATE) { if (nnics) leases_write(); started = 0; }
}
