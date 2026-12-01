/*
 * pkdib.c - SVGA.DRV's packed-pixel modes: the DIB conversions behind
 * vga/dib.c's DeviceBitmapBits and SetDIBitsToDevice (which keep their
 * clipping, bands and RLE decoding for every mode).
 *
 * The DDK ("DIBs and the palette"): on a palette device the colour table
 * GDI hands the driver holds 16-bit palette indexes, not RGBQUADs
 * (DeviceBitmapBits: the bitmap's own, logical, indexes; SetDIBitsToDevice:
 * physical ones), and a 24-bit DIB's colours are matched to the palette.
 * Getting bits there, lpTranslate maps the bitmap's indexes to the DIB:
 * 1 bit, a byte (00h or FFh) for each palette entry; 4 bits, a byte
 * (0-15); 8 bits, nothing (the indexes are the DIB's); 24 bits, an RGB
 * (DWORD) for each entry; GDI makes the colour table. Without a
 * palette every table is RGB, as on the VGA.
 */
#include "vga.h"

static BYTE pbytes[512 * 3];

/* 3-3-2 levels: an 8-bit DIB of a hi/true colour bitmap */
static COLORREF rgb332(int i)
{
    int r = (i >> 5) & 7, g = (i >> 2) & 7, b = i & 3;
    return RGB(r * 255 / 7, g * 255 / 7, b * 255 / 3);
}

void pk_build_map(LPBITMAPINFOHEADER bi, PIXV *map, PIXV *mono)
{
    BYTE __far *t = (BYTE __far *)bi + (WORD)bi->biSize;
    int n, i;
    for (i = 0; i < 256; i++)
        map[i] = mono[i] = 0;
    if (bi->biBitCount > 8)
        return;
    n = 1 << bi->biBitCount;
    if (bi->biClrUsed && bi->biClrUsed < (DWORD)n)
        n = (int)bi->biClrUsed;
    if (pk_bpp == 8 && bi->biBitCount == 8) {
        /* a table that is no palette indexes (an entry past 255, or all
           256 entries 0): the DIB's values are the device's own.
           Windows 3.1's GDI stretches a bitmap for StretchBlt (this
           driver has none) through an 8-bit DIB: it gets the bits with
           an identity translation, then sets the stretched bits with a
           header whose table it never filled (observed: the caller's
           stack as it was, zeros or selectors); taken as indexes, the
           stretched picture was black. The tables GDI fills hold
           indexes below 256 (one of 256 zeros would draw one colour) */
        WORD any = 0;
        for (i = 0; i < n && ((WORD __far *)t)[i] < 256; i++)
            any |= ((WORD __far *)t)[i];
        if (i < n || (!any && n == 256)) {
            for (i = 0; i < 256; i++) {
                map[i] = i;
                mono[i] = rgb_mono(pk_pix_rgb(i));
            }
            return;
        }
    }
    for (i = 0; i < n; i++) {
        COLORREF c;
        if (pk_bpp == 8) {
            map[i] = (BYTE)((WORD __far *)t)[i];
            c = pk_pix_rgb(map[i]);
        } else {
            c = RGB(t[4 * i + 2], t[4 * i + 1], t[4 * i]);
            map[i] = pk_rgb_pix(c);
        }
        mono[i] = rgb_mono(c);
    }
}

void pk_dib_read(const BYTE __far *row, LPBITMAPINFOHEADER bi, int x, int n, const PIXV *map,
                 PIXV *out)
{
    int i;
    switch (bi->biBitCount) {
    case 1:
        for (i = 0; i < n; i++) {
            int px = x + i;
            out[i] = map[(row[px >> 3] >> (7 - (px & 7))) & 1];
        }
        return;
    case 4:
        for (i = 0; i < n; i++) {
            int px = x + i;
            BYTE b = row[px >> 1];
            out[i] = map[px & 1 ? (b & 15) : (b >> 4)];
        }
        return;
    case 8:
        for (i = 0; i < n; i++)
            out[i] = map[row[x + i]];
        return;
    case 24: {
        const BYTE __far *q = row + (WORD)((DWORD)x * 3);
        for (i = 0; i < n; i++, q += 3) {
            COLORREF c = RGB(q[2], q[1], q[0]);
            out[i] = pk_bpp == 8 ? (PIXV)pk_near_any(c) : pk_rgb_pix(c);
        }
        return;
    }
    }
}

/* (a loop for each pixel size: no call a pixel) */
void pk_put_pixels(SURF *s, int y, int x, int n, const PIXV *src)
{
    BYTE *p = pbytes;
    int i;
    if (pk_Bpp == 1)
        for (i = 0; i < n; i++)
            *p++ = (BYTE)src[i];
    else if (pk_Bpp == 2)
        for (i = 0; i < n; i++, p += 2) {
            p[0] = (BYTE)src[i];
            p[1] = (BYTE)(src[i] >> 8);
        }
    else
        for (i = 0; i < n; i++, p += 3) {
            PIXV v = src[i];
            p[0] = (BYTE)v;
            p[1] = (BYTE)(v >> 8);
            p[2] = (BYTE)(v >> 16);
        }
    pk_row_put(s, y, x, n, pbytes);
}

void pk_get_pixels(SURF *s, int y, int x, int n, PIXV *out)
{
    const BYTE *p = pbytes;
    int i;
    pk_row_get(s, y, x, n, pbytes);
    if (pk_Bpp == 1)
        for (i = 0; i < n; i++)
            out[i] = *p++;
    else if (pk_Bpp == 2)
        for (i = 0; i < n; i++, p += 2)
            out[i] = p[0] | (PIXV)p[1] << 8;
    else
        for (i = 0; i < n; i++, p += 3)
            out[i] = p[0] | (PIXV)p[1] << 8 | (PIXV)p[2] << 16;
}

/* the colour table of a DIB got from a colour bitmap (on a palette
   device GDI makes its own; this one is the hardware palette's) */
void pk_get_table(LPBITMAPINFOHEADER bi)
{
    RGBQUAD __far *t = (RGBQUAD __far *)((BYTE __far *)bi + (WORD)bi->biSize);
    int nt = bi->biBitCount == 24 ? 0 : 1 << bi->biBitCount, i;
    for (i = 0; i < nt; i++) {
        COLORREF c;
        if (bi->biBitCount == 1)
            c = i ? RGB(255, 255, 255) : 0;
        else if (bi->biBitCount == 4)
            c = index_rgb(i);
        else if (pk_bpp == 8)
            c = pk_pix_rgb(i);
        else
            c = rgb332(i);
        t[i].rgbRed = GetRValue(c);
        t[i].rgbGreen = GetGValue(c);
        t[i].rgbBlue = GetBValue(c);
        t[i].rgbReserved = 0;
    }
}

/* pixels pix[0 .. n) as DIB values at x of row (zeroed before) */
void pk_dib_write(BYTE __far *row, int x, int n, const PIXV *pix, LPBITMAPINFOHEADER bi,
                  LPWORD xlate)
{
    BYTE __far *xb = (BYTE __far *)xlate;
    DWORD __far *xd = (DWORD __far *)xlate;
    int i;
    for (i = 0; i < n; i++) {
        int px = x + i;
        PIXV v = pix[i];
        COLORREF c;
        switch (bi->biBitCount) {
        case 1:
            if (pk_bpp == 8 && xb ? xb[(BYTE)v] != 0 : rgb_mono(pk_pix_rgb(v)))
                row[px >> 3] |= (BYTE)(0x80 >> (px & 7));
            break;
        case 4: {
            BYTE k = (BYTE)(pk_bpp == 8 && xb ? xb[(BYTE)v] & 15 : rgb_index(pk_pix_rgb(v)));
            row[px >> 1] |= (BYTE)(px & 1 ? k : k << 4);
            break;
        }
        case 8:
            if (pk_bpp == 8)
                row[px] = (BYTE)v;
            else {
                c = pk_pix_rgb(v);
                row[px] = (BYTE)((GetRValue(c) >> 5) << 5 | (GetGValue(c) >> 5) << 2 |
                                 (GetBValue(c) >> 6));
            }
            break;
        case 24: {
            WORD o = (WORD)((DWORD)px * 3);
            c = pk_bpp == 8 && xd ? xd[(BYTE)v] : pk_pix_rgb(v);
            row[o] = GetBValue(c);
            row[o + 1] = GetGValue(c);
            row[o + 2] = GetRValue(c);
            break;
        }
        }
    }
}
