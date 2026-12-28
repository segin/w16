/**
 * @file brute.c
 * @brief GDI's brute functions (GDI.201-215: dmBitBlt, dmOutput ...):
 *        drawing into memory bitmaps for drivers that cannot.
 *
 * A printer driver gets memory bitmaps as its device too (a DC that
 * CreateCompatibleDC made from a printer DC: lpDevice a PBITMAP, bmType 0)
 * and hands them to these, as the DDK has it. 3.1's GDI draws them with
 * code of its own; w16's display driver already draws into monochrome and
 * colour PBITMAPs, so each one here is the display driver's entry of the
 * same name, called with the same arguments. Physical objects for such a
 * bitmap are the display driver's too (dmRealizeObject, dmColorInfo).
 * Without a display driver each returns 0 (dmScanLR -1).
 */
#include "gdi.h"

/* the entries gdi.h has no type for, or one with other argument types */
typedef DWORD (__far __pascal *DRVSTRBLT)(LPVOID, short, short, RECT __far *, LPCSTR, short,
                                          LPVOID, DRAWMODE __far *, LPVOID);
typedef DWORD (__far __pascal *DRVTEXT)(LPVOID, short, short, RECT __far *, LPCSTR, short, LPVOID,
                                        DRAWMODE __far *, LPVOID, short __far *, RECT __far *,
                                        WORD);
typedef WORD (__far __pascal *DRVWIDTHS)(LPVOID, short __far *, WORD, WORD, LPVOID,
                                         DRAWMODE __far *, LPVOID);

/**
 * @brief Returns from a brute function with the display driver's answer.
 * @param type the entry's type
 * @param i    its DRV_* index
 * @param args the arguments, in parentheses
 * @param none the answer without a display driver, or without that entry
 */
#define BRUTE(type, i, args, none) \
    type fn = display ? (type)display->fn[i] : 0; \
    return fn ? fn args : (none)

/** @brief Blits into a memory bitmap: the display's BitBlt. @return its result */
WORD GDIAPI dmBitBlt(LPVOID dst, short dx, short dy, LPVOID src, short sx, short sy, short w,
                     short h, DWORD rop, LPVOID brush, DRAWMODE __far *dm)   /* GDI.201 */
{
    BRUTE(DRVBITBLT, DRV_BITBLT, (dst, dx, dy, src, sx, sy, w, h, rop, brush, dm), 0);
}

/** @brief A colour's physical colour for a memory bitmap. @return the display's ColorInfo */
DWORD GDIAPI dmColorInfo(LPVOID dev, DWORD c, DWORD __far *pc)       /* GDI.202 */
{
    BRUTE(DRVCOLORINFO, DRV_COLORINFO, (dev, c, pc), 0);
}

/** @brief Device fonts of a memory bitmap: none. @return 1 */
WORD GDIAPI dmEnumDFonts(LPVOID dev, LPCSTR face, FARPROC cb, LPVOID data) /* GDI.206 */
{
    (void)dev, (void)face, (void)cb, (void)data;
    return 1;
}

/** @brief Pens and brushes of a memory bitmap: the display's. @return its result */
WORD GDIAPI dmEnumObj(LPVOID dev, WORD style, FARPROC cb, LPVOID data)  /* GDI.207 */
{
    BRUTE(DRVENUMOBJ, DRV_ENUMOBJ, (dev, style, cb, data), 0);
}

/** @brief Draws figures into a memory bitmap: the display's Output. @return its result */
WORD GDIAPI dmOutput(LPVOID dev, WORD style, WORD n, POINT __far *pts, LPVOID pen, LPVOID brush,
                     DRAWMODE __far *dm, RECT __far *clip)                 /* GDI.208 */
{
    BRUTE(DRVOUTPUT, DRV_OUTPUT, (dev, style, n, pts, pen, brush, dm, clip), 0);
}

/** @brief Sets or reads a memory bitmap's pixel. @return the display's Pixel */
DWORD GDIAPI dmPixel(LPVOID dev, short x, short y, DWORD pc, DRAWMODE __far *dm) /* GDI.209 */
{
    BRUTE(DRVPIXEL, DRV_PIXEL, (dev, x, y, pc, dm), 0);
}

/**
 * @brief Realizes a pen, brush or font for a memory bitmap.
 * @return the display's RealizeObject (0 for fonts: GDI's own)
 */
DWORD GDIAPI dmRealizeObject(LPVOID dev, short style, LPVOID in, LPVOID out, LPVOID xf) /* GDI.210 */
{
    BRUTE(DRVREALIZE, DRV_REALIZEOBJECT, (dev, style, in, out, xf), 0);
}

/** @brief Text into a memory bitmap: the display's StrBlt. @return its result */
DWORD GDIAPI dmStrBlt(LPVOID dev, short x, short y, RECT __far *clip, LPCSTR s, short n,
                      LPVOID font, DRAWMODE __far *dm, LPVOID xf)        /* GDI.211 */
{
    BRUTE(DRVSTRBLT, DRV_STRBLT, (dev, x, y, clip, s, n, font, dm, xf), 0);
}

/** @brief Scans a memory bitmap's row for a colour. @return the display's ScanLR */
WORD GDIAPI dmScanLR(LPVOID dev, short x, short y, DWORD pc, WORD style)  /* GDI.212 */
{
    BRUTE(DRVSCANLR, DRV_SCANLR, (dev, x, y, pc, style), (WORD)-1);
}

/** @brief Text into a memory bitmap: the display's ExtTextOut. @return its result */
DWORD GDIAPI dmExtTextOut(LPVOID dev, short x, short y, RECT __far *clip, LPCSTR s, short n,
                          LPVOID font, DRAWMODE __far *dm, LPVOID xf, short __far *widths,
                          RECT __far *opaque, WORD opts)                   /* GDI.214 */
{
    BRUTE(DRVTEXT, DRV_EXTTEXTOUT, (dev, x, y, clip, s, n, font, dm, xf, widths, opaque, opts), 0);
}

/** @brief Characters' widths in a font of GDI's. @return the display's GetCharWidth */
WORD GDIAPI dmGetCharWidth(LPVOID dev, short __far *buf, WORD first, WORD last, LPVOID font,
                           DRAWMODE __far *dm, LPVOID xf)                   /* GDI.215 */
{
    BRUTE(DRVWIDTHS, DRV_GETCHARWIDTH, (dev, buf, first, last, font, dm, xf), 0);
}
