/*
 * us48.c - probe US48: what 7-Zip's Win32 File Manager and installer
 * (through Win32s) showed wrong on w16's USER (ARCHITECTURE.md 12.20,
 * 10.4 US48). Run as the shell on 3.1 and with w16's USER, the logs
 * compared (boot-test case menuw32).
 *
 * Edit controls disabled two ways: made with WS_DISABLED, and made
 * enabled and then disabled with EnableWindow; single-line and
 * multi-line, on a dialog-like parent. Each holds "MMMM"; the pixels of
 * its client area are counted by colour:
 *   OBS ed.N.text  = 1 the text is in COLOR_WINDOWTEXT
 *   OBS ed.N.gray  = 1 the text is in COLOR_GRAYTEXT
 *   OBS ed.N.bg    = 1 the background is COLOR_WINDOW (else COLOR_BTNFACE...)
 * N: s (single-line, WS_DISABLED), se (single-line, EnableWindow),
 *    m, me (multi-line), r (single-line, ES_READONLY, enabled); s1 s
 *    enabled again, s2 then disabled again.
 *
 * LoadMenuIndirect given menu templates with each header: Win32s hands
 * USER a Win32 program's menu as an extended template (version 1, the
 * offset 4: 7-Zip's File Manager), which w16 read as a 3.x one and the
 * popups' items came into the menu bar:
 *   OBS lmi.V.O = 1 a menu came back
 *   OBS lmi.V.O.n = its item count; .id0 the first item's id or -1;
 *   .s0 the first item's text's first letter
 * V the version word, O the offset word; the items after the header and
 * the offset's bytes are a 3.x template's ("&File" popup holding "&Open"
 * id 101, then "&Help" id 102), so that a menu read as 3.x has 2 items.
 *
 * Dialogs (CreateDialogIndirect, DS_SETFONT, no items) whose template
 * names each face at 8 points, bold or not as USER makes it: 7-Zip's
 * installer's template asks for "MS Shell Dlg", which 3.1 does not have:
 *   OBS dlg.F.font = 1 WM_GETFONT gives a font (0: the system font)
 *   OBS dlg.F.face = its face (GetTextFace; "" without one)
 *   OBS dlg.F.ux, .uy = the base units (MapDialogRect of 4 x 8)
 *   OBS dlg.F.h, .w = the font's height and weight (GetTextMetrics)
 * F: shell ("MS Shell Dlg"), none ("No Such Face"), sans ("MS Sans
 * Serif"), helv ("Helv"), arial ("Arial"), courier ("Courier"), system
 * ("System"), small ("Small Fonts"), and size ("MS Sans Serif" at 10).
 *
 * GDI's "Ex" forms (GDI.468-485; Win32s's COMCTL32 calls SetWindowOrgEx
 * to draw an image list's images, a stub in w16's GDI until then), on a
 * memory DC in MM_ANISOTROPIC:
 *   OBS gex.NAME = the result; gex.NAME.x, .y the POINT it filled
 *   (preset to 1111h, 2222h: kept when not filled)
 *
 * GetObject of bitmaps asked for 3Ch bytes (Win32s's GetIconInfo does so
 * with a bitmap CreateCompatibleBitmap made of a screen DC, 32 x 32,
 * then asks GetBitmapBits for what the BITMAP says):
 *   OBS go.K = GetObject's result; go.K.wN the buffer's words 0-8
 *   (preset to EEEEh); go.K.gbb GetBitmapBits(h, 1000h) of it
 * K: scr (CreateCompatibleBitmap of the screen's DC), mono (CreateBitmap
 * 32 x 32 x 1 x 1), mem (CreateCompatibleBitmap of a new memory DC).
 *   OBS go.big.N = GetObject's result asked for N bytes (14 to 300h) of a
 *   bitmap; go.big.nz the number of nonzero bytes past the 14th of 300h
 */
#include <windows.h>

#define TK_REF "us48ref.h"
#include "tklog.h"

extern BOOL FAR PASCAL InitApp(HINSTANCE);

LRESULT FAR PASCAL __export __loadds main_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProc(h, m, w, l);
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

/* the colours of an edit control's client area */
static void edit_colours(HWND e, const char *n)
{
    HDC dc;
    RECT r;
    int x, y;
    COLORREF tx = GetSysColor(COLOR_WINDOWTEXT) & 0xFFFFFFUL;
    COLORREF gr = GetSysColor(COLOR_GRAYTEXT) & 0xFFFFFFUL;
    COLORREF bg = GetSysColor(COLOR_WINDOW) & 0xFFFFFFUL;
    int ntx = 0, ngr = 0, nbg = 0;
    char name[32];
    UpdateWindow(e);
    GetClientRect(e, &r);
    dc = GetDC(e);
    for (y = 2; y < r.bottom - 2; y++)
        for (x = 2; x < r.right - 2 && x < 60; x++) {
            COLORREF c = GetPixel(dc, x, y) & 0xFFFFFFUL;
            if (c == tx)
                ntx++;
            else if (c == gr)
                ngr++;
            else if (c == bg)
                nbg++;
        }
    ReleaseDC(e, dc);
    wsprintf(name, "ed.%s.text", (LPSTR)n);
    obs(name, ntx > 10);
    wsprintf(name, "ed.%s.gray", (LPSTR)n);
    obs(name, ngr > 10);
    wsprintf(name, "ed.%s.bg", (LPSTR)n);
    obs(name, nbg > 50);
}

static HWND edit(HWND p, HINSTANCE hi, int y, DWORD style, int id)
{
    return CreateWindow("Edit", "MMMM", WS_CHILD | WS_VISIBLE | WS_BORDER | style,
                        10, y, 120, 24, p, (HMENU)id, hi, NULL);
}

static void edits(HWND p, HINSTANCE hi)
{
    HWND s, se, m, me, r;
    s = edit(p, hi, 10, WS_DISABLED, 1);
    se = edit(p, hi, 40, 0, 2);
    m = edit(p, hi, 70, ES_MULTILINE | WS_DISABLED, 3);
    me = edit(p, hi, 100, ES_MULTILINE, 4);
    r = edit(p, hi, 130, ES_READONLY, 5);
    pump(10);
    EnableWindow(se, FALSE);
    EnableWindow(me, FALSE);
    pump(10);
    edit_colours(s, "s");
    edit_colours(se, "se");
    edit_colours(m, "m");
    edit_colours(me, "me");
    edit_colours(r, "r");
    /* enabled again, then disabled: as se */
    EnableWindow(s, TRUE);
    pump(5);
    edit_colours(s, "s1");
    EnableWindow(s, FALSE);
    pump(5);
    edit_colours(s, "s2");
    DestroyWindow(s);
    DestroyWindow(se);
    DestroyWindow(m);
    DestroyWindow(me);
    DestroyWindow(r);
}

static void lmi(WORD ver, WORD off)
{
    static const BYTE items[] = {
        0x10, 0x00, '&', 'F', 'i', 'l', 'e', 0,
        0x80, 0x00, 101, 0, '&', 'O', 'p', 'e', 'n', 0,
        0x80, 0x00, 102, 0, '&', 'H', 'e', 'l', 'p', 0
    };
    BYTE t[64];
    HMENU m;
    char name[32], buf[16];
    int i, n = 0;
    t[n++] = LOBYTE(ver), t[n++] = HIBYTE(ver);
    t[n++] = LOBYTE(off), t[n++] = HIBYTE(off);
    for (i = 0; i < (int)off && i < 8; i++)
        t[n++] = 0;
    for (i = 0; i < (int)sizeof items; i++)
        t[n++] = items[i];
    for (i = 0; i < 16; i++)
        t[n++] = 0;
    m = LoadMenuIndirect(t);
    wsprintf(name, "lmi.%d.%d", ver, off);
    obs(name, m != 0);
    if (!m)
        return;
    wsprintf(name, "lmi.%d.%d.n", ver, off);
    obs(name, GetMenuItemCount(m));
    wsprintf(name, "lmi.%d.%d.id0", ver, off);
    obs(name, GetMenuItemID(m, 0));
    buf[0] = 0;
    GetMenuString(m, 0, buf, sizeof buf, MF_BYPOSITION);
    wsprintf(name, "lmi.%d.%d.s0", ver, off);
    obs(name, (BYTE)buf[0]);
    DestroyMenu(m);
}

BOOL FAR PASCAL __export __loadds dlg_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)h, (void)m, (void)w, (void)l;
    return FALSE;
}

static void dlgfont(HWND owner, HINSTANCE hi, const char *tag, const char *face, int pts)
{
    BYTE t[96];
    int n = 0, i;
    DWORD style = WS_POPUP | WS_CAPTION | DS_SETFONT;
    HWND d;
    HFONT f;
    RECT r;
    char name[32], buf[40];
    TEXTMETRIC tm;
    HDC dc;
    for (i = 0; i < 4; i++)
        t[n++] = (BYTE)(style >> (8 * i));
    t[n++] = 0;                         /* no items */
    t[n++] = 10, t[n++] = 0;            /* x, y, cx, cy */
    t[n++] = 10, t[n++] = 0;
    t[n++] = 200, t[n++] = 0;
    t[n++] = 112, t[n++] = 0;
    t[n++] = 0;                         /* no menu, the dialog class */
    t[n++] = 0;
    t[n++] = 'D', t[n++] = 0;           /* the caption */
    t[n++] = (BYTE)pts, t[n++] = 0;
    for (i = 0; face[i]; i++)
        t[n++] = face[i];
    t[n++] = 0;
    d = CreateDialogIndirect(hi, t, owner, (DLGPROC)dlg_proc);
    wsprintf(name, "dlg.%s", (LPSTR)tag);
    if (!d) {
        obs(name, 0xFFFF);
        return;
    }
    f = (HFONT)(WORD)SendMessage(d, WM_GETFONT, 0, 0);
    wsprintf(name, "dlg.%s.font", (LPSTR)tag);
    obs(name, f != 0);
    dc = GetDC(d);
    if (f)
        SelectObject(dc, f);
    buf[0] = 0;
    GetTextFace(dc, sizeof buf, buf);
    GetTextMetrics(dc, &tm);
    ReleaseDC(d, dc);
    wsprintf(name, "dlg.%s.face", (LPSTR)tag);
    obs_str(name, buf);
    wsprintf(name, "dlg.%s.h", (LPSTR)tag);
    obs(name, tm.tmHeight);
    wsprintf(name, "dlg.%s.w", (LPSTR)tag);
    obs(name, tm.tmWeight);
    SetRect(&r, 0, 0, 4, 8);
    MapDialogRect(d, &r);
    wsprintf(name, "dlg.%s.ux", (LPSTR)tag);
    obs(name, r.right);
    wsprintf(name, "dlg.%s.uy", (LPSTR)tag);
    obs(name, r.bottom);
    DestroyWindow(d);
}

static void dlgfonts(HWND owner, HINSTANCE hi)
{
    dlgfont(owner, hi, "shell", "MS Shell Dlg", 8);
    dlgfont(owner, hi, "none", "No Such Face", 8);
    dlgfont(owner, hi, "sans", "MS Sans Serif", 8);
    dlgfont(owner, hi, "helv", "Helv", 8);
    dlgfont(owner, hi, "arial", "Arial", 8);
    dlgfont(owner, hi, "courier", "Courier", 8);
    dlgfont(owner, hi, "system", "System", 8);
    dlgfont(owner, hi, "small", "Small Fonts", 8);
    dlgfont(owner, hi, "size", "MS Sans Serif", 10);
}

static void gex_out(const char *n, BOOL r, POINT *pt)
{
    char name[32];
    wsprintf(name, "gex.%s", (LPSTR)n);
    obs(name, r);
    wsprintf(name, "gex.%s.x", (LPSTR)n);
    obs(name, pt->x);
    wsprintf(name, "gex.%s.y", (LPSTR)n);
    obs(name, pt->y);
    pt->x = 0x1111;
    pt->y = 0x2222;
}

static void go_one(const char *k, HBITMAP b)
{
    WORD w[30];
    static BYTE bits[0x1000];
    char name[32];
    int i, r;
    for (i = 0; i < 30; i++)
        w[i] = 0xEEEE;
    r = GetObject(b, 0x3C, (LPSTR)w);
    wsprintf(name, "go.%s", (LPSTR)k);
    obs(name, r);
    for (i = 0; i < 9; i++) {
        wsprintf(name, "go.%s.w%d", (LPSTR)k, i);
        obs(name, w[i]);
    }
    wsprintf(name, "go.%s.gbb", (LPSTR)k);
    obs(name, (WORD)GetBitmapBits(b, sizeof bits, bits));
    DeleteObject(b);
}

static void getobj(void)
{
    HDC sdc = GetDC(0), mdc = CreateCompatibleDC(0);
    static const int sizes[] = { 14, 15, 16, 0x18, 0x20, 0x40, 0x41, 0x80, 0x100, 0x300 };
    static BYTE big[0x300];
    HBITMAP b = CreateBitmap(32, 32, 1, 1, NULL);
    char name[32];
    int i, nz = 0;
    for (i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        wsprintf(name, "go.big.%d", sizes[i]);
        obs(name, GetObject(b, sizes[i], (LPSTR)big));
    }
    for (i = 0; i < (int)sizeof big; i++)
        big[i] = 0xEE;
    GetObject(b, sizeof big, (LPSTR)big);
    for (i = 14; i < (int)sizeof big; i++)
        nz += big[i] != 0;
    obs("go.big.nz", nz);
    DeleteObject(b);
    go_one("scr", CreateCompatibleBitmap(sdc, 32, 32));
    go_one("mono", CreateBitmap(32, 32, 1, 1, NULL));
    go_one("mem", CreateCompatibleBitmap(mdc, 32, 32));
    DeleteDC(mdc);
    ReleaseDC(0, sdc);
}

static void gex(void)
{
    HDC dc = CreateCompatibleDC(0);
    HBITMAP bm = CreateBitmap(8, 8, 1, 1, NULL);
    POINT pt;
    pt.x = 0x1111;
    pt.y = 0x2222;
    SetMapMode(dc, MM_ANISOTROPIC);
    gex_out("swo", SetWindowOrgEx(dc, 5, 6, &pt), &pt);
    gex_out("swo2", SetWindowOrgEx(dc, 7, 8, &pt), &pt);
    gex_out("gwo", GetWindowOrgEx(dc, &pt), &pt);
    gex_out("owo", OffsetWindowOrgEx(dc, 1, 2, &pt), &pt);
    gex_out("svo", SetViewportOrgEx(dc, 3, 4, &pt), &pt);
    gex_out("gvo", GetViewportOrgEx(dc, &pt), &pt);
    gex_out("ovo", OffsetViewportOrgEx(dc, 1, 1, &pt), &pt);
    gex_out("swe", SetWindowExtEx(dc, 10, 20, &pt), &pt);
    gex_out("swe0", SetWindowExtEx(dc, 0, 20, &pt), &pt);
    gex_out("gwe", GetWindowExtEx(dc, &pt), &pt);
    gex_out("sve", SetViewportExtEx(dc, 30, 40, &pt), &pt);
    gex_out("gve", GetViewportExtEx(dc, &pt), &pt);
    gex_out("swxe", ScaleWindowExtEx(dc, 2, 1, 3, 1, &pt), &pt);
    gex_out("svxe", ScaleViewportExtEx(dc, 1, 2, 1, 2, &pt), &pt);
    MoveTo(dc, 9, 10);
    gex_out("gcp", GetCurrentPositionEx(dc, &pt), &pt);
    SetBrushOrg(dc, 3, 5);
    gex_out("gbo", GetBrushOrgEx(dc, &pt), &pt);
    gex_out("sbd", SetBitmapDimensionEx(bm, 12, 13, (SIZE FAR *)&pt), &pt);
    gex_out("gbd", GetBitmapDimensionEx(bm, (SIZE FAR *)&pt), &pt);
    gex_out("swonull", SetWindowOrgEx(dc, 0, 0, NULL), &pt);
    gex_out("swobad", SetWindowOrgEx((HDC)0x1234, 1, 1, &pt), &pt);
    DeleteObject(bm);
    DeleteDC(dc);
}

int __cdecl tmain(void)
{
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    WNDCLASS wc;
    HWND h;

    InitApp(hi);
    out("US48 start\r\n");
    wc.style = 0;
    wc.lpfnWndProc = main_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US48";
    RegisterClass(&wc);
    h = CreateWindow("US48", "US48", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 400, 300,
                     0, 0, hi, NULL);
    pump(20);
    lmi(0, 0);
    lmi(0, 4);
    lmi(1, 0);
    lmi(1, 4);
    lmi(2, 0);
    lmi(1, 8);
    gex();
    getobj();
    dlgfonts(h, hi);
    edits(h, hi);
    DestroyWindow(h);
    out("US48 end\r\n");
    return failures;
}
