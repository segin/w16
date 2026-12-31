/**
 * @file main.c
 * @brief NETRDR.EXE: loading and unloading. NET START runs it:
 *   NETRDR /N:COMPUTER /G:WORKGROUP    stays resident; NETFULL, the large one, also /R:DIRECTORY
 *                                      (/D: not over IPX, but where NetBIOS is there for it)
 *   NETRDR /U                          ends the one that is there
 * Exit codes: 0 done; 1 no NetBIOS and no IPX; 2 this DOS; 3 there is one already; 4 the name is
 * on the network already; 5 none is there; 6 a program loaded later has its interrupts.
 */
#include <dos.h>
#include <i86.h>
#include <stdlib.h>
#include <string.h>
#include "rdr.h"

extern unsigned _WCNEAR _curbrk;         /* the end of the program's data */

static void copy(char *to, const char *from, int size)
{
    int i;
    for (i = 0; i < size - 1 && from[i]; i++) to[i] = from[i] >= 'a' && from[i] <= 'z' ? from[i] - 32 : from[i];
}

/** @brief The program segment of a w16 redirector that is loaded, or 0 */
static u16 loaded(void)
{
    union REGS r;
    r.x.ax = 0x1187;
    r.x.cx = 0x5716;
    r.x.bx = 0;
    int86(0x2F, &r, &r);
    return r.x.ax == 0x5716 ? r.x.bx : 0;
}

/** @brief Finds IFSHLP.SYS (its IOCTL: E970h, 3734h, answered with another number and an address). */
static void find_helper(void)
{
    static struct { u16 a, b; void far *entry; } q = { 0xE970, 0x3734, 0 };
    union REGS r;
    struct SREGS s;
    int f;
    if (_dos_open("IFS$HLP$", 0, &f)) return;
    segread(&s);
    r.x.ax = 0x4402;
    r.x.bx = f;
    r.x.cx = 8;
    r.x.dx = (unsigned)&q;
    intdosx(&r, &r, &s);
    if (!r.x.cflag && q.a == 0x3734 && q.b == 0xEF70) helper = q.entry;
    _dos_close(f);
}

static int ask_end(void)
{
    union REGS r;
    struct SREGS s;
    u16 psp = loaded();
    if (!psp) return 5;
    r.x.ax = 0x1187;
    r.x.cx = 0x5716;
    r.x.bx = 1;
    int86(0x2F, &r, &r);
    if (!r.x.bx) return 6;
    segread(&s);
    s.es = psp;
    r.h.ah = 0x49;
    intdosx(&r, &r, &s);
    return 0;
}

int main(int argc, char **argv)
{
    int i, e, direct_no = 0;
    union REGS r;
    struct SREGS s;
    for (i = 1; i < argc; i++)
        switch (argv[i][0] == '/' ? argv[i][1] | 32 : 0) {
        case 'n': copy(my_name, argv[i] + 3, 16); break;
        case 'g': copy(my_group, argv[i] + 3, 16); break;
#ifdef FULL
        case 'r': copy(my_root, argv[i] + 3, 80); break;
#endif
        case 'd': direct_no = 1; break;
        case 'u': return ask_end();
        }
    if (loaded()) return 3;
    if (dos_start()) return 2;
    if (!direct_no) ipx_start();
    if ((e = nb_start()) != 0 && (e == 52 || !ipx_there)) { ipx_stop(); return e == 52 ? 4 : 1; }
    find_helper();
    if (helper) call_helper(6);
    hook();
#ifdef FULL
    mail_start();
#endif
    segread(&s);
    s.es = *(u16 far *)MK_FP(_psp, 0x2C);       /* the environment */
    r.h.ah = 0x49;
    intdosx(&r, &r, &s);
    _dos_keep(0, s.ds - _psp + (_curbrk + 15 >> 4));
    return 0;
}
