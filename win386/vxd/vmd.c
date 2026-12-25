/* vmd.c - w16's VMD, the virtual mouse device (device 000Ch), a module
 * of WIN386.EXE's W3 table (ARCHITECTURE.md 12.8).
 *
 * It takes the PS/2 mouse's IRQ 12 from VPICD and passes every mouse
 * interrupt to the System VM, the mouse's owner (one VM so far), where the
 * BIOS's IRQ 12 handler and MOUSE.DRV's PS/2 handler (INT 15h C207h,
 * bridged into protected mode by the VMM's DPMI host) take it as before.
 *
 * Observed under Windows 3.1 (VXP, VX5; ARCHITECTURE.md 12.8):
 * VMD_Get_Version AX=0300h, carry clear; VMD_Get_Mouse_Owner EBX=0 at
 * Sys_Critical_Init and the System VM at System_Exit; VMD_Set_Mouse_Type
 * with EAX=-74h (INT 74h) ECX=4 gives EAX=1 (could not virtualise),
 * carry set; VPICD shows IRQ 12 not virtualised at Sys_Critical_Init and
 * virtualised at System_Exit. The PM API: function 0 AX=0300h; MOUSE.DRV's
 * AX=0100h (BX=7404h CX=0071h DX=0500h) fails, carry set, every register
 * unchanged, also as the first call.
 *
 * The mouse in a windowed DOS box (ARCHITECTURE.md 12.47): a DOS mouse driver
 * loaded before Windows gives VMD an address (INT 2Fh 1607h, BX 000Ch, CX 1:
 * AX 0, DS:SI). WINOA386 tells VMD what the mouse does over the box's window
 * (API 1), and VMD calls that address in the box's VM, when it has its
 * interrupts on; it also tells the driver when the box leaves the full
 * screen (AX 2) and comes back (AX 3). API 2: is there such a driver?
 * UNVERIFIED: at which message Windows 3.1's VMD takes IRQ 12 (w16:
 * Device_Init), serial and bus mice.
 * Sources: the DDK's Virtual Device Adaptation Guide (VMD_Get_Version,
 * VMD_Set_Mouse_Type, VMD_Get_Mouse_Owner, the VPICD services).
 */
#include "w16vxd.h"

#define NULL ((void *)0)

void __cdecl vpicd_virtualize_irq(struct vregs *r);
void __cdecl vpicd_set_int_request(struct vregs *r);
void __cdecl vpicd_clear_int_request(struct vregs *r);
void __cdecl vpicd_phys_eoi(struct vregs *r);
void __cdecl vpicd_get_complete_status(struct vregs *r);
static vu32 inb(vu32 port);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
void __cdecl vpicd_physically_unmask(struct vregs *r);
extern char vmd_eoi[];
#pragma aux vmd_eoi "*"
void __cdecl vpicd_convert_int_to_irq(struct vregs *r);
extern char vmd_hw[];                   /* vmdddb.asm: ENTRY for vmd_hw_int */
#pragma aux vmd_hw "*"

void __cdecl vmm_call_priority_vm_event(struct vregs *r);
void __cdecl vmm_get_cur_vm(struct vregs *r);
void __cdecl vmm_save_client_state(struct vregs *r);
void __cdecl vmm_restore_client_state(struct vregs *r);
void __cdecl vmm_begin_nest_v86_exec(struct vregs *r);
void __cdecl vmm_end_nest_exec(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_simulate_push(struct vregs *r);
void __cdecl vmm_simulate_far_call(struct vregs *r);
void __cdecl vmm_resume_exec(struct vregs *r);
extern char vmd_ev[];                   /* vmdddb.asm: ENTRY for vmd_event */
#pragma aux vmd_ev "*"

static vu32 callout;                    /* the DOS driver's address, seg:off; 0: none */
/* what a VM's driver is to be told, by the VM's ID */
#define NVMS 256
static struct box {
    int queued;                         /* an event waits for the VM */
    int told;                           /* the mouse's state is new */
    vu32 buttons, what, xy;             /* ... (x in the high word) */
    int screen;                         /* 2 away from the full screen, 3 back; 0 nothing */
} boxes[NVMS];

static void screen(vu32 vm, int how);
static void call_driver(vu32 ax, const struct box *b);
static void find_driver(void);

static struct vid vmd_vid;
static vu32 irq_handle;                 /* VPICD's, 0 until IRQ 12 is ours */
static vu32 sys_vm, owner;

static void vregs_clear(struct vregs *r)
{
    vu32 *p = (vu32 *)r, i;
    for (i = 0; i < sizeof(*r) / 4; i++) p[i] = 0;
}

/* VPICD_Virtualize_IRQ for irq; 0 if VPICD refused */
static vu32 take_irq(vu32 irq)
{
    struct vregs r;
    vregs_clear(&r);
    vmd_vid.irq = (vu16)irq;
    vmd_vid.options = 0;
    vmd_vid.hw_int_proc = (vu32)vmd_hw;
    vmd_vid.eoi_proc = (vu32)vmd_eoi;
    vmd_vid.iret_time_out = 500;
    r.edi = (vu32)&vmd_vid;
    vpicd_virtualize_irq(&r);
    if (r.eflags & VF_CF) return 0;
    /* physically open whatever the VM masks: Windows 3.1 showed IRQ 12
     * not physically masked (VXP's status 0 at System_Exit) after
     * MOUSE.DRV had masked it in the VM (UNVERIFIED that this is how) */
    irq = r.eax;
    vregs_clear(&r);
    r.eax = irq;
    vpicd_physically_unmask(&r);
    return irq;
}

/* The physical interrupt in service is ended (VPICD_Phys_EOI) when the
 * VM it went to ends it, so that the next mouse byte waits for the VM's
 * handler. pend_vm is that VM. Before, IRQ 12 stayed masked until
 * Windows ended when that VM went before its EOI: a box ended in a mouse
 * interrupt took the mouse with it. Now an interrupt the VM has not
 * taken yet goes to the mouse's new owner (its handler reads the byte
 * and ends it), when the VM goes and when it loses the mouse; one it is
 * handling stays its own while it lives, and when it goes the interrupt
 * is ended for it, the byte it may not have read taken from the
 * controller (else the controller's buffer stays full, the keyboard's
 * bytes behind it). Handing the new owner an interrupt whose byte is
 * gone would put a BIOS mouse handler's packets out of step */
static vu32 pend_vm;
#define ST_IN_SERVICE 0x02              /* VPICD_Get_Complete_Status (vpicd.c) */

static void pend_move(vu32 from, vu32 to, int gone)
{
    struct vregs s;
    if (!pend_vm || pend_vm != from || from == to) return;
    vregs_clear(&s);
    s.eax = irq_handle;
    s.ebx = from;
    vpicd_get_complete_status(&s);
    if (s.ecx & ST_IN_SERVICE) {
        if (!gone) return;
        vregs_clear(&s);
        s.eax = irq_handle;
        s.ebx = from;
        vpicd_clear_int_request(&s);
        pend_vm = 0;
        if ((inb(0x64) & 0x21) == 0x21) inb(0x60);
        vpicd_phys_eoi(&s);
        return;
    }
    vregs_clear(&s);
    s.eax = irq_handle;
    s.ebx = from;
    vpicd_clear_int_request(&s);
    pend_vm = s.ebx = to;
    vpicd_set_int_request(&s);
}

/* VID_EOI_Proc: the VM's handler is done; the next mouse byte may come */
void __cdecl vmd_eoi_proc(struct vregs *r)
{
    struct vregs s;
    vregs_clear(&s);
    s.eax = r->eax;
    s.ebx = r->ebx;
    vpicd_clear_int_request(&s);
    if (r->ebx == pend_vm) {            /* (not one ended for it already) */
        pend_vm = 0;
        vpicd_phys_eoi(&s);
    }
    r->eflags &= ~VF_CF;
}

/* VID_Hw_Int_Proc: the mouse's interrupt goes to its owner */
void __cdecl vmd_hw_int(struct vregs *r)
{
    struct vregs s;
    vregs_clear(&s);
    s.eax = r->eax;
    s.ebx = pend_vm = owner ? owner : sys_vm;
    vpicd_set_int_request(&s);
    r->eflags &= ~VF_CF;
}

void __cdecl vmd_service(struct vregs *r)
{
    struct vregs s;
    vu32 irq;

    r->eflags &= ~VF_CF;
    switch (r->arg) {
    case 0:                                 /* VMD_Get_Version */
        r->eax = 0x0300;
        return;
    case 1:                                 /* VMD_Set_Mouse_Type: EAX IRQ or -vector, ECX type */
        irq = r->eax;
        if ((int)irq < 0) {
            vregs_clear(&s);
            s.eax = -(int)irq;
            vpicd_convert_int_to_irq(&s);
            if (s.eflags & VF_CF) { r->eax = 1; r->eflags |= VF_CF; return; }
            irq = s.eax;
        }
        if (irq_handle) { r->eax = 0; r->eflags |= VF_CF; return; }    /* already virtualised */
        irq_handle = take_irq(irq);
        if (!irq_handle) { r->eax = 1; r->eflags |= VF_CF; return; }
        owner = sys_vm;
        return;
    case 2:                                 /* VMD_Get_Mouse_Owner */
        r->ebx = owner;
        return;
    }
    r->eflags |= VF_CF;
}

#define VMD_ID            0x000C

void __cdecl vmd_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        sys_vm = r->ebx;
        break;
    case SET_DEVICE_FOCUS:
        /* the mouse goes with VMD's focus (EDX 0: every device's, or VMD's
         * own): SHELL gives it to a full-screen DOS VM and to the System
         * VM for a windowed one (shell.c focus3; the DDK: the VM with the
         * focus owns the mouse) */
        if (irq_handle && (r->edx == 0 || r->edx == VMD_ID) && owner != r->ebx) {
            pend_move(owner ? owner : sys_vm, r->ebx, 0);
            screen(owner, 2);
            owner = r->ebx;
            screen(owner, 3);
        }
        break;
    case VM_INIT:
        /* the driver's state is as Windows found it: a full screen */
        {
            struct box *b = &boxes[CB_VMID(r->ebx) % NVMS];
            b->queued = b->told = b->screen = 0;
            b->what = 0;
        }
        if (callout && r->ebx != sys_vm && r->ebx != owner) call_driver(2, NULL);
        break;
    case DESTROY_VM:
        if (owner == r->ebx) owner = sys_vm;
        pend_move(r->ebx, owner ? owner : sys_vm, 1);
        break;
    case DEVICE_INIT:
        /* the PS/2 mouse's IRQ (UNVERIFIED: the message; Windows 3.1's VMD
         * had not taken it at Sys_Critical_Init but had by System_Exit) */
        if (!irq_handle && (irq_handle = take_irq(12)) != 0)
            owner = sys_vm;
        find_driver();
        break;
    }
}

/**
 * @brief The DOS driver's procedure called in the current VM, nested.
 * @param ax what (1 the mouse in the window, 2, 3 the screen)
 * @param b the mouse's state for 1
 */
static void call_driver(vu32 ax, const struct box *b)
{
    struct client_regs saved, *c;
    struct vregs r;
    vregs_clear(&r);
    r.edi = (vu32)&saved;
    vmm_save_client_state(&r);
    vregs_clear(&r);
    vmm_get_cur_vm(&r);
    c = (struct client_regs *)CB_CLIENT(r.ebx);
    vregs_clear(&r);
    vmm_begin_nest_v86_exec(&r);
    c->eax = ax;
    if (b) {
        c->ebx = b->xy >> 16;
        c->ecx = b->xy & 0xFFFF;
        c->edx = b->buttons;
        c->esi = b->what;
    }
    if (ax != 1) {                      /* (these two end with IRET) */
        vregs_clear(&r);
        r.eax = c->eflags & 0xFFFF;
        vmm_simulate_push(&r);
    }
    vregs_clear(&r);
    r.ecx = callout >> 16;
    r.edx = callout & 0xFFFF;
    vmm_simulate_far_call(&r);
    vregs_clear(&r);
    vmm_resume_exec(&r);
    vregs_clear(&r);
    vmm_end_nest_exec(&r);
    vregs_clear(&r);
    r.esi = (vu32)&saved;
    vmm_restore_client_state(&r);
}

/** @brief The event in the VM (EBX): its driver is told. */
void __cdecl vmd_event(struct vregs *r)
{
    struct box *b = &boxes[CB_VMID(r->ebx) % NVMS], now = *b;
    b->queued = b->told = b->screen = 0;
    b->what = 0;
    r->eflags &= ~VF_CF;
    if (!callout) return;
    if (now.screen) call_driver(now.screen, NULL);
    if (now.told) call_driver(1, &now);
}

/** @brief Has vmd_event called in the VM vm, once it has interrupts on. */
static void queue(vu32 vm)
{
    struct box *b = &boxes[CB_VMID(vm) % NVMS];
    struct vregs s;
    if (b->queued) return;
    b->queued = 1;
    vregs_clear(&s);
    s.eax = 0x00400000;                 /* Time_Crit_Pty_Boost */
    s.ebx = vm;
    s.ecx = 0x09;                       /* PEF_Wait_For_STI, PEF_Always_Sched */
    s.esi = (vu32)vmd_ev;
    vmm_call_priority_vm_event(&s);
}

/** @brief The box vm goes to the full screen (3) or leaves it (2). */
static void screen(vu32 vm, int how)
{
    if (!callout || !vm || vm == sys_vm) return;
    boxes[CB_VMID(vm) % NVMS].screen = how;
    queue(vm);
}

/** @brief Asks the DOS mouse driver for its address (Device_Init, in the
 *         System VM). */
static void find_driver(void)
{
    struct client_regs saved, *c;
    struct vregs r;
    vregs_clear(&r);
    r.edi = (vu32)&saved;
    vmm_save_client_state(&r);
    vregs_clear(&r);
    vmm_get_cur_vm(&r);
    c = (struct client_regs *)CB_CLIENT(r.ebx);
    vregs_clear(&r);
    vmm_begin_nest_v86_exec(&r);
    c->eax = 0x1607;
    c->ebx = 0x000C;
    c->ecx = 1;
    vregs_clear(&r);
    r.eax = 0x2F;
    vmm_exec_int(&r);
    if (!(c->eax & 0xFFFF)) callout = (vu32)c->ds << 16 | (c->esi & 0xFFFF);
    vregs_clear(&r);
    vmm_end_nest_exec(&r);
    vregs_clear(&r);
    r.esi = (vu32)&saved;
    vmm_restore_client_state(&r);
}

/* the PM (and V86) API */
void __cdecl vmd_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    switch (c->eax & 0xFFFF) {
    case 0x0000:                            /* version */
        c->eax = (c->eax & 0xFFFF0000u) | 0x0300;
        c->eflags &= ~VF_CF;
        return;
    case 0x0001: {                          /* the mouse over VM EBX's window */
        /* ECX the buttons, what happened in the high word; EDI y, x in the
         * high word. (3.1's forgets what happened before when the VM has not
         * taken it yet: a click could be lost) */
        struct box *b = &boxes[CB_VMID(c->ebx) % NVMS];
        if (r->ebx != sys_vm || !callout || !c->ebx || c->ebx == sys_vm) { c->eflags |= VF_CF; return; }
        b->buttons = c->ecx & 7;
        b->what |= c->ecx >> 16;
        b->xy = c->edi;
        b->told = 1;
        queue(c->ebx);
        c->eflags &= ~VF_CF;
        return;
    }
    case 0x0002:                            /* does a DOS driver take it? */
        if (r->ebx != sys_vm || !callout) c->eflags |= VF_CF;
        else c->eflags &= ~VF_CF;
        return;
    case 0x0100:                            /* MOUSE.DRV's: fails under Windows 3.1 too */
    default:
        c->eflags |= VF_CF;
        return;
    }
}
