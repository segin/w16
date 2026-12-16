/**
 * @file w32ut.c
 * @brief W32UT.EXE, a Win32 probe of Win32s's Universal Thunks
 *        (KERNEL32's UTRegister and UTUnRegister; ARCHITECTURE.md 12.22).
 *
 * Photoshop 4.0.1's PSUT32.DLL registers one over PSUT16.DLL; under w16's
 * own Win32s its 16-bit LoadLibrary did not come back. The probe
 * registers one over a 16-bit DLL every Windows 3.1 has loaded (GDI.EXE, a
 * function of it as the UTProc, no UTInit), over one that is not there,
 * twice for the same module, and ends each, and makes a round trip through
 * ITD.DLL (tests/apps/itd.asm: its UTProc fills the buffer with what its
 * initialisation saw, InitTask's answer to it within this process's task
 * included); C:\W32UT.LOG gets each step
 * before it is made and each result with GetLastError.
 */
#include <windows.h>

typedef BOOL (WINAPI *UTREG)(HANDLE, LPSTR, LPSTR, LPSTR, void **, FARPROC, LPVOID);
typedef VOID (WINAPI *UTUNREG)(HANDLE);

/** @brief A line appended to C:\W32UT.LOG. @param s the line */
static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32UT.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    WriteFile(f, "\r\n", 2, &n, NULL);
    CloseHandle(f);
}

/**
 * @brief One registration, logged before and after, then ended.
 * @param reg UTRegister @param unreg UTUnRegister
 * @param h the module @param dll the 16-bit DLL @param proc its UTProc
 * @param keep leave it registered (for the second registration's case)
 */
static void one(UTREG reg, UTUNREG unreg, HANDLE h, const char *dll, const char *proc, int keep)
{
    char b[128];
    void *thunk = 0;
    BOOL r;
    wsprintfA(b, "register %s %s", dll, proc);
    put(b);
    SetLastError(0);
    r = reg(h, (LPSTR)dll, NULL, (LPSTR)proc, &thunk, NULL, NULL);
    wsprintfA(b, "  result %d err=%lu thunk %s", r, GetLastError(), thunk ? "set" : "none");
    put(b);
    if (r && !keep) {
        unreg(h);
        put("  unregistered");
    }
}

/** @brief The Win32 callback ITD.DLL's ITDUT calls back through the thunk:
 *         the buffer marked, dwUser + 100 back. */
static DWORD WINAPI w32ut_cb(LPVOID buf, DWORD user)
{
    char b[64];
    wsprintfA(b, "  callback: user %lu, buffer %s", user, buf ? "given" : "none");
    put(b);
    if (buf)
        ((WORD *)buf)[47] = 0xC0DE;
    return user + 100;
}

void w32utmain(void)
{
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    UTREG reg = k ? (UTREG)GetProcAddress(k, "UTRegister") : 0;
    UTUNREG unreg = k ? (UTUNREG)GetProcAddress(k, "UTUnRegister") : 0;
    HANDLE h = GetModuleHandleA(NULL);
    if (GetProfileIntA("W32UT", "ll", 0)) {
        /* [W32UT] ll=1: only LoadLibraryA of a DLL that is not there (the
           screen at the end shows whether a File Error box came) */
        HMODULE m;
        char b[64];
        put("LoadLibraryA W32UTNL.DLL");
        SetLastError(0);
        m = LoadLibraryA("W32UTNL.DLL");
        wsprintfA(b, "  result %lu err=%lu", (DWORD)m, GetLastError());
        put(b);
        ExitProcess(0);
    }
    put(reg && unreg ? "UTRegister and UTUnRegister found" : "UTRegister or UTUnRegister missing");
    if (reg && unreg) {
        one(reg, unreg, h, "GDI.EXE", "MOVETO", 0);
        {
            /* a round trip: ITD.DLL (tests/apps/itd.asm) registered, its
               ITDUT called through the thunk with a buffer: what it wrote
               there (the registers its initialisation had and InitTask's
               answer to it, inside this Win32s process's task) and
               dwUser + 1 back */
            typedef DWORD (WINAPI *UT32)(LPVOID, DWORD, LPVOID *);
            void *thunk = 0;
            WORD v[48];
            char b[160];
            int k;
            DWORD r;
            put("register ITD.DLL ITDUT, init ITDINIT, a callback");
            r = reg(h, "ITD.DLL", "ITDINIT", "ITDUT", &thunk, (FARPROC)w32ut_cb, NULL);
            wsprintfA(b, "  result %lu err=%lu", r, GetLastError());
            put(b);
            if (r && thunk) {
                for (k = 0; k < 48; k++)
                    v[k] = 0xEEEE;
                r = ((UT32)thunk)(v, 41, NULL);
                wsprintfA(b, "  ITDUT returned %lu, buffer's last word %04X", r, v[47]);
                put(b);
                wsprintfA(b, "  in  ax=%04X bx=%04X cx=%04X dx=%04X si=%04X di=%04X es=%04X",
                          v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
                put(b);
                wsprintfA(b, "  out ax=%04X (InitTask) sp %d bp %d", v[13], (int)(short)v[22], (int)(short)v[23]);
                put(b);
                wsprintfA(b, "  entry ss=%04X sp=%04X bp=%04X ret=%04X:%04X ds=%04X", v[8], v[9], v[10], v[11], v[12], v[7]);
                put(b);
                for (k = 0; k < 24; k += 8) {
                    wsprintfA(b, "  stack+%02X %04X %04X %04X %04X %04X %04X %04X %04X", k * 2, v[24 + k], v[25 + k],
                              v[26 + k], v[27 + k], v[28 + k], v[29 + k], v[30 + k], v[31 + k]);
                    put(b);
                }
                unreg(h);
                put("  unregistered");
            }
        }
        one(reg, unreg, h, "W32UTNO.DLL", "X", 0);
        one(reg, unreg, h, "GDI.EXE", "W32UTNOSUCH", 0);
        one(reg, unreg, h, "GDI.EXE", "MOVETO", 1);
        one(reg, unreg, h, "GDI.EXE", "LINETO", 0);
        unreg(h);
        put("end");
    }
    ExitProcess(0);
}
