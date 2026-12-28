/*
 * draw.c - lines and shapes.
 *
 * VGA.DRV draws polylines (also styled ones: dpLines LC_POLYLINE |
 * LC_STYLED) and scan lines (dpPolygonals PC_SCANLINE) only, so GDI breaks
 * every figure into those. Observed on 3.1 (GD3 under GD1, tests/gdi):
 *  - LineTo: one OS_POLYLINE of 2 points, lpClipRect = the line's box
 *    with right and bottom one further (the driver does not draw the last
 *    point); Polyline likewise with all points.
 *  - Rectangle with a pen and R2_COPYPEN: the inside (left+1, top+1 to
 *    right-1, bottom-1) is a driver BitBlt PATCOPY with the brush, then the
 *    border is a closed 5-point OS_POLYLINE (left,top)-(right-1,top)-
 *    (right-1,bottom-1)-(left,bottom-1)-(left,top), clipped to the box. With
 *    the null pen the inside is left, top to right-1, bottom-1. With another
 *    ROP2 the inside is scan lines.
 *  - Polygon: OS_BEGINNSCAN, one OS_SCANLINES per row from the top vertex
 *    to the row above the bottom one (pen NULL, the brush; spans as pairs,
 *    lpClipRect NULL: GDI clips), OS_ENDNSCAN, then the closed outline as a
 *    polyline clipped to the box. Span ends are where the edges' lines, drawn
 *    dot by dot, stand in the row, [left, right) (edge_x).
 *  - Ellipse: scan lines for the inside, then the outline as one polyline
 *    of many points.
 * The geometry of curves and of wide pens was fitted to GD18's pictures
 * ("ell", "arc", "rrect", "pen", "wide", "ellall"; ARCHITECTURE.md 11.17):
 * a quadrant of an ellipse with whole radii, found dot by dot (QUAD), four of
 * them set apart make ellipses and round rectangles (ROUND), whose outline
 * runs counter-clockwise from the right; a wide pen is a polygon that leaves
 * its shape at both ends of a line and the band between (WPEN).
 */
#include "gdi.h"

#define R2_COPYPEN 13

/* ---- output helpers (screen coordinates) ---- */

static int wide_polyline(LPDC dc, POINT __far *p, int n, int w);
static int pen_width(LPDC dc);

static int out_polyline(LPDC dc, POINT __far *p, int n)
{
    DRVOUTPUT fn = (DRVOUTPUT)dc->dev->fn[DRV_OUTPUT];
    LPVOID pen = dc_ppen(dc);
    LPRGN rao = dc_rao(dc);
    RECT box;
    WORD k;
    int i;
    if (n < 2 || !pen)
        return 0;
    if (pen_width(dc) > 1)
        return wide_polyline(dc, p, n, pen_width(dc));
    box.left = box.right = p[0].x;
    box.top = box.bottom = p[0].y;
    for (i = 1; i < n; i++) {
        if (p[i].x < box.left) box.left = p[i].x;
        if (p[i].x > box.right) box.right = p[i].x;
        if (p[i].y < box.top) box.top = p[i].y;
        if (p[i].y > box.bottom) box.bottom = p[i].y;
    }
    if (box.right < 0x7FFF)             /* (a coordinate at the int range's end) */
        box.right++;
    if (box.bottom < 0x7FFF)
        box.bottom++;
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (c.left < box.left) c.left = box.left;
        if (c.top < box.top) c.top = box.top;
        if (c.right > box.right) c.right = box.right;
        if (c.bottom > box.bottom) c.bottom = box.bottom;
        if (c.left >= c.right || c.top >= c.bottom)
            continue;
        fn(dc->lpPDevice, OS_POLYLINE, n, p, pen, 0, &dc->dm, &c);
        rao = rgn_ptr(dc->hRao);
    }
    dc_update_bounds(dc, box.left, box.top, box.right, box.bottom);
    return 1;
}

void spans_begin(SPANS *s, LPDC dc, int usePen)
{
    s->dc = dc;
    s->usePen = usePen;
    s->begun = 0;
    s->npts = 0;
    s->xpen = 0;
    s->clip = 0;
}

/**
 * @brief Spans of one colour, whatever the DC's pen, brush and ROP2 (turned
 *        text): with a solid pen realized for it, as underlines are.
 * @param s  begun; spans_end frees the pen
 * @param c  the colour
 * @return FALSE when there is no memory
 */
BOOL spans_color(SPANS *s, COLORREF c)
{
    LPDC dc = s->dc;
    DRVREALIZE rz = (DRVREALIZE)dc->dev->fn[DRV_REALIZEOBJECT];
    LOGPEN lp;
    WORD size;
    lp.lopnStyle = 0;
    lp.lopnWidth.x = lp.lopnWidth.y = 0;
    lp.lopnColor = dev_rgb(dc, c);
    size = rz ? LOWORD(rz(dc->lpPDevice, OBJ_PEN, &lp, 0, 0)) : 0;
    if (!size || size == 0xFFFF || !(s->xpen = xalloc(size)))
        return FALSE;
    rz(dc->lpPDevice, OBJ_PEN, &lp, xptr(s->xpen), xptr(s->xpen));
    s->dm = dc->dm;
    s->dm.Rop2 = R2_COPYPEN;
    return TRUE;
}

static void spans_flush_row(SPANS *s)
{
    LPDC dc = s->dc;
    DRVOUTPUT fn = (DRVOUTPUT)dc->dev->fn[DRV_OUTPUT];
    LPVOID pen = s->xpen ? xptr(s->xpen) : s->usePen ? dc_ppen(dc) : 0;
    LPVOID br = s->xpen || s->usePen ? 0 : dc_pbrush(dc);
    DRAWMODE __far *dm = s->xpen ? (DRAWMODE __far *)&s->dm : &dc->dm;
    if (s->npts <= 1)
        return;
    if (!s->begun) {
        fn(dc->lpPDevice, OS_BEGINNSCAN, 0, 0, pen, br, dm, 0);
        s->begun = 1;
    }
    fn(dc->lpPDevice, OS_SCANLINES, s->npts, s->pts, pen, br, dm, 0);
    s->npts = 0;
}

/* one row's spans, clipped to the composite region */
void spans_row(SPANS *s, int y, int *xs, int n)
{
    LPDC dc = s->dc;
    LPRGN rao = rgn_ptr(dc->hRao);
    WORD k;
    int i;
    s->npts = 0;
    if (s->clip && (y < s->clip->top || y >= s->clip->bottom))
        return;
    for (k = 0; k < rao->n; k++) {
        RECT __far * c = &rao->r[k];
        if (y < c->top || y >= c->bottom)
            continue;
        for (i = 0; i + 1 < n; i += 2) {
            int a = max(xs[i], c->left), b = min(xs[i + 1], c->right);
            if (s->clip) {
                a = max(a, s->clip->left);
                b = min(b, s->clip->right);
            }
            /* a zero-width span is passed on only inside the clip
               rectangle: outside it, clipping inverts it (a > b) */
            if (a >= b && !(a == b && xs[i] == xs[i + 1] && n == 2 && rao->n == 1))
                continue;
            if (s->npts >= 1 + 2 * 64 - 1)
                break;
            if (!s->npts) {
                s->pts[0].x = 0;
                s->pts[0].y = y;
                s->npts = 1;
            }
            s->pts[s->npts].x = a;
            s->pts[s->npts].y = b;
            s->npts++;
            dc_update_bounds(dc, a, y, b, y + 1);
        }
    }
    spans_flush_row(s);
}

void spans_end(SPANS *s)
{
    LPDC dc = s->dc;
    if (s->begun)
        ((DRVOUTPUT)dc->dev->fn[DRV_OUTPUT])(dc->lpPDevice, OS_ENDNSCAN, 0, 0, 0, 0, &dc->dm, 0);
    if (s->xpen)
        xfree(s->xpen);
    s->xpen = 0;
}

static int brush_hollow(LPDC dc)
{
    LPBRUSHOBJ b = obj_sel(dc->hBrush, BRUSH_MAGIC);
    return !b || b->lb.lbStyle == 1;
}

static LPPENOBJ pen_of(LPDC dc)
{
    return obj_sel(dc->hPen, PEN_MAGIC);
}

static int pen_null(LPDC dc)
{
    LPPENOBJ p = pen_of(dc);
    return !p || p->lp.lopnStyle == 5;
}

static int pen_width(LPDC dc)
{
    LPPENOBJ p = pen_of(dc);
    int w;
    if (!p)
        return 1;
    w = dc_scale_x(dc, p->lp.lopnWidth.x);
    if (w < 0)
        w = -w;
    return w <= 1 ? 1 : w;
}

static long isqrt(long v)
{
    long r = 0, b = 1L << 30;
    if (v <= 0)
        return 0;
    while (b > v)
        b >>= 2;
    while (b) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
        b >>= 2;
    }
    return r;
}

static int sat16(long v)
{
    return v < -32768L ? -32768 : v > 32767L ? 32767 : (int)v;
}

/* a buffer of n points in GDI's heaps; 0 when n is negative or more than
   one block holds (the size was counted in a word and wrapped) */
#define PTS_MAX 0x3FC0
static XP pts_alloc(long n)
{
    if (n < 0 || n > PTS_MAX)
        return 0;
    return xalloc((WORD)n * sizeof(POINT));
}

/* an outline polyline built point by point: a point further on in the last
   one's direction takes its place; drawn in pieces of at most PTS_MAX points
   (each piece starts at the last one's end, which the driver leaves undrawn,
   so every pixel is drawn once) */
typedef struct {
    LPDC dc;
    XP h;
    WORD n, cap;
    int dx, dy;                         /* the last step's direction */
    BYTE started, pieces;               /* pieces: some of it is drawn already */
    POINT first;
} OUTLINE;

static int ol_begin(OUTLINE *o, LPDC dc)
{
    o->dc = dc;
    o->n = 0;
    o->started = o->pieces = 0;
    o->dx = o->dy = 0;
    o->cap = 128;
    o->h = pts_alloc(o->cap);
    return o->h != 0;
}

static void ol_add(OUTLINE *o, int x, int y)
{
    POINT __far *p = xptr(o->h);
    int dx = 0, dy = 0;
    if (o->n) {
        long sx = (long)x - p[o->n - 1].x, sy = (long)y - p[o->n - 1].y;
        if (!sx && !sy)
            return;
        /* a direction that can be continued: along an axis, or a dot aslant */
        if (!sx || !sy || ((sx == 1 || sx == -1) && (sy == 1 || sy == -1))) {
            dx = sx > 0 ? 1 : sx ? -1 : 0;
            dy = sy > 0 ? 1 : sy ? -1 : 0;
        }
        if (o->n > 1 && (dx || dy) && dx == o->dx && dy == o->dy) {
            p[o->n - 1].x = x;
            p[o->n - 1].y = y;
            return;
        }
    }
    o->dx = dx;
    o->dy = dy;
    if (o->n == o->cap) {
        XP h = 0;
        if (o->cap < PTS_MAX) {
            WORD cap = o->cap > PTS_MAX / 2 ? PTS_MAX : o->cap * 2;
            h = xrealloc(o->h, cap * sizeof(POINT));
            if (h) {
                o->h = h;
                o->cap = cap;
            }
        }
        p = xptr(o->h);
        if (!h) {
            out_polyline(o->dc, p, o->n);
            o->pieces = 1;
            p = xptr(o->h);
            p[0] = p[o->n - 1];
            o->n = 1;
        }
    }
    if (!o->started) {
        o->started = 1;
        o->first.x = x;
        o->first.y = y;
    }
    p[o->n].x = x;
    p[o->n].y = y;
    o->n++;
}

/* draws the outline, first closed (back to its first point) when asked */
static void ol_end(OUTLINE *o, int close)
{
    if (close && o->started) {
        o->dx = o->dy = 0;
        ol_add(o, o->first.x, o->first.y);
    }
    out_polyline(o->dc, (POINT __far *)xptr(o->h), o->n);
    xfree(o->h);
}

/* points from logical to screen coordinates, in a local buffer */
static XP to_screen(LPDC dc, const POINT __far *p, int n, int close)
{
    XP h = pts_alloc((long)n + 1);
    POINT __far *q;
    int i;
    if (!h)
        return 0;
    q = (POINT __far *)xptr(h);
    for (i = 0; i < n; i++)
        q[i] = p[i];
    dc_lp_to_sp(dc, (int __far *)(POINT __far *)q, n);
    if (close)
        q[n] = q[0];
    return h;
}

/* ---- polygons: spans by edge crossings at each row ---- */

/**
 * @brief Where a polygon's edge stands in a row, as 3.1's (GD18, "wide":
 *        the triangle without a pen, wide lines).
 *
 * The edge is a line of dots from its upper end: a steep one has one dot in
 * the row, the nearest (a half goes right); a flat one a run of them, of
 * which the last counts, but in the upper end's own row the first.
 *
 * @param a the upper end
 * @param b the lower end (a.y < b.y)
 * @param y the row, a.y <= y < b.y
 * @return the x, the end of the int range when it is beyond
 */
static int edge_x(POINT a, POINT b, int y)
{
    long dx = (long)b.x - a.x, q;
    unsigned long adx = (unsigned long)(dx < 0 ? -dx : dx);
    unsigned long den = (unsigned long)((long)b.y - a.y);
    unsigned long m = (unsigned long)((long)y - a.y) * adx, rem;    /* (32 bits: ends 65535 apart) */
    if (y == a.y)
        return a.x;
    q = (long)(m / den);
    rem = m % den;
    if (adx > den)
        q += (2 * rem + adx - 1) / (2 * den);
    else if (dx < 0 ? 2 * rem > den : 2 * rem >= den)
        q++;
    q = dx < 0 ? a.x - q : a.x + q;
    return q < -32768L ? -32768 : q > 32767L ? 32767 : (int)q;
}

/* fill a polygon (screen coordinates), rows top..bottom-1 */
/* polygons together (PolyPolygon: one fill of all their edges), each of
   cnt[k] points; closed: with the edge from the last point to the first */
static void fill_polys(SPANS *s, POINT __far *p, const int __far *cnt, int npoly, int winding,
                       int closed)
{
    int ymin = p[0].y, ymax = p[0].y, y, i, j, k, base, n, total = 0;
    int xs[2 * 64], dirs[2 * 64];
    for (k = 0; k < npoly; k++)
        total += cnt[k];
    for (i = 1; i < total; i++) {
        if (p[i].y < ymin) ymin = p[i].y;
        if (p[i].y > ymax) ymax = p[i].y;
    }
    {
        /* only the rows of the composite region's box: spans_row draws
           nothing on the others (every caller came through dc_out) */
        LPRGN rao = rgn_ptr(s->dc->hRao);
        if (rao) {
            if (ymin < rao->box.top)
                ymin = rao->box.top;
            if (ymax > rao->box.bottom)
                ymax = rao->box.bottom;
        }
    }
    for (y = ymin; y < ymax; y++) {
        int m = 0, out[2 * 64], no = 0;
        for (k = 0, base = 0; k < npoly; base += cnt[k], k++)
        for (n = cnt[k], i = 0; i < (closed ? n : n - 1) && m < 2 * 64; i++) {
            POINT a = p[base + i], b = p[base + (i + 1) % n];
            int d = 1;
            if (a.y == b.y)
                continue;
            if (a.y > b.y) {
                POINT t = a;
                a = b;
                b = t;
                d = -1;
            }
            if (y < a.y || y >= b.y)
                continue;
            xs[m] = edge_x(a, b, y);
            dirs[m] = d;
            m++;
        }
        /* sort by x */
        for (i = 1; i < m; i++)
            for (j = i; j > 0 && xs[j - 1] > xs[j]; j--) {
                int t = xs[j]; xs[j] = xs[j - 1]; xs[j - 1] = t;
                t = dirs[j]; dirs[j] = dirs[j - 1]; dirs[j - 1] = t;
            }
        if (!winding) {
            for (i = 0; i + 1 < m; i += 2) {
                out[no++] = xs[i];
                out[no++] = xs[i + 1];
            }
        } else {
            int w = 0;
            for (i = 0; i < m; i++) {
                int was = w;
                w += dirs[i];
                if (!was && w)
                    out[no++] = xs[i];
                else if (was && !w)
                    out[no++] = xs[i];
            }
        }
        spans_row(s, y, out, no);
    }
}

void fill_polygon(SPANS *s, POINT __far *p, int n, int winding)
{
    fill_polys(s, p, (const int __far *)&n, 1, winding, 1);
}

/* ---- ellipses and round rectangles ---- */

/* An ellipse too big for quad_walk's 32 bits, by its equation (UNVERIFIED:
   3.1's dots at that size). The pixels of an ellipse in the box l, t, r, b
   (right and bottom exclusive), row y: [*x0, *x1] inclusive: pixel (x, y) is
   in when ((x - cx) / a)^2 + ((y - cy) / b)^2 <= 1.02 with cx, cy the box's
   centre pixel position ((l + r - 1) / 2) and a, b half its width and
   height. */
static void ellipse_row(int l, int t, int r, int b, int y, int *x0, int *x1)
{
    long A = (long)r - l, B = (long)b - t;  /* 2a, 2b */
    long Y = 2L * y - ((long)t + b - 1);   /* 2 (y - cy) */
    long num, lim, lo, hi, mid, c, X0, X1;
    int k = 0;
    if (A <= 0 || B <= 0) {
        *x0 = l;
        *x1 = r - 1;
        return;
    }
    /* the squares below fit in 32 bits up to 45000 (1.02 x 45000^2 <
       2^31); a wider box is computed at half size (B with Y; A, then the
       result doubled: a pixel or two at that size) */
    if (B > 45000L) {
        B /= 2;
        Y /= 2;
    }
    if (A > 45000L) {
        A /= 2;
        k = 1;
    }
    /* (X / A)^2 + (Y / B)^2 <= 1.02, X = 2 (x - cx): X^2 <= A^2 (1.02 B^2 - Y^2) / B^2 */
    num = B * B + B * B / 50 - Y * Y;     /* 1.02 B^2 (102 B^2 overflowed past B = 4588) */
    if (num < 0) {
        *x0 = 1;
        *x1 = 0;
        return;
    }
    lim = num / B * A + num % B * A / B;
    lim = lim / B * A + lim % B * A / B;
    lo = 0;
    hi = A + 1;
    while (lo < hi) {
        mid = (lo + hi + 1) / 2;
        if ((unsigned long)mid * mid <= (unsigned long)lim)
            lo = mid;
        else
            hi = mid - 1;
    }
    lo <<= k;
    /* x with |2x - (l + r - 1)| <= lo (in 32 bits: l + r - 1 is not an int) */
    c = (long)l + r - 1;
    X0 = (c - lo + 1) >> 1;
    X1 = (c + lo) >> 1;
    *x0 = X0 < l ? l : (int)X0;
    *x1 = X1 > r - 1 ? r - 1 : (int)X1;
}

/* A quadrant of an ellipse's outline with whole radii a and b: for each row
   d dots from the centre, 0 to b, the outermost dot's x (t). The row's dots
   reach in to the one after the next row's outermost (quad_in). */
typedef struct {
    int a, b;
    XP h;                               /* b + 1 ints, or 0: no room, by the equation */
} QUAD;

/** @brief Row d's outermost dot by the ellipse's equation. */
static int quad_equation(int a, int b, int d)
{
    int x0, x1;
    if (!a || !b)
        return a;
    if (a > 16383 || b > 16383) {       /* (the box in ints) */
        ellipse_row(0, 0, (a >> 1) * 2 + 1, (b >> 1) * 2 + 1, (b >> 1) - (d >> 1), &x0, &x1);
        return x1 < x0 ? 0 : min((x1 - (a >> 1)) * 2, a);
    }
    ellipse_row(0, 0, 2 * a + 1, 2 * b + 1, b - d, &x0, &x1);
    return x1 < x0 ? 0 : x1 - a;
}

/**
 * @brief A finished row of quad_walk's: its outermost dot noted.
 * @param t    the table
 * @param y    the row
 * @param x    its outermost dot
 * @param prev the last row's (one further out), -1 before the first
 * @param turn nonzero when the quadrant is walked with its axes exchanged:
 *             x is then a row, and each dot of the run is noted there
 */
static void quad_put(int __far *t, int y, int x, int *prev, int turn)
{
    if (turn) {
        int i = *prev < x ? *prev + 1 : x;
        for (; i <= x; i++)
            if (t[i] < 0)
                t[i] = y;
    } else
        t[y] = x;
    *prev = x;
}

/**
 * @brief The quadrant's dots, 3.1's way (GD18, "ellall" and "ellext": every
 *        size from 2 to 13 and all radii from 1 to 28 agree).
 *
 * From the top (0, b), a <= b: while the curve is flatter than 45 degrees
 * each step goes right, and down too when the point midway between the two
 * dots is outside; then each step goes down, and right when the point half
 * a dot to the right is still inside. The dot where the two meet is left out
 * when the next step goes straight down.
 *
 * @param t    the table, all -1
 * @param a    the smaller radius, at least 1
 * @param b    the other; a * b * b below 2^27
 * @param turn see quad_put
 */
static void quad_walk(int __far *t, int a, int b, int turn)
{
    long a2 = (long)a * a, b2 = (long)b * b;
    long dx = 0, dy = 2 * a2 * b, d = 4 * b2 - 4 * a2 * b + a2, e;
    int x = 0, y = b, row = b, v = 0, prev = -1;
    while (dx < dy) {
        int flat = d < 0;
        x++;
        dx += 2 * b2;
        if (flat)
            d += 4 * (dx + b2);
        else {
            quad_put(t, row, min(v, a), &prev, turn);
            y--;
            dy -= 2 * a2;
            d += 4 * (dx + b2 - dy);
        }
        /* (e: the test of the steps down, at (x + 1/2, y - 1)) */
        if (flat && dx >= dy && d - b2 * (4L * x + 3) - a2 * (4L * y - 3) >= 0)
            ;
        else {
            row = y;
            v = x;
        }
    }
    e = d - b2 * (4L * x + 3) - a2 * (4L * y - 3);
    while (y > 0) {
        quad_put(t, row, min(v, a), &prev, turn);
        y--;
        if (e < 0) {
            x++;
            e += 8 * b2 * x;
        }
        e -= 4 * a2 * (2L * y - 1);
        row = y;
        v = x;
    }
    quad_put(t, 0, a, &prev, turn);
}

/** @brief A quadrant's table made; radii 0 and up. */
static void quad_begin(QUAD *q, int a, int b)
{
    long big = max(a, b), i;
    int __far *t;
    q->a = a;
    q->b = b;
    q->h = b < 0x7F00 ? xalloc((WORD)(b + 1) * sizeof(int)) : 0;
    if (!q->h)
        return;
    t = xptr(q->h);
    if (a && b && big * big < 0x8000000L / min(a, b)) {
        for (i = 0; i <= b; i++)
            t[(WORD)i] = -1;
        if (a <= b)
            quad_walk(t, a, b, 0);
        else
            quad_walk(t, b, a, 1);
    } else
        for (i = 0; i <= b; i++)
            t[(WORD)i] = quad_equation(a, b, (int)i);
}

/** @brief Row d's outermost dot. */
static int quad_out(const QUAD *q, int d)
{
    return q->h ? ((int __far *)xptr(q->h))[d] : quad_equation(q->a, q->b, d);
}

/** @brief Row d's innermost dot of the outline. */
static int quad_in(const QUAD *q, int d)
{
    int x, o;
    if (d >= q->b)
        return 0;
    x = quad_out(q, d);
    o = quad_out(q, d + 1) + 1;
    return min(x, o);
}

static void quad_end(QUAD *q)
{
    if (q->h)
        xfree(q->h);
}

/* A box with four such quadrants in its corners: an ellipse when they fill
   it (radii half of a side less one dot, so that an even side has two middle
   dots), else a round rectangle. */
typedef struct {
    int l, t, r, b;                     /* the box, right and bottom exclusive */
    int xl, xr, yt, yb;                 /* the quadrants' centres */
    QUAD q;
} ROUND;

/**
 * @brief A round box begun (round_end frees it).
 * @param o  receives it
 * @param rc the box, not empty
 * @param a  the corners' radius across, cut to what the box has room for
 * @param b  their radius down
 */
static void round_begin(ROUND *o, const RECT *rc, long a, long b)
{
    long w = (long)rc->right - rc->left, h = (long)rc->bottom - rc->top;
    if (a > (w - 1) / 2)
        a = (w - 1) / 2;
    if (b > (h - 1) / 2)
        b = (h - 1) / 2;
    if (a < 0)
        a = 0;
    if (b < 0)
        b = 0;
    o->l = rc->left;
    o->t = rc->top;
    o->r = rc->right;
    o->b = rc->bottom;
    o->xl = (int)(rc->left + a);
    o->xr = (int)(rc->right - 1 - a);
    o->yt = (int)(rc->top + b);
    o->yb = (int)(rc->bottom - 1 - b);
    quad_begin(&o->q, (int)a, (int)b);
}

static void round_end(ROUND *o)
{
    quad_end(&o->q);
}

/**
 * @brief A row of the inside as 3.1 fills it, the region of the shape too:
 *        rows t to b - 2, from the outline's outermost dot to before the
 *        one on the right, and in the lower half from its innermost ones.
 * @param o  the shape
 * @param y  the row
 * @param xs receives the span
 * @return TRUE unless it is empty
 */
static BOOL round_span(const ROUND *o, int y, int *xs)
{
    int k;
    if (y < o->t || y >= o->b - 1)
        return FALSE;
    k = y <= o->yt ? quad_out(&o->q, o->yt - y) : y < o->yb ? o->q.a : quad_in(&o->q, y - o->yb);
    xs[0] = o->xl - k;
    xs[1] = o->xr + k;
    return xs[0] < xs[1];
}

/**
 * @brief A row between the outline's outermost dots, both of them counted
 *        (what a PS_INSIDEFRAME pen fills between two of: GD18, "wide").
 */
static BOOL round_whole(const ROUND *o, int y, int *xs)
{
    int k;
    if (y < o->t || y >= o->b)
        return FALSE;
    k = y < o->yt ? o->yt - y : y > o->yb ? y - o->yb : 0;
    k = quad_out(&o->q, k);
    xs[0] = o->xl - k;
    xs[1] = o->xr + k + 1;
    return TRUE;
}

/** @brief The rows to draw: only those of the composite region's box. */
static void visible_rows(LPDC dc, int *t, int *b)
{
    LPRGN rao = rgn_ptr(dc->hRao);
    if (rao) {
        if (*t < rao->box.top)
            *t = rao->box.top;
        if (*b > rao->box.bottom)
            *b = rao->box.bottom;
    }
}

/** @brief The inside with the brush. */
static void round_fill(LPDC dc, const ROUND *o)
{
    SPANS s;
    int y, t = o->t, b = o->b, xs[2];
    visible_rows(dc, &t, &b);
    spans_begin(&s, dc, 0);
    for (y = t; y < b; y++)
        if (round_span(o, y, xs))
            spans_row(&s, y, xs, 2);
    spans_end(&s);
}

/* the outline's dots one after the other */
typedef void (*DOTFN)(void *ctx, int x, int y, int quadrant);

/**
 * @brief The outline, counter-clockwise from the right-hand side's middle:
 *        the quadrants upper right, upper left, lower left, lower right (0
 *        to 3). Of the straight pieces between them only the last dot. The
 *        same dot may come twice where two quadrants meet.
 */
static void round_walk(const ROUND *o, DOTFN fn, void *ctx)
{
    int d, x, e, k;
    for (k = 0; k < 4; k++) {
        int cx = k == 0 || k == 3 ? o->xr : o->xl, cy = k < 2 ? o->yt : o->yb;
        int up = !(k & 1), n;
        for (n = 0; n <= o->q.b; n++) {
            d = up ? n : o->q.b - n;
            x = quad_out(&o->q, d);
            /* (in a straight side only its dot, the corner's row apart) */
            e = o->q.b || d ? quad_in(&o->q, d) : 0;
            if (up)
                for (; x >= e; x--)
                    fn(ctx, k == 0 ? cx + x : cx - x, k == 0 ? cy - d : cy + d, k);
            else
                for (; e <= x; e++)
                    fn(ctx, k == 1 ? cx - e : cx + e, k == 1 ? cy - d : cy + d, k);
        }
    }
}

static void dot_add(void *ctx, int x, int y, int quadrant)
{
    (void)quadrant;
    ol_add(ctx, x, y);
}

/**
 * @brief The outline with the pen: one dot wide a polyline of its dots; a
 *        wide pen fills what lies between the shape grown and the shape
 *        shrunk by half the pen, a PS_INSIDEFRAME one what lies between the
 *        shape and the shape shrunk by all of it (GD18, "pen", "wide": exact
 *        for the ellipses and the round rectangles there).
 */
static void round_outline(LPDC dc, const ROUND *o)
{
    int w = pen_width(dc), frame = pen_of(dc)->lp.lopnStyle == 6;
    if (w <= 1) {
        OUTLINE ol;
        if (!ol_begin(&ol, dc))
            return;
        round_walk(o, dot_add, &ol);
        ol_end(&ol, 1);
    } else {
        SPANS s;
        ROUND out, in;
        RECT rc;
        int lo = frame ? 0 : w / 2, hi = (w + 1) / 2, y, t, b, inside;
        BOOL (*span)(const ROUND *, int, int *) = frame ? round_whole : round_span;
        int whole = o->xr - o->xl < 2 && o->yb - o->yt < 2;     /* an ellipse stays one */
        rc.left = sat16((long)o->l - lo);
        rc.top = sat16((long)o->t - lo);
        rc.right = sat16((long)o->r + (frame ? 0 : hi));
        rc.bottom = sat16((long)o->b + (frame ? 0 : hi));
        if (frame)
            lo = hi = w;
        round_begin(&out, &rc, whole ? 0x7FFF : (long)o->q.a + (frame ? 0 : lo),
                    whole ? 0x7FFF : (long)o->q.b + (frame ? 0 : lo));
        rc.left = sat16((long)o->l + hi);
        rc.top = sat16((long)o->t + hi);
        rc.right = sat16((long)o->r - lo);
        rc.bottom = sat16((long)o->b - lo);
        inside = rc.left < rc.right && rc.top < rc.bottom;
        if (inside)
            round_begin(&in, &rc, whole ? 0x7FFF : (long)o->q.a - hi,
                        whole ? 0x7FFF : (long)o->q.b - hi);
        t = out.t;
        b = out.b;
        visible_rows(dc, &t, &b);
        spans_begin(&s, dc, 1);
        for (y = t; y < b; y++) {
            int xs[4], n = 2, k[2];
            if (!span(&out, y, xs))
                continue;
            if (inside && span(&in, y, k)) {
                xs[3] = xs[1];
                xs[1] = k[0];
                xs[2] = k[1];
                n = 4;
            }
            spans_row(&s, y, xs, n);
        }
        spans_end(&s);
        if (inside)
            round_end(&in);
        round_end(&out);
    }
}

/**
 * @brief An ellipse or round rectangle drawn: the inside with the brush, then
 *        the outline with the pen.
 */
static void round_draw(HDC hdc, RECT *rc, long a, long b)
{
    LPDC dc = dc_get(hdc);
    int pen = !pen_null(dc);
    ROUND o;
    round_begin(&o, rc, a, b);
    dc = dc_get(hdc);
    if (!brush_hollow(dc))
        round_fill(dc, &o);
    if (pen)
        round_outline(dc, &o);
    round_end(&o);
}

/* ---- wide pens ----
   Fitted to GD18's lines ("pen", "wide": exact up to 8, for 10 and for 20
   dots, some dots off at the round ends of 9, 13 and 31): a pen up to 5 dots
   is a square, a bigger one the polygon around the dots of a circle, the
   odd ones a dot less on the right and below. A line is the pen at both of
   its ends and the band between the two corners that stand out furthest
   to its sides. */

typedef struct {
    int w, r, lo, hi;                   /* the width, the circle's radius; the pen's rows
                                           go from -lo to before hi */
    XP h;                               /* each row's first dot and the one after its last */
} WPEN;

/** @brief A round pen's half width in row d (0 to r) from its middle. */
static int wp_half(int r, int d)
{
    int t = (2 * r + 5) / 10;           /* (half the flat top's: 1, 1, 1, 2, 3 for r = 4, 5,
                                           7, 10, 16) */
    if (t < 1)
        t = 1;
    if (d >= r)
        return t;
    if (d <= t)
        return r;
    return (int)isqrt((long)r * r - (long)d * d);
}

/** @brief One side's corner is needed: does b lie at or inside a-c? */
static BOOL wp_flat(POINT a, POINT b, POINT c)
{
    return ((long)b.x - a.x) * ((long)c.y - a.y) <= ((long)c.x - a.x) * ((long)b.y - a.y);
}

/**
 * @brief Fills in the pen's rows on one side.
 * @param wp   the pen
 * @param side 0 left, 1 right
 */
static void wp_side(WPEN *wp, int side)
{
    XP hv = pts_alloc((long)wp->lo + wp->hi + 1);
    POINT __far *v;
    POINT __far *row = xptr(wp->h);
    int y, n = 0, i;
    if (!hv)
        return;
    v = xptr(hv);
    row = xptr(wp->h);
    for (y = -wp->lo; y <= wp->hi; y++) {
        POINT c;
        int x = wp_half(wp->r, y < 0 ? -y : y);
        if (side && x > wp->hi)
            x = wp->hi;
        c.x = x;                        /* (the left side mirrored) */
        c.y = y;
        while (n > 1 && wp_flat(v[n - 2], v[n - 1], c))
            n--;
        v[n++] = c;
    }
    for (i = 0; i + 1 < n; i++)
        for (y = v[i].y; y < v[i + 1].y; y++) {
            POINT a = v[i], b = v[i + 1];
            if (!side) {
                a.x = -a.x;
                b.x = -b.x;
                row[y + wp->lo].x = edge_x(a, b, y);
            } else
                row[y + wp->lo].y = edge_x(a, b, y);
        }
    xfree(hv);
}

/** @brief A pen of w dots, w over 1. */
static void wp_begin(WPEN *wp, int w)
{
    wp->w = w;
    wp->h = 0;
    if (w > 5) {
        int i;
        wp->r = wp->lo = (int)(((long)w + 1) / 2);
        wp->hi = w / 2;
        wp->h = pts_alloc((long)wp->lo + wp->hi);
        if (wp->h) {
            for (i = 0; i < wp->lo + wp->hi; i++) {
                POINT __far *p = (POINT __far *)xptr(wp->h) + i;
                p->x = -wp->lo;
                p->y = wp->hi;
            }
            wp_side(wp, 0);
            wp_side(wp, 1);
            return;
        }
    }
    wp->lo = w / 2;                     /* a square (a round one too, without memory) */
    wp->hi = (int)(((long)w + 1) / 2);
}

/** @brief The pen's dots in row y with its middle at c joined to [*a, *b). */
static void wp_dots(const WPEN *wp, POINT c, int y, long *a, long *b)
{
    long d = (long)y - c.y, x0, x1;
    if (d < -(long)wp->lo || d >= wp->hi)
        return;
    if (wp->h) {
        POINT __far *q = (POINT __far *)xptr(wp->h) + (int)(d + wp->lo);
        x0 = (long)c.x + q->x;
        x1 = (long)c.x + q->y;
    } else {
        x0 = (long)c.x - wp->lo;
        x1 = (long)c.x + wp->hi;
    }
    if (x0 >= x1)
        return;
    if (x0 < *a)
        *a = x0;
    if (x1 > *b)
        *b = x1;
}

/**
 * @brief The corners of the pen that stand out furthest to the sides of a
 *        line going down (or level) by dx, dy.
 */
static void wp_corners(const WPEN *wp, long dx, long dy, POINT *a, POINT *b)
{
    if (!wp->h) {
        a->x = wp->hi;
        a->y = dx > 0 ? -wp->lo : wp->hi;
        b->x = -wp->lo;
        b->y = dx > 0 ? wp->hi : -wp->lo;
    } else {
        long best = 0;
        int y, i;
        while (dx > 16383L || dx < -16383L || dy > 16383L) {
            dx /= 2;
            dy /= 2;
        }
        a->x = a->y = 0;
        for (y = -wp->r; y <= wp->r; y++) {
            int x = wp_half(wp->r, y < 0 ? -y : y);
            long v = x * dy - y * dx;
            /* (of a side along the line the corner nearest its middle) */
            if (y == -wp->r || v > best ||
                (v == best && max(x, y < 0 ? -y : y) < max(a->x, a->y < 0 ? -a->y : a->y))) {
                best = v;
                a->x = x;
                a->y = y;
            }
        }
        b->x = -a->x;
        b->y = -a->y;
        /* an odd pen's: a dot less below a flat line, right of a steep one */
        if (wp->w & 1)
            for (i = 0; i < 2; i++) {
                POINT *c = i ? b : a;
                long adx = dx < 0 ? -dx : dx;
                if (adx > dy && c->y > 0)
                    c->y--;
                if (dy > adx && c->x > 0)
                    c->x--;
                if (c->x > wp->hi)
                    c->x = wp->hi;
                if (c->y > wp->hi)
                    c->y = wp->hi;
            }
    }
}

/** @brief One line with the pen. */
static void wp_line(SPANS *s, const WPEN *wp, POINT p, POINT q)
{
    POINT a, b, v[4];
    int y, t, e, i, band;
    if (p.y > q.y) {
        POINT c = p;
        p = q;
        q = c;
    }
    band = p.x != q.x || p.y != q.y;
    if (band) {
        wp_corners(wp, (long)q.x - p.x, (long)q.y - p.y, &a, &b);
        v[0].x = sat16((long)p.x + a.x); v[0].y = sat16((long)p.y + a.y);
        v[1].x = sat16((long)q.x + a.x); v[1].y = sat16((long)q.y + a.y);
        v[2].x = sat16((long)q.x + b.x); v[2].y = sat16((long)q.y + b.y);
        v[3].x = sat16((long)p.x + b.x); v[3].y = sat16((long)p.y + b.y);
    }
    t = sat16((long)p.y - wp->lo);
    e = sat16((long)q.y + wp->hi);
    visible_rows(s->dc, &t, &e);
    for (y = t; y < e; y++) {
        long x0 = 0x7FFFFFFFL, x1 = -0x7FFFFFFFL;
        wp_dots(wp, p, y, &x0, &x1);
        wp_dots(wp, q, y, &x0, &x1);
        for (i = 0; band && i < 4; i++) {
            POINT c = v[i], d = v[(i + 1) & 3];
            int x;
            if (c.y > d.y) {
                POINT h = c;
                c = d;
                d = h;
            }
            if (y < c.y || y >= d.y)
                continue;
            x = edge_x(c, d, y);
            if (x < x0)
                x0 = x;
            if (x > x1)
                x1 = x;
        }
        if (x0 < x1) {
            int xs[2];
            xs[0] = sat16(x0);
            xs[1] = sat16(x1);
            spans_row(s, y, xs, 2);
        }
    }
}

static int wide_polyline(LPDC dc, POINT __far *p, int n, int w)
{
    SPANS s;
    WPEN wp;
    int i;
    wp_begin(&wp, w);
    spans_begin(&s, dc, 1);
    for (i = 0; i + 1 < n; i++)
        wp_line(&s, &wp, p[i], p[i + 1]);
    spans_end(&s);
    if (wp.h)
        xfree(wp.h);
    return 1;
}

/* ---- API ---- */

static void dev_box(LPDC dc, int l, int t, int r, int b, RECT *o)
{
    int p[4];
    p[0] = l;
    p[1] = t;
    p[2] = r;
    p[3] = b;
    dc_lp_to_sp(dc, p, 2);
    o->left = min(p[0], p[2]);
    o->right = max(p[0], p[2]);
    o->top = min(p[1], p[3]);
    o->bottom = max(p[1], p[3]);
}

BOOL GDIAPI LineTo(HDC hdc, int x, int y)                         /* GDI.19 */
{
    LPDC dc = dc_draw(hdc);
    POINT p[2];
    MF_DRAW(mf_rec2(mf, MR_LINETO, y, x))
    if (!dc)
        return FALSE;
    p[0] = dc->cur;
    p[1].x = x;
    p[1].y = y;
    dc->cur = p[1];
    if (pen_null(dc))
        return TRUE;
    dc_lp_to_sp(dc, (int __far *)p, 2);
    out_polyline(dc, p, 2);
    return TRUE;
}

BOOL GDIAPI Polyline(HDC hdc, const POINT __far *pts, int n)      /* GDI.37 */
{
    LPDC dc = dc_draw(hdc);
    XP h;
    int i, k;
    MF_DRAW(mf_poly(mf, MR_POLYLINE, pts, n))
    if (!dc || n < 2)
        return FALSE;
    if (pen_null(dc))
        return TRUE;
    /* in pieces of what one block holds, each from the last one's end
       (GD5 on 3.1: 16383 points are drawn) */
    for (i = 0; i < n - 1; i += k - 1) {
        k = n - i > PTS_MAX - 1 ? PTS_MAX - 1 : n - i;   /* (to_screen takes one more) */
        h = to_screen(dc, pts + i, k, 0);
        if (!h)
            return FALSE;
        dc = dc_get(hdc);
        out_polyline(dc, (POINT __far *)xptr(h), k);
        xfree(h);
    }
    return TRUE;
}

/* the frame of a box with a wide pen: four filled bands */
static void wide_frame(LPDC dc, RECT *r, int w)
{
    SPANS s;
    int y, in = w / 2, out_ = (w - 1) / 2;
    int L = r->left - in, T = r->top - in, R = r->right - 1 + out_ + 1, B = r->bottom - 1 + out_ + 1;
    spans_begin(&s, dc, 1);
    for (y = T; y < B; y++) {
        int xs[4];
        if (y < T + w || y >= B - w || R - L <= 2 * w) {    /* (the sides meet: one span) */
            xs[0] = L;
            xs[1] = R;
            spans_row(&s, y, xs, 2);
        } else {
            xs[0] = L;
            xs[1] = L + w;
            xs[2] = R - w;
            xs[3] = R;
            spans_row(&s, y, xs, 4);
        }
    }
    spans_end(&s);
}

BOOL GDIAPI Rectangle(HDC hdc, int l, int t, int r, int b)        /* GDI.27 */
{
    LPDC dc = dc_draw(hdc);
    RECT rc;
    int nopen, w;
    MF_DRAW(mf_rec4(mf, MR_RECTANGLE, b, r, t, l))
    if (!dc)
        return FALSE;
    dev_box(dc, l, t, r, b, &rc);
    if (rc.left == rc.right || rc.top == rc.bottom)
        return TRUE;                    /* GD5 on 3.1: nothing drawn */
    nopen = pen_null(dc);
    w = nopen ? 0 : pen_width(dc);
    if (!nopen && pen_of(dc)->lp.lopnStyle == 6 && w > 1) {   /* PS_INSIDEFRAME */
        rc.left += w / 2;
        rc.top += w / 2;
        rc.right -= (w - 1) / 2;
        rc.bottom -= (w - 1) / 2;
    }
    if (!brush_hollow(dc)) {
        RECT in = rc;
        if (!nopen) {
            in.left++;
            in.top++;
        }
        in.right--;
        in.bottom--;
        if (in.left < in.right && in.top < in.bottom) {
            if (dc->dm.Rop2 == R2_COPYPEN) {
                LPRGN rao = dc_rao(dc);
                WORD k;
                DRVBITBLT fn = (DRVBITBLT)dc->dev->fn[DRV_BITBLT];
                LPVOID br = dc_pbrush(dc);
                for (k = 0; k < rao->n; k++) {
                    RECT c = rao->r[k];
                    if (c.left < in.left) c.left = in.left;
                    if (c.top < in.top) c.top = in.top;
                    if (c.right > in.right) c.right = in.right;
                    if (c.bottom > in.bottom) c.bottom = in.bottom;
                    if (c.left < c.right && c.top < c.bottom)
                        fn(dc->lpPDevice, c.left, c.top, 0, 0, 0, c.right - c.left,
                           c.bottom - c.top, 0x00F00021L, br, &dc->dm);
                    rao = rgn_ptr(dc->hRao);
                }
                dc_update_bounds(dc, in.left, in.top, in.right, in.bottom);
            } else {
                SPANS s;
                int y;
                spans_begin(&s, dc, 0);
                for (y = in.top; y < in.bottom; y++) {
                    int xs[2];
                    xs[0] = in.left;
                    xs[1] = in.right;
                    spans_row(&s, y, xs, 2);
                }
                spans_end(&s);
            }
        }
    }
    if (!nopen) {
        if (w > 1)
            wide_frame(dc, &rc, w);
        else {
            POINT p[5];
            p[0].x = rc.left;      p[0].y = rc.top;
            p[1].x = rc.right - 1; p[1].y = rc.top;
            p[2].x = rc.right - 1; p[2].y = rc.bottom - 1;
            p[3].x = rc.left;      p[3].y = rc.bottom - 1;
            p[4] = p[0];
            out_polyline(dc, p, 5);
        }
    }
    return TRUE;
}

static BOOL polygon(HDC hdc, const POINT __far *pts, int n, int close_outline)
{
    LPDC dc = dc_draw(hdc);
    XP h;
    POINT __far *q;
    if (!dc || n < 0)
        return FALSE;
    if (n < 2)
        return TRUE;                    /* GD18 ("draw"): nothing drawn, TRUE */
    h = to_screen(dc, pts, n, 1);
    if (!h)
        return FALSE;
    dc = dc_get(hdc);
    q = (POINT __far *)xptr(h);
    if (!brush_hollow(dc) && n > 2) {
        SPANS s;
        spans_begin(&s, dc, 0);
        fill_polygon(&s, q, n, dc->polyFill == 2);
        spans_end(&s);
    }
    if (!pen_null(dc) && close_outline)
        out_polyline(dc, (POINT __far *)q, n + 1);
    xfree(h);
    return TRUE;
}

BOOL GDIAPI Polygon(HDC hdc, const POINT __far *pts, int n)       /* GDI.36 */
{
    MF_DRAW(mf_poly(mf, MR_POLYGON, pts, n))
    return polygon(hdc, pts, n, 1);
}

/* GD5 on 3.1: the polygons are filled together (one fill of all their
   edges, so a polygon inside another is a hole with ALTERNATE), and, as
   the SDK says, not closed: neither the outlines nor the fill have an
   edge back to a polygon's first point */
BOOL GDIAPI PolyPolygon(HDC hdc, const POINT __far *pts, const int __far *counts, int n) /* GDI.450 */
{
    LPDC dc = dc_draw(hdc);
    long total = 0;
    int i, base;
    XP h;
    MF_DRAW(mf_polypoly(mf, pts, counts, n))
    if (!dc || n <= 0)
        return FALSE;
    for (i = 0; i < n; i++) {
        if (counts[i] < 0)
            return FALSE;
        total += counts[i];
    }
    if (total < 2 || total >= PTS_MAX)
        return FALSE;
    h = to_screen(dc, pts, (int)total, 0);
    if (!h)
        return FALSE;
    dc = dc_get(hdc);
    if (!brush_hollow(dc) && total > 2) {
        SPANS s;
        spans_begin(&s, dc, 0);
        fill_polys(&s, (POINT __far *)xptr(h), counts, n, dc->polyFill == 2, 0);
        spans_end(&s);
    }
    if (!pen_null(dc))
        for (i = 0, base = 0; i < n; base += counts[i], i++)
            if (counts[i] >= 2)
                out_polyline(dc, (POINT __far *)xptr(h) + base, counts[i]);
    xfree(h);
    return TRUE;
}

/* GD5 on 3.1: an 8000 x 8000 ellipse is drawn, 10000 x 10000 fails, 10000 x
   64 is drawn; an 18064 x 18064 arc fails, a round rectangle of that size
   does not. UNVERIFIED: the limit; here the product of the half axes up to
   2^24 */
#define CURVE_TOO_BIG(rc) \
    ((((long)(rc).right - (rc).left) / 2) * (((long)(rc).bottom - (rc).top) / 2) > 0x1000000L)

/**
 * @brief The box of an ellipse, round rectangle or arc.
 * @return FALSE for one with no dot between its edges, which 3.1 refuses
 *         (GD18, "draw": Ellipse(5, 5, 6, 6) answers 0)
 */
static BOOL curve_box(LPDC dc, int l, int t, int r, int b, RECT *rc)
{
    dev_box(dc, l, t, r, b, rc);
    return (long)rc->right - rc->left > 1 && (long)rc->bottom - rc->top > 1;
}

BOOL GDIAPI Ellipse(HDC hdc, int l, int t, int r, int b)          /* GDI.24 */
{
    LPDC dc = dc_draw(hdc);
    RECT rc;
    MF_DRAW(mf_rec4(mf, MR_ELLIPSE, b, r, t, l))
    if (!dc || !curve_box(dc, l, t, r, b, &rc))
        return FALSE;
    if (CURVE_TOO_BIG(rc))
        return FALSE;
    round_draw(hdc, &rc, 0x7FFF, 0x7FFF);
    return TRUE;
}

/**
 * @brief RoundRect: a rectangle whose corners are quadrants of an ellipse
 *        ew across and eh high (their radii half of it, cut: GD18, "rrect").
 */
BOOL GDIAPI RoundRect(HDC hdc, int l, int t, int r, int b, int ew, int eh) /* GDI.28 */
{
    LPDC dc = dc_draw(hdc);
    RECT rc;
    long w, h;
    MF_DRAW(mf_rec6(mf, MR_ROUNDRECT, eh, ew, b, r, t, l))
    if (!dc || !curve_box(dc, l, t, r, b, &rc))
        return FALSE;
    w = dc_scale_x(dc, ew);
    h = dc_scale_y(dc, eh);
    if (w < 0)
        w = -w;
    if (h < 0)
        h = -h;
    round_draw(hdc, &rc, w / 2, h / 2);
    return TRUE;
}

/* ---- arcs ----
   The outline's dots, counter-clockwise, from the first at or after the
   start radial to the first at or after the end radial, both through the
   box's middle; the last dot is a line's end, not drawn (GD18, "arc",
   "pie", "chord": exact but for one dot at the end of some). */

typedef struct {
    int rx, ry, cx, cy, q;              /* the radial, y upwards; the middle; its quadrant */
    long i, at;                         /* the dots so far; the one found, or -1 */
} RADIAL;

static void dot_radial(void *ctx, int x, int y, int k)
{
    RADIAL *a = ctx;
    if (a->at < 0) {
        if (k == a->q) {
            int px = x - a->cx, py = a->cy - y;
            if ((long)a->rx * py - (long)a->ry * px >= 0)
                a->at = a->i;
        } else if (a->q < 3 && k == a->q + 1)
            a->at = a->i;
    }
    a->i++;
}

/** @brief The number of the outline's dot a radial through (x, y) meets. */
static long radial_at(const ROUND *o, long x, long y, long *total)
{
    RADIAL a;
    long rx, ry;
    a.cx = (int)(((long)o->xl + o->xr + 1) >> 1);
    a.cy = (int)(((long)o->yt + o->yb + 1) >> 1);
    /* its quadrant about the true middle (two dots for even sides) */
    rx = 2 * x - ((long)o->xl + o->xr);
    ry = ((long)o->yt + o->yb) - 2 * y;
    a.q = rx > 0 && ry >= 0 ? 0 : rx <= 0 && ry > 0 ? 1 : rx < 0 ? 2 : 3;
    rx = x - a.cx;
    ry = a.cy - y;
    while (rx > 16383 || rx < -16383 || ry > 16383 || ry < -16383) {
        rx /= 2;
        ry /= 2;
    }
    a.rx = (int)rx;
    a.ry = (int)ry;
    a.i = 0;
    a.at = -1;
    round_walk(o, dot_radial, &a);
    *total = a.i;
    return a.at < 0 ? 0 : a.at;
}

typedef struct {
    OUTLINE ol;
    long i, from, to;
} ARCDOTS;

static void dot_arc(void *ctx, int x, int y, int k)
{
    ARCDOTS *a = ctx;
    (void)k;
    if (a->i >= a->from && a->i <= a->to)
        ol_add(&a->ol, x, y);
    a->i++;
}

/**
 * @brief Arc, Pie and Chord.
 * @param kind 0 an arc, 1 a pie (closed through the middle), 2 a chord
 */
static BOOL arcs(HDC hdc, int l, int t, int r, int b, int x3, int y3, int x4, int y4, int kind)
{
    LPDC dc = dc_draw(hdc);
    RECT rc;
    ROUND o;
    ARCDOTS a;
    int p[4];
    long n;
    if (!dc || !curve_box(dc, l, t, r, b, &rc) || CURVE_TOO_BIG(rc))
        return FALSE;
    p[0] = x3;
    p[1] = y3;
    p[2] = x4;
    p[3] = y4;
    dc_lp_to_sp(dc, p, 2);
    if (!ol_begin(&a.ol, dc))
        return FALSE;
    round_begin(&o, &rc, 0x7FFF, 0x7FFF);
    dc = dc_get(hdc);
    a.from = radial_at(&o, p[0], p[1], &n);
    a.to = radial_at(&o, p[2], p[3], &n);
    if (a.to <= a.from)                 /* (the same radial: all of it, GD5) */
        a.to += n;
    a.i = 0;
    round_walk(&o, dot_arc, &a);
    if (a.to >= n)
        round_walk(&o, dot_arc, &a);
    if (kind == 1)
        ol_add(&a.ol, o.xl, o.yt);
    round_end(&o);
    if (kind && !a.ol.pieces && a.ol.n > 2 && !brush_hollow(dc)) {
        SPANS s;
        spans_begin(&s, dc, 0);
        fill_polygon(&s, (POINT __far *)xptr(a.ol.h), a.ol.n, 0);
        spans_end(&s);
    }
    if (!pen_null(dc))
        ol_end(&a.ol, kind != 0);
    else
        xfree(a.ol.h);
    return TRUE;
}

/* Arc, Pie, Chord on a metafile DC: the eight words reversed */
static BOOL mf_arc(HDC hdc, WORD fn, int l, int t, int r, int b, int x3, int y3, int x4, int y4)
{
    WORD w[8];
    w[0] = y4; w[1] = x4; w[2] = y3; w[3] = x3; w[4] = b; w[5] = r; w[6] = t; w[7] = l;
    return mf_recw(hdc, fn, 8, w);
}

/* ---- flood fill ---- */

extern WORD __cdecl gdi_ahincr;         /* entry.asm: KERNEL's __AHINCR */

typedef struct {
    LPVOID dev;
    DRVSCANLR scan;
    DWORD pc;
    WORD out;                           /* ScanLR's style for a pixel not filled */
    LPRGN rgn;                          /* the composite region, which bounds the area */
    RECT box;                           /* ... and its box */
    WORD rowb;                          /* bytes a row of the marks */
    HGLOBAL hmark, hstack;
    BYTE __far *mark;                   /* a bit a pixel of the box: filled */
    POINT __far *stack;
    WORD nstack, capstack;
} FILL;

static BYTE __far *ff_at(FILL *f, int x, int y)
{
    DWORD off = (DWORD)(y - f->box.top) * f->rowb + ((WORD)(x - f->box.left) >> 3);
    return MAKELP(SELECTOROF(f->mark) + (WORD)(off >> 16) * gdi_ahincr, (WORD)off);
}

static int ff_marked(FILL *f, int x, int y)
{
    return *ff_at(f, x, y) & (0x80 >> ((x - f->box.left) & 7));
}

static void ff_push(FILL *f, int x, int y)
{
    if (f->nstack == f->capstack) {
        HGLOBAL g;
        if (f->capstack >= 0x4000)
            return;                     /* (the fill stops short) */
        GlobalUnlock(f->hstack);
        g = GlobalReAlloc(f->hstack, (DWORD)f->capstack * 2 * sizeof(POINT), GMEM_MOVEABLE);
        if (g) {
            f->hstack = g;
            f->capstack *= 2;
        }
        f->stack = GlobalLock(f->hstack);
        if (!g)
            return;
    }
    f->stack[f->nstack].x = x;
    f->stack[f->nstack].y = y;
    f->nstack++;
}

/* the first x from x (rightwards, or leftwards with 2 in style) that
   ScanLR finds with style (1: a pixel of the colour, 0: not), -1 none */
static int ff_scan(FILL *f, int x, int y, WORD style)
{
    return (int)f->scan(f->dev, x, y, f->pc, style);
}

/**
 * @brief The region's rectangle in row y that x is in, or the next one to
 *        the right.
 * @return its left and right ends in *l and *r (from x on: *l at least x);
 *         FALSE when there is none
 */
static int ff_clip(FILL *f, int x, int y, int *l, int *r)
{
    WORD i;
    int any = 0;
    for (i = 0; i < f->rgn->n; i++) {
        RECT __far *c = &f->rgn->r[i];
        if (y < c->top || y >= c->bottom || x >= c->right || (any && c->left >= *l))
            continue;
        *l = c->left;
        *r = c->right;
        any = 1;
    }
    return any;
}

/* the area around (x, y) (device coordinates, in the region): its spans
   marked, each run of the area on the rows above and below pushed */
static void ff_search(FILL *f, int x, int y)
{
    ff_push(f, x, y);
    while (f->nstack) {
        int l, r, k, ny, d, cl, cr;
        f->nstack--;
        x = f->stack[f->nstack].x;
        y = f->stack[f->nstack].y;
        if (ff_marked(f, x, y) || !ff_clip(f, x, y, &cl, &cr))
            continue;
        k = ff_scan(f, x, y, f->out | 2);
        l = k < cl ? cl : k + 1;
        k = ff_scan(f, x, y, f->out);
        r = k < 0 || k > cr ? cr : k;
        for (k = l; k < r; k++)
            *ff_at(f, k, y) |= 0x80 >> ((k - f->box.left) & 7);
        for (d = -1; d <= 1; d += 2) {
            ny = y + d;
            if (ny < f->box.top || ny >= f->box.bottom)
                continue;
            for (k = l; k < r && ff_clip(f, k, ny, &cl, &cr); ) {
                int e;
                if (k < cl) {           /* (outside the region up to there) */
                    k = cl;
                    continue;
                }
                e = ff_scan(f, k, ny, f->out);
                if (e == k) {           /* not in the area: the next that is */
                    e = ff_scan(f, k, ny, f->out ^ 1);
                    if (e < 0)
                        break;
                    k = e;
                    continue;
                }
                if (!ff_marked(f, k, ny))
                    ff_push(f, k, ny);
                if (e < 0 || e > cr)
                    e = cr;
                k = e;
            }
        }
    }
}

/* FloodFill and ExtFloodFill (GD9): on a metafile DC both are
   META_EXTFLOODFILL (FloodFill with FLOODFILLBORDER, 0) and answer 0.
   On a real DC (as the DDK describes it, GDI scans with the driver's
   ScanLR): the pixels 4-connected to (x, y) up to the colour
   (FLOODFILLBORDER) or of the colour (FLOODFILLSURFACE, 1), filled with
   the brush; FALSE when (x, y) is outside the clip region or not in such
   an area. The whole area is found before any of it is painted (the
   brush's own pixels never stop or extend it). The clip region bounds the
   search too (GD18, "flood": two clip rectangles are not joined outside
   it). */
BOOL GDIAPI ExtFloodFill(HDC hdc, int x, int y, COLORREF c, WORD type) /* GDI.372 */
{
    LPDC dc;
    LPRGN rao;
    FILL f;
    SPANS s;
    int p[2], row, k;
    BOOL any = FALSE;
    if (mf_dc(hdc)) {
        WORD w[5];
        w[0] = type; w[1] = LOWORD(c); w[2] = HIWORD(c); w[3] = y; w[4] = x;
        mf_recw(hdc, MR_EXTFLOODFILL, 5, w);
        return FALSE;
    }
    dc = dc_draw(hdc);
    if (!dc)
        return FALSE;
    f.scan = (DRVSCANLR)dc->dev->fn[DRV_SCANLR];
    if (!f.scan)
        return FALSE;
    p[0] = x;
    p[1] = y;
    dc_lp_to_sp(dc, p, 1);
    x = p[0];
    y = p[1];
    if (!PtInRegion(dc->hRao, x, y))
        return FALSE;
    dc = dc_get(hdc);
    f.dev = dc->lpPDevice;
    ((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, dev_rgb(dc, c), &f.pc);
    f.out = type ? 0 : 1;               /* (GD18: 2 as FLOODFILLSURFACE too) */
    if (ff_scan(&f, x, y, f.out) == x)
        return FALSE;                   /* (x, y) is not in such an area */
    if (brush_hollow(dc))
        return TRUE;                    /* (GD18) */
    rao = rgn_ptr(dc->hRao);
    f.box = rao->box;
    f.rgn = rao;
    f.rowb = (WORD)(((long)f.box.right - f.box.left + 7) >> 3);
    f.hmark = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT,
                          (DWORD)f.rowb * ((long)f.box.bottom - f.box.top));
    f.hstack = GlobalAlloc(GMEM_MOVEABLE, 256 * sizeof(POINT));
    if (!f.hmark || !f.hstack) {
        if (f.hmark)
            GlobalFree(f.hmark);
        if (f.hstack)
            GlobalFree(f.hstack);
        return FALSE;
    }
    f.mark = GlobalLock(f.hmark);
    f.stack = GlobalLock(f.hstack);
    f.nstack = 0;
    f.capstack = 256;
    ff_search(&f, x, y);
    GlobalUnlock(f.hstack);
    GlobalFree(f.hstack);
    /* the marked runs, row by row, as scan lines with the brush */
    dc = dc_get(hdc);
    spans_begin(&s, dc, 0);
    for (row = f.box.top; row < f.box.bottom; row++) {
        int xs[2 * 64], n = 0, in = 0;
        for (k = f.box.left; k <= f.box.right; k++) {
            int m = k < f.box.right && ff_marked(&f, k, row);
            if (m != in) {
                xs[n++] = k;
                in = m;
                if (!in && n == 2 * 64) {
                    spans_row(&s, row, xs, n);
                    n = 0;
                    any = TRUE;
                }
            }
        }
        if (n) {
            spans_row(&s, row, xs, n);
            any = TRUE;
        }
    }
    spans_end(&s);
    GlobalUnlock(f.hmark);
    GlobalFree(f.hmark);
    return any;
}

BOOL GDIAPI FloodFill(HDC hdc, int x, int y, COLORREF c)          /* GDI.25 */
{
    return ExtFloodFill(hdc, x, y, c, 0);
}

BOOL GDIAPI Arc(HDC hdc, int l, int t, int r, int b, int x3, int y3, int x4, int y4) /* GDI.23 */
{
    MF_DRAW(mf_arc(mf, MR_ARC, l, t, r, b, x3, y3, x4, y4))
    return arcs(hdc, l, t, r, b, x3, y3, x4, y4, 0);
}

BOOL GDIAPI Pie(HDC hdc, int l, int t, int r, int b, int x3, int y3, int x4, int y4) /* GDI.26 */
{
    MF_DRAW(mf_arc(mf, MR_PIE, l, t, r, b, x3, y3, x4, y4))
    return arcs(hdc, l, t, r, b, x3, y3, x4, y4, 1);
}

BOOL GDIAPI Chord(HDC hdc, int l, int t, int r, int b, int x3, int y3, int x4, int y4) /* GDI.348 */
{
    MF_DRAW(mf_arc(mf, MR_CHORD, l, t, r, b, x3, y3, x4, y4))
    return arcs(hdc, l, t, r, b, x3, y3, x4, y4, 2);
}

/* ---- regions from shapes ---- */

/* A region built row by row downwards: the rectangles as OR'ing each
   row's spans into the region one by one gives them (rgn.c's banded
   form: a row's touching spans one rectangle; a row the same as the
   band ending at its top makes that band taller), appended without
   merging the whole region again at every row. Full (one block's
   rectangles, or no room): the rows after are left out. */
#define RB_MAX ((0xFF00 - sizeof(RGNDATA)) / sizeof(RECT))
typedef struct {
    XP x;
    WORD n, cap, prev, prevn;           /* prev, prevn: the last band (0: none) */
    int full;
} RBUILD;

static int rb_begin(RBUILD *b)
{
    b->n = b->prevn = b->prev = 0;
    b->cap = 64;
    b->full = 0;
    b->x = xalloc(RGNDATA_SIZE(b->cap));
    return b->x != 0;
}

/* row y's spans [xs[2i], xs[2i + 1]): sorted by left, none empty */
static void rb_row(RBUILD *b, int y, const int *xs, int n)
{
    LPRGN r;
    WORD start, cnt, k;
    int i;
    if (b->full)
        return;
    if (b->n + n / 2 > b->cap) {
        WORD cap = b->cap * 2;
        XP x;
        if (cap < b->n + n / 2)
            cap = b->n + n / 2;
        if (cap > RB_MAX)
            cap = RB_MAX;
        if (b->n + n / 2 > cap || !(x = xrealloc(b->x, RGNDATA_SIZE(cap)))) {
            b->full = 1;
            return;
        }
        b->x = x;
        b->cap = cap;
    }
    r = xptr(b->x);
    start = b->n;
    for (i = 0; i + 1 < n; i += 2) {
        if (b->n > start && xs[i] <= r->r[b->n - 1].right) {
            if (xs[i + 1] > r->r[b->n - 1].right)
                r->r[b->n - 1].right = xs[i + 1];
            continue;
        }
        r->r[b->n].left = xs[i];
        r->r[b->n].top = y;
        r->r[b->n].right = xs[i + 1];
        r->r[b->n].bottom = y + 1;
        b->n++;
    }
    cnt = b->n - start;
    if (!cnt) {
        b->prevn = 0;
        return;
    }
    if (b->prevn == cnt && r->r[b->prev].bottom == y) {
        for (k = 0; k < cnt; k++)
            if (r->r[b->prev + k].left != r->r[start + k].left ||
                r->r[b->prev + k].right != r->r[start + k].right)
                break;
        if (k == cnt) {
            for (k = 0; k < cnt; k++)
                r->r[b->prev + k].bottom = y + 1;
            b->n = start;
            return;
        }
    }
    b->prev = start;
    b->prevn = cnt;
}

/* the rectangles become region h's (its box as rgn.c makes it) */
static void rb_end(RBUILD *b, HRGN h)
{
    LPRGN r = xptr(b->x);
    WORD i;
    r->n = b->n;
    r->cap = b->cap;
    if (!r->n) {
        r->box.left = r->box.top = r->box.right = r->box.bottom = 0;
    } else {
        r->box = r->r[0];
        r->box.bottom = r->r[r->n - 1].bottom;
        for (i = 1; i < r->n; i++) {
            if (r->r[i].left < r->box.left)
                r->box.left = r->r[i].left;
            if (r->r[i].right > r->box.right)
                r->box.right = r->r[i].right;
        }
    }
    rgn_set_data(h, b->x);
}

/**
 * @brief A round box's region: the rows its inside is filled in (GD18,
 *        "ellrgn", "rrrgn").
 */
static HRGN rgn_round(int l, int t, int r, int b, long ra, long rb_)
{
    HRGN h = rgn_new(0, 0, 0, 0);
    RBUILD rb;
    ROUND o;
    RECT rc;
    int y, xs[2];
    if (!h)
        return 0;
    if (!rb_begin(&rb))
        return h;
    rc.left = l;
    rc.top = t;
    rc.right = r;
    rc.bottom = b;
    round_begin(&o, &rc, ra, rb_);
    for (y = t; y < b; y++)
        if (round_span(&o, y, xs))
            rb_row(&rb, y, xs, 2);
    round_end(&o);
    rb_end(&rb, h);
    return h;
}

HRGN GDIAPI CreateEllipticRgn(int l, int t, int r, int b)        /* GDI.54 */
{
    if ((l < r ? (long)r - l : (long)l - r) < 2 || (t < b ? (long)b - t : (long)t - b) < 2)
        return 0;               /* observed (US50, GD18): NULL for a side of 0 or 1 */
    return rgn_round(min(l, r), min(t, b), max(l, r), max(t, b), 0x7FFF, 0x7FFF);
}

/* a rectangle with corners of an ellipse ew x eh, as RoundRect fills it; an
   empty one is an empty region, not NULL (observed, US50: (0, 0, 0, 0, 0,
   0) gives a region) */
HRGN GDIAPI CreateRoundRectRgn(int l, int t, int r, int b, int ew, int eh) /* GDI.444 */
{
    long w = ew < 0 ? -(long)ew : ew, h = eh < 0 ? -(long)eh : eh;
    if (l == r || t == b)
        return rgn_new(0, 0, 0, 0);
    if (w < 2 || h < 2)                 /* no corners: the rectangle, all of it (GD18) */
        return CreateRectRgn(min(l, r), min(t, b), max(l, r), max(t, b));
    return rgn_round(min(l, r), min(t, b), max(l, r), max(t, b), w / 2, h / 2);
}

HRGN GDIAPI CreateEllipticRgnIndirect(const RECT __far *rc)       /* GDI.55 */
{
    return rc ? CreateEllipticRgn(rc->left, rc->top, rc->right, rc->bottom) : 0;
}

/**
 * @brief The region of polygons' edges, each polygon closed.
 * @param pts    their points, device coordinates
 * @param counts how many each has
 * @param npoly  how many polygons
 * @param mode   WINDING for 2 and 0, ALTERNATE for 1 and 3 (GD18, "polyrgn")
 * @return the region, or 0
 */
static HRGN rgn_polys(const POINT __far *pts, const int __far *counts, int npoly, int mode)
{
    HRGN h;
    POINT __far *p;
    XP hp;
    RBUILD rb;
    long n = 0;
    int i, k, base, y, ymin, ymax;
    for (k = 0; k < npoly; k++) {
        if (counts[k] < 0)
            return 0;
        n += counts[k];
    }
    h = rgn_new(0, 0, 0, 0);
    if (!h || n < 3)
        return h;
    hp = pts_alloc(n);
    if (!hp) {                          /* GD5 on 3.1: 16383 points fail */
        rgn_free(h);
        return 0;
    }
    p = (POINT __far *)xptr(hp);
    for (i = 0; i < (int)n; i++)
        p[i] = pts[i];
    ymin = ymax = p[0].y;
    for (i = 1; i < (int)n; i++) {
        if (p[i].y < ymin) ymin = p[i].y;
        if (p[i].y > ymax) ymax = p[i].y;
    }
    if (!rb_begin(&rb)) {
        xfree(hp);
        return h;
    }
    for (y = ymin; y < ymax; y++) {
        int xs[128], d[128], out[128], m = 0, j, w = 0, no = 0;
        p = (POINT __far *)xptr(hp);
        for (k = 0, base = 0; k < npoly; base += counts[k], k++)
        for (i = 0; i < counts[k] && m < 128; i++) {
            POINT a = p[base + i], b = p[base + (i + 1) % counts[k]];
            int dir = 1;
            if (a.y == b.y)
                continue;
            if (a.y > b.y) { POINT t = a; a = b; b = t; dir = -1; }
            if (y < a.y || y >= b.y)
                continue;
            xs[m] = edge_x(a, b, y);
            d[m++] = dir;
        }
        for (i = 1; i < m; i++)
            for (j = i; j > 0 && xs[j - 1] > xs[j]; j--) {
                int t = xs[j]; xs[j] = xs[j - 1]; xs[j - 1] = t;
                t = d[j]; d[j] = d[j - 1]; d[j - 1] = t;
            }
        for (i = 0; i + 1 < m; i++) {
            int in;
            w += d[i];
            in = mode & 1 ? (i & 1) == 0 : w != 0;
            if (in && xs[i] < xs[i + 1]) {
                out[no++] = xs[i];
                out[no++] = xs[i + 1];
            }
        }
        rb_row(&rb, y, out, no);
    }
    rb_end(&rb, h);
    xfree(hp);
    return h;
}

HRGN GDIAPI CreatePolygonRgn(const POINT __far *pts, int n, int mode) /* GDI.63 */
{
    return rgn_polys(pts, (const int __far *)&n, 1, mode);
}

HRGN GDIAPI CreatePolyPolygonRgn(const POINT __far *pts, const int __far *counts, int n,
                                 int mode)                            /* GDI.451 */
{
    return pts && counts ? rgn_polys(pts, counts, n, mode) : 0;
}

/**
 * @brief LineDDA: every dot of a line but the last to a callback.
 *
 * As 3.1 (GD18, "dda"): as many dots as the longer side is; the other
 * coordinate rounded to nearest, a half staying with the start, except on a
 * line going up, where it goes on.
 *
 * @param x1 the start
 * @param y1
 * @param x2 the end
 * @param y2
 * @param fn receives x, y and data
 * @param data the program's
 */
void GDIAPI LineDDA(int x1, int y1, int x2, int y2, FARPROC fn, DWORD data) /* GDI.100 */
{
    long dx = (long)x2 - x1, dy = (long)y2 - y1;
    long ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, n = max(ax, ay), i, e;
    int x = x1, y = y1;
    if (!fn)
        return;
    /* e: twice the other coordinate's distance run, less what was stepped */
    e = dy >= 0 ? n - 1 : n;
    for (i = 0; i < n; i++) {
        ((void (__far __pascal *)(int, int, DWORD))fn)(x, y, data);
        e += 2 * (ax >= ay ? ay : ax);
        if (ax >= ay) {
            x += dx < 0 ? -1 : 1;
            if (e >= 2 * n) {
                e -= 2 * n;
                y += dy < 0 ? -1 : 1;
            }
        } else {
            y += dy < 0 ? -1 : 1;
            if (e >= 2 * n) {
                e -= 2 * n;
                x += dx < 0 ? -1 : 1;
            }
        }
    }
}
