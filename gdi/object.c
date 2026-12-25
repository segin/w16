/*
 * object.c - GDI objects: handles, stock objects, creation, GetObject,
 * DeleteObject, SelectObject, IsGDIObject, MakeObjectPrivate.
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

HANDLE stock[20];
DWORD obj_seq;
HBITMAP stock_bitmap;
WORD gdi_extended;

/* the limit of segment sel (LSL), 0 if it is not valid */
WORD seg_limit(WORD sel);
#pragma aux seg_limit = "xor ax, ax" "lsl ax, dx" parm [dx] value [ax];
WORD get_ds(void);
#pragma aux get_ds = "mov ax, ds" value [ax];

/* ---- ExtendedGdiHeap: the object table ----
   A stub is a fixed 4-byte block in DGROUP (its address is the handle):
   the number of the object's entry in this table, then the signature
   where TOOLHELP and IsGDIObject find it (offset 2, Schulman ch. 8). The
   table's entries (the bodies' XPs) are in pages in GDI's heaps; a free
   entry has a zero high word and the next free entry + 1 in its low. */
#define BT_PAGE 2048
#define BT_PAGES 32
static XP btdir[BT_PAGES];
static WORD bt_n, bt_free;

static XP __far *bt_slot(WORD i)
{
    XP d = i / BT_PAGE < BT_PAGES ? btdir[i / BT_PAGE] : 0;
    return d ? (XP __far *)xptr(d) + i % BT_PAGE : (XP __far *)0;
}

static int bt_new(XP body, WORD *idx)
{
    WORD i;
    XP __far *s;
    if (bt_free) {
        i = bt_free - 1;
        bt_free = LOWORD(*bt_slot(i));
    } else {
        i = bt_n;
        if (i / BT_PAGE >= BT_PAGES)
            return 0;
        if (!btdir[i / BT_PAGE]) {
            btdir[i / BT_PAGE] = xalloc(BT_PAGE * sizeof(XP));
            if (!btdir[i / BT_PAGE])
                return 0;
        }
        bt_n++;
    }
    s = bt_slot(i);
    *s = body;
    *idx = i;
    return 1;
}

static void bt_del(WORD i)
{
    *bt_slot(i) = bt_free;
    bt_free = i + 1;
}

/* the object's stub (ExtendedGdiHeap) and the body's XP, if h is one */
static OBJSTUB NEAR *stub_of(HANDLE h, XP *body)
{
    OBJSTUB NEAR *o;
    XP __far *s;
    WORD sz;
    if (!h || (h & 1) || h > seg_limit(get_ds()) - sizeof(OBJSTUB) + 1)
        return 0;
    /* (KERNEL may give a 4-byte request a bigger free block whole) */
    sz = LocalSize(h);
    if (sz < sizeof(OBJSTUB))
        return 0;
    o = (OBJSTUB NEAR *)h;
    if (o->idx >= bt_n || !(s = bt_slot(o->idx)) || !HIWORD(*s))
        return 0;
    /* the body names its stub (in wMetaList, unused by w16) */
    if (((LPOBJHDR)xptr(*s))->wMagic != o->wMagic || ((LPOBJHDR)xptr(*s))->wMetaList != h)
        return 0;
    *body = *s;
    return o;
}

/* An object's block in DGROUP is moveable and locked (objects never
   move; GD2: handles 4 apart, as the local handle table's entries are).
   With ExtendedGdiHeap it is an OBJSTUB and the object is in GDI's heaps,
   its header's wMetaList the stub's handle. */
HANDLE obj_alloc(WORD magic, WORD size)
{
    HANDLE h;
    LPOBJHDR o;
    XP body;
    WORD idx;
    if (gdi_extended) {
        body = xalloc(size);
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
        o = xptr(body);
        o->wMetaList = h;
    } else {
        h = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, size);
        if (!h)
            return 0;
        LocalLock(h);
        o = (OBJHDR NEAR *)DEREF(h);
    }
    o->wMagic = magic;
    o->dwCount = ++obj_seq;
    return h;
}

/* the signature (with its flags) of a valid object handle, 0 if none */
WORD obj_magic(HANDLE h)
{
    WORD m;
    if (gdi_extended) {
        XP body;
        OBJSTUB NEAR *s = stub_of(h, &body);
        if (!s)
            return 0;
        m = s->wMagic;
    } else {
        OBJHDR NEAR *o;
        if (!h || (h & 3) != 2 || h > seg_limit(get_ds()) - 1)
            return 0;
        if (LocalSize(h) < sizeof(OBJHDR))
            return 0;
        o = DEREF(h);
        if (!o)
            return 0;
        m = o->wMagic;
    }
    if ((m & MAGIC_MASK) < PEN_MAGIC || (m & MAGIC_MASK) > METAFILEDC_MAGIC)
        return 0;
    return m;
}

/* the whole object of a handle if it has that signature (0: any) */
void __far *obj_get(HANDLE h, WORD magic)
{
    WORD m = obj_magic(h);
    XP body;
    if (!m || (magic && (m & MAGIC_MASK) != magic))
        return 0;
    if (gdi_extended)
        return stub_of(h, &body) ? xptr(body) : 0;
    return (OBJHDR NEAR *)DEREF(h);
}

static void brush_free(HANDLE h);
static void obj_set_ghost(HANDLE h, WORD m);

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
 * @return the object, or 0
 */
void __far *obj_sel(HANDLE h, WORD magic)
{
    void __far *o = obj_get(h, magic);
    LPOBJHDR g;
    if (o || !h)
        return o;
    if (gdi_extended) {
        XP body;
        if (!stub_of(h, &body))
            return 0;
        g = xptr(body);
    } else {
        if ((h & 3) != 2 || h > seg_limit(get_ds()) - 1 || LocalSize(h) < sizeof(OBJHDR))
            return 0;
        g = (OBJHDR NEAR *)DEREF(h);
    }
    return g && (g->wMagic & 0x5FFF) == GHOST(magic) ? g : 0;
}

/**
 * @brief Frees an object that was deleted while selected, once no DC has
 *        it (called with what a DC has just let go).
 * @param h the handle, of any object
 */
void obj_reap(HANDLE h)
{
    LPBITMAPOBJ bm;
    if (!h || obj_magic(h) || dc_uses(h))
        return;
    if ((bm = obj_sel(h, BITMAP_MAGIC)) != 0) {
        if (!bm->hdcSel) {
            obj_set_ghost(h, BITMAP_MAGIC);
            bm_free(h);
        }
    } else if (obj_sel(h, BRUSH_MAGIC)) {
        obj_set_ghost(h, BRUSH_MAGIC);
        brush_free(h);
    } else if (obj_sel(h, PEN_MAGIC) || obj_sel(h, FONT_MAGIC))
        obj_free(h);
}

void obj_set_magic(HANDLE h, WORD m)
{
    LPOBJHDR o = obj_get(h, 0);
    if (!o)
        return;
    o->wMagic = m;
    if (gdi_extended)
        ((OBJSTUB NEAR *)h)->wMagic = m;
}

/**
 * @brief Gives an object any signature, whether the handle is known or not.
 * @param h the handle (its block is there)
 * @param m the signature
 */
static void obj_set_ghost(HANDLE h, WORD m)
{
    if (gdi_extended) {
        XP body;
        OBJSTUB NEAR *o = stub_of(h, &body);
        if (o) {
            o->wMagic = m;
            ((LPOBJHDR)xptr(body))->wMagic = m;
        }
    } else
        ((OBJHDR NEAR *)DEREF(h))->wMagic = m;
}

int obj_type(HANDLE h)
{
    WORD m = obj_magic(h);
    return m ? (m & MAGIC_MASK) - MAGIC_BASE : 0;
}

void obj_free(HANDLE h)
{
    if (gdi_extended) {
        XP body;
        OBJSTUB NEAR *s = stub_of(h, &body);
        if (!s)
            return;
        s->wMagic = 0;
        bt_del(s->idx);
        xfree(body);
        LocalFree(h);
        return;
    }
    LocalUnlock(h);
    LocalFree(h);
}

static int is_stock(HANDLE h)
{
    int i;
    for (i = 0; i < 20; i++)
        if (stock[i] == h)
            return 1;
    return h == stock_bitmap;
}

/* ---- creation ---- */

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
    if (lb->lbStyle == 5)
        return CreateDIBPatternBrush((HGLOBAL)lb->lbHatch, LOWORD(lb->lbColor));
    if (lb->lbStyle == 3) {
        pat = bm_pattern_copy(lb->lbHatch);
        if (!pat)
            return 0;
    }
    h = obj_alloc(BRUSH_MAGIC, sizeof(BRUSHOBJ));
    if (!h) {
        if (pat) {
            GlobalUnlock(pat);
            GlobalFree(pat);
        }
        return 0;
    }
    b = obj_get(h, BRUSH_MAGIC);
    b->lb = *lb;
    b->hPatBits = pat;
    return h;
}

HBRUSH GDIAPI CreateSolidBrush(COLORREF color)                     /* GDI.66 */
{
    LOGBRUSH lb;
    lb.lbStyle = 0;
    lb.lbColor = color;
    lb.lbHatch = 0;
    return CreateBrushIndirect(&lb);
}

HBRUSH GDIAPI CreateHatchBrush(int hatch, COLORREF color)          /* GDI.58 */
{
    LOGBRUSH lb;
    lb.lbStyle = 2;
    lb.lbColor = color;
    lb.lbHatch = hatch;
    return CreateBrushIndirect(&lb);
}

HBRUSH GDIAPI CreatePatternBrush(HBITMAP hbm)                      /* GDI.60 */
{
    LOGBRUSH lb;
    lb.lbStyle = 3;
    lb.lbColor = 0;
    lb.lbHatch = hbm;
    return CreateBrushIndirect(&lb);
}

/* BS_DIBPATTERN (SDK: the DIB is copied, the program may free its own):
   the brush keeps a copy of the whole block (GD9: a metafile records the
   block's GlobalSize) in lbHatch, DIB_RGB_COLORS or DIB_PAL_COLORS in
   lbColor, and draws as the pattern brush of the DIB made a bitmap of the
   screen's format, 1-bit DIBs too (GD15 on 3.1: a 2-colour DIB's own
   colours on a colour DC whatever the text and background colours; on a
   monochrome DC each colour's own black or white, as a colour pattern
   bitmap there, not the text and background colours the SDK names) */
HBRUSH GDIAPI CreateDIBPatternBrush(HGLOBAL hdib, WORD usage)       /* GDI.445 */
{
    DWORD n = hdib ? GlobalSize(hdib) : 0;
    HGLOBAL copy;
    BYTE __far *s;
    HBITMAP hb = 0;
    HBRUSH br = 0;
    HDC t;
    long w, ht;
    DWORD hd, nc;
    WORD bpp;
    if (n < 16 || n > 0xFFF0L)
        return 0;
    copy = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
    if (!copy)
        return 0;
    s = GlobalLock(copy);
    mem_copy(s, GlobalLock(hdib), (WORD)n);
    GlobalUnlock(hdib);
    hd = *(DWORD __far *)s;
    if (hd == 12) {
        w = ((short __far *)s)[2];
        ht = ((short __far *)s)[3];
        bpp = ((WORD __far *)s)[5];
    } else if (n < 40 || hd > n) {
        /* too small for a BITMAPINFOHEADER: biClrUsed (offset 32) would
           lie past the block (robustness: no valid DIB is refused) */
        GlobalUnlock(copy);
        GlobalFree(copy);
        return 0;
    } else {
        w = ((long __far *)s)[1];
        ht = ((long __far *)s)[2];
        bpp = ((WORD __far *)s)[7];
    }
    nc = bpp <= 8 ? 1 << bpp : 0;
    if (hd != 12 && ((DWORD __far *)s)[8])
        nc = ((DWORD __far *)s)[8];
    /* header and colour table summed as a DWORD: an absurd biClrUsed
       fails the hd < n test below instead of wrapping a WORD */
    if (nc > n)
        nc = n;
    hd += nc * (usage == 1 ? 2 : hd == 12 ? 3 : 4);
    if (ht < 0 && ht >= -0x7FFFL)
        ht = -ht;
    t = CreateCompatibleDC(0);
    if (t && w > 0 && w <= 0x7FFF && ht > 0 && ht <= 0x7FFF && hd < n) {
        hb = bm_screen((int)w, (int)ht);
        if (hb)
            SetDIBits(t, hb, 0, (WORD)ht, s + (WORD)hd, s, usage);
    }
    if (t)
        DeleteDC(t);
    GlobalUnlock(copy);
    if (hb) {
        br = CreatePatternBrush(hb);
        DeleteObject(hb);
    }
    if (!br) {
        GlobalFree(copy);
        return 0;
    }
    {
        LPBRUSHOBJ b = obj_get(br, BRUSH_MAGIC);
        b->lb.lbStyle = 5;
        b->lb.lbColor = usage;
        b->lb.lbHatch = copy;
    }
    return br;
}

HFONT GDIAPI CreateFontIndirect(const LOGFONT __far *lf)           /* GDI.57 */
{
    HANDLE h;
    LPFONTOBJ f;
    int i, n = 0;
    if (!lf)
        return 0;
    while (n < LF_FACESIZE - 1 && lf->lfFaceName[n])
        n++;
    h = obj_alloc(FONT_MAGIC, sizeof(OBJHDR) + LF_FIXEDPART + max(n + 1, FONT_MINFACE));
    if (!h)
        return 0;
    f = obj_get(h, FONT_MAGIC);
    mem_copy(&f->lf, lf, LF_FIXEDPART);
    for (i = 0; i < n; i++)
        f->lf.lfFaceName[i] = lf->lfFaceName[i];
    /* GD9: 3.1 keeps the program's byte after the face's terminating zero
       (a metafile's font record shows it); GetObject still gives zeros */
    for (i = n + 1; i < FONT_MINFACE; i++)      /* (within the block) */
        f->lf.lfFaceName[i] = lf->lfFaceName[i];
    return h;
}

HFONT GDIAPI CreateFont(int h, int w, int esc, int orient, int weight, BYTE italic,
                        BYTE underline, BYTE strike, BYTE charset, BYTE outprec,
                        BYTE clipprec, BYTE quality, BYTE pitch, LPCSTR face) /* GDI.56 */
{
    LOGFONT lf;
    int i;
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
    for (i = 0; i < LF_FACESIZE; i++)
        lf.lfFaceName[i] = 0;
    for (i = 0; face && i < LF_FACESIZE - 1 && face[i]; i++)
        lf.lfFaceName[i] = face[i];
    return CreateFontIndirect(&lf);
}

/* ---- stock objects ---- */

static HANDLE stock_brush(int style, COLORREF c)
{
    LOGBRUSH lb;
    lb.lbStyle = style;
    lb.lbColor = c;
    lb.lbHatch = 0;
    return CreateBrushIndirect(&lb);
}

static HANDLE stock_font(const LOGFONT __far *lf)
{
    return CreateFontIndirect(lf);
}

/* the stock fonts OEM_FIXED, ANSI_FIXED and ANSI_VAR come from the
   display driver's OEMBIN resource "FONTS" (DDK: the stock-font resource;
   GDI's initialisation failed with a stand-in DISPLAY driver without the
   resources, GD1): three entries, each a LOGFONT whose face name is
   cut at its terminating zero */
static void driver_stock_fonts(void)
{
    HMODULE hd = GetModuleHandle("DISPLAY");
    HRSRC r = hd ? FindResource(hd, "FONTS", "OEMBIN") : 0;
    HGLOBAL g = r ? LoadResource(hd, r) : 0;
    BYTE __far *p = g ? LockResource(g) : 0;
    int i, k;
    for (i = 0; i < 3; i++) {
        LOGFONT lf;
        mem_set(&lf, 0, sizeof lf);
        if (p) {
            mem_copy(&lf, p, 18);
            p += 18;
            for (k = 0; *p && k < LF_FACESIZE - 1; k++)
                lf.lfFaceName[k] = *p++;
            while (*p)                  /* a longer name: the rest skipped */
                p++;
            p++;
        }
        stock[10 + i] = stock_font(&lf);
    }
    if (g)
        FreeResource(g);
}

void stock_init(void)
{
    static LOGFONT sysfont = { 16, 7, 0, 0, 700, 0, 0, 0, 0, 1, 2, 2, 0x22, "System" };
    static LOGFONT devfont = { 0 };
    static LOGFONT fixfont = { 15, 8, 0, 0, 400, 0, 0, 0, 0, 1, 2, 2, 0x31, "Fixedsys" };
    LOGPEN lp;
    stock[0] = stock_brush(0, RGB(255, 255, 255));       /* WHITE_BRUSH */
    stock[1] = stock_brush(0, RGB(192, 192, 192));       /* LTGRAY_BRUSH */
    stock[2] = stock_brush(0, RGB(128, 128, 128));       /* GRAY_BRUSH */
    stock[3] = stock_brush(0, RGB(64, 64, 64));          /* DKGRAY_BRUSH */
    stock[4] = stock_brush(0, RGB(0, 0, 0));             /* BLACK_BRUSH */
    stock[5] = stock_brush(1, 0);                        /* NULL_BRUSH */
    lp.lopnStyle = 0;
    lp.lopnWidth.x = 0;
    lp.lopnWidth.y = 0;
    lp.lopnColor = RGB(255, 255, 255);
    stock[6] = CreatePenIndirect(&lp);                   /* WHITE_PEN */
    lp.lopnColor = 0;
    stock[7] = CreatePenIndirect(&lp);                   /* BLACK_PEN */
    lp.lopnStyle = 5;
    lp.lopnColor = RGB(255, 255, 255);  /* GD9: 3.1's records it so */
    stock[8] = CreatePenIndirect(&lp);                   /* NULL_PEN */
    driver_stock_fonts();                                /* 10, 11, 12 */
    /* UNVERIFIED: the LOGFONTs of SYSTEM_FONT (GD1 saw these values given
       to the driver's RealizeObject), DEVICE_DEFAULT_FONT and
       SYSTEM_FIXED_FONT */
    stock[13] = stock_font(&sysfont);                    /* SYSTEM_FONT */
    stock[14] = stock_font(&devfont);                    /* DEVICE_DEFAULT_FONT */
    stock[15] = pal_default();                           /* DEFAULT_PALETTE */
    stock[16] = stock_font(&fixfont);                    /* SYSTEM_FIXED_FONT */
    /* the bitmap a new memory DC has: 1 x 1 monochrome (GD1: the PBITMAP
       the driver gets for a fresh memory DC) */
    stock_bitmap = bm_create(1, 1, 1, 1, 0, BMF_STOCK);
}

HGDIOBJ GDIAPI GetStockObject(int i)                               /* GDI.87 */
{
    if (i < 0 || i >= 20)
        return 0;
    return stock[i];
}

/* ---- queries ---- */

int GDIAPI GetObject(HGDIOBJ h, int n, void __far *buf)            /* GDI.82 */
{
    LPOBJHDR o = obj_get(h, 0);
    int size;
    void __far *src;
    BITMAP bm;
    if (!o || n < 0)
        return 0;
    if (!n && (o->wMagic & MAGIC_MASK) != PAL_MAGIC)
        return 0;                       /* GD18 */
    switch (o->wMagic & MAGIC_MASK) {
    case PEN_MAGIC:
        src = &((LPPENOBJ)o)->lp;
        size = sizeof(LOGPEN);
        break;
    case BRUSH_MAGIC:
        src = &((LPBRUSHOBJ)o)->lb;
        size = sizeof(LOGBRUSH);
        break;
    case FONT_MAGIC: {
        /* up to and with the face name's zero, whatever was asked for
           above that; the rest of the program's LOGFONT stays as it was
           (GD18, "get": 50 bytes of a font "Zapf" are 23) */
        LPFONTOBJ f = (LPFONTOBJ)o;
        int i;
        for (i = 0; i < LF_FACESIZE - 1 && f->lf.lfFaceName[i]; i++)
            ;
        src = &f->lf;
        size = LF_FIXEDPART + i + 1;
        break;
    }
    case PAL_MAGIC:
        src = &((LPPALOBJ)o)->nEntries;
        size = 2;
        if (n == 1)                     /* GD18: the word all the same */
            n = 2;
        break;
    case BITMAP_MAGIC: {
        LPPBITMAP pb = bm_pbitmap(h);
        bm.bmType = 0;
        bm.bmWidth = pb->bmWidth;
        bm.bmHeight = pb->bmHeight;
        bm.bmWidthBytes = pb->bmWidthBytes;
        bm.bmPlanes = pb->bmPlanes;
        bm.bmBitsPixel = pb->bmBitsPixel;
        bm.bmBits = 0;
        src = &bm;
        size = sizeof(BITMAP);
        break;
    }
    default:
        return 0;
    }
    if (!buf)
        return size;
    /* a bitmap's BITMAP and zeros up to the count asked, which comes
       back (US48 on 3.1: 15, 3Ch, 300h bytes asked give 15, 3Ch, 300h,
       none of the bytes past the 14th nonzero). Win32s, making an image
       list's icons, asks 3Ch of the bitmap it drew an icon into and reads
       GetBitmapBits' count from it: with 0Eh back it asked for 0 bytes,
       and 7-Zip's file list on w16's tree had no icons.
       UNVERIFIED for the other objects */
    if (n > size && (o->wMagic & MAGIC_MASK) == BITMAP_MAGIC) {
        mem_copy(buf, src, size);
        mem_set((BYTE __far *)buf + size, 0, n - size);
        return n;
    }
    if (n > size)
        n = size;
    mem_copy(buf, src, n);
    return n;
}

int GDIAPI IsGDIObject(HANDLE h)                                    /* GDI.462 */
{
    return obj_type(h);
}

BOOL GDIAPI MakeObjectPrivate(HANDLE h, BOOL priv)                  /* GDI.463 */
{
    WORD m = obj_magic(h);
    if (!m)
        return 0;
    obj_set_magic(h, priv ? m | OBJ_PRIVATE : m & ~OBJ_PRIVATE);
    return m & OBJ_PRIVATE;             /* GD18: 2000h */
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

/* SetObjectOwner (GDI.461): the retail 3.1 does nothing (Schulman) */
HANDLE GDIAPI SetObjectOwner(HANDLE h, HANDLE owner)                /* GDI.461 */
{
    (void)owner;
    return h;
}

/** @brief Frees a brush: its pattern, its DIB, the object. */
static void brush_free(HANDLE h)
{
    LPBRUSHOBJ b = obj_get(h, BRUSH_MAGIC);
    HGLOBAL pat = b->hPatBits;
    if (b->lb.lbStyle == 5)
        GlobalFree(b->lb.lbHatch);
    if (pat) {
        GlobalUnlock(pat);
        GlobalFree(pat);
    }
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
            obj_set_ghost(h, GHOST(m));
        else
            bm_free(h);
        return TRUE;
    }
    mf_deleted(h);                      /* a pen, brush or font */
    if (dc_uses(h)) {
        obj_set_ghost(h, GHOST(m));
        return TRUE;
    }
    if (kind == BRUSH_MAGIC) {
        dc_brush_changed(h);
        brush_free(h);
    } else
        obj_free(h);
    return TRUE;
}
