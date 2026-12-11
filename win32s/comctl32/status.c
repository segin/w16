/*
 * status.c - w16's COMCTL32: the status bar (msctls_statusbar32) and
 * CreateStatusWindow, DrawStatusText. At the bottom of its parent, full
 * width, its height the font's plus borders; up to 255 parts, each with a
 * sunken frame (SBT_POPOUT raised, SBT_NOBORDERS none) and its text in
 * MS Sans Serif 8, the last part taking the rest (-1) less the size grip
 * (SBARS_SIZEGRIP: diagonal stripes, highlight and two of shadow). Its
 * geometry against 3.1's Win32s: W32CC.
 */
#include "cci.h"

#define MAXPARTS 255
#define VBORDER 2                       /* (SB_GETBORDERS: 0, 2, 2) */
#define HBORDER 0
#define BETWEEN 2

typedef struct {
    int n;
    int right[MAXPARTS];
    char *text[MAXPARTS];
    WORD type[MAXPARTS];
    int simple;
    char *stext;
    HFONT font, own;
    int minh;
} SB;

static char *dup(const char *s)
{
    int n = 0;
    char *d;
    if (!s)
        return 0;
    while (s[n])
        n++;
    d = (char *)cc_alloc(n + 1);
    if (d)
        CopyMemory(d, s, n + 1);
    return d;
}

static HFONT sb_font(SB *p)
{
    if (!p->font) {
        LOGFONTA lf;
        ZeroMemory(&lf, sizeof lf);
        lf.lfHeight = -11;              /* (8 points at 96 dpi) */
        lf.lfWeight = FW_NORMAL;
        lstrcpyA(lf.lfFaceName, "MS Sans Serif");
        p->own = p->font = CreateFontIndirectA(&lf);
    }
    return p->font;
}

static int sb_height(HWND h, SB *p)
{
    HDC dc = GetDC(h);
    HFONT o = (HFONT)SelectObject(dc, sb_font(p));
    TEXTMETRICA tm;
    int ht;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    ht = tm.tmHeight + 2 * VBORDER + 2;
    return ht < p->minh ? p->minh : ht;
}

/* at the bottom of the parent, its width (CCS_NORESIZE: as made) */
static void sb_place(HWND h, SB *p)
{
    RECT r;
    HWND par = GetParent(h);
    int ht;
    if (!par || (GetWindowLongA(h, GWL_STYLE) & CCS_NORESIZE))
        return;
    GetClientRect(par, &r);
    ht = sb_height(h, p);
    if (GetWindowLongA(h, GWL_STYLE) & CCS_TOP)
        SetWindowPos(h, 0, 0, 0, r.right, ht, SWP_NOZORDER | SWP_NOACTIVATE);
    else
        SetWindowPos(h, 0, 0, r.bottom - ht, r.right, ht, SWP_NOZORDER | SWP_NOACTIVATE);
}

static int grip(HWND h)
{
    return (GetWindowLongA(h, GWL_STYLE) & SBARS_SIZEGRIP) != 0;
}

static void part_rect(HWND h, SB *p, int i, RECT *r)
{
    RECT c;
    GetClientRect(h, &c);
    r->top = VBORDER;
    r->bottom = c.bottom;
    r->left = i ? p->right[i - 1] + BETWEEN : HBORDER;
    r->right = p->right[i] < 0 ? c.right : p->right[i];
    if (r->right > c.right)
        r->right = c.right;
    /* (the size grip is drawn over the last part: 3.1's Win32s, W32CC) */
}

static void draw_text(HDC dc, const RECT *r, const char *s, WORD type)
{
    RECT t = *r;
    if (type & SBT_POPOUT)
        cc_raised(dc, r);
    else if (!(type & SBT_NOBORDERS))
        cc_sunken(dc, r);
    if (!s)
        return;
    t.left += 3;
    t.right -= 1;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    DrawTextA(dc, s, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
}

/* the size grip: 3.1's Win32s's, 16 pixels square in the bottom right
   corner over the last part's frame (W32CC): h highlight, s shadow */
static const char grip_glyph[16][17] = {
    "...............h", "..............hs", ".............hss", "............hss.",
    "...........hss..", "..........hss.h.", ".........hss.hs.", "........hss.hss.",
    ".......hss.hss..", "......hss.hss.h.", ".....hss.hss.hs.", "....hss.hss.hss.",
    "...hss.hss.hss..", "..hss.hss.hss.h.", ".hss.hss.hss.hs.", "hss.............",
};

static void draw_grip(HWND h, HDC dc)
{
    RECT c, g;
    COLORREF hi = GetSysColor(COLOR_BTNHIGHLIGHT), sh = GetSysColor(COLOR_BTNSHADOW);
    int x, y;
    GetClientRect(h, &c);
    g.left = c.right - 16;
    g.top = c.bottom - 16;
    g.right = c.right;
    g.bottom = c.bottom;
    cc_fill(dc, &g, COLOR_BTNFACE);
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++)
            if (grip_glyph[y][x] != '.')
                SetPixel(dc, g.left + x, g.top + y, grip_glyph[y][x] == 'h' ? hi : sh);
}

static void sb_paint(HWND h, SB *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HFONT o = (HFONT)SelectObject(dc, sb_font(p));
    RECT r;
    int i;
    if (p->simple) {
        GetClientRect(h, &r);
        r.top = VBORDER;
        draw_text(dc, &r, p->stext, 0);
    } else
        for (i = 0; i < p->n; i++) {
            part_rect(h, p, i, &r);
            if (p->type[i] & SBT_OWNERDRAW) {
                DRAWITEMSTRUCT di;
                di.CtlType = 0;
                di.CtlID = GetDlgCtrlID(h);
                di.itemID = i;
                di.itemAction = ODA_DRAWENTIRE;
                di.itemState = 0;
                di.hwndItem = h;
                di.hDC = dc;
                di.rcItem = r;
                di.itemData = (DWORD)p->text[i];
                SendMessageA(GetParent(h), WM_DRAWITEM, di.CtlID, (LPARAM)&di);
            } else
                draw_text(dc, &r, p->text[i], p->type[i]);
        }
    if (grip(h))
        draw_grip(h, dc);
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

static LRESULT get_text(SB *p, int i, char *buf)
{
    const char *s = p->simple && i == 255 ? p->stext : (i < p->n ? p->text[i] : 0);
    int n = 0;
    if (i >= p->n && !(p->simple && i == 255))
        return 0;
    if (s && !(p->type[i < p->n ? i : 0] & SBT_OWNERDRAW))
        while (s[n])
            n++;
    if (buf) {
        if (s)
            CopyMemory(buf, s, n + 1);
        else
            buf[0] = 0;
    }
    return MAKELONG(n, i < p->n ? p->type[i] : 0);
}

LRESULT CALLBACK status_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    SB *p = CC_DATA(h, SB);
    int i;
    switch (m) {
    case WM_NCCREATE:
        p = (SB *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->n = 1;
        p->right[0] = -1;
        p->text[0] = dup(((CREATESTRUCTA *)l)->lpszName);
        CC_SETDATA(h, p);
        break;
    case WM_CREATE:
        sb_place(h, p);
        return 0;
    case WM_NCDESTROY:
        if (p) {
            for (i = 0; i < p->n; i++)
                if (!(p->type[i] & SBT_OWNERDRAW))
                    cc_free(p->text[i]);
            cc_free(p->stext);
            if (p->own)
                DeleteObject(p->own);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_SIZE:
        sb_place(h, p);
        return 0;
    case WM_PAINT:
        sb_paint(h, p);
        return 0;
    case WM_SETFONT:
        p->font = (HFONT)w;
        if (LOWORD(l))
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)p->font;
    case WM_SETTEXT:
        cc_free(p->text[0]);
        p->text[0] = dup((const char *)l);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case WM_GETTEXT:
        return LOWORD(get_text(p, 0, 0)) < (int)w ? (get_text(p, 0, (char *)l), LOWORD(get_text(p, 0, 0))) : 0;
    case WM_GETTEXTLENGTH:
        return LOWORD(get_text(p, 0, 0));
    case WM_NCHITTEST:
        if (grip(h)) {
            RECT c;
            POINT pt;
            pt.x = (short)LOWORD(l);
            pt.y = (short)HIWORD(l);
            ScreenToClient(h, &pt);
            GetClientRect(h, &c);
            if (pt.x >= c.right - c.bottom)
                return HTBOTTOMRIGHT;
        }
        break;
    case SB_SETPARTS:
        if (!w || w > MAXPARTS || !l)
            return FALSE;
        for (i = (int)w; i < p->n; i++)
            if (!(p->type[i] & SBT_OWNERDRAW)) {
                cc_free(p->text[i]);
                p->text[i] = 0;
            }
        p->n = (int)w;
        for (i = 0; i < p->n; i++)
            p->right[i] = ((const int *)l)[i];
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case SB_GETPARTS:
        for (i = 0; l && i < p->n && i < (int)w; i++)
            ((int *)l)[i] = p->right[i];
        return p->n;
    case SB_SETTEXTA:
        i = LOBYTE(w);
        if (i == 255) {
            cc_free(p->stext);
            p->stext = dup((const char *)l);
        } else {
            if (i >= p->n)
                return FALSE;
            if (!(p->type[i] & SBT_OWNERDRAW))
                cc_free(p->text[i]);
            p->type[i] = (WORD)(w & 0xFF00);
            p->text[i] = (w & SBT_OWNERDRAW) ? (char *)l : dup((const char *)l);
        }
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case SB_GETTEXTA:
        return get_text(p, (int)w, (char *)l);
    case SB_GETTEXTLENGTHA:
        return get_text(p, (int)w, 0);
    case SB_GETBORDERS:
        if (!l)
            return FALSE;
        ((int *)l)[0] = HBORDER;
        ((int *)l)[1] = VBORDER;
        ((int *)l)[2] = BETWEEN;
        return TRUE;
    case SB_SETMINHEIGHT:
        p->minh = (int)w;
        return 0;
    case SB_SIMPLE:
        p->simple = w != 0;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case SB_GETRECT:
        if ((int)w >= p->n || !l)
            return FALSE;
        part_rect(h, p, (int)w, (RECT *)l);
        return TRUE;
    }
    return DefWindowProcA(h, m, w, l);
}

HWND WINAPI CreateStatusWindowA(LONG style, LPCSTR text, HWND parent, UINT id)
{
    return CreateWindowA(STATUSCLASSNAMEA, text, style, 0, 0, 0, 0, parent, (HMENU)id, cc_inst, NULL);
}

HWND WINAPI CreateStatusWindowW(LONG style, LPCWSTR text, HWND parent, UINT id)
{
    (void)style; (void)text; (void)parent; (void)id;
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);   /* (3.1's Win32s: a stub) */
    return NULL;
}

void WINAPI DrawStatusTextA(HDC dc, LPCRECT r, LPCSTR text, UINT type)
{
    if (!dc || !r) {
        SetLastError(ERROR_INVALID_PARAMETER);  /* (3.1's Win32s: 1, 57h) */
        return;
    }
    draw_text(dc, r, text, (WORD)type);
}

void WINAPI DrawStatusTextW(HDC dc, LPCRECT r, LPCWSTR text, UINT type)
{
    (void)dc; (void)r; (void)text; (void)type;
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
}
