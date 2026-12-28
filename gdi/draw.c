/**
 * @file draw.c
 * @brief Lines and shapes.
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
#define BS_HOLLOW 1
#define PS_NULL 5
#define PS_INSIDEFRAME 6
#define WINDING 2                       /* polygon fill modes; 1 is ALTERNATE */
#define FULL 0x7FFF                     /* round_begin: corners as big as there is room for */
#define MAXCROSS 128                    /* a row's crossings of polygons' edges */

/* ---- output helpers (screen coordinates) ---- */

static void wide_polyline(LPDC dc, POINT __far *p, int n, int w);
static int pen_width(LPDC dc);

/**
 * @brief The driver's polyline, once for each rectangle of the composite
 *        region.
 * @param dc  the DC
 * @param p   the points, on the surface
 * @param n   how many
 * @param pen the realized pen
 * @param dm  the DRAWMODE
 * @param box what is drawn at most: the clip rectangle is cut to it
 */
void polyline_out(LPDC dc, POINT __far *p, int n, LPVOID pen, DRAWMODE __far *dm, const RECT *box)
{
    DRVOUTPUT fn = (DRVOUTPUT)dc->dev->fn[DRV_OUTPUT];
    LPRGN rao = dc_rao(dc);
    WORD k;
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (!rect_cut(&c, box))
            continue;
        fn(dc->lpPDevice, OS_POLYLINE, n, p, pen, 0, dm, &c);
        rao = rgn_ptr(dc->hRao);
    }
}

/**
 * @brief The box around points, their coordinates counted in.
 * @param p  the points
 * @param n  how many, at least 1
 * @param rc receives it
 */
static void points_box(const POINT __far *p, int n, RECT *rc)
{
    rc->left = rc->right = p->x;
    rc->top = rc->bottom = p->y;
    while (--n > 0) {
        p++;
        if (p->x < rc->left)
            rc->left = p->x;
        else if (p->x > rc->right)
            rc->right = p->x;
        if (p->y < rc->top)
            rc->top = p->y;
        else if (p->y > rc->bottom)
            rc->bottom = p->y;
    }
}

/**
 * @brief A polyline with the DC's pen.
 * @param dc the DC
 * @param p  the points, on the surface
 * @param n  how many; under 2 nothing is drawn
 */
static void out_polyline(LPDC dc, POINT __far *p, int n)
{
    LPVOID pen = dc_ppen(dc);
    RECT box;
    int w;
    if (n < 2 || !pen)
        return;
    w = pen_width(dc);
    if (w > 1) {
        wide_polyline(dc, p, n, w);
        return;
    }
    points_box(p, n, &box);
    if (box.right < 0x7FFF)             /* (a coordinate at the int range's end) */
        box.right++;
    if (box.bottom < 0x7FFF)
        box.bottom++;
    polyline_out(dc, p, n, pen, &dc->dm, &box);
    dc_update_bounds(dc, box.left, box.top, box.right, box.bottom);
}

/* ---- spans ---- */

/**
 * @brief Begins spans.
 * @param s      receives them
 * @param dc     the DC, through dc_out
 * @param usePen drawn with the DC's pen, else its brush
 */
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

/**
 * @brief Gives the row's spans to the driver, the first time after
 *        OS_BEGINNSCAN.
 */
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

/**
 * @brief One row's spans, clipped to the composite region.
 * @param s  begun
 * @param y  the row
 * @param xs their ends, [xs[2i], xs[2i + 1])
 * @param n  the numbers in xs; an odd last one is left out
 */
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
            if (s->npts >= sizeof s->pts / sizeof s->pts[0] - 1)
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

/** @brief Ends spans, and frees spans_color's pen. */
void spans_end(SPANS *s)
{
    LPDC dc = s->dc;
    if (s->begun)
        ((DRVOUTPUT)dc->dev->fn[DRV_OUTPUT])(dc->lpPDevice, OS_ENDNSCAN, 0, 0, 0, 0, &dc->dm, 0);
    if (s->xpen)
        xfree(s->xpen);
    s->xpen = 0;
}

/* ---- the DC's pen and brush ---- */

/** @brief Does the DC's brush paint nothing? */
static BOOL brush_hollow(LPDC dc)
{
    LPBRUSHOBJ b = obj_sel(dc->hBrush, BRUSH_MAGIC);
    return !b || b->lb.lbStyle == BS_HOLLOW;
}

/** @brief The DC's pen. */
static LPPENOBJ pen_of(LPDC dc)
{
    return obj_sel(dc->hPen, PEN_MAGIC);
}

/** @brief Does the DC's pen draw nothing? */
static BOOL pen_null(LPDC dc)
{
    LPPENOBJ p = pen_of(dc);
    return !p || p->lp.lopnStyle == PS_NULL;
}

/** @brief The width of the DC's pen on the device, at least 1. */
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

/** @brief The square root, rounded down. */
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

/* ---- numbers and points ---- */

/** @brief A number cut to an int's range. */
static int sat16(long v)
{
    return v < -32768L ? -32768 : v > 32767L ? 32767 : (int)v;
}

#define PTS_MAX 0x3FC0                  /* the points one block holds */

/**
 * @brief A buffer of n points in GDI's heaps; 0 when n is negative or more than
 * PTS_MAX (the size was counted in a word and wrapped)
 */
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

/** @brief Begins an outline. @return FALSE: no memory */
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

/** @brief The sign of a number. */
static int sign(long v)
{
    return v > 0 ? 1 : v < 0 ? -1 : 0;
}

/**
 * @brief Makes room for one more point; without memory for it what there is
 *        is drawn, and the outline goes on from its last point.
 */
static void ol_room(OUTLINE *o)
{
    XP h = 0;
    POINT __far *p;
    if (o->n < o->cap)
        return;
    if (o->cap < PTS_MAX) {
        WORD cap = o->cap > PTS_MAX / 2 ? PTS_MAX : o->cap * 2;
        h = xrealloc(o->h, cap * sizeof(POINT));
        if (h) {
            o->h = h;
            o->cap = cap;
            return;
        }
    }
    out_polyline(o->dc, xptr(o->h), o->n);
    o->pieces = 1;
    p = xptr(o->h);
    p[0] = p[o->n - 1];
    o->n = 1;
}

/**
 * @brief Adds a point; the last one again is left out.
 * @param o the outline
 * @param x the point
 * @param y ...
 */
static void ol_add(OUTLINE *o, int x, int y)
{
    POINT __far *p;
    int dx = 0, dy = 0;
    if (o->n) {
        long sx, sy;
        p = (POINT __far *)xptr(o->h) + (o->n - 1);
        sx = (long)x - p->x;
        sy = (long)y - p->y;
        if (!sx && !sy)
            return;
        /* a direction that can be continued: along an axis, or a dot aslant */
        if (!sx || !sy || ((sx == 1 || sx == -1) && (sy == 1 || sy == -1))) {
            dx = sign(sx);
            dy = sign(sy);
            if (o->n > 1 && dx == o->dx && dy == o->dy) {
                p->x = x;
                p->y = y;
                return;
            }
        }
    }
    o->dx = dx;
    o->dy = dy;
    ol_room(o);
    if (!o->started) {
        o->started = 1;
        o->first.x = x;
        o->first.y = y;
    }
    p = (POINT __far *)xptr(o->h) + o->n++;
    p->x = x;
    p->y = y;
}

/**
 * @brief Draws the outline, first closed (back to its first point) when asked.
 */
static void ol_end(OUTLINE *o, int close)
{
    if (close && o->started) {
        o->dx = o->dy = 0;
        ol_add(o, o->first.x, o->first.y);
    }
    out_polyline(o->dc, (POINT __far *)xptr(o->h), o->n);
    xfree(o->h);
}

/**
 * @brief Points from logical to screen coordinates, in a buffer.
 * @param dc    the DC
 * @param p     the points
 * @param n     how many
 * @param close the first one again after the last
 * @return the buffer, for the caller to free; 0: no memory, or too many
 */
static XP to_screen(LPDC dc, const POINT __far *p, int n, BOOL close)
{
    XP h = pts_alloc((long)n + 1);
    POINT __far *q;
    if (!h)
        return 0;
    q = xptr(h);
    mem_copy(q, p, n * sizeof(POINT));
    dc_lp_to_sp(dc, (int __far *)q, n);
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
    if (y == a.y || !dx)
        return a.x;
    q = (long)(m / den);
    rem = m % den;
    if (adx > den)
        q += (2 * rem + adx - 1) / (2 * den);
    else if (dx < 0 ? 2 * rem > den : 2 * rem >= den)
        q++;
    q = dx < 0 ? a.x - q : a.x + q;
    return sat16(q);
}

/* where a row crosses polygons' edges, from left to right */
typedef struct {
    int n;
    int x[MAXCROSS];
    int dir[MAXCROSS];                  /* 1: the edge goes down, -1: up */
} CROSSINGS;

/**
 * @brief Finds a row's crossings.
 * @param c      receives them
 * @param p      the polygons' points, on the surface
 * @param counts each polygon's
 * @param npoly  the polygons
 * @param closed with the edge from the last point to the first
 * @param y      the row
 */
static void row_crossings(CROSSINGS *c, const POINT __far *p, const int __far *counts, int npoly,
                          BOOL closed, int y)
{
    c->n = 0;
    for (; npoly > 0; npoly--) {
        const POINT __far *first = p, __far *q;
        int i = *counts++;
        for (; i > 0 && c->n < MAXCROSS; i--, p = q) {
            int x, j;
            BOOL down = p->y <= y;
            q = p + 1;
            if (i == 1) {               /* the last point */
                if (!closed)
                    break;
                q = first;
            }
            if (down == (q->y <= y)) {  /* both ends on one side of it */
                q = p + 1;
                continue;
            }
            x = down ? edge_x(*p, *q, y) : edge_x(*q, *p, y);
            for (j = c->n++; j > 0 && c->x[j - 1] > x; j--) {
                c->x[j] = c->x[j - 1];
                c->dir[j] = c->dir[j - 1];
            }
            c->x[j] = x;
            c->dir[j] = down ? 1 : -1;
            q = p + 1;
        }
        p += i;
    }
}

/**
 * @brief The spans of a row that are inside.
 * @param c       its crossings
 * @param winding inside is where the edges' directions do not cancel out;
 *                else between every other pair
 * @param xs      receives the spans' ends, up to MAXCROSS
 * @return how many; an odd last one is of a polygon not closed
 */
static int row_inside(const CROSSINGS *c, BOOL winding, int *xs)
{
    int i, w = 0, n = 0;
    if (!winding) {
        n = c->n & ~1;
        for (i = 0; i < n; i++)
            xs[i] = c->x[i];
        return n;
    }
    for (i = 0; i < c->n; i++) {
        int was = w;
        w += c->dir[i];
        if (!was != !w)
            xs[n++] = c->x[i];
    }
    return n;
}

/** @brief The rows to draw: only those of the composite region's box. */
static void visible_rows(LPDC dc, int *t, int *b)
{
    LPRGN rao = rgn_ptr(dc->hRao);      /* (current: every caller came through dc_out) */
    if (rao) {
        if (*t < rao->box.top)
            *t = rao->box.top;
        if (*b > rao->box.bottom)
            *b = rao->box.bottom;
    }
}

/**
 * @brief Fills polygons together (PolyPolygon: one fill of all their edges),
 *        rows top to bottom - 1.
 * @param s       the spans, begun
 * @param p       the points, on the surface
 * @param cnt     each polygon's
 * @param npoly   the polygons
 * @param winding the fill mode is WINDING
 * @param closed  with the edge from the last point to the first
 */
static void fill_polys(SPANS *s, POINT __far *p, const int __far *cnt, int npoly, BOOL winding,
                       BOOL closed)
{
    CROSSINGS c;
    RECT box;
    int y, i, total = 0, xs[MAXCROSS];
    for (i = 0; i < npoly; i++)
        total += cnt[i];
    points_box(p, total, &box);
    visible_rows(s->dc, &box.top, &box.bottom);
    for (y = box.top; y < box.bottom; y++) {
        row_crossings(&c, p, cnt, npoly, closed, y);
        if (c.n)
            spans_row(s, y, xs, row_inside(&c, winding, xs));
    }
}

/** @brief Fills one closed polygon. @param s begun @param p its points @param n how many
 *         @param winding the fill mode is WINDING */
void fill_polygon(SPANS *s, POINT __far *p, int n, int winding)
{
    fill_polys(s, p, (const int __far *)&n, 1, winding, TRUE);
}

/* ---- ellipses and round rectangles ---- */

/**
 * @brief An ellipse too big for quad_walk's 32 bits, by its equation (UNVERIFIED:
 * 3.1's dots at that size). The pixels of an ellipse in the box l, t, r, b
 * (right and bottom exclusive), row y: [*x0, *x1] inclusive: pixel (x, y) is
 * in when ((x - cx) / a)^2 + ((y - cy) / b)^2 <= 1.02 with cx, cy the box's
 * centre pixel position ((l + r - 1) / 2) and a, b half its width and
 * height.
 */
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

/** @brief Frees a quadrant's table. */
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

/** @brief Frees a round box's table. */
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

/** @brief round_walk's dots into an OUTLINE. */
static void dot_add(void *ctx, int x, int y, int quadrant)
{
    (void)quadrant;
    ol_add(ctx, x, y);
}

/**
 * @brief A wide outline: what lies between two shapes.
 * @param dc  the DC
 * @param o   the shape
 * @param w   the pen's width
 * @param frame for a PS_INSIDEFRAME pen: between the shape and the shape
 *              shrunk by all of the pen; else between the shape grown and
 *              the shape shrunk by half of it
 */
static void round_band(LPDC dc, const ROUND *o, int w, BOOL frame)
{
    SPANS s;
    ROUND out, in;
    RECT rc;
    int more = frame ? 0 : w / 2;       /* the outer shape's growth up and left, */
    int less = frame ? 0 : (w + 1) / 2; /* ... down and right */
    int lo = frame ? w : more, hi = frame ? w : less;   /* the inner one's */
    int y, t, b;
    BOOL (*span)(const ROUND *, int, int *) = frame ? round_whole : round_span;
    BOOL whole = o->xr - o->xl < 2 && o->yb - o->yt < 2;        /* an ellipse stays one */
    BOOL inside;
    rc.left = sat16((long)o->l - more);
    rc.top = sat16((long)o->t - more);
    rc.right = sat16((long)o->r + less);
    rc.bottom = sat16((long)o->b + less);
    round_begin(&out, &rc, whole ? FULL : (long)o->q.a + more, whole ? FULL : (long)o->q.b + more);
    rc.left = sat16((long)o->l + hi);
    rc.top = sat16((long)o->t + hi);
    rc.right = sat16((long)o->r - lo);
    rc.bottom = sat16((long)o->b - lo);
    inside = rc.left < rc.right && rc.top < rc.bottom;
    if (inside)
        round_begin(&in, &rc, whole ? FULL : (long)o->q.a - hi, whole ? FULL : (long)o->q.b - hi);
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

/**
 * @brief The outline with the pen: one dot wide a polyline of its dots, else
 *        round_band (GD18, "pen", "wide": exact for the ellipses and the
 *        round rectangles there).
 */
static void round_outline(LPDC dc, const ROUND *o)
{
    int w = pen_width(dc);
    OUTLINE ol;
    if (w > 1)
        round_band(dc, o, w, pen_of(dc)->lp.lopnStyle == PS_INSIDEFRAME);
    else if (ol_begin(&ol, dc)) {
        round_walk(o, dot_add, &ol);
        ol_end(&ol, 1);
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

/** @brief The larger of two numbers without their signs. */
static int reach(int x, int y)
{
    return max(x < 0 ? -x : x, y < 0 ? -y : y);
}

/** @brief An odd round pen's corner: a dot less below a flat line, right of a steep one. */
static void wp_odd(const WPEN *wp, long dx, long dy, POINT *c)
{
    if (dx < 0)
        dx = -dx;
    if (dx > dy && c->y > 0)
        c->y--;
    if (dy > dx && c->x > 0)
        c->x--;
    c->x = min(c->x, wp->hi);
    c->y = min(c->y, wp->hi);
}

/**
 * @brief The corners of the pen that stand out furthest to the sides of a
 *        line going down (or level).
 * @param wp the pen
 * @param dx the line's direction
 * @param dy ... (not negative)
 * @param a  receives one corner, from the pen's middle
 * @param b  the other
 */
static void wp_corners(const WPEN *wp, long dx, long dy, POINT *a, POINT *b)
{
    long best = 0;
    int y;
    if (!wp->h) {
        a->x = wp->hi;
        a->y = dx > 0 ? -wp->lo : wp->hi;
        b->x = -wp->lo;
        b->y = dx > 0 ? wp->hi : -wp->lo;
        return;
    }
    while (dx > 16383L || dx < -16383L || dy > 16383L) {
        dx /= 2;
        dy /= 2;
    }
    a->x = a->y = 0;
    for (y = -wp->r; y <= wp->r; y++) {
        int x = wp_half(wp->r, y < 0 ? -y : y);
        long v = x * dy - y * dx;
        /* (of a side along the line the corner nearest its middle) */
        if (y == -wp->r || v > best || (v == best && reach(x, y) < reach(a->x, a->y))) {
            best = v;
            a->x = x;
            a->y = y;
        }
    }
    b->x = -a->x;
    b->y = -a->y;
    if (wp->w & 1) {
        wp_odd(wp, dx, dy, a);
        wp_odd(wp, dx, dy, b);
    }
}

/**
 * @brief The band between the pen's places at a line's two ends.
 * @param wp the pen
 * @param p  the upper end
 * @param q  the lower end
 * @param v  receives its four corners
 */
static void wp_band(const WPEN *wp, POINT p, POINT q, POINT *v)
{
    POINT a, b;
    wp_corners(wp, (long)q.x - p.x, (long)q.y - p.y, &a, &b);
    v[0].x = sat16((long)p.x + a.x);
    v[0].y = sat16((long)p.y + a.y);
    v[1].x = sat16((long)q.x + a.x);
    v[1].y = sat16((long)q.y + a.y);
    v[2].x = sat16((long)q.x + b.x);
    v[2].y = sat16((long)q.y + b.y);
    v[3].x = sat16((long)p.x + b.x);
    v[3].y = sat16((long)p.y + b.y);
}

/** @brief One line with the pen. @param s begun, with the pen @param p an end @param q the other */
static void wp_line(SPANS *s, const WPEN *wp, POINT p, POINT q)
{
    POINT v[4];
    int y, t, e, i;
    BOOL band = p.x != q.x || p.y != q.y;
    if (p.y > q.y) {
        POINT c = p;
        p = q;
        q = c;
    }
    if (band)
        wp_band(wp, p, q, v);
    t = sat16((long)p.y - wp->lo);
    e = sat16((long)q.y + wp->hi);
    visible_rows(s->dc, &t, &e);
    for (y = t; y < e; y++) {
        long x0 = 0x7FFFFFFFL, x1 = -0x7FFFFFFFL;
        wp_dots(wp, p, y, &x0, &x1);
        wp_dots(wp, q, y, &x0, &x1);
        for (i = 0; band && i < 4; i++) {
            const POINT *c = &v[i], *d = &v[(i + 1) & 3];
            BOOL down = c->y <= y;
            int x;
            if (down == (d->y <= y))
                continue;
            x = down ? edge_x(*c, *d, y) : edge_x(*d, *c, y);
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

/** @brief A polyline with a pen of w dots, w over 1: line after line. */
static void wide_polyline(LPDC dc, POINT __far *p, int n, int w)
{
    SPANS s;
    WPEN wp;
    wp_begin(&wp, w);
    spans_begin(&s, dc, 1);
    for (; n > 1; n--, p++)
        wp_line(&s, &wp, p[0], p[1]);
    spans_end(&s);
    if (wp.h)
        xfree(wp.h);
}

/* ---- lines and polygons ---- */

/**
 * @brief A logical rectangle on the DC's surface, its corners put in order.
 * @param dc the DC
 * @param l  the rectangle
 * @param t  ...
 * @param r  ...
 * @param b  ...
 * @param o  receives it
 */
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

/**
 * @brief LineTo: from the current position, which moves. @return FALSE for a bad DC
 */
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

/**
 * @brief Polyline. @return FALSE for a bad DC, under 2 points or no memory
 */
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

/** @brief The frame of a box with a wide pen: four filled bands. @param r the box @param w the pen */
static void wide_frame(LPDC dc, const RECT *r, int w)
{
    SPANS s;
    int y, l = r->left - w / 2, t = r->top - w / 2;
    int right = r->right + (w - 1) / 2, bottom = r->bottom + (w - 1) / 2;
    spans_begin(&s, dc, 1);
    for (y = t; y < bottom; y++) {
        int xs[4], n = 2;
        xs[0] = l;
        xs[1] = right;
        /* (one span where the sides meet) */
        if (y >= t + w && y < bottom - w && right - l > 2 * w) {
            xs[1] = l + w;
            xs[2] = right - w;
            xs[3] = right;
            n = 4;
        }
        spans_row(&s, y, xs, n);
    }
    spans_end(&s);
}

/**
 * @brief Fills a box with the DC's brush: a BitBlt, or with a ROP2 other
 *        than R2_COPYPEN scan lines.
 */
static void box_fill(LPDC dc, const RECT *in)
{
    DRVBITBLT fn = (DRVBITBLT)dc->dev->fn[DRV_BITBLT];
    LPVOID brush;
    LPRGN rao;
    SPANS s;
    WORD k;
    int y, xs[2];
    if (dc->dm.Rop2 != R2_COPYPEN) {
        xs[0] = in->left;
        xs[1] = in->right;
        spans_begin(&s, dc, 0);
        for (y = in->top; y < in->bottom; y++)
            spans_row(&s, y, xs, 2);
        spans_end(&s);
        return;
    }
    dc_rao(dc);
    brush = dc_pbrush(dc);
    rao = rgn_ptr(dc->hRao);
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (!rect_cut(&c, in))
            continue;
        fn(dc->lpPDevice, c.left, c.top, 0, 0, 0, c.right - c.left, c.bottom - c.top, PATCOPY,
           brush, &dc->dm);
        rao = rgn_ptr(dc->hRao);
    }
    dc_update_bounds(dc, in->left, in->top, in->right, in->bottom);
}

/** @brief The border of a box with a pen one dot wide: a closed polyline. */
static void box_outline(LPDC dc, const RECT *rc)
{
    POINT p[5];
    p[0].x = p[3].x = rc->left;
    p[1].x = p[2].x = rc->right - 1;
    p[0].y = p[1].y = rc->top;
    p[2].y = p[3].y = rc->bottom - 1;
    p[4] = p[0];
    out_polyline(dc, p, 5);
}

/** @brief Rectangle. @return FALSE for a bad DC (GD5 on 3.1: an empty one is drawn as nothing) */
BOOL GDIAPI Rectangle(HDC hdc, int l, int t, int r, int b)        /* GDI.27 */
{
    LPDC dc = dc_draw(hdc);
    RECT rc;
    int w;                              /* the pen's width, 0 for the null pen */
    MF_DRAW(mf_rec4(mf, MR_RECTANGLE, b, r, t, l))
    if (!dc)
        return FALSE;
    dev_box(dc, l, t, r, b, &rc);
    if (rc.left == rc.right || rc.top == rc.bottom)
        return TRUE;
    w = pen_null(dc) ? 0 : pen_width(dc);
    if (w > 1 && pen_of(dc)->lp.lopnStyle == PS_INSIDEFRAME) {
        rc.left += w / 2;
        rc.top += w / 2;
        rc.right -= (w - 1) / 2;
        rc.bottom -= (w - 1) / 2;
    }
    if (!brush_hollow(dc)) {
        RECT in = rc;
        if (w) {
            in.left++;
            in.top++;
        }
        in.right--;
        in.bottom--;
        if (in.left < in.right && in.top < in.bottom)
            box_fill(dc, &in);
    }
    if (w > 1)
        wide_frame(dc, &rc, w);
    else if (w)
        box_outline(dc, &rc);
    return TRUE;
}

/**
 * @brief The inside of polygons with the DC's brush.
 * @param hdc    the DC
 * @param h      the points, on the surface
 * @param counts each polygon's
 * @param n      the polygons
 * @param closed each with the edge back to its first point
 */
static void polys_fill(HDC hdc, XP h, const int __far *counts, int n, BOOL closed)
{
    LPDC dc = dc_get(hdc);
    SPANS s;
    if (brush_hollow(dc))
        return;
    spans_begin(&s, dc, 0);
    fill_polys(&s, xptr(h), counts, n, dc->polyFill == WINDING, closed);
    spans_end(&s);
}

/** @brief Polygon. @return FALSE for a bad DC or too many points (GD18, "draw": under 2 points
 *         nothing is drawn, TRUE) */
BOOL GDIAPI Polygon(HDC hdc, const POINT __far *pts, int n)       /* GDI.36 */
{
    LPDC dc = dc_draw(hdc);
    XP h;
    MF_DRAW(mf_poly(mf, MR_POLYGON, pts, n))
    if (!dc || n < 0)
        return FALSE;
    if (n < 2)
        return TRUE;
    h = to_screen(dc, pts, n, TRUE);
    if (!h)
        return FALSE;
    if (n > 2)
        polys_fill(hdc, h, (const int __far *)&n, 1, TRUE);
    dc = dc_get(hdc);
    if (!pen_null(dc))
        out_polyline(dc, xptr(h), n + 1);
    xfree(h);
    return TRUE;
}

/**
 * @brief PolyPolygon. GD5 on 3.1: the polygons are filled together (one fill
 *        of all their edges, so a polygon inside another is a hole with
 *        ALTERNATE), and, as the SDK says, not closed: neither the outlines
 *        nor the fill have an edge back to a polygon's first point.
 * @return FALSE for a bad DC, a negative count, under 2 or too many points
 */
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
    if (total < 2 || total >= PTS_MAX || !(h = to_screen(dc, pts, (int)total, FALSE)))
        return FALSE;
    if (total > 2)
        polys_fill(hdc, h, counts, n, FALSE);
    dc = dc_get(hdc);
    if (!pen_null(dc))
        for (i = 0, base = 0; i < n; base += counts[i], i++)
            out_polyline(dc, (POINT __far *)xptr(h) + base, counts[i]);
    xfree(h);
    return TRUE;
}

/* ---- ellipses, round rectangles ---- */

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

/**
 * @brief Ellipse. @return FALSE for a bad DC, or a box curve_box refuses or too big
 */
BOOL GDIAPI Ellipse(HDC hdc, int l, int t, int r, int b)          /* GDI.24 */
{
    LPDC dc = dc_draw(hdc);
    RECT rc;
    MF_DRAW(mf_rec4(mf, MR_ELLIPSE, b, r, t, l))
    if (!dc || !curve_box(dc, l, t, r, b, &rc))
        return FALSE;
    if (CURVE_TOO_BIG(rc))
        return FALSE;
    round_draw(hdc, &rc, FULL, FULL);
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

/**
 * @brief round_walk's dots for radial_at: the first at or after the radial.
 */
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

#define ARC 0
#define PIE 1
#define CHORD 2

typedef struct {
    OUTLINE ol;
    long i, from, to;                   /* the dots so far; the first and the last wanted */
} ARCDOTS;

/**
 * @brief round_walk's dots from the first wanted to the last into the outline.
 */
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
 * @param hdc  the DC
 * @param l    the ellipse's box
 * @param t    ...
 * @param r    ...
 * @param b    ...
 * @param x3   a point on the start radial
 * @param y3   ...
 * @param x4   a point on the end radial
 * @param y4   ...
 * @param kind ARC, PIE (closed through the middle) or CHORD
 * @return FALSE for a bad DC or box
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
    round_begin(&o, &rc, FULL, FULL);
    dc = dc_get(hdc);
    a.from = radial_at(&o, p[0], p[1], &n);
    a.to = radial_at(&o, p[2], p[3], &n);
    if (a.to <= a.from)                 /* (the same radial: all of it, GD5) */
        a.to += n;
    a.i = 0;
    round_walk(&o, dot_arc, &a);
    if (a.to >= n)
        round_walk(&o, dot_arc, &a);
    if (kind == PIE)
        ol_add(&a.ol, o.xl, o.yt);
    round_end(&o);
    if (kind != ARC && !a.ol.pieces && a.ol.n > 2 && !brush_hollow(dc)) {
        SPANS s;
        spans_begin(&s, dc, 0);
        fill_polygon(&s, (POINT __far *)xptr(a.ol.h), a.ol.n, 0);
        spans_end(&s);
    }
    if (!pen_null(dc))
        ol_end(&a.ol, kind != ARC);
    else
        xfree(a.ol.h);
    return TRUE;
}

/**
 * @brief Arc, Pie, Chord on a metafile DC: the eight words reversed.
 */
static BOOL mf_arc(HDC hdc, WORD fn, int l, int t, int r, int b, int x3, int y3, int x4, int y4)
{
    WORD w[8];
    w[0] = y4;
    w[1] = x4;
    w[2] = y3;
    w[3] = x3;
    w[4] = b;
    w[5] = r;
    w[6] = t;
    w[7] = l;
    return mf_recw(hdc, fn, 8, w);
}

/** @brief Arc. @return FALSE for a bad DC or box */
BOOL GDIAPI Arc(HDC hdc, int l, int t, int r, int b, int x3, int y3, int x4, int y4) /* GDI.23 */
{
    MF_DRAW(mf_arc(mf, MR_ARC, l, t, r, b, x3, y3, x4, y4))
    return arcs(hdc, l, t, r, b, x3, y3, x4, y4, ARC);
}

/** @brief Pie. @return FALSE for a bad DC or box */
BOOL GDIAPI Pie(HDC hdc, int l, int t, int r, int b, int x3, int y3, int x4, int y4) /* GDI.26 */
{
    MF_DRAW(mf_arc(mf, MR_PIE, l, t, r, b, x3, y3, x4, y4))
    return arcs(hdc, l, t, r, b, x3, y3, x4, y4, PIE);
}

/** @brief Chord. @return FALSE for a bad DC or box */
BOOL GDIAPI Chord(HDC hdc, int l, int t, int r, int b, int x3, int y3, int x4, int y4) /* GDI.348 */
{
    MF_DRAW(mf_arc(mf, MR_CHORD, l, t, r, b, x3, y3, x4, y4))
    return arcs(hdc, l, t, r, b, x3, y3, x4, y4, CHORD);
}

/* ---- flood fill ---- */

#define FLOODFILLBORDER 0
#define FF_LEFT 2                       /* ScanLR's style: leftwards */
#define FF_STACK 256                    /* the stack's first size, in points */

typedef struct {
    LPVOID dev;
    DRVSCANLR scan;
    DWORD pc;                           /* the colour, the device's */
    WORD out;                           /* ScanLR's style for a pixel not filled */
    LPRGN rgn;                          /* the composite region, which bounds the area */
    RECT box;                           /* ... and its box */
    WORD rowb;                          /* bytes a row of the marks */
    WORD perseg;                        /* rows a segment of them */
    HGLOBAL hmark, hstack;
    BYTE __far *mark;                   /* a bit a pixel of the box: filled */
    POINT __far *stack;
    WORD nstack, capstack;
} FILL;

/** @brief A row of the marks. @return its first byte; a row is in one segment */
static BYTE __far *ff_row(const FILL *f, int y)
{
    WORD row = y - f->box.top;
    return (BYTE __far *)MAKELP(SELECTOROF(f->mark) + row / f->perseg * gdi_ahincr,
                                row % f->perseg * f->rowb);
}

/** @brief Is a pixel of the box marked? */
static BOOL ff_marked(const FILL *f, int x, int y)
{
    WORD at = x - f->box.left;
    return (ff_row(f, y)[at >> 3] & (0x80 >> (at & 7))) != 0;
}

/** @brief Marks the pixels [l, r) of a row. */
static void ff_mark(const FILL *f, int l, int r, int y)
{
    WORD a = l - f->box.left, b = r - f->box.left - 1;  /* the first and the last */
    BYTE __far *p = ff_row(f, y) + (a >> 3);
    BYTE first = 0xFF >> (a & 7), last = (BYTE)(0xFF00 >> ((b & 7) + 1));
    WORD n = (b >> 3) - (a >> 3);
    if (l >= r)
        return;
    if (!n) {
        *p |= first & last;
        return;
    }
    *p++ |= first;
    if (n > 1)
        mem_set(p, 0xFF, n - 1);
    p[n - 1] |= last;
}

/** @brief Notes a pixel to go on from. (Without memory the fill stops short.) */
static void ff_push(FILL *f, int x, int y)
{
    if (f->nstack == f->capstack) {
        HGLOBAL g;
        if (f->capstack >= 0x4000)
            return;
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

/**
 * @brief The driver's ScanLR.
 * @param f     the fill
 * @param x     where to begin
 * @param y     the row
 * @param style 1: a pixel of the colour, 0: one not of it; FF_LEFT added
 *              to look leftwards
 * @return the first x from x on that has it, -1 for none
 */
static int ff_scan(const FILL *f, int x, int y, WORD style)
{
    return (int)f->scan(f->dev, x, y, f->pc, style);
}

/**
 * @brief The region's rectangle in row y that x is in, or the next one to
 *        the right.
 * @param f the fill
 * @param x the pixel
 * @param y its row
 * @param l receives the rectangle's left
 * @param r its right
 * @return FALSE when there is none
 */
static BOOL ff_clip(const FILL *f, int x, int y, int *l, int *r)
{
    const RECT __far *c = f->rgn->r;
    WORD i;
    BOOL any = FALSE;
    for (i = f->rgn->n; i; i--, c++) {
        if (y < c->top || y >= c->bottom || x >= c->right || (any && c->left >= *l))
            continue;
        *l = c->left;
        *r = c->right;
        any = TRUE;
    }
    return any;
}

/**
 * @brief Pushes each run of the area in a row next to a span.
 * @param f the fill
 * @param l the span
 * @param r ...
 * @param y the row beside it
 */
static void ff_beside(FILL *f, int l, int r, int y)
{
    int k = l, cl, cr;
    if (y < f->box.top || y >= f->box.bottom)
        return;
    while (k < r && ff_clip(f, k, y, &cl, &cr)) {
        int e;
        if (k < cl) {                   /* (outside the region up to there) */
            k = cl;
            continue;
        }
        e = ff_scan(f, k, y, f->out);
        if (e == k) {                   /* not in the area: the next that is */
            k = ff_scan(f, k, y, f->out ^ 1);
            if (k < 0)
                break;
            continue;
        }
        if (!ff_marked(f, k, y))
            ff_push(f, k, y);
        k = e < 0 || e > cr ? cr : e;
    }
}

/**
 * @brief Finds the area around a pixel: its spans marked, each run of the
 *        area on the rows above and below pushed.
 * @param f the fill
 * @param x the pixel, on the surface, in the region
 * @param y ...
 */
static void ff_search(FILL *f, int x, int y)
{
    ff_push(f, x, y);
    while (f->nstack) {
        int l, r, k, cl, cr;
        f->nstack--;
        x = f->stack[f->nstack].x;
        y = f->stack[f->nstack].y;
        if (ff_marked(f, x, y) || !ff_clip(f, x, y, &cl, &cr))
            continue;
        k = ff_scan(f, x, y, f->out | FF_LEFT);
        l = k < cl ? cl : k + 1;
        k = ff_scan(f, x, y, f->out);
        r = k < 0 || k > cr ? cr : k;
        ff_mark(f, l, r, y);
        ff_beside(f, l, r, y - 1);
        ff_beside(f, l, r, y + 1);
    }
}

/** @brief Allocates the marks, all clear, and the stack. @return FALSE: no memory */
static BOOL ff_alloc(FILL *f)
{
    WORD rows = f->box.bottom - f->box.top, full;
    f->rowb = (WORD)(((long)f->box.right - f->box.left + 7) >> 3);
    f->perseg = f->rowb < 2 ? 0x8000 : (WORD)(65536L / f->rowb);
    full = (rows - 1) / f->perseg;
    f->hmark = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT,
                           full * 65536L + (DWORD)(rows - full * f->perseg) * f->rowb);
    f->hstack = GlobalAlloc(GMEM_MOVEABLE, FF_STACK * sizeof(POINT));
    if (!f->hmark || !f->hstack) {
        if (f->hmark)
            GlobalFree(f->hmark);
        if (f->hstack)
            GlobalFree(f->hstack);
        return FALSE;
    }
    f->mark = GlobalLock(f->hmark);
    f->stack = GlobalLock(f->hstack);
    f->nstack = 0;
    f->capstack = FF_STACK;
    return TRUE;
}

/**
 * @brief Paints a row's marked runs as scan lines.
 * @param f the fill
 * @param s the spans, begun
 * @param y the row
 * @return FALSE: it has none
 */
static BOOL ff_paint_row(const FILL *f, SPANS *s, int y)
{
    const BYTE __far *p = ff_row(f, y);
    int xs[2 * 64], n = 0, x = f->box.left, k;
    BOOL in = FALSE, any = FALSE;
    WORD i;
    for (i = f->rowb; i; i--, p++, x += 8) {
        if (*p == (in ? 0xFF : 0))      /* nothing changes in these eight */
            continue;
        for (k = 0; k < 8; k++)
            if (!(*p & (0x80 >> k)) == in) {
                xs[n++] = x + k;
                in = !in;
                if (!in && n == sizeof xs / sizeof xs[0]) {
                    spans_row(s, y, xs, n);
                    n = 0;
                    any = TRUE;
                }
            }
    }
    if (in)                             /* up to the box's end */
        xs[n++] = f->box.right;
    if (n) {
        spans_row(s, y, xs, n);
        any = TRUE;
    }
    return any;
}

/**
 * @brief FloodFill and ExtFloodFill (GD9).
 *
 * On a metafile DC both are META_EXTFLOODFILL (FloodFill with
 * FLOODFILLBORDER) and answer 0. On a real DC (as the DDK describes it, GDI
 * scans with the driver's ScanLR): the pixels 4-connected to (x, y) up to
 * the colour (FLOODFILLBORDER) or of the colour (FLOODFILLSURFACE, 1),
 * filled with the brush. The whole area is found before any of it is painted
 * (the brush's own pixels never stop or extend it). The clip region bounds
 * the search too (GD18, "flood": two clip rectangles are not joined outside
 * it).
 *
 * @param hdc  the DC
 * @param x    the pixel to begin with
 * @param y    ...
 * @param c    the colour
 * @param type FLOODFILLBORDER, else as FLOODFILLSURFACE (GD18: 2 too)
 * @return FALSE when (x, y) is outside the clip region or not in such an area
 */
BOOL GDIAPI ExtFloodFill(HDC hdc, int x, int y, COLORREF c, WORD type) /* GDI.372 */
{
    LPDC dc;
    FILL f;
    SPANS s;
    POINT p;
    int row;
    BOOL any = FALSE;
    if (mf_dc(hdc)) {
        WORD w[5];
        w[0] = type;
        w[1] = LOWORD(c);
        w[2] = HIWORD(c);
        w[3] = y;
        w[4] = x;
        mf_recw(hdc, MR_EXTFLOODFILL, 5, w);
        return FALSE;
    }
    dc = dc_draw(hdc);
    if (!dc)
        return FALSE;
    f.scan = (DRVSCANLR)dc->dev->fn[DRV_SCANLR];
    if (!f.scan)
        return FALSE;
    p.x = x;
    p.y = y;
    dc_lp_to_sp(dc, (int __far *)&p, 1);
    if (!PtInRegion(dc->hRao, p.x, p.y))
        return FALSE;
    dc = dc_get(hdc);
    f.dev = dc->lpPDevice;
    ((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, dev_rgb(dc, c), &f.pc);
    f.out = type == FLOODFILLBORDER;
    if (ff_scan(&f, p.x, p.y, f.out) == p.x)
        return FALSE;                   /* (x, y) is not in such an area */
    if (brush_hollow(dc))
        return TRUE;                    /* (GD18) */
    f.rgn = rgn_ptr(dc->hRao);
    f.box = f.rgn->box;
    if (!ff_alloc(&f))
        return FALSE;
    ff_search(&f, p.x, p.y);
    GlobalUnlock(f.hstack);
    GlobalFree(f.hstack);
    spans_begin(&s, dc_get(hdc), 0);
    for (row = f.box.top; row < f.box.bottom; row++)
        if (ff_paint_row(&f, &s, row))
            any = TRUE;
    spans_end(&s);
    GlobalUnlock(f.hmark);
    GlobalFree(f.hmark);
    return any;
}

/** @brief FloodFill: ExtFloodFill up to the colour. */
BOOL GDIAPI FloodFill(HDC hdc, int x, int y, COLORREF c)          /* GDI.25 */
{
    return ExtFloodFill(hdc, x, y, c, FLOODFILLBORDER);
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

/** @brief Begins a region. @return FALSE: no memory */
static int rb_begin(RBUILD *b)
{
    b->n = b->prevn = b->prev = 0;
    b->cap = 64;
    b->full = 0;
    b->x = xalloc(RGNDATA_SIZE(b->cap));
    return b->x != 0;
}

/** @brief Makes room for more rectangles. @param more how many @return FALSE: full from now on */
static BOOL rb_room(RBUILD *b, WORD more)
{
    WORD need = b->n + more, cap;
    XP x;
    if (need <= b->cap)
        return TRUE;
    cap = min(max(b->cap * 2, need), RB_MAX);
    if (need > cap || !(x = xrealloc(b->x, RGNDATA_SIZE(cap)))) {
        b->full = 1;
        return FALSE;
    }
    b->x = x;
    b->cap = cap;
    return TRUE;
}

/**
 * @brief Adds a row.
 * @param b  the region
 * @param y  the row, below the last one
 * @param xs its spans [xs[2i], xs[2i + 1]), sorted by left; empty ones are
 *           left out
 * @param n  the numbers in xs
 */
static void rb_row(RBUILD *b, int y, const int *xs, int n)
{
    RECT __far *r, __far *last, __far *prev;
    WORD cnt = 0, k;
    int i;
    if (b->full || !rb_room(b, n / 2))
        return;
    r = ((LPRGN)xptr(b->x))->r;
    prev = r + b->prev;
    last = r += b->n;                   /* the new band's rectangles from r on */
    for (i = 0; i + 1 < n; i += 2) {
        if (xs[i] >= xs[i + 1])
            continue;
        if (cnt && xs[i] <= last->right) {      /* touches the span before */
            if (xs[i + 1] > last->right)
                last->right = xs[i + 1];
            continue;
        }
        last = r + cnt++;
        last->left = xs[i];
        last->top = y;
        last->right = xs[i + 1];
        last->bottom = y + 1;
    }
    if (cnt && b->prevn == cnt && prev->bottom == y) {
        for (k = 0; k < cnt && prev[k].left == r[k].left && prev[k].right == r[k].right; k++)
            ;
        if (k == cnt) {                 /* as the band above: that one is taller */
            for (k = 0; k < cnt; k++)
                prev[k].bottom = y + 1;
            return;
        }
    }
    b->prev = b->n;
    b->prevn = cnt;
    b->n += cnt;
}

/**
 * @brief The rectangles become region h's (its box as rgn.c makes it)
 */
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

/** @brief CreateEllipticRgn. @return the region; 0 for a side of 0 or 1 (US50, GD18) */
HRGN GDIAPI CreateEllipticRgn(int l, int t, int r, int b)        /* GDI.54 */
{
    if ((long)max(l, r) - min(l, r) < 2 || (long)max(t, b) - min(t, b) < 2)
        return 0;
    return rgn_round(min(l, r), min(t, b), max(l, r), max(t, b), FULL, FULL);
}

/**
 * @brief A rectangle with corners of an ellipse ew x eh, as RoundRect fills it; an
 * empty one is an empty region, not NULL (observed, US50: (0, 0, 0, 0, 0,
 * 0) gives a region)
 */
HRGN GDIAPI CreateRoundRectRgn(int l, int t, int r, int b, int ew, int eh) /* GDI.444 */
{
    long w = ew < 0 ? -(long)ew : ew, h = eh < 0 ? -(long)eh : eh;
    if (l == r || t == b)
        return rgn_new(0, 0, 0, 0);
    if (w < 2 || h < 2)                 /* no corners: the rectangle, all of it (GD18) */
        return CreateRectRgn(min(l, r), min(t, b), max(l, r), max(t, b));
    return rgn_round(min(l, r), min(t, b), max(l, r), max(t, b), w / 2, h / 2);
}

/** @brief CreateEllipticRgnIndirect. @return the region, or 0 */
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
    RBUILD rb;
    CROSSINGS c;
    RECT box;
    long total = 0;
    int k, y, n, xs[MAXCROSS + 1];
    for (k = 0; k < npoly; k++) {
        if (counts[k] < 0)
            return 0;
        total += counts[k];
    }
    if (total > PTS_MAX)                /* GD5 on 3.1: 16383 points fail */
        return 0;
    h = rgn_new(0, 0, 0, 0);
    if (!h || total < 3 || !rb_begin(&rb))
        return h;
    points_box(pts, (int)total, &box);
    for (y = box.top; y < box.bottom; y++) {
        row_crossings(&c, pts, counts, npoly, TRUE, y);
        n = row_inside(&c, !(mode & 1), xs);
        if (n & 1)                      /* (more crossings than MAXCROSS) */
            xs[n++] = c.x[c.n - 1];
        rb_row(&rb, y, xs, n);
    }
    rb_end(&rb, h);
    return h;
}

/** @brief CreatePolygonRgn. @return the region, or 0 (rgn_polys) */
HRGN GDIAPI CreatePolygonRgn(const POINT __far *pts, int n, int mode) /* GDI.63 */
{
    return rgn_polys(pts, (const int __far *)&n, 1, mode);
}

/** @brief CreatePolyPolygonRgn. @return the region, or 0 (rgn_polys) */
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
 * @param y1 ...
 * @param x2 the end
 * @param y2 ...
 * @param fn receives x, y and data
 * @param data the program's
 */
void GDIAPI LineDDA(int x1, int y1, int x2, int y2, FARPROC fn, DWORD data) /* GDI.100 */
{
    typedef void (__far __pascal *DOTPROC)(int, int, DWORD);
    long dx = (long)x2 - x1, dy = (long)y2 - y1, i, e;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    long ax = dx * sx, ay = dy * sy, n = max(ax, ay), side = min(ax, ay);
    BOOL flat = ax >= ay;
    if (!fn)
        return;
    /* e: twice the shorter side's distance run, less what was stepped */
    e = dy >= 0 ? n - 1 : n;
    for (i = 0; i < n; i++) {
        BOOL both;
        ((DOTPROC)fn)(x1, y1, data);
        e += 2 * side;
        both = e >= 2 * n;
        if (both)
            e -= 2 * n;
        if (flat || both)
            x1 += sx;
        if (!flat || both)
            y1 += sy;
    }
}
