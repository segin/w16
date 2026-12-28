/**
 * @file bitmap.c
 * @brief Memory bitmaps and DIBs.
 *
 * A bitmap's bits are a PBITMAP (DDK) the driver draws on directly. As
 * observed on 3.1 (GD1, tests/gdi): one global block holds the 20h-byte
 * PBITMAP and then the bits (bmBits = selector:0020h); bmWidthPlanes is
 * bmWidthBytes * bmHeight; bmScanSegment and bmFillBytes are 65536 divided
 * by (resp. modulo) the bytes of one scan line of all planes, also for
 * bitmaps under 64K; scan lines are stored with all planes of a line
 * together (DDK, PBITMAP). Bigger bitmaps span segments __AHINCR apart
 * with bmScanSegment lines in each (DDK).
 *
 * SetDIBits/GetDIBits go to the driver's DeviceBitmapBits with the DC's
 * DRAWMODE; a BITMAPCOREHEADER (OS/2 format) is first converted to a
 * BITMAPINFOHEADER (GD1: 3.1 passed such a copy, size 28h, width, height,
 * planes 1, the bit count, the rest zero).
 */
#include "gdi.h"

#define PBM_HDR 0x20                    /* the PBITMAP before the bits */
#define CBM_INIT 4                      /* CreateDIBitmap: set the bits */
#define MM_TEXT 1
#define RC_BITBLT 0x0001                /* GDIINFO's dpRaster */
#define RC_DIBTODEV 0x0200
#define RC_STRETCHDIB 0x2000
#define GMEM_BITS (GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE)

typedef WORD (__far __pascal *DRVSTRETCHDIB)(LPVOID, WORD, short, short, short, short, short, short,
                                             short, short, const void __far *, LPVOID, LPVOID,
                                             DWORD, LPVOID, DRAWMODE __far *, LPRECT);

WORD GDIAPI GetPaletteEntries(HPALETTE, WORD, WORD, PALETTEENTRY __far *);
WORD GDIAPI GetNearestPaletteIndex(HPALETTE, COLORREF);

/* ---- a bitmap's bits ---- */

/** @brief A bitmap's PBITMAP. @param h the bitmap @return it, or NULL for no bitmap */
LPPBITMAP bm_pbitmap(HBITMAP h)
{
    LPBITMAPOBJ b = obj_get(h, BITMAP_MAGIC);
    if (!b || !b->hBits)
        return 0;
    return (LPPBITMAP)MAKELP(b->sel, 0);
}

/**
 * @brief The address of a scan line's first plane.
 * @param pb the bitmap
 * @param y  the line
 * @return its address; the line is in one segment
 */
BYTE __far *bm_scan(LPPBITMAP pb, int y)
{
    WORD sel = SELECTOROF(pb->bmBits), line = y;
    if (pb->bmSegmentIndex) {
        sel += y / pb->bmScanSegment * pb->bmSegmentIndex;
        line = y % pb->bmScanSegment;
    }
    return (BYTE __far *)MAKELP(sel, OFFSETOF(pb->bmBits) +
                                         line * ((WORD)pb->bmWidthBytes * pb->bmPlanes));
}

/** @brief The bytes of a plane's scan line, even. @param w its pixels @param bpp their bits */
static DWORD scan_bytes(int w, int bpp)
{
    return (((DWORD)w * bpp + 15) >> 4) << 1;
}

/**
 * @brief Fills in a new PBITMAP; bmBits and bmSegmentIndex are the caller's.
 * @param pb     the PBITMAP, zeroed
 * @param w      its width
 * @param h      its height
 * @param planes its planes
 * @param bpp    its bits per pixel and plane
 * @param wb     the bytes of a plane's scan line
 * @param dev    the device's PDEVICE
 */
static void pbm_fill(LPPBITMAP pb, int w, int h, int planes, int bpp, WORD wb, LPVOID dev)
{
    WORD scan = wb * planes;
    pb->bmType = 0;
    pb->bmWidth = w;
    pb->bmHeight = h;
    pb->bmWidthBytes = wb;
    pb->bmPlanes = planes;
    pb->bmBitsPixel = bpp;
    pb->bmWidthPlanes = (DWORD)wb * h;
    pb->bmScanSegment = (short)(65536L / scan);
    pb->bmFillBytes = (short)(65536L % scan);
    pb->bmlpPDevice = dev;
}

/**
 * @brief Raw bits to or from a bitmap: GetBitmapBits, SetBitmapBits.
 *
 * Scan line after scan line, each with its planes one after the other, as
 * they lie in the bitmap, but without its segments' fill. A bitmap over
 * 64K is given plane by plane instead (GD18, "huge": all lines of the first
 * plane, then the second's).
 *
 * @param h   the bitmap
 * @param n   the most bytes
 * @param buf the program's bits; they may cross segments (__AHINCR apart)
 * @param get nonzero to read the bitmap
 * @return the bytes copied
 */
static DWORD bits_copy(HBITMAP h, DWORD n, void __far *buf, int get)
{
    LPPBITMAP pb = bm_pbitmap(h);
    void __far *user = MAKELP(SELECTOROF(buf), 0);
    DWORD done = 0, piece;
    int y, p, passes, lines;
    if (!pb)
        return 0;
    piece = (DWORD)(WORD)pb->bmWidthBytes * pb->bmPlanes;
    passes = 1;
    lines = pb->bmHeight;
    if (pb->bmSegmentIndex) {
        passes = pb->bmPlanes;
        piece = (WORD)pb->bmWidthBytes;
    } else {                            /* in one segment: all lines at once */
        piece *= lines;
        lines = 1;
    }
    for (p = 0; p < passes; p++)
        for (y = 0; y < lines && done < n; y++) {
            BYTE __far *bm = bm_scan(pb, y) + p * (WORD)piece;
            void __far *seg = MAKELP(SELECTOROF(bm), 0);
            DWORD k = min(n - done, piece), at = OFFSETOF(buf) + done;
            if (get)
                huge_copy(user, at, seg, OFFSETOF(bm), k);
            else
                huge_copy(seg, OFFSETOF(bm), user, at, k);
            done += k;
        }
    return done;
}

/* ---- making and freeing ---- */

/**
 * @brief The memory of a bitmap's PBITMAP and bits: one block when it is
 *        under 64K, else a second one for the bits, no scan line of which
 *        crosses a segment.
 * @param b    the bitmap, its handles 0; what was allocated stays in them
 * @param scan the bytes of a scan line of all planes
 * @param h    the lines
 * @return the PBITMAP, bmBits and bmSegmentIndex set, or NULL: no memory
 */
static LPPBITMAP bits_alloc(LPBITMAPOBJ b, WORD scan, int h)
{
    DWORD total = (DWORD)scan * h;
    BOOL big = total + PBM_HDR > 0xFFF0L;
    LPPBITMAP pb;
    b->hBits = GlobalAlloc(GMEM_BITS, big ? PBM_HDR : PBM_HDR + total);
    if (big) {
        WORD perseg = (WORD)(65536L / scan), full = (h - 1) / perseg;
        b->hHuge = GlobalAlloc(GMEM_BITS, full * 65536L + (DWORD)(h - full * perseg) * scan);
        if (!b->hHuge)
            return 0;
    }
    if (!b->hBits)
        return 0;
    pb = GlobalLock(b->hBits);
    if (big) {
        pb->bmBits = GlobalLock(b->hHuge);
        pb->bmSegmentIndex = gdi_ahincr;
    } else
        pb->bmBits = (BYTE __far *)pb + PBM_HDR;
    return pb;
}

/**
 * @brief bm_create with the length of a scan line given
 *        (CreateBitmapIndirect's bmWidthBytes).
 * @param w      its width
 * @param h      its height
 * @param planes its planes
 * @param bpp    its bits per pixel and plane
 * @param line   the bytes of a plane's scan line, even; one the width does
 *               not fit in is not taken
 * @param bits   its first contents (as SetBitmapBits), or NULL
 * @param flags  BMF_*
 * @return the bitmap, or 0
 */
static HBITMAP bm_make(int w, int h, int planes, int bpp, WORD line, const void __far *bits,
                       WORD flags)
{
    HANDLE hb;
    LPBITMAPOBJ b;
    LPPBITMAP pb;
    DWORD wb;
    if (w <= 0 || h <= 0 || planes <= 0 || bpp <= 0)
        return 0;
    wb = scan_bytes(w, bpp);
    if (line > wb)
        wb = line;
    if (wb * planes > 0xFFFFL)          /* a scan line of all planes must fit a segment */
        return 0;
    hb = obj_alloc(BITMAP_MAGIC, sizeof(BITMAPOBJ));
    if (!hb)
        return 0;
    b = obj_get(hb, BITMAP_MAGIC);
    b->flags = flags;
    pb = bits_alloc(b, (WORD)wb * planes, h);
    if (!pb) {
        if (b->hBits)
            GlobalFree(b->hBits);
        if (b->hHuge)
            GlobalFree(b->hHuge);
        obj_free(hb);
        return 0;
    }
    b->sel = SELECTOROF(pb);
    /* GD8 (GD1's log) on 3.1: the display's PDEVICE, for CreateBitmap's
       bitmaps as for CreateCompatibleBitmap's (on a memory DC too) */
    pbm_fill(pb, w, h, planes, bpp, (WORD)wb, display ? display->lpPDevice : 0);
    if (bits)                           /* as SetBitmapBits: across segments */
        bits_copy(hb, wb * planes * h, (void __far *)bits, 0);
    return hb;
}

/**
 * @brief Makes a bitmap.
 * @param w      its width
 * @param h      its height
 * @param planes its planes
 * @param bpp    its bits per pixel and plane
 * @param bits   its first contents (as SetBitmapBits), or NULL
 * @param flags  BMF_*
 * @return the bitmap, or 0
 */
HBITMAP bm_create(int w, int h, int planes, int bpp, const void __far *bits, WORD flags)
{
    return bm_make(w, h, planes, bpp, 0, bits, flags);
}

/**
 * @brief A pattern brush's own copy of a bitmap's top left 8 x 8 pixels.
 * @param h the bitmap
 * @return a locked global block with a PBITMAP and the bits, as a bitmap's
 *         own; 0 for no bitmap or no memory
 */
HGLOBAL bm_pattern_copy(HBITMAP h)
{
    LPPBITMAP src = bm_pbitmap(h), d;
    HGLOBAL g;
    WORD wb, w;
    int y, p, lines;
    if (!src)
        return 0;
    wb = (WORD)scan_bytes(8, src->bmBitsPixel);
    g = GlobalAlloc(GMEM_BITS, PBM_HDR + wb * src->bmPlanes * 8);
    if (!g)
        return 0;
    d = GlobalLock(g);
    if (!d) {
        GlobalFree(g);
        return 0;
    }
    pbm_fill(d, 8, 8, src->bmPlanes, src->bmBitsPixel, wb, src->bmlpPDevice);
    d->bmBits = (BYTE __far *)d + PBM_HDR;
    w = min(src->bmWidthBytes, wb);
    lines = min(src->bmHeight, 8);
    for (y = 0; y < lines; y++)
        for (p = 0; p < src->bmPlanes; p++)
            mem_copy(bm_scan(d, y) + p * wb, bm_scan(src, y) + p * src->bmWidthBytes, w);
    return g;
}

/** @brief Frees a bitmap and its bits. @param h the bitmap */
void bm_free(HBITMAP h)
{
    LPBITMAPOBJ b = obj_get(h, BITMAP_MAGIC);
    if (!b)
        return;
    if (b->hHuge) {
        GlobalUnlock(b->hHuge);
        GlobalFree(b->hHuge);
    }
    if (b->hBits) {
        GlobalUnlock(b->hBits);
        GlobalFree(b->hBits);
    }
    obj_free(h);
}

/* ---- API ---- */

/**
 * @brief CreateBitmap.
 * @return the bitmap; the 1 x 1 monochrome one every memory DC starts
 *         with when there is no width or no height (GD18, "bmp": a new
 *         DC's own SelectObject returns the same handle, and DeleteObject
 *         leaves it)
 */
HBITMAP GDIAPI CreateBitmap(int w, int h, BYTE planes, BYTE bpp, const void __far *bits) /* GDI.48 */
{
    if (!w || !h)
        return stock_bitmap;
    return bm_create(w, h, planes, bpp, bits, 0);
}

/**
 * @brief CreateBitmapIndirect: bmWidthBytes is taken as it is (GD18,
 *        "bmp": 4 and 10 for 9 pixels stay, and the bits are read so); an
 *        odd one is refused. (3.1 ends with one of 0; here, and when it
 *        is too short, the width's own is used.) bmType counts for nothing.
 * @param bm the BITMAP
 * @return the bitmap, or 0
 */
HBITMAP GDIAPI CreateBitmapIndirect(const BITMAP __far *bm)        /* GDI.49 */
{
    if (!bm || (bm->bmWidthBytes & 1))
        return 0;
    if (!bm->bmWidth || !bm->bmHeight)
        return stock_bitmap;
    return bm_make(bm->bmWidth, bm->bmHeight, bm->bmPlanes, bm->bmBitsPixel, bm->bmWidthBytes,
                   bm->bmBits, 0);
}

/** @brief CreateUserBitmap: CreateBitmap for USER (Schulman: owned by USER). */
HBITMAP GDIAPI CreateUserBitmap(int w, int h, BYTE planes, BYTE bpp, const void __far *bits) /* GDI.407 */
{
    return CreateBitmap(w, h, planes, bpp, bits);
}

/**
 * @brief A bitmap for a device.
 * @param w      its width
 * @param h      its height
 * @param planes its planes
 * @param bpp    its bits per pixel and plane
 * @param d      the device, whose PDEVICE it gets (GD8), never a PBITMAP
 * @return the bitmap, or 0
 */
static HBITMAP bm_for(int w, int h, int planes, int bpp, NPDEVICE d)
{
    HBITMAP hb = bm_create(w, h, planes, bpp, 0, 0);
    LPPBITMAP pb = bm_pbitmap(hb);
    if (pb)
        pb->bmlpPDevice = d->lpPDevice;
    return hb;
}

/**
 * @brief CreateCompatibleBitmap: a bitmap in the DC's format, for a memory
 *        DC in its selected bitmap's.
 * @return the bitmap (for no width or height as CreateBitmap: GD18), or 0
 */
HBITMAP GDIAPI CreateCompatibleBitmap(HDC hdc, int w, int h)       /* GDI.51 */
{
    LPDC dc = dc_get(hdc);
    if (!dc)
        return 0;
    if (!w || !h)
        return stock_bitmap;
    if (dc->flags & DCF_MEMORY) {
        LPPBITMAP cur = dc->lpPDevice;
        return bm_for(w, h, cur->bmPlanes, cur->bmBitsPixel, dc->dev);
    }
    return bm_for(w, h, dc->dev->info.dpPlanes, dc->dev->info.dpBitsPixel, dc->dev);
}

/**
 * @brief A bitmap in the display's format (as CreateCompatibleBitmap makes
 *        one for a display DC).
 * @param w its width
 * @param h its height
 * @return the bitmap, or 0
 */
HBITMAP bm_screen(int w, int h)
{
    return bm_for(w, h, display->info.dpPlanes, display->info.dpBitsPixel, display);
}

/** @brief CreateDiscardableBitmap: CreateCompatibleBitmap, marked discardable. */
HBITMAP GDIAPI CreateDiscardableBitmap(HDC hdc, int w, int h)      /* GDI.156 */
{
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h);
    LPBITMAPOBJ b = obj_get(hb, BITMAP_MAGIC);
    if (b)
        b->flags |= BMF_DISCARDABLE;
    return hb;
}

/** @brief CreateUserDiscardableBitmap: the same for USER. */
HBITMAP GDIAPI CreateUserDiscardableBitmap(HDC hdc, int w, int h)  /* GDI.409 */
{
    return CreateDiscardableBitmap(hdc, w, h);
}

/** @brief GetBitmapBits. @return the bytes copied */
LONG GDIAPI GetBitmapBits(HBITMAP h, LONG n, void __far *buf)      /* GDI.74 */
{
    return n > 0 && buf ? bits_copy(h, n, buf, 1) : 0;
}

/** @brief SetBitmapBits. @return the bytes copied */
LONG GDIAPI SetBitmapBits(HBITMAP h, DWORD n, const void __far *buf) /* GDI.106 */
{
    return buf ? bits_copy(h, n, (void __far *)buf, 0) : 0;
}

/**
 * @brief SetBitmapDimension: notes a bitmap's size in tenths of a
 *        millimetre, for programs.
 * @return the old one (width low), 0 for no bitmap
 */
DWORD GDIAPI SetBitmapDimension(HBITMAP h, int x, int y)           /* GDI.163 */
{
    LPBITMAPOBJ b = obj_get(h, BITMAP_MAGIC);
    DWORD old;
    if (!b)
        return 0;
    old = MAKELONG(b->sizeX, b->sizeY);
    b->sizeX = x;
    b->sizeY = y;
    return old;
}

/** @brief GetBitmapDimension. @return what SetBitmapDimension noted, 0 for no bitmap */
DWORD GDIAPI GetBitmapDimension(HBITMAP h)                         /* GDI.162 */
{
    LPBITMAPOBJ b = obj_get(h, BITMAP_MAGIC);
    return b ? MAKELONG(b->sizeX, b->sizeY) : 0;
}

/**
 * @brief SetBitmapDimensionEx (SDK 3.1; the "Ex" forms: dc.c).
 * @param h  the bitmap
 * @param x  its new dimensions
 * @param y  ...
 * @param sz receives the old ones (a SIZE), or NULL
 * @return FALSE for a handle that is not a bitmap
 */
BOOL GDIAPI SetBitmapDimensionEx(HBITMAP h, int x, int y, POINT __far *sz) /* GDI.478 */
{
    DWORD old;
    if (!obj_get(h, BITMAP_MAGIC))
        return FALSE;
    old = SetBitmapDimension(h, x, y);
    if (sz)
        *(DWORD __far *)sz = old;
    return TRUE;
}

/**
 * @brief GetBitmapDimensionEx.
 * @param h  the bitmap
 * @param sz receives its dimensions (a SIZE), or NULL
 * @return FALSE for a handle that is not a bitmap
 */
BOOL GDIAPI GetBitmapDimensionEx(HBITMAP h, POINT __far *sz)         /* GDI.468 */
{
    if (!obj_get(h, BITMAP_MAGIC))
        return FALSE;
    if (sz)
        *(DWORD __far *)sz = GetBitmapDimension(h);
    return TRUE;
}

/* ---- a DIB's header ---- */

/**
 * @brief Reads a DIB's header, a BITMAPCOREHEADER by its size, else a
 *        BITMAPINFOHEADER.
 * @param bmi the header
 * @param f   receives what it says
 */
void dib_format(const void __far *bmi, DIBFORMAT *f)
{
    const BITMAPCOREHEADER __far *bc = bmi;
    const BITMAPINFOHEADER __far *bi = bmi;
    f->core = bc->bcSize == sizeof(BITMAPCOREHEADER);
    if (f->core) {
        f->width = bc->bcWidth;
        f->height = bc->bcHeight;
        f->planes = bc->bcPlanes;
        f->bpp = bc->bcBitCount;
    } else {
        f->width = bi->biWidth;
        f->height = bi->biHeight;
        f->planes = bi->biPlanes;
        f->bpp = bi->biBitCount;
    }
}

/** @brief A whole colour table's entries. @param bpp the DIB's bits a pixel @return 0 for 24 */
int dib_ncolors(WORD bpp)
{
    return bpp <= 8 ? 1 << bpp : 0;
}

/** @brief The bytes of a DIB's scan line. @param w its pixels @param bpp their bits */
DWORD dib_line(long w, WORD bpp)
{
    return (((DWORD)w * bpp + 31) >> 5) << 2;
}

/**
 * @brief [w16] gdilog: a DIB call's format (a debugging aid).
 * @param call  the function's name
 * @param bmi   the DIB's header
 * @param usage DIB_*
 * @param r     what the call answered
 */
static void dib_log(const char __far *call, const void __far *bmi, WORD usage, WORD r)
{
    const BITMAPINFOHEADER __far *bi = bmi;
    DIBFORMAT f;
    dib_format(bmi, &f);
    gdi_log(call);
    gdi_loghex(f.core ? " core width" : " width", (WORD)f.width);
    gdi_loghex(" height", (WORD)f.height);
    gdi_loghex(" bits", f.bpp);
    if (!f.core) {
        gdi_loghex(" compression", (WORD)bi->biCompression);
        gdi_loghex(" colours used", (WORD)bi->biClrUsed);
        gdi_loghex(" image size", (WORD)bi->biSizeImage);
    }
    gdi_loghex(" usage", usage);
    gdi_loghex(" returned", r);
}

/**
 * @brief Is a DIB's header one 3.1 takes? One field wrong at a time (GD18,
 *        "dib"), every DIB call refuses biSize other than 40 and 12, planes
 *        other than 1, bit counts other than 1, 4, 8 and 24, and negative
 *        or over-long sides; no width or height is let through.
 * @param bmi   the header
 * @param usage DIB_RGB_COLORS or DIB_PAL_COLORS
 * @param any   nonzero: any bit count (CreateDIBitmap without CBM_INIT)
 * @param w     receives the width, or NULL
 * @param h     receives the height, or NULL
 * @return FALSE to refuse the call
 */
static BOOL dib_ok(const void __far *bmi, WORD usage, int any, int *w, int *h)
{
    DWORD size = *(const DWORD __far *)bmi;
    DIBFORMAT f;
    if (size != sizeof(BITMAPINFOHEADER) && size != sizeof(BITMAPCOREHEADER))
        return FALSE;
    dib_format(bmi, &f);
    if (usage > DIB_PAL_COLORS || f.planes != 1 || f.width < 0 || f.height < 0 ||
        f.width > 0x7FFF || f.height > 0x7FFF)
        return FALSE;
    if (!any && f.bpp != 1 && f.bpp != 4 && f.bpp != 8 && f.bpp != 24)
        return FALSE;
    if (w)
        *w = (int)f.width;
    if (h)
        *h = (int)f.height;
    return TRUE;
}

/* ---- the BITMAPINFO a driver gets ---- */

/**
 * @brief A colour table as the colours' system palette indexes, 16 bits
 *        each, as the DDK has a palette device's driver take them.
 * @param d     receives them
 * @param src   the DIB's table
 * @param n     its entries
 * @param usage DIB_PAL_COLORS: the DC palette's mapping; DIB_RGB_COLORS: the
 *              nearest colour there (pal.c)
 * @param size  the bytes of an entry of src
 * @param dc    the DC
 */
static void table_to_system(WORD __far *d, const BYTE __far *src, int n, WORD usage, int size,
                            LPDC dc)
{
    for (; n > 0; n--, src += size)
        *d++ = usage == DIB_PAL_COLORS ? pal_index(dc, *(const WORD __far *)src)
                                       : pal_match(src[2], src[1], src[0]);
}

/**
 * @brief A colour table as RGBQUADs.
 * @param d     receives them
 * @param src   the DIB's table
 * @param n     its entries
 * @param usage DIB_PAL_COLORS: indices of hpal (one it has not: black)
 * @param size  the bytes of an entry of src
 * @param hpal  the DC's palette
 */
static void table_to_rgb(BYTE __far *d, const BYTE __far *src, int n, WORD usage, int size,
                         HPALETTE hpal)
{
    for (; n > 0; n--, src += size, d += 4) {
        if (usage == DIB_PAL_COLORS) {
            PALETTEENTRY pe;
            pe.peRed = pe.peGreen = pe.peBlue = 0;
            GetPaletteEntries(hpal, *(const WORD __far *)src, 1, &pe);
            d[0] = pe.peBlue;
            d[1] = pe.peGreen;
            d[2] = pe.peRed;
        } else {
            d[0] = src[0];
            d[1] = src[1];
            d[2] = src[2];
        }
        d[3] = 0;
    }
}

/**
 * @brief Converts a DIB's header and colour table for the driver.
 * @param buf   receives them: a BITMAPINFOHEADER and up to 256 RGBQUADs
 * @param bmi   the caller's
 * @param usage DIB_*
 * @param dc    the DC
 * @param sys   the table is to be system palette indexes (table_to_system)
 */
static void dib_convert(BYTE __far *buf, const void __far *bmi, WORD usage, LPDC dc, BOOL sys)
{
    LPBMIH bi = (LPBMIH)buf;
    const BYTE __far *src = bmi;
    BYTE __far *dst = buf + sizeof(BITMAPINFOHEADER);
    DIBFORMAT f;
    int n, size;
    dib_format(bmi, &f);
    if (f.core) {
        mem_set(buf, 0, sizeof(BITMAPINFOHEADER));
        bi->biSize = sizeof(BITMAPINFOHEADER);
        bi->biWidth = f.width;
        bi->biHeight = f.height;
        bi->biPlanes = 1;
        bi->biBitCount = f.bpp;
        src += sizeof(BITMAPCOREHEADER);
    } else {
        mem_copy(buf, bmi, sizeof(BITMAPINFOHEADER));
        src += sizeof(BITMAPINFOHEADER);
    }
    n = dib_ncolors(f.bpp);
    /* only the entries the caller's table has (biClrUsed); the rest 0
       (the driver reads biClrUsed entries too) */
    if (bi->biClrUsed && bi->biClrUsed < (DWORD)n) {
        int used = (int)bi->biClrUsed;
        mem_set(dst + used * 4, 0, (n - used) * 4);
        n = used;
    }
    size = usage == DIB_PAL_COLORS ? 2 : f.core ? 3 : 4;
    if (sys)
        table_to_system((WORD __far *)dst, src, n, usage, size, dc);
    else
        table_to_rgb(dst, src, n, usage, size, dc->hPal);
}

/**
 * @brief The BITMAPINFO to give the driver: the caller's own, or a
 *        converted copy for a core header, for DIB_PAL_COLORS and for
 *        setting bits on a palette device.
 * @param hdc   the DC (a real one)
 * @param bmi   the caller's
 * @param usage DIB_*
 * @param set   the driver sets bits from it (not GetDIBits)
 * @param x     receives the copy's block, from GDI's heaps (not 1064 bytes
 *              of the caller's stack), 0 without one: the caller frees it
 * @return it, or NULL: no memory
 */
static void __far *dib_info(HDC hdc, void __far *bmi, WORD usage, BOOL set, XP *x)
{
    BOOL sys = set && pal_on(dc_get(hdc));
    BYTE __far *buf;
    *x = 0;
    if (((LPBMIH)bmi)->biSize != sizeof(BITMAPCOREHEADER) && usage != DIB_PAL_COLORS && !sys)
        return bmi;
    *x = xalloc(sizeof(BITMAPINFOHEADER) + 256 * 4);
    if (!*x)
        return 0;
    buf = xptr(*x);
    dib_convert(buf, bmi, usage, dc_get(hdc), sys);
    return buf;
}

/**
 * @brief GetDIBits: the colours the driver gave in a converted copy back
 *        into the caller's table, as RGBTRIPLEs for a core header, as the
 *        DC palette's nearest indices for DIB_PAL_COLORS (GD5 on 3.1).
 * @param bmi   the caller's BITMAPINFO
 * @param usage DIB_*
 * @param buf   the copy (dib_info)
 * @param hpal  the DC's palette
 */
static void dib_colors_back(void __far *bmi, WORD usage, const BYTE __far *buf, HPALETTE hpal)
{
    const BYTE __far *q = buf + sizeof(BITMAPINFOHEADER);
    BYTE __far *d = (BYTE __far *)bmi + (WORD)((LPBMIH)bmi)->biSize;
    int n = dib_ncolors(((const BITMAPINFOHEADER __far *)buf)->biBitCount);
    for (; n > 0; n--, q += 4)
        if (usage == DIB_PAL_COLORS) {
            *(WORD __far *)d = GetNearestPaletteIndex(hpal, RGB(q[2], q[1], q[0]));
            d += 2;
        } else {
            d[0] = q[0];
            d[1] = q[1];
            d[2] = q[2];
            d += 3;
        }
}

/* ---- SetDIBits, GetDIBits, CreateDIBitmap ---- */

/**
 * @brief SetDIBits and GetDIBits: the driver's DeviceBitmapBits.
 * @param hdc   the DC, for its colours and palette
 * @param hbm   the bitmap
 * @param start the first scan line, from the DIB's bottom
 * @param n     the lines
 * @param bits  the DIB's bits from that line on
 * @param bmi   its BITMAPINFO
 * @param usage DIB_*
 * @param get   nonzero to read the bitmap
 * @return the lines done
 */
static int dib_bits(HDC hdc, HBITMAP hbm, WORD start, WORD n, void __far *bits,
                    void __far *bmi, WORD usage, int get)
{
    LPDC dc = dc_get(hdc);
    void __far *bi;
    DRVDEVBMBITS fn;
    XP x;
    int r, h;
    if (!dc || !bm_pbitmap(hbm) || !bmi || !dib_ok(bmi, usage, 0, 0, &h) || (!get && !h))
        return 0;                       /* (no lines to set: 0 whatever the driver says) */
    fn = (DRVDEVBMBITS)dc->dev->fn[DRV_DEVICEBITMAPBITS];
    if (!fn && display)                 /* (a printer driver without it: the brute
                                           functions' way, brute.c) */
        fn = (DRVDEVBMBITS)display->fn[DRV_DEVICEBITMAPBITS];
    if (!fn || !(bi = dib_info(hdc, bmi, usage, !get, &x)))
        return 0;
    dc = dc_get(hdc);
    r = fn(bm_pbitmap(hbm), get, start, n, bits, bi, &dc->dm, 0);
    dib_log(get ? "GetDIBits" : "SetDIBits", bmi, usage, r);
    if (x) {
        if (get)
            dib_colors_back(bmi, usage, xptr(x), dc_get(hdc)->hPal);
        xfree(x);
    }
    return r;
}

/** @brief SetDIBits. @return the lines set */
int GDIAPI SetDIBits(HDC hdc, HBITMAP hbm, WORD start, WORD n, const void __far *bits,
                     void __far *bmi, WORD usage)                  /* GDI.440 */
{
    return dib_bits(hdc, hbm, start, n, (void __far *)bits, bmi, usage, 0);
}

/**
 * @brief GetDIBits without a buffer: the image's size, and the colour table
 *        filled in all the same (GD5 on 3.1; here by getting one scan line
 *        into a scratch block).
 * @param hdc   the DC
 * @param hbm   the bitmap
 * @param bmi   the BITMAPINFO
 * @param usage DIB_*
 * @return FALSE for a header 3.1 does not take, biSizeImage then 0 (GD18)
 */
static BOOL dib_table_only(HDC hdc, HBITMAP hbm, void __far *bmi, WORD usage)
{
    LPBMIH bi = ((LPBMIH)bmi)->biSize == sizeof(BITMAPINFOHEADER) ? (LPBMIH)bmi : 0;
    BOOL ok = dib_ok(bmi, usage, 0, 0, 0);
    DIBFORMAT f;
    DWORD line, size;
    XP x;
    dib_format(bmi, &f);
    line = dib_line(f.width, f.bpp);
    size = ok ? line * f.height : 0;
    if (bi)
        bi->biSizeImage = size;
    if (ok && dib_ncolors(f.bpp) && line && line <= 0xFF00L && (x = xalloc((WORD)line)) != 0) {
        dib_bits(hdc, hbm, 0, 1, xptr(x), bmi, usage, 1);
        xfree(x);
        if (bi)
            bi->biSizeImage = size;     /* (not the one line's) */
    }
    return ok;
}

/**
 * @brief GetDIBits.
 * @return the lines read; without a buffer the bitmap's height
 */
int GDIAPI GetDIBits(HDC hdc, HBITMAP hbm, WORD start, WORD n, void __far *bits,
                     void __far *bmi, WORD usage)                  /* GDI.441 */
{
    LPBMIH bi = bmi;
    LPPBITMAP pb = bm_pbitmap(hbm);
    int h;
    if (!pb || !bi)
        return 0;
    h = pb->bmHeight;
    if (bi->biSize == sizeof(BITMAPINFOHEADER) && !bi->biBitCount) {
        /* w16's own: a zero bit count asks for the bitmap's format, as
           Win32's GetDIBits has it. 3.1 answers 0 and leaves the header
           (GD18, "getdib") */
        bi->biWidth = pb->bmWidth;
        bi->biHeight = h;
        bi->biPlanes = 1;
        bi->biBitCount = pb->bmPlanes * pb->bmBitsPixel;
        return h;
    }
    if (bits)
        return dib_bits(hdc, hbm, start, n, bits, bmi, usage, 1);
    return dib_table_only(hdc, hbm, bmi, usage) ? h : 0;
}

/**
 * @brief CreateDIBitmap: a bitmap in the DC's format, set from a DIB with
 *        CBM_INIT.
 * @return the bitmap, the 1 x 1 one for no width or height (without
 *         CBM_INIT); 0 for a header 3.1 does not take, or, with CBM_INIT,
 *         when no line could be set (GD18, "dib")
 */
HBITMAP GDIAPI CreateDIBitmap(HDC hdc, const void __far *bmih, DWORD init,
                              const void __far *bits, void __far *bmi, WORD usage) /* GDI.442 */
{
    int w, h;
    HBITMAP hb;
    if (!bmih || !dib_ok(bmih, 0, 1, &w, &h))
        return 0;
    hb = CreateCompatibleBitmap(hdc, w, h);
    if (hb && (init & CBM_INIT) && bits && bmi &&
        !SetDIBits(hdc, hb, 0, h, bits, bmi, usage) && usage <= DIB_PAL_COLORS) {
        DeleteObject(hb);
        hb = 0;
    }
    return hb;
}

/* ---- SetDIBitsToDevice ---- */

/** @brief Cuts a rectangle to another. @param c it @param d the other @return FALSE: nothing left */
static BOOL rect_cut(RECT *c, const RECT *d)
{
    if (c->left < d->left)
        c->left = d->left;
    if (c->top < d->top)
        c->top = d->top;
    if (c->right > d->right)
        c->right = d->right;
    if (c->bottom > d->bottom)
        c->bottom = d->bottom;
    return c->left < c->right && c->top < c->bottom;
}

/**
 * @brief BitBlt to a DC's device coordinates, whatever its mapping.
 * @param hdc  the DC
 * @param x    the destination
 * @param y    ...
 * @param w    ...
 * @param h    ...
 * @param hsrc the source, in MM_TEXT
 * @param sx   its left
 * @param sy   its top
 */
static void copy_dots(HDC hdc, int x, int y, int w, int h, HDC hsrc, int sx, int sy)
{
    LPDC dc = dc_get(hdc);
    int mode = dc->mapMode;
    POINT wo = dc->wndOrg, vo = dc->vpOrg;
    dc->mapMode = MM_TEXT;
    dc->wndOrg.x = dc->wndOrg.y = dc->vpOrg.x = dc->vpOrg.y = 0;
    BitBlt(hdc, x, y, w, h, hsrc, sx, sy, SRCCOPY);
    dc = dc_get(hdc);
    dc->mapMode = mode;
    dc->wndOrg = wo;
    dc->vpOrg = vo;
}

/**
 * @brief SetDIBitsToDevice for a device whose driver does not do it
 *        (GDIINFO's dpRaster without RC_DIBTODEV: printers): the lines set
 *        into a bitmap in the DC's format, which is copied one dot to one
 *        whatever the mapping (GD20, "bits").
 * @param hdc   the DC
 * @param x     the destination's left in the DC's device coordinates
 * @param y     its top
 * @param cx    the source rectangle's width
 * @param cy    its height
 * @param xs    its left
 * @param ys    its bottom line, from the DIB's bottom
 * @param start the first scan line given
 * @param n     the lines given
 * @param bits  their bits
 * @param bmi   the BITMAPINFO
 * @param usage DIB_*
 * @param w     the DIB's width
 * @param h     its height
 * @return the lines set, or 0
 */
static int dib_by_bitmap(HDC hdc, int x, int y, int cx, int cy, int xs, int ys, WORD start, WORD n,
                         const void __far *bits, void __far *bmi, WORD usage, int w, int h)
{
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h), old;
    HDC mdc = hb ? CreateCompatibleDC(hdc) : 0;
    int r = 0, lo, hi;
    if (mdc) {
        r = SetDIBits(hdc, hb, start, n, bits, bmi, usage);
        old = SelectObject(mdc, hb);
        /* the lines wanted that are there: line s counts from the bottom,
           and is row h - 1 - s of the bitmap */
        lo = max(ys, (int)start);
        hi = min(ys + cy, (int)start + r);
        if (lo < hi)
            copy_dots(hdc, x, y + ys + cy - hi, cx, hi - lo, mdc, xs, h - hi);
        SelectObject(mdc, old);
        DeleteDC(mdc);
    }
    if (hb)
        DeleteObject(hb);
    return r;
}

/**
 * @brief SetDIBitsToDevice: the driver's DIBScreenBlt (ordinal 21) draws
 *        scan lines start .. start + n - 1 of the DIB placed with its top
 *        left at X, Y; the destination rectangle is the clip rectangle,
 *        cut by the composite region (as 3.1 passed them, GD1 with
 *        WinMine).
 * @return what the driver returned (the scan lines; 1 for an RLE DIB, GD7);
 *         -1 on a memory DC, where 3.1 draws nothing (GD5, GD7: monochrome
 *         and colour bitmaps, every DIB format)
 */
int GDIAPI SetDIBitsToDevice(HDC hdc, int x, int y, int cx, int cy, int xs, int ys,
                             WORD start, WORD n, void __far *bits, void __far *bmi,
                             WORD usage)                           /* GDI.443 */
{
    LPDC dc = dc_draw(hdc);
    void __far *bi;
    DRVSETDIBTODEV fn;
    LPRGN rao;
    POINT p;
    int X, Y, r = n, w, h;
    RECT d;
    WORD k;
    XP xi;
    MF_DRAW(mf_dibtodev(mf, x, y, cx, cy, xs, ys, start, n, bits, bmi, usage))
    if (!dc || !bmi || !bits)
        return 0;
    if (dc->flags & DCF_MEMORY)
        return -1;
    if (!dib_ok(bmi, usage, 0, &w, &h) || !w)
        return 0;
    p.x = x;
    p.y = y;
    if (!(dc->dev->info.dpRaster & RC_DIBTODEV)) {
        dc_lp_to_dp(dc, (int __far *)&p, 1);
        return dib_by_bitmap(hdc, p.x, p.y, cx, cy, xs, ys, start, n, bits, bmi, usage, w, h);
    }
    fn = (DRVSETDIBTODEV)dc->dev->fn[DRV_SETDIBITSTODEVICE];
    if (!fn || !(bi = dib_info(hdc, bmi, usage, TRUE, &xi)))
        return 0;
    dc = dc_get(hdc);
    dc_lp_to_sp(dc, (int __far *)&p, 1);
    d.left = p.x;
    d.top = p.y;
    d.right = d.left + cx;
    d.bottom = d.top + cy;
    /* GD1: 3.1 passed Y for the top of the whole DIB (biHeight lines; WinMine's
       digits: Y = -158 for a 23-line band of a 276-line DIB at y 95) */
    X = d.left - xs;
    Y = d.top + ys + cy - h;
    rao = dc_rao(dc);
    if (xi)                             /* (the heap may have moved) */
        bi = xptr(xi);
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (!rect_cut(&c, &d))
            continue;
        r = fn(dc->lpPDevice, X, Y, start, n, &c, &dc->dm, bits, bi, 0);
        rao = rgn_ptr(dc->hRao);
    }
    dc_update_bounds(dc, d.left, d.top, d.right, d.bottom);
    dib_log("SetDIBitsToDevice", bmi, usage, r);
    xfree(xi);
    return r;
}

/* ---- StretchDIBits ---- */

/**
 * @brief StretchDIBits by the device's driver, for a driver that does it
 *        (GDIINFO's dpRaster RC_STRETCHDIB: a printer's), each rectangle
 *        of the composite region in turn.
 * @param hdc   the DC
 * @param xd    the destination, logical
 * @param yd    ...
 * @param wd    ...
 * @param hd    ...
 * @param xs    the source
 * @param ys    ...
 * @param ws    ...
 * @param hs    ...
 * @param bits  the DIB's bits
 * @param bmi   its BITMAPINFO
 * @param usage DIB_*
 * @param rop   the raster operation
 * @return TRUE when the driver drew it; FALSE to do it here
 */
static BOOL dib_to_driver(HDC hdc, int xd, int yd, int wd, int hd, int xs, int ys, int ws, int hs,
                          const void __far *bits, void __far *bmi, WORD usage, DWORD rop)
{
    LPDC dc = dc_get(hdc);
    DRVSTRETCHDIB fn;
    void __far *bi;
    LPRGN rao;
    int p[4];
    WORD k;
    XP xi;
    BOOL drawn = FALSE;
    if (!dc || (dc->flags & DCF_MEMORY) || !(dc->dev->info.dpRaster & RC_STRETCHDIB))
        return FALSE;
    fn = (DRVSTRETCHDIB)dc->dev->fn[DRV_STRETCHDIBITS];
    if (!fn || !(bi = dib_info(hdc, bmi, usage, TRUE, &xi)))
        return FALSE;
    dc = dc_get(hdc);
    p[0] = xd;
    p[1] = yd;
    p[2] = xd + wd;
    p[3] = yd + hd;
    dc_lp_to_sp(dc, p, 2);
    rao = dc_rao(dc);
    if (xi)                             /* (the heap may have moved) */
        bi = xptr(xi);
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (fn(dc->lpPDevice, 0, p[0], p[1], p[2] - p[0], p[3] - p[1], xs, ys, ws, hs, bits, bi, 0,
               rop, dc_pbrush(dc), &dc->dm, &c))
            drawn = TRUE;
        dc = dc_get(hdc);
        rao = rgn_ptr(dc->hRao);
    }
    xfree(xi);
    if (drawn)
        dc_update_bounds(dc, min(p[0], p[2]), min(p[1], p[3]), max(p[0], p[2]), max(p[1], p[3]));
    return drawn || !rao->n;
}

/**
 * @brief StretchDIBits. VGA.DRV has none (GDIINFO's dpRaster lacks
 *        RC_STRETCHDIB), so GDI makes the DIB a bitmap in the DC's format
 *        (SetDIBits) and StretchBlts the source rectangle from it. As on
 *        3.1 (GD7): ys counts from the DIB's bottom line; an RLE DIB's
 *        skipped pixels are what the new bitmap held (3.1: whatever was in
 *        its memory; w16: black).
 * @return the source height, or 0
 */
int GDIAPI StretchDIBits(HDC hdc, int xd, int yd, int wd, int hd, int xs, int ys, int ws, int hs,
                         const void __far *bits, void __far *bmi, WORD usage,
                         DWORD rop)                                /* GDI.439 */
{
    int w, h, r = 0;
    HBITMAP hb, old;
    HDC mdc;
    LPDC dc = dc_draw(hdc);
    MF_DRAW(mf_stretchdib(mf, xd, yd, wd, hd, xs, ys, ws, hs, bits, bmi, usage, rop))
    if (!dc || !bmi || !bits || !dib_ok(bmi, usage, 0, &w, &h) || !h)
        return 0;
    if (dib_to_driver(hdc, xd, yd, wd, hd, xs, ys, ws, hs, bits, bmi, usage, rop))
        return hs;
    dc = dc_get(hdc);                   /* (as StretchBlt: refused by a device without RC_BITBLT) */
    if (!(dc->flags & DCF_MEMORY) && !(dc->dev->info.dpRaster & RC_BITBLT))
        return 0;
    hb = CreateCompatibleBitmap(hdc, w, h);
    if (!hb)
        return 0;
    SetDIBits(hdc, hb, 0, h, bits, bmi, usage);
    mdc = CreateCompatibleDC(hdc);
    if (mdc) {
        old = SelectObject(mdc, hb);
        StretchBlt(hdc, xd, yd, wd, hd, mdc, xs, h - ys - hs, ws, hs, rop);
        SelectObject(mdc, old);
        DeleteDC(mdc);
        dib_log("StretchDIBits", bmi, usage, hs);
        r = hs;
    }
    DeleteObject(hb);
    return r;
}
