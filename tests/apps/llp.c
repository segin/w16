/*
 * llp.c - LLP.EXE: LoadLibrary of the DLL WIN.INI's [LLP] dll= names, from a
 * 16-bit program, the handle and the free logged (TK.LOG): whether a DLL
 * loads (its LibMain runs) under w16 outside any Win32 program (Photoshop
 * 4.0.1's PSUT16.DLL, which its Universal Thunk loads under Win32s).
 * With [LLP] inittask=1 it first calls InitTask a second time, with a DLL
 * initialisation's registers (llps.asm), and logs every register back.
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];    /* ax bx cx dx si di es */
extern void __cdecl log_write(const char FAR *buf, WORD len);
extern void __cdecl __far llp_inittask(WORD __far *out);    /* llps.asm */

int __cdecl tmain(void)
{
    char name[128], b[160];
    HINSTANCE h;
    /* (WIN.INI: [windows] run= starts each word as a program of its own) */
    if (GetProfileInt("LLP", "inittask", 0)) {
        /* InitTask a second time, from a task that has made its own: what a
           DLL's start-up gets when it calls it (Photoshop 4.0.1's PSUT16.DLL
           does, and takes its program's path when it succeeds) */
        WORD r[11];
        llp_inittask(r);
        wsprintf(b, "LLP InitTask again: ax=%04X bx=%04X cx=%04X dx=%04X si=%04X di=%04X es=%04X ds=%04X\r\n",
                 r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
        log_write(b, lstrlen(b));
        wsprintf(b, "LLP  flags=%04X sp%+d bp%+d\r\n", r[8] & 0x0FD5, (int)r[9], (int)r[10]);
        log_write(b, lstrlen(b));
    }
    GetProfileString("LLP", "dll", "", name, sizeof name);
    wsprintf(b, "LLP loading %s\r\n", (LPSTR)name);
    log_write(b, lstrlen(b));
    h = LoadLibrary(name);
    wsprintf(b, "LLP %s: %u\r\n", (LPSTR)name, (UINT)h);
    log_write(b, lstrlen(b));
    if ((UINT)h >= 32) {
        FreeLibrary(h);
        log_write("LLP freed\r\n", 11);
    }
    return 0;
}
