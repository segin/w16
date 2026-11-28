/*
 * us46.c - probe US46: every message WM_MDIDESTROY sends, in order, and
 * what the frame's menu bar, caption and the focus are after it.
 *
 * Each case makes an MDI frame F of its own (class US46F, File and Window
 * popups in its bar), its MDICLIENT C (subclassed, so that its messages
 * are logged too; the Window popup as its window menu, or none), children
 * of class US46 (DefMDIChildProc) K1, K2, K3 and D, the one destroyed,
 * with controls D1 and D2 (class US46K, DefWindowProc) in some cases;
 * then SendMessage(C, WM_MDIDESTROY, D) with every window's messages
 * logged; then the state; then F goes (not logged). Cases (T lines):
 *   act          K1, K2, D; D active
 *   inact        D, K1, K2; K2 active
 *   max          K1, K2, D maximised: K2 takes the maximised state
 *   maxlast      D maximised alone: its controls leave the frame's bar
 *   last         D alone
 *   nowin-*      the same with no window menu (CLIENTCREATESTRUCT's 0)
 *   ctl, ctlmax, ctllast  D with D1, D2, the focus in D1
 *   ctlinact     D with D1, D2, not active (K1 is)
 *   nopn         ctl with WS_EX_NOPARENTNOTIFY on D (SetWindowLong) and
 *                on D1, D2 (CreateWindowEx)
 *   maxicon      K3 minimised, D maximised: the next one is an icon
 *   othermax     D, then K1 maximised and active: D destroyed behind it
 *   icon         K1, D minimised and active
 *   frameinact   act with another top-level window, P, active
 *   all-*        a client with MDIS_ALLCHILDSTYLES (children with
 *                WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME |
 *                WS_MAXIMIZEBOX, all-nosys's D maximised with WS_CAPTION
 *                only)
 *   misc-*       the calls those messages come from, alone, in a frame
 *                without a client (children D, D1, K1 of class US46K):
 *                DrawMenuBar; ShowWindow(SW_HIDE) of a child with the
 *                focus and of one whose child has it; SetWindowPos with
 *                SWP_HIDEWINDOW of a child with the focus; DestroyWindow
 *                of a child with the focus, of one whose child has it, of
 *                one without; HWND_BOTTOM for a child at the bottom; a
 *                hidden child moved (R lines: the focus and the active
 *                window after each)
 * Lines:
 *   E <exstyle>      D's extended style after WM_MDICREATE (and nopn's
 *                    SetWindowLong)
 *   B ...            the state before (as A)
 *   <indent>X MSG params | f=FOCUS m=N w=N v=V
 *                    window X got MSG (the indent: how deep in other
 *                    logged messages); then the focus, the frame menu's
 *                    and the window popup's item counts and whether D is
 *                    visible ('-': no longer a window) at that moment
 *   A act=X max=M focus=X active=X  after: WM_MDIGETACTIVE, GetFocus,
 *                    GetActiveWindow
 *   A title="..."    the frame's caption (GetWindowText)
 *   A bar N: ...     the frame menu's items (state, id or "pop", text)
 *   A win N: ...     the window popup's items
 *   A kids: ...      the client's children in Z order (id, v visible,
 *                    z zoomed, i iconic, s WS_SYSMENU)
 *   H bar=X all=X    hashes of F's pixels (caption and menu bar; the
 *                    whole window), after it has painted; C:\US46-NN.BMP
 *                    holds the whole window ("H -": not taken, with a file
 *                    C:\US46.NOP there)
 * Run as the shell (boot-test case mdidestroy: on 3.1, with w16's USER,
 * and on w16's tree), the logs compared with 3.1's.
 */
#include <windows.h>

#define TK_REF "us46ref.h"
#include "tklog.h"

extern BOOL FAR PASCAL InitApp(HINSTANCE);

#ifndef MDIS_ALLCHILDSTYLES
#define MDIS_ALLCHILDSTYLES 0x0001
#endif

enum { F, C, D, D1, D2, K1, K2, K3, P, NW };
static HWND hw[NW];
static const char *nm[NW] = { "F", "C", "D", "D1", "D2", "K1", "K2", "K3", "P" };
static HINSTANCE hi;
static HMENU bar, winpop;
static WNDPROC client_old;
static int logon, depth, ncase;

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

/* a window's name, else the value */
static void wname(char *b, WORD v)
{
    int i;
    for (i = 0; i < NW; i++)
        if (hw[i] && (WORD)hw[i] == v) {
            lstrcpy(b, nm[i]);
            return;
        }
    wsprintf(b, "%X", v);
}

static const struct { UINT m; const char *n; } names[] = {
    { WM_CREATE, "CREATE" }, { WM_DESTROY, "DESTROY" }, { WM_MOVE, "MOVE" },
    { WM_SIZE, "SIZE" }, { WM_ACTIVATE, "ACTIVATE" }, { WM_SETFOCUS, "SETFOCUS" },
    { WM_KILLFOCUS, "KILLFOCUS" }, { WM_ENABLE, "ENABLE" }, { WM_SETREDRAW, "SETREDRAW" },
    { WM_SETTEXT, "SETTEXT" }, { WM_GETTEXT, "GETTEXT" }, { WM_GETTEXTLENGTH, "GETTEXTLENGTH" },
    { WM_PAINT, "PAINT" }, { WM_CLOSE, "CLOSE" }, { WM_ERASEBKGND, "ERASEBKGND" },
    { WM_SHOWWINDOW, "SHOWWINDOW" }, { WM_CTLCOLOR, "CTLCOLOR" }, { WM_ACTIVATEAPP, "ACTIVATEAPP" },
    { WM_CANCELMODE, "CANCELMODE" }, { WM_SETCURSOR, "SETCURSOR" }, { WM_MOUSEACTIVATE, "MOUSEACTIVATE" },
    { WM_CHILDACTIVATE, "CHILDACTIVATE" }, { WM_GETMINMAXINFO, "GETMINMAXINFO" },
    { WM_ICONERASEBKGND, "ICONERASEBKGND" }, { WM_GETFONT, "GETFONT" },
    { WM_QUERYDRAGICON, "QUERYDRAGICON" }, { WM_WINDOWPOSCHANGING, "WINDOWPOSCHANGING" },
    { WM_WINDOWPOSCHANGED, "WINDOWPOSCHANGED" }, { WM_NCCREATE, "NCCREATE" },
    { WM_NCDESTROY, "NCDESTROY" }, { WM_NCCALCSIZE, "NCCALCSIZE" }, { WM_NCHITTEST, "NCHITTEST" },
    { WM_NCPAINT, "NCPAINT" }, { WM_NCACTIVATE, "NCACTIVATE" }, { WM_GETDLGCODE, "GETDLGCODE" },
    { WM_COMMAND, "COMMAND" }, { WM_SYSCOMMAND, "SYSCOMMAND" }, { WM_INITMENU, "INITMENU" },
    { WM_INITMENUPOPUP, "INITMENUPOPUP" }, { WM_MENUSELECT, "MENUSELECT" },
    { WM_PARENTNOTIFY, "PARENTNOTIFY" }, { WM_MDICREATE, "MDICREATE" },
    { WM_MDIDESTROY, "MDIDESTROY" }, { WM_MDIACTIVATE, "MDIACTIVATE" },
    { WM_MDIRESTORE, "MDIRESTORE" }, { WM_MDINEXT, "MDINEXT" }, { WM_MDIMAXIMIZE, "MDIMAXIMIZE" },
    { WM_MDITILE, "MDITILE" }, { WM_MDICASCADE, "MDICASCADE" }, { WM_MDIICONARRANGE, "MDIICONARRANGE" },
    { WM_MDIGETACTIVE, "MDIGETACTIVE" }, { WM_MDISETMENU, "MDISETMENU" },
    { 0x0009, "SETVISIBLE" }, { WM_ENTERIDLE, "ENTERIDLE" }, { WM_QUERYNEWPALETTE, "QUERYNEWPALETTE" },
    { WM_PALETTECHANGED, "PALETTECHANGED" }, { WM_TIMER, "TIMER" }, { WM_MOUSEMOVE, "MOUSEMOVE" },
    { 0, 0 }
};

static void state(char *b)
{
    HWND d = hw[D];
    HMENU m = hw[F] ? GetMenu(hw[F]) : 0;
    wsprintf(b, " | f=%s m=%d w=%d v=%s\r\n", (LPSTR)name_of(GetFocus()),
             m ? GetMenuItemCount(m) : -1, winpop ? GetMenuItemCount(winpop) : -1,
             (LPSTR)(d && IsWindow(d) ? (IsWindowVisible(d) ? "1" : "0") : "-"));
}

static void logmsg(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[260], a[16], c[16];
    char *p = b;
    int i;
    const char *mn = 0;
    if (!logon)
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
    case WM_SHOWWINDOW:
    case 0x0009:
    case WM_NCACTIVATE:
    case WM_ENABLE:
    case WM_SETREDRAW:
    case WM_ACTIVATEAPP:
        p += wsprintf(p, " %X %lX", w, l);
        break;
    case WM_ACTIVATE:
        wname(a, LOWORD(l));
        p += wsprintf(p, " %X %s %X", w, (LPSTR)a, HIWORD(l));
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_MDIDESTROY:
    case WM_MDIRESTORE:
    case WM_MDIMAXIMIZE:
        wname(a, w);
        p += wsprintf(p, " %s", (LPSTR)a);
        break;
    case WM_MDIACTIVATE:
        wname(a, LOWORD(l));
        wname(c, HIWORD(l));
        {
            char x[16];
            wname(x, w);
            p += wsprintf(p, " %s %s %s", (LPSTR)x, (LPSTR)a, (LPSTR)c);
        }
        break;
    case WM_SETTEXT:
        p += wsprintf(p, " \"%s\"", l ? (LPSTR)l : (LPSTR)"(null)");
        break;
    case WM_GETTEXT:
        p += wsprintf(p, " %d", w);
        break;
    case WM_NCCALCSIZE: {
        RECT FAR *r = (RECT FAR *)l;
        p += wsprintf(p, " %d %d,%d,%d,%d", w, r->left, r->top, r->right, r->bottom);
        break;
    }
    case WM_NCPAINT:
        p += wsprintf(p, " %s", (LPSTR)(w == 1 ? "1" : w ? "rgn" : "0"));
        break;
    case WM_PARENTNOTIFY:
        wname(a, LOWORD(l));
        p += wsprintf(p, " %X %s %X", w, (LPSTR)a, HIWORD(l));
        break;
    case WM_CTLCOLOR:
        wname(a, LOWORD(l));
        p += wsprintf(p, " %s %X", (LPSTR)a, HIWORD(l));
        break;
    case WM_INITMENU:
    case WM_INITMENUPOPUP:
        p += wsprintf(p, " %s %lX", (LPSTR)((HMENU)w == bar ? "bar" : (HMENU)w == winpop ? "win" : "?"), l);
        break;
    case WM_CHILDACTIVATE:
    case WM_DESTROY:
    case WM_NCDESTROY:
    case WM_ERASEBKGND:
    case WM_PAINT:
    case WM_GETMINMAXINFO:
    case WM_CANCELMODE:
    case WM_GETFONT:
    case WM_QUERYDRAGICON:
    case WM_ICONERASEBKGND:
    case WM_GETTEXTLENGTH:
    case WM_MDIGETACTIVE:
        break;
    default:
        wname(a, w);
        wname(c, LOWORD(l));
        p += wsprintf(p, " %s %s %X", (LPSTR)a, (LPSTR)c, HIWORD(l));
        break;
    }
    state(p);
    out(b);
}

LRESULT FAR PASCAL __export __loadds frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LRESULT r;
    logmsg(h, m, w, l);
    depth++;
    r = DefFrameProc(h, hw[C], m, w, l);
    depth--;
    return r;
}

LRESULT FAR PASCAL __export __loadds child_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LRESULT r;
    logmsg(h, m, w, l);
    depth++;
    r = DefMDIChildProc(h, m, w, l);
    depth--;
    return r;
}

LRESULT FAR PASCAL __export __loadds ctl_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LRESULT r;
    logmsg(h, m, w, l);
    depth++;
    r = DefWindowProc(h, m, w, l);
    depth--;
    return r;
}

LRESULT FAR PASCAL __export __loadds client_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LRESULT r;
    logmsg(h, m, w, l);
    depth++;
    r = CallWindowProc((FARPROC)client_old, h, m, w, l);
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

#define CSTYLE (WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX)

static void mdi_child(int i, DWORD style)
{
    MDICREATESTRUCT mc;
    mc.szClass = "US46";
    mc.szTitle = nm[i];
    mc.hOwner = hi;
    mc.x = mc.y = mc.cx = mc.cy = CW_USEDEFAULT;
    mc.style = style;
    mc.lParam = 0;
    hw[i] = (HWND)LOWORD(SendMessage(hw[C], WM_MDICREATE, 0, (LPARAM)(LPVOID)&mc));
}

static void control(int i, DWORD ex, int y)
{
    hw[i] = CreateWindowEx(ex, "US46K", nm[i], WS_CHILD | WS_VISIBLE | WS_BORDER, 4, y, 60, 20,
                           hw[D], (HMENU)(100 + i), hi, NULL);
}

static void setup(const char *name, BOOL wmenu, DWORD cstyle)
{
    CLIENTCREATESTRUCT cc;
    RECT r;
    HMENU file;
    int i;
    char b[60];
    for (i = 0; i < NW; i++)
        hw[i] = 0;
    wsprintf(b, "T %s\r\n", (LPSTR)name);
    out(b);
    bar = CreateMenu();
    file = CreatePopupMenu();
    AppendMenu(file, MF_STRING, 10, "E&xit");
    AppendMenu(bar, MF_POPUP, (UINT)file, "&File");
    winpop = CreatePopupMenu();
    AppendMenu(winpop, MF_STRING, 11, "&Tile");
    AppendMenu(winpop, MF_STRING, 12, "&Cascade");
    AppendMenu(bar, MF_POPUP, (UINT)winpop, "&Window");
    hw[F] = CreateWindow("US46F", "Frame", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE,
                         0, 0, 500, 360, 0, bar, hi, NULL);
    GetClientRect(hw[F], &r);
    cc.hWindowMenu = wmenu ? winpop : 0;
    cc.idFirstChild = 1000;
    hw[C] = CreateWindow("MDICLIENT", NULL, WS_CHILD | WS_CLIPCHILDREN | WS_VISIBLE | cstyle,
                         0, 0, r.right, r.bottom, hw[F], (HMENU)1, hi, (LPVOID)&cc);
    client_old = (WNDPROC)SetWindowLong(hw[C], GWL_WNDPROC, (LONG)(FARPROC)client_proc);
}

/* the state before or after */
static void snapshot(const char *tag)
{
    char b[200], t[80];
    LONG ga;
    HMENU m = GetMenu(hw[F]);
    HWND s;
    int i, n;
    ga = SendMessage(hw[C], WM_MDIGETACTIVE, 0, 0);
    wsprintf(b, "%s act=%s max=%d focus=%s active=%s\r\n", (LPSTR)tag,
             (LPSTR)name_of((HWND)LOWORD(ga)), HIWORD(ga) != 0, (LPSTR)name_of(GetFocus()),
             (LPSTR)name_of(GetActiveWindow()));
    out(b);
    GetWindowText(hw[F], t, sizeof t);
    wsprintf(b, "%s title=\"%s\"\r\n", (LPSTR)tag, (LPSTR)t);
    out(b);
    n = m ? GetMenuItemCount(m) : -1;
    wsprintf(b, "%s bar %d:", (LPSTR)tag, n);
    out(b);
    for (i = 0; i < n; i++) {
        UINT id = GetMenuItemID(m, i);
        t[0] = 0;
        GetMenuString(m, i, t, sizeof t, MF_BYPOSITION);
        if (id == (UINT)-1)
            wsprintf(b, " [%X pop \"%s\"]", GetMenuState(m, i, MF_BYPOSITION) & 0xFF, (LPSTR)t);
        else
            wsprintf(b, " [%X %X \"%s\"]", GetMenuState(m, i, MF_BYPOSITION), id, (LPSTR)t);
        out(b);
    }
    out("\r\n");
    n = GetMenuItemCount(winpop);
    wsprintf(b, "%s win %d:", (LPSTR)tag, n);
    out(b);
    for (i = 0; i < n; i++) {
        t[0] = 0;
        GetMenuString(winpop, i, t, sizeof t, MF_BYPOSITION);
        wsprintf(b, " [%X %X \"%s\"]", GetMenuState(winpop, i, MF_BYPOSITION),
                 GetMenuItemID(winpop, i), (LPSTR)t);
        out(b);
    }
    out("\r\n");
    wsprintf(b, "%s kids:", (LPSTR)tag);
    out(b);
    for (s = GetWindow(hw[C], GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT)) {
        DWORD st = GetWindowLong(s, GWL_STYLE);
        wsprintf(b, " %s=%X%s%s%s%s", (LPSTR)name_of(s), GetWindowWord(s, GWW_ID),
                 (LPSTR)(IsWindowVisible(s) ? "v" : ""), (LPSTR)(IsZoomed(s) ? "z" : ""),
                 (LPSTR)(IsIconic(s) ? "i" : ""), (LPSTR)(st & WS_SYSMENU ? "s" : ""));
        out(b);
    }
    out("\r\n");
}

/* ---- F's pixels: hashed, and the whole window into C:\US46-NN.BMP ---- */
static DWORD hashb(DWORD hsh, BYTE FAR *p, WORD n)
{
    while (n--)
        hsh = ((hsh << 5) | (hsh >> 27)) ^ *p++;
    return hsh;
}

static void pixels(void)
{
    RECT wr;
    POINT o;
    int cx, cy, top, y, rows;
    HDC wdc, mdc;
    HBITMAP bm, old;
    struct { BITMAPINFOHEADER h; RGBQUAD q[16]; } bi;
    WORD stride, used;
    HGLOBAL g;
    BYTE FAR *buf;
    DWORD hbar = 0x811C9DC5UL, hall = 0x811C9DC5UL;
    char b[60], fn[20];
    HFILE f;
    OFSTRUCT of;

    UpdateWindow(hw[F]);
    pump(20);
    /* (C:\US46.NOP there: none, "H -") */
    if (OpenFile("C:\\US46.NOP", &of, OF_EXIST) != HFILE_ERROR) {
        out("H -\r\n");
        return;
    }
    GetWindowRect(hw[F], &wr);
    o.x = o.y = 0;
    ClientToScreen(hw[F], &o);
    cx = wr.right - wr.left;
    cy = wr.bottom - wr.top;
    top = o.y - wr.top;         /* caption and menu bar */
    wdc = GetWindowDC(hw[F]);
    mdc = CreateCompatibleDC(wdc);
    bm = CreateCompatibleBitmap(wdc, cx, cy);
    old = SelectObject(mdc, bm);
    BitBlt(mdc, 0, 0, cx, cy, wdc, 0, 0, SRCCOPY);
    SelectObject(mdc, old);
    ReleaseDC(hw[F], wdc);
    stride = (WORD)((cx * 4 + 31) / 32 * 4);
    used = (cx * 4 + 7) / 8;
    rows = (int)(16384U / stride);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)(stride * rows));
    buf = (BYTE FAR *)GlobalLock(g);
    {
        BYTE FAR *z = (BYTE FAR *)&bi;
        for (y = 0; y < (int)sizeof bi; y++)
            z[y] = 0;
    }
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = cx;
    bi.h.biHeight = cy;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 4;
    wsprintf(fn, "C:\\US46-%02d.BMP", ncase);
    f = _lcreat(fn, 0);
    if (f != HFILE_ERROR) {
        BITMAPFILEHEADER fh;
        fh.bfType = 0x4D42;
        fh.bfSize = sizeof fh + sizeof bi;
        for (y = 0; y < cy; y++)
            fh.bfSize += stride;
        fh.bfReserved1 = fh.bfReserved2 = 0;
        fh.bfOffBits = sizeof fh + sizeof bi;
        /* (the palette: GetDIBits fills it below; written at the end) */
        _lwrite(f, (LPCSTR)&fh, sizeof fh);
        _lwrite(f, (LPCSTR)&bi, sizeof bi);
    }
    /* bottom-up: DIB scan 0 is the window's last row */
    for (y = 0; y < cy; y += rows) {
        int n = cy - y < rows ? cy - y : rows, k;
        GetDIBits(mdc, bm, y, n, buf, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS);
        /* (the bytes of each row with pixels: not the padding to the
           DWORD, which GetDIBits leaves as it was) */
        for (k = 0; k < n; k++) {
            /* window row cy - 1 - (y + k) */
            if (cy - 1 - (y + k) < top)
                hbar = hashb(hbar, buf + (WORD)k * stride, used);
            hall = hashb(hall, buf + (WORD)k * stride, used);
        }
        if (f != HFILE_ERROR)
            _lwrite(f, (LPCSTR)buf, stride * n);
    }
    if (f != HFILE_ERROR) {
        _llseek(f, sizeof(BITMAPFILEHEADER), 0);
        _lwrite(f, (LPCSTR)&bi, sizeof bi);
        _lclose(f);
    }
    GlobalUnlock(g);
    GlobalFree(g);
    DeleteDC(mdc);
    DeleteObject(bm);
    wsprintf(b, "H bar=%08lX all=%08lX\r\n", hbar, hall);
    out(b);
}

/* WM_MDIDESTROY of D, logged, and the state after */
static void destroy_d(void)
{
    char b[40];
    pump(10);
    wsprintf(b, "E %lX\r\n", GetWindowLong(hw[D], GWL_EXSTYLE));
    out(b);
    snapshot("B");
    logon = 1;
    SendMessage(hw[C], WM_MDIDESTROY, (WPARAM)hw[D], 0);
    logon = 0;
    out("R\r\n");
    pump(10);
    snapshot("A");
    pixels();
    ncase++;
    DestroyWindow(hw[F]);
    if (hw[P] && IsWindow(hw[P]))
        DestroyWindow(hw[P]);
    pump(10);
}

static void with_controls(DWORD ex)
{
    control(D1, ex, 4);
    control(D2, ex, 30);
    SetFocus(hw[D1]);
}

static void cases(BOOL wm, const char *pre)
{
    char n[30];
#define NAME(s) (wsprintf(n, "%s%s", (LPSTR)pre, (LPSTR)(s)), n)
    setup(NAME("act"), wm, 0);
    mdi_child(K1, 0);
    mdi_child(K2, 0);
    mdi_child(D, 0);
    destroy_d();

    setup(NAME("inact"), wm, 0);
    mdi_child(D, 0);
    mdi_child(K1, 0);
    mdi_child(K2, 0);
    destroy_d();

    setup(NAME("max"), wm, 0);
    mdi_child(K1, 0);
    mdi_child(K2, 0);
    mdi_child(D, WS_MAXIMIZE);
    destroy_d();

    setup(NAME("maxlast"), wm, 0);
    mdi_child(D, WS_MAXIMIZE);
    destroy_d();

    setup(NAME("last"), wm, 0);
    mdi_child(D, 0);
    destroy_d();
#undef NAME
}

/* ---- the general calls WM_MDIDESTROY's messages come from, each logged
   alone, in a frame with no MDI client (D, D1, K1: US46K children of F;
   P a top-level popup) ---- */
static void step(const char *name)
{
    char b[40];
    wsprintf(b, "T misc-%s\r\n", (LPSTR)name);
    out(b);
    logon = 1;
}

static void stepped(void)
{
    char b[40];
    logon = 0;
    wsprintf(b, "R f=%s active=%s\r\n", (LPSTR)name_of(GetFocus()), (LPSTR)name_of(GetActiveWindow()));
    out(b);
    pump(10);
}

static HWND plain(int i, HWND parent, int y)
{
    hw[i] = CreateWindow("US46K", nm[i], WS_CHILD | WS_VISIBLE | WS_BORDER, 10, y, 100, 60,
                         parent, (HMENU)(100 + i), hi, NULL);
    return hw[i];
}

static void misc(void)
{
    int i;
    for (i = 0; i < NW; i++)
        hw[i] = 0;
    bar = CreateMenu();
    winpop = CreatePopupMenu();
    AppendMenu(winpop, MF_STRING, 11, "&Tile");
    AppendMenu(bar, MF_POPUP, (UINT)winpop, "&Window");
    hw[F] = CreateWindow("US46F", "Frame", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 500, 360,
                         0, bar, hi, NULL);
    pump(10);
    step("drawmenubar");
    DrawMenuBar(hw[F]);
    stepped();

    plain(D, hw[F], 10);
    SetFocus(hw[D]);
    pump(10);
    step("hide-focus");
    ShowWindow(hw[D], SW_HIDE);
    stepped();
    step("show");
    ShowWindow(hw[D], SW_SHOWNA);
    stepped();
    plain(D1, hw[D], 0);
    SetFocus(hw[D1]);
    pump(10);
    step("hide-focusctl");
    ShowWindow(hw[D], SW_HIDE);
    stepped();
    ShowWindow(hw[D], SW_SHOWNA);
    SetFocus(hw[D]);
    pump(10);
    step("swphide-focus");
    SetWindowPos(hw[D], 0, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                 SWP_NOACTIVATE);
    stepped();
    ShowWindow(hw[D], SW_SHOWNA);
    SetFocus(hw[D1]);
    pump(10);
    step("destroy-focusctl");
    DestroyWindow(hw[D]);
    stepped();

    plain(D, hw[F], 10);
    SetFocus(hw[D]);
    pump(10);
    step("destroy-focus");
    DestroyWindow(hw[D]);
    stepped();

    plain(D, hw[F], 10);
    plain(K1, hw[F], 80);
    SetFocus(hw[K1]);
    pump(10);
    step("destroy");
    DestroyWindow(hw[D]);
    stepped();
    plain(D, hw[F], 10);
    pump(10);
    step("bottom");
    SetWindowPos(hw[D], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    stepped();
    step("bottom-again");
    SetWindowPos(hw[D], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    stepped();
    ShowWindow(hw[D], SW_HIDE);
    pump(10);
    step("hidden-move");
    SetWindowPos(hw[D], 0, 20, 20, 50, 50, SWP_NOZORDER | SWP_NOACTIVATE);
    stepped();

    DestroyWindow(hw[F]);
    pump(10);
}

int __cdecl tmain(void)
{
    WNDCLASS wc;
    hi = (HINSTANCE)init_regs[5];
    InitApp(hi);
    out("US46 start\r\n");
    SetCursorPos(639, 479);
    wc.style = 0;
    wc.lpfnWndProc = child_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US46";
    RegisterClass(&wc);
    wc.lpfnWndProc = frame_proc;
    wc.hbrBackground = (HBRUSH)(COLOR_APPWORKSPACE + 1);
    wc.lpszClassName = "US46F";
    RegisterClass(&wc);
    wc.lpfnWndProc = ctl_proc;
    wc.hIcon = 0;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "US46K";
    RegisterClass(&wc);

    cases(TRUE, "");
    cases(FALSE, "nowin-");

    setup("ctl", TRUE, 0);
    mdi_child(K1, 0);
    mdi_child(D, 0);
    with_controls(0);
    destroy_d();

    setup("ctlmax", TRUE, 0);
    mdi_child(K1, 0);
    mdi_child(D, WS_MAXIMIZE);
    with_controls(0);
    destroy_d();

    setup("ctllast", TRUE, 0);
    mdi_child(D, 0);
    with_controls(0);
    destroy_d();

    setup("ctlinact", TRUE, 0);
    mdi_child(D, 0);
    control(D1, 0, 4);
    control(D2, 0, 30);
    mdi_child(K1, 0);
    destroy_d();

    setup("nopn", TRUE, 0);
    mdi_child(K1, 0);
    mdi_child(D, 0);
    SetWindowLong(hw[D], GWL_EXSTYLE, GetWindowLong(hw[D], GWL_EXSTYLE) | WS_EX_NOPARENTNOTIFY);
    with_controls(WS_EX_NOPARENTNOTIFY);
    destroy_d();

    setup("maxicon", TRUE, 0);
    mdi_child(K3, WS_MINIMIZE);
    mdi_child(D, WS_MAXIMIZE);
    destroy_d();

    setup("othermax", TRUE, 0);
    mdi_child(D, 0);
    mdi_child(K1, WS_MAXIMIZE);
    destroy_d();

    setup("icon", TRUE, 0);
    mdi_child(K1, 0);
    mdi_child(D, WS_MINIMIZE);
    SendMessage(hw[C], WM_MDIACTIVATE, (WPARAM)hw[D], 0);
    destroy_d();

    setup("frameinact", TRUE, 0);
    mdi_child(K1, 0);
    mdi_child(D, 0);
    hw[P] = CreateWindow("US46K", "P", WS_POPUP | WS_CAPTION | WS_VISIBLE, 520, 380, 100, 60,
                         0, 0, hi, NULL);
    SetActiveWindow(hw[P]);
    destroy_d();

    setup("all-act", TRUE, MDIS_ALLCHILDSTYLES);
    mdi_child(K1, CSTYLE);
    mdi_child(D, CSTYLE);
    destroy_d();

    setup("all-max", TRUE, MDIS_ALLCHILDSTYLES);
    mdi_child(K1, CSTYLE);
    mdi_child(D, CSTYLE | WS_MAXIMIZE);
    destroy_d();

    setup("all-maxlast", TRUE, MDIS_ALLCHILDSTYLES);
    mdi_child(D, CSTYLE | WS_MAXIMIZE);
    destroy_d();

    setup("all-nosys", TRUE, MDIS_ALLCHILDSTYLES);
    mdi_child(K1, CSTYLE);
    mdi_child(D, WS_VISIBLE | WS_CAPTION | WS_MAXIMIZE);
    destroy_d();

    misc();
    out("US46 end\r\n");
    return failures;
}
