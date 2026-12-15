/**
 * @file tk100.c
 * @brief TK100: a 16-bit program's own asynchronous name lookup through
 *        WINSOCK.DLL, with no Win32s in between.
 *
 * Win32s's WSOCK32 never delivered WSAAsyncGetHostByName's answer on WfW
 * 3.11 with Microsoft's TCP/IP-32 (tests/win32s/w32wsrun.sh, W32WSRUN_TCP,
 * W32WSRUN_ASYNC): this asks WINSOCK itself, to tell whether the answer
 * comes to a 16-bit window at all. WINSOCK.DLL is loaded at run time
 * (LoadLibrary, GetProcAddress by ordinal: WSAStartup 115, gethostbyname
 * 52, WSAAsyncGetHostByName 103, WSACleanup 116). The lookups: "async.w16"
 * (a HOSTS name: tests/win32s/w32wsrun.sh writes one) synchronously, then
 * asynchronously, waiting up to 30 s for its message while dispatching
 * every other one. Log: C:\TK100.LOG.
 *
 * Run: OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF=.tools/ref/wfw311t/cdrive
 * tests/win32s/ownrun.sh OUT build/dos/TK100.EXE -- HOSTS=WINDOWS/HOSTS
 */
#include <windows.h>

extern WORD FAR PASCAL K_WAITEVENT(WORD htask);
extern int FAR PASCAL U_INITAPP(WORD hinst);
extern WORD init_regs[];

typedef int (FAR PASCAL *FSTARTUP)(WORD, void FAR *);
typedef void FAR *(FAR PASCAL *FGHBN)(const char FAR *);
typedef HANDLE (FAR PASCAL *FAGHBN)(HWND, WORD, const char FAR *, char FAR *, int);
typedef int (FAR PASCAL *FCLEANUP)(void);

static HFILE logf = HFILE_ERROR;

/**
 * @brief Append a line to the log.
 * @param s the text, without its CR LF
 */
static void line(const char *s)
{
    if (logf == HFILE_ERROR)
        return;
    _lwrite(logf, s, lstrlen(s));
    _lwrite(logf, "\r\n", 2);
}

/**
 * @brief The main window's procedure: nothing of its own.
 */
LRESULT FAR PASCAL __export __loadds tkwnd(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProc(h, m, w, l);
}

/**
 * @brief The probe.
 * @return 0
 */
int __cdecl __far tmain(void)
{
    char t[128], wsa[400];
    char buf[1024];
    HINSTANCE ws;
    FSTARTUP startup;
    FGHBN ghbn;
    FAGHBN aghbn;
    FCLEANUP cleanup;
    WNDCLASS wc;
    HWND hw;
    HANDLE req;
    DWORD start;
    MSG m;
    int got = 0, other = 0;

    /* (the start-up a Windows program's C library does: tests/apps/tk23.c) */
    K_WAITEVENT(0);
    U_INITAPP(init_regs[5]);
    logf = _lcreat("C:\\TK100.LOG", 0);
    ws = LoadLibrary("WINSOCK.DLL");
    wsprintf(t, "load %u", (UINT)ws);
    line(t);
    if ((UINT)ws < 32)
        goto done;
    startup = (FSTARTUP)GetProcAddress(ws, MAKEINTRESOURCE(115));
    ghbn = (FGHBN)GetProcAddress(ws, MAKEINTRESOURCE(52));
    aghbn = (FAGHBN)GetProcAddress(ws, MAKEINTRESOURCE(103));
    cleanup = (FCLEANUP)GetProcAddress(ws, MAKEINTRESOURCE(116));
    wsprintf(t, "startup %d", startup(0x0101, wsa));
    line(t);
    {
        void FAR *h = ghbn("async.w16");
        wsprintf(t, "gethostbyname %s", h ? "found" : "null");
        line(t);
    }
    wc.style = 0;
    wc.lpfnWndProc = tkwnd;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)init_regs[5];             /* (DI from InitTask: the instance) */
    wc.hIcon = 0;
    wc.hCursor = 0;
    wc.hbrBackground = 0;
    wc.lpszMenuName = 0;
    wc.lpszClassName = "TK100";
    RegisterClass(&wc);
    hw = CreateWindow("TK100", "TK100", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, 0, 0, wc.hInstance, 0);
    wsprintf(t, "window %s", hw ? "yes" : "no");
    line(t);
    req = aghbn(hw, WM_USER + 6, "async.w16", buf, sizeof buf);
    wsprintf(t, "asyncgethostbyname %s", req ? "yes" : "no");
    line(t);
    start = GetTickCount();
    while (GetTickCount() - start < 30000 && !got) {
        if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
            if (m.message == WM_USER + 6) {
                wsprintf(t, "async msg after %lu ms wp=%s lp=%08lX", GetTickCount() - start,
                         m.wParam == (WPARAM)req ? "task" : "other", m.lParam);
                line(t);
                got = 1;
            } else {
                other++;
                DispatchMessage(&m);
            }
        }
    }
    if (!got) {
        wsprintf(t, "async no message after %lu ms (%d others)", GetTickCount() - start, other);
        line(t);
    }
    wsprintf(t, "cleanup %d", cleanup());
    line(t);
    if (hw)
        DestroyWindow(hw);
    FreeLibrary(ws);
done:
    line("TK100 end");
    if (logf != HFILE_ERROR)
        _lclose(logf);
    return 0;
}
