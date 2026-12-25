/**
 * @file main.c
 * @brief VNBT.386: start-up, settings, memory, the timer, addresses that come
 * and go, UDP, and the API of NBTSTAT, IPCONFIG and WINSOCK (nbt.h).
 */
#include "nbt.h"

void __cdecl vmm_cur_vm(struct vregs *r);
void __cdecl vmm_time(struct vregs *r);
vu32 __cdecl vmm_sel_flat(vu32 vm, vu32 sel, vu32 flags);
void __cdecl vmm_profile_int(struct vregs *r);
void __cdecl vmm_profile_hex(struct vregs *r);
void __cdecl vmm_profile_string(struct vregs *r);
void __cdecl vmm_config_dir(struct vregs *r);
void __cdecl vnetbios_register(struct vregs *r);
void __cdecl ifs_version(struct vregs *r);
void __cdecl vtdi_version(struct vregs *r);
void __cdecl vdhcp_version(struct vregs *r);
void *__cdecl ifs_getheap(vu32 n);
void __cdecl ifs_retheap(void *p);
void __cdecl ifs_fillspare(void);
vu32 __cdecl td_start(void *t, vu32 ms, void *proc, vu32 arg);
vu32 __cdecl td_schedule(void *e, vu32 arg);
struct tdi *__cdecl td_lookup(const char *name);
vu32 __cdecl dhcp_query(vu32 ip, vu32 tag, void *to, vu32 *size);
vu32 __cdecl dhcp_request(vu32 op, vu32 ip, void *b, vu32 size);
extern vu32 p_ncb;

struct dev devs[NODEV];
vu32 ndevs, nodetype = 1;
struct tdi *tdi;
char scope[256];
vu32 scopelen;
vu32 set_bcount = 3, set_btime = 750, set_scount = 3, set_stime = 1500, set_cache = 360000, set_names = 17, set_sess = 255,
    set_keep = 0xFFFFFFFF, set_dns, set_down = 15000, set_nsport = 137, set_dnsport = 53, set_refreshop = 8, set_proxy, set_regcheck,
    set_random, set_lmtime = 6000, set_refresh = 960000;
vu32 dns[2];
char lmhosts[130] = "", windir[130] = "", domains[512] = "";
vu32 stat_byb, stat_regb, stat_byw, stat_regw, stat_at;
char stat_names[8][16];
static vu32 ticks, setwins[2], setbcast, autotype, seed;

/* ---- small things ---- */

void copy(void *d, const void *s, vu32 n)
{
    vu8 *p = d;
    const vu8 *q = s;
    for (; n >= 4; n -= 4, p += 4, q += 4) *(vu32 *)p = *(const vu32 *)q;
    while (n--) *p++ = *q++;
}
void zero(void *d, vu32 n) { vu8 *p = d; while (n--) *p++ = 0; }
int same(const void *a, const void *b, vu32 n)
{
    const vu8 *p = a, *q = b;
    while (n && *p == *q) n--, p++, q++;
    return !n;
}
int samename(const char *a, const char *b) { return same(a, b, 16); }
vu32 now(void) { return ticks; }
vu32 chance(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    vmm_time(&r);
    seed = (seed ^ r.eax) * 1103515245u + 12345u;
    return seed >> 8;
}
void request(TREQ *r, vu32 handle, DONE done, void *ctx) { r->handle = handle; r->done = done; r->ctx = ctx; r->status = 0; }
void address(TADDR *a, vu32 ip, vu16 port)
{
    zero(a, sizeof *a);
    a->count = 1; a->len = 14; a->type = 2; a->port = port; a->ip = ip;
}
void __cdecl nothing(void *ctx, vu32 status, vu32 bytes) { (void)ctx; (void)status; (void)bytes; }

/* ---- memory: some of it kept ready, for interrupts ---- */

#define NCLASS 3
static const vu32 sizes[NCLASS] = { 124, 380, 1660 }, wanted[NCLASS] = { 48, 24, 10 };
struct mem { struct mem *next; vu32 class; };
static struct mem *ready[NCLASS];
static vu32 nready[NCLASS];
static vu32 refill[5];                  /* an event of VTDI's */
static vu32 refilling;

void *alloc(vu32 n)
{
    struct mem *m = 0;
    vu32 k, f;
    for (k = 0; k < NCLASS && n > sizes[k]; k++) ;
    if (k < NCLASS) {
        n = sizes[k];
        f = lock();
        if ((m = ready[k]) != 0) { ready[k] = m->next; nready[k]--; }
        if (nready[k] < wanted[k] / 2 && !refilling) { refilling = 1; td_schedule(refill, 0); }
        flags_back(f);
    }
    if (!m && !(m = ifs_getheap(sizeof *m + n))) return 0;
    m->class = k;
    zero(m + 1, n);
    return m + 1;
}
void mfree(void *p)
{
    struct mem *m = (struct mem *)p - 1;
    vu32 k = m->class, f;
    if (k < NCLASS) {
        f = lock();
        if (nready[k] < 2 * wanted[k]) { m->next = ready[k]; ready[k] = m; nready[k]++; m = 0; }
        flags_back(f);
    }
    if (m) ifs_retheap(m);
}
/** @brief The store filled again; not at interrupt time. */
static void __cdecl fill(void *e, vu32 arg)
{
    struct mem *m;
    vu32 k, f;
    (void)e; (void)arg;
    refilling = 0;
    for (k = 0; k < NCLASS; k++) while (nready[k] < wanted[k]) {
        ifs_fillspare();
        if (!(m = ifs_getheap(sizeof *m + sizes[k]))) return;
        m->class = k;
        f = lock(); m->next = ready[k]; ready[k] = m; nready[k]++; flags_back(f);
    }
    ifs_fillspare();
}

/* ---- what is to be done with the interrupts as they were ---- */

struct item { struct item *next; void (*fn)(void *a, vu32 b); void *a; vu32 b; };
static struct item *first, *last, spare[96], *freeitems;

void later(void (*fn)(void *a, vu32 b), void *a, vu32 b)
{
    struct item *i = freeitems;
    if (i) freeitems = i->next;
    else if (!(i = alloc(sizeof *i))) return;
    i->next = 0; i->fn = fn; i->a = a; i->b = b;
    if (last) last->next = i; else first = i;
    last = i;
}
/** @brief Unlock, and do what was noted, in order. Whoever comes in between
 *         (an interrupt, a POST routine's command) takes from the same list. */
void work(vu32 f)
{
    struct item *i, d;
    while ((i = first) != 0) {
        d = *i;
        if (!(first = i->next)) last = 0;
        if (i >= spare && i < spare + 96) { i->next = freeitems; freeitems = i; } else mfree(i);
        flags_back(f);
        d.fn(d.a, d.b);
        lock();
    }
    flags_back(f);
}

/* ---- UDP ---- */

/** an address of ours to receive datagrams at */
struct udp { struct udp *next; struct dev *d; vu16 port; DGFN fn; vu32 handle; };
static struct udp *udps;
/** one that did not come in one piece */
struct part { struct dev *d; DGFN fn; vu32 ip, n; vu16 port; NBUF b; ERECV e; };

static void __cdecl part_done(struct part *p, vu32 status, vu32 bytes)
{
    if (status == T_OK || bytes) p->fn(p->d, p->ip, p->port, (vu8 *)(p + 1), p->n);
    mfree(p);
}
static vu32 __cdecl ev_datagram(struct udp *u, vu32 fromlen, TADDR *from, vu32 optlen, void *opt, vu32 flags, vu32 n, vu32 all,
    vu32 *taken, vu8 *p, ERECV **more)
{
    struct part *x;
    (void)fromlen; (void)optlen; (void)opt; (void)flags;
    *taken = n;
    if (n >= all) { u->fn(u->d, from->ip, from->port, p, n); return T_OK; }
    if (!(x = alloc(sizeof *x + all))) return T_OK;
    x->d = u->d; x->fn = u->fn; x->ip = from->ip; x->port = from->port; x->n = all;
    copy(x + 1, p, n);
    x->b.sig = NBUF_SIG; x->b.data = (vu8 *)(x + 1) + n; x->b.size = all - n;
    x->e.buf = &x->b; x->e.size = all - n; x->e.done = (DONE)part_done; x->e.ctx = x;
    *more = &x->e;
    return T_MORE;
}
/** @brief Receive at a port. @return VTCP's handle, 0: it does not work */
vu32 udp_open(struct dev *d, vu16 port, DGFN fn)
{
    struct udp *u = alloc(sizeof *u);
    TADDR a;
    TREQ r;
    if (!u) return 0;
    address(&a, d->ip, swap16(port));
    request(&r, 0, nothing, 0);
    if (tdi->openaddr(&r, &a, 17, 0) != T_OK) { mfree(u); return 0; }
    u->d = d; u->port = port; u->fn = fn; u->handle = r.handle; u->next = udps; udps = u;
    tdi->setevent(r.handle, EV_DGRAM, ev_datagram, u);
    return r.handle;
}
static void close_address(vu32 *handle)
{
    TREQ r;
    if (!*handle) return;
    request(&r, *handle, nothing, 0);
    *handle = 0;
    tdi->closeaddr(&r);
}
struct pkt *pkt_new(vu32 n)
{
    struct pkt *p = alloc(sizeof *p + n);
    if (p) { p->n = n; p->b.sig = NBUF_SIG; p->b.data = PDATA(p); p->b.size = n; }
    return p;
}
static void __cdecl pkt_sent(struct pkt *p, vu32 status, vu32 bytes) { (void)status; (void)bytes; mfree(p); }
static void pkt_go(struct pkt *p, vu32 n)
{
    TADDR a;
    TINFO i;
    address(&a, p->ip, swap16(p->port));
    zero(&i, sizeof i); i.addrlen = sizeof a; i.addr = &a;
    request(&p->r, p->handle, (DONE)pkt_sent, p);
    if (tdi->senddg(&p->r, &i, p->n, &n, &p->b) != T_PENDING) mfree(p);
}
void pkt_send(struct pkt *p, vu32 handle, vu32 ip, vu16 port)
{
    p->handle = handle; p->ip = ip; p->port = port; p->b.size = p->n;
    if (handle && ip) later((void (*)(void *, vu32))pkt_go, p, 0); else mfree(p);
}

/* ---- addresses ---- */

struct dev *dev_of(vu32 lana)
{
    vu32 i;
    for (i = 0; i < ndevs; i++) if (devs[i].used && devs[i].lana == lana) return &devs[i];
    return 0;
}
static vu32 dhcp_option(struct dev *d, vu32 tag, void *to, vu32 size)
{
    return d->ip && dhcp_query(d->ip, tag, to, &size) == T_OK ? size : 0;
}
/** @brief A card has an address now: its ports opened, its names told. Not at
 *         interrupt time. */
void dev_up(struct dev *d, vu32 ip, vu32 mask)
{
    vu32 w[2], v, f;
    d->ip = ip; d->mask = mask;
    d->bcast = setbcast ? swap32(setbcast) : 0;
    if (!d->bcast && dhcp_option(d, 28, &v, 4) == 4) d->bcast = v;
    if (!d->bcast) d->bcast = ip | ~mask;
    d->wins[0] = setwins[0]; d->wins[1] = setwins[1]; d->windown = 0;
    if (!d->wins[0] && (v = dhcp_option(d, 44, w, 8)) >= 4) { d->wins[0] = w[0]; d->wins[1] = v >= 8 ? w[1] : 0; }
    if (autotype) {
        nodetype = d->wins[0] ? 8 : 1;
        v = 0;
        if (dhcp_option(d, 46, &v, 1) && (v == 1 || v == 2 || v == 4 || v == 8)) nodetype = v;
    }
    if (!scope[0]) {
        char s[256];
        vu32 n = dhcp_option(d, 47, s, 255), i, at = 0;
        s[n] = 0;
        /* the parts with their lengths before them */
        for (i = 0; n && s[0] != '*' && i <= n; i++) if (s[i] == '.' || !s[i]) {
            if (i == at || i - at > 63) { scopelen = 0; break; }
            scope[at] = (char)(i - at); copy(scope + at + 1, s + at, i - at);
            at = scopelen = i + 1;
            if (!s[i]) break;
        }
        if (!scopelen) scope[0] = 0;
    }
    d->h138 = udp_open(d, 138, dg_packet);
    d->h137 = udp_open(d, 137, name_packet);
    sess_open(d);
    f = lock();
    d->open = 1;
    name_all(d);
    work(f);
}
/** @brief The address went. */
void dev_down(struct dev *d)
{
    struct udp *u, **p;
    vu32 f = lock();
    d->open = 0;
    sess_all(d);
    work(f);
    sess_close(d);
    close_address(&d->h137); close_address(&d->h138);
    f = lock();
    for (p = &udps; (u = *p) != 0; ) if (u->d == d) { *p = u->next; mfree(u); } else p = &u->next;
    d->ip = 0;
    flags_back(f);
}
/** @brief VDHCP: an address came or went. */
static void __cdecl moved(void *ctx, vu32 old, vu32 ip, vu32 mask)
{
    struct dev *d = 0;
    vu32 i;
    (void)ctx;
    for (i = 0; i < ndevs && !d; i++) if (devs[i].used && devs[i].ip == old) d = &devs[i];
    if (!d) return;
    if (old == ip) return;
    if (old) dev_down(d);
    if (ip) dev_up(d, ip, mask);
}

/* ---- the timer ---- */

static vu32 timer[8], passed;           /* passed: up to then, ms; 0: it does not run yet */
static vu32 clock(void) { struct vregs r; zero(&r, sizeof r); vmm_time(&r); return r.eax; }
vu32 backlog(void)
{
    vu32 n = passed ? clock() - passed : 0;
    return n > 2000 ? 2000 / TICK : n / TICK;
}
static void __cdecl ticked(void *t, vu32 arg)
{
    struct vregs r;
    vu32 f, i;
    (void)arg;
    td_start(t, TICK, ticked, 0);
    /* (it comes late, never early: so many ticks as time has gone by) */
    zero(&r, sizeof r); vmm_time(&r);
    if (r.eax - passed > 2000) passed = r.eax - 2000;           /* (Windows was busy for long: no burst) */
    while (r.eax - passed >= TICK) {
        passed += TICK;
        f = lock();
        ticks++;
        ask_tick(); files_tick();
        for (i = 0; i < ndevs; i++) if (devs[i].used) { name_tick(&devs[i]); sess_tick(&devs[i]); }
        work(f);
    }
}

/* ---- the API ---- */

/** @brief The functions of NBTSTAT and others. @param b the first buffer, n
 *         its size @param w the second one @return NTSTATUS's low word */
static vu32 api(vu32 fn, vu8 *b, vu32 n, vu8 *w, vu32 wn)
{
    vu32 i, k, f, *v = (vu32 *)b, got = 0, r = 0;
    struct dev *d = ndevs ? &devs[0] : 0;
    struct known *c;
    if (fn == 0x65) { files_read(); return 0; }
    if (!b || !n) return fn >= 0x71 ? 9 : 1;
    switch (fn) {
    case 0x66:                          /* how names were found */
        if (n < 0x94) return 1;
        v[0] = stat_byb; v[1] = stat_regb; v[2] = stat_byw; v[3] = stat_regw; v[4] = stat_at;
        for (i = 0; i < 8; i++) copy(b + 0x14 + 16 * i, stat_names[(stat_at - 1 - i) & 7], 16);
        return 0;
    case 0x67:                          /* sessions */
        f = lock(); r = sess_list(b, n); flags_back(f);
        return r;
    case 0x68:                          /* our names */
        if (!d) return 1;
        f = lock(); r = status_write(d, b, n, 0, &got); flags_back(f);
        return r ? 9 : 0;
    case 0x69:                          /* others' names */
        if (!d) return 1;
        f = lock();
        status_write(d, b, n, 1, &got);
        for (k = 0, c = knowns; c; c = c->next) {
            vu8 *e = b + 60 + 27 * k;
            if (60 + 27 * (k + 1) > n) { r = 9; break; }
            copy(e, c->name, 16);
            e[16] = (vu8)(k + 1); e[17] = c->group ? 0x84 : 4; e[18] = 0;
            i = c->group ? 0 : swap32(c->ip[0]);
            copy(e + 19, &i, 4);
            i = c->preset ? 0xFFFFFFFF : (c->life + SPAN(60000) - 1) / SPAN(60000) * 60;
            copy(e + 23, &i, 4);
            k++;
        }
        flags_back(f);
        *(vu16 *)(b + 58) = (vu16)k;
        return r;
    case 0x71:                          /* our addresses */
        for (i = k = 0; i < ndevs; i++) if (devs[i].ip) { if (4 * k + 8 > n) return 9; v[k++] = swap32(devs[i].ip); }
        v[k] = 0;
        return 0;
    case 0x73: {                        /* another computer's names */
        static struct ncb q;
        char name[16];
        vu32 ip = 0;
        if (!d || !w || wn < 4) return 0xD;
        if (q.ret == 0xFF) return 0x11;
        copy(&ip, w, 4);
        zero(&q, sizeof q); zero(name, 16); name[0] = '*';
        if (!ip) { if (wn < 0x1E) return 0xD; copy(name, w + 14, 16); }
        q.cmd = 0x33; q.buf = b; q.len = (vu16)n; q.lana = d->lana;
        copy(q.call, name, 16);
        if (ip) { f = lock(); r = status_ask(d, &q, swap32(ip), name); q.ret = q.done = (vu8)r; work(f); r = ncb_wait(&q); }
        else r = ncb_command(&q);
        return r == NR_INCOMP ? 9 : r ? 0xB5 : 0;
    }
    case 0x74:                          /* the settings */
        if (n < 0xB6 + scopelen + 1) return 9;
        zero(b, 0xB6 + scopelen + 1);
        for (i = k = 0; i < ndevs; i++) if (devs[i].used) {
            vu8 *e = b + 2 + 22 * k++;
            vu32 x[5], j;
            x[0] = swap32(devs[i].ip); x[1] = swap32(devs[i].wins[0]); x[2] = swap32(devs[i].wins[1]);
            x[3] = swap32(dns[0]); x[4] = swap32(dns[1]);
            for (j = 1; j < 5; j++) if (!x[j]) x[j] = 0x7F000000;
            e[0] = devs[i].lana; copy(e + 2, x, 20);
        }
        *(vu16 *)b = (vu16)k;
        *(vu16 *)(b + 0xB2) = (vu16)nodetype; *(vu16 *)(b + 0xB4) = (vu16)(scopelen + 1);
        copy(b + 0xB6, scope, scopelen);
        return 0;
    }
    return 0xBB;
}
static vu8 *flat(vu32 vm, vu32 seg, vu32 off)
{
    vu32 a;
    if (!seg) return 0;
    if (*(vu32 *)vm & 0x20) { a = vmm_sel_flat(vm, seg & 0xFFFF, 0); return a == 0xFFFFFFFF ? 0 : (vu8 *)(a + (off & 0xFFFF)); }
    return (vu8 *)(CB_HIGH_LINEAR(vm) + ((seg & 0xFFFF) << 4) + (off & 0xFFFF));
}
/** @brief The API: CX the function, ES:BX and DI a buffer, DX:AX and SI
 *         another; AX the result. */
void __cdecl vnbt_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs v;
    vu8 *b, *w;
    vu32 st;
    zero(&v, sizeof v); vmm_cur_vm(&v);
    ifs_fillspare();
    b = flat(v.ebx, c->es, c->ebx); w = flat(v.ebx, c->edx, c->eax);
    st = api(c->ecx & 0xFFFF, b, c->edi & 0xFFFF, w, c->esi & 0xFFFF);
    if (w && (c->esi & 0xFFFF) >= 4 && (c->ecx & 0xFFFF) != 0x73) *(vu32 *)w = st;
    *(vu16 *)&c->eax = (vu16)st;
}

/* ---- start-up ---- */

static const char *setting(const char *section, const char *key)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.esi = (vu32)section; r.edi = (vu32)key;
    vmm_profile_string(&r);
    return r.eflags & VF_CF || !r.edx ? 0 : (const char *)r.edx;
}
static void number(const char *key, vu32 *v, vu32 least)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.eax = *v; r.esi = (vu32)"NBT"; r.edi = (vu32)key;
    vmm_profile_int(&r);
    if (!(r.eflags & (VF_CF | VF_ZF))) *v = r.eax < least ? least : r.eax;
}
/** @brief 1.2.3.4 as an address, the network's way round; 0: none. */
static vu32 dotted(const char **s)
{
    vu32 ip = 0, i, v;
    const char *p = *s;
    while (*p == ' ' || *p == ',' || *p == '\t') p++;
    for (i = 0; i < 4; i++) {
        if (*p < '0' || *p > '9') break;
        for (v = 0; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0';
        ip |= (v & 255) << (8 * i);
        if (i < 3 && *p++ != '.') break;
    }
    while (*p && *p != ' ' && *p != ',') p++;
    *s = p;
    return i == 4 && ip != 0x7F ? ip : 0;
}
static void settings(void)
{
    const char *s;
    struct vregs r;
    vu32 v, i, at;
    number("BcastNameQueryCount", &set_bcount, 1); number("BcastQueryTimeout", &set_btime, 100);
    number("NameSrvQueryCount", &set_scount, 1); number("NameSrvQueryTimeout", &set_stime, 100);
    number("CacheTimeout", &set_cache, 60000); number("NameTableSize", &set_names, 1); number("SessionTableSize", &set_sess, 1);
    number("SessionKeepAlive", &set_keep, 60000); number("EnableDNS", &set_dns, 0); number("WinsDownTimeout", &set_down, 1000);
    number("NameServerPort", &set_nsport, 0); number("DnsServerPort", &set_dnsport, 0); number("RefreshOpCode", &set_refreshop, 8);
    number("EnableProxy", &set_proxy, 0); number("EnableProxyRegCheck", &set_regcheck, 0); number("RandomAdapter", &set_random, 0);
    number("LmhostsTimeout", &set_lmtime, 1000); number("InitialRefreshT.O.", &set_refresh, 8000);
    if (set_proxy > 47) set_proxy = 0;
    if (set_names > 253) set_names = 253;
    if (set_sess > 253) set_sess = 253;
    v = 0;
    number("NodeType", &v, 0);
    if (v == 1 || v == 2 || v == 4 || v == 8) nodetype = v; else autotype = 1;
    if ((s = setting("NBT", "NameServer1")) != 0) setwins[0] = dotted(&s);
    if ((s = setting("NBT", "NameServer2")) != 0) setwins[1] = dotted(&s);
    if (!setwins[0]) { setwins[0] = setwins[1]; setwins[1] = 0; }
    zero(&r, sizeof r); r.esi = (vu32)"NBT"; r.edi = (vu32)"BroadcastAddress";
    vmm_profile_hex(&r);
    if (!(r.eflags & (VF_CF | VF_ZF))) setbcast = r.eax;
    if ((s = setting("DNS", "DNSServers")) != 0) { dns[0] = dotted(&s); dns[1] = dotted(&s); }
    at = 0;
    for (v = 0; v < 2; v++) if ((s = setting("DNS", v ? "DNSDomains" : "DomainName")) != 0 && *s) {
        if (at) domains[at++] = ' ';
        for (; *s && at < sizeof domains - 2; s++) domains[at++] = *s == ',' ? ' ' : *s;
        domains[at] = 0;
    }
    if ((s = setting("NBT", "LmHostFile")) != 0) for (i = 0; s[i] && i < sizeof lmhosts - 1; i++) { lmhosts[i] = s[i]; lmhosts[i + 1] = 0; }
    if ((s = setting("NBT", "ScopeId")) != 0 && *s && *s != '*') {
        for (i = at = 0; i < 255; i++) if (s[i] == '.' || !s[i]) {
            if (i == at || i - at > 63) { scopelen = 0; break; }
            scope[at] = (char)(i - at); copy(scope + at + 1, s + at, i - at);
            at = scopelen = i + 1;
            if (!s[i]) break;
        }
        if (!scopelen) scope[0] = 0;
    }
    zero(&r, sizeof r);
    vmm_config_dir(&r);
    if (!(r.eflags & VF_CF) && r.edx) for (s = (const char *)r.edx, i = 0; s[i] && i < sizeof windir - 1; i++) { windir[i] = s[i]; windir[i + 1] = 0; }
}
static int ask(vu32 entity, vu32 instance, vu32 class, vu32 id, void *b, vu32 *n)
{
    TREQ r;
    TID t;
    NBUF x;
    vu32 ctx[4];
    zero(ctx, sizeof ctx);
    request(&r, 0, nothing, 0);
    t.entity = entity; t.instance = instance; t.class = class; t.type = 0x100; t.id = id;
    x.sig = NBUF_SIG; x.next = 0; x.data = b; x.offset = 0; x.size = *n;
    return tdi->query_ex(&r, &t, &x, n, ctx) == T_OK;
}
static int there(void (__cdecl *get)(struct vregs *))
{
    struct vregs r;
    zero(&r, sizeof r); r.eflags = VF_CF;
    get(&r);
    return !(r.eflags & VF_CF);
}
/** @brief Start: a LANA for each card, with an address or not yet. */
static int start(void)
{
    static vu32 list[64], table[6 * 16], card[80];
    struct vregs r;
    vu32 n, i, k, m, base = 0, idx = 0, b[2];
    if (!there(ifs_version) || !there(vtdi_version) || !(tdi = td_lookup("MSTCP"))) return 0;
    ifs_fillspare();
    settings();
    number("LANABASE", &base, 0);
    for (i = 0; i < 95; i++) spare[i].next = &spare[i + 1];
    freeitems = spare;
    refill[1] = (vu32)fill;
    fill(0, 0);
    files_read();                       /* (now: memory for DOS is only given in this phase) */
    n = sizeof list;
    if (!ask(0, 0, 0x100, 0, list, &n)) return 0;
    for (i = 0; i < n / 8; i++) if (list[2 * i] == 0x301) {
        m = sizeof table;
        if (!ask(0x301, list[2 * i + 1], 0x200, 0x102, table, &m)) continue;
        for (k = 0; k < m / 24 && ndevs < NODEV; k++) {
            struct dev *d = &devs[ndevs];
            vu32 ip = table[6 * k], j, z;
            if ((ip & 0xFF) == 0x7F) continue;
            zero(&r, sizeof r);
            r.eax = base + idx++; r.ebx = 1; r.edx = p_ncb;
            vnetbios_register(&r);
            if (r.eflags & VF_CF) continue;
            d->used = 1; d->lana = (vu8)r.eax; d->nextname = d->nextlsn = 1;
            for (j = 0; j < n / 8; j++) if (list[2 * j] == 0x200) {
                z = sizeof card;
                if (ask(0x200, list[2 * j + 1], 0x200, 1, card, &z) && card[0] == table[6 * k + 1]) copy(d->card, card + 5, 6);
            }
            ndevs++;
            if (ip) dev_up(d, ip, table[6 * k + 2]);
        }
    }
    if (!ndevs) return 0;
    if (there(vdhcp_version)) { b[0] = (vu32)moved; b[1] = 0; dhcp_request(1, 0, b, 8); }
    passed = clock();
    td_start(timer, TICK, ticked, 0);
    return 1;
}
/** @brief The control messages. @param r EAX the message; carry: failed */
void __cdecl vnbt_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT && !start()) r->eflags |= VF_CF;
}
