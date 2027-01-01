/**
 * @file us65.c
 * @brief US65.EXE: whose handle GetParent gives (GitHub issue 6: Visual Basic's forms are owned overlapped windows, and took
 *        their place relative to their hidden owner), and whom a control tells that is no child.
 * Run as the shell (boot-test case uspec); TK.LOG in the Windows directory; ends Windows.
 */
#include <windows.h>

extern WORD __cdecl entry_regs[];
static HFILE lf;
static char line[340], got[220];
static HWND wmain, owner;
static BOOL telling, colors;

static void lg(const char *fmt, ...)
{
    int n = wvsprintf(line, fmt, (LPSTR)(&fmt + 1));
    line[n++] = '\r';
    line[n++] = '\n';
    _lwrite(lf, line, n);
}

static LPSTR name(HWND h) { return !h ? "none" : h == wmain ? "main" : h == owner ? "owner" : h == GetDesktopWindow() ? "desktop" : "other"; }

static void add(LPCSTR what, int n)
{
    static char one[40];
    wsprintf(one, " %s(%d)", what, n);
    if (lstrlen(got) + lstrlen(one) < sizeof got)
        lstrcat(got, one);
}

LRESULT CALLBACK __loadds __export proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (telling && h == wmain)
        switch (m) {
        case WM_COMMAND: add("COMMAND", HIWORD(l)); break;
        case WM_VSCROLL: add("VSCROLL", w); break;
        case WM_CTLCOLOR: colors = TRUE; break;    /* (how often, and when, is not the question) */
        }
    return DefWindowProc(h, m, w, l);
}

static HWND make(LPCSTR cls, DWORD style, HWND own)
{
    return CreateWindow(cls, "x", style, 20, 20, 120, 90, own, 0, (HINSTANCE)entry_regs[5], NULL);
}

static void parents(void)
{
    HWND a, c;
    a = make("STATIC", WS_OVERLAPPEDWINDOW, owner);
    lg("owned WS_OVERLAPPEDWINDOW: %s, GWW_HWNDPARENT %s, GW_OWNER %s", name(GetParent(a)), name((HWND)GetWindowWord(a, GWW_HWNDPARENT)),
       name(GetWindow(a, GW_OWNER)));
    c = make("STATIC", WS_CHILD, a);
    lg("a child: its parent %d", GetParent(c) == a);
    SetWindowLong(c, GWL_STYLE, GetWindowLong(c, GWL_STYLE) & ~WS_CHILD);
    lg("WS_CHILD taken away: %s", name(GetParent(c)));
    SetWindowLong(c, GWL_STYLE, GetWindowLong(c, GWL_STYLE) | WS_CHILD);
    SetWindowLong(a, GWL_STYLE, GetWindowLong(a, GWL_STYLE) | WS_POPUP);
    lg("made WS_POPUP: %s", name(GetParent(a)));
    DestroyWindow(a);
    a = make("STATIC", WS_POPUP, owner);
    lg("owned WS_POPUP: %s", name(GetParent(a)));
    SetWindowLong(a, GWL_STYLE, GetWindowLong(a, GWL_STYLE) & ~WS_POPUP);
    lg("WS_POPUP taken away: %s", name(GetParent(a)));
    DestroyWindow(a);
    a = make("STATIC", WS_POPUP | WS_CHILD, owner);
    lg("WS_POPUP | WS_CHILD: %s", name(GetParent(a)));
    DestroyWindow(a);
    a = make("STATIC", WS_OVERLAPPED, owner);
    lg("owned WS_OVERLAPPED: %s", name(GetParent(a)));
    DestroyWindow(a);
    a = make("STATIC", WS_POPUP, 0);
    lg("WS_POPUP without owner: %s", name(GetParent(a)));
    SetParent(a, wmain);
    lg("  put under main: %s", name(GetParent(a)));
    DestroyWindow(a);
    a = make("STATIC", WS_CHILD, wmain);
    SetParent(a, 0);
    lg("a child put under the desktop: %s", name(GetParent(a)));
    DestroyWindow(a);
}

static void controls(void)
{
    static const struct { LPCSTR what; DWORD style; } kinds[] = {
        { "child", WS_CHILD }, { "owned popup", WS_POPUP }, { "owned overlapped", WS_OVERLAPPED },
    };
    static const struct { LPCSTR cls; DWORD style; } classes[] = {
        { "BUTTON", BS_PUSHBUTTON }, { "LISTBOX", LBS_NOTIFY }, { "EDIT", ES_LEFT }, { "COMBOBOX", CBS_DROPDOWNLIST },
        { "SCROLLBAR", SBS_VERT }, { "STATIC", SS_LEFT },
    };
    int k, i;
    HWND c;
    MSG m;
    for (i = 0; i < sizeof classes / sizeof classes[0]; i++)
        for (k = 0; k < 3; k++) {
            got[0] = 0;
            c = make(classes[i].cls, classes[i].style | kinds[k].style | WS_VISIBLE, wmain);
            while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
            telling = TRUE;
            colors = FALSE;
            InvalidateRect(c, NULL, TRUE);
            UpdateWindow(c);
            if (i == 0 || i == 1) {
                if (i == 1) SendMessage(c, LB_ADDSTRING, 0, (LPARAM)(LPSTR)"one");
                SendMessage(c, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
                SendMessage(c, WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
            } else if (i == 2) SendMessage(c, WM_CHAR, 'a', 1);
            else if (i == 3) {
                SendMessage(c, CB_SHOWDROPDOWN, TRUE, 0);
            } else if (i == 4) SendMessage(c, WM_KEYDOWN, VK_DOWN, 1);
            telling = FALSE;
            /* (a combo box's and a scroll bar's colours: w16 does not ask yet) */
            lg("%s, %s:%s%s", classes[i].cls, kinds[k].what, (LPSTR)got, (LPSTR)(colors && i != 3 && i != 4 ? " colors" : ""));
            DestroyWindow(c);
        }
}

int __cdecl __far tmain(void)
{
    WNDCLASS wc;
    typedef BOOL (FAR PASCAL *INITAPP)(HINSTANCE);
    ((INITAPP)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(5)))((HINSTANCE)entry_regs[5]);
    GetWindowsDirectory(line, 100);
    lstrcat(line, "\\TK.LOG");
    lf = _lcreat(line, 0);
    wc.style = 0;
    wc.lpfnWndProc = proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)entry_regs[5];
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US65";
    RegisterClass(&wc);
    wmain = CreateWindow("US65", "main", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 100, 300, 200, 0, 0, wc.hInstance, NULL);
    owner = CreateWindow("US65", "owner", WS_POPUP, 320, 240, 0, 0, 0, 0, wc.hInstance, NULL);
    parents();
    controls();
    lg("US65 end");
    _lclose(lf);
    ExitWindows(0, 0);
    return 0;
}
