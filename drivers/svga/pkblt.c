/*
 * pkblt.c - SVGA.DRV's packed-pixel modes: BitBlt's transfers, fills,
 * pixels, scan lines and text rows.
 *
 * vga/blt.c's BitBlt and FastBorder clip and exclude the cursor, then
 * hand blt's work here when either surface is a packed colour one
 * (pk_blt); vga/output.c and vga/text.c do the same with their pixels,
 * scan lines and glyph rows. The rules are the DDK's (BitBlt): a
 * monochrome source on a colour destination gives its 1 bits the
 * DRAWMODE's background colour and its 0 bits the text colour; a colour
 * source on a monochrome destination makes the background colour's
 * pixels 1 and the rest 0; an overlapping source on the same surface is
 * never overwritten before it is read. A raster operation works on the
 * pixels' bits, so on the bytes of the device's format; on a palette
 * device, pixels from a memory bitmap to the screen go through the
 * translation table and back through its inverse (DDK, "Color Palettes").
 */
#include "vga.h"

#define BUFPIX 1920                     /* pixels of a line done at once */

static BYTE dbuf[BUFPIX * 3], sbuf[BUFPIX * 3], pbuf[BUFPIX * 3];
static BYTE mbits[BUFPIX / 8 + 4];

DWORD __far __pascal GetSelectorLimit(WORD sel);

static int uses_s(BYTE rop) { return ((rop >> 2) ^ rop) & 0x33; }
static int uses_p(BYTE rop) { return ((rop >> 4) ^ rop) & 0x0F; }
static int uses_d(BYTE rop) { return ((rop >> 1) ^ rop) & 0x55; }

/* d[i] = rop(p[i], s[i], d[i]) for n bytes (s or p may be NULL when the
   operation does not use them) */
void pk_rop(BYTE rop, BYTE *d, const BYTE *s, const BYTE *p, WORD n)
{
    WORD i;
    switch (rop) {
    case 0x00: memsetf(d, 0, n); return;
    case 0xFF: memsetf(d, 0xFF, n); return;
    case 0xCC: memcpyf(d, s, n); return;
    case 0xF0: memcpyf(d, p, n); return;
    case 0xAA: return;
    case 0x55: for (i = 0; i < n; i++) d[i] = (BYTE)~d[i]; return;
    case 0x33: for (i = 0; i < n; i++) d[i] = (BYTE)~s[i]; return;
    case 0x66: for (i = 0; i < n; i++) d[i] ^= s[i]; return;
    case 0x88: for (i = 0; i < n; i++) d[i] &= s[i]; return;
    case 0xEE: for (i = 0; i < n; i++) d[i] |= s[i]; return;
    case 0x5A: for (i = 0; i < n; i++) d[i] ^= p[i]; return;
    case 0xBB: for (i = 0; i < n; i++) d[i] |= (BYTE)~s[i]; return;
    case 0x44: for (i = 0; i < n; i++) d[i] = (BYTE)(s[i] & ~d[i]); return;
    case 0xC0: for (i = 0; i < n; i++) d[i] = (BYTE)(s[i] & p[i]); return;
    case 0xB8: for (i = 0; i < n; i++) d[i] = (BYTE)((s[i] & d[i]) | (~s[i] & p[i])); return;
    case 0xE2: for (i = 0; i < n; i++) d[i] = (BYTE)((s[i] & p[i]) | (~s[i] & d[i])); return;
    }
    for (i = 0; i < n; i++)
        d[i] = rop3_apply(rop, p ? p[i] : 0, s ? s[i] : 0, d[i]);
}

/* n pixels of v from out on */
static void fill_pix(BYTE *out, PIXV v, int n)
{
    int i, B = pk_Bpp, k;
    if (B == 1) {
        memsetf(out, (BYTE)v, (WORD)n);
        return;
    }
    if (n <= 0)
        return;
    pk_pix_store(out, v);
    /* doubling copies */
    for (k = 1; k < n; k += i) {
        i = k < n - k ? k : n - k;
        memcpyf(out + k * B, out, (WORD)(i * B));
    }
}

/* the brush's row for line y, pixels [x, x + n), into out */
void pk_brush_row(LPPKBRUSH b, LPDRAWMODE dm, int y, int x, int n, BYTE *out)
{
    BYTE eight[8 * 3];
    int B = pk_Bpp, i, k;
    if (!b || (b->v.flags & PBF_HOLLOW)) {
        memsetf(out, 0, (WORD)(n * B));
        return;
    }
    if (b->v.flags & PBF_MONOPAT) {
        /* a monochrome pattern: 0 bits the text colour, 1 bits the
           background colour (DDK, RealizeObject) */
        PIXV fg = dm ? PC_INDEX(dm->TextColor) : 0, bg = dm ? PC_INDEX(dm->bkColor) : 0xFFFFFFL;
        BYTE m = b->v.mono[y & 7];
        for (i = 0; i < 8; i++)
            pk_pix_store(eight + i * B, (m & (0x80 >> i)) ? bg : fg);
    } else
        memcpyf(eight, b->pix[y & 7], (WORD)(8 * B));
    /* rotated to start at x, then repeated */
    k = x & 7;
    for (i = 0; i < 8 && i < n; i++)
        memcpyf(out + i * B, eight + ((k + i) & 7) * B, (WORD)B);
    for (k = 8; k < n; k += i) {
        i = k < n - k ? k : n - k;
        memcpyf(out + k * B, out, (WORD)(i * B));
    }
}

static int same_surface(SURF *a, SURF *b)
{
    return a && b && a->screen == b->screen && (a->screen || (a->sel == b->sel && a->off == b->off));
}

/* 8 bits: pixels between the screen and a memory bitmap through the
   translation table (screen -> bitmap: its inverse) */
static void translate(SURF *D, SURF *S, BYTE *buf, int n)
{
    const BYTE *t;
    int i;
    if (pk_Bpp != 1 || pk_xid || D->screen == S->screen)
        return;
    t = D->screen ? pk_xlat : pk_ixlat;
    for (i = 0; i < n; i++)
        buf[i] = t[buf[i]];
}

/* bits of a monochrome surface's line y, pixels [x, x + n): pixel x + i
   at bit 7 - ((i + sh) & 7) of out[(i + sh) >> 3]. Bytes past the line
   are read up to the segment's limit (Adobe Type Manager's glyph images:
   vga/blt.c fetch_raw) */
static void mono_get(SURF *s, int y, int x, int n, int sh, BYTE *out)
{
    BYTE __far *l = surf_line(s, y, 0);
    DWORD lim = GetSelectorLimit(SELECTOROF(l)), lo = OFFSETOF(l);
    int i;
    memsetf(out, 0, (WORD)((n + sh + 7) >> 3));
    for (i = 0; i < n; i++) {
        long px = (long)x + i;
        if (px >= 0 && lo + (px >> 3) <= lim && (l[(WORD)(px >> 3)] & (0x80 >> (int)(px & 7))))
            out[(i + sh) >> 3] |= (BYTE)(0x80 >> ((i + sh) & 7));
    }
}

/* colour source, monochrome destination: the source's background-colour
   pixels 1 */
static void blt_to_mono(SURF *D, int dx, int dy, SURF *S, int sx, int sy, int w, int h,
                        BYTE rop, LPPBRUSH b, LPDRAWMODE dm)
{
    BYTE pat[4][8], bk[4];
    PIXV bkp = dm ? PC_INDEX(dm->bkColor) : 0xFFFFFFL;
    int j, i, sh = dx & 7, nb = ((dx + w - 1) >> 3) - (dx >> 3) + 1, B = pk_Bpp;
    BYTE lmask = (BYTE)(0xFF >> (dx & 7)), rmask = (BYTE)(0xFF << (7 - ((dx + w - 1) & 7)));
    pattern_planes(b, dm, 1, pat, NULL, NULL);
    pk_pix_store(bk, bkp);
    for (j = 0; j < h; j++) {
        pk_row_get(S, sy + j, sx, w, sbuf);
        memsetf(mbits, 0, (WORD)nb);
        for (i = 0; i < w; i++) {
            const BYTE *p = sbuf + i * B;
            if (p[0] == bk[0] && (B < 2 || p[1] == bk[1]) && (B < 3 || p[2] == bk[2]))
                mbits[(i + sh) >> 3] |= (BYTE)(0x80 >> ((i + sh) & 7));
        }
        rop_run(rop, surf_line(D, dy + j, 0) + (dx >> 3), mbits, b ? pat[0][(dy + j) & 7] : 0,
                (WORD)nb, lmask, rmask);
    }
}

void pk_blt(SURF *D, int dx, int dy, SURF *S, int sx, int sy, int w, int h, BYTE rop,
            LPPBRUSH b, LPDRAWMODE dm)
{
    LPPKBRUSH pb = (LPPKBRUSH)b;
    int B = pk_Bpp, j, ystart, ystep, i, solid = 0;
    PIXV fg = 0, bg = 0xFFFFFFL, sp = 0;
    WORD nb;
    if (w <= 0 || h <= 0)
        return;
    if (S && !uses_s(rop))
        S = NULL;
    if (D->planes == 1) {
        if (S)
            blt_to_mono(D, dx, dy, S, sx, sy, w, h, rop, b, dm);
        return;
    }
    if (w > BUFPIX) {
        /* in pieces: right to left when a source to the left on the same
           surface would be overwritten first */
        if (same_surface(D, S) && dx > sx) {
            pk_blt(D, dx + BUFPIX, dy, S, sx + BUFPIX, sy, w - BUFPIX, h, rop, b, dm);
            pk_blt(D, dx, dy, S, sx, sy, BUFPIX, h, rop, b, dm);
        } else {
            pk_blt(D, dx, dy, S, sx, sy, BUFPIX, h, rop, b, dm);
            pk_blt(D, dx + BUFPIX, dy, S, sx + BUFPIX, sy, w - BUFPIX, h, rop, b, dm);
        }
        return;
    }
    nb = (WORD)(w * B);
    if (dm) {
        fg = PC_INDEX(dm->TextColor);
        bg = PC_INDEX(dm->bkColor);
    }
    ystart = dy;
    ystep = 1;
    if (same_surface(D, S) && dy > sy) {
        ystart = dy + h - 1;
        ystep = -1;
    }
    /* a solid brush (every pixel of its rows the same): one fill row */
    if (!S && uses_p(rop) && pb && !(pb->v.flags & (PBF_MONOPAT | PBF_HOLLOW))) {
        solid = 1;
        for (j = 0; j < 8 && solid; j++)
            for (i = 0; i < 8 * B; i++)
                if (pb->pix[j][i] != pb->pix[0][i % B]) {
                    solid = 0;
                    break;
                }
        if (solid) {
            sp = pk_pix_load(pb->pix[0]);
            fill_pix(pbuf, sp, w);
        }
    }
    for (j = 0; j < h; j++) {
        int y = ystart + j * ystep, srcy = sy + (y - dy);
        if (uses_p(rop) && !solid)
            pk_brush_row(pb, dm, y, dx, w, pbuf);
        if (S) {
            if (S->planes == 1) {
                mono_get(S, srcy, sx, w, 0, mbits);
                for (i = 0; i < w; i++)
                    pk_pix_store(sbuf + i * B, (mbits[i >> 3] & (0x80 >> (i & 7))) ? bg : fg);
            } else {
                pk_row_get(S, srcy, sx, w, sbuf);
                translate(D, S, sbuf, w);
            }
            if (rop == 0xCC) {
                pk_row_put(D, y, dx, w, sbuf);
                continue;
            }
        }
        if (!S && solid && rop == 0xF0) {
            pk_row_put(D, y, dx, w, pbuf);
            continue;
        }
        if (uses_d(rop))
            pk_row_get(D, y, dx, w, dbuf);
        pk_rop(rop, dbuf, sbuf, pbuf, nb);
        pk_row_put(D, y, dx, w, dbuf);
    }
}

/* [x0, x1) x [y0, y1) through rop with the colour c as the pattern */
void pk_fill(SURF *s, int x0, int y0, int x1, int y1, BYTE rop, PIXV c)
{
    int y, w = x1 - x0, k;
    if (w <= 0 || y1 <= y0)
        return;
    while (w > BUFPIX) {
        pk_fill(s, x0, y0, x0 + BUFPIX, y1, rop, c);
        x0 += BUFPIX;
        w -= BUFPIX;
    }
    fill_pix(pbuf, c, w);
    k = w * pk_Bpp;
    for (y = y0; y < y1; y++) {
        if (rop == 0xF0) {
            pk_row_put(s, y, x0, w, pbuf);
            continue;
        }
        if (uses_d(rop))
            pk_row_get(s, y, x0, w, dbuf);
        pk_rop(rop, dbuf, NULL, pbuf, (WORD)k);
        pk_row_put(s, y, x0, w, dbuf);
    }
}

void pk_pixel(SURF *s, int x, int y, BYTE rop, PIXV c)
{
    BYTE p[4], d[4];
    pk_pix_store(p, c);
    if (uses_d(rop))
        pk_row_get(s, y, x, 1, d);
    pk_rop(rop, d, NULL, p, pk_Bpp);
    pk_row_put(s, y, x, 1, d);
}

/* Output(OS_SCANLINES): pts[0].y the line, then [x, y) pairs; the brush,
   or the pen's colour; a hatch on a transparent background leaves the
   background's pixels */
void pk_scanlines(SURF *s, RECT *clip, LPPOINT pts, WORD count, LPPPEN pen, LPPBRUSH brush,
                  LPDRAWMODE dm)
{
    LPPKBRUSH b = (LPPKBRUSH)brush;
    int y = pts[0].y, i, B = pk_Bpp, transp = 0;
    BYTE rop, mask = 0xFF;
    PIXV pc = 0;
    if (brush) {
        if (brush->flags & PBF_HOLLOW)
            return;
        if ((brush->flags & PBF_HATCH) && dm->bkMode == TRANSPARENT) {
            transp = 1;
            mask = brush->mask[y & 7];
        }
    } else if (pen) {
        if (pen->style == LS_NOLINE)
            return;
        pc = PEN_COLOR(pen);
    } else
        return;
    rop = rop2_to_rop3(dm->Rop2);
    if (s->screen)
        scr_begin(clip->left, y, clip->right, y + 1);
    for (i = 1; i < (int)count; i++) {
        int x0 = pts[i].x, x1 = pts[i].y, x, n;
        if (x0 > x1) {
            int t = x0;
            x0 = x1;
            x1 = t;
        }
        if (x0 < clip->left)
            x0 = clip->left;
        if (x1 > clip->right)
            x1 = clip->right;
        for (x = x0; x < x1; x += n) {
            n = x1 - x > BUFPIX ? BUFPIX : x1 - x;
            if (brush)
                pk_brush_row(b, dm, y, x, n, pbuf);
            else
                fill_pix(pbuf, pc, n);
            if (uses_d(rop) || transp)
                pk_row_get(s, y, x, n, dbuf);
            if (transp) {
                int k;
                memcpyf(sbuf, dbuf, (WORD)(n * B));
                pk_rop(rop, dbuf, NULL, pbuf, (WORD)(n * B));
                for (k = 0; k < n; k++)
                    if (!(mask & (0x80 >> ((x + k) & 7))))
                        memcpyf(dbuf + k * B, sbuf + k * B, (WORD)B);
            } else
                pk_rop(rop, dbuf, NULL, pbuf, (WORD)(n * B));
            pk_row_put(s, y, x, n, dbuf);
        }
    }
    if (s->screen)
        scr_end();
}

/* Pixel: set through the DRAWMODE's ROP2, or get (lpDrawMode NULL) */
DWORD pk_Pixel(SURF *s, int x, int y, DWORD pc, LPDRAWMODE dm)
{
    BYTE p[4];
    PIXV v;
    if (s->screen)
        scr_begin(x, y, x + 1, y + 1);
    if (dm) {
        pk_pixel(s, x, y, rop2_to_rop3(dm->Rop2), PC_INDEX(pc));
        if (s->screen)
            scr_end();
        return 1;
    }
    pk_row_get(s, y, x, 1, p);
    if (s->screen)
        scr_end();
    v = pk_pix_load(p);
    return (DWORD)v | ((DWORD)rgb_mono(pk_pix_rgb(v)) << 24);
}

/* ScanLR: from (x, y) left (style bit 1) or right, the first pixel of the
   colour (bit 0) or not of it */
WORD pk_ScanLR(SURF *s, int x, int y, DWORD pc, WORD sstyle)
{
    BYTE want[4];
    int B = pk_Bpp, step = sstyle & 2 ? -1 : 1, found = -1;
    pk_pix_store(want, PC_INDEX(pc));
    if (s->screen)
        scr_begin(0, y, s->width, y + 1);
    while (x >= 0 && x < s->width && found < 0) {
        int a = step > 0 ? x : (x - BUFPIX + 1 < 0 ? 0 : x - BUFPIX + 1);
        int n = step > 0 ? (s->width - x > BUFPIX ? BUFPIX : s->width - x) : x - a + 1, k;
        pk_row_get(s, y, a, n, dbuf);
        for (k = step > 0 ? 0 : n - 1; k >= 0 && k < n; k += step) {
            const BYTE *p = dbuf + k * B;
            int eq = p[0] == want[0] && (B < 2 || p[1] == want[1]) && (B < 3 || p[2] == want[2]);
            if (eq == ((sstyle & 1) != 0)) {
                found = a + k;
                break;
            }
        }
        x = step > 0 ? a + n : a - 1;
    }
    if (s->screen)
        scr_end();
    return found >= 0 ? (WORD)found : (WORD)-1;
}

/* a text row: fg where bits (pixels from bx0, bit 7 first) have 1s,
   within [x0, x1) */
void pk_put_row(SURF *s, int y, int x0, int x1, int bx0, const BYTE *bits, PIXV fg)
{
    BYTE f[4];
    int B = pk_Bpp, x, any = 0;
    if (x1 <= x0)
        return;
    pk_pix_store(f, fg);
    for (x = x0; x < x1; x++) {
        int r = x - bx0;
        if (bits[r >> 3] & (0x80 >> (r & 7))) {
            any = 1;
            break;
        }
    }
    if (!any)
        return;
    if (x1 - x0 > BUFPIX)
        x1 = x0 + BUFPIX;
    pk_row_get(s, y, x0, x1 - x0, dbuf);
    for (x = x0; x < x1; x++) {
        int r = x - bx0;
        if (bits[r >> 3] & (0x80 >> (r & 7)))
            memcpyf(dbuf + (x - x0) * B, f, (WORD)B);
    }
    pk_row_put(s, y, x0, x1 - x0, dbuf);
}
