/**
 * @file vxdi.c
 * @brief VXDI.386, a probe VxD of w16's own (test only): Windows ends for an
 *        error, the way [386Enh] VXDIHow says (tests/diecmp.sh):
 *  1 a division by zero at Device_Init   2 the same VXDIWait ms after the start
 *  3 Fatal_Error_Handler with a text     4 Crash_Cur_VM in the System VM
 *  5 as 2, but while DOS writes          6 as 2, and again at System_Exit
 *  7 as 2, and System_Exit never ends    8 as 3, without a text
 *  9 as 3 at Device_Init
 */
#include "w16vxd.h"
#pragma data_seg("_TEXT", "CODE")

void __cdecl vmm_profile_dec(struct vregs *r);
void __cdecl vmm_time_out(struct vregs *r);
void __cdecl vmm_fatal(struct vregs *r);
void __cdecl vmm_crash(struct vregs *r);
void __cdecl vmm_hook_int(struct vregs *r);
extern vu32 p_timer, p_disk;

static vu32 divide(vu32 by);
#pragma aux divide = "xor edx, edx" "mov eax, 1000h" "div ecx" parm [ecx] value [eax] modify exact [eax edx];
static void on(void);
#pragma aux on = "sti";

static vu32 how;

static void zero(struct vregs *r)
{
    vu32 i;
    for (i = 0; i < sizeof *r / 4; i++) ((vu32 *)r)[i] = 0;
}

static vu32 setting(const char *name, vu32 other)
{
    struct vregs r;
    zero(&r);
    r.eax = other;
    r.edi = (vu32)name;
    vmm_profile_dec(&r);
    return r.eax;
}

static void later(vu32 ms)
{
    struct vregs r;
    zero(&r);
    r.eax = ms;
    r.esi = p_timer;
    vmm_time_out(&r);
}

static void fail(void)
{
    struct vregs r;
    zero(&r);
    switch (how) {
    case 3: case 9: r.esi = (vu32)"VXDI: this is a test.\r\n"; vmm_fatal(&r); return;
    case 8: vmm_fatal(&r); return;
    case 4: vmm_crash(&r); return;
    }
    divide(0);
}

static vu32 now;

void __cdecl vxdi_timer(struct vregs *r)
{
    (void)r;
    now = 1;
    if (how != 5) fail();
}

/** @brief INT 13h in a VM, before the BIOS gets it. */
void __cdecl vxdi_disk(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    if (now && how == 5 && (c->eax >> 8 & 0xFF) == 3) fail();   /* (DOS writes) */
    r->eflags |= VF_CF;                                         /* not ours */
}

void __cdecl vxdi_control(struct vregs *r)
{
    vu32 msg = r->eax;
    if (msg == DEVICE_INIT) {
        how = setting("VXDIHow", 0);
        if (how == 1 || how == 9) fail();
        if (how == 5) {
            struct vregs v;
            zero(&v);
            v.eax = 0x13;
            v.esi = p_disk;
            vmm_hook_int(&v);
        }
    }
    if (msg == INIT_COMPLETE) later(setting("VXDIWait", 8000));
    if (msg == SYSTEM_EXIT) {
        if (how == 6) divide(0);
        if (how == 7) { on(); for (;;) ; }
    }
    r->eflags &= ~VF_CF;
}
