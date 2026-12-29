/**
 * @file rgn.c
 * @brief Regions: y-x banded rectangle lists and the region API.
 *
 * A region is a list of non-overlapping rectangles in bands: rectangles
 * of a band share top and bottom and are sorted by left; bands are sorted
 * by top and adjacent bands with the same rectangles are merged. Every
 * result of an operation is in that form, so equal regions compare equal
 * rectangle by rectangle. 3.1's own representation is not visible to
 * programs (no GetRegionData in 3.1). Return values follow the SDK
 * (NULLREGION 1, SIMPLEREGION 2, COMPLEXREGION 3, ERROR 0); GD2 saw them
 * on 3.1.
 *
 * The region object in GDI's DGROUP is its header and the XP of its
 * rectangles (RGNDATA), which are in GDI's own heaps (heap.c): a region
 * takes 0Eh bytes of DGROUP however many rectangles it has (GD4: 3.1's
 * rectangle region took 2Ah, its rectangles were in DGROUP too; 3.1
 * refused a region of more than 384 rectangles in bands of 128, or of 128
 * one-rectangle bands). One region's rectangles are one block, so at
 * most about 8000 of them.
 */
#include "gdi.h"

/** The most rectangles one block holds. */
#define RGN_MAX ((0xFF00 - sizeof(RGNDATA)) / sizeof(RECT))
#define LAST_Y 0x7FFF                   /* no band goes on below it */

/* ---- a region's rectangles ---- */

/** @brief A region's rectangles. @param h the region @return they, or NULL for another handle */
LPRGN rgn_ptr(HRGN h)
{
    LPRGNOBJ o = obj_get(h, RGN_MAGIC);
    return o ? xptr(o->xData) : 0;
}

/** @brief What the region functions answer: NULLREGION, SIMPLEREGION or COMPLEXREGION, ERROR
 *         for no region. */
int rgn_complexity(LPRGN r)
{
    if (!r)
        return ERROR;
    if (!r->n)                          /* (rgn_api_rect: an upside-down one) */
        return r->box.left < r->box.right ? SIMPLEREGION : NULLREGION;
    return r->n == 1 ? SIMPLEREGION : COMPLEXREGION;
}

/**
 * @brief Makes room for rectangles.
 * @param h the region
 * @param n how many it must hold
 * @return its rectangles, perhaps elsewhere; NULL: no memory, or too many
 */
static LPRGN rgn_reserve(HRGN h, WORD n)
{
    LPRGNOBJ o = obj_get(h, RGN_MAGIC);
    LPRGN r;
    XP x;
    if (!o)
        return 0;
    r = xptr(o->xData);
    if (n <= r->cap)
        return r;
    n += 4;
    if (n > RGN_MAX || !(x = xrealloc(o->xData, RGNDATA_SIZE(n))))
        return 0;
    o->xData = x;
    r = xptr(x);
    r->cap = n;
    return r;
}

/** @brief Makes a region's box anew from its rectangles. */
static void rgn_fix_box(LPRGN r)
{
    const RECT __far *q = r->r;
    RECT box;
    WORD i;
    if (!r->n) {
        mem_set(&r->box, 0, sizeof(RECT));
        return;
    }
    box = *q;
    box.bottom = q[r->n - 1].bottom;
    for (i = r->n - 1; i; i--) {
        q++;
        if (q->left < box.left)
            box.left = q->left;
        if (q->right > box.right)
            box.right = q->right;
    }
    r->box = box;
}

/**
 * @brief Makes a region one rectangle.
 * @param h  the region
 * @param l  its left
 * @param t  its top
 * @param r_ its right; at or left of l: an empty region (GD18, "rect": it
 *           is not put right)
 * @param b  its bottom; at or above t: also empty, though a program's own
 *           region then keeps the rectangle (rgn_api_rect)
 */
void rgn_set_rect(HRGN h, int l, int t, int r_, int b)
{
    LPRGN r = rgn_reserve(h, 1);
    if (!r)
        return;
    r->n = l < r_ && t < b;
    if (r->n) {
        r->box.left = l;
        r->box.top = t;
        r->box.right = r_;
        r->box.bottom = b;
        r->r[0] = r->box;
    } else
        mem_set(&r->box, 0, sizeof(RECT));
}

/**
 * @brief CreateRectRgn's and SetRectRgn's rectangle. 3.1 makes a region
 *        with nothing in it for a right edge at or left of the left one,
 *        but not for a bottom at or above the top (GD18, "rect"): that one
 *        counts as SIMPLEREGION, has the box as given and equals another
 *        such, though no point is in it. Its rectangle is noted in the box
 *        alone, so that every operation takes the region as the empty one
 *        it is.
 * @param h  the region
 * @param l  the rectangle
 * @param t  ...
 * @param r_ ...
 * @param b  ...
 */
static void rgn_api_rect(HRGN h, int l, int t, int r_, int b)
{
    LPRGN r;
    rgn_set_rect(h, l, t, r_, b);
    r = rgn_ptr(h);
    if (r && l < r_ && t >= b) {
        r->box.left = l;
        r->box.top = t;
        r->box.right = r_;
        r->box.bottom = b;
    }
}

/**
 * @brief Makes a region of one rectangle.
 * @param l its left
 * @param t its top
 * @param r its right
 * @param b its bottom; an inverted one makes an empty region
 * @return the region, or 0: no memory
 */
HRGN rgn_new(int l, int t, int r, int b)
{
    XP x = xalloc(RGNDATA_SIZE(1));
    HRGN h;
    if (!x)
        return 0;
    h = obj_alloc(RGN_MAGIC, sizeof(RGNOBJ));
    if (!h) {
        xfree(x);
        return 0;
    }
    ((LPRGNOBJ)obj_get(h, RGN_MAGIC))->xData = x;
    ((LPRGN)xptr(x))->cap = 1;
    rgn_set_rect(h, l, t, r, b);
    return h;
}

/** @brief Frees a region. */
void rgn_free(HRGN h)
{
    LPRGNOBJ o = obj_get(h, RGN_MAGIC);
    if (!o)
        return;
    xfree(o->xData);
    obj_free(h);
}

/**
 * @brief Copies a region's rectangles (SaveDC keeps the clip region so).
 * @param h the region
 * @return the copy, or 0
 */
XP rgn_dup_data(HRGN h)
{
    LPRGN s = rgn_ptr(h);
    WORD n;
    XP x;
    if (!s)
        return 0;
    n = s->n;
    x = xalloc(RGNDATA_SIZE(n ? n : 1));
    if (!x)
        return 0;
    s = rgn_ptr(h);
    mem_copy(xptr(x), s, RGNDATA_SIZE(n));
    ((LPRGN)xptr(x))->cap = n ? n : 1;
    return x;
}

/**
 * @brief Gives a region other rectangles.
 * @param h the region
 * @param x they; the region's from now on
 * @return as rgn_complexity
 */
int rgn_set_data(HRGN h, XP x)
{
    LPRGNOBJ o = obj_get(h, RGN_MAGIC);
    if (!o || !x)
        return ERROR;
    xfree(o->xData);
    o->xData = x;
    return rgn_complexity(xptr(x));
}

/**
 * @brief Copies a region into another.
 * @param dst the one changed
 * @param src the other
 * @return as rgn_complexity; ERROR for no region or no memory
 */
int rgn_copy(HRGN dst, HRGN src)
{
    LPRGN s, d;
    WORD n;
    if (dst == src)
        return rgn_complexity(rgn_ptr(src));
    s = rgn_ptr(src);
    if (!s)
        return ERROR;
    n = s->n;
    d = rgn_reserve(dst, n ? n : 1);
    if (!d)
        return ERROR;
    s = rgn_ptr(src);
    mem_copy(d->r, s->r, n * sizeof(RECT));
    d->n = n;
    d->box = s->box;
    return rgn_complexity(d);
}

/** @brief Moves a rectangle. */
static void rect_move(RECT __far *r, int dx, int dy)
{
    r->left += dx;
    r->right += dx;
    r->top += dy;
    r->bottom += dy;
}

/** @brief Moves a region. @param h the region @param dx to the right @param dy down */
void rgn_offset(HRGN h, int dx, int dy)
{
    LPRGN r = rgn_ptr(h);
    WORD i;
    if (!r)
        return;
    for (i = 0; i < r->n; i++)
        rect_move(&r->r[i], dx, dy);
    if (r->n || r->box.left < r->box.right)     /* (else empty; the latter: rgn_api_rect) */
        rect_move(&r->box, dx, dy);
}

/* ---- combining: a sweep over the bands of both regions ---- */

/* one of the two regions a sweep goes over */
typedef struct {
    LPRGN r;
    WORD at;                            /* the first rectangle not above the sweep */
    WORD n;                             /* those from there on in the band here, 0: none */
} OPERAND;

/* the region a sweep makes */
typedef struct {
    XP x;
    LPRGN r;
    WORD n, cap;                        /* its rectangles so far; the room */
    WORD prev, nprev;                   /* the last band's first one, and how many */
    int bottom;                         /* the last band's bottom */
} RESULT;

/**
 * @brief The band of a region that covers a row; the bands above it are
 *        passed for good.
 * @param o the region: at and n are set
 * @param y the row
 * @return the next row where the region changes, LAST_Y for none
 */
static int band_at(OPERAND *o, int y)
{
    LPRGN r = o->r;
    WORD i = o->at, k;
    int top;
    while (i < r->n && r->r[i].bottom <= y)
        i++;
    o->at = i;
    o->n = 0;
    if (i >= r->n)
        return LAST_Y;
    top = r->r[i].top;
    if (top > y)
        return top;
    for (k = i + 1; k < r->n && r->r[k].top == top; k++)
        ;
    o->n = k - i;
    return r->r[i].bottom;
}

/** @brief Room for so many rectangles more. @return FALSE: no memory, or too many */
static BOOL result_room(RESULT *o, WORD more)
{
    WORD need = o->n + more, cap;
    XP x;
    if (need <= o->cap)
        return TRUE;
    cap = min(need + o->cap / 2, RGN_MAX);
    if (need > cap || !(x = xrealloc(o->x, RGNDATA_SIZE(cap))))
        return FALSE;
    o->x = x;
    o->r = xptr(x);
    o->cap = cap;
    return TRUE;
}

/**
 * @brief The rectangles of a band where the operation holds: the two
 *        regions' edges from left to right.
 * @param o   receives them, after its n rectangles (which stays)
 * @param a   the first region
 * @param b   the other
 * @param in  the operation: bit (in a) + 2 (in b) set where it holds
 * @param top the band
 * @param bottom ...
 * @return how many
 */
static WORD band_merge(RESULT *o, const OPERAND *a, const OPERAND *b, BYTE in, int top, int bottom)
{
    /* (left and right are 4 bytes apart, a rectangle's right and the next
       one's left too: the edges are every second int) */
    const int __far *pa = &a->r->r[a->at].left, __far *pb = &b->r->r[b->at].left;
    WORD ea = 2 * a->n, eb = 2 * b->n, state = 0, cnt = 0;
    RECT __far *q = &o->r->r[o->n];
    BOOL open = FALSE;
    while (ea || eb) {
        int x = !eb || (ea && *pa < *pb) ? *pa : *pb;
        BOOL now;
        for (; ea && *pa == x; pa += 2, ea--)
            state ^= 1;
        for (; eb && *pb == x; pb += 2, eb--)
            state ^= 2;
        now = (in >> state) & 1;
        if (now == open)
            continue;
        open = now;
        if (now) {
            q->left = x;
            q->top = top;
            q->bottom = bottom;
        } else {
            q->right = x;
            q++;
            cnt++;
        }
    }
    return cnt;
}

/**
 * @brief Keeps a band band_merge made; one that has the same rectangles as
 *        the band ending at its top makes that one taller.
 * @param o      the result
 * @param cnt    the band's rectangles
 * @param top    the band
 * @param bottom ...
 */
static void band_keep(RESULT *o, WORD cnt, int top, int bottom)
{
    RECT __far *q = &o->r->r[o->n], __far *p = &o->r->r[o->prev];
    WORD k;
    if (cnt && cnt == o->nprev && o->bottom == top) {
        for (k = 0; k < cnt && p[k].left == q[k].left && p[k].right == q[k].right; k++)
            ;
        if (k == cnt) {
            for (k = 0; k < cnt; k++)
                p[k].bottom = bottom;
            o->bottom = bottom;
            return;
        }
    }
    o->prev = o->n;
    o->nprev = cnt;
    o->bottom = bottom;
    o->n += cnt;
}

/**
 * @brief Combines two regions.
 * @param dst  receives the result; may be either of them
 * @param ha   the first region
 * @param hb   the other, or 0
 * @param rb   with hb 0, the other's rectangles (on the stack)
 * @param mode RGN_AND, RGN_OR, RGN_XOR or RGN_DIFF
 * @return as rgn_complexity; ERROR for no region or no memory
 */
static int combine(HRGN dst, HRGN ha, HRGN hb, LPRGN rb, int mode)
{
    /* (bit 1: in the first only, bit 2: in the other only, bit 3: in both) */
    static const BYTE inside[] = { 0, 0x08, 0x0E, 0x06, 0x02 };
    OPERAND a, b;
    RESULT o;
    int y = -LAST_Y - 1, next;
    a.r = rgn_ptr(ha);
    b.r = hb ? rgn_ptr(hb) : rb;
    if (!a.r || !b.r)
        return ERROR;
    mem_set(&o, 0, sizeof o);
    o.cap = min(a.r->n + b.r->n + 8, 0x1000);
    o.x = xalloc(RGNDATA_SIZE(o.cap));
    if (!o.x)
        return ERROR;
    o.r = xptr(o.x);
    a.r = rgn_ptr(ha);
    b.r = hb ? rgn_ptr(hb) : rb;
    a.at = b.at = 0;
    for (; y != LAST_Y; y = next) {
        int ya = band_at(&a, y), yb = band_at(&b, y);
        next = min(ya, yb);
        if (!a.n && !b.n)
            continue;
        if (o.n + a.n + b.n + 1 > o.cap) {
            if (!result_room(&o, a.n + b.n + 1)) {
                xfree(o.x);
                return ERROR;
            }
            a.r = rgn_ptr(ha);          /* (they may have moved) */
            b.r = hb ? rgn_ptr(hb) : rb;
        }
        band_keep(&o, band_merge(&o, &a, &b, inside[mode], y, next), y, next);
    }
    o.r->n = o.n;
    o.r->cap = o.cap;
    rgn_fix_box(o.r);
    return rgn_set_data(dst, o.x);
}

/**
 * @brief Combines two regions, or copies one.
 * @param dst  receives the result; may be either of them
 * @param ha   the first
 * @param hb   the other (RGN_COPY: not looked at)
 * @param mode RGN_*
 * @return as rgn_complexity; ERROR for no region or no memory
 */
int rgn_combine(HRGN dst, HRGN ha, HRGN hb, int mode)
{
    if (mode == RGN_COPY)
        return rgn_copy(dst, ha);
    if (!hb)
        return ERROR;
    return combine(dst, ha, hb, 0, mode);
}

/**
 * @brief Combines a region with a rectangle, without an object for it.
 * @param h    the region, changed
 * @param l    the rectangle; an inverted one is empty (GD18, "clip":
 *             IntersectClipRect(28, 28, 0, 0) leaves nothing)
 * @param t    ...
 * @param r    ...
 * @param b    ...
 * @param mode RGN_AND, RGN_OR, RGN_XOR or RGN_DIFF
 * @return as rgn_complexity
 */
int rgn_op_rect(HRGN h, int l, int t, int r, int b, int mode)
{
    RGNDATA one;
    one.cap = 1;
    one.n = l < r && t < b;
    one.r[0].left = l;
    one.r[0].top = t;
    one.r[0].right = r;
    one.r[0].bottom = b;
    one.box = one.r[0];
    return combine(h, h, 0, &one, mode);
}

/* ---- API ---- */

/** @brief CreateRectRgn. @return the region, or 0 */
HRGN GDIAPI CreateRectRgn(int l, int t, int r, int b)              /* GDI.64 */
{
    HRGN h = rgn_new(0, 0, 0, 0);
    if (h)
        rgn_api_rect(h, l, t, r, b);
    return h;
}

/** @brief CreateRectRgnIndirect. @return the region, or 0 */
HRGN GDIAPI CreateRectRgnIndirect(const RECT __far *rc)            /* GDI.65 */
{
    return rc ? CreateRectRgn(rc->left, rc->top, rc->right, rc->bottom) : 0;
}

/** @brief SetRectRgn. @return the region, or 0 for another handle */
HRGN GDIAPI SetRectRgn(HRGN h, int l, int t, int r, int b)         /* GDI.172 */
{
    if (!rgn_ptr(h))
        return 0;
    rgn_api_rect(h, l, t, r, b);
    return h;
}

/**
 * @brief CombineRgn. @return the result's kind, ERROR for a bad region or mode
 */
int GDIAPI CombineRgn(HRGN d, HRGN a, HRGN b, int mode)            /* GDI.47 */
{
    if (!rgn_ptr(d) || mode < RGN_AND || mode > RGN_COPY)
        return ERROR;
    return rgn_combine(d, a, b, mode);
}

/** @brief OffsetRgn. @return the region's kind, ERROR for no region */
int GDIAPI OffsetRgn(HRGN h, int dx, int dy)                        /* GDI.101 */
{
    LPRGN r = rgn_ptr(h);
    if (!r)
        return ERROR;
    rgn_offset(h, dx, dy);
    return rgn_complexity(rgn_ptr(h));
}

/** @brief GetRgnBox. @return the region's kind, ERROR for no region */
int GDIAPI GetRgnBox(HRGN h, RECT __far *rc)                        /* GDI.134 */
{
    LPRGN r = rgn_ptr(h);
    if (!r || !rc)
        return ERROR;
    *rc = r->box;
    return rgn_complexity(r);
}

/** @brief PtInRegion: is a point in a region? */
BOOL GDIAPI PtInRegion(HRGN h, int x, int y)                        /* GDI.161 */
{
    LPRGN r = rgn_ptr(h);
    const RECT __far *q;
    WORD i;
    if (!r || !r->n || x < r->box.left || x >= r->box.right || y < r->box.top || y >= r->box.bottom)
        return FALSE;
    for (i = r->n, q = r->r; i && q->top <= y; i--, q++)        /* (the bands go down) */
        if (y < q->bottom && x >= q->left && x < q->right)
            return TRUE;
    return FALSE;
}

/**
 * @brief Does a rectangle meet a region: the test of RectInRegion and
 *        RectVisible (GD18, "rectin", the probe marked as made for 3.0 and
 *        for 3.1).
 *
 * An inverted rectangle is put right. To code of a module made for 3.0 or
 * earlier its right and bottom edges belong to it (an empty one is a
 * point); to code made for 3.1 they do not, and an empty one meets nothing.
 *
 * @param r  the region's rectangles
 * @param rc the rectangle
 * @param cs the calling code's segment
 * @return 0101h when they meet, as 3.1 answers, or 0
 */
BOOL rgn_rect_in(LPRGN r, const RECT __far *rc, WORD cs)
{
    WORD i;
    long l, t, rt, b;
    if (!r || !rc)
        return FALSE;
    l = min(rc->left, rc->right);
    rt = max(rc->left, rc->right);
    t = min(rc->top, rc->bottom);
    b = max(rc->top, rc->bottom);
    if (GetExpWinVer(cs) <= 0x0300)
        rt++, b++;
    if (l >= rt || t >= b)
        return FALSE;
    for (i = 0; i < r->n && r->r[i].top < b; i++)
        if (l < r->r[i].right && rt > r->r[i].left && t < r->r[i].bottom)
            return 0x0101;
    return FALSE;
}

/** @brief RectInRegion, 3.0's entry; both answer alike (GD18). */
BOOL GDIAPI RectInRegionOld(HRGN h, const RECT __far *rc)           /* GDI.181 */
{
    return rgn_rect_in(rgn_ptr(h), rc, CALLER_CS(rc));
}

/** @brief RectInRegion: does a rectangle meet a region (rgn_rect_in)? */
BOOL GDIAPI RectInRegion(HRGN h, const RECT __far *rc)              /* GDI.466 */
{
    return rgn_rect_in(rgn_ptr(h), rc, CALLER_CS(rc));
}

/** @brief Are two blocks of memory the same? @param n their bytes, even */
static BOOL same(const void __far *a, const void __far *b, WORD n)
{
    const WORD __far *p = a, __far *q = b;
    for (n >>= 1; n && *p == *q; n--)
        p++, q++;
    return !n;
}

/** @brief EqualRgn. @return TRUE for the same rectangles, ERROR (0) for no region */
BOOL GDIAPI EqualRgn(HRGN a, HRGN b)                                /* GDI.72 */
{
    LPRGN ra = rgn_ptr(a), rb = rgn_ptr(b);
    if (!ra || !rb)
        return ERROR;
    /* (the box: also a region that is a rectangle in name only, rgn_api_rect) */
    return ra->n == rb->n && same(&ra->box, &rb->box, sizeof(RECT)) &&
           same(ra->r, rb->r, ra->n * sizeof(RECT));
}
