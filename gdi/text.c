/**
 * @file text.c
 * @brief TextOut, ExtTextOut, extents and metrics.
 *
 * Observed on 3.1 (GD1/GD2): text goes to the driver's ExtTextOut at
 * screen coordinates with the composite clip box as lpClipRect, the
 * realized font (FONTINFO), the DC's DRAWMODE and TEXTXFORM; TextOut
 * passes no widths, no opaque rectangle and options 0; ExtTextOut passes
 * its options and its rectangle (made screen coordinates, as a copy) as
 * the opaque rectangle. GetTextExtent asks the driver: ExtTextOut with
 * the count negated, at 0,0, no clip rectangle; the driver returns the
 * height in DX and the width in AX; a zero count returns 0 without a
 * driver call. GetTextMetrics is computed from the font: tmDefaultChar
 * and tmBreakChar are the .FNT values plus dfFirstChar (System font: 80h
 * and 20h), tmDigitizedAspectX = dfVertRes, Y = dfHorizRes (GD11).
 */
#include "gdi.h"

#define TA_UPDATECP 1
#define TA_RIGHT 2
#define TA_CENTER 6                     /* the bits across: 0 and 4 are TA_LEFT (GD19, "text") */
#define TA_BOTTOM 8
#define TA_BASELINE 24                  /* the bits down */
#define MM_TEXT 1
#define OPAQUE 2                        /* bkMode */
#define R2_COPYPEN 13
#define ASPECT_FILTERING 1              /* SetMapperFlags */
#define ETO_OPAQUE 2
#define ETO_CLIPPED 4

/* ---- extents ---- */

/** @brief A device width in logical units (GD5 on 3.1: positive). */
static int log_x(LPDC dc, int v)
{
    if (dc->mapMode != MM_TEXT)
        v = mul_div(v, dc->wndExt.x, dc->vpExt.x);
    return v < 0 ? -v : v;
}

/** @brief A device height in logical units. */
static int log_y(LPDC dc, int v)
{
    if (dc->mapMode != MM_TEXT)
        v = mul_div(v, dc->wndExt.y, dc->vpExt.y);
    return v < 0 ? -v : v;
}

/**
 * @brief The driver's extent of a text. The justification error term
 *        (DRAWMODE BreakErr) stays as it was before (GD8, GD1's log on 3.1:
 *        only output moves it on; GetTextExtent and the extents TextOut
 *        takes leave it).
 * @param dc     the DC, its font realized
 * @param s      the text
 * @param n      its characters
 * @param widths the caller's device widths, as 3.1 asks it for ExtTextOut's
 *               (GD1's log of GD10), or NULL
 * @return the width, the height in the high word
 */
static DWORD drv_extent(LPDC dc, LPCSTR s, int n, short __far *widths)
{
    LPFONT f = dc_font(dc);
    TEXTXFORM tx;
    short err = dc->dm.BreakErr;
    DWORD r;
    if (!f)
        return 0;
    if (font_vector(f))
        return vec_extent(dc, s, n);
    font_xform(dc, f, &tx);
    r = ((DRVEXTTEXTOUT)dc->dev->fn[DRV_EXTTEXTOUT])(dc->lpPDevice, 0, 0, 0, s, -n,
                                                     f->fi, &dc->dm, &tx, widths, 0, 0);
    dc->dm.BreakErr = err;
    return r;
}

/**
 * @brief The italic overhang of the DC's realized font, 0 when none is simulated.
 */
static int italic_overhang(LPDC dc)
{
    LPFONT f = dc_font(dc);
    TEXTXFORM tx;
    if (!f || font_vector(f))           /* (vec_extent's has it) */
        return 0;
    font_xform(dc, f, &tx);
    return font_italic_overhang(f->fi, &tx);
}

/** @brief GetTextExtent. @return the width, the height in the high word; 0 for no DC or text */
DWORD GDIAPI GetTextExtent(HDC hdc, LPCSTR s, int n)               /* GDI.91 */
{
    LPDC dc = dc_get(hdc);
    DWORD e;
    int w, h;
    if (!dc || n <= 0 || !s)
        return 0;
    font_realize(dc);
    dc = dc_get(hdc);
    e = drv_extent(dc, s, n, 0);
    /* GD10 on 3.1: a simulated italic's extent has its overhang */
    w = LOWORD(e) + italic_overhang(dc);
    h = HIWORD(e);
    if (dc->mapMode != MM_TEXT && !font_vector(dc_font(dc))) {
        w = log_x(dc, w);
        h = log_y(dc, h);
    }
    return MAKELONG(w, h);
}

/**
 * @brief GetTextExtentPoint: GetTextExtent into a SIZE. @return FALSE for a bad DC
 */
BOOL GDIAPI GetTextExtentPoint(HDC hdc, LPCSTR s, int n, POINT __far *sz) /* GDI.471 */
{
    DWORD e;
    /* (no DC, or a metafile's: SDK, zero when it fails; UNVERIFIED: 3.1's
       for a count of 0, here TRUE and 0 by 0) */
    if (!sz || !dc_get(hdc))
        return FALSE;
    e = GetTextExtent(hdc, s, n);
    sz->x = LOWORD(e);
    sz->y = HIWORD(e);
    return TRUE;
}

/* ---- underline and strike-out ---- */

/**
 * @brief One row of an underline or strike-out: an OS_POLYLINE of two
 *        points (the end point not drawn) with the clip rectangle its box
 *        (GD1's log on 3.1).
 * @param dc  the DC
 * @param pen the realized pen
 * @param x0  the row
 * @param x1  ...
 * @param y   ...
 * @param cr  the ETO_CLIPPED rectangle it is cut to, or NULL
 */
static void text_hline(LPDC dc, LPVOID pen, int x0, int x1, int y, const RECT *cr)
{
    POINT pt[2];
    RECT box;
    DRAWMODE dm = dc->dm;
    dm.Rop2 = R2_COPYPEN;               /* whatever the DC's (GD10) */
    if (cr) {
        if (y < cr->top || y >= cr->bottom)
            return;
        x0 = max(x0, cr->left);
        x1 = min(x1, cr->right);
    }
    if (x0 >= x1)
        return;
    pt[0].x = x0;
    pt[1].x = x1;
    pt[0].y = pt[1].y = y;
    box.left = x0;
    box.top = y;
    box.right = x1 + 1;
    box.bottom = y + 1;
    if (cr && box.right > cr->right)
        box.right = cr->right;
    polyline_out(dc, pt, 2, pen, &dm, &box);
}

/* The simulated underline and strike-out (GD10, GD1's log on 3.1): after
   the text, the underline then the strike-out, each as many rows as the
   font's height / 12 (at least one), one polyline a row in the text
   colour (a solid pen realized for it), R2_COPYPEN whatever the DC's
   ROP2; as long as the driver's extent (without the italic overhang).
   The underline's top row is one below the baseline (the cell's last rows
   when there is no room); the strike-out's is a third of the way from the
   baseline up to the internal leading, (2 ascent + internal leading) / 3,
   less half the thickness. With italic each line starts (height - its
   top row) / 2 to the right. A TrueType font's lines are where its own
   tables put them (GD19, "shape"; tt_info). */

/** Line 0 is the underline, 1 the strike-out: its bit in txfAccelerator. */
#define LINE_BIT(line) ((line) ? TXF_STRIKEOUT : TXF_UNDERLINE)

/**
 * @brief Where a line is in the font's cell.
 * @param dc   the DC
 * @param line 0 the underline, 1 the strike-out
 * @param top  receives its first row
 * @param t    its rows
 */
static void line_rows(LPDC dc, int line, int *top, int *t)
{
    LPFONT f = dc_font(dc);
    LPFONTINFO fi = f->fi;
    int h = fi->dfPixHeight;
    if (f->tt && f->uthick) {
        *t = max(line ? f->sthick : f->uthick, 1);
        *top = fi->dfAscent - (line ? f->spos : f->upos);
        return;
    }
    *t = max(h / 12, 1);
    if (line)
        *top = (2 * fi->dfAscent + fi->dfInternalLeading) / 3 - *t / 2;
    else
        *top = min(fi->dfAscent + 1, h - *t);
}

/**
 * @brief Draws the simulated underline and strike-out.
 * @param hdc    the DC
 * @param x      the text's place on the surface
 * @param y      its top
 * @param lw     its width without the italic overhang
 * @param italic it is slanted
 * @param tx     which lines there are
 * @param cr     the ETO_CLIPPED rectangle, or NULL
 */
static void text_lines(HDC hdc, int x, int y, int lw, BOOL italic, const TEXTXFORM *tx,
                       const RECT *cr)
{
    LPDC dc = dc_get(hdc);
    DRVREALIZE rz = (DRVREALIZE)dc->dev->fn[DRV_REALIZEOBJECT];
    int line, t, top, r;
    LOGPEN lp;
    WORD size;
    XP xpen;
    mem_set(&lp, 0, sizeof lp);         /* PS_SOLID, one dot wide */
    lp.lopnColor = dev_rgb(dc, dc->dm.LTextColor);
    size = LOWORD(rz(dc->lpPDevice, OBJ_PEN, &lp, 0, 0));
    if (!size || size == 0xFFFF || !(xpen = xalloc(size)))
        return;
    dc = dc_get(hdc);
    rz(dc->lpPDevice, OBJ_PEN, &lp, xptr(xpen), xptr(xpen));
    for (line = 0; line < 2; line++) {
        int x0 = x;
        if (!(tx->txfAccelerator & LINE_BIT(line)))
            continue;
        line_rows(dc, line, &top, &t);
        if (italic)
            x0 += (dc_font(dc)->fi->dfPixHeight - top) / 2;
        for (r = 0; r < t; r++)
            text_hline(dc, xptr(xpen), x0, x0 + lw, y + top + r, cr);
    }
    xfree(xpen);
}

/* ---- turned text ---- */

/** @brief The sine of an angle in tenths of a degree, as a 16.16 number. */
long text_sine(int a)
{
    static const DWORD deg[92] = {
        0, 1144, 2287, 3430, 4572, 5712, 6850, 7987, 9121, 10252,
        11380, 12505, 13626, 14742, 15855, 16962, 18064, 19161, 20252, 21336,
        22415, 23486, 24550, 25607, 26656, 27697, 28729, 29753, 30767, 31772,
        32768, 33754, 34729, 35693, 36647, 37590, 38521, 39441, 40348, 41243,
        42126, 42995, 43852, 44695, 45525, 46341, 47143, 47930, 48703, 49461,
        50203, 50931, 51643, 52339, 53020, 53684, 54332, 54963, 55578, 56175,
        56756, 57319, 57865, 58393, 58903, 59396, 59870, 60326, 60764, 61183,
        61584, 61966, 62328, 62672, 62997, 63303, 63589, 63856, 64104, 64332,
        64540, 64729, 64898, 65048, 65177, 65287, 65376, 65446, 65496, 65526,
        65536, 65526
    };
    long v;
    int neg = 0;
    a %= 3600;
    if (a < 0)
        a += 3600;
    if (a >= 1800) {
        a -= 1800;
        neg = 1;
    }
    if (a > 900)
        a = 1800 - a;
    v = (long)deg[a / 10] + ((long)deg[a / 10 + 1] - (long)deg[a / 10]) * (a % 10) / 10;
    return neg ? -v : v;
}

/** @brief A length along or across a turned line, in whole dots. */
static int turned(int v, long s)
{
    long p = (long)v * (s >> 2) + 0x2000;   /* (14 bits: the product stays a long) */
    return (int)(p >> 14);
}

/* a line of text at an angle */
typedef struct {
    int x, y;                           /* its start on the baseline, on the surface */
    int w;                              /* its length */
    long cs, sn;                        /* the angle's cosine and sine, 16.16 */
} TEXTLINE;

/**
 * @brief Fills a box along a turned line, in the spans' colour.
 * @param s begun
 * @param l the line: the box is as long
 * @param a its upper side, above the baseline
 * @param b its lower one
 */
static void turned_box(SPANS *s, const TEXTLINE *l, int a, int b)
{
    POINT q[4];
    int dx = turned(l->w, l->cs), dy = turned(l->w, l->sn);
    q[0].x = l->x - turned(a, l->sn);
    q[0].y = l->y - turned(a, l->cs);
    q[1].x = q[0].x + dx;
    q[1].y = q[0].y - dy;
    q[3].x = l->x - turned(b, l->sn);
    q[3].y = l->y - turned(b, l->cs);
    q[2].x = q[3].x + dx;
    q[2].y = q[3].y - dy;
    fill_polygon(s, q, 4, 1);
}

/**
 * @brief Where each character of a text begins, by the driver's extents.
 * @param dc the DC
 * @param s  the text
 * @param n  its characters, at least 1
 * @param dx device widths, or NULL
 * @return a block of n + 1 ints, the last the text's width; 0: no memory
 */
static XP text_places(LPDC dc, LPCSTR s, int n, short __far *dx)
{
    XP xpos = xalloc((n + 1) * sizeof(int));
    int __far *pos;
    int i;
    if (!xpos)
        return 0;
    pos = xptr(xpos);
    pos[0] = 0;
    if (dx) {                           /* (the driver's last width is the character's own) */
        for (i = 1; i < n; i++)
            pos[i] = pos[i - 1] + dx[i - 1];
        i = LOWORD(drv_extent(dc, s, n, dx));
        ((int __far *)xptr(xpos))[n] = i;
    } else
        for (i = 1; i <= n; i++) {
            int w = LOWORD(drv_extent(dc, s, i, 0));
            ((int __far *)xptr(xpos))[i] = w;
        }
    return xpos;
}

/**
 * @brief Moves the current position along a turned line (TA_UPDATECP), back
 *        for TA_RIGHT.
 */
static void turned_move(LPDC dc, const TEXTLINE *l)
{
    int across = dc->textAlign & TA_CENTER;
    int cx = turned(l->w, l->cs), cy = -turned(l->w, l->sn);
    if (!(dc->textAlign & TA_UPDATECP) || across > TA_RIGHT)
        return;
    if (dc->mapMode != MM_TEXT) {
        cx = mul_div(cx, dc->wndExt.x, dc->vpExt.x);
        cy = mul_div(cy, dc->wndExt.y, dc->vpExt.y);
    }
    dc->cur.x += across == TA_RIGHT ? -cx : cx;
    dc->cur.y += across == TA_RIGHT ? -cy : cy;
}

/**
 * @brief ExtTextOut with a TrueType font whose lfEscapement is not 0 (GD19,
 *        "turn"): the text along a line at that angle about the point it is
 *        aligned on, its cell's background when the DC's is OPAQUE;
 *        ETO_OPAQUE's rectangle is filled as it lies, ETO_CLIPPED does not
 *        cut the text. Raster fonts are not turned. Underline and strike-out
 *        along the line (UNVERIFIED: their place).
 * @param hdc the DC, its font realized
 * @param x   the reference point on the surface
 * @param y   ...
 * @param s   the text, n characters
 * @param n   at least 1
 * @param dx  device widths, or NULL
 * @param tx  the font's TEXTXFORM
 */
static void text_turned(HDC hdc, int x, int y, LPCSTR s, int n, short __far *dx, const TEXTXFORM *tx)
{
    LPDC dc = dc_get(hdc);
    LPFONTINFO fi = dc_font(dc)->fi;
    int esc = ((LPFONTOBJ)obj_sel(dc->hFont, FONT_MAGIC))->lf.lfEscapement;
    int asc = fi->dfAscent, desc = fi->dfPixHeight - asc, ox = 0, oy = asc, line;
    XP xpos = text_places(dc, s, n, dx);
    TEXTLINE l;
    SPANS sp;
    if (!xpos)
        return;
    l.sn = text_sine(esc);
    l.cs = text_sine(esc + 900);
    l.w = ((int __far *)xptr(xpos))[n];
    if ((dc->textAlign & TA_CENTER) == TA_CENTER)
        ox = -(l.w / 2);
    else if ((dc->textAlign & TA_CENTER) == TA_RIGHT)
        ox = -l.w;
    if ((dc->textAlign & TA_BASELINE) == TA_BASELINE)
        oy = 0;
    else if (dc->textAlign & TA_BOTTOM)
        oy = -desc;
    l.x = x + turned(ox, l.cs) + turned(oy, l.sn);
    l.y = y + turned(oy, l.cs) - turned(ox, l.sn);
    if (dc->dm.bkMode == OPAQUE) {
        spans_begin(&sp, dc, 0);
        if (spans_color(&sp, dc->dm.LbkColor))
            turned_box(&sp, &l, asc, -desc);
        spans_end(&sp);
        dc = dc_get(hdc);
    }
    spans_begin(&sp, dc, 0);
    if (spans_color(&sp, dc->dm.LTextColor)) {
        tt_turned(&sp, dc->xFont, l.x, l.y, s, n, (int __far *)xptr(xpos), l.cs, l.sn);
        for (line = 0; line < 2; line++) {
            int t, top;
            if (!(tx->txfAccelerator & LINE_BIT(line)))
                continue;
            line_rows(dc, line, &top, &t);
            turned_box(&sp, &l, asc - top, asc - top - t);
        }
    }
    spans_end(&sp);
    turned_move(dc_get(hdc), &l);
    xfree(xpos);
}

/* ---- ExtTextOut ---- */

/**
 * @brief Realizes the DC's font for a text, its glyphs ready to be drawn.
 * @param hdc the DC
 * @param s   the text, or NULL
 * @param n   its characters
 * @return FALSE: no font, or no memory for the glyphs
 */
static BOOL text_font(HDC hdc, LPCSTR s, int n)
{
    LPDC dc = dc_get(hdc);
    LPFONT f;
    if (!font_realize(dc))
        return FALSE;
    dc = dc_get(hdc);
    f = dc_font(dc);
    if (n <= 0 || !s || font_vector(f))
        return TRUE;
    if (!f->tt)                         /* a scaled copy's bits, the first time */
        return font_bits(f);
    if (f->sy == 2)                     /* (turned: each glyph as it is drawn) */
        return TRUE;
    return tt_glyphs(dc->xFont, s, n);  /* those not drawn yet */
}

/**
 * @brief A program's character widths in device units.
 * @param hdc the DC
 * @param dx  the widths, or NULL
 * @param n   how many
 * @param x   receives a block with them, 0 when they go as they are
 *            (MM_TEXT) or there is no memory
 * @return them, or NULL
 */
static short __far *text_widths(HDC hdc, const short __far *dx, int n, XP *x)
{
    LPDC dc = dc_get(hdc);
    short __far *d;
    int i;
    *x = 0;
    if (!dx || n <= 0)
        return 0;
    if (dc->mapMode == MM_TEXT)
        return (short __far *)dx;
    *x = xalloc(n * sizeof(short));
    if (!*x)
        return 0;
    d = xptr(*x);
    for (i = 0; i < n; i++)
        d[i] = dc_scale_x(dc, dx[i]);
    return d;
}

/* a text on its way to the driver */
typedef struct {
    LPDC dc;
    LPCSTR s;
    int n;
    int x, y;                           /* its top left on the surface */
    int italic;                         /* the simulated italic's overhang */
    TEXTXFORM tx;
    short __far *dx;                    /* device widths, or NULL; in the block */
    XP xdx;                             /* ... xdx when it is not 0 */
    WORD opt;                           /* ETO_* */
    RECT rc;                            /* their rectangle on the surface */
} TEXTRUN;

/** @brief The widths' address now (the heap may have moved). */
static short __far *run_widths(const TEXTRUN *t)
{
    return t->xdx ? (short __far *)xptr(t->xdx) : t->dx;
}

/** @brief The driver's ExtTextOut. @param t the text @param x its left here @param clip the
 *         clip rectangle */
static void run_out(TEXTRUN *t, int x, RECT *clip)
{
    LPDC dc = t->dc;
    ((DRVEXTTEXTOUT)dc->dev->fn[DRV_EXTTEXTOUT])(dc->lpPDevice, x, t->y, clip, t->s, t->n,
                                                 dc_font(dc)->fi, &dc->dm, &t->tx, run_widths(t),
                                                 t->opt ? &t->rc : 0, t->opt);
}

/**
 * @brief Simulated italic (GD10, GD1's log on 3.1): the text again for each
 *        band of two rows from the top, each one pixel left of the one
 *        above, the top band moved right by the overhang and the bottom one
 *        not at all; each band's clip rectangle is its rows (the first
 *        band's from the clip's top, the last's to its bottom, so that the
 *        opaque rectangle, passed every time, is filled).
 * @param t    the text
 * @param clip the clip rectangle
 */
static void run_italic(TEXTRUN *t, const RECT *clip)
{
    int bands = (dc_font(t->dc)->fi->dfPixHeight + 1) / 2, b, top = t->y;
    for (b = 0; b < bands; b++, top += 2) {
        RECT c = *clip;
        if (b > 0 && c.top < top)
            c.top = top;
        if (b < bands - 1 && c.bottom > top + 2)
            c.bottom = top + 2;
        if (c.top < c.bottom)
            run_out(t, t->x + t->italic - b, &c);
    }
}

/** @brief Draws a text in each rectangle of the composite region. */
static void run_draw(TEXTRUN *t)
{
    WORD k, n = dc_rao(t->dc)->n;
    for (k = 0; k < n; k++) {
        LPRGN rao = rgn_ptr(t->dc->hRao);
        RECT clip = n == 1 ? rao->box : rao->r[k];
        if (t->italic && t->n)
            run_italic(t, &clip);
        else
            run_out(t, t->x, &clip);
    }
}

/**
 * @brief The justification's error term after a text: GD8 (GD1's log) on
 *        3.1: the next output goes on with it where this text left it, one
 *        BreakRem off per break character, BreakCount back on when it
 *        reaches 0 or less (the driver keeps its own term). With dx widths,
 *        which take no justification, it is left (UNVERIFIED).
 * @param dc the DC
 * @param s  the text
 * @param n  its characters
 */
static void text_justified(LPDC dc, LPCSTR s, int n)
{
    LPFONTINFO fi = dc_font(dc)->fi;
    BYTE brk = (BYTE)(fi->dfBreakChar + fi->dfFirstChar);
    if (dc->dm.BreakCount <= 0)
        return;
    for (; n > 0; n--)
        if ((BYTE)*s++ == brk) {
            dc->dm.BreakErr -= dc->dm.BreakRem;
            if (dc->dm.BreakErr <= 0)
                dc->dm.BreakErr += dc->dm.BreakCount;
        }
}

/**
 * @brief Draws a text that is not turned, with its lines, and moves the
 *        current position.
 *
 * The width is the driver's extent (GD1's log of GD10 on 3.1: with the
 * caller's widths, if any), which the underline and strike-out take, and
 * the simulated italic's overhang beyond it.
 *
 * @param hdc  the DC
 * @param t    the text, its x and y the reference point's
 * @param just the justification's error term moves on
 */
static void text_level(HDC hdc, TEXTRUN *t, BOOL just)
{
    LPDC dc = t->dc;
    LPFONTINFO fi = dc_font(dc)->fi;
    int lw = t->n ? LOWORD(drv_extent(dc, t->s, t->n, run_widths(t))) : 0;
    int w = t->n ? lw + t->italic : 0, across = dc->textAlign & TA_CENTER;
    if (across == TA_CENTER)
        t->x -= w / 2;
    else if (across == TA_RIGHT)
        t->x -= w;
    if ((dc->textAlign & TA_BASELINE) == TA_BASELINE)
        t->y -= fi->dfAscent;
    else if (dc->textAlign & TA_BOTTOM)
        t->y -= fi->dfPixHeight;
    run_draw(t);
    if (!t->n)
        return;
    if (t->tx.txfAccelerator & (TXF_UNDERLINE | TXF_STRIKEOUT))
        text_lines(hdc, t->x, t->y, lw, t->italic != 0, &t->tx,
                   t->opt & ETO_CLIPPED ? &t->rc : (RECT *)0);
    dc = dc_get(hdc);
    if (just)
        text_justified(dc, t->s, t->n);
    dc_update_bounds(dc, t->x, t->y, t->x + w, t->y + dc_font(dc)->fi->dfPixHeight);
    /* GD5 on 3.1: the position moves by the text's width (with dx, the
       widths before the last character and its own), to the left for
       TA_RIGHT, not at all for TA_CENTER */
    if ((dc->textAlign & TA_UPDATECP) && (!across || across == TA_RIGHT)) {
        w = mul_div(w, dc->wndExt.x, dc->vpExt.x);
        dc->cur.x += across ? -w : w;
    }
}

/** @brief A logical rectangle on a DC's surface. @param rc it @param o receives it, in order */
static void text_rect(LPDC dc, const RECT __far *rc, RECT *o)
{
    RECT c = *rc;
    dc_lp_to_sp(dc, (int __far *)&c, 2);
    o->left = min(c.left, c.right);
    o->right = max(c.left, c.right);
    o->top = min(c.top, c.bottom);
    o->bottom = max(c.top, c.bottom);
}

/**
 * @brief ExtTextOut.
 * @param hdc the DC
 * @param x   the reference point
 * @param y   ...
 * @param opt ETO_*
 * @param rc  their rectangle, or NULL
 * @param s   the text
 * @param n   its characters
 * @param dx  the characters' widths, or NULL
 * @return FALSE for a bad DC, or no memory
 */
BOOL GDIAPI ExtTextOut(HDC hdc, int x, int y, WORD opt, const RECT __far *rc,
                       LPCSTR s, int n, const short __far *dx)    /* GDI.351 */
{
    LPDC dc = dc_draw(hdc);
    LPFONT f;
    TEXTRUN t;
    POINT p;
    BOOL vec, turn;
    MF_DRAW(mf_exttext(mf, x, y, opt, rc, s, n, dx))
    if (!dc || !text_font(hdc, s, n))
        return FALSE;
    if (n < 0 || !s)
        n = 0;
    t.s = s;
    t.n = n;
    t.dx = text_widths(hdc, dx, n, &t.xdx);
    t.dc = dc = dc_get(hdc);
    f = dc_font(dc);
    font_xform(dc, f, &t.tx);
    t.italic = font_italic_overhang(f->fi, &t.tx);
    p.x = x;
    p.y = y;
    if (dc->textAlign & TA_UPDATECP)
        p = dc->cur;
    dc_lp_to_sp(dc, (int __far *)&p, 1);
    t.x = p.x;
    t.y = p.y;
    t.opt = opt & ~(ETO_OPAQUE | ETO_CLIPPED);
    if (rc && opt != t.opt) {
        t.opt = opt;
        text_rect(dc, rc, &t.rc);
    }
    vec = font_vector(f);
    turn = n > 0 && f->tt && f->sy == 2;
    if (vec)
        vec_text(hdc, p.x, p.y, t.opt, &t.rc, s, n, n ? dx : 0, &t.tx);
    else if (turn) {
        if (t.opt & ETO_OPAQUE) {       /* its rectangle as it lies */
            t.n = 0;
            text_level(hdc, &t, FALSE);
        }
        text_turned(hdc, p.x, p.y, s, n, run_widths(&t), &t.tx);
    } else
        text_level(hdc, &t, !dx);
    if (t.opt & ETO_OPAQUE)
        dc_update_bounds(dc_get(hdc), t.rc.left, t.rc.top, t.rc.right, t.rc.bottom);
    xfree(t.xdx);
    return TRUE;
}

/** @brief TextOut. @return FALSE without a DC (observed, US50) */
BOOL GDIAPI TextOut(HDC hdc, int x, int y, LPCSTR s, int n)        /* GDI.33 */
{
    MF_DRAW(mf_text(mf, x, y, s, n))
    if (!hdc)
        return FALSE;
    if (n <= 0)
        return TRUE;
    return ExtTextOut(hdc, x, y, 0, 0, s, n, 0);
}

/* ---- metrics ---- */

/** @brief GetTextMetrics. @return FALSE for a bad DC */
BOOL GDIAPI GetTextMetrics(HDC hdc, TEXTMETRIC __far *tm)          /* GDI.93 */
{
    LPDC dc = dc_get(hdc);
    LPFONT f;
    LPFONTINFO fi;
    TEXTXFORM tx;
    BOOL vec;
    if (!dc || !tm || !font_realize(dc))
        return FALSE;
    dc = dc_get(hdc);
    f = dc_font(dc);
    fi = f->fi;
    vec = font_vector(f);
    font_xform(dc, f, &tx);
    tm->tmHeight = fi->dfPixHeight;
    tm->tmAscent = fi->dfAscent;
    tm->tmDescent = vec ? vec_descent(f) : fi->dfPixHeight - fi->dfAscent;
    tm->tmInternalLeading = fi->dfInternalLeading;
    tm->tmExternalLeading = fi->dfExternalLeading;
    tm->tmAveCharWidth = fi->dfAvgWidth;
    tm->tmMaxCharWidth = fi->dfMaxWidth;
    tm->tmWeight = fi->dfWeight;
    /* GD10 on 3.1: simulated attributes as TEXTXFORM has them (italic
       1, underline and strike-out FFh) */
    tm->tmItalic = tx.txfItalic ? tx.txfItalic : fi->dfItalic;
    tm->tmUnderlined = tx.txfUnderline ? tx.txfUnderline : fi->dfUnderline;
    tm->tmStruckOut = tx.txfStrikeOut ? tx.txfStrikeOut : fi->dfStrikeOut;
    tm->tmFirstChar = fi->dfFirstChar;
    tm->tmLastChar = fi->dfLastChar;
    tm->tmDefaultChar = fi->dfDefaultChar + fi->dfFirstChar;
    tm->tmBreakChar = fi->dfBreakChar + fi->dfFirstChar;
    tm->tmPitchAndFamily = fi->dfPitchAndFamily;
    tm->tmCharSet = fi->dfCharSet;
    /* GD10 on 3.1: the overhang is the emboldening's 1 and the italic's;
       emboldening makes the widths one more, italic does not */
    tm->tmOverhang = tx.txfOverhang;
    if (tx.txfAccelerator & TXF_BOLD) {
        int add = vec ? vec_bold(f) : 1;
        tm->tmWeight = tx.txfWeight;
        tm->tmAveCharWidth += add;
        tm->tmMaxCharWidth += add;
    }
    /* GD11 on 3.1: X is dfVertRes and Y dfHorizRes (ROMAN.FON's 2 and 3
       give 2 and 3; a font scaled 2 across, dfHorizRes 192, gives 96 and
       192) */
    tm->tmDigitizedAspectX = fi->dfVertRes;
    tm->tmDigitizedAspectY = fi->dfHorizRes;
    if (!vec)                           /* (a vector font's are) */
        tm_logical(dc, tm);
    return TRUE;
}

/**
 * @brief GD5 on 3.1 (MM_LOMETRIC, anisotropic 2:1): a TEXTMETRIC's heights and
 * widths in logical units, the descent what the ascent leaves (also
 * font enumeration's, GD14)
 */
void tm_logical(LPDC dc, TEXTMETRIC __far *tm)
{
    if (dc->mapMode == MM_TEXT)
        return;
    tm->tmHeight = log_y(dc, tm->tmHeight);
    tm->tmAscent = log_y(dc, tm->tmAscent);
    tm->tmDescent = tm->tmHeight - tm->tmAscent;
    tm->tmInternalLeading = log_y(dc, tm->tmInternalLeading);
    tm->tmExternalLeading = log_y(dc, tm->tmExternalLeading);
    tm->tmAveCharWidth = log_x(dc, tm->tmAveCharWidth);
    tm->tmMaxCharWidth = log_x(dc, tm->tmMaxCharWidth);
    tm->tmOverhang = log_x(dc, tm->tmOverhang);
}

/**
 * @brief GetTextFace.
 * @param hdc the DC
 * @param n   the buffer's size
 * @param buf receives the name, or NULL to ask for its length
 * @return its characters, 0 for a bad DC
 */
int GDIAPI GetTextFace(HDC hdc, int n, LPSTR buf)                  /* GDI.92 */
{
    LPDC dc = dc_get(hdc);
    LPCSTR face;
    int i;
    if (!dc || !font_realize(dc) || n <= 0)
        return 0;
    dc = dc_get(hdc);
    face = font_text_face(dc);
    if (!buf)                           /* its length (GD19: "System" is 6) */
        return lstrlen(face);
    for (i = 0; i < n - 1 && face[i]; i++)
        buf[i] = face[i];
    buf[i] = 0;
    return i;
}

/**
 * @brief GetCharWidth.
 * @param hdc   the DC
 * @param first the first character
 * @param last  the last
 * @param buf   receives their widths in logical units (GD5 on 3.1)
 * @return FALSE for a bad DC or no characters
 */
BOOL GDIAPI GetCharWidth(HDC hdc, WORD first, WORD last, short __far *buf) /* GDI.350 */
{
    LPDC dc = dc_get(hdc);
    DRVGETCHARWIDTH fn;
    TEXTXFORM tx;
    LPFONT f;
    int over;
    DWORD i, n = (DWORD)last - first + 1;       /* (0 to FFFFh: no wrap) */
    if (!dc || !buf || !font_realize(dc) || last < first)
        return FALSE;
    dc = dc_get(hdc);
    f = dc_font(dc);
    if (font_vector(f)) {
        vec_widths(dc, first, last, buf);
        return TRUE;
    }
    font_xform(dc, f, &tx);
    over = font_italic_overhang(f->fi, &tx);
    fn = (DRVGETCHARWIDTH)dc->dev->fn[DRV_GETCHARWIDTH];
    if (!fn || !fn(dc->lpPDevice, buf, first, last, f->fi, &dc->dm, &tx))
        return FALSE;
    dc = dc_get(hdc);
    if (over || dc->mapMode != MM_TEXT)
        for (i = 0; i < n; i++)         /* GD10 on 3.1: with a simulated italic's overhang */
            buf[i] = log_x(dc, buf[i] + over);
    return TRUE;
}

/* ---- the mapper's flags ---- */

/** @brief SetMapperFlags. @return the old ones */
DWORD GDIAPI SetMapperFlags(HDC hdc, DWORD f)                      /* GDI.349 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    MF_DRAW(mf_rec2(mf, MR_SETMAPPERFLAGS, LOWORD(f), HIWORD(f)))
    if (!dc)
        return 0;
    old = dc->mapperFlags;
    dc->mapperFlags = f;                /* GD5: 3.1 keeps the whole DWORD */
    return old;
}

/**
 * @brief GetAspectRatioFilter: the device's dots an inch while the mapper
 *        is told to look at fonts made for that aspect only (SetMapperFlags
 *        1), else 0 (GD19, "text").
 */
DWORD GDIAPI GetAspectRatioFilter(HDC hdc)                          /* GDI.353 */
{
    LPDC dc = dc_get(hdc);
    if (!dc || !(dc->mapperFlags & ASPECT_FILTERING))
        return 0;
    return MAKELONG(dc->dev->info.dpLogPixelsX, dc->dev->info.dpLogPixelsY);
}

/**
 * @brief GetAspectRatioFilterEx: the same into a SIZE. @return FALSE for a bad DC
 */
BOOL GDIAPI GetAspectRatioFilterEx(HDC hdc, POINT __far *sz)        /* GDI.486 */
{
    DWORD v = GetAspectRatioFilter(hdc);
    if (!dc_get(hdc) || !sz)
        return FALSE;
    sz->x = (int)LOWORD(v);
    sz->y = (int)HIWORD(v);
    return TRUE;
}
