/**
 * @file ipedit.c
 * @brief TCP32UI.DLL: a field for an IP address, four numbers with dots
 * between them. To its dialog it is like an edit control: its text is
 * "1.2.3.4" (or nothing), and it sends EN_CHANGE, EN_SETFOCUS, EN_KILLFOCUS.
 */
#include <windows.h>
#include "tcp32ui.h"

/** a field's state, in global memory */
typedef struct { char part[4][4]; int at, col; BOOL all, focus; HFONT font; } FIELD;
#define FIELDP(w) ((FIELD FAR *)GlobalLock((HGLOBAL)GetWindowWord(w, 0)))

static int length(LPCSTR s) { return lstrlen(s); }
static int value(LPCSTR s) { int v = 0; while (*s) v = v * 10 + *s++ - '0'; return v; }
static void tell(HWND w, WORD what) { SendMessage(GetParent(w), WM_COMMAND, GetWindowWord(w, GWW_ID), MAKELPARAM(w, what)); }
static int digit(FIELD FAR *f, HWND w)
{
    HDC dc = GetDC(w);
    HFONT o = SelectObject(dc, f->font ? f->font : GetStockObject(SYSTEM_FONT));
    int n = LOWORD(GetTextExtent(dc, "0", 1));
    SelectObject(dc, o); ReleaseDC(w, dc);
    return n;
}
/** @brief Where a part's text begins. */
static int left(HWND w, FIELD FAR *f, int k)
{
    RECT r;
    GetClientRect(w, &r);
    return r.right * k / 4 + (r.right / 4 - length(f->part[k]) * digit(f, w)) / 2;
}
static void caret(HWND w, FIELD FAR *f)
{
    RECT r;
    GetClientRect(w, &r);
    if (f->focus) SetCaretPos(left(w, f, f->at) + f->col * digit(f, w), 3);
}
static void again(HWND w, FIELD FAR *f) { InvalidateRect(w, NULL, TRUE); UpdateWindow(w); caret(w, f); }
/** @brief To another part. A number above 255 is not left as it is.
 *  @param all select it */
static void go(HWND w, FIELD FAR *f, int k, BOOL all)
{
    char t[80], c[40];
    if (value(f->part[f->at]) > 255) {
        lstrcpy(f->part[f->at], "255");
        LoadString(inst, IDS_OCTET, t, sizeof t); LoadString(inst, IDS_TITLE, c, sizeof c);
        f->all = TRUE; again(w, f);
        tell(w, EN_CHANGE);
        MessageBox(GetParent(w), t, c, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    if (k < 0 || k > 3) { MessageBeep(0); return; }
    f->at = k;
    f->all = all && f->part[k][0];
    f->col = all ? length(f->part[k]) : 0;
    again(w, f);
}
static void typed(HWND w, FIELD FAR *f, char c)
{
    LPSTR p = f->part[f->at];
    int n = length(p), i;
    if (c == '.' || c == ' ') {
        if (f->all || !n) { if (f->all && f->at < 3) go(w, f, f->at + 1, TRUE); else MessageBeep(0); }
        else if (f->at < 3) go(w, f, f->at + 1, TRUE);
        return;
    }
    if (c == '\b') {
        if (f->all) { p[0] = 0; f->col = 0; f->all = FALSE; }
        else if (f->col) { for (i = --f->col; i < n; i++) p[i] = p[i + 1]; }
        else { if (f->at) { go(w, f, f->at - 1, FALSE); f->col = length(f->part[f->at]); caret(w, f); } return; }
        again(w, f); tell(w, EN_CHANGE);
        return;
    }
    if (c < '0' || c > '9') { MessageBeep(0); return; }
    if (f->all) { p[0] = 0; n = f->col = 0; f->all = FALSE; }
    if (n == 3) { MessageBeep(0); return; }
    for (i = n; i >= f->col; i--) p[i + 1] = p[i];
    p[f->col++] = c;
    again(w, f);
    tell(w, EN_CHANGE);
    if (n == 2 && f->col == 3) { if (f->at < 3 || value(p) > 255) go(w, f, f->at < 3 ? f->at + 1 : 3, f->at < 3); }
}
static void paint(HWND w, FIELD FAR *f)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    HFONT o = SelectObject(dc, f->font ? f->font : GetStockObject(SYSTEM_FONT));
    RECT r, x;
    int k, d = digit(f, w);
    COLORREF ink = GetSysColor(IsWindowEnabled(w) ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT);
    GetClientRect(w, &r);
    SetBkMode(dc, TRANSPARENT);
    for (k = 0; k < 4; k++) {
        int l = left(w, f, k), n = length(f->part[k]);
        SetTextColor(dc, ink);
        if (f->focus && f->all && f->at == k) {
            HBRUSH b = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
            SetRect(&x, l - 1, 2, l + n * d + 1, r.bottom - 2);
            FillRect(dc, &x, b);
            DeleteObject(b);
            SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHTTEXT));
        }
        TextOut(dc, l, 2, f->part[k], n);
        SetTextColor(dc, ink);
        if (k) TextOut(dc, r.right * k / 4 - 4, 2, ".", 1);
    }
    SelectObject(dc, o);
    EndPaint(w, &ps);
}
/** @brief Its text: nothing unless all parts are there; "?" for some of them. */
static void text(FIELD FAR *f, LPSTR to, int size)
{
    char b[20];
    int k, n = 0;
    for (k = 0; k < 4; k++) if (f->part[k][0]) n++;
    if (!n) b[0] = 0;
    else if (n < 4) lstrcpy(b, "?");
    else wsprintf(b, "%d.%d.%d.%d", value(f->part[0]), value(f->part[1]), value(f->part[2]), value(f->part[3]));
    lstrcpyn(to, b, size);
}
static void settext(FIELD FAR *f, LPCSTR s)
{
    int k, n;
    for (k = 0; k < 4; k++) {
        for (n = 0; s && *s >= '0' && *s <= '9'; s++) if (n < 3) f->part[k][n++] = *s;
        f->part[k][n] = 0;
        if (s && *s == '.') s++;
    }
    f->at = 0; f->all = f->part[0][0] != 0; f->col = length(f->part[0]);
}
LRESULT FAR PASCAL __export __loadds IPProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    HGLOBAL h = (HGLOBAL)GetWindowWord(w, 0);
    FIELD FAR *f = h ? (FIELD FAR *)GlobalLock(h) : NULL;
    LRESULT r = 0;
    int k;
    char b[20];
    if (msg == WM_NCCREATE) {
        h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, sizeof(FIELD));
        if (!h) return FALSE;
        SetWindowWord(w, 0, (WORD)h);
        f = (FIELD FAR *)GlobalLock(h);
        settext(f, ((LPCREATESTRUCT)lp)->lpszName);
        GlobalUnlock(h);
        return DefWindowProc(w, msg, wp, lp);
    }
    if (!f) return DefWindowProc(w, msg, wp, lp);
    switch (msg) {
    case WM_NCDESTROY: GlobalUnlock(h); GlobalFree(h); SetWindowWord(w, 0, 0); return DefWindowProc(w, msg, wp, lp);
    case WM_GETDLGCODE: r = DLGC_WANTARROWS | DLGC_WANTCHARS; break;
    case WM_SETFONT: f->font = (HFONT)wp; if (LOWORD(lp)) again(w, f); break;
    case WM_GETFONT: r = (LRESULT)(WORD)f->font; break;
    case WM_SETTEXT: settext(f, (LPCSTR)lp); again(w, f); tell(w, EN_CHANGE); r = TRUE; break;
    case WM_GETTEXTLENGTH: text(f, b, sizeof b); r = lstrlen(b); break;
    case WM_GETTEXT: if (wp) { text(f, (LPSTR)lp, wp); r = lstrlen((LPSTR)lp); } break;
    case WM_ENABLE: InvalidateRect(w, NULL, TRUE); break;
    case WM_ERASEBKGND: { RECT q; GetClientRect(w, &q); FillRect((HDC)wp, &q, GetStockObject(WHITE_BRUSH)); r = 1; break; }
    case WM_PAINT: paint(w, f); break;
    case WM_LBUTTONDOWN: {
        RECT q;
        GetClientRect(w, &q);
        SetFocus(w);
        k = (int)LOWORD(lp) * 4 / (q.right ? q.right : 1);
        go(w, f, k > 3 ? 3 : k, TRUE);
        break; }
    case WM_SETFOCUS:
        f->focus = TRUE; f->at = 0; f->all = f->part[0][0] != 0; f->col = length(f->part[0]);
        CreateCaret(w, 0, 1, digit(f, w) * 2 - 2); again(w, f); ShowCaret(w);
        tell(w, EN_SETFOCUS);
        break;
    case WM_KILLFOCUS:
        f->focus = FALSE; DestroyCaret();
        if (value(f->part[f->at]) > 255) lstrcpy(f->part[f->at], "255");
        InvalidateRect(w, NULL, TRUE);
        tell(w, EN_KILLFOCUS);
        break;
    case WM_CHAR: if (wp != '\t' && wp != '\r' && wp != 27) typed(w, f, (char)wp); break;
    case WM_KEYDOWN:
        k = f->at;
        if (wp == VK_LEFT) { if (f->col && !f->all) { f->col--; caret(w, f); } else if (k) { go(w, f, k - 1, FALSE); f->col = length(f->part[f->at]); caret(w, f); } else { f->all = FALSE; f->col = 0; again(w, f); } }
        else if (wp == VK_RIGHT) { if (!f->all && f->col < length(f->part[k])) { f->col++; caret(w, f); } else if (k < 3) go(w, f, k + 1, FALSE); }
        else if (wp == VK_HOME) go(w, f, 0, TRUE);
        else if (wp == VK_END) go(w, f, 3, TRUE);
        else if (wp == VK_DELETE) {
            if (f->all) { f->part[k][0] = 0; f->col = 0; f->all = FALSE; }
            else { int i; for (i = f->col; f->part[k][i]; i++) f->part[k][i] = f->part[k][i + 1]; }
            again(w, f); tell(w, EN_CHANGE);
        } else r = DefWindowProc(w, msg, wp, lp);
        break;
    default: r = DefWindowProc(w, msg, wp, lp);
    }
    GlobalUnlock(h);
    return r;
}
BOOL ip_register(HINSTANCE hi)
{
    WNDCLASS c;
    if (GetClassInfo(hi, IPCLASS, &c)) return TRUE;
    c.style = 0; c.lpfnWndProc = IPProc; c.cbClsExtra = 0; c.cbWndExtra = 2; c.hInstance = hi; c.hIcon = 0;
    c.hCursor = LoadCursor(NULL, IDC_IBEAM); c.hbrBackground = GetStockObject(WHITE_BRUSH); c.lpszMenuName = NULL; c.lpszClassName = IPCLASS;
    return RegisterClass(&c);
}
