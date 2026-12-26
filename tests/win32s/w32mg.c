/**
 * @file w32mg.c
 * @brief W32MG.EXE: the messages Win32s hands a Win32 window procedure for
 *        what 16-bit USER sends, and what comes back from the ones a Win32
 *        program sends (boot-test case w32msg, tests/win32s/w32mg.sh).
 *
 * C:\W32MG.LOG has a line a message: the window it came to, its name or
 * number, and the parameters with handles named. C:\W32MG.END when done.
 */
#include <windows.h>

/** @brief (the compiler's, for a structure cleared; there is no C library) */
void *memset(void *d, int c, size_t n)
{
    char *p = (char *)d;
    while (n--) *p++ = (char)c;
    return d;
}

static HWND frame, client, kid1, kid2, edit, list, combo, sbar, plain;
static HMENU menu, popup, sub;
static WNDPROC old_client, old_edit, old_list, old_combo, old_sbar;
static int on;
static HINSTANCE inst;

static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32MG.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

/** @brief A value, a known handle by its name. */
static const char *nm(DWORD v, char *b)
{
    static const struct { void *h; const char *n; } t[] = {
        { &frame, "frame" }, { &client, "client" }, { &kid1, "kid1" }, { &kid2, "kid2" },
        { &edit, "edit" }, { &list, "list" }, { &combo, "combo" }, { &sbar, "sbar" },
        { &plain, "plain" }, { &menu, "menu" }, { &popup, "popup" }, { &sub, "sub" }
    };
    int i;
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        if (v && v == *(DWORD *)t[i].h)
            return t[i].n;
    wsprintfA(b, "%lX", v);
    return b;
}
static void log4(const char *who, const char *what, DWORD a, DWORD b)
{
    char t[160], x[20], y[20];
    wsprintfA(t, "%s %s %s %s\r\n", who, what, nm(a, x), nm(b, y));
    put(t);
}
/** @brief Logs a window's message when it is one of those asked about. */
static void msg(const char *who, UINT m, WPARAM w, LPARAM l)
{
    char n[16];
    if (!on)
        return;
    switch (m) {
    case WM_MDIACTIVATE: case WM_MENUSELECT: case WM_NCACTIVATE: case WM_ENTERIDLE: case WM_INITMENUPOPUP:
        break;
    case WM_MDIGETACTIVE:
        l = l != 0;
        break;
    default:
        if (m >= 0xB0 && m < 0xF8) break;
        if (m >= 0x140 && m < 0x1B0) break;
        if (m >= 0x400 && m < 0x440) break;
        return;
    }
    wsprintfA(n, "%03X", m);
    if ((m >= 0xB0 && m < 0x1B0 && (DWORD)l > 0x10000 && (DWORD)l < 0xFFFF0000UL) ||
        (m >= 0x400 && (DWORD)l > 0x100000UL && (DWORD)l < 0xF0000000UL))
        l = 0x5054;                     /* a pointer */
    log4(who, n, w, l);
}

static LRESULT CALLBACK client_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{ msg("client", m, w, l); return CallWindowProcA(old_client, h, m, w, l); }
static LRESULT CALLBACK edit_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{ msg("edit", m, w, l); return CallWindowProcA(old_edit, h, m, w, l); }
static LRESULT CALLBACK list_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{ msg("list", m, w, l); return CallWindowProcA(old_list, h, m, w, l); }
static LRESULT CALLBACK combo_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{ msg("combo", m, w, l); return CallWindowProcA(old_combo, h, m, w, l); }
static LRESULT CALLBACK sbar_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{ msg("sbar", m, w, l); return CallWindowProcA(old_sbar, h, m, w, l); }

static LRESULT CALLBACK kid_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    msg(h == kid1 ? "kid1" : h == kid2 ? "kid2" : "kid?", m, w, l);
    return DefMDIChildProcA(h, m, w, l);
}
static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    msg("frame", m, w, l);
    return DefFrameProcA(h, client, m, w, l);
}
static LRESULT CALLBACK plain_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NCCREATE || m == WM_CREATE) {
        const CREATESTRUCTA *c = (const CREATESTRUCTA *)l;
        char t[120];
        wsprintfA(t, "plain create %X: %lX %lX %lX %lX\r\n", m, c->x, c->y, c->cx, c->cy);
        put(t);
    }
    if (m == WM_COPYDATA) {
        const COPYDATASTRUCT *c = (const COPYDATASTRUCT *)l;
        char t[120];
        wsprintfA(t, "plain copydata %lX %lX '%s'\r\n", c->dwData, c->cbData, (const char *)c->lpData);
        put(t);
        return 0x1234;
    }
    if (m == WM_COMPAREITEM || m == WM_MEASUREITEM || m == WM_DELETEITEM || m == WM_DRAWITEM) {
        const DWORD *d = (const DWORD *)l;
        char t[120];
        if (m == WM_DRAWITEM && !on) return 1;
        wsprintfA(t, "plain owner %X: type %lX id %lX item %lX\r\n", m, d[0], d[1], m == WM_COMPAREITEM ? d[3] : d[2]);
        put(t);
        if (m == WM_COMPAREITEM) return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static int CALLBACK brk(LPSTR s, int at, int n, int code)
{
    char t[80];
    static int once;
    if (!once++) {
        wsprintfA(t, "break '%c' n %d code %d\r\n", s ? s[0] : '?', n, code);
        put(t);
    }
    return code == 2 ? 0 : at;
}

/** @brief An MDI child at (at, at), by WM_MDICREATE. */
static HWND make_kid(const char *title, int at)
{
    MDICREATESTRUCTA c;
    ZeroMemory(&c, sizeof c);
    c.szClass = "MGkid"; c.szTitle = title; c.hOwner = inst;
    c.x = c.y = at; c.cx = 200; c.cy = 150;
    return (HWND)SendMessageA(client, WM_MDICREATE, 0, (LPARAM)&c);
}

/** @brief The scripts: pump until quiet. */
static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

typedef HWND (WINAPI *W3)(HWND, int, UINT);

static BOOL CALLBACK dlg(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)w; (void)l;
    if (m == WM_INITDIALOG) {
        put("T dialog\r\n");
        edit = GetDlgItem(h, 10); list = GetDlgItem(h, 11); combo = GetDlgItem(h, 12);
        SetWindowTextA(edit, "some words here");
        old_edit = (WNDPROC)SetWindowLongA(edit, GWL_WNDPROC, (LONG)edit_proc);
        old_list = (WNDPROC)SetWindowLongA(list, GWL_WNDPROC, (LONG)list_proc);
        old_combo = (WNDPROC)SetWindowLongA(combo, GWL_WNDPROC, (LONG)combo_proc);
        on = 1;
        PostMessageA(h, WM_USER + 100, 0, 0);
        return TRUE;
    }
    if (m == WM_USER + 100) {
        DWORD a = 1, b = 2;
        RECT r;
        LRESULT x;
        /* from Win32 code */
        put("T sent\r\n");
        SendMessageA(edit, EM_SETSEL, 2, 5);
        x = SendMessageA(edit, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
        log4("sel", "=", a, b);
        SendMessageA(edit, EM_GETRECT, 0, (LPARAM)&r);
        log4("rect", "=", r.left < r.right, r.top < r.bottom);
        SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)"one");
        SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)"two");
        log4("find", "=", SendMessageA(list, LB_FINDSTRING, (WPARAM)-1, (LPARAM)"tw"),
             SendMessageA(list, LB_FINDSTRING, (WPARAM)-1, (LPARAM)"zz"));
        SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"cee");
        SendMessageA(combo, CB_SETCURSEL, 0, 0);
        SendMessageA(edit, EM_SETWORDBREAKPROC, 0, (LPARAM)brk);
        log4("getbreak", "=", SendMessageA(edit, EM_GETWORDBREAKPROC, 0, 0) == (LRESULT)brk, 0);
        SendMessageA(edit, WM_LBUTTONDBLCLK, 0, MAKELPARAM(20, 6));
        SendMessageA(edit, WM_LBUTTONUP, 0, MAKELPARAM(20, 6));
        SendMessageA(edit, EM_SETWORDBREAKPROC, 0, 0);
        /* from 16-bit USER: the dialog's own */
        put("T by user\r\n");
        SetFocus(list);
        SendMessageA(h, WM_NEXTDLGCTL, (WPARAM)edit, TRUE);
        SetDlgItemTextA(h, 10, "x");
        DlgDirListA(h, "C:\\*.BAT", 11, 0, 0);
        SendMessageA(combo, WM_KEYDOWN, VK_DOWN, 0);
        SendMessageA(combo, CB_SHOWDROPDOWN, 1, 0);
        SendMessageA(combo, CB_SHOWDROPDOWN, 0, 0);
        (void)x;
        on = 0;
        EndDialog(h, 1);
        return TRUE;
    }
    return FALSE;
}

/** @brief A dialog with an edit, a list box and a combo box. */
static void run_dialog(void)
{
    static WORD t[200];
    WORD *p = t;
    int i;
    static const WORD cls[3] = { 0x81, 0x83, 0x85 };
    static const DWORD st[3] = { WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_MULTILINE,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER, WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN };
    *(DWORD *)p = WS_POPUP | WS_VISIBLE | WS_CAPTION; p += 2;
    *(DWORD *)p = 0; p += 2;
    *p++ = 3; *p++ = 10; *p++ = 10; *p++ = 160; *p++ = 100;
    *p++ = 0; *p++ = 0; *p++ = 0;
    for (i = 0; i < 3; i++) {
        if ((DWORD)p & 2) p++;
        *(DWORD *)p = st[i]; p += 2;
        *(DWORD *)p = 0; p += 2;
        *p++ = 5; *p++ = (WORD)(5 + i * 30); *p++ = 100; *p++ = 25; *p++ = (WORD)(10 + i);
        *p++ = 0xFFFF; *p++ = cls[i]; *p++ = 0; *p++ = 0;
    }
    DialogBoxIndirectParamA(inst, (LPCDLGTEMPLATE)t, frame, (DLGPROC)dlg, 0);
}

void __cdecl start(void)
{
    WNDCLASSA wc;
    CLIENTCREATESTRUCT cc;
    COPYDATASTRUCT cd;
    BOOL max = 5;
    HWND h, own;
    int a = 1, b = 2;
    char fmt[40];
    UINT cf;
    inst = GetModuleHandleA(NULL);
    ZeroMemory(&wc, sizeof wc);
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "MGframe"; wc.lpfnWndProc = frame_proc; RegisterClassA(&wc);
    wc.lpszClassName = "MGkid"; wc.lpfnWndProc = kid_proc; RegisterClassA(&wc);
    wc.lpszClassName = "MGplain"; wc.lpfnWndProc = plain_proc; RegisterClassA(&wc);
    menu = CreateMenu(); popup = CreatePopupMenu(); sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, 201, "In &sub");
    AppendMenuA(popup, MF_STRING, 101, "&One");
    AppendMenuA(popup, MF_STRING | MF_POPUP, (UINT)sub, "S&ub");
    AppendMenuA(menu, MF_STRING, 100, "&Plain");
    AppendMenuA(menu, MF_STRING | MF_POPUP, (UINT)popup, "P&opup");
    frame = CreateWindowA("MGframe", "W32MG", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE,
                          20, 20, 500, 380, NULL, menu, inst, NULL);
    cc.hWindowMenu = 0; cc.idFirstChild = 5000;
    client = CreateWindowA("MDICLIENT", NULL, WS_CHILD | WS_VISIBLE, 0, 0, 480, 300, frame, (HMENU)1, inst, &cc);
    old_client = (WNDPROC)SetWindowLongA(client, GWL_WNDPROC, (LONG)client_proc);
    pump();
    put("T mdi\r\n");
    kid1 = make_kid("one", 0);
    on = 1;
    kid2 = make_kid("two", 30);
    pump();
    put("activate\r\n"); SendMessageA(client, WM_MDIACTIVATE, (WPARAM)kid1, 0); pump();
    put("next\r\n"); SendMessageA(client, WM_MDINEXT, (WPARAM)kid1, 0); pump();
    h = (HWND)SendMessageA(client, WM_MDIGETACTIVE, 0, (LPARAM)&max);
    log4("active", "=", (DWORD)h, max);
    SendMessageA(client, WM_MDIMAXIMIZE, (WPARAM)kid2, 0); pump();
    h = (HWND)SendMessageA(client, WM_MDIGETACTIVE, 0, (LPARAM)&max);
    log4("active", "=", (DWORD)h, max);
    SendMessageA(client, WM_MDIRESTORE, (WPARAM)kid2, 0);
    put("destroy\r\n"); SendMessageA(client, WM_MDIDESTROY, (WPARAM)kid2, 0); pump();
    on = 0;
    put("T create\r\n");
    plain = CreateWindowA("MGplain", "plain", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0,
                          NULL, NULL, inst, NULL);
    cd.dwData = 0x12345678; cd.cbData = 6; cd.lpData = "hello";
    log4("copydata", "=", SendMessageA(plain, WM_COPYDATA, (WPARAM)frame, (LPARAM)&cd), 0);
    put("T scroll bar\r\n");
    sbar = CreateWindowA("SCROLLBAR", "", WS_CHILD | SBS_HORZ, 0, 0, 100, 20, plain, (HMENU)20, inst, NULL);
    old_sbar = (WNDPROC)SetWindowLongA(sbar, GWL_WNDPROC, (LONG)sbar_proc);
    on = 1;
    SendMessageA(sbar, SBM_SETRANGE, 3, 40);
    SendMessageA(sbar, SBM_GETRANGE, (WPARAM)&a, (LPARAM)&b);
    log4("range", "=", a, b);
    SendMessageA(sbar, SBM_SETPOS, 17, FALSE);
    log4("pos", "=", SendMessageA(sbar, SBM_GETPOS, 0, 0), GetScrollPos(sbar, SB_CTL));
    SetScrollRange(sbar, SB_CTL, 5, 50, FALSE);
    SetScrollPos(sbar, SB_CTL, 9, FALSE);
    on = 0;
    put("T owner\r\n");
    own = CreateWindowA("LISTBOX", "", WS_CHILD | LBS_OWNERDRAWFIXED | LBS_SORT, 0, 30, 100, 60, plain, (HMENU)21, inst, NULL);
    SendMessageA(own, LB_ADDSTRING, 0, 0x11111111);
    SendMessageA(own, LB_ADDSTRING, 0, 0x22222222);
    SendMessageA(own, LB_FINDSTRING, (WPARAM)-1, 0x22222222);
    SendMessageA(own, LB_DELETESTRING, 0, 0);
    put("T clip\r\n");
    cf = RegisterClipboardFormatA("W32MG format");
    fmt[0] = 0;
    a = GetClipboardFormatNameA(cf, fmt, sizeof fmt);
    log4("format", "=", a, lstrcmpA(fmt, "W32MG format"));
    run_dialog();
    put("T menu\r\n");
    on = 1;
    /* the menu by keys: right to the popup, down into it, right into
       the submenu, and out again */
    PostMessageA(frame, WM_KEYDOWN, VK_RIGHT, 1);
    PostMessageA(frame, WM_KEYDOWN, VK_DOWN, 1);
    PostMessageA(frame, WM_KEYDOWN, VK_DOWN, 1);
    PostMessageA(frame, WM_KEYDOWN, VK_RIGHT, 1);
    PostMessageA(frame, WM_KEYDOWN, VK_ESCAPE, 1);
    PostMessageA(frame, WM_KEYDOWN, VK_ESCAPE, 1);
    PostMessageA(frame, WM_KEYDOWN, VK_ESCAPE, 1);
    PostMessageA(frame, WM_KEYDOWN, VK_ESCAPE, 1);
    SetFocus(frame);
    SendMessageA(frame, WM_SYSCOMMAND, SC_KEYMENU, 0);
    pump();
    on = 0;
    put("T end\r\n");
    CloseHandle(CreateFileA("C:\\W32MG.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    DestroyWindow(plain);
    DestroyWindow(frame);
    ExitProcess(0);
}
