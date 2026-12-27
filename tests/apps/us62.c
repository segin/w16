/**
 * @file us62.c
 * @brief Probe US62: when a TrackPopupMenu menu goes away for the mouse
 *        (ARCHITECTURE.md 10.61; boot-test case trackpop, real input from
 *        tests/scripts/input/trackpop.txt). The client area has a column
 *        for each way to call it, opened by a press (or, column 3, a
 *        release) of a button in it:
 *          0  no rectangle           1  a rectangle around the pointer
 *          2  a rectangle elsewhere  3  on the button's release
 *          4  TPM_RIGHTBUTTON        5  opened again if it ends with the
 *                                       button up, as SimCity does
 *        A WH_MSGFILTER hook writes down the menu's button messages as
 *        SimCity's reads them. The file also has the menu bar's.
 *        And how edit controls change their text's case.
 *        What happens is written down in the window and in US62.LOG.
 *        (OpenWatcom 16-bit Windows)
 */
#include <windows.h>

static HWND wnd;
static HMENU menu;
static int line;
static HFILE lg;

/** @brief A line in the window and the log. */
static void say(LPCSTR s)
{
    HDC dc = GetDC(wnd);
    TextOut(dc, 8 + line / 14 * 150, 180 + line % 14 * 16, s, lstrlen(s));
    ReleaseDC(wnd, dc);
    line++;
    _lwrite(lg, s, lstrlen(s));
    _lwrite(lg, "\r\n", 2);
}

static FARPROC hook;
static HHOOK hhk;

/** @brief The menu's button messages, before it acts on them (the file only). */
LRESULT CALLBACK __export filter(int code, WPARAM w, LPARAM l)
{
    const MSG FAR *m = (const MSG FAR *)l;
    if (code >= 0 && (m->message >= WM_LBUTTONDOWN && m->message <= WM_RBUTTONDBLCLK ||
                      m->message >= WM_NCLBUTTONDOWN && m->message <= WM_NCRBUTTONDBLCLK)) {
        char t[80];
        wsprintf(t, "    hook %d: %04X %s %04X at %d,%d pt %d,%d", code, m->message,
                 (LPSTR)(m->hwnd == wnd ? "owner" : m->hwnd ? "other" : "none"), m->wParam,
                 LOWORD(m->lParam), HIWORD(m->lParam), m->pt.x, m->pt.y);
        _lwrite(lg, t, lstrlen(t));
        _lwrite(lg, "\r\n", 2);
    }
    return CallNextHookEx(hhk, code, w, l);
}

/** @brief The case an edit control with ES_UPPERCASE or ES_LOWERCASE gives its text. */
static void edits(HINSTANCE hi)
{
    static const DWORD st[] = { ES_UPPERCASE, ES_LOWERCASE | ES_MULTILINE, ES_UPPERCASE | ES_LOWERCASE,
        WS_VISIBLE, WS_VISIBLE | ES_MULTILINE, 0, WS_VISIBLE, WS_VISIBLE | WS_DISABLED | ES_READONLY };
    char t[60], o[80];
    int i, k;
    for (i = 0; i < 8; i++) {
        HWND e = CreateWindow("EDIT", i == 5 ? "" : i == 6 ? NULL : "CreAte \xe4\xc4", WS_CHILD | st[i], 0, 0, 200, 30, wnd, 0, hi, 0);
        for (k = 0; k < 4; k++) {
            if (k == 1)
                SetWindowText(e, "SetTexT \xe4\xc4");
            if (k == 2)
                SendMessage(e, EM_REPLACESEL, 0, (LPARAM)(LPSTR)"RepL ");
            if (k == 3)
                SendMessage(e, WM_CHAR, 'q', 1L), SendMessage(e, WM_CHAR, 'Q', 1L);
            GetWindowText(e, t, sizeof t);
            wsprintf(o, "edit %d %d: %s\r\n", i, k, (LPSTR)t);
            _lwrite(lg, o, lstrlen(o));
        }
        SetWindowText(e, "");
        _lwrite(lg, "empty\r\n", 7);
        SetWindowText(e, "");
        DestroyWindow(e);
    }
}

/** @brief What combo boxes with an edit control tell their parent. */
static void combos(HINSTANCE hi)
{
    static const DWORD st[] = { CBS_SIMPLE, CBS_DROPDOWN };
    char o[40];
    int i, k;
    for (i = 0; i < 2; i++) {
        HWND c = CreateWindow("COMBOBOX", "First", WS_CHILD | st[i], 0, 0, 200, 90, wnd, 0, hi, 0);
        HWND e = GetWindow(c, GW_CHILD);
        char cls[20];
        while (e && (GetClassName(e, cls, sizeof cls), lstrcmpi(cls, "EDIT")))
            e = GetNextWindow(e, GW_HWNDNEXT);
        SendMessage(c, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"Item");
        for (k = 0; k < 5; k++) {
            wsprintf(o, "combo %d %d\r\n", i, k);
            _lwrite(lg, o, lstrlen(o));
            switch (k) {
            case 0: SetWindowText(c, "Set"); break;
            case 1: SendMessage(e, WM_CHAR, 'q', 1L); break;
            case 2: SendMessage(c, CB_SETCURSEL, 0, 0L); break;
            case 3: SetWindowText(e, "Edit"); break;
            case 4: SendMessage(e, EM_REPLACESEL, 0, (LPARAM)(LPSTR)"R"); break;
            }
        }
        DestroyWindow(c);
    }
}

/** @brief The menu for column c, the pointer at x, y in the window. */
static void track(int c, int x, int y, BOOL right)
{
    char t[60];
    POINT p, q;
    RECT r;
    BOOL ok;
    p.x = x; p.y = y;
    ClientToScreen(wnd, &p);
    q = p;
    SetRect(&r, p.x - 30, p.y - 30, p.x + 30, p.y + 30);
    if (c == 2)
        OffsetRect(&r, 0, 200);
    wsprintf(t, "%d %s", c, (LPSTR)(right ? "right" : "left"));
    say(t);
    ok = TrackPopupMenu(menu, c == 4 ? TPM_RIGHTBUTTON : 0, q.x + 20, q.y + 20, 0, wnd, c == 1 || c == 2 ? &r : NULL);
    wsprintf(t, "  %d, %s", ok, (LPSTR)(GetAsyncKeyState(right ? VK_RBUTTON : VK_LBUTTON) < 0 ? "down" : "up"));
    say(t);
    if (c == 5 && GetAsyncKeyState(VK_LBUTTON) >= 0) {
        ok = TrackPopupMenu(menu, 0, q.x + 20, q.y + 20, 0, wnd, NULL);
        wsprintf(t, "  again %d", ok);
        say(t);
    }
}

LRESULT FAR PASCAL __export wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char t[80], e[30];
    int c = (int)LOWORD(l) / 100;
    switch (m) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        if (c != 3 && HIWORD(l) < 170)
            track(c, (int)LOWORD(l), (int)HIWORD(l), m == WM_RBUTTONDOWN);
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        if (c == 3 && HIWORD(l) < 170)
            track(c, (int)LOWORD(l), (int)HIWORD(l), m == WM_RBUTTONUP);
        else
        {
            wsprintf(t, "  WM_xBUTTONUP %d,%d", LOWORD(l), HIWORD(l));
            say(t);
        }
        return 0;
    case WM_COMMAND:
        if (LOWORD(l)) {                /* an edit control's notification */
            GetWindowText((HWND)LOWORD(l), e, sizeof e);
            wsprintf(t, "  notify %04X [%s]\r\n", HIWORD(l), (LPSTR)e);
            _lwrite(lg, t, lstrlen(t));
            return 0;
        }
        wsprintf(t, "  chosen %d", w);
        say(t);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG m;
    HMENU bar;
    (void)hp, (void)cmd, (void)show;
    wc.style = 0;
    wc.lpfnWndProc = (WNDPROC)wndproc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = 0;
    wc.lpszClassName = "US62";
    RegisterClass(&wc);
    lg = _lcreat("C:\\US62.LOG", 0);
    menu = CreatePopupMenu();
    AppendMenu(menu, MF_STRING, 1, "One");
    AppendMenu(menu, MF_STRING, 2, "Two");
    AppendMenu(menu, MF_STRING, 3, "Three");
    bar = CreateMenu();
    AppendMenu(bar, MF_POPUP, (UINT)menu, "Menu");
    AppendMenu(bar, MF_STRING, 9, "Nine");
    wnd = CreateWindow("US62", "US62", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, bar, hi, NULL);
    hook = MakeProcInstance((FARPROC)filter, hi);
    hhk = SetWindowsHookEx(WH_MSGFILTER, (HOOKPROC)hook, hi, GetCurrentTask());
    edits(hi);
    combos(hi);
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return 0;
}
