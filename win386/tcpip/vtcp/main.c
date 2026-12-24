/**
 * @file main.c
 * @brief VTCP.386: start-up, settings, memory, what is to be called, the
 * timer, the API for programs (ARCHITECTURE.md 12.33).
 */
#include "tcp.h"

struct ipinfo ip;
void *prot_tcp, *prot_udp;
vu32 set_deadgw = 1, set_pmtu = 1, set_blackhole = 0, set_katime = 7200000, set_kaint = 1000, set_window = 0,
     set_maxconn = 100, set_synretries = 3, set_retries = 5, set_bsdurg = 1;
vu32 tcpstats[15], udpstats[5], tick, starttime, elist[64], nelist;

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

/** @brief The pseudo header's sum. */
vu32 pseudo(vu32 src, vu32 dst, vu32 proto, vu32 n)
{
    vu32 h[3];
    h[0] = src; h[1] = dst; h[2] = proto << 8 | (vu32)swap16((vu16)n) << 16;
    return cksum(h, 12, 0);
}

/* ---- buffers ---- */

/** @brief Bytes into a chain of buffers. @param b it @param at from where
 *  @param s the bytes @param n how many @return how many went in */
vu32 bufs_put(NBUF *b, vu32 at, const vu8 *s, vu32 n)
{
    vu32 done = 0, k;
    for (; b && n; b = b->next) {
        if (at >= b->size) { at -= b->size; continue; }
        k = b->size - at; if (k > n) k = n;
        copy(b->data + at, s, k);
        s += k; n -= k; done += k; at = 0;
    }
    return done;
}
/** @brief Bytes out of one. */
vu32 bufs_get(NBUF *b, vu32 at, vu8 *d, vu32 n)
{
    vu32 done = 0, k;
    for (; b && n; b = b->next) {
        if (at >= b->size) { at -= b->size; continue; }
        k = b->size - at; if (k > n) k = n;
        copy(d, b->data + at, k);
        d += k; n -= k; done += k; at = 0;
    }
    return done;
}
/** @brief Bytes out of what IP received (as many as there are). */
void rbuf_get(RBUF *b, vu32 at, vu8 *d, vu32 n)
{
    vu32 k;
    for (; b && n; b = b->next) {
        if (at >= b->size) { at -= b->size; continue; }
        k = b->size - at; if (k > n) k = n;
        copy(d, b->data + at, k);
        d += k; n -= k; at = 0;
    }
}

/* ---- packets ---- */

#define PKTROOM 1560                    /* of those kept for the next time */
#define PKTKEPT 32
static struct pkt *pkts;                /* (linked by b[0].next) */
static vu32 npkts;

/** @brief A packet. @param hdr our header's size @param n data's
 *  @return it, or 0 */
struct pkt *pkt_new(vu32 hdr, vu32 n)
{
    struct pkt *p;
    vu32 room = 20 + hdr + n, f = lock();
    if (room <= PKTROOM && pkts) { p = pkts; pkts = (struct pkt *)p->b[0].next; npkts--; }
    else {
        if (room < PKTROOM) room = PKTROOM;
        p = ifs_getheap(sizeof *p + room);
        if (p) p->room = room;
    }
    unlock(f);
    if (!p) return 0;
    p->b[0].sig = p->b[1].sig = NBUF_SIG;
    p->b[0].next = n ? &p->b[1] : 0; p->b[1].next = 0;
    p->b[0].data = p->data; p->b[0].offset = p->b[1].offset = 0; p->b[0].size = hdr;
    p->b[1].data = p->data + 20 + hdr; p->b[1].size = n;
    return p;
}
/** @brief A packet back. @param p it */
void pkt_free(struct pkt *p)
{
    vu32 f = lock();
    if (p->room == PKTROOM && npkts < PKTKEPT) { p->b[0].next = (NBUF *)pkts; pkts = p; npkts++; p = 0; }
    unlock(f);
    mfree(p);
}
/** @brief IP is done with one. @param ctx it */
void __cdecl pkt_sent(void *ctx, NBUF *b) { (void)b; pkt_free(ctx); }

/* ---- what is to be called ---- */

/** a completion to be made */
struct cmpl { struct cmpl *next; DONE done; void *ctx; vu32 status, bytes; };
#define NSPARE 64
static struct cmpl spare[NSPARE], *freec, *first, *last;
static struct tcb *workq, *worklast;
static vu32 deep;
static vu32 again[6];                   /* VTDI's event: the rest of the work */

/** @brief A completion to be made by work(). Locked. */
void later(DONE done, void *ctx, vu32 status, vu32 bytes)
{
    struct cmpl *c = freec;
    if (!done) return;
    if (c) freec = c->next;
    else if (!(c = alloc(sizeof *c))) return;   /* (nothing better is left to do) */
    c->next = 0; c->done = done; c->ctx = ctx; c->status = status; c->bytes = bytes;
    if (last) last->next = c; else first = c;
    last = c;
}
/** @brief A connection to be seen to by work(). Locked. @param t it */
void workon(struct tcb *t)
{
    if (t->onlist) return;
    t->onlist = 1; t->refs++; t->nextwork = 0;
    if (worklast) worklast->nextwork = t; else workq = t;
    worklast = t;
}
/** @brief The completions noted are made: before anything else a client is
 *         told, who goes by that order. Locked, unlocked for each. */
void run_done(vu32 f)
{
    struct cmpl *c, d;
    while ((c = first) != 0) {
        d = *c;
        first = c->next; if (!first) last = 0;
        if (c >= spare && c < spare + NSPARE) { c->next = freec; freec = c; } else mfree(c);
        unlock(f);
        d.done(d.ctx, d.status, d.bytes);
        lock();
    }
}
/** @brief Everything noted is done. Comes locked, goes unlocked. @param f
 *         the interrupt flag to do it with */
void work(vu32 f)
{
    struct tcb *t;
    if (deep >= 6) {            /* (calls inside calls: the rest from an event) */
        if (first || workq) td_schedule(again, 0);
        unlock(f);
        return;
    }
    deep++;
    for (;;) {
        run_done(f);
        if (!(t = workq)) break;
        workq = t->nextwork; if (!workq) worklast = 0;
        t->onlist = 0;
        tcb_work(t, f);
        tcb_unref(t);
    }
    deep--;
    unlock(f);
}
/** @brief The rest, from an event. */
static void __cdecl rest(void *e, vu32 arg) { vu32 f = lock(); (void)e; (void)arg; work(f); }

/* ---- numbers nobody can guess ---- */

static vu32 pool[4] = { 0x243F6A88, 0x85A308D3, 0x13198A2E, 0x03707344 }, key[2];
static int keyed;

static vu32 rol(vu32 v, vu32 n);
#pragma aux rol = "rol eax, cl" parm [eax] [ecx] value [eax] modify exact [eax];

/** @brief SipHash's round, on four numbers of 32 bits (HalfSipHash). */
static void sipround(vu32 *v)
{
    v[0] += v[1]; v[1] = rol(v[1], 5) ^ v[0]; v[0] = rol(v[0], 16);
    v[2] += v[3]; v[3] = rol(v[3], 8) ^ v[2];
    v[0] += v[3]; v[3] = rol(v[3], 7) ^ v[0];
    v[2] += v[1]; v[1] = rol(v[1], 13) ^ v[2]; v[2] = rol(v[2], 16);
}
/** @brief The timer chip's count since Windows started, 840 ns each. */
static vu32 finetime(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    vtd_real_time(&r);
    return r.eax;
}
/** @brief Something from outside went by: when, to 840 ns, and what it was
 *         go into the key to come. @param v something of it */
void stir(vu32 v)
{
    vu32 f, t;
    if (keyed) return;                  /* (the key must stay as it is then) */
    t = finetime();
    f = lock();
    pool[3] ^= t; sipround(pool); pool[0] ^= t; pool[1] ^= v; sipround(pool);
    unlock(f);
}
/** @brief A new connection's first sequence number: a clock (4 us), so that
 *         the same ports do not meet their old numbers, plus a hash of who
 *         talks to whom with a key only we know, so that nobody else can
 *         tell (RFC 6528). Microsoft's is the clock alone, in milliseconds. */
vu32 first_seq(vu32 laddr, vu32 raddr, vu32 ports)
{
    vu32 v[4], m[3], i;
    if (!keyed) {
        for (i = 0; i < 4; i++) { stir(tick); sipround(pool); }
        key[0] = pool[0] ^ pool[1]; key[1] = pool[2] ^ pool[3]; keyed = 1;
    }
    m[0] = laddr; m[1] = raddr; m[2] = ports;
    v[0] = key[0]; v[1] = key[1]; v[2] = 0x6C796765 ^ key[0]; v[3] = 0x74656462 ^ key[1];
    for (i = 0; i < 3; i++) { v[3] ^= m[i]; sipround(v); sipround(v); v[0] ^= m[i]; }
    v[2] ^= 0xFF;
    for (i = 0; i < 4; i++) sipround(v);
    return (v[1] ^ v[3]) + now_ms() * 250;
}

/* ---- the timer ---- */

static vu32 timer[6];
/** @brief 100 ms went by. */
static void __cdecl ticked(void *t, vu32 arg)
{
    vu32 f;
    (void)arg;
    td_start(t, 100, ticked, 0);
    ifs_fillspare();
    f = lock();
    tick++;
    tcp_tick();
    work(f);
}

/* ---- start-up ---- */

/** @brief One of SYSTEM.INI's [MSTCP] settings. @param key its name
 *  @param v its default, then it @param yesno */
static void setting(const char *key, vu32 *v, int yesno)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.eax = *v; r.esi = (vu32)"MSTCP"; r.edi = (vu32)key;
    if (yesno) vmm_profile_bool(&r); else vmm_profile_int(&r);
    if (!(r.eflags & (VF_CF | VF_ZF))) *v = r.eax;
}
/** @brief Is a device there? @param get its version service */
static int there(void (__cdecl *get)(struct vregs *))
{
    struct vregs r;
    zero(&r, sizeof r); r.eflags = VF_CF;
    get(&r);
    return !(r.eflags & VF_CF);
}

/** @brief Start. @return 1 when all is there */
static int start(void)
{
    int i;
    if (!there(vtdi_version) || !there(ifs_version) || !there(vip_version)) return 0;
    setting("DeadGWDetect", &set_deadgw, 1); setting("PMTUDiscovery", &set_pmtu, 1);
    setting("PMTUBlackHoleDetect", &set_blackhole, 1); setting("KeepAliveTime", &set_katime, 0);
    setting("KeepAliveInterval", &set_kaint, 0); setting("DefaultRcvWindow", &set_window, 0);
    setting("MaxConnections", &set_maxconn, 0); setting("MaxConnectRetries", &set_synretries, 0);
    setting("MaxDataRetries", &set_retries, 0); setting("BSDUrgent", &set_bsdurg, 1);
    starttime = now_ms();
    stir(starttime);
    set_katime /= 100; set_kaint /= 100;
    if (!set_kaint) set_kaint = 1;
    if (set_window > 0xFFFF) set_window = 0xFFFF;
    for (i = 0; i < NSPARE; i++) { spare[i].next = freec; freec = &spare[i]; }
    again[1] = (vu32)rest;
    if (ip_getinfo(&ip, sizeof ip) || ip.version != 1) return 0;
    tcpstats[ts_algo] = 4; tcpstats[ts_rtomin] = 300; tcpstats[ts_rtomax] = 240000; tcpstats[ts_maxconn] = 0xFFFFFFFF;
    if (!(prot_tcp = ip_register(6, tcp_rcv, pkt_sent, tcp_status, 0))) return 0;
    if (!(prot_udp = ip_register(17, udp_rcv, pkt_sent, udp_status, 0)) || !tdi_init()) {
        ip_register(6, 0, 0, 0, 0);
        if (prot_udp) ip_register(17, 0, 0, 0, 0);
        return 0;
    }
    elist[0] = 0x400; elist[1] = 0; elist[2] = 0x401; elist[3] = 0; nelist = 2;
    ip.getelist(elist, &nelist);
    td_start(timer, 100, ticked, 0);
    return 1;
}

/** @brief The control messages. @param r EAX the message; carry: failed */
void __cdecl tcp_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT && !start()) r->eflags |= VF_CF;
}

/* ---- programs (NETSTAT, ARP, ROUTE): INT 2Fh AX=1684h, BX=048Ah ---- */

vu32 __cdecl tdi_query_ex(TREQ *r, TID *id, NBUF *b, vu32 *size, void *ctx);
vu32 __cdecl tdi_set_ex(TREQ *r, TID *id, void *b, vu32 size);

/** @brief A program's far pointer. @param vm its VM @param p where it stands */
static void *flat(vu32 vm, vu16 *p)
{
    vu32 *cb = (vu32 *)vm, a;
    if (!p[0] && !p[1]) return 0;
    if (cb[0] & 0x20) {                 /* VMStat_PM_Exec */
        a = vmm_sel_flat(vm, p[1], 0);
        return a == 0xFFFFFFFF ? 0 : (void *)(a + p[0]);
    }
    return (void *)(cb[1] + ((vu32)p[1] << 4) + p[0]);
}
/** @brief The API: the arguments are on the program's stack, a word the
 *         function (0 ask, 1 set), then far pointers. @param r EBP the
 *         program's registers */
void __cdecl tcp_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs v;
    vu16 *a;
    vu32 vm, res = 0xFFFF, *size;
    TREQ q;
    TID *id;
    void *buf;
    zero(&v, sizeof v); vmm_cur_vm(&v); vm = v.ebx;
    v.eax = 0x3430; v.ebp = r->ebp; v.ebx = vm; vmm_map_flat(&v);
    a = (vu16 *)v.eax;
    if (a != (vu16 *)0xFFFFFFFF && a[0] <= 1) {
        id = flat(vm, a + 1); buf = flat(vm, a + 3); size = flat(vm, a + 5);
        zero(&q, sizeof q);
        if (!id || !size) res = T_PARAM;
        else if (a[0] == 0) {
            NBUF b;
            b.sig = NBUF_SIG; b.next = 0; b.data = buf; b.offset = 0; b.size = buf ? *size : 0;
            res = tdi_query_ex(&q, id, &b, size, flat(vm, a + 7));
        } else res = tdi_set_ex(&q, id, buf, *size);
    }
    *(vu16 *)&c->eax = (vu16)res;
}
