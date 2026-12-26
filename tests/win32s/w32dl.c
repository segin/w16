/**
 * @file w32dl.c
 * @brief W32D1.EXE, W32D2.EXE and their DLLs W32DA, W32DB, W32DC: what
 *        Win32s tells DLLs of programs that share them (boot-test case
 *        w32dll, tests/win32s/w32dl.sh; ARCHITECTURE.md 12.22).
 *
 * Both programs import W32DA, which imports W32DB; each loads W32DC too.
 * W32D1 ends after 12 seconds, W32D2 starts at the same time and ends
 * after 6 (W32D2 by returning from its entry). Every DllMain call goes to
 * C:\W32DL.LOG with the program's digit, the DLL's own count (its data is
 * one for both) and a TLS slot taken in the first call of all. Built with
 * PART 0 (program), 'A', 'B' or 'C'.
 */
#include <windows.h>

/** @brief Appends "WHO WHAT p=N a=x b=y" to the log. */
static void line(const char *who, const char *what, DWORD a, DWORD b)
{
    char t[120], n[160];
    DWORD k, i;
    HANDLE f;
    n[0] = 0;
    GetModuleFileNameA(NULL, n, sizeof n);
    for (i = 0; n[i]; i++)
        ;
    wsprintfA(t, "%c: %s %s %lu %lu\r\n", i > 4 ? n[i - 5] : '?', who, what, a, b);
    f = CreateFileA("C:\\W32DL.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, t, lstrlenA(t), &k, NULL);
    CloseHandle(f);
}

#if PART
static int count;
static DWORD slot = 0xFFFFFFFF;

#if PART == 'A'
__declspec(dllimport) int __stdcall fb(void);
__declspec(dllexport) int __stdcall fa(void) { return fb() + 100; }
#elif PART == 'B'
__declspec(dllexport) int __stdcall fb(void) { return (int)TlsGetValue(slot); }
#else
__declspec(dllexport) int __stdcall fc(void) { return count; }
#endif

BOOL WINAPI dll_start(HINSTANCE h, DWORD why, LPVOID res)
{
    static const char me[] = { PART, 0 };
    (void)h;
    if (why == DLL_PROCESS_ATTACH) {
        if (!count++)
            slot = TlsAlloc();
        TlsSetValue(slot, (LPVOID)(count * 10));
        line(me, "attach", count, res ? 1 : 0);
    } else if (why == DLL_PROCESS_DETACH) {
        line(me, "detach", (DWORD)TlsGetValue(slot), res ? 1 : 0);
        count--;
    }
    return TRUE;
}
#else
__declspec(dllimport) int __stdcall fa(void);

void __cdecl start(void)
{
    char n[160];
    DWORD i, t0 = GetTickCount(), span;
    HMODULE c;
    MSG m;
    GetModuleFileNameA(NULL, n, sizeof n);
    for (i = 0; n[i]; i++)
        ;
    span = n[i - 5] == '1' ? 12000 : 6000;
    line("exe", "start", fa(), 0);
    c = LoadLibraryA("W32DC.DLL");
    LoadLibraryA("W32DC.DLL");
    line("exe", "loaded C", c != 0, GetModuleHandleA("W32DB.DLL") != 0);
    while (GetTickCount() - t0 < span) {
        if (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(0);
    }
    line("exe", "free 1", FreeLibrary(c) != 0, 0);
    if (span == 6000) {
        line("exe", "free 2", FreeLibrary(c) != 0, 0);
        line("exe", "C there", GetModuleHandleA("W32DC.DLL") != 0, 0);
    }
    line("exe", "end", fa(), 0);
    if (span == 12000) {
        i = (DWORD)CreateFileA("C:\\W32DL.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        CloseHandle((HANDLE)i);
        ExitProcess(0);
    }
}
#endif
