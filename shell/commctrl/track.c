/**
 * @file track.c
 * @brief COMMCTRL.DLL: the track bar (class msctls_trackbar): a thumb on a
 * channel, ticks under it, a selection in it.
 *
 * The messages are the documented ones as far as WfW 3.11's has them, its
 * notifications a scroll bar's, WM_HSCROLL with the codes below. Drawing
 * measured with the probe CCQ.EXE (tests/apps/ccq.c, obs CC5, CC6): the
 * channel 13 pixels high from 3 down, the thumb 9 wide and 20 high ending in
 * a point, a line with a tick at each end 25 down, the others' ticks 4 high;
 * the ends of the range 4 pixels in from the channel's.
 */
#include "cc.h"

#define TBM_GETPOS          (WM_USER)
#define TBM_GETRANGEMIN     (WM_USER + 1)
#define TBM_GETRANGEMAX     (WM_USER + 2)
#define TBM_GETTIC          (WM_USER + 3)
#define TBM_SETTIC          (WM_USER + 4)
#define TBM_SETPOS          (WM_USER + 5)
#define TBM_SETRANGE        (WM_USER + 6)
#define TBM_SETRANGEMIN     (WM_USER + 7)
#define TBM_SETRANGEMAX     (WM_USER + 8)
#define TBM_CLEARTICS       (WM_USER + 9)
#define TBM_SETSEL          (WM_USER + 10)
#define TBM_SETSELSTART     (WM_USER + 11)
#define TBM_SETSELEND       (WM_USER + 12)
#define TBM_GETNUMTICS      (WM_USER + 16)
#define TBM_GETSELSTART     (WM_USER + 17)
#define TBM_GETSELEND       (WM_USER + 18)
#define TBM_CLEARSEL        (WM_USER + 19)

/* the codes: a scroll bar's */
#define TB_LINEUP           0
#define TB_LINEDOWN         1
#define TB_PAGEUP           2
#define TB_PAGEDOWN         3
#define TB_THUMBPOSITION    4
#define TB_THUMBTRACK       5
#define TB_TOP              6
#define TB_BOTTOM           7
#define TB_ENDTRACK         8

#define TR_TOP              3           /* the channel */
#define TR_CY               13
#define TR_LEFT             4           /* its ends in the client */
#define TR_THUMB            4           /* half the thumb's width */
#define TR_TICKS            21          /* the ticks */
#define TR_BASE             25          /* the line under them */
#define TR_TIMER            1

/** @brief A track bar's data. */
typedef struct {
    HWND hwnd;
    int lo, hi, pos, selstart, selend;
    HGLOBAL ticks;                      /* ints, in the order set */
    int nticks;
    int held;                           /* a TB_ code the mouse repeats, TB_THUMBTRACK the thumb, -1 none */
    int grab;                           /* the pointer from the thumb's middle */
    int px;                             /* the pointer */
} TR, FAR *LPTRK;

static LPTRK data(HWND w)
{
    HGLOBAL h = (HGLOBAL)GetWindowWord(w, 0);
    return h ? (LPTRK)GlobalLock(h) : NULL;
}

/** @brief The channel's ends, in pixels: of the range. */
static void ends(LPTRK t, int FAR *x0, int FAR *x1)
{
    RECT r;
    GetClientRect(t->hwnd, &r);
    *x0 = TR_LEFT;
    *x1 = max(r.right - TR_LEFT - 1, *x0 + 1);
}

/** @brief a * b / c, rounded, for c up to 65535 (MulDiv takes ints). */
static int scale(long a, int b, long c)
{
    while (a > 0x7FFFL || c > 0x7FFFL) {
        a >>= 1;
        c >>= 1;
    }
    return c ? MulDiv((int)a, b, (int)c) : 0;
}

static int x_of(LPTRK t, int pos)
{
    int x0, x1;
    ends(t, &x0, &x1);
    if (t->hi == t->lo)
        return x0;
    return x0 + scale((long)pos - t->lo, x1 - x0, (long)t->hi - t->lo);
}

static int pos_of(LPTRK t, int x)
{
    int x0, x1;
    long n = (long)t->hi - t->lo;
    int up = 0;
    ends(t, &x0, &x1);
    x = min(max(x, x0), x1);
    while (n > 0x7FFFL) {
        n >>= 1;
        up++;
    }
    return t->lo + (int)((WORD)MulDiv(x - x0, (int)n, x1 - x0) << up);
}

static void set_pos(LPTRK t, long pos, BOOL draw)
{
    pos = pos < t->lo ? t->lo : pos > t->hi ? t->hi : pos;
    if (pos == t->pos)
        return;
    t->pos = (int)pos;
    if (draw)
        InvalidateRect(t->hwnd, NULL, FALSE);
}

/** @brief The parent told: the code, for the thumb's its position. */
static void tell(LPTRK t, int code)
{
    SendMessage(GetParent(t->hwnd), WM_HSCROLL, code,
                MAKELPARAM(code == TB_THUMBTRACK || code == TB_THUMBPOSITION ? t->pos : 0, t->hwnd));
}

/** @brief A step by the keyboard or the mouse. */
static void step(LPTRK t, int code)
{
    int page = max((t->hi - t->lo) / 5, 1);
    long p = t->pos;
    switch (code) {
    case TB_LINEUP:   p--; break;
    case TB_LINEDOWN: p++; break;
    case TB_PAGEUP:   p -= page; break;
    case TB_PAGEDOWN: p += page; break;
    case TB_TOP:      p = t->lo; break;
    case TB_BOTTOM:   p = t->hi; break;
    }
    set_pos(t, p, TRUE);
    UpdateWindow(t->hwnd);
    tell(t, code);
}

/** @brief The thumb round x: light at the left, dark at the right, down to
 *  its point; grooves every other line. */
static void draw_thumb(HDC dc, int x)
{
    int y, half;
    x -= TR_THUMB;                      /* its left edge */
    cc_fill(dc, x + 1, 0, x + 8, 1, COLOR_WINDOWFRAME);
    for (y = 1; y <= 15; y++) {
        cc_fill(dc, x, y, x + 1, y + 1, COLOR_WINDOWFRAME);
        cc_fill(dc, x + 1, y, x + 3, y + 1, COLOR_BTNHIGHLIGHT);
        cc_fill(dc, x + 3, y, x + 6, y + 1, y == 1 ? COLOR_BTNHIGHLIGHT : (y & 1) ? COLOR_BTNSHADOW : COLOR_BTNFACE);
        cc_fill(dc, x + 6, y, x + 8, y + 1, y == 1 ? COLOR_BTNHIGHLIGHT : COLOR_BTNSHADOW);
        cc_fill(dc, x + 8, y, x + 9, y + 1, COLOR_WINDOWFRAME);
    }
    cc_fill(dc, x + 6, 2, x + 7, 3, COLOR_BTNFACE);
    cc_fill(dc, x + 1, 15, x + 2, 16, COLOR_BTNSHADOW);
    for (y = 16; y <= 19; y++) {
        half = 19 - y;
        cc_fill(dc, x + 4 - half, y, x + 5 + half, y + 1, COLOR_WINDOWFRAME);
        if (half > 0) {
            cc_fill(dc, x + 5 - half, y, x + 6 - half, y + 1, COLOR_BTNSHADOW);
            if (half > 1)
                cc_fill(dc, x + 6 - half, y, x + 4 + half, y + 1, COLOR_BTNHIGHLIGHT);
            if (half > 2)
                cc_fill(dc, x + 5, y, x + 7, y + 1, COLOR_BTNSHADOW);
            else if (half == 2)
                cc_fill(dc, x + 5, y, x + 6, y + 1, COLOR_BTNSHADOW);
        }
    }
}

/** @brief Everything, in a bitmap first (no flicker while the thumb moves). */
static void paint(LPTRK t)
{
    PAINTSTRUCT ps;
    RECT c, r;
    HDC sc = BeginPaint(t->hwnd, &ps), dc = CreateCompatibleDC(sc);
    HBITMAP bm, obm, pat;
    HBRUSH br;
    static WORD gray[8] = { 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA };
    int x0, x1, i;
    GetClientRect(t->hwnd, &c);
    bm = CreateCompatibleBitmap(sc, max(c.right, 1), max(c.bottom, 1));
    obm = SelectObject(dc, bm);
    br = (HBRUSH)SendMessage(GetParent(t->hwnd), WM_CTLCOLOR, dc, MAKELPARAM(t->hwnd, CTLCOLOR_STATIC));
    if (br)
        FillRect(dc, &c, br);
    else
        cc_fill(dc, 0, 0, c.right, c.bottom, COLOR_WINDOW);
    ends(t, &x0, &x1);
    /* the channel, dark above, a pattern of light and face in it */
    cc_fill(dc, x0, TR_TOP, x1 + 1, TR_TOP + TR_CY, COLOR_WINDOWFRAME);
    pat = CreateBitmap(8, 8, 1, 1, gray);
    br = CreatePatternBrush(pat);
    SetTextColor(dc, GetSysColor(COLOR_BTNFACE));
    SetBkColor(dc, GetSysColor(COLOR_BTNHIGHLIGHT));
    SetRect(&r, x0 + 1, TR_TOP + 2, x1, TR_TOP + TR_CY - 1);
    FillRect(dc, &r, br);
    DeleteObject(br);
    DeleteObject(pat);
    cc_fill(dc, x0 + 1, TR_TOP + 1, x1, TR_TOP + 2, COLOR_BTNSHADOW);
    if (t->selstart < t->selend) {
        int a = x_of(t, t->selstart), b = x_of(t, t->selend);
        cc_fill(dc, a, TR_TOP + 1, b + 1, TR_TOP + TR_CY - 1, COLOR_WINDOWFRAME);
        cc_fill(dc, a + 1, TR_TOP + 1, b, TR_TOP + TR_CY - 1, COLOR_BTNHIGHLIGHT);
        /* its ends below: triangles leaning on it */
        for (i = 0; i < 4; i++) {
            cc_fill(dc, a - i, TR_TICKS + i, a + 1, TR_TICKS + i + 1, COLOR_WINDOWFRAME);
            cc_fill(dc, b, TR_TICKS + i, b + i + 1, TR_TICKS + i + 1, COLOR_WINDOWFRAME);
        }
    }
    cc_fill(dc, x0, TR_BASE, x1 + 1, TR_BASE + 1, COLOR_WINDOWFRAME);
    cc_fill(dc, x0, TR_TICKS, x0 + 1, TR_BASE, COLOR_WINDOWFRAME);
    cc_fill(dc, x1, TR_TICKS, x1 + 1, TR_BASE, COLOR_WINDOWFRAME);
    if (t->ticks) {
        int FAR *p = (int FAR *)GlobalLock(t->ticks);
        for (i = 0; i < t->nticks; i++) {
            int x = x_of(t, p[i]);
            cc_fill(dc, x, TR_TICKS, x + 1, TR_BASE, COLOR_WINDOWFRAME);
        }
        GlobalUnlock(t->ticks);
    }
    draw_thumb(dc, x_of(t, t->pos));
    BitBlt(sc, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, obm);
    DeleteObject(bm);
    DeleteDC(dc);
    EndPaint(t->hwnd, &ps);
}

static BOOL add_tick(LPTRK t, int at)
{
    HGLOBAL h;
    if (at < t->lo || at > t->hi)
        return FALSE;
    h = t->ticks ? GlobalReAlloc(t->ticks, (DWORD)(t->nticks + 1) << 1, GMEM_MOVEABLE) :
                   GlobalAlloc(GMEM_MOVEABLE, sizeof(int));
    if (!h)
        return FALSE;
    t->ticks = h;
    ((int FAR *)GlobalLock(h))[t->nticks++] = at;
    GlobalUnlock(h);
    return TRUE;
}

static void release(LPTRK t)
{
    int was = t->held;
    if (was < 0)
        return;
    t->held = -1;
    KillTimer(t->hwnd, TR_TIMER);
    if (GetCapture() == t->hwnd)
        ReleaseCapture();
    if (was == TB_THUMBTRACK)
        tell(t, TB_THUMBPOSITION);
    tell(t, TB_ENDTRACK);
}

/** @brief The channel held: a page more, until the thumb is there. */
static void page(LPTRK t)
{
    int x = x_of(t, t->pos);
    if (t->held == TB_PAGEUP ? t->px < x : t->px > x)
        step(t, t->held);
}

/** @brief The class's window procedure (WfW's ordinal 21). */
LRESULT CCAPI TrackBarWndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    LPTRK t = data(w);
    BOOL draw = wp != 0;
    int i;
    if (m == WM_CREATE) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(TR));
        if (!h)
            return -1;
        t = (LPTRK)GlobalLock(h);
        SetWindowWord(w, 0, (WORD)h);
        t->hwnd = w;
        t->held = -1;
        return 0;
    }
    if (!t)
        return DefWindowProc(w, m, wp, lp);
    switch (m) {
    case WM_DESTROY:
        if (t->ticks)
            GlobalFree(t->ticks);
        SetWindowWord(w, 0, 0);
        i = LOWORD(GlobalHandle(SELECTOROF(t)));
        GlobalUnlock((HGLOBAL)i);
        GlobalFree((HGLOBAL)i);
        return 0;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
        paint(t);
        return 0;
    case WM_SIZE:
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_LBUTTONDOWN: {
        int x = x_of(t, t->pos);
        if (!IsWindowEnabled(w))
            return 0;
        SetFocus(w);
        SetCapture(w);
        t->px = (int)LOWORD(lp);
        t->grab = t->px - x;
        if (t->grab >= -TR_THUMB && t->grab <= TR_THUMB) {
            t->held = TB_THUMBTRACK;
            tell(t, TB_THUMBTRACK);
        } else {
            t->held = t->grab < 0 ? TB_PAGEUP : TB_PAGEDOWN;
            SetTimer(w, TR_TIMER, 500, NULL);
            page(t);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        t->px = (int)LOWORD(lp);
        if (t->held == TB_THUMBTRACK) {
            i = pos_of(t, t->px - t->grab);
            if (i != t->pos) {
                set_pos(t, i, TRUE);
                UpdateWindow(w);
                tell(t, TB_THUMBTRACK);
            }
        }
        return 0;
    case WM_TIMER:
        if (t->held == TB_PAGEUP || t->held == TB_PAGEDOWN) {
            SetTimer(w, TR_TIMER, 50, NULL);
            page(t);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_CANCELMODE:
        release(t);
        return 0;
    case WM_KEYDOWN:
        switch (wp) {
        case VK_LEFT: case VK_UP:     i = TB_LINEUP; break;
        case VK_RIGHT: case VK_DOWN:  i = TB_LINEDOWN; break;
        case VK_PRIOR:                i = TB_PAGEUP; break;
        case VK_NEXT:                 i = TB_PAGEDOWN; break;
        case VK_HOME:                 i = TB_TOP; break;
        case VK_END:                  i = TB_BOTTOM; break;
        default: return 0;
        }
        step(t, i);
        return 0;
    case WM_KEYUP:
        if (wp >= VK_PRIOR && wp <= VK_DOWN)
            tell(t, TB_ENDTRACK);
        return 0;
    case TBM_GETPOS:
        return t->pos;
    case TBM_GETRANGEMIN:
        return t->lo;
    case TBM_GETRANGEMAX:
        return t->hi;
    case TBM_GETTIC:
        if ((int)wp >= t->nticks)
            return -1;
        i = ((int FAR *)GlobalLock(t->ticks))[wp];
        GlobalUnlock(t->ticks);
        return i;
    case TBM_SETTIC:
        if (!add_tick(t, (int)LOWORD(lp)))
            return FALSE;
        InvalidateRect(w, NULL, FALSE);
        return TRUE;
    case TBM_CLEARTICS:
        if (t->ticks)
            GlobalFree(t->ticks);
        t->ticks = NULL;
        t->nticks = 0;
        break;
    case TBM_SETPOS:
        set_pos(t, (int)LOWORD(lp), draw);
        return 0;
    case TBM_SETRANGE:
        t->lo = (int)LOWORD(lp);
        t->hi = (int)HIWORD(lp);
        set_pos(t, t->pos, FALSE);
        break;
    case TBM_SETRANGEMIN:
        t->lo = (int)LOWORD(lp);
        set_pos(t, t->pos, FALSE);
        break;
    case TBM_SETRANGEMAX:
        t->hi = (int)LOWORD(lp);
        set_pos(t, t->pos, FALSE);
        break;
    case TBM_SETSEL:
        t->selstart = (int)LOWORD(lp);
        t->selend = (int)HIWORD(lp);
        break;
    case TBM_SETSELSTART:
        t->selstart = (int)LOWORD(lp);
        break;
    case TBM_SETSELEND:
        t->selend = (int)LOWORD(lp);
        break;
    case TBM_CLEARSEL:
        t->selstart = t->selend = 0;
        break;
    case TBM_GETNUMTICS:
        return t->nticks;
    case TBM_GETSELSTART:
        return t->selstart;
    case TBM_GETSELEND:
        return t->selend;
    default:
        return DefWindowProc(w, m, wp, lp);
    }
    if (draw)
        InvalidateRect(w, NULL, FALSE);
    return 0;
}
