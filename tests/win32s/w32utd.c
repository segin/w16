/**
 * @file w32utd.c
 * @brief W32UTD.DLL, a Win32 DLL for W32UT (tests/win32s/w32ut.c): it
 *        registers a Universal Thunk of its own over ITD.DLL, so that W32UT
 *        can free it without UTUnRegister and see whether Win32s ended the
 *        registration (and freed ITD.DLL) when the DLL went.
 */
#include <windows.h>

typedef BOOL (WINAPI *UTREG)(HANDLE, LPSTR, LPSTR, LPSTR, void **, FARPROC, LPVOID);

static HINSTANCE self;
static void *thunk;

/** @brief The DLL's entry point: its instance kept. @return TRUE */
BOOL WINAPI w32utd_main(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH)
        self = h;
    return TRUE;
}

/**
 * @brief Registers ITD.DLL's ITDXL with its UTInit ITDINIT for this DLL.
 * @return UTRegister's answer, GetLastError's in the high word
 */
DWORD WINAPI W32UTDReg(void)
{
    UTREG reg = (UTREG)GetProcAddress(GetModuleHandleA("KERNEL32"), "UTRegister");
    BOOL r;
    if (!reg)
        return 0xFFFF;
    SetLastError(0);
    r = reg(self, "ITD.DLL", "ITDINIT", "ITDXL", &thunk, NULL, NULL);
    return (DWORD)r | (GetLastError() << 16);
}
