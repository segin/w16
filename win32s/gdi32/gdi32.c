/*
 * gdi32.c - w16's GDI32.DLL for its own Win32s: the functions whose
 * arguments need more than the generated thunks (tools/mkthunk32.py,
 * gdi32.spec) give. Structures whose fields are wider in Win32 (LOGFONT,
 * TEXTMETRIC, LOGPEN, LOGBRUSH, BITMAP, ABC, KERNINGPAIR, GLYPHMETRICS,
 * OUTLINETEXTMETRIC, DOCINFO, handle tables) are converted; DIBs keep
 * their layout and get 16:16 pointers of their size (tiled past 64 KB);
 * callbacks are 16-bit procedures calling the Win32 ones.
 * As Win32s's: GDI handles are the 16-bit ones, zero-extended.
 */
#include "thunk32.h"

#define LOW(v)  ((u32)(v) & 0xFFFFu)
#define HIGH(v) (((u32)(v) >> 16) & 0xFFFFu)

u32 __stdcall GlobalLock(u32);
u32 __stdcall GlobalUnlock(u32);
u32 __stdcall GlobalSize(u32);

/* (defined below as NAME__, the generated NAME around them: local57) */
u32 __stdcall CreateDIBPatternBrush(u32, u32);
u32 __stdcall CreatePalette(const u16 *);
u32 __stdcall SetAbortProc(u32, u32);

#define GDI16(var, name) \
    static u32 var##_c; u32 var = t32_procc("GDI", name, &var##_c)

static u32 kern(const char *name, u32 *cache)
{
    return t32_procc("KERNEL", name, cache);
}

/* a 16-bit global block with a copy of n bytes */
static u32 g16_from(const void *p, u32 n)
{
    static u32 ga, gl, gu;
    T16ARGS a;
    u32 h, p16;
    a.n = 0;
    t32_w(&a, 0x42);
    t32_d(&a, n ? n : 1);
    h = t32_call(kern("GLOBALALLOC", &ga), &a) & 0xFFFFu;
    if (!h)
        return 0;
    a.n = 0;
    t32_w(&a, h);
    p16 = t32_call(kern("GLOBALLOCK", &gl), &a);
    if (p16 && p)
        t32_copy((void *)t32_flat(p16), p, n);
    a.n = 0;
    t32_w(&a, h);
    t32_call(kern("GLOBALUNLOCK", &gu), &a);
    return h;
}

#pragma pack(push, 1)
typedef struct {
    s16 lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    u8 b[8];
    char lfFaceName[32];
} LOGFONT16;
typedef struct {
    s16 tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading,
        tmAveCharWidth, tmMaxCharWidth, tmWeight;
    u8 tmItalic, tmUnderlined, tmStruckOut, tmFirstChar, tmLastChar, tmDefaultChar,
       tmBreakChar, tmPitchAndFamily, tmCharSet;
    s16 tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
} TEXTMETRIC16;
typedef struct { TEXTMETRIC16 tm; u32 ntmFlags; u16 ntmSizeEM, ntmCellHeight, ntmAvgWidth; } NTM16;
typedef struct { u16 lopnStyle; POINT16 lopnWidth; u32 lopnColor; } LOGPEN16;
typedef struct { u16 lbStyle; u32 lbColor; s16 lbHatch; } LOGBRUSH16;
typedef struct {
    s16 bmType, bmWidth, bmHeight, bmWidthBytes;
    u8 bmPlanes, bmBitsPixel;
    u32 bmBits;
} BITMAP16;
typedef struct { s16 cbSize; u32 lpszDocName, lpszOutput; } DOCINFO16;
#pragma pack(pop)

typedef struct {
    s32 lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    u8 b[8];
    char lfFaceName[32];
} LOGFONT32;
typedef struct {
    s32 tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading,
        tmAveCharWidth, tmMaxCharWidth, tmWeight, tmOverhang, tmDigitizedAspectX,
        tmDigitizedAspectY;
    u8 tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar, tmItalic, tmUnderlined,
       tmStruckOut, tmPitchAndFamily, tmCharSet;
    u8 pad[3];
} TEXTMETRIC32;
typedef struct { TEXTMETRIC32 tm; u32 ntmFlags, ntmSizeEM, ntmCellHeight, ntmAvgWidth; } NTM32;

static void lf16_from32(LOGFONT16 *d, const LOGFONT32 *s)
{
    d->lfHeight = (s16)s->lfHeight;
    d->lfWidth = (s16)s->lfWidth;
    d->lfEscapement = (s16)s->lfEscapement;
    d->lfOrientation = (s16)s->lfOrientation;
    d->lfWeight = (s16)s->lfWeight;
    t32_copy(d->b, s->b, 8 + 32);
}

static void lf32_from16(LOGFONT32 *d, const LOGFONT16 *s)
{
    d->lfHeight = s->lfHeight;
    d->lfWidth = s->lfWidth;
    d->lfEscapement = s->lfEscapement;
    d->lfOrientation = s->lfOrientation;
    d->lfWeight = s->lfWeight;
    t32_copy(d->b, s->b, 8 + 32);
}

static void tm32_from16(TEXTMETRIC32 *d, const TEXTMETRIC16 *s)
{
    d->tmHeight = s->tmHeight;
    d->tmAscent = s->tmAscent;
    d->tmDescent = s->tmDescent;
    d->tmInternalLeading = s->tmInternalLeading;
    d->tmExternalLeading = s->tmExternalLeading;
    d->tmAveCharWidth = s->tmAveCharWidth;
    d->tmMaxCharWidth = s->tmMaxCharWidth;
    d->tmWeight = s->tmWeight;
    d->tmOverhang = s->tmOverhang;
    d->tmDigitizedAspectX = s->tmDigitizedAspectX;
    d->tmDigitizedAspectY = s->tmDigitizedAspectY;
    d->tmFirstChar = s->tmFirstChar;
    d->tmLastChar = s->tmLastChar;
    d->tmDefaultChar = s->tmDefaultChar;
    d->tmBreakChar = s->tmBreakChar;
    d->tmItalic = s->tmItalic;
    d->tmUnderlined = s->tmUnderlined;
    d->tmStruckOut = s->tmStruckOut;
    d->tmPitchAndFamily = s->tmPitchAndFamily;
    d->tmCharSet = s->tmCharSet;
    d->pad[0] = d->pad[1] = d->pad[2] = 0;
}

/* ---- device contexts and attributes ---- */

u32 __stdcall GetDCOrgEx(u32 hdc, s32 *pt)
{
    T16ARGS a;
    u32 r;
    GDI16(f, "GETDCORG");
    a.n = 0;
    t32_w(&a, hdc);
    r = t32_call(f, &a);
    if (!pt)
        return 0;
    pt[0] = (s16)LOW(r);
    pt[1] = (s16)HIGH(r);
    return 1;
}

u32 __stdcall GdiFlush(void)
{
    return 1;
}

u32 __stdcall GetGraphicsMode(u32 hdc)
{
    (void)hdc;
    return 1;                           /* GM_COMPATIBLE */
}

u32 __stdcall SetGraphicsMode__(u32 hdc, u32 mode)
{
    (void)hdc;
    return mode == 1 ? 1 : 0;
}

u32 __stdcall SetBrushOrgEx(u32 hdc, u32 x, u32 y, s32 *old)
{
    T16ARGS a;
    u32 r;
    GDI16(f, "SETBRUSHORG");
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, x);
    t32_w(&a, y);
    r = t32_call(f, &a);
    if (old) {
        old[0] = (s16)LOW(r);
        old[1] = (s16)HIGH(r);
    }
    return 1;
}

u32 __stdcall FixBrushOrgEx(u32 hdc, u32 x, u32 y, s32 *old)
{
    (void)hdc, (void)x, (void)y, (void)old;
    return 1;
}

/* ---- objects ---- */

u32 __stdcall CreatePenIndirect(const u32 *lp)
{
    LOGPEN16 p;
    T16ARGS a;
    u32 p16, r;
    GDI16(f, "CREATEPENINDIRECT");
    if (!lp)
        return 0;
    p.lopnStyle = (u16)lp[0];
    p.lopnWidth.x = (s16)lp[1];
    p.lopnWidth.y = (s16)lp[2];
    p.lopnColor = lp[3];
    p16 = t32_ptr(&p, sizeof p);
    a.n = 0;
    t32_d(&a, p16);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p16);
    return r;
}

u32 __stdcall CreateDIBPatternBrush__(u32 hg, u32 usage)
{
    T16ARGS a;
    u32 h16, p;
    GDI16(f, "CREATEDIBPATTERNBRUSH");
    p = GlobalLock(hg);
    if (!p)
        return 0;
    h16 = g16_from((const void *)p, GlobalSize(hg));
    GlobalUnlock(hg);
    if (!h16)
        return 0;
    a.n = 0;
    t32_w(&a, h16);
    t32_w(&a, usage);
    return t32_call(f, &a) & 0xFFFFu;
}

u32 __stdcall CreateBrushIndirect(const u32 *lb)
{
    LOGBRUSH16 b;
    T16ARGS a;
    u32 p16, r;
    GDI16(f, "CREATEBRUSHINDIRECT");
    if (!lb)
        return 0;
    if (lb[0] == 5)                     /* BS_DIBPATTERN: lbHatch a packed DIB's block */
        return CreateDIBPatternBrush(lb[2], lb[1]);
    b.lbStyle = (u16)lb[0];
    b.lbColor = lb[1];
    b.lbHatch = (s16)lb[2];
    p16 = t32_ptr(&b, sizeof b);
    a.n = 0;
    t32_d(&a, p16);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p16);
    return r;
}

#define OBJ_ASK 60u                     /* more than any 16-bit structure */

/* the object's Win32 structure from its 16-bit one (what 16-bit GDI answers
   tells the kind): its Win32 size */
u32 __stdcall GetObjectA__(u32 h, u32 n, void *out)
{
    union {
        u8 raw[64];
        LOGPEN16 pen;
        LOGBRUSH16 br;
        BITMAP16 bm;
        LOGFONT16 lf;
        u16 count;
    } u;
    union {
        u32 pen[4];
        u32 br[3];
        struct { s32 t, w, h, wb; u16 planes, bpp; u32 bits; } bm;
        LOGFONT32 lf;
        u32 count;
    } v;
    T16ARGS a;
    u32 p16, got, size;
    GDI16(f, "GETOBJECT");
    /* 60 bytes asked: a bitmap answers the count asked (US48), a font its
       fixed part and its name (19 to 50: GD18), the others their size. (A
       count of 0 with no buffer, for the size, is 0 on 3.1, GD18, and on
       w16's GDI since 2026-12-25: every GetObject failed here, and
       Photoshop drew a bitmap of no known size for ever) */
    t32_zero(&u, sizeof u);
    p16 = t32_ptr(&u, sizeof u);
    a.n = 0;
    t32_w(&a, h);
    t32_w(&a, OBJ_ASK);
    t32_d(&a, p16);
    got = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(p16);
    if (!got || got > OBJ_ASK)
        return 0;
    if (got == OBJ_ASK)
        got = sizeof(BITMAP16);
    else if (got > sizeof(LOGPEN16))
        got = sizeof(LOGFONT16);
    switch (got) {
    case 2:                             /* a palette: its count, 4 bytes (W32M on 3.1) */
        v.count = u.count;
        size = 4;
        break;
    case sizeof(LOGPEN16):
        v.pen[0] = u.pen.lopnStyle;
        v.pen[1] = (u32)(s32)u.pen.lopnWidth.x;
        v.pen[2] = (u32)(s32)u.pen.lopnWidth.y;
        v.pen[3] = u.pen.lopnColor;
        size = 16;
        break;
    case sizeof(LOGBRUSH16):
        v.br[0] = u.br.lbStyle;
        v.br[1] = u.br.lbColor;
        v.br[2] = (u32)(s32)u.br.lbHatch;
        size = 12;
        break;
    case sizeof(BITMAP16):
        v.bm.t = u.bm.bmType;
        v.bm.w = u.bm.bmWidth;
        v.bm.h = u.bm.bmHeight;
        v.bm.wb = u.bm.bmWidthBytes;
        v.bm.planes = u.bm.bmPlanes;
        v.bm.bpp = u.bm.bmBitsPixel;
        v.bm.bits = 0;
        size = 24;
        break;
    case sizeof(LOGFONT16):
        lf32_from16(&v.lf, &u.lf);
        size = sizeof v.lf;
        break;
    default:
        return 0;
    }
    if (!out)
        return size;
    if (n > size && got == sizeof(BITMAP16)) {
        /* zeros up to the count asked, which comes back (W32M on 3.1) */
        t32_copy(out, &v, size);
        t32_zero((u8 *)out + size, n - size);
        return n;
    }
    if (n > size)
        n = size;
    t32_copy(out, &v, n);
    return n;
}

/* EnumObjects' procedure (LPVOID, LPARAM): the object's 16:16 pointer,
   the lParam (a context) */
typedef u32 (__stdcall *ENUM2)(u32, u32);
typedef struct { u32 proc, lp, type; } ECTX;

static u32 __stdcall enum_obj_in(u32 sel, u32 off, u32 hi, u32 lo)
{
    ECTX *c = (ECTX *)(lo | (hi << 16));
    const u8 *o = (const u8 *)t32_flat((sel << 16) | off);
    u32 v[4];
    if (c->type == 1) {                 /* OBJ_PEN */
        const LOGPEN16 *p = (const LOGPEN16 *)o;
        v[0] = p->lopnStyle;
        v[1] = (u32)(s32)p->lopnWidth.x;
        v[2] = (u32)(s32)p->lopnWidth.y;
        v[3] = p->lopnColor;
    } else {                            /* OBJ_BRUSH */
        const LOGBRUSH16 *b = (const LOGBRUSH16 *)o;
        v[0] = b->lbStyle;
        v[1] = b->lbColor;
        v[2] = (u32)(s32)b->lbHatch;
    }
    return (u32)(s32)(s16)((ENUM2)c->proc)((u32)v, c->lp);
}

u32 __stdcall EnumObjects__(u32 hdc, u32 type, u32 proc, u32 lp)
{
    static u32 stub;
    ECTX c;
    T16ARGS a;
    GDI16(f, "ENUMOBJECTS");
    if (!proc)
        return 0;
    if (!stub)
        stub = t32_cb((u32)enum_obj_in, 4, T32_CB_WORDS);
    c.proc = proc;
    c.lp = lp;
    c.type = type;
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, type);
    t32_d(&a, stub);
    t32_d(&a, (u32)&c);
    return (u32)(s32)(s16)t32_call(f, &a);
}

/* ---- bitmaps and DIBs ---- */

typedef struct {
    u32 biSize;
    s32 biWidth, biHeight;
    u16 biPlanes, biBitCount;
    u32 biCompression, biSizeImage;
    s32 biXPelsPerMeter, biYPelsPerMeter;
    u32 biClrUsed, biClrImportant;
} BIH;

/* the header's bytes: at least a BITMAPINFOHEADER's, whatever biSize says
   (with a zeroed one, a pointer of biSize bytes made 16-bit GDI fault
   where 3.1's Win32s gets 0 back: W32ALL) */
static u32 bih_size(const BIH *b)
{
    if (b->biSize == 12)                /* BITMAPCOREHEADER */
        return 12;
    return b->biSize > 40 ? b->biSize : 40;
}

/* the colour table's bytes (DIB_PAL_COLORS: words) */
static u32 dib_colors_bytes(const BIH *b, u32 usage)
{
    u32 n, bpp;
    if (b->biSize == 12) {
        bpp = ((const u16 *)b)[5];
        n = bpp <= 8 ? 1u << bpp : 0;
        return n * (usage == 1 ? 2 : 3);
    }
    bpp = b->biBitCount;
    n = b->biClrUsed ? b->biClrUsed : (bpp && bpp <= 8 ? 1u << bpp : 0);
    if (b->biCompression == 3)          /* BI_BITFIELDS */
        return 12;
    return n * (usage == 1 ? 2 : 4);
}

static u32 dib_bits_size(const BIH *b, u32 lines)
{
    u32 w, bpp, h;
    if (b->biSize == 12) {
        w = ((const u16 *)b)[2];
        h = ((const u16 *)b)[3];
        bpp = ((const u16 *)b)[5];
    } else {
        if (b->biCompression == 1 || b->biCompression == 2)    /* RLE */
            return b->biSizeImage;
        w = (u32)b->biWidth;
        h = (u32)(b->biHeight < 0 ? -b->biHeight : b->biHeight);
        bpp = b->biBitCount;
    }
    if (lines && lines < h)
        h = lines;
    return ((w * bpp + 31) / 32) * 4 * h;
}

u32 __stdcall CreateBitmap(u32 w, u32 h, u32 planes, u32 bpp, const void *bits)
{
    T16ARGS a;
    u32 p = 0, r;
    GDI16(f, "CREATEBITMAP");
    if (bits)
        p = t32_ptr(bits, ((LOW(w) * (bpp & 0xFF) + 15) / 16) * 2 * LOW(h) * (planes & 0xFF));
    a.n = 0;
    t32_w(&a, w);
    t32_w(&a, h);
    t32_w(&a, planes);
    t32_w(&a, bpp);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    return r;
}

u32 __stdcall CreateBitmapIndirect(const u32 *bm)
{
    if (!bm)
        return 0;
    return CreateBitmap(bm[1], bm[2], ((const u16 *)bm)[8], ((const u16 *)bm)[9],
                        (const void *)bm[5]);
}

u32 __stdcall CreateDIBitmap__(u32 hdc, const BIH *bih, u32 init, const void *bits,
                             const BIH *bmi, u32 usage)
{
    T16ARGS a;
    u32 ph, pb = 0, pi = 0, r;
    GDI16(f, "CREATEDIBITMAP");
    ph = bih ? t32_ptr(bih, bih_size(bih)) : 0;
    if (bmi)
        pi = t32_ptr(bmi, bih_size(bmi) + dib_colors_bytes(bmi, usage));
    if (bits && bmi && (init & 4))
        pb = t32_ptr(bits, dib_bits_size(bmi, 0));
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, ph);
    t32_d(&a, init);
    t32_d(&a, pb);
    t32_d(&a, pi);
    t32_w(&a, usage);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(ph);
    t32_free(pi);
    t32_free(pb);
    return r;
}

u32 __stdcall GetDIBits__(u32 hdc, u32 hbm, u32 start, u32 lines, void *bits, BIH *bmi, u32 usage)
{
    T16ARGS a;
    u32 pi, pb = 0, r;
    GDI16(f, "GETDIBITS");
    if (!bmi)
        return 0;
    /* the header, and the largest colour table it may get */
    pi = t32_ptr(bmi, bih_size(bmi) + (bmi->biBitCount && bmi->biBitCount <= 8
                                       ? dib_colors_bytes(bmi, usage) : 0));
    if (bits)
        pb = t32_ptr(bits, dib_bits_size(bmi, lines));
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, hbm);
    t32_w(&a, start);
    t32_w(&a, lines);
    t32_d(&a, pb);
    t32_d(&a, pi);
    t32_w(&a, usage);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(pi);
    t32_free(pb);
    return r;
}

u32 __stdcall SetDIBits__(u32 hdc, u32 hbm, u32 start, u32 lines, const void *bits,
                        const BIH *bmi, u32 usage)
{
    T16ARGS a;
    u32 pi, pb, r;
    GDI16(f, "SETDIBITS");
    if (!bmi || !bits)
        return 0;
    pi = t32_ptr(bmi, bih_size(bmi) + dib_colors_bytes(bmi, usage));
    pb = t32_ptr(bits, dib_bits_size(bmi, lines));
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, hbm);
    t32_w(&a, start);
    t32_w(&a, lines);
    t32_d(&a, pb);
    t32_d(&a, pi);
    t32_w(&a, usage);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(pi);
    t32_free(pb);
    return r;
}

u32 __stdcall SetDIBitsToDevice__(u32 hdc, u32 x, u32 y, u32 w, u32 h, u32 xs, u32 ys,
                                u32 start, u32 lines, const void *bits, const BIH *bmi,
                                u32 usage)
{
    T16ARGS a;
    u32 pi, pb, r;
    GDI16(f, "SETDIBITSTODEVICE");
    if (!bmi || !bits)
        return 0;
    pi = t32_ptr(bmi, bih_size(bmi) + dib_colors_bytes(bmi, usage));
    pb = t32_ptr(bits, dib_bits_size(bmi, lines));
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, x);
    t32_w(&a, y);
    t32_w(&a, w);
    t32_w(&a, h);
    t32_w(&a, xs);
    t32_w(&a, ys);
    t32_w(&a, start);
    t32_w(&a, lines);
    t32_d(&a, pb);
    t32_d(&a, pi);
    t32_w(&a, usage);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(pi);
    t32_free(pb);
    return r;
}

u32 __stdcall StretchDIBits__(u32 hdc, u32 xd, u32 yd, u32 wd, u32 hd, u32 xs, u32 ys,
                            u32 ws, u32 hs, const void *bits, const BIH *bmi, u32 usage,
                            u32 rop)
{
    T16ARGS a;
    u32 pi, pb, r;
    GDI16(f, "STRETCHDIBITS");
    if (!bmi || !bits)
        return 0;
    pi = t32_ptr(bmi, bih_size(bmi) + dib_colors_bytes(bmi, usage));
    pb = t32_ptr(bits, dib_bits_size(bmi, 0));
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, xd);
    t32_w(&a, yd);
    t32_w(&a, wd);
    t32_w(&a, hd);
    t32_w(&a, xs);
    t32_w(&a, ys);
    t32_w(&a, ws);
    t32_w(&a, hs);
    t32_d(&a, pb);
    t32_d(&a, pi);
    t32_w(&a, usage);
    t32_d(&a, rop);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(pi);
    t32_free(pb);
    return r;
}

/* ---- polygons ---- */

/* POINTs and their counts, made 16-bit: the 16:16 pointers at *pp, *pc */
static void *poly16(const s32 *pts, const s32 *counts, u32 n, u32 *pp, u32 *pc)
{
    u32 total = 0, i;
    s16 *v;
    for (i = 0; i < n; i++)
        total += (u32)counts[i];
    v = (s16 *)t32_alloc(total * 4 + n * 2);
    if (!v)
        return 0;
    for (i = 0; i < total * 2; i++)
        v[i] = (s16)pts[i];
    for (i = 0; i < n; i++)
        v[total * 2 + i] = (s16)counts[i];
    *pp = t32_ptr(v, total * 4);
    *pc = t32_ptr(v + total * 2, n * 2);
    return v;
}

u32 __stdcall PolyPolygon__(u32 hdc, const s32 *pts, const s32 *counts, u32 n)
{
    T16ARGS a;
    u32 pp, pc, r;
    void *v;
    GDI16(f, "POLYPOLYGON");
    if (!pts || !counts || !n)
        return 0;
    v = poly16(pts, counts, n, &pp, &pc);
    if (!v)
        return 0;
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, pp);
    t32_d(&a, pc);
    t32_w(&a, n);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(pp);
    t32_free(pc);
    t32_mfree(v);
    return r;
}

u32 __stdcall CreatePolyPolygonRgn__(const s32 *pts, const s32 *counts, u32 n, u32 mode)
{
    T16ARGS a;
    u32 pp, pc, r;
    void *v;
    GDI16(f, "CREATEPOLYPOLYGONRGN");
    if (!pts || !counts || !n)
        return 0;
    v = poly16(pts, counts, n, &pp, &pc);
    if (!v)
        return 0;
    a.n = 0;
    t32_d(&a, pp);
    t32_d(&a, pc);
    t32_w(&a, n);
    t32_w(&a, mode);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(pp);
    t32_free(pc);
    t32_mfree(v);
    return r;
}

/* LineDDA's procedure (int x, int y, LPARAM) */
typedef void (__stdcall *DDAPROC)(s32, s32, u32);

static u32 __stdcall dda_in(u32 x, u32 y, u32 hi, u32 lo)
{
    ECTX *c = (ECTX *)(lo | (hi << 16));
    ((DDAPROC)c->proc)((s16)x, (s16)y, c->lp);
    return 0;
}

u32 __stdcall LineDDA(u32 x1, u32 y1, u32 x2, u32 y2, u32 proc, u32 lp)
{
    static u32 stub;
    ECTX c;
    T16ARGS a;
    GDI16(f, "LINEDDA");
    if (!proc)
        return 0;
    if (!stub)
        stub = t32_cb((u32)dda_in, 4, T32_CB_WORDS);
    c.proc = proc;
    c.lp = lp;
    a.n = 0;
    t32_w(&a, x1);
    t32_w(&a, y1);
    t32_w(&a, x2);
    t32_w(&a, y2);
    t32_d(&a, stub);
    t32_d(&a, (u32)&c);
    t32_call(f, &a);
    return 1;
}

/* ---- fonts ---- */

u32 __stdcall CreateFontIndirectA(const LOGFONT32 *lf)
{
    LOGFONT16 l;
    T16ARGS a;
    u32 p, r;
    GDI16(f, "CREATEFONTINDIRECT");
    if (!lf)
        return 0;
    lf16_from32(&l, lf);
    p = t32_ptr(&l, sizeof l);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    return r;
}

u32 __stdcall GetTextMetricsA__(u32 hdc, TEXTMETRIC32 *tm)
{
    TEXTMETRIC16 t;
    T16ARGS a;
    u32 p, r;
    GDI16(f, "GETTEXTMETRICS");
    if (!tm)
        return 0;
    p = t32_ptr(&t, sizeof t);
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    if (r)
        tm32_from16(tm, &t);
    return r;
}

/* OUTLINETEXTMETRIC: after the TEXTMETRIC, a filler byte and the PANOSE
   number, 31 values (int or UINT) and four string offsets; the strings
   after it. Signed: the slope, the angle, ascent and descent, the font
   box, the Mac ascent and descent, the sub- and superscript values, the
   strikeout position, the underscore's size and position. */
static const u8 otm_signed[31] = {
    0, 0, 1, 1, 1, 0, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0,
    1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1
};

u32 __stdcall GetOutlineTextMetricsA__(u32 hdc, u32 cb, u8 *otm)
{
    T16ARGS a;
    u32 n16, p, r, i, n32;
    u8 *b;
    const u32 head16 = 2 + sizeof(TEXTMETRIC16) + 1 + 10, head32 = 4 + sizeof(TEXTMETRIC32) + 1 + 10;
    const u32 fix16 = head16 + 31 * 2 + 4 * 2, fix32 = ((head32 + 3) & ~3u) + 31 * 4 + 4 * 4;
    GDI16(f, "GETOUTLINETEXTMETRICS");
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, 0);
    t32_d(&a, 0);
    n16 = t32_call(f, &a) & 0xFFFFu;
    if (!n16)
        return 0;
    n32 = n16 - fix16 + fix32;
    if (!otm)
        return n32;
    b = (u8 *)t32_alloc(n16);
    if (!b)
        return 0;
    p = t32_ptr(b, n16);
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, n16);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    if (r) {
        u8 *o = (u8 *)t32_alloc(n32);
        const s16 *v = (const s16 *)(b + head16);
        s32 *w;
        if (o) {
            *(u32 *)o = n32;
            tm32_from16((TEXTMETRIC32 *)(o + 4), (const TEXTMETRIC16 *)(b + 2));
            t32_copy(o + 4 + sizeof(TEXTMETRIC32), b + 2 + sizeof(TEXTMETRIC16), 11);
            w = (s32 *)(o + ((head32 + 3) & ~3u));
            for (i = 0; i < 31; i++)
                w[i] = otm_signed[i] ? (s32)v[i] : (s32)(u16)v[i];
            for (i = 0; i < 4; i++) {
                u16 off = (u16)v[31 + i];
                w[31 + i] = off ? (s32)(off - fix16 + fix32) : 0;
            }
            t32_copy(o + fix32, b + fix16, n16 - fix16);
            t32_copy(otm, o, cb < n32 ? cb : n32);
            t32_mfree(o);
        }
    }
    t32_mfree(b);
    return r ? n32 : 0;
}

u32 __stdcall GetCharWidthA__(u32 hdc, u32 first, u32 last, s32 *buf)
{
    T16ARGS a;
    u32 n, p, r, i;
    s16 *v;
    GDI16(f, "GETCHARWIDTH");
    if (!buf || last < first)
        return 0;
    n = last - first + 1;
    v = (s16 *)t32_alloc(n * 2);
    if (!v)
        return 0;
    p = t32_ptr(v, n * 2);
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, first);
    t32_w(&a, last);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    for (i = 0; r && i < n; i++)
        buf[i] = v[i];
    t32_mfree(v);
    return r;
}

u32 __stdcall GetCharABCWidthsA__(u32 hdc, u32 first, u32 last, s32 *buf)
{
    T16ARGS a;
    u32 n, p, r, i;
    s16 *v;
    GDI16(f, "GETCHARABCWIDTHS");
    if (!buf || last < first)
        return 0;
    n = last - first + 1;
    v = (s16 *)t32_alloc(n * 6);
    if (!v)
        return 0;
    p = t32_ptr(v, n * 6);
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, first);
    t32_w(&a, last);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    for (i = 0; r && i < n; i++) {
        buf[i * 3] = v[i * 3];
        buf[i * 3 + 1] = (u16)v[i * 3 + 1];
        buf[i * 3 + 2] = v[i * 3 + 2];
    }
    t32_mfree(v);
    return r;
}

u32 __stdcall GetKerningPairsA__(u32 hdc, u32 n, u16 *kp)
{
    T16ARGS a;
    u32 p = 0, r, i;
    u16 *v = 0;
    GDI16(f, "GETKERNINGPAIRS");
    if (kp && n) {
        v = (u16 *)t32_alloc(n * 6);
        if (!v)
            return 0;
        p = t32_ptr(v, n * 6);
    }
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, kp ? n : 0);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    for (i = 0; v && i < r && i < n; i++) {
        kp[i * 4] = v[i * 3];
        kp[i * 4 + 1] = v[i * 3 + 1];
        *(s32 *)&kp[i * 4 + 2] = (s16)v[i * 3 + 2];
    }
    t32_mfree(v);
    return r;
}

u32 __stdcall GetGlyphOutlineA__(u32 hdc, u32 ch, u32 fmt, u32 *gm, u32 cb, void *buf,
                               const void *mat)
{
    T16ARGS a;
    u16 g[6];
    u32 pg, pb = 0, pm, r;
    GDI16(f, "GETGLYPHOUTLINE");
    pg = t32_ptr(g, sizeof g);
    if (buf && cb)
        pb = t32_ptr(buf, cb);
    pm = t32_ptr(mat, 16);
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, ch);
    t32_w(&a, fmt);
    t32_d(&a, pg);
    t32_d(&a, cb);
    t32_d(&a, pb);
    t32_d(&a, pm);
    r = t32_call(f, &a);
    t32_free(pg);
    t32_free(pb);
    t32_free(pm);
    if (gm && r != 0xFFFFFFFFu) {
        gm[0] = g[0];
        gm[1] = g[1];
        gm[2] = (u32)(s32)(s16)g[2];
        gm[3] = (u32)(s32)(s16)g[3];
        ((s16 *)&gm[4])[0] = (s16)g[4];
        ((s16 *)&gm[4])[1] = (s16)g[5];
    }
    return r;
}

/* EnumFonts' and EnumFontFamilies' procedure: (LOGFONT FAR *, TEXTMETRIC
   FAR *, int, LPARAM), the pointers' selectors and offsets */
typedef u32 (__stdcall *FONTPROC)(u32, u32, u32, u32);

static u32 __stdcall font_in(u32 ls, u32 lo_, u32 ts, u32 to, u32 type, u32 hi, u32 lo)
{
    ECTX *c = (ECTX *)(lo | (hi << 16));
    const u8 *lf16 = (const u8 *)t32_flat((ls << 16) | lo_);
    const u8 *tm16 = (const u8 *)t32_flat((ts << 16) | to);
    u8 elf[60 + 64 + 32];
    NTM32 ntm;
    t32_zero(&ntm, sizeof ntm);
    lf32_from16((LOGFONT32 *)elf, (const LOGFONT16 *)lf16);
    if (c->type) {                      /* EnumFontFamilies: ENUMLOGFONT's names */
        t32_copy(elf + 60, lf16 + sizeof(LOGFONT16), 64 + 32);
    } else {
        t32_zero(elf + 60, 64 + 32);
    }
    tm32_from16(&ntm.tm, (const TEXTMETRIC16 *)tm16);
    if (type & 4) {                     /* TRUETYPE_FONTTYPE: NEWTEXTMETRIC */
        const NTM16 *n = (const NTM16 *)tm16;
        ntm.ntmFlags = n->ntmFlags;
        ntm.ntmSizeEM = n->ntmSizeEM;
        ntm.ntmCellHeight = n->ntmCellHeight;
        ntm.ntmAvgWidth = n->ntmAvgWidth;
    }
    return (u32)(s32)(s16)((FONTPROC)c->proc)((u32)elf, (u32)&ntm, type, c->lp);
}

static u32 enum_fonts(const char *name, u32 hdc, const char *face, u32 proc, u32 lp, int fam)
{
    static u32 stub, fe, ff;
    ECTX c;
    T16ARGS a;
    u32 s, r;
    if (!proc)
        return 0;
    if (!stub)
        stub = t32_cb((u32)font_in, 7, T32_CB_WORDS);
    c.proc = proc;
    c.lp = lp;
    c.type = fam;
    s = t32_str(face);
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, s);
    t32_d(&a, stub);
    t32_d(&a, (u32)&c);
    r = (u32)(s32)(s16)t32_call(t32_procc("GDI", name, fam ? &ff : &fe), &a);
    t32_unstr(s, face);
    return r;
}

u32 __stdcall EnumFontsA__(u32 hdc, const char *face, u32 proc, u32 lp)
{
    return enum_fonts("ENUMFONTS", hdc, face, proc, lp, 0);
}

u32 __stdcall EnumFontFamiliesA__(u32 hdc, const char *face, u32 proc, u32 lp)
{
    return enum_fonts("ENUMFONTFAMILIES", hdc, face, proc, lp, 1);
}

/* ---- palettes ---- */

u32 __stdcall CreatePalette__(const u16 *lp)
{
    T16ARGS a;
    u32 p, r;
    GDI16(f, "CREATEPALETTE");
    if (!lp)
        return 0;
    p = t32_ptr(lp, 4 + (u32)lp[1] * 4);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    return r;
}

/* no halftone palette in 3.1: the 6 x 6 x 6 cube and the 20 system
   colours' places left as they are (UNVERIFIED Win32s's) */
u32 __stdcall CreateHalftonePalette(u32 hdc)
{
    u16 *p;
    u32 i, r;
    (void)hdc;
    p = (u16 *)t32_alloc(4 + 216 * 4);
    if (!p)
        return 0;
    p[0] = 0x300;
    p[1] = 216;
    for (i = 0; i < 216; i++) {
        u8 *e = (u8 *)&p[2 + i * 2];
        e[0] = (u8)((i / 36) * 51);
        e[1] = (u8)(((i / 6) % 6) * 51);
        e[2] = (u8)((i % 6) * 51);
        e[3] = 0;
    }
    r = CreatePalette(p);
    t32_mfree(p);
    return r;
}

/* ---- metafiles: handle tables of words in 16 bits ---- */

u32 __stdcall PlayMetaFileRecord(u32 hdc, u32 *ht, const u8 *rec, u32 n)
{
    T16ARGS a;
    u16 *v;
    u32 pt, pr, i;
    GDI16(f, "PLAYMETAFILERECORD");
    if (!rec)
        return 0;
    v = (u16 *)t32_alloc(n * 2 + 2);
    if (!v)
        return 0;
    for (i = 0; ht && i < n; i++)
        v[i] = (u16)ht[i];
    pt = t32_ptr(v, n * 2 + 2);
    pr = t32_ptr(rec, *(const u32 *)rec > 3 ? *(const u32 *)rec * 2 : 6);    /* (a header at least) */
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, pt);
    t32_d(&a, pr);
    t32_w(&a, n);
    t32_call(f, &a);
    for (i = 0; ht && i < n; i++)
        ht[i] = v[i];
    t32_free(pt);
    t32_free(pr);
    t32_mfree(v);
    return 1;
}

/* EnumMetaFile's procedure (HDC, HANDLETABLE FAR *, METARECORD FAR *,
   int, LPARAM) */
typedef u32 (__stdcall *MFPROC)(u32, u32, u32, u32, u32);

static u32 __stdcall mf_in(u32 hdc, u32 hs, u32 ho, u32 rs, u32 ro, u32 n, u32 hi, u32 lo)
{
    ECTX *c = (ECTX *)(lo | (hi << 16));
    u16 *t16 = (u16 *)t32_flat((hs << 16) | ho);
    u32 *t = (u32 *)t32_alloc(n * 4 + 4), i, r;
    for (i = 0; t && i < n; i++)
        t[i] = t16[i];
    r = ((MFPROC)c->proc)(hdc, (u32)t, t32_flat((rs << 16) | ro), (u32)(s32)(s16)n, c->lp);
    for (i = 0; t && i < n; i++)
        t16[i] = (u16)t[i];
    t32_mfree(t);
    return (u32)(s32)(s16)r;
}

u32 __stdcall EnumMetaFile__(u32 hdc, u32 hmf, u32 proc, u32 lp)
{
    static u32 stub;
    ECTX c;
    T16ARGS a;
    GDI16(f, "ENUMMETAFILE");
    if (!proc)
        return 0;
    if (!stub)
        stub = t32_cb((u32)mf_in, 8, T32_CB_WORDS);
    c.proc = proc;
    c.lp = lp;
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, hmf);
    t32_d(&a, stub);
    t32_d(&a, (u32)&c);
    return t32_call(f, &a) & 0xFFFFu;
}

/* a memory metafile's bits: its whole block, as 3.1's Win32s gives them
   (W32RO: 128 bytes for a metafile of mtSize 49 words, 192 for 73: the
   block's size, the bytes after the metafile whatever the block holds) */
u32 __stdcall GetMetaFileBitsEx__(u32 hmf, u32 cb, void *buf)
{
    static u32 gl, gu, gs;
    T16ARGS a;
    u32 p16, n;
    const u16 *h;
    a.n = 0;
    t32_w(&a, hmf);
    p16 = t32_call(kern("GLOBALLOCK", &gl), &a);
    if (!p16)
        return 0;
    h = (const u16 *)t32_flat(p16);
    n = 0;
    if (h[0] == 1) {                    /* (UNVERIFIED: disk metafiles) */
        u32 m = (*(const u32 *)&h[3]) * 2;
        a.n = 0;
        t32_w(&a, hmf);
        n = t32_call(kern("GLOBALSIZE", &gs), &a);
        if (n < m)
            n = m;
    }
    if (buf && n)
        t32_copy(buf, h, cb < n ? cb : n);
    a.n = 0;
    t32_w(&a, hmf);
    t32_call(kern("GLOBALUNLOCK", &gu), &a);
    return n;
}

u32 __stdcall SetMetaFileBitsEx__(u32 cb, const void *data)
{
    T16ARGS a;
    u32 h;
    GDI16(f, "SETMETAFILEBITS");
    h = g16_from(data, cb);
    if (!h)
        return 0;
    a.n = 0;
    t32_w(&a, h);
    return t32_call(f, &a) & 0xFFFFu;
}

/* ---- printing ---- */

u32 __stdcall StartDocA__(u32 hdc, const u32 *di)
{
    DOCINFO16 d;
    T16ARGS a;
    u32 p, r;
    GDI16(f, "STARTDOC");
    if (!di)
        return 0;
    d.cbSize = sizeof d;
    d.lpszDocName = t32_str((const char *)di[1]);
    d.lpszOutput = t32_str((const char *)di[2]);
    p = t32_ptr(&d, sizeof d);
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, p);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(p);
    t32_unstr(d.lpszDocName, (const char *)di[1]);
    t32_unstr(d.lpszOutput, (const char *)di[2]);
    return r;
}

/* the abort procedure (HDC, int) */
typedef u32 (__stdcall *ABORTPROC)(u32, s32);

static u32 __stdcall abort_in(u32 proc, u32 hdc, u32 code)
{
    return ((ABORTPROC)proc)(hdc, (s16)code) ? 1 : 0;
}

static u32 abort_stub(u32 proc)
{
    static u32 p32[8], p16[8], n;
    u32 i;
    for (i = 0; i < n; i++)
        if (p32[i] == proc)
            return p16[i];
    i = t32_cbx((u32)abort_in, 2, T32_CB_WORDS_DATA, proc);
    if (i && n < 8) {
        p32[n] = proc;
        p16[n++] = i;
    }
    return i;
}

u32 __stdcall SetAbortProc__(u32 hdc, u32 proc)
{
    T16ARGS a;
    GDI16(f, "SETABORTPROC");
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, proc ? abort_stub(proc) : 0);
    return (u32)(s32)(s16)t32_call(f, &a);
}

/* Escape: the escapes whose data changes size (QUERYESCSUPPORT's int,
   the POINT and RECT results), SETABORTPROC's procedure; others' data as
   it is (the output's size unknown: a 64 KB selector) */
static u32 escape(u32 hdc, u32 n, u32 cbin, const void *in, u32 cbout, void *out)
{
    T16ARGS a;
    u32 pi = 0, po = 0, r;
    s16 q;
    union { POINT16 pt; RECT16 rc; } o;
    GDI16(f, "ESCAPE");
    if (!hdc)
        return 0xFFFFFFFFu;             /* (3.1's Win32s; the last error 57h: local57) */
    switch (n) {
    case 8:                             /* QUERYESCSUPPORT */
        if (!in)
            return 0;
        q = (s16)*(const s32 *)in;
        pi = t32_ptr(&q, 2);
        cbin = 2;
        break;
    case 9:                             /* SETABORTPROC */
        return SetAbortProc(hdc, (u32)in) ? 1 : 0;
    case 12: case 13: case 14:          /* GETPHYSPAGESIZE, GETPRINTINGOFFSET, GETSCALINGFACTOR */
        po = t32_ptr(&o.pt, sizeof o.pt);
        break;
    case 3:                             /* NEXTBAND */
        po = t32_ptr(&o.rc, sizeof o.rc);
        break;
    default:
        if (in)
            pi = t32_ptr(in, cbin);
        if (out)
            po = t32_ptr(out, cbout ? cbout : 0xFFFF);
        break;
    }
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, n);
    t32_w(&a, cbin);
    t32_d(&a, pi);
    t32_d(&a, po);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(pi);
    t32_free(po);
    if (out && (n == 12 || n == 13 || n == 14))
        t32_pt_out((u32)out, &o.pt);
    if (out && n == 3)
        t32_rect_out((u32)out, &o.rc);
    return r;
}

u32 __stdcall Escape__(u32 hdc, u32 n, u32 cbin, const void *in, void *out)
{
    return escape(hdc, n, cbin, in, 0, out);
}

u32 __stdcall ExtEscape__(u32 hdc, u32 n, u32 cbin, const void *in, u32 cbout, void *out)
{
    return escape(hdc, n, cbin, in, cbout, out);
}

/* StartPage: a failure 0 (3.1's Win32s), not 16-bit GDI's -1 */
u32 __stdcall StartPage(u32 hdc)
{
    T16ARGS a;
    s32 r;
    GDI16(f, "STARTPAGE");
    a.n = 0;
    t32_w(&a, hdc);
    r = (s16)t32_call(f, &a);
    return r < 0 ? 0 : (u32)r;
}

/* ---- the DLL's entry ---- */

u32 __stdcall gdi32_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1)
        return t32_init();
    return 1;
}
