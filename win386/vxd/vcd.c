/* vcd.c - w16's VCD, the virtual COM port device (device 000Eh), a module
 * of WIN386.EXE's W3 table (ARCHITECTURE.md 12.32).
 *
 * A COM port belongs to one VM at a time. The owner's accesses go straight
 * to the chip (or to the device that virtualised the port, service 3);
 * every other VM's are trapped and answered from bytes kept for that VM,
 * until it does something that needs the real chip: data, a second look at
 * the line or modem status, OUT2. Then the port is contended for: given at
 * once when nobody has it or its owner has not used it for COMxAutoAssign,
 * else the user is asked (SHELL_Resolve_Contention). When the port changes
 * hands the old owner's divisor, line control, interrupt enables and modem
 * control are kept with its VM and the new owner's are put in the chip.
 *
 * Windows' serial driver does not go through the ports' trapping to get a
 * port: it asks here (the PM API, function 4), and is given the port's
 * address and interrupt and a procedure to call from its ring-0 interrupt
 * handler (VPICD's bimodal handlers) when it uses the port.
 *
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (VCD's
 * four services, the port procedures, SHELL_Resolve_Contention, the VPICD
 * services); a clean-room specification of VCD; the 8250/16450/16550 data
 * sheets. What Windows 3.1's does was observed with VXQ.386 and COMT
 * (tests/vcdprobe.sh, tests/scripts/vcd): ARCHITECTURE.md 12.32 has it all.
 */
#include "w16vxd.h"

#define NULL ((void *)0)

#define S(n) void __cdecl n(struct vregs *r);
S(vmm_get_version) S(vmm_get_sys_vm) S(vmm_get_time) S(vmm_profile_dec) S(vmm_profile_hex) S(vmm_profile_bool)
S(vmm_profile_fix) S(vmm_install_io) S(vmm_simulate_io) S(vmm_enable_global) S(vmm_disable_global)
S(vmm_enable_local) S(vmm_disable_local) S(vmm_hook_v86_int) S(vmm_adjust_time)
S(vmm_map_flat) S(vmm_adjust_prio) S(vmm_set_global_time_out) S(vmm_cancel_time_out) S(vpicd_status)
S(vpicd_virtualize) S(vpicd_set_req) S(vpicd_clear_req) S(vpicd_phys_eoi) S(vpicd_default)
S(shell_contention) S(shell_sysmodal) S(shell_message)
#undef S
vu32 __cdecl vmm_heap_alloc(vu32 size, vu32 flags);
vu32 __cdecl vmm_alloc_cb_area(vu32 size, vu32 flags);
void __cdecl vxd_call_proc(vu32 proc, struct vregs *r);
extern char vcd_io[], vcd_hw[], vcd_virt[], vcd_eoi[], vcd_mask[], vcd_iret[], vcd_used[], vcd_int14[], vcd_hurry_tmo[];
#pragma aux vcd_io "*"
#pragma aux vcd_hw "*"
#pragma aux vcd_virt "*"
#pragma aux vcd_eoi "*"
#pragma aux vcd_mask "*"
#pragma aux vcd_iret "*"
#pragma aux vcd_used "*"
#pragma aux vcd_int14 "*"
#pragma aux vcd_hurry_tmo "*"

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
static vu32 get_cs(void);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];
#pragma aux get_cs = "xor eax, eax" "mov ax, cs" value [eax] modify exact [eax];

/* the 8250's registers and the bits used here */
#define R_DATA 0
#define R_IER  1
#define R_IIR  2
#define R_LCR  3
#define R_MCR  4
#define R_LSR  5
#define R_MSR  6
#define LCR_DLAB 0x80
#define MCR_OUT2 0x08
#define IER_THRE 0x02

/* A port, the DDK's VCD_COM_Struc: the devices that virtualise ports have
 * its address (service 3's result) and their own bytes behind it, from 64h
 * on. The fields up to the structure's 3Ch are where Windows 3.1's are;
 * COMBUFF reads cb_off, io_base, owner and irq_handle */
#pragma pack(1)
struct com {
    vu32 cb_off;                /* 00 its bytes in every VM's control block (struct state) */
    vu8  number;                /* 04 1 for COM1 ... */
    vu8  irq;                   /* 05 */
    vu16 flags;                 /* 06 CF_ below */
    vu32 res0;                  /* 08 */
    vu32 auto_assign;           /* 0C COMxAutoAssign in ms; -1: always ask */
    char name[8];               /* 10 "COM1    ", for the user */
    vu32 io_base;               /* 18 */
    vu32 owner;                 /* 1C the VM's handle, 0: nobody */
    vu32 irq_handle;            /* 20 VPICD's, 0 until the port has had an owner */
    vu32 last_used;             /* 24 when the owner last used it (Get_System_Time);
                                 *    Windows for Workgroups' SERIAL.386 writes it itself */
    vu8 *lost;                  /* 28 where the serial driver is told that a DOS box took the port
                                 *    from it (bit 0), or 0 */
    vu32 res1[2];
    vu8  div_lo, div_hi, ier, lcr, mcr, lsr, msr, res2;     /* 34 as DOS left the chip */
    vu32 list;                  /* 3C service 3's twenty procedures, or 0 */
    struct com *next;           /* 40 */
    vu32 asking;                /* 44 the user is being asked about it */
    vu32 hurried, hurry_tmo;    /* 48 the VM that runs before others now, the time-out that ends it */
    vu32 res3[5];
};                              /* 64 */
/* a VM's own view of a port it has not got (VCD_CB_Struc: COMBUFF reads
 * the interrupt enables, line and modem control at 2, 3 and 4) */
struct state {
    vu8 div_lo, div_hi, ier, lcr, mcr;
    vu8 seen;                   /* 05 bit 0: the line status given once, 1: the modem status */
    vu8 refused;                /* 06 bit 0: the user gave the port to another VM: not asked again,
                                 *    1: told that a virtual device has it */
    vu8 res[17];
};                              /* 18 */
#pragma pack()
#define CF_GLOBAL   0x0001      /* another device shares it out (service 1) */
#define CF_NOSHARE  0x0002      /* service 3 without the "IRQ can be shared" bit */
#define CF_IRQ_BAD  0x0004      /* its IRQ could not be had: not tried again */
#define OWNER_VXD   0xFFFFFFFFu /* owner: a virtual device has it (service 4) */
#define CF_WINDOWS  0x0100      /* Windows' serial driver has it (the API's function 4) */
#define ST(c, vm) ((struct state *)((vm) + (c)->cb_off))

/* service 3's list (the DDK's VCD_ProcList_Struc), by index */
#define VPS_CONTROL 0
#define VPS_HW_INT  1
#define VPS_VIRT    2
#define VPS_EOI     3
#define VPS_MASK    4
#define VPS_IRET    5
#define VPS_IO      6           /* then in and out for each register, 0 to 6 */

/* where a port is, until it has its structure */
struct slot { vu16 base; vu8 irq; };
static struct slot *slots;
static vu32 n_slots, sys_vm;
static struct com *coms;
static int init_done, commdrv30;
static int wfw;                         /* Windows for Workgroups' WIN386 (3.11): services 4 to 8 */
static vu32 boost;                      /* COMBoostTime, ms */

static void clr(struct vregs *r)
{
    vu32 *p = (vu32 *)r, i;
    for (i = 0; i < sizeof(*r) / 4; i++) p[i] = 0;
}

/* a service that takes EAX and EBX */
static void call2(void __cdecl (*svc)(struct vregs *), vu32 eax, vu32 ebx)
{
    struct vregs s;
    clr(&s);
    s.eax = eax;
    s.ebx = ebx;
    svc(&s);
}

static vu32 now(void)
{
    struct vregs s;
    clr(&s);
    vmm_get_time(&s);
    return s.eax;
}

/** @brief Port number n's structure, NULL if it is not there. */
static struct com *port(vu32 n)
{
    struct com *c;
    for (c = coms; c; c = c->next)
        if (c->number == n) return c;
    return NULL;
}

/** @brief The procedure n of the device that virtualised the port, or 0. */
static vu32 proc(struct com *c, int n)
{
    return c->list ? ((vu32 *)c->list)[n] : 0;
}

/* ---- the trapping ---- */

/** @brief The port's seven registers trapped in VM vm, or let through. */
static void trapping(struct com *c, vu32 vm, int on)
{
    struct vregs s;
    vu32 i;
    for (i = 0; i <= R_MSR; i++) {
        clr(&s);
        s.ebx = vm;
        s.edx = c->io_base + i;
        if (on) vmm_enable_local(&s); else vmm_disable_local(&s);
    }
}

/** @brief The owner's accesses: let through, but trapped for the device
 *         that virtualised the port (not while it is Windows' or global). */
static void owner_trapping(struct com *c)
{
    if (c->owner && c->owner != OWNER_VXD) trapping(c, c->owner, c->list && !(c->flags & (CF_GLOBAL | CF_WINDOWS)));
}

/* ---- the port's interrupt ---- */
static struct vid vid;

/** @brief The port's IRQ taken from VPICD, at its first owner (as
 *         Windows 3.1 does: a port nobody uses leaves the IRQ alone).
 *  @return 0 when another device has it for itself */
static int take_irq(struct com *c)
{
    struct vregs s;
    if (c->irq_handle) return 1;
    if (c->flags & CF_IRQ_BAD) return 0;
    vid.irq = c->irq;
    vid.options = (c->flags & CF_NOSHARE) ? 0 : 2;      /* VPICD_Opt_Can_Share */
    vid.hw_int_proc = (vu32)vcd_hw;
    vid.virt_int_proc = !c->list || proc(c, VPS_VIRT) ? (vu32)vcd_virt : 0;
    vid.eoi_proc = !c->list || proc(c, VPS_EOI) ? (vu32)vcd_eoi : 0;
    vid.mask_change_proc = (vu32)vcd_mask;
    vid.iret_proc = !c->list || proc(c, VPS_IRET) ? (vu32)vcd_iret : 0;
    vid.iret_time_out = 500;
    clr(&s);
    s.edi = (vu32)&vid;
    vpicd_virtualize(&s);
    if (s.eflags & VF_CF) { c->flags |= CF_IRQ_BAD; return 0; }
    c->irq_handle = s.eax;
    return 1;
}

static struct com *by_irq(vu32 handle)
{
    struct com *c;
    for (c = coms; c; c = c->next)
        if (c->irq_handle == handle) return c;
    return NULL;
}

/** @brief Another port here with the same IRQ, NULL if there is none. */
static struct com *line_mate(struct com *c)
{
    struct com *o;
    for (o = coms; o; o = o->next)
        if (o != c && o->irq == c->irq && o->irq_handle) return o;
    return NULL;
}

/** @brief Has the chip an interrupt? Reading the cause ends a "transmitter
 *         empty": it is raised again (its enable bit off and on). */
static int chip_asks(struct com *c)
{
    vu32 iir = inb(c->io_base + R_IIR), ier;
    if (iir & 1) return 0;
    if ((iir & 0x0E) == 2) {
        ier = inb(c->io_base + R_IER);
        outb(c->io_base + R_IER, ier & ~IER_THRE);
        outb(c->io_base + R_IER, ier);
    }
    return 1;
}

/* An 8250 holds one byte and a DOS program rarely turns a 16550's FIFO on,
 * so a VM that is not running must run at once for its port's interrupt: a
 * box that shares the processor with Windows got 2 bytes of 300 at 900 a
 * second before (Windows 3.1: all). It runs before the others (Adjust_
 * Exec_Priority) until its handler returns, at most HURRY_MS */
#define HURRY       0x1000
#define HURRY_MS    50
#define ST_VIRT_MASK 0x10               /* VPICD_Get_Complete_Status (vpicd.c) */

/** @brief The hurry is over: the VM is one of the others again. */
static void hurry_end(struct com *c)
{
    struct vregs s;
    if (!c->hurried) return;
    call2(vmm_adjust_prio, (vu32)-HURRY, c->hurried);
    c->hurried = 0;
    clr(&s);
    s.esi = c->hurry_tmo;
    c->hurry_tmo = 0;
    if (s.esi) vmm_cancel_time_out(&s);
}

/** @brief The time-out: the handler has not come or not returned. */
void __cdecl vcd_hurry_over(struct vregs *r)
{
    struct com *c = (struct com *)r->edx;
    c->hurry_tmo = 0;
    hurry_end(c);
}

/** @brief The port's owner runs now for its interrupt (not if it has the
 *         IRQ masked: no handler would come). */
static void hurry(struct com *c)
{
    struct vregs s;
    if (c->hurried) return;
    clr(&s);
    s.eax = c->irq_handle;
    s.ebx = c->owner;
    vpicd_status(&s);
    if (s.ecx & ST_VIRT_MASK) return;
    c->hurried = c->owner;
    call2(vmm_adjust_prio, HURRY, c->owner);
    clr(&s);
    s.eax = HURRY_MS;
    s.edx = (vu32)c;
    s.esi = (vu32)vcd_hurry_tmo;
    vmm_set_global_time_out(&s);
    c->hurry_tmo = s.esi;
}

/** @brief VID_Hw_Int_Proc: the interrupt goes to the port's owner, which
 *         ends it (vcd_eoi_proc). Carry: not this port's (a shared IRQ). */
void __cdecl vcd_hw_proc(struct vregs *r)
{
    struct com *c = by_irq(r->eax);
    r->eflags &= ~VF_CF;
    if (!c) { r->eflags |= VF_CF; return; }
    if (proc(c, VPS_HW_INT)) {
        r->esi = (vu32)c;
        vxd_call_proc(proc(c, VPS_HW_INT), r);
        return;
    }
    if (line_mate(c) && !chip_asks(c)) { r->eflags |= VF_CF; return; }
    if (c->owner == OWNER_VXD) { r->eflags |= VF_CF; return; }     /* (its own procedure's) */
    if (c->owner) {
        call2(vpicd_set_req, c->irq_handle, c->owner);
        if (r->ebx != c->owner) hurry(c);
        return;
    }
    /* nobody's: the chip is told to be quiet */
    outb(c->io_base + R_IER, 0);
    call2(vpicd_phys_eoi, c->irq_handle, 0);
}

/** @brief VID_EOI_Proc: the VM's handler is done. The port, or another of
 *         the same IRQ, that asked meanwhile has its turn (the 8259 sees
 *         only the line's edges, and it may not have gone down). */
void __cdecl vcd_eoi_proc(struct vregs *r)
{
    struct com *c = by_irq(r->eax), *o;
    if (!c) return;
    if (proc(c, VPS_EOI)) {
        r->esi = (vu32)c;
        vxd_call_proc(proc(c, VPS_EOI), r);
        return;
    }
    call2(vpicd_clear_req, c->irq_handle, r->ebx);
    for (o = coms; o; o = o->next)
        if (o->irq == c->irq && o->irq_handle && o->owner && o->owner != OWNER_VXD && !proc(o, VPS_HW_INT)
            && !(o->flags & CF_WINDOWS) && chip_asks(o))
            call2(vpicd_set_req, o->irq_handle, o->owner);
    call2(vpicd_phys_eoi, c->irq_handle, 0);
    if (c->owner == r->ebx) c->last_used = now();
    if (boost) call2(vmm_adjust_time, boost, r->ebx);   /* more time for the VM to take the next */
}

/** @brief INT 14h in a VM: the BIOS's serial calls (DX the port) are use of
 *         the port. Carry: on to the BIOS. */
void __cdecl vcd_int14_proc(struct vregs *r)
{
    struct client_regs *cl = (struct client_regs *)r->ebp;
    struct com *c = port((cl->edx & 0xFFFF) + 1);
    if (c && c->owner == r->ebx) c->last_used = now();
    r->eflags |= VF_CF;
}

/** @brief VID_Virt_Int_Proc and VID_IRET_Proc: only for the device that
 *         virtualised the port. */
void __cdecl vcd_virt_proc(struct vregs *r)
{
    struct com *c = by_irq(r->eax);
    if (!c || !proc(c, VPS_VIRT)) return;
    r->esi = (vu32)c;
    vxd_call_proc(proc(c, VPS_VIRT), r);
}
void __cdecl vcd_iret_proc(struct vregs *r)
{
    struct com *c = by_irq(r->eax);
    if (!c) return;
    hurry_end(c);
    if (!proc(c, VPS_IRET)) return;
    r->esi = (vu32)c;
    vxd_call_proc(proc(c, VPS_IRET), r);
}

/* ---- the owner ---- */

/** @brief The port taken from its owner: the chip's state kept with the
 *         owner's VM, the chip quiet (its interrupts and OUT2 off; the
 *         line control, DTR and RTS stay, as Windows 3.1 leaves them). */
static void release(struct com *c)
{
    vu32 b = c->io_base, lcr;
    struct state *s;
    if (!c->owner) return;
    if (c->owner == OWNER_VXD) { c->owner = 0; return; }
    hurry_end(c);
    s = ST(c, c->owner);
    lcr = inb(b + R_LCR);
    outb(b + R_LCR, lcr | LCR_DLAB);
    s->div_lo = (vu8)inb(b);
    s->div_hi = (vu8)inb(b + 1);
    outb(b + R_LCR, lcr & ~LCR_DLAB);
    s->ier = (vu8)inb(b + R_IER);
    outb(b + R_IER, 0);
    outb(b + R_LCR, lcr);
    s->lcr = (vu8)lcr;
    s->mcr = (vu8)inb(b + R_MCR);
    outb(b + R_MCR, s->mcr & ~MCR_OUT2);
    if (c->irq_handle) call2(vpicd_clear_req, c->irq_handle, c->owner);
    trapping(c, c->owner, 1);
    c->owner = 0;
    c->flags &= ~CF_WINDOWS;
}

/** @brief The port given to VM vm: its state put in the chip.
 *  @param old the VM that had it (told to the virtualising device)
 *  @return 0 when its IRQ cannot be had (the port is vm's all the same:
 *          a program that only polls needs none) */
static int assign(struct com *c, vu32 vm, vu32 old)
{
    vu32 b = c->io_base;
    struct state *s = ST(c, vm);
    int irq = take_irq(c);
    outb(b + R_LCR, s->lcr | LCR_DLAB);
    outb(b, s->div_lo);
    outb(b + 1, s->div_hi);
    outb(b + R_LCR, s->lcr & ~LCR_DLAB);
    outb(b + R_IER, s->ier);
    outb(b + R_LCR, s->lcr);
    outb(b + R_MCR, s->mcr);
    c->owner = vm;
    c->last_used = now();
    s->refused = 0;
    owner_trapping(c);
    if (proc(c, VPS_CONTROL)) {
        struct vregs r;
        clr(&r);                                /* EAX 0: VCD_Control_Set_Owner */
        r.ebx = vm;
        r.edx = old;
        r.esi = (vu32)c;
        vxd_call_proc(proc(c, VPS_CONTROL), &r);
    }
    return irq;
}

/** @brief A message that names the port (SHELL_SYSMODAL_Message).
 *  @return the button: 6 for Yes */
static vu32 port_message(vu32 vm, const char *a, struct com *c, const char *b, vu32 flags)
{
    static char t[160];
    struct vregs s;
    vu32 n = 0, i;
    while (*a) t[n++] = *a++;
    for (i = 0; i < 8 && c->name[i] != ' '; i++) t[n++] = c->name[i];
    while (*b) t[n++] = *b++;
    t[n] = 0;
    clr(&s);
    s.ebx = vm;
    s.eax = flags;
    s.ecx = (vu32)t;
    shell_sysmodal(&s);
    return s.eax & 0xFF;
}

/**
 * @brief VM vm needs the port: may it have it?
 *
 * Yes when it is nobody's, or its owner has not used it for COMxAutoAssign
 * (0: at once). Else the user is asked, once: the VM that did not get the
 * port is refused from then on without a question, until it owns the port
 * again or the time is over. While the user is asked every VM is refused.
 * @return 1 when the port is vm's now
 */
static int contend(struct com *c, vu32 vm)
{
    struct vregs s;
    vu32 old = c->owner;
    if (old == vm) return 1;
    if (c->asking || (c->flags & CF_GLOBAL)) return 0;
    if (old == OWNER_VXD) {
        if (!(ST(c, vm)->refused & 2)) {
            ST(c, vm)->refused |= 2;
            port_message(vm, "This program cannot use ", c, ": a device driver of w16 has the port.", 0xC0000030);
        }
        return 0;
    }
    if (old && (c->auto_assign == 0xFFFFFFFFu || now() - c->last_used < c->auto_assign)) {
        if (ST(c, vm)->refused & 1) return 0;
        clr(&s);
        s.eax = old;
        s.ebx = vm;
        s.esi = (vu32)c->name;
        c->asking = 1;
        shell_contention(&s);                   /* (other VMs run meanwhile) */
        c->asking = 0;
        old = c->owner;                         /* (its VM may have ended) */
        if (old == vm) return 1;
        if (old && ((s.eflags & VF_CF) || s.ebx != vm)) {
            ST(c, vm)->refused |= 1;
            c->last_used = now();
            return 0;
        }
        if (old) ST(c, old)->refused |= 1;
    }
    if (old == sys_vm && c->lost && (c->flags & CF_WINDOWS)) *c->lost |= 1;
    release(c);
    if (vm == sys_vm && c->lost) {
        /* the serial driver's again (its function 6) */
        *c->lost &= ~1;
        c->flags |= CF_WINDOWS;
    }
    assign(c, vm, old);
    return 1;
}

/** @brief VID_Mask_Change_Proc: a VM opens the port's IRQ (ECX 0): it
 *         wants the port, unless it has another one on that IRQ. */
void __cdecl vcd_mask_proc(struct vregs *r)
{
    struct com *c = by_irq(r->eax), *o;
    if (!c) return;
    if (proc(c, VPS_MASK)) {
        r->esi = (vu32)c;
        vxd_call_proc(proc(c, VPS_MASK), r);
        return;
    }
    if (r->ecx || c->owner == r->ebx || (c->flags & (CF_GLOBAL | CF_WINDOWS))) return;
    for (o = coms; o; o = o->next)
        if (o->irq == c->irq && o->owner == r->ebx) return;
    contend(c, r->ebx);
}

/* ---- the registers ---- */
#define IO_OUTPUT 0x04
#define IO_WIDE   0x38                  /* a word, a dword or a string */

/** @brief One register accessed by the port's owner. */
static void owner_io(struct com *c, vu32 reg, struct vregs *r)
{
    vu32 out = r->ecx & IO_OUTPUT, p = proc(c, VPS_IO + reg * 2 + (out ? 1 : 0));
    if (p && !(c->flags & (CF_GLOBAL | CF_WINDOWS))) {
        r->esi = (vu32)c;
        vxd_call_proc(p, r);
        c->last_used = now();
        return;
    }
    if (out) outb(r->edx, r->eax & 0xFF);
    else r->eax = (r->eax & ~0xFFu) | inb(r->edx);
}

/**
 * @brief A trapped register: EBX the VM, ECX the kind of access, EDX the
 *        I/O port, AL the data.
 *
 * A VM without the port reads and writes its own bytes; what needs the
 * chip (data, OUT2 or the loop mode, line and modem status but for the
 * first look since the line control was written) needs the port first. A
 * VM that does not get it reads FFh, and its write goes nowhere.
 */
void __cdecl vcd_io_proc(struct vregs *r)
{
    vu32 vm = r->ebx, out = r->ecx & IO_OUTPUT, reg = r->edx & 7, al = r->eax & 0xFF, v = 0xFF;
    struct com *c;
    struct state *s;
    if (r->ecx & IO_WIDE) { vmm_simulate_io(r); return; }       /* back here byte by byte */
    for (c = coms; c && c->io_base != (r->edx & ~7u); c = c->next)
        ;
    if (!c) return;
    if (vm == c->owner) { owner_io(c, reg, r); return; }
    s = ST(c, vm);
    switch (reg) {
    case R_DATA:
        if (!(s->lcr & LCR_DLAB)) goto need;
        if (out) s->div_lo = (vu8)al; else v = s->div_lo;
        break;
    case R_IER:
        if (s->lcr & LCR_DLAB) { if (out) s->div_hi = (vu8)al; else v = s->div_hi; }
        else if (out) s->ier = (vu8)al; else v = s->ier;
        break;
    case R_IIR:                         /* no interrupt; a FIFO control goes nowhere */
        v = 1;
        break;
    case R_LCR:
        if (out) { s->lcr = (vu8)al; s->seen = 0; }
        else v = s->lcr;
        break;
    case R_MCR:
        if (out && (al & 0x18)) goto need;
        if (out) s->mcr = (vu8)al; else v = s->mcr;
        break;
    case R_LSR:
        if (out) break;
        if (s->seen & 1) goto need;
        s->seen |= 1;
        v = c->lsr;
        break;
    default:                            /* R_MSR */
        if (out) break;
        if (s->seen & 2) goto need;
        s->seen |= 2;
        v = c->msr;
        break;
    }
    if (!out) r->eax = (r->eax & ~0xFFu) | v;
    return;
need:
    if (contend(c, vm)) owner_io(c, reg, r);
    else if (!out) r->eax |= 0xFF;
}

/* ---- starting: which ports there are ---- */

/** @brief SYSTEM.INI [386Enh]'s COMn + key: a number, hexadecimal (hex 1),
 *         decimal (0) or with three decimals (3); def when it is not there. */
static vu32 com_setting(vu32 n, const char *key, vu32 def, int kind)
{
    static char name[24];
    struct vregs s;
    vu32 i = 0;
    name[i++] = 'C'; name[i++] = 'O'; name[i++] = 'M';
    if (n >= 10) name[i++] = (char)('0' + n / 10 % 10);
    name[i++] = (char)('0' + n % 10);
    while (*key) name[i++] = *key++;
    name[i] = 0;
    clr(&s);
    s.eax = def;
    s.ecx = 3;
    s.edi = (vu32)name;
    if (kind == 1) vmm_profile_hex(&s);
    else if (kind == 3) vmm_profile_fix(&s);
    else vmm_profile_dec(&s);
    return (s.eflags & (VF_CF | VF_ZF)) ? def : s.eax;
}

static int setting(const char *key, vu32 def, int boolean)
{
    struct vregs s;
    clr(&s);
    s.eax = def;
    s.edi = (vu32)key;
    if (boolean) vmm_profile_bool(&s); else vmm_profile_dec(&s);
    return (s.eflags & (VF_CF | VF_ZF)) ? def : s.eax;
}

/** @brief Port n's structure, with extra bytes behind it and in every VM's
 *         control block; NULL without memory. */
static struct com *build(vu32 n, vu32 extra, vu32 extra_vm)
{
    struct slot *sl = &slots[n - 1];
    struct com *c = (struct com *)vmm_heap_alloc(sizeof(struct com) + extra, 1);    /* HeapZeroInit */
    struct com **pp;
    int i = 3;
    if (!c) return NULL;
    c->cb_off = vmm_alloc_cb_area(sizeof(struct state) + extra_vm, 0);
    if (!c->cb_off) return NULL;
    c->number = (vu8)n;
    c->irq = sl->irq;
    c->io_base = sl->base;
    c->auto_assign = com_setting(n, "AutoAssign", 2000, 3);
    if ((int)c->auto_assign < 0) c->auto_assign = 0xFFFFFFFFu;
    c->name[0] = 'C'; c->name[1] = 'O'; c->name[2] = 'M';
    if (n >= 10) c->name[i++] = (char)('0' + n / 10 % 10);
    c->name[i++] = (char)('0' + n % 10);
    while (i < 8) c->name[i++] = ' ';
    for (pp = &coms; *pp; pp = &(*pp)->next)
        ;
    *pp = c;
    return c;
}

/** @brief Where the ports are: the BIOS's table, else COMxBase, else 3E8h
 *         for COM3; the IRQs from COMxIrq, else 4 and 3 in turn. */
static void find_ports(void)
{
    vu32 n;
    n_slots = setting("MaxCOMPort", 4, 0);
    if (n_slots > 99) n_slots = 99;             /* (two digits in the settings' names) */
    slots = n_slots ? (struct slot *)vmm_heap_alloc(n_slots * sizeof(struct slot), 1) : NULL;
    if (!slots) n_slots = 0;
    for (n = 1; n <= n_slots; n++) {
        vu32 base = n <= 4 ? *(vu16 *)(0x400 + 2 * (n - 1)) : 0, irq;
        if (!base) base = com_setting(n, "Base", n == 3 ? 0x3E8 : 0, 1);
        irq = com_setting(n, "Irq", n > 4 ? 0 : (n & 1) ? 4 : 3, 0);
        if (irq == 2) irq = 9;                  /* (the AT's IRQ 2 pin) */
        if (irq == 0 || irq > 15) base = 0;
        slots[n - 1].base = (vu16)(base & ~7u);
        slots[n - 1].irq = (vu8)irq;
    }
}

/** @brief Is there a UART? The interrupt cause's bits 4 and 5 are always
 *         0; with COMVerifyBase the scratch register keeps a value. */
static int uart_there(vu32 base)
{
    vu32 v;
    if (inb(base + R_IIR) & 0x30) return 0;
    if (!setting("COMVerifyBase", 0, 1)) return 1;
    v = inb(base + 7);
    outb(base + 7, 0x2A);
    if (inb(base + 7) != 0x2A) return 0;
    outb(base + 7, v);
    return 1;
}

/** @brief A VM's view of every port as DOS left the chips. */
static void vm_defaults(vu32 vm)
{
    struct com *c;
    for (c = coms; c; c = c->next) {
        struct state *s = ST(c, vm);
        s->div_lo = c->div_lo;
        s->div_hi = c->div_hi;
        s->ier = c->ier;
        s->lcr = c->lcr;
        s->mcr = c->mcr;
        s->seen = s->refused = 0;
    }
}

/** @brief Device_Init: the ports without a UART dropped, the others' state
 *         noted, their registers trapped. */
static void start_ports(void)
{
    struct com *c, **pp;
    struct vregs s;
    vu32 n, i;
    for (n = 1; n <= n_slots; n++)
        if (slots[n - 1].base && !port(n)) build(n, 0, 0);
    for (pp = &coms; (c = *pp) != NULL; ) {
        vu32 b = c->io_base;
        if (!uart_there(b)) { *pp = c->next; continue; }
        c->lcr = (vu8)inb(b + R_LCR);
        outb(b + R_LCR, c->lcr | LCR_DLAB);
        c->div_lo = (vu8)inb(b);
        c->div_hi = (vu8)inb(b + 1);
        outb(b + R_LCR, c->lcr & ~LCR_DLAB);
        c->ier = (vu8)inb(b + R_IER);
        outb(b + R_LCR, c->lcr);
        c->mcr = (vu8)inb(b + R_MCR);
        c->lsr = (vu8)(inb(b + R_LSR) | 0x60);
        c->msr = (vu8)inb(b + R_MSR);
        for (i = 0; i <= R_MSR; i++) {
            clr(&s);
            s.edx = b + i;
            s.esi = (vu32)vcd_io;
            vmm_install_io(&s);
        }
        if (c->flags & CF_GLOBAL)
            for (i = 0; i <= R_MSR; i++) { clr(&s); s.edx = b + i; vmm_disable_global(&s); }
        pp = &c->next;
    }
    vm_defaults(sys_vm);
    clr(&s);
    s.eax = 0x14;
    s.esi = (vu32)vcd_int14;
    vmm_hook_v86_int(&s);
}

/* ---- the services ---- */
static void wfw_service(struct vregs *r);

/** @brief The port declared global (another device shares it out: no
 *         contention, nothing trapped, its IRQ left to that device), or
 *         ordinary again. */
static void set_global(struct com *c, int on)
{
    struct vregs s;
    vu32 i;
    if (on) c->flags |= CF_GLOBAL; else c->flags &= ~CF_GLOBAL;
    if (on && c->irq_handle) {
        call2(vpicd_default, c->irq_handle, 0);
        c->irq_handle = 0;
    }
    if (init_done)
        for (i = 0; i <= R_MSR; i++) {
            clr(&s);
            s.edx = c->io_base + i;
            if (on) vmm_disable_global(&s); else vmm_enable_global(&s);
        }
    if (!on && c->owner) {
        take_irq(c);
        owner_trapping(c);
    }
}

void __cdecl vcd_service(struct vregs *r)
{
    struct com *c;
    vu32 n = r->eax;

    if (r->arg > 3 && wfw) { wfw_service(r); return; }
    r->eflags &= ~VF_CF;
    switch (r->arg) {
    case 0:                                 /* VCD_Get_Version (WfW 3.11's: 4.0) */
        r->eax = wfw ? 0x0400 : 0x030A;
        return;
    case 1:                                 /* VCD_Set_Port_Global: EAX the port, EDX 0 global */
        if ((c = port(n)) == NULL) break;
        set_global(c, r->edx == 0);
        return;
    case 2:                                 /* VCD_Get_Focus: EAX the port -> EBX its owner */
        c = port(n);
        if (n <= n_slots) r->ebx = c ? c->owner : 0;
        if (!c) break;
        return;
    case 3:                                 /* VCD_Virtualize_Port */
        /* EAX the port, EBX bit 0 its IRQ can be shared, ECX and EDX more
         * bytes for the port's and the VMs' structures, ESI the list. Only
         * before Device_Init. EAX 0 with the carry whatever is wrong, a
         * port virtualised already too (the DDK has 1 for that; Windows
         * 3.1 gave 0); a list without a hardware interrupt procedure is
         * refused as well (observed) */
        r->eax = 0;
        if (init_done || !n || n > n_slots || !slots[n - 1].base || port(n)
            || !r->esi || !((vu32 *)r->esi)[VPS_HW_INT] || (c = build(n, r->ecx, r->edx)) == NULL) break;
        c->list = r->esi;
        if (!(r->ebx & 1)) c->flags |= CF_NOSHARE;
        r->eax = (vu32)c;
        return;
    }
    r->eflags |= VF_CF;
}

/* ---- Windows for Workgroups 3.11's services 4 to 8, for its VCOMM.386.
 * Observed (tests/scripts/vcd under its WIN386: comm, commbox, winheld):
 * 6 (EAX the port, EBX the VM; ECX bit 0 although a DOS box has it; ESI a
 * structure of the caller's and EDI the "port lost" byte's offset in it)
 * gives the port's structure, or carry, with the zero flag when a DOS box
 * has it; 7 (EAX the structure, EBX the VM) gives the port back; 8 (ESI
 * the structure, EBX the VM) contends for it again, EAX 1 when it is
 * had. 4 and 5 (from the specification) are for a virtual device that
 * uses a port itself ---- */
static struct com *known(vu32 p)
{
    struct com *c;
    for (c = coms; c && (vu32)c != p; c = c->next)
        ;
    return c;
}

/** @brief The service's number is in arg; every register but EAX is kept. */
static void wfw_service(struct vregs *r)
{
    struct com *c = r->arg == 4 || r->arg == 6 ? port(r->eax) : known(r->arg == 8 ? r->esi : r->eax);
    vu32 old, vm = r->ebx;
    int idle;
    r->eflags &= ~(VF_CF | VF_ZF);
    if (!c) { if (r->arg == 8) r->eax = 0; r->eflags |= VF_CF; return; }
    old = c->owner;
    idle = !old || (c->auto_assign != OWNER_VXD && now() - c->last_used >= c->auto_assign);
    switch (r->arg) {
    case 4:                                 /* EAX the port, for a virtual device */
        if (old == OWNER_VXD || (c->flags & CF_GLOBAL)) break;
        if (!idle && port_message(old, "A device driver of w16 needs ", c,
                                  ", which this program is using.  Do you want the driver to take the port?", 0xC0000014) != 6) break;
        if (old && c->lost && (c->flags & CF_WINDOWS)) *c->lost |= 1;
        release(c);
        c->owner = OWNER_VXD;
        r->eax = (vu32)c;
        return;
    case 5:
        if (old == OWNER_VXD) release(c);
        return;
    case 6:
        if (old == OWNER_VXD || (c->flags & CF_GLOBAL) || !take_irq(c)) break;
        if (old && old != vm && !(r->ecx & 1) && !idle) { r->eflags |= VF_ZF; break; }
        c->lost = r->esi ? (vu8 *)ANY_VM(vm, r->esi + r->edi) : NULL;
        if (c->lost) *c->lost &= ~1;
        if (old != vm) {
            if (old) ST(c, old)->refused |= 1;
            release(c);
            c->flags |= CF_WINDOWS;
            assign(c, vm, old);
        } else {
            c->flags |= CF_WINDOWS;
            owner_trapping(c);
        }
        r->eax = (vu32)c;
        return;
    case 7:
        c->lost = NULL;
        if (old == vm) release(c);
        return;
    case 8:
        r->eax = contend(c, vm);
        return;
    }
    r->eflags |= VF_CF;
}

/* ---- the PM API: Windows' serial driver ---- */
static const char msg_conflict[] =
    "This COM port cannot be used: another device has its hardware interrupt.  "
    "Change the port's or the other device's interrupt to use the port with w16 applications.";
static const char msg_drv30[] =
    "The communications driver is a Windows 3.0 driver.  "
    "It needs the line \"COMMDRV30=TRUE\" in the [386Enh] section of SYSTEM.INI.";

/** @brief The procedure the serial driver calls from its ring-0 interrupt
 *         handler, ESI the port: it uses the port now. */
void __cdecl vcd_used_proc(struct vregs *r)
{
    struct com *c = (struct com *)r->esi;
    if (c && c->owner == sys_vm) c->last_used = now();
}

/** @brief Function 4: the port for the serial driver. AL bit 0: although a
 *         DOS box has it; bit 1: a driver of Windows 3.1 (one without it is
 *         refused unless COMMDRV30 is set).
 *  @return 0 when it cannot have it (the zero flag: a DOS box has it) */
static int driver_takes(struct com *c, vu32 al, struct client_regs *cl)
{
    struct vregs s;
    vu32 old = c->owner;
    if (old && old != sys_vm && !(al & 1)
        && (c->auto_assign == 0xFFFFFFFFu || now() - c->last_used < c->auto_assign)) {
        cl->eflags |= VF_ZF;                    /* (the driver asks the user, then takes it) */
        return 0;
    }
    if (!take_irq(c)) {
        clr(&s);
        s.ebx = sys_vm;
        s.eax = 0xC0000030;                     /* MB_ICONEXCLAMATION, as Windows 3.1's */
        s.ecx = (vu32)msg_conflict;
        shell_sysmodal(&s);
        return 0;
    }
    if (!(al & 2) && !commdrv30) {
        clr(&s);
        s.ebx = sys_vm;
        s.eax = 0x80000010;                     /* MB_ICONHAND */
        s.ecx = (vu32)msg_drv30;
        shell_message(&s);
        return 0;
    }
    clr(&s);                                    /* DS:SI the driver's structure, DI the byte in it */
    s.eax = 0x3C04;
    s.ebp = (vu32)cl;
    vmm_map_flat(&s);
    c->lost = s.eax == 0xFFFFFFFFu || !(al & 2) ? NULL
            : (vu8 *)ANY_VM(sys_vm, s.eax + (cl->edi & 0xFFFF));
    if (c->lost) *c->lost &= ~1;
    if (old != sys_vm) {
        if (old) ST(c, old)->refused |= 1;       /* (it lost the port: not asked about it again) */
        release(c);
        c->flags |= CF_WINDOWS;
        assign(c, sys_vm, old);
    } else {
        c->flags |= CF_WINDOWS;
        owner_trapping(c);
    }
    cl->eax = (cl->eax & 0xFFFF0000u) | c->io_base;
    cl->ebx = (vu32)c;
    cl->ecx = get_cs();
    cl->edx = (cl->edx & 0xFFFF0000u) | c->irq;
    cl->edi = (vu32)vcd_used;
    return 1;
}

/** @brief The API: DX the function, CX the port (0 for COM1); only the
 *         System VM's programs may call it. */
void __cdecl vcd_api_proc(struct vregs *r)
{
    struct client_regs *cl = (struct client_regs *)r->ebp;
    struct com *c = port((cl->ecx & 0xFFFF) + 1);
    vu32 fn = cl->edx & 0xFFFF, v;

#define AX(v) (cl->eax = (cl->eax & 0xFFFF0000u) | ((v) & 0xFFFF))
    cl->eflags &= ~(VF_CF | VF_ZF);
    if (r->ebx != sys_vm || fn > 6) { AX(0xFFFF); cl->eflags |= VF_CF; return; }
    switch (fn) {
    case 0:                                 /* the version */
        AX(wfw ? 0x0400 : 0x030A);
        return;
    case 1:                                 /* the ports there are, a bit each */
        for (v = 0, c = coms; c; c = c->next)
            if (c->number <= 16) v |= 1u << (c->number - 1);
        AX(v);
        return;
    case 2:                                 /* COMxAutoAssign: BX:AX ms */
        if (!c) { AX(0); break; }
        AX(c->auto_assign);
        cl->ebx = (cl->ebx & 0xFFFF0000u) | (c->auto_assign >> 16);
        return;
    case 3:                                 /* set it */
        if (!c) break;
        c->auto_assign = (cl->eax & 0xFFFF) | (cl->ebx << 16);
        return;
    case 4:
        if (!c || !driver_takes(c, cl->eax & 0xFF, cl)) break;
        return;
    case 5:                                 /* the driver gives the port back */
        if (!c) break;
        if (c->lost) *c->lost |= 1;
        c->lost = NULL;
        if (c->owner == sys_vm) release(c);
        return;
    case 6:                                 /* the port wanted as by an access: AX FFh had, 0 not */
        if (!c) { AX(0); break; }
        AX(contend(c, sys_vm) ? 0xFF : 0);
        return;
    }
    cl->eflags |= VF_CF;
}

/* ---- the control procedure ---- */

/** @brief Has the port at I/O address base an owner? (The VMM's trace goes
 *         to COM1: not while somebody uses it.) */
static int in_use(vu32 base)
{
    struct com *c;
    for (c = coms; c; c = c->next)
        if (c->io_base == base && (c->owner || (c->flags & CF_GLOBAL))) return 1;
    return 0;
}
struct vcd_link vcd_link = { VCD_LINK_MAGIC, in_use };

void __cdecl vcd_control(struct vregs *r)
{
    struct com *c;
    struct vregs s;
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        clr(&s);
        vmm_get_sys_vm(&s);
        sys_vm = s.ebx;
        clr(&s);
        vmm_get_version(&s);
        wfw = (s.eax & 0xFFFF) > 0x030A;
        commdrv30 = setting("COMMDRV30", 0, 1) != 0;
        /* COMBoostTime in milliseconds, the setting Windows 3.1 documents;
         * its own VCD looks for COMBoostTimeBase instead, in seconds with
         * three decimals, and leaves COMBoostTime alone (observed: boost1,
         * boost2). Here both work */
        clr(&s);
        s.eax = 2;
        s.ecx = 3;
        s.edi = (vu32)"COMBoostTimeBase";
        vmm_profile_fix(&s);
        boost = setting("COMBoostTime", (s.eflags & (VF_CF | VF_ZF)) ? 2 : s.eax, 0);
        find_ports();
        break;
    case DEVICE_INIT:
        init_done = 1;
        start_ports();
        break;
    case CREATE_VM:
        vm_defaults(r->ebx);
        break;
    case DESTROY_VM:
        for (c = coms; c; c = c->next)
            if (c->owner == r->ebx) release(c);
        break;
    case SET_DEVICE_FOCUS:
        /* ESI a port number: a global port's VM changes (the DDK) */
        if (r->edx == 0x0E && (c = port(r->esi)) != NULL && (c->flags & CF_GLOBAL))
            c->owner = r->ebx;
        break;
    }
}
