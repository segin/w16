/**
 * @file blt.c
 * @brief BitBlt, PatBlt, StretchBlt, FastWindowFrame, pixels, region
 *        painting.
 *
 * Observed on 3.1 (GD1/GD2 at boot): PatBlt and BitBlt become the
 * driver's BitBlt at screen coordinates (DC origin added), PatBlt with no
 * source device; the dest DC's physical brush and DRAWMODE are passed
 * with every call; a StretchBlt whose source and destination sizes are
 * equal is a BitBlt; FastWindowFrame becomes the driver's FastBorder with
 * the rectangle at screen coordinates and the clipping box. Output is cut
 * into one driver call per rectangle of the composite clip region (the
 * driver's BitBlt has no clip rectangle; DDK).
 */
#include "gdi.h"

/** Does a raster operation use the source? */
#define NEEDS_SRC(rop) ((((rop) >> 2) ^ (rop)) & 0x330000L)
#define RC_BITBLT 0x0001                /* GDIINFO's dpRaster */
#define R2_COPYPEN 13
#define BLACKONWHITE 1                  /* stretch modes */
#define WHITEONBLACK 2
#define NO_COLOR ((COLORREF)-1L)

/* ---- the driver's BitBlt over the clip region ---- */

/* a BitBlt on its way to the driver */
typedef struct {
    LPDC dc;                            /* the destination */
    LPVOID src;                         /* the source's surface, or NULL */
    int x, y, r, b;                     /* the destination on its surface */
    int sx, sy;                         /* the source's corner */
    DWORD rop;
    LPVOID brush;
    DRVBITBLT fn;
    DRAWMODE dm;
} BLT;

/**
 * @brief Is the DC's surface monochrome (a memory DC with a 1-plane, 1-bit
 *        bitmap; the VGA screen is colour)?
 */
static BOOL dc_mono(const DC __far *dc)
{
    LPPBITMAP pb = dc->lpPDevice;
    return (dc->flags & DCF_MEMORY) && pb && pb->bmPlanes == 1 && pb->bmBitsPixel == 1;
}

/** @brief The driver's BitBlt in one rectangle of the composite region. @param k its number */
static void blt_rect(BLT *b, WORD k)
{
    const RECT __far *c = &rgn_ptr(b->dc->hRao)->r[k];
    int l = max(b->x, c->left), t = max(b->y, c->top);
    int r = min(b->r, c->right), bot = min(b->b, c->bottom);
    if (l < r && t < bot)
        b->fn(b->dc->lpPDevice, l, t, b->src, b->sx + (l - b->x), b->sy + (t - b->y), r - l,
              bot - t, b->rop, b->brush, &b->dm);
}

/**
 * @brief A copy within one surface (the screen to itself: USER moving a
 *        window's bits) through several clip rectangles.
 *
 * It must not overwrite pixels a later rectangle still reads: the region's
 * bands (top to bottom, each left to right) are taken bottom up when the
 * bits move down, and a band's rectangles right to left when they move
 * right, as the driver orders the lines and bytes of each call.
 *
 * @param b the BitBlt
 * @param n the region's rectangles
 */
static void blt_move(BLT *b, WORD n)
{
    BOOL up = b->y > b->sy, back = b->x > b->sx;
    WORD done = 0;
    while (done < n) {
        /* the next band, rectangles [s, e) */
        const RECT __far *r = rgn_ptr(b->dc->hRao)->r;
        WORD s, e, k;
        if (up) {
            e = n - done;
            for (s = e - 1; s && r[s - 1].top == r[e - 1].top; s--)
                ;
        } else {
            s = done;
            for (e = s + 1; e < n && r[e].top == r[s].top; e++)
                ;
        }
        done += e - s;
        for (k = 0; k < e - s; k++)
            blt_rect(b, back ? e - 1 - k : s + k);
    }
}

/**
 * @brief The driver's BitBlt over the clip region.
 *
 * A colour source on a monochrome destination is converted with the
 * source DC's colours (SDK, BitBlt: "the foreground and background colors
 * of the source (color) device context"); GD15 on 3.1: the pixels of the
 * source's background colour become 1 whatever the destination's, and a
 * monochrome pattern brush of the destination takes the source's text
 * and background colours too, so the driver gets the destination's
 * DRAWMODE with the source's two colours.
 *
 * @param dc  the destination
 * @param x   its rectangle on the surface (the screen's coordinates)
 * @param y   ...
 * @param w   ...
 * @param h   ...
 * @param src the source, or NULL
 * @param sx  its corner on its surface
 * @param sy  ...
 * @param rop the raster operation
 */
static void blt_out(LPDC dc, int x, int y, int w, int h, const DC __far *src, int sx, int sy,
                    DWORD rop)
{
    BLT b;
    WORD k, n;
    b.dc = dc;
    b.src = src ? src->lpPDevice : 0;
    b.x = x;
    b.y = y;
    b.r = x + w;
    b.b = y + h;
    b.sx = sx;
    b.sy = sy;
    b.rop = rop;
    b.fn = (DRVBITBLT)dc->dev->fn[DRV_BITBLT];
    n = dc_rao(dc)->n;
    b.brush = dc_pbrush(dc);
    b.dm = dc->dm;
    if (src && !dc_mono(src) && dc_mono(dc)) {
        b.dm.bkColor = src->dm.bkColor;
        b.dm.TextColor = src->dm.TextColor;
    }
    if (src && b.src == dc->lpPDevice && n > 1)
        blt_move(&b, n);
    else
        for (k = 0; k < n; k++)
            blt_rect(&b, k);
    dc_update_bounds(dc, x, y, b.r, b.b);
}

/* ---- PatBlt, BitBlt ---- */

/* a logical rectangle on a DC's surface (the screen's coordinates for a
   window's DC) */
typedef struct {
    int x, y, w, h;                     /* the lower corner, positive extents */
    BOOL left, up;                      /* the extent given was to the left, upwards */
} PLACE;

/**
 * @brief Where a logical rectangle lies.
 * @param dc the DC
 * @param x  the rectangle
 * @param y  ...
 * @param w  ...
 * @param h  ...
 * @param p  receives the place
 */
static void dev_place(LPDC dc, int x, int y, int w, int h, PLACE *p)
{
    int c[4];
    c[0] = x;
    c[1] = y;
    c[2] = x + w;
    c[3] = y + h;
    dc_lp_to_sp(dc, c, 2);
    p->x = c[0];
    p->y = c[1];
    p->w = c[2] - c[0];
    p->h = c[3] - c[1];
    p->left = p->w < 0;
    p->up = p->h < 0;
    if (p->left) {
        p->x += p->w;
        p->w = -p->w;
    }
    if (p->up) {
        p->y += p->h;
        p->h = -p->h;
    }
}

/** @brief PatBlt. @return FALSE for a bad DC */
BOOL GDIAPI PatBlt(HDC hdc, int x, int y, int w, int h, DWORD rop) /* GDI.29 */
{
    LPDC dc = dc_draw(hdc);
    int p[4];
    MF_DRAW(mf_rec6(mf, MR_PATBLT, LOWORD(rop), HIWORD(rop), h, w, y, x))
    if (!dc)
        return FALSE;
    /* (not dev_place: a rectangle can be wider than 32767 here) */
    p[0] = x;
    p[1] = y;
    p[2] = x + w;
    p[3] = y + h;
    dc_lp_to_dp(dc, p, 2);
    if (p[0] != p[2] && p[1] != p[3]) {
        int l = min(p[0], p[2]), t = min(p[1], p[3]);
        blt_out(dc, l + dc->dcOrg.x, t + dc->dcOrg.y, max(p[0], p[2]) - l, max(p[1], p[3]) - t,
                0, 0, 0, rop);
    }
    return TRUE;
}

static BOOL blt_scaled(HDC hdc, int x, int y, int w, int h, HDC hsrc, int xs, int ys, int ws,
                       int hs, DWORD rop, BOOL bitblt);

/** @brief BitBlt: PatBlt for a raster operation without a source. @return FALSE when refused */
BOOL GDIAPI BitBlt(HDC hdc, int x, int y, int w, int h, HDC hsrc, int xs, int ys, DWORD rop) /* GDI.34 */
{
    MF_DRAW(mf_blt(mf, x, y, w, h, hsrc, xs, ys, 0, 0, rop, 0))
    if (!NEEDS_SRC(rop))
        return PatBlt(hdc, x, y, w, h, rop);
    return blt_scaled(hdc, x, y, w, h, hsrc, xs, ys, w, h, rop, TRUE);
}

/* ---- stretching: which source pixel goes where ----

   VGA.DRV has no StretchBlt, so GDI stretches. Which source column or row
   each destination one is taken from was read off Windows 3.1 with
   numbered columns and rows (GD18, "stmap": 5 source lengths by 60
   destination ones, plain and mirrored, every one reproduced): source
   number (k s + c) / d for the kth of d from s, and c is what differs. */

/* a stretched axis: the source's first and last number for each place of
   the destination that is wanted (from from; count of them) */
typedef struct {
    XP x;                               /* count pairs of ints */
    int from, count;
    int skip;                           /* pairs dropped at the front (axis_cut) */
} AXIS;

/**
 * @brief The rounding term of an axis, for places counted from the
 *        source's start (3.1's, GD18).
 * @param s     the source's length
 * @param d     the destination's
 * @param along TRUE for x, FALSE for y
 * @param flip  one of the two axes is mirrored
 * @param mir   this one is
 * @return c of (k s + c) / d
 */
static long axis_term(int s, int d, BOOL along, BOOL flip, BOOL mir)
{
    if (s == d)
        return 0;
    if (!flip) {
        if (d == s - 1)
            return 0;                   /* the last one is left out */
        if (d == s + 1)
            return s - 1;               /* the last one is there twice */
        if (along)
            return d < s ? (long)d - 1 - s % d : d % s;
        return d < s ? d / 2 : (s - 1) / 2;
    }
    if (along) {
        long c = d < s ? (long)(d / 2) - 1 : ((long)s + 1) / 2;
        return mir ? c : (long)s - 1 - c;
    }
    return d < s ? (long)s - 1 - d / 2 : s / 2;
}

/**
 * @brief Makes an axis' table.
 * @param a     the axis; from and count are what is wanted of [0, d)
 * @param s     the source's length
 * @param d     the destination's
 * @param along TRUE for x
 * @param flip  one of the axes is mirrored
 * @param mir   this one is
 * @param merge the source numbers that fall between two places go with one
 *              of them (BLACKONWHITE, WHITEONBLACK) instead of being left out
 * @return FALSE: no memory
 */
static BOOL axis_make(AXIS *a, int s, int d, BOOL along, BOOL flip, BOOL mir, BOOL merge)
{
    long c = axis_term(s, d, along, flip, mir), n;
    int i, k = mir ? d - 1 - a->from : a->from, step = mir ? -1 : 1;
    int __far *p;
    BOOL first;
    if ((WORD)a->count > 0x3FC0 || !(a->x = xalloc(a->count * 2 * sizeof(int))))
        return FALSE;
    if (d >= s || (!flip && d == s - 1))
        merge = FALSE;
    /* the ones between two places go with the place before when the first
       place is the source's first number, else with the one after */
    first = c / d == 0;
    p = xptr(a->x);
    n = (long)k * s + c;                /* (k: the place from the source's start) */
    for (i = a->count; i > 0; i--, p += 2, k += step, n += mir ? -(long)s : s) {
        int g = (int)(n / d), e;
        if (g >= s)
            g = s - 1;
        p[0] = p[1] = g;
        if (!merge)
            continue;
        if (first) {
            e = k + 1 < d ? (int)((n + s) / d) - 1 : s - 1;
            if (e > g)
                p[1] = e;
        } else {
            e = k ? (int)((n - s) / d) + 1 : 0;
            if (e < g)
                p[0] = e;
            if (k == d - 1)
                p[1] = s - 1;
        }
    }
    return TRUE;
}

/**
 * @brief Drops the places at an axis' ends whose source is outside
 *        [0, size) (3.1 leaves the destination there as it is: GD18, "neg").
 * @param a    the axis; skip becomes the places dropped at the front
 * @param at   the source's coordinate of number 0
 * @param size the source surface's size
 */
static void axis_cut(AXIS *a, int at, int size)
{
    const int __far *p = xptr(a->x);
    int i = 0, n = a->count;
    while (i < n && ((long)at + p[2 * i] < 0 || (long)at + p[2 * i + 1] >= size))
        i++;
    while (n > i && ((long)at + p[2 * n - 2] < 0 || (long)at + p[2 * n - 1] >= size))
        n--;
    a->skip = i;
    a->count = n - i;
}

/** @brief An axis' table, from the first place not dropped. */
static const int __far *axis_table(const AXIS *a)
{
    return (const int __far *)xptr(a->x) + 2 * a->skip;
}

/* ---- stretching: a line ---- */

static const BYTE pixel_bit[8] = { 0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1 };

/** Is pixel x of a line of 1-bit pixels set? */
#define PIXEL(line, x) ((line)[(x) >> 3] & pixel_bit[(x) & 7])

/**
 * @brief One line of a plane of 1-bit pixels, stretched, one source pixel
 *        for each.
 * @param dst the line
 * @param src the source line
 * @param sx  the source's column of number 0
 * @param t   the columns' table
 * @param n   how many
 */
static void line_keep(BYTE __far *dst, const BYTE __far *src, int sx, const int __far *t, int n)
{
    BYTE out = 0, m = 0x80;
    for (; n > 0; n--, t += 2) {
        int x = sx + t[0];
        if (PIXEL(src, x))
            out |= m;
        m >>= 1;
        if (!m) {
            *dst++ = out;
            out = 0;
            m = 0x80;
        }
    }
    if (m != 0x80)
        *dst = out;
}

/**
 * @brief One line of a plane of 1-bit pixels, shrunk, the pixels that fall
 *        together merged.
 * @param dst  the line
 * @param src  the source line
 * @param sx   the source's column of number 0
 * @param t    the columns' table
 * @param n    how many
 * @param mode BLACKONWHITE: ANDed, WHITEONBLACK: ORed
 * @param add  merge the line with what dst has
 */
static void line_merge(BYTE __far *dst, const BYTE __far *src, int sx, const int __far *t, int n,
                       int mode, BOOL add)
{
    BYTE and = mode == BLACKONWHITE, out = 0, m = 0x80;
    for (; n > 0; n--, t += 2) {
        /* the first pixel that decides: a 0 for AND, a 1 for OR */
        int x = sx + t[0], e = sx + t[1];
        while (x < e && !PIXEL(src, x) != and)
            x++;
        if (PIXEL(src, x))
            out |= m;
        m >>= 1;
        if (!m || n == 1) {
            if (add)                    /* (the last byte's bits past the line stay) */
                out = and ? *dst & (out | (m ? (m << 1) - 1 : 0)) : *dst | out;
            *dst++ = out;
            out = 0;
            m = 0x80;
        }
    }
}

/**
 * @brief One line of packed pixels, stretched.
 * @param dst  the line
 * @param src  the source line
 * @param sx   the source's column of number 0
 * @param t    the columns' table
 * @param n    how many
 * @param size a pixel's bytes
 */
static void line_packed(BYTE __far *dst, const BYTE __far *src, int sx, const int __far *t, int n,
                        int size)
{
    int k;
    if (size == 1) {
        for (; n > 0; n--, t += 2)
            *dst++ = src[(WORD)(sx + t[0])];
        return;
    }
    for (; n > 0; n--, t += 2) {
        const BYTE __far *q = src + (WORD)(sx + t[0]) * (WORD)size;
        for (k = 0; k < size; k++)
            *dst++ = *q++;
    }
}

/* ---- stretching: the picture ---- */

/* a stretch on its way: the source's lines into a bitmap of its format */
typedef struct {
    LPPBITMAP src;                      /* the source's surface */
    LPPBITMAP row;                      /* the screen's lines, one at a time, through this
                                           bitmap; NULL when the source is a bitmap */
    LPPBITMAP to;                       /* the stretched picture */
    int sx, sy, sw;                     /* the source's rectangle */
    int planes, bpp;
    int merge;                          /* 0, BLACKONWHITE or WHITEONBLACK */
    AXIS ax, ay;
    DRVBITBLT fn;
    DRAWMODE dm;                        /* a plain copy's */
} STRETCH;

/**
 * @brief One source line into one line of the picture.
 * @param s   the stretch
 * @param j   the picture's line
 * @param k   the source's line number
 * @param add merge it with what the line has
 */
static void stretch_line(STRETCH *s, int j, int k, BOOL add)
{
    const int __far *t = axis_table(&s->ax);
    int n = s->ax.count, x = s->sx, y = s->sy + k, p;
    LPPBITMAP from = s->src;
    const BYTE __far *sc;
    BYTE __far *ds = bm_scan(s->to, j);
    if (s->row) {
        from = s->row;
        mem_set(bm_scan(from, 0), 0, from->bmWidthBytes * s->planes);
        s->fn(from, 0, 0, s->src, x, y, s->sw, 1, SRCCOPY, 0, &s->dm);
        x = y = 0;
    }
    sc = bm_scan(from, y);
    if (s->bpp == 1) {
        for (p = 0; p < s->planes; p++, ds += s->to->bmWidthBytes, sc += from->bmWidthBytes)
            if (s->merge)
                line_merge(ds, sc, x, t, n, s->merge, add);
            else
                line_keep(ds, sc, x, t, n);
    } else if (s->planes == 1 && !(s->bpp & 7))
        line_packed(ds, sc, x, t, n, s->bpp >> 3);
    else                                /* (a format of its own: pixel by pixel, the driver's way) */
        for (p = 0; p < n; p++)
            s->fn(s->to, p, j, from, x + t[2 * p], y, 1, 1, SRCCOPY, 0, &s->dm);
}

/** @brief All lines of the picture; one that is as the line before is copied from it. */
static void stretch_lines(STRETCH *s)
{
    int j, k, lo = -1, hi = -1;
    for (j = 0; j < s->ay.count; j++) {
        const int __far *t = axis_table(&s->ay) + 2 * j;
        if (j && t[0] == lo && t[1] == hi) {
            mem_copy(bm_scan(s->to, j), bm_scan(s->to, j - 1), s->to->bmWidthBytes * s->planes);
            continue;
        }
        lo = t[0];
        hi = t[1];
        for (k = lo; k <= hi; k++)
            stretch_line(s, j, k, k != lo);
    }
}

/**
 * @brief The part of one axis the clip region's box can show.
 * @param a    the axis: from and count are set
 * @param at   the destination's start on the surface
 * @param size its length
 * @param lo   the box
 * @param hi   ...
 * @return FALSE: nothing
 */
static BOOL axis_wanted(AXIS *a, int at, int size, int lo, int hi)
{
    long l = max(at, lo), r = min((long)at + size, hi);
    a->from = (int)(l - at);
    a->count = (int)(r - l);
    return l < r;
}

/**
 * @brief The rectangle stretched, through a bitmap of the source's format
 *        that holds what the clip region's box can show of it, then one
 *        BitBlt with the raster operation. Shrinking a picture of 1-bit
 *        planes, the stretch mode merges the pixels that fall together:
 *        BLACKONWHITE ANDs their bits, WHITEONBLACK ORs them, any other
 *        mode keeps one.
 * @param dc  the destination's DC
 * @param d   its rectangle
 * @param sdc the source's DC
 * @param src its rectangle
 * @param fx  mirrored left to right
 * @param fy  mirrored top to bottom
 * @param rop the raster operation
 * @return FALSE: no memory
 */
static BOOL stretch_blt(LPDC dc, const PLACE *d, LPDC sdc, const PLACE *src, BOOL fx, BOOL fy,
                        DWORD rop)
{
    STRETCH s;
    LPRGN rao = dc_rao(dc);
    HBITMAP to = 0, row = 0;
    BOOL ok = FALSE, mem;
    if (!axis_wanted(&s.ax, d->x, d->w, rao->box.left, rao->box.right) ||
        !axis_wanted(&s.ay, d->y, d->h, rao->box.top, rao->box.bottom))
        return TRUE;                    /* all clipped away */
    s.src = sdc->lpPDevice;
    s.sx = src->x;
    s.sy = src->y;
    s.sw = src->w;
    s.row = 0;
    s.fn = (DRVBITBLT)dc->dev->fn[DRV_BITBLT];
    s.dm = sdc->dm;
    s.dm.Rop2 = R2_COPYPEN;
    s.ax.x = s.ay.x = 0;
    mem = s.src->bmType == 0;           /* a bitmap (a PDEVICE's first word is not 0) */
    s.planes = mem ? s.src->bmPlanes : dc->dev->info.dpPlanes;
    s.bpp = mem ? s.src->bmBitsPixel : dc->dev->info.dpBitsPixel;
    s.merge = dc->stretchMode == BLACKONWHITE || dc->stretchMode == WHITEONBLACK ? dc->stretchMode
                                                                                : 0;
    if (s.bpp > 1)
        s.merge = 0;                    /* (packed pixels: UNVERIFIED on 3.1) */
    if (!axis_make(&s.ax, src->w, d->w, TRUE, fx || fy, fx, s.merge) ||
        !axis_make(&s.ay, src->h, d->h, FALSE, fx || fy, fy, s.merge))
        goto out;
    axis_cut(&s.ax, s.sx, mem ? s.src->bmWidth : sdc->dev->info.dpHorzRes);
    axis_cut(&s.ay, s.sy, mem ? s.src->bmHeight : sdc->dev->info.dpVertRes);
    if (s.ax.count <= 0 || s.ay.count <= 0) {
        ok = TRUE;
        goto out;
    }
    to = bm_create(s.ax.count, s.ay.count, s.planes, s.bpp, 0, 0);
    s.to = to ? bm_pbitmap(to) : 0;
    if (!s.to)
        goto out;
    if (!mem) {
        row = bm_create(s.sw, 1, s.planes, s.bpp, 0, 0);
        s.row = row ? bm_pbitmap(row) : 0;
        if (!s.row)
            goto out;
    }
    stretch_lines(&s);
    {
        DC t = *sdc;                    /* the source's DC, with the picture in it */
        t.lpPDevice = s.to;
        blt_out(dc, d->x + s.ax.from + s.ax.skip, d->y + s.ay.from + s.ay.skip, s.ax.count,
                s.ay.count, &t, 0, 0, rop);
    }
    ok = TRUE;
out:
    xfree(s.ax.x);
    xfree(s.ay.x);
    if (row)
        bm_free(row);
    if (to)
        bm_free(to);
    return ok;
}

/** @brief Has a DC's device no BitBlt (GDIINFO without RC_BITBLT)? A bitmap always has. */
static BOOL no_bitblt(LPDC dc)
{
    return !(dc->flags & DCF_MEMORY) && !(dc->dev->info.dpRaster & RC_BITBLT);
}

/**
 * @brief GD20: a colour bitmap not in the printer's format is refused (its
 *        driver would be given planes it does not know).
 * @param dc  the destination
 * @param sdc the source
 * @return TRUE to refuse it
 */
static BOOL not_for_printer(LPDC dc, LPDC sdc)
{
    LPPBITMAP pb = sdc->lpPDevice;
    if ((dc->flags & DCF_MEMORY) || !dc->dev->printer || !(sdc->flags & DCF_MEMORY) ||
        dc_mono(sdc))
        return FALSE;
    return pb->bmPlanes != dc->dev->info.dpPlanes || pb->bmBitsPixel != dc->dev->info.dpBitsPixel;
}

/**
 * @brief BitBlt and StretchBlt with a source, each DC with its own mapping.
 *
 * A mirror is where the device extents' signs differ (a negative extent,
 * or an axis a mapping turns round). A mirrored axis takes its rectangle's
 * first corner in and leaves the far one out, so that it lies one pixel
 * further than the same rectangle given the other way round (GD18, "neg").
 *
 * @param hdc    the destination
 * @param x      its rectangle, logical
 * @param y      ...
 * @param w      ...
 * @param h      ...
 * @param hsrc   the source
 * @param xs     its rectangle, logical
 * @param ys     ...
 * @param ws     ...
 * @param hs     ...
 * @param rop    a raster operation that uses the source
 * @param bitblt for BitBlt
 * @return TRUE when done, or when there was nothing to do
 */
static BOOL blt_scaled(HDC hdc, int x, int y, int w, int h, HDC hsrc, int xs, int ys, int ws,
                       int hs, DWORD rop, BOOL bitblt)
{
    LPDC dc = dc_draw(hdc), sdc;
    PLACE d, s;
    BOOL fx, fy;
    if (!dc)
        return FALSE;
    if (!bitblt && no_bitblt(dc))       /* StretchBlt refused (PRT with TTY.DRV on 3.1) */
        return FALSE;
    if (!hsrc)                          /* GD18: BitBlt with no source DC does nothing, 1 */
        return bitblt;
    sdc = dc_out(hsrc);
    if (!sdc)
        return FALSE;
    dc = dc_get(hdc);
    if (not_for_printer(dc, sdc))
        return FALSE;
    dev_place(dc, x, y, w, h, &d);
    dev_place(sdc, xs, ys, ws, hs, &s);
    if (!d.w || !d.h || !s.w || !s.h)
        return TRUE;
    fx = d.left != s.left;
    fy = d.up != s.up;
    if (!fx && !fy && d.w == s.w && d.h == s.h) {
        blt_out(dc, d.x, d.y, d.w, d.h, sdc, s.x, s.y, rop);
        return TRUE;
    }
    if (fx) {
        d.x += d.left;
        s.x += s.left;
    }
    if (fy) {
        d.y += d.up;
        s.y += s.up;
    }
    if (sdc->flags & DCF_MEMORY) {      /* GD18: a rectangle larger than the bitmap is refused */
        LPPBITMAP pb = sdc->lpPDevice;
        if (s.w > pb->bmWidth || s.h > pb->bmHeight)
            return FALSE;
    }
    return stretch_blt(dc, &d, sdc, &s, fx, fy, rop);
}

/** @brief StretchBlt. @return FALSE when refused (GD18: with no source DC at all, too) */
BOOL GDIAPI StretchBlt(HDC hdc, int x, int y, int w, int h, HDC hsrc, int xs, int ys,
                       int ws, int hs, DWORD rop)                  /* GDI.35 */
{
    MF_DRAW(mf_blt(mf, x, y, w, h, hsrc, xs, ys, ws, hs, rop, 1))
    if (!NEEDS_SRC(rop))
        return hsrc ? PatBlt(hdc, x, y, w, h, rop) : FALSE;
    return blt_scaled(hdc, x, y, w, h, hsrc, xs, ys, ws, hs, rop, FALSE);
}

/* ---- FastWindowFrame ---- */

/**
 * @brief FastWindowFrame: USER's window frames (Schulman ch. 8: the
 *        driver's FastBorder).
 * @param hdc the DC
 * @param rc  the frame's rectangle, device coordinates
 * @param xw  its sides' width
 * @param yw  its top's and bottom's height
 * @param rop the raster operation
 * @return the driver's answer; 0 to draw it another way
 */
BOOL GDIAPI FastWindowFrame(HDC hdc, const RECT __far *rc, int xw, int yw, DWORD rop) /* GDI.400 */
{
    LPDC dc = rc ? dc_out(hdc) : 0;
    DRVFASTBORDER fn;
    LPRGN rao;
    RECT r;
    WORD k, n, res = 0;
    if (!dc)
        return FALSE;
    fn = (DRVFASTBORDER)dc->dev->fn[DRV_FASTBORDER];
    if (!fn)
        return FALSE;
    r.left = rc->left + dc->dcOrg.x;
    r.top = rc->top + dc->dcOrg.y;
    r.right = rc->right + dc->dcOrg.x;
    r.bottom = rc->bottom + dc->dcOrg.y;
    n = dc_rao(dc)->n;
    for (k = 0; k < n; k++) {
        RECT c;
        LPVOID brush = dc_pbrush(dc);
        rao = rgn_ptr(dc->hRao);
        c = n == 1 ? rao->box : rao->r[k];
        res = fn(&r, xw, yw, rop, dc->lpPDevice, brush, &dc->dm, &c);
    }
    dc_update_bounds(dc, r.left, r.top, r.right, r.bottom);
    return res;
}

/* ---- pixels ---- */

/**
 * @brief Where a pixel is on a DC's surface.
 * @param dc the DC
 * @param p  its logical coordinates, made the surface's
 * @return FALSE: outside the clip region
 */
static BOOL pixel_at(LPDC dc, int *p)
{
    dc_lp_to_dp(dc, p, 1);
    p[0] += dc->dcOrg.x;
    p[1] += dc->dcOrg.y;
    return PtInRegion(dc->hRao, p[0], p[1]);
}

/**
 * @brief SetPixel.
 * @return the colour the device gave it; -1 for a pixel not in the clip region
 */
COLORREF GDIAPI SetPixel(HDC hdc, int x, int y, COLORREF c)        /* GDI.31 */
{
    LPDC dc = dc_draw(hdc);
    DRVCOLORINFO color;
    int p[2];
    DWORD pc, rgb;
    MF_DRAW(mf_rec4(mf, MR_SETPIXEL, LOWORD(c), HIWORD(c), y, x))
    if (!dc)
        return NO_COLOR;
    p[0] = x;
    p[1] = y;
    if (!pixel_at(dc, p))
        return NO_COLOR;
    color = (DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO];
    if (pal_on(dc))                     /* a palette device: pal.c */
        rgb = pal_rgb(color(dc->lpPDevice, pal_color(dc, c), &pc));
    else
        rgb = color(dc->lpPDevice, dev_rgb(dc, c), &pc);
    ((DRVPIXEL)dc->dev->fn[DRV_PIXEL])(dc->lpPDevice, p[0], p[1], pc, &dc->dm);
    dc_update_bounds(dc, p[0], p[1], p[0] + 1, p[1] + 1);
    return rgb;
}

/**
 * @brief GetPixel.
 * @return its colour; -1 for one not in the clip region; 0 for a metafile
 *         DC (GD9) and for no DC (US50)
 */
COLORREF GDIAPI GetPixel(HDC hdc, int x, int y)                    /* GDI.83 */
{
    LPDC dc = dc_draw(hdc);
    int p[2];
    DWORD pc;
    COLORREF rgb;
    if (mf_dc(hdc) || !hdc)
        return 0;
    if (!dc)
        return NO_COLOR;
    p[0] = x;
    p[1] = y;
    if (!pixel_at(dc, p))
        return NO_COLOR;
    pc = ((DRVPIXEL)dc->dev->fn[DRV_PIXEL])(dc->lpPDevice, p[0], p[1], 0, 0);
    rgb = ((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, pc, 0);
    return pal_on(dc) ? pal_rgb(rgb) : rgb;
}

/* ---- painting regions ---- */

/**
 * @brief Paints a region: each of its rectangles, whose corners are
 *        logical coordinates here (GD18, "clip": 3.1 paints a region twice
 *        as large in a 2:1 mapping, although a clip region is device
 *        coordinates).
 * @param hdc  the DC
 * @param hrgn the region
 * @param hbr  the brush, or 0 for the DC's own
 * @param rop  the raster operation
 * @return FALSE for a bad handle or an empty region (as 3.1)
 */
static BOOL rgn_blt(HDC hdc, HRGN hrgn, HBRUSH hbr, DWORD rop)
{
    LPDC dc = dc_draw(hdc);
    LPRGN r;
    HBRUSH old = 0;
    WORD k;
    if (!dc || !(r = rgn_ptr(hrgn)) || !r->n)
        return FALSE;
    if (hbr && !(old = SelectObject(hdc, hbr)))
        return FALSE;
    for (k = 0;; k++) {
        RECT c;
        dc = dc_get(hdc);
        r = rgn_ptr(hrgn);
        if (k >= r->n)
            break;
        c = r->r[k];
        dc_lp_to_sp(dc, (int __far *)&c, 2);
        blt_out(dc, min(c.left, c.right), min(c.top, c.bottom),
                c.left < c.right ? c.right - c.left : c.left - c.right,
                c.top < c.bottom ? c.bottom - c.top : c.top - c.bottom, 0, 0, 0, rop);
    }
    if (hbr)
        SelectObject(hdc, old);
    return TRUE;
}

/**
 * @brief GD9: a region call on a metafile DC records the region (and brush)
 *        in its object table, then the call with their slots.
 * @param hdc  the metafile DC
 * @param fn   the record's number
 * @param hrgn the region
 * @param hbr  the brush, or 0 for a record without one
 * @return FALSE when it could not be recorded
 */
static BOOL mf_rgn(HDC hdc, WORD fn, HRGN hrgn, HBRUSH hbr)
{
    int r = mf_slot(hdc, hrgn), b = hbr ? mf_slot(hdc, hbr) : 0;
    if (r < 0 || b < 0)
        return FALSE;
    return hbr ? mf_rec2(hdc, fn, r, b) : mf_rec1(hdc, fn, r);
}

/** @brief FillRgn: paints a region with a brush. @return FALSE as rgn_blt, or for no brush */
BOOL GDIAPI FillRgn(HDC hdc, HRGN hrgn, HBRUSH hbr)                /* GDI.40 */
{
    MF_DRAW(mf_rgn(mf, MR_FILLREGION, hrgn, hbr))
    if (!hbr)
        return FALSE;
    return rgn_blt(hdc, hrgn, hbr, PATCOPY);
}

/** @brief PaintRgn: paints a region with the DC's brush. @return FALSE as rgn_blt */
BOOL GDIAPI PaintRgn(HDC hdc, HRGN hrgn)                           /* GDI.43 */
{
    MF_DRAW(mf_rgn(mf, MR_PAINTREGION, hrgn, 0))
    return rgn_blt(hdc, hrgn, 0, PATCOPY);
}

/** @brief InvertRgn. @return FALSE as rgn_blt */
BOOL GDIAPI InvertRgn(HDC hdc, HRGN hrgn)                          /* GDI.42 */
{
    MF_DRAW(mf_rgn(mf, MR_INVERTREGION, hrgn, 0))
    return rgn_blt(hdc, hrgn, 0, DSTINVERT);
}

/**
 * @brief FrameRgn: the region less the pixels whose four corners (w, h)
 *        away, one up left and so on, are all inside too (GD18, "clip": the
 *        frames of a two-rectangle region and of an ellipse).
 *
 * In a mapping that scales, 3.1 takes the widths in device units but the
 * region's own coordinates as logical ones, so that a frame is wider than
 * asked by the square of the scale; as it does, so does this.
 *
 * @param hdc  the DC (GD9: on a metafile DC 3.1 records nothing, 0)
 * @param hrgn the region
 * @param hbr  the brush
 * @param w    the frame's width
 * @param h    its height
 * @return FALSE when nothing was painted
 */
BOOL GDIAPI FrameRgn(HDC hdc, HRGN hrgn, HBRUSH hbr, int w, int h) /* GDI.41 */
{
    HRGN inner, moved, frame;
    LPDC dc;
    LPRGN rg;
    BOOL r;
    int i;
    if (mf_dc(hdc))
        return FALSE;
    dc = dc_get(hdc);
    rg = rgn_ptr(hrgn);
    if (!dc || !rg || !rg->n || !hbr)
        return FALSE;
    w = dc_scale_x(dc, w);
    h = dc_scale_y(dc, h);
    inner = rgn_new(0, 0, 0, 0);
    moved = rgn_new(0, 0, 0, 0);
    frame = rgn_new(0, 0, 0, 0);
    rgn_copy(inner, hrgn);
    for (i = 0; i < 4; i++) {
        rgn_copy(moved, hrgn);
        rgn_offset(moved, i & 1 ? w : -w, i & 2 ? h : -h);
        rgn_combine(inner, inner, moved, RGN_AND);
    }
    rgn_combine(frame, hrgn, inner, RGN_DIFF);
    r = FillRgn(hdc, frame, hbr);
    rgn_free(inner);
    rgn_free(moved);
    rgn_free(frame);
    return r;
}
