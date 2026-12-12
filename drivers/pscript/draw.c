/**
 * @file draw.c
 * @brief PSCRIPT.DRV's drawing: Output (polylines, scan lines), BitBlt,
 *        StretchDIBits, SetDIBitsToDevice, Pixel, ScanLR.
 *
 * Every entry is also called for memory bitmaps of the printer's format
 * (a DC that CreateCompatibleDC made from a printer DC): lpDevice is then
 * a PBITMAP (its first word 0), which goes to GDI's brute functions
 * (dmBitBlt, dmOutput ...), as the DDK has printer drivers do.
 *
 * Brushes: a solid one's colour is drawn; a hatched or pattern brush is
 * drawn as the colour its pattern averages to (its foreground over the
 * background colour, or white where the background is transparent).
 * UNVERIFIED how 3.1's PostScript driver draws them.
 */
#include "ps.h"

/** @name GDI's brute functions (pscript.lnk: GDI.201 ...) */
/** @{ */
WORD __far __pascal dmBitBlt(LPVOID, short, short, LPVOID, short, short, short, short, DWORD,
                             LPVOID, LPDRAWMODE);
WORD __far __pascal dmOutput(LPVOID, WORD, WORD, LPPOINT, LPVOID, LPVOID, LPDRAWMODE, LPRECT);
DWORD __far __pascal dmPixel(LPVOID, short, short, DWORD, LPDRAWMODE);
WORD __far __pascal dmScanLR(LPVOID, short, short, DWORD, WORD);
DWORD __far __pascal dmColorInfo(LPVOID, DWORD, DWORD __far *);
/** @} */

BOOL page_need(LPPDEV p);

/** Whether a device is a memory bitmap (a PBITMAP: bmType 0). */
#define IS_BITMAP(d) (*(short __far *)(d) == 0)

/**
 * @brief The colour a brush draws: its own (solid), or its pattern's average.
 * @param b  the brush
 * @param dm the DRAWMODE (background colour and mode)
 * @return the colour, or NOCOLOR for none (hollow)
 */
static DWORD brush_color(LPPBRUSH b, LPDRAWMODE dm)
{
    DWORD fg, bg;
    int on, r, k;
    if (!b || b->style == BS_HOLLOW)
        return NOCOLOR;
    if (b->style == BS_SOLID)
        return b->color;
    bg = dm && dm->bkMode == OPAQUE ? dm->bkColor : RGB(255, 255, 255);
    if (b->style == BS_HATCHED) {
        fg = b->color;
        /* of 64: one line (horizontal, vertical, diagonal) 8, two crossed 15 */
        on = b->hatch == 4 || b->hatch == 5 ? 15 : 8;
    } else {
        /* a pattern: 0 bits the text colour, 1 bits the background */
        fg = dm ? dm->TextColor : 0;
        bg = dm ? dm->bkColor : RGB(255, 255, 255);
        for (on = 0, r = 0; r < 8; r++)
            for (k = 0; k < 8; k++)
                if (!(b->pat[r] & (0x80 >> k)))
                    on++;
    }
    return RGB((GetRValue(fg) * on + GetRValue(bg) * (64 - on)) / 64,
               (GetGValue(fg) * on + GetGValue(bg) * (64 - on)) / 64,
               (GetBValue(fg) * on + GetBValue(bg) * (64 - on)) / 64);
}

/**
 * @brief Makes a pen's dash pattern current (in dots: 3.1's screen
 *        patterns, three times as long).
 * @param p     the device
 * @param style LS_*
 */
static void out_dash(LPPDEV p, short style)
{
    if (style > LS_DASHDOTDOT || style < 0)
        style = LS_SOLID;
    if (p->dash == style)
        return;
    p->dash = style;
    switch (style) {
    case LS_DASHED: out_str(p, "[54 18] 0 setdash\n"); break;
    case LS_DOTTED: out_str(p, "[9 9] 0 setdash\n"); break;
    case LS_DOTDASHED: out_str(p, "[27 9 9 9] 0 setdash\n"); break;
    case LS_DASHDOTDOT: out_str(p, "[27 9 9 9 9 9] 0 setdash\n"); break;
    default: out_str(p, "[] 0 setdash\n"); break;
    }
}

/**
 * @brief Draws polylines and scan lines (DDK Output).
 * @param dev   the PDEVICE (or a PBITMAP)
 * @param style OS_*
 * @param n     the points
 * @param pts   the points
 * @param pen   the physical pen
 * @param brush the physical brush
 * @param dm    the DRAWMODE
 * @param clip  the clip rectangle, or NULL
 * @return 1; -1 (FFFFh) for a figure GDI should break up itself
 */
WORD EXPORT Output(LPVOID dev, WORD style, WORD n, LPPOINT pts, LPPPEN pen, LPPBRUSH brush,
                   LPDRAWMODE dm, LPRECT clip)
{
    LPPDEV p = (LPPDEV)dev;
    WORD i;
    if (IS_BITMAP(dev))
        return dmOutput(dev, style, n, pts, pen, brush, dm, clip);
    switch (style) {
    case OS_BEGINNSCAN:
    case OS_ENDNSCAN:
        return 1;
    case OS_POLYLINE:
        if (!pen || n < 2 || pen->style == LS_NOLINE || !page_need(p))
            return 1;
        out_clip(p, clip);
        out_scan_flush(p);
        out_color(p, pen->color);
        out_dash(p, pen->style);
        for (i = 0; i < n; i++) {
            out_int(p, pts[i].x);
            out_int(p, pts[i].y);
            out_str(p, i ? "L" : "M");
            out_str(p, i % 8 == 7 ? "\n" : " ");
        }
        out_str(p, "S\n");
        return 1;
    case OS_SCANLINES: {
        DWORD c = brush ? brush_color(brush, dm) : pen ? pen->color : NOCOLOR;
        short y = pts[0].y;
        if (c == NOCOLOR || n < 2 || !page_need(p))
            return 1;
        out_clip(p, clip);
        for (i = 1; i < n; i++)
            out_rect(p, pts[i].x, y, pts[i].y, y + 1, c);
        return 1;
    }
    }
    return (WORD)-1;
}

/* ---- images ---- */

/**
 * @brief Writes an image's rows of hexadecimal (a line every 32 bytes).
 * @param p   the device
 * @param row the row's bytes
 * @param n   how many
 * @param col the column count written so far on the line (updated)
 */
static void out_hexrow(LPPDEV p, const BYTE __far *row, WORD n, WORD *col)
{
    while (n--) {
        out_hex(p, *row++);
        if (++*col == 32) {
            out_str(p, "\n");
            *col = 0;
        }
    }
}

/**
 * @brief Draws part of a monochrome bitmap: 0 bits in the text colour, 1
 *        bits in the background colour (DDK: monochrome to colour).
 * @param p  the device
 * @param bm the bitmap
 * @param sx its left
 * @param sy its top
 * @param dx where, left
 * @param dy where, top
 * @param w  width
 * @param h  height
 * @param fg the text colour
 * @param bg the background colour, or NOCOLOR to leave 1 bits
 */
static void mono_image(LPPDEV p, LPPBITMAP bm, short sx, short sy, short dx, short dy, short w,
                       short h, DWORD fg, DWORD bg)
{
    BYTE row[64];
    short y, x, k;
    WORD col = 0;
    if (bg != NOCOLOR) {
        out_rect(p, dx, dy, dx + w, dy + h, bg);
        out_scan_flush(p);
    }
    out_scan_flush(p);
    out_color(p, fg);
    out_int(p, dx);
    out_int(p, dy);
    out_str(p, "false ");
    out_int(p, w);
    out_int(p, h);
    out_str(p, "IMK\n");
    for (y = sy; y < sy + h; y++) {
        /* the row, from bit sx on: bitmaps over 64K go on in the next
           segment (bmScanSegment lines a segment) */
        WORD seg = bm->bmScanSegment ? (WORD)(y / bm->bmScanSegment) : 0;
        WORD ry = bm->bmScanSegment ? (WORD)(y % bm->bmScanSegment) : (WORD)y;
        const BYTE __far *src = (const BYTE __far *)MK_FP(
            SELECTOROF(bm->bmBits) + seg * bm->bmSegmentIndex,
            OFFSETOF(bm->bmBits) + ry * bm->bmWidthBytes);
        short left = w;
        x = sx;
        while (left > 0) {
            short chunk = left > 512 ? 512 : left;
            for (k = 0; k < (chunk + 7) / 8; k++) {
                short b = x + k * 8;
                WORD v = ((WORD)src[b >> 3] << 8) | (((b >> 3) + 1) * 8 < bm->bmWidth ? src[(b >> 3) + 1] : 0xFF);
                row[k] = (BYTE)(v >> (8 - (b & 7)));
            }
            out_hexrow(p, row, (chunk + 7) / 8, &col);
            x += chunk;
            left -= chunk;
        }
    }
    out_str(p, "\n");
}

/**
 * @brief Blits to the page (DDK BitBlt): pattern and solid fills, and
 *        monochrome bitmaps (copied, or ANDed/ORed as masks).
 * @param dst   the PDEVICE (or a PBITMAP)
 * @param dx    destination left
 * @param dy    destination top
 * @param src   the source (a PBITMAP), or NULL
 * @param sx    source left
 * @param sy    source top
 * @param w     width
 * @param h     height
 * @param rop   the ternary raster operation
 * @param brush the physical brush
 * @param dm    the DRAWMODE
 * @return 1; 0 for what the page cannot do
 */
WORD EXPORT BitBlt(LPVOID dst, short dx, short dy, LPVOID src, short sx, short sy, short w,
                   short h, DWORD rop, LPPBRUSH brush, LPDRAWMODE dm)
{
    LPPDEV p = (LPPDEV)dst;
    LPPBITMAP bm = (LPPBITMAP)src;
    BYTE r = (BYTE)(rop >> 16);
    DWORD fg = dm ? dm->TextColor : 0, bg = dm ? dm->bkColor : RGB(255, 255, 255);
    if (IS_BITMAP(dst))
        return dmBitBlt(dst, dx, dy, src, sx, sy, w, h, rop, brush, dm);
    if (w <= 0 || h <= 0 || !page_need(p))
        return 1;
    out_clip(p, 0);
    switch (r) {
    case 0xF0:                          /* PATCOPY */
        {
            DWORD c = brush_color(brush, dm);
            if (c != NOCOLOR)
                out_rect(p, dx, dy, dx + w, dy + h, c);
        }
        return 1;
    case 0x00:                          /* BLACKNESS */
        out_rect(p, dx, dy, dx + w, dy + h, 0);
        return 1;
    case 0xFF:                          /* WHITENESS */
        out_rect(p, dx, dy, dx + w, dy + h, RGB(255, 255, 255));
        return 1;
    case 0xAA:                          /* the destination: nothing */
        return 1;
    }
    if (!bm || !IS_BITMAP(bm) || bm->bmPlanes != 1 || bm->bmBitsPixel != 1)
        return 0;
    switch (r) {
    case 0xCC:                          /* SRCCOPY */
        mono_image(p, bm, sx, sy, dx, dy, w, h, fg, bg);
        return 1;
    case 0x33:                          /* NOTSRCCOPY */
        mono_image(p, bm, sx, sy, dx, dy, w, h, bg, fg);
        return 1;
    case 0x88:                          /* SRCAND: 0 bits black where the text colour is */
    case 0x66:                          /* SRCINVERT: (a mask's 0 bits, as drawn on white) */
        mono_image(p, bm, sx, sy, dx, dy, w, h, fg, NOCOLOR);
        return 1;
    case 0xEE:                          /* SRCPAINT: white paper keeps its colour */
        return 1;
    }
    return 0;
}

/**
 * @brief A pixel: on the page only set, never read (DDK Pixel).
 * @return the colour set; 0 for a read
 */
DWORD EXPORT Pixel(LPVOID dev, short x, short y, DWORD pc, LPDRAWMODE dm)
{
    LPPDEV p = (LPPDEV)dev;
    if (IS_BITMAP(dev))
        return dmPixel(dev, x, y, pc, dm);
    if (dm && page_need(p)) {
        out_clip(p, 0);
        out_rect(p, x, y, x + 1, y + 1, pc);
    }
    return pc;
}

/**
 * @brief Scans a row for a colour (DDK ScanLR): the page cannot be read.
 * @return -1 (none found) on the page
 */
WORD EXPORT ScanLR(LPVOID dev, short x, short y, DWORD pc, WORD style)
{
    if (IS_BITMAP(dev))
        return dmScanLR(dev, x, y, pc, style);
    return (WORD)-1;
}

/* ---- DIBs ---- */

/**
 * @brief A DIB's pixel as RGB.
 * @param bi   its header
 * @param row  its row's bytes
 * @param x    the pixel
 * @param pal  its colour table
 * @param out  receives red, green, blue
 */
static void dib_pixel(LPBITMAPINFOHEADER bi, const BYTE __far *row, WORD x, const RGBQUAD __far *pal,
                      BYTE *out)
{
    BYTE i;
    switch (bi->biBitCount) {
    case 24:
        out[0] = row[x * 3 + 2];
        out[1] = row[x * 3 + 1];
        out[2] = row[x * 3];
        return;
    case 8:
        i = row[x];
        break;
    case 4:
        i = (BYTE)(x & 1 ? row[x >> 1] & 15 : row[x >> 1] >> 4);
        break;
    default:
        i = (BYTE)((row[x >> 3] >> (7 - (x & 7))) & 1);
        break;
    }
    out[0] = pal[i].rgbRed;
    out[1] = pal[i].rgbGreen;
    out[2] = pal[i].rgbBlue;
}

/**
 * @brief Draws part of a DIB, scaled into a rectangle of the page.
 * @param p    the device
 * @param dx   destination left
 * @param dy   destination top
 * @param dw   destination width
 * @param dh   destination height
 * @param sx   source left
 * @param sy   source top, a row counted from the DIB's top
 * @param sw   source width
 * @param sh   source height
 * @param bits the DIB's rows (bottom first)
 * @param first the DIB row bits begins with (from the bottom)
 * @param nrows the rows bits holds
 * @param bi   its BITMAPINFOHEADER (RGB colour table after it)
 * @param clip the clip rectangle, or NULL
 * @return TRUE when drawn (FALSE for a compressed DIB)
 */
static BOOL dib_image(LPPDEV p, short dx, short dy, short dw, short dh, short sx, short sy,
                      short sw, short sh, LPBYTE bits, WORD first, WORD nrows,
                      LPBITMAPINFOHEADER bi, LPRECT clip)
{
    const RGBQUAD __far *pal = (const RGBQUAD __far *)((LPBYTE)bi + (WORD)bi->biSize);
    DWORD stride = ((bi->biWidth * bi->biBitCount + 31) / 32) * 4;
    short y, x;
    WORD col = 0;
    BYTE rgb[3];
    if (bi->biCompression != BI_RGB || sw <= 0 || sh <= 0 || dw == 0 || dh == 0)
        return FALSE;
    if (!page_need(p))
        return TRUE;
    out_clip(p, clip);
    out_scan_flush(p);
    out_int(p, dx);
    out_int(p, dy);
    out_int(p, dw);
    out_int(p, dh);
    out_int(p, sw);
    out_int(p, sh);
    out_str(p, "IMC\n");
    for (y = sy; y < sy + sh; y++) {
        long r = (long)bi->biHeight - 1 - y;    /* the row from the bottom */
        const BYTE __far *row;
        if (r < (long)first || r >= (long)first + nrows) {
            /* (a row the band does not hold: white) */
            rgb[0] = rgb[1] = rgb[2] = 255;
            for (x = 0; x < sw; x++)
                out_hexrow(p, rgb, 3, &col);
            continue;
        }
        {
            DWORD off = (DWORD)(r - first) * stride;
            row = (const BYTE __far *)MK_FP(SELECTOROF(bits) + (WORD)((OFFSETOF(bits) + off) >> 16) * ahincr,
                                            (WORD)(OFFSETOF(bits) + off));
        }
        for (x = sx; x < sx + sw; x++) {
            dib_pixel(bi, row, x, pal, rgb);
            out_hexrow(p, rgb, 3, &col);
        }
    }
    out_str(p, "\n");
    return TRUE;
}

/**
 * @brief Draws a DIB's rows at their size (DDK SetDIBitsToDevice).
 * @param dev   the PDEVICE
 * @param x     the DIB's left on the page
 * @param y     the top of the whole DIB on the page
 * @param start the first row bits holds (from the bottom)
 * @param n     the rows bits holds
 * @param clip  the part to draw
 * @param dm    the DRAWMODE
 * @param bits  the rows
 * @param bmi   the BITMAPINFO (RGB colours)
 * @param conv  unused
 * @return the rows drawn
 */
WORD EXPORT SetDIBitsToDevice(LPVOID dev, short x, short y, WORD start, WORD n, LPRECT clip,
                              LPDRAWMODE dm, LPBYTE bits, LPBITMAPINFOHEADER bmi, LPVOID conv)
{
    LPPDEV p = (LPPDEV)dev;
    RECT r;
    (void)dm, (void)conv;
    if (IS_BITMAP(dev) || !clip)
        return 0;
    r = *clip;
    if (r.left < x)
        r.left = x;
    if (r.right > x + (short)bmi->biWidth)
        r.right = x + (short)bmi->biWidth;
    if (r.left >= r.right || r.top >= r.bottom)
        return n;
    if (!dib_image(p, r.left, r.top, r.right - r.left, r.bottom - r.top, r.left - x, r.top - y,
                   r.right - r.left, r.bottom - r.top, bits, start, n, bmi, 0))
        return 0;
    return n;
}

/**
 * @brief Draws a DIB's part scaled (DDK StretchDIBits): only drawn, never
 *        read (fGet).
 * @return the source rows; 0 when not drawn
 */
WORD EXPORT StretchDIBits(LPVOID dev, WORD get, short dx, short dy, short dw, short dh, short sx,
                          short sy, short sw, short sh, LPBYTE bits, LPBITMAPINFOHEADER bmi,
                          LPVOID conv, DWORD rop, LPVOID brush, LPDRAWMODE dm, LPRECT clip)
{
    LPPDEV p = (LPPDEV)dev;
    (void)conv, (void)brush, (void)dm;
    if (IS_BITMAP(dev) || get || (BYTE)(rop >> 16) != 0xCC)
        return 0;
    /* sy counts from the DIB's bottom line: the part's top row from the top */
    if (!dib_image(p, dx, dy, dw, dh, sx, (short)bmi->biHeight - sy - sh, sw, sh, bits, 0,
                   (WORD)bmi->biHeight, bmi, clip))
        return 0;
    return sh;
}
