/*
 * blt.c - BitBlt, PatBlt, StretchBlt, FastWindowFrame, pixels, region
 * painting.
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

#define NEEDS_SRC(rop) ((((rop) >> 2) ^ (rop)) & 0x330000L)

/* intersect [l,t,r,b) with rect k of the composite region; 0 if empty */
static int clip_to(LPRGN rao, WORD k, int *l, int *t, int *r, int *b)
{
    RECT __far * c = &rao->r[k];
    if (*l < c->left) *l = c->left;
    if (*t < c->top) *t = c->top;
    if (*r > c->right) *r = c->right;
    if (*b > c->bottom) *b = c->bottom;
    return *l < *r && *t < *b;
}

/* is the DC's surface monochrome (a memory DC with a 1-plane, 1-bit
   bitmap; the VGA screen is colour)? */
static int dc_mono(LPDC dc)
{
    LPPBITMAP pb = dc->lpPDevice;
    return (dc->flags & DCF_MEMORY) && pb && pb->bmPlanes == 1 && pb->bmBitsPixel == 1;
}

/* the driver BitBlt over the clip region; dest rect in screen coords.
   A colour source on a monochrome destination is converted with the
   source DC's colours (SDK, BitBlt: "the foreground and background colors
   of the source (color) device context"); GD15 on 3.1: the pixels of the
   source's background colour become 1 whatever the destination's, and a
   monochrome pattern brush of the destination takes the source's text
   and background colours too, so the driver gets the destination's
   DRAWMODE with the source's two colours. */
static void blt_out(LPDC dc, int x, int y, int w, int h, DC __far *src, int sx, int sy, DWORD rop)
{
    LPRGN rao = dc_rao(dc);
    DRVBITBLT fn = (DRVBITBLT)dc->dev->fn[DRV_BITBLT];
    LPVOID pbr = dc_pbrush(dc);
    DRAWMODE dm;
    WORD k;
    dm = dc->dm;
    if (src && !dc_mono(src) && dc_mono(dc)) {
        dm.bkColor = src->dm.bkColor;
        dm.TextColor = src->dm.TextColor;
    }
    rao = rgn_ptr(dc->hRao);
    /* A copy within one surface (the screen to itself: USER moving a
       window's bits) through several clip rectangles must not overwrite
       pixels a later rectangle still reads: the region's bands (top to
       bottom, each left to right) are taken bottom up when the bits move
       down, and a band's rectangles right to left when they move right,
       as the driver orders the lines and bytes of each call. */
    {
        WORD n = rao->n, pos, s, e, kk;
        int up = 0, rl = 0;
        if (src && src->lpPDevice == dc->lpPDevice && n > 1) {
            up = y > sy;
            rl = x > sx;
        }
        pos = up ? n : 0;
        while (up ? pos > 0 : pos < n) {
            /* the next band, rectangles [s, e) */
            if (up) {
                e = pos;
                s = e - 1;
                while (s > 0 && rao->r[s - 1].top == rao->r[e - 1].top)
                    s--;
                pos = s;
            } else {
                s = pos;
                e = s + 1;
                while (e < n && rao->r[e].top == rao->r[s].top)
                    e++;
                pos = e;
            }
            for (kk = 0; kk < e - s; kk++) {
                int l = x, t = y, r = x + w, b = y + h;
                k = rl ? e - 1 - kk : s + kk;
                if (!clip_to(rao, k, &l, &t, &r, &b))
                    continue;
                fn(dc->lpPDevice, l, t, src ? src->lpPDevice : 0, sx + (l - x), sy + (t - y),
                   r - l, b - t, rop, pbr, &dm);
                rao = rgn_ptr(dc->hRao);
            }
        }
    }
    dc_update_bounds(dc, x, y, x + w, y + h);
}

/* device rectangle of a logical one (normalised) */
static void dev_rect(LPDC dc, int x, int y, int w, int h, int *px, int *py, int *pw, int *ph)
{
    int p[4];
    p[0] = x;
    p[1] = y;
    p[2] = x + w;
    p[3] = y + h;
    dc_lp_to_dp(dc, p, 2);
    *px = min(p[0], p[2]);
    *py = min(p[1], p[3]);
    *pw = max(p[0], p[2]) - *px;
    *ph = max(p[1], p[3]) - *py;
}

/* a logical rectangle's corner on the surface (the screen's coordinates for
   a window's DC) and its signed extents */
static void dev_ext(LPDC dc, int x, int y, int w, int h, int *px, int *py, int *pw, int *ph)
{
    int p[4];
    p[0] = x;
    p[1] = y;
    p[2] = x + w;
    p[3] = y + h;
    dc_lp_to_sp(dc, p, 2);
    *px = p[0];
    *py = p[1];
    *pw = p[2] - p[0];
    *ph = p[3] - p[1];
}

/* a corner and a signed extent made the lower corner and a positive one */
static void dev_norm(int *p, int *e)
{
    if (*e < 0) {
        *p += *e;
        *e = -*e;
    }
}

BOOL GDIAPI PatBlt(HDC hdc, int x, int y, int w, int h, DWORD rop) /* GDI.29 */
{
    LPDC dc = dc_draw(hdc);
    int dx, dy, dw, dh;
    MF_DRAW(mf_rec6(mf, MR_PATBLT, LOWORD(rop), HIWORD(rop), h, w, y, x))
    if (!dc)
        return FALSE;
    dev_rect(dc, x, y, w, h, &dx, &dy, &dw, &dh);
    if (dw && dh)
        blt_out(dc, dx + dc->dcOrg.x, dy + dc->dcOrg.y, dw, dh, 0, 0, 0, rop);
    return TRUE;
}

static BOOL blt_scaled(HDC hdc, int x, int y, int w, int h, HDC hsrc, int xs, int ys, int ws,
                       int hs, DWORD rop, BOOL bitblt);

BOOL GDIAPI BitBlt(HDC hdc, int x, int y, int w, int h, HDC hsrc, int xs, int ys, DWORD rop) /* GDI.34 */
{
    MF_DRAW(mf_blt(mf, x, y, w, h, hsrc, xs, ys, 0, 0, rop, 0))
    if (!NEEDS_SRC(rop))
        return PatBlt(hdc, x, y, w, h, rop);
    return blt_scaled(hdc, x, y, w, h, hsrc, xs, ys, w, h, rop, TRUE);
}

/* ---- stretching ----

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
    long c = axis_term(s, d, along, flip, mir);
    int k, i, prev = -1;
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
    for (i = 0; i < a->count; i++) {
        /* (the kth place from the source's start) */
        long n;
        int g;
        k = mir ? d - 1 - (a->from + i) : a->from + i;
        n = (long)k * s + c;
        g = (int)(n / d);
        if (g >= s)
            g = s - 1;
        p[2 * i] = p[2 * i + 1] = g;
        if (!merge)
            continue;
        if (first) {
            long e = k + 1 < d ? (n + s) / d - 1 : s - 1;
            p[2 * i + 1] = e > g ? (int)e : g;
        } else {
            prev = k ? (int)((n - s) / d) + 1 : 0;
            p[2 * i] = prev < g ? prev : g;
            if (k == d - 1)
                p[2 * i + 1] = s - 1;
        }
    }
    return TRUE;
}

/**
 * @brief Drops the places at an axis' ends whose source is outside
 *        [lo, hi) (3.1 leaves the destination there as it is: GD18, "neg").
 * @param a  the axis
 * @param at the source's coordinate of number 0
 * @param lo the first valid coordinate
 * @param hi one past the last
 * @param skip the places dropped at the front
 */
static void axis_cut(AXIS *a, int at, int lo, int hi, int *skip)
{
    int __far *p = xptr(a->x);
    int i = 0, n = a->count;
    while (i < n && ((long)at + p[2 * i] < lo || (long)at + p[2 * i + 1] >= hi))
        i++;
    while (n > i && ((long)at + p[2 * n - 2] < lo || (long)at + p[2 * n - 1] >= hi))
        n--;
    *skip = i;
    a->count = n - i;
}

/**
 * @brief One line of a plane of 1-bit pixels, stretched.
 * @param dst   the line, zeroed or (add) to be merged with
 * @param src   the source line
 * @param sx    the source's column of number 0
 * @param t     the columns' table
 * @param n     how many
 * @param merge 0: one source pixel each, 1: ANDed, 2: ORed
 * @param add   merge the line with what dst has
 */
static void line_1(BYTE __far *dst, const BYTE __far *src, int sx, const int __far *t, int n,
                   int merge, int add)
{
    BYTE out = 0, m = 0x80, old;
    int i;
    for (i = 0; i < n; i++, t += 2) {
        int x = sx + t[0], e = sx + t[1], b = (src[x >> 3] << (x & 7)) & 0x80;
        if (merge == 1)
            while (b && x < e)
                x++, b = (src[x >> 3] << (x & 7)) & 0x80;
        else if (merge == 2)
            while (!b && x < e)
                x++, b = (src[x >> 3] << (x & 7)) & 0x80;
        if (b)
            out |= m;
        m >>= 1;
        if (!m || i == n - 1) {
            old = *dst;
            /* (the last byte's bits past the line stay as they come) */
            *dst++ = !add ? out : merge == 1 ? old & (out | (m ? (m << 1) - 1 : 0)) : old | out;
            out = 0;
            m = 0x80;
        }
    }
}

/** @brief One line of packed pixels of size bytes, stretched. */
static void line_packed(BYTE __far *dst, const BYTE __far *src, int sx, const int __far *t, int n,
                        int size)
{
    int i, k;
    for (i = 0; i < n; i++, t += 2) {
        const BYTE __far *q = src + (WORD)(sx + t[0]) * (WORD)size;
        for (k = 0; k < size; k++)
            *dst++ = *q++;
    }
}

/**
 * @brief The rectangle stretched, through a bitmap of the source's format
 *        that holds what the clip region's box can show of it, then one
 *        BitBlt with the raster operation. Shrinking a picture of 1-bit
 *        planes, the stretch mode merges the pixels that fall together:
 *        BLACKONWHITE ANDs their bits, WHITEONBLACK ORs them, any other
 *        mode keeps one.
 * @param dc   the destination's DC
 * @param dx   its rectangle's left on the surface
 * @param dy   its top
 * @param dw   its width, positive
 * @param dh   its height
 * @param sdc  the source's DC
 * @param sx   its rectangle's left on its surface
 * @param sy   its top
 * @param sw   its width, positive
 * @param sh   its height
 * @param fx   mirrored left to right
 * @param fy   mirrored top to bottom
 * @param rop  the raster operation
 * @return FALSE: no memory
 */
static BOOL stretch_blt(LPDC dc, int dx, int dy, int dw, int dh, LPDC sdc, int sx, int sy,
                        int sw, int sh, BOOL fx, BOOL fy, DWORD rop)
{
    DRVBITBLT fn = (DRVBITBLT)dc->dev->fn[DRV_BITBLT];
    DRAWMODE dm = sdc->dm;
    LPPBITMAP srcdev = sdc->lpPDevice, pt, prow = 0;
    LPRGN rao = dc_rao(dc);
    HBITMAP tmp = 0, rowbm = 0;
    DC t;
    AXIS ax, ay;
    int j, p, cx, cy, mem = srcdev->bmType == 0, lastlo = -1, lasthi = -1, planes, size, tx;
    int merge = dc->stretchMode == 1 ? 1 : dc->stretchMode == 2 ? 2 : 0;
    BOOL ok = FALSE;
    long l = rao->box.left, tt = rao->box.top, r = rao->box.right, b = rao->box.bottom;
    ax.x = ay.x = 0;
    if (l < dx) l = dx;
    if (tt < dy) tt = dy;
    if (r > (long)dx + dw) r = (long)dx + dw;
    if (b > (long)dy + dh) b = (long)dy + dh;
    if (l >= r || tt >= b)
        return TRUE;                    /* all clipped away */
    ax.from = (int)(l - dx);
    ax.count = (int)(r - l);
    ay.from = (int)(tt - dy);
    ay.count = (int)(b - tt);
    planes = mem ? srcdev->bmPlanes : dc->dev->info.dpPlanes;
    size = mem ? srcdev->bmBitsPixel : dc->dev->info.dpBitsPixel;
    if (size > 1)
        merge = 0;                      /* (packed pixels: UNVERIFIED on 3.1) */
    if (!axis_make(&ax, sw, dw, TRUE, fx || fy, fx, merge) ||
        !axis_make(&ay, sh, dh, FALSE, fx || fy, fy, merge))
        goto out;
    ok = TRUE;
    if (mem) {
        axis_cut(&ax, sx, 0, srcdev->bmWidth, &cx);
        axis_cut(&ay, sy, 0, srcdev->bmHeight, &cy);
    } else {
        axis_cut(&ax, sx, 0, sdc->dev->info.dpHorzRes, &cx);
        axis_cut(&ay, sy, 0, sdc->dev->info.dpVertRes, &cy);
    }
    if (ax.count <= 0 || ay.count <= 0)
        goto out;
    ok = FALSE;
    /* a bitmap in the source's format (a PDEVICE's first word is not 0) */
    tmp = bm_create(ax.count, ay.count, planes, size, 0, 0);
    pt = tmp ? bm_pbitmap(tmp) : 0;
    if (!pt)
        goto out;
    dm.Rop2 = 13;
    tx = sx;
    if (!mem) {
        /* the screen's lines, one at a time, through a bitmap */
        rowbm = bm_create(sw, 1, planes, size, 0, 0);
        prow = rowbm ? bm_pbitmap(rowbm) : 0;
        if (!prow)
            goto out;
        tx = 0;
    }
    for (j = 0; j < ay.count; j++) {
        const int __far *ry = (const int __far *)xptr(ay.x) + 2 * (cy + j);
        int lo = ry[0], hi = ry[1], k, add = 0;
        if (j && lo == lastlo && hi == lasthi) {
            mem_copy(bm_scan(pt, j), bm_scan(pt, j - 1), pt->bmWidthBytes * planes);
            continue;
        }
        lastlo = lo;
        lasthi = hi;
        for (k = lo; k <= hi; k++, add = 1) {
            const BYTE __far *sc;
            BYTE __far *ds;
            WORD swb;
            const int __far *rx;
            if (mem) {
                sc = bm_scan(srcdev, sy + k);
                swb = srcdev->bmWidthBytes;
            } else {
                mem_set(bm_scan(prow, 0), 0, prow->bmWidthBytes * planes);
                fn(prow, 0, 0, srcdev, sx, sy + k, sw, 1, 0x00CC0020L, 0, &dm);
                sc = bm_scan(prow, 0);
                swb = prow->bmWidthBytes;
            }
            ds = bm_scan(pt, j);
            rx = (const int __far *)xptr(ax.x) + 2 * cx;
            if (size == 1)
                for (p = 0; p < planes; p++)
                    line_1(ds + p * pt->bmWidthBytes, sc + p * swb, tx, rx, ax.count, merge, add);
            else if (planes == 1 && !(size & 7))
                line_packed(ds, sc, tx, rx, ax.count, size >> 3);
            else {
                /* (a format of its own: pixel by pixel, the driver's way) */
                int i;
                for (i = 0; i < ax.count; i++)
                    fn(pt, i, j, mem ? (LPVOID)srcdev : (LPVOID)prow, tx + rx[2 * i],
                       mem ? sy + k : 0, 1, 1, 0x00CC0020L, 0, &dm);
            }
        }
    }
    t = *sdc;
    t.lpPDevice = pt;
    blt_out(dc, (int)l + cx, (int)tt + cy, ax.count, ay.count, &t, 0, 0, rop);
    ok = TRUE;
out:
    if (ax.x)
        xfree(ax.x);
    if (ay.x)
        xfree(ay.x);
    if (rowbm)
        bm_free(rowbm);
    if (tmp)
        bm_free(tmp);
    return ok;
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
    int dx, dy, dw, dh, sx, sy, sw, sh;
    BOOL fx, fy;
    if (!dc)
        return FALSE;
    /* a device without RC_BITBLT: StretchBlt refused (PRT with TTY.DRV on 3.1) */
    if (!bitblt && !(dc->flags & DCF_MEMORY) && !(dc->dev->info.dpRaster & 0x0001))
        return FALSE;
    if (!hsrc)                          /* GD18: BitBlt with no source DC does nothing, 1 */
        return bitblt;
    sdc = dc_out(hsrc);
    if (!sdc)
        return FALSE;
    dc = dc_get(hdc);
    if (!(dc->flags & DCF_MEMORY) && dc->dev->printer && (sdc->flags & DCF_MEMORY) &&
        !dc_mono(sdc)) {
        /* GD20: a colour bitmap not in the printer's format is refused (its
           driver would be given planes it does not know) */
        LPPBITMAP pb = sdc->lpPDevice;
        if (pb->bmPlanes != dc->dev->info.dpPlanes || pb->bmBitsPixel != dc->dev->info.dpBitsPixel)
            return FALSE;
    }
    dev_ext(dc, x, y, w, h, &dx, &dy, &dw, &dh);
    dev_ext(sdc, xs, ys, ws, hs, &sx, &sy, &sw, &sh);
    fx = (dw < 0) != (sw < 0);
    fy = (dh < 0) != (sh < 0);
    dev_norm(&dx, &dw);
    dev_norm(&dy, &dh);
    dev_norm(&sx, &sw);
    dev_norm(&sy, &sh);
    if (!dw || !dh || !sw || !sh)
        return TRUE;
    if (!fx && !fy && dw == sw && dh == sh) {
        blt_out(dc, dx, dy, dw, dh, sdc, sx, sy, rop);
        return TRUE;
    }
    if (fx) {
        int p[4], q[4];                 /* which of the two ends first is the far one */
        p[0] = x; p[1] = y; p[2] = x + w; p[3] = y + h;
        q[0] = xs; q[1] = ys; q[2] = xs + ws; q[3] = ys + hs;
        dc_lp_to_sp(dc, p, 2);
        dc_lp_to_sp(sdc, q, 2);
        if (p[2] < p[0])
            dx++;
        if (q[2] < q[0])
            sx++;
    }
    if (fy) {
        int p[4], q[4];
        p[0] = x; p[1] = y; p[2] = x + w; p[3] = y + h;
        q[0] = xs; q[1] = ys; q[2] = xs + ws; q[3] = ys + hs;
        dc_lp_to_sp(dc, p, 2);
        dc_lp_to_sp(sdc, q, 2);
        if (p[3] < p[1])
            dy++;
        if (q[3] < q[1])
            sy++;
    }
    /* GD18: a source rectangle larger than the bitmap is refused */
    if (sdc->flags & DCF_MEMORY) {
        LPPBITMAP pb = sdc->lpPDevice;
        if (sw > pb->bmWidth || sh > pb->bmHeight)
            return FALSE;
    }
    return stretch_blt(dc, dx, dy, dw, dh, sdc, sx, sy, sw, sh, fx, fy, rop);
}

BOOL GDIAPI StretchBlt(HDC hdc, int x, int y, int w, int h, HDC hsrc, int xs, int ys,
                       int ws, int hs, DWORD rop)                  /* GDI.35 */
{
    MF_DRAW(mf_blt(mf, x, y, w, h, hsrc, xs, ys, ws, hs, rop, 1))
    if (!NEEDS_SRC(rop))                /* (GD18: with no source DC at all, 0) */
        return hsrc ? PatBlt(hdc, x, y, w, h, rop) : FALSE;
    return blt_scaled(hdc, x, y, w, h, hsrc, xs, ys, ws, hs, rop, FALSE);
}

/* USER's window frames (Schulman ch. 8: the driver's FastBorder) */
BOOL GDIAPI FastWindowFrame(HDC hdc, const RECT __far *rc, int xw, int yw, DWORD rop) /* GDI.400 */
{
    LPDC dc = rc ? dc_out(hdc) : 0;
    DRVFASTBORDER fn;
    LPRGN rao;
    RECT r;
    WORD k;
    WORD res = 0;
    if (!dc)
        return FALSE;
    fn = (DRVFASTBORDER)dc->dev->fn[DRV_FASTBORDER];
    if (!fn)
        return FALSE;
    r.left = rc->left + dc->dcOrg.x;
    r.top = rc->top + dc->dcOrg.y;
    r.right = rc->right + dc->dcOrg.x;
    r.bottom = rc->bottom + dc->dcOrg.y;
    rao = dc_rao(dc);
    for (k = 0; k < rao->n; k++) {
        RECT c;
        rao = rgn_ptr(dc->hRao);
        c = rao->n == 1 ? rao->box : rao->r[k];
        res = fn(&r, xw, yw, rop, dc->lpPDevice, dc_pbrush(dc), &dc->dm, &c);
    }
    dc_update_bounds(dc, r.left, r.top, r.right, r.bottom);
    return res;
}

/* ---- pixels ---- */

COLORREF GDIAPI SetPixel(HDC hdc, int x, int y, COLORREF c)        /* GDI.31 */
{
    LPDC dc = dc_draw(hdc);
    int p[2];
    DWORD pc, rgb;
    MF_DRAW(mf_rec4(mf, MR_SETPIXEL, LOWORD(c), HIWORD(c), y, x))
    if (!dc)
        return (COLORREF)-1L;
    p[0] = x;
    p[1] = y;
    dc_lp_to_dp(dc, p, 1);
    p[0] += dc->dcOrg.x;
    p[1] += dc->dcOrg.y;
    if (pal_on(dc))                     /* a palette device: pal.c */
        rgb = pal_rgb(((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice,
                                                                 pal_color(dc, c), &pc));
    else
        rgb = ((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, dev_rgb(dc, c), &pc);
    if (!PtInRegion(dc->hRao, p[0], p[1]))
        return (COLORREF)-1L;
    ((DRVPIXEL)dc->dev->fn[DRV_PIXEL])(dc->lpPDevice, p[0], p[1], pc, &dc->dm);
    dc_update_bounds(dc, p[0], p[1], p[0] + 1, p[1] + 1);
    return rgb;
}

COLORREF GDIAPI GetPixel(HDC hdc, int x, int y)                    /* GDI.83 */
{
    LPDC dc = dc_draw(hdc);
    int p[2];
    DWORD pc;
    if (mf_dc(hdc) || !hdc)             /* GD9; NULL: 0 (US50) */
        return 0;
    if (!dc)
        return (COLORREF)-1L;
    p[0] = x;
    p[1] = y;
    dc_lp_to_dp(dc, p, 1);
    p[0] += dc->dcOrg.x;
    p[1] += dc->dcOrg.y;
    if (!PtInRegion(dc->hRao, p[0], p[1]))
        return (COLORREF)-1L;
    pc = ((DRVPIXEL)dc->dev->fn[DRV_PIXEL])(dc->lpPDevice, p[0], p[1], 0, 0);
    if (pal_on(dc))
        return pal_rgb(((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, pc, 0));
    return ((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, pc, 0);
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

/* GD9: a region call on a metafile DC records the region (and brush)
   in its object table, then the call with their slots */
static BOOL mf_rgn(HDC hdc, WORD fn, HRGN hrgn, HBRUSH hbr)
{
    int r = mf_slot(hdc, hrgn), b = hbr ? mf_slot(hdc, hbr) : 0;
    if (r < 0 || b < 0)
        return FALSE;
    return hbr ? mf_rec2(hdc, fn, r, b) : mf_rec1(hdc, fn, r);
}

BOOL GDIAPI FillRgn(HDC hdc, HRGN hrgn, HBRUSH hbr)                /* GDI.40 */
{
    MF_DRAW(mf_rgn(mf, MR_FILLREGION, hrgn, hbr))
    if (!hbr)
        return FALSE;
    return rgn_blt(hdc, hrgn, hbr, 0x00F00021L);
}

BOOL GDIAPI PaintRgn(HDC hdc, HRGN hrgn)                           /* GDI.43 */
{
    MF_DRAW(mf_rgn(mf, MR_PAINTREGION, hrgn, 0))
    return rgn_blt(hdc, hrgn, 0, 0x00F00021L);
}

BOOL GDIAPI InvertRgn(HDC hdc, HRGN hrgn)                          /* GDI.42 */
{
    MF_DRAW(mf_rgn(mf, MR_INVERTREGION, hrgn, 0))
    return rgn_blt(hdc, hrgn, 0, 0x00550009L);
}

/**
 * @brief Frames a region: the region less the pixels whose four corners
 *        (w, h) away, one up left and so on, are all inside too (GD18,
 *        "clip": the frames of a two-rectangle region and of an ellipse).
 *
 * In a mapping that scales, 3.1 takes the widths in device units but the
 * region's own coordinates as logical ones, so that a frame is wider than
 * asked by the square of the scale; as it does, so does this.
 */
BOOL GDIAPI FrameRgn(HDC hdc, HRGN hrgn, HBRUSH hbr, int w, int h) /* GDI.41 */
{
    HRGN a, b, frame;
    BOOL r;
    int i;
    if (mf_dc(hdc))                     /* GD9: 3.1 records nothing, 0 */
        return FALSE;
    {
        LPDC dc = dc_get(hdc);
        LPRGN rg = rgn_ptr(hrgn);
        if (!dc || !rg || !rg->n || !hbr)
            return FALSE;
        w = dc_scale_x(dc, w);
        h = dc_scale_y(dc, h);
    }
    a = rgn_new(0, 0, 0, 0);
    b = rgn_new(0, 0, 0, 0);
    frame = rgn_new(0, 0, 0, 0);
    rgn_copy(a, hrgn);
    for (i = 0; i < 4; i++) {
        rgn_copy(b, hrgn);
        rgn_offset(b, i & 1 ? w : -w, i & 2 ? h : -h);
        rgn_combine(a, a, b, RGN_AND);
    }
    rgn_combine(frame, hrgn, a, RGN_DIFF);
    r = FillRgn(hdc, frame, hbr);
    rgn_free(a);
    rgn_free(b);
    rgn_free(frame);
    return r;
}
