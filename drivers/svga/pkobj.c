/*
 * pkobj.c - SVGA.DRV's packed-pixel modes: ColorInfo and RealizeObject
 * (pens and brushes).
 *
 * The DDK ("Colors", ColorInfo, "Color Palettes"): on a palette device a
 * logical colour that is an index (0xFF in its high byte) is kept as the
 * index, translated when used; an RGB matches the nearest of the 20
 * static colours, and a solid brush of an RGB is dithered from the 16 VGA
 * colours. Going back, a static colour gives its RGB and any other pixel
 * its index (0xFF0000ii). Here the dither is VGA.DRV's own (vga/color.c),
 * its 16 colours taking their places among the static ones, so a desktop
 * at 256 colours shows VGA's patterns. With 15, 16 or 24 bits every RGB
 * has its own pixel (to the field's precision) and brushes are solid.
 */
#include "vga.h"

/* VGA.DRV's colour indices (vga/color.c) to the static palette entries
   with the same colours */
static const BYTE vga_static[16] = { 0, 1, 2, 3, 4, 5, 6, 248, 7, 249, 250, 251, 252, 253, 254, 255 };

static int is_mono(LPVOID dev)
{
    LPPBITMAP b = (LPPBITMAP)dev;
    return dev && b->bmType == 0 && b->bmPlanes == 1 && b->bmBitsPixel == 1;
}

static int is_static(int i)
{
    return i < 10 || i >= 246;
}

/* a logical colour's physical one on a colour surface */
static DWORD pc_of(COLORREF c)
{
    PIXV p;
    if ((BYTE)(c >> 24) == 0xFF && pk_bpp == 8)
        return PC_IDXFLAG | (BYTE)c;
    c &= 0xFFFFFFL;
    p = pk_bpp == 8 ? pk_near_static(c) : pk_rgb_pix(c);
    return (DWORD)p | ((DWORD)rgb_mono(pk_pix_rgb(p)) << 24);
}

DWORD pk_ColorInfo(LPVOID dev, DWORD c, DWORD __far *pc)
{
    if (pc) {
        if (is_mono(dev)) {
            /* white or black, and the colour's pixel kept beside it (as
               VGA.DRV keeps the index: vga/color.c): a colour-to-monochrome
               BitBlt compares the source's pixels with the background
               colour GDI realized for the monochrome destination */
            COLORREF r = (BYTE)(c >> 24) == 0xFF && pk_bpp == 8 ? pk_pix_rgb(pk_xlat[(BYTE)c]) : c;
            int m = rgb_mono(r);
            *pc = (pc_of(c) & ~(1L << 24)) | ((DWORD)m << 24);
            return m ? RGB(255, 255, 255) : 0;
        }
        *pc = pc_of(c);
        if (*pc & PC_IDXFLAG)
            return 0xFF000000L | (BYTE)c;
        return pk_pix_rgb((PIXV)(*pc & 0xFFFFFFL));
    }
    if (is_mono(dev))
        return (c >> 24) & 1 ? RGB(255, 255, 255) : 0;
    if (c & PC_IDXFLAG)
        return 0xFF000000L | (BYTE)c;
    {
        PIXV p = (PIXV)(c & 0xFFFFFFL);
        if (pk_bpp == 8 && !is_static((int)p))
            return 0xFF000000L | (BYTE)p;
        return pk_pix_rgb(p);
    }
}

/* the standard hatches (vga/color.c's) */
static const BYTE hatches[6][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00 },
    { 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08 },
    { 0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01 },
    { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80 },
    { 0x08, 0x08, 0x08, 0x08, 0xFF, 0x08, 0x08, 0x08 },
    { 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81 }
};

static BYTE ror8(BYTE v, int n)
{
    n &= 7;
    return n ? (BYTE)((v >> n) | (v << (8 - n))) : v;
}

static void realize_brush(LBRUSH __far *lb, LPPKBRUSH pb, DWORD org)
{
    int ox = (short)LOWORD(org), oy = (short)HIWORD(org), x, y, B = pk_Bpp;
    BYTE t[8][8 * 3], tm[8], tk[8];
    memsetf(pb, 0, sizeof(PKBRUSH));
    pb->v.style = lb->lbStyle;
    switch (lb->lbStyle) {
    case BS_HOLLOW:
        pb->v.flags = PBF_HOLLOW;
        return;
    case BS_HATCHED: {
        int h = lb->lbHatch;
        DWORD fpc = pc_of(lb->lbColor);
        PIXV fg = pk_pcpix(fpc), bg = pk_pcpix(lb->lbBkColor);
        int fgm = pk_pcmono(fpc), bgm = pk_pcmono(lb->lbBkColor);
        if (h < 0 || h > 5)
            h = 0;
        pb->v.flags = PBF_HATCH;
        pb->v.fgmono = (BYTE)fgm;
        pb->v.bgmono = (BYTE)bgm;
        for (y = 0; y < 8; y++) {
            pb->v.mask[y] = hatches[h][y];
            pb->v.mono[y] = (BYTE)((fgm ? hatches[h][y] : 0) | (bgm ? ~hatches[h][y] : 0));
            for (x = 0; x < 8; x++)
                pk_pix_store(pb->pix[y] + x * B, (hatches[h][y] & (0x80 >> x)) ? fg : bg);
        }
        break;
    }
    case BS_PATTERN: {
        LPPBITMAP b = (LPPBITMAP)lb->lbColor;
        SURF s;
        if (!b || !pk_surf_get(&s, b) || s.width <= 0 || s.height <= 0)
            break;
        if (s.planes == 1) {
            pb->v.flags = PBF_MONOPAT;
            for (y = 0; y < 8; y++)
                pb->v.mono[y] = *surf_line(&s, y % s.height, 0);
        } else {
            for (y = 0; y < 8; y++) {
                BYTE __far *l = pk_line(&s, y % s.height);
                BYTE m = 0;
                for (x = 0; x < 8; x++) {
                    int sx = x % s.width;
                    PIXV v;
                    memcpyf(pb->pix[y] + x * B, l + sx * B, (WORD)B);
                    v = pk_pix_load(pb->pix[y] + x * B);
                    if (rgb_mono(pk_pix_rgb(v)))
                        m |= (BYTE)(0x80 >> x);
                }
                pb->v.mono[y] = m;
            }
        }
        break;
    }
    case BS_SOLID:
    default: {
        COLORREF c = lb->lbColor;
        if ((BYTE)(c >> 24) == 0xFF && pk_bpp == 8) {
            /* a palette index: that entry, solid */
            PIXV p = pk_xlat[(BYTE)c];
            int m = rgb_mono(pk_pix_rgb(p));
            for (y = 0; y < 8; y++) {
                pb->v.mono[y] = (BYTE)(m ? 0xFF : 0);
                for (x = 0; x < 8; x++)
                    pk_pix_store(pb->pix[y] + x * B, p);
            }
        } else if (pk_bpp == 8) {
            /* VGA's dither, its colours the static entries */
            BYTE pat[4][8];
            dither(c & 0xFFFFFFL, pat, pb->v.mono);
            for (y = 0; y < 8; y++)
                for (x = 0; x < 8; x++) {
                    int i = 0, p;
                    for (p = 0; p < 4; p++)
                        if (pat[p][y] & (0x80 >> x))
                            i |= 1 << p;
                    pb->pix[y][x] = vga_static[i];
                }
        } else {
            PIXV p = pk_rgb_pix(c & 0xFFFFFFL);
            BYTE pat[4][8];
            dither(c & 0xFFFFFFL, pat, pb->v.mono);
            for (y = 0; y < 8; y++)
                for (x = 0; x < 8; x++)
                    pk_pix_store(pb->pix[y] + x * B, p);
        }
        break;
    }
    }
    /* one pixel everywhere (not a monochrome pattern, whose colours are
       the DRAWMODE's): pk_blt fills with a single row */
    {
        int i, n = 8 * B, solid = 1;
        for (y = 0; y < 8 && solid; y++)
            for (i = 0; i < n; i++)
                if (pb->pix[y][i] != pb->pix[0][i < B ? i : i % B]) {
                    solid = 0;
                    break;
                }
        if (solid && !(pb->v.flags & PBF_MONOPAT))
            pb->v.flags |= PBF_SOLID;
    }
    /* aligned to the brush origin: row y of the result is the device's
       row y (vga/color.c) */
    for (y = 0; y < 8; y++) {
        memcpyf(t[y], pb->pix[(y - oy) & 7], (WORD)(8 * B));
        tm[y] = ror8(pb->v.mono[(y - oy) & 7], ox);
        tk[y] = ror8(pb->v.mask[(y - oy) & 7], ox);
    }
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++)
            memcpyf(pb->pix[y] + ((x + ox) & 7) * B, t[y] + x * B, (WORD)B);
        pb->v.mono[y] = tm[y];
        pb->v.mask[y] = tk[y];
    }
}

DWORD pk_RealizeObject(LPVOID dev, short style, LPVOID in, LPVOID out, LPVOID xform)
{
    switch (style) {
    case OBJ_PEN:
        if (!out)
            return sizeof(PPEN);
        {
            LPEN __far *lp = (LPEN __far *)in;
            LPPPEN pp = (LPPPEN)out;
            pp->style = lp->lopnStyle;
            if (is_mono(dev)) {
                COLORREF r = (BYTE)(lp->lopnColor >> 24) == 0xFF && pk_bpp == 8
                             ? pk_pix_rgb(pk_xlat[(BYTE)lp->lopnColor]) : lp->lopnColor;
                pp->mono = (BYTE)rgb_mono(r);
                pp->color = (BYTE)(pp->mono ? 15 : 0);
                pp->pc = pp->mono;
            } else {
                pp->pc = pc_of(lp->lopnColor);
                pp->mono = (BYTE)pk_pcmono(pp->pc);
                pp->color = 0;
            }
        }
        return sizeof(PPEN);
    case OBJ_BRUSH:
        if (!out)
            return sizeof(PKBRUSH);
        realize_brush((LBRUSH __far *)in, (LPPKBRUSH)out, (DWORD)xform);
        return sizeof(PKBRUSH);
    }
    return 0;
}
