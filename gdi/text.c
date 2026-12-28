/*
 * text.c - TextOut, ExtTextOut, extents and metrics.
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
#define TA_CENTER 6
#define TA_BOTTOM 8
#define TA_BASELINE 24
#define ETO_OPAQUE 2
#define ETO_CLIPPED 4

/* device widths and heights in logical units (GD5 on 3.1: positive) */
static int log_x(LPDC dc, int v)
{
    if (dc->mapMode != 1)
        v = mul_div(v, dc->wndExt.x, dc->vpExt.x);
    return v < 0 ? -v : v;
}

static int log_y(LPDC dc, int v)
{
    if (dc->mapMode != 1)
        v = mul_div(v, dc->wndExt.y, dc->vpExt.y);
    return v < 0 ? -v : v;
}

/* the driver's extent of the text (with the caller's device widths, as
   3.1 asks it for ExtTextOut's: GD1's log of GD10); the justification
   error term (DRAWMODE BreakErr) as it was before (GD8, GD1's log on 3.1:
   only output moves it on; GetTextExtent and the extents TextOut takes
   leave it) */
static DWORD drv_extent_w(LPDC dc, LPCSTR s, int n, short __far *widths)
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

static DWORD drv_extent(LPDC dc, LPCSTR s, int n)
{
    return drv_extent_w(dc, s, n, 0);
}

/* the italic overhang of the DC's realized font (0: not simulated) */
static int italic_overhang(LPDC dc)
{
    LPFONT f = dc_font(dc);
    TEXTXFORM tx;
    if (!f || font_vector(f))           /* (vec_extent's has it) */
        return 0;
    font_xform(dc, f, &tx);
    return font_italic_overhang(f->fi, &tx);
}

DWORD GDIAPI GetTextExtent(HDC hdc, LPCSTR s, int n)               /* GDI.91 */
{
    LPDC dc = dc_get(hdc);
    DWORD e;
    int w, h;
    if (!dc || n <= 0 || !s)
        return 0;
    font_realize(dc);
    dc = dc_get(hdc);
    e = drv_extent(dc, s, n);
    /* GD10 on 3.1: a simulated italic's extent has its overhang */
    w = LOWORD(e) + italic_overhang(dc);
    h = HIWORD(e);
    if (dc->mapMode != 1 && !font_vector(dc_font(dc))) {
        w = mul_div(w, dc->wndExt.x, dc->vpExt.x);
        h = mul_div(h, dc->wndExt.y, dc->vpExt.y);
        if (w < 0) w = -w;
        if (h < 0) h = -h;
    }
    return MAKELONG(w, h);
}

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

/* one row of an underline or strike-out: an OS_POLYLINE of two points
   (the end point not drawn) with the clip rectangle its box (GD1's log
   on 3.1), cut to the ETO_CLIPPED rectangle */
static void text_hline(LPDC dc, LPVOID pen, int x0, int x1, int y, const RECT *cr)
{
    DRVOUTPUT fn = (DRVOUTPUT)dc->dev->fn[DRV_OUTPUT];
    LPRGN rao = dc_rao(dc);
    POINT pt[2];
    RECT box;
    WORD k;
    DRAWMODE dm = dc->dm;
    dm.Rop2 = 13;                       /* R2_COPYPEN, whatever the DC's (GD10) */
    if (cr) {
        if (y < cr->top || y >= cr->bottom)
            return;
        if (x0 < cr->left)
            x0 = cr->left;
        if (x1 > cr->right)
            x1 = cr->right;
    }
    if (x0 >= x1)
        return;
    pt[0].x = x0;
    pt[0].y = y;
    pt[1].x = x1;
    pt[1].y = y;
    box.left = x0;
    box.top = y;
    box.right = x1 + 1;
    box.bottom = y + 1;
    if (cr && box.right > cr->right)
        box.right = cr->right;
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (c.left < box.left) c.left = box.left;
        if (c.top < box.top) c.top = box.top;
        if (c.right > box.right) c.right = box.right;
        if (c.bottom > box.bottom) c.bottom = box.bottom;
        if (c.left >= c.right || c.top >= c.bottom)
            continue;
        fn(dc->lpPDevice, OS_POLYLINE, 2, pt, pen, 0, &dm, &c);
        rao = rgn_ptr(dc->hRao);
    }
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
   tables put them (GD19, "shape"; tt_info): line_rows. */
static void line_rows(LPDC dc, int strike, int *top, int *t)
{
    LPFONT f = dc_font(dc);
    LPFONTINFO fi = f->fi;
    int h = fi->dfPixHeight;
    if (f->tt && f->uthick) {
        *t = strike ? f->sthick : f->uthick;
        if (*t < 1)
            *t = 1;
        *top = fi->dfAscent - (strike ? f->spos : f->upos);
        return;
    }
    *t = h / 12;
    if (*t < 1)
        *t = 1;
    if (strike)
        *top = (2 * fi->dfAscent + fi->dfInternalLeading) / 3 - *t / 2;
    else {
        *top = fi->dfAscent + 1;
        if (*top + *t > h)
            *top = h - *t;
    }
}

static void text_lines(HDC hdc, int x, int y, int lw, int io, const TEXTXFORM *tx,
                       const RECT *cr)
{
    LPDC dc = dc_get(hdc);
    LPFONTINFO fi = dc_font(dc)->fi;
    DRVREALIZE rz = (DRVREALIZE)dc->dev->fn[DRV_REALIZEOBJECT];
    int h = fi->dfPixHeight, t, pass, top, x0, r;
    LOGPEN lp;
    WORD size;
    XP xpen;
    lp.lopnStyle = 0;
    lp.lopnWidth.x = 0;
    lp.lopnWidth.y = 0;
    lp.lopnColor = dev_rgb(dc, dc->dm.LTextColor);
    size = LOWORD(rz(dc->lpPDevice, OBJ_PEN, &lp, 0, 0));
    if (!size || size == 0xFFFF || !(xpen = xalloc(size)))
        return;
    dc = dc_get(hdc);
    rz(dc->lpPDevice, OBJ_PEN, &lp, xptr(xpen), xptr(xpen));
    for (pass = 0; pass < 2; pass++) {
        if (!(tx->txfAccelerator & (pass ? 0x1000 : 0x0800)))
            continue;
        line_rows(dc, pass, &top, &t);
        x0 = x + (io ? (h - top) / 2 : 0);
        for (r = 0; r < t; r++)
            text_hline(dc, xptr(xpen), x0, x0 + lw, y + top + r, cr);
    }
    xfree(xpen);
}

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

/**
 * @brief ExtTextOut with a TrueType font whose lfEscapement is not 0 (GD19,
 *        "turn"): the text along a line at that angle about the point it is
 *        aligned on, its cell's background when the DC's is OPAQUE;
 *        ETO_OPAQUE's rectangle is filled as it lies, ETO_CLIPPED does not
 *        cut the text. Raster fonts are not turned. Underline and strike-out
 *        along the line (UNVERIFIED: their place).
 * @param hdc the DC, its font realized
 * @param x   the reference point on the surface
 * @param y
 * @param s   the text, n characters
 * @param n   at least 1
 * @param dx  device widths, or NULL
 */
static void text_turned(HDC hdc, int x, int y, LPCSTR s, int n, short __far *dx, const TEXTXFORM *tx)
{
    LPDC dc = dc_get(hdc);
    LPFONTINFO fi = dc_font(dc)->fi;
    int esc = ((LPFONTOBJ)obj_sel(dc->hFont, FONT_MAGIC))->lf.lfEscapement;
    long sn = text_sine(esc), cs = text_sine(esc + 900);
    int w, ox = 0, oy = fi->dfAscent, i, asc = fi->dfAscent, desc = fi->dfPixHeight - fi->dfAscent;
    XP xpos = xalloc((n + 1) * sizeof(int));
    int __far *pos;
    SPANS sp;
    POINT q[4];
    if (!xpos)
        return;
    pos = xptr(xpos);
    pos[0] = 0;
    for (i = 1; i <= n; i++) {
        DWORD e = drv_extent_w(dc, s, i, dx);
        pos = xptr(xpos);
        pos[i] = LOWORD(e);
        if (dx && i < n)                /* (the driver's last width is the character's own) */
            pos[i] = pos[i - 1] + dx[i - 1];
    }
    w = pos[n];
    if ((dc->textAlign & TA_CENTER) == TA_CENTER)
        ox = -(w / 2);
    else if ((dc->textAlign & TA_CENTER) == TA_RIGHT)
        ox = -w;
    if ((dc->textAlign & TA_BASELINE) == TA_BASELINE)
        oy = 0;
    else if (dc->textAlign & TA_BOTTOM)
        oy = -desc;
    x += turned(ox, cs) + turned(oy, sn);
    y += turned(oy, cs) - turned(ox, sn);
    /* a box from a to b above the baseline, from 0 to w along it */
#define BOX(a, b)                                                                       \
    (q[0].x = x - turned(a, sn), q[0].y = y - turned(a, cs),                            \
     q[1].x = q[0].x + turned(w, cs), q[1].y = q[0].y - turned(w, sn),                  \
     q[3].x = x - turned(b, sn), q[3].y = y - turned(b, cs),                            \
     q[2].x = q[3].x + turned(w, cs), q[2].y = q[3].y - turned(w, sn))
    if (dc->dm.bkMode == 2) {
        spans_begin(&sp, dc, 0);
        BOX(asc, -desc);
        if (spans_color(&sp, dc->dm.LbkColor))
            fill_polygon(&sp, q, 4, 1);
        spans_end(&sp);
        dc = dc_get(hdc);
    }
    spans_begin(&sp, dc, 0);
    if (spans_color(&sp, dc->dm.LTextColor)) {
        int t, top;
        tt_turned(&sp, dc->xFont, x, y, s, n, (int __far *)xptr(xpos), cs, sn);
        for (i = 0; i < 2; i++) {
            if (!(tx->txfAccelerator & (i ? 0x1000 : 0x0800)))
                continue;
            line_rows(dc, i, &top, &t);
            BOX(asc - top, asc - top - t);
            fill_polygon(&sp, q, 4, 1);
        }
    }
    spans_end(&sp);
    dc = dc_get(hdc);
    if ((dc->textAlign & TA_UPDATECP) && (dc->textAlign & TA_CENTER) <= TA_RIGHT) {
        int cx = turned(w, cs), cy = -turned(w, sn);
        if (dc->mapMode != 1) {
            cx = mul_div(cx, dc->wndExt.x, dc->vpExt.x);
            cy = mul_div(cy, dc->wndExt.y, dc->vpExt.y);
        }
        if ((dc->textAlign & TA_CENTER) == TA_RIGHT)
            cx = -cx, cy = -cy;
        dc->cur.x += cx;
        dc->cur.y += cy;
    }
    xfree(xpos);
}

BOOL GDIAPI ExtTextOut(HDC hdc, int x, int y, WORD opt, const RECT __far *rc,
                       LPCSTR s, int n, const short __far *dx)    /* GDI.351 */
{
    LPDC dc = dc_draw(hdc);
    LPFONTINFO fi;
    DRVEXTTEXTOUT fn;
    int p[4];
    RECT orc, clip;
    LPRGN rao;
    WORD k, nrects;
    short __far *ddx = 0;
    XP xdx = 0;
    TEXTXFORM tx;
    int tw, lw, io, turn, rx, ry, rn;
    BOOL vec;
    MF_DRAW(mf_exttext(mf, x, y, opt, rc, s, n, dx))
    if (!dc)
        return FALSE;
    if (!font_realize(dc))
        return FALSE;
    dc = dc_get(hdc);
    if (n > 0 && s) {
        /* TrueType: the glyphs not drawn yet; else a scaled copy's bits,
           the first time (FALSE: no memory for them) */
        if (font_vector(dc_font(dc)) || (dc_font(dc)->tt && dc_font(dc)->sy == 2))
            ;                           /* (turned: each glyph as it is drawn) */
        else if (!(dc_font(dc)->tt ? tt_glyphs(dc->xFont, s, n) : font_bits(dc_font(dc))))
            return FALSE;
        dc = dc_get(hdc);
    }
    fi = dc_font(dc)->fi;
    font_xform(dc, dc_font(dc), &tx);
    fn = (DRVEXTTEXTOUT)dc->dev->fn[DRV_EXTTEXTOUT];
    io = font_italic_overhang(fi, &tx);
    if (n < 0 || !s)
        n = 0;
    if (dx && n) {
        if (dc->mapMode == 1)
            ddx = (short __far *)dx;    /* MM_TEXT: the caller's widths as they are */
        else {
            int i;
            xdx = xalloc(n * 2);
            if (xdx) {
                ddx = xptr(xdx);
                for (i = 0; i < n; i++)
                    ddx[i] = dc_scale_x(dc, dx[i]);
            }
            dc = dc_get(hdc);
        }
    }
    if (dc->textAlign & TA_UPDATECP) {
        x = dc->cur.x;
        y = dc->cur.y;
    }
    p[0] = x;
    p[1] = y;
    dc_lp_to_sp(dc, p, 1);
    x = p[0];
    y = p[1];
    vec = font_vector(dc_font(dc));
    turn = vec || (n > 0 && (dc_font(dc)->tt && dc_font(dc)->sy == 2));
    rx = x;
    ry = y;
    rn = n;
    if (turn)                           /* (below, only ETO_OPAQUE's rectangle) */
        n = 0;
    /* the width: the driver's extent (GD1's log of GD10 on 3.1: with
       the caller's widths, if any), which the underline and strike-out
       take, and the simulated italic's overhang beyond it */
    lw = n > 0 ? LOWORD(drv_extent_w(dc, s, n, xdx ? (short __far *)xptr(xdx) : ddx)) : 0;
    tw = n > 0 ? lw + io : 0;
    if ((dc->textAlign & TA_CENTER) == TA_CENTER)
        x -= tw / 2;
    else if ((dc->textAlign & TA_CENTER) == TA_RIGHT)
        x -= tw;                        /* (4 alone is TA_LEFT: GD19, "text") */
    if ((dc->textAlign & TA_BASELINE) == TA_BASELINE)
        y -= fi->dfAscent;
    else if (dc->textAlign & TA_BOTTOM)
        y -= fi->dfPixHeight;
    if (rc && (opt & (ETO_OPAQUE | ETO_CLIPPED))) {
        p[0] = rc->left;
        p[1] = rc->top;
        p[2] = rc->right;
        p[3] = rc->bottom;
        dc_lp_to_sp(dc, p, 2);
        orc.left = min(p[0], p[2]);
        orc.right = max(p[0], p[2]);
        orc.top = min(p[1], p[3]);
        orc.bottom = max(p[1], p[3]);
    } else
        opt &= ~(ETO_OPAQUE | ETO_CLIPPED);
    rao = dc_rao(dc);
    nrects = vec || (turn && !(opt & ETO_OPAQUE)) ? 0 : rao->n;
    for (k = 0; k < nrects; k++) {
        rao = rgn_ptr(dc->hRao);
        clip = nrects == 1 ? rao->box : rao->r[k];
        if (!io || !n) {
            fn(dc->lpPDevice, x, y, &clip, s, n, fi, &dc->dm, &tx,
               xdx ? (short __far *)xptr(xdx) : ddx, opt ? &orc : 0, opt);
            continue;
        }
        /* italic (GD10, GD1's log on 3.1): the text again for each band
           of two rows from the top, each one pixel left of the one
           above, the top band moved right by the overhang and the bottom
           one not at all; each band's clip rectangle is its rows (the
           first band's from the clip's top, the last's to its bottom, so
           that the opaque rectangle, passed every time, is filled) */
        {
            int nb = (fi->dfPixHeight + 1) / 2, b;
            for (b = 0; b < nb; b++) {
                RECT bc = clip;
                if (b > 0 && bc.top < y + 2 * b)
                    bc.top = y + 2 * b;
                if (b < nb - 1 && bc.bottom > y + 2 * b + 2)
                    bc.bottom = y + 2 * b + 2;
                if (bc.top >= bc.bottom)
                    continue;
                fn(dc->lpPDevice, x + io - b, y, &bc, s, n, fi, &dc->dm, &tx,
                   xdx ? (short __far *)xptr(xdx) : ddx, opt ? &orc : 0, opt);
            }
        }
    }
    if (turn && vec)
        vec_text(hdc, rx, ry, opt, &orc, s, rn, rn ? dx : 0, &tx);
    else if (turn)
        text_turned(hdc, rx, ry, s, rn, xdx ? (short __far *)xptr(xdx) : ddx, &tx);
    if (n && (tx.txfAccelerator & 0x1800))
        text_lines(hdc, x, y, lw, io, &tx, (opt & ETO_CLIPPED) ? &orc : (RECT *)0);
    dc = dc_get(hdc);
    if (n && !dx && dc->dm.BreakCount > 0) {
        /* GD8 (GD1's log) on 3.1: the next output goes on with the
           justification's error term where this text left it, one
           BreakRem off per break character, BreakCount back on when it
           reaches 0 or less (the driver keeps its own term); with dx
           widths, which take no justification, left (UNVERIFIED) */
        BYTE brk = (BYTE)(fi->dfBreakChar + fi->dfFirstChar);
        int i;
        for (i = 0; i < n; i++)
            if ((BYTE)s[i] == brk) {
                dc->dm.BreakErr -= dc->dm.BreakRem;
                if (dc->dm.BreakErr <= 0)
                    dc->dm.BreakErr += dc->dm.BreakCount;
            }
    }
    if (n) {
        dc_update_bounds(dc, x, y, x + tw, y + fi->dfPixHeight);
        /* GD5 on 3.1: the position moves by the text's width (with dx,
           the widths before the last character and its own), to the
           left for TA_RIGHT, not at all for TA_CENTER */
        if (dc->textAlign & TA_UPDATECP) {
            int lw = mul_div(tw, dc->wndExt.x, dc->vpExt.x);
            if ((dc->textAlign & TA_CENTER) == TA_RIGHT)
                dc->cur.x -= lw;
            else if (!(dc->textAlign & TA_CENTER))
                dc->cur.x += lw;
        }
    }
    if (opt & ETO_OPAQUE)
        dc_update_bounds(dc, orc.left, orc.top, orc.right, orc.bottom);
    xfree(xdx);
    return TRUE;
}

BOOL GDIAPI TextOut(HDC hdc, int x, int y, LPCSTR s, int n)        /* GDI.33 */
{
    MF_DRAW(mf_text(mf, x, y, s, n))
    if (!hdc)
        return FALSE;                   /* observed (US50) */
    if (n <= 0)
        return TRUE;
    return ExtTextOut(hdc, x, y, 0, 0, s, n, 0);
}

BOOL GDIAPI GetTextMetrics(HDC hdc, TEXTMETRIC __far *tm)          /* GDI.93 */
{
    LPDC dc = dc_get(hdc);
    LPFONTINFO fi;
    TEXTXFORM tx;
    if (!dc || !tm || !font_realize(dc))
        return FALSE;
    dc = dc_get(hdc);
    fi = dc_font(dc)->fi;
    font_xform(dc, dc_font(dc), &tx);
    tm->tmHeight = fi->dfPixHeight;
    tm->tmAscent = fi->dfAscent;
    tm->tmDescent = font_vector(dc_font(dc)) ? vec_descent(dc_font(dc)) : fi->dfPixHeight - fi->dfAscent;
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
    if (tx.txfAccelerator & 0x0200) {
        int add = font_vector(dc_font(dc)) ? vec_bold(dc_font(dc)) : 1;
        tm->tmWeight = tx.txfWeight;
        tm->tmAveCharWidth += add;
        tm->tmMaxCharWidth += add;
    }
    /* GD11 on 3.1: X is dfVertRes and Y dfHorizRes (ROMAN.FON's 2 and 3
       give 2 and 3; a font scaled 2 across, dfHorizRes 192, gives 96 and
       192) */
    tm->tmDigitizedAspectX = fi->dfVertRes;
    tm->tmDigitizedAspectY = fi->dfHorizRes;
    if (!font_vector(dc_font(dc)))      /* (a vector font's are) */
        tm_logical(dc, tm);
    return TRUE;
}

/* GD5 on 3.1 (MM_LOMETRIC, anisotropic 2:1): a TEXTMETRIC's heights and
   widths in logical units, the descent what the ascent leaves (also
   font enumeration's, GD14) */
void tm_logical(LPDC dc, TEXTMETRIC __far *tm)
{
    if (dc->mapMode == 1)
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

BOOL GDIAPI GetCharWidth(HDC hdc, WORD first, WORD last, short __far *buf) /* GDI.350 */
{
    LPDC dc = dc_get(hdc);
    DRVGETCHARWIDTH fn;
    TEXTXFORM tx;
    if (!dc || !buf || !font_realize(dc) || last < first)
        return FALSE;
    dc = dc_get(hdc);
    font_xform(dc, dc_font(dc), &tx);
    fn = (DRVGETCHARWIDTH)dc->dev->fn[DRV_GETCHARWIDTH];
    if (font_vector(dc_font(dc)))
        vec_widths(dc, first, last, buf);
    else if (!fn || !fn(dc->lpPDevice, buf, first, last, dc_font(dc)->fi, &dc->dm, &tx))
        return FALSE;
    if (!font_vector(dc_font(dc))) {
        /* GD10 on 3.1: a simulated italic's widths have its overhang */
        int io = font_italic_overhang(dc_font(dc)->fi, &tx);
        DWORD i, n = (DWORD)last - first + 1;      /* (0 to FFFFh: no wrap) */
        if (io)
            for (i = 0; i < n; i++)
                buf[i] += io;
    }
    if (dc->mapMode != 1 && !font_vector(dc_font(dc))) {    /* logical units (GD5 on 3.1) */
        DWORD i, n = (DWORD)last - first + 1;
        dc = dc_get(hdc);
        for (i = 0; i < n; i++)
            buf[i] = log_x(dc, buf[i]);
    }
    return TRUE;
}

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
    if (!dc || !(dc->mapperFlags & 1))
        return 0;
    return MAKELONG(dc->dev->info.dpLogPixelsX, dc->dev->info.dpLogPixelsY);
}

BOOL GDIAPI GetAspectRatioFilterEx(HDC hdc, POINT __far *sz)        /* GDI.486 */
{
    DWORD v = GetAspectRatioFilter(hdc);
    if (!dc_get(hdc) || !sz)
        return FALSE;
    sz->x = (int)LOWORD(v);
    sz->y = (int)HIWORD(v);
    return TRUE;
}
