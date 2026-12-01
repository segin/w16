/*
 * tk87.c - the modules and tasks of Win32 programs under Win32s, as
 * KERNEL's lists show them (ARCHITECTURE.md 12.20). Started from WIN.INI
 * run= after two Win32 programs (tests/win32s/w32fault.sh -m): it waits
 * until they are up, then writes C:\TK87.LOG:
 *   task HTASK hModule hInst GetExePtr(hInst) name
 *     for each task (TOOLHELP TaskFirst/TaskNext)
 *   module HMODULE usage name path
 *     for each module (ModuleFirst/ModuleNext: the names and paths as the
 *     module tables in memory hold them)
 * and ends. Values only; nothing of Win32s's is read but what KERNEL's
 * and TOOLHELP's own calls give.
 */
#include <windows.h>
#include <toolhelp.h>

typedef BOOL (FAR PASCAL *P1)(void FAR *);
HMODULE FAR PASCAL GetExePtr(HANDLE h);         /* KERNEL.133 */

static HFILE lf;

static void put(LPCSTR s)
{
    _lwrite(lf, s, lstrlen(s));
}

static void hex(WORD v)
{
    char b[6];
    int i;
    for (i = 3; i >= 0; i--) {
        b[i] = "0123456789ABCDEF"[v & 15];
        v >>= 4;
    }
    b[4] = ' ';
    b[5] = 0;
    put(b);
}

static void dump(void)
{
    HINSTANCE th = LoadLibrary("TOOLHELP.DLL");
    P1 tf, tn, mf, mn;
    TASKENTRY te;
    MODULEENTRY me;
    BOOL more;
    int n;
    OFSTRUCT of;

    lf = OpenFile("C:\\TK87.LOG", &of, OF_CREATE | OF_WRITE);
    if (lf == HFILE_ERROR)
        return;
    if ((UINT)th < 32) {
        put("no TOOLHELP\r\n");
        _lclose(lf);
        return;
    }
    tf = (P1)GetProcAddress(th, "TaskFirst");
    tn = (P1)GetProcAddress(th, "TaskNext");
    mf = (P1)GetProcAddress(th, "ModuleFirst");
    mn = (P1)GetProcAddress(th, "ModuleNext");
    te.dwSize = sizeof te;
    for (more = tf(&te), n = 0; more && n < 64; more = tn(&te), n++) {
        put("task ");
        hex((WORD)te.hTask);
        hex((WORD)te.hModule);
        hex((WORD)te.hInst);
        hex((WORD)GetExePtr((HANDLE)te.hInst));
        put(te.szModule);
        put("\r\n");
    }
    me.dwSize = sizeof me;
    for (more = mf(&me), n = 0; more && n < 200; more = mn(&me), n++) {
        put("module ");
        hex((WORD)me.hModule);
        hex(me.wcUsage);
        put(me.szModule);
        put(" ");
        put(me.szExePath);
        put("\r\n");
    }
    put("end\r\n");
    _lclose(lf);
}

int __cdecl __far tmain(void)
{
    DWORD t = GetTickCount();

    /* 8 seconds for the Win32 programs to come up (no queue: Yield) */
    while (GetTickCount() - t < 8000)
        Yield();
    dump();
    return 0;
}
