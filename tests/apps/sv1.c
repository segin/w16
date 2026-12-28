/*
 * sv1.c - the display driver's depth as programs see it: device caps,
 * colours, raster operations, DIBs and (on a palette device) the palette
 * manager. Written for SVGA.DRV (drivers/svga): run on Windows 3.1's own
 * GDI and USER with SVGA.DRV in a mode, then on w16's GDI and USER with
 * it in the same mode, the two logs must be the same (tests/svga.sh; the
 * boot-test cases svga*): the 256-colour palette behaviour is then 3.1's
 * GDI's, observed on a palette device.
 *
 * Each section logs OBS lines (tklog.h): values, or a hash of the pixels
 * read back with GetPixel (an RGB each: what the program sees, whatever
 * the device's format). The image-list section checks its own pixels
 * (PASS/FAIL: masks, mask BitBlts, icons, GetBitmapBits, stretching, as
 * Win32s's COMCTL32 makes and draws a program's icons), the same answer
 * at every depth. Run from WIN.INI's load= line: a window of its
 * own is shown and activated (its palette in the foreground), and gone
 * at the end; then C:\SV1.END is made (tests/svga.sh waits for it: the
 * screen does not change while the sections run).
 */
#include <windows.h>
#include <shellapi.h>

#define TK_REF "sv1ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);
/* USER.459 (undocumented: Schulman et al., Undocumented Windows, ch. 6) */
extern DWORD FAR PASCAL DUMPICON(LPVOID, WORD FAR *, LPBYTE FAR *, LPBYTE FAR *);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static HINSTANCE hinst;
static HWND hw;
static HDC wdc, mdc;
static HBITMAP mbm, mold;
static int pal_dev;

static void zero(void *p, unsigned n)
{
    char *c = p;
    while (n--)
        *c++ = 0;
}

static WORD mix(WORD h, DWORD c)
{
    return (WORD)((h << 5) | (h >> 11)) + LOWORD(c) + HIWORD(c) * 3 + 1;
}

static void obsl(const char *name, DWORD v)
{
    out("OBS ");
    out(name);
    out("=");
    outhex(HIWORD(v));
    outhex(LOWORD(v));
    out("\r\n");
}

/* the pixels of [0, w) x [0, h) of dc, hashed */
static WORD hash(HDC dc, int x0, int y0, int w, int h)
{
    WORD hs = 0;
    int x, y;
    for (y = y0; y < y0 + h; y++)
        for (x = x0; x < x0 + w; x++)
            hs = mix(hs, GetPixel(dc, x, y));
    return hs;
}

/* the pixels as letters (each new colour the next letter, the colours
   listed): where two runs part (unchecked) */
static void rows(HDC dc, int x0, int y0, int w, int h, const char *name)
{
    DWORD seen[26];
    int ns = 0, x, y, k;
    char row[80];
    for (y = y0; y < y0 + h; y++) {
        for (x = 0; x < w && x < 79; x++) {
            DWORD c = GetPixel(dc, x0 + x, y);
            for (k = 0; k < ns && seen[k] != c; k++)
                ;
            if (k == ns && ns < 26)
                seen[ns++] = c;
            row[x] = (char)('a' + k);
        }
        row[x] = 0;
        out("ROW ");
        out(name);
        out(" ");
        out(row);
        out("\r\n");
    }
    for (k = 0; k < ns; k++) {
        out("COLOR ");
        out(name);
        out(" ");
        outhex(HIWORD(seen[k]));
        outhex(LOWORD(seen[k]));
        out("\r\n");
    }
}

static const COLORREF probe_colors[] = {
    0x000000L, 0xFFFFFFL, 0x808080L, 0xC0C0C0L, 0x0000FFL, 0x00FF00L, 0xFF0000L, 0x00FFFFL,
    0x123456L, 0x7F7F7FL, 0x408040L, 0xA0A0A4L, 0xF0FBFFL, 0xC0DCC0L, 0xF0CAA6L, 0x010203L,
    0x3F7FBFL, 0xFEFEFEL, 0x800000L, 0x008080L
};
#define NPROBE (sizeof probe_colors / sizeof probe_colors[0])

static void sec_caps(void)
{
    static const struct { int i; const char *n; } caps[] = {
        { HORZRES, "caps.horzres" }, { VERTRES, "caps.vertres" },
        { BITSPIXEL, "caps.bitspixel" }, { PLANES, "caps.planes" },
        { NUMCOLORS, "caps.numcolors" }, { RASTERCAPS, "caps.rastercaps" },
        { SIZEPALETTE, "caps.sizepalette" }, { NUMRESERVED, "caps.numreserved" },
        { COLORRES, "caps.colorres" }, { HORZSIZE, "caps.horzsize" },
        { VERTSIZE, "caps.vertsize" }, { LOGPIXELSX, "caps.logpixelsx" },
        { LOGPIXELSY, "caps.logpixelsy" }, { NUMPENS, "caps.numpens" },
        { NUMBRUSHES, "caps.numbrushes" }, { ASPECTX, "caps.aspectx" },
        { ASPECTXY, "caps.aspectxy" }, { TECHNOLOGY, "caps.technology" }
    };
    int i;
    for (i = 0; i < (int)(sizeof caps / sizeof caps[0]); i++)
        obs(caps[i].n, (WORD)GetDeviceCaps(wdc, caps[i].i));
    pal_dev = (GetDeviceCaps(wdc, RASTERCAPS) & RC_PALETTE) != 0;
    obs("sys.cxscreen", (WORD)GetSystemMetrics(SM_CXSCREEN));
    obs("sys.cyscreen", (WORD)GetSystemMetrics(SM_CYSCREEN));
}

static void sec_colors(void)
{
    char n[24];
    int i;
    for (i = 0; i < (int)NPROBE; i++) {
        wsprintf(n, "nearest.%06lX", probe_colors[i]);
        obsl(n, GetNearestColor(mdc, probe_colors[i]));
    }
    /* SetPixel's answer and the pixel read back */
    for (i = 0; i < (int)NPROBE; i++) {
        wsprintf(n, "setpixel.%06lX", probe_colors[i]);
        obsl(n, SetPixel(mdc, i, 0, probe_colors[i]));
        wsprintf(n, "getpixel.%06lX", probe_colors[i]);
        obsl(n, GetPixel(mdc, i, 0));
    }
    /* solid brushes: the 8 x 8 pattern of each (a dither or one colour) */
    for (i = 0; i < (int)NPROBE; i++) {
        HBRUSH b = CreateSolidBrush(probe_colors[i]), ob = SelectObject(mdc, b);
        PatBlt(mdc, 0, 8, 16, 16, PATCOPY);
        SelectObject(mdc, ob);
        DeleteObject(b);
        wsprintf(n, "brush.%06lX", probe_colors[i]);
        obs(n, hash(mdc, 0, 8, 16, 16));
    }
}

static void sec_rops(void)
{
    static const DWORD rops[] = { SRCCOPY, SRCPAINT, SRCAND, SRCINVERT, SRCERASE, NOTSRCCOPY,
                                  NOTSRCERASE, MERGECOPY, MERGEPAINT, PATCOPY, PATPAINT,
                                  PATINVERT, DSTINVERT, BLACKNESS, WHITENESS, 0x00B8074AL,
                                  0x00E20746L };
    HDC sdc = CreateCompatibleDC(wdc);
    HBITMAP sb = CreateCompatibleBitmap(wdc, 32, 16), so = SelectObject(sdc, sb);
    HBRUSH red = CreateSolidBrush(0x0000FFL), blue = CreateSolidBrush(0xFF0000L);
    HBRUSH hb = CreateHatchBrush(HS_DIAGCROSS, 0x00FF00L);
    char n[24];
    int i;
    for (i = 0; i < (int)(sizeof rops / sizeof rops[0]); i++) {
        HBRUSH o;
        /* source: left half red, right half white; destination: stripes */
        o = SelectObject(sdc, red);
        PatBlt(sdc, 0, 0, 16, 16, PATCOPY);
        SelectObject(sdc, o);
        PatBlt(sdc, 16, 0, 16, 16, WHITENESS);
        PatBlt(mdc, 0, 0, 32, 16, BLACKNESS);
        o = SelectObject(mdc, blue);
        PatBlt(mdc, 0, 0, 32, 8, PATCOPY);
        SelectObject(mdc, hb);
        BitBlt(mdc, 0, 0, 32, 16, sdc, 0, 0, rops[i]);
        SelectObject(mdc, o);
        wsprintf(n, "rop.%08lX", rops[i]);
        obs(n, hash(mdc, 0, 0, 32, 16));
    }
    /* monochrome <-> colour */
    {
        HDC bdc = CreateCompatibleDC(wdc);
        HBITMAP bb = CreateBitmap(32, 16, 1, 1, NULL), bo = SelectObject(bdc, bb);
        SetBkColor(sdc, 0x0000FFL);
        BitBlt(bdc, 0, 0, 32, 16, sdc, 0, 0, SRCCOPY);
        obs("c2m", hash(bdc, 0, 0, 32, 16));
        SetTextColor(mdc, 0x00FF00L);
        SetBkColor(mdc, 0xFF00FFL);
        BitBlt(mdc, 0, 0, 32, 16, bdc, 0, 0, SRCCOPY);
        obs("m2c", hash(mdc, 0, 0, 32, 16));
        SetTextColor(mdc, 0L);
        SetBkColor(mdc, 0xFFFFFFL);
        SelectObject(bdc, bo);
        DeleteObject(bb);
        DeleteDC(bdc);
    }
    /* text and lines */
    PatBlt(mdc, 0, 0, 32, 16, WHITENESS);
    SetTextColor(mdc, 0x800080L);
    TextOut(mdc, 1, 1, "Ag", 2);
    SetTextColor(mdc, 0L);
    obs("text", hash(mdc, 0, 0, 32, 16));
    rows(mdc, 0, 0, 32, 16, "text");
    PatBlt(mdc, 0, 0, 32, 16, WHITENESS);
    {
        HPEN p = CreatePen(PS_DOT, 1, 0x008000L), op = SelectObject(mdc, p);
        MoveTo(mdc, 0, 0);
        LineTo(mdc, 31, 15);
        LineTo(mdc, 31, 0);
        SelectObject(mdc, op);
        DeleteObject(p);
    }
    obs("lines", hash(mdc, 0, 0, 32, 16));
    rows(mdc, 0, 0, 32, 16, "lines");
    SelectObject(sdc, so);
    DeleteObject(sb);
    DeleteDC(sdc);
    DeleteObject(red);
    DeleteObject(blue);
    DeleteObject(hb);
}

/* a 16 x 16 DIB of n bits, set and read back in each format */
static void sec_dibs(void)
{
    static BYTE bits[16 * 16 * 3];
    static BYTE back[16 * 16 * 4];
    struct { BITMAPINFOHEADER h; RGBQUAD q[256]; } bi;
    static const WORD counts[] = { 1, 4, 8, 24 };
    char n[24];
    int x, y, i, j;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            bits[(y * 16 + x) * 3] = (BYTE)(x * 17);
            bits[(y * 16 + x) * 3 + 1] = (BYTE)(y * 17);
            bits[(y * 16 + x) * 3 + 2] = (BYTE)((x ^ y) * 17);
        }
    zero(&bi, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 16;
    bi.h.biHeight = 16;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 24;
    SetDIBits(mdc, mbm, 0, 16, bits, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS);
    /* (a 16-line DIB's lines are the bitmap's bottom 16) */
    obs("dib24.set", hash(mdc, 0, 16, 16, 16));
    rows(mdc, 0, 16, 16, 16, "dib24");
    for (i = 0; i < 4; i++) {
        WORD hs = 0;
        bi.h.biBitCount = counts[i];
        bi.h.biSizeImage = 0;
        bi.h.biClrUsed = 0;
        zero(back, sizeof back);
        obs(i == 0 ? "dib.get1" : i == 1 ? "dib.get4" : i == 2 ? "dib.get8" : "dib.get24",
            (WORD)GetDIBits(mdc, mbm, 0, 16, back, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS));
        for (j = 0; j < (int)sizeof back; j++)
            hs = mix(hs, back[j]);
        {   /* (unchecked: the first lines' bytes) */
            int nb = counts[i] == 24 ? 96 : counts[i] == 8 ? 32 : 16;
            out("BITS ");
            for (j = 0; j < nb; j++) {
                char h[3];
                h[0] = "0123456789ABCDEF"[back[j] >> 4];
                h[1] = "0123456789ABCDEF"[back[j] & 15];
                h[2] = 0;
                out(h);
            }
            out("\r\n");
        }
        /* on a palette device the pixels of colours outside the DC's
           palette (here the default one) came out of 3.1's GDI as
           black or as bytes that look like memory never set (24 bits:
           444546h, 40 41 42h, ...; 1 and 4 bits differ as much): its
           translation table holds nothing for them, so they are not
           compared (~; the 8-bit indexes and the colour tables are) */
        wsprintf(n, pal_dev && counts[i] != 8 ? "~dib.bits%d" : "dib.bits%d", counts[i]);
        obs(n, hs);
        if (counts[i] <= 8) {
            hs = 0;
            for (j = 0; j < (1 << counts[i]); j++)
                hs = mix(hs, *(DWORD *)&bi.q[j]);
            wsprintf(n, "dib.table%d", counts[i]);
            obs(n, hs);
        }
    }
    /* an 8-bit DIB with a colour table of its own, onto the screen */
    bi.h.biBitCount = 8;
    bi.h.biClrUsed = 16;
    for (j = 0; j < 16; j++) {
        bi.q[j].rgbRed = (BYTE)(j * 16);
        bi.q[j].rgbGreen = (BYTE)(255 - j * 16);
        bi.q[j].rgbBlue = (BYTE)(j * 8);
        bi.q[j].rgbReserved = 0;
    }
    for (j = 0; j < 256; j++)
        back[j] = (BYTE)(j & 15);
    SetDIBitsToDevice(wdc, 0, 0, 16, 16, 0, 0, 0, 16, back, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS);
    obs("dib8.screen", hash(wdc, 0, 0, 16, 16));
}

/* a palette device's palette manager */
static void sec_palette(void)
{
    struct { WORD v, n; PALETTEENTRY e[256]; } lp;
    PALETTEENTRY sys[256];
    HPALETTE pal, pal2, pal3, pal4, old;
    char n[24];
    WORD hs;
    int i;
    obs("pal.use", GetSystemPaletteUse(wdc));
    obs("pal.sysget", GetSystemPaletteEntries(wdc, 0, 256, sys));
    hs = 0;
    for (i = 0; i < 256; i++)
        hs = mix(hs, *(DWORD *)&sys[i]);
    obs("pal.sys0", hs);
    for (i = 0; i < 256; i++) {           /* (unchecked: every entry) */
        out("SYS ");
        outhex((WORD)i);
        out(" ");
        outhex(HIWORD(*(DWORD *)&sys[i]));
        outhex(LOWORD(*(DWORD *)&sys[i]));
        out("\r\n");
    }
    for (i = 0; i < 10; i++) {
        wsprintf(n, "pal.sys.%d", i);
        obsl(n, *(DWORD *)&sys[i]);
        wsprintf(n, "pal.sys.%d", 246 + i);
        obsl(n, *(DWORD *)&sys[246 + i]);
    }
    lp.v = 0x300;
    lp.n = 32;
    for (i = 0; i < 32; i++) {
        lp.e[i].peRed = (BYTE)(i * 8);
        lp.e[i].peGreen = (BYTE)(255 - i * 8);
        lp.e[i].peBlue = (BYTE)(i * 3 + 7);
        lp.e[i].peFlags = (BYTE)(i < 4 ? PC_RESERVED : i == 31 ? PC_NOCOLLAPSE : 0);
    }
    lp.e[5].peRed = lp.e[5].peGreen = lp.e[5].peBlue = 0;      /* black: collapses */
    lp.e[6].peRed = lp.e[6].peGreen = lp.e[6].peBlue = 255;    /* white */
    pal = CreatePalette((LOGPALETTE FAR *)&lp);
    old = SelectPalette(wdc, pal, FALSE);
    obs("pal.select.old", old == GetStockObject(DEFAULT_PALETTE));
    obs("pal.realize", RealizePalette(wdc));
    obs("pal.realize2", RealizePalette(wdc));
    GetSystemPaletteEntries(wdc, 0, 256, sys);
    hs = 0;
    for (i = 0; i < 256; i++)
        hs = mix(hs, *(DWORD *)&sys[i]);
    obs("pal.sys1", hs);
    for (i = 0; i < 32; i++) {
        wsprintf(n, "pal.near.%d", i);
        obs(n, GetNearestPaletteIndex(pal, RGB(lp.e[i].peRed, lp.e[i].peGreen, lp.e[i].peBlue)));
    }
    /* PALETTEINDEX and PALETTERGB on the window */
    for (i = 0; i < 32; i++) {
        SetPixel(wdc, i, 20, PALETTEINDEX(i));
        SetPixel(wdc, i, 21, PALETTERGB(lp.e[i].peRed, lp.e[i].peGreen, lp.e[i].peBlue));
        SetPixel(wdc, i, 22, RGB(lp.e[i].peRed, lp.e[i].peGreen, lp.e[i].peBlue));
    }
    obs("pal.pixidx", hash(wdc, 0, 20, 32, 1));
    obs("pal.pixrgbp", hash(wdc, 0, 21, 32, 1));
    obs("pal.pixrgb", hash(wdc, 0, 22, 32, 1));
    for (i = 0; i < 8; i++) {
        wsprintf(n, "pal.getpix.%d", i);
        obsl(n, GetPixel(wdc, i, 20));
    }
    {
        HBRUSH b = CreateSolidBrush(PALETTEINDEX(9)), ob = SelectObject(wdc, b);
        PatBlt(wdc, 0, 24, 16, 8, PATCOPY);
        SelectObject(wdc, ob);
        DeleteObject(b);
        obs("pal.brushidx", hash(wdc, 0, 24, 16, 8));
        obsl("pal.nearest.idx", GetNearestColor(wdc, PALETTEINDEX(9)));
        obsl("pal.nearest.rgbp", GetNearestColor(wdc, PALETTERGB(64, 192, 34)));
    }
    /* AnimatePalette: the reserved entries change in the system palette */
    for (i = 0; i < 4; i++) {
        lp.e[i].peRed = (BYTE)(200 + i);
        lp.e[i].peGreen = 10;
        lp.e[i].peBlue = 20;
    }
    AnimatePalette(pal, 0, 4, lp.e);
    GetSystemPaletteEntries(wdc, 0, 256, sys);
    hs = 0;
    for (i = 0; i < 256; i++)
        hs = mix(hs, *(DWORD *)&sys[i]);
    obs("pal.sys2", hs);
    obs("pal.pixidx2", hash(wdc, 0, 20, 4, 1));
    /* a second palette in the background */
    lp.n = 8;
    for (i = 0; i < 8; i++) {
        lp.e[i].peRed = (BYTE)(i * 30 + 5);
        lp.e[i].peGreen = 77;
        lp.e[i].peBlue = 199;
        lp.e[i].peFlags = 0;
    }
    pal2 = CreatePalette((LOGPALETTE FAR *)&lp);
    {
        HDC mem = CreateCompatibleDC(wdc);
        HPALETTE o2 = SelectPalette(mem, pal2, TRUE);
        obs("pal.realize.bk", RealizePalette(mem));
        GetSystemPaletteEntries(wdc, 0, 256, sys);
        hs = 0;
        for (i = 0; i < 256; i++)
            hs = mix(hs, *(DWORD *)&sys[i]);
        obs("pal.sys3", hs);
        SelectPalette(mem, o2, TRUE);
        DeleteDC(mem);
    }
    /* a realized palette made larger, and realized again with colours in
       its new entries */
    lp.n = 4;
    pal3 = CreatePalette((LOGPALETTE FAR *)&lp);
    SelectPalette(wdc, pal3, FALSE);
    obs("pal.small", RealizePalette(wdc));
    obs("pal.resize", ResizePalette(pal3, 200));
    for (i = 4; i < 200; i++) {
        lp.e[i].peRed = (BYTE)i;
        lp.e[i].peGreen = (BYTE)(i * 7);
        lp.e[i].peBlue = (BYTE)(i * 13);
        lp.e[i].peFlags = 0;
    }
    obs("pal.resize.set", SetPaletteEntries(pal3, 4, 196, &lp.e[4]));
    obs("pal.resize.realize", RealizePalette(wdc));
    GetSystemPaletteEntries(wdc, 0, 256, sys);
    hs = 0;
    for (i = 0; i < 256; i++)
        hs = mix(hs, *(DWORD *)&sys[i]);
    obs("pal.resize.sys", hs);
    for (i = 0; i < 200; i++)
        SetPixel(wdc, i, 20, PALETTEINDEX(i));
    obs("pal.resize.pixidx", hash(wdc, 0, 20, 200, 1));
    /* another, with more colours than there are entries */
    lp.n = 240;
    for (i = 0; i < 240; i++) {
        lp.e[i].peRed = (BYTE)(i * 11);
        lp.e[i].peGreen = (BYTE)(i * 3 + 1);
        lp.e[i].peBlue = (BYTE)(255 - i);
        lp.e[i].peFlags = 0;
    }
    pal4 = CreatePalette((LOGPALETTE FAR *)&lp);
    SelectPalette(wdc, pal4, FALSE);
    obs("pal.full", RealizePalette(wdc));
    GetSystemPaletteEntries(wdc, 0, 256, sys);
    hs = 0;
    for (i = 0; i < 256; i++) {
        hs = mix(hs, *(DWORD *)&sys[i]);
        out("COLOR ");                    /* (not compared: to see where they part) */
        outhex((WORD)i);
        out(" ");
        outhex(HIWORD(*(DWORD *)&sys[i]));
        outhex(LOWORD(*(DWORD *)&sys[i]));
        out("\r\n");
    }
    obs("pal.full.sys", hs);
    /* the one before in the foreground again */
    SelectPalette(wdc, pal3, FALSE);
    obs("pal.again", RealizePalette(wdc));
    GetSystemPaletteEntries(wdc, 0, 256, sys);
    hs = 0;
    for (i = 0; i < 256; i++) {
        hs = mix(hs, *(DWORD *)&sys[i]);
        out("COLOR ");
        outhex((WORD)i);
        out(" ");
        outhex(HIWORD(*(DWORD *)&sys[i]));
        outhex(LOWORD(*(DWORD *)&sys[i]));
        out("\r\n");
    }
    obs("pal.again.sys", hs);
    /* back to the default palette */
    SelectPalette(wdc, old, FALSE);
    obs("pal.realize.def", RealizePalette(wdc));
    DeleteObject(pal);
    DeleteObject(pal2);
    DeleteObject(pal3);
    DeleteObject(pal4);
}

/* an icon block (USER's HICON: a 12-byte header, the AND mask, the XOR
   bits; Program Manager copies it into .GRP files): its header, and its
   size as GlobalSize gives it (rounded by the global heap: unchecked) */
static void icon_block(const char *name, HICON h)
{
    char n[24];
    const WORD FAR *w;
    int i, k;
    for (k = 0; name[k] && k < 16; k++)
        n[k] = name[k];
    n[k++] = '.';
    n[k + 1] = 0;
    if (!h) {
        n[k] = '0';
        obs(n, 0);
        return;
    }
    w = (const WORD FAR *)GlobalLock((HGLOBAL)h);
    for (i = 0; i < 6; i++) {
        n[k] = (char)('a' + i);
        obs(n, w ? w[i] : 0xFFFF);
    }
    GlobalUnlock((HGLOBAL)h);
    out("OBS ~");
    out(name);
    out(".size=");
    outhex((WORD)GlobalSize((HGLOBAL)h));
    out("\r\n");
}

/* a bitmap's GetObject: its row bytes, planes and bits (then deleted) */
static void bitmap_obj(const char *name, HBITMAP b)
{
    BITMAP bm;
    char n[24];
    int k;
    for (k = 0; name[k] && k < 16; k++)
        n[k] = name[k];
    n[k++] = '.';
    n[k + 1] = 0;
    zero(&bm, sizeof bm);
    n[k] = 'g';
    obs(n, b ? GetObject(b, sizeof bm, (LPSTR)&bm) : 0xFFFF);
    n[k] = 'w';
    obs(n, bm.bmWidthBytes);
    n[k] = 'p';
    obs(n, bm.bmPlanes);
    n[k] = 'b';
    obs(n, bm.bmBitsPixel);
    if (b)
        DeleteObject(b);
}

/* icons and monochrome bitmaps at the display's depth: what Program
   Manager reads to cache icons in group files (ARCHITECTURE.md 9.6) */
static void sec_icons(void)
{
    static BYTE andb[128], xorb[32 * 32 * 4];
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } mono;
    int planes = GetDeviceCaps(wdc, PLANES), bits = GetDeviceCaps(wdc, BITSPIXEL);
    char path[160];
    int n;
    HDC m;
    unsigned i;
    for (i = 0; i < sizeof andb; i++)
        andb[i] = (BYTE)(i * 7);
    for (i = 0; i < sizeof xorb; i++)
        xorb[i] = (BYTE)(i * 13);
    {
        HICON h = CreateIcon(hinst, 32, 32, (BYTE)planes, (BYTE)bits, andb, xorb);
        icon_block("ic.create", h);
        if (h) {
            /* DumpIcon: the header's length, where the AND mask and the
               XOR bits are (offsets in the block), and the sizes: low word
               the AND mask's, high word the XOR bits' (Program Manager's
               cbANDPlane and cbXORPlane, observed in its group files) */
            LPBYTE p = (LPBYTE)GlobalLock((HGLOBAL)h), a = 0, x = 0;
            WORD len = 0;
            DWORD r = DUMPICON(p, &len, &a, &x);
            obs("ic.dump.len", len);
            obs("ic.dump.and", (WORD)(a - p));
            obs("ic.dump.xor", (WORD)(x - p));
            obs("ic.dump.lo", LOWORD(r));
            obs("ic.dump.hi", HIWORD(r));
            GlobalUnlock((HGLOBAL)h);
            DestroyIcon(h);
        }
    }
    n = GetSystemDirectory(path, sizeof path - 16);
    lstrcpy(path + n, "\\SVGA.DRV");
    {
        /* (its second icon: three images, 4-bit with 8 and 16 colours
           and 1-bit; the first is a lone 64 x 64 1-bit image, which 3.1
           makes a 32 x 32 1-bit icon and w16's USER a 64 x 64 one in the
           display's format: not looked into) */
        HICON h = ExtractIcon(hinst, path, 1);
        icon_block("ic.extract", (UINT)h > 1 ? h : 0);
        if ((UINT)h > 1)
            DestroyIcon(h);
    }
    bitmap_obj("bm.mono", CreateBitmap(32, 32, 1, 1, NULL));
    m = CreateCompatibleDC(wdc);
    bitmap_obj("bm.memcompat", CreateCompatibleBitmap(m, 32, 32));
    DeleteDC(m);
    bitmap_obj("bm.compat", CreateCompatibleBitmap(wdc, 32, 32));
    zero(&mono, sizeof mono);
    mono.h.biSize = sizeof(BITMAPINFOHEADER);
    mono.h.biWidth = 32;
    mono.h.biHeight = 32;
    mono.h.biPlanes = 1;
    mono.h.biBitCount = 1;
    mono.c[1].rgbRed = mono.c[1].rgbGreen = mono.c[1].rgbBlue = 255;
    bitmap_obj("bm.dibmono", CreateDIBitmap(wdc, &mono.h, CBM_INIT, andb,
                                            (BITMAPINFO FAR *)&mono, DIB_RGB_COLORS));
}

/* ---- image lists: what Win32s's COMCTL32 does with a program's icons
   (7-Zip's file list), at the display's depth. Each check compares every
   pixel with the colour it must have (GetNearestColor of a pure colour:
   the same answer at any depth), so its PASS needs no reference run. A
   16 x 16 picture: the left half red, the right blue, its top-left 6 x 6
   corner the transparent part (magenta in the colour picture, white in
   the mask); the destination green. */
#define IL_RED 0x0000FFL
#define IL_BLUE 0xFF0000L
#define IL_GREEN 0x00FF00L
#define IL_MAG 0xFF00FFL
#define IL_BLACK 0x000000L
#define IL_WHITE 0xFFFFFFL

static int il_corner(int x, int y) { return x < 6 && y < 6; }

/* the picture's colour at (x, y), its corner the colour given */
static COLORREF il_pic(int x, int y, COLORREF corner)
{
    return il_corner(x, y) ? corner : x < 8 ? IL_RED : IL_BLUE;
}

/* what a check wants at (x, y) */
enum { IL_MASK, IL_M2C, IL_DRAWN, IL_PIC, IL_HALF, IL_ONE };
static COLORREF il_want(int kind, int x, int y, COLORREF arg)
{
    switch (kind) {
    case IL_MASK: return il_corner(x, y) ? IL_WHITE : IL_BLACK;
    case IL_M2C: return il_corner(x, y) ? IL_GREEN : IL_RED;
    case IL_DRAWN: return il_pic(x, y, IL_GREEN);
    case IL_PIC: return il_pic(x, y, arg);
    case IL_HALF: return x < 4 ? IL_RED : IL_BLUE;
    }
    return arg;
}

/* every pixel of dc's [x0, x0 + w) x [y0, y0 + h) as il_want says
   (nearest colours): PASS, or FAIL with the first wrong pixel */
static void il_check(HDC dc, int x0, int y0, int w, int h, int kind, COLORREF arg,
                     const char *name)
{
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            COLORREF g = GetPixel(dc, x0 + x, y0 + y);
            COLORREF e = GetNearestColor(dc, il_want(kind, x, y, arg));
            if (g != e) {
                char b[96];
                wsprintf(b, "%s (%d,%d: %06lX, not %06lX)", (LPSTR)name, x, y, g, e);
                check(0, b);
                return;
            }
        }
    check(1, name);
}

/* [x, x + w) x [y, y + h) of dc filled with one colour */
static void il_fill(HDC dc, int x, int y, int w, int h, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c), o = SelectObject(dc, b);
    PatBlt(dc, x, y, w, h, PATCOPY);
    SelectObject(dc, o);
    DeleteObject(b);
}

/* the picture into dc at (0, 0), its corner the colour given */
static void il_paint(HDC dc, COLORREF corner)
{
    il_fill(dc, 0, 0, 8, 16, IL_RED);
    il_fill(dc, 8, 0, 8, 16, IL_BLUE);
    il_fill(dc, 0, 0, 6, 6, corner);
}

/* the mask and picture drawn on dst at (x, y) as an image list draws them */
static void il_draw(HDC dst, int x, int y, HDC img, HDC msk)
{
    COLORREF t = SetTextColor(dst, IL_BLACK), k = SetBkColor(dst, IL_WHITE);
    BitBlt(dst, x, y, 16, 16, msk, 0, 0, SRCAND);
    BitBlt(dst, x, y, 16, 16, img, 0, 0, SRCPAINT);
    SetTextColor(dst, t);
    SetBkColor(dst, k);
}

static void sec_imagelist(void)
{
    static BYTE bits[32 * 32 * 4], andb[128];
    HDC img = CreateCompatibleDC(wdc), msk = CreateCompatibleDC(wdc), dst = CreateCompatibleDC(wdc);
    HBITMAP ib = CreateCompatibleBitmap(wdc, 16, 16), mb = CreateBitmap(16, 16, 1, 1, NULL);
    HBITMAP db = CreateCompatibleBitmap(wdc, 32, 32);
    HBITMAP io = SelectObject(img, ib), mo = SelectObject(msk, mb), dob = SelectObject(dst, db);
    BITMAP bm;
    int x, y, ok;
    /* ImageList_AddMasked: the mask from the picture's magenta pixels
       (colour -> monochrome: the source's background colour 1) */
    il_paint(img, IL_MAG);
    il_check(img, 0, 0, 16, 16, IL_PIC, IL_MAG, "il.paint");
    SetBkColor(img, IL_MAG);
    BitBlt(msk, 0, 0, 16, 16, img, 0, 0, SRCCOPY);
    SetBkColor(img, IL_WHITE);
    il_check(msk, 0, 0, 16, 16, IL_MASK, 0, "il.c2m");
    /* the picture's masked part made black: DSna with the mask (text
       black, background white: the mask's 1 bits all ones) */
    BitBlt(img, 0, 0, 16, 16, msk, 0, 0, 0x00220326L);
    il_check(img, 0, 0, 16, 16, IL_PIC, IL_BLACK, "il.dsna");
    /* monochrome -> colour with the destination's colours: 1 bits the
       background colour, 0 bits the text colour */
    SetTextColor(dst, IL_RED);
    SetBkColor(dst, IL_GREEN);
    BitBlt(dst, 0, 0, 16, 16, msk, 0, 0, SRCCOPY);
    SetTextColor(dst, IL_BLACK);
    SetBkColor(dst, IL_WHITE);
    il_check(dst, 0, 0, 16, 16, IL_M2C, 0, "il.m2c");
    /* ImageList_Draw: SRCAND with the mask, SRCPAINT with the picture */
    il_fill(dst, 0, 0, 32, 32, IL_GREEN);
    il_draw(dst, 3, 5, img, msk);
    il_check(dst, 3, 5, 16, 16, IL_DRAWN, 0, "il.draw");
    il_fill(wdc, 0, 0, 32, 32, IL_GREEN);
    il_draw(wdc, 3, 5, img, msk);
    il_check(wdc, 3, 5, 16, 16, IL_DRAWN, 0, "il.draw.screen");
    /* the picture's bits through GetBitmapBits, and back into a bitmap of
       the same format (CreateBitmap; SetBitmapBits) */
    GetObject(ib, sizeof bm, (LPSTR)&bm);
    obs("il.bm.w", bm.bmWidthBytes);
    obs("il.bm.p", bm.bmPlanes);
    obs("il.bm.b", bm.bmBitsPixel);
    obs("il.bm.get", (WORD)GetBitmapBits(ib, sizeof bits, bits));
    {
        HBITMAP b2 = CreateBitmap(16, 16, bm.bmPlanes, bm.bmBitsPixel, bits), o2;
        HDC d2 = CreateCompatibleDC(wdc);
        o2 = SelectObject(d2, b2);
        il_check(d2, 0, 0, 16, 16, IL_PIC, IL_BLACK, "il.bits.create");
        PatBlt(d2, 0, 0, 16, 16, WHITENESS);
        obs("il.bm.set", (WORD)SetBitmapBits(b2, (DWORD)(WORD)(bm.bmWidthBytes * 16 * bm.bmPlanes), bits));
        il_check(d2, 0, 0, 16, 16, IL_PIC, IL_BLACK, "il.bits.set");
        SelectObject(d2, o2);
        DeleteObject(b2);
        DeleteDC(d2);
    }
    /* an icon of the display's format from such bits (32 x 32: the
       picture top left, the rest blue; the corner transparent: AND 1,
       XOR black), DrawIcon'd onto green */
    {
        HBITMAP b3 = CreateCompatibleBitmap(wdc, 32, 32), o3;
        HDC d3 = CreateCompatibleDC(wdc);
        HICON ic;
        o3 = SelectObject(d3, b3);
        il_fill(d3, 0, 0, 32, 32, IL_BLUE);
        BitBlt(d3, 0, 0, 16, 16, img, 0, 0, SRCCOPY);
        SelectObject(d3, o3);
        GetObject(b3, sizeof bm, (LPSTR)&bm);
        GetBitmapBits(b3, sizeof bits, bits);
        for (y = 0; y < 32; y++)
            for (x = 0; x < 4; x++)
                andb[y * 4 + x] = (BYTE)(y < 6 && x == 0 ? 0xFC : 0);
        ic = CreateIcon(hinst, 32, 32, (BYTE)bm.bmPlanes, (BYTE)bm.bmBitsPixel, andb, bits);
        il_fill(dst, 0, 0, 32, 32, IL_GREEN);
        DrawIcon(dst, 0, 0, ic);
        il_check(dst, 0, 0, 16, 16, IL_DRAWN, 0, "il.drawicon");
        il_check(dst, 16, 16, 16, 16, IL_ONE, IL_BLUE, "il.drawicon.rest");
        il_fill(wdc, 0, 0, 32, 32, IL_GREEN);
        DrawIcon(wdc, 0, 0, ic);
        il_check(wdc, 0, 0, 16, 16, IL_DRAWN, 0, "il.drawicon.screen");
        /* the icon drawn into a bitmap and read back (Win32s's icons:
           CreateCompatibleBitmap, DrawIcon, GetObject, GetBitmapBits) */
        o3 = SelectObject(d3, b3);
        il_fill(d3, 0, 0, 32, 32, IL_GREEN);
        DrawIcon(d3, 0, 0, ic);
        SelectObject(d3, o3);
        GetBitmapBits(b3, sizeof bits, bits);
        {
            HBITMAP b4 = CreateBitmap(32, 32, bm.bmPlanes, bm.bmBitsPixel, bits);
            o3 = SelectObject(d3, b4);
            il_check(d3, 0, 0, 16, 16, IL_DRAWN, 0, "il.drawicon.bits");
            SelectObject(d3, o3);
            DeleteObject(b4);
        }
        DestroyIcon(ic);
        DeleteObject(b3);
        DeleteDC(d3);
    }
    /* Win32s's way: the mask copied a pixel at a time (GetPixel and
       SetPixel on monochrome bitmaps), then drawn with StretchBlt at the
       same size (SRCAND with the mask, SRCINVERT with the picture), on a
       memory bitmap and on the screen */
    {
        HDC m2 = CreateCompatibleDC(wdc);
        HBITMAP mb2 = CreateBitmap(16, 16, 1, 1, NULL), om2 = SelectObject(m2, mb2);
        PatBlt(m2, 0, 0, 16, 16, BLACKNESS);
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++)
                SetPixel(m2, x, y, GetPixel(msk, x, y));
        il_check(m2, 0, 0, 16, 16, IL_MASK, 0, "il.pixmask");
        il_fill(dst, 0, 0, 32, 32, IL_GREEN);
        StretchBlt(dst, 3, 5, 16, 16, m2, 0, 0, 16, 16, SRCAND);
        StretchBlt(dst, 3, 5, 16, 16, img, 0, 0, 16, 16, SRCINVERT);
        il_check(dst, 3, 5, 16, 16, IL_DRAWN, 0, "il.stretchdraw");
        il_fill(wdc, 0, 0, 32, 32, IL_GREEN);
        StretchBlt(wdc, 3, 5, 16, 16, m2, 0, 0, 16, 16, SRCAND);
        StretchBlt(wdc, 3, 5, 16, 16, img, 0, 0, 16, 16, SRCINVERT);
        il_check(wdc, 3, 5, 16, 16, IL_DRAWN, 0, "il.stretchdraw.screen");
        SelectObject(m2, om2);
        DeleteObject(mb2);
        DeleteDC(m2);
    }
    /* an 8-bit DIB of the picture (colour table: 0 red, 1 blue, 2 green)
       into a bitmap with SetDIBits and onto the screen with
       SetDIBitsToDevice */
    {
        struct { BITMAPINFOHEADER h; RGBQUAD q[256]; } bi;
        zero(&bi, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = 16;
        bi.h.biHeight = 16;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = 8;
        bi.q[0].rgbRed = 255;
        bi.q[1].rgbBlue = 255;
        bi.q[2].rgbGreen = 255;
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++)
                bits[(15 - y) * 16 + x] = (BYTE)(il_corner(x, y) ? 2 : x < 8 ? 0 : 1);
        il_fill(img, 0, 0, 16, 16, IL_WHITE);
        SetDIBits(img, ib, 0, 16, bits, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS);
        il_check(img, 0, 0, 16, 16, IL_DRAWN, 0, "il.dib8");
        il_fill(wdc, 0, 0, 32, 32, IL_WHITE);
        SetDIBitsToDevice(wdc, 3, 5, 16, 16, 0, 0, 0, 16, bits, (BITMAPINFO FAR *)&bi,
                          DIB_RGB_COLORS);
        il_check(wdc, 3, 5, 16, 16, IL_DRAWN, 0, "il.dib8.screen");
    }
    /* StretchBlt halving the picture and the mask */
    SetStretchBltMode(dst, COLORONCOLOR);
    il_paint(img, IL_RED);
    StretchBlt(dst, 0, 0, 8, 8, img, 0, 0, 16, 16, SRCCOPY);
    il_check(dst, 0, 0, 8, 8, IL_HALF, 0, "il.stretch");
    {
        HDC m2 = CreateCompatibleDC(wdc);
        HBITMAP mb2 = CreateBitmap(8, 8, 1, 1, NULL), om2 = SelectObject(m2, mb2);
        SetStretchBltMode(m2, BLACKONWHITE);
        StretchBlt(m2, 0, 0, 8, 8, msk, 0, 0, 16, 16, SRCCOPY);
        /* (the mask halved: its corner 3 x 3 white) */
        ok = 1;
        for (y = 0; y < 8 && ok; y++)
            for (x = 0; x < 8 && ok; x++)
                ok = (GetPixel(m2, x, y) & 0xFFFFFFL) == (x < 3 && y < 3 ? IL_WHITE : IL_BLACK);
        check(ok, "il.stretch.mono");
        SelectObject(m2, om2);
        DeleteObject(mb2);
        DeleteDC(m2);
    }
    SelectObject(img, io);
    SelectObject(msk, mo);
    SelectObject(dst, dob);
    DeleteObject(ib);
    DeleteObject(mb);
    DeleteObject(db);
    DeleteDC(img);
    DeleteDC(msk);
    DeleteDC(dst);
}

int __cdecl tmain(void)
{
    MSG m;
    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    out("SV1 start\r\n");
    hw = CreateWindow("static", "SV1", WS_POPUP | WS_VISIBLE, 0, 0, 64, 40, NULL, NULL, hinst, NULL);
    ShowWindow(hw, SW_SHOWNORMAL);
    SetActiveWindow(hw);
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessage(&m);
    wdc = GetDC(hw);
    mdc = CreateCompatibleDC(wdc);
    mbm = CreateCompatibleBitmap(wdc, 32, 32);
    mold = SelectObject(mdc, mbm);
    out("SV1 caps\r\n");
    sec_caps();
    out("SV1 colors\r\n");
    sec_colors();
    out("SV1 rops\r\n");
    sec_rops();
    out("SV1 dibs\r\n");
    sec_dibs();
    out("SV1 icons\r\n");
    sec_icons();
    out("SV1 imagelist\r\n");
    sec_imagelist();
    if (pal_dev) {
        out("SV1 palette\r\n");
        sec_palette();
    }
    SelectObject(mdc, mold);
    DeleteObject(mbm);
    DeleteDC(mdc);
    ReleaseDC(hw, wdc);
    DestroyWindow(hw);
    out("SV1 done\r\n");
    _lclose(_lcreat("C:\\SV1.END", 0));
    return failures;
}
