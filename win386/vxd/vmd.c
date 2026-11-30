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
 * UNVERIFIED: at which message Windows 3.1's VMD takes IRQ 12 (w16:
 * Device_Init), serial and bus mice, what the other API functions do.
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
            owner = r->ebx;
        }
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
        break;
    }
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
    case 0x0100:                            /* MOUSE.DRV's: fails under Windows 3.1 too */
    default:
        c->eflags |= VF_CF;
        return;
    }
}
