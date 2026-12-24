/* serial.c - w16's SERIAL.386, VCOMM's driver for the serial ports of
 * Windows for Workgroups 3.11 (an external VxD: SYSTEM.INI [386Enh]
 * device=serial.386): ARCHITECTURE.md 12.35.
 *
 * COM1 to COM4 with an 8250, 16450 or 16550A: queues in both directions
 * filled and emptied from a ring-0 interrupt handler, flow control with
 * the lines and with XON and XOFF, events and notifications.
 *
 * Sources: a clean-room specification of Windows for Workgroups 3.11's
 * SERIAL.386; the Windows 3.1 SDK (DCB, COMSTAT, the CE_, EV_ and escape
 * function values); the 8250/16450/16550A data sheets. Checked against
 * Microsoft's with tests/vcommcmp.sh.
 */
#include "vcomm.h"

#define S(n) void __cdecl n(struct vregs *r);
S(vmm_get_system_time) S(vmm_get_last_time) S(vmm_set_global_time_out) S(vmm_cancel_time_out)
S(vmm_profile_dec) S(vmm_profile_hex)
S(vpicd_virtualize) S(vpicd_phys_eoi) S(vpicd_phys_unmask) S(vpicd_default)
S(shell_message) S(vcomm_get_version)
#undef S
vu32 __cdecl vmm_heap_alloc(vu32 size, vu32 flags);
vu32 __cdecl vmm_heap_free(vu32 p, vu32 flags);
vu32 __cdecl vcomm_register_driver(vu32 (__cdecl *control)(vu32));
vu32 __cdecl vcomm_acquire_port(vu32 who, vu32 n, vu32 vm, vu32 flags);
vu32 __cdecl vcomm_release_port(vu32 h, vu32 vm);
vu32 __cdecl vcomm_steal_port(vu32 h, vu32 vm);
vu32 __cdecl vcomm_add_port(vu32 ref, vu32 open, const char *name);
extern vu32 ser_hw[4];
extern char ser_tick[];
#pragma aux ser_tick "*"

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

/* the chip */
#define RBR 0
#define IER 1
#define IIR 2
#define FCR 2
#define LCR 3
#define MCR 4
#define LSR 5
#define MSR 6
#define MCR_DTR  0x01
#define MCR_RTS  0x02
#define MCR_OUT2 0x08
#define LSR_THRE 0x20
#define MSR_CTS  0x10
#define MSR_DSR  0x20
#define MSR_RI   0x40
#define MSR_RLSD 0x80

/* why nothing is sent */
#define H_CTS    0x01
#define H_DSR    0x02
#define H_XOFF   0x04           /* the far end's XOFF, or SETXOFF */
#define H_BREAK  0x08
/* the far end held */
#define R_LINES  0x01           /* DTR or RTS dropped */
#define R_XOFF   0x02           /* XOFF sent */

struct ser {
    struct portdata p;
    struct dcb dcb;             /* 94 */
    vu32 base, irq, number, hvcd, hirq, vm;
    vu8 force_dsr, tx_fifo, fifo_set, trigger;  /* [386Enh] COMxForceDSR ... COMxRxTrigger */
    vu8 fifo, had_fifo, hold, held;
    vu8 send_now, now_pending;  /* XON or XOFF of our own */
    vu8 imm, imm_pending;       /* TransmitCommChar's */
    vu8 mask, lsr_err, started, no_dsr;
    vu8 *msr;                   /* where the modem status is kept */
    vu16 *events;
    vu32 ev_mask;
    portfn notify, rx_proc, tx_proc;
    vu32 notify_ref, rx_ref, tx_ref, rx_trigger, tx_trigger;
    vu8 rx_told, tx_told, rx_seen;
    vu32 heap_in, heap_out, timer;
};
static struct ser *ports[4];
static const char *const names[4] = { "COM1", "COM2", "COM3", "COM4" };

static vu32 now(void)
{
    struct vregs s;
    clr(&s);
    vmm_get_system_time(&s);
    return s.eax;
}

/** @brief The transmitter's interrupt asked for: it comes at once when the
 *         chip has room. */
static void kick(struct ser *c)
{
    vu32 f = int_off();
    if (!(c->p.lost & 1) && c->started) {
        outb(c->base + IER, 0x0D);
        outb(c->base + IER, 0x0F);
    }
    int_back(f);
}

/** @brief Events for the client: the ones it asked for into its word.
 *  @return the ones of them that are new */
static vu32 event(struct ser *c, vu32 ev)
{
    ev &= c->ev_mask & ~(vu32)*c->events;
    *c->events |= (vu16)ev;
    return ev;
}

/** @brief The modem status: kept, its changes made events, output held or
 *         let go. */
static vu32 modem_status(struct ser *c, vu8 m)
{
    vu32 ev = 0, levels = 0, f = c->dcb.flags;
    vu8 h = 0;
    *c->msr = m;
    if (m & 0x01) ev |= EV_CTS;
    if (m & 0x02) ev |= EV_DSR;
    if (m & 0x04) ev |= EV_RINGTE;
    if (m & 0x08) ev |= EV_RLSD;
    if (m & 0x44) ev |= EV_RING;
    if (m & MSR_CTS) levels |= EV_CTSS;
    if (m & MSR_DSR) levels |= EV_DSRS;
    if (m & MSR_RLSD) levels |= EV_RLSDS;
    *c->events &= (vu16)~((EV_CTSS | EV_DSRS | EV_RLSDS) & c->ev_mask);
    event(c, levels);
    if ((f & DF_CTSOUT) && !(m & MSR_CTS)) h |= H_CTS;
    if ((f & DF_DSROUT) && !(m & MSR_DSR) && !c->no_dsr) h |= H_DSR;
    c->hold = (vu8)((c->hold & ~(H_CTS | H_DSR)) | h);
    return event(c, ev);
}

/** @brief The far end told to stop, or to go on. */
static void hold_far_end(struct ser *c, int stop)
{
    vu32 f = c->dcb.flags;
    vu8 lines = 0;
    if (f & DF_DTRFLOW) lines |= MCR_DTR;
    if (f & DF_RTSFLOW) lines |= MCR_RTS;
    if (stop) {
        if (lines && !(c->held & R_LINES)) {
            c->held |= R_LINES;
            outb(c->base + MCR, inb(c->base + MCR) & ~lines);
        }
        if ((f & DF_INX) && !(c->held & R_XOFF)) {
            c->held |= R_XOFF;
            c->send_now = c->dcb.xoff;
            c->now_pending = 1;
            kick(c);
        }
        return;
    }
    if (c->held & R_LINES) outb(c->base + MCR, inb(c->base + MCR) | lines);
    if (c->held & R_XOFF) {
        c->send_now = c->dcb.xon;
        c->now_pending = 1;
        kick(c);
    }
    c->held = 0;
}

/** @brief A byte from the far end. */
static vu32 received(struct ser *c, vu8 ch, vu8 err)
{
    vu32 f = c->dcb.flags, ev = 0;
    if (err & 0x0E) {
        if (err & 0x02) c->p.comm_error |= CE_OVERRUN;
        if (err & 0x04) c->p.comm_error |= CE_RXPARITY;
        if (err & 0x08) c->p.comm_error |= CE_FRAME;
        if ((err & 0x04) && (f & DF_PARITY) && (f & DF_PECHAR)) ch = c->dcb.err_char;
    }
    ch &= c->mask;
    if (!ch && (f & DF_NULL)) return 0;
    if (!(f & DF_BINARY) && ch == c->dcb.eof_char) {
        c->p.res1 |= 1;                 /* (COMSTAT's fEof) */
        return 0;
    }
    if (f & DF_OUTX) {
        if (ch == c->dcb.xoff) { c->hold |= H_XOFF; return 0; }
        if (ch == c->dcb.xon) { c->hold &= ~H_XOFF; kick(c); return 0; }
    }
    if ((f & DF_CHEVT) && ch == c->dcb.evt_char) ev = EV_RXFLAG;
    if (c->p.in_count >= c->p.in_size) {
        c->p.comm_error |= CE_RXOVER;
        return event(c, ev | EV_ERR);
    }
    ((vu8 *)c->p.in_buf)[c->p.in_put] = ch;
    if (++c->p.in_put >= c->p.in_size) c->p.in_put = 0;
    c->p.in_count++;
    if (c->p.in_count + c->dcb.xoff_lim >= c->p.in_size) hold_far_end(c, 1);
    return event(c, ev | EV_RXCHAR);
}

/** @brief The transmitter is empty: what goes next, in this order: our own
 *         XON or XOFF, TransmitCommChar's byte, the queue. */
static vu32 transmit(struct ser *c)
{
    int n;
    if (c->now_pending) {
        c->now_pending = 0;
        outb(c->base, c->send_now);
        return 0;
    }
    if (c->hold) {
        outb(c->base + IER, 0x0D);      /* (kick, when it is let go) */
        return 0;
    }
    if (c->imm_pending) {
        c->imm_pending = 0;
        outb(c->base, c->imm);
        return 0;
    }
    if (!c->p.out_count) {
        outb(c->base + IER, 0x0D);
        return event(c, EV_TXEMPTY);
    }
    for (n = c->fifo && c->tx_fifo ? 16 : 1; n && c->p.out_count; n--) {
        outb(c->base, ((vu8 *)c->p.out_buf)[c->p.out_get]);
        if (++c->p.out_get >= c->p.out_size) c->p.out_get = 0;
        c->p.out_count--;
    }
    return event(c, EV_TXCHAR);
}

/** @brief Tells the client that enough has come, or that there is room. */
static void tell(struct ser *c)
{
    if (c->rx_proc && !c->rx_told && c->p.in_count >= c->rx_trigger) {
        c->rx_told = 1;
        notify(c->rx_proc, &c->p, c->rx_ref, CN_RECEIVE, *c->events);
    }
    if (c->tx_proc && !c->tx_told && c->p.out_count < c->tx_trigger) {
        c->tx_told = 1;
        notify(c->tx_proc, &c->p, c->tx_ref, CN_TRANSMIT, *c->events | EV_TXCHAR);
    }
}

/**
 * @brief COMn's interrupt.
 * @return 0 when it was not the port's (another device on the IRQ is asked)
 */
static int port_int(struct ser *c)
{
    struct vregs s;
    vu32 ev = 0, turns = 0;
    vu8 i;
    if (!c || !c->hirq || (c->p.lost & 1) || ((i = inb(c->base + IIR)) & 1)) return 0;
    do {
        switch (i & 6) {
        case 0:
            ev |= modem_status(c, inb(c->base + MSR));
            if (!c->hold) kick(c);
            break;
        case 6:
            c->lsr_err = inb(c->base + LSR);
            if (c->lsr_err & 0x10) { c->p.comm_error |= CE_BREAK; ev |= event(c, EV_BREAK); }
            ev |= event(c, EV_ERR);
            break;
        case 4:
            clr(&s);
            vmm_get_last_time(&s);
            c->p.last_receive = s.eax;
            c->rx_seen = 0;
            do {
                ev |= received(c, inb(c->base + RBR), c->lsr_err);
                c->lsr_err = inb(c->base + LSR);
            } while (c->lsr_err & 1);
            break;
        case 2:
            ev |= transmit(c);
            break;
        }
    } while (!((i = inb(c->base + IIR)) & 1) && ++turns < 1000);
    tell(c);
    if (ev && c->notify) notify(c->notify, &c->p, c->notify_ref, CN_EVENT, *c->events);
    if (c->hvcd >= 0x100) {             /* (VCD: the port was used now) */
        clr(&s);
        vmm_get_last_time(&s);
        *(vu32 *)(c->hvcd + 0x24) = s.eax;
    }
    clr(&s);
    s.eax = c->hirq;
    vpicd_phys_eoi(&s);
    return 1;
}
static void hw(struct vregs *r, int n)
{
    if (port_int(ports[n])) r->eflags &= ~VF_CF; else r->eflags |= VF_CF;
}
void __cdecl ser_hw0(struct vregs *r) { hw(r, 0); }
void __cdecl ser_hw1(struct vregs *r) { hw(r, 1); }
void __cdecl ser_hw2(struct vregs *r) { hw(r, 2); }
void __cdecl ser_hw3(struct vregs *r) { hw(r, 3); }

/** @brief Every 100 ms while a receive notification is wanted: fewer bytes
 *         than asked for that have lain for a whole tick are told of too. */
void __cdecl ser_tick_proc(struct vregs *r)
{
    struct ser *c = (struct ser *)r->edx;
    struct vregs s;
    vu32 f = int_off();
    c->timer = 0;
    if (c->rx_proc && c->p.valid) {
        if (!c->rx_told && c->p.in_count) {
            if (c->rx_seen) {
                c->rx_told = 1;
                notify(c->rx_proc, &c->p, c->rx_ref, CN_RECEIVE, *c->events);
            }
            c->rx_seen = 1;
        }
        clr(&s);
        s.eax = 100;
        s.edx = (vu32)c;
        s.esi = (vu32)ser_tick;
        vmm_set_global_time_out(&s);
        c->timer = s.esi;
    }
    int_back(f);
}

static void stop_timer(struct ser *c)
{
    struct vregs s;
    if (!c->timer) return;
    clr(&s);
    s.esi = c->timer;
    c->timer = 0;
    vmm_cancel_time_out(&s);
}

static vu32 fail(struct ser *c, long e)
{
    c->p.last_error = (vu32)e;
    return 0;
}
static vu32 done(struct ser *c)
{
    c->p.last_error = 0;
    return 1;
}

/** @brief The divisor for a baud rate, a CBR_ value or the number (0: none). */
static vu32 divisor(vu32 baud)
{
    static const vu16 cbr[16] = { 1047, 384, 192, 96, 48, 24, 12, 8, 6, 0, 0, 3, 0, 0, 0, 2 };
    if (baud >= 0xFF10) return baud <= 0xFF1F ? cbr[baud - 0xFF10] : 0;     /* (115200 is refused too) */
    return baud < 2 ? 0 : 115200u / baud;
}

/** @brief The DCB's fields that mask names (VCOMM's ActionMask; the word at
 *         14h always, the line's format as a whole). */
static void take_dcb(struct dcb *d, const struct dcb *n, vu32 mask)
{
    d->res1 = n->res1;
    if (mask & 0x00001) d->baud = n->baud;
    if (mask & 0x00002) d->flags = n->flags;
    if (mask & 0x00004) d->xon_lim = n->xon_lim;
    if (mask & 0x00008) d->xoff_lim = n->xoff_lim;
    if (mask & 0x00070) {
        d->byte_size = n->byte_size;
        d->parity = n->parity;
        d->stop_bits = n->stop_bits;
    }
    if (mask & 0x00080) d->xon = n->xon;
    if (mask & 0x00100) d->xoff = n->xoff;
    if (mask & 0x00200) d->err_char = n->err_char;
    if (mask & 0x00400) d->eof_char = n->eof_char;
    if (mask & 0x00800) d->evt_char = n->evt_char;
    if (mask & 0x01000) d->evt_char2 = n->evt_char2;
    if (mask & 0x02000) d->rls_timeout = n->rls_timeout;
    if (mask & 0x04000) d->cts_timeout = n->cts_timeout;
    if (mask & 0x08000) d->dsr_timeout = n->dsr_timeout;
    if (mask & 0x10000) d->tx_delay = n->tx_delay;
}

vu32 __cdecl ser_set_state(struct ser *c, const struct dcb *n, vu32 mask)
{
    struct dcb d = c->dcb;
    struct vregs s;
    vu32 div, t0, f;
    vu8 lcr, m;
    if (c->p.lost & 1) {
        if (!vcomm_steal_port(c->hvcd, c->vm)) return fail(c, IE_DEFAULT);
        c->p.lost &= ~1;
    }
    take_dcb(&d, n, mask);
    if ((div = divisor(d.baud)) == 0) return fail(c, IE_BAUDRATE);
    if (d.byte_size < 5 || d.byte_size > 8) return fail(c, IE_BYTESIZE);
    if (d.parity > 4 || d.stop_bits > 2 || (d.stop_bits == 1 && d.byte_size != 5)) return fail(c, IE_DEFAULT);
    lcr = (vu8)(d.byte_size - 5);
    if (d.stop_bits) lcr |= 0x04;
    if (d.parity) lcr |= (vu8)(((d.parity - 1) << 4) | 0x08);

    f = int_off();
    outb(c->base + IER, 0);
    c->started = 0;
    d.length = sizeof(d);
    c->dcb = d;
    c->mask = (vu8)(0xFF >> (8 - d.byte_size));
    outb(c->base + LCR, lcr | 0x80);
    outb(c->base, (vu8)div);
    outb(c->base + 1, (vu8)(div >> 8));
    outb(c->base + LCR, lcr);
    m = inb(c->base + MCR) & ~(MCR_DTR | MCR_RTS);
    if (!(d.flags & DF_DTRDIS)) m |= MCR_DTR;
    if (!(d.flags & DF_RTSDIS)) m |= MCR_RTS;
    outb(c->base + MCR, m | MCR_OUT2);
    c->held = 0;
    c->hold = 0;

    c->fifo = 0;
    if (c->fifo_set) {
        outb(c->base + FCR, 0x07 | c->trigger);
        c->fifo = c->fifo_set == 1 || (inb(c->base + IIR) & 0xC0) == 0xC0;
    }
    if (!c->fifo) outb(c->base + FCR, 0);
    int_back(f);

    /* what is on the line from the old settings is not data */
    int_on();
    t0 = now();
    do inb(c->base + RBR); while (now() - t0 < 200);
    f = int_off();
    inb(c->base + LSR);
    inb(c->base + MSR);
    m = inb(c->base + MSR);
    /* a cable without DSR: output is not held for it for ever */
    c->no_dsr = !c->force_dsr && (m & MSR_CTS) && !(m & MSR_DSR);
    modem_status(c, m & 0xF0);
    c->started = 1;
    outb(c->base + IER, 0x0D);
    if (c->p.out_count) kick(c);
    int_back(f);
    if (c->hirq) {
        clr(&s);
        s.eax = c->hirq;
        vpicd_phys_unmask(&s);
    }
    return done(c);
}

vu32 __cdecl ser_get_state(struct ser *c, struct dcb *d)
{
    *d = c->dcb;
    return done(c);
}

static void free_queues(struct ser *c)
{
    if (c->heap_in) vmm_heap_free(c->heap_in, 0);
    if (c->heap_out) vmm_heap_free(c->heap_out, 0);
    c->heap_in = c->heap_out = 0;
}

/** @brief The queues; a place of 0 is allocated here. */
vu32 __cdecl ser_setup(struct ser *c, vu32 in, vu32 nin, vu32 out, vu32 nout, vu32 info)
{
    vu32 f, hin = 0, hout = 0;
    (void)info;
    if (!in && nin && (in = hin = vmm_heap_alloc(nin, 0)) == 0) return fail(c, IE_MEMORY);
    if (!out && nout && (out = hout = vmm_heap_alloc(nout, 0)) == 0) {
        if (hin) vmm_heap_free(hin, 0);
        return fail(c, IE_MEMORY);
    }
    f = int_off();
    free_queues(c);
    c->heap_in = hin;
    c->heap_out = hout;
    c->p.in_buf = in;
    c->p.in_size = nin;
    c->p.out_buf = out;
    c->p.out_size = nout;
    c->p.in_count = c->p.in_get = c->p.in_put = 0;
    c->p.out_count = c->p.out_get = c->p.out_put = 0;
    int_back(f);
    return done(c);
}

vu32 __cdecl ser_tx_char(struct ser *c, vu32 ch)
{
    if (c->imm_pending) return fail(c, IE_DEFAULT);
    c->imm = (vu8)ch;
    c->imm_pending = 1;
    kick(c);
    done(c);
    return 0xFFFFFFFFu;
}

/** @brief The queue written out (30 seconds without a byte gone: given up),
 *         the chip quiet, the port given back. */
vu32 __cdecl ser_close(struct ser *c)
{
    struct vregs s;
    vu32 t0, n;
    if (!(c->p.lost & 1) && c->started) {
        int_on();
        n = c->p.out_count;
        t0 = now();
        while (*(volatile vu32 *)&c->p.out_count && !(c->p.lost & 1) && now() - t0 < 30000)
            if (n != *(volatile vu32 *)&c->p.out_count) {
                n = c->p.out_count;
                t0 = now();
            }
        t0 = now();
        while (!(c->p.lost & 1) && !(inb(c->base + LSR) & 0x40) && now() - t0 < 200)
            ;
    }
    c->notify = c->rx_proc = c->tx_proc = NULL;
    stop_timer(c);
    int_off();
    if (!(c->p.lost & 1)) {
        outb(c->base + IER, 0);
        outb(c->base + FCR, c->had_fifo ? 0x87 : 0);
        outb(c->base + MCR, inb(c->base + MCR) & (MCR_DTR | MCR_RTS));
    }
    c->started = 0;
    n = c->hirq;
    c->hirq = 0;
    int_on();
    if (n) {
        clr(&s);
        s.eax = n;
        vpicd_default(&s);
    }
    vcomm_release_port(c->hvcd, c->vm);
    c->hvcd = 0;
    free_queues(c);
    c->p.in_size = c->p.out_size = c->p.in_count = c->p.out_count = 0;
    return done(c);
}

/** @brief COMSTAT's flags as they are now. */
static void status(struct ser *c, struct comstat32 *st)
{
    vu32 f = int_off();
    st->flags = (c->hold & H_CTS ? 1 : 0) | (c->hold & H_DSR ? 2 : 0) | (c->hold & H_XOFF ? 8 : 0)
                | (c->held & R_XOFF ? 0x10 : 0) | (c->p.res1 & 1 ? 0x20 : 0) | (c->imm_pending ? 0x40 : 0);
    st->in_queue = c->p.in_count;
    st->out_queue = c->p.out_count;
    int_back(f);
}

vu32 __cdecl ser_queue_status(struct ser *c, struct comstat32 *st)
{
    status(c, st);
    return done(c);
}

vu32 __cdecl ser_clear_error(struct ser *c, struct comstat32 *st, vu32 *errors)
{
    vu32 f = int_off();
    if (errors) *errors = c->p.comm_error;
    c->p.comm_error = 0;
    int_back(f);
    if (st) status(c, st);
    return done(c);
}

/** @brief Where the client wants the modem status kept (0: here). */
vu32 __cdecl ser_msr_shadow(struct ser *c, vu8 *p)
{
    vu32 f = int_off();
    vu8 m = *c->msr;
    c->msr = p ? p : &c->p.msr_shadow;
    *c->msr = m;
    int_back(f);
    return done(c);
}

vu32 __cdecl ser_modem_status(struct ser *c, vu32 *p)
{
    *p = *c->msr & 0xF0;
    return done(c);
}

/** @brief COMMPROP (the Win32 SDK's PST_RS232, BAUD_, PCF_, SP_ values). */
vu32 __cdecl ser_properties(struct ser *c, vu32 *p)
{
    int i;
    for (i = 0; i < 15; i++) p[i] = 0;
    ((vu16 *)p)[30] = 0;
    p[0] = 0x0001003E;
    p[1] = 1;                           /* a serial port */
    p[5] = 0x00020000;                  /* the most: 115200 */
    p[6] = 1;                           /* RS-232 */
    p[7] = 0x00DB;                      /* DTR/DSR, RTS/CTS, parity, XON/XOFF, settable, special characters */
    p[8] = 0x003F;
    p[9] = 0x00073FFF & ~0x0001;
    p[10] = 0x1F07000F;
    p[11] = c->p.out_size;
    p[12] = c->p.in_size;
    return done(c);
}

/** @brief EscapeCommFunction's functions. */
vu32 __cdecl ser_escape(struct ser *c, vu32 fn, vu32 in, vu32 *out)
{
    vu32 f, b = c->base;
    (void)in;
    if (out) *out = 0;
    if (fn > 13) return fail(c, IE_EXTINVALID);
    if (fn == 10 || fn == 11) {
        if (out) *out = (c->irq << 16) | b;
        return done(c);
    }
    if (c->p.lost & 1) return fail(c, IE_DEFAULT);
    f = int_off();
    switch (fn) {
    case 1: c->hold |= H_XOFF; break;
    case 2: c->hold &= ~H_XOFF; kick(c); break;
    case 3: outb(b + MCR, inb(b + MCR) | MCR_RTS); break;
    case 4: outb(b + MCR, inb(b + MCR) & ~MCR_RTS); break;
    case 5: outb(b + MCR, inb(b + MCR) | MCR_DTR); break;
    case 6: outb(b + MCR, inb(b + MCR) & ~MCR_DTR); break;
    case 12: c->hold |= H_BREAK; outb(b + LCR, inb(b + LCR) | 0x40); break;
    case 13: outb(b + LCR, inb(b + LCR) & ~0x40); c->hold &= ~H_BREAK; kick(c); break;
    }
    int_back(f);
    return done(c);
}

/** @brief 0: what waits to go is dropped; else what came. */
vu32 __cdecl ser_purge(struct ser *c, vu32 which)
{
    vu32 f = int_off();
    if (!which) {
        c->p.out_count = c->p.out_get = c->p.out_put = 0;
    } else {
        c->p.in_count = c->p.in_get = c->p.in_put = 0;
        c->rx_told = 0;
        if (c->held) hold_far_end(c, 0);
    }
    int_back(f);
    return done(c);
}

vu32 __cdecl ser_set_events(struct ser *c, vu32 mask, vu16 *p)
{
    vu32 f = int_off();
    vu16 old = *c->events;
    c->events = p ? p : (vu16 *)&c->p.event_word;
    if (p) *c->events = old;
    c->ev_mask = mask;
    int_back(f);
    return done(c);
}

vu32 __cdecl ser_get_events(struct ser *c, vu32 clear, vu32 *p)
{
    vu32 f = int_off();
    *p = *c->events;
    *c->events &= (vu16)~clear;
    int_back(f);
    return done(c);
}

/** @brief Bytes into the queue, as many as there is room for. */
vu32 __cdecl ser_write(struct ser *c, const vu8 *b, vu32 n, vu32 *written)
{
    vu32 i, f, some;
    if (c->p.lost & 1) return fail(c, IE_DEFAULT);
    f = int_off();
    some = c->p.out_size - c->p.out_count;
    if (some > n) some = n;
    for (i = 0; i < some; i++) {
        ((vu8 *)c->p.out_buf)[c->p.out_put] = b[i];
        if (++c->p.out_put >= c->p.out_size) c->p.out_put = 0;
    }
    c->p.out_count += some;
    if (c->p.out_count >= c->tx_trigger) c->tx_told = 0;
    if (some < n) c->p.comm_error |= CE_TXFULL;
    int_back(f);
    *written = some;
    if (some) kick(c);
    return done(c);
}

vu32 __cdecl ser_read(struct ser *c, vu8 *b, vu32 n, vu32 *nread)
{
    vu32 i, f = int_off();
    if (n > c->p.in_count) n = c->p.in_count;
    for (i = 0; i < n; i++) {
        b[i] = ((vu8 *)c->p.in_buf)[c->p.in_get];
        if (++c->p.in_get >= c->p.in_size) c->p.in_get = 0;
    }
    c->p.in_count -= n;
    c->rx_seen = 0;
    if (c->p.in_count < c->rx_trigger) c->rx_told = 0;
    if (c->held && !(c->p.lost & 1) && c->p.in_count <= c->dcb.xon_lim) hold_far_end(c, 0);
    int_back(f);
    *nread = n;
    done(c);
    return 0xFFFFFFFFu;
}

vu32 __cdecl ser_notify(struct ser *c, portfn proc, vu32 ref)
{
    vu32 f = int_off();
    c->notify = proc;
    c->notify_ref = ref;
    int_back(f);
    return done(c);
}

vu32 __cdecl ser_read_cb(struct ser *c, vu32 n, portfn proc, vu32 ref)
{
    struct vregs s;
    vu32 f = int_off();
    if (n == 0xFFFFFFFFu) proc = NULL;
    c->rx_proc = proc;
    c->rx_ref = ref;
    c->rx_trigger = n;
    c->rx_told = c->rx_seen = 0;
    stop_timer(c);
    if (proc) {
        clr(&s);
        s.eax = 100;
        s.edx = (vu32)c;
        s.esi = (vu32)ser_tick;
        vmm_set_global_time_out(&s);
        c->timer = s.esi;
    }
    int_back(f);
    return done(c);
}

vu32 __cdecl ser_write_cb(struct ser *c, vu32 n, portfn proc, vu32 ref)
{
    vu32 f = int_off();
    if (n == 0xFFFFFFFFu) proc = NULL;
    c->tx_proc = proc;
    c->tx_ref = ref;
    c->tx_trigger = n;
    c->tx_told = c->p.out_count < n;    /* (told when the queue falls below it) */
    int_back(f);
    return done(c);
}

static void *const functions[N_FUNCTIONS] = {
    (void *)ser_set_state, (void *)ser_get_state, (void *)ser_setup, (void *)ser_tx_char, (void *)ser_close,
    (void *)ser_queue_status, (void *)ser_clear_error, (void *)ser_msr_shadow, (void *)ser_properties,
    (void *)ser_escape, (void *)ser_purge, (void *)ser_set_events, (void *)ser_get_events, (void *)ser_write,
    (void *)ser_read, (void *)ser_notify, (void *)ser_read_cb, (void *)ser_write_cb, (void *)ser_modem_status
};

/** @brief VCOMM opens COMn for VM vm (-1: a virtual device). */
struct ser *__cdecl ser_open(const char *name, vu32 vm, long *error)
{
    static struct vid v;
    struct vregs s;
    struct ser *c = ports[(name[3] - '1') & 3];
    vu32 i, h;
    if (!c) { *error = IE_BADID; return NULL; }
    if (c->hvcd) { *error = IE_OPEN; return NULL; }
    h = vcomm_acquire_port(vm == 0xFFFFFFFFu ? (vu32)"SERIAL" : (vu32)c, c->number, vm, 0);
    if (!h) { *error = IE_OPEN; return NULL; }
    c->hvcd = h;
    c->vm = vm;
    c->p.length = sizeof(c->p);
    c->p.version = 0x0100;
    c->p.functions = (vu32 *)functions;
    c->p.n_functions = 16;
    c->p.last_error = c->p.comm_error = c->p.event_word = c->p.res1 = 0;
    c->p.user_proc = c->p.user_events = 0;
    c->p.lost = 0;
    for (i = 0; i < sizeof(c->dcb); i++) ((vu8 *)&c->dcb)[i] = 0;
    c->dcb.flags = DF_BINARY;
    c->p.msr_shadow = 0;
    c->msr = &c->p.msr_shadow;
    c->events = (vu16 *)&c->p.event_word;
    c->ev_mask = 0;
    c->notify = c->rx_proc = c->tx_proc = NULL;
    c->rx_trigger = c->tx_trigger = 0;
    c->hold = c->held = c->now_pending = c->imm_pending = c->started = 0;
    c->had_fifo = (inb(c->base + IIR) & 0x80) != 0;
    ser_setup(c, 0, 0, 0, 0, 0);
    for (i = 0; i < sizeof(v); i++) ((vu8 *)&v)[i] = 0;
    v.irq = (vu16)c->irq;
    v.options = 2;                      /* VPICD_Opt_Can_Share */
    v.hw_int_proc = ser_hw[c->number - 1];
    v.iret_time_out = 500;
    clr(&s);
    s.edi = (vu32)&v;
    vpicd_virtualize(&s);
    if (s.eflags & VF_CF) {
        clr(&s);
        s.ebx = vm;
        s.eax = 0xC0001030u;            /* MB_ASAP | MB_NOWINDOW | MB_SYSTEMMODAL | MB_ICONEXCLAMATION */
        s.ecx = (vu32)"This COM port cannot be opened: another device uses its interrupt. "
                      "Programs for w16 can use the port once one of the two has another interrupt.";
        shell_message(&s);
        vcomm_release_port(c->hvcd, vm);
        c->hvcd = 0;
        *error = IE_HARDWARE;
        return NULL;
    }
    c->hirq = s.eax;
    return c;
}

/** @brief A number of [386Enh], COMn followed by what. */
static vu32 setting(vu32 n, const char *what, int hex, vu32 dflt)
{
    static char key[20] = "COM";
    struct vregs s;
    int i;
    key[3] = (char)('0' + n);
    for (i = 0; (key[4 + i] = what[i]) != 0; i++)
        ;
    clr(&s);
    s.eax = dflt;
    s.edi = (vu32)key;
    if (hex) vmm_profile_hex(&s); else vmm_profile_dec(&s);
    return s.eax;
}

/** @brief VCOMM starts the driver (0): the ports the BIOS knows, at the
 *         usual places only, or that SYSTEM.INI gives both an address and
 *         an interrupt. The chip is not looked for. */
vu32 __cdecl ser_driver(vu32 what)
{
    static const struct { vu16 base; vu8 n, irq; } usual[5] = {
        { 0x3F8, 1, 4 }, { 0x2F8, 2, 3 }, { 0x3E8, 3, 4 }, { 0x3320, 3, 3 }, { 0x2E8, 4, 3 } };
    vu32 n, i, base, irq, b, added = 0;
    struct ser *c;
    if (what) return 0;
    for (n = 1; n <= 4; n++) {
        base = irq = 0;
        for (i = 0; i < 5; i++)
            if (((vu16 *)0x400)[n - 1] == usual[i].base && usual[i].n == n) { base = usual[i].base; irq = usual[i].irq; }
        if ((b = setting(n, "Base", 1, 0)) != 0 && (i = setting(n, "Irq", 0, 0)) != 0) { base = b; irq = i; }
        if (!base) continue;
        c = (struct ser *)vmm_heap_alloc(sizeof(*c), 1);
        if (!c) continue;
        c->base = base;
        c->irq = irq;
        c->number = n;
        c->tx_fifo = setting(n, "TxFifo", 1, 0) != 0;
        c->force_dsr = setting(n, "ForceDSR", 1, 0) != 0;
        i = setting(n, "Fifo", 1, 2);
        c->fifo_set = (vu8)(i > 2 ? 2 : i);
        i = setting(n, "RxTrigger", 0, 8);
        c->trigger = i <= 1 ? 0x00 : i <= 4 ? 0x40 : i <= 8 ? 0x80 : 0xC0;
        ports[n - 1] = c;
        if (vcomm_add_port(0, (vu32)ser_open, names[n - 1])) added = 1;
    }
    return added;
}

void __cdecl ser_control(struct vregs *r)
{
    struct vregs s;
    int n;
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT) {
        clr(&s);
        vcomm_get_version(&s);
        if ((s.eflags & VF_CF) || !vcomm_register_driver(ser_driver)) r->eflags |= VF_CF;
    } else if (r->eax == SYSTEM_EXIT) {
        /* (the mask is the VM's again) */
        for (n = 0; n < 4; n++)
            if (ports[n] && ports[n]->hirq) {
                outb(ports[n]->base + IER, 0);
                clr(&s);
                s.eax = ports[n]->hirq;
                vpicd_phys_unmask(&s);
            }
    }
}
