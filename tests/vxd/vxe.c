/**
 * @file vxe.c
 * @brief VXE.386, a probe VxD of w16's own (test only): what a device is
 *        told when it asks DOS its version through Exec_VxD_Int, as
 *        Windows for Workgroups 3.11's SERVER does at Init_Complete
 *        (under w16's WIN386 on TD-DOS 4.00 it then refuses with "you
 *        need version 5.0 or higher"; under Windows for Workgroups' own
 *        WIN386 the same session shows no such message).
 *
 * At Device_Init and at Init_Complete: INT 21h AX=3000h and AX=3306h
 * through Exec_VxD_Int, each line on COM1 starting "VXE ": the message,
 * the call, and EAX, EBX, ECX, EDX and the flags back. Black box: the
 * registers only.
 *
 * Observed (stock WfW 3.11 with networking on TD-DOS 4.00, 2026-12-16):
 * under Windows for Workgroups' WIN386 and under w16's alike, AX=3000h
 * gives EAX 00000004 (4.00), EBX 0000FF00, and AX=3306h EAX 000033FF
 * (not supported); the flags differ (Windows': ZF and PF set). SERVER is
 * told the same DOS version under both.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

void __cdecl vxe_int21(struct vregs *r);    /* vxeddb.asm: Exec_VxD_Int 21h */

/** @brief One character to COM1 (waiting for its transmitter). @param c it */
static void putc_(int c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
/** @brief A string to COM1. @param s it */
static void puts_(const char *s) { while (*s) putc_(*s++); }
/** @brief A value in hex. @param v it @param n its digits */
static void hex(vu32 v, int n)
{
    while (n--) putc_("0123456789ABCDEF"[(v >> (n * 4)) & 15]);
}

/**
 * @brief One INT 21h through Exec_VxD_Int, written out.
 * @param msg the control message it is made at
 * @param ax its AX
 */
static void one(vu32 msg, vu32 ax)
{
    struct vregs r;
    vu32 i;
    for (i = 0; i < sizeof r / 4; i++)
        ((vu32 *)&r)[i] = 0;
    r.eax = ax;
    vxe_int21(&r);
    puts_("VXE msg ");
    hex(msg, 2);
    puts_(" ax=");
    hex(ax, 4);
    puts_(" -> eax ");
    hex(r.eax, 8);
    puts_(" ebx ");
    hex(r.ebx, 8);
    puts_(" ecx ");
    hex(r.ecx, 8);
    puts_(" edx ");
    hex(r.edx, 8);
    puts_(" fl ");
    hex(r.eflags & 0x8D5, 4);
    puts_("\r\n");
}

/**
 * @brief The control procedure: the two calls at Device_Init and
 *        Init_Complete; every message succeeds.
 * @param r the registers (EAX the message)
 */
void __cdecl vxe_control(struct vregs *r)
{
    vu32 msg = r->eax;
    if (msg == DEVICE_INIT || msg == INIT_COMPLETE) {
        one(msg, 0x3000);
        one(msg, 0x3306);
    }
    r->eflags &= ~VF_CF;
}
