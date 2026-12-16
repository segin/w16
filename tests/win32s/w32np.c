/**
 * @file w32np.c
 * @brief W32NP.EXE, a Win32 probe of what Win32s answers for functions
 *        a Windows NT program may import that Win32s has no real use for:
 *        MPR's network enumeration (WNetOpenEnumW, WNetEnumResourceW,
 *        WNetCloseEnum, and the A forms), ADVAPI32's token functions
 *        (OpenProcessToken, LookupPrivilegeValueA, AdjustTokenPrivileges)
 *        and USER32's wsprintfW (ARCHITECTURE.md 12.23a).
 *
 * 7-Zip's Win32 installer imports them; under w16's own Win32s it ended at
 * its start, those imports unresolved. Each function is reached through
 * LoadLibraryA and GetProcAddress (the probe imports none of them, so it
 * runs wherever they are missing) and called; C:\W32NP.LOG gets whether the
 * module and the name were found, each result, GetLastError and what the
 * function wrote.
 */
#include <windows.h>

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

/** @brief A line appended to C:\W32NP.LOG. */
static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32NP.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    WriteFile(f, "\r\n", 2, &n, NULL);
    CloseHandle(f);
}

/**
 * @brief A function of a module, by name (0 when either is missing), the
 *        finding logged.
 */
static FARPROC proc(HMODULE m, const char *name)
{
    char b[96];
    FARPROC p = m ? GetProcAddress(m, name) : 0;
    wsprintfA(b, "proc %s %s err=%lu", name, p ? "found" : "missing", p ? 0 : GetLastError());
    put(b);
    return p;
}

typedef DWORD(WINAPI *OPENENUM)(DWORD, DWORD, DWORD, void *, HANDLE *);
typedef DWORD(WINAPI *ENUMRES)(HANDLE, DWORD *, void *, DWORD *);
typedef DWORD(WINAPI *CLOSEENUM)(HANDLE);
typedef BOOL(WINAPI *OPENTOKEN)(HANDLE, DWORD, HANDLE *);
typedef BOOL(WINAPI *LOOKUPPRIV)(const char *, const char *, LUID *);
typedef BOOL(WINAPI *ADJUSTPRIV)(HANDLE, BOOL, TOKEN_PRIVILEGES *, DWORD, TOKEN_PRIVILEGES *, DWORD *);
typedef int(__cdecl *WSPRINTFW)(WCHAR *, const WCHAR *, ...);

/** @brief The network enumeration of MPR, W and A. */
static void mpr(void)
{
    char b[160];
    HMODULE m;
    int k;
    SetLastError(0);
    m = LoadLibraryA("MPR.DLL");
    wsprintfA(b, "load MPR.DLL %s err=%lu", m ? "ok" : "failed", m ? 0 : GetLastError());
    put(b);
    for (k = 0; k < 2; k++) {
        OPENENUM oe = (OPENENUM)proc(m, k ? "WNetOpenEnumA" : "WNetOpenEnumW");
        ENUMRES er = (ENUMRES)proc(m, k ? "WNetEnumResourceA" : "WNetEnumResourceW");
        CLOSEENUM ce = (CLOSEENUM)proc(m, "WNetCloseEnum");
        HANDLE h = (HANDLE)0x5A5A5A5A;
        DWORD r, cnt = 0xFFFFFFFF, sz = 256;
        BYTE buf[256];
        if (oe) {
            SetLastError(0);
            r = oe(RESOURCE_GLOBALNET, RESOURCETYPE_ANY, 0, NULL, &h);
            wsprintfA(b, "%s r=%lu err=%lu h=%08lX", k ? "WNetOpenEnumA" : "WNetOpenEnumW", r, GetLastError(),
                      (DWORD)h);
            put(b);
        }
        if (er) {
            SetLastError(0);
            r = er(h, &cnt, buf, &sz);
            wsprintfA(b, "%s r=%lu err=%lu count=%08lX size=%lu", k ? "WNetEnumResourceA" : "WNetEnumResourceW", r,
                      GetLastError(), cnt, sz);
            put(b);
        }
        if (ce) {
            SetLastError(0);
            r = ce(h);
            wsprintfA(b, "WNetCloseEnum r=%lu err=%lu", r, GetLastError());
            put(b);
        }
    }
}

/** @brief MPR's other names: whether each is there (found by name only:
 *         called with a signature guessed, a stub that pops a different
 *         count would unbalance the stack). */
static void mprnames(void)
{
    static const char *const names[] = {
        "WNetAddConnectionA", "WNetAddConnectionW", "WNetAddConnection2A", "WNetAddConnection2W",
        "WNetAddConnection3A", "WNetAddConnection3W", "WNetCancelConnectionA", "WNetCancelConnectionW",
        "WNetCancelConnection2A", "WNetCancelConnection2W", "WNetGetConnectionA", "WNetGetConnectionW",
        "WNetGetUserA", "WNetGetUserW", "WNetGetLastErrorA", "WNetGetLastErrorW", "WNetConnectionDialog",
        "WNetDisconnectDialog", "WNetGetUniversalNameA", "WNetGetUniversalNameW", "WNetUseConnectionA",
        "WNetUseConnectionW", "WNetGetProviderNameA", "WNetGetProviderNameW", "WNetGetResourceInformationA",
        "WNetGetResourceInformationW", "WNetGetResourceParentA", "WNetGetResourceParentW",
        "WNetGetNetworkInformationA", "WNetGetNetworkInformationW", "WNetConnectionDialog1A",
        "WNetConnectionDialog1W", "WNetDisconnectDialog1A", "WNetDisconnectDialog1W",
        "MultinetGetConnectionPerformanceA", "MultinetGetConnectionPerformanceW", "WNetSetConnectionA",
        "WNetSetConnectionW", "WNetFormatNetworkNameA", "WNetFormatNetworkNameW", 0
    };
    HMODULE m = LoadLibraryA("MPR.DLL");
    int i;
    for (i = 0; names[i]; i++)
        proc(m, names[i]);
}

/** @brief The token functions of ADVAPI32 (as a program asks to shut down). */
static void tokens(void)
{
    char b[160];
    HMODULE m = LoadLibraryA("ADVAPI32.DLL");
    OPENTOKEN ot = (OPENTOKEN)proc(m, "OpenProcessToken");
    LOOKUPPRIV lp = (LOOKUPPRIV)proc(m, "LookupPrivilegeValueA");
    ADJUSTPRIV ap = (ADJUSTPRIV)proc(m, "AdjustTokenPrivileges");
    HANDLE t = (HANDLE)0x5A5A5A5A;
    LUID l;
    TOKEN_PRIVILEGES tp;
    BOOL r;
    l.LowPart = l.HighPart = 0x5A5A5A5A;
    if (ot) {
        SetLastError(0);
        r = ot(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t);
        wsprintfA(b, "OpenProcessToken r=%d err=%lu token=%08lX", r, GetLastError(), (DWORD)t);
        put(b);
    }
    if (lp) {
        SetLastError(0);
        r = lp(NULL, "SeShutdownPrivilege", &l);
        wsprintfA(b, "LookupPrivilegeValueA r=%d err=%lu luid=%08lX:%08lX", r, GetLastError(), l.HighPart, l.LowPart);
        put(b);
    }
    if (ap) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = l;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(0);
        r = ap(t, FALSE, &tp, 0, NULL, NULL);
        wsprintfA(b, "AdjustTokenPrivileges r=%d err=%lu", r, GetLastError());
        put(b);
    }
}

/** @brief USER32's wsprintfW: the count and the characters it wrote. */
static void wide(void)
{
    char b[200];
    HMODULE m = GetModuleHandleA("USER32.DLL");
    WSPRINTFW f = (WSPRINTFW)proc(m, "wsprintfW");
    WCHAR out[32];
    int r, i, n;
    static const WCHAR fmt[] = { '%', 'd', '-', '%', 's', '-', '%', 'x', 0 };
    static const WCHAR ab[] = { 'a', 'b', 0 };
    if (!f)
        return;
    for (i = 0; i < 32; i++)
        out[i] = 0x5A5A;
    SetLastError(0);
    r = f(out, fmt, 42, ab, 255);
    n = wsprintfA(b, "wsprintfW r=%d err=%lu out", r, GetLastError());
    for (i = 0; i < 12; i++)
        n += wsprintfA(b + n, " %04X", out[i]);
    put(b);
}

void w32npmain(void)
{
    put("W32NP start");
    mpr();
    mprnames();
    tokens();
    wide();
    put("W32NP end");
    ExitProcess(0);
}
