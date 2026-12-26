/**
 * @file desk.c
 * @brief The desktop's pattern and wallpaper: WIN.INI [Desktop] Pattern,
 * Wallpaper, TileWallPaper, WallpaperOriginX and WallpaperOriginY, at the
 * start and when SystemParametersInfo changes them (SPI_SETDESKPATTERN,
 * SPI_SETDESKWALLPAPER; Control Panel's Desktop). What it looks like was
 * compared with 3.1's screens (boot-test case wallpaper).
 */
#include "user.h"

static HBRUSH pat_brush;                /* 0: the background colour alone */
static HBITMAP paper;                   /* 0: none */
static HPALETTE paper_pal;
static int paper_cx, paper_cy, paper_x, paper_y;
static BOOL paper_tile;
BOOL palette_device(void);

/**
 * @brief The pattern: eight numbers, the rows of 8 x 8 pixels.
 * @param s the numbers; NULL: WIN.INI's; "(None)" or no number: none
 */
BOOL desk_pattern(LPCSTR s)
{
    WORD rows[8];
    char b[64];
    HBITMAP m;
    int i, n = 0;
    BOOL any = FALSE;
    if (!s) {
        GetProfileString("Desktop", "Pattern", "", b, sizeof b);
        s = b;
    }
    if (pat_brush)
        delete_private(pat_brush);
    pat_brush = 0;
    for (i = 0; i < 8; i++)
        rows[i] = 0;
    for (; n < 8; n++) {
        while (*s == ' ' || *s == ',')
            s++;
        if (*s < '0' || *s > '9')
            break;
        for (i = 0; *s >= '0' && *s <= '9'; s++)
            i = i * 10 + *s - '0';
        rows[n] = (BYTE)i;
        any = TRUE;
    }
    if (!any)
        return TRUE;
    m = CreateBitmap(8, 8, 1, 1, rows);
    if (!m)
        return FALSE;
    pat_brush = CreatePatternBrush(m);
    DeleteObject(m);
    if (pat_brush)
        G_MAKEOBJECTPRIVATE(pat_brush, TRUE);
    return pat_brush != 0;
}

static void drop_paper(void)
{
    if (paper)
        delete_private(paper);
    if (paper_pal)
        delete_private(paper_pal);
    paper = 0;
    paper_pal = 0;
}

/** @brief The colours of a picture of up to 256, for a palette display. */
static HPALETTE paper_palette(BITMAPINFO __far *bi, UINT n)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(LOGPALETTE) + 256 * sizeof(PALETTEENTRY));
    LOGPALETTE __far *lp;
    HPALETTE h;
    UINT i;
    if (!g)
        return 0;
    lp = (LOGPALETTE __far *)GlobalLock(g);
    lp->palVersion = 0x300;
    lp->palNumEntries = n;
    for (i = 0; i < n; i++) {
        lp->palPalEntry[i].peRed = bi->bmiColors[i].rgbRed;
        lp->palPalEntry[i].peGreen = bi->bmiColors[i].rgbGreen;
        lp->palPalEntry[i].peBlue = bi->bmiColors[i].rgbBlue;
        lp->palPalEntry[i].peFlags = 0;
    }
    h = CreatePalette(lp);
    GlobalUnlock(g);
    GlobalFree(g);
    return h;
}

/**
 * @brief The wallpaper, a .BMP file.
 * @param s its name; NULL: WIN.INI's; "" or "(None)": none
 * @return FALSE: it cannot be shown (none then)
 */
BOOL desk_wallpaper(LPCSTR s)
{
    char name[144];
    OFSTRUCT of;
    BITMAPFILEHEADER fh;
    HFILE f;
    HGLOBAL g;
    BITMAPINFO __far *bi;
    BITMAPCOREHEADER __far *bc;
    LONG size;
    UINT n = 0, bits;
    HDC dc;
    HPALETTE old = 0;
    BOOL ok = FALSE;
    drop_paper();
    if (!s) {
        GetProfileString("Desktop", "Wallpaper", "", name, sizeof name);
        s = name;
    }
    if (!*s || !lstrcmpi(s, "(None)"))
        return TRUE;
    paper_tile = GetProfileInt("Desktop", "TileWallPaper", 0) != 0;
    paper_x = GetProfileInt("Desktop", "WallpaperOriginX", 0);
    paper_y = GetProfileInt("Desktop", "WallpaperOriginY", 0);
    f = OpenFile(s, &of, OF_READ | OF_SHARE_DENY_WRITE);
    if (f == HFILE_ERROR)
        return FALSE;
    size = _llseek(f, 0, 2) - (LONG)sizeof fh;
    _llseek(f, 0, 0);
    if (size < (LONG)sizeof(BITMAPCOREHEADER) || _lread(f, &fh, sizeof fh) != sizeof fh || fh.bfType != 0x4D42 ||
        fh.bfOffBits < sizeof fh || fh.bfOffBits > 0x8000L || (LONG)(fh.bfOffBits - sizeof fh) >= size ||
        (g = GlobalAlloc(GMEM_MOVEABLE, size)) == 0) {
        _lclose(f);
        return FALSE;
    }
    bi = (BITMAPINFO __far *)GlobalLock(g);
    if (_hread(f, (void _huge *)bi, size) == size) {
        bc = (BITMAPCOREHEADER __far *)bi;
        if (bi->bmiHeader.biSize == sizeof(BITMAPCOREHEADER)) {
            paper_cx = bc->bcWidth;
            paper_cy = bc->bcHeight;
            bits = 0;
        } else {
            paper_cx = (int)bi->bmiHeader.biWidth;
            paper_cy = (int)bi->bmiHeader.biHeight;
            bits = bi->bmiHeader.biBitCount;
            if (bits <= 8) {
                n = bi->bmiHeader.biClrUsed ? (UINT)bi->bmiHeader.biClrUsed : 1u << bits;
                if (n > 256)
                    n = 256;
            }
        }
        dc = CreateCompatibleDC(hdcScreen);
        if (dc && paper_cx > 0 && paper_cy > 0) {
            if (n && palette_device() && (paper_pal = paper_palette(bi, n)) != 0) {
                G_MAKEOBJECTPRIVATE(paper_pal, TRUE);
                old = SelectPalette(hdcScreen, paper_pal, FALSE);
                RealizePalette(hdcScreen);
            }
            paper = CreateDIBitmap(hdcScreen, (BITMAPINFOHEADER __far *)bi, CBM_INIT,
                                   (BYTE __far *)bi + (WORD)(fh.bfOffBits - sizeof fh), bi, DIB_RGB_COLORS);
            if (old)
                SelectPalette(hdcScreen, old, FALSE);
            if (paper) {
                G_MAKEOBJECTPRIVATE(paper, TRUE);
                ok = TRUE;
            }
        }
        if (dc)
            DeleteDC(dc);
    }
    GlobalUnlock(g);
    GlobalFree(g);
    _lclose(f);
    if (!ok)
        drop_paper();
    return ok;
}

/** @brief The start: what WIN.INI says. */
void desk_init(void)
{
    desk_pattern(NULL);
    desk_wallpaper(NULL);
}

/**
 * @brief The desktop's background into a DC whose origin is the screen's.
 * @param dc the DC
 * @param r the desktop's rectangle
 */
void desk_paint(HDC dc, const RECT __far *r)
{
    HBRUSH b = pat_brush ? pat_brush : sysbrush[COLOR_BACKGROUND], old;
    DWORD org;
    COLORREF tc, bc;
    HDC m;
    HBITMAP om;
    HPALETTE op = 0;
    RECT c;
    int x, y, x0, y0;
    if (!paper || !paper_tile) {
        /* the pattern aligned with the screen: a cache DC can come with
           the brush origin another user left (the gray caret's sets it
           to 1); 3.1's dithered desktop had one phase everywhere, w16's
           changed from one repaint to the next (boot-test cpclose) */
        UnrealizeObject(b);
        org = SetBrushOrg(dc, 0, 0);
        tc = SetTextColor(dc, syscolor[COLOR_BACKGROUND]);
        bc = SetBkColor(dc, syscolor[COLOR_WINDOWTEXT]);
        old = SelectObject(dc, b);
        PatBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, PATCOPY);
        SelectObject(dc, old);
        SetBkColor(dc, bc);
        SetTextColor(dc, tc);
        SetBrushOrg(dc, LOWORD(org), HIWORD(org));
    }
    if (!paper || (m = CreateCompatibleDC(dc)) == 0)
        return;
    if (paper_pal) {
        op = SelectPalette(dc, paper_pal, TRUE);
        RealizePalette(dc);
    }
    om = SelectObject(m, paper);
    if (paper_tile) {
        if (GetClipBox(dc, &c) == NULLREGION)
            c = *r;
        x0 = paper_x % paper_cx;
        y0 = paper_y % paper_cy;
        if (x0 > 0) x0 -= paper_cx;
        if (y0 > 0) y0 -= paper_cy;
        for (y = y0; y < r->bottom; y += paper_cy)
            for (x = x0; x < r->right; x += paper_cx)
                if (x < c.right && y < c.bottom && x + paper_cx > c.left && y + paper_cy > c.top)
                    BitBlt(dc, x, y, paper_cx, paper_cy, m, 0, 0, SRCCOPY);
    } else {
        x = paper_x ? paper_x : (r->right - paper_cx) / 2;
        y = paper_y ? paper_y : (r->bottom - paper_cy) / 2;
        BitBlt(dc, x, y, paper_cx, paper_cy, m, 0, 0, SRCCOPY);
    }
    SelectObject(m, om);
    DeleteDC(m);
    if (op)
        SelectPalette(dc, op, TRUE);
}
