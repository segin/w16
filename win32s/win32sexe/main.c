/*
 * main.c - w16's WIN32S.EXE (module W32SXXXX, ARCHITECTURE.md 12.20-12.21).
 *
 * Role observed on Windows 3.1 with Win32s 1.30c (ARCHITECTURE.md 9.8,
 * 12.20; kernel/loader.c, kernel/module.c, kernel/task.c, kernel/resource.c;
 * probes TK43, TK80, TK81, TK87):
 *
 * - When WinExec starts a PE file, KERNEL loads W32SYS.DLL and calls its
 *   ordinal 3 entry with the program name, command tail and nCmdShow.
 * - W32SYS.DLL launches WIN32S.EXE via LoadModule, creating one 16-bit
 *   task per running Win32 program.
 * - WIN32S.EXE's NE module name is W32SXXXX (set in win32s.lnk). KERNEL
 *   copies that name into TDB:F2h (which WIN32S16.DLL reads via ES left
 *   by GetExePtr(hInstance)). Once a Win32 program starts, Win32s rewrites
 *   the module table's file path (OFSTRUCT at offset 0Ah) to the Win32
 *   executable's path; because the module name is W32SXXXX (not WIN32S)
 *   and the path is no longer WIN32S.EXE, the next LoadModule loads a
 *   fresh copy of WIN32S.EXE as its own module (giving each Win32 program
 *   its own hModule, hInstance, hTask and USER window-class namespace).
 * - W32SYS.DLL passes LoadModule an lpCmdShow block of 8 words (16 bytes):
 *   { 2, nCmdShow, w0, w1, w2, w3, w4, w5 }. KERNEL copies all 16 bytes
 *   into the task's PDB first FCB (PDB:5Ch-6Bh). W32SKRNL loads the word
 *   at PDB:62h (w1) as a selector. This program must never overwrite
 *   PDB:5Ch-6Bh.
 * - Win32s installs an RT_ICON resource handler on WIN32S.EXE's module
 *   that fills an AllocResource block with the Win32 icon and chains to
 *   the previous handler (USER.357, LoadDIBIconHandler). win32s.rc gives
 *   the module an RT_ICON resource so that type entry exists in the NE
 *   resource table and receives LoadDIBIconHandler.
 *
 * This first clean-room version implements only the task host shell backed
 * by those observations, with every unobserved detail marked UNVERIFIED.
 */
#include <windows.h>

/*
 * The 16-byte LoadModule lpCmdShow block copied by KERNEL into the task's
 * PDB first FCB (PDB:5Ch-6Bh). All fields are WORD so there is no padding.
 *
 *   count    (PDB:5Ch): 2 (standard LoadModule nCmdShow pair marker)
 *   cmd_show (PDB:5Eh): nCmdShow passed to WinExec / LoadModule
 *   priv[0]  (PDB:60h): Win32s private word 0 (UNVERIFIED meaning)
 *   priv[1]  (PDB:62h): selector loaded by W32SKRNL (ARCHITECTURE.md 12.20)
 *   priv[2..5] (PDB:64h-6Bh): Win32s private words 2..5 (UNVERIFIED meaning)
 */
typedef struct {
    WORD count;
    WORD cmd_show;
    WORD priv[6];
} W32S_PDB_BLOCK;

/*
 * Read PDB:5Ch-6Bh without modifying it, and check whether it looks like a
 * W32SYS.DLL launch block (count == 2 and PDB:62h is a readable selector
 * other than 0 or 2020h, DOS's blank FCB filler).
 *
 * UNVERIFIED: how Microsoft's WIN32S.EXE itself distinguishes a W32SYS.DLL
 * launch from a direct user invocation (e.g., whether it checks a signature
 * in priv[0..5], validates the selector at PDB:62h, or inspects the command
 * line). Settled by running a logging stand-in WIN32S.EXE under Win32s 1.30c
 * (dumping PDB:5Ch-6Bh, the command tail, and the block at PDB:62h) and by
 * running Microsoft's WIN32S.EXE directly from Program Manager.
 */
static BOOL read_w32sys_block(WORD hPDB, W32S_PDB_BLOCK *out)
{
    const WORD FAR *src;
    WORD sel;
    int i;

    if (!hPDB)
        return FALSE;

    src = (const WORD FAR *)MAKELP(hPDB, 0x5C);
    if (IsBadReadPtr(src, sizeof(*out)))
        return FALSE;

    out->count = src[0];
    out->cmd_show = src[1];
    for (i = 0; i < 6; i++)
        out->priv[i] = src[2 + i];

    sel = out->priv[1];
    if (out->count != 2 || sel == 0 || sel == 0x2020)
        return FALSE;
    if (IsBadReadPtr(MAKELP(sel, 0), 1))
        return FALSE;

    return TRUE;
}

int FAR PASCAL W32sMain(HINSTANCE hInst, HINSTANCE hPrev, WORD hPDB,
                        LPSTR lpCmdLine, int nCmdShow);

int FAR PASCAL W32sMain(HINSTANCE hInst, HINSTANCE hPrev, WORD hPDB,
                        LPSTR lpCmdLine, int nCmdShow)
{
    W32S_PDB_BLOCK pdb;

    /* Kept in the signature for the WIN32S16 handoff once observed. */
    (void)hInst;
    (void)hPrev;
    (void)lpCmdLine;
    (void)nCmdShow;

    if (!read_w32sys_block(hPDB, &pdb)) {
        /*
         * UNVERIFIED: what Microsoft's WIN32S.EXE does when launched
         * directly by a user (without W32SYS.DLL's block in PDB:60h-6Bh):
         * whether it exits silently or shows an error dialog, and what
         * exit code it returns. Settled by running WIN32S.EXE directly on
         * Windows 3.1 with Win32s 1.30c and watching USER/KERNEL calls
         * with [w16] trace=.
         */
        MessageBox((HWND)0,
                   "This program is started by w16 to run Win32 programs.",
                   "w16",
                   MB_OK | MB_ICONSTOP);
        return 1;
    }

    /*
     * UNVERIFIED: handoff into WIN32S16.DLL (or W32SYS.DLL) to run the
     * Win32 program on this task. None of the following has been observed
     * yet, so nothing is invented here:
     *
     * 1. Which DLL is imported statically or loaded dynamically
     *    (WIN32S16.DLL, W32SYS.DLL, or another) and which export ordinal
     *    or name is called.
     * 2. Calling convention and arguments passed to that entry point
     *    (raw pre-InitTask registers, hInstance/hPrev/lpCmdLine/nCmdShow,
     *    hPDB, or PDB:62h), and whether InitTask/WaitEvent/InitApp happen
     *    inside WIN32S16.DLL instead of start.asm (see handover note on
     *    WIN32S16 calling KERNEL.91).
     * 3. Whether WIN32S.EXE itself or WIN32S16.DLL rewrites the module
     *    table's OFSTRUCT path (and resident name) and installs the
     *    RT_ICON resource handler via SetResourceHandler.
     * 4. Meaning of the other five words in PDB:60h-6Bh (priv[0],
     *    priv[2..5]) and the structure at the selector PDB:62h (priv[1]).
     * 5. Whether the call returns a process exit code for INT 21h AH=4Ch
     *    or terminates the task directly.
     *
     * Settled by tracing W32SXXXX and WIN32S16 with [w16] trace= /
     * tracefrom= / traceret= / modmap=1 / int21log=1 on Windows 3.1 with
     * Win32s 1.30c (with w16's KRNL386 dropped in), plus a logging
     * stand-in WIN32S.EXE and TOOLHELP / VXY snapshots.
     */
    OutputDebugString("w16 WIN32S.EXE: WIN32S16 handoff not yet observed\r\n");
    return 1;
}
