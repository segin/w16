/**
 * @file gd18.c
 * @brief Probe GD18: GDI's objects, DCs, mapping, regions, bitmaps, DIBs,
 *        palettes and drawing at their edges (ARCHITECTURE.md 11.17): what
 *        each call returns for good, odd and wrong arguments and what it
 *        leaves behind. Everything is a documented call, or one USER makes,
 *        by ordinal.
 *
 * Run as the shell of Windows 3.1 with Microsoft's GDI or w16's
 * (tests/gdiheap.sh -p build/dos/GD18.EXE [-r]); tools/gdspec.py compares
 * the log with Windows 3.1's (tests/gdi/gd18ref.txt; GD18A.EXE, the same
 * program marked as made for 3.1, gd18aref.txt: some calls depend on the
 * version a program was made for). The boot-test case gdispec runs both.
 * Left out, for Windows 3.1 does not come back from them (seen with parts
 * run alone, gdspec.h): SetTextJustification with a count of 0 and an extra
 * that is not 0, LPtoDP of 0 points, CreateBitmap with no planes or no bits
 * a pixel, a DIB with an unknown biCompression, CreatePolygonRgn with a
 * fill mode of 0 and CreatePolyPolygonRgn of an unclosed hole, TextOut to an
 * information context, GetPaletteEntries of 0 entries.
 */
#include <windows.h>
#define GDSPEC_REGIONS
#include "gdspec.h"

extern WORD __cdecl __far get_ahincr(void);
extern int FAR PASCAL SetRelAbs(HDC, int);
extern int FAR PASCAL GetRelAbs(HDC);

typedef WORD (FAR PASCAL *PRECTINRGN)(HRGN, const RECT FAR *);
typedef WORD (FAR PASCAL *PWW)(WORD, WORD);
typedef WORD (FAR PASCAL *PW)(WORD);

/* ---- objects ---- */

/** @brief Object types, private flags and what deleting returns. */
static void sec_objects(void)
{
    PWW priv = (PWW)ORD(463), owner = (PWW)ORD(461);
    HDC dc = CreateCompatibleDC(NULL), ic, md;
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(1, 2, 3)), pold;
    HBRUSH br = CreateSolidBrush(RGB(4, 5, 6)), bold;
    HFONT fn = CreateFont(-11, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "MS Sans Serif"), fold;
    HRGN rgn = CreateRectRgn(1, 2, 3, 4);
    HBITMAP bm = CreateBitmap(8, 8, 1, 1, NULL), bmold;
    struct { WORD v, n; PALETTEENTRY e[2]; } lp = { 0x300, 2, { { 1, 2, 3, 0 }, { 4, 5, 6, 0 } } };
    HPALETTE pal = CreatePalette((LOGPALETTE FAR *)&lp);
    HANDLE h;
    sec("type");
    O(IsGDIObject(0));
    O(IsGDIObject(pen));
    O(IsGDIObject(br));
    O(IsGDIObject(fn));
    O(IsGDIObject(pal));
    O(IsGDIObject(bm));
    O(IsGDIObject(rgn));
    O(IsGDIObject(dc));
    ic = CreateIC("DISPLAY", NULL, NULL, NULL);
    O(IsGDIObject(ic));
    md = CreateMetaFile(NULL);
    O(IsGDIObject(md));
    h = CloseMetaFile(md);
    O(IsGDIObject(h));
    DeleteMetaFile(h);
    O(IsGDIObject(GetStockObject(BLACK_PEN)));
    O(IsGDIObject(0x1234));
    O(IsGDIObject(0xFFFF));
    O(IsGDIObject(3));

    sec("sel");
    pold = SelectObject(dc, pen);
    O(pold == GetStockObject(BLACK_PEN));
    bold = SelectObject(dc, br);
    O(bold == GetStockObject(WHITE_BRUSH));
    fold = SelectObject(dc, fn);
    O(fold == GetStockObject(SYSTEM_FONT));
    O(SelectObject(dc, pal));
    O(SelectObject(dc, rgn));
    O(SelectObject(dc, 0));
    O(SelectObject(0, pen));
    O(SelectObject(dc, dc));
    bmold = SelectObject(dc, bm);
    O(bmold != 0);
    O(SelectObject(hscr, bm));
    {
        HDC d2 = CreateCompatibleDC(NULL);
        O(SelectObject(d2, bm));                /* selected in dc already */
        O(SelectObject(d2, bmold) == bmold);    /* the DC's own first bitmap */
        O(SelectObject(d2, bmold) == bmold);
        O(SelectObject(dc, bm) == bm);
        O(DeleteObject(bm));                    /* selected */
        O(DeleteObject(bmold));                 /* the 1 x 1 bitmap */
        O(IsGDIObject(bmold));
        DeleteDC(d2);
    }

    sec("del");
    O(DeleteObject(0));
    O(DeleteObject(0x1234));
    O(DeleteObject(GetStockObject(WHITE_BRUSH)));
    O(DeleteObject(GetStockObject(BLACK_PEN)));
    O(DeleteObject(GetStockObject(SYSTEM_FONT)));
    O(DeleteObject(GetStockObject(DEFAULT_PALETTE)));
    O(DeleteObject(dc));
    O(DeleteObject(ic));
    O(IsGDIObject(dc));
    O(priv(rgn, TRUE));
    O(priv(rgn, TRUE));
    O(IsGDIObject(rgn));
    O(DeleteObject(rgn));
    O(IsGDIObject(rgn));
    O(priv(rgn, FALSE));
    O(priv(rgn, FALSE));
    O(DeleteObject(rgn));
    O(IsGDIObject(rgn));
    O(priv(0, TRUE));
    O(priv(GetStockObject(BLACK_PEN), FALSE));
    O(owner(pen, 0) == pen);
    /* selected pen, brush, font */
    O(DeleteObject(pen));
    O(IsGDIObject(pen));
    O(DeleteObject(br));
    O(IsGDIObject(br));
    O(DeleteObject(fn));
    O(IsGDIObject(fn));
    O(SelectObject(dc, pold) != 0);
    O(SelectObject(dc, bold) != 0);
    O(SelectObject(dc, fold) != 0);
    O(SelectObject(dc, bmold) == bm);
    O(DeleteObject(bm));
    O(DeleteObject(bm));
    O(DeleteObject(pal));
    O(DeleteDC(ic));
    O(DeleteDC(dc));
    O(DeleteDC(dc));
    O(DeleteDC(0));

    sec("stock");
    O(GetStockObject(9));
    O(GetStockObject(16) != 0);
    O(GetStockObject(17));
    O(GetStockObject(18));
    O(GetStockObject(100));
    O(GetStockObject(-1));
}

/** @brief GetObject's counts and contents. */
static void sec_getobject(void)
{
    static BYTE b[80];
    LOGPEN lpn;
    LOGBRUSH lb;
    LOGFONT lf;
    HPEN pen = CreatePen(PS_DASH, 3, 0x12030405L), p2;
    HBRUSH br = CreateHatchBrush(HS_CROSS, 0x12030405L), b2;
    HFONT fn = CreateFont(-11, 1, 2, 3, 400, 1, 2, 3, 4, 5, 6, 7, 8, "Zapf");
    HRGN rgn = CreateRectRgn(1, 2, 3, 4);
    HPALETTE pal = GetStockObject(DEFAULT_PALETTE);
    int i;
    sec("get");
#define GO(h, n) (fill(b, 0x55, sizeof b), O(GetObject(h, n, b)), o_word("bytes", hash(b, sizeof b)))
    GO(pen, 10);
    GO(pen, 4);
    GO(pen, 20);
    GO(pen, 0);
    GO(br, 8);
    GO(br, 12);
    GO(br, 5);
    GO(fn, 50);
    GO(fn, 18);
    GO(fn, 23);
    GO(fn, 30);
    GO(fn, 60);
    GO(pal, 2);
    GO(pal, 4);
    GO(pal, 1);
    GO(rgn, 20);
    GO(hscr, 20);
    GO(0, 20);
    O(GetObject(pen, 0, NULL));
    O(GetObject(fn, 0, NULL));
    O(GetObject(pal, 0, NULL));
    GetObject(pen, 10, &lpn);
    O(lpn.lopnStyle);
    O(lpn.lopnWidth.x);
    O(lpn.lopnWidth.y);
    L(lpn.lopnColor);
    GetObject(br, 8, &lb);
    O(lb.lbStyle);
    L(lb.lbColor);
    O(lb.lbHatch);
    DeleteObject(pen);
    DeleteObject(br);
    DeleteObject(fn);
    DeleteObject(rgn);
    /* what the makers take */
    for (i = -1; i <= 9; i++) {
        p2 = CreatePen(i, -2, 0);
        O(p2 != 0);
        if (p2) {
            GetObject(p2, 10, &lpn);
            O(lpn.lopnStyle);
            O(lpn.lopnWidth.x);
            DeleteObject(p2);
        }
    }
    for (i = -1; i <= 7; i++) {
        if (i == 5)                     /* (3.1 makes one of a DIB that is not there) */
            continue;
        lb.lbStyle = i;
        lb.lbColor = 0;
        lb.lbHatch = 0;
        b2 = CreateBrushIndirect(&lb);
        O(b2 != 0);
        if (b2) {
            GetObject(b2, 8, &lb);
            O(lb.lbStyle);
            DeleteObject(b2);
        }
    }
    for (i = -1; i <= 7; i++) {
        b2 = CreateHatchBrush(i, 0);
        O(b2 != 0);
        if (b2) {
            GetObject(b2, 8, &lb);
            O(lb.lbHatch);
            DeleteObject(b2);
        }
    }
    b2 = CreatePatternBrush(0);
    O(b2);
    /* the stock objects' own */
    for (i = 10; i <= 16; i++) {
        if (i == 15)
            continue;
        fill(&lf, 0, sizeof lf);
        O(GetObject(GetStockObject(i), sizeof lf, &lf));
        O(lf.lfHeight);
        O(lf.lfWidth);
        O(lf.lfWeight);
        O(*(WORD *)&lf.lfItalic);
        O(*(WORD *)&lf.lfStrikeOut);
        O(*(WORD *)&lf.lfOutPrecision);
        O(*(WORD *)&lf.lfQuality);
        o_word(lf.lfFaceName, shash(lf.lfFaceName));
    }
    {
        PALETTEENTRY e[20];
        O(GetPaletteEntries(pal, 0, 20, e));
        for (i = 0; i < 20; i++)
            L(*(DWORD *)&e[i]);
    }
    for (i = 0; i <= 8; i++) {
        if (i < 6) {
            GetObject(GetStockObject(i), 8, &lb);
            O(lb.lbStyle);
            L(lb.lbColor);
        } else {
            GetObject(GetStockObject(i), 10, &lpn);
            O(lpn.lopnStyle);
            O(lpn.lopnWidth.x);
            L(lpn.lopnColor);
        }
    }
}

/** @brief UnrealizeObject's answers. */
static void sec_unrealize(void)
{
    HBRUSH br = CreateSolidBrush(0);
    HPEN pen = CreatePen(0, 1, 0);
    HFONT fn = CreateFont(-11, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "MS Sans Serif");
    HRGN rgn = CreateRectRgn(1, 2, 3, 4);
    HBITMAP bm = CreateBitmap(8, 8, 1, 1, NULL);
    struct { WORD v, n; PALETTEENTRY e[2]; } lp = { 0x300, 2, { { 1, 2, 3, 0 }, { 4, 5, 6, 0 } } };
    HPALETTE pal = CreatePalette((LOGPALETTE FAR *)&lp);
    sec("unreal");
    O(UnrealizeObject(0));
    O(UnrealizeObject(br) != 0);
    O(UnrealizeObject(GetStockObject(WHITE_BRUSH)));
    O(UnrealizeObject(pen));
    O(UnrealizeObject(GetStockObject(BLACK_PEN)));
    O(UnrealizeObject(fn));
    O(UnrealizeObject(rgn));
    O(UnrealizeObject(bm));
    O(UnrealizeObject(pal));
    O(UnrealizeObject(GetStockObject(DEFAULT_PALETTE)));
    DeleteObject(br);
    DeleteObject(pen);
    DeleteObject(fn);
    DeleteObject(rgn);
    DeleteObject(bm);
    DeleteObject(pal);
}

/* ---- DC attributes ---- */

/** @brief The attribute calls' ranges and answers. */
static void sec_attr(void)
{
    HDC dc = CreateCompatibleDC(NULL);
    int i;
    sec("attr");
    for (i = 0; i <= 5; i++) {
        O(SetBkMode(dc, i));
        O(GetBkMode(dc));
    }
    O(SetBkMode(dc, OPAQUE));
    O(SetBkMode(dc, -1));
    for (i = 0; i <= 17; i++)
        O(SetROP2(dc, i));
    O(GetROP2(dc));
    for (i = 0; i <= 4; i++)
        O(SetPolyFillMode(dc, i));
    O(GetPolyFillMode(dc));
    for (i = 0; i <= 5; i++)
        O(SetStretchBltMode(dc, i));
    O(GetStretchBltMode(dc));
    for (i = 0; i <= 4; i++)
        O(SetRelAbs(dc, i));
    O(GetRelAbs(dc));
    O(SetTextAlign(dc, 0x1F));
    O(SetTextAlign(dc, 0x20));
    O(GetTextAlign(dc));
    O(SetTextAlign(dc, 0xFFFF));
    O(GetTextAlign(dc));
    O(SetTextAlign(dc, 4));
    O(GetTextAlign(dc));
    O(SetTextAlign(dc, 0));
    O(SetTextCharacterExtra(dc, -3));
    O(SetTextCharacterExtra(dc, 0));
    O(GetTextCharacterExtra(dc));
    O(SetTextJustification(dc, 0, 0));
    L(SetBkColor(dc, 0x05112233L));
    L(GetBkColor(dc));
    L(SetBkColor(dc, 0x01000007L));
    L(GetBkColor(dc));
    L(SetTextColor(dc, 0x02112233L));
    L(GetTextColor(dc));
    L(SetTextColor(dc, 0xFF112233L));
    L(GetTextColor(dc));
    L(SetBrushOrg(dc, 3, 9));
    L(SetBrushOrg(dc, -3, 0));
    L(GetBrushOrg(dc));
    L(MoveTo(dc, 5, 6));
    L(MoveTo(dc, -7, 8));
    L(GetCurrentPosition(dc));
    O(SetBkMode(0, 1));
    O(SetROP2(0, 1));
    O(SetTextAlign(0, 0));
    for (i = 0; i <= 0x6E; i += 2)
        if (i != 0x2C && i != 0x2E)
            O(GetDeviceCaps(dc, i));
    O(GetDeviceCaps(dc, 1));
    O(GetDeviceCaps(dc, 9));
    O(GetDeviceCaps(dc, 0x70));
    O(GetDeviceCaps(dc, 0x200));
    O(GetDeviceCaps(dc, -2));
    DeleteDC(dc);
}

/** @brief SaveDC and RestoreDC: levels, 0 and too deep. */
static void sec_save(void)
{
    HDC dc = CreateCompatibleDC(NULL);
    sec("save");
    O(RestoreDC(dc, 0));
    O(RestoreDC(dc, 1));
    O(RestoreDC(dc, -1));
    O(RestoreDC(dc, 2));
    SetROP2(dc, 1);
    O(SaveDC(dc));
    SetROP2(dc, 2);
    O(SaveDC(dc));
    SetROP2(dc, 3);
    O(SaveDC(dc));
    SetROP2(dc, 4);
    O(RestoreDC(dc, 4));
    O(RestoreDC(dc, 5));
    O(RestoreDC(dc, -4));
    O(RestoreDC(dc, -5));
    O(GetROP2(dc));
    O(RestoreDC(dc, 3));
    O(GetROP2(dc));
    O(RestoreDC(dc, -2));
    O(GetROP2(dc));
    O(SaveDC(dc));
    SetROP2(dc, 5);
    O(SaveDC(dc));
    SetROP2(dc, 6);
    O(SaveDC(dc));
    O(RestoreDC(dc, 0));
    O(GetROP2(dc));
    O(SaveDC(dc));
    O(RestoreDC(dc, 1));
    O(GetROP2(dc));
    O(RestoreDC(dc, 1));
    O(RestoreDC(dc, -1));
    O(SaveDC(dc));
    O(RestoreDC(dc, -32768));
    O(RestoreDC(dc, 32767));
    O(SaveDC(0));
    O(RestoreDC(0, 1));
    DeleteDC(dc);
}

/** @brief What SaveDC keeps and RestoreDC brings back, one by one. */
static void sec_savewhat(void)
{
    HDC dc;
    HRGN r = CreateRectRgn(1, 1, 5, 5);
    HBITMAP bm = CreateBitmap(16, 16, 1, 1, NULL), bm2 = CreateBitmap(20, 20, 1, 1, NULL), old;
    RECT rc;
    dc = CreateCompatibleDC(NULL);
    old = SelectObject(dc, bm);
    sec("saved");
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExt(dc, 7, 8);
    SetViewportExt(dc, 9, 10);
    SetWindowOrg(dc, 1, 2);
    SetViewportOrg(dc, 3, 4);
    SetTextAlign(dc, 6);
    SetTextCharacterExtra(dc, 2);
    SetMapperFlags(dc, 1);
    SetBrushOrg(dc, 3, 5);
    MoveTo(dc, 11, 12);
    SelectClipRgn(dc, r);
    O(SaveDC(dc));
    SetMapMode(dc, MM_TEXT);
    SetWindowOrg(dc, 0, 0);
    SetViewportOrg(dc, 0, 0);
    SetTextAlign(dc, 0);
    SetTextCharacterExtra(dc, 0);
    SetMapperFlags(dc, 0);
    SetBrushOrg(dc, 0, 0);
    MoveTo(dc, 0, 0);
    SelectClipRgn(dc, NULL);
    O(SelectObject(dc, bm2) == bm);
    O(RestoreDC(dc, -1));
    O(GetMapMode(dc));
    L(GetWindowExt(dc));
    L(GetViewportExt(dc));
    L(GetWindowOrg(dc));
    L(GetViewportOrg(dc));
    O(GetTextAlign(dc));
    O(GetTextCharacterExtra(dc));
    L(SetMapperFlags(dc, 0));
    L(GetBrushOrg(dc));
    L(GetCurrentPosition(dc));
    SetMapMode(dc, MM_TEXT);
    SetWindowOrg(dc, 0, 0);
    SetViewportOrg(dc, 0, 0);
    O(GetClipBox(dc, &rc));
    o_rect("clip box", &rc);
    O(SelectObject(dc, old) == bm);
    DeleteDC(dc);
    DeleteObject(bm);
    DeleteObject(bm2);
    DeleteObject(r);
}

/* ---- mapping ---- */

/** @brief Logs LPtoDP and DPtoLP of a point. */
static void map(HDC dc, int x, int y)
{
    POINT p;
    p.x = x;
    p.y = y;
    O(LPtoDP(dc, &p, 1));
    O(p.x);
    O(p.y);
    p.x = x;
    p.y = y;
    DPtoLP(dc, &p, 1);
    O(p.x);
    O(p.y);
}

/** @brief The mapping modes, their extents, rounding and overflow. */
static void sec_map(void)
{
    static const int e[][4] = {         /* window, viewport extents */
        { 2, 2, 1, 1 }, { 2, -2, 1, 1 }, { 3, 3, 1, 2 }, { 1, 1, 2, 3 },
        { 7, -7, 3, 3 }, { -3, 5, 4, -2 }, { 254, 1440, 96, -96 },
        { 1, 1, 100, 300 }, { 32767, 32767, 1, 1 }, { 1000, 1000, 640, -480 }
    };
    static const int v[] = { 0, 1, -1, 2, 3, -3, 5, -5, 10, 101, -101, 999, 20000, -20000, 32767, -32768 };
    HDC dc = CreateCompatibleDC(NULL);
    POINT p[3];
    int i, k;
    sec("map");
    for (i = 0; i <= 9; i++) {
        O(SetMapMode(dc, i));
        O(GetMapMode(dc));
        L(GetWindowExt(dc));
        L(GetViewportExt(dc));
    }
    O(SetMapMode(dc, -1));
    SetMapMode(dc, MM_TEXT);
    L(SetWindowExt(dc, 5, 5));
    L(SetViewportExt(dc, 5, 5));
    L(ScaleWindowExt(dc, 2, 1, 2, 1));
    L(GetWindowExt(dc));
    SetMapMode(dc, MM_LOENGLISH);
    L(SetWindowExt(dc, 5, 5));
    L(GetWindowExt(dc));
    for (i = 2; i <= 6; i++) {
        SetMapMode(dc, i);
        map(dc, 100, 100);
        map(dc, 1, -1);
        map(dc, 3333, -3333);
        map(dc, 32767, 32767);
    }
    SetMapMode(dc, MM_ANISOTROPIC);
    sec("mapx");
    for (k = 0; k < sizeof e / sizeof e[0]; k++) {
        L(SetWindowExt(dc, e[k][0], e[k][1]));
        L(SetViewportExt(dc, e[k][2], e[k][3]));
        for (i = 0; i < sizeof v / sizeof v[0]; i++)
            map(dc, v[i], v[i]);
    }
    sec("mapo");
    SetWindowExt(dc, 3, 3);
    SetViewportExt(dc, 2, 2);
    SetWindowOrg(dc, 30000, -30000);
    map(dc, -30000, 30000);
    map(dc, 30001, -29999);
    SetViewportOrg(dc, 30000, -30000);
    map(dc, -30000, 30000);
    map(dc, 30001, -29999);
    L(OffsetWindowOrg(dc, 10000, -10000));
    L(GetWindowOrg(dc));
    L(OffsetViewportOrg(dc, -10, 10));
    L(GetViewportOrg(dc));
    SetMapMode(dc, MM_TEXT);
    map(dc, -30000, 30000);
    SetWindowOrg(dc, 5, 6);
    SetViewportOrg(dc, 7, 9);
    p[0].x = 1; p[0].y = 2; p[1].x = 3; p[1].y = 4; p[2].x = 5; p[2].y = 6;
    O(LPtoDP(dc, p, 2));
    O(p[1].x);
    O(p[1].y);
    O(p[2].x);
    O(LPtoDP(0, p, 1));
    O(DPtoLP(0, p, 1));
    /* extents of 0, scaling over the limit and to nothing */
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowExt(dc, 100, 100);
    SetViewportExt(dc, 100, 100);
    L(SetWindowExt(dc, 0, 5));
    L(GetWindowExt(dc));
    L(SetViewportExt(dc, 5, 0));
    L(GetViewportExt(dc));
    L(ScaleWindowExt(dc, 1000, 1, -1000, 1));
    L(GetWindowExt(dc));
    SetWindowExt(dc, 100, 100);
    L(ScaleWindowExt(dc, -5, 3, 7, -2));
    L(GetWindowExt(dc));
    SetWindowExt(dc, 100, 100);
    L(ScaleWindowExt(dc, -1, 0, 1, 1));
    L(GetWindowExt(dc));
    /* isotropic: rounding of the fitted extent */
    SetMapMode(dc, MM_ISOTROPIC);
    L(GetWindowExt(dc));
    L(GetViewportExt(dc));
    for (i = 1; i < 12; i++) {
        SetWindowExt(dc, 7, 11);
        SetViewportExt(dc, i * 5, 40);
        L(GetViewportExt(dc));
        SetViewportExt(dc, 300, i * 9);
        SetWindowExt(dc, 13 * i, -9);
        L(GetViewportExt(dc));
        L(GetWindowExt(dc));
    }
    DeleteDC(dc);
}

/* ---- regions ---- */

/** @brief Rectangle regions, inverted and empty ones, and combining. */
static void sec_region(void)
{
    static const int r[][4] = {
        { 2, 3, 10, 12 }, { 10, 3, 2, 12 }, { 2, 12, 10, 3 }, { 10, 12, 2, 3 },
        { 2, 5, 10, 5 }, { 5, 2, 5, 10 }, { 0, 0, 0, 0 }, { 7, 7, 7, 7 }
    };
    HRGN a, b, c;
    int i;
    sec("rect");
    for (i = 0; i < sizeof r / sizeof r[0]; i++) {
        a = CreateRectRgn(r[i][0], r[i][1], r[i][2], r[i][3]);
        O(a != 0);
        rgnpic("CreateRectRgn", a, 16);
        b = CreateRectRgn(0, 0, 0, 0);
        O(EqualRgn(a, b));
        c = CreateRectRgn(0, 0, 1, 1);
        O(CombineRgn(c, a, 0, RGN_COPY));
        rgnpic("RGN_COPY", c, 16);
        O(EqualRgn(a, c));
        SetRectRgn(b, 4, 4, 14, 14);
        O(CombineRgn(c, a, b, RGN_AND));
        rgnpic("RGN_AND", c, 16);
        O(CombineRgn(c, a, b, RGN_OR));
        rgnpic("RGN_OR", c, 16);
        O(CombineRgn(c, a, b, RGN_XOR));
        rgnpic("RGN_XOR", c, 16);
        O(CombineRgn(c, b, a, RGN_DIFF));
        rgnpic("RGN_DIFF", c, 16);
        SetRectRgn(b, r[i][0], r[i][1], r[i][2], r[i][3]);
        rgnpic("SetRectRgn", b, 16);
        O(EqualRgn(a, b));
        O(OffsetRgn(a, 1, 1));
        O(OffsetRgn(a, 0, 0));
        DeleteObject(a);
        DeleteObject(b);
        DeleteObject(c);
    }
    sec("comb");
    a = CreateRectRgn(0, 0, 10, 10);
    b = CreateRectRgn(5, 5, 15, 15);
    c = CreateRectRgn(0, 0, 0, 0);
    O(CombineRgn(c, a, b, 0));
    O(CombineRgn(c, a, b, 6));
    O(CombineRgn(c, a, 0, RGN_AND));
    O(CombineRgn(c, 0, a, RGN_COPY));
    O(CombineRgn(0, a, b, RGN_OR));
    O(CombineRgn(a, a, b, RGN_XOR));
    rgnpic("a xor b", a, 16);
    O(CombineRgn(a, a, a, RGN_DIFF));
    O(EqualRgn(a, 0));
    O(EqualRgn(0, 0));
    O(GetRgnBox(0, NULL));
    O(OffsetRgn(0, 1, 1));
    O(PtInRegion(0, 1, 1));
    DeleteObject(a);
    DeleteObject(b);
    DeleteObject(c);
}

/** @brief RectInRegion and RectVisible, both exports of each. */
static void sec_rectin(void)
{
    static const int r[][4] = {
        { 20, 10, 30, 20 }, { 0, 10, 10, 20 }, { 0, 10, 9, 20 }, { 12, 0, 14, 10 }, { 12, 0, 14, 9 },
        { 12, 20, 14, 30 }, { 21, 10, 30, 20 }, { 30, 20, 20, 10 }, { 10, 20, 0, 10 },
        { 12, 12, 12, 12 }, { 10, 10, 10, 10 }, { 9, 9, 9, 9 }, { 20, 20, 20, 20 }, { 12, 12, 13, 13 }
    };
    PRECTINRGN f181 = (PRECTINRGN)ORD(181), f466 = (PRECTINRGN)ORD(466);
    PRECTINRGN f104 = (PRECTINRGN)ORD(104), f465 = (PRECTINRGN)ORD(465);
    HRGN a = CreateRectRgn(10, 10, 20, 20), n = CreateRectRgn(0, 0, 0, 0);
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateBitmap(40, 40, 1, 1, NULL), old = SelectObject(dc, bm);
    RECT rc;
    int i;
    sec("rectin");
    SelectClipRgn(dc, a);
    for (i = 0; i < sizeof r / sizeof r[0]; i++) {
        SetRect(&rc, r[i][0], r[i][1], r[i][2], r[i][3]);
        O(f181(a, &rc));
        O(f466(a, &rc));
        O(f104(dc, &rc));
        O(f465(dc, &rc));
        O(rc.left == r[i][0] && rc.right == r[i][2]);
        O(f181(n, &rc));
        O(f466(n, &rc));
    }
    O(f181(0, &rc));
    O(PtVisible(dc, 10, 10));
    O(PtVisible(dc, 20, 10));
    O(PtInRegion(a, 19, 19));
    O(PtInRegion(a, 20, 19));
    O(EqualRgn(a, a));
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(bm);
    DeleteObject(a);
    DeleteObject(n);
}

/** @brief Regions of shapes, row by row. */
static void sec_shapergn(void)
{
    static const int e[][4] = {
        { 0, 0, 7, 5 }, { 0, 0, 8, 8 }, { 0, 0, 9, 9 }, { 2, 3, 22, 23 }, { 0, 0, 60, 30 },
        { 0, 0, 61, 41 }, { 0, 0, 1, 1 }, { 0, 0, 2, 2 }, { 0, 0, 3, 3 }, { 0, 0, 3, 30 },
        { 22, 23, 2, 3 }, { 0, 0, 33, 60 }
    };
    static const int q[][2] = { { 0, 0 }, { 5, 0 }, { 0, 5 }, { 6, 6 }, { 7, 9 }, { 40, 40 }, { -6, -6 }, { 12, 20 } };
    static POINT star[5] = { { 20, 0 }, { 32, 38 }, { 0, 14 }, { 40, 14 }, { 8, 38 } };
    static POINT two[8] = { { 2, 2 }, { 30, 2 }, { 30, 30 }, { 2, 30 }, { 10, 10 }, { 40, 10 }, { 40, 40 }, { 10, 40 } };
    static POINT hole[10] = { { 2, 2 }, { 30, 2 }, { 30, 30 }, { 2, 30 }, { 2, 2 },
                              { 10, 10 }, { 10, 20 }, { 20, 20 }, { 20, 10 }, { 10, 10 } };
    static int cnt5[2] = { 5, 5 };
    static int cnt[2] = { 4, 4 };
    HRGN a;
    int i;
    sec("ellrgn");
    for (i = 0; i < sizeof e / sizeof e[0]; i++) {
        a = CreateEllipticRgn(e[i][0], e[i][1], e[i][2], e[i][3]);
        O(a != 0);
        if (a)
            rgnpic("CreateEllipticRgn", a, 64);
        DeleteObject(a);
    }
    sec("rrrgn");
    for (i = 0; i < sizeof q / sizeof q[0]; i++) {
        a = CreateRoundRectRgn(2, 3, 32, 23, q[i][0], q[i][1]);
        O(a != 0);
        if (a)
            rgnpic("CreateRoundRectRgn", a, 40);
        DeleteObject(a);
    }
    a = CreateRoundRectRgn(32, 23, 2, 3, 6, 6);
    O(a != 0);
    if (a)
        rgnpic("CreateRoundRectRgn inverted", a, 40);
    DeleteObject(a);
    sec("polyrgn");
    for (i = 0; i <= 3; i++) {          /* (3.1 ends with 0 for some shapes) */
        a = CreatePolygonRgn(star, 5, i);
        O(a != 0);
        if (a)
            rgnpic("CreatePolygonRgn", a, 48);
        DeleteObject(a);
        if (!i || i > 2)
            continue;
        a = CreatePolyPolygonRgn(two, cnt, 2, i);
        O(a != 0);
        if (a)
            rgnpic("CreatePolyPolygonRgn", a, 48);
        DeleteObject(a);
        a = CreatePolyPolygonRgn(hole, cnt5, 2, i);
        O(a != 0);
        if (a)
            rgnpic("CreatePolyPolygonRgn hole", a, 48);
        DeleteObject(a);
    }
    for (i = 0; i <= 3; i++) {
        a = CreatePolygonRgn(star, i, ALTERNATE);
        O(a != 0);
        if (a)
            rgnpic("CreatePolygonRgn of i", a, 48);
        DeleteObject(a);
    }
}

/** @brief Clipping calls' answers and what they leave, also scaled. */
static void sec_clip(void)
{
    HRGN a, b;
    RECT rc;
    int i;
    sec("clip");
    mono(48, 48);
    a = CreateRectRgn(4, 4, 20, 20);
    b = CreateRectRgn(10, 10, 30, 30);
    CombineRgn(a, a, b, RGN_XOR);
    O(SelectClipRgn(mdc, a));
    PatBlt(mdc, 0, 0, 48, 48, BLACKNESS);
    pic("complex clip");
    O(OffsetClipRgn(mdc, 2, 1));
    O(ExcludeClipRect(mdc, 12, 12, 8, 8));
    O(IntersectClipRect(mdc, 28, 28, 0, 0));
    SelectObject(mdc, GetStockObject(WHITE_BRUSH));
    PatBlt(mdc, 0, 0, 48, 48, DSTINVERT);
    pic("after");
    O(GetClipBox(mdc, &rc));
    o_rect("box", &rc);
    O(SelectClipRgn(mdc, NULL));
    O(ExcludeClipRect(mdc, 5, 5, 5, 9));
    O(IntersectClipRect(mdc, 5, 5, 5, 9));
    O(GetClipBox(mdc, &rc));
    o_rect("empty box", &rc);
    O(SelectClipRgn(mdc, 0x1234));
    O(SelectClipRgn(mdc, NULL));
    /* 2:1 with a window origin: which coordinates each call takes */
    white();
    SetMapMode(mdc, MM_ANISOTROPIC);
    SetWindowExt(mdc, 1, 1);
    SetViewportExt(mdc, 2, 2);
    SetViewportOrg(mdc, 3, 1);
    O(SelectClipRgn(mdc, a));
    O(GetClipBox(mdc, &rc));
    o_rect("2:1 box", &rc);
    O(OffsetClipRgn(mdc, 3, 2));
    O(GetClipBox(mdc, &rc));
    o_rect("2:1 offset box", &rc);
    SelectClipRgn(mdc, NULL);
    SelectObject(mdc, GetStockObject(BLACK_BRUSH));
    O(PaintRgn(mdc, a));
    pic("2:1 PaintRgn");
    white();
    O(FillRgn(mdc, a, GetStockObject(BLACK_BRUSH)));
    pic("2:1 FillRgn");
    white();
    O(InvertRgn(mdc, a));
    pic("2:1 InvertRgn");
    white();
    O(FrameRgn(mdc, a, GetStockObject(BLACK_BRUSH), 2, 1));
    pic("2:1 FrameRgn");
    SetViewportOrg(mdc, 0, 0);
    SetMapMode(mdc, MM_TEXT);
    for (i = 0; i < 6; i++) {
        static const int f[][2] = { { 1, 1 }, { 2, 3 }, { 0, 2 }, { 2, 0 }, { -2, -1 }, { 20, 20 } };
        white();
        O(FrameRgn(mdc, a, GetStockObject(BLACK_BRUSH), f[i][0], f[i][1]));
        pic("FrameRgn");
    }
    DeleteObject(b);
    b = CreateEllipticRgn(3, 3, 43, 35);
    white();
    O(FrameRgn(mdc, b, GetStockObject(BLACK_BRUSH), 3, 2));
    pic("FrameRgn ellipse");
    SetRectRgn(b, 0, 0, 0, 0);
    O(PaintRgn(mdc, b));
    O(FillRgn(mdc, b, GetStockObject(BLACK_BRUSH)));
    O(FrameRgn(mdc, b, GetStockObject(BLACK_BRUSH), 1, 1));
    O(InvertRgn(mdc, b));
    O(FillRgn(mdc, a, 0));
    O(FillRgn(mdc, 0, GetStockObject(BLACK_BRUSH)));
    O(PaintRgn(mdc, 0));
    DeleteObject(a);
    DeleteObject(b);
    mono_free();
}

/* ---- bitmaps ---- */

/** @brief Bitmap creation's edges and the raw bits' order. */
static void sec_bitmap(void)
{
    static const int t[][4] = {
        { 0, 0, 1, 1 }, { 0, 5, 1, 1 }, { 5, 0, 4, 1 }, 
        { 5, 5, 1, 4 }, { 5, 5, 1, 8 }, { 5, 5, 3, 1 }, { 5, 5, 1, 24 }, { 5, 5, 1, 3 }, { 17, 2, 1, 1 }
    };
    BITMAP bm;
    HBITMAP h, h2, old;
    HDC dc;
    BYTE b[64];
    int i, k;
    sec("bmp");
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        h = CreateBitmap(t[i][0], t[i][1], (BYTE)t[i][2], (BYTE)t[i][3], NULL);
        O(h != 0);
        fill(&bm, 0x55, sizeof bm);
        O(GetObject(h, sizeof bm, &bm));
        O(hash(&bm, sizeof bm));
        O(bm.bmWidth);
        O(bm.bmHeight);
        O(bm.bmWidthBytes);
        dc = CreateCompatibleDC(NULL);
        old = SelectObject(dc, h);
        O(old != 0);
        O(old == h);
        if (old)
            SelectObject(dc, old);
        DeleteDC(dc);
        O(DeleteObject(h));
        O(IsGDIObject(h));
    }
    h = CreateBitmap(0, 0, 1, 1, NULL);
    h2 = CreateCompatibleBitmap(hscr, 0, 3);
    O(h == h2);
    O(GetObject(h2, sizeof bm, &bm));
    O(bm.bmWidth);
    O(bm.bmPlanes);
    DeleteObject(h);
    DeleteObject(h2);
    /* CreateBitmapIndirect: the caller's bmWidthBytes, bmType */
    for (i = 0; i < 6; i++) {           /* (3.1 ends with bmWidthBytes 0) */
        static const int w[] = { 2, 4, 1, 3, 10, 2 };
        bm.bmType = i == 5 ? 5 : 0;
        bm.bmWidth = 9;
        bm.bmHeight = 3;
        bm.bmWidthBytes = w[i];
        bm.bmPlanes = 1;
        bm.bmBitsPixel = 1;
        for (k = 0; k < sizeof b; k++)
            b[k] = (BYTE)(k + 1);
        bm.bmBits = b;
        h = CreateBitmapIndirect(&bm);
        O(h != 0);
        fill(&bm, 0x55, sizeof bm);
        O(GetObject(h, sizeof bm, &bm));
        O(bm.bmType);
        O(bm.bmWidthBytes);
        fill(b, 0, sizeof b);
        L(GetBitmapBits(h, sizeof b, b));
        for (k = 0; k < 12; k += 2)
            O(*(WORD *)(b + k));
        DeleteObject(h);
    }
    /* counts */
    h = CreateBitmap(16, 4, 1, 1, NULL);
    for (k = 0; k < sizeof b; k++)
        b[k] = (BYTE)(k + 1);
    L(SetBitmapBits(h, 3, b));
    L(SetBitmapBits(h, 100, b));
    L(SetBitmapBits(h, 0, b));
    fill(b, 0x55, sizeof b);
    L(GetBitmapBits(h, 3, b));
    O(hash(b, sizeof b));
    L(GetBitmapBits(h, 100, b));
    O(hash(b, sizeof b));
    L(GetBitmapBits(h, 0, b));
    L(GetBitmapBits(0, 8, b));
    L(GetBitmapDimension(h));
    L(SetBitmapDimension(h, 5, -6));
    L(SetBitmapDimension(h, 7, 8));
    L(GetBitmapDimension(h));
    L(SetBitmapDimension(0, 7, 8));
    DeleteObject(h);
    /* four planes: the order of the planes in the raw bits */
    h = CreateBitmap(16, 3, 4, 1, NULL);
    dc = CreateCompatibleDC(NULL);
    old = SelectObject(dc, h);
    O(old != 0);
    PatBlt(dc, 0, 0, 16, 3, BLACKNESS);
    SetPixel(dc, 0, 0, RGB(255, 0, 0));
    SetPixel(dc, 1, 0, RGB(0, 255, 0));
    SetPixel(dc, 2, 0, RGB(0, 0, 255));
    SetPixel(dc, 3, 1, RGB(255, 255, 255));
    SetPixel(dc, 4, 2, RGB(255, 0, 0));
    fill(b, 0x55, sizeof b);
    L(GetBitmapBits(h, 24, b));
    for (k = 0; k < 24; k += 2)
        O(*(WORD *)(b + k));
    for (k = 0; k < sizeof b; k++)
        b[k] = 0;
    b[0] = 0x80;
    b[3] = 0x80;
    b[9] = 0x80;
    b[17] = 0x80;
    L(SetBitmapBits(h, 24, b));
    for (i = 0; i < 3; i++) {
        L(GetPixel(dc, 0, i));
        L(GetPixel(dc, 8, i));
    }
    O(GetDeviceCaps(dc, PLANES));
    h2 = CreateCompatibleBitmap(dc, 5, 5);
    GetObject(h2, sizeof bm, &bm);
    O(bm.bmPlanes);
    DeleteObject(h2);
    SelectObject(dc, old);
    h2 = CreateCompatibleBitmap(dc, 5, 5);
    GetObject(h2, sizeof bm, &bm);
    O(bm.bmPlanes);
    DeleteObject(h2);
    DeleteObject(h);
    DeleteDC(dc);
    h = CreateDiscardableBitmap(hscr, 5, 5);
    O(h != 0);
    O(GetObject(h, sizeof bm, &bm));
    O(bm.bmPlanes);
    DeleteObject(h);
    O(CreateCompatibleBitmap(0, 5, 5));
}

static BYTE FAR *hbase;
static WORD hinc;
/* byte i of the block at hbase, which may cross segments */
#define P(i) (*(BYTE FAR *)MAKELP(SELECTOROF(hbase) + HIWORD(i) * hinc, LOWORD(i)))

/** @brief A four-plane bitmap over 64K: the raw bits' order and length. */
static void sec_hugebits(void)
{
    WORD k;
    DWORD n = 640L / 8 * 4 * 480, i;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n + 64);
    HBITMAP h = CreateBitmap(640, 480, 4, 1, NULL), old;
    HDC dc = CreateCompatibleDC(NULL);
    WORD sum = 0;
    sec("huge");
    O(h != 0);
    hbase = g ? (BYTE FAR *)GlobalLock(g) : 0;  /* (at offset 0) */
    hinc = get_ahincr();
    if (!h || !hbase || OFFSETOF(hbase))
        return;
    old = SelectObject(dc, h);
    PatBlt(dc, 0, 0, 640, 480, BLACKNESS);
    for (k = 0; k < 480; k += 37)
        SetPixel(dc, k, k, RGB(255, 0, 0));
    SetPixel(dc, 0, 1, RGB(0, 0, 255));
    SetPixel(dc, 639, 479, RGB(255, 255, 255));
    L(GetBitmapBits(h, n + 64, hbase));
    for (i = 0; i < n; i++)
        if (P(i)) {
            char nm[20];
            wsprintf(nm, "at %lX", i);
            o_word(nm, P(i));
            sum++;
        }
    O(sum);
    /* and back: a byte in each plane's place */
    for (i = 0; i < n; i++)
        P(i) = 0;
    P(70000L) = 0x80;
    P(100000L) = 0x80;
    P(150000L) = 0x80;
    L(SetBitmapBits(h, n, hbase));
    for (i = 0; i < n; i++)
        P(i) = 0;
    L(GetBitmapBits(h, n, hbase));
    O(P(70000L));
    O(P(100000L));
    O(P(150000L));
    for (i = 0; i < 3; i++) {
        static const long at[] = { 70000L, 100000L, 150000L };
        int y = (int)(at[i] / 320), x = (int)(at[i] % 80) * 8;
        L(GetPixel(dc, x, y));
        y = (int)(at[i] % 38400L / 80);
        L(GetPixel(dc, x, y));
    }
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(h);
    GlobalUnlock(g);
    GlobalFree(g);
}

/* ---- DIBs ---- */

typedef struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } DIB;
static DIB dib;
static BYTE dbits[256];

/** @brief An 8 x 8 DIB of bpp bits in dib and dbits. */
static void dib_make(int bpp)
{
    int i;
    fill(&dib, 0, sizeof dib);
    dib.h.biSize = 40;
    dib.h.biWidth = dib.h.biHeight = 8;
    dib.h.biPlanes = 1;
    dib.h.biBitCount = bpp;
    for (i = 0; i < 256; i++)
        dib.c[i].rgbRed = dib.c[i].rgbGreen = dib.c[i].rgbBlue = i & 1 ? 255 : 0;
    for (i = 0; i < sizeof dbits; i++)
        dbits[i] = (BYTE)(i * 37 + 11);
}

/** @brief The DIB calls with odd headers: which refuse, what they answer. */
static void dib_calls(const char *what)
{
    HBITMAP bm = CreateBitmap(8, 8, 1, 1, NULL), h;
    BITMAP b;
    out("DIB ");
    out(what);
    out("\r\n");
    O(SetDIBits(hscr, bm, 0, 8, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
    h = CreateDIBitmap(hscr, &dib.h, 0, NULL, NULL, DIB_RGB_COLORS);
    O(h != 0);
    if (h) {
        GetObject(h, sizeof b, &b);
        O(b.bmWidth);
        O(b.bmHeight);
        DeleteObject(h);
    }
    h = CreateDIBitmap(hscr, &dib.h, CBM_INIT, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS);
    O(h != 0);
    if (h)
        DeleteObject(h);
    O(StretchDIBits(mdc, 0, 0, 8, 8, 0, 0, 8, 8, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS, SRCCOPY));
    O(SetDIBitsToDevice(hscr, 0, 0, 8, 8, 0, 0, 0, 8, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
    DeleteObject(bm);
}

/** @brief DIB headers, one field wrong at a time. */
static void sec_dib(void)
{
    sec("dib");
    mono(16, 16);
    dib_make(1);
    dib_calls("good 1");
    dib_make(4);
    dib_calls("good 4");
    dib_make(8);
    dib_calls("good 8");
    dib_make(24);
    dib_calls("good 24");
    dib_make(1);
    dib.h.biPlanes = 0;
    dib_calls("biPlanes 0");
    dib_make(1);
    dib.h.biPlanes = 2;
    dib_calls("biPlanes 2");
    dib_make(1);
    dib.h.biBitCount = 2;
    dib_calls("biBitCount 2");
    dib_make(8);
    dib.h.biBitCount = 16;
    dib_calls("biBitCount 16");
    dib_make(1);
    dib.h.biSize = 41;
    dib_calls("biSize 41");
    dib_make(1);
    dib.h.biSize = 64;
    dib_calls("biSize 64");
    dib_make(1);
    dib.h.biHeight = -8;
    dib_calls("biHeight -8");
    dib_make(1);
    dib.h.biWidth = -8;
    dib_calls("biWidth -8");
    dib_make(1);
    dib.h.biWidth = 65544L;
    dib_calls("biWidth 65544");
    dib_make(1);
    dib.h.biWidth = 0;
    dib_calls("biWidth 0");
    dib_make(1);
    dib.h.biHeight = 0;
    dib_calls("biHeight 0");
    dib_make(8);
    dib.h.biClrUsed = 2;
    dib_calls("biClrUsed 2");
    mono_free();
}

/** @brief GetDIBits' forms and what it writes. */
static void sec_getdib(void)
{
    HBITMAP bm = CreateBitmap(10, 6, 1, 1, NULL), cb = CreateCompatibleBitmap(hscr, 10, 6);
    HBITMAP hb[2];
    BITMAPCOREHEADER bc;
    int k, i;
    static const int bpp[] = { 0, 1, 2, 4, 8, 24 };
    hb[0] = bm;
    hb[1] = cb;
    fill(dbits, 0x5A, sizeof dbits);
    SetBitmapBits(bm, 12, dbits);
    SetBitmapBits(cb, 48, dbits);
    sec("getdib");
    for (k = 0; k < 2; k++)
        for (i = 0; i < 6; i++) {
            fill(&dib, 0x55, sizeof dib);
            dib.h.biSize = 40;
            dib.h.biWidth = 10;
            dib.h.biHeight = 6;
            dib.h.biPlanes = 1;
            dib.h.biBitCount = bpp[i];
            dib.h.biCompression = 0;
            dib.h.biClrUsed = 0;
            dib.h.biSizeImage = 0x1234;
            O(GetDIBits(hscr, hb[k], 0, 6, NULL, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
            L(dib.h.biWidth);
            L(dib.h.biHeight);
            O(dib.h.biPlanes);
            O(dib.h.biBitCount);
            L(dib.h.biCompression);
            L(dib.h.biSizeImage);
            L(dib.h.biXPelsPerMeter);
            L(dib.h.biClrUsed);
            L(dib.h.biClrImportant);
            O(hash(dib.c, 64));
            L(*(DWORD *)&dib.c[1]);
            L(*(DWORD *)&dib.c[7]);
            L(*(DWORD *)&dib.c[15]);
            L(*(DWORD *)&dib.c[16]);
            if (bpp[i] == 2 || !bpp[i])
                continue;
            fill(dbits, 0x55, sizeof dbits);
            O(GetDIBits(hscr, hb[k], 0, 6, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
            O(hash(dbits, 24));
            O(GetDIBits(hscr, hb[k], 4, 6, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
            O(GetDIBits(hscr, hb[k], 6, 6, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
            O(GetDIBits(hscr, hb[k], 0, 0, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
            O(GetDIBits(hscr, hb[k], 0, 2, dbits, (BITMAPINFO FAR *)&dib, 2));
        }
    /* a core header asked for the format */
    fill(&bc, 0x55, sizeof bc);
    bc.bcSize = 12;
    bc.bcBitCount = 0;
    O(GetDIBits(hscr, bm, 0, 6, NULL, (BITMAPINFO FAR *)&bc, DIB_RGB_COLORS));
    O(bc.bcWidth);
    O(bc.bcHeight);
    O(bc.bcPlanes);
    O(bc.bcBitCount);
    /* counts and starts when setting */
    dib_make(1);
    dib.h.biWidth = 10;
    dib.h.biHeight = 6;
    O(SetDIBits(hscr, bm, 0, 3, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
    O(SetDIBits(hscr, bm, 4, 6, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
    O(SetDIBits(hscr, bm, 6, 6, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
    O(SetDIBits(hscr, bm, 0, 0, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
    O(SetDIBits(hscr, bm, 0, 6, dbits, (BITMAPINFO FAR *)&dib, 2));
    O(SetDIBits(hscr, 0, 0, 6, dbits, (BITMAPINFO FAR *)&dib, 0));
    O(SetDIBits(0, bm, 0, 6, dbits, (BITMAPINFO FAR *)&dib, 0));
    O(CreateDIBitmap(hscr, &dib.h, CBM_INIT, dbits, (BITMAPINFO FAR *)&dib, 2) != 0);
    {
        /* the bitmap selected into a DC */
        HDC dc = CreateCompatibleDC(NULL);
        HBITMAP old = SelectObject(dc, bm);
        O(SetDIBits(dc, bm, 0, 6, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
        O(GetDIBits(dc, bm, 0, 6, dbits, (BITMAPINFO FAR *)&dib, DIB_RGB_COLORS));
        SelectObject(dc, old);
        DeleteDC(dc);
    }
    DeleteObject(bm);
    DeleteObject(cb);
}

/* ---- palettes and colours (a VGA has none) ---- */

/** @brief Palette calls on a device without a palette. */
static void sec_palette(void)
{
    struct { WORD v, n; PALETTEENTRY e[4]; } lp = {
        0x300, 4, { { 255, 0, 0, 0 }, { 0, 255, 0, 1 }, { 13, 0, 0, 2 }, { 0, 0, 0xC0, 4 } }
    };
    HPALETTE p, old;
    PALETTEENTRY e[8];
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateCompatibleBitmap(hscr, 16, 16), bold = SelectObject(dc, bm);
    HBRUSH b;
    HPEN pn;
    static const COLORREF c[] = {
        0x01000000L, 0x01000001L, 0x01000002L, 0x01000003L,
        0x020000FFL, 0x02102030L, 0x050000FFL, 0x100000FFL, 0x100000F0L, 0xFF000001L, 0x000000C0L
    };
    int i;
    sec("pal");
    lp.v = 0x200;
    p = CreatePalette((LOGPALETTE FAR *)&lp);
    O(p != 0);
    if (p)
        DeleteObject(p);
    lp.v = 0x300;
    p = CreatePalette((LOGPALETTE FAR *)&lp);
    fill(e, 0x55, sizeof e);
    O(GetPaletteEntries(p, 2, 6, e));
    O(hash(e, sizeof e));
    O(GetPaletteEntries(0, 0, 1, e));
    old = SelectPalette(dc, p, FALSE);
    O(old == GetStockObject(DEFAULT_PALETTE));
    O(RealizePalette(dc));
    O(GetNearestPaletteIndex(p, RGB(250, 0, 0)));
    O(GetNearestPaletteIndex(p, RGB(128, 128, 0)));
    O(GetNearestPaletteIndex(p, PALETTEINDEX(3)));
    O(GetSystemPaletteUse(dc));
    O(SetSystemPaletteUse(dc, 2));
    O(SetSystemPaletteUse(dc, 3));
    O(GetSystemPaletteUse(dc));
    O(GetSystemPaletteEntries(dc, 0, 4, e));
    for (i = 0; i < 16; i++) {          /* the vga colours */
        fill(e, 0x55, 4);
        O(GetSystemPaletteEntries(dc, i, 1, e));
        L(*(DWORD *)e);
    }
    for (i = 0; i < sizeof c / sizeof c[0]; i++) {
        L(GetNearestColor(dc, c[i]));
        L(SetBkColor(dc, c[i]));
        L(GetBkColor(dc));
        L(SetPixel(dc, 1, 1, c[i]));
        L(GetPixel(dc, 1, 1));
        b = CreateSolidBrush(c[i]);
        b = SelectObject(dc, b);
        PatBlt(dc, 0, 0, 8, 8, PATCOPY);
        DeleteObject(SelectObject(dc, b));
        L(GetPixel(dc, 1, 1));
        L(GetPixel(dc, 2, 1));
        pn = SelectObject(dc, CreatePen(PS_SOLID, 1, c[i]));
        MoveTo(dc, 0, 1);
        LineTo(dc, 8, 1);
        DeleteObject(SelectObject(dc, pn));
        L(GetPixel(dc, 1, 1));
        SetTextColor(dc, c[i]);
        SetBkMode(dc, OPAQUE);
        TextOut(dc, 0, 0, " ", 1);
        L(GetPixel(dc, 1, 1));
    }
    e[0].peRed = 9; e[0].peGreen = 8; e[0].peBlue = 7; e[0].peFlags = 1;
    e[1] = e[2] = e[0];
    AnimatePalette(p, 0, 3, e);
    for (i = 0; i < 4; i++) {
        GetPaletteEntries(p, i, 1, e + 4);
        L(*(DWORD *)(e + 4));
    }
    O(SetPaletteEntries(p, 3, 3, e));
    O(SetPaletteEntries(p, 4, 1, e));
    O(ResizePalette(p, 0));
    O(ResizePalette(p, 6));
    O(GetObject(p, 2, e));
    O(e[0].peRed);
    GetPaletteEntries(p, 5, 1, e);
    L(*(DWORD *)e);
    O(ResizePalette(p, 1));
    O(ResizePalette(GetStockObject(DEFAULT_PALETTE), 5));
    O(SelectPalette(dc, old, FALSE) == p);
    O(SelectPalette(dc, 0, FALSE));
    O(SelectPalette(dc, GetStockObject(BLACK_PEN), FALSE));
    DeleteObject(p);
    SelectObject(dc, bold);
    DeleteDC(dc);
    DeleteObject(bm);
}

/* ---- drawing ---- */

/** @brief The drawing calls' answers for little and nothing. */
static void sec_draw(void)
{
    static POINT p[4] = { { 5, 5 }, { 20, 5 }, { 20, 20 }, { 5, 20 } };
    static int cnt[3] = { 4, 0, 1 };
    HPEN np;
    int i;
    sec("draw");
    mono(32, 32);
    MoveTo(mdc, 1, 1);
    for (i = 0; i <= 4; i++) {
        white();
        O(Polyline(mdc, p, i));
        pic("Polyline i");
        white();
        O(Polygon(mdc, p, i));
        pic("Polygon i");
    }
    L(GetCurrentPosition(mdc));
    white();
    O(LineTo(mdc, 1, 1));
    pic("LineTo nowhere");
    O(LineTo(mdc, 10, 3));
    pic("LineTo");
    O(LineTo(mdc, 3, 14));
    O(LineTo(mdc, 1, 1));
    O(LineTo(mdc, 100, -50));
    pic("LineTo more");
    L(GetCurrentPosition(mdc));
    white();
    O(PolyPolygon(mdc, p, cnt, 0));
    O(PolyPolygon(mdc, p, cnt, 1));
    O(PolyPolygon(mdc, p, cnt, 2));     /* (what 3.1 draws then is not its points') */
    white();
    cnt[1] = 1;
    O(PolyPolygon(mdc, p, cnt, 2));
    O(PatBlt(mdc, 0, 0, 0, 5, BLACKNESS));
    O(PatBlt(mdc, 10, 10, -5, -5, BLACKNESS));
    pic("PatBlt negative");
    O(BitBlt(mdc, 0, 0, 5, 5, 0, 0, 0, BLACKNESS));
    O(BitBlt(mdc, 0, 0, 5, 5, 0, 0, 0, SRCCOPY));
    O(StretchBlt(mdc, 0, 0, 5, 5, 0, 0, 0, 5, 5, BLACKNESS));
    O(StretchBlt(mdc, 0, 0, 5, 5, 0, 0, 0, 5, 5, SRCCOPY));
    O(StretchBlt(mdc, 0, 0, 0, 5, mdc, 0, 0, 5, 5, SRCCOPY));
    O(StretchBlt(mdc, 0, 0, 5, 5, mdc, 0, 0, 0, 5, SRCCOPY));
    O(BitBlt(mdc, 0, 0, 0, 5, mdc, 0, 0, SRCCOPY));
    pic("blts");
    L(SetPixel(mdc, -1, 0, 0));
    L(SetPixel(mdc, 32, 0, 0));
    L(SetPixel(mdc, 3, 3, RGB(200, 200, 200)));
    L(GetPixel(mdc, 3, 3));
    L(GetPixel(mdc, 32, 0));
    white();
    O(Ellipse(mdc, 5, 5, 5, 20));
    O(Ellipse(mdc, 5, 5, 6, 6));
    O(RoundRect(mdc, 5, 5, 5, 20, 3, 3));
    O(Arc(mdc, 5, 5, 5, 20, 1, 1, 2, 2));
    O(Rectangle(mdc, 20, 20, 10, 10));
    pic("degenerate shapes");
    np = SelectObject(mdc, GetStockObject(NULL_PEN));
    SelectObject(mdc, GetStockObject(BLACK_BRUSH));
    white();
    O(Rectangle(mdc, 3, 3, 12, 9));
    O(Rectangle(mdc, 15, 3, 16, 9));
    pic("null pen rectangles");
    white();
    O(Polygon(mdc, p, 4));
    pic("null pen polygon");
    SelectObject(mdc, np);
    mono_free();
}

/** @brief An information context: what works on it, and what draws nothing. */
static void sec_ic(void)
{
    static POINT p[4] = { { 5, 5 }, { 20, 5 }, { 20, 20 }, { 5, 20 } };
    HDC ic;
    sec("ic");
    /* an information context draws nothing */
    ic = CreateIC("DISPLAY", NULL, NULL, NULL);
    O(Rectangle(ic, 0, 0, 5, 5));
    L(MoveTo(ic, 3, 4));
    O(LineTo(ic, 9, 9));
    L(GetCurrentPosition(ic));
    O(PatBlt(ic, 0, 0, 1, 1, PATCOPY));
    O(BitBlt(ic, 0, 0, 1, 1, hscr, 0, 0, SRCCOPY));
    L(GetPixel(ic, 0, 0));
    L(SetPixel(ic, 0, 0, 0));
    O(LOWORD(GetTextExtent(ic, "abc", 3)));
    O(Ellipse(ic, 0, 0, 5, 5));
    O(Polygon(ic, p, 4));
    O(SelectObject(ic, GetStockObject(WHITE_PEN)) != 0);
    O(SaveDC(ic));
    O(SetMapMode(ic, 2));
    L(GetNearestColor(ic, RGB(1, 2, 3)));
    {
        HDC d = CreateCompatibleDC(ic);
        HBITMAP b = CreateCompatibleBitmap(ic, 5, 5);
        O(d != 0);
        O(b != 0);
        DeleteDC(d);
        DeleteObject(b);
    }
    DeleteDC(ic);
}

static WORD dda_n, dda_h;

/** @brief LineDDA's callback: the points into a hash. */
void FAR PASCAL __export dda(int x, int y, LPARAM lp)
{
    out("DDA ");
    outhex(x);
    out(" ");
    outhex(y);
    out("\r\n");
    dda_n++;
    dda_h = dda_h * 31 + x * 7 + y + (WORD)lp;
}

/** @brief LineDDA: the points between, for every direction. */
static void sec_dda(void)
{
    static const int t[][4] = {
        { 0, 0, 10, 3 }, { 10, 3, 0, 0 }, { 0, 0, 3, 10 }, { 0, 0, -10, 4 }, { 0, 0, -4, -10 },
        { 5, 5, 5, 5 }, { 0, 0, 5, 5 }, { 0, 0, 6, 3 }, { 6, 3, 0, 0 }, { 0, 0, 0, 4 }, { 2, 9, 9, 6 },
        { 0, 0, 6, -3 }, { 6, -3, 0, 0 }, { 0, 0, 3, 6 }, { 0, 0, -3, 6 }, { 0, 0, 3, -6 }, { 0, 0, -3, -6 }
    };
    FARPROC f = MakeProcInstance((FARPROC)dda, hinst);
    int i;
    sec("dda");
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        dda_n = dda_h = 0;
        LineDDA(t[i][0], t[i][1], t[i][2], t[i][3], (LINEDDAPROC)f, 0x00010002L);
        O(dda_n);
        O(dda_h);
        /* the same line drawn */
        mono(32, 32);
        MoveTo(mdc, t[i][0] + 11, t[i][1] + 11);
        LineTo(mdc, t[i][2] + 11, t[i][3] + 11);
        pic("LineTo");
        mono_free();
    }
    FreeProcInstance(f);
}

/** @brief Shapes with a thin pen, pixel by pixel. */
static void sec_shapes(void)
{
    static const int e[][4] = {
        { 0, 0, 7, 5 }, { 0, 0, 8, 8 }, { 0, 0, 9, 9 }, { 2, 3, 22, 23 }, { 0, 0, 60, 30 },
        { 0, 0, 61, 41 }, { 0, 0, 2, 2 }, { 0, 0, 3, 3 }, { 0, 0, 3, 30 }, { 0, 0, 33, 60 }
    };
    static const int a[][4] = {
        { 60, 20, 30, 0 }, { 30, 0, 60, 20 }, { 0, 20, 60, 20 }, { 60, 40, 0, 0 }, { 31, 0, 30, 0 }
    };
    int i, k;
    mono(64, 64);
    for (k = 0; k < 3; k++) {
        sec(k == 0 ? "ell" : k == 1 ? "ellf" : "elln");
        SelectObject(mdc, GetStockObject(k ? BLACK_BRUSH : NULL_BRUSH));
        SelectObject(mdc, GetStockObject(k == 2 ? NULL_PEN : BLACK_PEN));
        for (i = 0; i < sizeof e / sizeof e[0]; i++) {
            white();
            O(Ellipse(mdc, e[i][0], e[i][1], e[i][2], e[i][3]));
            pic("Ellipse");
        }
    }
    SelectObject(mdc, GetStockObject(BLACK_PEN));
    SelectObject(mdc, GetStockObject(NULL_BRUSH));
    for (k = 0; k < 3; k++) {
        sec(k == 0 ? "arc" : k == 1 ? "pie" : "chord");
        for (i = 0; i < sizeof a / sizeof a[0]; i++) {
            white();
            if (k == 0)
                O(Arc(mdc, 0, 0, 60, 40, a[i][0], a[i][1], a[i][2], a[i][3]));
            else if (k == 1)
                O(Pie(mdc, 0, 0, 60, 40, a[i][0], a[i][1], a[i][2], a[i][3]));
            else
                O(Chord(mdc, 0, 0, 60, 40, a[i][0], a[i][1], a[i][2], a[i][3]));
            pic("shape");
        }
    }
    sec("rrect");
    for (k = 0; k < 2; k++) {
        static const int q[][2] = { { 0, 0 }, { 6, 6 }, { 7, 9 }, { 40, 40 }, { 12, 20 }, { 5, 0 }, { -6, -6 } };
        SelectObject(mdc, GetStockObject(k ? BLACK_BRUSH : NULL_BRUSH));
        for (i = 0; i < sizeof q / sizeof q[0]; i++) {
            white();
            O(RoundRect(mdc, 2, 3, 32, 23, q[i][0], q[i][1]));
            pic("RoundRect");
        }
    }
    mono_free();
}

/** @brief Pens: widths and styles on lines and rectangles. */
static void sec_pens(void)
{
    static POINT z[4] = { { 8, 10 }, { 50, 14 }, { 20, 44 }, { 54, 54 } };
    int w, s;
    HPEN p, old;
    sec("pen");
    mono(64, 64);
    SelectObject(mdc, GetStockObject(NULL_BRUSH));
    for (w = 2; w <= 7; w++) {
        p = CreatePen(PS_SOLID, w, 0);
        old = SelectObject(mdc, p);
        white();
        MoveTo(mdc, 10, 10);
        LineTo(mdc, 40, 10);
        MoveTo(mdc, 50, 10);
        LineTo(mdc, 50, 40);
        MoveTo(mdc, 10, 20);
        LineTo(mdc, 40, 50);
        MoveTo(mdc, 20, 55);
        LineTo(mdc, 20, 55);
        pic("wide lines");
        white();
        Rectangle(mdc, 10, 10, 50, 40);
        pic("wide Rectangle");
        white();
        Polyline(mdc, z, 4);
        pic("wide Polyline");
        white();
        Ellipse(mdc, 5, 5, 58, 48);
        pic("wide Ellipse");
        SelectObject(mdc, old);
        DeleteObject(p);
    }
    for (s = 1; s <= 6; s++) {
        p = CreatePen(s, s == 6 ? 5 : 1, 0);
        old = SelectObject(mdc, p);
        white();
        MoveTo(mdc, 2, 2);
        LineTo(mdc, 60, 2);
        MoveTo(mdc, 2, 2);
        LineTo(mdc, 2, 60);
        MoveTo(mdc, 5, 5);
        LineTo(mdc, 60, 40);
        pic("styled lines");
        white();
        Rectangle(mdc, 10, 10, 50, 40);
        pic("styled Rectangle");
        SetBkMode(mdc, TRANSPARENT);
        white();
        Ellipse(mdc, 10, 10, 50, 40);
        pic("styled Ellipse");
        SetBkMode(mdc, OPAQUE);
        SelectObject(mdc, old);
        DeleteObject(p);
    }
    mono_free();
}

/** @brief StretchBlt's sampling and its three modes. */
static void sec_stretch(void)
{
    static const int t[][2] = {
        { 32, 32 }, { 24, 24 }, { 16, 16 }, { 40, 10 }, { 10, 40 }, { 8, 8 }, { 5, 7 }, { 15, 17 },
        { -32, 32 }, { 24, -24 }, { -8, -8 }, { 1, 1 }, { 3, 48 }
    };
    HDC s = CreateCompatibleDC(NULL);
    HBITMAP b = CreateBitmap(16, 16, 1, 1, NULL), old = SelectObject(s, b);
    WORD k, i, m;
    WORD bits[16];
    for (k = 0; k < 16; k++)
        bits[k] = k * 0x3A5B + 0x1021 * k * k;
    SetBitmapBits(b, 32, bits);
    sec("stretch");
    mono(48, 48);
    for (m = 1; m <= 3; m++) {
        SetStretchBltMode(mdc, m);
        for (i = 0; i < sizeof t / sizeof t[0]; i++) {
            white();
            O(StretchBlt(mdc, t[i][0] < 0 ? 40 : 0, t[i][1] < 0 ? 40 : 0, t[i][0], t[i][1], s, 0, 0, 16, 16, SRCCOPY));
            pic("StretchBlt");
        }
        white();
        O(StretchBlt(mdc, 0, 0, 20, 20, s, 3, 2, 7, 9, SRCCOPY));
        pic("part");
        O(StretchBlt(mdc, 0, 0, 30, 30, s, -4, -4, 24, 24, SRCCOPY));
        pic("past the edges");
        O(StretchBlt(mdc, 0, 0, 40, 40, s, 16, 16, -16, -16, SRCINVERT));
        pic("mirrored source");
    }
    mono_free();
    SelectObject(s, old);
    DeleteObject(b);
    DeleteDC(s);
}

/**
 * @brief Which source column (or row) each destination one comes from:
 *        bitmaps whose rows (columns) hold the bits of the column's (row's)
 *        number, stretched along one axis and read back.
 * @param y  along y
 * @param sn the source's length
 * @param dn the destination's, negative: mirrored
 * @param on the length along the other axis, 7 or, mirrored, -7
 */
static void stretch_map(int y, int sn, int dn, int on)
{
    HDC s = CreateCompatibleDC(NULL);
    HBITMAP b = CreateBitmap(64, 64, 1, 1, NULL), old = SelectObject(s, b);
    int i, k, n = dn < 0 ? -dn : dn;
    WORD h = 0;
    PatBlt(s, 0, 0, 64, 64, WHITENESS);
    for (i = 0; i < 64; i++)
        for (k = 0; k < 7; k++)
            if (!(i >> k & 1))
                SetPixel(s, y ? k : i, y ? i : k, 0);
    white();
    if (y)
        StretchBlt(mdc, on < 0 ? 6 : 0, dn < 0 ? n - 1 : 0, on, dn, s, 0, 0, 7, sn, SRCCOPY);
    else
        StretchBlt(mdc, dn < 0 ? n - 1 : 0, on < 0 ? 6 : 0, dn, on, s, 0, 0, sn, 7, SRCCOPY);
    fill(mbits, 0, sizeof mbits);
    GetBitmapBits(mbm, sizeof mbits, mbits);
    out(y ? "MAP y" : "MAP x");
    out(on < 0 ? "- " : " ");
    outhex(sn);
    out(" ");
    outhex(dn);
    out(":");
    for (i = 0; i < n; i++) {
        WORD v = 0;
        char t[4];
        for (k = 0; k < 7; k++) {
            int px = y ? k : i, py = y ? i : k;
            if (on < 0)                 /* the other axis turned round */
                y ? (px = 6 - k) : (py = 6 - k);
            if (mbits[py * 16 + px / 8] & (0x80 >> (px & 7)))
                v |= 1 << k;
        }
        t[0] = ' ';
        t[1] = "0123456789ABCDEF"[v >> 4 & 15];
        t[2] = "0123456789ABCDEF"[v & 15];
        t[3] = 0;
        out(t);
        h = h * 31 + v;
    }
    out("\r\n");
    o_word(y ? "rows" : "columns", h);
    SelectObject(s, old);
    DeleteObject(b);
    DeleteDC(s);
}

/** @brief StretchBlt's sampling, along x and y, up and down, mirrored. */
static void sec_stmap(void)
{
    static const int sz[] = { 7, 10, 16, 37, 64 };
    static const int d[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 16, 17, 20, 23, 24, 29, 31, 32, 33,
                             37, 40, 50, 63, 64, 65, 90, 100, 127, -3, -5, -10, -16, -24, -33, -100 };
    static const int d2[] = { 5, 7, 9, 10, 11, 15, 17, 24, 29, 33, 36, 38, 50, 90, 100, -5, -7, -9, -10,
                              -11, -15, -17, -24, -29, -36, -38, -50, -90, -100 };
    int i, k;
    sec("stmap");
    mono(128, 128);
    SetStretchBltMode(mdc, COLORONCOLOR);
    for (i = 0; i < sizeof sz / sizeof sz[0]; i++)
        for (k = 0; k < sizeof d / sizeof d[0]; k++) {
            stretch_map(0, sz[i], d[k], 7);
            stretch_map(1, sz[i], d[k], 7);
        }
    for (i = 1; i < 4; i++)
        for (k = 0; k < sizeof d2 / sizeof d2[0]; k++) {
            stretch_map(0, sz[i], d2[k], 7);
            stretch_map(1, sz[i], d2[k], 7);
            stretch_map(0, sz[i], d2[k], -7);
            stretch_map(1, sz[i], d2[k], -7);
        }
    mono_free();
}

/** @brief Blts with negative extents, and sources past their bitmap. */
static void sec_neg(void)
{
    HDC s = CreateCompatibleDC(NULL);
    HBITMAP b = CreateBitmap(16, 16, 1, 1, NULL), old = SelectObject(s, b);
    WORD bits[16], k;
    for (k = 0; k < 16; k++)
        bits[k] = k * 0x3A5B + 0x1021 * k * k;
    SetBitmapBits(b, 32, bits);
    sec("neg");
    mono(48, 48);
#define N(e) (white(), O(e), pic("after"))
    N(PatBlt(mdc, 20, 20, -5, 5, BLACKNESS));
    N(PatBlt(mdc, 20, 20, 5, -5, BLACKNESS));
    N(BitBlt(mdc, 20, 20, -5, 5, s, 8, 3, SRCCOPY));
    N(BitBlt(mdc, 20, 20, 5, -5, s, 3, 8, SRCCOPY));
    N(BitBlt(mdc, 2, 2, 10, 10, s, 10, 10, SRCCOPY));
    N(BitBlt(mdc, 2, 2, 10, 10, s, -3, -3, SRCCOPY));
    N(BitBlt(mdc, 2, 2, 10, 10, s, 20, 0, SRCCOPY));
    N(StretchBlt(mdc, 20, 20, -16, 16, s, 0, 0, 16, 16, SRCCOPY));
    N(StretchBlt(mdc, 20, 20, 16, -16, s, 0, 0, 16, 16, SRCCOPY));
    N(StretchBlt(mdc, 20, 20, -10, -10, s, 10, 10, -10, -10, SRCCOPY));
    N(StretchBlt(mdc, 20, 20, 10, 10, s, 10, 10, -10, -10, SRCCOPY));
    N(StretchBlt(mdc, 20, 20, 20, 20, s, 15, 15, -10, -10, SRCCOPY));
    N(StretchBlt(mdc, 2, 2, 20, 20, s, 0, 0, 17, 16, SRCCOPY));
    N(StretchBlt(mdc, 2, 2, 20, 20, s, 0, 0, 16, 17, SRCCOPY));
    N(StretchBlt(mdc, 2, 2, 20, 20, s, -1, 0, 10, 10, SRCCOPY));
    N(StretchBlt(mdc, 2, 2, 10, 10, s, 10, 10, 10, 10, SRCCOPY));
    N(StretchBlt(mdc, -10, -10, 32, 32, s, 0, 0, 16, 16, SRCCOPY));
    /* ends turned by the mapping */
    SetMapMode(mdc, MM_ANISOTROPIC);
    SetWindowExt(mdc, 1, 1);
    SetViewportExt(mdc, 1, -1);
    SetViewportOrg(mdc, 0, 40);
    N(PatBlt(mdc, 3, 3, 10, 5, BLACKNESS));
    N(BitBlt(mdc, 3, 3, 10, 16, s, 0, 0, SRCCOPY));
    N(StretchBlt(mdc, 3, 3, 16, 16, s, 0, 0, 16, 16, SRCCOPY));
    N(StretchBlt(mdc, 3, 3, 24, 24, s, 0, 0, 16, 16, SRCCOPY));
    N(StretchBlt(mdc, 3, 30, 24, -24, s, 0, 0, 16, 16, SRCCOPY));
    N(Rectangle(mdc, 3, 3, 10, 9));
    N(Ellipse(mdc, 3, 3, 10, 9));
    N(TextOut(mdc, 3, 30, "aE", 2));
    mono_free();
    SelectObject(s, old);
    DeleteObject(b);
    DeleteDC(s);
}

/** @brief Every small ellipse, as outline, inside and region. */
static void sec_ellall(void)
{
    int w, h;
    HRGN r;
    sec("ellall");
    mono(16, 16);
    for (h = 1; h <= 13; h++)
        for (w = 1; w <= 13; w++) {
            char n[16];
            wsprintf(n, "%d x %d", w, h);
            SelectObject(mdc, GetStockObject(NULL_BRUSH));
            SelectObject(mdc, GetStockObject(BLACK_PEN));
            white();
            Ellipse(mdc, 1, 1, 1 + w, 1 + h);
            pic(n);
            SelectObject(mdc, GetStockObject(BLACK_BRUSH));
            SelectObject(mdc, GetStockObject(NULL_PEN));
            white();
            Ellipse(mdc, 1, 1, 1 + w, 1 + h);
            pic(n);
            r = CreateEllipticRgn(1, 1, 1 + w, 1 + h);
            white();
            O(r != 0);
            if (r) {
                PaintRgn(mdc, r);
                DeleteObject(r);
            }
            pichash("the region");
        }
    mono_free();
}

/** @brief The ellipses of radii 1 to 28: each row's right end ("EXT", from
 *         the top row to the middle one), and their hashes. */
static void sec_ellext(void)
{
    int a, b, y, x;
    sec("ellext");
    mono(64, 64);
    SelectObject(mdc, GetStockObject(NULL_BRUSH));
    for (a = 1; a <= 28; a++) {
        WORD h = 0;
        for (b = 1; b <= 28; b++) {
            white();
            Ellipse(mdc, 0, 0, 2 * a + 1, 2 * b + 1);
            fill(mbits, 0, sizeof mbits);
            GetBitmapBits(mbm, 8 * 64, mbits);
            h = h * 31 + hash(mbits, 8 * 64);
            out("EXT ");
            outhex(a);
            out(" ");
            outhex(b);
            out(":");
            for (y = 0; y <= b; y++) {
                char t[4];
                for (x = 2 * a; x > 0 && mbits[y * 8 + x / 8] & (0x80 >> (x & 7)); x--)
                    ;
                x -= a;
                t[0] = ' ';
                t[1] = "0123456789ABCDEF"[x >> 4 & 15];
                t[2] = "0123456789ABCDEF"[x & 15];
                t[3] = 0;
                out(t);
            }
            out("\r\n");
        }
        o_word("ellipses", h);
    }
    mono_free();
}

/** @brief Figures of the wide pens and the filled ones. */
static void sec_wide(void)
{
    static const int w[] = { 8, 9, 10, 13, 20, 31 };
    static POINT t[3] = { { 20, 20 }, { 100, 40 }, { 50, 100 } };
    HPEN p, op;
    int i, k;
    sec("wide");
    mono(128, 128);
    SelectObject(mdc, GetStockObject(NULL_BRUSH));
    for (i = 0; i < 6; i++) {
        p = CreatePen(PS_SOLID, w[i], 0);
        op = SelectObject(mdc, p);
        white();
        MoveTo(mdc, 40, 40);
        LineTo(mdc, 40, 40);
        pic("dot");
        white();
        MoveTo(mdc, 40, 40);
        LineTo(mdc, 90, 60);
        pic("line");
        white();
        MoveTo(mdc, 80, 30);
        LineTo(mdc, 60, 90);
        pic("line");
        SelectObject(mdc, op);
        DeleteObject(p);
    }
    for (k = 0; k < 3; k++) {
        /* a pen of 5, of 1, none; the brush black for the last two */
        p = CreatePen(k == 2 ? PS_NULL : PS_SOLID, k ? 1 : 5, 0);
        op = SelectObject(mdc, p);
        for (i = 0; i < 2; i++) {
            SelectObject(mdc, GetStockObject(i ? BLACK_BRUSH : NULL_BRUSH));
            white();
            Polygon(mdc, t, 3);
            pic("Polygon");
            white();
            RoundRect(mdc, 10, 10, 90, 70, 30, 20);
            pic("RoundRect");
            white();
            Pie(mdc, 10, 10, 110, 90, 100, 20, 20, 15);
            pic("Pie");
            white();
            Chord(mdc, 10, 10, 110, 90, 100, 20, 90, 100);
            pic("Chord");
            white();
            Arc(mdc, 10, 10, 110, 90, 90, 100, 100, 20);
            pic("Arc");
            white();
            Rectangle(mdc, 20, 20, 24, 60);
            pic("narrow Rectangle");
        }
        SelectObject(mdc, op);
        DeleteObject(p);
    }
    p = CreatePen(PS_INSIDEFRAME, 6, 0);
    op = SelectObject(mdc, p);
    SelectObject(mdc, GetStockObject(NULL_BRUSH));
    white();
    Rectangle(mdc, 10, 10, 60, 40);
    pic("inside frame Rectangle");
    white();
    Ellipse(mdc, 10, 10, 60, 40);
    pic("inside frame Ellipse");
    white();
    RoundRect(mdc, 10, 10, 60, 40, 20, 20);
    pic("inside frame RoundRect");
    white();
    MoveTo(mdc, 10, 10);
    LineTo(mdc, 60, 40);
    pic("inside frame line");
    SelectObject(mdc, op);
    DeleteObject(p);
    mono_free();
}

/** @brief FloodFill's reach, borders and answers. */
static void sec_flood(void)
{
    HRGN r;
    int k;
    sec("flood");
    mono(32, 32);
    for (k = 0; k < 6; k++) {
        SelectClipRgn(mdc, NULL);
        SelectObject(mdc, GetStockObject(NULL_BRUSH));
        white();
        Rectangle(mdc, 4, 4, 28, 28);
        MoveTo(mdc, 4, 20);
        LineTo(mdc, 16, 8);
        LineTo(mdc, 27, 19);
        Rectangle(mdc, 12, 14, 18, 18);
        SelectObject(mdc, GetStockObject(BLACK_BRUSH));
        switch (k) {
        case 0:
            O(FloodFill(mdc, 6, 6, 0));
            break;
        case 1:
            O(FloodFill(mdc, 15, 25, 0));
            break;
        case 2:
            O(FloodFill(mdc, 4, 4, 0));
            O(FloodFill(mdc, 40, 4, 0));
            O(ExtFloodFill(mdc, 6, 6, 0, 1));
            O(ExtFloodFill(mdc, 6, 6, 0xFFFFFFL, 2));
            O(ExtFloodFill(mdc, 6, 6, 0xFFFFFFL, 1));
            break;
        case 3:
            r = CreateRectRgn(0, 0, 9, 32);
            SelectClipRgn(mdc, r);
            DeleteObject(r);
            O(FloodFill(mdc, 6, 25, 0));
            break;
        case 4: {
            /* two clip rectangles, joined only outside the clip region */
            HRGN r2 = CreateRectRgn(20, 0, 32, 32);
            r = CreateRectRgn(0, 0, 9, 32);
            CombineRgn(r, r, r2, RGN_OR);
            SelectClipRgn(mdc, r);
            DeleteObject(r);
            DeleteObject(r2);
            O(FloodFill(mdc, 6, 25, 0));
            break;
        }
        case 5: {
            HBRUSH h = CreateHatchBrush(HS_CROSS, 0);
            h = SelectObject(mdc, h);
            O(ExtFloodFill(mdc, 1, 1, 0xFFFFFFL, 1));
            O(FloodFill(mdc, 6, 6, 0));
            DeleteObject(SelectObject(mdc, h));
            O(SelectObject(mdc, GetStockObject(NULL_BRUSH)) != 0);
            O(FloodFill(mdc, 15, 25, 0));
            break;
        }
        }
        pic("flood");
    }
    mono_free();
}

/** @brief USER's services on DCs: visible regions, bounds, state. */
static void sec_user(void)
{
    typedef int (FAR PASCAL *PVR)(HDC, int, int, int, int);
    typedef HRGN (FAR PASCAL *PHR)(HDC);
    typedef int (FAR PASCAL *PSV)(HDC, HRGN);
    typedef int (FAR PASCAL *POV)(HDC, int, int);
    typedef DWORD (FAR PASCAL *PORG)(HDC, int, int);
    PVR isect = (PVR)ORD(98), excl = (PVR)ORD(73);
    PHR save = (PHR)ORD(129), inq = (PHR)ORD(131), rest = (PHR)ORD(130);
    PSV selvis = (PSV)ORD(105);
    POV offv = (POV)ORD(102);
    PORG setorg = (PORG)ORD(117);
    HDC dc = CreateDC("DISPLAY", NULL, NULL, NULL);
    HRGN r = CreateRectRgn(10, 10, 100, 100), v;
    RECT rc;
    sec("vis");
    O(GetClipBox(dc, &rc));
    o_rect("fresh DC", &rc);
    O(selvis(dc, r));
    GetClipBox(dc, &rc);
    o_rect("SelectVisRgn", &rc);
    L(setorg(dc, 5, 7));
    GetClipBox(dc, &rc);
    o_rect("SetDCOrg", &rc);
    O(isect(dc, 20, 20, 60, 60));
    GetRgnBox(inq(dc), &rc);
    o_rect("IntersectVisRect at origin 5, 7", &rc);
    O(excl(dc, 0, 0, 30, 200));
    GetRgnBox(inq(dc), &rc);
    o_rect("ExcludeVisRect", &rc);
    SetMapMode(dc, MM_ANISOTROPIC);
    SetViewportExt(dc, 2, 2);
    O(isect(dc, 20, 20, 60, 25));
    GetRgnBox(inq(dc), &rc);
    o_rect("IntersectVisRect at 2:1", &rc);
    SetMapMode(dc, MM_TEXT);
    v = save(dc);
    O(v != 0);
    O(offv(dc, 3, 4));
    GetRgnBox(inq(dc), &rc);
    o_rect("OffsetVisRgn", &rc);
    O(rest(dc));
    GetRgnBox(inq(dc), &rc);
    o_rect("RestoreVisRgn", &rc);
    O(rest(dc));
    O(selvis(dc, 0));
    DeleteDC(dc);
    DeleteObject(r);

    sec("bounds");
    mono(32, 32);
#define GB(f) (SetRect(&rc, 0x5555, 0x5555, 0x5555, 0x5555), O(GetBoundsRect(mdc, &rc, f)), o_rect("rect", &rc))
    GB(0);
    O(SetBoundsRect(mdc, NULL, DCB_ENABLE));
    O(SetBoundsRect(mdc, NULL, 0));
    GB(0);
    PatBlt(mdc, 3, 4, 5, 6, BLACKNESS);
    GB(0);
    GB(DCB_RESET);
    GB(0);
    MoveTo(mdc, 5, 5);
    LineTo(mdc, 9, 12);
    GB(DCB_RESET);
    SetPixel(mdc, 7, 8, 0);
    GB(DCB_RESET);
    Rectangle(mdc, 3, 3, 10, 12);
    GB(DCB_RESET);
    Ellipse(mdc, 3, 3, 10, 12);
    GB(DCB_RESET);
    TextOut(mdc, 2, 2, "ab", 2);
    GB(DCB_RESET);
    SetRect(&rc, 1, 2, 3, 4);
    O(SetBoundsRect(mdc, &rc, DCB_ACCUMULATE));
    GB(0);
    SetRect(&rc, 5, 6, 7, 8);
    O(SetBoundsRect(mdc, &rc, DCB_ACCUMULATE));
    GB(0);
    O(SetBoundsRect(mdc, &rc, DCB_RESET | DCB_ACCUMULATE));
    GB(0);
    O(SetBoundsRect(mdc, NULL, DCB_DISABLE));
    PatBlt(mdc, 0, 0, 5, 6, BLACKNESS);
    GB(0);
    O(SetBoundsRect(mdc, NULL, DCB_RESET));
    GB(0);
    mono_free();
}

/** @brief Internal services by ordinal. */
static void sec_intern(void)
{
    typedef HANDLE (FAR PASCAL *PP1)(int);
    typedef int (FAR PASCAL *PP2)(HANDLE);
    typedef int (FAR PASCAL *PP3)(HANDLE, int, int);
    typedef int (FAR PASCAL *PP4)(HANDLE, int);
    PP1 create = (PP1)ORD(230);
    PP2 minq = (PP2)ORD(231), extract = (PP2)ORD(232), del = (PP2)ORD(235);
    PP3 insert = (PP3)ORD(233);
    PP4 size = (PP4)ORD(234);
    PWW init2 = (PWW)ORD(403);
    HANDLE q = create(4);
    HBRUSH b = CreateHatchBrush(3, 0);
    sec("pq");
    O(q != 0);
    if (q) {
        O(size(q, 0));
        O(insert(q, 5, 50) == (int)q);
        O(insert(q, 2, 20) == (int)q);
        O(insert(q, 9, 90) == (int)q);
        O(insert(q, 3, 30) == (int)q);
        O(minq(q));
        O(insert(q, 1, 10) == (int)q);
        O(size(q, 0));
        O(extract(q));
        O(extract(q));
        O(size(q, 2));
        O(size(q, -1));
        O(insert(q, 7, 70) == (int)q);
        O(minq(q));
        O(extract(q));
        O(extract(q));
        O(extract(q));
        O(extract(q));
        O(minq(q));
        O(del(q));
    }
    sec("init2");
    O(init2(b, 0));
    O(init2(b, 1));
    O(init2(b, 0));
    O(init2(b, 0xFFFF));
    O(init2(b, 0));
    O(DeleteObject(b));
}

/** @brief CreateDC's names. */
static void sec_names(void)
{
    HDC dc;
    sec("names");
    dc = CreateDC("DISPLAY", "x", "none", NULL);
    O(dc != 0);
    if (dc)
        DeleteDC(dc);
    dc = CreateIC("DISPLAY", "x", "none", NULL);
    O(dc != 0);
    if (dc)
        DeleteDC(dc);
    dc = CreateDC("display.drv", NULL, NULL, NULL);
    O(dc != 0);
    if (dc)
        DeleteDC(dc);
}


/** @brief Every way of drawing on a DC whose origin is not 0, as a window's
 *         is, plain and with a mapping (a blit that forgets the origin was
 *         invisible in all the other sections). */
static void sec_origin(void)
{
    typedef DWORD (FAR PASCAL *PORG)(HDC, int, int);
    static POINT t[3] = { { 2, 2 }, { 20, 6 }, { 8, 22 } };
    PORG setorg = (PORG)ORD(117);
    HDC s = CreateCompatibleDC(NULL);
    HBITMAP b = CreateBitmap(16, 16, 1, 1, NULL), old = SelectObject(s, b);
    HRGN r = CreateRectRgn(3, 4, 14, 12);
    HPEN wide = CreatePen(PS_SOLID, 4, 0), pold;
    WORD bits[16], k;
    int m;
    for (k = 0; k < 16; k++)
        bits[k] = k * 0x3A5B + 0x1021 * k * k;
    SetBitmapBits(b, 32, bits);
    sec("origin");
    mono(64, 64);
#define G(e) (setorg(mdc, 0, 0), white(), setorg(mdc, 9, 11), O(e), pic("moved"))
    for (m = 0; m < 2; m++) {
        if (m) {
            SetMapMode(mdc, MM_ANISOTROPIC);
            SetViewportExt(mdc, 2, 3);
            SetWindowExt(mdc, 1, 2);
            SetViewportOrg(mdc, 3, 1);
        }
        SelectObject(mdc, GetStockObject(BLACK_BRUSH));
        G(PatBlt(mdc, 2, 3, 7, 5, PATCOPY));
        G(BitBlt(mdc, 2, 3, 16, 16, s, 0, 0, SRCCOPY));
        G(StretchBlt(mdc, 2, 3, 24, 9, s, 0, 0, 16, 16, SRCCOPY));
        G(BitBlt(mdc, 20, 20, 10, 10, mdc, 0, 0, SRCINVERT));
        SelectObject(mdc, GetStockObject(NULL_BRUSH));
        G(Rectangle(mdc, 2, 3, 20, 15));
        G(Ellipse(mdc, 2, 3, 20, 15));
        G(RoundRect(mdc, 2, 3, 20, 15, 6, 6));
        G(Pie(mdc, 2, 3, 20, 15, 20, 3, 2, 3));
        G(Polygon(mdc, t, 3));
        G(Polyline(mdc, t, 3));
        G((MoveTo(mdc, 1, 1), LineTo(mdc, 20, 9)));
        pold = SelectObject(mdc, wide);
        G((MoveTo(mdc, 1, 1), LineTo(mdc, 20, 9)));
        G(Ellipse(mdc, 2, 3, 20, 15));
        SelectObject(mdc, pold);
        SelectObject(mdc, GetStockObject(BLACK_BRUSH));
        G(TextOut(mdc, 1, 2, "ab", 2));
        G(SetPixel(mdc, 4, 5, 0) == 0);
        G(GetPixel(mdc, 4, 5) == 0xFFFFFFL);
        G(PaintRgn(mdc, r));
        G(FrameRgn(mdc, r, GetStockObject(BLACK_BRUSH), 1, 2));
        G(InvertRgn(mdc, r));
        G((SelectClipRgn(mdc, r), PatBlt(mdc, 0, 0, 40, 40, BLACKNESS)));
        G(FloodFill(mdc, 5, 6, 0));
        SelectClipRgn(mdc, NULL);
    }
    setorg(mdc, 0, 0);
    mono_free();
    DeleteObject(wide);
    DeleteObject(r);
    SelectObject(s, old);
    DeleteObject(b);
    DeleteDC(s);
}

/**
 * @brief A hollow brush (NULL_BRUSH) in PatBlt and BitBlt: every raster
 *        operation here on the screen, a colour and a monochrome bitmap;
 *        for a black and a white destination, and a black and a white
 *        source, what the pixel is afterwards (a hex digit each: 0 black,
 *        F white, 7 anything else). SimCity's splash screen is under fills
 *        with it: the display driver has to leave the bits alone.
 */
static void sec_hollow(void)
{
    static const DWORD rops[] = {
        PATCOPY, PATINVERT, 0x00A000C9L, 0x00FA0089L, 0x00500325L, 0x000F0001L, 0x00A50065L, 0x005F00E9L,
        BLACKNESS, WHITENESS, DSTINVERT, 0x00AA0029L,
        PATPAINT, MERGECOPY, 0x00B8074AL, 0x00E20746L, 0x00CA0749L, SRCCOPY, SRCINVERT, SRCAND };
    int d, i, x, y;
    sec("hollow");
    for (d = 0; d < 3; d++) {
        HDC dc = d ? CreateCompatibleDC(hscr) : GetDC(NULL), src = CreateCompatibleDC(hscr);
        HBITMAP bm = d == 1 ? CreateCompatibleBitmap(hscr, 32, 32) : CreateBitmap(32, 32, 1, 1, NULL);
        HBITMAP sb = CreateCompatibleBitmap(hscr, 32, 32), was = 0, swas = SelectObject(src, sb);
        HBRUSH bwas;
        if (d)
            was = SelectObject(dc, bm);
        PatBlt(src, 0, 0, 32, 16, BLACKNESS);
        PatBlt(src, 0, 16, 32, 16, WHITENESS);
        bwas = SelectObject(dc, GetStockObject(NULL_BRUSH));
        for (i = 0; i < sizeof rops / sizeof rops[0]; i++) {
            BOOL r, needs = ((rops[i] >> 18) & 0x33) != ((rops[i] >> 16) & 0x33);
            WORD v = 0;
            PatBlt(dc, 0, 0, 16, 32, BLACKNESS);
            PatBlt(dc, 16, 0, 16, 32, WHITENESS);
            r = needs ? BitBlt(dc, 0, 0, 32, 32, src, 0, 0, rops[i]) : PatBlt(dc, 0, 0, 32, 32, rops[i]);
            for (y = 0; y < 2; y++)
                for (x = 0; x < 2; x++) {
                    COLORREF c = GetPixel(dc, 5 + 16 * x, 5 + 16 * y);
                    v = v << 4 | (c == 0 ? 0 : c == 0xFFFFFFL ? 15 : 7);
                }
            O(HIWORD(rops[i]));
            O(r);
            O(v);
        }
        SelectObject(dc, bwas);
        SelectObject(src, swas);
        if (d) {
            SelectObject(dc, was);
            DeleteDC(dc);
        } else
            ReleaseDC(NULL, dc);
        DeleteDC(src);
        DeleteObject(sb);
        DeleteObject(bm);
    }
}

static const PART all[] = {
    { "objects", sec_objects },
    { "getobject", sec_getobject },
    { "unrealize", sec_unrealize },
    { "attr", sec_attr },
    { "save", sec_save },
    { "savewhat", sec_savewhat },
    { "map", sec_map },
    { "region", sec_region },
    { "rectin", sec_rectin },
    { "shapergn", sec_shapergn },
    { "clip", sec_clip },
    { "bitmap", sec_bitmap },
    { "palette", sec_palette },
    { "draw", sec_draw },
    { "ic", sec_ic },
    { "dda", sec_dda },
    { "shapes", sec_shapes },
    { "pens", sec_pens },
    { "stretch", sec_stretch },
    { "stmap", sec_stmap },
    { "neg", sec_neg },
    { "ellall", sec_ellall },
    { "ellext", sec_ellext },
    { "wide", sec_wide },
    { "flood", sec_flood },
    { "user", sec_user },
    { "origin", sec_origin },
    { "intern", sec_intern },
    { "getdib", sec_getdib },
    { "dib", sec_dib },
    { "hugebits", sec_hugebits },
    { "names", sec_names },
    { "hollow", sec_hollow },
    { NULL, NULL }
};

int __cdecl tmain(void)
{
    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    out("GD18 start\r\n");
    hscr = GetDC(NULL);
    parts(all);
    ReleaseDC(NULL, hscr);
    out("GD18 done\r\n");
    return 0;
}
