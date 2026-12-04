/*
 * tk88.c - the processor and the coprocessor as Windows reports them,
 * black-box. Run as the shell (tests/cpuflags.sh, on DOSBox-X's 386, 486,
 * Pentium, Pentium Pro, with and without a coprocessor, and under QEMU),
 * in Standard and 386 Enhanced mode; writes TK.LOG:
 *  - GetWinFlags (KERNEL.132) and __WINFLAGS (KERNEL.178, the constant's
 *    offset);
 *  - DPMI 0400h (version, flags, processor type in CL, PIC bases) and
 *    DPMI 0E00h (the coprocessor's status, DPMI 1.0; 386 Enhanced mode
 *    only) from the host;
 *  - INT 2Fh 1600h (which Windows mode);
 *  - the BIOS equipment word's coprocessor bit (0040:0010h bit 1);
 *  - what the processor itself answers: whether EFLAGS.AC and EFLAGS.ID
 *    can be changed, and CPUID 1's family. These describe the emulated
 *    machine, the same for both runs being compared.
 * Every value is an OBS line, compared with Windows 3.1's on the same
 * machine by the script; there is no reference table (it depends on the
 * machine).
 */
#include <windows.h>

#define TK_REF "tk88ref.h"
#include "tklog.h"

extern void __cdecl __far k88_int31(WORD __far *regs);
extern void __cdecl __far k88_cpu(WORD __far *out);

WORD int2f_1600(void);
#pragma aux int2f_1600 = "mov ax, 1600h" "int 2Fh" value [ax] modify [bx cx dx];

int __cdecl tmain(void)
{
    DWORD f = GetWinFlags();
    HMODULE hk = GetModuleHandle("KERNEL");
    FARPROC wf = GetProcAddress(hk, MAKEINTRESOURCE(178));      /* __WINFLAGS */
    FARPROC b40 = GetProcAddress(hk, MAKEINTRESOURCE(193));     /* __0040H */
    WORD r[5], c[4];
    out("TK88 start\r\n");
    obs("GetWinFlags", (WORD)f);
    obs("GetWinFlags high", HIWORD(f));
    obs("__WINFLAGS", OFFSETOF(wf));
    r[0] = 0x0400; r[1] = r[2] = r[3] = 0;
    k88_int31(r);
    obs("DPMI 0400h carry", r[4] & 1);
    obs("DPMI 0400h AX", r[0]);
    obs("DPMI 0400h BX", r[1]);
    obs("DPMI 0400h CL", r[2] & 0xFF);
    obs("DPMI 0400h DX", r[3]);
    if (f & WF_ENHANCED) {
        /* (not under DOSX: any function it does not have, 0E00h among
           them, ends Windows with "Insufficient extended memory")*/
        r[0] = 0x0E00; r[1] = r[2] = r[3] = 0;
        k88_int31(r);
        obs("DPMI 0E00h carry", r[4] & 1);
        obs("DPMI 0E00h AX", (r[4] & 1) ? 0 : r[0]);
    }
    obs("INT 2Fh 1600h AX", int2f_1600());
    if (b40)
        obs("BIOS equipment 80x87", (*(WORD FAR *)MAKELP(OFFSETOF(b40), 0x10) >> 1) & 1);
    k88_cpu(c);
    obs("cpu AC", c[0]);
    obs("cpu ID", c[1]);
    obs("cpu family", c[2]);
    obs("cpu extended family", c[3]);
    out("TK88 done\r\n");
    return 0;
}
