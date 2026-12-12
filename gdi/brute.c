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
 * Without a display driver each returns 0.
 */
#include "gdi.h"

/**
 * @brief The display driver's entry.
 * @param i its DRV_* index
 * @return the entry, or NULL
 */
static FARPROC disp(int i)
{
    return display ? display->fn[i] : 0;
}

/**
 * @brief Blits into a memory bitmap (GDI.201): the display's BitBlt.
 * @return its result
 */
WORD GDIAPI dmBitBlt(LPVOID dst, short dx, short dy, LPVOID src, short sx, short sy, short w,
                     short h, DWORD rop, LPVOID brush, DRAWMODE __far *dm)   /* GDI.201 */
{
    typedef WORD (__far __pascal *F)(LPVOID, short, short, LPVOID, short, short, short, short,
                                     DWORD, LPVOID, DRAWMODE __far *);
    F f = (F)disp(DRV_BITBLT);
    return f ? f(dst, dx, dy, src, sx, sy, w, h, rop, brush, dm) : 0;
}

/**
 * @brief A colour's physical colour for a memory bitmap (GDI.202).
 * @return the display's ColorInfo
 */
DWORD GDIAPI dmColorInfo(LPVOID dev, DWORD c, DWORD __far *pc)       /* GDI.202 */
{
    typedef DWORD (__far __pascal *F)(LPVOID, DWORD, DWORD __far *);
    F f = (F)disp(DRV_COLORINFO);
    return f ? f(dev, c, pc) : 0;
}

/**
 * @brief Device fonts of a memory bitmap: none (GDI.206).
 * @return 1
 */
WORD GDIAPI dmEnumDFonts(LPVOID dev, LPCSTR face, FARPROC cb, LPVOID data) /* GDI.206 */
{
    (void)dev, (void)face, (void)cb, (void)data;
    return 1;
}

/**
 * @brief Pens and brushes of a memory bitmap (GDI.207): the display's.
 * @return its result
 */
WORD GDIAPI dmEnumObj(LPVOID dev, WORD style, FARPROC cb, LPVOID data)  /* GDI.207 */
{
    typedef WORD (__far __pascal *F)(LPVOID, WORD, FARPROC, LPVOID);
    F f = (F)disp(DRV_ENUMOBJ);
    return f ? f(dev, style, cb, data) : 0;
}

/**
 * @brief Draws figures into a memory bitmap (GDI.208): the display's Output.
 * @return its result
 */
WORD GDIAPI dmOutput(LPVOID dev, WORD style, WORD n, POINT __far *pts, LPVOID pen, LPVOID brush,
                     DRAWMODE __far *dm, RECT __far *clip)                 /* GDI.208 */
{
    typedef WORD (__far __pascal *F)(LPVOID, WORD, WORD, POINT __far *, LPVOID, LPVOID,
                                     DRAWMODE __far *, RECT __far *);
    F f = (F)disp(DRV_OUTPUT);
    return f ? f(dev, style, n, pts, pen, brush, dm, clip) : 0;
}

/**
 * @brief Sets or reads a memory bitmap's pixel (GDI.209).
 * @return the display's Pixel
 */
DWORD GDIAPI dmPixel(LPVOID dev, short x, short y, DWORD pc, DRAWMODE __far *dm) /* GDI.209 */
{
    typedef DWORD (__far __pascal *F)(LPVOID, short, short, DWORD, DRAWMODE __far *);
    F f = (F)disp(DRV_PIXEL);
    return f ? f(dev, x, y, pc, dm) : 0;
}

/**
 * @brief Realizes a pen, brush or font for a memory bitmap (GDI.210).
 * @return the display's RealizeObject (0 for fonts: GDI's own)
 */
DWORD GDIAPI dmRealizeObject(LPVOID dev, short style, LPVOID in, LPVOID out, LPVOID xf) /* GDI.210 */
{
    typedef DWORD (__far __pascal *F)(LPVOID, short, LPVOID, LPVOID, LPVOID);
    F f = (F)disp(DRV_REALIZEOBJECT);
    return f ? f(dev, style, in, out, xf) : 0;
}

/**
 * @brief Text into a memory bitmap (GDI.211): the display's StrBlt.
 * @return its result
 */
DWORD GDIAPI dmStrBlt(LPVOID dev, short x, short y, RECT __far *clip, LPCSTR s, short n,
                      LPVOID font, DRAWMODE __far *dm, LPVOID xf)        /* GDI.211 */
{
    typedef DWORD (__far __pascal *F)(LPVOID, short, short, RECT __far *, LPCSTR, short, LPVOID,
                                      DRAWMODE __far *, LPVOID);
    F f = (F)disp(DRV_STRBLT);
    return f ? f(dev, x, y, clip, s, n, font, dm, xf) : 0;
}

/**
 * @brief Scans a memory bitmap's row for a colour (GDI.212).
 * @return the display's ScanLR
 */
WORD GDIAPI dmScanLR(LPVOID dev, short x, short y, DWORD pc, WORD style)  /* GDI.212 */
{
    typedef WORD (__far __pascal *F)(LPVOID, short, short, DWORD, WORD);
    F f = (F)disp(DRV_SCANLR);
    return f ? f(dev, x, y, pc, style) : (WORD)-1;
}

/**
 * @brief Text into a memory bitmap (GDI.214): the display's ExtTextOut.
 * @return its result
 */
DWORD GDIAPI dmExtTextOut(LPVOID dev, short x, short y, RECT __far *clip, LPCSTR s, short n,
                          LPVOID font, DRAWMODE __far *dm, LPVOID xf, short __far *widths,
                          RECT __far *opaque, WORD opts)                   /* GDI.214 */
{
    typedef DWORD (__far __pascal *F)(LPVOID, short, short, RECT __far *, LPCSTR, short, LPVOID,
                                      DRAWMODE __far *, LPVOID, short __far *, RECT __far *, WORD);
    F f = (F)disp(DRV_EXTTEXTOUT);
    return f ? f(dev, x, y, clip, s, n, font, dm, xf, widths, opaque, opts) : 0;
}

/**
 * @brief Characters' widths in a font of GDI's (GDI.215).
 * @return the display's GetCharWidth
 */
WORD GDIAPI dmGetCharWidth(LPVOID dev, short __far *buf, WORD first, WORD last, LPVOID font,
                           DRAWMODE __far *dm, LPVOID xf)                   /* GDI.215 */
{
    typedef WORD (__far __pascal *F)(LPVOID, short __far *, WORD, WORD, LPVOID, DRAWMODE __far *,
                                     LPVOID);
    F f = (F)disp(DRV_GETCHARWIDTH);
    return f ? f(dev, buf, first, last, font, dm, xf) : 0;
}
