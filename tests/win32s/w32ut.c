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
 * included), once more with a translation list, and checks UTRegister's
 * arguments (a bad module, callback pointer, no place for the thunk); with
 * [W32UT] gp=1, a 16-bit fault in a thunk's call first (the task killed,
 * W32UT started again); with
 * [W32UT] prop=1, window properties' 32-bit values
 * instead; with [W32UT] ut2=1, only UTUnRegister of a module with two
 * 16-bit DLLs. Also: a registration again after one whose UTInit failed, a
 * callback given without a UTInit, and a Win32 DLL (W32UTD.DLL,
 * tests/win32s/w32utd.c) freed with a registration still open; C:\W32UT.LOG gets each step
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

/** @brief EnumPropsA's callback: each property logged.
 *  @param w the window @param name its name or atom @param v its value
 *  @return TRUE (go on) */
/**
 * @brief How many times ITD.DLL's ITDINIT has run in the copy of ITD.DLL
 *        now loaded: a registration of ITDXL with ITDINIT, one call, ended
 *        (1: ITD.DLL was loaded afresh for it, more: it was still loaded).
 * @param reg UTRegister @param unreg UTUnRegister @param h the module
 * @return the count, 0 when the registration failed
 */
static DWORD itd_inits(UTREG reg, UTUNREG unreg, HANDLE h)
{
    typedef DWORD (WINAPI *UT32)(LPVOID, DWORD, LPVOID *);
    static WORD v[48];
    void *thunk = 0;
    v[2] = 0;
    if (!reg(h, "ITD.DLL", "ITDINIT", "ITDXL", &thunk, NULL, NULL) || !thunk)
        return 0;
    ((UT32)thunk)(v, 3, NULL);
    unreg(h);
    return v[2];
}

static BOOL CALLBACK w32ut_prop(HWND w, LPCSTR name, HANDLE v)
{
    char b[96];
    (void)w;
    if ((DWORD)name >> 16)
        wsprintfA(b, "  enum %s %08lX", name, (DWORD)v);
    else
        wsprintfA(b, "  enum atom %08lX", (DWORD)v);
    put(b);
    return TRUE;
}

static int prop_calls, prop_stop;
static HWND prop_win;

/** @brief EnumPropsA's counting callback: [W32UT] prop=1's edge cases.
 *  With prop_stop 1 it stops at the first property; with 2 it removes
 *  each property it is given. @param w the window @param name its name
 *  or atom @param v its value @return FALSE to stop */
static BOOL CALLBACK w32ut_prop_count(HWND w, LPCSTR name, HANDLE v)
{
    (void)v;
    prop_calls++;
    if (prop_stop == 2)
        RemovePropA(w, name);
    return prop_stop != 1;
}

/** @brief EnumPropsExA's callback: the lParam it is given logged.
 *  @param w the window @param name its name or atom @param v its value
 *  @param lp the lParam @return TRUE */
static BOOL CALLBACK w32ut_prop_ex(HWND w, LPSTR name, HANDLE v, DWORD lp)
{
    char b[64];
    (void)w; (void)name;
    wsprintfA(b, "  enumex %08lX lparam %08lX", (DWORD)v, lp);
    put(b);
    return TRUE;
}

/**
 * @brief A window's properties as 16-bit USER sees them (ITD.DLL's
 *        ITDPROP through a Universal Thunk): GetProp(hwnd, "W32UTP")'s
 *        word, and how many properties EnumProps gives (a second one
 *        holding a 32-bit value's high word?).
 * @param h this module @param w the window @param what the line's start
 */
static void prop_16(HANDLE h, HWND w, const char *what)
{
    typedef BOOL (WINAPI *UTREG)(HANDLE, LPSTR, LPSTR, LPSTR, void **, FARPROC, LPVOID);
    typedef VOID (WINAPI *UTUNREG)(HANDLE);
    typedef DWORD (WINAPI *UT32)(LPVOID, DWORD, LPVOID *);
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    UTREG reg = (UTREG)GetProcAddress(k, "UTRegister");
    UTUNREG unreg = (UTUNREG)GetProcAddress(k, "UTUnRegister");
    void *thunk = 0;
    static WORD v[8];
    char b[128];
    if (reg && reg(h, "ITD.DLL", NULL, "ITDPROP", &thunk, NULL, NULL) && thunk) {
        ((UT32)thunk)(v, (DWORD)w, NULL);
        wsprintfA(b, "%s: GetProp %04X, EnumProps %u (%u by a string)", what, v[0], v[1], v[2]);
        put(b);
        unreg(h);
    } else {
        wsprintfA(b, "%s: ITD.DLL not registered", what);
        put(b);
    }
}

static int two_ticks;

/** @brief [W32UT] two=1: the first instance's window: alive every tick,
 *  the second's message logged. @return DefWindowProc's answer */
static LRESULT CALLBACK w32ut_two_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char b[64];
    if (m == WM_TIMER) {
        wsprintfA(b, "first alive %d", ++two_ticks);
        put(b);
        if (two_ticks >= 20) {
            put("first end");
            ExitProcess(0);
        }
        return 0;
    }
    if (m == WM_USER + 1) {
        put("first got the second's message");
        return 42;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/**
 * @brief [W32UT] wpfault=1's window procedure: a read of address 0 at the
 *        posted WM_USER, inside DispatchMessage (Photoshop 4.0.1's fault
 *        was in its window procedure).
 * @param h the window @param m the message @param wp @param lp its
 *        parameters
 * @return DefWindowProcA's
 */
static LRESULT CALLBACK w32ut_fault_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_USER) {
        put("wpfault: reading address 0");
        put(*(volatile char *)0 ? "wpfault: nonzero" : "wpfault: zero");
        put("wpfault: came back");
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

void w32utmain(void)
{
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    UTREG reg = k ? (UTREG)GetProcAddress(k, "UTRegister") : 0;
    UTUNREG unreg = k ? (UTUNREG)GetProcAddress(k, "UTUnRegister") : 0;
    HANDLE h = GetModuleHandleA(NULL);
    if (GetProfileIntA("W32UT", "ut2", 0) && reg && unreg) {
        /* [W32UT] ut2=1: UTUnRegister of a module with two 16-bit DLLs
           (ITD.DLL first, then GDI.EXE): whether ITD.DLL was freed too
           (ITDINIT run afresh after) or left loaded */
        void *t1 = 0, *t2 = 0;
        char b[96];
        DWORD r1, r2, n;
        put("register ITD.DLL ITDXL with ITDINIT, then GDI.EXE MOVETO, then unregister");
        r1 = reg(h, "ITD.DLL", "ITDINIT", "ITDXL", &t1, NULL, NULL);
        r2 = reg(h, "GDI.EXE", NULL, "MOVETO", &t2, NULL, NULL);
        unreg(h);
        n = itd_inits(reg, unreg, h);
        wsprintfA(b, "  results %lu %lu; ITDINIT after: %s", r1, r2,
                  n == 1 ? "run afresh (ITD.DLL freed)" : n > 1 ? "run again (ITD.DLL stayed)" : "not run");
        put(b);
        put("end");
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "mb", 0)) {
        /* [W32UT] mb=1: only a MessageBoxA asking yes or no (the screen
           at the end shows what Win32s puts up for it, and before it) */
        put("MessageBoxA MB_YESNO | MB_ICONQUESTION");
        MessageBoxA(NULL, "Continue launching?", "W32UT", MB_YESNO | MB_ICONQUESTION);
        ExitProcess(0);
    }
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
    if (GetProfileIntA("W32UT", "wpfault", 0)) {
        /* [W32UT] wpfault=1: a 32-bit fault in a window procedure inside
           DispatchMessage, the setting cleared first (W32UT started again
           runs the probe as usual: whether Win32 programs still start) */
        WNDCLASSA wc;
        HWND w;
        MSG msg;
        WriteProfileStringA("W32UT", "wpfault", "0");
        wc.style = 0;
        wc.cbClsExtra = wc.cbWndExtra = 0;
        wc.hIcon = NULL;
        wc.hCursor = NULL;
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszMenuName = NULL;
        wc.lpfnWndProc = w32ut_fault_proc;
        wc.hInstance = h;
        wc.lpszClassName = "W32UTF";
        RegisterClassA(&wc);
        w = CreateWindowA("W32UTF", "W32UT fault", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                          20, 20, 200, 100, NULL, NULL, h, NULL);
        PostMessageA(w, WM_USER, 0, 0);
        while (GetMessageA(&msg, NULL, 0, 0))
            DispatchMessageA(&msg);
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "startup", 0)) {
        /* [W32UT] startup=1: GetStartupInfoA's flags and show command,
           then two windows each shown SW_SHOWNORMAL and whether they are
           iconic (a program started from WIN.INI's load=: Photoshop 4.0.1
           came up minimised on 3.1's Win32s) */
        STARTUPINFOA si;
        WNDCLASSA wc;
        HWND w;
        char b[96];
        int i;
        si.cb = sizeof si;
        GetStartupInfoA(&si);
        wsprintfA(b, "startup: cb %lu flags %lx show %u", si.cb, si.dwFlags, (unsigned)si.wShowWindow);
        put(b);
        wc.style = 0;
        wc.cbClsExtra = wc.cbWndExtra = 0;
        wc.hIcon = NULL;
        wc.hCursor = NULL;
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszMenuName = NULL;
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = h;
        wc.lpszClassName = "W32UTS";
        RegisterClassA(&wc);
        for (i = 0; i < 2; i++) {
            w = CreateWindowA("W32UTS", "W32UT startup", WS_OVERLAPPEDWINDOW,
                              20 + i * 40, 20, 200, 100, NULL, NULL, h, NULL);
            ShowWindow(w, SW_SHOWNORMAL);
            wsprintfA(b, "startup: window %d iconic %d zoomed %d visible %d", i,
                      IsIconic(w) ? 1 : 0, IsZoomed(w) ? 1 : 0, IsWindowVisible(w) ? 1 : 0);
            put(b);
        }
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "sleep", 0)) {
        /* [W32UT] sleep=N: nothing but N seconds of messages, then the end
           (another Win32 program's end beside one that runs) */
        DWORD t = GetTickCount(), n = (DWORD)GetProfileIntA("W32UT", "sleep", 0) * 1000UL;
        MSG msg;
        put("sleep: start");
        while (GetTickCount() - t < n)
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
                DispatchMessageA(&msg);
        put("sleep: end");
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "min", 0)) {
        /* [W32UT] min=1: the window named [W32UT] mintitle (default "Adobe
           Photoshop") waited for, up to 4 minutes, then minimised (its
           icon: Photoshop 4.0.1's showed a white square on w16) */
        char title[64], b[96];
        HWND f = NULL;
        int k;
        MSG msg;
        GetProfileStringA("W32UT", "mintitle", "Adobe Photoshop", title, sizeof title);
        for (k = 0; k < 480 && !f; k++) {
            DWORD t = GetTickCount();
            while (GetTickCount() - t < 500)
                while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
                    DispatchMessageA(&msg);
            f = FindWindowA(NULL, title);
        }
        if (f) {
            DWORD t = GetTickCount();
            while (GetTickCount() - t < 20000)  /* (its start-up done) */
                while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
                    DispatchMessageA(&msg);
            ShowWindow(f, SW_MINIMIZE);
        }
        wsprintfA(b, "min: %s %s", title, f ? "minimised" : "not found");
        put(b);
        if (f && GetProfileIntA("W32UT", "restore", 0)) {
            /* [W32UT] restore=1: opened again 10 s later (its palettes
               come back) and made the active window */
            DWORD t = GetTickCount();
            while (GetTickCount() - t < 10000)
                while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
                    DispatchMessageA(&msg);
            ShowWindow(f, SW_RESTORE);
            SetActiveWindow(f);
            put("min: restored");
            if (GetProfileIntA("W32UT", "stay", 0)) {
                /* [W32UT] stay=1: W32UT goes on 2 minutes before it ends
                   (whether its end or the restore troubles the other) */
                t = GetTickCount();
                while (GetTickCount() - t < 120000)
                    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
                        DispatchMessageA(&msg);
                put("min: stayed");
            }
        }
        if (f) {
            /* the minimised window: its class, its class icon drawn on
               the screen at 300,300 (the screen shows it) */
            char cls[64];
            HICON ic = (HICON)GetClassLongA(f, GCL_HICON);
            HDC dc = GetDC(NULL);
            RECT r;
            GetClassNameA(f, cls, sizeof cls);
            GetWindowRect(f, &r);
            if (ic)
                DrawIcon(dc, 300, 300, ic);
            wsprintfA(b, "min: class %s iconic %d icon %lX at %d,%d-%d,%d; drawn middle %06lX",
                      cls, IsIconic(f), (DWORD)ic, r.left, r.top, r.right, r.bottom,
                      ic ? (DWORD)GetPixel(dc, 316, 316) : 0UL);
            put(b);
            ReleaseDC(NULL, dc);
        }
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "two", 0)) {
        /* [W32UT] two=1: two instances (WIN.INI run= and load=). The first
           makes a window and logs every 2 s for 40 s; the second finds it,
           sends it a message and ends. Photoshop 4.0.1 started twice: the
           first faulted in KERNEL's task switch after the second ended */
        HWND f = FindWindowA("W32UTTWO", NULL);
        char b[64];
        MSG msg;
        if (f) {
            LRESULT r;
            put("second found the first");
            r = SendMessageA(f, WM_USER + 1, 0, 0);
            wsprintfA(b, "second sent, answer %ld; ends", (long)r);
            put(b);
            ExitProcess(0);
        } else {
            WNDCLASSA wc;
            HWND w;
            wc.style = 0;
            wc.lpfnWndProc = w32ut_two_proc;
            wc.cbClsExtra = wc.cbWndExtra = 0;
            wc.hInstance = h;
            wc.hIcon = NULL;
            wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
            wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
            wc.lpszMenuName = NULL;
            wc.lpszClassName = "W32UTTWO";
            RegisterClassA(&wc);
            w = CreateWindowA("W32UTTWO", "W32UT two", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              10, 10, 200, 100, NULL, NULL, h, NULL);
            SetTimer(w, 1, 2000, NULL);
            put("first made its window");
            while (GetMessageA(&msg, NULL, 0, 0)) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "gp", 0) && reg) {
        /* [W32UT] gp=1: a 16-bit fault inside a Universal Thunk's call
           (ITD.DLL's ITDGP), the setting cleared first: the fault box's
           Close ends the task, and W32UT started again then runs the
           probe as usual (whether Win32 programs still start after one
           was killed in 16-bit code) */
        typedef DWORD (WINAPI *UT32)(LPVOID, DWORD, LPVOID *);
        void *thunk = 0;
        WriteProfileStringA("W32UT", "gp", "0");
        put("gp: ITDGP through a Universal Thunk");
        if (reg(h, "ITD.DLL", NULL, "ITDGP", &thunk, NULL, NULL) && thunk)
            ((UT32)thunk)(NULL, 0, NULL);
        put("gp: came back");
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "exp", 0)) {
        /* [W32UT] exp=1: small exports, by GetProcAddress, and their
           answers: IsTNT (KERNEL32 and USER32), GetVersion, GetVersionExA,
           CreateThread (and the last error after it) */
        static const char *const nm[] = { "IsTNT", "GetVersion", "GetVersionExA", "GetVersionExW",
                                          "CreateThread", "ExitThread", "GetCurrentThreadId" };
        HMODULE u = GetModuleHandleA("USER32.DLL");
        char b[160];
        int i2;
        for (i2 = 0; i2 < 7; i2++) {
            FARPROC p1, p2;
            SetLastError(0);
            p1 = GetProcAddress(k, nm[i2]);
            wsprintfA(b, "KERNEL32 %s: %s err=%lu", nm[i2], p1 ? "there" : "not there", GetLastError());
            put(b);
            SetLastError(0);
            p2 = u ? GetProcAddress(u, nm[i2]) : 0;
            wsprintfA(b, "USER32 %s: %s err=%lu", nm[i2], p2 ? "there" : "not there", GetLastError());
            put(b);
        }
        {
            typedef BOOL (WINAPI *ISTNT)(void);
            ISTNT t = (ISTNT)GetProcAddress(k, "IsTNT");
            if (t) {
                wsprintfA(b, "IsTNT() = %d", t());
                put(b);
            }
        }
        wsprintfA(b, "GetVersion() = %08lX", GetVersion());
        put(b);
        {
            OSVERSIONINFOA vi;
            BOOL r;
            vi.dwOSVersionInfoSize = sizeof vi;
            SetLastError(0);
            r = GetVersionExA(&vi);
            wsprintfA(b, "GetVersionExA = %d err=%lu: %lu.%lu build %08lX platform %lu \"%s\"", r, GetLastError(),
                      vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber, vi.dwPlatformId, vi.szCSDVersion);
            put(b);
            vi.dwOSVersionInfoSize = 20;
            SetLastError(0);
            r = GetVersionExA(&vi);
            wsprintfA(b, "GetVersionExA (size 20) = %d err=%lu", r, GetLastError());
            put(b);
        }
        {
            DWORD id = 0xEEEE;
            HANDLE t;
            SetLastError(0);
            t = CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)w32ut_cb, NULL, 0, &id);
            wsprintfA(b, "CreateThread = %s err=%lu id %08lX", t ? "a handle" : "NULL", GetLastError(), id);
            put(b);
            SetLastError(0);
            wsprintfA(b, "GetCurrentThreadId = %s", GetCurrentThreadId() ? "nonzero" : "0");
            put(b);
        }
        ExitProcess(0);
    }
    if (GetProfileIntA("W32UT", "prop", 0)) {
        /* [W32UT] prop=1: window properties with 32-bit values (Photoshop
           4.0.1 keeps a window procedure in one) by name and by atom, read
           back, enumerated count, removed */
        HWND w = CreateWindowA("STATIC", "p", 0, 0, 0, 10, 10, NULL, NULL, h, NULL);
        ATOM at = GlobalAddAtomA("W32UTATOM");
        char b[96];
        HANDLE r1, r2, r3;
        prop_16(h, w, "  16-bit, a new window");
        put("SetPropA name 12345678, atom 9ABCDEF0, name2 0000BEEF");
        r1 = (HANDLE)SetPropA(w, "W32UTP", (HANDLE)0x12345678);
        r2 = (HANDLE)SetPropA(w, (LPCSTR)(DWORD)at, (HANDLE)0x9ABCDEF0);
        r3 = (HANDLE)SetPropA(w, "W32UTQ", (HANDLE)0x0000BEEF);
        wsprintfA(b, "  set %lu %lu %lu", (DWORD)r1, (DWORD)r2, (DWORD)r3);
        put(b);
        wsprintfA(b, "  get %08lX %08lX %08lX", (DWORD)GetPropA(w, "W32UTP"),
                  (DWORD)GetPropA(w, (LPCSTR)(DWORD)at), (DWORD)GetPropA(w, "W32UTQ"));
        put(b);
        EnumPropsA(w, (PROPENUMPROCA)w32ut_prop);
        prop_16(h, w, "  16-bit");
        wsprintfA(b, "  enumex returned %d", EnumPropsExA(w, (PROPENUMPROCEXA)w32ut_prop_ex, 0x5A5A1234));
        put(b);
        wsprintfA(b, "  remove %08lX %08lX %08lX", (DWORD)RemovePropA(w, "W32UTP"),
                  (DWORD)RemovePropA(w, (LPCSTR)(DWORD)at), (DWORD)RemovePropA(w, "W32UTQ"));
        put(b);
        wsprintfA(b, "  after %08lX", (DWORD)GetPropA(w, "W32UTP"));
        put(b);
        /* the edge cases: no properties, a callback that stops, one that
           removes what it is given, a low word of 0, an integer atom, a
           window that is not there */
        /* (each call made before its line: the compiler evaluates a
           call's arguments last first) */
        prop_win = w;
        {
            int er;
            DWORD e, g1, g2, g3, g4;
            prop_16(h, w, "  16-bit, none left");
            prop_calls = 0;
            prop_stop = 0;
            SetLastError(0);
            er = EnumPropsA(w, (PROPENUMPROCA)w32ut_prop_count);
            e = GetLastError();
            wsprintfA(b, "  enum with none: returned %d, calls %d, err=%lu", er, prop_calls, e);
            put(b);
            SetPropA(w, "W32UTA", (HANDLE)1);
            SetPropA(w, "W32UTB", (HANDLE)2);
            SetPropA(w, "W32UTC", (HANDLE)3);
            prop_16(h, w, "  16-bit, values 1 2 3");
            prop_calls = 0;
            prop_stop = 1;
            er = EnumPropsA(w, (PROPENUMPROCA)w32ut_prop_count);
            wsprintfA(b, "  enum stopping: returned %d, calls %d", er, prop_calls);
            put(b);
            prop_calls = 0;
            prop_stop = 0;
            er = EnumPropsA(w, (PROPENUMPROCA)w32ut_prop_count);
            wsprintfA(b, "  enum to the end: returned %d, calls %d", er, prop_calls);
            put(b);
            prop_calls = 0;
            prop_stop = 2;
            er = EnumPropsA(w, (PROPENUMPROCA)w32ut_prop_count);
            g1 = (DWORD)GetPropA(w, "W32UTA");
            g2 = (DWORD)GetPropA(w, "W32UTB");
            g3 = (DWORD)GetPropA(w, "W32UTC");
            wsprintfA(b, "  enum removing: returned %d, calls %d; left %lu %lu %lu", er, prop_calls, g1, g2, g3);
            put(b);
            SetLastError(0);
            r1 = (HANDLE)SetPropA(w, "W32UTZ", (HANDLE)0x00010000);
            e = GetLastError();
            g1 = (DWORD)GetPropA(w, "W32UTZ");
            prop_16(h, w, "  16-bit, value 00010000");
            g2 = (DWORD)RemovePropA(w, "W32UTZ");
            g3 = (DWORD)GetPropA(w, "W32UTZ");
            wsprintfA(b, "  low word 0: set %lu err=%lu, get %08lX, remove %08lX, after %08lX", (DWORD)r1, e,
                      g1, g2, g3);
            put(b);
            SetLastError(0);
            r1 = (HANDLE)SetPropA(w, (LPCSTR)0x0100, (HANDLE)0x00070007);
            e = GetLastError();
            g1 = (DWORD)GetPropA(w, (LPCSTR)0x0100);
            g4 = (DWORD)RemovePropA(w, (LPCSTR)0x0100);
            wsprintfA(b, "  integer atom 0100h: set %lu err=%lu, get %08lX, remove %08lX", (DWORD)r1, e, g1, g4);
            put(b);
        }
        {
            HWND bad = (HWND)0x1234;
            DWORD e1, e2, e3, e4;
            DWORD v1, v2, v3;
            int v4;
            SetLastError(0);
            v1 = (DWORD)SetPropA(bad, "W32UTP", (HANDLE)5);
            e1 = GetLastError();
            SetLastError(0);
            v2 = (DWORD)GetPropA(bad, "W32UTP");
            e2 = GetLastError();
            SetLastError(0);
            v3 = (DWORD)RemovePropA(bad, "W32UTP");
            e3 = GetLastError();
            SetLastError(0);
            prop_calls = 0;
            prop_stop = 0;
            v4 = EnumPropsA(bad, (PROPENUMPROCA)w32ut_prop_count);
            e4 = GetLastError();
            wsprintfA(b, "  bad window: set %lu err=%lu, get %lu err=%lu, remove %lu err=%lu, enum %d err=%lu",
                      v1, e1, v2, e2, v3, e3, v4, e4);
            put(b);
        }
        DestroyWindow(w);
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
                wsprintfA(b, "  ITDUT returned %lu (LibEntry runs %lu), buffer's last word %04X",
                          r & 0xFFFFFF, r >> 24, v[47]);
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
                {
                    /* a translation list: one field holding a pointer
                       5123h into a 100 KB block; after the call, whether
                       the field was put back, and its 16:16 offset's
                       range if not */
                    char *big = (char *)GlobalAlloc(GMEM_FIXED, 100000);
                    LPVOID fld = big ? big + 0x5123 : 0, orig = fld;
                    LPVOID list[2];
                    list[0] = &fld;
                    list[1] = NULL;
                    r = ((UT32)thunk)(v, 7, list);
                    wsprintfA(b, "  with a list: returned %lu, field %s", r & 0xFFFFFF,
                              fld == orig ? "as it was" :
                              ((DWORD)fld & 0xFFFF) < 0x8000 ? "16:16, offset below 8000h" :
                              "16:16, offset 8000h or above");
                    put(b);
                    if (big)
                        GlobalFree((HGLOBAL)big);
                }
                {
                    /* the translation's selectors: 100 regions 64 KB apart
                       each made 16:16 by a call's list and kept by the
                       program; whether a selector is given out twice
                       (slots reused: an older 16:16 pointer then points
                       elsewhere), and the same address again: the same
                       selector? */
                    char *blk = (char *)GlobalAlloc(GMEM_FIXED, 101UL * 0x10000UL);
                    static DWORD sel[100];
                    LPVOID fld, list[2];
                    int a2, b2, dup = 0, first_reused = 0;
                    list[1] = NULL;
                    for (a2 = 0; blk && a2 < 100; a2++) {
                        fld = blk + (DWORD)a2 * 0x10000UL + 0x100;
                        list[0] = &fld;
                        ((UT32)thunk)(v, 1, list);
                        sel[a2] = (DWORD)fld >> 16;
                    }
                    for (a2 = 0; blk && a2 < 100; a2++)
                        for (b2 = a2 + 1; b2 < 100; b2++)
                            if (sel[a2] == sel[b2]) {
                                dup++;
                                if (!a2)
                                    first_reused = 1;
                            }
                    if (blk) {
                        fld = blk + 0x100;
                        list[0] = &fld;
                        ((UT32)thunk)(v, 1, list);
                    }
                    wsprintfA(b, "  100 regions: %s; selector pairs equal %d, the first's again %s; the first address again: %s",
                              blk ? "made" : "no memory", dup, first_reused ? "yes" : "no",
                              blk && ((DWORD)fld >> 16) == sel[0] ? "its selector" : "another selector");
                    put(b);
                    if (blk)
                        GlobalFree((HGLOBAL)blk);
                }
                unreg(h);
                put("  unregistered");
            }
        }
        {
            /* UTRegister's argument checks */
            void *thunk = 0;
            char b[96];
            BOOL r;
            put("register with a bad hModule");
            SetLastError(0);
            r = reg((HANDLE)0x12340000, "GDI.EXE", NULL, "MOVETO", &thunk, NULL, NULL);
            wsprintfA(b, "  result %d err=%lu", r, GetLastError());
            put(b);
            put("register with a bad callback pointer");
            SetLastError(0);
            r = reg(h, "ITD.DLL", "ITDINIT", "ITDUT", &thunk, (FARPROC)0x10, NULL);
            wsprintfA(b, "  result %d err=%lu", r, GetLastError());
            put(b);
            if (r)
                unreg(h);
            put("register with no place for the thunk");
            SetLastError(0);
            r = reg(h, "GDI.EXE", NULL, "MOVETO", NULL, NULL, NULL);
            wsprintfA(b, "  result %d err=%lu", r, GetLastError());
            put(b);
            if (r)
                unreg(h);
            put("register with a UTInit of the wrong size (MOVETO)");
            SetLastError(0);
            thunk = 0;
            r = reg(h, "GDI.EXE", "MOVETO", "LINETO", &thunk, (FARPROC)w32ut_cb, NULL);
            wsprintfA(b, "  result %d err=%lu thunk %s", r, GetLastError(), thunk ? "set" : "none");
            put(b);
            if (r)
                unreg(h);
        }
        {
            /* ITD.DLL again after UTUnRegister: loaded afresh (its LibEntry
               run once in a new DGROUP) or still there */
            typedef DWORD (WINAPI *UT32)(LPVOID, DWORD, LPVOID *);
            void *thunk = 0;
            WORD v[48];
            char b[96];
            DWORD r;
            put("register ITD.DLL ITDUT again, no init");
            SetLastError(0);
            r = reg(h, "ITD.DLL", NULL, "ITDUT", &thunk, NULL, NULL);
            wsprintfA(b, "  result %lu err=%lu", r, GetLastError());
            put(b);
            if (r && thunk) {
                r = ((UT32)thunk)(v, 1, NULL);
                wsprintfA(b, "  ITDUT returned %lu (LibEntry runs %lu)", r & 0xFFFFFF, r >> 24);
                put(b);
                unreg(h);
            }
        }
        {
            /* a UTInit only (no UTProc, no callback), then ITD.DLL's ITDXL
               by ordinal (6): its buffer's 16:16 offset, and ITDINIT's
               calls in the DGROUP it finds (1: ITD.DLL stayed loaded from
               the UTInit-only registration, 0: freed after it); then with
               a callback, called with a translation list: its field after */
            typedef DWORD (WINAPI *UT32)(LPVOID, DWORD, LPVOID *);
            void *thunk;
            static WORD v[48];
            char b[128];
            DWORD r, f;
            put("register ITD.DLL init ITDINIT only, no UTProc, no callback");
            SetLastError(0);
            thunk = (void *)1;
            r = reg(h, "ITD.DLL", "ITDINIT", NULL, &thunk, NULL, NULL);
            wsprintfA(b, "  result %lu err=%lu thunk %s", r, GetLastError(),
                      thunk == (void *)1 ? "untouched" : thunk ? "set" : "none");
            put(b);
            put("register ITD.DLL ordinal 6 (ITDXL), no init");
            SetLastError(0);
            thunk = 0;
            r = reg(h, "ITD.DLL", NULL, (LPSTR)6, &thunk, NULL, NULL);
            wsprintfA(b, "  result %lu err=%lu thunk %s", r, GetLastError(), thunk ? "set" : "none");
            put(b);
            if (r && thunk) {
                v[0] = v[1] = v[2] = 0xEEEE;
                ((UT32)thunk)(v, 9, NULL);
                wsprintfA(b, "  ITDINIT calls %u; buffer offset %s", v[2],
                          v[0] == 0 ? "0" : v[0] == ((DWORD)v & 0x7FFF) ? "the address mod 32 KB" :
                          v[0] < 0x8000 ? "other, below 8000h" : "8000h or above");
                put(b);
            }
            unreg(h);
            put("  unregistered");
            put("register ITD.DLL ITDXL, init ITDINIT, a callback");
            SetLastError(0);
            thunk = 0;
            r = reg(h, "ITD.DLL", "ITDINIT", "ITDXL", &thunk, (FARPROC)w32ut_cb, NULL);
            wsprintfA(b, "  result %lu err=%lu", r, GetLastError());
            put(b);
            if (r && thunk) {
                v[3] = v[4] = 0xEEEE;
                r = ((UT32)thunk)(v, 5, NULL);
                f = v[3] | ((DWORD)v[4] << 16);
                wsprintfA(b, "  ITDXL returned %lu; the list's field after the callback: %s", r,
                          f == (DWORD)v ? "flat (not put back)" :
                          f == (v[0] | ((DWORD)v[1] << 16)) ? "16:16 (put back)" : "other");
                put(b);
                unreg(h);
                put("  unregistered");
            }
        }
        one(reg, unreg, h, "GDI.EXE", "W32UTNOSUCH", 0);
        one(reg, unreg, h, "GDI.EXE", "MOVETO", 1);
        one(reg, unreg, h, "GDI.EXE", "MOVETO", 0);
        unreg(h);
        put("  unregistered");
        one(reg, unreg, h, "GDI.EXE", "MOVETO", 1);
        one(reg, unreg, h, "GDI.EXE", "LINETO", 0);
        unreg(h);
        put("  unregistered");
        {
            /* a registration whose UTInit fails, then the same again
               without UTUnRegister, and once more after it: whether the
               failed one left its thunk registered (the second 1073) */
            void *thunk = 0;
            char b[96];
            BOOL r1, r2, r3;
            DWORD e1, e2, e3;
            put("register GDI.EXE LINETO with UTInit MOVETO (fails), twice, unregister, again");
            SetLastError(0);
            r1 = reg(h, "GDI.EXE", "MOVETO", "LINETO", &thunk, (FARPROC)w32ut_cb, NULL);
            e1 = GetLastError();
            SetLastError(0);
            r2 = reg(h, "GDI.EXE", "MOVETO", "LINETO", &thunk, (FARPROC)w32ut_cb, NULL);
            e2 = GetLastError();
            unreg(h);
            SetLastError(0);
            r3 = reg(h, "GDI.EXE", "MOVETO", "LINETO", &thunk, (FARPROC)w32ut_cb, NULL);
            e3 = GetLastError();
            unreg(h);
            wsprintfA(b, "  results %d err=%lu, %d err=%lu, %d err=%lu", r1, e1, r2, e2, r3, e3);
            put(b);
        }
        {
            /* a callback given without a UTInit (GDI.EXE LINETO), then the
               same callback with ITD.DLL's ITDINIT: whether the first made
               a callback for the module (the second then 1073) */
            void *t1 = 0, *t2 = 0;
            char b[96];
            BOOL r1, r2;
            DWORD e1, e2;
            put("register GDI.EXE LINETO with a callback and no UTInit, then ITD.DLL ITDUT with ITDINIT and the same callback");
            SetLastError(0);
            r1 = reg(h, "GDI.EXE", NULL, "LINETO", &t1, (FARPROC)w32ut_cb, NULL);
            e1 = GetLastError();
            SetLastError(0);
            r2 = reg(h, "ITD.DLL", "ITDINIT", "ITDUT", &t2, (FARPROC)w32ut_cb, NULL);
            e2 = GetLastError();
            unreg(h);
            wsprintfA(b, "  results %d err=%lu, %d err=%lu", r1, e1, r2, e2);
            put(b);
        }
        {
            /* a Win32 DLL (W32UTD.DLL) registers ITD.DLL for itself and is
               freed without UTUnRegister: whether Win32s ended its
               registration (ITD.DLL freed: ITDINIT run afresh after) */
            typedef DWORD (WINAPI *DREG)(void);
            HMODULE d = LoadLibraryA("W32UTD.DLL");
            DREG f = d ? (DREG)GetProcAddress(d, "W32UTDReg") : 0;
            char b[128];
            DWORD r = 0xFFFFFFFFUL, n;
            put("W32UTD.DLL registers ITD.DLL ITDXL with ITDINIT and is freed");
            if (f)
                r = f();
            if (d)
                FreeLibrary(d);
            n = itd_inits(reg, unreg, h);
            wsprintfA(b, "  %s; its result %lu err=%lu; ITDINIT after: %s", d ? "loaded" : "not loaded",
                      r & 0xFFFF, r >> 16,
                      n == 1 ? "run afresh (ITD.DLL freed)" : n > 1 ? "run again (ITD.DLL stayed)" : "not run");
            put(b);
        }
        /* last: a 16-bit DLL that is not there (KERNEL's File Error box
           unless the error mode says otherwise) */
        SetErrorMode(SEM_NOOPENFILEERRORBOX);
        one(reg, unreg, h, "W32UTNO.DLL", "X", 0);
        put("end");
    }
    ExitProcess(0);
}
