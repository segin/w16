/*
 * bitmap.c - memory bitmaps and DIBs.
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
 * BITMAPINFOHEADER on the stack (GD1: 3.1 passed such a copy, size 28h,
 * width, height, planes 1, the bit count, the rest zero).
 */
#include "gdi.h"

extern WORD __cdecl gdi_ahincr;         /* entry.asm: KERNEL's __AHINCR */

#define PBM_HDR 0x20

LPPBITMAP bm_pbitmap(HBITMAP h)
{
    LPBITMAPOBJ b = obj_get(h, BITMAP_MAGIC);
    if (!b || !b->hBits)
        return 0;
    return (LPPBITMAP)MAKELP(b->sel, 0);
}

/* the address of scan line y, plane 0 */
BYTE __far *bm_scan(LPPBITMAP pb, int y)
{
    WORD seg = 0, line = y;
    DWORD scan = (DWORD)pb->bmWidthBytes * pb->bmPlanes;
    if (pb->bmSegmentIndex) {
        seg = y / pb->bmScanSegment;
        line = y % pb->bmScanSegment;
    }
    return (BYTE __far *)MAKELP(SELECTOROF(pb->bmBits) + seg * pb->bmSegmentIndex,
                                OFFSETOF(pb->bmBits) + (WORD)(line * scan));
}

static DWORD bits_copy(HBITMAP h, DWORD n, void __far *buf, int get);
static HBITMAP bm_make(int w, int h, int planes, int bpp, WORD line, const void __far *bits,
                       WORD flags);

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
 * @brief bm_create with the length of a scan line given
 *        (CreateBitmapIndirect's bmWidthBytes).
 * @param line the bytes of a plane's scan line, even; one the width does
 *             not fit in is not taken
 */
static HBITMAP bm_make(int w, int h, int planes, int bpp, WORD line, const void __far *bits,
                       WORD flags)
{
    HANDLE hb;
    LPBITMAPOBJ b;
    LPPBITMAP pb;
    WORD wb, scan;
    DWORD total, wbl;
    if (w <= 0 || h <= 0 || planes <= 0 || bpp <= 0)
        return 0;
    /* one scan line of all planes must fit a segment (PBITMAP's layout:
       bmScanSegment lines a segment) */
    wbl = (((DWORD)w * bpp + 15) >> 4) << 1;
    if (line > wbl)
        wbl = line;
    if (wbl * planes > 0xFFFFL)
        return 0;
    wb = (WORD)wbl;
    scan = wb * planes;
    total = (DWORD)scan * h;
    hb = obj_alloc(BITMAP_MAGIC, sizeof(BITMAPOBJ));
    if (!hb)
        return 0;
    b = obj_get(hb, BITMAP_MAGIC);
    b->flags = flags;
    if (total + PBM_HDR <= 0xFFF0L) {
        b->hBits = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, PBM_HDR + total);
        if (!b->hBits)
            goto fail;
        pb = GlobalLock(b->hBits);
        pb->bmBits = (BYTE __far *)pb + PBM_HDR;
    } else {
        WORD perseg = (WORD)(65536L / scan), nseg = (h + perseg - 1) / perseg;
        DWORD size = (DWORD)(nseg - 1) * 65536L + (DWORD)(h - (nseg - 1) * perseg) * scan;
        b->hBits = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, PBM_HDR);
        b->hHuge = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, size);
        if (!b->hBits || !b->hHuge)
            goto fail;
        pb = GlobalLock(b->hBits);
        pb->bmBits = GlobalLock(b->hHuge);
        pb->bmSegmentIndex = gdi_ahincr;
    }
    b = obj_get(hb, BITMAP_MAGIC);
    b->sel = SELECTOROF(pb);
    pb->bmType = 0;
    pb->bmWidth = w;
    pb->bmHeight = h;
    pb->bmWidthBytes = wb;
    pb->bmPlanes = planes;
    pb->bmBitsPixel = bpp;
    pb->bmWidthPlanes = (DWORD)wb * h;
    pb->bmScanSegment = (short)(65536L / scan);
    pb->bmFillBytes = (short)(65536L % scan);
    /* GD8 (GD1's log) on 3.1: the display's PDEVICE, for CreateBitmap's
       bitmaps as for CreateCompatibleBitmap's (on a memory DC too) */
    pb->bmlpPDevice = display ? display->lpPDevice : 0;
    if (bits)                           /* as SetBitmapBits: across segments */
        bits_copy(hb, total, (void __far *)bits, 0);
    return hb;
fail:
    b = obj_get(hb, BITMAP_MAGIC);
    if (b->hBits)
        GlobalFree(b->hBits);
    if (b->hHuge)
        GlobalFree(b->hHuge);
    obj_free(hb);
    return 0;
}

/* a pattern brush's own copy of the bitmap's top-left 8 x 8 pixels: a
   global block (locked) with a PBITMAP and the bits, as a bitmap's own */
HGLOBAL bm_pattern_copy(HBITMAP h)
{
    LPPBITMAP src = bm_pbitmap(h), d;
    HGLOBAL g;
    WORD wb, y, p, w;
    if (!src)
        return 0;
    wb = (WORD)(((8 * (WORD)src->bmBitsPixel + 15) >> 4) << 1);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, PBM_HDR + wb * src->bmPlanes * 8);
    d = g ? GlobalLock(g) : 0;
    if (!d) {
        if (g)
            GlobalFree(g);
        return 0;
    }
    src = bm_pbitmap(h);
    d->bmType = 0;
    d->bmWidth = 8;
    d->bmHeight = 8;
    d->bmWidthBytes = wb;
    d->bmPlanes = src->bmPlanes;
    d->bmBitsPixel = src->bmBitsPixel;
    d->bmBits = (BYTE __far *)d + PBM_HDR;
    d->bmWidthPlanes = (DWORD)wb * 8;
    d->bmScanSegment = (short)(65536L / (wb * d->bmPlanes));
    d->bmFillBytes = (short)(65536L % (wb * d->bmPlanes));
    d->bmlpPDevice = src->bmlpPDevice;
    w = min(src->bmWidthBytes, wb);
    for (y = 0; y < 8 && (int)y < src->bmHeight; y++)
        for (p = 0; p < src->bmPlanes; p++)
            mem_copy(bm_scan(d, y) + p * wb, bm_scan(src, y) + p * src->bmWidthBytes, w);
    return g;
}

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

/* USER's: the same as CreateBitmap (Schulman: owned by USER) */
HBITMAP GDIAPI CreateUserBitmap(int w, int h, BYTE planes, BYTE bpp, const void __far *bits) /* GDI.407 */
{
    return CreateBitmap(w, h, planes, bpp, bits);
}

HBITMAP GDIAPI CreateCompatibleBitmap(HDC hdc, int w, int h)       /* GDI.51 */
{
    LPDC dc = dc_get(hdc);
    LPPBITMAP pb;
    HBITMAP hb;
    if (!dc)
        return 0;
    if (!w || !h)
        return stock_bitmap;            /* (as CreateBitmap: GD18) */
    if (dc->flags & DCF_MEMORY) {
        LPPBITMAP cur = dc->lpPDevice;
        hb = bm_create(w, h, cur->bmPlanes, cur->bmBitsPixel, 0, 0);
    } else
        hb = bm_create(w, h, dc->dev->info.dpPlanes, dc->dev->info.dpBitsPixel, 0, 0);
    pb = bm_pbitmap(hb);
    if (pb)                             /* the device's PDEVICE (GD8), never a PBITMAP */
        pb->bmlpPDevice = dc_get(hdc)->dev->lpPDevice;
    return hb;
}

/* a bitmap in the display's format (as CreateCompatibleBitmap makes one
   for a display DC) */
HBITMAP bm_screen(int w, int h)
{
    HBITMAP hb = bm_create(w, h, display->info.dpPlanes, display->info.dpBitsPixel, 0, 0);
    LPPBITMAP pb = bm_pbitmap(hb);
    if (pb)
        pb->bmlpPDevice = display->lpPDevice;
    return hb;
}

HBITMAP GDIAPI CreateDiscardableBitmap(HDC hdc, int w, int h)      /* GDI.156 */
{
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h);
    LPBITMAPOBJ b = obj_get(hb, BITMAP_MAGIC);
    if (b)
        b->flags |= BMF_DISCARDABLE;
    return hb;
}

HBITMAP GDIAPI CreateUserDiscardableBitmap(HDC hdc, int w, int h)  /* GDI.409 */
{
    return CreateDiscardableBitmap(hdc, w, h);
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
    WORD piece, sel, off;
    DWORD done = 0;
    int y, p, passes;
    if (!pb)
        return 0;
    passes = pb->bmSegmentIndex ? pb->bmPlanes : 1;
    piece = pb->bmWidthBytes * (pb->bmPlanes / passes);
    sel = SELECTOROF(buf);
    off = OFFSETOF(buf);
    for (p = 0; p < passes; p++)
        for (y = 0; y < pb->bmHeight && done < n; y++) {
            WORD k = n - done < piece ? (WORD)(n - done) : piece, part;
            BYTE __far *bm = bm_scan(pb, y) + p * piece;
            part = off && (WORD)(0x10000L - off) < k ? (WORD)(0x10000L - off) : k;
            if (get)
                mem_copy(MAKELP(sel, off), bm, part);
            else
                mem_copy(bm, MAKELP(sel, off), part);
            if (part < k) {
                sel += gdi_ahincr;
                if (get)
                    mem_copy(MAKELP(sel, 0), bm + part, k - part);
                else
                    mem_copy(bm + part, MAKELP(sel, 0), k - part);
                off = k - part;
            } else {
                off += k;
                if (!off && k)
                    sel += gdi_ahincr;
            }
            done += k;
        }
    return done;
}

LONG GDIAPI GetBitmapBits(HBITMAP h, LONG n, void __far *buf)      /* GDI.74 */
{
    return n > 0 && buf ? bits_copy(h, n, buf, 1) : 0;
}

LONG GDIAPI SetBitmapBits(HBITMAP h, DWORD n, const void __far *buf) /* GDI.106 */
{
    return buf ? bits_copy(h, n, (void __far *)buf, 0) : 0;
}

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

DWORD GDIAPI GetBitmapDimension(HBITMAP h)                         /* GDI.162 */
{
    LPBITMAPOBJ b = obj_get(h, BITMAP_MAGIC);
    return b ? MAKELONG(b->sizeX, b->sizeY) : 0;
}

/* the "Ex" forms (SDK 3.1; dc.c): the old or current dimensions
   through a SIZE (as a POINT), TRUE; FALSE for a handle that is not a bitmap */
BOOL GDIAPI SetBitmapDimensionEx(HBITMAP h, int x, int y, POINT __far *sz) /* GDI.478 */
{
    DWORD v;
    if (!obj_get(h, BITMAP_MAGIC))
        return FALSE;
    v = SetBitmapDimension(h, x, y);
    if (sz) {
        sz->x = (int)LOWORD(v);
        sz->y = (int)HIWORD(v);
    }
    return TRUE;
}

BOOL GDIAPI GetBitmapDimensionEx(HBITMAP h, POINT __far *sz)         /* GDI.468 */
{
    DWORD v;
    if (!obj_get(h, BITMAP_MAGIC))
        return FALSE;
    v = GetBitmapDimension(h);
    if (sz) {
        sz->x = (int)LOWORD(v);
        sz->y = (int)HIWORD(v);
    }
    return TRUE;
}

/* ---- DIBs ---- */

typedef struct {
    DWORD biSize;
    long biWidth, biHeight;
    WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    long biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
typedef struct { DWORD bcSize; short bcWidth, bcHeight; WORD bcPlanes, bcBitCount; } BITMAPCOREHEADER;

typedef struct { BYTE peRed, peGreen, peBlue, peFlags; } PALENT;
WORD GDIAPI GetPaletteEntries(HPALETTE, WORD, WORD, PALENT __far *);
WORD GDIAPI GetNearestPaletteIndex(HPALETTE, COLORREF);

/* [w16] gdilog: a DIB call's format (a debugging aid) */
static void dib_log(const char __far *call, const void __far *bmi, WORD usage, WORD r)
{
    const BITMAPINFOHEADER __far *bi = bmi;
    gdi_log(call);
    if (((const BITMAPCOREHEADER __far *)bmi)->bcSize == sizeof(BITMAPCOREHEADER)) {
        const BITMAPCOREHEADER __far *bc = bmi;
        gdi_loghex(" core width", bc->bcWidth);
        gdi_loghex(" height", bc->bcHeight);
        gdi_loghex(" bits", bc->bcBitCount);
    } else {
        gdi_loghex(" width", (WORD)bi->biWidth);
        gdi_loghex(" height", (WORD)bi->biHeight);
        gdi_loghex(" bits", bi->biBitCount);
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
    const BITMAPCOREHEADER __far *bc = bmi;
    const BITMAPINFOHEADER __far *bi = bmi;
    long wd, ht;
    WORD planes, bpp;
    if (bc->bcSize == sizeof(BITMAPCOREHEADER)) {
        wd = bc->bcWidth;
        ht = bc->bcHeight;
        planes = bc->bcPlanes;
        bpp = bc->bcBitCount;
    } else if (bi->biSize == sizeof(BITMAPINFOHEADER)) {
        wd = bi->biWidth;
        ht = bi->biHeight;
        planes = bi->biPlanes;
        bpp = bi->biBitCount;
    } else
        return FALSE;
    if (usage > 1 || planes != 1 || wd < 0 || ht < 0 || wd > 0x7FFF || ht > 0x7FFF)
        return FALSE;
    if (!any && bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24)
        return FALSE;
    if (w)
        *w = (int)wd;
    if (h)
        *h = (int)ht;
    return TRUE;
}

/* the colour table's entries (1, 4 and 8 bits a pixel) */
static int dib_ncolors(WORD bpp)
{
    return bpp <= 8 ? 1 << bpp : 0;
}

/* a BITMAPINFO the driver can take: the caller's, or a converted copy in
   buf (header and up to 256 RGBQUADs) for a core header or DIB_PAL_COLORS
   (the indices made the DC's palette's colours). Setting bits on a
   palette device (pdc not 0), the copy's table is the colours' system
   palette indexes, 16 bits each, as the DDK has the driver take them
   (DIB_PAL_COLORS: the DC palette's mapping; RGB: the nearest colour
   there; pal.c) */
static void __far *dib_info(const void __far *bmi, WORD usage, BYTE __far *buf, HPALETTE hpal,
                            LPDC pdc)
{
    const BITMAPCOREHEADER __far *bc = bmi;
    BITMAPINFOHEADER __far *bi = (BITMAPINFOHEADER __far *)buf;
    const BYTE __far *src;
    BYTE __far *dst;
    int n, i, core = bc->bcSize == sizeof(BITMAPCOREHEADER);
    if (!core && usage != 1 && !pdc)
        return (void __far *)bmi;
    if (core) {
        mem_set(buf, 0, sizeof(BITMAPINFOHEADER));
        bi->biSize = sizeof(BITMAPINFOHEADER);
        bi->biWidth = bc->bcWidth;
        bi->biHeight = bc->bcHeight;
        bi->biPlanes = 1;
        bi->biBitCount = bc->bcBitCount;
        src = (const BYTE __far *)bmi + sizeof(BITMAPCOREHEADER);
    } else {
        mem_copy(buf, bmi, sizeof(BITMAPINFOHEADER));
        src = (const BYTE __far *)bmi + sizeof(BITMAPINFOHEADER);
    }
    n = dib_ncolors(bi->biBitCount);
    dst = buf + sizeof(BITMAPINFOHEADER);
    /* only the entries the caller's table has (biClrUsed); the rest 0
       (the driver reads biClrUsed entries too) */
    if (!core && bi->biClrUsed && bi->biClrUsed < (DWORD)n) {
        mem_set(dst + (WORD)bi->biClrUsed * 4, 0, (n - (WORD)bi->biClrUsed) * 4);
        n = (int)bi->biClrUsed;
    }
    if (pdc) {
        WORD __far *w = (WORD __far *)dst;
        for (i = 0; i < n; i++) {
            if (usage == 1) {
                w[i] = pal_index(pdc, *(const WORD __far *)src);
                src += 2;
            } else {
                w[i] = pal_match(src[2], src[1], src[0]);
                src += core ? 3 : 4;
            }
        }
        return buf;
    }
    for (i = 0; i < n; i++) {
        if (usage == 1) {               /* DIB_PAL_COLORS: indices (WORDs) */
            PALENT pe;
            pe.peRed = pe.peGreen = pe.peBlue = 0;
            GetPaletteEntries(hpal, *(const WORD __far *)src, 1, &pe);
            dst[0] = pe.peBlue;
            dst[1] = pe.peGreen;
            dst[2] = pe.peRed;
            src += 2;
        } else {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            src += core ? 3 : 4;
        }
        dst[3] = 0;
        dst += 4;
    }
    return buf;
}

/* the block dib_info converts into, from GDI's heaps (not 1064 bytes of
   the caller's stack); *x 0 when the caller's BITMAPINFO goes as it is.
   FALSE: no room */
static BOOL dib_buf(const void __far *bmi, WORD usage, XP *x, int pal)
{
    *x = 0;
    if (((const BITMAPCOREHEADER __far *)bmi)->bcSize != sizeof(BITMAPCOREHEADER) && usage != 1 &&
        !pal)
        return TRUE;
    *x = xalloc(sizeof(BITMAPINFOHEADER) + 256 * 4);
    return *x != 0;
}

/* GetDIBits: the colours the driver gave in the copy buf back into the
   caller's table, as RGBTRIPLEs for a core header, as the DC palette's
   nearest indices for DIB_PAL_COLORS (GD5 on 3.1) */
static void dib_colors_back(void __far *bmi, WORD usage, const BYTE __far *buf, HPALETTE hpal)
{
    const BYTE __far *q = buf + sizeof(BITMAPINFOHEADER);
    int core = ((BITMAPCOREHEADER __far *)bmi)->bcSize == sizeof(BITMAPCOREHEADER), n, i;
    BYTE __far *d = (BYTE __far *)bmi + (core ? sizeof(BITMAPCOREHEADER) : sizeof(BITMAPINFOHEADER));
    n = dib_ncolors(((const BITMAPINFOHEADER __far *)buf)->biBitCount);
    for (i = 0; i < n; i++, q += 4)
        if (usage == 1) {
            *(WORD __far *)d = GetNearestPaletteIndex(hpal, RGB(q[2], q[1], q[0]));
            d += 2;
        } else {
            d[0] = q[0];
            d[1] = q[1];
            d[2] = q[2];
            d += 3;
        }
}

static int dib_bits(HDC hdc, HBITMAP hbm, WORD start, WORD n, void __far *bits,
                    void __far *bmi, WORD usage, int get)
{
    LPDC dc = dc_get(hdc);
    LPPBITMAP pb = bm_pbitmap(hbm);
    void __far *bi;
    DRVDEVBMBITS fn;
    HPALETTE hpal;
    XP xi;
    int r, h;
    if (!dc || !pb || !bmi || !dib_ok(bmi, usage, 0, 0, &h) || (!get && !h))
        return 0;                       /* (no lines to set: 0 whatever the driver says) */
    fn = (DRVDEVBMBITS)dc->dev->fn[DRV_DEVICEBITMAPBITS];
    if (!fn && display)                 /* (a printer driver without it: the brute
                                           functions' way, brute.c) */
        fn = (DRVDEVBMBITS)display->fn[DRV_DEVICEBITMAPBITS];
    if (!fn || !dib_buf(bmi, usage, &xi, !get && pal_on(dc)))
        return 0;
    dc = dc_get(hdc);
    pb = bm_pbitmap(hbm);
    hpal = dc->hPal;
    bi = dib_info(bmi, usage, xi ? xptr(xi) : 0, hpal, !get && pal_on(dc) ? dc : 0);
    r = fn(pb, get, start, n, bits, bi, &dc->dm, 0);
    dib_log(get ? "GetDIBits" : "SetDIBits", bmi, usage, r);
    if (get && bi != bmi)
        dib_colors_back(bmi, usage, xptr(xi), hpal);
    xfree(xi);
    return r;
}

int GDIAPI SetDIBits(HDC hdc, HBITMAP hbm, WORD start, WORD n, const void __far *bits,
                     void __far *bmi, WORD usage)                  /* GDI.440 */
{
    return dib_bits(hdc, hbm, start, n, (void __far *)bits, bmi, usage, 0);
}

int GDIAPI GetDIBits(HDC hdc, HBITMAP hbm, WORD start, WORD n, void __far *bits,
                     void __far *bmi, WORD usage)                  /* GDI.441 */
{
    BITMAPINFOHEADER __far *bi = bmi;
    LPPBITMAP pb = bm_pbitmap(hbm);
    if (!pb || !bi)
        return 0;
    if (bi->biSize == sizeof(BITMAPINFOHEADER) && !bi->biBitCount) {
        /* w16's own: a zero bit count asks for the bitmap's format, as
           Win32's GetDIBits has it. 3.1 answers 0 and leaves the header
           (GD18, "getdib") */
        bi->biWidth = pb->bmWidth;
        bi->biHeight = pb->bmHeight;
        bi->biPlanes = 1;
        bi->biBitCount = pb->bmPlanes * pb->bmBitsPixel;
        return pb->bmHeight;
    }
    if (!bits && !dib_ok(bmi, usage, 0, 0, 0)) {
        if (bi->biSize == sizeof(BITMAPINFOHEADER))
            bi->biSizeImage = 0;        /* (GD18) */
        return 0;
    }
    if (bi->biSize == sizeof(BITMAPINFOHEADER) && !bits) {
        WORD bpp = bi->biBitCount;
        bi->biSizeImage = ((((DWORD)bi->biWidth * bpp + 31) >> 5) << 2) *
                          (bi->biHeight < 0 ? -bi->biHeight : bi->biHeight);
    }
    if (!bits) {
        /* GD5 on 3.1: the colour table is filled in all the same (here
           by getting one scan line into a scratch block) */
        WORD bpp = bi->biSize == sizeof(BITMAPINFOHEADER) ? bi->biBitCount
                                                         : ((BITMAPCOREHEADER __far *)bi)->bcBitCount;
        long w = bi->biSize == sizeof(BITMAPINFOHEADER) ? bi->biWidth
                                                       : ((BITMAPCOREHEADER __far *)bi)->bcWidth;
        DWORD line = (((DWORD)w * bpp + 31) >> 5) << 2;
        DWORD keep = bi->biSize == sizeof(BITMAPINFOHEADER) ? bi->biSizeImage : 0;
        XP x;
        if (dib_ncolors(bpp) && line && line <= 0xFF00L && (x = xalloc((WORD)line)) != 0) {
            dib_bits(hdc, hbm, 0, 1, xptr(x), bmi, usage, 1);
            xfree(x);
            if (bi->biSize == sizeof(BITMAPINFOHEADER))
                bi->biSizeImage = keep;
        }
        return pb->bmHeight;
    }
    return dib_bits(hdc, hbm, start, n, bits, bmi, usage, 1);
}

/**
 * @brief CreateDIBitmap: a bitmap in the DC's format, set from a DIB with
 *        CBM_INIT (4).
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
    if (hb && (init & 4) && bits && bmi &&
        !SetDIBits(hdc, hb, 0, h, bits, bmi, usage) && usage <= 1) {
        DeleteObject(hb);
        hb = 0;
    }
    return hb;
}

/**
 * @brief SetDIBitsToDevice for a device whose driver does not do it
 *        (GDIINFO's dpRaster without RC_DIBTODEV: printers): the lines set
 *        into a bitmap in the DC's format, which is copied one dot to one
 *        whatever the mapping (GD20, "bits").
 * @param x   the destination's left in the DC's device coordinates
 * @param y   its top
 * @param w   the DIB's width
 * @param h   its height
 * @return the lines set, or 0
 */
static int dib_by_bitmap(HDC hdc, int x, int y, int cx, int cy, int xs, int ys, WORD start, WORD n,
                         const void __far *bits, void __far *bmi, WORD usage, int w, int h)
{
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h), old;
    HDC mdc = hb ? CreateCompatibleDC(hdc) : 0;
    int r = 0, lo, hi;
    if (mdc) {
        LPDC dc;
        int mode;
        POINT wo, vo;
        r = SetDIBits(hdc, hb, start, n, bits, bmi, usage);
        old = SelectObject(mdc, hb);
        dc = dc_get(hdc);
        mode = dc->mapMode;
        wo = dc->wndOrg;
        vo = dc->vpOrg;
        dc->mapMode = 1;                /* (dots as they are) */
        dc->wndOrg.x = dc->wndOrg.y = dc->vpOrg.x = dc->vpOrg.y = 0;
        /* the lines wanted that are there: line s counts from the bottom,
           and is row h - 1 - s of the bitmap */
        lo = max(ys, (int)start);
        hi = min(ys + cy, (int)start + r);
        if (lo < hi)
            BitBlt(hdc, x, y + ys + cy - hi, cx, hi - lo, mdc, xs, h - hi, 0x00CC0020L);
        dc = dc_get(hdc);
        dc->mapMode = mode;
        dc->wndOrg = wo;
        dc->vpOrg = vo;
        SelectObject(mdc, old);
        DeleteDC(mdc);
    }
    if (hb)
        DeleteObject(hb);
    return r;
}

/* SetDIBitsToDevice: the driver's DIBScreenBlt (ordinal 21) draws scan
   lines iScan .. iScan + cScans - 1 of the DIB placed with its top left at
   X, Y; the destination rectangle is the clip rectangle, cut by the
   composite region (as 3.1 passed them, GD1 with WinMine). On a memory DC
   3.1 draws nothing and returns FFFFh (GD5, GD7: monochrome and colour
   bitmaps, every DIB format); on a window DC it returns what the driver
   returned (the scan lines; 1 for an RLE DIB, GD7). */
int GDIAPI SetDIBitsToDevice(HDC hdc, int x, int y, int cx, int cy, int xs, int ys,
                             WORD start, WORD n, void __far *bits, void __far *bmi,
                             WORD usage)                           /* GDI.443 */
{
    LPDC dc = dc_draw(hdc);
    void __far *bi;
    DRVSETDIBTODEV fn;
    LPRGN rao;
    int p[2], X, Y, r = n, w, h;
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
    if (!(dc->dev->info.dpRaster & 0x0200)) {   /* RC_DIBTODEV */
        p[0] = x;
        p[1] = y;
        dc_lp_to_dp(dc, p, 1);
        return dib_by_bitmap(hdc, p[0], p[1], cx, cy, xs, ys, start, n, bits, bmi, usage, w, h);
    }
    fn = (DRVSETDIBTODEV)dc->dev->fn[DRV_SETDIBITSTODEVICE];
    if (!fn || !dib_buf(bmi, usage, &xi, pal_on(dc)))
        return 0;
    dc = dc_get(hdc);
    bi = dib_info(bmi, usage, xi ? xptr(xi) : 0, dc->hPal, pal_on(dc) ? dc : 0);
    p[0] = x;
    p[1] = y;
    dc_lp_to_sp(dc, p, 1);
    d.left = p[0];
    d.top = p[1];
    d.right = d.left + cx;
    d.bottom = d.top + cy;
    X = d.left - xs;
    /* GD1: 3.1 passed Y for the top of the whole DIB (biHeight lines; WinMine's
       digits: Y = -158 for a 23-line band of a 276-line DIB at y 95) */
    Y = d.top + ys + cy - (int)((BITMAPINFOHEADER __far *)bi)->biHeight;
    rao = dc_rao(dc);
    if (xi)                             /* (the heap may have moved) */
        bi = xptr(xi);
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (c.left < d.left) c.left = d.left;
        if (c.top < d.top) c.top = d.top;
        if (c.right > d.right) c.right = d.right;
        if (c.bottom > d.bottom) c.bottom = d.bottom;
        if (c.left >= c.right || c.top >= c.bottom)
            continue;
        r = fn(dc->lpPDevice, X, Y, start, n, &c, &dc->dm, bits, bi, 0);
        rao = rgn_ptr(dc->hRao);
    }
    dc_update_bounds(dc, d.left, d.top, d.right, d.bottom);
    dib_log("SetDIBitsToDevice", bmi, usage, r);
    xfree(xi);
    return r;
}

/**
 * @brief StretchDIBits by the device's driver, for a driver that does it
 *        (GDIINFO's dpRaster RC_STRETCHDIB: a printer's), each rectangle
 *        of the composite region in turn.
 * @param hdc the DC (not a memory DC)
 * @return TRUE when the driver drew it; FALSE to do it here
 */
static BOOL dib_to_driver(HDC hdc, int xd, int yd, int wd, int hd, int xs, int ys, int ws, int hs,
                          const void __far *bits, void __far *bmi, WORD usage, DWORD rop)
{
    typedef WORD (__far __pascal *DRVSTRETCHDIB)(LPVOID, WORD, short, short, short, short, short,
                                                 short, short, short, const void __far *, LPVOID,
                                                 LPVOID, DWORD, LPVOID, DRAWMODE __far *, LPRECT);
    LPDC dc = dc_get(hdc);
    DRVSTRETCHDIB fn;
    void __far *bi;
    LPRGN rao;
    int p[4];
    WORD k;
    XP xi;
    BOOL drawn = FALSE;
    if (!dc || (dc->flags & DCF_MEMORY) || !(dc->dev->info.dpRaster & 0x2000))
        return FALSE;
    fn = (DRVSTRETCHDIB)dc->dev->fn[DRV_STRETCHDIBITS];
    if (!fn || !dib_buf(bmi, usage, &xi, pal_on(dc)))
        return FALSE;
    dc = dc_get(hdc);
    bi = dib_info(bmi, usage, xi ? xptr(xi) : 0, dc->hPal, pal_on(dc) ? dc : 0);
    p[0] = xd;
    p[1] = yd;
    p[2] = xd + wd;
    p[3] = yd + hd;
    dc_lp_to_sp(dc, p, 2);
    rao = dc_rao(dc);
    if (xi)
        bi = xptr(xi);
    for (k = 0; k < rao->n; k++) {
        RECT c = rao->r[k];
        if (fn(dc->lpPDevice, 0, (short)p[0], (short)p[1],
               (short)(p[2] - p[0]), (short)(p[3] - p[1]), (short)xs, (short)ys, (short)ws,
               (short)hs, bits, bi, 0, rop, dc_pbrush(dc), &dc->dm, &c))
            drawn = TRUE;
        rao = rgn_ptr(dc->hRao);
        dc = dc_get(hdc);
    }
    if (xi)
        xfree(xi);
    if (drawn)
        dc_update_bounds(dc, min(p[0], p[2]), min(p[1], p[3]), max(p[0], p[2]), max(p[1], p[3]));
    return drawn || !rao->n;
}

/* StretchDIBits: VGA.DRV has no StretchDIBits (GDIINFO's dpRaster lacks
   RC_STRETCHDIB), so GDI makes the DIB a bitmap in the DC's format
   (SetDIBits) and StretchBlts the source rectangle from it. As on 3.1
   (GD7): YSrc counts from the DIB's bottom line; an RLE DIB's skipped
   pixels are what the new bitmap held (3.1: whatever was in its memory;
   w16: black); returns the source height. */
int GDIAPI StretchDIBits(HDC hdc, int xd, int yd, int wd, int hd, int xs, int ys, int ws, int hs,
                         const void __far *bits, void __far *bmi, WORD usage,
                         DWORD rop)                                /* GDI.439 */
{
    int w, h;
    HBITMAP hb, old;
    HDC mdc;
    MF_DRAW(mf_stretchdib(mf, xd, yd, wd, hd, xs, ys, ws, hs, bits, bmi, usage, rop))
    if (!dc_draw(hdc) || !bmi || !bits)
        return 0;
    if (!dib_ok(bmi, usage, 0, &w, &h) || !h)
        return 0;
    if (dib_to_driver(hdc, xd, yd, wd, hd, xs, ys, ws, hs, bits, bmi, usage, rop))
        return hs;
    {
        /* (as StretchBlt: refused by a device without RC_BITBLT) */
        LPDC dc = dc_get(hdc);
        if (!(dc->flags & DCF_MEMORY) && !(dc->dev->info.dpRaster & 0x0001))
            return 0;
    }
    hb = CreateCompatibleBitmap(hdc, w, h);
    if (!hb)
        return 0;
    SetDIBits(hdc, hb, 0, h, bits, bmi, usage);
    mdc = CreateCompatibleDC(hdc);
    if (!mdc) {
        DeleteObject(hb);
        return 0;
    }
    old = SelectObject(mdc, hb);
    StretchBlt(hdc, xd, yd, wd, hd, mdc, xs, h - ys - hs, ws, hs, rop);
    SelectObject(mdc, old);
    DeleteDC(mdc);
    DeleteObject(hb);
    dib_log("StretchDIBits", bmi, usage, hs);
    return hs;
}
