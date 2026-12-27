/*
 * pkscr.c - SVGA.DRV's packed-pixel modes: surfaces, pixels, colours, and
 * the screen's memory through the VBE display windows or the linear frame
 * buffer.
 *
 * A colour memory bitmap is one plane of bmBitsPixel 8, 16 or 24, a line
 * bmWidthBytes long (GDI rounds it to a word), pixels left to right, the
 * bytes of a pixel low first; lines split into 64K segments as the DDK's
 * PBITMAP says (bmScanSegment lines a segment, __AHINCR apart). The screen
 * is the same with the VBE mode's bytes a line; a 32-bit screen pixel
 * holds a 24-bit bitmap pixel and a 0 byte.
 *
 * The screen's memory is reached a span at a time: the byte offset
 * y * pitch + x * bytes (32 bits: a 1920 x 1080 screen at 24 bits is 6 MB)
 * splits into a window position and an offset in the window (VBE 05h; the
 * granularity may be smaller than the 64K window, and a line may cross
 * from one window position to the next anywhere, also in a pixel's
 * middle), or, with the linear frame buffer, into one of the selectors of
 * 64K that vbe.c set over it. The window position each window shows is
 * kept, so a switch costs a BIOS call only when the position changes;
 * the cursor (at interrupt time) only draws when no drawing is under way
 * (cursor.c's busy), so it never moves a window under the drawing code.
 * A granularity that is a power of two (every BIOS seen) splits the
 * offset with shifts; any other with a division. With one window for
 * reading and writing, a copy from the screen to the screen goes a band
 * of lines at a time through a buffer the size of the window, so the
 * window does not move back and forth at every line (in Standard mode on
 * an 80286 each move is a return to real mode).
 */
#include "vga.h"

BYTE pk_lfb;
WORD pk_lfb_sel;
WORD pk_win_sel[2];
DWORD pk_gran = 0x10000L, pk_winsize = 0x10000L;
BYTE pk_rwin, pk_wwin;
static long bank[2] = { -1, -1 };
static BYTE gshift;                     /* pk_gran's log2 when a power of two, else 0 */

void pk_bank_reset(void)
{
    BYTE i;
    bank[0] = bank[1] = -1;
    gshift = 0;
    for (i = 10; i <= 16; i++)
        if (pk_gran == 1L << i)
            gshift = i;
}

/* ---- pixels ---- */

void pk_pix_store(BYTE *p, PIXV v)
{
    p[0] = (BYTE)v;
    if (pk_Bpp > 1)
        p[1] = (BYTE)(v >> 8);
    if (pk_Bpp > 2)
        p[2] = (BYTE)(v >> 16);
}

PIXV pk_pix_load(const BYTE *p)
{
    PIXV v = p[0];
    if (pk_Bpp > 1)
        v |= (PIXV)p[1] << 8;
    if (pk_Bpp > 2)
        v |= (PIXV)p[2] << 16;
    return v;
}

/* a component (0-255) in a field of sz bits */
static PIXV field(BYTE c, BYTE sz, BYTE pos)
{
    return (PIXV)(c >> (8 - sz)) << pos;
}

static BYTE unfield(PIXV p, BYTE sz, BYTE pos)
{
    WORD v = (WORD)(p >> pos) & ((1 << sz) - 1);
    /* the field's bits repeated below it: 31 -> 255, 63 -> 255 */
    v <<= 8 - sz;
    return (BYTE)(v | (v >> sz));
}

PIXV pk_rgb_pix(COLORREF c)
{
    return field(GetRValue(c), pk_rs, pk_rp) | field(GetGValue(c), pk_gs, pk_gp) |
           field(GetBValue(c), pk_bs, pk_bp);
}

COLORREF pk_pix_rgb(PIXV p)
{
    if (pk_bpp == 8) {
        BYTE i = (BYTE)p;
        return RGB(pk_pal[i][2], pk_pal[i][1], pk_pal[i][0]);
    }
    return RGB(unfield(p, pk_rs, pk_rp), unfield(p, pk_gs, pk_gp), unfield(p, pk_bs, pk_bp));
}

/* squared distance of two colours */
static DWORD dist(COLORREF a, COLORREF b)
{
    int dr = GetRValue(a) - GetRValue(b), dg = GetGValue(a) - GetGValue(b);
    int db = GetBValue(a) - GetBValue(b);
    return (DWORD)((WORD)(dr * dr)) + (WORD)(dg * dg) + (WORD)(db * db);
}

int pk_near_static(COLORREF c)
{
    int i, best = 0;
    DWORD bd = 0xFFFFFFFFL;
    c &= 0xFFFFFFL;
    for (i = 0; i < 20; i++) {
        int k = i < 10 ? i : i + 236;
        DWORD d = dist(c, RGB(pk_pal[k][2], pk_pal[k][1], pk_pal[k][0]));
        if (d < bd) {
            bd = d;
            best = k;
            if (!d)
                break;
        }
    }
    return best;
}

/* the nearest of all 256 entries; 24-bit DIBs on a palette device (the
   DDK has the driver ask GDI, DeviceColorMatch; this driver matches with
   its own copy of the palette, the same choice). A cache of the last
   colours asked for: DIBs repeat their colours. */
#define NCACHE 64
static DWORD ncol[NCACHE];
static BYTE nidx[NCACHE], nvalid[NCACHE];

void pk_near_reset(void)
{
    int i;
    for (i = 0; i < NCACHE; i++)
        nvalid[i] = 0;
}

int pk_near_any(COLORREF c)
{
    int i, best = 0, h, r, g, b;
    DWORD bd = 0xFFFFFFFFL;
    c &= 0xFFFFFFL;
    r = GetRValue(c);
    g = GetGValue(c);
    b = GetBValue(c);
    h = (r * 7 + g * 3 + b) & (NCACHE - 1);
    if (nvalid[h] && ncol[h] == c)
        return nidx[h];
    /* (dist's sum, the components taken from the palette as they are) */
    for (i = 0; i < 256; i++) {
        int dr = r - pk_pal[i][2], dg = g - pk_pal[i][1], db = b - pk_pal[i][0];
        DWORD d = (DWORD)((WORD)(dr * dr)) + (WORD)(dg * dg) + (WORD)(db * db);
        if (d < bd) {
            bd = d;
            best = i;
            if (!d)
                break;
        }
    }
    ncol[h] = c;
    nidx[h] = (BYTE)best;
    nvalid[h] = 1;
    return best;
}

/* a physical colour's pixel and monochrome value */
PIXV pk_pcpix(DWORD pc)
{
    if (pc & PC_IDXFLAG)
        return pk_xlat[(BYTE)pc];
    return (PIXV)(pc & 0xFFFFFFL);
}

int pk_pcmono(DWORD pc)
{
    if (pc & PC_IDXFLAG)
        return rgb_mono(pk_pix_rgb(pk_xlat[(BYTE)pc]));
    return (int)(pc >> 24) & 1;
}

/* ---- surfaces ---- */

int pk_surf_get(SURF *s, LPVOID dev)
{
    LPPBITMAP b = (LPPBITMAP)dev;
    if (b->bmType != 0) {
        if (!enabled)
            return 0;
        s->planes = 0;
        s->screen = s->shown = 1;
        s->width = scr_w;
        s->height = scr_h;
        s->wbytes = pk_pitch;
        s->sel = 0;
        s->off = 0;
        s->scanseg = 0;
        s->segincr = 0;
        s->fill = 0;
        s->bpp = pk_bpp;
        s->Bpp = pk_Bpp;
        return 1;
    }
    s->screen = s->shown = 0;
    if (b->bmPlanes == 1 && b->bmBitsPixel == 1) {
        s->planes = 1;
        s->bpp = 1;
        s->Bpp = 0;
    } else if (b->bmPlanes == 1 && b->bmBitsPixel == pk_bpp) {
        s->planes = 0;
        s->bpp = pk_bpp;
        s->Bpp = pk_Bpp;
    } else
        return 0;
    s->width = b->bmWidth;
    s->height = b->bmHeight;
    s->wbytes = b->bmWidthBytes;
    s->sel = SELECTOROF(b->bmBits);
    s->off = OFFSETOF(b->bmBits);
    s->scanseg = b->bmScanSegment;
    s->segincr = b->bmSegmentIndex ? (WORD)b->bmSegmentIndex : ahincr;
    s->fill = b->bmFillBytes;
    if ((DWORD)s->wbytes * s->height + s->off <= 0x10000L)
        s->scanseg = 0;
    return 1;
}

BYTE __far *pk_line(SURF *s, int y)
{
    if (!s->scanseg)
        return (BYTE __far *)MK_FP(s->sel, s->off + (WORD)y * s->wbytes);
    {
        WORD seg = (WORD)(y / s->scanseg), row = (WORD)(y % s->scanseg);
        return (BYTE __far *)MK_FP(s->sel + seg * s->segincr,
                                   (seg ? 0 : s->off) + row * s->wbytes);
    }
}

/* ---- the screen's memory ---- */

/* a pointer to the screen byte at off, and the bytes from there that the
   same window position or selector reaches (*avail) */
static BYTE __far *scr_at(DWORD off, int write, WORD *avail)
{
    WORD o;
    if (pk_lfb) {
        o = (WORD)off;
        *avail = o ? (WORD)(0 - o) : 0xFFFF;
        return (BYTE __far *)MK_FP(pk_lfb_sel + (WORD)(off >> 16) * ahincr, o);
    }
    {
        int w = write ? pk_wwin : pk_rwin;
        WORD hi = (WORD)(off >> 16), lo = (WORD)off;
        long b;
        DWORD left;
        if (gshift == 16) {
            b = hi;
            o = lo;
        } else if (gshift && hi < (WORD)(1 << gshift)) {
            b = (WORD)((hi << (16 - gshift)) | (lo >> gshift));
            o = lo & (WORD)(pk_gran - 1);
        } else {
            b = (long)(off / pk_gran);
            o = (WORD)(off - (DWORD)b * pk_gran);
        }
        if (bank[w] != b) {
            int10(0x4F05, w, 0, (WORD)b);
            bank[w] = b;
            if (pk_rwin == pk_wwin)
                bank[!w] = -1;
        }
        left = pk_winsize - o;
        *avail = left >= 0xFFFFL ? 0xFFFF : (WORD)left;
        return (BYTE __far *)MK_FP(pk_win_sel[w], o);
    }
}

/* n bytes between the screen at off and buf */
static void scr_copy(DWORD off, BYTE __far *buf, WORD n, int write)
{
    while (n) {
        WORD k;
        BYTE __far *p = scr_at(off, write, &k);
        if (k > n)
            k = n;
        if (write)
            pk_movs(p, buf, k);
        else
            pk_movs(buf, p, k);
        n -= k;
        off += k;
        buf += k;
    }
}

/* the screen's byte offset of pixel x of line y */
static DWORD scr_off(int y, int x)
{
    return pk_mulw((WORD)y, pk_pitch) + pk_mulw((WORD)x, pk_sBpp);
}

/* n pixels of line y from x, in the screen's own format (cursor.c) */
void pk_scr_raw(int y, int x, int n, BYTE __far *buf, int write)
{
    if (n > 0)
        scr_copy(scr_off(y, x), buf, (WORD)n * pk_sBpp, write);
}

/* a line in the screen's format, made from one in the bitmaps' (a 32-bit
   screen: a 0 byte after each pixel), and a band of lines (the size of
   the window: pk_band_alloc) */
static BYTE __far rawrow[BUFPIX * 4];
static BYTE __far *band;
static WORD bandsz;

/* Enable: the band buffer, with one window for reading and writing (a
   block of this module's: GMEM_SHARE; kept for good) */
void pk_band_alloc(void)
{
    WORD h;
    if (band || !pk_mode || pk_lfb || pk_rwin != pk_wwin)
        return;
    h = GlobalAlloc(0x2000, pk_winsize);        /* GMEM_FIXED | GMEM_SHARE */
    if (h) {
        band = (BYTE __far *)GlobalLock(h);
        bandsz = pk_winsize > 0xFFFFL ? 0xFFFF : (WORD)pk_winsize;
    }
}

/* n pixels of line y from x in the bitmaps' format: a 32-bit screen's
   pixels a piece at a time through rawrow */
void pk_scr_read(int y, int x, int n, BYTE *buf)
{
    if (pk_sBpp == pk_Bpp) {
        pk_scr_raw(y, x, n, (BYTE __far *)buf, 0);
        return;
    }
    while (n > 0) {
        int k = n > BUFPIX ? BUFPIX : n;
        pk_scr_raw(y, x, k, rawrow, 0);
        pk_from32(rawrow, buf, (WORD)k);
        buf += 3 * k;
        x += k;
        n -= k;
    }
}

void pk_scr_write(int y, int x, int n, const BYTE *buf)
{
    if (pk_sBpp == pk_Bpp) {
        pk_scr_raw(y, x, n, (BYTE __far *)buf, 1);
        return;
    }
    while (n > 0) {
        int k = n > BUFPIX ? BUFPIX : n;
        pk_to32(buf, rawrow, (WORD)k);
        pk_scr_raw(y, x, k, rawrow, 1);
        buf += 3 * k;
        x += k;
        n -= k;
    }
}

/* the same row (n pixels in the bitmaps' format) on lines [y0, y1) from x
   (n at most BUFPIX) */
void pk_scr_fill(int y0, int y1, int x, int n, const BYTE *row)
{
    BYTE __far *src = (BYTE __far *)row;
    WORD nb = (WORD)n * pk_sBpp;
    DWORD off;
    if (n <= 0 || y0 >= y1)
        return;
    if (pk_sBpp != pk_Bpp) {
        pk_to32(row, rawrow, (WORD)n);
        src = rawrow;
    }
    off = scr_off(y0, x);
    for (; y0 < y1; y0++, off += pk_pitch)
        scr_copy(off, src, nb, 1);
}

/* w x h pixels from (sx, sy) of the screen to (dx, dy), in the screen's
   format (w at most BUFPIX); overlapping, the source is read before it is
   written over: a band at a time, from the bottom when moving down */
void pk_scr_move(int dx, int dy, int sx, int sy, int w, int h)
{
    WORD nb = (WORD)w * pk_sBpp, per = 1;
    BYTE __far *buf = rawrow;
    int j, k, i, r0;
    if (w <= 0 || h <= 0)
        return;
    if (band && bandsz / nb > 1) {
        buf = band;
        per = bandsz / nb;
    }
    for (j = 0; j < h; j += k) {
        k = h - j < (int)per ? h - j : (int)per;
        r0 = dy > sy ? h - j - k : j;
        for (i = 0; i < k; i++)
            scr_copy(scr_off(sy + r0 + i, sx), buf + i * nb, nb, 0);
        for (i = 0; i < k; i++)
            scr_copy(scr_off(dy + r0 + i, dx), buf + i * nb, nb, 1);
    }
}

/* one pixel through rop with pat (the bitmaps' format) as the pattern;
   read: the operation uses the screen's pixel */
void pk_scr_pixel(int y, int x, BYTE rop, const BYTE __near *pat, int read)
{
    static BYTE __near d[4];            /* (pk_rop's pointers are near) */
    DWORD off = scr_off(y, x);
    WORD n = pk_sBpp;
    if (read)
        scr_copy(off, (BYTE __far *)d, n, 0);
    pk_rop(rop, d, NULL, pat, pk_Bpp);
    if (n == 4)
        d[3] = 0;
    scr_copy(off, (BYTE __far *)d, n, 1);
}

/* n pixels of a colour surface's line y from x, to or from buf */
void pk_row_get(SURF *s, int y, int x, int n, BYTE *buf)
{
    if (n <= 0)
        return;
    if (s->screen)
        pk_scr_read(y, x, n, buf);
    else
        pk_movs(buf, pk_line(s, y) + (WORD)x * pk_Bpp, (WORD)n * pk_Bpp);
}

void pk_row_put(SURF *s, int y, int x, int n, const BYTE *buf)
{
    if (n <= 0)
        return;
    if (s->screen)
        pk_scr_write(y, x, n, buf);
    else
        pk_movs(pk_line(s, y) + (WORD)x * pk_Bpp, buf, (WORD)n * pk_Bpp);
}
