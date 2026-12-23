/**
 * @file ccp.c
 * @brief CCP.EXE, a probe of the 16-bit COMMCTRL.DLL (Windows for
 * Workgroups 3.11's, or w16's shell/commctrl): a window with a toolbar and
 * a status bar, commands that call the library, and C:\CCP.LOG with what
 * the library sends the window (every WM_COMMAND, the memory its lParam
 * points at when it is a pointer) and what its messages return.
 *
 * Driven by a SNAP script (tests/scripts/winfile/obs/CC*.txt), "cmd N":
 *   100 TB_CUSTOMIZE       101 TB_SAVERESTORE save (INI, section, key)
 *   102 TB_SAVERESTORE restore   103 every button's state, rectangle
 *   104 the status bar in two parts, text, SB_SIMPLE; 105 back
 *   106 disable, check, press, hide, indeterminate some buttons
 *   107 GetEffectiveClientRect   108 ShowHideMenuCtl's pair toggled
 *   109 TB_SETBUTTONSIZE 24 x 22 and auto size  110 the status bar's messages
 *   111 DrawStatusText, CreateMappedBitmap      112 insert, delete buttons
 *   113 WritePrivateProfileStruct, GetPrivateProfileStruct
 *   116 TB_ADDBITMAP (lParam: 0 and the bitmap), TB_ADDBUTTONS, TB_ADDSTRING
 *   117 TB_ADDBITMAP with the bitmap in the low word
 *   138 SCONFIG.DLL's WSecGetAllItems: its answer, the first words
 *   139 the same for SCONFIG.DLL's 12
 *   140-148 WFWNET.DRV's function of that ordinal called: how
 *       many bytes of arguments it takes off the stack
 *   114 which of the toolbar's messages fill a rectangle (a scan)
 */
#include <windows.h>

#define GlobalHandleToSel(h) ((h) | 1)      /* (fixed: the handle's selector) */

typedef struct { int iBitmap, idCommand; BYTE fsState, fsStyle; int iString; } TBB;
typedef HWND (WINAPI *MKTB)(HWND, DWORD, WORD, int, HINSTANCE, WORD, TBB FAR *, int);
typedef HWND (WINAPI *MKSB)(LONG, LPCSTR, HWND, WORD);
typedef void (WINAPI *MHELP)(WORD, WPARAM, LPARAM, HMENU, HINSTANCE, HWND, WORD FAR *);
typedef BOOL (WINAPI *SHOWHIDE)(HWND, WORD, int FAR *);
typedef void (WINAPI *EFFECT)(HWND, LPRECT, int FAR *);
typedef void (WINAPI *DRAWST)(HDC, LPRECT, LPCSTR, WORD);
typedef HBITMAP (WINAPI *MAPPED)(HINSTANCE, int, WORD, LPVOID, int);
typedef BOOL (WINAPI *PSTRUCT)(LPCSTR, LPCSTR, LPVOID, UINT, LPCSTR);

static HINSTANCE inst, cc;
static HWND frame, tb, sb;
static HMENU menu;
static HBITMAP strip;
static HFILE lf = HFILE_ERROR;

static TBB btns[] = {
    { 0, 0, 4, 1, -1 },
    { 0, 401, 4, 0, -1 }, { 1, 402, 4, 0, -1 }, { 0, 0, 4, 1, -1 },
    { 2, 403, 4, 2, -1 }, { 3, 404, 4, 6, -1 }, { 4, 405, 4, 6, -1 },
    { 0, 0, 4, 1, -1 }, { 5, 406, 4, 0, -1 }, { 6, 407, 4, 0, -1 },
};

/** @brief A line in C:\CCP.LOG. */
static void out(LPCSTR f, ...)
{
    char t[300];
    int n = wvsprintf(t, f, (LPSTR)((LPSTR FAR *)&f + 1));
    t[n] = '\r';
    t[n + 1] = '\n';
    _lwrite(lf, t, n + 2);
    /* (on the disk, whatever comes next) */
    _lclose(lf);
    lf = _lopen("C:\\CCP.LOG", OF_WRITE);
    _llseek(lf, 0, 2);
}

/** @brief The bytes at p in hexadecimal, as far as they can be read. */
static void bytes(LPCSTR what, LPVOID p, int n)
{
    char t[200];
    int i, k = 0;
    if (IsBadReadPtr(p, n))
        return;
    for (i = 0; i < n; i++)
        k += wsprintf(t + k, "%02X ", ((LPBYTE)p)[i]);
    out("  %s %s", what, (LPSTR)t);
}

static FARPROC fn;
static WORD popped, fnax;

/** @brief Calls fn with ten words on the stack, each a selector of a
 *  zeroed 64 KB segment: any two make a far pointer that is good, and
 *  none a window or a type there is. popped: how many bytes it took. */
static void call_words(WORD sel)
{
    _asm {
        push di
        mov di, sp
        mov ax, sel
        push ax
        push ax
        push ax
        push ax
        push ax
        push ax
        push ax
        push ax
        push ax
        push ax
        call dword ptr fn
        mov fnax, ax
        mov ax, sp
        sub ax, di
        add ax, 20
        mov popped, ax
        mov sp, di
        pop di
    }
}

/** @brief Sends the toolbar a message and logs the answer. */
static LONG tm(LPCSTR name, UINT m, WPARAM w, LPARAM l)
{
    LONG r = SendMessage(tb, m, w, l);
    out("%s (%04X) %d %08lX -> %ld", name, m, w, l, r);
    return r;
}

static void draw_strip(void)
{
    HDC d = GetDC(NULL), m = CreateCompatibleDC(d);
    HBITMAP o;
    int i;
    char c[2];
    static COLORREF col[] = { RGB(0,0,0), RGB(255,0,0), RGB(0,0,255), RGB(128,128,128),
                              RGB(255,255,255), RGB(0,128,0), RGB(128,0,128), RGB(0,0,0) };
    strip = CreateCompatibleBitmap(d, 128, 15);
    o = SelectObject(m, strip);
    for (i = 0; i < 8; i++) {
        RECT r;
        HBRUSH b = CreateSolidBrush(RGB(192, 192, 192));
        SetRect(&r, i * 16, 0, i * 16 + 16, 15);
        FillRect(m, &r, b);
        DeleteObject(b);
        b = CreateSolidBrush(col[i]);
        InflateRect(&r, -2, -2);
        FrameRect(m, &r, b);
        InflateRect(&r, -3, -3);
        FillRect(m, &r, b);
        DeleteObject(b);
    }
    (void)c;
    SelectObject(m, o);
    DeleteDC(m);
    ReleaseDC(NULL, d);
}

static void do_cmd(WORD id)
{
    static LPCSTR sr[2] = { "Settings", "CCP.INI" };
    int i, n;
    RECT r;
    switch (id) {
    case 100:
        tm("TB_CUSTOMIZE", WM_USER + 27, 0, 0);
        break;
    case 101:
        tm("TB_SAVERESTORE save", WM_USER + 26, TRUE, (LPARAM)(LPSTR)sr);
        break;
    case 102:
        tm("TB_SAVERESTORE restore", WM_USER + 26, FALSE, (LPARAM)(LPSTR)sr);
        break;
    case 103:
        n = (int)tm("TB_BUTTONCOUNT", WM_USER + 24, 0, 0);
        for (i = 0; i < n; i++) {
            TBB b;
            SendMessage(tb, WM_USER + 23, i, (LPARAM)(LPVOID)&b);
            SetRectEmpty(&r);
            SendMessage(tb, WM_USER + 29, i, (LPARAM)(LPRECT)&r);
            out("  %d: bitmap %d id %d state %02X style %02X string %d at %d,%d,%d,%d", i, b.iBitmap,
                b.idCommand, b.fsState, b.fsStyle, b.iString, r.left, r.top, r.right, r.bottom);
        }
        GetWindowRect(tb, &r);
        out("  toolbar %d x %d", r.right - r.left, r.bottom - r.top);
        break;
    case 104: {
        int p[3];
        char t[40];
        p[0] = 100;
        p[1] = 250;
        p[2] = -1;
        out("SB_SETPARTS %ld", SendMessage(sb, WM_USER + 4, 3, (LPARAM)(LPVOID)p));
        out("SB_SETTEXT %ld", SendMessage(sb, WM_USER + 1, 0, (LPARAM)(LPSTR)"Part one"));
        out("SB_SETTEXT %ld", SendMessage(sb, WM_USER + 1, 1 | 0x200, (LPARAM)(LPSTR)"Popped out"));
        out("SB_SETTEXT %ld", SendMessage(sb, WM_USER + 1, 2 | 0x100, (LPARAM)(LPSTR)"\tNo\tborder"));
        out("SB_GETTEXT %08lX", SendMessage(sb, WM_USER + 2, 1, (LPARAM)(LPSTR)t));
        out("  \"%s\"", (LPSTR)t);
        out("SB_GETTEXTLENGTH %08lX", SendMessage(sb, WM_USER + 3, 1, 0));
        out("SB_GETPARTS %ld", SendMessage(sb, WM_USER + 6, 3, (LPARAM)(LPVOID)p));
        out("  %d %d %d", p[0], p[1], p[2]);
        out("SB_GETBORDERS %ld", SendMessage(sb, WM_USER + 7, 0, (LPARAM)(LPVOID)p));
        out("  %d %d %d", p[0], p[1], p[2]);
        break;
    }
    case 105:
        out("SB_SIMPLE %ld", SendMessage(sb, WM_USER + 9, 1, 0));
        out("SB_SETTEXT %ld", SendMessage(sb, WM_USER + 1, 255 | 0x100, (LPARAM)(LPSTR)"Simple text"));
        break;
    case 110:
        out("SB_SIMPLE %ld", SendMessage(sb, WM_USER + 9, 0, 0));
        out("SB_SETMINHEIGHT %ld", SendMessage(sb, WM_USER + 8, 30, 0));
        SendMessage(sb, WM_SIZE, 0, 0);
        SetWindowText(sb, "By WM_SETTEXT");
        break;
    case 106:
        tm("TB_ENABLEBUTTON", WM_USER + 1, 401, 0);
        tm("TB_CHECKBUTTON", WM_USER + 2, 403, 1);
        tm("TB_PRESSBUTTON", WM_USER + 3, 402, 1);
        tm("TB_HIDEBUTTON", WM_USER + 4, 406, 1);
        tm("TB_INDETERMINATE", WM_USER + 5, 407, 1);
        tm("TB_ISBUTTONENABLED", WM_USER + 9, 401, 0);
        tm("TB_ISBUTTONCHECKED", WM_USER + 10, 403, 0);
        tm("TB_ISBUTTONPRESSED", WM_USER + 11, 402, 0);
        tm("TB_ISBUTTONHIDDEN", WM_USER + 12, 406, 0);
        tm("TB_ISBUTTONINDETERMINATE", WM_USER + 13, 407, 0);
        tm("TB_GETSTATE", WM_USER + 18, 402, 0);
        tm("TB_GETSTATE none", WM_USER + 18, 999, 0);
        tm("TB_COMMANDTOINDEX", WM_USER + 25, 405, 0);
        tm("TB_SETSTATE", WM_USER + 17, 402, 4);
        break;
    case 107: {
        static int info[] = { 0, 0, 501, 3000, 502, 3001, 0, 0 };
        EFFECT f = (EFFECT)GetProcAddress(cc, MAKEINTRESOURCE(4));
        SetRectEmpty(&r);
        info[0] = (int)menu;
        f(frame, &r, info);
        out("GetEffectiveClientRect %d,%d,%d,%d", r.left, r.top, r.right, r.bottom);
        break;
    }
    case 108: {
        static int info[] = { 0, 0, 501, 3000, 502, 3001, 0, 0 };
        SHOWHIDE f = (SHOWHIDE)GetProcAddress(cc, MAKEINTRESOURCE(3));
        info[0] = (int)menu;
        i = f(frame, 501, info);
        out("ShowHideMenuCtl %d, visible %d, checked %d", i, IsWindowVisible(tb),
            GetMenuState(menu, 501, MF_BYCOMMAND) & MF_CHECKED);
        break;
    }
    case 109:
        tm("TB_SETBUTTONSIZE", WM_USER + 31, 0, MAKELONG(30, 26));
        tm("TB_AUTOSIZE", WM_USER + 33, 0, 0);
        break;
    case 111: {
        HDC dc = GetDC(frame);
        DRAWST f = (DRAWST)GetProcAddress(cc, MAKEINTRESOURCE(5));
        SetRect(&r, 20, 100, 200, 120);
        f(dc, &r, "Plain", 0);
        OffsetRect(&r, 0, 30);
        f(dc, &r, "No borders", 0x100);
        OffsetRect(&r, 0, 30);
        f(dc, &r, "\tMiddle\tRight", 0x200);
        ReleaseDC(frame, dc);
        break;
    }
    case 112: {
        TBB b;
        b.iBitmap = 7;
        b.idCommand = 420;
        b.fsState = 4;
        b.fsStyle = 0;
        b.iString = -1;
        tm("TB_INSERTBUTTON", WM_USER + 21, 2, (LPARAM)(LPVOID)&b);
        tm("TB_DELETEBUTTON", WM_USER + 22, 1, 0);
        tm("TB_DELETEBUTTON none", WM_USER + 22, 50, 0);
        break;
    }
    case 113: {
        PSTRUCT put = (PSTRUCT)GetProcAddress(cc, MAKEINTRESOURCE(10));
        PSTRUCT get = (PSTRUCT)GetProcAddress(cc, MAKEINTRESOURCE(11));
        char d[5];
        d[0] = 1;
        d[1] = 0x2F;
        d[2] = (char)0xFF;
        d[3] = 0;
        d[4] = 'A';
        out("WritePrivateProfileStruct %d", put("S", "K", d, 5, "CCP.INI"));
        d[0] = 0;
        out("GetPrivateProfileStruct %d", get("S", "K", d, 5, "CCP.INI"));
        bytes("back", d, 5);
        out("GetPrivateProfileStruct size %d", get("S", "K", d, 4, "CCP.INI"));
        out("GetPrivateProfileStruct none %d", get("S", "None", d, 5, "CCP.INI"));
        break;
    }
    case 116:
    case 117: {
        TBB b[2];
        LONG v = tm("TB_ADDBITMAP", WM_USER + 19, 3, id == 116 ? MAKELONG(0, strip) : MAKELONG(strip, 0));
        for (i = 0; i < 2; i++) {
            b[i].iBitmap = (int)v + 1 + i;
            b[i].idCommand = id * 10 + i;
            b[i].fsState = 4;
            b[i].fsStyle = 0;
            b[i].iString = -1;
        }
        tm("TB_ADDBUTTONS", WM_USER + 20, 2, (LPARAM)(LPVOID)b);
        break;
    }
    case 118:
        tm("TB_ADDSTRING", WM_USER + 28, 0, (LPARAM)(LPSTR)"One\0Two\0");
        break;
    case 138: {
        static WORD v[0x60];
        FARPROC f = GetProcAddress(LoadLibrary("SCONFIG.DLL"), MAKEINTRESOURCE(12));
        for (i = 0; i < 0x60; i++)
            v[i] = 0x5A5A;
        out("WSecGetAllItems %u", f ? ((WORD (WINAPI *)(LPVOID))f)(v) : 9999);
        bytes("items", v, 48);
        for (i = 0x5F; i >= 0 && v[i] == 0x5A5A; i--)
            ;
        out("  %d words written", i + 1);
        break;
    }
    case 139: case 140: case 141: case 142: case 143: case 144: case 145: case 146: case 147: case 148: {
        HINSTANCE nd = id == 139 ? LoadLibrary("SCONFIG.DLL") : GetModuleHandle("WFWNET");
        fn = GetProcAddress(nd, MAKEINTRESOURCE(id == 139 ? 12 : id));
        out("%s %d", (LPSTR)(id == 139 ? "SCONFIG.12" : "WFWNET"), fn != 0 ? id : 0);
        if (fn) {
            call_words((WORD)GlobalHandleToSel(GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 0xFFF0)));
            out("  took %u bytes, returned %u", popped, fnax);
        }
        break;
    }
    case 114:
        for (i = 28; i < 64; i++) {
            LONG v;
            SetRect(&r, -7, -7, -7, -7);
            v = SendMessage(tb, WM_USER + i, 1, (LPARAM)(LPRECT)&r);
            if (v || r.left != -7)
                out("WM_USER + %d -> %ld, %d,%d,%d,%d", i, v, r.left, r.top, r.right, r.bottom);
        }
        break;
    }
}

LRESULT CALLBACK _export WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    static WORD ids[] = { 4000, 3984, 3994, 0, 3995, 0, 0, 0 };
    switch (m) {
    case WM_SIZE:
        if (tb)
            SendMessage(tb, WM_SIZE, wp, lp);
        if (sb)
            SendMessage(sb, WM_SIZE, wp, lp);
        return 0;
    case WM_COMMAND:
        if (LOWORD(lp) == 0 && wp >= 100 && wp < 150) {
            do_cmd(wp);
            return 0;
        }
        if (LOWORD(lp) == (WORD)tb || LOWORD(lp) == (WORD)sb)
            out("WM_COMMAND %u from the %s, %04X", wp, (LPSTR)(LOWORD(lp) == (WORD)tb ? "toolbar" : "status bar"),
                HIWORD(lp));
        else
            out("WM_COMMAND %u, %d, %04X", wp, LOWORD(lp), HIWORD(lp));
        if (wp == 3000) {
            /* TBN_QUERYINSERT, TBN_QUERYDELETE: yes; TBN_ADJUSTINFO below */
            if (HIWORD(lp) == 0x208 || HIWORD(lp) == 0x209)
                return TRUE;
            /* a button's TBBUTTON and its name after it, in global memory */
            if (HIWORD(lp) == 0x205 && LOWORD(lp) < 6) {
                static TBB more[] = { { 0, 401, 4, 0, -1 }, { 1, 402, 4, 0, -1 }, { 7, 420, 4, 0, -1 },
                                      { 2, 403, 4, 2, -1 }, { 5, 421, 4, 0, -1 }, { 6, 407, 4, 0, -1 } };
                HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(TBB) + 40);
                TBB FAR *b = (TBB FAR *)GlobalLock(g);
                *b = more[LOWORD(lp)];
                wsprintf((LPSTR)(b + 1), "Button number %d", more[LOWORD(lp)].idCommand);
                GlobalUnlock(g);
                return MAKELONG(g, 0);
            }
        }
        return 0;
    case WM_MENUSELECT: {
        MHELP f = (MHELP)GetProcAddress(cc, MAKEINTRESOURCE(2));
        f(m, wp, lp, menu, inst, sb, ids);
        break;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    if (m >= WM_USER && m != WM_USER + 0x1FF) {
        out("message %04X %04X %08lX", m, wp, lp);
        bytes("at lParam", (LPVOID)lp, 32);
    }
    return DefWindowProc(w, m, wp, lp);
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    HMENU sub;
    MKTB mktb;
    MKSB mksb;
    (void)prev; (void)cmd;
    inst = hi;
    lf = _lcreat("C:\\CCP.LOG", 0);
    cc = LoadLibrary("COMMCTRL.DLL");
    if (cc < HINSTANCE_ERROR) {
        out("no COMMCTRL.DLL: %u", cc);
        return 1;
    }
    mktb = (MKTB)GetProcAddress(cc, MAKEINTRESOURCE(7));
    mksb = (MKSB)GetProcAddress(cc, MAKEINTRESOURCE(6));
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = COLOR_WINDOW + 1;
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "CCP";
    RegisterClass(&wc);
    menu = CreateMenu();
    sub = CreatePopupMenu();
    AppendMenu(sub, MF_STRING | MF_CHECKED, 501, "&Toolbar");
    AppendMenu(sub, MF_STRING | MF_CHECKED, 502, "&Status");
    AppendMenu(menu, MF_POPUP, (UINT)sub, "&Test");
    frame = CreateWindow("CCP", "CCP", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 20, 20, 500, 400, NULL, menu, hi, NULL);
    draw_strip();
    tb = mktb(frame, WS_CHILD | WS_VISIBLE | WS_BORDER | 0x21, 3000, 8, NULL, (WORD)strip, btns, 10);
    out("CreateToolbar %d, id %d style %08lX", tb != 0, GetDlgCtrlID(tb), GetWindowLong(tb, GWL_STYLE));
    sb = mksb(WS_CHILD | WS_VISIBLE | WS_BORDER, "First text", frame, 3001);
    out("CreateStatusWindow %d", sb != 0);
    ShowWindow(frame, show);
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    _lclose(lf);
    return 0;
}
