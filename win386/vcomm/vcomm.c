/* vcomm.c - w16's VCOMM.386, the virtual communications device (002Bh) of
 * Windows for Workgroups 3.11, an external VxD (SYSTEM.INI [386Enh]
 * device=vcomm.386): ARCHITECTURE.md 12.33.
 *
 * VCOMM owns no hardware. Port drivers (SERIAL.386, LPT.386 and other
 * makers') register their ports' names with it; its clients open a port by
 * name and use it through VCOMM's services, each of which goes to the
 * driver's function of the same meaning. Programs reach it through the API
 * (V86 and protected mode): Windows for Workgroups' COMM.DRV does all its
 * work so. For COM1 to COM4 VCOMM gets the port from VCD for the driver,
 * asking the user when a DOS program has it.
 *
 * Sources: a clean-room specification of Windows for Workgroups 3.11's
 * VCOMM.386; the Windows 3.1 SDK (DCB, COMSTAT, the IE_ and CE_ errors) and
 * DDK (the VMM services). Checked against Microsoft's with VXO.386 on both
 * sides of it (tests/vcommcmp.sh).
 */
#include "vcomm.h"

#define S(n) void __cdecl n(struct vregs *r);
S(vmm_get_cur_vm) S(vmm_map_flat) S(vmm_schedule_vm_event) S(vmm_save_client_state)
S(vmm_restore_client_state) S(vmm_begin_nest_exec) S(vmm_end_nest_exec) S(vmm_simulate_far_call)
S(vmm_resume_exec)
S(vcd_get_version) S(vcd_acquire) S(vcd_free) S(vcd_acquire_win) S(vcd_free_win) S(vcd_steal_win)
S(shell_message)
#undef S
vu32 __cdecl vmm_heap_alloc(vu32 size, vu32 flags);
vu32 __cdecl vmm_heap_free(vu32 p, vu32 flags);
vu32 __cdecl driver_call(vu32 proc, vu32 a1, vu32 a2, vu32 a3, vu32 a4, vu32 a5, vu32 a6);
extern char vc_event[];
#pragma aux vc_event "*"

void int_on(void);
#pragma aux int_on = "sti" modify exact [];
/** @brief Interrupts as the caller had them (the entry code turns them off):
 *         a port driver may wait for the clock. */
static void int_as(const struct vregs *r)
{
    if (r->eflags & VF_IF) int_on();
}

/* the ports there are, the newest first */
struct port { struct port *next; vu32 open; const char *name; };
static struct port *ports;
static vu32 vcd_version;

/* ---- the services (C calling convention but Get_Version) ---- */

/** @brief VCOMM_Get_Version: 1.00. */
void __cdecl vc_get_version(struct vregs *r)
{
    r->eax = 0x0100;
    r->eflags &= ~VF_CF;
}

/** @brief A port driver starts: it is called back at once with 0
 *         (initialise), and adds its ports. */
vu32 __cdecl vc_register_driver(vu32 (__cdecl *control)(vu32))
{
    return control ? driver_call((vu32)control, 0, 0, 0, 0, 0, 0) : 0;
}

/** @brief A port's name and the driver's procedure that opens it. */
vu32 __cdecl vc_add_port(vu32 ref, vu32 open, const char *name)
{
    struct port *p = (struct port *)vmm_heap_alloc(sizeof(*p), 1);
    (void)ref;
    if (!p) return 0;
    p->open = open;
    p->name = name;
    p->next = ports;
    ports = p;
    return 1;
}

/** @brief A DOS program has COMn: may Windows take it? */
static int ask_user(vu32 vm, vu32 n)
{
    static char text[] = "A DOS program is using the COM? port. Do you want w16 to take the port from it?";
    struct vregs s;
    vu32 i;
    for (i = 0; text[i] != 'M' || text[i - 1] != 'O'; i++)
        ;
    text[i + 1] = (char)('0' + n);
    clr(&s);
    s.ebx = vm;
    s.eax = 0x34;                       /* MB_YESNO | MB_ICONEXCLAMATION */
    s.ecx = (vu32)text;
    s.edi = (vu32)"Device Conflict";
    shell_message(&s);
    /* (without a callback the answer is in EAX, as Windows for
     * Workgroups' SHELL gives it: VXU.386, commbox) */
    return !(s.eflags & VF_CF) && s.eax == 6;
}

/**
 * @brief A port for its driver, from VCD.
 * @param lost_in the driver's structure for the port, whose byte at 3Bh is
 *        told when a DOS program takes the port
 * @param n the port's number: 1 to 4 for COM1 to COM4 (others are nobody's
 *        business: n itself comes back)
 * @param vm the VM it is for; -1 for a virtual device
 * @return VCD's handle, 0 when the port cannot be had
 */
vu32 __cdecl vc_acquire_port(vu32 lost_in, vu32 n, vu32 vm, vu32 flags)
{
    struct vregs s;
    int try;
    (void)flags;
    if (n < 1 || n > 4 || vcd_version < 0x0400) return n;
    if (vm == 0xFFFFFFFFu) {
        clr(&s);
        s.eax = n;
        vcd_acquire(&s);
        return s.eflags & VF_CF ? 0 : s.eax;
    }
    for (try = 0; try < 2; try++) {
        clr(&s);
        s.eax = n;
        s.ebx = vm;
        s.ecx = try;
        s.esi = lost_in;
        s.edi = 0x3B;
        vcd_acquire_win(&s);
        if (!(s.eflags & VF_CF)) return s.eax;
        if (!(s.eflags & VF_ZF) || try || !ask_user(vm, n)) return 0;
    }
    return 0;
}

vu32 __cdecl vc_release_port(vu32 h, vu32 vm)
{
    struct vregs s;
    if (vcd_version < 0x0400 || h < 0xFFFF) return 0;
    clr(&s);
    s.eax = h;
    s.ebx = vm;
    if (vm == 0xFFFFFFFFu) vcd_free(&s); else vcd_free_win(&s);
    return 0;
}

/** @brief The port wanted back from a DOS program: 1 when it is had. */
vu32 __cdecl vc_steal_port(vu32 h, vu32 vm)
{
    struct vregs s;
    clr(&s);
    s.esi = h;
    s.ebx = vm;
    vcd_steal_win(&s);
    return s.eax;
}

/** @brief A port opened by its name (any case): its structure, or a
 *         negative IE_ error. */
vu32 __cdecl vc_open(const char *name, vu32 vm)
{
    struct port *p;
    struct portdata *d;
    long error = 0;
    vu32 i;
    for (p = ports; p; p = p->next) {
        for (i = 0; (p->name[i] | 0x20) == (name[i] | 0x20) && name[i]; i++)
            ;
        if (!p->name[i] && !name[i]) break;
    }
    if (!p) return (vu32)IE_BADID;
    d = (struct portdata *)driver_call(p->open, (vu32)name, vm, (vu32)&error, 0, 0, 0);
    if (!d) return (vu32)error;
    d->valid = PORT_VALID;
    d->user_pending = 0;
    d->last_error = 0;                  /* (LPT.386 of Microsoft's leaves it as it is) */
    return (vu32)d;
}

/** @brief The driver's function n for an open port, 0 for a port that
 *         is not open or a function it does not have (IE_INVALID). */
static vu32 function(struct portdata *d, int n)
{
    if (!d || d->valid != PORT_VALID) return 0;
    if (!d->functions || !d->functions[n]) { d->last_error = (vu32)IE_INVALID; return 0; }
    return d->functions[n];
}

#define FN0(name, n) \
    vu32 __cdecl name(struct portdata *d) \
    { vu32 f = function(d, n); return f ? driver_call(f, (vu32)d, 0, 0, 0, 0, 0) : 0; }
#define FN1(name, n) \
    vu32 __cdecl name(struct portdata *d, vu32 a) \
    { vu32 f = function(d, n); return f ? driver_call(f, (vu32)d, a, 0, 0, 0, 0) : 0; }
#define FN2(name, n) \
    vu32 __cdecl name(struct portdata *d, vu32 a, vu32 b) \
    { vu32 f = function(d, n); return f ? driver_call(f, (vu32)d, a, b, 0, 0, 0) : 0; }
#define FN3(name, n) \
    vu32 __cdecl name(struct portdata *d, vu32 a, vu32 b, vu32 c) \
    { vu32 f = function(d, n); return f ? driver_call(f, (vu32)d, a, b, c, 0, 0) : 0; }

FN2(vc_set_state, PF_SETSTATE)
FN1(vc_get_state, PF_GETSTATE)
FN1(vc_tx_char, PF_TXCHAR)
FN1(vc_queue_status, PF_QUEUESTATUS)
FN2(vc_clear_error, PF_CLEARERROR)
FN1(vc_modem_status, PF_MODEMSTATUS)
FN1(vc_properties, PF_PROPERTIES)
FN3(vc_escape, PF_ESCAPE)
FN1(vc_purge, PF_PURGE)
FN2(vc_set_events, PF_SETEVENTS)
FN2(vc_get_events, PF_GETEVENTS)
FN2(vc_notify, PF_NOTIFY)
FN3(vc_read_cb, PF_READCB)
FN3(vc_write_cb, PF_WRITECB)

vu32 __cdecl vc_setup(struct portdata *d, vu32 in, vu32 nin, vu32 out, vu32 nout, vu32 info)
{
    vu32 f = function(d, PF_SETUP);
    return f ? driver_call(f, (vu32)d, in, nin, out, nout, info) : 0;
}

/** @brief The port closed: no service takes it from here on, whatever the
 *         driver does yet. */
vu32 __cdecl vc_close(struct portdata *d)
{
    vu32 f;
    if (!d || d->valid != PORT_VALID) return 0;
    f = function(d, PF_CLOSE);
    d->valid = 0;
    return f ? driver_call(f, (vu32)d, 0, 0, 0, 0, 0) : 0;
}

vu32 __cdecl vc_write(struct portdata *d, vu32 buf, vu32 n, vu32 *done)
{
    vu32 f = function(d, PF_WRITE);
    if (d && d->valid == PORT_VALID) *done = 0;
    return f ? driver_call(f, (vu32)d, buf, n, (vu32)done, 0, 0) : 0;
}

vu32 __cdecl vc_read(struct portdata *d, vu32 buf, vu32 n, vu32 *done)
{
    vu32 f = function(d, PF_READ);
    if (d && d->valid == PORT_VALID) *done = 0;
    return f ? driver_call(f, (vu32)d, buf, n, (vu32)done, 0, 0) : 0;
}

vu32 __cdecl vc_last_error(struct portdata *d)
{
    return d->last_error;
}

/* ---- the API: AX the function, EBX the port ---- */
/* the ports programs have opened: EBX is a ring-0 address from a program,
 * and is not looked at unless it is one of these */
struct opened { struct opened *next; struct portdata *d; vu32 vm; };
static struct opened *opens;

static int api_port(struct portdata *d)
{
    struct opened *o;
    for (o = opens; o && o->d != d; o = o->next)
        ;
    return o != NULL;
}

static void api_opened(struct portdata *d, vu32 vm)
{
    struct opened *o;
    if (api_port(d)) return;
    o = (struct opened *)vmm_heap_alloc(sizeof(*o), 1);
    if (!o) return;
    o->d = d;
    o->vm = vm;
    o->next = opens;
    opens = o;
}

static void api_closed(struct portdata *d)
{
    struct opened **pp, *o;
    for (pp = &opens; (o = *pp) != NULL && o->d != d; pp = &o->next)
        ;
    if (!o) return;
    *pp = o->next;
    vmm_heap_free((vu32)o, 0);
}

static struct client_regs *cl;          /* the client's registers of the call under way */

/** @brief The flat address of the client's segment register at offset seg
 *         of its registers and the 32-bit one at off (0 when it is null). */
static vu32 flat(vu32 seg, vu32 off)
{
    struct vregs s;
    if (!*(vu16 *)((vu32)cl + seg) && !(*(vu32 *)((vu32)cl + off) & 0xFFFF)) return 0;
    clr(&s);
    s.eax = (seg << 8) | off;
    s.ebp = (vu32)cl;
    vmm_map_flat(&s);
    return s.eax == 0xFFFFFFFFu ? 0 : s.eax;
}
#define C_ES 0x38
#define C_DS 0x3C
#define C_SS 0x34
#define C_EDI 0x00
#define C_EDX 0x14

/** @brief A 16:16 pointer of the client's, flat: through its ES and EDX. */
static vu32 flat_far(vu32 p)
{
    vu16 es = cl->es;
    vu32 edx = cl->edx, r;
    if (!p) return 0;
    cl->es = (vu16)(p >> 16);
    cl->edx = p & 0xFFFF;
    r = flat(C_ES, C_EDX);
    cl->es = es;
    cl->edx = edx;
    return r;
}

/** @brief Windows 3.1's DCB (25 bytes) as VCOMM's. */
static void dcb_from16(struct dcb *d, const vu8 *w)
{
    vu32 i;
    for (i = 0; i < sizeof(*d); i++) ((vu8 *)d)[i] = 0;
    d->length = sizeof(*d);
    d->baud = *(vu16 *)(w + 1);
    d->byte_size = w[3];
    d->parity = w[4];
    d->stop_bits = w[5];
    d->rls_timeout = *(vu16 *)(w + 6);
    d->cts_timeout = *(vu16 *)(w + 8);
    d->dsr_timeout = *(vu16 *)(w + 10);
    d->flags = *(vu16 *)(w + 12);
    d->xon = w[14];
    d->xoff = w[15];
    d->xon_lim = *(vu16 *)(w + 16);
    d->xoff_lim = *(vu16 *)(w + 18);
    d->err_char = w[20];
    d->eof_char = w[21];
    d->evt_char = w[22];
    d->tx_delay = *(vu16 *)(w + 23);
}

/** @brief A notification from the port driver for the API's client: what
 *         it is about is gathered, and the program's procedure called once
 *         from an event of its VM. */
void __cdecl vc_user_notify(struct portdata *d, vu32 ref, vu32 event, vu32 detail)
{
    struct vregs s;
    (void)ref;
    (void)detail;
    d->user_events |= event;
    if (d->user_pending & 1) return;
    d->user_pending |= 1;
    clr(&s);
    s.ebx = d->user_vm;
    s.edx = (vu32)d;
    s.esi = (vu32)vc_event;
    vmm_schedule_vm_event(&s);
}

/** @brief That event: the procedure gets AX its reference, BX the CN_
 *         bits, EDX the port. */
void __cdecl vc_event_proc(struct vregs *r)
{
    struct portdata *d = (struct portdata *)r->edx;
    struct client_regs *c = (struct client_regs *)CB_CLIENT(r->ebx), keep;
    struct vregs s;
    vu32 events;
    int_as(r);
    events = d->user_events;
    d->user_events = 0;
    d->user_pending &= ~1;
    if (!events || !d->user_proc || d->valid != PORT_VALID) return;
#define NEST(svc) (clr(&s), s.ebp = (vu32)c, svc)
    NEST(s.edi = (vu32)&keep); vmm_save_client_state(&s);
    NEST(s.eax = 0); vmm_begin_nest_exec(&s);
    c->eax = (c->eax & 0xFFFF0000u) | (d->user_ref & 0xFFFF);
    c->ebx = (c->ebx & 0xFFFF0000u) | events;
    c->edx = (vu32)d;
    NEST(s.ecx = d->user_proc >> 16); s.edx = d->user_proc & 0xFFFF; vmm_simulate_far_call(&s);
    NEST(s.eax = 0); vmm_resume_exec(&s);
    NEST(s.eax = 0); vmm_end_nest_exec(&s);
    NEST(s.esi = (vu32)&keep); vmm_restore_client_state(&s);
}

void __cdecl vc_api(struct vregs *r)
{
    struct portdata *d;
    struct dcb dcb;
    struct comstat32 st;
    vu32 v = 0, p, q, n, vm = r->ebx;
    vu8 *b;
    char name[8];

    int_as(r);
    cl = (struct client_regs *)r->ebp;
    d = (struct portdata *)cl->ebx;
#define AX(v) (cl->eax = (cl->eax & 0xFFFF0000u) | ((v) & 0xFFFF))
    v = cl->eax & 0xFFFF;
    if (v != 0 && v != 2 && !api_port(d)) { AX(0); return; }
    v = 0;
    switch (cl->eax & 0xFFFF) {
    case 0:                             /* OpenComm: BX COMn's or LPTn's (bit 7) number less 1 */
        n = (cl->ebx & 0x7F) + 1;
        p = 3;
        name[0] = cl->ebx & 0x80 ? 'L' : 'C';
        name[1] = cl->ebx & 0x80 ? 'P' : 'O';
        name[2] = cl->ebx & 0x80 ? 'T' : 'M';
        if (n >= 100) name[p++] = (char)('0' + n / 100);
        if (n >= 10) name[p++] = (char)('0' + n / 10 % 10);
        name[p++] = (char)('0' + n % 10);
        name[p] = 0;
        v = vc_open(name, vm);
        if (v < 0xFFFFFF00u) api_opened((struct portdata *)v, vm);
        AX(v);
        cl->edx = (cl->edx & 0xFFFF0000u) | (v >> 16);
        return;
    case 1:                             /* SetCommState: ES:DX the DCB */
        if ((p = flat(C_ES, C_EDX)) == 0) { AX(IE_DEFAULT); return; }
        dcb_from16(&dcb, (vu8 *)p);
        vc_set_state(d, (vu32)&dcb, 0xFFFFFFFFu);
        AX(d->last_error);
        return;
    case 2:                             /* SetupComm: on the stack, the port and the two queues */
        if ((p = flat_far(((vu32)cl->ss << 16) | (cl->esp & 0xFFFF))) == 0) { AX(0); return; }
        b = (vu8 *)p;                   /* (a return address first; EBX is not the port here) */
        d = *(struct portdata **)(b + 2);
        if (!api_port(d)) { AX(0); return; }
        p = flat_far(*(vu32 *)(b + 6));
        q = flat_far(*(vu32 *)(b + 12));
        if (!p || !q) { AX(0); return; }        /* (COMM.DRV has none for a printer) */
        vc_setup(d, ANY_VM(vm, p), *(vu16 *)(b + 10), ANY_VM(vm, q), *(vu16 *)(b + 16), 0);
        AX(0xFFFF);
        return;
    case 3:                             /* TransmitCommChar: CL */
        vc_tx_char(d, cl->ecx & 0xFF);
        AX(d->last_error);
        return;
    case 4:                             /* CloseComm */
        vc_close(d);
        api_closed(d);
        AX(d->last_error);
        return;
    case 5:                             /* ClearCommError: ES:DX a COMSTAT, or 0:0 */
        p = flat(C_ES, C_EDX);
        vc_clear_error(d, (vu32)&st, (vu32)&v);
        if (p) {
            *(vu8 *)p = (vu8)st.flags;
            *(vu16 *)(p + 1) = (vu16)st.in_queue;
            *(vu16 *)(p + 3) = (vu16)st.out_queue;
        }
        AX(v);
        return;
    case 6:                             /* EscapeCommFunction: CX -> DX:AX */
        v = 0;
        vc_escape(d, cl->ecx & 0xFFFF, 0, (vu32)&v);
        AX(v);
        cl->edx = (cl->edx & 0xFFFF0000u) | (v >> 16);
        return;
    case 7:                             /* PurgeComm: CX */
        vc_purge(d, cl->ecx & 0xFFFF);
        AX(d->last_error);
        return;
    case 8:                             /* SetCommEventMask: CX, ES:DX the event word */
        p = flat(C_ES, C_EDX);
        vc_set_events(d, cl->ecx & 0xFFFF, p ? ANY_VM(vm, p) : 0);
        AX(d->last_error);
        return;
    case 9:                             /* GetCommEventMask: CX, ES:DX a dword */
        if ((p = flat(C_ES, C_EDX)) == 0) { AX(0); return; }
        vc_get_events(d, cl->ecx & 0xFFFF, p);
        AX(d->last_error);
        return;
    case 10: {                          /* the modem status kept at ES:DX */
        vu32 f = function(d, PF_MSRSHADOW);
        p = flat(C_ES, C_EDX);
        if (f) driver_call(f, (vu32)d, p ? ANY_VM(vm, p) : 0, 0, 0, 0, 0);
        return;
    }
    case 11:                            /* WriteComm: CX bytes at ES:DX (one: in SI) */
        n = cl->ecx & 0xFFFF;
        v = cl->esi & 0xFF;
        p = n == 1 ? (vu32)&v : flat(C_ES, C_EDX);
        q = 0;
        if (p) vc_write(d, p, n, &q);
        AX(q);
        return;
    case 12:                            /* ReadComm: CX bytes to SI:DX, their count to ES:DI too */
        p = flat_far((cl->esi << 16) | (cl->edx & 0xFFFF));
        q = flat(C_ES, C_EDI);
        n = p ? vc_read(d, p, cl->ecx & 0xFFFF, &v) : 0;
        if (q) *(vu32 *)q = v;
        AX(v);
        cl->eflags = (cl->eflags & ~VF_ZF) | (n ? 0 : VF_ZF);
        return;
    case 13:                            /* EnableCommNotification: EDI the procedure (0: none), CX */
        d->user_proc = cl->edi;         /* its reference, DX how many bytes come, SI how few wait to go */
        d->user_ref = cl->ecx & 0xFFFF;
        d->user_vm = vm;
        d->user_events = 0;
        p = cl->edi ? (vu32)vc_user_notify : 0;
        vc_notify(d, p, d->user_ref);
        n = cl->esi & 0xFFFF;
        vc_write_cb(d, n == 0xFFFF ? 0xFFFFFFFFu : n, p, d->user_ref);
        n = cl->edx & 0xFFFF;
        v = vc_read_cb(d, n == 0xFFFF ? 0xFFFFFFFFu : n, p, d->user_ref);
        AX(v);
        return;
    }
    AX(0);
}

/** @brief A VM that ends has its ports closed. */
static void vm_gone(vu32 vm)
{
    struct opened *o, *n;
    for (o = opens; o; o = n) {
        n = o->next;
        if (o->vm != vm) continue;
        o->d->user_proc = 0;
        vc_close(o->d);
        api_closed(o->d);
    }
}

/** @brief Device_Init: VCD's version (Windows 3.1's has no services for
 *         VCOMM: the ports are then taken without it). */
void __cdecl vc_control(struct vregs *r)
{
    struct vregs s;
    r->eflags &= ~VF_CF;
    if (r->eax == DESTROY_VM) vm_gone(r->ebx);
    if (r->eax != DEVICE_INIT) return;
    clr(&s);
    vcd_get_version(&s);
    if (!(s.eflags & VF_CF)) vcd_version = s.eax & 0xFFFF;
}
