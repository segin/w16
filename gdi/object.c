/**
 * @file object.c
 * @brief GDI objects: handles, stock objects, creation, GetObject,
 *        DeleteObject, IsGDIObject, MakeObjectPrivate.
 *
 * Objects live in GDI's local heap as moveable blocks; a handle is the
 * local handle (Schulman ch. 8: handles index GDI's default heap; GD2 saw
 * handles 4 apart, as the local handle table's entries are). Each starts
 * with the object header (Schulman ch. 8), signature 'GO'..'QO' + flags.
 * IsGDIObject returns the type, the signature minus 4F46h (GD2 on 3.1:
 * 7 for a DC, 2 for a brush). MakeObjectPrivate sets or clears 2000h in
 * the signature and returned 0 for public objects (GD2).
 */
#include "gdi.h"

HANDLE stock[NSTOCK];
DWORD obj_seq;
HBITMAP stock_bitmap;
WORD gdi_extended;

/** @brief The limit of a segment (LSL), 0 if it is not valid. */
static WORD seg_limit(WORD sel);
#pragma aux seg_limit = "xor ax, ax" "lsl ax, dx" parm [dx] value [ax];
static WORD get_ds(void);
#pragma aux get_ds = "mov ax, ds" value [ax];

/* ---- ExtendedGdiHeap: the object table ----

   A stub is a fixed 4-byte block in DGROUP (its address is the handle):
   the number of the object's entry in this table, then the signature
   where TOOLHELP and IsGDIObject find it (offset 2, Schulman ch. 8). The
   table's entries (the bodies' XPs) are in pages in GDI's heaps; a free
   entry has a zero high word and the next free entry + 1 in its low. */

#define BT_PAGE 2048                    /* entries a page */
#define BT_PAGES 32
static XP btdir[BT_PAGES];
static WORD bt_n, bt_free;              /* entries used so far; the first free one + 1 */

/** @brief A table entry. @param i its number, below bt_n */
static XP __far *bt_slot(WORD i)
{
    return (XP __far *)xptr(btdir[i / BT_PAGE]) + i % BT_PAGE;
}

/**
 * @brief Takes a table entry.
 * @param body what goes into it
 * @param idx  receives its number
 * @return FALSE: no memory, or the table is full
 */
static BOOL bt_new(XP body, WORD *idx)
{
    WORD i;
    if (bt_free) {
        i = bt_free - 1;
        bt_free = LOWORD(*bt_slot(i));
    } else {
        i = bt_n;
        if (i / BT_PAGE >= BT_PAGES)
            return FALSE;
        if (!btdir[i / BT_PAGE] && !(btdir[i / BT_PAGE] = xalloc(BT_PAGE * sizeof(XP))))
            return FALSE;
        bt_n++;
    }
    *bt_slot(i) = body;
    *idx = i;
    return TRUE;
}

/** @brief Frees a table entry. @param i its number */
static void bt_del(WORD i)
{
    *bt_slot(i) = bt_free;
    bt_free = i + 1;
}

/**
 * @brief A stub's object: the one that names the stub (in wMetaList, unused
 *        by w16), with the stub's signature. Nothing else in DGROUP passes
 *        for a stub so, whatever is there.
 * @param h any handle
 * @return the object, or NULL
 */
static LPOBJHDR stub_body(HANDLE h)
{
    OBJSTUB NEAR *o = (OBJSTUB NEAR *)h;
    LPOBJHDR body;
    XP x;
    if (!h || (h & 1) || h > seg_limit(get_ds()) - sizeof(OBJSTUB) + 1 || o->idx >= bt_n)
        return 0;
    x = *bt_slot(o->idx);
    if (!HIWORD(x))
        return 0;
    body = xptr(x);
    return body->wMagic == o->wMagic && body->wMetaList == h ? body : 0;
}

/* ---- handles ---- */

/**
 * @brief The object a handle is of, one deleted while selected too.
 *
 * Without ExtendedGdiHeap a handle is KERNEL's for a moveable local block:
 * the address of its handle table entry, whose first word is the block's
 * address. The word before the block is the handle again (KERNEL's local
 * heap: ARCHITECTURE.md 9.2), which tells a good one at once; only for
 * others KERNEL is asked.
 *
 * @param h any handle
 * @return what is there, its signature not looked at; NULL for no block
 */
static LPOBJHDR obj_at(HANDLE h)
{
    WORD limit, o;
    if (gdi_extended)
        return stub_body(h);
    limit = seg_limit(get_ds());
    if (!h || (h & 3) != 2 || h > limit - 1)
        return 0;
    o = *(WORD NEAR *)h;
    if (o < sizeof(WORD) || o > limit - sizeof(OBJHDR) + 1)
        return 0;
    if (((WORD NEAR *)o)[-1] != h && LocalSize(h) < sizeof(OBJHDR))
        return 0;
    return (OBJHDR NEAR *)o;
}

/** @brief Makes an object with ExtendedGdiHeap: a stub, the object in GDI's heaps. */
static HANDLE stub_alloc(WORD magic, WORD size)
{
    XP body = xalloc(size);
    WORD idx;
    HANDLE h;
    if (!body)
        return 0;
    if (!bt_new(body, &idx)) {
        xfree(body);
        return 0;
    }
    h = LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT, sizeof(OBJSTUB));
    if (!h) {
        bt_del(idx);
        xfree(body);
        return 0;
    }
    ((OBJSTUB NEAR *)h)->idx = idx;
    ((OBJSTUB NEAR *)h)->wMagic = magic;
    ((LPOBJHDR)xptr(body))->wMagic = magic;
    ((LPOBJHDR)xptr(body))->wMetaList = h;
    return h;
}

/**
 * @brief Makes an object. Its block in DGROUP is moveable and locked
 *        (objects never move; GD2: handles 4 apart, as the local handle
 *        table's entries are).
 * @param magic its signature
 * @param size  its bytes, the header's too; zeroed
 * @return its handle, or 0: no memory
 */
HANDLE obj_alloc(WORD magic, WORD size)
{
    HANDLE h;
    LPOBJHDR o;
    if (gdi_extended)
        h = stub_alloc(magic, size);
    else {
        h = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, size);
        if (h)
            LocalLock(h);
    }
    if (!h)
        return 0;
    o = obj_at(h);
    o->wMagic = magic;
    o->dwCount = ++obj_seq;
    return h;
}

/** @brief Is it a live object's signature? @param m it, with its flags */
static BOOL magic_ok(WORD m)
{
    m &= MAGIC_MASK;
    return m >= PEN_MAGIC && m <= METAFILEDC_MAGIC;
}

/** @brief The signature, with its flags, of an object. @param h any handle @return 0: no object */
WORD obj_magic(HANDLE h)
{
    LPOBJHDR o = obj_at(h);
    return o && magic_ok(o->wMagic) ? o->wMagic : 0;
}

/**
 * @brief An object.
 * @param h     any handle
 * @param magic the signature it must have, 0 for any
 * @return the whole object, or NULL
 */
void __far *obj_get(HANDLE h, WORD magic)
{
    LPOBJHDR o = obj_at(h);
    if (!o || (magic ? (o->wMagic & MAGIC_MASK) != magic : !magic_ok(o->wMagic)))
        return 0;
    return o;
}

static void brush_free(HANDLE h);

/**
 * @brief Gives an object any signature.
 * @param h the handle, of an object or of one deleted while selected
 * @param m the signature
 */
void obj_set_magic(HANDLE h, WORD m)
{
    LPOBJHDR o = obj_at(h);
    if (!o)
        return;
    o->wMagic = m;
    if (gdi_extended)
        ((OBJSTUB NEAR *)h)->wMagic = m;
}

/** @brief Frees an object's block. */
void obj_free(HANDLE h)
{
    if (gdi_extended) {
        OBJSTUB NEAR *s = (OBJSTUB NEAR *)h;
        XP body;
        if (!stub_body(h))
            return;
        body = *bt_slot(s->idx);
        s->wMagic = 0;
        bt_del(s->idx);
        xfree(body);
    } else
        LocalUnlock(h);
    LocalFree(h);
}

/* ---- an object deleted while a DC has it selected ----
   3.1 deletes it there and then: DeleteObject answers 1, the handle is
   none any more (GD18, "del"), and the DC keeps pointers to what was
   freed. w16 takes the signature's 4000h away, so that no call knows the
   handle, but keeps the block until no DC has it selected (obj_reap):
   the DC goes on drawing, and nothing is left behind when a program
   deletes its pens before it puts the old ones back. */
#define GHOST(m) ((m) & ~0x4000)

/**
 * @brief The object a DC has selected, one deleted meanwhile too.
 * @param h     the handle in the DC
 * @param magic the kind's signature
 * @return the object, or NULL
 */
void __far *obj_sel(HANDLE h, WORD magic)
{
    LPOBJHDR o = obj_at(h);
    WORD m;
    if (!o)
        return 0;
    m = o->wMagic & MAGIC_MASK;
    return m == magic || m == GHOST(magic) ? o : 0;
}

/**
 * @brief Frees an object that was deleted while selected, once no DC has
 *        it (called with what a DC has just let go).
 * @param h the handle, of any object
 */
void obj_reap(HANDLE h)
{
    LPOBJHDR o = obj_at(h);
    WORD m;
    if (!o || magic_ok(o->wMagic))
        return;
    m = o->wMagic & MAGIC_MASK;
    if (m != GHOST(PEN_MAGIC) && m != GHOST(BRUSH_MAGIC) && m != GHOST(FONT_MAGIC) &&
        m != GHOST(BITMAP_MAGIC))
        return;
    if (dc_uses(h) || (m == GHOST(BITMAP_MAGIC) && ((LPBITMAPOBJ)o)->hdcSel))
        return;
    if (m == GHOST(BITMAP_MAGIC)) {
        obj_set_magic(h, BITMAP_MAGIC);
        bm_free(h);
    } else if (m == GHOST(BRUSH_MAGIC)) {
        obj_set_magic(h, BRUSH_MAGIC);
        brush_free(h);
    } else
        obj_free(h);
}

/** @brief An object's type as IsGDIObject has it, 0 for no object. */
int obj_type(HANDLE h)
{
    WORD m = obj_magic(h);
    return m ? (m & MAGIC_MASK) - MAGIC_BASE : 0;
}

/** @brief Is it one of the stock objects, or the bitmap of new memory DCs? */
static int is_stock(HANDLE h)
{
    int i;
    for (i = 0; i < NSTOCK; i++)
        if (stock[i] == h)
            return 1;
    return h == stock_bitmap;
}

/* ---- creation ---- */

/** @brief CreatePenIndirect. @param lp the LOGPEN @return the pen, or 0 */
HPEN GDIAPI CreatePenIndirect(const LOGPEN __far *lp)              /* GDI.62 */
{
    HANDLE h;
    LPPENOBJ p;
    if (!lp)                            /* a NULL structure: no object */
        return 0;
    h = obj_alloc(PEN_MAGIC, sizeof(PENOBJ));
    if (!h)
        return 0;
    p = obj_get(h, PEN_MAGIC);
    p->lp = *lp;                        /* (GD18: any style as given; dc_ppen draws an
                                           unknown one solid) */
    return h;
}

/** @brief CreatePen. @return the pen, or 0 */
HPEN GDIAPI CreatePen(int style, int width, COLORREF color)        /* GDI.61 */
{
    LOGPEN lp;
    lp.lopnStyle = style;
    lp.lopnWidth.x = width;
    lp.lopnWidth.y = 0;
    lp.lopnColor = color;
    return CreatePenIndirect(&lp);
}

/* BS_PATTERN: GetObject gives back the program's bitmap (GD4 on 3.1), and
   the brush keeps its own copy of the 8 x 8 pattern (the program may
   delete the bitmap), a global block made as a bitmap's is, PBITMAP and
   bits, in what Schulman's BRUSHOBJ calls crHatchBk (GD4: 3.1's pattern
   brush took no more of DGROUP than a solid one) */
HBRUSH GDIAPI CreateDIBPatternBrush(HGLOBAL hdib, WORD usage);

/** @brief Frees a pattern's bits (bm_pattern_copy), if there are any. */
static void pattern_free(HGLOBAL pat)
{
    if (pat) {
        GlobalUnlock(pat);
        GlobalFree(pat);
    }
}

/** @brief CreateBrushIndirect. @param lb the LOGBRUSH @return the brush, or 0 */
HBRUSH GDIAPI CreateBrushIndirect(const LOGBRUSH __far *lb)        /* GDI.50 */
{
    HANDLE h;
    HGLOBAL pat = 0;
    LPBRUSHOBJ b;
    if (!lb)
        return 0;
    /* BS_DIBPATTERN: lbHatch the packed DIB, lbColor its usage (SDK,
       LOGBRUSH); as CreateDIBPatternBrush (GD15 on 3.1: the same
       pattern, the same GetObject; StarWriter's page surround) */
    if (lb->lbStyle == BS_DIBPATTERN)
        return CreateDIBPatternBrush((HGLOBAL)lb->lbHatch, LOWORD(lb->lbColor));
    if (lb->lbStyle == BS_PATTERN) {
        pat = bm_pattern_copy(lb->lbHatch);
        if (!pat)
            return 0;
    }
    h = obj_alloc(BRUSH_MAGIC, sizeof(BRUSHOBJ));
    if (!h) {
        pattern_free(pat);
        return 0;
    }
    b = obj_get(h, BRUSH_MAGIC);
    b->lb = *lb;
    b->hPatBits = pat;
    return h;
}

/** @brief A brush of a style. @param style BS_* @param color its colour @param hatch its lbHatch */
static HBRUSH brush_new(int style, COLORREF color, int hatch)
{
    LOGBRUSH lb;
    lb.lbStyle = style;
    lb.lbColor = color;
    lb.lbHatch = hatch;
    return CreateBrushIndirect(&lb);
}

/** @brief CreateSolidBrush. @return the brush, or 0 */
HBRUSH GDIAPI CreateSolidBrush(COLORREF color)                     /* GDI.66 */
{
    return brush_new(BS_SOLID, color, 0);
}

/** @brief CreateHatchBrush. @return the brush, or 0 */
HBRUSH GDIAPI CreateHatchBrush(int hatch, COLORREF color)          /* GDI.58 */
{
    return brush_new(BS_HATCHED, color, hatch);
}

/** @brief CreatePatternBrush. @return the brush, or 0 */
HBRUSH GDIAPI CreatePatternBrush(HBITMAP hbm)                      /* GDI.60 */
{
    return brush_new(BS_PATTERN, 0, hbm);
}

/**
 * @brief The bitmap of a packed DIB, in the screen's format.
 * @param s     the DIB
 * @param n     its block's bytes, at least 16
 * @param usage DIB_*
 * @return the bitmap; 0 for a DIB that is none, or without its bits
 */
static HBITMAP dib_bitmap(BYTE __far *s, DWORD n, WORD usage)
{
    LPBMIH bi = (LPBMIH)s;
    DIBFORMAT f;
    DWORD head = bi->biSize, colors;
    HBITMAP hb;
    HDC t;
    /* too small for a BITMAPINFOHEADER: biClrUsed would lie past the
       block (robustness: no valid DIB is refused) */
    if (head != sizeof(BITMAPCOREHEADER) && (n < sizeof(BITMAPINFOHEADER) || head > n))
        return 0;
    dib_format(s, &f);
    colors = !f.core && bi->biClrUsed ? bi->biClrUsed : dib_ncolors(f.bpp);
    /* (summed as a DWORD: an absurd biClrUsed fails the test below
       instead of wrapping a WORD) */
    head += min(colors, n) * (usage == DIB_PAL_COLORS ? 2 : f.core ? 3 : 4);
    if (f.height < 0)
        f.height = -f.height;
    if (f.width <= 0 || f.width > 0x7FFF || !f.height || f.height > 0x7FFF || head >= n)
        return 0;
    t = CreateCompatibleDC(0);
    if (!t)
        return 0;
    hb = bm_screen((int)f.width, (int)f.height);
    if (hb)
        SetDIBits(t, hb, 0, (WORD)f.height, s + (WORD)head, s, usage);
    DeleteDC(t);
    return hb;
}

/**
 * @brief CreateDIBPatternBrush, BS_DIBPATTERN (SDK: the DIB is copied, the
 *        program may free its own).
 *
 * The brush keeps a copy of the whole block (GD9: a metafile records the
 * block's GlobalSize) in lbHatch, DIB_RGB_COLORS or DIB_PAL_COLORS in
 * lbColor, and draws as the pattern brush of the DIB made a bitmap of the
 * screen's format, 1-bit DIBs too (GD15 on 3.1: a 2-colour DIB's own
 * colours on a colour DC whatever the text and background colours; on a
 * monochrome DC each colour's own black or white, as a colour pattern
 * bitmap there, not the text and background colours the SDK names).
 *
 * @param hdib  the packed DIB's block
 * @param usage DIB_*
 * @return the brush, or 0
 */
HBRUSH GDIAPI CreateDIBPatternBrush(HGLOBAL hdib, WORD usage)       /* GDI.445 */
{
    DWORD n = hdib ? GlobalSize(hdib) : 0;
    HGLOBAL copy;
    BYTE __far *s;
    HBITMAP hb;
    HBRUSH br = 0;
    LPBRUSHOBJ b;
    if (n < 16 || n > 0xFFF0L)
        return 0;
    copy = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
    if (!copy)
        return 0;
    s = GlobalLock(copy);
    mem_copy(s, GlobalLock(hdib), (WORD)n);
    GlobalUnlock(hdib);
    hb = dib_bitmap(s, n, usage);
    GlobalUnlock(copy);
    if (hb) {
        br = CreatePatternBrush(hb);
        DeleteObject(hb);
    }
    if (!br) {
        GlobalFree(copy);
        return 0;
    }
    b = obj_get(br, BRUSH_MAGIC);
    b->lb.lbStyle = BS_DIBPATTERN;
    b->lb.lbColor = usage;
    b->lb.lbHatch = copy;
    return br;
}

/** @brief CreateFontIndirect. @param lf the LOGFONT @return the font, or 0 */
HFONT GDIAPI CreateFontIndirect(const LOGFONT __far *lf)           /* GDI.57 */
{
    HANDLE h;
    LPFONTOBJ f;
    int n = 0;
    if (!lf)
        return 0;
    while (n < LF_FACESIZE - 1 && lf->lfFaceName[n])
        n++;
    h = obj_alloc(FONT_MAGIC, sizeof(OBJHDR) + LF_FIXEDPART + max(n + 1, FONT_MINFACE));
    if (!h)
        return 0;
    f = obj_get(h, FONT_MAGIC);
    /* GD9: 3.1 keeps the program's byte after the face's terminating zero
       (a metafile's font record shows it); GetObject still gives zeros */
    mem_copy(&f->lf, lf, LF_FIXEDPART + max(n + 1, FONT_MINFACE));
    f->lf.lfFaceName[n] = 0;
    return h;
}

/**
 * @brief CreateFont: CreateFontIndirect with the LOGFONT's fields. @return the font, or 0
 */
HFONT GDIAPI CreateFont(int h, int w, int esc, int orient, int weight, BYTE italic,
                        BYTE underline, BYTE strike, BYTE charset, BYTE outprec,
                        BYTE clipprec, BYTE quality, BYTE pitch, LPCSTR face) /* GDI.56 */
{
    LOGFONT lf;
    int i;
    mem_set(&lf, 0, sizeof lf);
    lf.lfHeight = h;
    lf.lfWidth = w;
    lf.lfEscapement = esc;
    lf.lfOrientation = orient;
    lf.lfWeight = weight;
    lf.lfItalic = italic;
    lf.lfUnderline = underline;
    lf.lfStrikeOut = strike;
    lf.lfCharSet = charset;
    lf.lfOutPrecision = outprec;
    lf.lfClipPrecision = clipprec;
    lf.lfQuality = quality;
    lf.lfPitchAndFamily = pitch;
    for (i = 0; face && i < LF_FACESIZE - 1 && face[i]; i++)
        lf.lfFaceName[i] = face[i];
    return CreateFontIndirect(&lf);
}

/* ---- stock objects ---- */

/**
 * @brief Makes the stock fonts OEM_FIXED, ANSI_FIXED and ANSI_VAR, from the
 *        display driver's OEMBIN resource "FONTS" (DDK: the stock-font
 *        resource; GDI's initialisation failed with a stand-in DISPLAY
 *        driver without the resources, GD1): three entries, each a LOGFONT
 *        whose face name is cut at its terminating zero.
 */
static void driver_stock_fonts(void)
{
    HMODULE hd = GetModuleHandle("DISPLAY");
    HRSRC r = hd ? FindResource(hd, "FONTS", "OEMBIN") : 0;
    HGLOBAL g = r ? LoadResource(hd, r) : 0;
    const char __far *p = g ? LockResource(g) : 0;
    int i, k;
    for (i = OEM_FIXED_FONT; i <= ANSI_VAR_FONT; i++) {
        LOGFONT lf;
        mem_set(&lf, 0, sizeof lf);
        if (p) {
            mem_copy(&lf, p, LF_FIXEDPART);
            p += LF_FIXEDPART;
            for (k = 0; *p && k < LF_FACESIZE - 1; k++)
                lf.lfFaceName[k] = *p++;
            while (*p++)                /* the zero; of a longer name the rest */
                ;
        }
        stock[i] = CreateFontIndirect(&lf);
    }
    if (g)
        FreeResource(g);
}

/**
 * @brief Makes the stock objects, and the bitmap a new memory DC has: 1 x 1
 *        monochrome (GD1: the PBITMAP the driver gets for a fresh memory DC).
 */
void stock_init(void)
{
    /* UNVERIFIED: the LOGFONTs of SYSTEM_FONT (GD1 saw these values given
       to the driver's RealizeObject), DEVICE_DEFAULT_FONT and
       SYSTEM_FIXED_FONT */
    static LOGFONT sysfont = { 16, 7, 0, 0, 700, 0, 0, 0, 0, 1, 2, 2, 0x22, "System" };
    static LOGFONT devfont = { 0 };
    static LOGFONT fixfont = { 15, 8, 0, 0, 400, 0, 0, 0, 0, 1, 2, 2, 0x31, "Fixedsys" };
    stock[WHITE_BRUSH] = CreateSolidBrush(RGB(255, 255, 255));
    stock[LTGRAY_BRUSH] = CreateSolidBrush(RGB(192, 192, 192));
    stock[GRAY_BRUSH] = CreateSolidBrush(RGB(128, 128, 128));
    stock[DKGRAY_BRUSH] = CreateSolidBrush(RGB(64, 64, 64));
    stock[BLACK_BRUSH] = CreateSolidBrush(RGB(0, 0, 0));
    stock[NULL_BRUSH] = brush_new(BS_HOLLOW, 0, 0);
    stock[WHITE_PEN] = CreatePen(PS_SOLID, 0, RGB(255, 255, 255));
    stock[BLACK_PEN] = CreatePen(PS_SOLID, 0, 0);
    stock[NULL_PEN] = CreatePen(PS_NULL, 0, RGB(255, 255, 255));   /* GD9: 3.1's records it so */
    driver_stock_fonts();
    stock[SYSTEM_FONT] = CreateFontIndirect(&sysfont);
    stock[DEVICE_DEFAULT_FONT] = CreateFontIndirect(&devfont);
    stock[DEFAULT_PALETTE] = pal_default();
    stock[SYSTEM_FIXED_FONT] = CreateFontIndirect(&fixfont);
    stock_bitmap = bm_create(1, 1, 1, 1, 0, BMF_STOCK);
}

/** @brief GetStockObject. @return the object, 0 for a number there is none of */
HGDIOBJ GDIAPI GetStockObject(int i)                               /* GDI.87 */
{
    return i < 0 || i >= NSTOCK ? 0 : stock[i];
}

/* ---- queries ---- */

/** @brief A bitmap's BITMAP, without its bits' address. @param h the bitmap @param bm receives it */
static void bitmap_of(HBITMAP h, BITMAP *bm)
{
    LPPBITMAP pb = bm_pbitmap(h);
    bm->bmType = 0;
    bm->bmWidth = pb->bmWidth;
    bm->bmHeight = pb->bmHeight;
    bm->bmWidthBytes = pb->bmWidthBytes;
    bm->bmPlanes = pb->bmPlanes;
    bm->bmBitsPixel = pb->bmBitsPixel;
    bm->bmBits = 0;
}

/**
 * @brief GetObject.
 *
 * - A font: up to and with the face name's zero, whatever was asked for
 *   above that; the rest of the program's LOGFONT stays as it was (GD18,
 *   "get": 50 bytes of a font "Zapf" are 23).
 * - A palette: the number of its entries, a word also for one byte asked
 *   (GD18).
 * - A bitmap: its BITMAP and zeros up to the count asked, which comes back
 *   (US48 on 3.1: 15, 3Ch, 300h bytes asked give 15, 3Ch, 300h, none of the
 *   bytes past the 14th nonzero). Win32s, making an image list's icons, asks
 *   3Ch of the bitmap it drew an icon into and reads GetBitmapBits' count from
 *   it: with 0Eh back it asked for 0 bytes, and 7-Zip's file list on w16's
 *   tree had no icons. UNVERIFIED for the other objects.
 *
 * @param h   the object
 * @param n   the bytes asked for; none: 0, but for a palette (GD18)
 * @param buf receives them, or NULL to ask for the size
 * @return the bytes copied, or the size
 */
int GDIAPI GetObject(HGDIOBJ h, int n, void __far *buf)            /* GDI.82 */
{
    LPOBJHDR o = obj_get(h, 0);
    WORD kind;
    int size;
    const void __far *src;
    BITMAP bm;
    if (!o || n < 0)
        return 0;
    kind = o->wMagic & MAGIC_MASK;
    if (!n && kind != PAL_MAGIC)
        return 0;
    switch (kind) {
    case PEN_MAGIC:
        src = &((LPPENOBJ)o)->lp;
        size = sizeof(LOGPEN);
        break;
    case BRUSH_MAGIC:
        src = &((LPBRUSHOBJ)o)->lb;
        size = sizeof(LOGBRUSH);
        break;
    case FONT_MAGIC:
        src = &((LPFONTOBJ)o)->lf;
        size = LF_FIXEDPART + lstrlen(((LPFONTOBJ)o)->lf.lfFaceName) + 1;
        break;
    case PAL_MAGIC:
        src = &((LPPALOBJ)o)->nEntries;
        size = sizeof(WORD);
        if (n == 1)
            n = size;
        break;
    case BITMAP_MAGIC:
        bitmap_of(h, &bm);
        src = &bm;
        size = sizeof(BITMAP);
        break;
    default:
        return 0;
    }
    if (!buf)
        return size;
    mem_copy(buf, src, min(n, size));
    if (n <= size)
        return n;
    if (kind != BITMAP_MAGIC)
        return size;
    mem_set((BYTE __far *)buf + size, 0, n - size);
    return n;
}

/** @brief IsGDIObject. @return the object's type, 0 for no object */
int GDIAPI IsGDIObject(HANDLE h)                                    /* GDI.462 */
{
    return obj_type(h);
}

/**
 * @brief MakeObjectPrivate.
 * @param h    the object
 * @param priv TRUE to make it private
 * @return nonzero when it was private before (GD18: 2000h)
 */
BOOL GDIAPI MakeObjectPrivate(HANDLE h, BOOL priv)                  /* GDI.463 */
{
    WORD m = obj_magic(h);
    if (!m)
        return 0;
    obj_set_magic(h, priv ? m | OBJ_PRIVATE : m & ~OBJ_PRIVATE);
    return m & OBJ_PRIVATE;
}

/**
 * @brief UnrealizeObject: a brush's realizations are made again (with the
 *        DC's brush origin when next used), a palette's mapping too.
 * @param h the object
 * @return TRUE for a brush or a palette of the program's own; 0 for stock
 *         objects and every other kind (GD18, "unreal"; 3.1's value for a
 *         brush is some nonzero word)
 */
BOOL GDIAPI UnrealizeObject(HGDIOBJ h)                              /* GDI.150 */
{
    WORD m = obj_magic(h);
    if (!m || is_stock(h))
        return FALSE;
    if ((m & MAGIC_MASK) == BRUSH_MAGIC) {
        ((LPBRUSHOBJ)obj_get(h, BRUSH_MAGIC))->wOrgLock = 0;
        dc_brush_changed(h);
        return TRUE;
    }
    if ((m & MAGIC_MASK) == PAL_MAGIC) {
        pal_unrealize(h);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief SetObjectOwner (GDI.461): the retail 3.1 does nothing (Schulman)
 */
HANDLE GDIAPI SetObjectOwner(HANDLE h, HANDLE owner)                /* GDI.461 */
{
    (void)owner;
    return h;
}

/** @brief Frees a brush: its pattern, its DIB, the object. */
static void brush_free(HANDLE h)
{
    LPBRUSHOBJ b = obj_get(h, BRUSH_MAGIC);
    if (b->lb.lbStyle == BS_DIBPATTERN)
        GlobalFree(b->lb.lbHatch);
    pattern_free(b->hPatBits);
    obj_free(h);
}

/**
 * @brief DeleteObject. As 3.1 (GD18, "del"): stock and private objects
 *        answer TRUE and stay; a pen, brush, font or bitmap goes even when
 *        a DC has it selected (obj_sel); a DC's or information context's
 *        handle is DeleteDC.
 * @param h the object
 * @return FALSE for no object, or a metafile DC
 */
BOOL GDIAPI DeleteObject(HGDIOBJ h)                                 /* GDI.69 */
{
    WORD m = obj_magic(h), kind = m & MAGIC_MASK;
    if (!m)
        return FALSE;
    if ((m & OBJ_PRIVATE) || is_stock(h))
        return TRUE;
    switch (kind) {
    case DC_MAGIC:
    case DISDC_MAGIC:
    case METADC_MAGIC:
        return DeleteDC(h);
    case METAFILEDC_MAGIC:
        return FALSE;
    case RGN_MAGIC:
        mf_deleted(h);
        rgn_free(h);
        return TRUE;
    case PAL_MAGIC:
        mf_deleted(h);
        pal_free(h);
        return TRUE;
    case BITMAP_MAGIC:
        mf_deleted(h);
        if (((LPBITMAPOBJ)obj_get(h, BITMAP_MAGIC))->hdcSel)
            obj_set_magic(h, GHOST(m));
        else
            bm_free(h);
        return TRUE;
    }
    mf_deleted(h);                      /* a pen, brush or font */
    if (dc_uses(h)) {
        obj_set_magic(h, GHOST(m));
        return TRUE;
    }
    if (kind == BRUSH_MAGIC) {
        dc_brush_changed(h);
        brush_free(h);
    } else
        obj_free(h);
    return TRUE;
}
