/*
 * w32all.c - W32ALL.EXE, a Win32 probe for Win32s (ARCHITECTURE.md 12.23):
 * every stdcall function of KERNEL32, USER32 and GDI32 that OpenWatcom's
 * import libraries name (tools/mkw32all.py: w32allfn.h; not those that end,
 * block or reset the probe), looked up with GetProcAddress and called once
 * under an exception frame of its own: each pointer argument (OpenWatcom's
 * headers) a zeroed 64 KB buffer, every other argument 0. Each call is
 * announced on QEMU's debug console (port E9h) as "W32ALL fn DLL.NAME",
 * with [w32all] con=1 in WIN.INI (QEMU only: port E9h is QEMU's), so
 * that the gdb tracer (tools/gdbtrace.py --dispatch-quick) can name
 * the Win32s dispatcher index each one reaches. C:\W32ALL.LOG gets, for
 * each function, "absent" or its result, the exception code (0: none) and
 * its last error (GetLastError; 78h, call not implemented: a stub);
 * C:\W32ALL.END when done. [w32all] from= in WIN.INI (an index) starts
 * further on, after a function hung.
 * Built by tests/win32s/w32allrun.sh: wcc386 -bt=nt -zl -ecc, nasm, wlink.
 */
#include <windows.h>

typedef struct { const char *dll, *name; DWORD nbytes, ptrs; } fn_t;
static const fn_t fns[] = {
#include "w32allfn.h"
    { 0, 0, 0, 0 }
};
/* every pointer argument's: VirtualAlloc'd (as a 64 KB static array in the
   image's uninitialised data the probe ended silently at its first
   function, on 3.1's Win32s too) */
static BYTE *buf;
#define BUFSIZE 0x10000

extern DWORD x_resume, x_esp, x_ebp;
DWORD __cdecl call_args(void *f, DWORD nbytes, DWORD *args);
DWORD __cdecl call_plain(void *f, DWORD nbytes, DWORD *args);
static int use_seh;                     /* [w32all] seh=0: no exception frame of its own */
void __cdecl con_out(int c);
static DWORD x_code;
static HANDLE lf;
static int use_con;                     /* [w32all] con=1: under the tracer */

EXCEPTION_DISPOSITION __cdecl handler(EXCEPTION_RECORD *er, void *frame,
                                      CONTEXT *cx, void *dc)
{
    (void)frame; (void)dc;
    x_code = er->ExceptionCode;
    cx->Eip = x_resume;
    cx->Esp = x_esp;
    cx->Ebp = x_ebp;
    return ExceptionContinueExecution;
}

static void put(const char *s);
static void hex(DWORD v);

/* an exception nobody took: what and where, before Win32s ends the
   program (it ended silently at the first function; this says why) */
static LONG __stdcall last_filter(EXCEPTION_POINTERS *xp)
{
    put("\r\nUNHANDLED ");
    hex(xp->ExceptionRecord->ExceptionCode);
    hex((DWORD)xp->ExceptionRecord->ExceptionAddress);
    hex(xp->ContextRecord->Eip);
    hex(xp->ContextRecord->Esp);
    hex(xp->ContextRecord->Ebp);
    hex(xp->ExceptionRecord->NumberParameters ? xp->ExceptionRecord->ExceptionInformation[0] : 0);
    hex(xp->ExceptionRecord->NumberParameters > 1 ? xp->ExceptionRecord->ExceptionInformation[1] : 0);
    put("\r\n");
    return EXCEPTION_EXECUTE_HANDLER;
}

static void con(const char *s)
{
    if (!use_con)
        return;
    while (*s)
        con_out(*s++);
}

/* [w32all] skip=: table indexes (decimal, comma-separated) not called,
   those that hang or end the session (as KERNEL32.UnhandledExceptionFilter) */
static char skip[512];
static int skipped(int i)
{
    const char *p = skip;
    while (*p) {
        int v = 0;
        while (*p >= '0' && *p <= '9')
            v = v * 10 + (*p++ - '0');
        if (v == i && p > skip && p[-1] >= '0' && p[-1] <= '9')
            return 1;
        while (*p && (*p < '0' || *p > '9'))
            p++;
    }
    return 0;
}

static void put(const char *s)
{
    DWORD n;
    WriteFile(lf, s, lstrlenA(s), &n, NULL);
}

static void hex(DWORD v)
{
    char b[10];
    int i;
    for (i = 7; i >= 0; i--, v >>= 4)
        b[i] = "0123456789ABCDEF"[v & 15];
    b[8] = ' ';
    b[9] = 0;
    put(b);
}

void __cdecl w32allmain(void)
{
    int i, from = GetProfileIntA("w32all", "from", 0);
    int to = GetProfileIntA("w32all", "to", 0);     /* [w32all] to=: stop before it */
    DWORD n, e = 0;
    use_con = GetProfileIntA("w32all", "con", 0);
    use_seh = GetProfileIntA("w32all", "seh", 1);
    buf = (BYTE *)VirtualAlloc(NULL, BUFSIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    SetUnhandledExceptionFilter(last_filter);
    lf = CreateFileA("C:\\W32ALL.LOG", GENERIC_WRITE, 0, NULL,
                     from ? OPEN_ALWAYS : CREATE_ALWAYS, 0, NULL);
    SetFilePointer(lf, 0, NULL, FILE_END);
    /* the import table's GetCurrentThread (the loader's), GetProcAddress's,
       and a direct call */
    put("IMPORT ");
    hex((DWORD)&GetCurrentThread);
    put("GPA ");
    hex((DWORD)GetProcAddress(GetModuleHandleA("KERNEL32"), "GetCurrentThread"));
    put("CALL ");
    hex((DWORD)GetCurrentThread());
    put("BUF ");
    hex((DWORD)buf);
    put("\r\n");
    GetProfileStringA("w32all", "skip", "", skip, sizeof skip);
    for (i = from; fns[i].dll && (!to || i < to); i++) {
        HMODULE h = GetModuleHandleA(fns[i].dll);
        FARPROC f;
        DWORD r;
        if (!h)
            h = LoadLibraryA(fns[i].dll);
        f = h ? GetProcAddress(h, fns[i].name) : NULL;
        if (skipped(i))
            continue;
        hex(i);
        put(fns[i].dll);
        put(".");
        put(fns[i].name);
        put(" ");
        if (!f) {
            put("absent\r\n");
            continue;
        }
        con("W32ALL fn ");
        con(fns[i].dll);
        con(".");
        con(fns[i].name);
        con("\n");
        {
            DWORD args[32], k;
            for (k = 0; k < BUFSIZE; k++)
                buf[k] = 0;
            for (k = 0; k < 32; k++)
                args[k] = (fns[i].ptrs >> k & 1) ? (DWORD)buf : 0;
            x_code = 0;
            put("["); FlushFileBuffers(lf);
            SetLastError(0);  /* (the call between [ and ]; on the disk before it, so a hang leaves the whole line) */
            r = fns[i].nbytes <= sizeof args ?
                (use_seh ? call_args : call_plain)((void *)f, fns[i].nbytes, args) : 0;
            e = GetLastError();     /* (first, before put's WriteFile) */
            put("] ");
        }
        hex(r);
        hex(x_code);
        hex(e);                     /* its last error: 78h, call not implemented, marks a stub */
        put("\r\n");
    }
    con("W32ALL done\n");
    CloseHandle(lf);
    CloseHandle(CreateFileA("C:\\W32ALL.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    /* [w32all] exit=1: Windows ends too (tests/win32s/w32allqemu.sh: the
       run then ends at once, not at its time limit) */
    if (GetProfileIntA("w32all", "exit", 0))
        ExitWindowsEx(0, 0);
    (void)n;
    ExitProcess(0);
}
