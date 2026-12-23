/**
 * @file main.c
 * @brief VSERVER.386: start-up, the server's virtual machine and its loop,
 * DOS calls, the NetBIOS sessions (ARCHITECTURE.md 12.28).
 *
 * The first call of the protected-mode API (WFWNET.DRV makes one as
 * Windows starts) creates the server's virtual machine, whose program is
 * the DOS part of VSERVER.386 (stub.asm). It calls the V86 API and stays in
 * it: all requests are answered there, one after the other, so that DOS
 * calls can be made. The transport's completions (NCB POSTs, at interrupt
 * time too) only mark their session and wake that loop.
 *
 * A session has one operation of the transport's under way at a time:
 * listening, receiving a request, sending its reply. A client may have
 * sent the next request meanwhile; the transport keeps it.
 */
#include "srv.h"

void __cdecl vmm_get_cur_vm(struct vregs *r);
void __cdecl vmm_get_sys_vm(struct vregs *r);
void __cdecl vmm_call_global_event(struct vregs *r);
void __cdecl vmm_adjust_prio(struct vregs *r);
void __cdecl vmm_create_sem(struct vregs *r);
void __cdecl vmm_wait_sem(struct vregs *r);
void __cdecl vmm_signal_sem(struct vregs *r);
void __cdecl vmm_time_out(struct vregs *r);
void __cdecl vmm_set_slice(struct vregs *r);
void __cdecl vmm_system_time(struct vregs *r);
void __cdecl vmm_exec_time(struct vregs *r);
void __cdecl vmm_nest_v86(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_resume_exec(struct vregs *r);
void __cdecl vmm_end_nest(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
void __cdecl vmm_system_control(struct vregs *r);
void __cdecl vmm_profile_string(struct vregs *r);
void __cdecl vmm_config_dir(struct vregs *r);
void __cdecl vnetbios_submit(struct vregs *r);
void __cdecl vnetbios_enum(struct vregs *r);
void __cdecl ifs_net_time(struct vregs *r);
void __cdecl ifs_dos_call(struct vregs *r);
void __cdecl vnetsup_config(struct vregs *r);
vu32 __cdecl vnetsup_status(vu32 what, vu32 version, vu32 device);
extern vu32 p_nb_post, p_wake_event, p_tick;

struct tables *T = 0;
char computer[17] = { 1 }, comment[49] = { 1 }, workgroup[17] = { 1 }, windir[130] = { 1 };
static char stubpath[140] = { 1 }, startdir[130] = { 1 };
vu32 srv_vm = 0, sys_vm = 0, priority = 80, cpu_server = 0;
vu32 xlin = 0, xseg = 0, xoff = 0;
static vu32 xpsp = 0;                   /* the DOS program's */
int audit_on = 0, audit_kb = 50;
vu32 audit_events = 0;
static vu32 autodisc = 60;              /* minutes; 0 never */
static vu32 enabled = 0, tried = 0, quit = 0, sem = 0, waking = 0, debug = 0;
static struct client_regs saved = { 1 };

/** @brief A LANA: our name on it. */
static struct lana {
    vu8 used, named, adding, num;
    vu32 done, again;                   /* the name's NCB ended; when to try again */
    struct ncb n;
} lanas[NLANA] = { 1 };

/* ---- small things ---- */

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

/** @brief A line for COM1 with [network] ServerDebug=1. */
void dbg(const char *s)
{
    int i;
    if (!debug)
        return;
    for (; *s; s++) {
        for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
        outb(0x3F8, *s);
    }
}
void dbgx(vu32 v)
{
    char s[10];
    int i;
    for (i = 0; i < 8; i++)
        s[i] = "0123456789ABCDEF"[v >> (28 - 4 * i) & 15];
    s[8] = ' ';
    s[9] = 0;
    dbg(s);
}

void copy(void *d, const void *s, vu32 n)
{
    vu8 *a = d;
    const vu8 *b = s;
    if (a > b && a < b + n)
        while (n--)
            a[n] = b[n];
    else
        while (n--)
            *a++ = *b++;
}
void zero(void *d, vu32 n)
{
    vu8 *a = d;
    while (n--)
        *a++ = 0;
}
int len(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}
char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
int same(const char *a, const char *b)
{
    while (*a && up(*a) == up(*b))
        a++, b++;
    return up(*a) == up(*b);
}
int same_bytes(const void *a, const void *b, vu32 n)
{
    const vu8 *p = a, *q = b;
    while (n && *p == *q)
        n--, p++, q++;
    return !n;
}
int same_case(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}
void copys(char *d, const char *s, int size)
{
    while (--size > 0 && *s)
        *d++ = *s++;
    *d = 0;
}
vu32 r16(const vu8 *p) { return p[0] | p[1] << 8; }
vu32 r32(const vu8 *p) { return r16(p) | r16(p + 2) << 16; }
void w16(vu8 *p, vu32 v) { p[0] = (vu8)v; p[1] = (vu8)(v >> 8); }
void w32(vu8 *p, vu32 v) { w16(p, v); w16(p + 2, v >> 16); }

vu32 now(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    ifs_net_time(&r);
    return r.eax;
}
vu32 ticks(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    vmm_system_time(&r);
    return r.eax;
}

/* ---- waking the loop ---- */

/** @brief The global event: here the VMM's services may be used. */
void __cdecl wake_event(struct vregs *r0)
{
    struct vregs r;
    (void)r0;
    waking = 0;
    zero(&r, sizeof r);
    r.eax = sem;
    vmm_signal_sem(&r);
}

/** @brief Wakes the server's loop, from anywhere. */
void wake(void)
{
    struct vregs r;
    if (waking || !sem)
        return;
    waking = 1;
    zero(&r, sizeof r);
    r.esi = p_wake_event;
    vmm_call_global_event(&r);
}

static void set_tick(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.eax = 200;
    r.esi = p_tick;
    vmm_time_out(&r);
}
/** @brief Five times a second: what waits for time. */
void __cdecl tick(struct vregs *r)
{
    (void)r;
    if (!srv_vm)
        return;
    wake();
    set_tick();
}

/* ---- the transport ---- */

/** @brief An NCB has ended (its POST: EBX the NCB; maybe an interrupt). */
void __cdecl nb_post(struct vregs *r)
{
    struct ncb *n = (struct ncb *)r->ebx;
    int i;
    if (browser_post(n))
        return;
    for (i = 0; i < NSESS; i++) {
        if (n == &T->sess[i].n)
            T->sess[i].done = 1;
        else if (n == &T->sess[i].hn)
            T->sess[i].hdone = 1;
    }
    for (i = 0; i < NLANA; i++)
        if (n == &lanas[i].n)
            lanas[i].done = 1;
    wake();
}

/** @brief Hands an NCB to the transport. One refused at once ends as if by
 * its POST. */
static void submit(struct ncb *n, vu32 *done)
{
    struct vregs r;
    n->post = p_nb_post;
    n->ret = n->done = 0xFF;
    *done = 0;
    zero(&r, sizeof r);
    r.ebx = (vu32)n;
    vnetbios_submit(&r);
    if ((r.eax & 0xFF) && !*done) {
        n->ret = (vu8)r.eax;
        *done = 1;
        wake();
    }
}

void ncb_submit(struct ncb *n, vu32 *done) { submit(n, done); }
vu32 lana_name(vu32 l) { return lanas[l].num; }

static void listen_on(struct sess *s, int l)
{
    zero(&s->n, sizeof s->n);
    s->op = OP_LISTEN;
    s->lana = (vu8)l;
    s->n.cmd = 0x91;
    s->n.lana = (vu8)l;
    s->n.num = lanas[l].num;
    s->n.call[0] = '*';
    copy(s->n.name, computer, 16);
    s->n.name[15] = 0x20;
    s->n.sto = 60;                      /* half seconds: a client that takes nothing */
    submit(&s->n, &s->done);
}

static void receive(struct sess *s)
{
    zero(&s->n, sizeof s->n);
    s->op = OP_RECV;
    if (s->ipx) {                       /* (nwlink.c listens for all) */
        wake();
        return;
    }
    s->n.cmd = 0x95;
    s->n.lana = s->lana;
    s->n.lsn = s->lsn;
    s->n.num = lanas[s->lana].num;
    if (s->raw) {                       /* data without a header (WRITE RAW) */
        s->n.buf = (vu32)s->big;
        s->n.len = (vu16)s->bigsize;
    } else {
        s->n.buf = (vu32)s->rx;
        s->n.len = RXSIZE;
    }
    submit(&s->n, &s->done);
}

static void send(struct sess *s, vu8 *buf, vu32 n)
{
    zero(&s->n, sizeof s->n);
    s->op = OP_SEND;
    if (buf == s->tx)
        s->txlen = n;
    if (s->ipx) {
        nw_send(s, buf, n);
        return;
    }
    s->n.cmd = 0x94;
    s->n.lana = s->lana;
    s->n.lsn = s->lsn;
    s->n.num = lanas[s->lana].num;
    s->n.buf = (vu32)buf;
    s->n.len = (vu16)n;
    submit(&s->n, &s->done);
}
void send_reply(struct sess *s, vu32 n) { send(s, s->tx, n); }
void send_raw(struct sess *s, vu8 *buf, vu32 n) { send(s, buf, n); }

/** @brief Ends a session; what is under way on it ends with an error, and
 * then it is cleared away. */
void hangup(struct sess *s)
{
    if (s->closing || s->op == OP_FREE || s->op == OP_LISTEN)
        return;
    s->closing = 1;
    if (s->ipx) {                       /* (nobody is told; the loop clears it away) */
        s->op = OP_WAIT;
        s->hdone = 1;
        wake();
        return;
    }
    zero(&s->hn, sizeof s->hn);
    s->hn.cmd = 0x92;
    s->hn.lana = s->lana;
    s->hn.lsn = s->lsn;
    submit(&s->hn, &s->hdone);
}

/** @brief A session is over: its files, trees and buffers go. */
void session_gone(struct sess *s)
{
    vu8 *rx = s->rx, *tx = s->tx;
    int i;
    for (i = 0; i < NFILE; i++)
        if (T->file[i].s == s)
            smb_close_file(&T->file[i], 0);
    for (i = 0; i < NTREE; i++)
        if (T->tree[i].s == s)
            smb_drop_tree(&T->tree[i]);
    for (i = 0; i < s->nodd; i++)
        audit(AU_DISCONN, s, s->odd[i], s->oddfull[i]);
    trans_free(s);
    if (s->ipx)
        nw_gone(s);
    if (s->big)
        _HeapFree((vu32)s->big, 0);
    zero(s, sizeof *s);
    s->rx = rx;
    s->tx = tx;
}

/** @brief A session begins; its first request is awaited. @param client the
 * computer's name, 16 bytes */
void sess_begin(struct sess *s, const vu8 *client)
{
    copy(s->client, client, 15);
    s->client[15] = ' ';
    s->client[16] = 0;
    s->since = s->active = now();
    s->proto = 1;
    s->dialect = -1;
    s->maxbuf = 0xFFFF;
    receive(s);
}

/** @brief The buffers a session needs. @return 0: no memory */
static int buffers(struct sess *s)
{
    return (s->rx || (s->rx = (vu8 *)_HeapAllocate(RXSIZE, 0)) != 0)
           && (s->tx || (s->tx = (vu8 *)_HeapAllocate(TXSIZE, 0)) != 0);
}
struct sess *sess_new(void)
{
    int i;
    for (i = 0; i < NSESS; i++)
        if (T->sess[i].op == OP_FREE)
            return buffers(&T->sess[i]) ? &T->sess[i] : 0;
    return 0;
}

/** @brief What the end of a session's operation brings. */
void session_event(struct sess *s)
{
    vu32 op = s->op, ret = s->n.ret;
    s->done = 0;
    if (op == OP_LISTEN) {
        if (ret) {                      /* (no room in the transport: later) */
            dbg("SRV listen "); dbgx(ret); dbg("\r\n");
            s->op = OP_IDLE;
            s->since = ticks();
            return;
        }
        s->lsn = s->n.lsn;
        sess_begin(s, (vu8 *)s->n.call);
        return;
    }
    if (ret && !(op == OP_RECV && ret == 6)) {
        s->op = OP_WAIT;
        if (!s->closing)
            hangup(s);
        if (s->closing && !s->hdone && s->hn.done == 0xFF)
            return;                     /* the hang-up's end comes too */
        session_gone(s);
        return;
    }
    if (op == OP_SEND) {
        if (s->more && s->more(s))
            return;
        s->more = 0;
        if (s->big && !s->raw) {
            _HeapFree((vu32)s->big, 0);
            s->big = 0;
        }
        receive(s);
        return;
    }
    if (op == OP_RECV) {
        s->rxlen = s->n.len;
        s->active = now();
        if (s->raw) {
            int (*f)(struct sess *) = s->raw;
            s->raw = 0;
            f(s);
        } else
            smb_request(s);
        if (s->op == OP_RECV)           /* a request without a reply */
            receive(s);
    }
}

/** @brief Our name on a LANA, and enough sessions listening. */
static void lana_work(int l)
{
    struct lana *a = &lanas[l];
    int i, idle = 0;
    struct sess *spare = 0;
    if (!a->used)
        return;
    if (!a->named) {
        if (a->adding && a->done) {
            a->adding = 0;
            a->done = 0;
            dbg("SRV name "); dbgx(l); dbgx(a->n.ret); dbg("\r\n");
            if (!a->n.ret || a->n.ret == 0x0D) {
                a->named = 1;
                a->num = a->n.num;
                browser_up(l);
            } else
                a->again = ticks() + 5000;
        } else if (!a->adding && (int)(ticks() - a->again) >= 0) {
            zero(&a->n, sizeof a->n);
            a->n.cmd = 0xB0;
            a->n.lana = (vu8)l;
            copy(a->n.name, computer, 16);
            a->n.name[15] = 0x20;
            a->adding = 1;
            submit(&a->n, &a->done);
        }
        return;
    }
    for (i = 0; i < NSESS; i++) {
        struct sess *s = &T->sess[i];
        if (s->op == OP_IDLE && ticks() - s->since > 2000)
            s->op = OP_FREE;
        if ((s->op == OP_LISTEN || s->op == OP_IDLE) && s->lana == l)
            idle++;
        else if (s->op == OP_FREE && !spare)
            spare = s;
    }
    if (idle < NIDLE && spare) {
        if (!buffers(spare))
            return;
        listen_on(spare, l);
        wake();                         /* (and the next) */
    }
}

/* ---- DOS ---- */

/**
 * @brief INT 21h in the server's virtual machine (inside its V86 API call
 * only).
 * @param d the registers, and back the ones DOS left
 * @return 0, or DOS's extended error
 */
int dos(struct dosregs *d)
{
    struct client_regs *c = (struct client_regs *)CB_CLIENT(srv_vm);
    struct vregs r;
    int again;
    for (again = 0; again < 2; again++) {
        c->eax = d->ax; c->ebx = d->bx; c->ecx = d->cx; c->edx = d->dx;
        c->esi = d->si; c->edi = d->di;
        c->ds = (vu16)d->ds; c->es = (vu16)d->es;
        c->eflags = c->eflags & ~0x401u | 0x200;
        zero(&r, sizeof r);
        r.eax = 0x21;
        r.ebx = srv_vm;
        r.ebp = (vu32)c;
        vmm_exec_int(&r);
        if (again)
            return (int)(c->eax & 0xFFFF);
        d->ax = c->eax & 0xFFFF; d->bx = c->ebx & 0xFFFF;
        d->cx = c->ecx & 0xFFFF; d->dx = c->edx & 0xFFFF;
        d->si = c->esi & 0xFFFF; d->di = c->edi & 0xFFFF;
        d->ds = c->ds; d->es = c->es;
        d->cf = c->eflags & 1;
        if (!d->cf)
            return 0;
        {                               /* the extended error */
            static struct dosregs e = { 1 };
            zero(&e, sizeof e);
            e.ax = 0x5900;
            e.ds = xseg;
            d = &e;
        }
    }
    return 31;
}

/**
 * @brief The same call for a file system that is not DOS's (a network drive
 * shared again, 32-bit file access): behind the 16 words IFSMGR's service
 * has linear addresses: DS:DX's, the DTA's, the PSP's.
 * @return DOS's error, 0, or -1: DOS has to do it
 */
static int ifs_call(vu8 *p, struct dosregs *d)
{
    struct client_regs *c = (struct client_regs *)CB_CLIENT(srv_vm);
    struct vregs r;
    w32(p + 22, CB_HIGH_LINEAR(srv_vm) + (d->ds << 4) + (d->dx & 0xFFFF));
    w32(p + 26, xlin + 0x140);
    w32(p + 30, CB_HIGH_LINEAR(srv_vm) + (xpsp << 4));
    c->eax = d->ax; c->ebx = d->bx; c->ecx = d->cx; c->edx = d->dx;
    c->esi = d->si; c->edi = d->di;
    c->ds = (vu16)d->ds; c->es = (vu16)d->es;
    c->eflags &= ~1u;
    zero(&r, sizeof r);
    r.ebx = srv_vm;
    r.eax = r.esi = (vu32)p;
    r.ecx = d->ax >> 8;
    r.ebp = (vu32)c;
    ifs_dos_call(&r);
    if (r.eflags & VF_CF)
        return -1;
    if (debug > 1) {
        dbg("SRV ifs "); dbgx(d->ax); dbgx(r.eax); dbgx(c->eax); dbgx(c->ecx); dbgx(c->eflags); dbg("\r\n");
    }
    d->ax = c->eax & 0xFFFF; d->bx = c->ebx & 0xFFFF;
    d->cx = c->ecx & 0xFFFF; d->dx = c->edx & 0xFFFF;
    d->si = c->esi & 0xFFFF; d->di = c->edi & 0xFFFF;
    d->cf = c->eflags & 1;
    return d->cf ? (int)d->ax : 0;
}

/** @brief A DOS call for a client: INT 21h AX=5D00h with its machine and
 * process number, which SHARE goes by. The machine's own number is 0. */
int sdos(struct sess *s, vu32 pid, struct dosregs *d)
{
    vu8 *p = (vu8 *)xlin;
    static struct dosregs q = { 1 };
    int e;
    w16(p, d->ax); w16(p + 2, d->bx); w16(p + 4, d->cx); w16(p + 6, d->dx);
    w16(p + 8, d->si); w16(p + 10, d->di); w16(p + 12, d->ds); w16(p + 14, d->es);
    w16(p + 16, 0);
    w16(p + 18, 0x8000 + (s ? (vu32)(s - T->sess) + 1 : 0));
    w16(p + 20, pid);
    if ((e = ifs_call(p, d)) >= 0)
        return e;
    zero(&q, sizeof q);
    q.ax = 0x5D00;
    q.ds = xseg;
    q.dx = xoff;
    if (debug > 1) {
        dbg("SRV call "); dbgx(r32(p)); dbgx(r32(p + 4)); dbg((char *)p + 0x22); dbg("\r\n");
    }
    e = dos(&q);
    *d = q;
    if (debug > 1 || (e && debug)) {
        dbg("SRV dos "); dbgx(r32(p)); dbgx(e); dbg((char *)p + 0x22); dbg("\r\n");
    }
    return e;
}

/* ---- the virtual machine ---- */

/** @brief The block the VMM and SHELL make a virtual machine from (as
 * SHELL's function 3 has it: 12.11). */
#pragma pack(1)
static struct {
    vu32 flags, video;
    vu32 prog; vu16 z1;
    vu32 tail; vu16 z2;
    vu32 dir; vu16 z3;
    vu16 want, need, fore, back, ems, emsneed, xms, xmsneed;
    vu16 z4[2];
    char title[32];
    vu32 z5[8];
} vmb = { 0x40040002, 0x1F };
#pragma pack()

/** @brief Creates the server's virtual machine (the API's first call). */
void start_server(struct vregs *r0)
{
    struct vregs r;
    if (srv_vm || tried || !enabled)
        return;
    tried = 1;
    dbg("SRV creating\r\n");
    zero(&r, sizeof r);
    vmm_create_sem(&r);
    sem = r.eax;
    if ((r.eflags & VF_CF) || !sem)
        return;
    vmb.prog = (vu32)stubpath;
    vmb.tail = (vu32)"";
    vmb.dir = (vu32)startdir;
    vmb.want = 256;
    vmb.need = 128;
    vmb.fore = 100;
    vmb.back = (vu16)priority;
    copys(vmb.title, "Windows File Server", 32);
    dbg("SRV sem "); dbgx(sem); dbg("\r\n");
    r = *r0;                            /* (EBX the caller's machine, EBP its registers) */
    r.eax = CREATE_VM;
    r.esi = (vu32)&vmb;
    vmm_system_control(&r);
    dbg("SRV vm "); dbgx(r.ebx); dbgx(r.eflags); dbg("\r\n");
    if (!(r.eflags & VF_CF))
        srv_vm = r.ebx;
}

/**
 * @brief Lets DOS before 5.0 take server calls. INT 21h AX=5D00h stores the
 * caller's machine number (MOV BX,[SI+12h], MOV SS:[USER_ID],BX), and on a
 * DOS that does not answer INT 2Fh 1607h DOSMGR has a breakpoint there (63h
 * over the second instruction's first byte, 36h): there a server call ended
 * the machine. The byte is put back; seen in MS-DOS 4.00's own code.
 */
static void dos_patch(void)
{
    static struct dosregs d = { 1 };
    vu8 *p, *end;
    zero(&d, sizeof d);
    d.ax = 0x5200;                      /* ES: DOS's data (and code) segment */
    dos(&d);
    p = (vu8 *)((d.es << 4) + CB_HIGH_LINEAR(srv_vm));
    if (d.es < 0x50 || d.es > 0x9000)
        return;
    for (end = p + 0xFFF0; p < end; p++)
        if (p[0] == 0x8B && p[1] == 0xF2 && p[2] == 0x8B && p[3] == 0x5C && p[4] == 0x12
                && p[5] == 0x63 && p[6] == 0x89 && p[7] == 0x1E && p[13] == 0x36) {
            p[5] = 0x36;
            dbg("SRV DOS's server call freed\r\n");
            return;
        }
}

/** @brief The server's share of the time: Control Panel's slider. */
void set_priority(void)
{
    struct vregs r;
    if (!srv_vm)
        return;
    zero(&r, sizeof r);
    r.eax = 2;                          /* VMStat_Background */
    r.ebx = srv_vm;
    r.ecx = priority > 100 ? priority : 100;
    r.edx = priority;
    vmm_set_slice(&r);
}

/** @brief Once a minute: sessions idle for [network] AutoDisconnect minutes
 * end, those connected to nothing after one, those with a file open never. */
static void end_idle(void)
{
    static vu32 last = 0;
    vu32 t = now();
    int i, k;
    if (t - last < 60)
        return;
    last = t;
    for (i = 0; i < NSESS; i++) {
        struct sess *s = &T->sess[i];
        int trees = 0, files = 0;
        if (s->op != OP_RECV || s->closing)
            continue;
        for (k = 0; k < NTREE; k++)
            trees += T->tree[k].s == s;
        for (k = 0; k < NFILE; k++)
            files += T->file[k].s == s;
        if (!files && t - s->active >= 60 && (!trees || (autodisc && (t - s->active) / 60 >= autodisc))) {
            dbg("SRV idle "); dbg(s->client); dbg("\r\n");
            hangup(s);
        } else if (s->ipx && t - s->active >= 600)  /* (one alive sends an ECHO now and then) */
            hangup(s);
    }
}

/** @brief The V86 API: the server's DOS program calls it once and is back
 * when Windows ends. DS:DX the buffer for DOS calls. */
void __cdecl srv_v86_api(struct vregs *r0)
{
    struct client_regs *c = (struct client_regs *)r0->ebp;
    struct vregs r;
    static struct dosregs d = { 1 };
    int i;
    dbg("SRV v86 "); dbgx(r0->ebx); dbgx(srv_vm); dbg("\r\n");
    if (r0->ebx == sys_vm || xlin)
        return;
    srv_vm = r0->ebx;                   /* (it may run before Create_VM is back) */
    xseg = c->ds;
    xoff = c->edx & 0xFFFF;
    /* (xoff 0 of its own segment: simpler for all that follows) */
    xseg += xoff >> 4;
    xoff &= 15;
    zero(&r, sizeof r);
    r.edi = (vu32)&saved;
    r.ebp = r0->ebp;
    r.ebx = r0->ebx;
    vmm_save_client(&r);
    zero(&r, sizeof r);
    r.ebp = r0->ebp;
    r.ebx = r0->ebx;
    vmm_nest_v86(&r);
    xlin = (xseg << 4) + xoff + CB_HIGH_LINEAR(srv_vm);
    dbg("SRV up "); dbgx(xseg); dbgx(xlin); dbg("\r\n");
    zero(&d, sizeof d);                 /* where searches leave what they find */
    d.ax = 0x1A00;
    d.ds = xseg;
    d.dx = xoff + 0x140;
    dos(&d);
    zero(&d, sizeof d);
    d.ax = 0x5100;
    dos(&d);
    xpsp = d.bx;
    dos_patch();
    audit(AU_START, 0, 0, 0);
    set_tick();
    while (!quit) {
        for (i = 0; i < NLANA; i++)
            lana_work(i);
        for (i = 0; i < NSESS; i++) {
            struct sess *s = &T->sess[i];
            if (s->hdone && s->closing) {
                s->hdone = 0;
                s->hn.done = 0;
                if (s->op == OP_WAIT)
                    session_gone(s);
            }
            if (s->done)
                session_event(s);
            else if (s->op == OP_WAIT && !s->closing)
                smb_retry(s);
        }
        for (i = 0; i < NFILE; i++)
            if (T->file[i].s && T->file[i].kill)
                smb_close_file(&T->file[i], 0);
        for (i = 0; i < NSESS; i++)
            if (T->sess[i].kill) {
                T->sess[i].kill = 0;
                hangup(&T->sess[i]);
            }
        nw_work();
        end_idle();
        browser_work();
        audit_idle();
        zero(&r, sizeof r);
        vmm_exec_time(&r);
        cpu_server = r.eax;
        zero(&r, sizeof r);
        r.eax = sem;
        r.ecx = 5;                      /* Block_Svc_Ints | Block_Enable_Ints */
        vmm_wait_sem(&r);
    }
    for (i = 0; i < NSESS; i++)
        if (T->sess[i].since && T->sess[i].op != OP_LISTEN && T->sess[i].op != OP_FREE)
            session_gone(&T->sess[i]);
    browser_end();
    nw_end();
    audit(AU_STOP, 0, 0, 0);
    audit_idle();
    zero(&r, sizeof r);
    vmm_end_nest(&r);
    zero(&r, sizeof r);
    r.esi = (vu32)&saved;
    r.ebp = r0->ebp;
    r.ebx = r0->ebx;
    vmm_restore_client(&r);
}

/** @brief The protected-mode API. */
void __cdecl srv_pm_api(struct vregs *r)
{
    start_server(r);
    pm_api(r);
}

/** @brief The services: 0 the version, 1 a remote API registered (AX its
 * number, ESI its description), 2 and 3 the server's virtual machine, 4
 * for others to hook. */
void __cdecl srv_service(struct vregs *r)
{
    switch (r->arg) {
    case 0:
        r->eax = 0x30A;
        r->ebx = 0;
        r->eflags &= ~VF_CF;
        break;
    case 1:
        r->eflags &= ~VF_CF;
        if (!rap_register(r->eax & 0xFFFF, r->esi))
            r->eflags |= VF_CF;
        break;
    case 2:
        r->ebx = srv_vm;
        break;
    case 3:
        r->eflags = r->ebx == srv_vm ? r->eflags | VF_ZF : r->eflags & ~VF_ZF;
        break;
    }
}

/* ---- start and end ---- */

/** @brief SYSTEM.INI's [network] key, or def. */
static const char *setting(const char *key, const char *def)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.edx = (vu32)def;
    r.esi = (vu32)"network";
    r.edi = (vu32)key;
    vmm_profile_string(&r);
    return r.edx ? (const char *)r.edx : def;
}
static vu32 number(const char *s, vu32 base)
{
    vu32 v = 0;
    for (;; s++) {
        char c = up(*s);
        if (c >= '0' && c <= '9')
            v = v * base + c - '0';
        else if (base == 16 && c >= 'A' && c <= 'F')
            v = v * 16 + c - 'A' + 10;
        else
            return v;
    }
}
static int yes(const char *s) { return up(*s) == 'Y' || up(*s) == 'T' || *s == '1' || up(s[1]) == 'N' && up(*s) == 'O'; }

/** @brief Device_Init: the settings, the tables, the LANAs. @return 0: the
 * server is not wanted or cannot be */
static int start(void)
{
    struct vregs r;
    static vu32 me[8] = { 0, 0x32, 12 };
    int i;
    debug = number(setting("ServerDebug", "0"), 10);
    if (!yes(setting("EnableSharing", "yes")))
        return 0;
    copys(computer, setting("ComputerName", ""), 16);
    if (!computer[0])
        return 0;
    for (i = 0; i < 16; i++) {
        if (!computer[i])
            for (; i < 16; i++)
                computer[i] = ' ';
        else
            computer[i] = up(computer[i]);
    }
    computer[15] = ' ';
    computer[16] = 0;
    copys(workgroup, setting("Workgroup", "WORKGROUP"), 16);
    copys(comment, setting("Comment", ""), 49);
    priority = number(setting("Priority", "80"), 10);
    audit_on = yes(setting("AuditEnabled", "0"));
    audit_events = number(setting("AuditEvents", "3FF"), 16);
    audit_kb = number(setting("AuditLogSize", "50"), 10);
    zero(&r, sizeof r);
    vmm_config_dir(&r);
    copys(windir, (const char *)r.edx, sizeof windir);
    copys(stubpath, windir, sizeof stubpath);
    copys(stubpath + len(stubpath), "SYSTEM\\VSERVER.386", 20);
    copys(startdir, windir, sizeof startdir);
    i = len(startdir);
    if (i > 3)
        startdir[i - 1] = 0;
    T = (struct tables *)_HeapAllocate(sizeof *T, HEAPZERO);
    if (!T)
        return 0;
    share_init();
    zero(&r, sizeof r);
    vnetbios_enum(&r);
    for (i = 0; i < NLANA; i++)
        lanas[i].used = (vu8)(r.eax >> i & 1);
    zero(&r, sizeof r);
    vnetsup_config(&r);
    if (r.eax >= 0x80000000)            /* VNETSUP's settings: AutoDisconnect */
        autodisc = r16((vu8 *)r.eax + 0x3C);
    browser_init(r.eax >= 0x80000000 ? ((vu8 *)r.eax)[0x45] : 0);
    if (r.eax >= 0x80000000 && ((vu8 *)r.eax)[0x44])    /* DirectHost */
        nw_init();
    /* started: WFWNET.DRV looks for this record (VNETSUP's API) and only
     * then calls ours; without it no share and no server */
    vnetsup_status(0x310, 0x30A, (vu32)me);
    dbg("SRV init "); dbg(computer); dbg(stubpath); dbg(" lanas "); dbgx(r.eax); dbg("\r\n");
    return 1;
}

/** @brief Windows ends: the server's machine gets five seconds to end its
 * program. */
static void stop(vu32 vm)
{
    struct vregs r;
    vu32 t = ticks();
    static struct client_regs keep = { 1 };
    if (!srv_vm)
        return;
    quit = 1;
    wake();
    zero(&r, sizeof r);
    r.ebx = vm;
    r.edi = (vu32)&keep;
    vmm_save_client(&r);
    zero(&r, sizeof r);
    r.ebx = vm;
    vmm_nest_v86(&r);
    while (srv_vm && ticks() - t < 5000) {
        zero(&r, sizeof r);
        r.ebx = vm;
        r.ebp = CB_CLIENT(vm);
        vmm_resume_exec(&r);
    }
    zero(&r, sizeof r);
    vmm_end_nest(&r);
    zero(&r, sizeof r);
    r.ebx = vm;
    r.esi = (vu32)&keep;
    vmm_restore_client(&r);
}

/** @brief The control procedure. */
void __cdecl srv_control(struct vregs *r)
{
    struct vregs q;
    vu32 vm = r->ebx;
    if (debug && vm != sys_vm && r->eax >= CREATE_VM && r->eax <= DESTROY_VM) {
        dbg("SRV control "); dbgx(r->eax); dbgx(vm); dbgx(r->edx); dbg("\r\n");
    }
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        zero(lanas, sizeof lanas);
        zero(&q, sizeof q);
        vmm_get_sys_vm(&q);
        sys_vm = q.ebx;
        break;
    case DEVICE_INIT:
        break;
    case INIT_COMPLETE:                 /* (the transports have registered) */
        enabled = start();
        break;
    case END_PM_APP:
        if (vm == sys_vm) {
            quit = 1;
            wake();
        }
        break;
    case SYS_VM_TERMINATE:
        stop(vm);
        break;
    case VM_NOT_EXECUTEABLE:
        if (vm == srv_vm) {
            struct client_regs *c = (struct client_regs *)CB_CLIENT(vm);
            dbg("SRV ended at ");
            dbgx(c->cs << 16 | c->eip & 0xFFFF); dbgx(c->ss << 16 | c->esp & 0xFFFF);
            dbgx(c->eax); dbgx(c->ebx); dbgx(c->ecx); dbgx(c->edx); dbgx(c->ds << 16 | c->es);
            dbg("\r\n");
            srv_vm = 0;
        }
        break;
    }
    r->eflags &= ~VF_CF;
}
