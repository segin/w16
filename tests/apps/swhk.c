/**
 * @file swhk.c
 * @brief Probe SWHK: windows with shortcut keys while DOS programs run in
 * Standard mode (tests/swap.sh, scenarios hotwin and hotdos).
 *
 * "Hot One" (Ctrl+Alt+N), "Hot Two" (minimised, Ctrl+Shift+K), "Hidden"
 * (Ctrl+Alt+H) and "Cold" (no key). Each second it gives DOS programs'
 * windows that have none a key: Ctrl+Alt+A, the next one Ctrl+Alt+B.
 * C:\SWHK.LOG: what its windows are told.
 */
#include <windows.h>
#ifndef WM_SETHOTKEY
#define WM_SETHOTKEY 0x0032
#define WM_GETHOTKEY 0x0033
#endif
BOOL FAR PASCAL IsWinOldApTask(HTASK);
void FAR PASCAL WaitEvent(HTASK);
BOOL FAR PASCAL InitApp(HINSTANCE);
extern WORD __near init_regs[7];

static HWND w[4];
static const char *const titles[4] = { "Hot One", "Hot Two", "Hidden", "Cold" };
static const WORD keys[4] = { 0x064E, 0x034B, 0x0648, 0 };
static HWND given[4];
static int ngiven;

/** @brief A line for the log; the file is closed each time. */
static void line(const char *s)
{
    HFILE f = _lopen("C:\\SWHK.LOG", OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\SWHK.LOG", 0);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lwrite(f, "\r\n", 2);
    _lclose(f);
}

/** @brief Keys for the DOS programs' windows. */
static void give(void)
{
    HWND h;
    int i;
    char b[80];
    for (h = GetWindow(GetDesktopWindow(), GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!IsWinOldApTask(GetWindowTask(h)) || !IsWindowVisible(h))
            continue;
        for (i = 0; i < ngiven && given[i] != h; i++) ;
        if (i < ngiven || ngiven == 4)
            continue;
        given[ngiven] = h;
        wsprintf(b, "key %c: %ld", 'A' + ngiven, SendMessage(h, WM_SETHOTKEY, 0x0641 + ngiven, 0L));
        ngiven++;
        line(b);
    }
}

/** @brief All four windows' procedure. */
LRESULT FAR PASCAL __export __loadds Proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static const struct { UINT m; const char *n; } names[] = {
        { WM_ACTIVATE, "ACTIVATE" }, { WM_ACTIVATEAPP, "ACTIVATEAPP" }, { WM_SYSCOMMAND, "SYSCOMMAND" },
        { WM_QUERYOPEN, "QUERYOPEN" }, { WM_SHOWWINDOW, "SHOWWINDOW" }, { WM_SIZE, "SIZE" },
        { WM_GETHOTKEY, "GETHOTKEY" }, { WM_WINDOWPOSCHANGING, "POSCHANGING" }
    };
    char b[100], t[20];
    int i;
    if (m == WM_TIMER) {
        give();
        return 0;
    }
    if (m == WM_DESTROY && h == w[0])
        PostQuitMessage(0);
    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        if (names[i].m == m && w[3]) {
            t[0] = 0;
            GetWindowText(h, t, sizeof t);
            if (m == WM_WINDOWPOSCHANGING)
                wp = ((WINDOWPOS FAR *)lp)->flags;
            wsprintf(b, "%s %s %04X", (LPSTR)t, (LPSTR)names[i].n, m == WM_ACTIVATEAPP ? wp != 0 : wp);
            line(b);
        }
    return DefWindowProc(h, m, wp, lp);
}

/** @brief The program. */
int __cdecl tmain(void)
{
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    WNDCLASS c;
    MSG m;
    int i;
    WaitEvent(0);
    InitApp(hi);
    c.style = 0; c.lpfnWndProc = Proc; c.cbClsExtra = c.cbWndExtra = 0;
    c.hInstance = hi; c.hIcon = LoadIcon(NULL, IDI_APPLICATION); c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); c.lpszMenuName = NULL; c.lpszClassName = "SWHK";
    RegisterClass(&c);
    for (i = 0; i < 4; i++) {
        w[i] = CreateWindow("SWHK", titles[i], WS_OVERLAPPEDWINDOW, 380, 20 + 90 * i, 200, 80, NULL, NULL, hi, NULL);
        if (keys[i])
            SendMessage(w[i], WM_SETHOTKEY, keys[i], 0L);
        if (i != 2)
            ShowWindow(w[i], i == 1 ? SW_SHOWMINNOACTIVE : SW_SHOWNOACTIVATE);
        SetWindowPos(w[i], (HWND)1, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);     /* below Program Manager */
    }
    SetTimer(w[0], 1, 1000, NULL);
    while (GetMessage(&m, NULL, 0, 0))
        DispatchMessage(&m);
    return 0;
}
