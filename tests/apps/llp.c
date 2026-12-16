/*
 * llp.c - LLP.EXE: LoadLibrary of the DLL WIN.INI's [LLP] dll= names, from a
 * 16-bit program, the handle and the free logged (TK.LOG): whether a DLL
 * loads (its LibMain runs) under w16 outside any Win32 program (Photoshop
 * 4.0.1's PSUT16.DLL, which its Universal Thunk loads under Win32s).
 * With [LLP] itd=1 it loads ITD.DLL (tests/apps/itd.asm) and logs what
 * InitTask answered that DLL's initialisation.
 * With [LLP] inittask=1 it first calls InitTask a second time, with a DLL
 * caller's registers (llps.asm), and logs every register back.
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
        wsprintf(b, "LLP  flags=%04X sp %d bp %d\r\n", r[8] & 0x0FD5, (int)r[9], (int)r[10]);
        log_write(b, lstrlen(b));
    }
    if (GetProfileInt("LLP", "itd", 0)) {
        /* ITD.DLL (tests/apps/itd.asm): InitTask from its initialisation */
        HINSTANCE hd = LoadLibrary("ITD.DLL");
        void (FAR PASCAL *get)(WORD FAR *) = 0;
        WORD v[48];
        int k;
        wsprintf(b, "LLP ITD.DLL: %u\r\n", (UINT)hd);
        log_write(b, lstrlen(b));
        if ((UINT)hd >= 32)
            get = (void (FAR PASCAL *)(WORD FAR *))GetProcAddress(hd, "ITDGET");
        if (get) {
            get(v);
            wsprintf(b, "ITD in  ax=%04X bx=%04X cx=%04X dx=%04X si=%04X di=%04X es=%04X ds=%04X ss=%04X\r\n",
                     v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
            log_write(b, lstrlen(b));
            wsprintf(b, "ITD out ax=%04X bx=%04X cx=%04X dx=%04X si=%04X di=%04X es=%04X ds=%04X\r\n",
                     v[13], v[14], v[15], v[16], v[17], v[18], v[19], v[20]);
            log_write(b, lstrlen(b));
            wsprintf(b, "ITD flags=%04X sp %d bp %d\r\n", v[21] & 0x0FD5, (int)v[22], (int)v[23]);
            log_write(b, lstrlen(b));
            for (k = 0; k < 24; k += 8) {
                wsprintf(b, "ITD stack+%02X %04X %04X %04X %04X %04X %04X %04X %04X\r\n", k * 2,
                         v[24 + k], v[25 + k], v[26 + k], v[27 + k], v[28 + k], v[29 + k], v[30 + k], v[31 + k]);
                log_write(b, lstrlen(b));
            }
            wsprintf(b, "ITD entry sp=%04X bp=%04X ret=%04X:%04X\r\n", v[9], v[10], v[11], v[12]);
            log_write(b, lstrlen(b));
        }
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
