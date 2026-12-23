/**
 * @file status.c
 * @brief COMMCTRL.DLL: the status bar (class msctls_statusbar),
 * CreateStatusWindow and DrawStatusText.
 *
 * Observed (CCP.EXE, obs CC1; VGA): at the bottom of its parent, a pixel
 * past its sides, 25 high with WS_BORDER: a highlight line on top, then
 * the parts, 2 pixels down, a sunken edge each (SBT_POPOUT raised,
 * SBT_NOBORDERS none), 8 pixels from the sides and between them
 * (SB_GETBORDERS: 8, 2, 8); a part ends at the place SB_SETPARTS gives,
 * -1 at the right side less 8. The text, MS Sans Serif 10, starts 3 pixels
 * in and 1 down; after a tab it is centred, after another right-aligned.
 * In simple mode (SB_SIMPLE) part 255's text alone, without an edge.
 */
#include "cc.h"

#define MAXPARTS 32

typedef struct {
    int n;                              /* parts */
    int right[MAXPARTS];
    WORD type[MAXPARTS];
    LPSTR text[MAXPARTS + 1];           /* [MAXPARTS]: the simple text */
    BOOL simple;
    WORD stype;
    HFONT font;
    int minh, bx, by, between;
} SB, FAR *LPSB;

/** @brief One part: its edge, its ground and its text (tabs: left, centre,
 *  right).
 *  @param r with the edge  @param fill the ground is painted too */
static void draw_part(HDC dc, const RECT FAR *r, LPCSTR s, WORD type)
{
    RECT t = *r, part;
    int k;
    if (!(type & SBT_NOBORDERS))
        cc_edge(dc, r, !(type & SBT_POPOUT));
    InflateRect(&t, -1, -1);
    cc_fill(dc, t.left, t.top, t.right, t.bottom, COLOR_BTNFACE);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    for (k = 0; k < 3 && s && *s; k++) {
        int n = 0;
        DWORD ext;
        int w, x;
        while (s[n] && s[n] != '\t')
            n++;
        if (n) {
            ext = GetTextExtent(dc, s, n);
            w = LOWORD(ext);
            x = k == 0 ? r->left + 3 : k == 1 ? (r->left + r->right - w) / 2 : r->right - 3 - w;
            part = t;
            ExtTextOut(dc, x, r->top + 1, ETO_CLIPPED, &part, s, n, NULL);
        }
        s += n;
        if (*s)
            s++;
    }
}

void CCAPI DrawStatusText(HDC dc, LPRECT r, LPCSTR text, WORD type)
{
    draw_part(dc, r, text, type);
}

/** @brief The bar's place: the parent's bottom, its width, the height its
 *  font needs. */
static void place(HWND h, LPSB p)
{
    LONG st = GetWindowLong(h, GWL_STYLE);
    HWND par = GetParent(h);
    HDC dc;
    HFONT of;
    TEXTMETRIC tm;
    RECT c;
    int b, ht;
    if (!par || (st & CCS_NORESIZE))
        return;
    dc = GetDC(h);
    of = SelectObject(dc, p->font ? p->font : cc_font());
    GetTextMetrics(dc, &tm);
    SelectObject(dc, of);
    ReleaseDC(h, dc);
    b = (st & WS_BORDER) ? 1 : 0;
    ht = max(p->minh, tm.tmHeight + 1) + 3 * p->by + 2 * b;
    GetClientRect(par, &c);
    SetWindowPos(h, NULL, -b, (st & 3) == CCS_TOP ? -b : c.bottom + b - ht, c.right + 2 * b, ht,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

static void part_rect(HWND h, LPSB p, int i, LPRECT r)
{
    RECT c;
    GetClientRect(h, &c);
    r->left = i ? p->right[i - 1] + p->between : p->bx;
    r->right = p->right[i] < 0 || p->right[i] > c.right - p->bx ? c.right - p->bx : p->right[i];
    r->top = p->by;
    r->bottom = c.bottom - p->by;
}

static void paint(HWND h, LPSB p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HFONT of = SelectObject(dc, p->font ? p->font : cc_font());
    RECT c, r;
    int i, x = 0;
    GetClientRect(h, &c);
    cc_fill(dc, 0, 0, c.right, 1, COLOR_BTNHIGHLIGHT);
    /* the ground round the parts only, so that nothing blinks */
    cc_fill(dc, 0, 1, c.right, p->by, COLOR_BTNFACE);
    if (p->simple) {
        SetRect(&r, 1, p->by, c.right + 1, c.bottom + 1);
        draw_part(dc, &r, p->text[MAXPARTS], p->stype | SBT_NOBORDERS);
        cc_fill(dc, 0, p->by, c.right, p->by + 1, COLOR_BTNFACE);
        cc_fill(dc, 0, p->by, 2, c.bottom, COLOR_BTNFACE);
    } else {
        cc_fill(dc, 0, c.bottom - p->by, c.right, c.bottom, COLOR_BTNFACE);
        for (i = 0; i < p->n; i++) {
            part_rect(h, p, i, &r);
            cc_fill(dc, x, r.top, r.left, r.bottom, COLOR_BTNFACE);
            if (r.right > r.left) {
                if (p->type[i] & SBT_NOBORDERS)
                    cc_fill(dc, r.left, r.top, r.right, r.bottom, COLOR_BTNFACE);
                draw_part(dc, &r, p->text[i], p->type[i]);
                x = r.right;
            }
        }
        cc_fill(dc, x, p->by, c.right, c.bottom - p->by, COLOR_BTNFACE);
    }
    SelectObject(dc, of);
    EndPaint(h, &ps);
}

/** @brief Keeps a copy of a text for a part.
 *  @return whether it changed */
static BOOL set_text(LPSB p, int i, LPCSTR s)
{
    LPSTR n = NULL;
    if (!s)
        s = "";
    if (p->text[i] ? !lstrcmp(p->text[i], s) : !*s)
        return FALSE;
    if (*s && cc_alloc((DWORD)lstrlen(s) + 1, (LPVOID FAR *)&n))
        lstrcpy(n, s);
    cc_free(p->text[i]);
    p->text[i] = n;
    return TRUE;
}

static int text_len(LPSB p, int i)
{
    return p->text[i] ? lstrlen(p->text[i]) : 0;
}

LRESULT CCAPI StatusWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LPSB p = (LPSB)GetWindowLong(h, 0);
    int i;
    if (!p && m != WM_NCCREATE)
        return DefWindowProc(h, m, w, l);
    switch (m) {
    case WM_NCCREATE:
        if (!cc_alloc(sizeof *p, (LPVOID FAR *)&p))
            return FALSE;
        p->n = 1;
        p->right[0] = -1;
        p->bx = p->between = 8;
        p->by = 2;
        SetWindowLong(h, 0, (LONG)p);
        set_text(p, 0, ((CREATESTRUCT FAR *)l)->lpszName);
        break;
    case WM_CREATE:
    case WM_SIZE:
        place(h, p);
        if (m == WM_CREATE)
            return 0;
        break;
    case WM_DESTROY:
        for (i = 0; i <= MAXPARTS; i++)
            cc_free(p->text[i]);
        SetWindowLong(h, 0, 0);
        cc_free(p);
        return 0;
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
        return (LRESULT)(WORD)(p->font ? p->font : cc_font());
    case WM_SETTEXT:
        set_text(p, 0, (LPCSTR)l);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETTEXT:
        if (!w)
            return 0;
        i = min((int)w - 1, text_len(p, 0));
        cc_copy((LPVOID)l, p->text[0], i);
        ((LPSTR)l)[i] = 0;
        return i;
    case WM_GETTEXTLENGTH:
        return text_len(p, 0);
    case SB_SETTEXT: {
        RECT r;
        i = LOBYTE(w);
        if (i == 255) {
            if (set_text(p, MAXPARTS, (LPCSTR)l) | (p->stype != (w & 0xFF00))) {
                p->stype = w & 0xFF00;
                if (p->simple)
                    InvalidateRect(h, NULL, FALSE);
            }
            return TRUE;
        }
        if (i >= p->n)
            return FALSE;
        if (set_text(p, i, (LPCSTR)l) | (p->type[i] != (w & 0xFF00))) {
            p->type[i] = w & 0xFF00;
            if (!p->simple) {
                part_rect(h, p, i, &r);
                InvalidateRect(h, &r, FALSE);
            }
        }
        return TRUE;
    }
    case SB_GETTEXT:
    case SB_GETTEXTLENGTH:
        i = LOBYTE(w);
        if (i >= p->n)
            return 0;
        if (m == SB_GETTEXT)
            lstrcpy((LPSTR)l, p->text[i] ? p->text[i] : (LPSTR)"");
        return MAKELONG(text_len(p, i), p->type[i]);
    case SB_SETPARTS:
        if (!w || w > MAXPARTS)
            return FALSE;
        for (i = (int)w; i < p->n; i++) {
            set_text(p, i, NULL);
            p->type[i] = 0;
        }
        p->n = (int)w;
        for (i = 0; i < p->n; i++)
            p->right[i] = ((int FAR *)l)[i];
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    case SB_GETPARTS:
        for (i = 0; l && i < p->n && i < (int)w; i++)
            ((int FAR *)l)[i] = p->right[i];
        return p->n;
    case SB_SETBORDERS:
        if (((int FAR *)l)[0] >= 0)
            p->bx = ((int FAR *)l)[0];
        if (((int FAR *)l)[1] >= 0)
            p->by = ((int FAR *)l)[1];
        if (((int FAR *)l)[2] >= 0)
            p->between = ((int FAR *)l)[2];
        place(h, p);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    case SB_GETBORDERS:
        ((int FAR *)l)[0] = p->bx;
        ((int FAR *)l)[1] = p->by;
        ((int FAR *)l)[2] = p->between;
        return TRUE;
    case SB_SETMINHEIGHT:
        p->minh = (int)w;
        return 0;
    case SB_SIMPLE:
        if (p->simple != (w != 0)) {
            p->simple = w != 0;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

HWND CCAPI CreateStatusWindow(LONG style, LPCSTR text, HWND parent, WORD id)
{
    return CreateWindow("msctls_statusbar", text, style, 0, 0, 0, 0, parent, (HMENU)id, cc_inst, NULL);
}
