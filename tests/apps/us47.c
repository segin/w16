/*
 * us47.c - probe US47: the painting messages SetWindowPos and the calls
 * made of it send within the call, and what they leave for WM_PAINT.
 *
 * Each case makes top-level windows A (20,20 220x160) and B (140,100
 * 220x160, over A, active), both WS_OVERLAPPEDWINDOW, and in most cases
 * B's children B1 (10,10 90x60) and B2 (50,40 90x60), WS_BORDER, B2 made
 * last; then one call, every message of every window logged within it,
 * nested as sent; then each window's update rectangle; then the messages
 * the queue gives until it is empty (WM_PAINT and what BeginPaint sends).
 * The windows' class (by the case): US47 (COLOR_WINDOW background, no
 * icon), US47I (with an icon), US47N (no background brush), US47S
 * (CS_SAVEBITS). Lines:
 *   T <case>                       the case
 *   <indent>X MSG params           window X got MSG within the call
 *       NCPAINT 1 | rgn T l,t,r,b  (the region's type and box, screen)
 *       ERASEBKGND T l,t,r,b       (the DC's clip box: type and box)
 *       PAINT T l,t,r,b e=E        (BeginPaint's: the clip box of its DC,
 *                                   rcPaint ... fErase)
 *   R                              the call returned
 *   U X l,t,r,b                    X's update rectangle (GetUpdateRect),
 *                                  when not empty
 *   P                              then the queue's messages (as above)
 *   Z                              the queue empty
 * Run as the shell (boot-test case swppaint: on 3.1 and with w16's USER,
 * the logs the same).
 */
#include <windows.h>

#define TK_REF "us47ref.h"
#include "tklog.h"

extern BOOL FAR PASCAL InitApp(HINSTANCE);

enum { A, B, B1, B2, C, S, NW };
static HWND hw[NW];
static const char *nm[NW] = { "A", "B", "B1", "B2", "C", "S" };
static HINSTANCE hi;
static int logon, depth;

static const char *name_of(HWND h)
{
    int i;
    if (!h)
        return "-";
    for (i = 0; i < NW; i++)
        if (hw[i] == h)
            return nm[i];
    return "?";
}

static void wname(char *b, WORD v)
{
    int i;
    for (i = 0; i < NW; i++)
        if (hw[i] && (WORD)hw[i] == v) {
            lstrcpy(b, nm[i]);
            return;
        }
    /* (another window: the handles differ from run to run) */
    lstrcpy(b, v ? "?" : "0");
}

static const struct { UINT m; const char *n; } names[] = {
    { WM_CREATE, "CREATE" }, { WM_DESTROY, "DESTROY" }, { WM_MOVE, "MOVE" },
    { WM_SIZE, "SIZE" }, { WM_ACTIVATE, "ACTIVATE" }, { WM_SETFOCUS, "SETFOCUS" },
    { WM_KILLFOCUS, "KILLFOCUS" }, { WM_SETREDRAW, "SETREDRAW" },
    { WM_SETTEXT, "SETTEXT" }, { WM_GETTEXT, "GETTEXT" }, { WM_GETTEXTLENGTH, "GETTEXTLENGTH" },
    { WM_PAINT, "PAINT" }, { WM_ERASEBKGND, "ERASEBKGND" }, { WM_SHOWWINDOW, "SHOWWINDOW" },
    { WM_ACTIVATEAPP, "ACTIVATEAPP" }, { WM_CANCELMODE, "CANCELMODE" },
    { WM_CHILDACTIVATE, "CHILDACTIVATE" }, { WM_GETMINMAXINFO, "GETMINMAXINFO" },
    { WM_PAINTICON, "PAINTICON" }, { WM_ICONERASEBKGND, "ICONERASEBKGND" },
    { WM_QUERYDRAGICON, "QUERYDRAGICON" }, { WM_QUERYOPEN, "QUERYOPEN" },
    { WM_WINDOWPOSCHANGING, "WINDOWPOSCHANGING" }, { WM_WINDOWPOSCHANGED, "WINDOWPOSCHANGED" },
    { WM_NCDESTROY, "NCDESTROY" }, { WM_NCCALCSIZE, "NCCALCSIZE" },
    { WM_NCPAINT, "NCPAINT" }, { WM_NCACTIVATE, "NCACTIVATE" },
    { WM_PARENTNOTIFY, "PARENTNOTIFY" }, { WM_SYSCOMMAND, "SYSCOMMAND" },
    { 0x0009, "SETVISIBLE" }, { WM_QUERYNEWPALETTE, "QUERYNEWPALETTE" },
    { WM_PALETTECHANGED, "PALETTECHANGED" },
    { 0, 0 }
};

static void rgnbox(char *b, int type, const RECT *r)
{
    wsprintf(b, "%d %d,%d,%d,%d", type, r->left, r->top, r->right, r->bottom);
}

static void logmsg(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[200], a[40];
    char *p = b;
    int i;
    const char *mn = 0;
    RECT r;
    if (!logon)
        return;
    /* (the pointer's messages left out: it stays in the screen's corner) */
    if (m == WM_NCHITTEST || m == WM_SETCURSOR || m == WM_MOUSEMOVE || m == WM_NCMOUSEMOVE ||
        m == WM_TIMER || m == WM_ENTERIDLE)
        return;
    for (i = 0; i < depth && i < 20; i++)
        *p++ = ' ';
    for (i = 0; names[i].n; i++)
        if (names[i].m == m) {
            mn = names[i].n;
            break;
        }
    if (mn)
        p += wsprintf(p, "%s %s", (LPSTR)name_of(h), (LPSTR)mn);
    else
        p += wsprintf(p, "%s msg %04X", (LPSTR)name_of(h), m);
    switch (m) {
    case WM_WINDOWPOSCHANGING:
    case WM_WINDOWPOSCHANGED: {
        WINDOWPOS FAR *wp = (WINDOWPOS FAR *)l;
        if ((WORD)wp->hwndInsertAfter == 1)
            lstrcpy(a, "bottom");
        else
            wname(a, (WORD)wp->hwndInsertAfter);
        p += wsprintf(p, " after=%s %d,%d %dx%d fl=%X", (LPSTR)a, wp->x, wp->y, wp->cx, wp->cy,
                      wp->flags);
        break;
    }
    case WM_SIZE:
        p += wsprintf(p, " %d %dx%d", w, LOWORD(l), HIWORD(l));
        break;
    case WM_MOVE:
        p += wsprintf(p, " %d,%d", (int)LOWORD(l), (int)HIWORD(l));
        break;
    case WM_NCPAINT:
        if (w == 1 || w == 0)
            p += wsprintf(p, " %d", w);
        else {
            int t = GetRgnBox((HRGN)w, &r);
            rgnbox(a, t, &r);
            p += wsprintf(p, " rgn %s", (LPSTR)a);
        }
        break;
    case WM_ERASEBKGND:
    case WM_ICONERASEBKGND: {
        int t = GetClipBox((HDC)w, &r);
        rgnbox(a, t, &r);
        p += wsprintf(p, " %s", (LPSTR)a);
        break;
    }
    case WM_NCCALCSIZE:
    case WM_GETTEXT:
    case WM_SHOWWINDOW:
    case 0x0009:
    case WM_NCACTIVATE:
    case WM_SETREDRAW:
    case WM_ACTIVATEAPP:
        p += wsprintf(p, " %X", w);
        break;
    case WM_ACTIVATE:
        wname(a, LOWORD(l));
        p += wsprintf(p, " %X %s %X", w, (LPSTR)a, HIWORD(l));
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        wname(a, w);
        p += wsprintf(p, " %s", (LPSTR)a);
        break;
    case WM_PARENTNOTIFY:
        wname(a, LOWORD(l));
        p += wsprintf(p, " %X %s", w, (LPSTR)a);
        break;
    case WM_PAINT:
    case WM_DESTROY:
    case WM_NCDESTROY:
    case WM_CHILDACTIVATE:
    case WM_GETMINMAXINFO:
    case WM_CANCELMODE:
    case WM_QUERYDRAGICON:
    case WM_QUERYOPEN:
    case WM_GETTEXTLENGTH:
        break;
    default:
        p += wsprintf(p, " %X %lX", w, l);
        break;
    }
    lstrcpy(p, "\r\n");
    out(b);
}

LRESULT FAR PASCAL __export __loadds wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LRESULT r;
    logmsg(h, m, w, l);
    depth++;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT c;
        int t;
        char b[100], a[40];
        int i;
        HDC hdc = BeginPaint(h, &ps);
        t = GetClipBox(hdc, &c);
        if (logon) {
            for (i = 0; i < depth && i < 20; i++)
                b[i] = ' ';
            rgnbox(a, t, &c);
            wsprintf(b + i, "%s ps %s %d,%d,%d,%d e=%d\r\n", (LPSTR)name_of(h), (LPSTR)a,
                     ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right, ps.rcPaint.bottom,
                     ps.fErase);
            out(b);
        }
        EndPaint(h, &ps);
        r = 0;
    } else
        r = DefWindowProc(h, m, w, l);
    depth--;
    return r;
}

static void pump(int n)
{
    MSG m;
    while (n-- > 0) {
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        Yield();
    }
}

/* ---- the windows ---- */
#define TOP (WS_OVERLAPPEDWINDOW | WS_VISIBLE)
static DWORD bstyle, kidstyle;
static const char *bclass;
static HMENU bmenu;

static void make_a(const char *cls)
{
    hw[A] = CreateWindow(cls, "A", TOP, 20, 20, 220, 160, 0, 0, hi, NULL);
}

static void make_b(void)
{
    hw[B] = CreateWindow(bclass, "B", TOP | bstyle, 140, 100, 220, 160, 0, bmenu, hi, NULL);
}

static void make_kids(void)
{
    hw[B1] = CreateWindow("US47", "B1", WS_CHILD | WS_VISIBLE | WS_BORDER | kidstyle, 10, 10, 90, 60,
                          hw[B], (HMENU)1, hi, NULL);
    hw[B2] = CreateWindow("US47", "B2", WS_CHILD | WS_VISIBLE | WS_BORDER | kidstyle, 50, 40, 90, 60,
                          hw[B], (HMENU)2, hi, NULL);
}

/* the case's windows: A, B, and B's children when kids */
static void setup(const char *name, BOOL kids)
{
    char b[60];
    int i;
    for (i = 0; i < NW; i++)
        hw[i] = 0;
    wsprintf(b, "T %s\r\n", (LPSTR)name);
    out(b);
    make_a("US47");
    make_b();
    if (kids)
        make_kids();
    pump(20);
}

static void begin(void)
{
    pump(20);
    logon = 1;
}

/* the call is over: update rectangles, then the queue */
static void after(void)
{
    char b[80];
    RECT r;
    int i;
    logon = 0;
    out("R\r\n");
    for (i = 0; i < NW; i++)
        if (hw[i] && IsWindow(hw[i]) && GetUpdateRect(hw[i], &r, FALSE)) {
            wsprintf(b, "U %s %d,%d,%d,%d\r\n", (LPSTR)nm[i], r.left, r.top, r.right, r.bottom);
            out(b);
        }
    out("P\r\n");
    logon = 1;
    pump(30);
    logon = 0;
    out("Z\r\n");
}

static void teardown(void)
{
    int i;
    for (i = NW - 1; i >= 0; i--)
        if (hw[i] && IsWindow(hw[i]) && !GetParent(hw[i]))
            DestroyWindow(hw[i]);
    for (i = 0; i < NW; i++)
        hw[i] = 0;
    if (bmenu)
        bmenu = 0;
    pump(20);
}

#define NOCHG (SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)

/* the calls on a window h (B, or a child), each a case of its own */
static void calls(const char *pre, int who, BOOL kids)
{
    char n[40];
#define CASE(s) (wsprintf(n, "%s%s", (LPSTR)pre, (LPSTR)(s)), setup(n, kids), begin())
#define H hw[who]
    CASE("move");
    SetWindowPos(H, 0, 30, 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    after(); teardown();
    CASE("grow");
    SetWindowPos(H, 0, 0, 0, 120, 90, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    after(); teardown();
    CASE("shrink");
    SetWindowPos(H, 0, 0, 0, 70, 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    after(); teardown();
    CASE("movesize");
    SetWindowPos(H, 0, 5, 5, 120, 70, SWP_NOZORDER | SWP_NOACTIVATE);
    after(); teardown();
    CASE("hide");
    SetWindowPos(H, 0, 0, 0, 0, 0, NOCHG | SWP_HIDEWINDOW);
    after(); teardown();
    CASE("show");
    logon = 0;
    SetWindowPos(H, 0, 0, 0, 0, 0, NOCHG | SWP_HIDEWINDOW);
    pump(20);
    logon = 1;
    SetWindowPos(H, 0, 0, 0, 0, 0, NOCHG | SWP_SHOWWINDOW);
    after(); teardown();
    CASE("frame");
    SetWindowPos(H, 0, 0, 0, 0, 0, NOCHG | SWP_FRAMECHANGED);
    after(); teardown();
    CASE("noredraw");
    SetWindowPos(H, 0, 30, 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
    after(); teardown();
    CASE("nocopy");
    SetWindowPos(H, 0, 30, 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    after(); teardown();
    CASE("nocopysize");
    SetWindowPos(H, 0, 0, 0, 120, 90, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    after(); teardown();
    CASE("bottom");
    SetWindowPos(H, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    after(); teardown();
    CASE("mw");
    MoveWindow(H, 30, 20, 100, 70, TRUE);
    after(); teardown();
    CASE("mwf");
    MoveWindow(H, 30, 20, 100, 70, FALSE);
    after(); teardown();
    CASE("swhide");
    ShowWindow(H, SW_HIDE);
    after(); teardown();
    CASE("swshow");
    logon = 0;
    ShowWindow(H, SW_HIDE);
    pump(20);
    logon = 1;
    ShowWindow(H, SW_SHOWNA);
    after(); teardown();
#undef H
#undef CASE
}

static void top_cases(void)
{
    HDWP d;
    bclass = "US47";
    bstyle = kidstyle = 0;
    calls("t-", B, FALSE);
    calls("tk-", B, TRUE);
    bstyle = WS_CLIPCHILDREN;
    calls("tc-", B, TRUE);
    bstyle = 0;
    bclass = "US47N";
    calls("tn-", B, FALSE);
    bclass = "US47";

    setup("t-atop", FALSE);
    begin();
    SetWindowPos(hw[A], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    after(); teardown();

    setup("tk-atop", TRUE);
    begin();
    SetWindowPos(hw[A], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    after(); teardown();

    setup("t-atopact", FALSE);
    begin();
    SetWindowPos(hw[A], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    after(); teardown();

    setup("t-defer", FALSE);
    begin();
    d = BeginDeferWindowPos(2);
    d = DeferWindowPos(d, hw[A], 0, 40, 30, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    d = DeferWindowPos(d, hw[B], 0, 160, 120, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    EndDeferWindowPos(d);
    after(); teardown();

    bmenu = CreateMenu();
    AppendMenu(bmenu, MF_STRING, 10, "&File");
    setup("t-menubar", FALSE);
    begin();
    DrawMenuBar(hw[B]);
    after(); teardown();

    bmenu = CreateMenu();
    AppendMenu(bmenu, MF_STRING, 10, "&File");
    setup("t-menuadd", FALSE);
    begin();
    AppendMenu(GetMenu(hw[B]), MF_STRING, 11, "&Edit");
    DrawMenuBar(hw[B]);
    after(); teardown();

    setup("t-destroy", FALSE);
    hw[C] = CreateWindow("US47", "C", TOP, 100, 60, 160, 120, 0, 0, hi, NULL);
    begin();
    DestroyWindow(hw[C]);
    after(); teardown();

    setup("t-destroyinact", FALSE);
    hw[C] = CreateWindow("US47", "C", TOP, 100, 60, 160, 120, 0, 0, hi, NULL);
    SetActiveWindow(hw[B]);
    begin();
    DestroyWindow(hw[C]);
    after(); teardown();

    setup("t-savebits", FALSE);
    begin();
    hw[S] = CreateWindow("US47S", "S", WS_POPUP | WS_BORDER, 60, 60, 100, 80, 0, 0, hi, NULL);
    SetWindowPos(hw[S], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    after();
    begin();
    out("T t-savebits-hide\r\n");
    logon = 1;
    SetWindowPos(hw[S], 0, 0, 0, 0, 0, NOCHG | SWP_HIDEWINDOW);
    after(); teardown();

    setup("t-savebits-destroy", FALSE);
    hw[S] = CreateWindow("US47S", "S", WS_POPUP | WS_BORDER, 60, 60, 100, 80, 0, 0, hi, NULL);
    SetWindowPos(hw[S], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    begin();
    DestroyWindow(hw[S]);
    after(); teardown();

    /* minimise, restore, maximise: B of a class with an icon, and not */
    bclass = "US47I";
    setup("ti-min", FALSE);
    begin();
    ShowWindow(hw[B], SW_MINIMIZE);
    after();
    out("T ti-restore\r\n");
    begin();
    ShowWindow(hw[B], SW_RESTORE);
    after();
    out("T ti-minna\r\n");
    begin();
    ShowWindow(hw[B], SW_SHOWMINNOACTIVE);
    after();
    out("T ti-iconmove\r\n");
    begin();
    SetWindowPos(hw[B], 0, 100, 200, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    after();
    out("T ti-iconframe\r\n");
    begin();
    SetWindowPos(hw[B], 0, 0, 0, 0, 0, NOCHG | SWP_FRAMECHANGED);
    after();
    out("T ti-iconinval\r\n");
    begin();
    InvalidateRect(hw[B], NULL, TRUE);
    after();
    out("T ti-maxfromicon\r\n");
    begin();
    ShowWindow(hw[B], SW_SHOWMAXIMIZED);
    after();
    out("T ti-restoremax\r\n");
    begin();
    ShowWindow(hw[B], SW_RESTORE);
    after(); teardown();
    bclass = "US47";
    setup("t-max", FALSE);
    begin();
    ShowWindow(hw[B], SW_SHOWMAXIMIZED);
    after();
    out("T t-maxrestore\r\n");
    begin();
    ShowWindow(hw[B], SW_RESTORE);
    after();
    out("T t-min\r\n");
    begin();
    ShowWindow(hw[B], SW_MINIMIZE);
    after();
    out("T t-minrestore\r\n");
    begin();
    ShowWindow(hw[B], SW_RESTORE);
    after(); teardown();
}

static void child_cases(void)
{
    char n[30];
    static const struct { DWORD b, k; const char *p; } v[] = {
        { 0, 0, "c-" },
        { WS_CLIPCHILDREN, 0, "cc-" },
        { 0, WS_CLIPSIBLINGS, "cs-" },
        { WS_CLIPCHILDREN, WS_CLIPSIBLINGS, "ccs-" },
    };
    int i;
    bclass = "US47";
    for (i = 0; i < 4; i++) {
        bstyle = v[i].b;
        kidstyle = v[i].k;
        calls(v[i].p, B2, TRUE);
        wsprintf(n, "%sb1", (LPSTR)v[i].p);
        /* B1, under B2 */
        calls(n, B1, TRUE);
        wsprintf(n, "%stop1", (LPSTR)v[i].p);
        setup(n, TRUE);
        begin();
        SetWindowPos(hw[B1], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        after(); teardown();
        wsprintf(n, "%stop2", (LPSTR)v[i].p);
        setup(n, TRUE);
        begin();
        SetWindowPos(hw[B2], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        after(); teardown();
        wsprintf(n, "%sdestroy", (LPSTR)v[i].p);
        setup(n, TRUE);
        begin();
        DestroyWindow(hw[B2]);
        after(); teardown();
    }
    bstyle = kidstyle = 0;
}

int __cdecl tmain(void)
{
    WNDCLASS wc;
    hi = (HINSTANCE)init_regs[5];
    InitApp(hi);
    out("US47 start\r\n");
    SetCursorPos(639, 479);
    wc.style = 0;
    wc.lpfnWndProc = wnd_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US47";
    RegisterClass(&wc);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.lpszClassName = "US47I";
    RegisterClass(&wc);
    wc.hIcon = 0;
    wc.hbrBackground = 0;
    wc.lpszClassName = "US47N";
    RegisterClass(&wc);
    wc.style = CS_SAVEBITS;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "US47S";
    RegisterClass(&wc);

    top_cases();
    child_cases();
    out("US47 end\r\n");
    return failures;
}
