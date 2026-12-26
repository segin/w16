/**
 * @file us54.c
 * @brief Probe US54: USER's answers a single program can see, for what the
 *        clean-room USER specifications claim (message queue, timers,
 *        caret, clipboard, installable drivers, hooks, system metrics and
 *        parameters, window and class words, DefWindowProc, the controls'
 *        messages, LockWindowUpdate). Run as the shell (boot-test case
 *        uspec): its log with w16's USER the same as on 3.1.
 *
 * Each answer is an OBS line (tklog.h); handles and other values that
 * depend on the program's layout are logged only as 0 or not, or compared
 * with each other.
 */
#include <windows.h>

#define TK_REF "us54ref.h"
#include "tklog.h"

/* (not in the 3.1 SDK's windows.h) */
#define WM_GETHOTKEY 0x0033
#define SBM_SETPOS (WM_USER + 0)
#define SBM_GETPOS (WM_USER + 1)
#define SBM_SETRANGE (WM_USER + 2)
#define SBM_GETRANGE (WM_USER + 3)
#define SBM_ENABLE_ARROWS (WM_USER + 4)

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static HINSTANCE hinst;
static HWND w, w2;
static int nchanging, nclicked, nlast;
static HMENU od_menu;

/** @brief A DWORD as two OBS lines (name.hi, name.lo). @param name its
 *  name @param v the value */
static void d(const char *name, DWORD v)
{
    char n[48];
    wsprintf(n, "%s.hi", (LPSTR)name);
    obs(n, HIWORD(v));
    wsprintf(n, "%s.lo", (LPSTR)name);
    obs(n, LOWORD(v));
}

/** @brief Whether a value is non-zero, as an OBS line. */
static void nz(const char *name, DWORD v)
{
    obs(name, v != 0);
}

/**
 * @brief The probe's windows' procedure: WM_WINDOWPOSCHANGING and the
 *        buttons' BN_CLICKED counted, then DefWindowProc.
 */
static int od_on;               /* t_odmenu: log WM_MEASUREITEM, WM_DRAWITEM */
static int cmd_log;             /* t_combo: log WM_COMMAND */

LRESULT FAR PASCAL __export __loadds wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (od_on && m == WM_MEASUREITEM) {
        MEASUREITEMSTRUCT FAR *mi = (MEASUREITEMSTRUCT FAR *)lp;
        char b[80];
        wsprintf(b, "MEASURE wp=%u type=%u ctl=%u id=%u h=%u data=%lx\r\n", wp, mi->CtlType,
                 mi->CtlID, mi->itemID, mi->itemHeight, mi->itemData);
        out(b);
        mi->itemWidth = 50;
        mi->itemHeight = 20;
        return TRUE;
    }
    if (od_on && m == WM_DRAWITEM) {
        DRAWITEMSTRUCT FAR *di = (DRAWITEMSTRUCT FAR *)lp;
        char b[120];
        wsprintf(b, "DRAW wp=%u type=%u id=%u act=%u st=%u menu=%d rc=%d,%d,%d,%d data=%lx\r\n", wp,
                 di->CtlType, di->itemID, di->itemAction, di->itemState, (HMENU)di->hwndItem == od_menu,
                 di->rcItem.left, di->rcItem.top, di->rcItem.right, di->rcItem.bottom, di->itemData);
        out(b);
        return TRUE;
    }
    if (cmd_log && m == WM_COMMAND) {
        char b[48];
        wsprintf(b, "CMD id=%u code=%u\r\n", wp, HIWORD(lp));
        out(b);
    }
    if (m == WM_WINDOWPOSCHANGING)
        nchanging++;
    if (m == WM_COMMAND && HIWORD(lp) == BN_CLICKED) {
        nclicked++;
        nlast = wp;
    }
    return DefWindowProc(h, m, wp, lp);
}

/** @brief A timer procedure that does nothing. */
void FAR PASCAL __export __loadds timer_proc(HWND h, UINT m, UINT id, DWORD t)
{
    (void)h, (void)m, (void)id, (void)t;
}

/** @brief A hook procedure that passes everything on. */
LRESULT FAR PASCAL __export __loadds hook_proc(int code, WPARAM wp, LPARAM lp)
{
    (void)code, (void)wp, (void)lp;
    return 0;
}

/** @brief Every message waiting taken off the queue and dropped. */
static void drain(void)
{
    MSG m;
    while (PeekMessage(&m, 0, 0, 0, PM_REMOVE))
        if (m.message == WM_PAINT)
            ValidateRect(m.hwnd, NULL);
}

/** @brief Waits about ms milliseconds without taking messages. */
static void spin(DWORD ms)
{
    DWORD t = GetTickCount();
    while (GetTickCount() - t < ms)
        ;
}

/** @brief The message queue (1.1-1.3 of the message system's spec). */
static void t_queue(void)
{
    MSG m;
    int i, nquit;
    UINT seen[4];
    char n[32];

    drain();
    PostQuitMessage(7);
    PostQuitMessage(9);
    PostMessage(w, WM_USER + 1, 0, 0);
    nquit = 0;
    for (i = 0; i < 4; i++) {
        if (!PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
            wsprintf(n, "quit.%d", i);
            obs(n, 0);
            continue;
        }
        wsprintf(n, "quit.%d", i);
        obs(n, m.message);
        if (m.message == WM_QUIT) {
            nquit++;
            obs("quit.wp", m.wParam);
        }
    }
    obs("quit.n", nquit);

    drain();
    GetQueueStatus(QS_ALLINPUT);
    PostMessage(w, WM_USER + 1, 0, 0);
    d("qs.post1", GetQueueStatus(QS_POSTMESSAGE));
    d("qs.post2", GetQueueStatus(QS_POSTMESSAGE));
    d("qs.all", GetQueueStatus(0xFFFF) & 0x007F007FL);
    obs("inputstate", GetInputState());
    /* a flag PeekMessage does not know */
    obs("peek.bad", PeekMessage(&m, 0, 0, 0, PM_NOREMOVE | 4));
    obs("peek.left", PeekMessage(&m, 0, 0, 0, PM_REMOVE));
    drain();

    /* TranslateMessage: what it returns, what it posts */
    m.hwnd = w;
    m.time = 0;
    m.pt.x = m.pt.y = 0;
    m.message = WM_KEYDOWN;
    m.wParam = VK_SHIFT;
    m.lParam = 0x002A0001L;
    obs("tm.shift", TranslateMessage(&m));
    m.message = WM_KEYUP;
    m.lParam = 0xC02A0001L;
    obs("tm.shiftup", TranslateMessage(&m));
    m.message = WM_CHAR;
    m.wParam = 'a';
    m.lParam = 0x001E0001L;
    obs("tm.char", TranslateMessage(&m));
    m.message = WM_MOUSEMOVE;
    obs("tm.mouse", TranslateMessage(&m));
    m.message = WM_KEYDOWN;
    m.wParam = 'A';
    m.lParam = 0x001E0001L;
    obs("tm.a", TranslateMessage(&m));
    for (i = 0; i < 2; i++) {
        wsprintf(n, "tm.a.post%d", i);
        if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
            obs(n, m.message);
            wsprintf(n, "tm.a.wp%d", i);
            obs(n, m.wParam);
        } else
            obs(n, 0);
    }
    drain();

    /* two of the same message in 0390h-03B0h */
    PostMessage(w, 0x0390, 1, 0);
    PostMessage(w, 0x0390, 2, 0);
    i = 0;
    while (PeekMessage(&m, 0, 0x0390, 0x0390, PM_REMOVE)) {
        wsprintf(n, "coalesce.wp%d", i);
        obs(n, m.wParam);
        i++;
    }
    obs("coalesce.n", i);
    drain();

    obs("regmsg.same", RegisterWindowMessage("US54 message") == RegisterClipboardFormat("US54 message"));
    obs("regmsg.global", GlobalFindAtom("US54 message") != 0);

    /* the order: posted, paint, timer */
    ValidateRect(w, NULL);
    SetTimer(w, 3, 1, NULL);
    spin(200);
    InvalidateRect(w, NULL, FALSE);
    PostMessage(w, WM_USER + 2, 0, 0);
    for (i = 0; i < 3; i++) {
        if (!PeekMessage(&m, w, 0, 0, PM_REMOVE)) {
            seen[i] = 0;
            continue;
        }
        seen[i] = m.message;
        if (m.message == WM_PAINT)
            ValidateRect(w, NULL);
        if (m.message == WM_TIMER)
            KillTimer(w, 3);
    }
    KillTimer(w, 3);
    for (i = 0; i < 3; i++) {
        wsprintf(n, "order.%d", i);
        obs(n, seen[i]);
    }
    drain();
}

/** @brief Timers (4 of the message system's spec). */
static void t_timers(void)
{
    UINT id;
    obs("timer.w0", SetTimer(w, 0, 1000, NULL));
    KillTimer(w, 0);
    obs("timer.w77", SetTimer(w, 77, 1000, NULL));
    obs("timer.w77again", SetTimer(w, 77, 500, NULL));
    obs("timer.kill77", KillTimer(w, 77));
    obs("timer.kill77again", KillTimer(w, 77));
    id = SetTimer(NULL, 0, 1000, (TIMERPROC)timer_proc);
    nz("timer.null0", id);
    obs("timer.killnull", KillTimer(NULL, id));
    id = SetTimer(NULL, 5, 1000, (TIMERPROC)timer_proc);
    nz("timer.null5", id);
    obs("timer.null5is5", id == 5);
    KillTimer(NULL, id);
    obs("timer.kill.none", KillTimer(w, 1234));
    drain();
}

/** @brief The caret (5 of the message system's spec). */
static void t_caret(void)
{
    POINT p;
    UINT bt = GetCaretBlinkTime();
    CreateCaret(w, 0, 2, 10);
    SetCaretPos(5, 6);
    GetCaretPos(&p);
    obs("caret.x", p.x);
    obs("caret.y", p.y);
    CreateCaret(w, 0, 2, 10);
    GetCaretPos(&p);
    obs("caret.newx", p.x);
    obs("caret.newy", p.y);
    SetCaretBlinkTime(300);
    obs("caret.blink", GetCaretBlinkTime());
    SetCaretBlinkTime(bt);
    DestroyCaret();
    GetCaretPos(&p);
    obs("caret.gonex", p.x);
    obs("caret.goney", p.y);
}

/** @brief The clipboard (6 of the message system's spec). */
static void t_clip(void)
{
    HGLOBAL g;
    LPSTR s;
    UINT f;
    int i;
    char n[32];

    obs("clip.open", OpenClipboard(w));
    obs("clip.openagain", OpenClipboard(w));
    obs("clip.openother", OpenClipboard(w2));
    obs("clip.opennull", OpenClipboard(NULL));
    obs("clip.empty", EmptyClipboard());
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 8);
    s = GlobalLock(g);
    lstrcpy(s, "Hi\xE9!");
    GlobalUnlock(g);
    nz("clip.set", (DWORD)(WORD)SetClipboardData(CF_TEXT, g));
    nz("clip.setffff", (DWORD)(WORD)SetClipboardData(CF_BITMAP, (HANDLE)0xFFFF));
    obs("clip.count.open", CountClipboardFormats());
    obs("clip.close", CloseClipboard());
    obs("clip.closeagain", CloseClipboard());
    obs("clip.oem", IsClipboardFormatAvailable(CF_OEMTEXT));
    obs("clip.bitmap", IsClipboardFormatAvailable(CF_BITMAP));
    obs("clip.count", CountClipboardFormats());
    obs("clip.enumclosed", EnumClipboardFormats(0));
    nz("clip.getclosed", (DWORD)(WORD)GetClipboardData(CF_TEXT));
    OpenClipboard(w);
    f = 0;
    for (i = 0; i < 6; i++) {
        f = EnumClipboardFormats(f);
        wsprintf(n, "clip.enum%d", i);
        obs(n, f);
        if (!f)
            break;
    }
    g = GetClipboardData(CF_OEMTEXT);
    nz("clip.getoem", (DWORD)(WORD)g);
    if (g && (s = GlobalLock(g)) != NULL) {
        for (i = 0; i < 5; i++) {
            wsprintf(n, "clip.oem%d", i);
            obs(n, (BYTE)s[i]);
        }
        GlobalUnlock(g);
    }
    EmptyClipboard();
    CloseClipboard();
}

/** @brief Installable drivers (7 of the message system's spec). */
static void t_drivers(void)
{
    UINT i;
    char n[32];
    DRIVERINFOSTRUCT dis;
    for (i = 1; i <= 11; i++) {
        wsprintf(n, "defdrv.%u", i);
        d(n, DefDriverProc(0, 0, i, 0, 0));
    }
    d("defdrv.user", DefDriverProc(0, 0, DRV_USER, 0, 0));
    dis.length = sizeof dis;
    obs("drvinfo.none", GetDriverInfo(0, &dis));
    obs("drvinfo.bad", GetDriverInfo(1, &dis));
    nz("nextdrv", (DWORD)(WORD)GetNextDriver(0, 0));
    nz("nextdrv.badflags", (DWORD)(WORD)GetNextDriver(0, 4));
}

/** @brief System metrics and parameters, resources (9 of the message
 *  system's spec; 1.5 of the core's). */
static void t_system(void)
{
    BOOL b = 0;
    UINT dc = GetDoubleClickTime();
    FARPROC p;
    obs("sm.42", GetSystemMetrics(42));
    obs("sm.43", GetSystemMetrics(43));
    obs("sm.44", GetSystemMetrics(44));
    obs("sm.m1", GetSystemMetrics(-1));
    obs("spi.37", SystemParametersInfo(37, 0, NULL, 0));
    obs("spi.badflag", SystemParametersInfo(SPI_GETBEEP, 0, &b, 4));
    obs("spi.beep", SystemParametersInfo(SPI_GETBEEP, 0, &b, 0));
    obs("spi.beepval", b);
    obs("fsr.3", GetFreeSystemResources(3));
    nz("fsr.0", GetFreeSystemResources(0));
    SetDoubleClickTime(0);
    obs("dblclk.0", GetDoubleClickTime());
    SetDoubleClickTime(dc);
    obs("ehi.1", EnableHardwareInput(TRUE));
    obs("ehi.2", EnableHardwareInput(TRUE));
    p = GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(216));
    if (p) {
        DWORD (FAR PASCAL *usud)(WORD, WORD, WORD, WORD) = (DWORD (FAR PASCAL *)(WORD, WORD, WORD, WORD))p;
        d("usud.9", usud(9, 0, 0, 0));
        nz("usud.4", usud(4, 0, 0, 0));
        nz("usud.5", usud(5, 0, 0, 0));
        d("usud.0", usud(0, 0, 0, 0));
    }
    p = GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(480));
    if (p) {
        WORD (FAR PASCAL *lot)(HANDLE) = (WORD (FAR PASCAL *)(HANDLE))p;
        obs("localobjtype", lot((HANDLE)w));
    }
}

/** @brief Hooks (3 of the message system's spec). */
static void t_hooks(void)
{
    HHOOK hk;
    HOOKPROC hp = (HOOKPROC)hook_proc;
    d("hookex.11", (DWORD)SetWindowsHookEx(11, hp, hinst, 0));
    d("hookex.m2", (DWORD)SetWindowsHookEx(-2, hp, hinst, 0));
    hk = SetWindowsHookEx(WH_JOURNALRECORD, hp, hinst, GetCurrentTask());
    nz("hookex.journaltask", (DWORD)hk);
    if (hk)
        UnhookWindowsHookEx(hk);
    hk = SetWindowsHookEx(WH_SYSMSGFILTER, hp, hinst, GetCurrentTask());
    nz("hookex.sysmsgtask", (DWORD)hk);
    if (hk)
        UnhookWindowsHookEx(hk);
    hk = SetWindowsHookEx(WH_GETMESSAGE, hp, hinst, GetCurrentTask());
    nz("hookex.getmsg", (DWORD)hk);
    obs("hookex.hk", HIWORD((DWORD)hk));
    obs("unhookex", UnhookWindowsHookEx(hk));
    obs("unhookex.bad", UnhookWindowsHookEx((HHOOK)0x12345678L));
    d("hook.11", (DWORD)SetWindowsHook(11, hp));
}

/** @brief Window and class words and longs, styles (4 and 6 of the core's
 *  spec), SetWindowPos's flags. */
static void t_words(void)
{
    HWND h;
    WNDCLASS wc;
    char menu[1] = "";
    DWORD st;

    h = CreateWindowEx(0x40, "US54", "x", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hinst, NULL);
    nz("cwex.40", (DWORD)(WORD)h);
    if (h)
        DestroyWindow(h);
    h = CreateWindow("US54", "x", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hinst, NULL);
    obs("popup.clipsib", (GetWindowLong(h, GWL_STYLE) & WS_CLIPSIBLINGS) != 0);
    SetWindowLong(h, GWL_STYLE, WS_POPUP);
    obs("popup.setclipsib", (GetWindowLong(h, GWL_STYLE) & WS_CLIPSIBLINGS) != 0);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    obs("topmost", (WORD)GetWindowLong(h, GWL_EXSTYLE));
    SetWindowLong(h, GWL_EXSTYLE, 0);
    obs("topmost.keep", (WORD)GetWindowLong(h, GWL_EXSTYLE));
    SetWindowLong(h, GWL_EXSTYLE, 0x00010000L);
    d("topmost.hi", GetWindowLong(h, GWL_EXSTYLE));
    DestroyWindow(h);
    h = CreateWindow("US54", "x", WS_OVERLAPPED, 0, 0, 100, 100, NULL, NULL, hinst, NULL);
    st = GetWindowLong(h, GWL_STYLE);
    obs("overlapped.caption", (st & WS_CAPTION) == WS_CAPTION);
    obs("overlapped.clipsib", (st & WS_CLIPSIBLINGS) != 0);
    DestroyWindow(h);
    h = CreateWindow("US54", "x", WS_POPUP, 0, 0, 10, 10, w, NULL, hinst, NULL);
    obs("owner.word", GetWindowWord(h, GWW_HWNDPARENT) == (WORD)w);
    obs("owner.getparent", GetParent(h) == w);
    DestroyWindow(h);

    /* extra bytes: the class has 4 */
    h = CreateWindow("US54", "x", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hinst, NULL);
    obs("ww.set2", SetWindowWord(h, 2, 0x1234));
    obs("ww.get2", GetWindowWord(h, 2));
    obs("ww.set4", SetWindowWord(h, 4, 0x5678));
    d("wl.set2", SetWindowLong(h, 2, 0x11112222L));
    obs("ww.get2after", GetWindowWord(h, 2));
    d("wl.set0", SetWindowLong(h, 0, 0x33334444L));
    d("wl.get0", GetWindowLong(h, 0));
    obs("ww.getm2", GetWindowWord(h, -2));
    obs("ww.setm2", SetWindowWord(h, -2, 1));
    obs("cw.setmod", SetClassWord(h, GCW_HMODULE, 0x1234) == (WORD)GetModuleHandle("US54"));
    obs("cw.modkept", GetClassWord(h, GCW_HMODULE) == (WORD)GetModuleHandle("US54"));
    obs("cw.setatom", SetClassWord(h, GCW_ATOM, 0x1234) != 0);
    obs("cw.atomkept", GetClassWord(h, GCW_ATOM) != 0x1234);
    obs("cw.extra", GetClassWord(h, GCW_CBWNDEXTRA));

    /* SetWindowPos: 0400h, 4000h */
    nchanging = 0;
    SetWindowPos(h, 0, 5, 5, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    obs("swp.changing", nchanging);
    nchanging = 0;
    SetWindowPos(h, 0, 6, 6, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | 0x0400);
    obs("swp.changing400", nchanging);
    nchanging = 0;
    obs("swp.4000", SetWindowPos(h, 0, 7, 7, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | 0x4000));
    obs("swp.changing4000", nchanging);
    DestroyWindow(h);

    /* RegisterClass: an empty menu name, the same name twice */
    wc.style = 0;
    wc.lpfnWndProc = wnd_proc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = hinst;
    wc.hIcon = 0;
    wc.hCursor = 0;
    wc.hbrBackground = 0;
    wc.lpszMenuName = menu;
    wc.lpszClassName = "US54b";
    nz("rc.b", RegisterClass(&wc));
    obs("rc.again", RegisterClass(&wc));
    GetClassInfo(hinst, "US54b", &wc);
    nz("rc.menuname", (DWORD)wc.lpszMenuName);
    UnregisterClass("US54b", hinst);
}

/** @brief DefWindowProc's answers (5 of the controls' spec). */
static void t_defwnd(void)
{
    HWND h = CreateWindow("US54b0", "x", WS_POPUP | WS_VISIBLE, 0, 0, 50, 50, NULL, NULL, hinst, NULL);
    HDC dc;
    RECT r;
    CREATESTRUCT cs;
    d("dwp.queryend", DefWindowProc(h, WM_QUERYENDSESSION, 0, 0));
    d("dwp.queryopen", DefWindowProc(h, WM_QUERYOPEN, 0, 0));
    d("dwp.vkey", DefWindowProc(h, WM_VKEYTOITEM, 0, 0));
    d("dwp.char", DefWindowProc(h, WM_CHARTOITEM, 0, 0));
    d("dwp.mouseact", DefWindowProc(h, WM_MOUSEACTIVATE, (WPARAM)w, MAKELONG(HTCLIENT, WM_LBUTTONDOWN)));
    d("dwp.setcursor", DefWindowProc(h, WM_SETCURSOR, (WPARAM)h, MAKELONG(HTCLIENT, WM_MOUSEMOVE)));
    d("dwp.setcursor.err", DefWindowProc(h, WM_SETCURSOR, (WPARAM)h, MAKELONG(HTERROR, WM_MOUSEMOVE)));
    d("dwp.ncact", DefWindowProc(h, WM_NCACTIVATE, 0, 0));
    d("dwp.getdlgcode", DefWindowProc(h, WM_GETDLGCODE, 0, 0));
    d("dwp.cancelmode", DefWindowProc(h, WM_CANCELMODE, 0, 0));
    d("dwp.gethotkey", DefWindowProc(h, WM_GETHOTKEY, 0, 0));
    d("dwp.textlen", DefWindowProc(h, WM_GETTEXTLENGTH, 0, 0));
    d("dwp.hit.client", DefWindowProc(h, WM_NCHITTEST, 0, MAKELONG(25, 25)));
    d("dwp.hit.out", DefWindowProc(h, WM_NCHITTEST, 0, MAKELONG(300, 300)));
    dc = GetDC(h);
    d("dwp.erase.nobrush", DefWindowProc(h, WM_ERASEBKGND, (WPARAM)dc, 0));
    nz("dwp.ctlcolor", DefWindowProc(h, WM_CTLCOLOR, (WPARAM)dc, MAKELONG(h, CTLCOLOR_BTN)));
    ReleaseDC(h, dc);
    cs.lpszName = NULL;
    cs.lpszClass = "US54b0";
    d("dwp.nccreate", DefWindowProc(h, WM_NCCREATE, 0, (LPARAM)(CREATESTRUCT FAR *)&cs));
    DefWindowProc(h, WM_SETREDRAW, FALSE, 0);
    obs("dwp.noredraw.vis", (GetWindowLong(h, GWL_STYLE) & WS_VISIBLE) != 0);
    DefWindowProc(h, WM_SETREDRAW, TRUE, 0);
    obs("dwp.redraw.vis", (GetWindowLong(h, GWL_STYLE) & WS_VISIBLE) != 0);

    /* LockWindowUpdate */
    obs("lwu.lock", LockWindowUpdate(h));
    obs("lwu.other", LockWindowUpdate(w));
    obs("lwu.same", LockWindowUpdate(h));
    dc = GetDC(h);
    obs("lwu.clip", GetClipBox(dc, &r));
    ReleaseDC(h, dc);
    dc = GetDCEx(h, NULL, DCX_LOCKWINDOWUPDATE);
    obs("lwu.clipex", dc ? GetClipBox(dc, &r) : 0xEEEE);
    if (dc)
        ReleaseDC(h, dc);
    dc = GetDCEx(h, NULL, 0);
    nz("gdcx.0", (DWORD)(WORD)dc);
    if (dc)
        ReleaseDC(h, dc);
    dc = GetDCEx(h, NULL, DCX_CACHE);
    obs("gdcx.cache.clip", dc ? GetClipBox(dc, &r) : 0xEEEE);
    if (dc)
        ReleaseDC(h, dc);
    dc = GetDCEx(h, NULL, DCX_CACHE | DCX_LOCKWINDOWUPDATE);
    obs("gdcx.cachelock.clip", dc ? GetClipBox(dc, &r) : 0xEEEE);
    if (dc)
        ReleaseDC(h, dc);
    dc = GetDCEx(h, NULL, DCX_WINDOW | DCX_CACHE | DCX_LOCKWINDOWUPDATE);
    obs("gdcx.wincachelock.clip", dc ? GetClipBox(dc, &r) : 0xEEEE);
    if (dc)
        ReleaseDC(h, dc);
    dc = GetWindowDC(h);
    obs("lwu.windc.clip", dc ? GetClipBox(dc, &r) : 0xEEEE);
    if (dc)
        ReleaseDC(h, dc);
    dc = GetDC(w);
    obs("lwu.otherdc.clip", dc ? GetClipBox(dc, &r) : 0xEEEE);
    if (dc)
        ReleaseDC(w, dc);
    obs("lwu.unlock", LockWindowUpdate(NULL));
    obs("lwu.unlock2", LockWindowUpdate(NULL));
    DestroyWindow(h);
    drain();
}

/** @brief A control made as a child of w. */
static HWND ctl(const char *cls, DWORD style, int id)
{
    return CreateWindow(cls, "", WS_CHILD | WS_VISIBLE | style, 10, 10, 100, 60, w, (HMENU)id, hinst, NULL);
}

/** @brief A button's check and state after BM_SETCHECK of each value. */
static void checks(const char *name, DWORD style)
{
    HWND b = ctl("Button", style, 101);
    static const WORD v[] = {0, 1, 2, 3, 4, 0x101};
    int i;
    char n[40];
    for (i = 0; i < 6; i++) {
        SendMessage(b, BM_SETCHECK, v[i], 0);
        wsprintf(n, "%s.check%x", (LPSTR)name, v[i]);
        obs(n, (WORD)SendMessage(b, BM_GETCHECK, 0, 0));
        wsprintf(n, "%s.state%x", (LPSTR)name, v[i]);
        obs(n, (WORD)SendMessage(b, BM_GETSTATE, 0, 0));
    }
    SendMessage(b, BM_SETSTATE, 1, 0);
    wsprintf(n, "%s.pushed", (LPSTR)name);
    obs(n, (WORD)SendMessage(b, BM_GETSTATE, 0, 0));
    SendMessage(b, BM_SETSTATE, 0, 0);
    wsprintf(n, "%s.dlgcode", (LPSTR)name);
    obs(n, (WORD)SendMessage(b, WM_GETDLGCODE, 0, 0));
    wsprintf(n, "%s.hit", (LPSTR)name);
    obs(n, (WORD)SendMessage(b, WM_NCHITTEST, 0, MAKELONG(60, 40)));
    DestroyWindow(b);
}

/** @brief The controls' messages (2 of the controls' spec). */
static void t_controls(void)
{
    HWND c;
    HICON ic;
    RECT r;
    int lo, hi;
    char buf[8];
    BOOL ok;
    static const char *const ints[] = {"+32768", "-32768", "32767", "65535", "65536", " 12", "12x", "",
                                       "-0", "+5", "5 ", " 5 6", "7\t" };
    int i;
    char n[32];

    checks("cb", BS_CHECKBOX);
    checks("3s", BS_3STATE);
    checks("rb", BS_RADIOBUTTON);
    checks("pb", BS_PUSHBUTTON);
    checks("dpb", BS_DEFPUSHBUTTON);
    checks("gb", BS_GROUPBOX);
    checks("ar", BS_AUTORADIOBUTTON);

    /* the undocumented 0463h */
    c = ctl("Button", BS_PUSHBUTTON, 102);
    nclicked = 0;
    nlast = 0;
    SendMessage(c, 0x0463, 0, 0);
    obs("b463.clicked", nclicked);
    obs("b463.id", nlast);
    drain();
    obs("b463.clickedlater", nclicked);
    DestroyWindow(c);

    c = ctl("Static", SS_LEFT, 103);
    obs("st.dlgcode", (WORD)SendMessage(c, WM_GETDLGCODE, 0, 0));
    obs("st.hit", (WORD)SendMessage(c, WM_NCHITTEST, 0, MAKELONG(30, 30)));
    obs("st.erase", (WORD)SendMessage(c, WM_ERASEBKGND, 0, 0));
    DestroyWindow(c);
    c = ctl("Static", SS_ICON, 104);
    GetWindowRect(c, &r);
    obs("sti.cx", r.right - r.left);
    obs("sti.cy", r.bottom - r.top);
    ic = LoadIcon(NULL, IDI_HAND);
    nz("sti.set", (DWORD)(WORD)SendMessage(c, STM_SETICON, (WPARAM)ic, 0));
    obs("sti.get", (HICON)(WORD)SendMessage(c, STM_GETICON, 0, 0) == ic);
    GetWindowRect(c, &r);
    obs("sti.cx2", r.right - r.left);
    obs("sti.cy2", r.bottom - r.top);
    obs("sti.set2", (HICON)(WORD)SendMessage(c, STM_SETICON, 0, 0) == ic);
    DestroyWindow(c);

    c = ctl("ScrollBar", SBS_HORZ, 105);
    d("sb.setrange", SendMessage(c, SBM_SETRANGE, 0, MAKELONG(5, 50)));
    d("sb.getrange", SendMessage(c, SBM_GETRANGE, 0, 0));
    GetScrollRange(c, SB_CTL, &lo, &hi);
    obs("sb.lo", lo);
    obs("sb.hi", hi);
    d("sb.setpos", SendMessage(c, SBM_SETPOS, 100, 0));
    d("sb.getpos", SendMessage(c, SBM_GETPOS, 0, 0));
    obs("sb.pos", GetScrollPos(c, SB_CTL));
    d("sb.setpos2", SendMessage(c, SBM_SETPOS, 1, 0));
    d("sb.getpos2", SendMessage(c, SBM_GETPOS, 0, 0));
    d("sb.enable", SendMessage(c, SBM_ENABLE_ARROWS, ESB_DISABLE_LTUP, 0));
    obs("sb.dlgcode", (WORD)SendMessage(c, WM_GETDLGCODE, 0, 0));
    DestroyWindow(c);

    c = ctl("Edit", 0, 106);
    obs("ed.dlgcode", (WORD)SendMessage(c, WM_GETDLGCODE, 0, 0));
    d("ed.sel", SendMessage(c, EM_GETSEL, 0, 0));
    for (i = 0; i < sizeof ints / sizeof ints[0]; i++) {
        lstrcpy(buf, ints[i]);
        SetWindowText(c, buf);
        ok = 77;
        wsprintf(n, "gdi.s%d", i);
        obs(n, GetDlgItemInt(w, 106, &ok, TRUE));
        wsprintf(n, "gdi.s%d.ok", i);
        obs(n, ok);
        ok = 77;
        wsprintf(n, "gdi.u%d", i);
        obs(n, GetDlgItemInt(w, 106, &ok, FALSE));
        wsprintf(n, "gdi.u%d.ok", i);
        obs(n, ok);
    }
    DestroyWindow(c);
    c = ctl("Edit", ES_MULTILINE, 107);
    obs("edm.dlgcode", (WORD)SendMessage(c, WM_GETDLGCODE, 0, 0));
    {
        MSG km;
        km.hwnd = c;
        km.message = WM_KEYDOWN;
        km.lParam = 0x001C0001L;
        km.time = 0;
        km.pt.x = km.pt.y = 0;
        km.wParam = VK_RETURN;
        obs("edm.dlgcode.ret", (WORD)SendMessage(c, WM_GETDLGCODE, VK_RETURN, (LPARAM)(MSG FAR *)&km));
        km.wParam = VK_ESCAPE;
        obs("edm.dlgcode.esc", (WORD)SendMessage(c, WM_GETDLGCODE, VK_ESCAPE, (LPARAM)(MSG FAR *)&km));
        km.wParam = VK_TAB;
        obs("edm.dlgcode.tab", (WORD)SendMessage(c, WM_GETDLGCODE, VK_TAB, (LPARAM)(MSG FAR *)&km));
    }
    DestroyWindow(c);
    c = ctl("Edit", ES_MULTILINE | ES_WANTRETURN, 107);
    obs("edmw.dlgcode", (WORD)SendMessage(c, WM_GETDLGCODE, 0, 0));
    DestroyWindow(c);

    c = ctl("ListBox", 0, 108);
    obs("lb.dlgcode", (WORD)SendMessage(c, WM_GETDLGCODE, 0, 0));
    SendMessage(c, LB_ADDSTRING, 0, (LPARAM)(LPSTR)"one");
    SendMessage(c, LB_ADDSTRING, 0, (LPARAM)(LPSTR)"two");
    obs("lb.find.m2", (WORD)SendMessage(c, LB_FINDSTRING, (WPARAM)-2, (LPARAM)(LPSTR)"one"));
    obs("lb.find.big", (WORD)SendMessage(c, LB_FINDSTRING, 5, (LPARAM)(LPSTR)"one"));
    obs("lb.selcount", (WORD)SendMessage(c, LB_GETSELCOUNT, 0, 0));
    obs("lb.setsel", (WORD)SendMessage(c, LB_SETSEL, 1, 0));
    obs("lb.setcursel.out", (WORD)SendMessage(c, LB_SETCURSEL, 5, 0));
    obs("lb.cursel", (WORD)SendMessage(c, LB_GETCURSEL, 0, 0));
    DestroyWindow(c);
    c = ctl("ListBox", LBS_MULTIPLESEL, 109);
    SendMessage(c, LB_ADDSTRING, 0, (LPARAM)(LPSTR)"one");
    obs("lbm.setcursel", (WORD)SendMessage(c, LB_SETCURSEL, 0, 0));
    obs("lbm.selcount", (WORD)SendMessage(c, LB_GETSELCOUNT, 0, 0));
    obs("lbm.setsel", (WORD)SendMessage(c, LB_SETSEL, 1, 0));
    obs("lbm.selcount2", (WORD)SendMessage(c, LB_GETSELCOUNT, 0, 0));
    DestroyWindow(c);
    c = ctl("ComboBox", CBS_DROPDOWNLIST, 110);
    obs("cbx.dlgcode", (WORD)SendMessage(c, WM_GETDLGCODE, 0, 0));
    obs("cbx.dropped", (WORD)SendMessage(c, CB_GETDROPPEDSTATE, 0, 0));
    DestroyWindow(c);
    drain();

    d("dlgbase", GetDialogBaseUnits());
    d("checkmark", GetMenuCheckMarkDimensions());
}

/** @brief The update rectangle as four OBS lines. */
static void upd(const char *name, HWND h)
{
    RECT r;
    char n[40];
    wsprintf(n, "%s.has", (LPSTR)name);
    obs(n, GetUpdateRect(h, &r, FALSE));
    wsprintf(n, "%s.l", (LPSTR)name);
    obs(n, r.left);
    wsprintf(n, "%s.t", (LPSTR)name);
    obs(n, r.top);
    wsprintf(n, "%s.r", (LPSTR)name);
    obs(n, r.right);
    wsprintf(n, "%s.b", (LPSTR)name);
    obs(n, r.bottom);
}

/** @brief ScrollWindow and its update region (7.3 of the core's spec), a
 *  CS_OWNDC window's DC after EndPaint (8). */
static void t_scroll(void)
{
    HWND h = CreateWindow("US54", "s", WS_POPUP | WS_VISIBLE, 20, 250, 200, 100, NULL, NULL, hinst, NULL);
    HWND k;
    RECT r, ru;
    HRGN rg;
    PAINTSTRUCT ps;
    HDC dc;
    UpdateWindow(h);
    ValidateRect(h, NULL);
    ScrollWindow(h, 0, 10, NULL, NULL);
    upd("sw.down", h);
    ValidateRect(h, NULL);
    ScrollWindow(h, -15, 0, NULL, NULL);
    upd("sw.left", h);
    ValidateRect(h, NULL);
    SetRect(&r, 10, 10, 50, 50);
    InvalidateRect(h, &r, FALSE);
    ScrollWindow(h, 5, 5, NULL, NULL);
    upd("sw.moved", h);
    ValidateRect(h, NULL);
    SetRect(&r, 0, 0, 100, 50);
    ScrollWindow(h, 0, 10, &r, NULL);
    upd("sw.rect", h);
    ValidateRect(h, NULL);
    SetRect(&r, 0, 0, 100, 50);
    ScrollWindow(h, 0, 10, NULL, &r);
    upd("sw.clip", h);
    ValidateRect(h, NULL);
    /* off the screen's right edge: the part that was not on it */
    SetWindowPos(h, 0, 540, 250, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateWindow(h);
    ValidateRect(h, NULL);
    ScrollWindow(h, -20, 0, NULL, NULL);
    upd("sw.offscreen", h);
    ValidateRect(h, NULL);
    SetWindowPos(h, 0, 20, 250, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateWindow(h);
    ValidateRect(h, NULL);
    /* a child moves with it */
    k = CreateWindow("US54", "k", WS_CHILD | WS_VISIBLE, 10, 10, 30, 30, h, NULL, hinst, NULL);
    UpdateWindow(h);
    ScrollWindow(h, 7, 3, NULL, NULL);
    GetWindowRect(k, &r);
    obs("sw.child.x", r.left - 20);
    obs("sw.child.y", r.top - 250);
    ScrollWindow(h, 7, 3, &r, NULL);
    GetWindowRect(k, &r);
    obs("sw.child.rx", r.left - 20);
    DestroyWindow(k);
    UpdateWindow(h);
    ValidateRect(h, NULL);
    rg = CreateRectRgn(0, 0, 0, 0);
    SetRectEmpty(&ru);
    obs("swx", ScrollWindowEx(h, 0, 12, NULL, NULL, rg, &ru, 0));
    obs("swx.l", ru.left);
    obs("swx.t", ru.top);
    obs("swx.r", ru.right);
    obs("swx.b", ru.bottom);
    upd("swx.noinval", h);
    obs("swx.inv", ScrollWindowEx(h, 0, -12, NULL, NULL, NULL, &ru, SW_INVALIDATE));
    upd("swx.inval", h);
    DeleteObject(rg);
    ValidateRect(h, NULL);
    /* ScrollDC: a clip rectangle that bits come into */
    dc = GetDC(h);
    SetRect(&r, 0, 0, 100, 40);
    SetRect(&ru, 0, 20, 100, 60);
    obs("sdc", ScrollDC(dc, 0, 30, &r, &ru, NULL, &r));
    obs("sdc.l", r.left);
    obs("sdc.t", r.top);
    obs("sdc.r", r.right);
    obs("sdc.b", r.bottom);
    ReleaseDC(h, dc);
    DestroyWindow(h);

    h = CreateWindow("US54own", "o", WS_POPUP | WS_VISIBLE, 20, 250, 200, 100, NULL, NULL, hinst, NULL);
    UpdateWindow(h);
    dc = GetDC(h);
    ReleaseDC(h, dc);
    SetRect(&r, 10, 10, 20, 20);
    InvalidateRect(h, &r, FALSE);
    BeginPaint(h, &ps);
    obs("own.inpaint", GetClipBox(ps.hdc, &r));
    obs("own.inpaint.r", r.right);
    EndPaint(h, &ps);
    obs("own.same", ps.hdc == dc);
    obs("own.after", GetClipBox(dc, &r));
    obs("own.after.r", r.right);
    obs("own.after.b", r.bottom);
    DestroyWindow(h);
    drain();
}

/** @brief Menus (4 of the controls' spec). */
static void t_menus(void)
{
    HMENU m = CreateMenu(), sub = CreatePopupMenu();
    obs("menu.ins.missing", InsertMenu(m, 999, MF_BYCOMMAND | MF_STRING, 5, "x"));
    obs("menu.count", GetMenuItemCount(m));
    AppendMenu(sub, MF_STRING, 10, "a");
    AppendMenu(sub, MF_STRING, 11, "b");
    AppendMenu(m, MF_POPUP, (UINT)sub, "p");
    obs("menu.count2", GetMenuItemCount(m));
    obs("menu.popupid", GetMenuItemID(m, GetMenuItemCount(m) - 1));
    obs("menu.popupstate", GetMenuState(m, GetMenuItemCount(m) - 1, MF_BYPOSITION));
    obs("menu.ismenu", IsMenu(m));
    DestroyMenu(m);
    obs("menu.ismenu.gone", IsMenu(m));
    obs("menu.ismenu.bad", IsMenu((HMENU)0x1234));
}

/** @brief Owner-drawn menu items (4.1 of the controls' spec: 32-bit
 *  itemData), a popup tracked and closed by a posted Esc, then in a bar. */
static void t_odmenu(void)
{
    HMENU m = CreatePopupMenu(), bar;
    HWND h;
    od_menu = m;
    AppendMenu(m, MF_OWNERDRAW, 301, (LPCSTR)0x12345678L);
    AppendMenu(m, MF_OWNERDRAW | MF_CHECKED | MF_GRAYED, 302, (LPCSTR)0xABCD0001L);
    AppendMenu(m, MF_STRING, 303, "Text");
    od_on = 1;
    PostMessage(w, WM_KEYDOWN, VK_DOWN, 0x00500001L);
    PostMessage(w, WM_KEYUP, VK_DOWN, 0xC0500001L);
    PostMessage(w, WM_KEYDOWN, VK_ESCAPE, 0x00010001L);
    PostMessage(w, WM_KEYUP, VK_ESCAPE, 0xC0010001L);
    out("track\r\n");
    TrackPopupMenu(m, 0, 60, 60, 0, w, NULL);
    out("tracked\r\n");
    drain();
    DestroyMenu(m);
    bar = CreateMenu();
    od_menu = bar;
    AppendMenu(bar, MF_STRING, 310, "File");
    AppendMenu(bar, MF_OWNERDRAW, 311, (LPCSTR)0x00C0FFEEL);
    h = CreateWindow("US54", "od", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 300, 250, 250, 120, NULL, bar, hinst,
                     NULL);
    UpdateWindow(h);
    out("bar shown\r\n");
    od_on = 0;
    DestroyWindow(h);
    drain();
}

static char big[2100], src[1600];

/** @brief wsprintf's limits (the audit's H28). */
static void t_wsprintf(void)
{
    int i, n;
    for (i = 0; i < 1500; i++)
        src[i] = (char)('a' + i % 26);
    src[1500] = 0;
    n = wsprintf(big, "%.80s", (LPSTR)src);
    obs("wsp.prec80", n);
    n = wsprintf(big, "%.300s", (LPSTR)src);
    obs("wsp.prec300", n);
    n = wsprintf(big, "%#08x", 0x1F);
    obs("wsp.alt08", n);
    obs_str("wsp.alt08s", big);
    n = wsprintf(big, "a%cb", 0);
    obs("wsp.c0", n);
    obs("wsp.c0.2", (BYTE)big[2]);
    n = wsprintf(big, "%s", (LPSTR)src);
    obs("wsp.big", n);
    obs("wsp.big.1023", (BYTE)big[1023]);
    obs("wsp.big.1024", (BYTE)big[1024]);
    n = wsprintf(big, "%.100d", 5);
    obs("wsp.dprec100", n);
    n = wsprintf(big, "%100d", 5);
    obs("wsp.dwidth100", n);
}

/** @brief A combo box's notifications (the audit's H23): the keys, the
 *  focus, CB_SETCURSEL. */
static void t_combo(void)
{
    static const DWORD styles[3] = {CBS_DROPDOWNLIST, CBS_DROPDOWN, CBS_SIMPLE};
    int k;
    HWND b = CreateWindow("Button", "b", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 200, 10, 40, 20, w,
                          (HMENU)121, hinst, NULL);
    for (k = 0; k < 3; k++) {
        HWND c = CreateWindow("ComboBox", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | styles[k], 10, 10, 120,
                              100, w, (HMENU)120, hinst, NULL);
        char n[24];
        wsprintf(n, "combo %d\r\n", k);
        out(n);
        SendMessage(c, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"one");
        SendMessage(c, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"two");
        SendMessage(c, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"three");
        cmd_log = 1;
        out("setcursel\r\n");
        SendMessage(c, CB_SETCURSEL, 0, 0);
        out("setfocus\r\n");
        SetFocus(c);
        out("down\r\n");
        SendMessage(GetFocus(), WM_KEYDOWN, VK_DOWN, 0x00500001L);
        SendMessage(GetFocus(), WM_KEYUP, VK_DOWN, 0xC0500001L);
        obs("cbx.sel", (WORD)SendMessage(c, CB_GETCURSEL, 0, 0));
        out("killfocus\r\n");
        SetFocus(b);
        if (k == 2) {
            /* (3.1 went no further here in its time: the probe's end
               logged first) */
            cmd_log = 0;
            out("US54 end\r\n");
        }
        drain();
        cmd_log = 0;
        DestroyWindow(c);
    }
    DestroyWindow(b);
    drain();
}

/** @brief The probe's task. @return 0 */
int __cdecl tmain(void)
{
    WNDCLASS wc;
    MSG msg;
    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    out("US54 start\r\n");
    wc.style = 0;
    wc.lpfnWndProc = wnd_proc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 4;
    wc.hInstance = hinst;
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US54";
    RegisterClass(&wc);
    wc.cbWndExtra = 0;
    wc.hbrBackground = 0;
    wc.lpszClassName = "US54b0";
    RegisterClass(&wc);
    wc.style = CS_OWNDC;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "US54own";
    RegisterClass(&wc);
    w = CreateWindow("US54", "US54", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 300, 200, NULL, NULL,
                     hinst, NULL);
    w2 = CreateWindow("US54", "US54 2", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 360, 40, 200, 100, NULL,
                      NULL, hinst, NULL);
    drain();
    out("T queue\r\n");
    t_queue();
    out("T timers\r\n");
    t_timers();
    out("T caret\r\n");
    t_caret();
    out("T clip\r\n");
    t_clip();
    out("T drivers\r\n");
    t_drivers();
    out("T system\r\n");
    t_system();
    out("T hooks\r\n");
    t_hooks();
    out("T words\r\n");
    t_words();
    out("T defwnd\r\n");
    t_defwnd();
    out("T controls\r\n");
    t_controls();
    out("T scroll\r\n");
    t_scroll();
    out("T wsprintf\r\n");
    t_wsprintf();
    out("T odmenu\r\n");
    t_odmenu();
    out("T menus\r\n");
    t_menus();
    out("T combo\r\n");
    t_combo();          /* (its last case logs the end) */
    drain();
    while (GetMessage(&msg, 0, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
