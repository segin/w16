/**
 * @file vector.c
 * @brief Vector fonts (Roman, Script, Modern): sizes, widths, and text drawn
 *        as lines (ARCHITECTURE.md 11.18; probe GD21).
 *
 * A vector font's .FNT has, for each character, a list of pen movements in
 * place of a bitmap. GDI makes any size of it and draws it itself: every
 * stroke is a polyline one dot wide in the text colour, copied whatever the
 * DC's ROP2 is. The display driver sees lines only.
 *
 * A size is an entry of its own among the scaled copies (font.c
 * font_scaled): ppem is its cell height, xppem its average width, and its
 * block a FONTINFO with that size's metrics. The strokes stay in the base
 * font's resource.
 *
 * All of it is in logical units, unlike the other fonts: a size is the
 * LOGFONT's own whatever the mapping mode, and only the finished points of a
 * text are turned into device dots (GD21, "vtext").
 */
#include "gdi.h"

#define TA_UPDATECP 1
#define TA_RIGHT 2
#define TA_CENTER 6
#define TA_BOTTOM 8
#define TA_BASELINE 24
#define ETO_OPAQUE 2
#define ETO_CLIPPED 4
#define PF_VECTOR 1
#define TMPF_VECTOR 2

/** The most points a stroke is drawn with in one call. */
#define VEC_POINTS 16
/** A .FNT file's header before its FONTINFO. */
#define FNT_HEAD 0x42

/** @brief Whether a font is a vector font of GDI's. */
BOOL font_vector(LPFONT f)
{
    return f && (f->type & PF_VECTOR) && !f->tt && !f->dev;
}

/** @brief a * b / c to the nearest whole number, a half away from 0. */
static int scale(int a, int b, int c)
{
    return c ? mul_div(a, b, c) : a;
}

/** @brief A 16.16 number to the nearest whole one, a half away from 0. */
static int whole(long v)
{
    return v < 0 ? -(int)((-v + 0x8000L) >> 16) : (int)((v + 0x8000L) >> 16);
}

/** @brief A whole number times a 16.16 one of at most 1, to the nearest. */
static int part(int v, long s)
{
    return whole((long)v * s);
}

/**
 * @brief The row, below the cell's top, of a size's underline or strike-out:
 *        one line of one dot; an underline is at most just below the cell.
 */
static int vec_line_row(LPFONT f, int strike)
{
    LPFONTINFO fi = f->fi;
    if (strike)
        return (2 * fi->dfAscent + fi->dfInternalLeading) / 3;
    strike = fi->dfAscent + max(fi->dfExternalLeading, 2);
    return min(strike, fi->dfPixHeight);
}

/**
 * @brief The size of a vector font a request asks for.
 * @param f     the font
 * @param h     lfHeight, not 0: a cell height, or below 0 a
 *              character height
 * @param w     lfWidth, or 0
 * @param dc    the DC (its dots' shape)
 * @param width receives the average width
 * @return the cell height
 */
int vec_size(LPFONT f, int h, int w, LPDC dc, WORD __far *width)
{
    int ch = f->height - f->il, dh = h < 0 ? scale(-h, f->height, ch < 1 ? 1 : ch) : h;
    long aw;
    if (dh < 1)
        dh = 1;
    if (w)
        aw = w < 0 ? -w : w;
    else {
        /* as wide as the height means on the device: the fonts are made
           for dots three across to two down; rounded down */
        LPFONTINFO bf = font_base_info(f);
        long vr = bf && bf->dfVertRes > 0 ? bf->dfVertRes : 1;
        long hr = bf && bf->dfHorizRes > 0 ? bf->dfHorizRes : 1;
        aw = (long)f->avgWidth * dh / hr * vr;
        if ((long)f->avgWidth * dh < 0x7FFFFFFFL / vr)
            aw = (long)f->avgWidth * dh * vr / (hr * f->height);
        else
            aw /= f->height;
        if (dc->dev->info.dpLogPixelsX != dc->dev->info.dpLogPixelsY)
            aw = scale((int)aw, dc->dev->info.dpLogPixelsX, dc->dev->info.dpLogPixelsY);
    }
    *width = (WORD)(aw < 1 ? 1 : aw > 0x7FFF ? 0x7FFF : aw);
    return dh;
}

/**
 * @brief The FONTINFO of a size: the base font's with its metrics scaled,
 *        each on its own (the descent too: GetTextMetrics takes it from
 *        there and not from the height).
 * @param xs the size's entry (font_scaled)
 * @param bf the base font's
 * @return it, locked, or NULL without memory
 */
LPFONTINFO vec_info(XP xs, LPFONTINFO bf)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE,
                            FNT_HEAD + sizeof(FONTINFOP) + LF_FACESIZE);
    LPFONT s = xptr(xs);
    LPFONTINFO fi;
    BYTE __far *q = h ? GlobalLock(h) : 0;
    int height = bf->dfPixHeight, dh = s->ppem, aw = s->xppem;
    if (!q) {
        if (h)
            GlobalFree(h);
        return 0;
    }
    s->hMem = h;
    fi = (LPFONTINFO)(q + FNT_HEAD);
    *fi = *bf;
    fi->dfPixHeight = dh;
    fi->dfAscent = scale(bf->dfAscent, dh, height);
    fi->dfInternalLeading = scale(bf->dfInternalLeading, dh, height);
    fi->dfExternalLeading = scale(bf->dfExternalLeading, dh, height);
    fi->dfMaxWidth = scale(bf->dfMaxWidth, aw, bf->dfAvgWidth);
    fi->dfAvgWidth = aw;
    fi->dfPitchAndFamily |= TMPF_VECTOR;
    fi->dfDevice = 0;
    fi->dfFace = FNT_HEAD + sizeof(FONTINFOP);
    mem_copy(q + (WORD)fi->dfFace, s->face, LF_FACESIZE - 1);
    return fi;
}

/** @brief The descent of a size: scaled by itself. */
int vec_descent(LPFONT f)
{
    LPFONTINFO bf = font_base_info(f);
    return bf ? scale(bf->dfPixHeight - bf->dfAscent, f->ppem, bf->dfPixHeight) : 0;
}

/**
 * @brief A character's entry in the base font.
 * @param bf    the base font's FONTINFO
 * @param c     the character
 * @param from  receives its strokes, or NULL
 * @param to    receives their end
 * @return its width in the font's own units
 */
static int vec_char(LPFONTINFO bf, BYTE c, const BYTE __far **from, const BYTE __far **to)
{
    BYTE __far *base = (BYTE __far *)bf - FNT_HEAD;
    /* the table follows the header: a file of version 1.0 has no
       dfReserved, and its header is a byte shorter */
    BYTE __far *t = base + (*(WORD __far *)base < 0x200 ? 0x75 : 0x76);
    WORD i, a, b, w;
    if (c < bf->dfFirstChar || c > bf->dfLastChar)
        c = bf->dfFirstChar + bf->dfDefaultChar;
    i = c - bf->dfFirstChar;
    if (bf->dfPixWidth) {               /* fixed pitch: offsets only */
        a = *(WORD __far *)(t + i * 2);
        b = *(WORD __far *)(t + i * 2 + 2);
        w = bf->dfPixWidth;
    } else {
        a = *(WORD __far *)(t + i * 4);
        w = *(WORD __far *)(t + i * 4 + 2);
        b = *(WORD __far *)(t + i * 4 + 4);
    }
    if (from) {
        DWORD size = *(DWORD __far *)(base + 2);
        if (b < a || bf->dfBitsOffset + b > size)
            b = a;                      /* (a malformed file: no strokes) */
        *from = base + (WORD)bf->dfBitsOffset + a;
        *to = base + (WORD)bf->dfBitsOffset + b;
    }
    return w;
}

/**
 * @brief A distance in logical units in device dots: the characters stay
 *        upright and are not mirrored where an axis runs the other way.
 * @param v   the distance
 * @param vp  the axis' viewport extent
 * @param wnd its window extent
 * @param dc  the DC
 */
static int dots(int v, int vp, int wnd, LPDC dc)
{
    if (dc->mapMode == MM_TEXT)
        return v;
    return scale(v, vp < 0 ? -vp : vp, wnd < 0 ? -wnd : wnd);
}

/** @brief A character's width at a size (0 for narrow ones at tiny sizes); without emboldening. */
static int vec_width(LPFONT f, LPFONTINFO bf, BYTE c)
{
    return scale(vec_char(bf, c, 0, 0), f->xppem, bf->dfAvgWidth);
}

/**
 * @brief How far apart bold's two drawings are: a unit of the font (GD21,
 *        "vbold").
 * @param f the size
 * @return the distance, as tmOverhang has it: 0 for a small size. Widths and
 *         the drawing take at least 1
 */
int vec_bold(LPFONT f)
{
    LPFONTINFO bf = font_base_info(f);
    return bf ? scale(1, f->xppem, bf->dfAvgWidth) : 0;
}

/** @brief The DC's escapement or orientation, 0 to 3599. */
static int vec_angle(LPDC dc, BOOL orient)
{
    LPFONTOBJ fo = obj_sel(dc->hFont, FONT_MAGIC);
    int a = fo ? (orient ? fo->lf.lfOrientation : fo->lf.lfEscapement) % 3600 : 0;
    return a < 0 ? a + 3600 : a;
}

/**
 * @brief How many quarter turns the characters stand from the line: the
 *        orientation counts to the nearest quarter turn from the escapement
 *        only, half way to the next (GD21, "vturn").
 * @return 0 to 3; at 1 and 3 the text goes on by the characters' height
 */
static int vec_quarter(LPDC dc)
{
    int d = vec_angle(dc, TRUE) - vec_angle(dc, FALSE) + 450;
    if (d < 0)
        d += 3600;
    return d / 900 % 4;
}

/** @brief The size of a w by h box's own box when it is turned by an angle. */
static void vec_box(int a, int __far *w, int __far *h)
{
    long s = text_sine(a), c = text_sine(a + 900);
    int w0 = *w, h0 = *h;
    if (s < 0)
        s = -s;
    if (c < 0)
        c = -c;
    *w = part(w0, c) + part(h0, s);
    *h = part(w0, s) + part(h0, c);
}

/**
 * @brief Where each character of a text starts along its line.
 * @param dc  the DC, its font realized
 * @param s   the text
 * @param n   its length
 * @param dx  widths, or NULL
 * @param pos receives n + 1 positions, or NULL
 * @return the text's length, without overhangs
 */
static int vec_line(LPDC dc, LPCSTR s, int n, const short __far *dx, int __far *pos)
{
    LPFONT f = dc_font(dc);
    LPFONTINFO bf = font_base_info(f);
    BYTE brk = (BYTE)(bf->dfFirstChar + bf->dfBreakChar);
    BOOL across = vec_quarter(dc) & 1;
    int i, at = 0, err = dc->dm.BreakErr;
    for (i = 0; i < n; i++) {
        BYTE c = (BYTE)s[i];
        if (pos)
            pos[i] = at;
        if (dx && i < n - 1) {
            at += dx[i];
            continue;
        }
        at += across ? f->fi->dfPixHeight : vec_width(f, bf, c);
        if (dx)
            continue;
        at += dc->dm.CharExtra;
        if (c == brk && dc->dm.BreakCount > 0) {
            at += dc->dm.BreakExtra;
            err -= dc->dm.BreakRem;
            if (err <= 0) {
                at++;
                err += dc->dm.BreakCount;
            }
        }
    }
    if (pos)
        pos[n] = at;
    return at;
}

/** @brief The height of a line of characters across it: the widest one's width. */
static int vec_highest(LPFONT f, LPCSTR s, int n)
{
    LPFONTINFO bf = font_base_info(f);
    int i, c, h = 0;
    for (i = 0; i < n; i++)
        if ((c = vec_width(f, bf, (BYTE)s[i])) > h)
            h = c;
    return h;
}

/**
 * @brief GetTextExtent of a vector font: the box around the turned text.
 * @param dc the DC, its font realized
 * @param s  the text, n characters
 * @param n  at least 1
 * @return width and height in logical units, packed as a driver's ExtTextOut
 */
DWORD vec_extent(LPDC dc, LPCSTR s, int n)
{
    LPFONT f = dc_font(dc);
    TEXTXFORM tx;
    int w = vec_line(dc, s, n, 0, 0), h = f->fi->dfPixHeight;
    font_xform(dc, f, &tx);
    if (vec_quarter(dc) & 1)
        h = vec_highest(f, s, n);
    w += tx.txfOverhang;
    if ((tx.txfAccelerator & TXF_BOLD) && !vec_bold(f))
        w++;
    vec_box(vec_angle(dc, FALSE), &w, &h);
    return MAKELONG(w, h);
}

/**
 * @brief GetCharWidth of a vector font: each character's own extent.
 * @param dc    the DC, its font realized
 * @param first the characters
 * @param last  ...
 * @param buf   receives the widths in logical units
 */
void vec_widths(LPDC dc, WORD first, WORD last, short __far *buf)
{
    WORD i = first;
    for (;;) {
        char c = (char)i;
        *buf++ = LOWORD(vec_extent(dc, &c, 1));
        if (i++ == last)
            break;
    }
}

/** What the strokes of a text are drawn with. */
typedef struct {
    LPDC dc;
    LPVOID pen;
    DRAWMODE dm;
    const RECT *clip;                   /* ETO_CLIPPED's rectangle, or NULL */
    int w, h, uw, uh;                   /* a character of uw by uh units is w by h */
    int last;                           /* the lowest a point goes */
    BOOL ital;                          /* slanted: a dot to the right every two rows up */
    long s, c;                          /* the characters' angle */
    int x0, y0;                         /* the text's reference point on the surface */
    POINT pts[VEC_POINTS];
    int n;
} STROKES;

/** @brief Draws the polyline gathered so far, clipped, and starts anew. */
static void vec_flush(STROKES *k)
{
    RECT box;
    int i, n = k->n;
    k->n = 0;
    if (n < 2)
        return;
    box.left = box.right = k->pts[0].x;
    box.top = box.bottom = k->pts[0].y;
    for (i = 1; i < n; i++) {
        box.left = min(box.left, k->pts[i].x);
        box.right = max(box.right, k->pts[i].x);
        box.top = min(box.top, k->pts[i].y);
        box.bottom = max(box.bottom, k->pts[i].y);
    }
    box.right++;
    box.bottom++;
    dc_update_bounds(k->dc, box.left, box.top, box.right, box.bottom);
    if (!k->clip || rect_cut(&box, k->clip))
        polyline_out(k->dc, k->pts, n, k->pen, &k->dm, &box);
}

/**
 * @brief A point of the polyline, unless it is where the last one is; a full
 *        polyline is drawn and goes on from its end.
 * @param k the strokes
 * @param x the point from the text's reference point, in logical units
 * @param y ...
 */
static void vec_point(STROKES *k, int x, int y)
{
    x = k->x0 + dots(x, k->dc->vpExt.x, k->dc->wndExt.x, k->dc);
    y = k->y0 + dots(y, k->dc->vpExt.y, k->dc->wndExt.y, k->dc);
    if (k->n && k->pts[k->n - 1].x == x && k->pts[k->n - 1].y == y)
        return;
    if (k->n == VEC_POINTS) {
        POINT p = k->pts[VEC_POINTS - 1];
        vec_flush(k);
        k->pts[0] = p;
        k->n = 1;
    }
    k->pts[k->n].x = x;
    k->pts[k->n++].y = y;
}

/**
 * @brief Draws one character.
 * @param k  the strokes' pen and scales
 * @param bf the base font
 * @param c  the character
 * @param x  where its cell's top left corner goes
 * @param y  ...
 */
static void vec_glyph(STROKES *k, LPFONTINFO bf, BYTE c, int x, int y)
{
    const BYTE __far *p, __far *e;
    int gx = 0, gy = 0, px, py;
    vec_char(bf, c, &p, &e);
    k->n = 0;
    while (p + 1 < e) {
        signed char a = (signed char)*p++, b;
        if (a == -128) {                /* the pen up, and where it goes */
            vec_flush(k);
            if (p + 1 >= e)
                break;
            a = (signed char)*p++;
        }
        b = (signed char)*p++;
        gx += a;
        gy += b;
        /* the size first, in whole units, none below the cell (but where
           y goes up: GD21, "vtext"); then the slant, then the angle */
        px = scale(gx, k->w, k->uw);
        py = scale(gy, k->h, k->uh);
        py = min(py, k->last);
        if (k->ital)
            px += (k->h - py) / 2;
        vec_point(k, x + part(px, k->c) + part(py, k->s), y - part(px, k->s) + part(py, k->c));
    }
    vec_flush(k);
}

/* a text on its way */
typedef struct {
    LPCSTR s;
    int n;
    XP xpos;                            /* where each character starts along the line */
    BOOL widths;                        /* ... by the program's widths */
    int x, y;                           /* the first cell's corner from the reference point,
                                           logical units */
    int h;                              /* a cell's height */
    int len;                            /* the line's length without an italic overhang */
    int esc, ori;                       /* the line's angle, the characters' */
    long es, ec;                        /* the line's sine and cosine */
    BOOL bold, ital;
} VTEXT;

/**
 * @brief Fills a four-sided figure with the background colour.
 * @param dc   the DC
 * @param q    its corners on the surface
 * @param clip nothing outside it, or NULL
 */
static void vec_ground(LPDC dc, POINT *q, const RECT *clip)
{
    SPANS sp;
    spans_begin(&sp, dc, 0);
    if (spans_color(&sp, dc->dm.LbkColor)) {
        sp.clip = clip;
        fill_polygon(&sp, q, 4, 1);
    }
    spans_end(&sp);
}

/** @brief Does one axis of the DC's mapping, and only one, run the other way? */
static BOOL vec_mirrored(LPDC dc)
{
    if (dc->mapMode == MM_TEXT)
        return FALSE;
    return ((dc->vpExt.x < 0) != (dc->wndExt.x < 0)) != ((dc->vpExt.y < 0) != (dc->wndExt.y < 0));
}

/**
 * @brief Where the first cell's corner goes from the reference point: along
 *        by the width of the turned text's box, up by the text's own height.
 *        Turned, 3.1 takes the fonts' dots, three across to two down, for
 *        the device's (GD21, "vturn"): the text is not quite where it is
 *        aligned to.
 * @param dc   the DC, its font realized
 * @param t    the text; x and y are set
 * @param dx   the program's widths, or NULL
 * @param over the overhang of the text's box
 */
static void vec_align(LPDC dc, VTEXT *t, const short __far *dx, int over)
{
    LPFONT f = dc_font(dc);
    LPFONTINFO bf = font_base_info(f);
    int across = dc->textAlign & TA_CENTER, ox = 0, oy = 0;
    if (across) {
        int w = vec_line(dc, t->s, t->n, dx, 0) + over, h = t->h;
        if (vec_quarter(dc) & 1)
            h = vec_highest(f, t->s, t->n);
        vec_box(t->esc, &w, &h);
        if (across == TA_CENTER)
            ox = -(w / 2);
        else if (across == TA_RIGHT)
            ox = -w;
    }
    if ((dc->textAlign & TA_BASELINE) == TA_BASELINE)
        oy = -f->fi->dfAscent;
    else if (dc->textAlign & TA_BOTTOM)
        oy = -t->h;
    t->x = part(ox, t->ec) + part(scale(oy, bf->dfHorizRes, bf->dfVertRes), t->es);
    t->y = part(oy, t->ec) - part(scale(ox, bf->dfVertRes, bf->dfHorizRes), t->es);
}

/**
 * @brief Fills the cells' background.
 * @param dc   the DC
 * @param t    the text
 * @param k    its place on the surface, and what it is cut to
 * @param w    the cells' width together
 */
static void vec_cells(LPDC dc, const VTEXT *t, const STROKES *k, int w)
{
    POINT q[4];
    int i;
    for (i = 0; i < 4; i++) {
        int a = i == 1 || i == 2 ? w : 0, b = i >= 2 ? t->h : 0;
        q[i].x = k->x0 + dots(t->x + part(a, t->ec) + part(b, t->es), dc->vpExt.x, dc->wndExt.x, dc);
        q[i].y = k->y0 + dots(t->y - part(a, t->es) + part(b, t->ec), dc->vpExt.y, dc->wndExt.y, dc);
    }
    vec_ground(dc, q, k->clip);
}

/** @brief Draws the text's characters. @param k the strokes, ready @param t the text */
static void vec_chars(STROKES *k, const VTEXT *t)
{
    LPDC dc = k->dc;
    LPFONT f = dc_font(dc);
    LPFONTINFO bf = font_base_info(f);
    BOOL upside = vec_quarter(dc) == 2 && !t->widths;
    int i, pass, twice = t->bold ? max(vec_bold(f), 1) : 0, first = vec_width(f, bf, (BYTE)t->s[0]);
    for (i = 0; i < t->n; i++) {
        BYTE c = (BYTE)t->s[i];
        int at = ((int __far *)xptr(t->xpos))[i], w = vec_width(f, bf, c), x, y;
        if (!w)
            continue;                   /* nothing of a character without a width */
        if (upside)                     /* each is as far on as it is wide itself, not
                                           the one before (GD21, "vturn") */
            at += w - first;
        x = t->x + part(at, t->ec);
        y = t->y - part(at, t->es);
        for (pass = twice; pass >= 0; pass--)   /* bold: again, first to the right */
            vec_glyph(k, bf, c, x + part(pass, k->c), y - part(pass, k->s));
    }
}

/**
 * @brief Draws the underline or strike-out.
 * @param k      the strokes, ready
 * @param t      the text
 * @param strike 0 the underline, 1 the strike-out
 */
static void vec_rule(STROKES *k, const VTEXT *t, int strike)
{
    int row = vec_line_row(dc_font(k->dc), strike);
    int from = t->ital ? (t->h - row + 1) / 2 : 0, to = from + t->len;
    int x = t->x + part(row, t->es), y = t->y + part(row, t->ec);
    k->n = 0;
    vec_point(k, x + part(from, t->ec), y - part(from, t->es));
    vec_point(k, x + part(to, t->ec), y - part(to, t->es));
    vec_flush(k);
}

/**
 * @brief Draws a text's strokes in the text colour.
 * @param hdc the DC
 * @param t   the text
 * @param k   its place on the surface, and what it is cut to
 * @param acc the TEXTXFORM's txfAccelerator
 */
static void vec_draw(HDC hdc, const VTEXT *t, STROKES *k, WORD acc)
{
    LPDC dc = dc_get(hdc);
    LPFONT f;
    LPFONTINFO bf;
    SPANS sp;
    spans_begin(&sp, dc, 0);
    if (spans_color(&sp, dc->dm.LTextColor)) {
        f = dc_font(dc);
        bf = font_base_info(f);
        k->dc = dc;
        k->pen = xptr(sp.xpen);
        k->dm = sp.dm;
        k->w = f->xppem;
        k->h = t->h;
        k->last = dc->mapMode != MM_TEXT && (dc->vpExt.y < 0) != (dc->wndExt.y < 0) ? 0x7FFF
                                                                                    : t->h - 1;
        k->uw = bf->dfAvgWidth;
        k->uh = bf->dfPixHeight;
        k->ital = t->ital;
        k->s = text_sine(t->ori);
        k->c = text_sine(t->ori + 900);
        vec_chars(k, t);
        if (acc & TXF_UNDERLINE)
            vec_rule(k, t, 0);
        if (acc & TXF_STRIKEOUT)
            vec_rule(k, t, 1);
    }
    spans_end(&sp);
}

/**
 * @brief ExtTextOut's text in a vector font: ETO_OPAQUE's rectangle, its
 *        background when the DC's is OPAQUE, the characters, the underline
 *        and strike-out, and with TA_UPDATECP the new position.
 * @param hdc  the DC, its font realized
 * @param x    the reference point on the surface
 * @param y    ...
 * @param opt  ETO_OPAQUE, ETO_CLIPPED
 * @param rc   their rectangle on the surface
 * @param s    the text, n characters
 * @param n    0 or more
 * @param dx   widths in logical units, or NULL
 * @param tx   the font's TEXTXFORM
 */
void vec_text(HDC hdc, int x, int y, WORD opt, const RECT *rc, LPCSTR s, int n, const short __far *dx,
              const TEXTXFORM *tx)
{
    LPDC dc = dc_get(hdc);
    LPFONT f;
    VTEXT t;
    STROKES k;
    int w;
    if (opt & ETO_OPAQUE) {
        POINT q[4];
        q[0].x = q[3].x = rc->left;
        q[1].x = q[2].x = rc->right;
        q[0].y = q[1].y = rc->top;
        q[2].y = q[3].y = rc->bottom;
        vec_ground(dc, q, 0);
    }
    if (n <= 0 || !(t.xpos = xalloc((n + 1) * sizeof(int))))
        return;
    dc = dc_get(hdc);
    f = dc_font(dc);
    t.s = s;
    t.n = n;
    t.widths = dx != 0;
    t.h = f->fi->dfPixHeight;
    t.bold = (tx->txfAccelerator & TXF_BOLD) != 0;
    t.ital = (tx->txfAccelerator & TXF_ITALIC) != 0;
    t.esc = vec_angle(dc, FALSE);
    t.ori = t.esc + 900 * vec_quarter(dc);
    if (vec_mirrored(dc)) {             /* the angles run the other way */
        t.esc = 3600 - t.esc;
        t.ori = 7200 - t.ori;
    }
    t.es = text_sine(t.esc);
    t.ec = text_sine(t.esc + 900);
    t.len = vec_line(dc, s, n, dx, xptr(t.xpos));
    if (t.bold)
        t.len += max(vec_bold(f), 1);
    w = t.len + font_italic_overhang(f->fi, tx);
    vec_align(dc, &t, dx, tx->txfOverhang);
    k.x0 = x;
    k.y0 = y;
    k.clip = opt & ETO_CLIPPED ? rc : (RECT *)0;
    if (dc->dm.bkMode == OPAQUE)
        vec_cells(dc, &t, &k, w);
    vec_draw(hdc, &t, &k, tx->txfAccelerator);
    xfree(t.xpos);
    dc = dc_get(hdc);
    if ((dc->textAlign & TA_UPDATECP) && (dc->textAlign & TA_CENTER) != TA_CENTER) {
        if ((dc->textAlign & TA_CENTER) == TA_RIGHT)
            w = -w;
        dc->cur.x += part(w, t.ec);
        dc->cur.y -= part(w, t.es);
    }
}
