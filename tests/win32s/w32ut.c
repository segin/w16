/**
 * @file w32ut.c
 * @brief W32UT.EXE, a Win32 probe of Win32s's Universal Thunks
 *        (KERNEL32's UTRegister and UTUnRegister; ARCHITECTURE.md 12.22).
 *
 * Photoshop 4.0.1's PSUT32.DLL registers one over PSUT16.DLL; under w16's
 * own Win32s its 16-bit LoadLibrary did not come back. The probe
 * registers one over 16-bit DLLs every Windows 3.1 has (TOOLHELP.DLL, a
 * function of it as the UTProc, no UTInit), over one that is not there,
 * twice for the same module, and ends each; C:\W32UT.LOG gets each step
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

void w32utmain(void)
{
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    UTREG reg = k ? (UTREG)GetProcAddress(k, "UTRegister") : 0;
    UTUNREG unreg = k ? (UTUNREG)GetProcAddress(k, "UTUnRegister") : 0;
    HANDLE h = GetModuleHandleA(NULL);
    put(reg && unreg ? "UTRegister and UTUnRegister found" : "UTRegister or UTUnRegister missing");
    if (reg && unreg) {
        one(reg, unreg, h, "TOOLHELP.DLL", "TASKFIRST", 0);
        one(reg, unreg, h, "W32UTNO.DLL", "X", 0);
        one(reg, unreg, h, "TOOLHELP.DLL", "W32UTNOSUCH", 0);
        one(reg, unreg, h, "TOOLHELP.DLL", "TASKFIRST", 1);
        one(reg, unreg, h, "TOOLHELP.DLL", "TASKNEXT", 0);
        unreg(h);
        put("end");
    }
    ExitProcess(0);
}
