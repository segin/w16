/*
 * trackbar.c - w16's COMCTL32: the trackbar (msctls_trackbar32), as 3.1's
 * Win32s draws it (W32CC, horizontal, ticks below, 30 pixels high): the
 * background the parent's WM_CTLCOLORSTATIC brush (white on 3.1), a
 * channel 4 pixels high 8 in from each side (Windows 95's sunken edge in
 * 3.1's colours: shadow then black top-left, highlight then face
 * bottom-right) 10 pixels down, the thumb an 11 by 22 glyph 2 pixels down
 * (highlight left, face, shadow and black right, a point at the bottom),
 * ticks 3 pixels long below it (the first and last 4), the thumb 2 pixels
 * right of its position's tick. Notifications: the parent's WM_HSCROLL
 * (WM_VSCROLL for TBS_VERT) with TB_ codes.
 */
#include "cci.h"

typedef struct {
    int lo, hi, pos, page, line, freq;
    int sel0, sel1;
    int *tics, ntics;
    int drag, dragoff;
} TK;

#define MARGIN 8
#define THUMBW 11
#define THUMBTOP 2
#define CHTOP 10
#define TICTOP 25

/* the thumb, columns left to right, rows top to bottom: h highlight,
   . face, s shadow, K black, - the background (3.1's Win32s's, W32CC) */
static const char thumb_top[] = "hhhhhhhhhK-";
static const char thumb_body[] = "h........sK";
static const char *const thumb_point[5] = {
    "h.hhhhhsK--", ".h....sK---", "-.h..sK----", "--.hsK-----", "---.K------",
};
#define BODYROWS 16

static int travel(HWND h)
{
    RECT c;
    GetClientRect(h, &c);
    return c.right - 2 * MARGIN - THUMBW;
}

static int off(HWND h, TK *p, int v)
{
    long r = p->hi - p->lo;
    return r > 0 ? (int)(((long)(v - p->lo) * travel(h) * 2 + r) / (2 * r)) : 0;   /* (rounded) */
}

static int tick_x(HWND h, TK *p, int v)
{
    return MARGIN + THUMBW / 2 + off(h, p, v);
}

static void thumb_rect(HWND h, TK *p, RECT *r)
{
    long rg = p->hi - p->lo;
    /* (the thumb's offset truncated, the ticks' rounded: 3.1's Win32s) */
    r->left = MARGIN + 2 + (rg > 0 ? (int)((long)(p->pos - p->lo) * travel(h) / rg) : 0);
    r->right = r->left + THUMBW;
    r->top = THUMBTOP;
    r->bottom = THUMBTOP + 1 + BODYROWS + 5;
}

static void glyph_row(HDC dc, int x, int y, const char *g)
{
    int i;
    for (i = 0; g[i]; i++) {
        int c = g[i] == 'h' ? COLOR_BTNHIGHLIGHT : g[i] == '.' ? COLOR_BTNFACE :
                g[i] == 's' ? COLOR_BTNSHADOW : g[i] == 'K' ? COLOR_WINDOWFRAME : -1;
        if (c >= 0)
            SetPixel(dc, x + i, y, GetSysColor(c));
    }
}

static HBRUSH bg_brush(HWND h, HDC dc)
{
    HBRUSH b = (HBRUSH)SendMessageA(GetParent(h), WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)h);
    return b ? b : GetSysColorBrush(COLOR_WINDOW);
}

static void tk_paint(HWND h, TK *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c, ch, t;
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int i, y;
    GetClientRect(h, &c);
    FillRect(dc, &c, bg_brush(h, dc));
    /* the channel: Windows 95's sunken edge */
    ch.left = MARGIN;
    ch.right = c.right - MARGIN;
    ch.top = CHTOP;
    ch.bottom = CHTOP + 4;
    cc_frame(dc, &ch, COLOR_BTNSHADOW, COLOR_BTNHIGHLIGHT);
    InflateRect(&ch, -1, -1);
    cc_frame(dc, &ch, COLOR_WINDOWFRAME, COLOR_BTNFACE);
    /* the ticks */
    if ((st & TBS_AUTOTICKS) && !(st & TBS_NOTICKS) && p->hi > p->lo) {
        HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_WINDOWFRAME));
        HPEN o = (HPEN)SelectObject(dc, pen);
        int f = p->freq > 0 ? p->freq : 1;
        for (i = p->lo; i <= p->hi; i += f) {
            int x = tick_x(h, p, i), len = (i == p->lo || i == p->hi) ? 4 : 3;
            MoveToEx(dc, x, TICTOP, NULL);
            LineTo(dc, x, TICTOP + len);
        }
        if ((p->hi - p->lo) % f) {
            int x = tick_x(h, p, p->hi);
            MoveToEx(dc, x, TICTOP, NULL);
            LineTo(dc, x, TICTOP + 4);
        }
        SelectObject(dc, o);
        DeleteObject(pen);
    }
    /* the thumb */
    if (!(st & TBS_NOTHUMB)) {
        thumb_rect(h, p, &t);
        y = t.top;
        glyph_row(dc, t.left, y++, thumb_top);
        for (i = 0; i < BODYROWS; i++)     /* (the body a column further left) */
            glyph_row(dc, t.left - 1, y++, thumb_body);
        for (i = 0; i < 5; i++)
            glyph_row(dc, t.left, y++, thumb_point[i]);
    }
    EndPaint(h, &ps);
}

static int clamp(TK *p, int v)
{
    return v < p->lo ? p->lo : v > p->hi ? p->hi : v;
}

static void scroll(HWND h, TK *p, int code)
{
    SendMessageA(GetParent(h), (GetWindowLongA(h, GWL_STYLE) & TBS_VERT) ? WM_VSCROLL : WM_HSCROLL,
                 MAKEWPARAM(code, p->pos), (LPARAM)h);
}

static void move_to(HWND h, TK *p, int v, int code)
{
    v = clamp(p, v);
    if (v != p->pos) {
        p->pos = v;
        InvalidateRect(h, NULL, FALSE);
    }
    scroll(h, p, code);
}

static int pos_from_x(HWND h, TK *p, int x)
{
    int t = travel(h);
    if (t <= 0)
        return p->lo;
    return clamp(p, p->lo + (int)((long)(x - MARGIN - 2) * (p->hi - p->lo) + t / 2) / t);
}

LRESULT CALLBACK trackbar_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    TK *p = CC_DATA(h, TK);
    switch (m) {
    case WM_NCCREATE:
        p = (TK *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->hi = 100;
        p->page = 20;
        p->line = 1;
        p->freq = 1;
        CC_SETDATA(h, p);
        break;
    case WM_NCDESTROY:
        if (p) {
            cc_free(p->tics);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        tk_paint(h, p);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_LBUTTONDOWN: {
        RECT t;
        POINT pt;
        pt.x = (short)LOWORD(l);
        pt.y = (short)HIWORD(l);
        SetFocus(h);
        thumb_rect(h, p, &t);
        if (PtInRect(&t, pt)) {
            p->drag = 1;
            p->dragoff = pt.x - t.left;
            SetCapture(h);
        } else
            move_to(h, p, p->pos + (pt.x < t.left ? -p->page : p->page),
                    pt.x < t.left ? TB_PAGEUP : TB_PAGEDOWN);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (p->drag) {
            int v = pos_from_x(h, p, (short)LOWORD(l) - p->dragoff + 2 + MARGIN - MARGIN);
            if (v != p->pos) {
                p->pos = v;
                InvalidateRect(h, NULL, FALSE);
                scroll(h, p, TB_THUMBTRACK);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (p->drag) {
            p->drag = 0;
            ReleaseCapture();
            scroll(h, p, TB_THUMBPOSITION);
            scroll(h, p, TB_ENDTRACK);
        }
        return 0;
    case WM_KEYDOWN:
        switch (w) {
        case VK_LEFT: case VK_UP: move_to(h, p, p->pos - p->line, TB_LINEUP); break;
        case VK_RIGHT: case VK_DOWN: move_to(h, p, p->pos + p->line, TB_LINEDOWN); break;
        case VK_PRIOR: move_to(h, p, p->pos - p->page, TB_PAGEUP); break;
        case VK_NEXT: move_to(h, p, p->pos + p->page, TB_PAGEDOWN); break;
        case VK_HOME: move_to(h, p, p->lo, TB_TOP); break;
        case VK_END: move_to(h, p, p->hi, TB_BOTTOM); break;
        default: return 0;
        }
        scroll(h, p, TB_ENDTRACK);
        return 0;
    case TBM_GETPOS: return p->pos;
    case TBM_GETRANGEMIN: return p->lo;
    case TBM_GETRANGEMAX: return p->hi;
    case TBM_SETPOS:
        p->pos = clamp(p, (int)l);
        if (w)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    case TBM_SETRANGE:
        p->lo = (short)LOWORD(l);
        p->hi = (short)HIWORD(l);
        p->pos = clamp(p, p->pos);
        if (w)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    case TBM_SETRANGEMIN:
        p->lo = (int)l;
        p->pos = clamp(p, p->pos);
        if (w)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    case TBM_SETRANGEMAX:
        p->hi = (int)l;
        p->pos = clamp(p, p->pos);
        if (w)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    case TBM_SETTICFREQ:
        p->freq = (int)w;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case TBM_GETNUMTICS:
        return p->freq > 0 && p->hi >= p->lo ? (p->hi - p->lo) / p->freq + 1 : 2;
    case TBM_SETPAGESIZE: { int o = p->page; p->page = (int)l; return o; }
    case TBM_GETPAGESIZE: return p->page;
    case TBM_SETLINESIZE: { int o = p->line; p->line = (int)l; return o; }
    case TBM_GETLINESIZE: return p->line;
    case TBM_SETSEL:
        p->sel0 = (short)LOWORD(l);
        p->sel1 = (short)HIWORD(l);
        if (w)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    case TBM_SETSELSTART: p->sel0 = (int)l; return 0;
    case TBM_SETSELEND: p->sel1 = (int)l; return 0;
    case TBM_GETSELSTART: return p->sel0;
    case TBM_GETSELEND: return p->sel1;
    case TBM_CLEARSEL:
        p->sel0 = p->sel1 = 0;
        if (w)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    case TBM_GETTHUMBRECT:
        if (l)
            thumb_rect(h, p, (RECT *)l);
        return 0;
    case TBM_GETCHANNELRECT:
        if (l) {
            RECT *r = (RECT *)l;
            GetClientRect(h, r);
            r->left = MARGIN;
            r->right -= MARGIN;
            r->top = CHTOP;
            r->bottom = CHTOP + 4;
        }
        return 0;
    case TBM_GETTHUMBLENGTH:
        return 1 + BODYROWS + 5;
    case TBM_GETTICPOS:
        return (int)w >= 0 && (int)w < (p->hi - p->lo) ? tick_x(h, p, p->lo + (int)w + 1) : -1;
    case TBM_CLEARTICS:
        p->freq = 0;
        if (w)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
