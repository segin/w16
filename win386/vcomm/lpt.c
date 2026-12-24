/* lpt.c - w16's LPT.386, VCOMM's driver for the parallel ports of Windows
 * for Workgroups 3.11 (an external VxD: SYSTEM.INI [386Enh]
 * device=lpt.386): ARCHITECTURE.md 12.35.
 *
 * LPT1 to LPT3 without their interrupt: bytes wait in a queue and go while the printer takes them, the rest from a timer 10 ms later. It
 * takes no part in what DOS programs do with the port (VPD's business).
 *
 * Sources: a clean-room specification of Windows for Workgroups 3.11's
 * LPT.386; the Windows 3.1 SDK (the CE_ and EV_ values, RESETDEV); the
 * IBM PC's printer adapter's registers. Checked against Microsoft's with
 * tests/vcommcmp.sh.
 */
#include "vcomm.h"

#define S(n) void __cdecl n(struct vregs *r);
S(vmm_get_system_time) S(vmm_set_global_time_out) S(vmm_cancel_time_out) S(vcomm_get_version)
#undef S
vu32 __cdecl vmm_heap_alloc(vu32 size, vu32 flags);
vu32 __cdecl vmm_heap_free(vu32 p, vu32 flags);
vu32 __cdecl vcomm_register_driver(vu32 (__cdecl *control)(vu32));
vu32 __cdecl vcomm_add_port(vu32 ref, vu32 open, const char *name);
extern char lpt_tick[];
#pragma aux lpt_tick "*"

vu8 inb(vu32 port);
#pragma aux inb = "in al, dx" parm [edx] value [al] modify exact [al];
void outb(vu32 port, vu8 v);
#pragma aux outb = "out dx, al" parm [edx] [al] modify exact [];
vu32 int_off(void);
#pragma aux int_off = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
void int_back(vu32 f);
#pragma aux int_back = "push eax" "popfd" parm [eax] modify exact [];
void int_on(void);
#pragma aux int_on = "sti" modify exact [];

#define QUEUE 2000
/* the status, the two lines that are low when set turned over */
#define ST_READY 0x80
#define ST_PAPER 0x20
#define ST_SEL   0x10
#define ST_ERROR 0x08

struct lpt {
    struct portdata p;
    struct dcb dcb;             /* 94 */
    vu32 base, open, timer, queue;
    vu8 imm, imm_pending, told_error, tx_told;
    vu8 *msr;
    vu16 *events;
    vu32 ev_mask;
    portfn notify, tx_proc;
    vu32 notify_ref, tx_ref, tx_trigger;
    vu32 since;                 /* when it last took a byte */
};
static struct lpt *ports[3];
static const char *const names[3] = { "LPT1", "LPT2", "LPT3" };

static vu32 now(void)
{
    struct vregs s;
    clr(&s);
    vmm_get_system_time(&s);
    return s.eax;
}

static vu32 fail(struct lpt *c, long e)
{
    c->p.last_error = (vu32)e;
    return 0;
}
static vu32 done(struct lpt *c)
{
    c->p.last_error = 0;
    return 1;
}

/** @brief The printer's status, once it reads the same twice. */
static vu8 status(struct lpt *c)
{
    vu8 a = inb(c->base + 1), b;
    int n;
    for (n = 0; n < 1000 && ((b = inb(c->base + 1)) & 0xF8) != (a & 0xF8); n++) a = b;
    return (vu8)((a & 0xF8) ^ 0x48);
}

/** @brief What the status means as the serial driver's errors. */
static vu32 error_of(vu8 s)
{
    vu32 e = 0;
    if (s & ST_ERROR) e |= CE_IOE;
    if (!(s & ST_SEL)) e |= CE_DNS;
    if (s & ST_PAPER) e |= CE_OOP;
    return e;
}

static void put(struct lpt *c, vu8 b)
{
    outb(c->base, b);
    outb(c->base + 2, 0x0D);            /* the strobe, long enough for any printer */
    inb(c->base + 1);
    outb(c->base + 2, 0x0D);
    outb(c->base + 2, 0x0C);
    outb(c->base + 2, 0x0C);
}

static void arm(struct lpt *c)
{
    struct vregs s;
    if (c->timer) return;
    clr(&s);
    s.eax = 10;
    s.edx = (vu32)c;
    s.esi = (vu32)lpt_tick;
    vmm_set_global_time_out(&s);
    c->timer = s.esi;
}

/** @brief Up to 800 bytes to the printer while it takes them. */
static void pump(struct lpt *c)
{
    vu32 f = int_off(), n, e;
    vu8 s = 0;
    for (n = 0; n < 800 && (c->p.out_count || c->imm_pending); n++) {
        s = status(c);
        if (!(s & ST_READY) || (e = error_of(s)) != 0) break;
        if (c->imm_pending) {
            c->imm_pending = 0;
            put(c, c->imm);
            continue;
        }
        put(c, ((vu8 *)c->p.out_buf)[c->p.out_get]);
        if (++c->p.out_get >= c->p.out_size) c->p.out_get = 0;
        c->p.out_count--;
    }
    if (n) { c->since = now(); c->told_error = 0; }
    if (c->p.out_count || c->imm_pending) {
        e = error_of(s);
        if (!e && !(s & ST_READY) && now() - c->since >= 300) e = CE_PTO;
        if (e && !c->told_error) {
            c->told_error = 1;
            c->p.comm_error |= e;
            if (c->ev_mask & EV_PERR) {
                *c->events |= EV_PERR;
                if (c->notify) notify(c->notify, &c->p, c->notify_ref, CN_EVENT, *c->events);
            }
        }
        arm(c);
    }
    if (c->tx_proc && !c->tx_told && c->p.out_count < c->tx_trigger) {
        c->tx_told = 1;
        notify(c->tx_proc, &c->p, c->tx_ref, CN_TRANSMIT, *c->events | EV_TXCHAR);
    }
    int_back(f);
}

void __cdecl lpt_tick_proc(struct vregs *r)
{
    struct lpt *c = (struct lpt *)r->edx;
    c->timer = 0;
    if (c->open) pump(c);
}

vu32 __cdecl lpt_set_state(struct lpt *c, const struct dcb *d, vu32 mask)
{
    (void)mask;
    c->dcb = *d;
    c->dcb.length = sizeof(c->dcb);
    return done(c);
}

vu32 __cdecl lpt_get_state(struct lpt *c, struct dcb *d)
{
    *d = c->dcb;
    return done(c);
}

/** @brief The queue: the port's own of 2000 bytes until the client gives
 *         one, or a size of one (allocated here). Nothing is received. */
vu32 __cdecl lpt_setup(struct lpt *c, vu32 in, vu32 nin, vu32 out, vu32 nout, vu32 info)
{
    vu32 f, heap = 0;
    (void)in; (void)nin; (void)info;
    if (!nout) return done(c);
    if (!out && (out = heap = vmm_heap_alloc(nout, 0)) == 0) return fail(c, IE_MEMORY);
    f = int_off();
    if (c->queue) vmm_heap_free(c->queue, 0);
    c->queue = heap;
    c->p.out_buf = out;
    c->p.out_size = nout;
    c->p.out_count = c->p.out_get = c->p.out_put = 0;
    int_back(f);
    return done(c);
}

vu32 __cdecl lpt_tx_char(struct lpt *c, vu32 ch)
{
    if (c->imm_pending) return fail(c, IE_DEFAULT);
    c->imm = (vu8)ch;
    c->imm_pending = 1;
    pump(c);
    done(c);
    return 0xFFFFFFFFu;
}

/** @brief What waits is printed first; a printer that takes nothing for 30
 *         seconds, or has an error, does not get it. */
vu32 __cdecl lpt_close(struct lpt *c)
{
    struct vregs s;
    vu32 f, t0 = now(), n = c->p.out_count;
    int_on();
    while (c->p.out_count && now() - t0 < 30000 && !error_of(status(c))) {
        pump(c);
        if (c->p.out_count != n) { n = c->p.out_count; t0 = now(); }
    }
    f = int_off();
    c->open = 0;
    if (c->timer) {
        clr(&s);
        s.esi = c->timer;
        c->timer = 0;
        vmm_cancel_time_out(&s);
    }
    c->notify = c->tx_proc = NULL;
    c->p.out_count = 0;
    int_back(f);
    if (c->queue) vmm_heap_free(c->queue, 0);
    c->queue = 0;
    return done(c);
}

vu32 __cdecl lpt_queue_status(struct lpt *c, struct comstat32 *st)
{
    st->flags = c->imm_pending ? 0x40 : 0;
    st->in_queue = 0;
    st->out_queue = c->p.out_count;
    done(c);
    return 0xFFFFFFFFu;
}

vu32 __cdecl lpt_clear_error(struct lpt *c, struct comstat32 *st, vu32 *errors)
{
    vu32 f = int_off();
    if (errors) *errors = c->p.comm_error;
    c->p.comm_error = 0;
    c->told_error = 0;
    int_back(f);
    if (st) lpt_queue_status(c, st);
    return done(c);
}

vu32 __cdecl lpt_msr_shadow(struct lpt *c, vu8 *p)
{
    c->msr = p ? p : &c->p.msr_shadow;
    return done(c);
}

vu32 __cdecl lpt_modem_status(struct lpt *c, vu32 *p)
{
    *p = 0;
    done(c);
    return 0;                           /* (it has none) */
}

/** @brief COMMPROP (the Win32 SDK's PST_PARALLELPORT). */
vu32 __cdecl lpt_properties(struct lpt *c, vu32 *p)
{
    int i;
    for (i = 0; i < 15; i++) p[i] = 0;
    ((vu16 *)p)[30] = 0;
    p[0] = 0x0001003E;
    p[1] = 1;
    p[6] = 2;                           /* a parallel port */
    p[11] = c->p.out_size;
    return done(c);
}

/** @brief EscapeCommFunction: RESETDEV only. */
vu32 __cdecl lpt_escape(struct lpt *c, vu32 fn, vu32 in, vu32 *out)
{
    vu32 t0;
    (void)in;
    if (out) *out = 0;
    if (fn != 7) return fail(c, IE_EXTINVALID);
    outb(c->base + 2, 0x08);            /* the printer's INIT line low */
    int_on();
    t0 = now();
    while (now() - t0 < 300)
        ;
    outb(c->base + 2, 0x0C);
    return done(c);
}

vu32 __cdecl lpt_purge(struct lpt *c, vu32 which)
{
    vu32 f = int_off();
    if (!which) c->p.out_count = c->p.out_get = c->p.out_put = 0;
    int_back(f);
    return done(c);
}

vu32 __cdecl lpt_set_events(struct lpt *c, vu32 mask, vu16 *p)
{
    c->events = p ? p : (vu16 *)&c->p.event_word;
    c->ev_mask = mask;
    return done(c);
}

vu32 __cdecl lpt_get_events(struct lpt *c, vu32 clear, vu32 *p)
{
    vu32 f = int_off();
    *p = *c->events;
    *c->events &= (vu16)~clear;
    int_back(f);
    return done(c);
}

vu32 __cdecl lpt_write(struct lpt *c, const vu8 *b, vu32 n, vu32 *written)
{
    vu32 i, f = int_off(), some = c->p.out_size - c->p.out_count;
    if (some > n) some = n;
    for (i = 0; i < some; i++) {
        ((vu8 *)c->p.out_buf)[c->p.out_put] = b[i];
        if (++c->p.out_put >= c->p.out_size) c->p.out_put = 0;
    }
    if (!c->p.out_count) c->since = now();
    c->p.out_count += some;
    if (c->p.out_count >= c->tx_trigger) c->tx_told = 0;
    int_back(f);
    *written = some;
    pump(c);
    return done(c);
}

vu32 __cdecl lpt_read(struct lpt *c, vu8 *b, vu32 n, vu32 *nread)
{
    (void)b; (void)n;
    *nread = 0;
    return done(c);
}

vu32 __cdecl lpt_notify(struct lpt *c, portfn proc, vu32 ref)
{
    vu32 f = int_off();
    c->notify = proc;
    c->notify_ref = ref;
    int_back(f);
    return done(c);
}

vu32 __cdecl lpt_read_cb(struct lpt *c, vu32 n, portfn proc, vu32 ref)
{
    (void)n; (void)proc; (void)ref;
    return done(c);
}

vu32 __cdecl lpt_write_cb(struct lpt *c, vu32 n, portfn proc, vu32 ref)
{
    vu32 f = int_off();
    if (n == 0xFFFFFFFFu) proc = NULL;
    c->tx_proc = proc;
    c->tx_ref = ref;
    c->tx_trigger = n;
    c->tx_told = c->p.out_count < n;
    int_back(f);
    return done(c);
}

static void *const functions[N_FUNCTIONS] = {
    (void *)lpt_set_state, (void *)lpt_get_state, (void *)lpt_setup, (void *)lpt_tx_char, (void *)lpt_close,
    (void *)lpt_queue_status, (void *)lpt_clear_error, (void *)lpt_msr_shadow, (void *)lpt_properties,
    (void *)lpt_escape, (void *)lpt_purge, (void *)lpt_set_events, (void *)lpt_get_events, (void *)lpt_write,
    (void *)lpt_read, (void *)lpt_notify, (void *)lpt_read_cb, (void *)lpt_write_cb, (void *)lpt_modem_status
};

struct lpt *__cdecl lpt_open(const char *name, vu32 vm, long *error)
{
    struct lpt *c = (vu8)(name[3] - '1') < 3 ? ports[name[3] - '1'] : NULL;
    (void)vm;
    if (!c) { *error = IE_BADID; return NULL; }
    if (c->open) { *error = IE_OPEN; return NULL; }
    if ((c->queue = vmm_heap_alloc(QUEUE, 0)) == 0) { *error = IE_MEMORY; return NULL; }
    c->p.length = sizeof(c->p);
    c->p.version = 0x0100;
    c->p.functions = (vu32 *)functions;
    c->p.n_functions = 16;
    c->p.last_error = c->p.comm_error = c->p.event_word = 0;
    c->p.user_proc = c->p.user_events = 0;
    c->p.lost = 0;
    c->p.out_buf = c->queue;
    c->p.out_size = QUEUE;
    c->p.out_count = c->p.out_get = c->p.out_put = 0;
    c->msr = &c->p.msr_shadow;
    c->events = (vu16 *)&c->p.event_word;
    c->ev_mask = 0;
    c->notify = c->tx_proc = NULL;
    c->tx_trigger = 0;
    c->imm_pending = c->told_error = c->tx_told = 0;
    c->open = 1;
    return c;
}

/** @brief VCOMM starts the driver (0): the BIOS's ports. */
vu32 __cdecl lpt_driver(vu32 what)
{
    vu32 n, added = 0;
    if (what) return 0;
    for (n = 0; n < 3; n++) {
        if (!((vu16 *)0x408)[n]) continue;
        ports[n] = (struct lpt *)vmm_heap_alloc(sizeof(*ports[n]), 1);
        if (!ports[n]) continue;
        ports[n]->base = ((vu16 *)0x408)[n];
        if (vcomm_add_port(0, (vu32)lpt_open, names[n])) added = 1;
    }
    return added;
}

void __cdecl lpt_control(struct vregs *r)
{
    struct vregs s;
    r->eflags &= ~VF_CF;
    if (r->eax != DEVICE_INIT) return;
    clr(&s);
    vcomm_get_version(&s);
    if ((s.eflags & VF_CF) || !vcomm_register_driver(lpt_driver)) r->eflags |= VF_CF;
}
