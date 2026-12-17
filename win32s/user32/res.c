/*
 * res.c - w16's USER32: the Win32 module's resources (its PE resources,
 * which 16-bit USER cannot load: the program's 16-bit module is
 * WIN32S.EXE) made into 16-bit objects: strings, menus (LoadMenuIndirect
 * of the template made ANSI), accelerators (a 16-bit table in global
 * memory, which TranslateAccelerator locks as a resource), bitmaps
 * (CreateDIBitmap), icons and cursors (CreateIcon, CreateCursor from the
 * DIB's bits made device bits), dialogs (the template made 16-bit:
 * DialogBoxIndirectParam, CreateDialogIndirectParam).
 * A resource with no module, or a system one (an integer name from
 * 32512 up) the module has not, is USER's own.
 */
#include "thunk32.h"
#include "user32i.h"

#define LOW(v)  ((u32)(v) & 0xFFFFu)

u32 __stdcall FindResourceA(u32, u32, u32);
/* (defined below as NAME__, the generated NAME around them: local57) */
u32 __stdcall LoadBitmapA(u32, u32);
u32 __stdcall LoadIconA(u32, u32);
u32 __stdcall LoadCursorA(u32, u32);
u32 __stdcall LoadMenuA(u32, u32);
u32 __stdcall CopyIcon(u32);
u32 __stdcall CreateIcon(u32, u32, u32, u32, u32, const void *, const void *);
u32 __stdcall CreateCursor(u32, u32, u32, u32, u32, const void *, const void *);
int __stdcall IsBadReadPtr(const void *, u32);
u32 __stdcall LoadResource(u32, u32);
void *__stdcall LockResource(u32);
u32 __stdcall SizeofResource(u32, u32);

const void *res_find(u32 hmod, u32 type, u32 name, u32 *size)
{
    u32 r, d;
    if (!hmod)
        hmod = GetModuleHandleA(0);
    r = FindResourceA(hmod, name, type);
    if (!r)
        return 0;
    d = LoadResource(hmod, r);
    if (size)
        *size = SizeofResource(hmod, r);
    return d ? LockResource(d) : 0;
}

/**
 * @brief A UTF-16 character of a resource as an ANSI (1252) byte, as
 *        Win32s converts resource text: the 80h-9Fh range by the
 *        published table as it stood before 1998 (U+2122 is 99h: Photoshop
 *        4.0.1's splash), "?" for the others above FFh.
 * @param w the character
 * @return its byte
 */
static u8 w2a(u16 w)
{
    static const u16 hi[32] = {
        0x0080, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x008E, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x009E, 0x0178
    };
    u32 k;
    if (w < 0x80 || (w >= 0xA0 && w < 0x100))
        return (u8)w;
    for (k = 0; k < 32; k++)
        if (hi[k] == w)
            return (u8)(0x80 + k);
    return '?';
}

static u32 kproc(const char *name, u32 *cache)
{
    if (!*cache)
        *cache = t32_proc("KERNEL", name);
    return *cache;
}

static u32 uproc(const char *name, u32 *cache)
{
    if (!*cache)
        *cache = t32_proc("USER", name);
    return *cache;
}

static u32 gproc(const char *name, u32 *cache)
{
    if (!*cache)
        *cache = t32_proc("GDI", name);
    return *cache;
}

/* a 16-bit global block with a copy of n bytes (0: none) */
u32 global16_from(const void *p, u32 n)
{
    static u32 ga, gl, gu;
    T16ARGS a;
    u32 h, p16;
    a.n = 0;
    t32_w(&a, 0x42);                    /* GMEM_MOVEABLE | GMEM_ZEROINIT */
    t32_d(&a, n ? n : 1);
    h = t32_call(kproc("GLOBALALLOC", &ga), &a) & 0xFFFFu;
    if (!h)
        return 0;
    a.n = 0;
    t32_w(&a, h);
    p16 = t32_call(kproc("GLOBALLOCK", &gl), &a);
    if (p16 && p)
        t32_copy((void *)t32_flat(p16), p, n);
    a.n = 0;
    t32_w(&a, h);
    t32_call(kproc("GLOBALUNLOCK", &gu), &a);
    return h;
}

static void global16_free(u32 h)
{
    static u32 gf;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, h);
    t32_call(kproc("GLOBALFREE", &gf), &a);
}

/* a system resource: USER's (LoadIcon, LoadCursor, LoadBitmap of no
   instance) */
static u32 user_res(const char *proc, u32 *cache, u32 name)
{
    T16ARGS a;
    u32 s, r;
    s = t32_str((const char *)name);
    a.n = 0;
    t32_w(&a, 0);
    t32_d(&a, s);
    r = t32_call(uproc(proc, cache), &a) & 0xFFFFu;
    t32_unstr(s, (const char *)name);
    return r;
}

/* ---- strings ---- */

u32 __stdcall LoadStringA(u32 hinst, u32 id, char *buf, u32 n)
{
    const u16 *p;
    u32 i, len;
    if (!buf || !n)
        return 0;
    buf[0] = 0;
    p = (const u16 *)res_find(hinst, 6, (id >> 4) + 1, 0);    /* RT_STRING */
    if (!p)
        return 0;
    for (i = 0; i < (id & 15); i++)
        p += 1 + *p;
    len = *p++;
    if (len > n - 1)
        len = n - 1;
    for (i = 0; i < len; i++)
        buf[i] = (char)w2a(p[i]);
    buf[len] = 0;
    return len;
}

/* ---- menus ---- */

/* the items of a menu template (MF_POPUP 10h, MF_END 80h), WCHAR strings
   made ANSI */
static const u16 *menu_items(const u16 *s, u8 **d, const u8 *end)
{
    u16 flags;
    do {
        if (*d + 260 > end || IsBadReadPtr(s, 4))
            return 0;                   /* no MF_END: not a template */
        flags = *s++;
        *(u16 *)*d = flags;
        *d += 2;
        if (!(flags & 0x10)) {
            *(u16 *)*d = *s++;
            *d += 2;
        }
        while (*s && *d + 2 < end)
            *(*d)++ = w2a(*s++);
        *(*d)++ = 0;
        s++;
        if ((flags & 0x10) && !(s = menu_items(s, d, end)))
            return 0;
    } while (!(flags & 0x80));
    return s;
}

u32 __stdcall LoadMenuIndirectA(const u16 *t)
{
    static u32 f;
    T16ARGS a;
    u8 *b, *d;
    u32 p, r, n;
    const u16 *e;
    if (!t || t[0] != 0)                /* (no MENUEX_TEMPLATE in 3.1) */
        return 0;
    /* a template's ANSI copy is shorter than it is: size it by a walk */
    b = (u8 *)t32_alloc(8192);
    if (!b)
        return 0;
    b[0] = b[1] = b[2] = b[3] = 0;
    d = b + 4;
    e = menu_items(t + 2 + t[1] / 2, &d, b + 8192);
    n = (u32)(d - b);
    if (!e) {
        t32_mfree(b);
        SetLastError(87);
        return 0;
    }
    p = t32_ptr(b, n);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(uproc("LOADMENUINDIRECT", &f), &a) & 0xFFFFu;
    t32_free(p);
    t32_mfree(b);
    return r;
}

u32 __stdcall LoadMenuA__(u32 hinst, u32 name)
{
    const u16 *t = (const u16 *)res_find(hinst, 4, name, 0);    /* RT_MENU */
    return t ? LoadMenuIndirectA(t) : 0;
}

/* ---- accelerators: Win32's 8-byte entries, 3.1's 5-byte ones ---- */

u32 __stdcall LoadAcceleratorsA__(u32 hinst, u32 name)
{
    const u16 *t;
    u8 *b;
    u32 sz, n, i, h;
    t = (const u16 *)res_find(hinst, 9, name, &sz);            /* RT_ACCELERATOR */
    if (!t)
        return 0;
    n = sz / 8;
    b = (u8 *)t32_alloc(n * 5 + 1);
    if (!b)
        return 0;
    for (i = 0; i < n; i++) {
        b[i * 5] = (u8)t[i * 4];
        *(u16 *)&b[i * 5 + 1] = t[i * 4 + 1];
        *(u16 *)&b[i * 5 + 3] = t[i * 4 + 2];
        if (t[i * 4] & 0x80)
            break;
    }
    h = global16_from(b, n * 5);
    t32_mfree(b);
    return h;
}

/* Win32 ACCEL entries out of a table of ours: fVirt, key, cmd (6 bytes) */
u32 __stdcall CopyAcceleratorTableA(u32 h, u8 *out, u32 n)
{
    static u32 gl, gu, gs;
    T16ARGS a;
    u32 p16, sz, cnt, i;
    const u8 *s;
    a.n = 0;
    t32_w(&a, h);
    sz = t32_call(kproc("GLOBALSIZE", &gs), &a);
    a.n = 0;
    t32_w(&a, h);
    p16 = t32_call(kproc("GLOBALLOCK", &gl), &a);
    if (!p16)
        return 0;
    s = (const u8 *)t32_flat(p16);
    for (cnt = 0; cnt * 5 < sz; cnt++)
        if (s[cnt * 5] & 0x80) {
            cnt++;
            break;
        }
    if (out) {
        if (n < cnt)
            cnt = n;
        for (i = 0; i < cnt; i++) {
            out[i * 6] = (u8)(s[i * 5] & 0x7F);
            out[i * 6 + 1] = 0;
            *(u16 *)&out[i * 6 + 2] = *(const u16 *)&s[i * 5 + 1];
            *(u16 *)&out[i * 6 + 4] = *(const u16 *)&s[i * 5 + 3];
        }
    }
    a.n = 0;
    t32_w(&a, h);
    t32_call(kproc("GLOBALUNLOCK", &gu), &a);
    return cnt;
}

/* ---- DIBs ---- */

typedef struct {
    u32 biSize;
    s32 biWidth, biHeight;
    u16 biPlanes, biBitCount;
    u32 biCompression, biSizeImage;
    s32 biXPelsPerMeter, biYPelsPerMeter;
    u32 biClrUsed, biClrImportant;
} BIH;

/* a DIB header's width, height and bits per pixel: BITMAPINFOHEADER, or
   the old BITMAPCOREHEADER (12 bytes: WORD width, height, planes, bits;
   RGBTRIPLE colours: CARDS.DLL's bitmaps) */
static u32 dib_w(const BIH *b)
{
    return b->biSize == 12 ? ((const u16 *)b)[2] : (u32)b->biWidth;
}

static s32 dib_h(const BIH *b)
{
    return b->biSize == 12 ? (s32)(s16)((const u16 *)b)[3] : b->biHeight;
}

static u32 dib_bpp(const BIH *b)
{
    return b->biSize == 12 ? ((const u16 *)b)[5] : b->biBitCount;
}

static u32 dib_colors(const BIH *b)
{
    if (b->biSize != 12 && b->biClrUsed)
        return b->biClrUsed;
    if (dib_bpp(b) <= 8)
        return 1u << dib_bpp(b);
    return b->biSize != 12 && b->biCompression == 3 ? 3 : 0;   /* BI_BITFIELDS: three masks */
}

/* the colour table's bytes */
static u32 dib_ctab(const BIH *b)
{
    return dib_colors(b) * (b->biSize == 12 ? 3 : 4);
}

static u32 dib_stride(u32 w, u32 bpp)
{
    return ((w * bpp + 31) / 32) * 4;
}

static u32 screen_dc(int release, u32 dc)
{
    static u32 gd, rd;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, 0);
    if (release) {
        t32_w(&a, dc);
        return t32_call(uproc("RELEASEDC", &rd), &a);
    }
    return t32_call(uproc("GETDC", &gd), &a) & 0xFFFFu;
}

/* a device bitmap from a DIB (its header, colours and bits) */
static u32 ddb_from_dib(const BIH *bi, const void *bits)
{
    static u32 f;
    T16ARGS a;
    u32 hdc, ph, pb, pi, r, bsize, hsize;
    hdc = screen_dc(0, 0);
    hsize = bi->biSize + dib_ctab(bi);
    bsize = dib_stride(dib_w(bi), dib_bpp(bi)) * (u32)(dib_h(bi) < 0 ? -dib_h(bi) : dib_h(bi));
    if (bi->biSize != 12 && (bi->biCompression == 1 || bi->biCompression == 2))
        bsize = bi->biSizeImage;        /* RLE */
    ph = t32_ptr(bi, bi->biSize);
    pi = t32_ptr(bi, hsize);
    pb = t32_ptr(bits, bsize);
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, ph);
    t32_d(&a, 4);                       /* CBM_INIT */
    t32_d(&a, pb);
    t32_d(&a, pi);
    t32_w(&a, 0);                       /* DIB_RGB_COLORS */
    r = t32_call(gproc("CREATEDIBITMAP", &f), &a) & 0xFFFFu;
    t32_free(ph);
    t32_free(pi);
    t32_free(pb);
    screen_dc(1, hdc);
    return r;
}

u32 __stdcall LoadBitmapA__(u32 hinst, u32 name)
{
    static u32 f;
    const BIH *bi;
    if (!hinst)
        return user_res("LOADBITMAP", &f, name);
    bi = (const BIH *)res_find(hinst, 2, name, 0);              /* RT_BITMAP */
    if (!bi)
        return 0;
    return ddb_from_dib(bi, (const u8 *)bi + bi->biSize + dib_ctab(bi));
}

/* ---- icons and cursors ---- */

#pragma pack(push, 1)
typedef struct {
    s16 bmType, bmWidth, bmHeight, bmWidthBytes;
    u8 bmPlanes, bmBitsPixel;
    u32 bmBits;
} BITMAP16;
#pragma pack(pop)

/* a monochrome DIB's rows (bottom-up, 4-byte rows) as device rows
   (top-down, 2-byte rows) */
static void mono_rows(u8 *d, const u8 *s, u32 w, u32 h)
{
    u32 ss = dib_stride(w, 1), ds = ((w + 15) / 16) * 2, y;
    for (y = 0; y < h; y++)
        t32_copy(d + y * ds, s + (h - 1 - y) * ss, ds);
}

/* an icon (cursor: hot spot) from an RT_ICON/RT_CURSOR image */
static u32 icon_from_image(const u8 *img, int cursor)
{
    static u32 ci, cc, go, gb, dob;
    const BIH *bi;
    BIH xb;
    u32 w, h, nc, xorsz, ands, hbm, n, pa, px, r, hx = 0, hy = 0;
    u8 *andb, *xorb;
    BITMAP16 bm;
    T16ARGS a;
    u32 pbm;
    if (cursor) {
        hx = ((const u16 *)img)[0];
        hy = ((const u16 *)img)[1];
        img += 4;
    }
    bi = (const BIH *)img;
    w = (u32)bi->biWidth;
    h = (u32)bi->biHeight / 2;
    nc = dib_colors(bi);
    xorsz = dib_stride(w, bi->biBitCount) * h;
    ands = ((w + 15) / 16) * 2;
    andb = (u8 *)t32_alloc(ands * h);
    if (!andb)
        return 0;
    mono_rows(andb, img + bi->biSize + nc * 4 + xorsz, w, h);
    pa = t32_ptr(andb, ands * h);
    if (cursor) {
        /* monochrome: the XOR image's rows the same way */
        xorb = (u8 *)t32_alloc(ands * h);
        if (xorb)
            mono_rows(xorb, img + bi->biSize + nc * 4, w, h);
        px = t32_ptr(xorb, ands * h);
        a.n = 0;
        t32_w(&a, t32_inst16());
        t32_w(&a, hx);
        t32_w(&a, hy);
        t32_w(&a, w);
        t32_w(&a, h);
        t32_d(&a, pa);
        t32_d(&a, px);
        r = t32_call(uproc("CREATECURSOR", &cc), &a) & 0xFFFFu;
        t32_free(px);
        t32_mfree(xorb);
        t32_free(pa);
        t32_mfree(andb);
        return r;
    }
    /* colour: the XOR image as a device bitmap, its bits the device's */
    xb = *bi;
    xb.biHeight = (s32)h;
    xb.biSizeImage = 0;
    {
        u8 *hdr = (u8 *)t32_alloc(bi->biSize + nc * 4);
        if (!hdr) {
            t32_free(pa);
            t32_mfree(andb);
            return 0;
        }
        t32_copy(hdr, &xb, sizeof xb);
        t32_copy(hdr + bi->biSize, img + bi->biSize, nc * 4);
        hbm = ddb_from_dib((const BIH *)hdr, img + bi->biSize + nc * 4);
        t32_mfree(hdr);
    }
    if (!hbm) {
        t32_free(pa);
        t32_mfree(andb);
        return 0;
    }
    pbm = t32_ptr(&bm, sizeof bm);
    a.n = 0;
    t32_w(&a, hbm);
    t32_w(&a, sizeof bm);
    t32_d(&a, pbm);
    t32_call(gproc("GETOBJECT", &go), &a);
    t32_free(pbm);
    n = (u32)bm.bmWidthBytes * (u32)bm.bmHeight * bm.bmPlanes;
    xorb = (u8 *)t32_alloc(n);
    px = t32_ptr(xorb, n);
    a.n = 0;
    t32_w(&a, hbm);
    t32_d(&a, n);
    t32_d(&a, px);
    t32_call(gproc("GETBITMAPBITS", &gb), &a);
    a.n = 0;
    t32_w(&a, hbm);
    t32_call(gproc("DELETEOBJECT", &dob), &a);
    a.n = 0;
    t32_w(&a, t32_inst16());
    t32_w(&a, w);
    t32_w(&a, h);
    t32_w(&a, bm.bmPlanes);
    t32_w(&a, bm.bmBitsPixel);
    t32_d(&a, pa);
    t32_d(&a, px);
    r = t32_call(uproc("CREATEICON", &ci), &a) & 0xFFFFu;
    t32_free(px);
    t32_mfree(xorb);
    t32_free(pa);
    t32_mfree(andb);
    return r;
}

/**
 * @brief The display's colour depth (bits a pixel, all planes).
 * @return it (4 on VGA, 8 on 256-colour SVGA)
 */
static u32 display_bpp(void)
{
    static u32 gdc, bpp;
    T16ARGS a;
    u32 hdc;
    if (bpp)
        return bpp;
    hdc = screen_dc(0, 0);
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, 12);                      /* BITSPIXEL */
    bpp = t32_call(gproc("GETDEVICECAPS", &gdc), &a) & 0xFFFFu;
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, 14);                      /* PLANES */
    bpp *= t32_call(gproc("GETDEVICECAPS", &gdc), &a) & 0xFFFFu;
    screen_dc(1, hdc);
    if (!bpp)
        bpp = 4;
    return bpp;
}

/**
 * @brief The group's image for this display: 32 x 32 first; of those, the
 *        deepest at or below the display's depth, then the next lower down
 *        to monochrome, and only when every one is deeper, the shallowest.
 *        A deliberate difference (the project's choice, as Windows 95 and
 *        later pick): Win32s 1.30c took a group's 16-colour image on a
 *        256-colour display too (tests/win32s/w32icon.c).
 * @param g the RT_GROUP_ICON/RT_GROUP_CURSOR resource
 * @param cursor nonzero for a cursor group
 * @return the chosen image's resource id
 */
static u32 group_pick(const u8 *g, int cursor)
{
    u32 n = ((const u16 *)g)[2], i, best = 0, depth = display_bpp();
    s32 bestscore = -1;
    const u8 *e = g + 6;
    for (i = 0; i < n; i++, e += 14) {
        u32 w, hh, bpp;
        s32 score;
        if (cursor) {
            w = ((const u16 *)e)[0];
            hh = ((const u16 *)e)[1] / 2;
            bpp = ((const u16 *)e)[3];
        } else {
            w = e[0] ? e[0] : 256;
            hh = e[1] ? e[1] : 256;
            bpp = ((const u16 *)e)[3];
            if (!bpp) {                 /* (old groups: colours, not bits) */
                u32 c = e[2] ? e[2] : 256;
                bpp = c <= 2 ? 1 : c <= 16 ? 4 : 8;
            }
        }
        /* the size first, then at or below the depth (the deepest), then
           above it (the shallowest) */
        score = (w == 32 && hh == 32) ? 100000 : 0;
        score += bpp <= depth ? 1000 + (s32)bpp : 500 - (s32)bpp;
        if (score > bestscore) {
            bestscore = score;
            best = ((const u16 *)e)[6];
        }
    }
    return best;
}

static u32 load_icon(u32 hinst, u32 name, int cursor)
{
    static u32 li, lc;
    const u8 *g, *img;
    u32 id;
    if (hinst) {
        g = (const u8 *)res_find(hinst, cursor ? 12 : 14, name, 0);    /* RT_GROUP_* */
        if (g) {
            id = group_pick(g, cursor);
            img = (const u8 *)res_find(hinst, cursor ? 1 : 3, id, 0);  /* RT_CURSOR, RT_ICON */
            if (img)
                return icon_from_image(img, cursor);
        }
        if ((name >> 16) || name < 32512)
            return 0;
    }
    return cursor ? user_res("LOADCURSOR", &lc, name) : user_res("LOADICON", &li, name);
}

u32 __stdcall LoadIconA__(u32 hinst, u32 name)
{
    return load_icon(hinst, name, 0);
}

u32 __stdcall LoadCursorA__(u32 hinst, u32 name)
{
    return load_icon(hinst, name, 1);
}

u32 __stdcall LoadImageA__(u32 hinst, u32 name, u32 type, u32 cx, u32 cy, u32 flags)
{
    (void)cx, (void)cy;
    if (flags & 0x10)                   /* LR_LOADFROMFILE */
        return 0;
    switch (type) {
    case 0: return LoadBitmapA(hinst, name);
    case 1: return LoadIconA(hinst, name);
    case 2: return LoadCursorA(hinst, name);
    }
    return 0;
}

u32 __stdcall CopyIcon__(u32 h)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, t32_inst16());
    t32_w(&a, h);
    return t32_call(uproc("COPYICON", &f), &a) & 0xFFFFu;
}

u32 __stdcall CopyImage__(u32 h, u32 type, u32 cx, u32 cy, u32 flags)
{
    static u32 cc, go, cb, gb, sb;
    T16ARGS a;
    (void)cx, (void)cy, (void)flags;
    if (type == 1)
        return CopyIcon(h);
    if (type == 2) {
        a.n = 0;
        t32_w(&a, t32_inst16());
        t32_w(&a, h);
        return t32_call(uproc("COPYCURSOR", &cc), &a) & 0xFFFFu;
    }
    if (type == 0) {
        BITMAP16 bm;
        u32 p, n, nb, pb;
        u8 *bits;
        p = t32_ptr(&bm, sizeof bm);
        a.n = 0;
        t32_w(&a, h);
        t32_w(&a, sizeof bm);
        t32_d(&a, p);
        n = t32_call(gproc("GETOBJECT", &go), &a);
        t32_free(p);
        if (!n)
            return 0;
        n = (u32)bm.bmWidthBytes * (u32)bm.bmHeight * bm.bmPlanes;
        bits = (u8 *)t32_alloc(n);
        pb = t32_ptr(bits, n);
        a.n = 0;
        t32_w(&a, h);
        t32_d(&a, n);
        t32_d(&a, pb);
        t32_call(gproc("GETBITMAPBITS", &gb), &a);
        a.n = 0;
        t32_w(&a, bm.bmWidth);
        t32_w(&a, bm.bmHeight);
        t32_w(&a, bm.bmPlanes);
        t32_w(&a, bm.bmBitsPixel);
        t32_d(&a, pb);
        nb = t32_call(gproc("CREATEBITMAP", &cb), &a) & 0xFFFFu;
        t32_free(pb);
        t32_mfree(bits);
        (void)sb;
        return nb;
    }
    return 0;
}

u32 __stdcall CreateIcon__(u32 hinst, u32 w, u32 h, u32 planes, u32 bpp,
                         const void *andb, const void *xorb)
{
    static u32 f;
    T16ARGS a;
    u32 ands = ((w + 15) / 16) * 2 * h, xs = (((w & 0xFFFFu) * (bpp & 0xFFu) + 15) / 16) * 2 * h * (planes & 0xFFu);
    u32 pa = t32_ptr(andb, ands), px = t32_ptr(xorb, xs), r;
    (void)hinst;
    a.n = 0;
    t32_w(&a, t32_inst16());
    t32_w(&a, w);
    t32_w(&a, h);
    t32_w(&a, planes & 0xFFu);
    t32_w(&a, bpp & 0xFFu);
    t32_d(&a, pa);
    t32_d(&a, px);
    r = t32_call(uproc("CREATEICON", &f), &a) & 0xFFFFu;
    t32_free(pa);
    t32_free(px);
    return r;
}

u32 __stdcall CreateCursor__(u32 hinst, u32 hx, u32 hy, u32 w, u32 h,
                           const void *andb, const void *xorb)
{
    static u32 f;
    T16ARGS a;
    u32 s = ((w + 15) / 16) * 2 * h;
    u32 pa = t32_ptr(andb, s), px = t32_ptr(xorb, s), r;
    (void)hinst;
    a.n = 0;
    t32_w(&a, t32_inst16());
    t32_w(&a, hx);
    t32_w(&a, hy);
    t32_w(&a, w);
    t32_w(&a, h);
    t32_d(&a, pa);
    t32_d(&a, px);
    r = t32_call(uproc("CREATECURSOR", &f), &a) & 0xFFFFu;
    t32_free(pa);
    t32_free(px);
    return r;
}

/* a bitmap's bits and form */
static u8 *bitmap_bits(u32 hbm, BITMAP16 *bm, u32 *n)
{
    static u32 go, gb;
    T16ARGS a;
    u32 p;
    u8 *b;
    p = t32_ptr(bm, sizeof *bm);
    a.n = 0;
    t32_w(&a, hbm);
    t32_w(&a, sizeof *bm);
    t32_d(&a, p);
    t32_call(gproc("GETOBJECT", &go), &a);
    t32_free(p);
    *n = (u32)bm->bmWidthBytes * (u32)bm->bmHeight * bm->bmPlanes;
    b = (u8 *)t32_alloc(*n);
    p = t32_ptr(b, *n);
    a.n = 0;
    t32_w(&a, hbm);
    t32_d(&a, *n);
    t32_d(&a, p);
    t32_call(gproc("GETBITMAPBITS", &gb), &a);
    t32_free(p);
    return b;
}

/* ICONINFO: fIcon, xHotspot, yHotspot, hbmMask, hbmColor */
u32 __stdcall CreateIconIndirect__(const u32 *ii)
{
    BITMAP16 mb, cb;
    u32 nm, nc, r, h;
    u8 *mbits, *cbits = 0;
    if (!ii || !ii[3])
        return 0;
    mbits = bitmap_bits(ii[3], &mb, &nm);
    if (!mbits)
        return 0;
    h = (u32)mb.bmHeight;
    if (ii[4])
        cbits = bitmap_bits(ii[4], &cb, &nc);
    else
        h /= 2;                         /* monochrome: AND over XOR in the mask */
    if (ii[0] && cbits)
        r = CreateIcon(0, (u32)mb.bmWidth, h, cb.bmPlanes, cb.bmBitsPixel, mbits, cbits);
    else if (ii[0])
        r = CreateIcon(0, (u32)mb.bmWidth, h, 1, 1, mbits, mbits + nm / 2);
    else
        r = CreateCursor(0, ii[1], ii[2], (u32)mb.bmWidth, h, mbits,
                         cbits ? cbits : mbits + nm / 2);
    t32_mfree(mbits);
    t32_mfree(cbits);
    return r;
}

/* an icon's parts: USER.459 DumpIcon (its block: hot spot, size, width
   bytes, planes, bits per pixel; the AND mask, the XOR image) */
u32 __stdcall GetIconInfo(u32 hicon, u32 *ii)
{
    static u32 gl, gu, di, cb;
    T16ARGS a;
    u32 p16, r, pl, pa, px, la = 0, lx = 0;
    u16 len = 0;
    const s16 *hdr;
    if (!ii)
        return 0;
    a.n = 0;
    t32_w(&a, hicon);
    p16 = t32_call(kproc("GLOBALLOCK", &gl), &a);
    if (!p16)
        return 0;
    hdr = (const s16 *)t32_flat(p16);
    pl = t32_ptr(&len, 2);
    pa = t32_ptr(&la, 4);
    px = t32_ptr(&lx, 4);
    a.n = 0;
    t32_d(&a, p16);
    t32_d(&a, pl);
    t32_d(&a, pa);
    t32_d(&a, px);
    if (!di)
        di = t32_proc("USER", (const char *)459);
    r = t32_call(di, &a);
    t32_free(pl);
    t32_free(pa);
    t32_free(px);
    ii[0] = 1;                          /* (UNVERIFIED: an icon, not a cursor) */
    ii[1] = (u32)hdr[0];
    ii[2] = (u32)hdr[1];
    a.n = 0;
    t32_w(&a, hdr[2]);
    t32_w(&a, hdr[3]);
    t32_w(&a, 1);
    t32_w(&a, 1);
    t32_d(&a, la);
    ii[3] = t32_call(gproc("CREATEBITMAP", &cb), &a) & 0xFFFFu;
    a.n = 0;
    t32_w(&a, hdr[2]);
    t32_w(&a, hdr[3]);
    t32_w(&a, ((const u8 *)hdr)[10]);
    t32_w(&a, ((const u8 *)hdr)[11]);
    t32_d(&a, lx);
    ii[4] = t32_call(gproc("CREATEBITMAP", &cb), &a) & 0xFFFFu;
    a.n = 0;
    t32_w(&a, hicon);
    t32_call(kproc("GLOBALUNLOCK", &gu), &a);
    (void)r;
    return ii[3] != 0;
}

/* ---- dialogs ---- */

/* a Win32 template's name or ordinal (WORD 0, FFFFh and an ordinal, or a
   WCHAR string), as 3.1's (BYTE 0, FFh and an ordinal, or an ANSI
   string); ord: the ordinal, if one */
static const u16 *sz_or_ord(const u16 *s, u8 **d, u32 *ord, int item_class)
{
    if (*s == 0xFFFF) {
        if (ord)
            *ord = s[1];
        if (item_class) {
            *(*d)++ = (u8)s[1];         /* 80h BUTTON ... 85h COMBOBOX */
        } else {
            *(*d)++ = 0xFF;
            *(u16 *)*d = s[1];
            *d += 2;
        }
        return s + 2;
    }
    if (ord)
        *ord = 0;
    while (*s)
        *(*d)++ = w2a(*s++);
    *(*d)++ = 0;
    return s + 1;
}

static const u16 *align4(const u16 *p, const void *base)
{
    u32 off = (u32)((const u8 *)p - (const u8 *)base);
    return (const u16 *)((const u8 *)base + ((off + 3) & ~3u));
}

/* what WM_INITDIALOG has yet to do: the icons of SS_ICON statics, the menu */
typedef struct {
    u32 hinst, menu, n, id[32], icon[32];
    char mname[32], iname[32][32];      /* names given as strings, ANSI */
} DLGFIX;

/* a WCHAR name or an ordinal (FFFFh, n), into an ANSI copy at buf */
static const u16 *name_of(const u16 *s, u32 *out, char *buf)
{
    u32 i = 0;
    if (*s == 0xFFFF) {
        *out = s[1];
        return s + 2;
    }
    while (*s) {
        if (i < 31)
            buf[i++] = (char)*s;
        s++;
    }
    buf[i] = 0;
    *out = (u32)buf;
    return s + 1;
}
static DLGFIX *dlg_pending;

/* a 16-bit template from a Win32 one (DLGTEMPLATE or DLGTEMPLATEEX) */
static u8 *dlg16(const u16 *t, u32 *size, DLGFIX *fx)
{
    const u16 *s = t;
    u8 *b, *d;
    u32 style, n, i, ex, ord;
    s16 x, y, cx, cy;
    b = (u8 *)t32_alloc(16384);
    if (!b)
        return 0;
    d = b;
    ex = (t[0] == 1 && t[1] == 0xFFFF);
    if (ex) {
        style = *(const u32 *)(s + 6);
        n = s[8];
        x = (s16)s[9]; y = (s16)s[10]; cx = (s16)s[11]; cy = (s16)s[12];
        s += 13;
    } else {
        style = *(const u32 *)s;
        n = s[4];
        x = (s16)s[5]; y = (s16)s[6]; cx = (s16)s[7]; cy = (s16)s[8];
        s += 9;
    }
    *(u32 *)d = style;
    d += 4;
    *d++ = (u8)n;
    *(s16 *)d = x; d += 2;
    *(s16 *)d = y; d += 2;
    *(s16 *)d = cx; d += 2;
    *(s16 *)d = cy; d += 2;
    /* the menu: the window gets it at WM_INITDIALOG (a Win32 resource) */
    if (*s)
        s = name_of(s, &fx->menu, fx->mname);
    else
        s++;
    *d++ = 0;
    s = sz_or_ord(s, &d, 0, 0);         /* the class */
    s = sz_or_ord(s, &d, 0, 0);         /* the caption */
    if (style & 0x40) {                 /* DS_SETFONT */
        *(u16 *)d = *s++;
        d += 2;
        if (ex)
            s += 2;                     /* weight, italic and charset */
        s = sz_or_ord(s, &d, 0, 0);
    }
    for (i = 0; i < n; i++) {
        u32 istyle, id;
        s = align4(s, t);
        if (ex) {
            istyle = *(const u32 *)(s + 4);
            x = (s16)s[6]; y = (s16)s[7]; cx = (s16)s[8]; cy = (s16)s[9];
            id = *(const u32 *)(s + 10);
            s += 12;
        } else {
            istyle = *(const u32 *)s;
            x = (s16)s[4]; y = (s16)s[5]; cx = (s16)s[6]; cy = (s16)s[7];
            id = s[8];
            s += 9;
        }
        *(s16 *)d = x; d += 2;
        *(s16 *)d = y; d += 2;
        *(s16 *)d = cx; d += 2;
        *(s16 *)d = cy; d += 2;
        *(u16 *)d = (u16)id; d += 2;
        *(u32 *)d = istyle; d += 4;
        s = sz_or_ord(s, &d, &ord, 1);  /* the class */
        {
            int is_icon = (ord == 0x82 && (istyle & 0x0F) == 3);    /* STATIC, SS_ICON */
            u8 *text = d;
            if (is_icon && fx->n < 32) {
                fx->id[fx->n] = id;
                name_of(s, &fx->icon[fx->n], fx->iname[fx->n]);
                fx->n++;
            }
            s = sz_or_ord(s, &d, 0, 0); /* the text */
            if (is_icon) {              /* no icon of WIN32S.EXE's: none yet */
                d = text;
                *d++ = 0;
            }
        }
        {
            u32 extra = *s++;
            *d++ = (u8)(extra > 255 ? 255 : extra);
            if (extra) {
                t32_copy(d, s, extra > 255 ? 255 : extra);
                d += extra > 255 ? 255 : extra;
                s = (const u16 *)((const u8 *)s + extra);
            }
        }
    }
    *size = (u32)(d - b);
    return b;
}

/* WM_INITDIALOG's fix-ups (msg.c's wp_in calls it) */
void dlg_init(u32 hdlg)
{
    DLGFIX *fx = dlg_pending;
    u32 i;
    if (!fx)
        return;
    dlg_pending = 0;
    for (i = 0; i < fx->n; i++) {
        u32 h = GetDlgItem(hdlg, fx->id[i]);
        if (h)
            SendMessageA(h, 0x170, LoadIconA(fx->hinst, fx->icon[i]), 0);  /* STM_SETICON */
    }
    if (fx->menu) {
        static u32 sm;
        T16ARGS a;
        a.n = 0;
        t32_w(&a, hdlg);
        t32_w(&a, LoadMenuA(fx->hinst, fx->menu));
        t32_call(uproc("SETMENU", &sm), &a);
    }
}

static u32 dialog(u32 hinst, const u16 *t, u32 owner, u32 proc, u32 lp, int modal)
{
    static u32 dbi, cdi;
    DLGFIX fx, *prev = dlg_pending;
    T16ARGS a;
    u8 *b;
    u32 size, r, h = 0, p = 0;
    if (!t)
        return modal ? (u32)-1 : 0;
    t32_zero(&fx, sizeof fx);
    fx.hinst = hinst;
    b = dlg16(t, &size, &fx);
    if (!b)
        return modal ? (u32)-1 : 0;
    a.n = 0;
    t32_w(&a, inst_to16(hinst ? hinst : 1));
    if (modal) {
        h = global16_from(b, size);
        t32_w(&a, h);
    } else {
        p = t32_ptr(b, size);
        t32_d(&a, p);
    }
    t32_w(&a, owner);
    t32_d(&a, proc_to16(proc));
    t32_d(&a, lp);
    dlg_pending = (fx.n || fx.menu) ? &fx : 0;
    if (modal)
        r = (u32)(s32)(s16)t32_call(uproc("DIALOGBOXINDIRECTPARAM", &dbi), &a);
    else
        r = t32_call(uproc("CREATEDIALOGINDIRECTPARAM", &cdi), &a) & 0xFFFFu;
    if (!modal && r && dlg_pending)
        dlg_init(r);                    /* (no WM_INITDIALOG seen: a NULL procedure) */
    dlg_pending = prev;
    if (h)
        global16_free(h);
    t32_free(p);
    t32_mfree(b);
    return r;
}

/* a Win32 dialog template (a module's resource, or one in memory with
   hinst 0 and name its address) as a 16-bit one in a global block (0:
   none): COMDLG32's custom templates (their menu and icons not set) */
u32 __stdcall W32sTemplate16(u32 hinst, u32 name, u32 in_memory)
{
    const u16 *t = in_memory ? (const u16 *)name : (const u16 *)res_find(hinst, 5, name, 0);
    DLGFIX fx;
    u8 *b;
    u32 size, h;
    if (!t)
        return 0;
    t32_zero(&fx, sizeof fx);
    b = dlg16(t, &size, &fx);
    if (!b)
        return 0;
    h = global16_from(b, size);
    t32_mfree(b);
    return h;
}

u32 __stdcall DialogBoxParamA(u32 hinst, u32 name, u32 owner, u32 proc, u32 lp)
{
    return dialog(hinst, (const u16 *)res_find(hinst, 5, name, 0), owner, proc, lp, 1);
}

u32 __stdcall DialogBoxIndirectParamA(u32 hinst, const u16 *t, u32 owner, u32 proc, u32 lp)
{
    return dialog(hinst, t, owner, proc, lp, 1);
}

u32 __stdcall CreateDialogParamA__(u32 hinst, u32 name, u32 owner, u32 proc, u32 lp)
{
    return dialog(hinst, (const u16 *)res_find(hinst, 5, name, 0), owner, proc, lp, 0);
}

u32 __stdcall CreateDialogIndirectParamA(u32 hinst, const u16 *t, u32 owner, u32 proc, u32 lp)
{
    return dialog(hinst, t, owner, proc, lp, 0);
}
