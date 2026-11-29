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

static BYTE __near dbuf[BUFPIX * 3], __near sbuf[BUFPIX * 3], __near pbuf[BUFPIX * 3];
static BYTE __near mbits[BUFPIX / 8 + 4];

DWORD __far __pascal GetSelectorLimit(WORD sel);

static int uses_s(BYTE rop) { return ((rop >> 2) ^ rop) & 0x33; }
static int uses_p(BYTE rop) { return ((rop >> 4) ^ rop) & 0x0F; }
static int uses_d(BYTE rop) { return ((rop >> 1) ^ rop) & 0x55; }

/* d[i] = rop(p[i], s[i], d[i]) for n bytes (s or p may be NULL when the
   operation does not use them); the buffers in DGROUP (near: no segment
   loaded a byte), the commonest operations a word at a time */
void pk_rop(BYTE rop, BYTE __near *d, const BYTE __near *s, const BYTE __near *p, WORD n)
{
    WORD i, nw = n >> 1;
    WORD __near *dw = (WORD __near *)d;
    const WORD __near *sw = (const WORD __near *)s, __near *pw = (const WORD __near *)p;
    switch (rop) {
    case 0x00: memsetf(d, 0, n); return;
    case 0xFF: memsetf(d, 0xFF, n); return;
    case 0xCC: memcpyf(d, s, n); return;
    case 0xF0: memcpyf(d, p, n); return;
    case 0xAA: return;
    case 0x55:
        for (i = 0; i < nw; i++) dw[i] = ~dw[i];
        if (n & 1) d[n - 1] = (BYTE)~d[n - 1];
        return;
    case 0x33:
        for (i = 0; i < nw; i++) dw[i] = ~sw[i];
        if (n & 1) d[n - 1] = (BYTE)~s[n - 1];
        return;
    case 0x66:
        for (i = 0; i < nw; i++) dw[i] ^= sw[i];
        if (n & 1) d[n - 1] ^= s[n - 1];
        return;
    case 0x88:
        for (i = 0; i < nw; i++) dw[i] &= sw[i];
        if (n & 1) d[n - 1] &= s[n - 1];
        return;
    case 0xEE:
        for (i = 0; i < nw; i++) dw[i] |= sw[i];
        if (n & 1) d[n - 1] |= s[n - 1];
        return;
    case 0x5A:
        for (i = 0; i < nw; i++) dw[i] ^= pw[i];
        if (n & 1) d[n - 1] ^= p[n - 1];
        return;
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
    /* rotated to start at x (two pieces), then repeated */
    k = x & 7;
    i = n < 8 ? n : 8;
    if (i <= 8 - k)
        memcpyf(out, eight + k * B, (WORD)(i * B));
    else {
        memcpyf(out, eight + k * B, (WORD)((8 - k) * B));
        memcpyf(out + (8 - k) * B, eight, (WORD)((i - 8 + k) * B));
    }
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
   at bit 7 - (i & 7) of out[i >> 3], the bits after the last 0. Bytes
   past the line are read up to the segment's limit (Adobe Type Manager's
   glyph images: vga/blt.c fetch_raw); bits past it are 0 */
static void mono_get(SURF *s, int y, int x, int n, BYTE __near *out)
{
    BYTE __far *l = surf_line(s, y, 0);
    DWORD lim = GetSelectorLimit(SELECTOROF(l)), lo = OFFSETOF(l);
    int i;
    if (x >= 0 && lo + (WORD)((x + (long)n - 1) >> 3) <= lim) {
        /* all of them there: a byte at a time */
        const BYTE __far *q = l + (x >> 3);
        int k = x & 7, nb = (n + 7) >> 3;
        for (i = 0; i < nb; i++) {
            BYTE v = (BYTE)(q[i] << k);
            if (k && i * 8 + 8 - k < n)
                v |= (BYTE)(q[i + 1] >> (8 - k));
            out[i] = v;
        }
        if (n & 7)
            out[nb - 1] &= (BYTE)(0xFF << (8 - (n & 7)));
        return;
    }
    memsetf(out, 0, (WORD)((n + 7) >> 3));
    for (i = 0; i < n; i++) {
        long px = (long)x + i;
        if (px >= 0 && lo + (px >> 3) <= lim && (l[(WORD)(px >> 3)] & (0x80 >> (int)(px & 7))))
            out[i >> 3] |= (BYTE)(0x80 >> (i & 7));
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
    static BYTE __near fgb[4], __near bgb[4];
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
    pk_pix_store(fgb, fg);
    pk_pix_store(bgb, bg);
    ystart = dy;
    ystep = 1;
    if (same_surface(D, S) && dy > sy) {
        ystart = dy + h - 1;
        ystep = -1;
    }
    /* a solid brush (every pixel of its rows the same: realize_brush): one
       fill row */
    if (!S && uses_p(rop) && pb && (pb->v.flags & PBF_SOLID)) {
        solid = 1;
        sp = pk_pix_load(pb->pix[0]);
        fill_pix(pbuf, sp, w);
        if (!uses_d(rop)) {
            /* the same row on every line */
            const BYTE *row = pbuf;
            if (rop != 0xF0) {
                pk_rop(rop, dbuf, sbuf, pbuf, nb);
                row = dbuf;
            }
            if (D->screen)
                pk_scr_fill(dy, dy + h, dx, w, row);
            else
                for (j = 0; j < h; j++)
                    pk_row_put(D, dy + j, dx, w, row);
            return;
        }
    }
    /* the screen to the screen unchanged: in the screen's format, through
       the band buffer */
    if (rop == 0xCC && S && S->screen && D->screen) {
        pk_scr_move(dx, dy, sx, sy, w, h);
        return;
    }
    for (j = 0; j < h; j++) {
        int y = ystart + j * ystep, srcy = sy + (y - dy);
        if (uses_p(rop) && !solid)
            pk_brush_row(pb, dm, y, dx, w, pbuf);
        if (S) {
            if (S->planes == 1) {
                /* 1 bits the background colour, 0 bits the text colour */
                BYTE __near *q = sbuf, m = 0x80, v;
                const BYTE __near *mb = mbits;
                mono_get(S, srcy, sx, w, mbits);
                v = *mb;
                for (i = 0; i < w; i++, q += B) {
                    const BYTE __near *c = (v & m) ? bgb : fgb;
                    q[0] = c[0];
                    if (B > 1) {
                        q[1] = c[1];
                        if (B > 2)
                            q[2] = c[2];
                    }
                    if (!(m >>= 1) && i + 1 < w) {
                        m = 0x80;
                        v = *++mb;
                    }
                }
            } else if (rop == 0xCC && pk_sBpp == pk_Bpp && S->screen != D->screen &&
                       (pk_Bpp != 1 || pk_xid)) {
                /* a memory bitmap's line straight to or from the screen */
                if (S->screen)
                    pk_scr_raw(srcy, sx, w, pk_line(D, y) + (WORD)dx * B, 0);
                else
                    pk_scr_raw(y, dx, w, pk_line(S, srcy) + (WORD)sx * B, 1);
                continue;
            } else {
                pk_row_get(S, srcy, sx, w, sbuf);
                translate(D, S, sbuf, w);
            }
            if (rop == 0xCC) {
                pk_row_put(D, y, dx, w, sbuf);
                continue;
            }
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
    if (!uses_d(rop)) {
        /* the same row on every line */
        const BYTE *row = pbuf;
        if (rop != 0xF0) {
            pk_rop(rop, dbuf, NULL, pbuf, (WORD)k);
            row = dbuf;
        }
        if (s->screen)
            pk_scr_fill(y0, y1, x0, w, row);
        else
            for (y = y0; y < y1; y++)
                pk_row_put(s, y, x0, w, row);
        return;
    }
    for (y = y0; y < y1; y++) {
        pk_row_get(s, y, x0, w, dbuf);
        pk_rop(rop, dbuf, NULL, pbuf, (WORD)k);
        pk_row_put(s, y, x0, w, dbuf);
    }
}

void pk_pixel(SURF *s, int x, int y, BYTE rop, PIXV c)
{
    static BYTE __near p[4], __near d[4];   /* (pk_rop's pointers are near) */
    pk_pix_store(p, c);
    if (s->screen) {
        pk_scr_pixel(y, x, rop, p, uses_d(rop) != 0);
        return;
    }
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

/* fg on the pixels of d (n of them) whose bits are 1, bit r of bits (bit
   7 of a byte first) the first; a byte of 0 bits passed over whole */
static void stamp(BYTE __near *d, int r, int n, const BYTE __near *bits, PIXV fg)
{
    const BYTE __near *b = bits + (r >> 3);
    BYTE f0 = (BYTE)fg, f1 = (BYTE)(fg >> 8), f2 = (BYTE)(fg >> 16), v;
    int B = pk_Bpp, k = r & 7, c;
    while (n > 0) {
        v = (BYTE)(*b++ << k);          /* this byte's pixels from bit k on */
        c = 8 - k;
        if (c > n)
            c = n;
        n -= c;
        k = 0;
        if (!v) {
            d += c * B;
            continue;
        }
        for (; c > 0; c--, v <<= 1, d += B)
            if (v & 0x80) {
                d[0] = f0;
                if (B > 1) {
                    d[1] = f1;
                    if (B > 2)
                        d[2] = f2;
                }
            }
    }
}

/* a text row: fg where bits (pixels from bx0, bit 7 first) have 1s,
   within [x0, x1); opaque: bg on the others (the whole row written, none
   read); else the screen's pixels kept, only the span from the first 1 to
   the last read and written */
void pk_put_row(SURF *s, int y, int x0, int x1, int bx0, const BYTE __near *bits, PIXV fg,
                PIXV bg, int opaque)
{
    int r0, r1;
    if (x1 <= x0)
        return;
    if (x1 - x0 > BUFPIX)
        x1 = x0 + BUFPIX;
    r0 = x0 - bx0;
    r1 = x1 - bx0;
    if (opaque) {
        fill_pix(dbuf, bg, r1 - r0);
        stamp(dbuf, r0, r1 - r0, bits, fg);
        pk_row_put(s, y, x0, r1 - r0, dbuf);
        return;
    }
    /* the first 1 (bytes of 0s passed over whole) and the last */
    for (;;) {
        if (r0 >= r1)
            return;
        if (!(bits[r0 >> 3] & (BYTE)(0xFF >> (r0 & 7))))
            r0 = (r0 | 7) + 1;
        else if (bits[r0 >> 3] & (0x80 >> (r0 & 7)))
            break;
        else
            r0++;
    }
    while (!(bits[(r1 - 1) >> 3] & (0x80 >> ((r1 - 1) & 7))))
        r1--;
    pk_row_get(s, y, bx0 + r0, r1 - r0, dbuf);
    stamp(dbuf, r0, r1 - r0, bits, fg);
    pk_row_put(s, y, bx0 + r0, r1 - r0, dbuf);
}
