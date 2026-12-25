/**
 * @file header.c
 * @brief COMMCTRL.DLL: the header (class msctls_headerbar), titles over
 * columns whose borders can be dragged, and CreateHeaderWindow (9).
 *
 * Its messages are the status bar's (texts, tabs in them, parts), as
 * WfW's Print Manager was seen to send them to a stand-in, and two of its
 * own; observed with the probe CCQ.EXE (tests/apps/ccq.c, obs CC5, CC7):
 * SB_SETPARTS takes the columns' widths, their right borders in them; a
 * text sent with 0400h makes its column the one that takes the room the
 * others leave; WM_USER + 256 keeps the widths in an INI file, the class's
 * name as the key ({ section, file or NULL: WIN.INI }; wParam TRUE saves);
 * WM_USER + 257 lets the keyboard move the borders. The parent gets
 * WM_COMMAND with the header's ID: LOWORD(lParam) the column (-1: none any
 * more), HIWORD 101h a drag begins, 102h goes on, 103h ends, 111h and 112h
 * round the keyboard's. A drag gives and takes the last column's room.
 */
#include "cc.h"

#define HB_SAVERESTORE      (WM_USER + 256)
#define HB_ADJUST           (WM_USER + 257)
#define HBT_SPRING          0x0400
#define HBN_BEGINDRAG       0x0101
#define HBN_DRAGGING        0x0102
#define HBN_ENDDRAG         0x0103
#define HBN_BEGINADJUST     0x0111
#define HBN_ENDADJUST       0x0112
#define HD_NEAR             3           /* pixels from a border that still take it */
#define HD_TEXT             3           /* a text from its column's edge */

/** @brief A header's data. */
typedef struct {
    int n;                              /* columns */
    HGLOBAL hw, ht;                     /* their widths; their texts' blocks (0: none) and types */
    int spring;                         /* the column that takes the rest, or -1 */
    int drag;                           /* the border dragged, or -1 */
    HWND focus;                         /* had the focus before */
    int off;                            /* the pointer from it */
    HFONT font;
} HD, FAR *LPHD;

/** @brief A column's text. */
typedef struct {
    LPSTR s;
    WORD type;
} HDTEXT, FAR *LPHDTEXT;

static HFONT font;                      /* MS Sans Serif 8, for all */

static HFONT use_font(LPHD p)
{
    if (p->font)
        return p->font;
    if (!font) {
        LOGFONT lf;
        HDC dc = GetDC(NULL);
        LPBYTE b = (LPBYTE)&lf;
        int i;
        for (i = 0; i < (int)sizeof lf; i++)
            b[i] = 0;
        lf.lfHeight = -MulDiv(8, GetDeviceCaps(dc, LOGPIXELSY), 72);
        ReleaseDC(NULL, dc);
        lf.lfWeight = FW_NORMAL;
        lf.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS;
        lstrcpy(lf.lfFaceName, "MS Sans Serif");
        font = CreateFontIndirect(&lf);
    }
    return font;
}

/** @brief At the library's end. */
void header_end(void)
{
    if (font)
        DeleteObject(font);
    font = NULL;
}

static int FAR *widths(LPHD p)
{
    return (int FAR *)GlobalLock(p->hw);
}

static LPHDTEXT texts(LPHD p)
{
    return (LPHDTEXT)GlobalLock(p->ht);
}

/** @brief The border after column i. */
static int border(HWND h, LPHD p, int i)
{
    int FAR *w = widths(p), k, x = 0, sum = 0;
    RECT c;
    for (k = 0; k < p->n; k++)
        sum += w[k];
    GetClientRect(h, &c);
    for (k = 0; k <= i; k++) {
        x += w[k];
        if (k == p->spring && c.right > sum)
            x += c.right - sum;
    }
    GlobalUnlock(p->hw);
    return x;
}

/** @brief The widths as they are seen: the spring's room in them. */
static void settle(HWND h, LPHD p)
{
    int FAR *w = widths(p);
    int i, sum = 0;
    RECT c;
    GetClientRect(h, &c);
    for (i = 0; i < p->n; i++)
        sum += w[i];
    if (p->spring >= 0 && c.right > sum)
        w[p->spring] += c.right - sum;
    p->spring = -1;
    GlobalUnlock(p->hw);
}

static void place(HWND h, LPHD p)
{
    LONG st = GetWindowLong(h, GWL_STYLE);
    HWND par = GetParent(h);
    RECT c;
    TEXTMETRIC tm;
    HDC dc;
    HFONT of;
    int b, ht;
    if (!par || (st & CCS_NORESIZE))
        return;
    dc = GetDC(h);
    of = SelectObject(dc, use_font(p));
    GetTextMetrics(dc, &tm);
    SelectObject(dc, of);
    ReleaseDC(h, dc);
    b = (st & WS_BORDER) ? 1 : 0;
    ht = tm.tmHeight + 2 + 2 * b;
    GetClientRect(par, &c);
    if ((st & 3) == CCS_NOMOVEY) {
        RECT r;
        GetWindowRect(h, &r);
        ScreenToClient(par, (LPPOINT)&r.left);
        SetWindowPos(h, NULL, -b, r.top, c.right + 2 * b, ht, SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    SetWindowPos(h, NULL, -b, (st & 3) == CCS_BOTTOM ? c.bottom + b - ht : -b, c.right + 2 * b, ht,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

static void paint(HWND h, LPHD p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HFONT of = SelectObject(dc, use_font(p));
    LPHDTEXT t = texts(p);
    RECT c, r;
    int i, k, x = 0, w;
    GetClientRect(h, &c);
    cc_fill(dc, 0, 0, c.right, 1, COLOR_BTNHIGHLIGHT);
    cc_fill(dc, 0, 1, c.right, c.bottom, COLOR_BTNFACE);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(IsWindowEnabled(h) ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
    for (i = 0; i < p->n && x < c.right; i++) {
        LPCSTR s = t[i].s;
        int right = i == p->n - 1 ? c.right : min(border(h, p, i), c.right);
        SetRect(&r, x, 1, right, c.bottom);
        for (k = 0; k < 3 && s && *s; k++) {
            int n = 0;
            while (s[n] && s[n] != '\t')
                n++;
            if (n) {
                w = LOWORD(GetTextExtent(dc, s, n));
                ExtTextOut(dc, k == 0 ? r.left + HD_TEXT : k == 1 ? (r.left + r.right - w) / 2 : r.right - HD_TEXT - w,
                           1, ETO_CLIPPED, &r, s, n, NULL);
            }
            s += n;
            if (*s)
                s++;
        }
        if (i < p->n - 1)
            cc_fill(dc, right, 0, right + 1, c.bottom, COLOR_WINDOWFRAME);
        x = right;
    }
    GlobalUnlock(p->ht);
    SelectObject(dc, of);
    EndPaint(h, &ps);
}

/** @brief The number of columns, their widths. */
static BOOL set_parts(HWND h, LPHD p, int n, const int FAR *w)
{
    HGLOBAL nw, nt;
    LPHDTEXT t;
    int i;
    if (n <= 0 || n > 0x2000)
        return FALSE;
    t = texts(p);
    for (i = n; i < p->n; i++)
        cc_free(t[i].s);
    GlobalUnlock(p->ht);
    nt = GlobalReAlloc(p->ht, (WORD)n * (WORD)sizeof(HDTEXT), GMEM_MOVEABLE | GMEM_ZEROINIT);
    nw = GlobalReAlloc(p->hw, (WORD)n * (WORD)sizeof(int), GMEM_MOVEABLE | GMEM_ZEROINIT);
    if (nt)
        p->ht = nt;
    if (nw)
        p->hw = nw;
    if (!nt || !nw) {
        p->n = min(n, p->n);
        return FALSE;
    }
    p->n = n;
    if (p->spring >= n)
        p->spring = -1;
    cc_copy(widths(p), w, n * sizeof(int));
    GlobalUnlock(p->hw);
    InvalidateRect(h, NULL, FALSE);
    return TRUE;
}

static BOOL set_text(HWND h, LPHD p, int i, WORD type, LPCSTR s)
{
    LPHDTEXT t;
    LPSTR n = NULL;
    if (i < 0 || i >= p->n)
        return FALSE;
    if (s && *s && cc_alloc((DWORD)lstrlen(s) + 1, (LPVOID FAR *)&n))
        lstrcpy(n, s);
    t = texts(p);
    cc_free(t[i].s);
    t[i].s = n;
    t[i].type = type;
    GlobalUnlock(p->ht);
    if (type & HBT_SPRING)
        p->spring = i;
    InvalidateRect(h, NULL, FALSE);
    return TRUE;
}

static void tell(HWND h, WORD code, int column)
{
    SendMessage(GetParent(h), WM_COMMAND, GetDlgCtrlID(h), MAKELPARAM(column, code));
}

/** @brief Moves the border after column i to x: the last column gives or
 *  takes the room. */
static void move_border(HWND h, LPHD p, int i, int x)
{
    int FAR *w;
    int k, left = 0, by, last = p->n - 1;
    RECT c;
    if (i < 0 || i >= last)
        return;
    settle(h, p);
    if (i)
        left = border(h, p, i - 1);
    GetClientRect(h, &c);
    x = max(x, left + 1);
    w = widths(p);
    by = x - left - w[i];
    /* what the last column has, up to the right side */
    w[last] = c.right;
    w[i] += by;
    for (k = 0; k < last; k++)
        w[last] -= w[k];
    if (w[last] < 1)
        w[last] = 1;
    GlobalUnlock(p->hw);
    InvalidateRect(h, NULL, FALSE);
    UpdateWindow(h);
}

static int border_at(HWND h, LPHD p, int x)
{
    int i;
    for (i = p->n - 2; i >= 0; i--) {
        int b = border(h, p, i);
        if (x >= b - HD_NEAR && x <= b + HD_NEAR)
            return i;
    }
    return -1;
}

static void drag_end(HWND h, LPHD p)
{
    if (p->drag < 0)
        return;
    p->drag = -1;
    if (GetCapture() == h)
        ReleaseCapture();
    tell(h, HBN_DRAGGING, -1);
    tell(h, HBN_ENDDRAG, -1);
    if (p->focus && IsWindow(p->focus) && GetFocus() == h)
        SetFocus(p->focus);
}

/** @brief HB_ADJUST: the arrows move a border, Tab goes to the next, Enter
 *  keeps the widths, Escape takes the old ones back. (WfW's does not return
 *  meanwhile either; its keys UNVERIFIED.) */
static BOOL adjust(HWND h, LPHD p)
{
    MSG m;
    HGLOBAL old;
    int i = 0, x, step;
    BOOL done = FALSE, keep = FALSE;
    HWND focus = GetFocus();
    if (p->n < 2)
        return FALSE;
    settle(h, p);
    old = GlobalAlloc(GMEM_MOVEABLE, (WORD)p->n * (WORD)sizeof(int));
    if (!old)
        return FALSE;
    cc_copy(GlobalLock(old), widths(p), p->n * sizeof(int));
    GlobalUnlock(old);
    GlobalUnlock(p->hw);
    tell(h, HBN_BEGINADJUST, 0);
    tell(h, HBN_BEGINDRAG, i);
    SetFocus(h);
    while (!done && IsWindow(h) && GetMessage(&m, NULL, 0, 0)) {
        if (m.message != WM_KEYDOWN) {
            if (m.message == WM_LBUTTONDOWN || m.message == WM_SYSKEYDOWN || m.message == WM_NCLBUTTONDOWN)
                done = keep = TRUE;
            TranslateMessage(&m);
            DispatchMessage(&m);
            continue;
        }
        step = GetKeyState(VK_CONTROL) < 0 ? 1 : 4;
        x = border(h, p, i);
        switch (m.wParam) {
        case VK_LEFT:
        case VK_RIGHT:
            move_border(h, p, i, x + (m.wParam == VK_LEFT ? -step : step));
            tell(h, HBN_DRAGGING, i);
            break;
        case VK_TAB:
            tell(h, HBN_ENDDRAG, i);
            i = (i + (GetKeyState(VK_SHIFT) < 0 ? p->n - 2 : 1)) % (p->n - 1);
            tell(h, HBN_BEGINDRAG, i);
            break;
        case VK_RETURN:
            keep = TRUE;
            /* fall through */
        case VK_ESCAPE:
            done = TRUE;
            break;
        }
    }
    if (m.message == WM_QUIT)
        PostQuitMessage(m.wParam);
    if (IsWindow(h)) {
        if (!keep) {
            cc_copy(widths(p), GlobalLock(old), p->n * sizeof(int));
            GlobalUnlock(old);
            GlobalUnlock(p->hw);
            InvalidateRect(h, NULL, FALSE);
        }
        tell(h, HBN_ENDDRAG, i);
        tell(h, HBN_ENDADJUST, 0);
        if (IsWindow(focus))
            SetFocus(focus);
    }
    GlobalFree(old);
    return keep;
}

/** @brief The class's window procedure (WfW's ordinal 20). */
LRESULT CCAPI HeaderWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LPHD p = (LPHD)GetWindowLong(h, 0);
    int i;
    if (!p && m != WM_NCCREATE)
        return DefWindowProc(h, m, w, l);
    switch (m) {
    case WM_NCCREATE:
        if (!cc_alloc(sizeof *p, (LPVOID FAR *)&p))
            return FALSE;
        p->n = 0;                       /* (none until SB_SETPARTS) */
        p->spring = p->drag = -1;
        p->hw = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(int));
        p->ht = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(HDTEXT));
        if (!p->hw || !p->ht) {
            if (p->hw)
                GlobalFree(p->hw);
            cc_free(p);
            return FALSE;
        }
        SetWindowLong(h, 0, (LONG)p);
        break;
    case WM_CREATE:
    case WM_SIZE:
        place(h, p);
        if (m == WM_CREATE)
            return 0;
        InvalidateRect(h, NULL, FALSE);
        break;
    case WM_DESTROY: {
        LPHDTEXT t = texts(p);
        for (i = 0; i < p->n; i++)
            cc_free(t[i].s);
        GlobalUnlock(p->ht);
        GlobalFree(p->ht);
        GlobalFree(p->hw);
        SetWindowLong(h, 0, 0);
        cc_free(p);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(h, p);
        return 0;
    case WM_SETFONT:
        p->font = (HFONT)w;
        place(h, p);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)(WORD)use_font(p);
    case WM_SETTEXT:
        return set_text(h, p, 0, 0, (LPCSTR)l);
    case WM_GETTEXT:
    case WM_GETTEXTLENGTH: {
        LPHDTEXT t = texts(p);
        i = p->n && t[0].s ? lstrlen(t[0].s) : 0;
        if (m == WM_GETTEXT) {
            if (!w)
                i = 0;
            else {
                i = min(i, (int)w - 1);
                cc_copy((LPVOID)l, t[0].s, i);
                ((LPSTR)l)[i] = 0;
            }
        }
        GlobalUnlock(p->ht);
        return i;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT at;
            GetCursorPos(&at);
            ScreenToClient(h, &at);
            SetCursor(LoadCursor(NULL, border_at(h, p, at.x) >= 0 ? IDC_SIZEWE : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        i = border_at(h, p, (int)LOWORD(l));
        if (i >= 0) {
            settle(h, p);
            p->drag = i;
            p->off = (int)LOWORD(l) - border(h, p, i);
            SetCapture(h);
            p->focus = SetFocus(h);
            tell(h, HBN_BEGINDRAG, i);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (p->drag >= 0) {
            move_border(h, p, p->drag, (int)LOWORD(l) - p->off);
            tell(h, HBN_DRAGGING, p->drag);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_CANCELMODE:
        drag_end(h, p);
        return 0;
    case SB_SETTEXT:
        return set_text(h, p, LOBYTE(w), w & 0xFF00, (LPCSTR)l);
    case SB_GETTEXT:
    case SB_GETTEXTLENGTH: {
        LPHDTEXT t;
        LONG r;
        i = LOBYTE(w);
        if (i >= p->n)
            return 0;
        t = texts(p);
        if (m == SB_GETTEXT)
            lstrcpy((LPSTR)l, t[i].s ? t[i].s : (LPSTR)"");
        r = MAKELONG(t[i].s ? lstrlen(t[i].s) : 0, t[i].type);
        GlobalUnlock(p->ht);
        return r;
    }
    case SB_SETPARTS:
        return set_parts(h, p, (int)w, (const int FAR *)l);
    case SB_GETPARTS:
        if (l) {
            cc_copy((LPVOID)l, widths(p), min((int)w, p->n) * sizeof(int));
            GlobalUnlock(p->hw);
        }
        return p->n;
    case HB_SAVERESTORE: {
        LPCSTR FAR *s = (LPCSTR FAR *)l;
        LPCSTR file = s[1] ? s[1] : (LPCSTR)"WIN.INI";
        BOOL r;
        if (w) {
            r = WritePrivateProfileStruct(s[0], "msctls_headerbar", widths(p), p->n * sizeof(int), file);
            GlobalUnlock(p->hw);
        } else {
            HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (WORD)p->n * (WORD)sizeof(int));
            if (!g)
                return FALSE;
            r = GetPrivateProfileStruct(s[0], "msctls_headerbar", GlobalLock(g), p->n * sizeof(int), file);
            if (r)
                set_parts(h, p, p->n, (const int FAR *)GlobalLock(g));
            GlobalFree(g);
        }
        return r;
    }
    case HB_ADJUST:
        return adjust(h, p);
    }
    return DefWindowProc(h, m, w, l);
}

/** @brief CreateHeaderWindow (9): a header, its first column's text. */
HWND CCAPI CreateHeaderWindow(LONG style, LPCSTR text, HWND parent, WORD id)
{
    return CreateWindow("msctls_headerbar", text, style, 0, 0, 0, 0, parent, (HMENU)id, cc_inst, NULL);
}
