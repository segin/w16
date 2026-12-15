/**
 * @file vbm.c
 * @brief PBRUSH.DLL, the virtual bitmap manager: bitmaps larger than GDI
 *        or a 64 KB segment can hold, kept as horizontal bands.
 *
 * A virtual bitmap (VBM) is cut into bands of whole rows, each within
 * 64 KB. One band at a time is in its cache bitmap (whose handle stands
 * for the whole VBM) in a memory DC of its own; with more than one band
 * the others are in a temporary file (GetTempFileName), a band's bytes at
 * its index times the band's size. Drawing into a VBM's DC (VPatBlt,
 * VBitBlt, VStretchBlt) is done band by band: each band brought in and
 * the operation made in it moved up by the band's first row, GDI clipping
 * it to the band. A VBM source is first gathered, band by band, into a
 * temporary bitmap of the rows the operation reads.
 *
 * Exports (ordinals as Windows 3.1's PBRUSH.DLL): WEP 1, VCreateBitmap 2,
 * GetVCacheDC 3, VPatBlt 4, VBitBlt 5, VStretchBlt 6, VDeleteObject 7,
 * DiscardBand 8. Written from a clean-room behavioural specification of
 * 3.1's; its internal table layout (A4h-byte entries) is not reproduced,
 * nothing outside the DLL sees it.
 * UNVERIFIED (not run against 3.1's yet): the band height 3.1 picks, and
 * the swap file's name and place (here GetTempFileName's, prefix "PBV").
 */
#include <windows.h>

/** A virtual bitmap. */
typedef struct {
    HBITMAP bm;                         /**< the cache band's bitmap: the VBM's handle */
    HDC dc;                             /**< the memory DC it is selected into */
    HBITMAP old;                        /**< the DC's bitmap before */
    int w, h;                           /**< the whole image */
    BYTE planes, bpp;
    int bandh;                          /**< rows a band */
    int nbands;
    int cur;                            /**< the band in the cache, -1 none */
    BOOL dirty;                         /**< the cache changed since it came in */
    DWORD bandbytes;                    /**< a band's bytes (GetBitmapBits') */
    HFILE f;                            /**< the swap file (nbands > 1) */
    char path[144];
} VBM;

#define MAXVBM 32
static VBM vbms[MAXVBM];
static int nvbm;

/**
 * @brief The VBM a bitmap handle stands for.
 * @param h the handle
 * @return it, or NULL
 */
static VBM *by_bm(HBITMAP h)
{
    int i;
    for (i = 0; i < nvbm; i++)
        if (vbms[i].bm == h)
            return &vbms[i];
    return 0;
}

/**
 * @brief The VBM whose cache DC a DC is.
 * @param dc the DC
 * @return it, or NULL
 */
static VBM *by_dc(HDC dc)
{
    int i;
    for (i = 0; i < nvbm; i++)
        if (vbms[i].dc == dc)
            return &vbms[i];
    return 0;
}

/**
 * @brief A row's bytes in GDI's device-dependent format (words, all planes).
 */
static DWORD row_bytes(int w, BYTE planes, BYTE bpp)
{
    return (DWORD)(((long)w * bpp + 15) / 16 * 2) * planes;
}

/**
 * @brief Writes the cache band to the swap file if it changed.
 * @param v the VBM
 * @return FALSE on a write error
 */
static BOOL flush(VBM *v)
{
    HGLOBAL g;
    LPSTR p;
    BOOL ok = TRUE;
    if (v->nbands <= 1 || v->cur < 0 || !v->dirty)
        return TRUE;
    g = GlobalAlloc(GMEM_MOVEABLE, v->bandbytes);
    p = g ? GlobalLock(g) : 0;
    if (!p)
        return FALSE;
    GetBitmapBits(v->bm, v->bandbytes, p);
    _llseek(v->f, (long)v->cur * v->bandbytes, 0);
    if (_lwrite(v->f, p, (UINT)v->bandbytes) != (UINT)v->bandbytes)
        ok = FALSE;
    GlobalUnlock(g);
    GlobalFree(g);
    v->dirty = FALSE;
    return ok;
}

/**
 * @brief Brings a band into the cache (the one there written out first).
 * @param v the VBM
 * @param b the band
 * @return FALSE on an error
 */
static BOOL load(VBM *v, int b)
{
    HGLOBAL g;
    LPSTR p;
    if (v->cur == b)
        return TRUE;
    if (!flush(v))
        return FALSE;
    g = GlobalAlloc(GMEM_MOVEABLE, v->bandbytes);
    p = g ? GlobalLock(g) : 0;
    if (!p)
        return FALSE;
    _llseek(v->f, (long)b * v->bandbytes, 0);
    _lread(v->f, p, (UINT)v->bandbytes);
    SetBitmapBits(v->bm, v->bandbytes, p);
    GlobalUnlock(g);
    GlobalFree(g);
    v->cur = b;
    v->dirty = FALSE;
    return TRUE;
}

/**
 * @brief Makes a virtual bitmap (PBRUSH.2).
 * @param w      its width
 * @param h      its height
 * @param planes its planes
 * @param bpp    its bits a pixel
 * @param bits   its bits (GDI's format, all rows), or NULL
 * @return the cache bitmap's handle, or NULL
 */
HBITMAP __loadds FAR PASCAL VCreateBitmap(int w, int h, BYTE planes, BYTE bpp, LPSTR bits)
{
    VBM *v;
    DWORD rb;
    HDC screen;
    int b;
    if (nvbm >= MAXVBM || w <= 0 || h <= 0 || !planes || !bpp)
        return 0;
    v = &vbms[nvbm];
    {
        BYTE *z = (BYTE *)v;
        UINT k;
        for (k = 0; k < sizeof *v; k++)
            z[k] = 0;
    }
    v->w = w;
    v->h = h;
    v->planes = planes;
    v->bpp = bpp;
    rb = row_bytes(w, planes, bpp);
    if (!rb || rb > 65000L)
        return 0;
    /* a band: as many whole rows as fit in a 64 KB segment */
    v->bandh = (int)(65000L / rb);
    if (v->bandh > h)
        v->bandh = h;
    v->nbands = (h + v->bandh - 1) / v->bandh;
    v->bandbytes = rb * v->bandh;
    v->bm = CreateBitmap(w, v->bandh, planes, bpp, 0);
    if (!v->bm)
        return 0;
    screen = GetDC(0);
    v->dc = CreateCompatibleDC(screen);
    ReleaseDC(0, screen);
    if (!v->dc) {
        DeleteObject(v->bm);
        return 0;
    }
    v->old = SelectObject(v->dc, v->bm);
    v->cur = 0;
    if (v->nbands > 1) {
        OFSTRUCT of;
        GetTempFileName(0, "PBV", 0, v->path);
        v->f = OpenFile(v->path, &of, OF_CREATE | OF_READWRITE);
        if (v->f == HFILE_ERROR) {
            SelectObject(v->dc, v->old);
            DeleteDC(v->dc);
            DeleteObject(v->bm);
            return 0;
        }
        /* every band on disk: from bits, or blank (white) */
        for (b = 0; b < v->nbands; b++) {
            if (bits) {
                char __huge *src = (char __huge *)bits + (long)b * v->bandbytes;
                long left = (long)rb * v->h - (long)b * v->bandbytes;
                UINT n = (UINT)(left < (long)v->bandbytes ? left : (long)v->bandbytes);
                HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, v->bandbytes);
                LPSTR p = g ? GlobalLock(g) : 0;
                UINT k;
                if (p) {
                    for (k = 0; k < n; k++)
                        p[k] = src[k];
                    SetBitmapBits(v->bm, v->bandbytes, p);
                    GlobalUnlock(g);
                }
                if (g)
                    GlobalFree(g);
            } else
                PatBlt(v->dc, 0, 0, w, v->bandh, WHITENESS);
            v->cur = b;
            v->dirty = TRUE;
            flush(v);
        }
        v->cur = -1;
        load(v, 0);
    } else if (bits)
        SetBitmapBits(v->bm, v->bandbytes, bits);
    else
        PatBlt(v->dc, 0, 0, w, h, WHITENESS);
    nvbm++;
    return v->bm;
}

/**
 * @brief A virtual bitmap's cache DC (PBRUSH.3).
 * @param h the VBM
 * @return its DC, or NULL
 */
HDC __loadds FAR PASCAL GetVCacheDC(HBITMAP h)
{
    VBM *v = by_bm(h);
    return v ? v->dc : 0;
}

/**
 * @brief A VBM's rows [y, y + n) gathered into a temporary bitmap in a
 *        temporary DC (a source spread over bands).
 * @param v   the VBM
 * @param x   the left of the columns wanted
 * @param y   the first row
 * @param w   the columns
 * @param n   the rows
 * @param bm  receives the bitmap (delete it)
 * @param old receives the DC's bitmap before (select it back)
 * @return the DC (delete it), or NULL
 */
static HDC gather(VBM *v, int x, int y, int w, int n, HBITMAP *bm, HBITMAP *old)
{
    HDC dc = CreateCompatibleDC(v->dc);
    int b, r;
    if (!dc)
        return 0;
    *bm = CreateBitmap(w > 0 ? w : 1, n > 0 ? n : 1, v->planes, v->bpp, 0);
    if (!*bm) {
        DeleteDC(dc);
        return 0;
    }
    *old = SelectObject(dc, *bm);
    for (r = y; r < y + n;) {
        int top, rows;
        if (r < 0 || r >= v->h) {
            r++;
            continue;
        }
        b = r / v->bandh;
        top = b * v->bandh;
        rows = top + v->bandh - r;
        if (rows > y + n - r)
            rows = y + n - r;
        load(v, b);
        BitBlt(dc, 0, r - y, w, rows, v->dc, x, r - top, SRCCOPY);
        r += rows;
    }
    return dc;
}

/** The kinds of drawing VBMs pass on band by band. */
enum { OP_PAT, OP_BLT, OP_STRETCH };

/**
 * @brief An operation into a destination DC: straight to GDI, or band by
 *        band for a VBM's (each band brought in, the operation moved up
 *        by its first row; GDI clips it to the band).
 * @return GDI's answer (the last band's)
 */
static BOOL draw(int op, HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, int sw, int sh,
                 DWORD rop)
{
    VBM *v = by_dc(d);
    int b, b0, b1, y0 = h < 0 ? y + h : y, y1 = h < 0 ? y : y + h;
    BOOL r = FALSE;
    if (!v) {
        switch (op) {
        case OP_PAT: return PatBlt(d, x, y, w, h, rop);
        case OP_BLT: return BitBlt(d, x, y, w, h, s, sx, sy, rop);
        default: return StretchBlt(d, x, y, w, h, s, sx, sy, sw, sh, rop);
        }
    }
    if (y0 < 0)
        y0 = 0;
    if (y1 > v->h)
        y1 = v->h;
    if (y0 >= y1)
        return TRUE;
    b0 = y0 / v->bandh;
    b1 = (y1 - 1) / v->bandh;
    for (b = b0; b <= b1; b++) {
        int top = b * v->bandh;
        if (!load(v, b))
            return FALSE;
        switch (op) {
        case OP_PAT: r = PatBlt(d, x, y - top, w, h, rop); break;
        case OP_BLT: r = BitBlt(d, x, y - top, w, h, s, sx, sy, rop); break;
        default: r = StretchBlt(d, x, y - top, w, h, s, sx, sy, sw, sh, rop); break;
        }
        v->dirty = TRUE;
    }
    return r;
}

/**
 * @brief PatBlt into a DC, a VBM's band by band (PBRUSH.4).
 */
BOOL __loadds FAR PASCAL VPatBlt(HDC d, int x, int y, int w, int h, DWORD rop)
{
    return draw(OP_PAT, d, x, y, w, h, 0, 0, 0, 0, 0, rop);
}

/**
 * @brief The source of a blit: a VBM's rows gathered into a temporary
 *        bitmap when they span bands (or the source is also the
 *        destination); else the source itself.
 * @return the DC to read from (with *tdc set when it is temporary)
 */
static HDC source(HDC d, HDC s, int sx, int *sy, int w, int n, HDC *tdc, HBITMAP *tbm, HBITMAP *told)
{
    VBM *v = by_dc(s);
    *tdc = 0;
    if (!v)
        return s;
    if (v->nbands <= 1 && s != d)
        return s;
    *tdc = gather(v, sx, *sy, w, n, tbm, told);
    *sy = 0;
    return *tdc;
}

/**
 * @brief Frees what source() made.
 */
static void source_done(HDC tdc, HBITMAP tbm, HBITMAP told)
{
    if (!tdc)
        return;
    SelectObject(tdc, told);
    DeleteObject(tbm);
    DeleteDC(tdc);
}

/**
 * @brief BitBlt between DCs, either or both a VBM's (PBRUSH.5).
 */
BOOL __loadds FAR PASCAL VBitBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, DWORD rop)
{
    HDC tdc, src;
    HBITMAP tbm, told;
    BOOL r;
    int ssx = sx;
    if (!s)
        return VPatBlt(d, x, y, w, h, rop);
    src = source(d, s, sx, &sy, w, h, &tdc, &tbm, &told);
    if (!src)
        return FALSE;
    if (tdc)
        ssx = 0;
    r = draw(OP_BLT, d, x, y, w, h, src, ssx, sy, 0, 0, rop);
    source_done(tdc, tbm, told);
    return r;
}

/**
 * @brief StretchBlt between DCs, either or both a VBM's (PBRUSH.6).
 */
BOOL __loadds FAR PASCAL VStretchBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, int sw,
                                    int sh, DWORD rop)
{
    HDC tdc, src;
    HBITMAP tbm, told;
    BOOL r;
    int ssx = sx, asw = sw < 0 ? -sw : sw, ash = sh < 0 ? -sh : sh;
    int gx = sw < 0 ? sx + sw : sx, gy = sh < 0 ? sy + sh : sy;
    src = source(d, s, gx, &gy, asw, ash, &tdc, &tbm, &told);
    if (!src)
        return FALSE;
    if (tdc) {
        ssx = sw < 0 ? asw : 0;
        sy = sh < 0 ? ash : 0;
    }
    r = draw(OP_STRETCH, d, x, y, w, h, src, ssx, sy, sw, sh, rop);
    source_done(tdc, tbm, told);
    return r;
}

/**
 * @brief Deletes a virtual bitmap: its cache, DC and swap file (PBRUSH.7).
 * @param h the VBM
 * @return TRUE when it was one
 */
BOOL __loadds FAR PASCAL VDeleteObject(HBITMAP h)
{
    VBM *v = by_bm(h);
    OFSTRUCT of;
    if (!v)
        return DeleteObject(h);
    SelectObject(v->dc, v->old);
    DeleteDC(v->dc);
    DeleteObject(v->bm);
    if (v->nbands > 1) {
        _lclose(v->f);
        OpenFile(v->path, &of, OF_DELETE);
    }
    *v = vbms[--nvbm];
    return TRUE;
}

/**
 * @brief Writes a VBM's cached band out if it changed and lets the cache
 *        go (the next use brings a band in again) (PBRUSH.8).
 * @param h the VBM
 * @return FALSE when it is not one or the write failed
 */
BOOL __loadds FAR PASCAL DiscardBand(HBITMAP h)
{
    VBM *v = by_bm(h);
    BOOL r;
    if (!v)
        return FALSE;
    r = flush(v);
    if (v->nbands > 1)
        v->cur = -1;
    return r;
}
