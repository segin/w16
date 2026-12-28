/**
 * @file scroll.c
 * @brief Scroll bars: the SCROLLBAR class and windows' own scroll bars
 *        (WS_VSCROLL, WS_HSCROLL), SetScrollPos/Range, GetScrollPos/Range,
 *        ShowScrollBar, and the tracking loop.
 *
 * Measured on Windows 3.1 (probe US4): a scroll bar is the display's arrow
 * bitmaps (OBM_LFARROW, OBM_RGARROW, OBM_UPARROW, OBM_DNARROW, 17x17 with
 * their own black edges) at its ends, the shaft between in the Scrollbar
 * colour with black lines along it, and the thumb, an arrow-sized button
 * whose edges overlap the arrows' inner edges at the ends of its travel:
 * left = start + arrow - 1 + (len - thumb) * (pos - min) / (max - min),
 * len being the length less two arrows plus two.
 */
#include "user.h"

/** SBINFO's disabled: shown with nothing to scroll (no thumb, greyed arrows:
 *  sb_show_disabled); EnableScrollBar's left or up and right or down arrows. */
#define DIS_EMPTY   0x001
#define DIS_LTUP    0x100
#define DIS_RTDN    0x200
#define DIS_ARROWS  (DIS_LTUP | DIS_RTDN)

/** A bar's state. */
typedef struct SBINFO {
    int min, max, pos;
    WORD disabled;
} SBINFO;

/** A window's two bars (WND.scroll). */
typedef struct SBS {
    SBINFO v, h;
} SBS;

/** Where a bar and its parts are: along it (from its left or upper end) and
 *  across. */
typedef struct BAR {
    const RECT *rc;
    BOOL vert;
    int  len, thick;            /* the bar's length and thickness */
    int  arrow;                 /* an arrow's length; the thumb's too */
    int  across;                /* an arrow's thickness */
} BAR;

/** The bitmaps: up, down, right, left; the same pressed; the same greyed. */
#define BM_UP       0
#define BM_DOWN     1
#define BM_RIGHT    2
#define BM_LEFT     3
#define BM_PRESSED  4
#define BM_GREYED   8
#define BM_COUNT    12
static HBITMAP bmArrow[BM_COUNT];

/** set_window_pos: the frame has changed, a bar come or gone. */
#define SWP_FRAME   (SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED)

/** The timer that wakes the tracking loop, and how it repeats, in ms. */
#define TRACK_TIMER 0xFFF7
#define FIRST_DELAY 200
#define NEXT_DELAY  50

/** The scroll-bar control's own messages (3.1, US54). */
#define SBM_SETPOS_       (WM_USER + 0)
#define SBM_GETPOS_       (WM_USER + 1)
#define SBM_SETRANGE_     (WM_USER + 2)
#define SBM_GETRANGE_     (WM_USER + 3)
#define SBM_ENABLEARROWS_ (WM_USER + 4)

UINT menu_track_quiet(HMENU hm, int x, int y, HWND h);  /* menu.c */

/** The thumb being dragged: whose bar, and the outline's offset along the
 *  bar (as thumb_pos's), -1 when none is shown. */
static HWND sbt_hwnd;
static int sbt_bar, sbt_off = -1;
/** The arrow held down: SB_LINEUP or SB_LINEDOWN, -1 for none. (0 was none, and
 *  is SB_LINEUP: an up arrow stayed pressed after the button came up.) */
static HWND sba_hwnd;
static int sba_bar, sba_part = -1;

/* ---- drawing ---- */

/** @brief Loads the arrows' bitmaps, once. */
static void load_arrows(void)
{
    static const WORD ids[BM_COUNT] = {
        OBM_UPARROW, OBM_DNARROW, OBM_RGARROW, OBM_LFARROW,
        OBM_UPARROWD, OBM_DNARROWD, OBM_RGARROWD, OBM_LFARROWD,
        32737, 32736, 32735, 32734      /* OBM_UPARROWI ... */
    };
    int i;
    if (bmArrow[0])
        return;
    for (i = 0; i < BM_COUNT; i++)
        bmArrow[i] = LoadBitmap(0, MAKEINTRESOURCE(ids[i]));
}

/** @brief The display's length of a bar's arrow. */
static int arrow_size(BOOL vert)
{
    return vert ? sysmet[SM_CYVSCROLL] : sysmet[SM_CXHSCROLL];
}

/**
 * @brief Works a bar's geometry out.
 *
 * A bar too short for two whole arrows and a 2-pixel shaft has them (len - 2) /
 * 2 long (blt). A bar thicker than the arrows: they keep their size at the near
 * side; the shaft and the thumb take the whole thickness (US4: 18-pixel
 * scroll-bar controls).
 * @param rc the bar; kept by b
 */
static void measure(BAR *b, const RECT *rc, BOOL vert)
{
    int cx = rc->right - rc->left, cy = rc->bottom - rc->top;
    b->rc = rc;
    b->vert = vert;
    b->len = vert ? cy : cx;
    b->thick = vert ? cx : cy;
    b->arrow = arrow_size(vert);
    if (b->len < 2 * b->arrow + 2)
        b->arrow = b->len > 2 ? (b->len - 2) / 2 : 0;
    b->across = min(b->thick, vert ? sysmet[SM_CXVSCROLL] : sysmet[SM_CYHSCROLL]);
}

/** @brief Whether a bar shows a thumb. */
static BOOL has_thumb(const SBINFO *s, int len, int arrow)
{
    return s->max > s->min && len > 3 * arrow - 2;
}

/** @brief Fills a rectangle with one of USER's colours. */
static void fillc(HDC hdc, int x, int y, int cx, int cy, int c)
{
    HBRUSH old = SelectObject(hdc, sysbrush[c]);
    PatBlt(hdc, x, y, cx, cy, PATCOPY);
    SelectObject(hdc, old);
}

/** @brief Fills part of a bar. @param at, len where along it @param off, thick
 *         where across */
static void fill_part(HDC hdc, const BAR *b, int at, int len, int off, int thick, int c)
{
    if (b->vert)
        fillc(hdc, b->rc->left + off, b->rc->top + at, thick, len, c);
    else
        fillc(hdc, b->rc->left + at, b->rc->top + off, len, thick, c);
}

/**
 * @brief Draws an arrow's bitmap.
 *
 * In a bar too short (measure) it is squeezed (US34 on 3.1: 16 in 34 and 35, 15
 * in 32, 12 in 26). StretchBlt gives 3.1's pixels for 15 and 12; for 16 it
 * drops the frame's row, where 3.1 drops the second shadow's: the frame drawn
 * again. UNVERIFIED how 3.1 squeezes it.
 */
static void blt(HDC hdc, int x, int y, int cx, int cy, HBITMAP b)
{
    HBITMAP old = SelectObject(hdcMem, b);
    BITMAP bm;
    GetObject(b, sizeof bm, &bm);
    if ((cx < bm.bmWidth && cy == bm.bmHeight) || (cy < bm.bmHeight && cx == bm.bmWidth)) {
        StretchBlt(hdc, x, y, cx, cy, hdcMem, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
        if (cy < bm.bmHeight)
            fillc(hdc, x, y + cy - 1, cx, 1, COLOR_WINDOWFRAME);
        else
            fillc(hdc, x + cx - 1, y, 1, cy, COLOR_WINDOWFRAME);
    } else
        BitBlt(hdc, x, y, cx, cy, hdcMem, 0, 0, SRCCOPY);
    SelectObject(hdcMem, old);
}

/** @brief Draws one of a bar's arrows. @param part SB_LINEUP (up or left) or
 *         SB_LINEDOWN @param kind 0, BM_PRESSED or BM_GREYED */
static void draw_arrow(HDC hdc, const BAR *b, int part, int kind)
{
    BOOL first = part == SB_LINEUP;
    const RECT *r = b->rc;
    if (b->vert)
        blt(hdc, r->left, first ? r->top : r->bottom - b->arrow, b->across, b->arrow,
            bmArrow[kind + (first ? BM_UP : BM_DOWN)]);
    else
        blt(hdc, first ? r->left : r->right - b->arrow, r->top, b->arrow, b->across,
            bmArrow[kind + (first ? BM_LEFT : BM_RIGHT)]);
}

/** @brief Draws a thumb: an arrow's frame without the glyph. */
static void draw_thumb(HDC hdc, int x, int y, int cx, int cy)
{
    fillc(hdc, x, y, cx, 1, COLOR_WINDOWFRAME);
    fillc(hdc, x, y + cy - 1, cx, 1, COLOR_WINDOWFRAME);
    fillc(hdc, x, y, 1, cy, COLOR_WINDOWFRAME);
    fillc(hdc, x + cx - 1, y, 1, cy, COLOR_WINDOWFRAME);
    fillc(hdc, x + 1, y + 1, cx - 2, cy - 2, COLOR_BTNFACE);
    fillc(hdc, x + 1, y + 1, cx - 3, 1, COLOR_BTNHIGHLIGHT);
    fillc(hdc, x + 1, y + 1, 1, cy - 3, COLOR_BTNHIGHLIGHT);
    /* a two-pixel shadow whose inner line starts a pixel later (US4) */
    fillc(hdc, x + cx - 2, y + 1, 1, cy - 2, COLOR_BTNSHADOW);
    fillc(hdc, x + cx - 3, y + 2, 1, cy - 3, COLOR_BTNSHADOW);
    fillc(hdc, x + 1, y + cy - 2, cx - 2, 1, COLOR_BTNSHADOW);
    fillc(hdc, x + 2, y + cy - 3, cx - 3, 1, COLOR_BTNSHADOW);
}

/** @brief The thumb's offset along a bar, rounded to the nearest (US4: 45.5
 *         pixels went to 46). @param len the bar's length @param arrow its
 *         arrows' */
int thumb_pos(int len, int arrow, SBINFO *s)
{
    int travel = len - 3 * arrow + 2;
    long range = (long)s->max - s->min;
    /* (the differences in long: -20000..20000 overflowed an int; USER
       audit, H20) */
    if (range <= 0 || travel <= 0)
        return arrow - 1;
    return arrow - 1 + (int)((travel * ((long)s->pos - s->min) * 2 + range) / (2 * range));
}

/** @brief The position of a thumb at an offset in its travel, rounded to the
 *         nearest. */
static int pos_at(int off, int travel, int min, int max)
{
    return min + (int)((off * ((long)max - min) * 2 + travel) / (2L * travel));
}

/**
 * @brief Draws a bar.
 * @param rc   where
 * @param vert TRUE for a vertical one
 * @param s    its state; disabled, it has a white shaft (3.1, File Manager's
 *             tree; UNVERIFIED that it is the window colour)
 */
void draw_scrollbar(HDC hdc, RECT *rc, BOOL vert, SBINFO *s)
{
    BOOL off = (s->disabled & DIS_EMPTY) || (s->disabled & DIS_ARROWS) == DIS_ARROWS;
    int shaft, at;
    BAR b;
    load_arrows();
    if (!bmArrow[BM_GREYED])
        off = FALSE;
    measure(&b, rc, vert);
    shaft = b.len - 2 * b.arrow;
    /* black beside the arrows of a thick bar */
    if (b.thick > b.across) {
        fill_part(hdc, &b, 0, b.arrow, b.across, b.thick - b.across, COLOR_WINDOWFRAME);
        fill_part(hdc, &b, b.len - b.arrow, b.arrow, b.across, b.thick - b.across, COLOR_WINDOWFRAME);
    }
    draw_arrow(hdc, &b, SB_LINEUP,
               bmArrow[BM_GREYED] && (off || (s->disabled & DIS_LTUP)) ? BM_GREYED : 0);
    draw_arrow(hdc, &b, SB_LINEDOWN,
               bmArrow[BM_GREYED] && (off || (s->disabled & DIS_RTDN)) ? BM_GREYED : 0);
    fill_part(hdc, &b, b.arrow, shaft, 0, b.thick, off ? COLOR_WINDOW : COLOR_SCROLLBAR);
    fill_part(hdc, &b, b.arrow, shaft, 0, 1, COLOR_WINDOWFRAME);
    fill_part(hdc, &b, b.arrow, shaft, b.thick - 1, 1, COLOR_WINDOWFRAME);
    if (off || !has_thumb(s, b.len, b.arrow))
        return;
    at = thumb_pos(b.len, b.arrow, s);
    if (vert)
        draw_thumb(hdc, rc->left, rc->top + at, b.thick, b.arrow);
    else
        draw_thumb(hdc, rc->left + at, rc->top, b.arrow, b.thick);
}

/**
 * @brief Draws the outline of a thumb being dragged, or takes it away: it
 *        inverts.
 *
 * The pattern is aligned with the screen whatever the DC's origin (as
 * GrayString's, rect.c).
 * @param rc  the bar
 * @param off the outline's offset along it
 */
static void ghost(HDC hdc, const RECT *rc, BOOL vert, int off)
{
    int x = rc->left, y = rc->top, cx = rc->right - x, cy = rc->bottom - y;
    DWORD org = GetDCOrg(hdc), borg;
    HBRUSH old;
    if (vert) {
        y += off;
        cy = arrow_size(TRUE);
    } else {
        x += off;
        cx = arrow_size(FALSE);
    }
    UnrealizeObject(hbrGray);
    borg = SetBrushOrg(hdc, (LOWORD(org) + HIWORD(org)) & 1, 0);
    old = SelectObject(hdc, hbrGray);
    PatBlt(hdc, x, y, cx, 1, PATINVERT);
    PatBlt(hdc, x, y + cy - 1, cx, 1, PATINVERT);
    PatBlt(hdc, x, y + 1, 1, cy - 2, PATINVERT);
    PatBlt(hdc, x + cx - 1, y + 1, 1, cy - 2, PATINVERT);
    SelectObject(hdc, old);
    SetBrushOrg(hdc, LOWORD(borg), HIWORD(borg));       /* the DC's own back */
}

/** @brief Draws an arrow pressed or raised. */
static void show_arrow(HDC hdc, const RECT *rc, BOOL vert, int part, BOOL pressed)
{
    BAR b;
    load_arrows();
    measure(&b, rc, vert);
    draw_arrow(hdc, &b, part, pressed ? BM_PRESSED : 0);
}

/**
 * @brief Draws a bar as it is while it is tracked.
 *
 * The outline goes again on the one being dragged (SetScrollPos from
 * SB_THUMBTRACK paints the bar under the outline; the paint and the outline
 * clipped alike). An arrow held down stays pressed when the program redraws the
 * bar (3.1, US26: the down arrow pressed while SB_LINEDOWN moved the thumb).
 * @param hwnd, bar whose
 */
static void draw_tracked(HDC hdc, HWND hwnd, int bar, RECT *rc, BOOL vert, SBINFO *s)
{
    draw_scrollbar(hdc, rc, vert, s);
    if (sbt_off >= 0 && hwnd == sbt_hwnd && bar == sbt_bar)
        ghost(hdc, rc, vert, sbt_off);
    if (sba_part >= 0 && hwnd == sba_hwnd && bar == sba_bar)
        show_arrow(hdc, rc, vert, sba_part, TRUE);
}

/* ---- a window's bars ----
   WND+34 is the handle of their state, a block of the object heap
   (uheap.c; 3.1's is a 10h-byte DGROUP block made with a window that has
   scroll bars: US15); a pointer to it is not kept across a message */
/** @brief A window's bars' state. @param create TRUE to make it @return NULL
 *         without */
static SBS __far *sbs_of(PWND w, BOOL create)
{
    SBS __far *s;
    WORD h;
    if (!w->scroll && create) {
        h = uh_alloc(&uhObj, LMEM_FIXED | LMEM_ZEROINIT, sizeof(SBS));
        if (!h)
            return 0;
        s = (SBS __far *)UH_PTR(&uhObj, h);
        s->v.max = s->h.max = 100;
        w->scroll = h;
    }
    return w->scroll ? (SBS __far *)UH_PTR(&uhObj, w->scroll) : (SBS __far *)0;
}

/** @brief Frees a window's bars' state: DestroyWindow. */
void free_scroll(PWND w)
{
    uh_free(&uhObj, w->scroll);
    w->scroll = 0;
}

/**
 * @brief Where a window's bars are, in window coordinates.
 *
 * Right of and below the client area, their outer lines on the frame's (or menu
 * bar's) black lines, the two bars sharing a line (US4). No frame line to share
 * at the window's edge: the bar's own line on it (US35 on 3.1: a bordered
 * multi-line edit, whose client area is the window less its bars, has its bar's
 * top line on the window's top row).
 * @param v, h receive the vertical and the horizontal one's
 */
void window_scrollbar_rects(PWND w, RECT *v, RECT *h)
{
    int cx = w->rcWindow.right - w->rcWindow.left, cy = w->rcWindow.bottom - w->rcWindow.top;
    RECT c = w->rcClient;
    OffsetRect(&c, -w->rcWindow.left, -w->rcWindow.top);
    SetRect(v, c.right, max(c.top - sysmet[SM_CYBORDER], 0),
            c.right + sysmet[SM_CXVSCROLL], c.bottom + sysmet[SM_CYBORDER]);
    SetRect(h, max(c.left - sysmet[SM_CXBORDER], 0), c.bottom,
            c.right + sysmet[SM_CXBORDER], c.bottom + sysmet[SM_CYHSCROLL]);
    if (c.bottom <= cy)
        v->bottom = min(v->bottom, cy);
    if (c.right <= cx)
        h->right = min(h->right, cx);
}

/** @brief Draws a window's bars and the corner between them (nc_paint). @param
 *         hdc the window's DC */
void nc_draw_scrollbars(HDC hdc, PWND w)
{
    SBS __far *s = sbs_of(w, TRUE);
    BOOL vert = (w->style & WS_VSCROLL) != 0, horz = (w->style & WS_HSCROLL) != 0;
    RECT v, h;
    window_scrollbar_rects(w, &v, &h);
    if (vert && s)
        draw_tracked(hdc, HW(w), SB_VERT, &v, TRUE, &s->v);
    if (horz && s)
        draw_tracked(hdc, HW(w), SB_HORZ, &h, FALSE, &s->h);
    if (vert && horz)
        fillc(hdc, v.left + 1, h.top + 1, v.right - v.left - 2, h.bottom - h.top - 2, COLOR_BTNFACE);
}

/** @brief A bar's state. @param bar SB_VERT, SB_HORZ or SB_CTL @param pw
 *         receives the window @return NULL for a bad window, or without
 *         memory */
static SBINFO *info(HWND hwnd, int bar, PWND *pw)
{
    PWND w = valid_wnd(hwnd);
    SBS __far *s;
    *pw = w;
    if (!w)
        return 0;
    if (bar == SB_CTL)
        return (SBINFO *)WND_EXTRA(w);
    s = sbs_of(w, TRUE);
    if (!s)
        return 0;
    return bar == SB_VERT ? &s->v : &s->h;
}

/** @brief The style that shows a window's bar. */
static DWORD bar_style(int bar)
{
    return bar == SB_VERT ? WS_VSCROLL : bar == SB_HORZ ? WS_HSCROLL : WS_VSCROLL | WS_HSCROLL;
}

/** @brief Gives a window a bar, or takes it away. */
static void set_style(HWND hwnd, DWORD bars, BOOL on)
{
    PWND w = PW(hwnd);
    if (on)
        w->style |= bars;
    else
        w->style &= ~bars;
    set_window_pos(hwnd, 0, 0, 0, 0, 0, SWP_FRAME);
}

/** @brief Sets a bar's position, within its range. */
static void set_pos(SBINFO *s, int pos)
{
    pos = max(pos, s->min);
    s->pos = min(pos, s->max);
}

/** @brief Draws a bar again, now. */
static void redraw_bar(HWND hwnd, int bar)
{
    PWND w = valid_wnd(hwnd);
    if (!w || !is_visible(w))
        return;
    if (bar == SB_CTL) {
        InvalidateRect(hwnd, NULL, FALSE);
        UpdateWindow(hwnd);
    } else
        send_message(hwnd, WM_NCPAINT, 1, 0);
}

/** @brief USER.62. @return the old position, 0 for a bad window */
int WINAPI SetScrollPos(HWND hwnd, int bar, int pos, BOOL redraw)
{
    PWND w;
    SBINFO *s = info(hwnd, bar, &w);
    int old;
    if (!s)
        return 0;
    old = s->pos;
    set_pos(s, pos);
    if (redraw && s->pos != old)
        redraw_bar(hwnd, bar);
    return old;
}

/** @brief USER.63. @return 0 for a bad window */
int WINAPI GetScrollPos(HWND hwnd, int bar)
{
    PWND w;
    SBINFO *s = info(hwnd, bar, &w);
    return s ? s->pos : 0;
}

/** @brief USER.64. An empty range hides a window's bar (3.1 SDK). */
void WINAPI SetScrollRange(HWND hwnd, int bar, int min, int max, BOOL redraw)
{
    PWND w;
    SBINFO *s = info(hwnd, bar, &w);
    WORD was;
    if (!s)
        return;
    was = s->disabled & DIS_EMPTY;
    s->disabled &= ~DIS_EMPTY;
    s->min = min;
    s->max = max;
    set_pos(s, s->pos);
    if (bar != SB_CTL && ((w->style & bar_style(bar)) != 0) != (min != max))
        set_style(hwnd, bar_style(bar), min != max);
    else if (redraw || was)
        /* a bar that was shown disabled is drawn again either way (File
           Manager's file list, refilled, kept its greyed bar) */
        redraw_bar(hwnd, bar);
}

/** @brief Sets a bar's range alone, the bar neither shown nor hidden (a list
 *         box's hidden bar keeps 0-100: US32). */
void sb_range_quiet(HWND hwnd, int bar, int min, int max, int pos)
{
    PWND w;
    SBINFO *s = info(hwnd, bar, &w);
    if (!s)
        return;
    s->min = min;
    s->max = max;
    set_pos(s, pos);
}

/** @brief Shows a window's bar with nothing to scroll: no thumb, the arrows
 *         greyed (3.1: File Manager's tree, LBS_DISABLENOSCROLL, four items in
 *         room for more, shows its vertical bar so). */
void sb_show_disabled(HWND hwnd, int bar)
{
    PWND w;
    SBINFO *s = info(hwnd, bar, &w);
    BOOL was;
    if (!s || bar == SB_CTL)
        return;
    s->min = s->max = s->pos = 0;
    was = (s->disabled & DIS_EMPTY) != 0;
    s->disabled |= DIS_EMPTY;
    if (!(w->style & bar_style(bar)))
        set_style(hwnd, bar_style(bar), TRUE);
    else if (!was)
        redraw_bar(hwnd, bar);
}

/** @brief EnableScrollBar for one bar. @return TRUE if anything changed */
static BOOL enable_bar(HWND hwnd, int bar, UINT arrows)
{
    PWND w;
    SBINFO *s = info(hwnd, bar, &w);
    WORD was;
    if (!s)
        return FALSE;
    was = s->disabled;
    s->disabled = (was & ~DIS_ARROWS) | ((arrows & (ESB_DISABLE_LTUP | ESB_DISABLE_RTDN)) << 8);
    if (s->disabled == was)
        return FALSE;
    if (bar == SB_CTL || (w->style & bar_style(bar)))
        redraw_bar(hwnd, bar);
    return TRUE;
}

/**
 * @brief USER.482 (3.1 SDK).
 *
 * Both arrows disabled, the bar is drawn as one with nothing to scroll: greyed
 * arrows, a white shaft, no thumb (3.1: Acrobat Reader 2.0's status bar disables
 * its horizontal bar so; UNVERIFIED: one arrow alone, drawn greyed here), and a
 * press on it, or on a disabled arrow, does nothing. The range and position are
 * kept.
 * @param which  SB_HORZ, SB_VERT, SB_BOTH, or SB_CTL for a control
 * @param arrows ESB_DISABLE_LTUP 1, ESB_DISABLE_RTDN 2, both 3, or 0
 * @return TRUE if anything changed
 */
BOOL WINAPI EnableScrollBar(HWND hwnd, int which, UINT arrows)
{
    BOOL h, v;
    if (which != SB_BOTH)
        return which < SB_BOTH && enable_bar(hwnd, which, arrows);
    h = enable_bar(hwnd, SB_HORZ, arrows);
    v = enable_bar(hwnd, SB_VERT, arrows);
    return h || v;
}

/** @brief USER.65. Either pointer bad: neither set (3.1, US27) */
void WINAPI GetScrollRange(HWND hwnd, int bar, int __far *min, int __far *max)
{
    PWND w = valid_wnd(hwnd);
    SBINFO *s;
    if (GP_BADP(min) || GP_BADP(max))   /* either bad: neither set (3.1, US27) */
        return;
    /* a window that has never had that bar: 0, 0 (3.1: Terminal's main
       window and its dialogs; w16 made the bar's state, 0-100, to read
       it) */
    if (w && bar != SB_CTL && !sbs_of(w, FALSE) && !(w->style & bar_style(bar))) {
        *min = *max = 0;
        return;
    }
    s = info(hwnd, bar, &w);
    *min = s ? s->min : 0;
    *max = s ? s->max : 0;
}

/** @brief USER.267. @param bar SB_HORZ, SB_VERT, SB_BOTH or SB_CTL */
void WINAPI ShowScrollBar(HWND hwnd, int bar, BOOL show)
{
    if (!valid_wnd(hwnd))
        return;
    if (bar == SB_CTL)
        ShowWindow(hwnd, show ? SW_SHOW : SW_HIDE);
    else
        set_style(hwnd, bar_style(bar), show);
}

/* ---- tracking: the mouse on a bar of window or control hwnd ----

   Dragging the thumb, as on Windows 3.1 (probe US19 with real mouse input,
   tests/boottest.sh sbdrag; screenshots taken mid-drag):
   - the thumb's place is shown by its outline (a rectangle of the thumb's
     size, one pixel wide, corners included) inverted through the 50% gray
     pattern aligned to the screen (pixels where x + y is odd on VGA, so a
     black line goes white at every other pixel and the Scrollbar gray goes
     dark gray), drawn over whatever is there: over the real thumb when the
     press is made, then following the pointer pixel for pixel, its offset
     from the pointer kept, stopped at the ends of the thumb's travel. The
     real thumb stays where it is unless the program moves it (SetScrollPos
     on SB_THUMBTRACK, as Notepad's edit control does): the outline is then
     drawn on the moved thumb. Released, the outline goes and the thumb is
     wherever the program put it;
   - the press itself sends SB_THUMBTRACK with the bar's position; each
     move that changes the position sends SB_THUMBTRACK with it (none when
     it does not change); the position is the thumb's offset in its travel
     scaled to the range, rounded to the nearest (a bar of travel 150 for
     0-100: 1 pixel gave 1, 3 gave 2, 4 gave 3);
   - with the pointer out of the bar's rectangle widened by 4 pixels left
     and right and 1 up and down (measured on a window's vertical bar and a
     horizontal control, 17 pixels thick: the pointer moved a pixel at a
     time), the outline goes back to the thumb's starting place and
     SB_THUMBTRACK sends the position of that place (which can differ by
     one from the bar's: a control 120 high at 50 sent 51); back in, it
     follows again;
   - the release sends SB_THUMBPOSITION with the last position sent (the
     starting place's if released outside), then SB_ENDSCROLL;
   - meanwhile the task's windows repaint (an area only invalidated on
     SB_THUMBTRACK was drawn mid-drag). */
/** @brief The part of a bar at an offset along it: its SB_ code, SB_THUMBTRACK
 *         for the thumb. */
static int hit_part(int at, int len, int arrow, SBINFO *s)
{
    int t = thumb_pos(len, arrow, s);
    if (at < arrow)
        return SB_LINEUP;
    if (at >= len - arrow)
        return SB_LINEDOWN;
    if (has_thumb(s, len, arrow) && at >= t && at < t + arrow)
        return SB_THUMBTRACK;
    return at < t ? SB_PAGEUP : SB_PAGEDOWN;
}

/** A bar being tracked. */
typedef struct {
    HWND  hwnd, notify;         /* whose bar; who is told */
    int   bar;
    const RECT *rc;             /* the bar, on the screen */
    BOOL  vert;
    int   len, arrow;
    int   part;                 /* what is held down (hit_part) */
    BOOL  in;                   /* the pointer is where the part repeats */
    DWORD next;                 /* when it repeats next */
    UINT  timer;                /* the timer that wakes the loop, or 0 */
    RECT  room;                 /* an arrow: itself; the thumb: where the
                                   pointer keeps it */
    POINT press;                /* where the button went down */
    int   off;                  /* the thumb's offset then */
    int   pos, last;            /* the position then, and the last one sent */
    int   min, max;
} TRACKBAR;

/** @brief Whether an arrow is held down. */
static BOOL on_arrow(const TRACKBAR *t)
{
    return t->part == SB_LINEUP || t->part == SB_LINEDOWN;
}

/** @brief Whether the thumb is held. */
static BOOL on_thumb(const TRACKBAR *t)
{
    return t->part == SB_THUMBTRACK;
}

/** @brief Sends the bar's message. */
static void tell(const TRACKBAR *t, int code, int pos)
{
    send_message(t->notify, t->vert ? WM_VSCROLL : WM_HSCROLL, code,
                 MAKELONG(pos, t->bar == SB_CTL ? (WORD)t->hwnd : 0));
}

/** @brief The window's DC for drawing on the bar now. @param r receives the bar
 *         in it @return 0 without */
static HDC bar_dc(const TRACKBAR *t, RECT *r)
{
    PWND w = valid_wnd(t->hwnd);
    HDC hdc = w ? GetWindowDC(t->hwnd) : 0;
    if (!hdc)
        return 0;
    *r = *t->rc;
    OffsetRect(r, -w->rcWindow.left, -w->rcWindow.top);
    return hdc;
}

/** @brief Draws the arrow held down pressed, or raised. */
static void press_arrow(const TRACKBAR *t, BOOL pressed)
{
    PWND w = valid_wnd(t->hwnd);
    RECT r;
    HDC hdc = w && is_visible(w) ? bar_dc(t, &r) : 0;
    if (!hdc)
        return;
    show_arrow(hdc, &r, t->vert, t->part, pressed);
    ReleaseDC(t->hwnd, hdc);
}

/** @brief Moves the thumb's outline. @param off its new offset, -1 to take it
 *         away */
static void ghost_move(const TRACKBAR *t, int off)
{
    HDC hdc;
    RECT r;
    if (off == sbt_off || (hdc = bar_dc(t, &r)) == 0)
        return;
    if (sbt_off >= 0)
        ghost(hdc, &r, t->vert, sbt_off);
    sbt_off = off;
    if (off >= 0)
        ghost(hdc, &r, t->vert, off);
    ReleaseDC(t->hwnd, hdc);
}

/** @brief Whether the pointer is still on the same side of the thumb: the
 *         shaft is held (a page down at 63 put the thumb under the pointer: no
 *         more pages). */
static BOOL on_part(const TRACKBAR *t, POINT pt)
{
    PWND w;
    SBINFO *s = info(t->hwnd, t->bar, &w);
    int at = t->vert ? pt.y - t->rc->top : pt.x - t->rc->left;
    return s && PtInRect(t->rc, pt) && hit_part(at, t->len, t->arrow, s) == t->part;
}

/**
 * @brief An arrow or the shaft goes down.
 *
 * 3.1, US26: the code is sent at the press, again 200 ms later (at the next 55
 * ms tick: 220), then at every tick, while the pointer is on the arrow - drawn
 * pressed meanwhile, raised when the pointer leaves it, the repeats stopping
 * until it is back - or, for the shaft, on the same side of the thumb. A timer
 * of USER's wakes the loop.
 */
static void start_repeat(TRACKBAR *t)
{
    int size = t->arrow;
    t->room = *t->rc;
    if (t->vert && t->part == SB_LINEUP)
        t->room.bottom = t->room.top + size;
    else if (t->vert)
        t->room.top = t->room.bottom - size;
    else if (t->part == SB_LINEUP)
        t->room.right = t->room.left + size;
    else
        t->room.left = t->room.right - size;
    if (on_arrow(t)) {
        sba_hwnd = t->hwnd;
        sba_bar = t->bar;
        sba_part = t->part;
        press_arrow(t, TRUE);
    }
    t->timer = SetTimer(t->hwnd, TRACK_TIMER, NEXT_DELAY, NULL);
    tell(t, t->part, 0);
}

/** @brief The thumb goes down. The pointer's room is the bar widened 4 pixels
 *         left and right, 1 up and down (3.1, VGA; UNVERIFIED on other
 *         displays). */
static void start_drag(TRACKBAR *t)
{
    t->room = *t->rc;
    InflateRect(&t->room, 4, 1);
    sbt_hwnd = t->hwnd;
    sbt_bar = t->bar;
    sbt_off = -1;
    ghost_move(t, t->off);
    tell(t, SB_THUMBTRACK, t->pos);
}

/**
 * @brief The pointer moved with the thumb.
 *
 * Out of the room too the position is the starting place's, which need not be
 * the one the press sent (3.1: a control of travel 71 at 50 sent 51).
 */
static void drag_thumb(TRACKBAR *t, POINT pt)
{
    int travel = t->len - 3 * t->arrow + 2, first = t->arrow - 1, off = t->off, pos = t->pos;
    if (travel > 0) {
        if (PtInRect(&t->room, pt)) {
            off += t->vert ? pt.y - t->press.y : pt.x - t->press.x;
            off = max(off, first);
            off = min(off, first + travel);
        }
        pos = pos_at(off - first, travel, t->min, t->max);
    }
    ghost_move(t, off);
    if (pos != t->last) {
        t->last = pos;
        tell(t, SB_THUMBTRACK, pos);
    }
}

/** @brief The pointer moved. */
static void track_move(TRACKBAR *t, POINT pt)
{
    BOOL in;
    if (on_thumb(t)) {
        drag_thumb(t, pt);
        return;
    }
    in = on_arrow(t) ? PtInRect(&t->room, pt) : on_part(t, pt);
    if (on_arrow(t) && in != t->in) {
        sba_part = in ? t->part : -1;
        press_arrow(t, in);
    }
    t->in = in;
}

/**
 * @brief No mouse message waits: repeats the code, lets the task's windows
 *        repaint, or waits.
 *
 * The task's windows repaint meanwhile (3.1: US19's window, which only
 * invalidates on SB_THUMBTRACK, showed each tracked position mid-drag; Notepad's
 * text followed the thumb). Anything else (another window's timer) is
 * dispatched, keys dropped; it stayed queued, WaitMessage came straight back and
 * the loop took the processor. The capture taken away (a dialog the scroll
 * opened): the tracking ends (USER audit, H20).
 * @return FALSE to end the tracking
 */
static BOOL track_idle(TRACKBAR *t)
{
    POINT p;
    MSG m;
    if (!on_thumb(t)) {
        if (t->in && !on_arrow(t)) {
            GetCursorPos(&p);
            t->in = on_part(t, p);
        }
        if (t->in && (long)(GetTickCount() - t->next) >= 0) {
            tell(t, t->part, 0);
            t->next = GetTickCount() + NEXT_DELAY;
            return TRUE;
        }
        /* USER's own timer: only a wake-up; the program's go on */
        if (t->timer && PeekMessage(&m, t->hwnd, WM_TIMER, WM_TIMER, PM_REMOVE)) {
            if (m.wParam != TRACK_TIMER)
                DispatchMessage(&m);
            return TRUE;
        }
    }
    if (PeekMessage(&m, 0, WM_PAINT, WM_PAINT, PM_REMOVE)) {
        DispatchMessage(&m);
        return TRUE;
    }
    if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) {
            PostQuitMessage(m.wParam);
            return FALSE;
        }
        if (m.message < WM_KEYFIRST || m.message > WM_KEYLAST)
            DispatchMessage(&m);
        return TRUE;
    }
    if (GetCapture() != t->hwnd)
        return FALSE;
    WaitMessage();
    return TRUE;
}

/** @brief Follows the mouse until the button comes up, or the bar goes. */
static void track_loop(TRACKBAR *t)
{
    PWND w;
    MSG m;
    while (info(t->hwnd, t->bar, &w)) {
        if (!PeekMessage(&m, 0, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {
            if (!track_idle(t))
                return;
            continue;
        }
        /* WH_MSGFILTER (3.1 SDK: MSGF_SCROLLBAR; UNVERIFIED on 3.1) */
        if (CallMsgFilter(&m, MSGF_SCROLLBAR))
            continue;
        if (m.message == WM_MOUSEMOVE)
            track_move(t, m.pt);
        if (m.message == WM_LBUTTONUP) {
            if (on_thumb(t)) {
                ghost_move(t, -1);
                sbt_hwnd = 0;
                tell(t, SB_THUMBPOSITION, t->last);
            }
            return;
        }
    }
}

/** @brief Takes away what the tracking has left on the bar. */
static void track_end(TRACKBAR *t)
{
    BOOL pressed = on_arrow(t) && sba_part >= 0;
    if (t->timer)
        KillTimer(t->hwnd, TRACK_TIMER);
    if (on_arrow(t)) {
        sba_part = -1;
        sba_hwnd = 0;
    }
    if (pressed)
        press_arrow(t, FALSE);
    if (on_thumb(t)) {
        if (sbt_off >= 0)               /* (the window went during the drag) */
            ghost_move(t, -1);
        sbt_hwnd = 0;
        sbt_off = -1;
    }
}

/**
 * @brief Tracks the mouse on a bar, from a press on it.
 * @param hwnd   the window or control
 * @param notify who is told: the window for its own bars, the parent for a
 *               control
 * @param bar    SB_VERT, SB_HORZ or SB_CTL
 * @param rc     the bar, on the screen
 * @param pt     the press, on the screen
 */
void track_scrollbar(HWND hwnd, HWND notify, int bar, RECT *rc, POINT pt)
{
    PWND w;
    SBINFO *s = info(hwnd, bar, &w);
    TRACKBAR t;
    /* (a bar without its record: nothing; its fields were read before any
       test: USER audit, H20) */
    if (!s)
        return;
    t.hwnd = hwnd;
    t.notify = notify;
    t.bar = bar;
    t.rc = rc;
    t.vert = bar == SB_VERT || (bar == SB_CTL && (w->style & SBS_VERT));
    t.len = t.vert ? rc->bottom - rc->top : rc->right - rc->left;
    t.arrow = arrow_size(t.vert);
    t.part = hit_part(t.vert ? pt.y - rc->top : pt.x - rc->left, t.len, t.arrow, s);
    /* (disabled: EnableScrollBar) */
    if ((s->disabled & DIS_ARROWS) == DIS_ARROWS ||
        (t.part == SB_LINEUP && (s->disabled & DIS_LTUP)) ||
        (t.part == SB_LINEDOWN && (s->disabled & DIS_RTDN)))
        return;
    t.in = TRUE;
    t.next = GetTickCount() + FIRST_DELAY;
    t.timer = 0;
    t.press = pt;
    t.off = thumb_pos(t.len, t.arrow, s);
    t.pos = t.last = s->pos;
    t.min = s->min;
    t.max = s->max;
    SetCapture(hwnd);
    if (on_thumb(&t))
        start_drag(&t);
    else
        start_repeat(&t);
    track_loop(&t);
    track_end(&t);
    if (GetCapture() == hwnd)           /* (not another window's since: USER audit, H20) */
        ReleaseCapture();
    tell(&t, SB_ENDSCROLL, 0);
}

/* ---- the scroll-bar menu: a w16 extension ----
   Windows 2000 and later give every scroll bar a shortcut menu on a right
   click (Raymond Chen, The Old New Thing, 2026-09-22: "Windows 2000 added
   a right-click menu to the scroll bar"; Scroll Here, Top, Bottom, Page
   Up, Page Down, Scroll Up, Scroll Down; the separators as in the menu
   Nick Gammon's forum transcribes, gammon.com.au/forum thread 8417; the
   horizontal wording, Left Edge, Right Edge, Page Left, Page Right,
   Scroll Left, Scroll Right, as a Trapeze Group application's help page
   lists both bars' right-click menus); the order, wording and separators confirmed by a
   screenshot of the vertical menu from PsyMP3 (the user's own
   ISC-licensed program; supplied 2026-11-13). None of
   those sources shows a mnemonic, so the items have none. Windows 3.1 has no such menu: [w16] ScrollBarMenu=0 in
   SYSTEM.INI (read at start-up; default 1) turns it off, and then nothing
   here runs and USER behaves as 3.1's (ARCHITECTURE.md 10.3).

   Shown on the right button's release (later Windows shows it from
   WM_CONTEXTMENU, which DefWindowProc makes from WM_RBUTTONUP and
   WM_NCRBUTTONUP: Win32 SDK, WM_CONTEXTMENU), at the pointer, by USER's
   own menu loop (menu_track_quiet: the window gets none of the menu's
   messages, only the WM_VSCROLL/WM_HSCROLL it already understands). Not
   for a disabled window or a bar with nothing to scroll (shown disabled,
   or an empty range): what later Windows does there is not documented,
   so the conservative choice. The commands send what a mouse or the
   scroll-bar control's keys send for the same thing, then SB_ENDSCROLL;
   Scroll Here sends SB_THUMBTRACK and SB_THUMBPOSITION with the position
   whose thumb is centred on the click, as a drag of the thumb there
   would (the exact sequence later Windows sends is not documented:
   UNVERIFIED; both, so that programs that act on either one move) */
WORD sb_menu_on = 1;            /* [w16] ScrollBarMenu */

/** @brief Reads [w16] ScrollBarMenu: user_init. */
void sbmenu_init(void)
{
    sb_menu_on = GetPrivateProfileInt("w16", "ScrollBarMenu", 1, "SYSTEM.INI") != 0;
}

/** The items' ids: this and the SB_ code. */
#define SBM_HERE  0x100
#define SBM_ITEMS 7

/** A command being carried out: whose bar, and who is told. */
typedef struct {
    HWND hwnd, notify;
    int  bar;
    UINT msg;
} SBCMD;

/** @brief Sends a command's message; with [w16] userlog=1 USER.LOG gets the
 *         code, the position sent and the bar's position after it. Nothing once
 *         a window has gone. */
static void sbm_send(const SBCMD *c, int code, int pos)
{
    if (!IsWindow(c->notify))
        return;
    send_message(c->notify, c->msg, code, MAKELONG(pos, c->bar == SB_CTL ? (WORD)c->hwnd : 0));
    ulogx("sbmenu: code ", code);
    ulogx("  pos sent ", pos);
    ulogx("  bar's pos after ", IsWindow(c->hwnd) ? GetScrollPos(c->hwnd, c->bar) : 0xFFFF);
}

/** @brief Moves the thumb to a position as a drag of it would. */
static void sbm_drag(const SBCMD *c, int pos)
{
    sbm_send(c, SB_THUMBTRACK, pos);
    sbm_send(c, SB_THUMBPOSITION, pos);
}

/**
 * @brief Top and Bottom.
 *
 * On 3.1 SB_TOP and SB_BOTTOM come only from a scroll-bar control's Home and
 * End keys, never from a window's own bars, so 3.x programs may ignore them
 * (Write: Top and Bottom did nothing, its bar did not move). They are sent
 * first, as later Windows does; if the bar has not moved and is not at that end
 * yet, the thumb is "dragged" there as Scroll Here does, which every program
 * handles.
 * @param code SB_TOP or SB_BOTTOM
 */
static void sbm_end(const SBCMD *c, int code)
{
    int before = GetScrollPos(c->hwnd, c->bar), after, lo, hi, end;
    sbm_send(c, code, 0);
    if (!IsWindow(c->notify) || !IsWindow(c->hwnd))
        return;
    after = GetScrollPos(c->hwnd, c->bar);
    GetScrollRange(c->hwnd, c->bar, &lo, &hi);
    end = code == SB_TOP ? lo : hi;
    if (after != before || after == end || hi <= lo)
        return;
    ulog("sbmenu: not moved; the thumb dragged there\r\n");
    sbm_drag(c, end);
}

/** @brief Shows the menu. @return the SB_ code chosen, SB_THUMBPOSITION for
 *         Scroll Here; -1 for none */
static int sbm_choose(HWND hwnd, BOOL vert, POINT pt)
{
    static const char *const vtext[SBM_ITEMS] = {
        "Scroll Here", "Top", "Bottom", "Page Up", "Page Down", "Scroll Up", "Scroll Down"
    };
    static const char *const htext[SBM_ITEMS] = {
        "Scroll Here", "Left Edge", "Right Edge", "Page Left", "Page Right", "Scroll Left",
        "Scroll Right"
    };
    static const BYTE codes[SBM_ITEMS] = {
        SB_THUMBPOSITION, SB_TOP, SB_BOTTOM, SB_PAGEUP, SB_PAGEDOWN, SB_LINEUP, SB_LINEDOWN
    };
    HMENU hm = CreatePopupMenu();
    UINT cmd;
    int i;
    if (!hm)
        return -1;
    for (i = 0; i < SBM_ITEMS; i++) {
        if (i & 1)                      /* the pairs apart */
            AppendMenu(hm, MF_SEPARATOR, 0, NULL);
        AppendMenu(hm, MF_STRING, SBM_HERE + codes[i], vert ? vtext[i] : htext[i]);
    }
    cmd = menu_track_quiet(hm, pt.x, pt.y, hwnd);
    DestroyMenu(hm);
    return cmd ? (int)cmd - SBM_HERE : -1;
}

/**
 * @brief Shows a bar's menu, and does what is chosen.
 * @param hwnd   the window or control
 * @param notify who is told: the window for its own bars, the parent for a
 *               control
 * @param bar    SB_VERT, SB_HORZ or SB_CTL
 * @param rc     the bar, on the screen
 * @param pt     the click, on the screen
 */
void scrollbar_menu(HWND hwnd, HWND notify, int bar, RECT *rc, POINT pt)
{
    int min, max, at, travel, here, code;
    PWND w;
    SBINFO *s;
    BOOL vert;
    SBCMD c;
    BAR b;
    if (!sb_menu_on || !IsWindowEnabled(hwnd))
        return;
    s = info(hwnd, bar, &w);
    if (!s || s->disabled || s->max <= s->min || (bar == SB_CTL && (w->style & SBS_SIZEBOX)))
        return;
    min = s->min;
    max = s->max;
    vert = bar == SB_VERT || (bar == SB_CTL && (w->style & SBS_VERT));
    /* the position whose thumb is centred on the click */
    measure(&b, rc, vert);
    at = (vert ? pt.y - rc->top : pt.x - rc->left) - (b.arrow - 1) - b.arrow / 2;
    travel = b.len - 3 * b.arrow + 2;
    here = travel <= 0 || at <= 0 ? min : at >= travel ? max : pos_at(at, travel, min, max);
    code = sbm_choose(hwnd, vert, pt);
    if (code < 0 || !IsWindow(notify) || !IsWindow(hwnd))
        return;
    c.hwnd = hwnd;
    c.notify = notify;
    c.bar = bar;
    c.msg = vert ? WM_VSCROLL : WM_HSCROLL;
    if (code == SB_THUMBPOSITION)
        sbm_drag(&c, here);
    else if (code == SB_TOP || code == SB_BOTTOM)
        sbm_end(&c, code);
    else
        sbm_send(&c, code, 0);
    sbm_send(&c, SB_ENDSCROLL, 0);
}

/* ---- the SCROLLBAR class: its SBINFO in the window extra bytes
   (Windows 3.1's class has 10: US2) ---- */
/** @brief A control's thumb, in its client area. @return FALSE without one */
static BOOL sb_thumb_rect(HWND h, PWND w, SBINFO *s, RECT *t)
{
    BOOL vert = (w->style & SBS_VERT) != 0;
    int at;
    RECT r;
    BAR b;
    GetClientRect(h, &r);
    measure(&b, &r, vert);
    if (!has_thumb(s, b.len, b.arrow) || (w->style & SBS_SIZEBOX))
        return FALSE;
    at = thumb_pos(b.len, b.arrow, s);
    if (vert)
        SetRect(t, 0, at, r.right, at + b.arrow);
    else
        SetRect(t, at, 0, at + b.arrow, r.bottom);
    return TRUE;
}

/**
 * @brief Places a control's caret.
 *
 * One with the focus shows it as a gray caret over its thumb, two pixels in from
 * the thumb's edges (observed on 3.1: the Keyboard and Mouse dialogs' bars blink
 * so); it follows the thumb.
 * @param create TRUE to make and show it
 */
static void sb_caret(HWND h, PWND w, SBINFO *s, BOOL create)
{
    RECT t;
    if (!sb_thumb_rect(h, w, s, &t))
        return;
    if (create)
        CreateCaret(h, (HBITMAP)1, t.right - t.left - 4, t.bottom - t.top - 4);
    SetCaretPos(t.left + 2, t.top + 2);
    if (create)
        ShowCaret(h);
}

/** @brief WM_PAINT of a control. */
static void sb_paint(HWND h, PWND w, SBINFO *s)
{
    BOOL focus = GetFocus() == h;
    PAINTSTRUCT ps;
    RECT r;
    if (focus)
        HideCaret(h);
    BeginPaint(h, &ps);
    GetClientRect(h, &r);
    if (w->style & SBS_SIZEBOX)
        FillRect(ps.hdc, &r, sysbrush[COLOR_BTNFACE]);
    else
        draw_tracked(ps.hdc, h, SB_CTL, &r, (w->style & SBS_VERT) != 0, s);
    EndPaint(h, &ps);
    if (focus) {
        sb_caret(h, w, s, FALSE);
        ShowCaret(h);
    }
}

/** @brief WM_LBUTTONDOWN of a control. @param lp the message's */
static void sb_press(HWND h, PWND w, LPARAM lp)
{
    RECT r;
    POINT pt;
    GetWindowRect(h, &r);
    pt.x = (int)LOWORD(lp) + r.left;
    pt.y = (int)HIWORD(lp) + r.top;
    /* a tab stop takes the focus (UNVERIFIED on 3.1: the bars probed
       had it already) */
    if ((w->style & WS_TABSTOP) && GetFocus() != h)
        SetFocus(h);
    track_scrollbar(h, GetParent(h), SB_CTL, &r, pt);
}

/** @brief WM_RBUTTONUP of a control: its menu. @param lp the message's */
static void sb_menu(HWND h, LPARAM lp)
{
    RECT r;
    POINT pt;
    GetClientRect(h, &r);               /* where the bar is drawn */
    ClientToScreen(h, (POINT *)&r.left);
    ClientToScreen(h, (POINT *)&r.right);
    pt.x = (int)LOWORD(lp);
    pt.y = (int)HIWORD(lp);
    ClientToScreen(h, &pt);
    scrollbar_menu(h, GetParent(h), SB_CTL, &r, pt);
}

/** @brief The SB_ code of a key, -1 for none. */
static int key_code(WPARAM vk)
{
    switch (vk) {
    case VK_UP:
    case VK_LEFT:  return SB_LINEUP;
    case VK_DOWN:
    case VK_RIGHT: return SB_LINEDOWN;
    case VK_PRIOR: return SB_PAGEUP;
    case VK_NEXT:  return SB_PAGEDOWN;
    case VK_HOME:  return SB_TOP;
    case VK_END:   return SB_BOTTOM;
    }
    return -1;
}

/** @brief The SCROLLBAR class's window procedure. */
LRESULT WINAPI __loadds ScrollBarWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    SBINFO *s;
    int code;
    if (!w)
        return 0;
    s = (SBINFO *)WND_EXTRA(w);
    switch (msg) {
    case WM_CREATE:
        s->min = s->max = s->pos = 0;
        return 0;
    case WM_PAINT:
        sb_paint(h, w, s);
        return 0;
    case WM_SETFOCUS:
        sb_caret(h, w, s, TRUE);
        return 0;
    case WM_KILLFOCUS:
        DestroyCaret();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        sb_press(h, w, lp);
        return 0;
    case WM_RBUTTONUP:
        if (!sb_menu_on)                /* (w16's extension, above) */
            break;
        sb_menu(h, lp);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case SBM_SETPOS_:                   /* lParam's low word: redraw */
        return SetScrollPos(h, SB_CTL, (int)wp, LOWORD(lp));
    case SBM_GETPOS_:
        return GetScrollPos(h, SB_CTL);
    case SBM_SETRANGE_:                 /* wParam: redraw */
        SetScrollRange(h, SB_CTL, (int)LOWORD(lp), (int)HIWORD(lp), wp);
        return 0;
    case SBM_GETRANGE_:
        return MAKELONG(s->min, s->max);
    case SBM_ENABLEARROWS_:
        EnableScrollBar(h, SB_CTL, wp);
        return 1;
    case WM_KEYDOWN:
    case WM_KEYUP:
        /* the key let go: SB_ENDSCROLL, as after the mouse (3.1 SDK;
           observed: Control Panel's Keyboard applet sets the delay again
           on it, tests/scripts/cpl/kbspeedw.txt) */
        code = key_code(wp);
        if (code >= 0)
            send_message(GetParent(h), (w->style & SBS_VERT) ? WM_VSCROLL : WM_HSCROLL,
                         msg == WM_KEYUP ? SB_ENDSCROLL : code, MAKELONG(0, h));
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}
