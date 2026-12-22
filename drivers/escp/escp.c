/**
 * @file escp.c
 * @brief ESCP.DRV: Epson ESC/P dot matrix printers, 9-pin (FX, LX, RX and
 *        the many that work as they do) and 24-pin (LQ).
 *
 * A page is a monochrome bitmap: everything GDI asks is drawn into it by
 * GDI's brute functions (dmBitBlt, dmOutput, dmExtTextOut), fonts are
 * GDI's. A finished page goes out as ESC * graphics, a strip of 8 or 24
 * rows at a time, blank strips only as paper feed.
 *
 * Commands (Epson's published ESC/P reference): ESC @ reset, ESC 2 and
 * ESC C n the page's length in lines of 1/6 inch, ESC * m nl nh graphics
 * (m 1: 8 pins, 120 dots an inch; 33: 24 pins, 120; 39: 24 pins, 180),
 * ESC J n paper feed (n/216 inch, on 24-pin printers n/180), CR, FF.
 *
 * The 9-pin printer's better quality is 216 dots an inch down: a strip is
 * printed in three passes, each a third of a pin's distance (1/216 inch)
 * further on.
 *
 * The device is chosen by its name: one with "24" in it is a 24-pin
 * printer.
 */
#include "prn.h"

#define ESC 27
#define SIDE 18                         /* margins left and right, 1/72 inch */
#define FOOT 36                         /* at the bottom: a page printed to its last
                                           line would feed a blank one */
#define MAXCOLS 2480                    /* 13.6 inches at 180 dots */

static const QUALITY q9[] = { { "Good (120 x 216)", 120, 216 }, { "Draft (120 x 72)", 120, 72 } };
static const QUALITY q24[] = { { "Good (180 x 180)", 180, 180 }, { "Draft (120 x 180)", 120, 180 } };
static const MODEL m9 = { "Epson ESC/P 9-pin", q9, 2, TRUE, 0 };
static const MODEL m24 = { "Epson ESC/P 24-pin", q24, 2, TRUE, 0 };

static BYTE __far strip[MAXCOLS * 3 + 8];       /* a strip, three bytes a column */

/** @brief The model a device's name means. */
const MODEL *drv_model(LPCSTR device)
{
    for (; device && *device; device++)
        if (device[0] == '2' && device[1] == '4')
            return &m24;
    return &m9;
}

/** @brief The page's size and dots an inch, as it is drawn on. */
void drv_area(LPDEVMODE dm, LPCSTR device, LPPDEV p)
{
    const MODEL *m = drv_model(device);
    const QUALITY *q = quality_of(dm, m);
    const PAPER *pp = paper_of(dm->dmPaperSize);
    short w = (short)((long)(pp->w - 2 * SIDE) * q->x / 72);
    short h = (short)((long)(pp->h - FOOT) * q->y / 72);
    if (w > MAXCOLS)
        w = MAXCOLS;
    p->pins24 = m == &m24;
    if (dm->dmOrientation == DMORIENT_LANDSCAPE) {
        p->width = h;
        p->height = w;
        p->resx = q->y;
        p->resy = q->x;
    } else {
        p->width = w;
        p->height = h;
        p->resx = q->x;
        p->resy = q->y;
    }
}

/** @brief The GDIINFO's abilities: what a memory bitmap can. */
void drv_info(GDIINFO __far *g)
{
    g->dpLines = 0x0002 | 0x0020;       /* LC_POLYLINE | LC_STYLED */
    g->dpPolygonals = 0x0008;           /* PC_SCANLINE */
    g->dpText = 0x0004 | 0x2000;        /* TC_CP_STROKE | TC_RA_ABLE */
    /* RC_BITBLT RC_BITMAP64 RC_GDI20_OUTPUT RC_BIGFONT */
    g->dpRaster = 0x0001 | 0x0008 | 0x0010 | 0x0400;
}

/** @brief The page's bitmap, laid out as GDI's own (over 64K: segments of
 *  bmScanSegment lines, selectors ahincr apart). */
BOOL drv_open(LPPDEV p)
{
    WORD wb = p->bm.bmWidthBytes, per = (WORD)(65536L / wb), nseg;
    DWORD total = (DWORD)wb * p->height;
    if (total > 0xFFF0L) {
        nseg = (p->height + per - 1) / per;
        total = (DWORD)(nseg - 1) * 65536L + (DWORD)(p->height - (nseg - 1) * per) * wb;
        p->bm.bmSegmentIndex = ahincr;
    } else
        p->bm.bmSegmentIndex = 0;
    p->bm.bmWidthPlanes = (DWORD)wb * p->height;
    p->bm.bmScanSegment = per;
    p->bm.bmFillBytes = (short)(65536L % wb);
    p->hpage = GlobalAlloc(0x2002, total);      /* GMEM_MOVEABLE | GMEM_SHARE */
    p->page = p->hpage ? GlobalLock(p->hpage) : 0;
    p->bm.bmBits = p->page;
    return p->page != 0;
}

/** @brief A row of the page. */
static LPBYTE row(LPPDEV p, WORD y)
{
    WORD seg = 0;
    if (p->bm.bmSegmentIndex) {
        seg = y / p->bm.bmScanSegment;
        y %= p->bm.bmScanSegment;
    }
    return (LPBYTE)MK_FP(SELECTOROF(p->page) + seg * p->bm.bmSegmentIndex,
                         OFFSETOF(p->page) + y * p->bm.bmWidthBytes);
}

/** @brief The page white. */
void drv_clear(LPPDEV p)
{
    short y;
    for (y = 0; y < p->height; y++)
        mem_set(row(p, y), 0xFF, p->bm.bmWidthBytes);
}

/** @brief An escape sequence of a letter and a number. */
static void esc(LPPDEV p, char c, BYTE n)
{
    out_byte(p, ESC);
    out_byte(p, (BYTE)c);
    out_byte(p, n);
}

/** @brief The printer reset and told the page's length; reset again at the end. */
void drv_doc(LPPDEV p, BOOL start)
{
    out_byte(p, ESC);
    out_byte(p, '@');
    if (!start)
        return;
    out_byte(p, ESC);
    out_byte(p, '2');
    esc(p, 'C', (BYTE)((paper_of(p->dm.dmPaperSize)->h + 6) / 12));
}

/**
 * @brief Gathers a strip: bit r of a column (from the top of its first
 *        byte) the page's row top + r.
 *
 * With three passes the bytes are the passes' instead: row r is bit r / 3
 * of byte r % 3.
 *
 * @param rows   8 or 24
 * @param cols   the strip's length
 * @param lines  the page's rows as printed
 * @param passes TRUE for the three-pass layout
 */
static void gather(LPPDEV p, short top, short rows, short cols, short lines, BOOL passes)
{
    BOOL land = p->dm.dmOrientation == DMORIENT_LANDSCAPE;
    short r, c, b;
    mem_set(strip, 0, cols * 3);
    if (land) {
        /* a column of the paper is a row of the page, from its foot up */
        for (c = 0; c < cols; c++) {
            LPBYTE s = row(p, p->height - 1 - c);
            for (r = 0; r < rows && top + r < lines; r++)
                if (!(s[(top + r) >> 3] & (0x80 >> ((top + r) & 7)))) {
                    if (passes)
                        strip[c * 3 + r % 3] |= 0x80 >> (r / 3);
                    else
                        strip[c * 3 + (r >> 3)] |= 0x80 >> (r & 7);
                }
        }
        return;
    }
    for (r = 0; r < rows && top + r < lines; r++) {
        LPBYTE s = row(p, top + r);
        BYTE bit = passes ? 0x80 >> (r / 3) : 0x80 >> (r & 7);
        short k = passes ? r % 3 : r >> 3;
        for (b = 0; b < (cols + 7) / 8; b++) {
            BYTE v = (BYTE)~s[b];
            for (c = b * 8; v; c++, v <<= 1)
                if (v & 0x80)
                    strip[c * 3 + k] |= bit;
        }
    }
}

/** @brief The graphics of one pass, up to its last dot.
 *  @param k   the byte of each column
 *  @param n   how many bytes a column (1 or 3)
 *  @param mode ESC *'s */
static void graphics(LPPDEV p, short cols, short k, short n, BYTE mode)
{
    short c, i, last = 0;
    for (c = 0; c < cols; c++)
        for (i = 0; i < n; i++)
            if (strip[c * 3 + k + i])
                last = c + 1;
    if (!last)
        return;
    esc(p, '*', mode);
    out_byte(p, (BYTE)last);
    out_byte(p, (BYTE)(last >> 8));
    for (c = 0; c < last; c++)
        for (i = 0; i < n; i++)
            out_byte(p, strip[c * 3 + k + i]);
    out_byte(p, 13);
}

/** @brief The page sent. */
void drv_print(LPPDEV p)
{
    BOOL land = p->dm.dmOrientation == DMORIENT_LANDSCAPE;
    short cols = land ? p->height : p->width, lines = land ? p->width : p->height;
    short resx = land ? p->resy : p->resx, resy = land ? p->resx : p->resy;
    BOOL three = !p->pins24 && resy == 216;
    short rows = p->pins24 || three ? 24 : 8, top, feed = 0;
    for (top = 0; top < lines && !p->aborted; top += rows) {
        short i, used = 0;
        gather(p, top, rows, cols, lines, three);
        for (i = 0; i < cols * 3 && !used; i++)
            used = strip[i];
        if (!used) {
            feed++;
            continue;
        }
        for (; feed; feed--)            /* (24/216 or 24/180 inch: a strip either way) */
            esc(p, 'J', 24);
        if (p->pins24)
            graphics(p, cols, 0, 3, resx == 180 ? 39 : 33);
        else if (three) {
            graphics(p, cols, 0, 1, 1);
            esc(p, 'J', 1);
            graphics(p, cols, 1, 1, 1);
            esc(p, 'J', 1);
            graphics(p, cols, 2, 1, 1);
            esc(p, 'J', 22);
            continue;
        } else
            graphics(p, cols, 0, 1, 1);
        feed = 1;
    }
    out_byte(p, 12);
}

/* ---- the drawing entries: the page's bitmap or a memory one ---- */

/** @brief Where to draw: a memory bitmap, or the page once one is begun.
 *  @return NULL when nothing is printed */
static LPVOID target(LPVOID dev)
{
    if (IS_BITMAP(dev))
        return dev;
    return page_need((LPPDEV)dev) ? (LPVOID)&((LPPDEV)dev)->bm : NULL;
}

/** @brief The bitmap to ask about, printing or not. */
static LPVOID any(LPVOID dev)
{
    return IS_BITMAP(dev) ? dev : (LPVOID)&((LPPDEV)dev)->bm;
}

/** @brief Pens and brushes (fonts are GDI's) (DDK RealizeObject). */
DWORD EXPORT RealizeObject(LPVOID dev, short style, LPVOID in, LPVOID out, LPVOID xform)
{
    if (style == OBJ_FONT)
        return 0;
    return dmRealizeObject(any(dev), style, in, out, xform);
}

/** @brief Device fonts: none (DDK EnumDFonts). */
WORD EXPORT EnumDFonts(LPVOID dev, LPCSTR face, FARPROC cb, LPVOID data)
{
    (void)dev, (void)face, (void)cb, (void)data;
    return 1;
}

/** @brief DDK BitBlt. */
WORD EXPORT BitBlt(LPVOID dst, short dx, short dy, LPVOID src, short sx, short sy, short w, short h,
                   DWORD rop, LPVOID brush, LPDRAWMODE dm)
{
    LPVOID t = target(dst);
    if (src && !IS_BITMAP(src) && !(src = target(src)))
        return 0;
    return t ? dmBitBlt(t, dx, dy, src, sx, sy, w, h, rop, brush, dm) : 1;
}

/** @brief DDK Output. */
WORD EXPORT Output(LPVOID dev, WORD style, WORD n, LPPOINT pts, LPVOID pen, LPVOID brush,
                   LPDRAWMODE dm, LPRECT clip)
{
    LPVOID t = target(dev);
    return t ? dmOutput(t, style, n, pts, pen, brush, dm, clip) : 1;
}

/** @brief DDK Pixel. */
DWORD EXPORT Pixel(LPVOID dev, short x, short y, DWORD c, LPDRAWMODE dm)
{
    LPVOID t = target(dev);
    return t ? dmPixel(t, x, y, c, dm) : 1;
}

/** @brief DDK ScanLR. */
WORD EXPORT ScanLR(LPVOID dev, short x, short y, DWORD c, WORD style)
{
    LPVOID t = target(dev);
    return t ? dmScanLR(t, x, y, c, style) : (WORD)-1;
}

/** @brief DDK ExtTextOut (a negative count only measures). */
DWORD EXPORT ExtTextOut(LPVOID dev, short x, short y, LPRECT clip, LPCSTR s, short n, LPFONTINFO f,
                        LPDRAWMODE dm, LPTEXTXFORM xf, LPSHORT widths, LPRECT opaque, WORD opts)
{
    LPVOID t = n < 0 ? any(dev) : target(dev);
    if (!t) {                           /* nothing is printed: only the extent */
        t = any(dev);
        n = -n;
        if (!n)
            return 0;
    }
    return dmExtTextOut(t, x, y, clip, s, n, f, dm, xf, widths, opaque, opts);
}

/** @brief DDK StrBlt. */
DWORD EXPORT StrBlt(LPVOID dev, short x, short y, LPRECT clip, LPCSTR s, short n, LPFONTINFO f,
                    LPDRAWMODE dm, LPTEXTXFORM xf)
{
    return ExtTextOut(dev, x, y, clip, s, n, f, dm, xf, 0, 0, 0);
}

/** @brief DDK GetCharWidth. */
WORD EXPORT GetCharWidth(LPVOID dev, LPSHORT buf, WORD first, WORD last, LPFONTINFO f, LPDRAWMODE dm,
                         LPTEXTXFORM xf)
{
    return dmGetCharWidth(any(dev), buf, first, last, f, dm, xf);
}
