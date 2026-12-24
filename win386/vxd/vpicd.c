/* vpicd.c - w16's VPICD, the virtual programmable interrupt controller
 * device (device 0003h), a module of its own in WIN386.EXE's W3 table
 * (ARCHITECTURE.md 12.8).
 *
 * The 8259s. VPICD owns them: it moves their vectors to 50h/58h at
 * Sys_Critical_Init and back at Sys_Critical_Exit, and every hardware
 * interrupt the VMM takes comes here (the private link in w16vxd.h). As
 * the DDK says of Windows 3.1's ("VPICD does not prioritize hardware
 * interrupts"), a hardware interrupt is ended on the 8259 at once and its
 * IRQ physically masked while it is "physically in service", until
 * VPICD_Phys_EOI. An IRQ a device has virtualised (VPICD_Virtualize_IRQ)
 * then goes to its VID_Hw_Int_Proc; one nobody has gets VPICD's default
 * handling: a request into the System VM, and VPICD_Phys_EOI when the VM
 * ends it.
 *
 * The virtual PICs. Every VM has a PIC of its own (in its control
 * block: _Allocate_Device_CB_Area): an IMR, an IRR (the requests devices
 * set with VPICD_Set_Int_Request for that VM, level-triggered: a request
 * stays until VPICD_Clear_Int_Request) and an ISR, programmed and read through ports
 * 20h, 21h, A0h and A1h, which the VMM traps (Install_Mult_IO_Handlers)
 * and hands here: ICW1-ICW4 (the VM's vector bases), OCW1 (the mask:
 * VID_Mask_Change_Proc for a change), OCW2 (EOI, non-specific or
 * specific: the ISR bit cleared and VID_EOI_Proc called), OCW3 (which of
 * IRR and ISR a read gives). A request is simulated into the VM, the
 * highest priority first (0, 1, 8-15 on the cascade, 3-7), when the VM
 * has interrupts on, the IRQ is not masked and nothing of equal or higher
 * priority is in service; VID_Virt_Int_Proc comes first; the VM's
 * handler's IRET calls VID_IRET_Proc, or the descriptor's time-out does
 * (carry set) if the IRET has not come by then (a VMM global time-out).
 * Physical masking follows the VM's mask (auto-masking, the default)
 * unless the IRQ's device used VPICD_Physically_Mask/Unmask.
 *
 * Sharing. Devices that all say VPICD_Opt_Can_Share may virtualise one IRQ
 * together (at most 32, the DDK): a hardware interrupt goes to the newest
 * first and on to the next while the carry comes back; each has requests
 * of its own, the VM sees their union, and its EOI goes to those whose
 * request it was.
 *
 * Bimodal interrupt handlers (the PM API's functions 1 and 2, the DDK's
 * VPICD_Install_Handler and VPICD_Remove_Handler): a protected-mode
 * program's interrupt handler that VPICD calls in ring 0, whichever VM
 * runs (Windows' serial driver: COMM.DRV). Below, "bimodal".
 *
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (.tools/
 * docs/vdag31: the VPICD services, VPICD_IRQ_Descriptor, the VID_*
 * procedures, Set_Global_Time_Out); the 8259A data sheet (ICWs, OCWs,
 * priorities, the cascade). Observed under Windows 3.1:
 *   VXP (tests/vxpprobe.sh): Get_Version AX=030Ah EBX=1 ECX=0Fh;
 *   Get_IRQ_Complete_Status carry set for an IRQ a device has (IRQ 0, 1),
 *   clear for one nobody has (5: ECX=4, physically masked; 12 before the
 *   mouse device took it: ECX=0); Convert_IRQ_To_Int 1 -> 9, 12 -> 74h, 16
 *   carry set; Convert_Int_To_IRQ 74h and 21h carry set.
 *   VXI and VX7 (tests/vxobs.sh io: a probe device virtualising IRQ 10,
 *   every VID procedure its own): Get_Complete_Status after
 *   Set_Int_Request A0h (Virt_Dev_Req 80h, Virt_Req 20h), in
 *   VID_Virt_Int_Proc A2h (In_Service 2), in VID_EOI_Proc A1h (In_Service
 *   gone, IRET_Pending 1), after Clear_Int_Request and Phys_EOI 1, after
 *   the IRET 0; masking the IRQ calls VID_Mask_Change_Proc with ECX 1
 *   (unmasking: 0) and status 14h (Virt_Mask 10h, Phys_Mask 4: auto-
 *   masked); the order is Virt_Int_Proc, EOI_Proc, IRET_Proc (carry
 *   clear); with the handler waiting a second, VID_IRET_Proc comes with
 *   carry set before the EOI (status A2h), and not again at the IRET.
 *   The VM's handler reads the slave's IRR 0 (in service is not
 *   requested), its ISR 04h, the master's ISR 04h (the cascade), and the
 *   ISR 0 after its EOI.
 * UNVERIFIED: Phys_In_Serv's value (8 here) and Phys_Req's (40h: VXP's
 * IRQ 0 status suggests it); IRET_Pending for a device with no
 * VID_IRET_Proc (not tracked here); the masks the 8259s get at exit (here:
 * the System VM's).
 */
#include "w16vxd.h"

#define NULL ((void *)0)
#define NIRQ 16

/* the VxD runtime and the dynamic links (vpicdddb.asm, vxdrt.asm) */
void __cdecl vxd_call_proc(vu32 proc, struct vregs *r);
void __cdecl vmm_install_mult_io(struct vregs *r);
void __cdecl vmm_simulate_io(struct vregs *r);
void __cdecl vmm_set_global_time_out(struct vregs *r);
void __cdecl vmm_cancel_time_out(struct vregs *r);
vu32 __cdecl vmm_alloc_cb_area(vu32 size, vu32 flags);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_schedule_vm_event(struct vregs *r);
vu32 __cdecl vmm_heap_alloc(vu32 size, vu32 flags);
vu32 __cdecl vmm_heap_free(vu32 p, vu32 flags);
vu32 __cdecl vmm_selector_map_flat(vu32 vm, vu32 sel, vu32 flags);
static vu32 next_vm(vu32 vm);
extern vu8 vpicd_io_table[];
extern char vpicd_tmo[];                /* ENTRY: the IRET time-out */
#pragma aux vpicd_tmo "*"

static void outb(vu32 port, vu32 v);
static vu32 inb(vu32 port);
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];

/* an IRQ a device virtualised; its handle is the address of this */
struct virq {
    vu32 magic;
    struct vid d;
    vu32 irq;
    int phys_mode;          /* 0 auto-masking, 1 physically masked, 2 unmasked */
    struct virq *next;      /* another device's, the IRQ shared */
    vu32 slot;              /* its bit in the VMs' requests for the IRQ (0-31) */
};
#define VIRQ_MAGIC 0x51524956u      /* "VIRQ" */
static struct virq virqs[NIRQ];
static struct virq *owner[NIRQ];        /* the newest device's first */
#define OPT_SHARE 2                     /* VID_Options: VPICD_Opt_Can_Share */
/* VPICD_Call_When_Hw_Int: the newest callback first; each chains to the
 * one the service handed it in ESI (the DDK: JMP [Next_Callback], EBX
 * kept), the oldest to vpicd_hw_end. Windows 3.1 (VXP.386, tests/vxd/
 * vxp.asm): both of two callbacks called, the second's next the first */
extern char vpicd_hw_end[];
static vu32 hw_head;
static vu32 def_owner[16];              /* VPICD_Force_Default_Owner (0: the System VM) */
/* An IRQ nobody has virtualised that was masked when Windows started is
 * the first VM's to unmask it, until that VM ends: its interrupts go
 * there, and the 8259 follows that VM's mask. Windows 3.1: a DOS program
 * in a box that hooks and unmasks the Sound Blaster's IRQ 5 gets the
 * card's interrupts (tests/vdmadprobe.sh, SBD.COM) */
static vu32 local_owner[16];
static vu32 sys_vm;

/* the hardware side */
static vu32 phys_isr;                   /* physically in service: masked until Phys_EOI */
static vu32 dos_masks;                  /* the 8259s' masks before Windows */
static int vm_ready;                    /* Sys_VM_Init done: the VM's PIC set up */
static vu8 imr_master, imr_slave;       /* cached last-written 0x21 / 0xA1 IMR bytes */
static int imr_valid;

/* a VM's virtual PIC (in its control block) */
#define NIRET 32
struct vpic {
    vu32 imr, isr;                      /* bit per IRQ, the slave's in 8-15 */
    vu32 req;                           /* the devices' requests for this VM */
    vu32 reqs[NIRQ];                    /* whose: a bit for each device sharing the IRQ */
    vu32 def_req;                       /* VPICD's own (nobody's IRQs; the System VM's) */
    vu32 base[2];                       /* ICW2: the vector bases */
    int icw_step[2], icw4[2], single[2], aeoi[2];
    int read_isr[2];                    /* OCW3: reads give the ISR */
    /* IRETs being waited for (a device's VID_IRET_Proc), innermost last */
    struct { vu32 irq, tmo; int timed_out; } irets[NIRET];
    int n_irets;
};
static vu32 cb_off;                     /* our area in the control blocks */
#define VP(vm) ((struct vpic *)((vm) + cb_off))
#define CUR() (vpicd_link.cur_vm())

static void hw_int(vu32 irq);
static void resume(void);
static void virt_eoi(vu32 vm, vu32 irq);
static vu32 next_vm(vu32 vm);
static void iret_done(void);
struct vpicd_link vpicd_link = { VPICD_LINK_MAGIC, hw_int, resume, iret_done };

static void vregs_clear(struct vregs *r)
{
    vu32 *p = (vu32 *)r, i;
    for (i = 0; i < sizeof(*r) / 4; i++) p[i] = 0;
}

/* ---- the 8259s ---- */
static void pic_program(vu32 b1, vu32 b2)
{
    vu32 m1 = inb(0x21), m2 = inb(0xA1);
    outb(0x20, 0x11); outb(0xA0, 0x11);     /* ICW1: edge, cascade, ICW4 */
    outb(0x21, b1);   outb(0xA1, b2);       /* ICW2: vector bases */
    outb(0x21, 4);    outb(0xA1, 2);        /* ICW3: slave on IRQ 2 */
    outb(0x21, 1);    outb(0xA1, 1);        /* ICW4: 8086 mode */
    outb(0x21, m1);   outb(0xA1, m2);
    imr_master = (vu8)m1;
    imr_slave = (vu8)m2;
    imr_valid = 1;
}

/* a specific EOI for irq (and the cascade for the slave's) */
static void phys_eoi(vu32 irq)
{
    if (irq >= 8) {
        outb(0xA0, 0x60 | (irq - 8));
        outb(0x20, 0x62);
    } else
        outb(0x20, 0x60 | irq);
}

static int phys_masked(vu32 irq)
{
    return irq < 8 ? (inb(0x21) >> irq) & 1 : (inb(0xA1) >> (irq - 8)) & 1;
}

static int phys_request(vu32 irq)
{
    vu32 port = irq < 8 ? 0x20 : 0xA0, v;
    outb(port, 0x0A);                       /* OCW3: read the IRR */
    v = inb(port);
    return (v >> (irq & 7)) & 1;
}

/* the 8259s' masks from the state: an IRQ is masked while physically in
 * service, when its device masked it, or (auto-masking) when every VM has
 * (the DDK, VPICD_Set_Auto_Masking; for an IRQ nobody has virtualised the
 * System VM's mask counts); the cascade (IRQ 2) is left open */
static vu32 imr_all = 0xFFFF;           /* the IRQs every VM masks */

/** @brief imr_all from the VMs' masks, but VM gone's (a VM being destroyed). */
static void imr_changed(vu32 gone)
{
    vu32 vm = sys_vm, m = 0xFFFF;
    do {
        if (vm != gone) m &= VP(vm)->imr;
        vm = next_vm(vm);
    } while (vm && vm != sys_vm);
    imr_all = m;
}

/** @brief How the devices that share an IRQ want it: 2 one of them
 *         unmasked it, 1 one masked it, 0 none said. */
static int phys_mode(struct virq *v)
{
    int m = 0;
    for (; v; v = v->next) {
        if (v->phys_mode == 2) return 2;
        if (v->phys_mode) m = 1;
    }
    return m;
}

static void phys_update(void)
{
    vu32 m = 0, irq;
    struct vpic *vp = VP(sys_vm);
    for (irq = 0; irq < NIRQ; irq++) {
        struct virq *v = owner[irq];
        int on, mode;
        if (irq == 2) continue;
        mode = phys_mode(v);
        if (phys_isr & (1u << irq)) on = 1;
        else if (mode) on = mode == 1;
        else if (v && vm_ready) on = (imr_all >> irq) & 1;
        else if (!v && local_owner[irq]) on = (VP(local_owner[irq])->imr >> irq) & 1;
        else on = ((vm_ready ? vp->imr : dos_masks) >> irq) & 1;
        if (on) m |= 1u << irq;
    }
    {
        vu8 m1 = (vu8)(m & 0xFF), m2 = (vu8)((m >> 8) & 0xFF);
        if (!imr_valid || m1 != imr_master) { outb(0x21, m1); imr_master = m1; }
        if (!imr_valid || m2 != imr_slave)  { outb(0xA1, m2); imr_slave = m2; }
        imr_valid = 1;
    }
}

/* the VM's vector for an IRQ (its ICW2 bases; DPMI 0400h reports 08h/70h) */
static vu32 irq_vector(struct vpic *vp, vu32 irq)
{
    return irq < 8 ? vp->base[0] + irq : vp->base[1] + irq - 8;
}

static int requested(struct vpic *vp, vu32 irq)
{
    return owner[irq] ? (vp->req >> irq) & 1 : (vp->def_req >> irq) & 1;
}

/* ---- status bits (Get_Status / Get_Complete_Status; observed: VXI) ---- */
#define ST_IRET_PENDING 0x01
#define ST_IN_SERVICE   0x02
#define ST_PHYS_MASK    0x04
#define ST_PHYS_IN_SERV 0x08            /* UNVERIFIED value */
#define ST_VIRT_MASK    0x10
#define ST_VIRT_REQ     0x20
#define ST_PHYS_REQ     0x40            /* UNVERIFIED value */
#define ST_VIRT_DEV_REQ 0x80

static int iret_pending(struct vpic *vp, vu32 irq)
{
    int i;
    for (i = 0; i < vp->n_irets; i++)
        if (vp->irets[i].irq == irq && !vp->irets[i].timed_out) return 1;
    return 0;
}

static vu32 irq_status(struct vpic *vp, vu32 irq, struct virq *caller)
{
    vu32 s = 0;
    if (iret_pending(vp, irq)) s |= ST_IRET_PENDING;
    if (vp->isr & (1u << irq)) s |= ST_IN_SERVICE;
    if (phys_masked(irq)) s |= ST_PHYS_MASK;
    if (phys_isr & (1u << irq)) s |= ST_PHYS_IN_SERV;
    if (vp->imr & (1u << irq)) s |= ST_VIRT_MASK;
    if (requested(vp, irq)) s |= ST_VIRT_REQ;
    if (phys_request(irq)) s |= ST_PHYS_REQ;
    if (caller && ((vp->reqs[irq] >> caller->slot) & 1)) s |= ST_VIRT_DEV_REQ;
    return s;
}

static struct virq *handle(vu32 h)
{
    struct virq *v = (struct virq *)h;
    vu32 i;
    if (v >= virqs && v < virqs + NIRQ) return v->magic == VIRQ_MAGIC ? v : NULL;
    for (i = 0; i < NIRQ; i++)              /* (a sharer's: from the heap) */
        for (v = owner[i]; v; v = v->next)
            if ((vu32)v == h) return v;
    return NULL;
}

/** @brief VM vm's request of device v for its IRQ set or cleared. */
static void request(struct virq *v, vu32 vm, int on)
{
    struct vpic *vp = VP(vm);
    if (on) vp->reqs[v->irq] |= 1u << v->slot;
    else vp->reqs[v->irq] &= ~(1u << v->slot);
    if (vp->reqs[v->irq]) vp->req |= 1u << v->irq;
    else vp->req &= ~(1u << v->irq);
}

/** @brief An IRQ taken for a device (VPICD_Virtualize_IRQ): NULL when
 *         another has it and one of them does not share. */
static struct virq *take(struct vid *d)
{
    vu32 irq = d->irq, used = 0;
    struct virq *v;
    if (irq >= NIRQ || irq == 2 || !d->hw_int_proc) return NULL;
    for (v = owner[irq]; v; v = v->next) {
        if (!(d->options & v->d.options & OPT_SHARE)) return NULL;
        used |= 1u << v->slot;
    }
    if (used == 0xFFFFFFFFu) return NULL;
    v = &virqs[irq];
    if (v->magic == VIRQ_MAGIC && (v = (struct virq *)vmm_heap_alloc(sizeof(*v), 1)) == NULL) return NULL;
    v->magic = VIRQ_MAGIC;
    v->d = *d;
    v->irq = irq;
    v->phys_mode = 0;
    for (v->slot = 0; (used >> v->slot) & 1; v->slot++) ;
    if (!owner[irq]) {
        /* a request of VPICD's own becomes the device's */
        struct vpic *vp = VP(sys_vm);
        if ((vp->def_req >> irq) & 1) request(v, sys_vm, 1);
        vp->def_req &= ~(1u << irq);
        /* (the device never saw this one come: it will not end it
         * with VPICD_Phys_EOI, and the IRQ stayed masked) */
        phys_isr &= ~(1u << irq);
    }
    v->next = owner[irq];
    owner[irq] = v;
    phys_update();
    return v;
}

/** @brief The device's part in its IRQ ended (VPICD_Force_Default_
 *         Behavior): the last one's requests become VPICD's own. */
static void give_back(struct virq *v)
{
    vu32 vm = sys_vm, irq = v->irq;
    struct virq **pp;
    int last = owner[irq] == v && !v->next;
    do {
        if (last && ((VP(vm)->reqs[irq] >> v->slot) & 1)) VP(vm)->def_req |= 1u << irq;
        request(v, vm, 0);
        vm = next_vm(vm);
    } while (vm && vm != sys_vm);
    for (pp = &owner[irq]; *pp && *pp != v; pp = &(*pp)->next)
        ;
    if (*pp) *pp = v->next;
    /* (what the device said of the physical mask stays with an IRQ that
     * others share: Windows 3.1, bis.txt: open after the handler that
     * unmasked it was gone) */
    if (owner[irq] && v->phys_mode && !owner[irq]->phys_mode) owner[irq]->phys_mode = v->phys_mode;
    v->magic = 0;
    if (v < virqs || v >= virqs + NIRQ) vmm_heap_free((vu32)v, 0);
    phys_update();
}

/** @brief A device's procedure called: EAX its handle, EBX the VM.
 *  @return the flags it came back with */
static vu32 call_vid(vu32 proc, struct virq *v, vu32 vm, vu32 ecx, vu32 flags)
{
    struct vregs r;
    if (!proc) return 0;
    vregs_clear(&r);
    r.eax = (vu32)v;
    r.ebx = vm;
    r.ecx = ecx;
    r.eflags = flags;
    vxd_call_proc(proc, &r);
    return r.eflags;
}

/** @brief Has any device that shares the IRQ a VID_IRET_Proc? */
static struct virq *iret_wanted(struct virq *v)
{
    while (v && !v->d.iret_proc) v = v->next;
    return v;
}

/** @brief The IRQ's VID_IRET_Procs called (flags: carry for a time-out). */
static void call_irets(vu32 irq, vu32 vm, vu32 flags)
{
    struct virq *v, *n;
    for (v = owner[irq]; v; v = n) {
        n = v->next;
        call_vid(v->d.iret_proc, v, vm, 0, flags);
    }
}

/* ---- simulating interrupts into the VM ---- */

/* priority order: IRQ 0, 1, the cascade (8-15), 3-7 */
static const vu8 prio[15] = { 0, 1, 8, 9, 10, 11, 12, 13, 14, 15, 3, 4, 5, 6, 7 };

/* the IRQ to simulate next, or -1 */
static int next_irq(struct vpic *vp)
{
    vu32 i, irq;
    for (i = 0; i < 15; i++) {
        irq = prio[i];
        if (irq == 8 && (vp->isr & 4)) return -1;   /* the cascade in service */
        if (vp->isr & (1u << irq)) return -1;       /* equal or higher in service */
        if (irq >= 8 && (vp->imr & 4)) continue;    /* the cascade masked */
        if (requested(vp, irq) && !(vp->imr & (1u << irq))) return (int)irq;
    }
    return -1;
}

/* simulate what can be into the current VM; called with the VM where it
 * was interrupted */
static void deliver_pending(void)
{
    int irq;
    vu32 vm = CUR();
    struct vpic *vp = VP(vm);
    /* nothing requested and unmasked: at once (every trap ends here; the
     * priority walk was a third of a trapped IN's time, 12.14) */
    if (!((vp->req | vp->def_req) & ~vp->imr & 0xFFFF)) return;
    while ((irq = next_irq(vp)) >= 0) {
        struct virq *v = owner[irq], *w = iret_wanted(v);
        int want_iret = w != NULL;
        if (!vpicd_link.can_deliver()) return;          /* interrupts off */
        /* another request waits behind this one: the handler's IRET is
         * where it can go (a handler ends the interrupt with interrupts
         * off and IRETs them on, which nothing else traps in V86 mode;
         * without this a DOS VM in a busy loop got IRQ 1 only when a
         * hardware interrupt next came while it ran, and with IRQ 0
         * always first that was seldom: keys typed in plain DOSBox's
         * full-screen MS-DOS Prompt seconds late or never) */
        if (!want_iret) {
            vu32 i, o;
            for (i = 0; i < 15 && !want_iret; i++) {
                o = prio[i];
                if (o != (vu32)irq && o != 2 && requested(vp, o) && !(vp->imr & (1u << o))) want_iret = 1;
            }
        }
        vp->isr |= 1u << irq;
        if (irq >= 8) vp->isr |= 4;
        if (vpicd_link.trace && vpicd_link.log) {
            /* (the first 40 deliveries: IRQ, IRETs awaited, in service) */
            static vu32 nd;
            if (++nd <= 40) {
                char t[40], *q = t;
                const char *h = "0123456789ABCDEF", *m = "VPICD: deliver ";
                while (*m) *q++ = *m++;
                *q++ = h[irq & 15]; *q++ = ' ';
                *q++ = h[vp->n_irets & 15]; *q++ = ' ';
                *q++ = h[(vp->isr >> 12) & 15]; *q++ = h[(vp->isr >> 8) & 15];
                *q++ = h[(vp->isr >> 4) & 15]; *q++ = h[vp->isr & 15];
                *q = 0;
                vpicd_link.log(t);
            }
        }
        for (; v; v = v->next)
            if (v->d.virt_int_proc && ((vp->reqs[irq] >> v->slot) & 1)) call_vid(v->d.virt_int_proc, v, vm, 0, 0);
        if (want_iret && vp->n_irets < NIRET) {
            struct vregs r;
            int n = vp->n_irets;
            vp->irets[n].irq = irq;
            vp->irets[n].timed_out = 0;
            vp->irets[n].tmo = 0;
            if (w && w->d.iret_time_out) {
                vregs_clear(&r);
                r.eax = w->d.iret_time_out;
                r.edx = (vu32)&vp->irets[n];
                r.esi = (vu32)vpicd_tmo;
                vmm_set_global_time_out(&r);
                vp->irets[n].tmo = r.esi;
            }
            vp->n_irets++;
        } else
            want_iret = 0;
        if (!vpicd_link.deliver(irq_vector(vp, irq), want_iret)) {
            /* not taken after all (the VM's interrupt flag went off in
             * the device's Virt_Int procedure): as if not started */
            vp->isr &= ~(1u << irq);
            if (irq >= 8 && !(vp->isr & 0xFF00)) vp->isr &= ~4u;
            if (want_iret) {
                vp->n_irets--;
                if (vp->irets[vp->n_irets].tmo) {
                    struct vregs c;
                    vregs_clear(&c);
                    c.esi = vp->irets[vp->n_irets].tmo;
                    vmm_cancel_time_out(&c);
                }
            }
            return;
        }
        /* ICW4's automatic EOI: in service no longer once delivered */
        if (vp->aeoi[irq >= 8]) virt_eoi(vm, irq);
    }
}

/* the VMM: the IRET of a simulated interrupt that asked for it (in the
 * current VM) */
static void iret_done(void)
{
    struct vregs r;
    vu32 irq, vm = CUR();
    struct vpic *vp = VP(vm);
    int timed_out;
    if (!vp->n_irets) return;
    vp->n_irets--;
    irq = vp->irets[vp->n_irets].irq;
    timed_out = vp->irets[vp->n_irets].timed_out;
    if (vp->irets[vp->n_irets].tmo) {
        vregs_clear(&r);
        r.esi = vp->irets[vp->n_irets].tmo;
        vmm_cancel_time_out(&r);
    }
    if (!timed_out) call_irets(irq, vm, 0);     /* carry clear */
}

/* the IRET time-out (VMM global time-out: EDX our entry, in whichever
 * VM's PIC it is) */
void __cdecl vpicd_time_out(struct vregs *r)
{
    int i;
    vu32 vm = (vu32)vpicd_link.sys_vm;
    struct vpic *vp;
    for (;;) {
        vp = VP(vm);
        if (r->edx >= (vu32)&vp->irets[0] && r->edx < (vu32)&vp->irets[NIRET]) break;
        vm = next_vm(vm);
        if (vm == vpicd_link.sys_vm) return;
    }
    for (i = 0; i < vp->n_irets; i++)
        if ((vu32)&vp->irets[i] == r->edx && !vp->irets[i].timed_out) {
            vu32 irq = vp->irets[i].irq;
            vp->irets[i].timed_out = 1;
            vp->irets[i].tmo = 0;
            call_irets(irq, vm, VF_CF);
            return;
        }
}

/* the VM ended irq (an EOI on its virtual PIC) */
static void virt_eoi(vu32 vm, vu32 irq)
{
    struct virq *v = owner[irq];
    struct vpic *vp = VP(vm);
    int was = (vp->isr >> irq) & 1;
    vp->isr &= ~(1u << irq);
    if (irq == 2) return;
    /* a specific EOI for an IRQ not in service ends nothing, as on an
     * 8259: the physical IRQ would otherwise be opened while its
     * interrupt still waits. (Before, a device's VID_EOI_Proc was called
     * all the same, and VMD and VSBD ended the physical interrupt) */
    if (!was) return;
    if (v) {
        /* (shared: to those whose request it was) */
        vu32 mine = v->next ? vp->reqs[irq] : 0xFFFFFFFFu;
        struct virq *n;
        for (; v; v = n) {
            n = v->next;
            if ((mine >> v->slot) & 1) call_vid(v->d.eoi_proc, v, vm, 0, 0);
        }
        return;
    }
    /* VPICD's own: the request done, the IRQ open again */
    vp->def_req &= ~(1u << irq);
    phys_isr &= ~(1u << irq);
    phys_update();
}

/* the VMM: a hardware interrupt on irq (interrupts off) */
static void hw_int(vu32 irq)
{
    struct virq *v = owner[irq];
    struct vregs r;
    vu32 i;

    /* a spurious interrupt (IRQ 7 or 15 with its in-service bit clear:
     * the request went before the 8259 answered) is nobody's; the slave's
     * still came through the master's IRQ 2, which is ended (Intel 8259A) */
    if (irq == 7 || irq == 15) {
        vu32 port = irq == 7 ? 0x20 : 0xA0, isr;
        outb(port, 0x0B);                   /* OCW3: read the ISR */
        isr = inb(port);
        outb(port, 0x0A);                   /* back to the IRR (phys_request) */
        if (!(isr & 0x80)) {
            if (irq == 15) outb(0x20, 0x62);
            return;
        }
    }
    if (vpicd_link.trace && vpicd_link.log) {
        /* (the first eight of each IRQ, then every thousandth: which
           interrupt floods a VM) */
        static vu32 count[16];
        vu32 n = ++count[irq & 15];
        if (n <= 8 || n % 1000 == 0) {
            char t[48], *p = t;
            const char *h = "0123456789ABCDEF";
            const char *m = "VPICD: IRQ ";
            while (*m) *p++ = *m++;
            *p++ = h[irq & 15];
            *p++ = ' ';
            *p++ = v ? 'v' : '-';           /* a device's (virtualised) or the default */
            *p++ = ' ';
            *p++ = h[(n >> 12) & 15]; *p++ = h[(n >> 8) & 15]; *p++ = h[(n >> 4) & 15]; *p++ = h[n & 15];
            *p = 0;
            vpicd_link.log(t);
        }
    }
    /* ended on the 8259 now, masked until VPICD_Phys_EOI */
    phys_isr |= 1u << irq;
    phys_update();
    phys_eoi(irq);
    (void)i;
    if (hw_head && hw_head != (vu32)vpicd_hw_end) {     /* VPICD_Call_When_Hw_Int */
        vregs_clear(&r);
        r.eax = irq; r.ebx = CUR();
        vxd_call_proc(hw_head, &r);
    }
    if (v) {
        /* the newest device first; the carry back: not its interrupt, the
         * next one's (the DDK, for a shared IRQ). Nobody's: ended here */
        struct virq *n;
        vu32 fl = 0;
        for (; v; v = n) {
            n = v->next;
            fl = call_vid(v->d.hw_int_proc, v, CUR(), 0, 0);
            if (!(fl & VF_CF) || !(v->d.options & OPT_SHARE)) break;
        }
        if (!v) { phys_isr &= ~(1u << irq); phys_update(); }
    } else {                                  /* to the System VM, or its default owner */
        vu32 to = def_owner[irq] ? def_owner[irq] : local_owner[irq] ? local_owner[irq] : sys_vm;
        VP(to)->def_req |= 1u << irq;
        if (CUR() != to) vpicd_link.wake(to);
    }
    deliver_pending();
}

/* a request the current VM would take with its interrupts on */
static int has_pending(void)
{
    struct vpic *vp = VP(CUR());
    if (!((vp->req | vp->def_req) & ~vp->imr)) return 0;   /* nothing asked: at once */
    return next_irq(vp) >= 0;
}

/* the heartbeat's look at a VM's PIC */
static void pic_state(vu32 vm, vu32 *o)
{
    struct vpic *vp = VP(vm);
    o[0] = vp->imr; o[1] = vp->isr; o[2] = vp->req; o[3] = vp->def_req;
    o[4] = phys_isr; o[5] = (vu32)vp->n_irets;
}

/* the VMM is about to resume the VM */
static void resume(void)
{
    deliver_pending();
}

/* ---- the VM's ports 20h, 21h, A0h, A1h (trapped by the VMM) ---- */
#define IO_OUTPUT 0x04
#define IO_SIZE   0x18
#define IO_STRING 0x20

static vu32 lowest(vu32 bits)
{
    vu32 i;
    for (i = 0; i < 8; i++) if (bits & (1u << i)) return i;
    return 8;
}

static void pic_command(vu32 vm, int c, vu32 v)
{
    vu32 shift = c ? 8 : 0, i;
    struct vpic *vp = VP(vm);
    if (v & 0x10) {                         /* ICW1 */
        vu32 gone = vp->isr & (0xFFu << shift);
        vp->icw_step[c] = 1;
        vp->icw4[c] = v & 1;
        vp->single[c] = (v >> 1) & 1;
        vp->aeoi[c] = 0;
        vp->imr &= ~(0xFFu << shift);
        vp->isr &= ~(0xFFu << shift);
        vp->read_isr[c] = 0;
        /* VPICD's own IRQs that were in service are ended (else their
         * physical masks stayed on for good) */
        for (i = shift; i < shift + 8; i++)
            if (((gone >> i) & 1) && !owner[i] && i != 2) {
                vp->def_req &= ~(1u << i);
                phys_isr &= ~(1u << i);
            }
        if (vm == sys_vm) phys_update();
        return;
    }
    if (v & 0x08) {                         /* OCW3 */
        if (v & 2) vp->read_isr[c] = v & 1;
        return;
    }
    switch (v >> 5) {                       /* OCW2 */
    case 1: case 5:                         /* non-specific EOI (rotating too) */
        i = lowest((vp->isr >> shift) & 0xFF);
        if (i < 8) virt_eoi(vm, i + shift);
        break;
    case 3: case 7:                         /* specific EOI */
        virt_eoi(vm, (v & 7) + shift);
        break;
    }
}

static void pic_data(vu32 vm, int c, vu32 v)
{
    vu32 shift = c ? 8 : 0, old, irq;
    struct vpic *vp = VP(vm);
    switch (vp->icw_step[c]) {
    case 1:                                 /* ICW2 */
        vp->base[c] = v & 0xF8;
        vp->icw_step[c] = vp->single[c] ? (vp->icw4[c] ? 3 : 0) : 2;
        return;
    case 2:                                 /* ICW3 */
        vp->icw_step[c] = vp->icw4[c] ? 3 : 0;
        return;
    case 3:                                 /* ICW4 */
        vp->icw_step[c] = 0;
        vp->aeoi[c] = (v >> 1) & 1;         /* automatic EOI */
        return;
    }
    old = vp->imr;                          /* OCW1 */
    vp->imr = (vp->imr & ~(0xFFu << shift)) | ((v & 0xFF) << shift);
    if (vp->imr != old) imr_changed(0);
    {   /* a local IRQ unmasked: this VM's (above) */
        int mine = 0;
        for (irq = shift; irq < shift + 8; irq++) {
            vu32 b = 1u << irq;
            if ((old & b) && !(vp->imr & b) && !owner[irq] && !def_owner[irq] && irq != 2
                && (dos_masks & b) && !local_owner[irq] && vm_ready)
                local_owner[irq] = vm;
            if (local_owner[irq] == vm && ((old ^ vp->imr) & b)) mine = 1;
        }
        if (vm == sys_vm || mine || vp->imr != old) phys_update();
    }
    for (irq = shift; irq < shift + 8; irq++)
        if (((old ^ vp->imr) >> irq) & 1) {
            struct virq *w, *n;
            for (w = owner[irq]; w; w = n) {
                n = w->next;
                call_vid(w->d.mask_change_proc, w, vm, (vp->imr >> irq) & 1, 0);
            }
        }
}

static vu32 pic_read(vu32 vm, int c, int data)
{
    vu32 shift = c ? 8 : 0, v;
    struct vpic *vp = VP(vm);
    if (data) return (vp->imr >> shift) & 0xFF;
    if (vp->read_isr[c]) return (vp->isr >> shift) & 0xFF;
    {   /* the IRR: requested, not in service; the master's bit 2 the slave's line */
        vu32 irq, irr = 0;
        for (irq = 0; irq < NIRQ; irq++)
            if (requested(vp, irq) && !(vp->isr & (1u << irq))) irr |= 1u << irq;
        if ((irr >> 8) & ~(vp->imr >> 8) & 0xFF) irr |= 4;
        v = (irr >> shift) & 0xFF;
    }
    return v;
}

void __cdecl vpicd_io(struct vregs *r)
{
    int c = (r->edx & 0x80) != 0, data = r->edx & 1;
    if (r->ecx & (IO_SIZE | IO_STRING)) {
        vmm_simulate_io(r);                 /* comes back byte by byte */
        return;
    }
    if (r->ecx & IO_OUTPUT) {
        if (data) pic_data(r->ebx, c, r->eax & 0xFF);
        else pic_command(r->ebx, c, r->eax & 0xFF);
    } else
        r->eax = (r->eax & ~0xFFu) | pic_read(r->ebx, c, data);
}

/* ---- the services ---- */
void __cdecl vpicd_service(struct vregs *r)
{
    struct virq *v;
    vu32 irq;

    r->eflags &= ~VF_CF;
    switch (r->arg) {
    case 0x00:                              /* VPICD_Get_Version */
        r->eax = 0x030A;
        r->ebx = 1;                         /* observed; UNVERIFIED meaning (flags) */
        r->ecx = NIRQ - 1;                  /* the highest IRQ */
        return;
    case 0x01:                              /* VPICD_Virtualize_IRQ: EDI the descriptor */
        if ((v = take((struct vid *)r->edi)) == NULL) { r->eflags |= VF_CF; return; }
        r->eax = (vu32)v;
        return;
    case 0x02:                              /* VPICD_Set_Int_Request: EAX handle, EBX VM */
        if ((v = handle(r->eax)) == NULL || !r->ebx) return;
        request(v, r->ebx, 1);
        if (r->ebx == CUR()) deliver_pending();     /* now, if the VM can take it */
        else vpicd_link.wake(r->ebx);
        return;
    case 0x03:                              /* VPICD_Clear_Int_Request: EAX handle, EBX VM */
        if ((v = handle(r->eax)) == NULL || !r->ebx) return;
        request(v, r->ebx, 0);
        return;
    case 0x04:                              /* VPICD_Phys_EOI: EAX handle */
        if ((v = handle(r->eax)) == NULL) return;
        phys_isr &= ~(1u << v->irq);
        phys_update();
        return;
    case 0x05:                              /* VPICD_Get_Complete_Status: EAX handle -> ECX */
    case 0x06:                              /* VPICD_Get_Status */
        if ((v = handle(r->eax)) == NULL) { r->ecx = 0; return; }
        r->ecx = irq_status(VP(r->ebx ? r->ebx : CUR()), v->irq, v);
        /* Get_Status: the DDK names only IRET pending and in service */
        if (r->arg == 0x06) r->ecx &= ST_IRET_PENDING | ST_IN_SERVICE;
        return;
    case 0x07:                              /* VPICD_Test_Phys_Request: carry = the IRR bit */
        if ((v = handle(r->eax)) != NULL && phys_request(v->irq)) r->eflags |= VF_CF;
        return;
    case 0x08:                              /* VPICD_Physically_Mask */
    case 0x09:                              /* VPICD_Physically_Unmask */
    case 0x0A:                              /* VPICD_Set_Auto_Masking */
        if ((v = handle(r->eax)) == NULL) return;
        v->phys_mode = r->arg == 0x08 ? 1 : r->arg == 0x09 ? 2 : 0;
        phys_update();
        return;
    case 0x0B:                              /* VPICD_Get_IRQ_Complete_Status: EAX IRQ */
        irq = r->eax;
        if (irq >= NIRQ) { r->eflags |= VF_CF; r->ecx = 0; return; }
        r->ecx = irq_status(VP(CUR()), irq, NULL);
        if (owner[irq] || irq == 2) r->eflags |= VF_CF;
        return;
    case 0x0C:                              /* VPICD_Convert_Handle_To_IRQ */
        if ((v = handle(r->eax)) == NULL) { r->eflags |= VF_CF; return; }
        r->esi = v->irq;                    /* the DDK: ESI the IRQ, EAX kept ("Uses ESI, Flags") */
        return;
    case 0x0D:                              /* VPICD_Convert_IRQ_To_Int: EAX IRQ, EBX VM */
        if (r->eax >= NIRQ) { r->eflags |= VF_CF; return; }
        r->eax = irq_vector(VP(r->ebx ? r->ebx : CUR()), r->eax);
        return;
    case 0x0E:                              /* VPICD_Convert_Int_To_IRQ: EAX vector */
        /* Windows 3.1 refused 74h (IRQ 12's vector in the System VM) and
         * 21h. UNVERIFIED which vectors it maps: w16 maps VPICD's own
         * hardware vectors (50h-5Fh) and nothing else */
        if (r->eax >= VPICD_BASE1 && r->eax < VPICD_BASE1 + NIRQ && r->eax != VPICD_BASE1 + 2) {
            r->eax -= VPICD_BASE1;
            return;
        }
        r->eflags |= VF_CF;
        return;
    case 0x0F: {                            /* VPICD_Call_When_Hw_Int: ESI the procedure */
        vu32 next = hw_head ? hw_head : (vu32)vpicd_hw_end;
        hw_head = r->esi;
        r->esi = next;                      /* the callback's Next_Callback */
        return;
    }
    case 0x10:                              /* VPICD_Force_Default_Owner: EAX IRQ, EBX VM (0: any) */
        /* the DDK: carry for an IRQ number that is not valid or one that
         * is virtualised. A VM of 0 ("global") goes to the System VM here
         * (UNVERIFIED: which VM 3.1 gives it to) */
        if (r->eax >= NIRQ || r->eax == 2 || owner[r->eax]) { r->eflags |= VF_CF; return; }
        def_owner[r->eax] = r->ebx;
        return;
    case 0x11:                              /* VPICD_Force_Default_Behavior: EAX handle */
        /* the IRQ is VPICD's own again; the handle is no longer valid */
        if ((v = handle(r->eax)) != NULL) give_back(v);
        return;
    case 0x12:                              /* VPICD_Auto_Mask_At_Inst_Swap */
    case 0x13:                              /* VPICD_Begin_Inst_Page_Swap */
    case 0x14:                              /* VPICD_End_Inst_Page_Swap */
        return;                             /* no instance page swapping: nothing to do */
    }
    r->eflags |= VF_CF;
}

/* ---- the control procedure ---- */
static void bimodal_gone(vu32 vm);

/* the next VM's handle (VMM Get_Next_VM_Handle) */
void __cdecl vmm_get_next_vm(struct vregs *r);
static vu32 next_vm(vu32 vm)
{
    struct vregs r;
    vregs_clear(&r);
    r.ebx = vm;
    vmm_get_next_vm(&r);
    return r.ebx;
}

void __cdecl vpicd_control(struct vregs *r)
{
    struct vregs s;
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        sys_vm = r->ebx;
        cb_off = vmm_alloc_cb_area(sizeof(struct vpic), 0);
        vpicd_link.pending = has_pending;
        vpicd_link.state = pic_state;
        /* the 8259s keep their masks until the System VM is set up */
        dos_masks = inb(0x21) | (inb(0xA1) << 8);
        VP(sys_vm)->base[0] = vpicd_link.rm_base1;
        VP(sys_vm)->base[1] = vpicd_link.rm_base2;
        pic_program(VPICD_BASE1, VPICD_BASE2);
        phys_update();
        vregs_clear(&s);
        s.edi = (vu32)vpicd_io_table;
        vmm_install_mult_io(&s);
        break;
    case SYS_VM_INIT:
        /* the VM's PIC gets the masks the real one had (VX6, VX7: the
         * System VM's program reads them back). Under Windows 3.1 VXP saw
         * IRQ 5 physically masked but not virtually at Sys_Critical_Init
         * (status 4): the VM's masks come later (UNVERIFIED: when) */
        VP(sys_vm)->imr = dos_masks;
        vm_ready = 1;
        imr_changed(0);
        phys_update();
        break;
    case CREATE_VM:
        /* a DOS VM's PIC as DOS left the real one: the real-mode bases,
         * DOS's masks (UNVERIFIED: Windows 3.1's) */
        VP(r->ebx)->base[0] = vpicd_link.rm_base1;
        VP(r->ebx)->base[1] = vpicd_link.rm_base2;
        VP(r->ebx)->imr = dos_masks;
        imr_changed(0);
        phys_update();
        break;
    case DESTROY_VM: {
        /* the VM's IRET time-outs go (its control block is used again by
         * the next VM: a time-out left behind would end another VM's
         * interrupt); a default owner it was is the System VM again */
        struct vpic *vp = VP(r->ebx);
        int i;
        for (i = 0; i < vp->n_irets; i++)
            if (vp->irets[i].tmo) {
                vregs_clear(&s);
                s.esi = vp->irets[i].tmo;
                vmm_cancel_time_out(&s);
                vp->irets[i].tmo = 0;
            }
        vp->n_irets = 0;
        for (i = 0; i < NIRQ; i++) {
            if (def_owner[i] == r->ebx) {
                /* (and an interrupt of it waiting for this VM's EOI ended:
                 * before, the IRQ stayed masked until Windows ended) */
                def_owner[i] = 0;
                if (!owner[i] && (vp->def_req >> i) & 1) {
                    vp->def_req &= ~(1u << i);
                    phys_isr &= ~(1u << i);
                    phys_update();
                }
            }
            if (local_owner[i] == r->ebx) {
                /* its IRQ is nobody's again: masked as at the start,
                 * a request of its own forgotten */
                local_owner[i] = 0;
                vp->def_req &= ~(1u << i);
                if (phys_isr & (1u << i)) { phys_isr &= ~(1u << i); }
                phys_update();
            }
        }
        bimodal_gone(r->ebx);
        imr_changed(r->ebx);
        phys_update();
        break;
    }
    case SYS_CRITICAL_EXIT:
        /* the real-mode bases, and the System VM's masks (UNVERIFIED) */
        pic_program(vpicd_link.rm_base1, vpicd_link.rm_base2);
        outb(0x21, VP(sys_vm)->imr & 0xFF);
        outb(0xA1, (VP(sys_vm)->imr >> 8) & 0xFF);
        imr_valid = 0;
        break;
    }
}

/* ---- bimodal interrupt handlers (the DDK: Bimodal_Int_Struc,
 * VPICD_Install_Handler, VPICD_Remove_Handler). A program hands over a
 * structure in its data segment: an IRQ, its handler's offset, its code
 * and data selectors and any others the handler uses. VPICD makes ring-0
 * twins of the selectors and calls the handler there at every interrupt,
 * in whichever VM; what the handler needs of VPICD (the EOI, the masks) it
 * calls through the structure's supervisor-mode API address.
 *
 * Windows 3.1's, observed (COMT's command j, tests/apps/comts.asm,
 * tests/scripts/vcd/bis.txt; ARCHITECTURE.md 12.8): the API's AX is 1 to
 * install, 2 to remove; the IRQ is virtualised with VPICD_Opt_Can_Share
 * and a hardware interrupt procedure only; the handler's own fields: at
 * 08h a handle, 0Ch the structure's supervisor-mode address, 28h the API,
 * 30h and 32h the selectors (0 again once removed). The handler is called
 * far with a 16-bit return address, EAX that handle, EBX the current VM,
 * ECX its offset, ESI the structure's flat address, ES:DI the structure,
 * DS flat, BIS_Mode 4 and BIS_VM_ID the current VM's; the carry back: not
 * its interrupt. The API: AX 0 the EOI, 1 the IRQ masked, 2 unmasked, 3
 * the carry when it is masked, 4 when it is requested, 5 when it is in
 * service, 6 the user-mode procedure CX:DX called once VM BX can run it
 * (asked for twice before it ran: called once; DS the program's, ES:DI
 * the structure), every register kept. ---- */
#pragma pack(1)
struct bis {                            /* the DDK's Bimodal_Int_Struc */
    vu16 irq, vm_id;                    /* 00 */
    vu32 next, res[4], flags;           /* 04 */
    vu16 mode, entry, control, pad;     /* 1C */
    vu32 user_api, super_api;           /* 24 */
    vu16 user_cs, user_ds, super_cs, super_ds, count;   /* 2C */
    struct { vu16 user, pad, super; } sel[1];           /* 36 the EBIS_Sel_Strucs */
};
/* the registers the handler gets (vpicdddb.asm's bih_call) */
struct bih_call {
    vu32 eax, ebx, ecx, esi, edi, es;
    vu32 target;                        /* the handler, selector:offset */
    vu32 eflags;                        /* as it came back */
};
/* ... and those it calls the API with (bih_api32) */
struct sapi { vu32 es, ds, edi, esi, ebp, esp0, ebx, edx, ecx, eax, eflags; };
#pragma pack()
struct bimodal {
    struct bimodal *next;
    struct virq *v;
    struct bis *b;                      /* flat */
    vu32 vm;                            /* whose */
    vu32 off;                           /* the structure's offset in the data segments */
    vu32 cb_proc;                       /* function 6's call that waits (0: none) */
};
static struct bimodal *bims;
extern char vpicd_bih[], vpicd_bih_event[], bih_seg16[];
#pragma aux vpicd_bih "*"
#pragma aux vpicd_bih_event "*"
#pragma aux bih_seg16 "*"
extern vu32 bih_seg16_size;
void __cdecl bih_call(struct bih_call *c);
void __cdecl bih_init(vu32 sel16);
static vu32 sel_api;                    /* the 16-bit code segment of the way in and out */

#define DESC_CODE16 0x9A                /* present, DPL 0, code, readable */
#define DESC_DATA   0xF2                /* present, DPL 3, data, writable */

/** @brief A ring-0 twin of a client's selector (0 for 0), good whichever
 *         VM runs (a program's fixed segments lie below 1 MB). */
static vu16 twin(vu32 vm, vu32 sel, vu32 access)
{
    vu32 base;
    if (!(sel & ~3u)) return 0;
    base = vmm_selector_map_flat(vm, sel, 0);
    if (base == 0xFFFFFFFFu) return 0;
    return (vu16)(vpicd_link.gdt_alloc(ANY_VM(vm, base), 0xFFFF, access) | ((access >> 5) & 3));
}

static void bimodal_remove(struct bimodal *m)
{
    struct bimodal **pp;
    vu32 i;
    for (pp = &bims; *pp && *pp != m; pp = &(*pp)->next)
        ;
    if (*pp) *pp = m->next;
    for (i = 0; i < m->b->count; i++) {
        vpicd_link.gdt_free(m->b->sel[i].super);
        m->b->sel[i].super = 0;
    }
    vpicd_link.gdt_free(m->b->super_cs);
    vpicd_link.gdt_free(m->b->super_ds);
    m->b->super_cs = m->b->super_ds = 0;
    if (m->v) give_back(m->v);
    if (m->cb_proc) m->b = NULL;            /* (its event frees it) */
    else vmm_heap_free((vu32)m, 0);
}

/** @brief A VM that ends takes its handlers with it. */
static void bimodal_gone(vu32 vm)
{
    struct bimodal *m, *n;
    for (m = bims; m; m = n) {
        n = m->next;
        if (m->vm == vm) bimodal_remove(m);
    }
}

/** @brief VPICD_Install_Handler: the structure at b, off its offset. */
static int bimodal_install(vu32 vm, struct bis *b, vu32 off)
{
    struct bimodal *m = (struct bimodal *)vmm_heap_alloc(sizeof(*m), 1);
    struct vid d;
    vu32 i;
    if (!m) return 0;
    if (!sel_api) {
        sel_api = vpicd_link.gdt_alloc((vu32)bih_seg16, bih_seg16_size - 1, DESC_CODE16);
        if (!sel_api) { vmm_heap_free((vu32)m, 0); return 0; }
        bih_init(sel_api);
    }
    m->b = b;
    m->vm = vm;
    m->off = off;
    b->super_cs = twin(vm, b->user_cs, DESC_CODE16);
    b->super_ds = twin(vm, b->user_ds, DESC_DATA);
    for (i = 0; i < b->count; i++) b->sel[i].super = twin(vm, b->sel[i].user, DESC_DATA);
    b->super_api = sel_api << 16;
    b->res[1] = ((vu32)b->super_ds << 16) | (off & 0xFFFF);
    m->next = bims;
    bims = m;
    d.irq = b->irq;
    d.options = OPT_SHARE;
    d.hw_int_proc = (vu32)vpicd_bih;
    d.virt_int_proc = d.eoi_proc = d.mask_change_proc = d.iret_proc = 0;
    d.iret_time_out = 500;
    m->v = b->super_cs && b->super_ds ? take(&d) : NULL;
    if (!m->v) { bimodal_remove(m); return 0; }
    b->res[0] = (vu32)m->v;
    return 1;
}

/** @brief VID_Hw_Int_Proc of a bimodal handler: the handler called. */
void __cdecl vpicd_bih_hw(struct vregs *r)
{
    struct bimodal *m;
    struct bih_call c;
    vu16 mode;
    for (m = bims; m && (vu32)m->v != r->eax; m = m->next)
        ;
    if (!m) { r->eflags |= VF_CF; return; }
    m->b->vm_id = (vu16)CB_VMID(r->ebx);
    mode = m->b->mode;
    m->b->mode = 4;
    c.eax = r->eax;
    c.ebx = r->ebx;
    c.ecx = m->b->entry;
    c.esi = (vu32)m->b;
    c.edi = m->off;
    c.es = m->b->super_ds;
    c.target = ((vu32)m->b->super_cs << 16) | m->b->entry;
    bih_call(&c);
    m->b->mode = mode;
    r->eflags = (r->eflags & ~VF_CF) | (c.eflags & VF_CF);
}

/** @brief The event for function 6: the user-mode procedure called in its
 *         VM, as an interrupt's handler would be. */
void __cdecl vpicd_bih_callback(struct vregs *r)
{
    struct bimodal *m = (struct bimodal *)r->edx;
    vu32 proc = m->cb_proc;
    m->cb_proc = 0;
    if (!m->b) { vmm_heap_free((vu32)m, 0); return; }
    vpicd_link.user_call(proc >> 16, proc & 0xFFFF, m->b->user_ds, m->b->user_ds, m->off);
}

/** @brief The supervisor-mode API (above), ES:DI the structure. */
void __cdecl vpicd_super_api(struct sapi *f)
{
    struct bimodal *m;
    struct vregs s;
    vu32 vm;
    for (m = bims; m && (m->b->super_ds != (f->es & 0xFFFF) || (m->off & 0xFFFF) != (f->edi & 0xFFFF)); m = m->next)
        ;
    if (!m) { f->eflags |= VF_CF; return; }
    switch (f->eax & 0xFFFF) {
    case 0:
        phys_isr &= ~(1u << m->v->irq);
        phys_update();
        return;
    case 1:
    case 2:
        m->v->phys_mode = (f->eax & 0xFFFF) == 1 ? 1 : 2;
        phys_update();
        return;
    case 3:
        /* (in service it is masked here, for VPICD's own reasons) */
        f->eflags &= ~VF_CF;
        if (phys_mode(owner[m->v->irq]) == 1
            || (!phys_mode(owner[m->v->irq]) && ((imr_all >> m->v->irq) & 1))) f->eflags |= VF_CF;
        return;
    case 4:
        f->eflags &= ~VF_CF;
        if (phys_request(m->v->irq)) f->eflags |= VF_CF;
        return;
    case 5:
        f->eflags &= ~VF_CF;
        if ((phys_isr >> m->v->irq) & 1) f->eflags |= VF_CF;
        return;
    case 6:
        for (vm = sys_vm; CB_VMID(vm) != (f->ebx & 0xFFFF); ) {
            vm = next_vm(vm);
            if (!vm || vm == sys_vm) { f->eflags |= VF_CF; return; }
        }
        f->eflags &= ~VF_CF;
        if (m->cb_proc) return;             /* it waits already */
        m->cb_proc = (f->ecx << 16) | (f->edx & 0xFFFF);
        vregs_clear(&s);
        s.ebx = vm;
        s.edx = (vu32)m;
        s.esi = (vu32)vpicd_bih_event;
        vmm_schedule_vm_event(&s);
        return;
    }
    f->eflags |= VF_CF;
}

/* the PM (and V86) API: function 0, the version (VX3 under Windows 3.1:
 * AX=030Ah); in protected mode 1 and 2, a bimodal handler installed and
 * removed: ES:DI its structure */
void __cdecl vpicd_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs s;
    struct bimodal *m;
    vu32 fn = c->eax & 0xFFFF;
    c->eflags &= ~VF_CF;
    if (fn == 0) {
        c->eax = (c->eax & 0xFFFF0000u) | 0x030A;
        return;
    }
    if ((fn == 1 || fn == 2) && !(c->eflags & 0x20000) && vpicd_link.gdt_alloc) {
        vregs_clear(&s);
        s.eax = 0x3800;                     /* Client_ES, Client_EDI */
        s.ebp = r->ebp;
        vmm_map_flat(&s);
        if (s.eax != 0xFFFFFFFFu) s.eax = ANY_VM(r->ebx, s.eax);
        for (m = bims; m && (vu32)m->b != s.eax; m = m->next)
            ;
        if (s.eax != 0xFFFFFFFFu) {
            if (fn == 1 && !m && bimodal_install(r->ebx, (struct bis *)s.eax, c->edi & 0xFFFF)) return;
            if (fn == 2 && m) { bimodal_remove(m); return; }
        }
    }
    c->eflags |= VF_CF;
}
