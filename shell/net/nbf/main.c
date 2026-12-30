/**
 * @file main.c
 * @brief NETBEUI.EXE: loading. NET START runs it after PROTMAN and the card's driver, before
 * they are bound together:
 *   NETBEUI        stays resident; it cannot be unloaded: PROTMAN knows it for good
 * Exit codes: 0; 1 there is no PROTMAN; 2 PROTOCOL.INI has no [NETBEUI] with a DRIVERNAME= and
 * BINDINGS=; 3 all is bound already; 4 it is there already. With /U: 5 it is not there, 6 it is
 */
#include <dos.h>
#include <i86.h>
#include <stdlib.h>
#include <string.h>
#include "nbf.h"

extern unsigned _WCNEAR _STACKTOP;

/** @brief NDISHLP.SYS, if it is there, is said to be taken (its function 7): else Windows for Workgroups'
 * NDIS2SUP.386 finds it free, and calls NDIS.386, which stays away from a redirector in DOS. */
static void claim_helper(void)
{
    static union REGS r;
    static struct SREGS s;
    static u16 q[4];
    static int f;
    if (_dos_open("NDISHLP$", 0, &f)) return;
    q[0] = 0xE96F;
    q[1] = 0x3733;
    segread(&s);
    r.x.ax = 0x4402;
    r.x.bx = f;
    r.x.cx = 8;
    r.x.dx = (u16)q;
    intdosx(&r, &r, &s);
    if (!r.x.cflag && q[1] == 0xEF6F) ((void (__cdecl __far *)(u16, u16, u16, u16))MK_FP(q[3], q[2]))(7, 0, 0, 0);
    _dos_close(f);
}

int main(int argc, char **argv)
{
    static union REGS r;              /* (the stack is not taken for our data segment here) */
    static struct SREGS s;
    int e;
    (void)argv;
    r.x.ax = 0xF001;
    r.x.bx = 0x5731;
    int86(0x2F, &r, &r);
    if (r.x.bx == 0x3136) return argc > 1 ? 6 : 4;
    if (argc > 1) return 5;
    if ((e = mac_register()) != 0) return e;
    claim_helper();
    hook();
    segread(&s);
    s.es = *(u16 far *)MK_FP(_psp, 0x2C);
    r.h.ah = 0x49;
    intdosx(&r, &r, &s);
    segread(&s);
    _dos_keep(0, s.ds - _psp + (_STACKTOP + 15 >> 4));
    return 0;
}
