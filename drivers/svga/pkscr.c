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
 */
#include "vga.h"

BYTE pk_lfb;
WORD pk_lfb_sel;
WORD pk_win_sel[2];
DWORD pk_gran = 0x10000L, pk_winsize = 0x10000L;
BYTE pk_rwin, pk_wwin;
static long bank[2] = { -1, -1 };

void pk_bank_reset(void)
{
    bank[0] = bank[1] = -1;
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
    int i, best = 0, h;
    DWORD bd = 0xFFFFFFFFL;
    c &= 0xFFFFFFL;
    h = (int)((GetRValue(c) * 7 + GetGValue(c) * 3 + GetBValue(c)) & (NCACHE - 1));
    if (nvalid[h] && ncol[h] == c)
        return nidx[h];
    for (i = 0; i < 256; i++) {
        DWORD d = dist(c, RGB(pk_pal[i][2], pk_pal[i][1], pk_pal[i][0]));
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
        s->screen = 1;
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
    s->screen = 0;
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
        long b = (long)(off / pk_gran);
        DWORD r = off - (DWORD)b * pk_gran, left = pk_winsize - r;
        if (bank[w] != b) {
            int10(0x4F05, w, 0, (WORD)b);
            bank[w] = b;
            if (pk_rwin == pk_wwin)
                bank[!w] = -1;
        }
        o = (WORD)r;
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
            memcpyf(p, buf, k);
        else
            memcpyf(buf, p, k);
        n -= k;
        off += k;
        buf += k;
    }
}

/* n pixels of line y from x, in the screen's own format (cursor.c) */
void pk_scr_raw(int y, int x, int n, BYTE __far *buf, int write)
{
    if (n > 0)
        scr_copy((DWORD)y * pk_pitch + (DWORD)x * pk_sBpp, buf, (WORD)n * pk_sBpp, write);
}

/* n pixels of line y from x in the bitmaps' format: a 32-bit screen's
   pixels a piece at a time through a buffer */
static BYTE conv[256 * 4];

void pk_scr_read(int y, int x, int n, BYTE *buf)
{
    if (pk_sBpp == pk_Bpp) {
        pk_scr_raw(y, x, n, (BYTE __far *)buf, 0);
        return;
    }
    while (n > 0) {
        int k = n > 256 ? 256 : n, i;
        pk_scr_raw(y, x, k, (BYTE __far *)conv, 0);
        for (i = 0; i < k; i++) {
            buf[3 * i] = conv[4 * i];
            buf[3 * i + 1] = conv[4 * i + 1];
            buf[3 * i + 2] = conv[4 * i + 2];
        }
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
        int k = n > 256 ? 256 : n, i;
        for (i = 0; i < k; i++) {
            conv[4 * i] = buf[3 * i];
            conv[4 * i + 1] = buf[3 * i + 1];
            conv[4 * i + 2] = buf[3 * i + 2];
            conv[4 * i + 3] = 0;
        }
        pk_scr_raw(y, x, k, (BYTE __far *)conv, 1);
        buf += 3 * k;
        x += k;
        n -= k;
    }
}

/* n pixels of a colour surface's line y from x, to or from buf */
void pk_row_get(SURF *s, int y, int x, int n, BYTE *buf)
{
    if (n <= 0)
        return;
    if (s->screen)
        pk_scr_read(y, x, n, buf);
    else
        memcpyf(buf, pk_line(s, y) + (WORD)x * pk_Bpp, (WORD)n * pk_Bpp);
}

void pk_row_put(SURF *s, int y, int x, int n, const BYTE *buf)
{
    if (n <= 0)
        return;
    if (s->screen)
        pk_scr_write(y, x, n, buf);
    else
        memcpyf(pk_line(s, y) + (WORD)x * pk_Bpp, buf, (WORD)n * pk_Bpp);
}
