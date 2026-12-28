/**
 * @file desk.c
 * @brief The desktop's pattern and wallpaper: WIN.INI [Desktop] Pattern,
 * Wallpaper, TileWallPaper, WallpaperOriginX and WallpaperOriginY, at the
 * start and when SystemParametersInfo changes them (SPI_SETDESKPATTERN,
 * SPI_SETDESKWALLPAPER; Control Panel's Desktop). What it looks like was
 * compared with 3.1's screens (boot-test case wallpaper).
 */
#include "user.h"

/** The pattern; 0: the background colour alone. */
static HBRUSH pat_brush;
/** The wallpaper, 0 for none, and its colours on a palette display. */
static HBITMAP paper;
static HPALETTE paper_pal;
/** Its size, its place (WallpaperOriginX, Y) and whether it is tiled. */
static int paper_cx, paper_cy, paper_x, paper_y;
static BOOL paper_tile;

BOOL palette_device(void);

/** A .BMP file's first two bytes, "BM". */
#define BMP_MAGIC       0x4D42
/** The farthest a picture's bits can begin: its header and colours are read
    through one segment. */
#define BMP_MAXOFFBITS  0x8000L
/** The most colours a palette display's wallpaper brings. */
#define MAXCOLORS       256
/** The rows of a pattern. */
#define PATROWS         8

/**
 * @brief Reads a pattern's numbers, with spaces or commas between them.
 * @param s    the text
 * @param rows receives them, 0 for those that are missing
 * @return how many there are, at most PATROWS; other text ends them
 */
static int pattern_rows(LPCSTR s, WORD *rows)
{
    int i, n, count = 0;
    for (n = 0; n < PATROWS; n++) {
        while (*s == ' ' || *s == ',')
            s++;
        if (*s >= '0' && *s <= '9')
            count++;
        for (i = 0; *s >= '0' && *s <= '9'; s++)
            i = i * 10 + *s - '0';
        rows[n] = (BYTE)i;
    }
    return count;
}

/**
 * @brief Sets the pattern: eight numbers, the rows of 8 x 8 pixels.
 * @param s the numbers; NULL: WIN.INI's; "(None)" or no number: none
 * @return FALSE if there is no memory for it (none then)
 */
BOOL desk_pattern(LPCSTR s)
{
    WORD rows[PATROWS];
    char b[64];
    HBITMAP m;
    if (!s) {
        GetProfileString("Desktop", "Pattern", "", b, sizeof b);
        s = b;
    }
    if (pat_brush)
        delete_private(pat_brush);
    pat_brush = 0;
    if (!pattern_rows(s, rows))
        return TRUE;
    m = CreateBitmap(8, PATROWS, 1, 1, rows);
    if (!m)
        return FALSE;
    pat_brush = CreatePatternBrush(m);
    DeleteObject(m);
    if (pat_brush)
        G_MAKEOBJECTPRIVATE(pat_brush, TRUE);
    return pat_brush != 0;
}

/** @brief Frees the wallpaper: none then. */
static void drop_paper(void)
{
    if (paper)
        delete_private(paper);
    if (paper_pal)
        delete_private(paper_pal);
    paper = 0;
    paper_pal = 0;
}

/**
 * @brief Makes a palette of a picture's colours.
 * @param bi the picture's header and colours
 * @param n  their number, at most MAXCOLORS
 * @return the palette, 0 if there is no memory
 */
static HPALETTE paper_palette(const BITMAPINFO __far *bi, UINT n)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(LOGPALETTE) + n * sizeof(PALETTEENTRY));
    LOGPALETTE __far *lp;
    PALETTEENTRY __far *e;
    const RGBQUAD __far *q = bi->bmiColors;
    HPALETTE h;
    UINT i;
    if (!g)
        return 0;
    lp = (LOGPALETTE __far *)GlobalLock(g);
    lp->palVersion = 0x300;
    lp->palNumEntries = n;
    for (i = 0, e = lp->palPalEntry; i < n; i++, e++, q++) {
        e->peRed = q->rgbRed;
        e->peGreen = q->rgbGreen;
        e->peBlue = q->rgbBlue;
        e->peFlags = 0;
    }
    h = CreatePalette(lp);
    GlobalUnlock(g);
    GlobalFree(g);
    return h;
}

/**
 * @brief Reads a .BMP file but for its file header.
 * @param name the file
 * @param bits receives the offset of the picture's bits in the block
 * @return the block, which begins with the picture's header; 0 if it is no
 *         such file, cannot be read, or there is no memory
 */
static HGLOBAL read_bmp(LPCSTR name, WORD *bits)
{
    OFSTRUCT of;
    BITMAPFILEHEADER fh;
    LONG size;
    HGLOBAL g = 0;
    HFILE f = OpenFile(name, &of, OF_READ | OF_SHARE_DENY_WRITE);
    if (f == HFILE_ERROR)
        return 0;
    size = _llseek(f, 0, 2) - (LONG)sizeof fh;
    _llseek(f, 0, 0);
    if (size >= (LONG)sizeof(BITMAPCOREHEADER) && _lread(f, &fh, sizeof fh) == sizeof fh &&
        fh.bfType == BMP_MAGIC && fh.bfOffBits >= sizeof fh && fh.bfOffBits <= BMP_MAXOFFBITS &&
        (LONG)(fh.bfOffBits - sizeof fh) < size)
        g = GlobalAlloc(GMEM_MOVEABLE, size);
    if (g) {
        *bits = (WORD)(fh.bfOffBits - sizeof fh);
        if (_hread(f, (void _huge *)GlobalLock(g), size) != size) {
            GlobalUnlock(g);
            GlobalFree(g);
            g = 0;
        } else
            GlobalUnlock(g);
    }
    _lclose(f);
    return g;
}

/**
 * @brief Takes a picture's size from its header, either kind.
 * @param bi the header
 * @return the number of its colours; 0 for one of more than 256, or with the
 *         older header (BITMAPCOREHEADER)
 */
static UINT paper_size(const BITMAPINFO __far *bi)
{
    const BITMAPINFOHEADER __far *h = &bi->bmiHeader;
    UINT n;
    if (h->biSize == sizeof(BITMAPCOREHEADER)) {
        paper_cx = ((const BITMAPCOREHEADER __far *)h)->bcWidth;
        paper_cy = ((const BITMAPCOREHEADER __far *)h)->bcHeight;
        return 0;
    }
    paper_cx = (int)h->biWidth;
    paper_cy = (int)h->biHeight;
    if (h->biBitCount > 8)
        return 0;
    n = h->biClrUsed ? (UINT)h->biClrUsed : 1u << h->biBitCount;
    return min(n, MAXCOLORS);
}

/**
 * @brief Makes the wallpaper of a picture: paper, its size and, on a palette
 *        display, paper_pal.
 * @param bi   the picture's header and colours
 * @param bits its bits
 */
static void make_paper(BITMAPINFO __far *bi, const BYTE __far *bits)
{
    UINT n = paper_size(bi);
    HPALETTE old = 0;
    if (paper_cx <= 0 || paper_cy <= 0)
        return;
    if (n && palette_device() && (paper_pal = paper_palette(bi, n)) != 0) {
        G_MAKEOBJECTPRIVATE(paper_pal, TRUE);
        old = SelectPalette(hdcScreen, paper_pal, FALSE);
        RealizePalette(hdcScreen);
    }
    paper = CreateDIBitmap(hdcScreen, &bi->bmiHeader, CBM_INIT, bits, bi, DIB_RGB_COLORS);
    if (old)
        SelectPalette(hdcScreen, old, FALSE);
    if (paper)
        G_MAKEOBJECTPRIVATE(paper, TRUE);
}

/**
 * @brief Sets the wallpaper, a .BMP file.
 * @param s its name; NULL: WIN.INI's; "" or "(None)": none
 * @return FALSE: it cannot be shown (none then)
 */
BOOL desk_wallpaper(LPCSTR s)
{
    char name[144];
    HGLOBAL g;
    BYTE __far *p;
    WORD bits;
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
    g = read_bmp(s, &bits);
    if (!g)
        return FALSE;
    p = (BYTE __far *)GlobalLock(g);
    make_paper((BITMAPINFO __far *)p, p + bits);
    GlobalUnlock(g);
    GlobalFree(g);
    if (!paper)
        drop_paper();                   /* (its palette) */
    return paper != 0;
}

/** @brief The start: what WIN.INI says. */
void desk_init(void)
{
    desk_pattern(NULL);
    desk_wallpaper(NULL);
}

/**
 * @brief Fills the desktop with the pattern, or the background colour.
 *
 * The pattern is aligned with the screen: a cache DC can come with the brush
 * origin another user left (the gray caret's sets it to 1); 3.1's dithered
 * desktop had one phase everywhere, w16's changed from one repaint to the
 * next (boot-test cpclose).
 * @param dc the DC, left as it was
 * @param r  the desktop's rectangle
 */
static void paint_pattern(HDC dc, const RECT __far *r)
{
    HBRUSH b = pat_brush ? pat_brush : sysbrush[COLOR_BACKGROUND], old;
    DWORD org;
    COLORREF tc, bc;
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

/**
 * @brief The first tile that reaches into the part to be painted.
 * @param origin the wallpaper's origin
 * @param size   a tile's size
 * @param from   where that part begins
 * @return the tile's place, at or before the screen's edge
 */
static int first_tile(int origin, int size, int from)
{
    int at = origin % size;
    if (at > 0)
        at -= size;
    if (from > at)
        at += (from - at) / size * size;
    return at;
}

/**
 * @brief Covers the desktop with the wallpaper, only the tiles that reach
 *        into the clip box.
 * @param dc the DC
 * @param m  a memory DC with the wallpaper
 * @param r  the desktop's rectangle
 */
static void paint_tiles(HDC dc, HDC m, const RECT __far *r)
{
    RECT c;
    int x, y, x0, right, bottom;
    switch (GetClipBox(dc, &c)) {
    case NULLREGION:
        return;
    case ERROR:
        c = *r;
    }
    x0 = first_tile(paper_x, paper_cx, c.left);
    right = min(c.right, r->right);
    bottom = min(c.bottom, r->bottom);
    for (y = first_tile(paper_y, paper_cy, c.top); y < bottom; y += paper_cy)
        for (x = x0; x < right; x += paper_cx)
            BitBlt(dc, x, y, paper_cx, paper_cy, m, 0, 0, SRCCOPY);
}

/**
 * @brief Paints the desktop's background: the pattern, where no tiled
 *        wallpaper covers it, then the wallpaper, in the middle unless
 *        WIN.INI gives its place.
 * @param dc the DC, its origin the screen's
 * @param r  the desktop's rectangle
 */
void desk_paint(HDC dc, const RECT __far *r)
{
    HDC m;
    HBITMAP old;
    HPALETTE pal = 0;
    if (!paper || !paper_tile)
        paint_pattern(dc, r);
    if (!paper || (m = CreateCompatibleDC(dc)) == 0)
        return;
    if (paper_pal) {
        pal = SelectPalette(dc, paper_pal, TRUE);
        RealizePalette(dc);
    }
    old = SelectObject(m, paper);
    if (paper_tile)
        paint_tiles(dc, m, r);
    else
        BitBlt(dc, paper_x ? paper_x : (r->right - paper_cx) / 2,
               paper_y ? paper_y : (r->bottom - paper_cy) / 2, paper_cx, paper_cy, m, 0, 0, SRCCOPY);
    SelectObject(m, old);
    DeleteDC(m);
    if (pal)
        SelectPalette(dc, pal, TRUE);
}
