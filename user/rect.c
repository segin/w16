/**
 * @file rect.c
 * @brief Rectangle functions and simple drawing: FillRect, FrameRect, InvertRect,
 *        DrawFocusRect, DrawText, TabbedTextOut, GrayString.
 */
#include "user.h"

/* A caller's RECT is read and written through gp_copy (gp.asm), whose
   faults KERNEL recovers through USER's "__GP" table: what Windows 3.1
   does with a bad one (probe US27, Windows 3.1's results in
   tests/apps/us27ref.h) is in each function's comment. A freed or
   not-present selector (US27's F and P) faults on its first use; a RECT
   whose end is past the segment's limit (E) is read or written up to the
   limit. */
#define RSIZE sizeof(RECT)

/** Raster operations: a pattern over text, gray; a brush through a mask. */
#define ROP_DPO         0x00FA0089L
#define ROP_PSDPXAX     0x00B8074AL
/** A tab without DT_TABSTOP or tab stops, in average characters. */
#define TAB_CHARS       8

/** @brief Reads a caller's RECT. @return FALSE if it is bad */
static BOOL read_rect(RECT *a, const RECT __far *r)
{
    return gp_copy(a, r, RSIZE) == RSIZE;
}

/** @brief Whether a rectangle of USER's own has no pixels. */
static BOOL no_pixels(const RECT *r)
{
    return r->left >= r->right || r->top >= r->bottom;
}

/**
 * @brief USER.72. A bad RECT: nothing written; the part below the limit is.
 */
void WINAPI SetRect(RECT __far *r, int l, int t, int ri, int b)
{
    RECT n;
    n.left = l;
    n.top = t;
    n.right = ri;
    n.bottom = b;
    gp_copy(r, &n, RSIZE);
}

/** @brief USER.73. */
void WINAPI SetRectEmpty(RECT __far *r)
{
    gp_fill(r, 0, RSIZE);
}

/**
 * @brief USER.74. Either one bad: as much copied as could be (3.1: a source past the
 *        limit gives the destination its left and top).
 */
void WINAPI CopyRect(RECT __far *d, const RECT __far *s)
{
    gp_copy(d, s, RSIZE);
}

/**
 * @brief USER.75. (3.1 returns no constant for a bad RECT: whatever AX held.)
 */
BOOL WINAPI IsRectEmpty(const RECT __far *r)
{
    RECT a;
    if (!read_rect(&a, r))
        return TRUE;
    return no_pixels(&a);
}

/** @brief USER.76. */
BOOL WINAPI PtInRect(const RECT __far *r, POINT p)
{
    RECT a;
    if (!read_rect(&a, r))
        return FALSE;
    return p.x >= a.left && p.x < a.right && p.y >= a.top && p.y < a.bottom;
}

/**
 * @brief USER.77. The fields that could be read are changed (3.1: left and top of a
 *        RECT at a segment's edge).
 */
void WINAPI OffsetRect(RECT __far *r, int dx, int dy)
{
    RECT a;
    WORD n = gp_copy(&a, r, RSIZE) & ~1;
    a.left += dx;
    a.right += dx;
    a.top += dy;
    a.bottom += dy;
    gp_copy(r, &a, n);
}

/** @brief USER.78. (As OffsetRect.) */
void WINAPI InflateRect(RECT __far *r, int dx, int dy)
{
    RECT a;
    WORD n = gp_copy(&a, r, RSIZE) & ~1;
    a.left -= dx;
    a.right += dx;
    a.top -= dy;
    a.bottom += dy;
    gp_copy(r, &a, n);
}

/** @brief USER.79. A bad source: d made empty, FALSE (3.1). */
BOOL WINAPI IntersectRect(RECT __far *d, const RECT __far *a, const RECT __far *b)
{
    RECT r, x, y;
    if (!read_rect(&x, a) || !read_rect(&y, b)) {
        gp_fill(d, 0, RSIZE);
        return FALSE;
    }
    r.left = max(x.left, y.left);
    r.top = max(x.top, y.top);
    r.right = min(x.right, y.right);
    r.bottom = min(x.bottom, y.bottom);
    if (no_pixels(&r)) {
        gp_fill(d, 0, RSIZE);
        return FALSE;
    }
    return gp_copy(d, &r, RSIZE) == RSIZE;
}

/** @brief USER.80. A bad source: d left as it was, TRUE (3.1). */
BOOL WINAPI UnionRect(RECT __far *d, const RECT __far *a, const RECT __far *b)
{
    RECT x, y, r;
    BOOL ex, ey;
    if (!read_rect(&x, a) || !read_rect(&y, b))
        return TRUE;
    ex = no_pixels(&x);
    ey = no_pixels(&y);
    if (ex && ey) {
        gp_fill(d, 0, RSIZE);
        return FALSE;
    }
    if (ex)
        r = y;
    else if (ey)
        r = x;
    else {
        r.left = min(x.left, y.left);
        r.top = min(x.top, y.top);
        r.right = max(x.right, y.right);
        r.bottom = max(x.bottom, y.bottom);
    }
    gp_copy(d, &r, RSIZE);
    return TRUE;
}

/** @brief USER.373. A bad source: d left as it was, TRUE (3.1). */
BOOL WINAPI SubtractRect(RECT __far *d, const RECT __far *a, const RECT __far *b)
{
    RECT i, x, y, r;
    if (!read_rect(&x, a) || !read_rect(&y, b))
        return TRUE;
    r = x;
    if (IntersectRect(&i, &x, &y)) {
        if (i.top == x.top && i.bottom == x.bottom) {
            if (i.left == x.left)
                r.left = i.right;
            else if (i.right == x.right)
                r.right = i.left;
        } else if (i.left == x.left && i.right == x.right) {
            if (i.top == x.top)
                r.top = i.bottom;
            else if (i.bottom == x.bottom)
                r.bottom = i.top;
        }
    }
    gp_copy(d, &r, RSIZE);
    return !no_pixels(&r);
}

/** @brief USER.244. Either one bad: FALSE (3.1). */
BOOL WINAPI EqualRect(const RECT __far *a, const RECT __far *b)
{
    RECT x, y;
    if (!read_rect(&x, a) || !read_rect(&y, b))
        return FALSE;
    return x.left == y.left && x.top == y.top && x.right == y.right && x.bottom == y.bottom;
}

/**
 * @brief A class's background brush: 1..COLOR+1 mean system colour brushes (3.1 SDK,
 *        hbrBackground).
 */
HBRUSH sys_brush(HBRUSH b)
{
    if ((WORD)b && (WORD)b <= COLOR_BTNHIGHLIGHT + 1)
        return sysbrush[(WORD)b - 1];
    return b;
}

/**
 * @brief USER.81.
 *
 * The brush is a brush: a system colour's number + 1, which a class's
 * hbrBackground may be, is no brush here, and nothing is drawn (US33 on 3.1: an
 * owner that fills its selected items with (HBRUSH)(COLOR_HIGHLIGHT + 1) leaves
 * them as they were, white on the list's background; w16 filled them with the
 * highlight).
 * @return 0 for a bad RECT or brush, nothing drawn (3.1)
 */
int WINAPI FillRect(HDC hdc, const RECT __far *rp, HBRUSH b)
{
    HBRUSH old;
    RECT r;
    if (!read_rect(&r, rp) || (old = SelectObject(hdc, b)) == 0)
        return 0;
    PatBlt(hdc, r.left, r.top, r.right - r.left, r.bottom - r.top, PATCOPY);
    SelectObject(hdc, old);
    return 1;
}

/** @brief USER.83. @return as FillRect's */
int WINAPI FrameRect(HDC hdc, const RECT __far *rp, HBRUSH b)
{
    HBRUSH old;
    RECT r;
    int w, h;
    if (!read_rect(&r, rp) || (old = SelectObject(hdc, b)) == 0)
        return 0;
    w = r.right - r.left;
    h = r.bottom - r.top;
    if (w > 0 && h > 0) {
        PatBlt(hdc, r.left, r.top, w, 1, PATCOPY);
        PatBlt(hdc, r.left, r.bottom - 1, w, 1, PATCOPY);
        PatBlt(hdc, r.left, r.top, 1, h, PATCOPY);
        PatBlt(hdc, r.right - 1, r.top, 1, h, PATCOPY);
    }
    SelectObject(hdc, old);
    return 1;
}

/** @brief USER.82. A bad RECT: nothing */
void WINAPI InvertRect(HDC hdc, const RECT __far *rp)
{
    RECT r;
    if (read_rect(&r, rp))
        PatBlt(hdc, r.left, r.top, r.right - r.left, r.bottom - r.top, DSTINVERT);
}

/** @brief DrawFocusRect's brush: the gray pattern the other way round from the one
 *         GrayString uses (US4). Made once. */
static HBRUSH focus_brush(void)
{
    static WORD bits[8] = { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 };
    static HBRUSH dots;
    HBITMAP b;
    if (!dots) {
        b = CreateBitmap(8, 8, 1, 1, bits);
        dots = CreatePatternBrush(b);
        DeleteObject(b);
        G_MAKEOBJECTPRIVATE(dots, TRUE);
    }
    return dots;
}

/**
 * @brief USER.466.
 *
 * Aligned to the DC, whatever DC it was last used in (the brush kept the origin of
 * its first realization: US32's focus rectangles came a pixel off 3.1's in one run
 * and not in another): on 3.1 the dots in the background colour lie where x + y is
 * odd in the DC's own coordinates, wherever the DC is on the screen (US33 dfr: the
 * same rectangle in child windows an odd and an even number of pixels across; w16
 * had them where x + y is even). An empty rectangle: nothing (US33 on 3.1: the
 * focus rectangle of an empty list box of variable heights, 0 high).
 */
void WINAPI DrawFocusRect(HDC hdc, const RECT __far *rp)
{
    HBRUSH dots, old;
    DWORD org, oldorg;
    RECT r;
    int w, h;
    if (!read_rect(&r, rp))
        return;
    w = r.right - r.left;
    h = r.bottom - r.top;
    if (w <= 0 || h <= 0)
        return;
    dots = focus_brush();
    org = GetDCOrg(hdc);
    UnrealizeObject(dots);
    oldorg = SetBrushOrg(hdc, ((LOWORD(org) + HIWORD(org)) & 1) ^ 1, 0);
    old = SelectObject(hdc, dots);
    /* the corners left out (US4) */
    PatBlt(hdc, r.left + 1, r.top, w - 2, 1, PATINVERT);
    PatBlt(hdc, r.left + 1, r.bottom - 1, w - 2, 1, PATINVERT);
    PatBlt(hdc, r.left, r.top + 1, 1, h - 2, PATINVERT);
    PatBlt(hdc, r.right - 1, r.top + 1, 1, h - 2, PATINVERT);
    SelectObject(hdc, old);
    SetBrushOrg(hdc, LOWORD(oldorg), HIWORD(oldorg));   /* the caller's, back */
}

/* ---- DrawText ----
   Laid out as Windows 3.1 does (probe US3, tests/apps/us3.c):
   - centring rounds down (an odd remainder goes right of the text, also
     when the text is wider than the rectangle);
   - DT_WORDBREAK breaks only at blanks: a word wider than the rectangle
     stays whole on its line (clipped) and widens DT_CALCRECT's result; a
     line ending at a break is measured with the blank it broke at, which
     moves centred and right-aligned lines by that blank;
   - with DT_SINGLELINE, DT_VCENTER/DT_BOTTOM move the text down by the
     difference of heights (halved toward zero for DT_VCENTER) and the
     value returned, and DT_CALCRECT's height, include that offset. */

/** A DrawText call. */
typedef struct {
    HDC  hdc;
    UINT fmt;                   /* DT_ */
    BOOL prefix, tabs;          /* & and tabs mean something */
    int  tabw;                  /* a tab's width */
    int  overhang, ascent;      /* the font's */
    int  lh;                    /* a line's height */
    RECT r;                     /* the rectangle given */
    int  width;                 /* its width */
} DRAWTEXT;

/** @brief The font selected in a DC. */
static HFONT font_of(HDC hdc)
{
    HFONT f = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    SelectObject(hdc, f);
    return f;
}

/** @brief A text's width. */
static int extent(HDC hdc, LPCSTR s, int n)
{
    return LOWORD(GetTextExtent(hdc, s, n));
}

/** @brief Underlines a character. @param x, w where @param y the line's */
static void underline(const DRAWTEXT *t, int x, int w, int y)
{
    HPEN pen = CreatePen(PS_SOLID, 1, GetTextColor(t->hdc));
    HPEN old = SelectObject(t->hdc, pen);
    y += t->ascent + 1;
    MoveTo(t->hdc, x, y);
    LineTo(t->hdc, x + w, y);
    SelectObject(t->hdc, old);
    DeleteObject(pen);
}

/**
 * @brief Measures a line, or draws it.
 *
 * A line with a prefix (&) or a tab is measured and drawn in pieces. GetTextExtent
 * counts a synthesized bold font's overhang once per call, so each piece advances
 * by its extent less the overhang and the line's width counts it once: on 3.1 "Run
 * &Minimized" in a bold MS Sans Serif (Program Manager's Run box; COMMDLG's "File
 * &Name:") is as wide as without the prefix, w16 put the overhang between the
 * pieces (boot test runbrowse).
 *
 * The character after a prefix is underlined once the line is drawn (in OPAQUE
 * mode its cell's background would cover a line drawn first: USER audit, H13).
 * @param draw TRUE to draw it at x, y
 * @return its width
 */
static int text_line(const DRAWTEXT *t, BOOL draw, int x, int y, LPCSTR s, int n)
{
    WORD i, start = 0, wn = (WORD)n;    /* WORDs: an int i <= n never ends for n 32767 (US36) */
    BOOL mark = FALSE, tab, amp;
    int w = 0, ulx, ulw;
    HDC hdc = t->hdc;
    for (i = 0; i <= wn; i++) {
        tab = i < wn && t->tabs && s[i] == '\t';
        amp = i < wn && t->prefix && s[i] == '&';
        if (i < wn && !tab && !amp)
            continue;
        if (i > start) {
            if (draw)
                TextOut(hdc, x + w, y, s + start, i - start);
            w += extent(hdc, s + start, i - start) - t->overhang;
        }
        if (tab)
            w = (w / t->tabw + 1) * t->tabw;
        else if (amp && i + 1 < wn) {
            if (s[i + 1] == '&') {
                if (draw)
                    TextOut(hdc, x + w, y, "&", 1);
                w += extent(hdc, "&", 1) - t->overhang;
                i++;
            } else if (draw && !mark) {
                mark = TRUE;
                ulx = x + w;
                ulw = extent(hdc, s + i + 1, 1);
            }
        }
        start = i + 1;
    }
    if (mark)
        underline(t, ulx, ulw, y);
    return w > 0 ? w + t->overhang : w;
}

/** @brief A line's width. */
static int line_width(const DRAWTEXT *t, LPCSTR s, int n)
{
    return text_line(t, FALSE, 0, 0, s, n);
}

/** @brief Half of a number, rounded down. */
static int floor_half(int v)
{
    return v >= 0 ? v / 2 : -((-v + 1) / 2);
}

/** @brief Where a line starts. @param w its width */
static int line_x(const DRAWTEXT *t, int w)
{
    if (t->fmt & DT_CENTER)
        return t->r.left + floor_half(t->width - w);
    return (t->fmt & DT_RIGHT) ? t->r.right - w : t->r.left;
}

/** @brief Clips the drawing to the rectangle, unless DT_NOCLIP. */
static void clip_to(const DRAWTEXT *t)
{
    if (t->fmt & DT_NOCLIP)
        return;
    SaveDC(t->hdc);
    IntersectClipRect(t->hdc, t->r.left, t->r.top, t->r.right, t->r.bottom);
}

/** @brief Undoes clip_to. */
static void clip_end(const DRAWTEXT *t)
{
    if (!(t->fmt & DT_NOCLIP))
        RestoreDC(t->hdc, -1);
}

/** @brief A tab's width. (The system font's counts 8, not its 7; US59 on 3.1.) */
static int tab_width(HDC hdc, UINT fmt, const TEXTMETRIC *tm)
{
    int w = tm->tmAveCharWidth;
    if ((fmt & DT_EXPANDTABS) && font_of(hdc) == GetStockObject(SYSTEM_FONT))
        w = cxSysChar;
    w *= (fmt & DT_TABSTOP) ? HIBYTE(fmt) : TAB_CHARS;
    if (w <= 0)
        w = TAB_CHARS * tm->tmAveCharWidth;
    return w > 0 ? w : TAB_CHARS;       /* (a font of no width: USER audit, H13) */
}

/** @brief DT_SINGLELINE. @param r receives DT_CALCRECT's result @return the
 *         height */
static int single_line(const DRAWTEXT *t, LPCSTR s, int n, RECT __far *r)
{
    int w = line_width(t, s, n), dy = 0;
    if (t->fmt & DT_VCENTER)
        dy = (t->r.bottom - t->r.top - t->lh) / 2;
    else if (t->fmt & DT_BOTTOM)
        dy = t->r.bottom - t->r.top - t->lh;
    if (t->fmt & DT_CALCRECT) {
        r->right = t->r.left + w;
        r->bottom = t->r.top + dy + t->lh;
    } else {
        clip_to(t);
        text_line(t, TRUE, line_x(t, w), t->r.top + dy, s, n);
        clip_end(t);
    }
    return dy + t->lh;
}

/**
 * @brief Where DT_WORDBREAK breaks a line: after the longest run of whole words
 *        that fits.
 *
 * When even the first word does not fit, the line ends after it and the next one
 * starts with the blank (US3: "Clipboard Viewer" in 40 pixels of the system font
 * gives three lines) - but only when drawing centred or right-aligned text:
 * DT_CALCRECT and left-aligned text break there as at any blank (US3).
 * @param n     the line's length
 * @param broke receives TRUE if it broke at a blank, which goes
 * @return the part's length
 */
static int break_line(const DRAWTEXT *t, LPCSTR s, int n, BOOL *broke)
{
    int k, fit = -1, first = -1;
    for (k = 0;; k++) {
        if (k == n || s[k] == ' ') {
            if (first < 0)
                first = k;
            if (line_width(t, s, k) > t->width)
                break;
            fit = k;
        }
        if (k >= n)                     /* (not k <= n: n may be 32767) */
            break;
    }
    if (fit < 0) {
        fit = first;
        if (!(t->fmt & DT_CALCRECT) && (t->fmt & (DT_CENTER | DT_RIGHT)))
            return fit;
    }
    *broke = fit < n;
    return fit;
}

/** @brief Several lines, at CR/LF and, with DT_WORDBREAK, at blanks. @param r
 *         receives DT_CALCRECT's result @return the height */
static int many_lines(const DRAWTEXT *t, LPCSTR s, int n, RECT __far *r)
{
    BOOL calc = (t->fmt & DT_CALCRECT) != 0, broke;
    int i = 0, len, w, mw, maxw = 0, total = 0;
    if (!calc)
        clip_to(t);
    while (i < n) {
        broke = FALSE;
        for (len = 0; i + len < n && s[i + len] != '\r' && s[i + len] != '\n'; len++)
            ;
        if (t->fmt & DT_WORDBREAK)
            len = break_line(t, s + i, len, &broke);
        w = line_width(t, s + i, len);
        /* measured with the blank it broke at; centred and right-aligned
           lines count the blank only while it still fits (US3: "a b c d
           e f g h" in 75 pixels) */
        mw = broke ? line_width(t, s + i, len + 1) : w;
        if (mw > t->width && (t->fmt & (DT_CENTER | DT_RIGHT)))
            mw = w;
        maxw = max(maxw, mw);
        if (!calc)
            text_line(t, TRUE, line_x(t, mw), t->r.top + total, s + i, len);
        total += t->lh;
        i += len;
        if (broke)
            i++;
        else {
            if (i < n && s[i] == '\r')
                i++;
            if (i < n && s[i] == '\n')
                i++;
        }
    }
    if (calc) {
        r->right = t->r.left + maxw;
        r->bottom = t->r.top + total;
    } else
        clip_end(t);
    return total;
}

/**
 * @brief USER.85.
 * @param n   the text's length, below 0 for all of it
 * @param r   the rectangle; DT_CALCRECT sets its right and bottom
 * @param fmt DT_; with DT_TABSTOP the high byte is the tab size, not DT_NOCLIP,
 *            DT_CALCRECT and the rest (3.1 SDK; UNVERIFIED on 3.1 itself)
 * @return the height; 0 for a bad string or RECT, nothing drawn, the RECT as it
 *         was (3.1)
 */
int WINAPI DrawText(HDC hdc, LPCSTR s, int n, RECT __far *r, UINT fmt)
{
    TEXTMETRIC tm;
    DRAWTEXT t;
    if (GP_BAD(s) || GP_BAD(r))
        return 0;
    if (n < 0)
        n = lstr_len(s);
    GetTextMetrics(hdc, &tm);
    t.hdc = hdc;
    t.prefix = !(fmt & DT_NOPREFIX);
    t.tabs = (fmt & DT_EXPANDTABS) != 0;
    t.tabw = tab_width(hdc, fmt, &tm);
    t.overhang = tm.tmOverhang;
    t.ascent = tm.tmAscent;
    t.lh = tm.tmHeight + ((fmt & DT_EXTERNALLEADING) ? tm.tmExternalLeading : 0);
    t.fmt = (fmt & DT_TABSTOP) ? fmt & 0x00FF : fmt;
    t.r = *r;
    t.width = t.r.right - t.r.left;
    return (t.fmt & DT_SINGLELINE) ? single_line(&t, s, n, r) : many_lines(&t, s, n, r);
}

/* ---- TabbedTextOut ---- */

/** @brief The default tab: 8 of the font's average characters, the dialog base
 *         unit's average of the 52 letters (US33 tto on 3.1: 56 for a bold MS Sans
 *         Serif 8, whose tmAveCharWidth is 6 and "0" 8 wide; 64 for the system
 *         font, 48 for ANSI_VAR_FONT). w16 took 8 widths of "0", 64 */
static int default_tab(HDC hdc)
{
    static const char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    return TAB_CHARS * ((extent(hdc, letters, 52) / 26 + 1) / 2);
}

/** @brief The next stop every tw from the origin, x past it; a negative tw divides
 *         as an unsigned number (US33: one stop of -30 puts any text after its tab
 *         at -30, the next tab at -60). */
static int next_stop(int x, int tw)
{
    if (tw < 0)
        return (int)((WORD)x / (WORD)tw + 1) * tw;
    return (x / tw + 1) * tw;
}

/**
 * @brief Draws a text with its tabs, or measures it.
 * @param draw   TRUE to draw it at x, y
 * @param ntabs  how many stops: none: the default; one: a stop every that many
 *               pixels; more: these, then the default's
 * @param tabs   they, or NULL
 * @param origin where the stops are counted from
 * @return its size; 0 for a bad string or tab array, nothing drawn (3.1)
 */
static DWORD tabbed(HDC hdc, BOOL draw, int x, int y, LPCSTR s, int n, int ntabs,
                    const int __far *tabs, int origin)
{
    long i, start = 0;                  /* (an int i <= n never ended for n 32767: USER audit, H13) */
    int cx = x, k = 0, h, every;
    if (GP_BAD(s) || GP_BAD(tabs))
        return 0;
    if (!tabs)
        ntabs = 0;
    h = HIWORD(GetTextExtent(hdc, "A", 1));
    every = ntabs == 1 ? tabs[0] : default_tab(hdc);
    for (i = 0; i <= n; i++) {
        if (i < n && s[i] != '\t')
            continue;
        if (i > start) {
            if (draw)
                TextOut(hdc, cx, y, s + start, (int)(i - start));
            cx += extent(hdc, s + start, (int)(i - start));
        }
        start = i + 1;
        if (i == n)
            break;
        if (ntabs > 1)
            while (k < ntabs && origin + tabs[k] <= cx)
                k++;
        if (ntabs > 1 && k < ntabs)
            cx = origin + tabs[k];
        else if (every)
            cx = origin + next_stop(cx - origin, every);
    }
    return MAKELONG(cx - x, h);
}

/** @brief USER.196. */
LONG WINAPI TabbedTextOut(HDC hdc, int x, int y, LPCSTR s, int n, int ntabs,
                          int __far *tabs, int origin)
{
    return tabbed(hdc, TRUE, x, y, s, n, ntabs, tabs, origin);
}

/** @brief USER.197. */
DWORD WINAPI GetTabbedTextExtent(HDC hdc, LPCSTR s, int n, int ntabs, int __far *tabs)
{
    return tabbed(hdc, FALSE, 0, 0, s, n, ntabs, tabs, 0);
}

/* ---- GrayString ---- */

/** @brief Grays a mono bitmap's text: the pattern aligned with the DC the text goes
 *         to: text pixels stay where x + y is even in the DC's own coordinates (3.1,
 *         W32OD: a disabled radio button at an odd place on the screen, 24,149,
 *         keeps the screen's odd pixels; US4's disabled buttons, at even places,
 *         could not tell the screen from the DC). @param mem the bitmap's DC @param
 *         hdc, x, y where the text goes @param cx, cy its size */
static void gray_text(HDC mem, HDC hdc, int x, int y, int cx, int cy)
{
    HBRUSH ob;
    POINT pt;
    pt.x = x;
    pt.y = y;
    LPtoDP(hdc, &pt, 1);
    UnrealizeObject(hbrGray);
    SetBrushOrg(mem, (pt.x + pt.y) & 1, 0);
    ob = SelectObject(mem, hbrGray);
    PatBlt(mem, 0, 0, cx, cy, ROP_DPO);
    SelectObject(mem, ob);
}

/**
 * @brief USER.185: draws a text through a mono bitmap with the gray pattern (3.1
 *        SDK).
 * @param br     the text's brush, 0 for black
 * @param f      draws it into the bitmap's DC; NULL: TextOut of a string
 * @param data   for f, or the string
 * @param n      its length; 0: a string's own
 * @param cx, cy the size; 0: the string's
 * @return 0 without a DC (observed: US50), or for a bad string without an output
 *         function (3.1: its GDI call faults)
 */
BOOL WINAPI GrayString(HDC hdc, HBRUSH br, GRAYSTRINGPROC f, LPARAM data, int n,
                       int x, int y, int cx, int cy)
{
    HBITMAP bm, old;
    COLORREF tc, bc;
    HBRUSH ob;
    DWORD e;
    HDC mem;
    if (!hdc || (!f && GP_BAD(data)))
        return FALSE;
    if (!f && !n)
        n = lstr_len((LPCSTR)data);
    if (!cx || !cy) {
        e = GetTextExtent(hdc, (LPCSTR)data, n);
        cx = LOWORD(e);
        cy = HIWORD(e);
    }
    mem = CreateCompatibleDC(hdc);
    bm = CreateBitmap(cx, cy, 1, 1, NULL);
    old = SelectObject(mem, bm);
    PatBlt(mem, 0, 0, cx, cy, WHITENESS);
    SelectObject(mem, font_of(hdc));
    SetTextColor(mem, RGB(0, 0, 0));
    SetBkColor(mem, RGB(255, 255, 255));
    if (f)
        ((BOOL (__far __pascal *)(HDC, LPARAM, int))f)(mem, data, n);
    else
        TextOut(mem, 0, 0, (LPCSTR)data, n);
    gray_text(mem, hdc, x, y, cx, cy);
    ob = SelectObject(hdc, br ? sys_brush(br) : GetStockObject(BLACK_BRUSH));
    tc = SetTextColor(hdc, RGB(0, 0, 0));
    bc = SetBkColor(hdc, RGB(255, 255, 255));
    BitBlt(hdc, x, y, cx, cy, mem, 0, 0, ROP_PSDPXAX);
    SetTextColor(hdc, tc);
    SetBkColor(hdc, bc);
    SelectObject(hdc, ob);
    SelectObject(mem, old);
    DeleteObject(bm);
    DeleteDC(mem);
    return TRUE;
}
