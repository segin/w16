/**
 * @file us61.c
 * @brief Probe US61: what a specification of 3.1's USER claims about
 * windows and messages, asked of the real one: metrics and parameters at
 * their limits, the order of messages in a window's life, activation after
 * a window goes, SetWindowPos's flags, the queue, hooks, timers, the
 * clipboard, classes. Run as the shell (boot-test case uspec): its log with
 * w16's USER the same as on 3.1. US61N.EXE is the same program marked for
 * Windows 3.1, not 3.0: USER treats the two differently.
 */
#include <windows.h>

#define TK_REF "us61ref.h"
#include "tklog.h"

#ifndef SPI_GETICONTITLELOGFONT
#define SPI_GETICONTITLELOGFONT 31
#endif
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static HINSTANCE hinst;
static HWND wa, wb, wc;                 /* the windows that are logged: a, b, c */
static BOOL logging, redirect;
static char creating = '?';             /* the one being made */

static const struct { UINT m; const char *n; } names[] = {
    { 0x0001, "CREATE" }, { 0x0002, "DESTROY" }, { 0x0003, "MOVE" }, { 0x0005, "SIZE" }, { 0x0006, "ACTIVATE" }, { 0x0007, "SETFOCUS" },
    { 0x0008, "KILLFOCUS" }, { 0x0009, "SETVISIBLE" }, { 0x000A, "ENABLE" }, { 0x000F, "PAINT" }, { 0x0010, "CLOSE" }, { 0x0013, "QUERYOPEN" },
    { 0x0014, "ERASEBKGND" }, { 0x0018, "SHOWWINDOW" }, { 0x001A, "WININICHANGE" }, { 0x001C, "ACTIVATEAPP" }, { 0x001F, "CANCELMODE" },
    { 0x0022, "CHILDACTIVATE" }, { 0x0024, "GETMINMAXINFO" }, { 0x0026, "PAINTICON" }, { 0x0027, "ICONERASEBKGND" }, { 0x0046, "POSCHANGING" },
    { 0x0047, "POSCHANGED" }, { 0x0081, "NCCREATE" }, { 0x0082, "NCDESTROY" }, { 0x0083, "NCCALCSIZE" }, { 0x0085, "NCPAINT" }, { 0x0086, "NCACTIVATE" },
    { 0x0111, "COMMAND" }, { 0x0113, "TIMER" }, { 0x0118, "SYSTIMER" }, { 0x0210, "PARENTNOTIFY" }, { 0x0305, "RENDERFORMAT" }, { 0x0306, "RENDERALLFORMATS" },
    { 0x0307, "DESTROYCLIPBOARD" }, { 0x0308, "DRAWCLIPBOARD" }, { 0x030D, "CHANGECBCHAIN" }, { 0x0400, "USER" }, { 0x0401, "USER1" }
};
static char letter(HWND h) { return h && h == wa ? 'a' : h && h == wb ? 'b' : h && h == wc ? 'c' : h ? creating : '-'; }

LRESULT FAR PASCAL __export __loadds wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int i;
    char b[80];
    if (logging)
        for (i = 0; i < sizeof names / sizeof names[0]; i++)
            if (names[i].m == m) {
                WORD v = 0;
                switch (m) {
                case WM_ACTIVATE: case WM_NCACTIVATE: case WM_ENABLE: case WM_SHOWWINDOW: case WM_SIZE: case WM_NCCALCSIZE: case WM_ACTIVATEAPP:
                    v = m == WM_ACTIVATEAPP || m == WM_NCACTIVATE ? wp != 0 : wp;
                    break;
                case WM_PARENTNOTIFY: v = wp; break;
                case 0x0046: case 0x0047: v = ((WINDOWPOS FAR *)lp)->flags; break;
                }
                wsprintf(b, "MSG %c %s %04X\r\n", letter(h), (LPSTR)names[i].n, v);
                out(b);
            }
    if (m == WM_KILLFOCUS && redirect && h == wa) {
        redirect = FALSE;
        SetFocus(wc);
        return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}

static void step(const char *s) { out("-- "); out(s); out("\r\n"); }
/** @brief All messages that wait, dispatched. */
static void drain(void)
{
    MSG m;
    int n = 0;
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE) && n++ < 200)
        DispatchMessage(&m);
}
static HWND make(char c, DWORD style, HWND parent, int x, int y, int cx, int cy)
{
    HWND h;
    creating = c;
    h = CreateWindow("US61", "Probe", style, x, y, cx, cy, parent, NULL, hinst, NULL);
    creating = '?';
    return h;
}
static void rect(const char *name, HWND h)
{
    RECT r;
    char b[80];
    GetWindowRect(h, &r);
    wsprintf(b, "OBS %s=%d,%d,%d,%d\r\n", (LPSTR)name, r.left, r.top, r.right, r.bottom);
    out(b);
}
static void ini(const char *name, const char *sec, const char *key)
{
    char v[60], b[120];
    GetProfileString(sec, key, "(none)", v, sizeof v);
    wsprintf(b, "OBS %s=%s\r\n", (LPSTR)name, (LPSTR)v);
    out(b);
}

static void t_metrics(void)
{
    int i;
    char n[20];
    for (i = -1; i < 45; i++) {
        if (i == SM_DEBUG || i == SM_MOUSEPRESENT)
            continue;
        wsprintf(n, "sm.%d", i);
        obs(n, GetSystemMetrics(i));
    }
    obs("baseunits.x", LOWORD(GetDialogBaseUnits()));
    obs("baseunits.y", HIWORD(GetDialogBaseUnits()));
}
static void t_spi(void)
{
    static const WORD sets[] = { 50, 51, 49, 0, 3 };
    LOGFONT lf;
    int i, v;
    char n[24];
    for (i = 0; i < 5; i++) {
        v = -1;
        wsprintf(n, "border.%d", sets[i]);
        SystemParametersInfo(SPI_SETBORDER, sets[i], NULL, 0);
        SystemParametersInfo(SPI_GETBORDER, 0, &v, 0);
        obs(n, v);
    }
    SystemParametersInfo(SPI_SETBEEP, TRUE, NULL, SPIF_UPDATEINIFILE);
    ini("ini.beep1", "windows", "Beep");
    SystemParametersInfo(SPI_SETBEEP, FALSE, NULL, SPIF_UPDATEINIFILE);
    ini("ini.beep0", "windows", "Beep");
    for (i = 0; i < sizeof lf; i++) ((BYTE *)&lf)[i] = 0xAA;
    obs("titlefont0", SystemParametersInfo(SPI_GETICONTITLELOGFONT, 0, &lf, 0));
    obs("titlefont0.byte", ((BYTE *)&lf)[0]);
    obs("titlefont4", SystemParametersInfo(SPI_GETICONTITLELOGFONT, 4, &lf, 0));
    obs("titlefont4.byte3", ((BYTE *)&lf)[3]);
    obs("titlefont4.byte4", ((BYTE *)&lf)[4]);
    SystemParametersInfo(SPI_SETFASTTASKSWITCH, 2, NULL, 0); v = -1;
    SystemParametersInfo(SPI_GETFASTTASKSWITCH, 0, &v, 0); obs("fast2", v);
    SystemParametersInfo(SPI_SETFASTTASKSWITCH, 1, NULL, 0); v = -1;
    SystemParametersInfo(SPI_GETFASTTASKSWITCH, 0, &v, 0); obs("fast1", v);
    SystemParametersInfo(SPI_SETGRIDGRANULARITY, 5, NULL, 0); v = -1;
    SystemParametersInfo(SPI_GETGRIDGRANULARITY, 0, &v, 0); obs("grid5", v);
    SystemParametersInfo(SPI_SETGRIDGRANULARITY, 0, NULL, 0); v = -1;
    SystemParametersInfo(SPI_GETGRIDGRANULARITY, 0, &v, 0); obs("grid0", v);
    SystemParametersInfo(SPI_ICONHORIZONTALSPACING, 10, NULL, 0); obs("iconh10", GetSystemMetrics(SM_CXICONSPACING));
    SystemParametersInfo(SPI_ICONHORIZONTALSPACING, 75, NULL, 0); obs("iconh75", GetSystemMetrics(SM_CXICONSPACING));
    SystemParametersInfo(SPI_SETMENUDROPALIGNMENT, 5, NULL, SPIF_UPDATEINIFILE); obs("drop5", GetSystemMetrics(SM_MENUDROPALIGNMENT));
    ini("ini.drop5", "windows", "MenuDropAlignment");
    SystemParametersInfo(SPI_SETMENUDROPALIGNMENT, 0, NULL, SPIF_UPDATEINIFILE);
    obs("spi7", SystemParametersInfo(7, 0, &v, 0));
    obs("spi9", SystemParametersInfo(9, 0, &v, 0));
    obs("spi37", SystemParametersInfo(37, 0, &v, 0));
    obs("pattern-1", SystemParametersInfo(SPI_SETDESKPATTERN, (WORD)-1, "x", 0));
}
static void t_life(void)
{
    logging = TRUE;
    step("create a"); wa = make('a', WS_OVERLAPPEDWINDOW, NULL, 20, 20, 200, 150);
    step("show a"); ShowWindow(wa, SW_SHOWNORMAL);
    step("drain"); drain();
    step("child b"); wb = make('b', WS_CHILD | WS_BORDER, wa, 5, 5, 60, 40);
    step("show b"); ShowWindow(wb, SW_SHOW);
    step("drain"); drain();
    step("move a"); MoveWindow(wa, 30, 40, 220, 160, TRUE);
    step("drain"); drain();
    step("minimize a"); ShowWindow(wa, SW_MINIMIZE);
    step("drain"); drain();
    step("restore a"); ShowWindow(wa, SW_RESTORE);
    step("drain"); drain();
    step("maximize a"); ShowWindow(wa, SW_SHOWMAXIMIZED);
    step("drain"); drain();
    step("restore a 2"); ShowWindow(wa, SW_RESTORE);
    step("drain"); drain();
    step("hide a"); ShowWindow(wa, SW_HIDE);
    step("show a 2"); ShowWindow(wa, SW_SHOW);
    step("drain"); drain();
    step("disable a"); EnableWindow(wa, FALSE);
    step("enable a"); EnableWindow(wa, TRUE);
    step("flash a"); obs("flash1", FlashWindow(wa, TRUE) != 0); obs("flash0", FlashWindow(wa, FALSE) != 0);
    step("drain"); drain();
    step("destroy a"); DestroyWindow(wa);
    drain();
    logging = FALSE;
    wa = wb = NULL;
}
static void three(DWORD style)
{
    wa = make('a', style | WS_VISIBLE, NULL, 10, 10, 100, 80);
    wb = make('b', style | WS_VISIBLE, NULL, 40, 40, 100, 80);
    wc = make('c', style | WS_VISIBLE, NULL, 70, 70, 100, 80);
    drain();
}
static void gone(void)
{
    if (IsWindow(wa)) DestroyWindow(wa);
    if (IsWindow(wb)) DestroyWindow(wb);
    if (IsWindow(wc)) DestroyWindow(wc);
    wa = wb = wc = NULL;
    drain();
}
static void who(const char *name)
{
    char b[60];
    wsprintf(b, "OBS %s=active %c focus %c\r\n", (LPSTR)name, letter(GetActiveWindow()), letter(GetFocus()));
    out(b);
}
static void t_activate(void)
{
    HWND p;
    three(WS_OVERLAPPEDWINDOW);
    who("act.start");
    logging = TRUE;
    step("activate a"); SetActiveWindow(wa);
    logging = FALSE; drain(); who("act.a");
    ShowWindow(wa, SW_MINIMIZE); drain(); who("act.min-a");
    ShowWindow(GetActiveWindow(), SW_HIDE); drain(); who("act.hide");
    ShowWindow(wa, SW_RESTORE); drain(); who("act.restore-a");
    gone();
    three(WS_OVERLAPPEDWINDOW);
    SetActiveWindow(wa); SetActiveWindow(wc); SetActiveWindow(wb);
    DestroyWindow(wb); wb = NULL; drain(); who("act.destroy-b");
    gone();
    three(WS_OVERLAPPEDWINDOW);
    SetActiveWindow(wa); SetActiveWindow(wb);
    EnableWindow(wa, FALSE);
    ShowWindow(wb, SW_HIDE); drain(); who("act.prev-disabled");
    gone();
    three(WS_OVERLAPPEDWINDOW);
    SetActiveWindow(wb);
    SetWindowPos(wb, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER); drain(); who("act.swp-hide");
    gone();
    /* an owned popup gone: its owner */
    three(WS_OVERLAPPEDWINDOW);
    SetActiveWindow(wa);
    p = make('p', WS_POPUP | WS_VISIBLE | WS_BORDER, wa, 0, 0, 50, 50);
    SetActiveWindow(wb); SetActiveWindow(p);
    DestroyWindow(p); drain(); who("act.popup-gone");
    gone();
    three(WS_OVERLAPPEDWINDOW);
    SetFocus(wa); redirect = TRUE;
    SetFocus(wb); drain(); who("focus.redirect");
    gone();
    /* a child minimised: the focus */
    wa = make('a', WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL, 10, 10, 300, 200);
    wb = make('b', WS_CHILD | WS_VISIBLE | WS_CAPTION | WS_MINIMIZEBOX, wa, 0, 0, 100, 60);
    drain(); SetFocus(wb); who("child.focus");
    ShowWindow(wb, SW_MINIMIZE); drain(); who("child.min");
    gone();
    obs("enabled.null", IsWindowEnabled(NULL));
}
static void t_pos(void)
{
    static const WORD f[] = { 0x0800, 0x4000, 0x8000, 0x2000, 0x1000, 0x0400, 0x0200 };
    char n[24];
    HDWP d;
    int i;
    wa = make('a', WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL, 10, 10, 100, 80);
    drain();
    for (i = 0; i < 7; i++) {
        wsprintf(n, "swp.%04X", f[i]);
        obs(n, SetWindowPos(wa, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | f[i]) != 0);
    }
    logging = TRUE;
    step("defer twice");
    d = BeginDeferWindowPos(2);
    d = DeferWindowPos(d, wa, NULL, 10, 30, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    d = DeferWindowPos(d, wa, NULL, 50, 50, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    EndDeferWindowPos(d);
    logging = FALSE;
    rect("defer.rect", wa);
    gone();
    three(WS_OVERLAPPEDWINDOW);
    ShowWindow(wa, SW_MINIMIZE); ShowWindow(wb, SW_MINIMIZE); ShowWindow(wc, SW_MINIMIZE);
    drain();
    rect("icon.a", wa); rect("icon.b", wb); rect("icon.c", wc);
    obs("arrange", ArrangeIconicWindows(GetDesktopWindow()));
    rect("icon.a2", wa); rect("icon.b2", wb); rect("icon.c2", wc);
    gone();
}
static void t_cascade(void)
{
    HWND h[11];
    char n[16];
    int i;
    for (i = 0; i < 11; i++) {
        h[i] = CreateWindow("US61", "x", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, NULL, NULL, hinst, NULL);
        wsprintf(n, "cascade.%d", i);
        rect(n, h[i]);
    }
    for (i = 0; i < 11; i++) DestroyWindow(h[i]);
    h[0] = CreateWindow("US61B", "x", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, NULL, NULL, hinst, NULL);
    rect("cascade.bytealign", h[0]); DestroyWindow(h[0]);
    h[0] = CreateWindow("US61", "x", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, 200, 100, NULL, NULL, hinst, NULL);
    rect("cascade.size", h[0]); DestroyWindow(h[0]);
    h[0] = CreateWindow("US61", "x", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, 600, 420, NULL, NULL, hinst, NULL);
    rect("cascade.big", h[0]); DestroyWindow(h[0]);
    h[0] = CreateWindow("US61", "x", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, 700, 500, NULL, NULL, hinst, NULL);
    rect("cascade.huge", h[0]); DestroyWindow(h[0]);
    h[0] = CreateWindow("US61", "x", WS_OVERLAPPEDWINDOW, 30, 30, CW_USEDEFAULT, 0, NULL, NULL, hinst, NULL);
    rect("cascade.place", h[0]); DestroyWindow(h[0]);
}
static void t_mintrack(void)
{
    static const struct { const char *n; DWORD s; } k[] = {
        { "popup", WS_POPUP }, { "popupborder", WS_POPUP | WS_BORDER }, { "popupthick", WS_POPUP | WS_THICKFRAME },
        { "dlg", WS_POPUP | WS_DLGFRAME }, { "caption", WS_POPUP | WS_CAPTION }, { "over", WS_OVERLAPPED }, { "overthick", WS_OVERLAPPED | WS_THICKFRAME }
    };
    int i;
    HWND h;
    for (i = 0; i < 7; i++) {
        h = make('m', k[i].s, NULL, 50, 50, 1, 1);
        rect(k[i].n, h);
        DestroyWindow(h);
    }
}

static WORD hookn, hookwp;
static HHOOK hh;
LRESULT CALLBACK __export __loadds get_proc(int code, WPARAM wp, LPARAM lp)
{
    if (((MSG FAR *)lp)->message == WM_USER) { hookn++; hookwp = wp; }
    return CallNextHookEx(hh, code, wp, lp);
}
LRESULT CALLBACK __export __loadds cwp_proc(int code, WPARAM wp, LPARAM lp)
{
    hookn++; hookwp = wp;
    return CallNextHookEx(hh, code, wp, lp);
}
static void t_queue(void)
{
    MSG m;
    HHOOK h2;
    wa = make('a', WS_OVERLAPPEDWINDOW, NULL, 0, 0, 50, 50);
    drain();
    PostMessage(wa, WM_USER, 0, 0L);
    PostQuitMessage(7);
    obs("quit.peek1", PeekMessage(&m, wa, WM_USER, WM_USER, PM_REMOVE)); obs("quit.msg1", m.message);
    m.message = 0;
    obs("quit.peek2", PeekMessage(&m, wa, WM_USER, WM_USER, PM_NOREMOVE)); obs("quit.msg2", m.message);
    m.message = 0;
    obs("quit.peek3", PeekMessage(&m, wa, WM_USER, WM_USER, PM_REMOVE)); obs("quit.msg3", m.message); obs("quit.wp", m.wParam);
    obs("quit.peek4", PeekMessage(&m, wa, WM_USER, WM_USER, PM_REMOVE));
    hh = SetWindowsHookEx(WH_GETMESSAGE, (HOOKPROC)get_proc, hinst, GetCurrentTask());
    PostMessage(wa, WM_USER, 0, 0L);
    hookn = 0; hookwp = 0xEEEE;
    PeekMessage(&m, NULL, WM_USER, WM_USER, PM_NOREMOVE); obs("hook.noremove.n", hookn); obs("hook.noremove.wp", hookwp);
    PeekMessage(&m, NULL, WM_USER, WM_USER, PM_REMOVE); obs("hook.remove.n", hookn); obs("hook.remove.wp", hookwp);
    UnhookWindowsHookEx(hh);
    hh = SetWindowsHookEx(WH_CALLWNDPROC, (HOOKPROC)cwp_proc, hinst, GetCurrentTask());
    hookn = 0; hookwp = 0xEEEE;
    SendMessage(wa, WM_USER, 0, 0L); obs("hook.cwp.n", hookn); obs("hook.cwp.wp", hookwp);
    UnhookWindowsHookEx(hh);
    h2 = SetWindowsHookEx(WH_JOURNALRECORD, (HOOKPROC)cwp_proc, hinst, GetCurrentTask()); obs("hook.journaltask", h2 != 0);
    if (h2) UnhookWindowsHookEx(h2);
    h2 = SetWindowsHookEx(11, (HOOKPROC)cwp_proc, hinst, NULL); obs("hook.11", h2 != 0);
    if (h2) UnhookWindowsHookEx(h2);
    h2 = SetWindowsHookEx(WH_CALLWNDPROC, (HOOKPROC)cwp_proc, NULL, GetCurrentTask()); obs("hook.nomod", h2 != 0);
    if (h2) UnhookWindowsHookEx(h2);
    drain();
    gone();
}
static void t_timers(void)
{
    int n = 0, i;
    MSG m;
    DWORD t;
    wa = make('a', WS_OVERLAPPEDWINDOW, NULL, 0, 0, 50, 50);
    while (n < 40 && SetTimer(wa, n + 1, 30000, NULL)) n++;
    obs("timers", n > 31 ? 31 : n);        /* (3.1 has no more; w16 has: ZOI) */
    for (i = 0; i < n; i++) KillTimer(wa, i + 1);
    obs("timer.id0", SetTimer(wa, 0, 30000, NULL)); obs("timer.id0.kill", KillTimer(wa, 0));
    obs("timer.again", SetTimer(wa, 5, 30000, NULL)); obs("timer.again2", SetTimer(wa, 5, 20000, NULL)); obs("timer.kill", KillTimer(wa, 5)); obs("timer.kill2", KillTimer(wa, 5));
    /* one timer due many times: one message */
    SetTimer(wa, 1, 55, NULL);
    for (t = GetTickCount(); GetTickCount() - t < 600; ) ;
    for (n = 0; PeekMessage(&m, wa, WM_TIMER, WM_TIMER, PM_REMOVE | PM_NOYIELD) && n < 20; n++) ;
    obs("timer.piled", n);
    KillTimer(wa, 1);
    gone();
}
static void t_clip(void)
{
    HGLOBAL g;
    HWND old;
    wa = make('a', WS_OVERLAPPEDWINDOW, NULL, 0, 0, 50, 50);
    wb = make('b', WS_OVERLAPPEDWINDOW, NULL, 0, 0, 50, 50);
    drain();
    obs("clip.open", OpenClipboard(wa)); obs("clip.openagain", OpenClipboard(wa)); obs("clip.openother", OpenClipboard(wb));
    logging = TRUE; step("empty"); obs("clip.empty", EmptyClipboard());
    g = GlobalAlloc(GMEM_MOVEABLE, 10); lstrcpy(GlobalLock(g), "text"); GlobalUnlock(g);
    obs("clip.set", SetClipboardData(CF_TEXT, g) != 0);
    obs("clip.set0", SetClipboardData(0, g) != 0);
    step("close"); obs("clip.close", CloseClipboard()); obs("clip.close2", CloseClipboard());
    obs("clip.get.closed", GetClipboardData(CF_TEXT) != 0); obs("clip.enum.closed", EnumClipboardFormats(0)); obs("clip.count", CountClipboardFormats());
    step("viewer a"); old = SetClipboardViewer(wa); obs("clip.viewer.old", old != 0);
    step("viewer b"); old = SetClipboardViewer(wb); obs("clip.viewer.old2", old == wa);
    step("change a out"); obs("clip.change.a", ChangeClipboardChain(wa, NULL));
    step("change b out"); obs("clip.change.b", ChangeClipboardChain(wb, NULL));
    obs("clip.change.none", ChangeClipboardChain(wb, NULL));
    OpenClipboard(wa); EmptyClipboard();
    g = GlobalAlloc(GMEM_MOVEABLE, 10);
    obs("clip.priv.set", SetClipboardData(CF_PRIVATEFIRST, g) != 0);
    EmptyClipboard(); obs("clip.priv.freed", GlobalSize(g) == 0);
    g = GlobalAlloc(GMEM_MOVEABLE, 10);
    SetClipboardData(CF_GDIOBJFIRST, g); EmptyClipboard(); obs("clip.gdiobj.freed", GlobalSize(g) == 0);
    SetClipboardData(CF_TEXT, NULL); CloseClipboard();
    step("owner destroyed with a format promised"); DestroyWindow(wa); wa = NULL;
    obs("clip.after", CountClipboardFormats()); obs("clip.owner", GetClipboardOwner() != 0);
    logging = FALSE;
    gone();
}
static void t_class(void)
{
    WNDCLASS c;
    ATOM a, a2;
    int i;
    for (i = 0; i < sizeof c; i++) ((char *)&c)[i] = 0;
    c.lpfnWndProc = wnd_proc; c.hInstance = hinst; c.lpszClassName = "US61T";
    a = RegisterClass(&c); obs("class.atom", a >= 0xC000); obs("class.again", RegisterClass(&c));
    a2 = GetClassInfo(hinst, "US61T", &c); obs("class.info", a2 == a); obs("class.info.true", a2 == TRUE);
    wa = CreateWindow("US61T", "", WS_POPUP, 0, 0, 1, 1, NULL, NULL, hinst, NULL);
    obs("class.unreg.used", UnregisterClass("US61T", hinst)); DestroyWindow(wa); wa = NULL;
    obs("class.unreg", UnregisterClass("US61T", hinst)); obs("class.unreg2", UnregisterClass("US61T", hinst));
    obs("class.unreg.sys", UnregisterClass("Button", hinst)); obs("class.info.sys", GetClassInfo(NULL, "Button", &c) != 0);
    c.lpszClassName = "Button"; c.hInstance = hinst; c.lpfnWndProc = wnd_proc; c.style = 0;
    obs("class.shadow", RegisterClass(&c) != 0); UnregisterClass("Button", hinst);
}
static int nprop;
BOOL CALLBACK __export __loadds prop_proc(HWND h, LPCSTR s, HANDLE d) { (void)h; (void)s; (void)d; return ++nprop < 2; }
static void t_misc(void)
{
    HWND old, act;
    wa = make('a', WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL, 10, 10, 100, 80);
    wb = make('b', WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL, 50, 50, 100, 80);
    drain();
    obs("prop.none", EnumProps(wa, (PROPENUMPROC)prop_proc));
    SetProp(wa, "One", 1); nprop = 0; obs("prop.one", EnumProps(wa, (PROPENUMPROC)prop_proc));
    SetProp(wa, "Two", 2); SetProp(wa, "Three", 3); nprop = 0; obs("prop.stopped", EnumProps(wa, (PROPENUMPROC)prop_proc));
    obs("prop.get", GetProp(wa, "TWO")); RemoveProp(wa, "One"); RemoveProp(wa, "Two"); RemoveProp(wa, "Three");
    act = GetActiveWindow();
    old = SetSysModalWindow(wa); obs("sysmodal.old", old != 0); obs("sysmodal.active", GetActiveWindow() == act); obs("sysmodal.get", GetSysModalWindow() == wa);
    old = SetSysModalWindow(NULL); obs("sysmodal.back", old == wa); obs("sysmodal.none", GetSysModalWindow() != 0);
    obs("caret.blink", GetCaretBlinkTime());
    CreateCaret(wa, NULL, 0, 0); SetCaretPos(5, 6);
    { POINT p; GetCaretPos(&p); obs("caret.x", p.x); obs("caret.y", p.y); }
    DestroyCaret();
    gone();
}

/** @brief The program. */
int __cdecl tmain(void)
{
    WNDCLASS c;
    int i;
    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    for (i = 0; i < sizeof c; i++) ((char *)&c)[i] = 0;
    c.lpfnWndProc = wnd_proc; c.hInstance = hinst; c.lpszClassName = "US61";
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); c.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClass(&c);
    c.lpszClassName = "US61B"; c.style = CS_BYTEALIGNCLIENT;
    RegisterClass(&c);
    t_metrics(); t_cascade(); t_mintrack(); t_life(); t_activate(); t_pos(); t_queue(); t_timers(); t_clip(); t_class(); t_misc(); t_spi();
    out("US61 end\r\n");
    ExitWindows(0, 0);
    return failures;
}
