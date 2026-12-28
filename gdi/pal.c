/**
 * @file pal.c
 * @brief Palettes: the palette objects, and the palette manager of a palette
 *        device (a display driver whose GDIINFO has RC_PALETTE: w16's
 *        SVGA.DRV at 256 colours, drivers/svga). A device without it (VGA)
 *        maps nothing, and the functions answer as 3.1's do there.
 *
 * Sources: the SDK (CreatePalette, SelectPalette, RealizePalette,
 * AnimatePalette, GetSystemPaletteEntries, SetSystemPaletteUse,
 * UpdateColors; PALETTEENTRY's PC_RESERVED, PC_EXPLICIT, PC_NOCOLLAPSE;
 * PALETTEINDEX and PALETTERGB) and the DDK ("Color Palettes", the driver's
 * SetPalette, GetPalette, UpdateColors; colour indexes passed as
 * 0xFF00iiii; the DIB colour tables of 16-bit indexes), and Windows 3.1's
 * GDI observed on SVGA.DRV by probe SV1 (tests/apps/sv1.c, tests/svga.sh).
 *
 * The system palette is the driver's 256 entries: the dpPalReserved static
 * colours, half at each end, and the rest free for logical palettes. When a
 * palette is realized in the foreground, every entry other palettes held
 * may be taken. Each of the palette's entries is an exact match of a colour
 * already there, whoever's, unless PC_RESERVED or PC_NOCOLLAPSE, else a free
 * entry (filled), else one that may be taken (SV1: the others' colours stay
 * while there are free entries), else the nearest; in the background the
 * same without taking anything from others. A palette's translation (logical
 * index -> system index) is kept with it (PALOBJ's xXlat); w16 hands the
 * driver system indexes, so its own translation table stays the identity
 * (SetPalTrans is never called).
 */
#include "gdi.h"

typedef void (__far __pascal *DRVSETPALETTE)(WORD, WORD, const void __far *);
typedef void (__far __pascal *DRVGETPALETTE)(WORD, WORD, void __far *);
typedef void (__far __pascal *DRVUPDATECOLORS)(WORD, WORD, WORD, WORD, const WORD __far *);

typedef struct { WORD palVersion, palNumEntries; PALETTEENTRY pe[1]; } LOGPALETTE;

#define PAL_MAX 0x3FC0                  /* entries one block holds */
#define PALETTEINDEX_KIND 1             /* a COLORREF's high byte */
#define PALETTERGB_KIND 2
#define INDEX_COLOR 0xFF000000L         /* ... of a colour that is a system index */
#define UNMAPPED 0xFFFF                 /* a translation not made yet */
#define SYSPAL_STATIC 1
#define SYSPAL_NOSTATIC 2

#define SF_STATIC 1                     /* one of the reserved colours */
#define SF_USED 2                       /* a logical palette's colour (sown) */
#define SF_RESERVED 4                   /* PC_RESERVED: for AnimatePalette only */
#define SF_OLD 8                        /* alone: a colour of a palette no longer in the
                                           foreground, which may be taken */

static BYTE pal_dev;                    /* the display is a palette device */
static WORD nsys, nstatic;              /* its entries, and how many are static */
static PALETTEENTRY sys[256];           /* the system palette */
static PALETTEENTRY before[256];        /* ... before its last change */
static PALETTEENTRY first[256];         /* ... as it was at the start */
static BYTE sflag[256];                 /* SF_*, 0 for a free entry */
static HPALETTE sown[256];              /* whose entry it is */
static HPALETTE fgpal;                  /* the palette realized in the foreground */
static WORD sysuse = SYSPAL_STATIC;

/* ---- the system palette ---- */

/** @brief Is a DC's device a palette device? */
int pal_on(LPDC dc)
{
    return pal_dev && dc && dc->dev == display;
}

/**
 * @brief Gives entries of the system palette to the driver: red, green, blue
 *        and a flags byte, as Windows 3.1's GDI passes them (the DDK writes
 *        LPRGBQUAD: drivers/svga/vbe.c, SetPalette).
 * @param start the first
 * @param n     how many
 */
static void drv_put(WORD start, WORD n)
{
    PALETTEENTRY q[256];
    WORD i;
    if (!display->fn[DRV_SETPALETTE] || !n)
        return;
    mem_copy(q, &sys[start], n * sizeof(PALETTEENTRY));
    for (i = 0; i < n; i++)
        q[i].peFlags = 0;
    ((DRVSETPALETTE)display->fn[DRV_SETPALETTE])(start, n, (void __far *)q);
}

/** @brief Is an entry one of the static colours'? */
static BOOL is_static(WORD i)
{
    return i < nstatic / 2 || i >= nsys - nstatic / 2;
}

/** @brief The system index of the default palette's entry i: the static colours. */
static WORD static_index(WORD i)
{
    return i < nstatic / 2 ? i : nsys - nstatic + i;
}

/** @brief Writes a colour into an entry. @param e the entry @param r red @param g ... @param b ... */
static void set_rgb(PALETTEENTRY *e, WORD r, WORD g, WORD b)
{
    e->peRed = (BYTE)r;
    e->peGreen = (BYTE)g;
    e->peBlue = (BYTE)b;
    e->peFlags = 0;
}

/**
 * @brief The display is opened: a palette device's palette is read.
 *
 * The free entries get a colour cube (Windows 3.1's GDI on SVGA.DRV, probe
 * SV1: entry 10 + k is level (k + 1) % 7, (k + 1) / 7 % 7 and (k + 1) / 49 of
 * red, green and blue, each 3Fh + 20h a level, set at its start: 24-bit DIBs
 * and RGBs find them until palettes take them).
 *
 * @param d the display
 */
void pal_open(NPDEVICE d)
{
    WORD i;
    if (!(d->info.dpRaster & RC_PALETTE) || !d->fn[DRV_SETPALETTE] || !d->fn[DRV_GETPALETTE])
        return;
    nsys = d->info.dpPalColors > 256 || d->info.dpPalColors <= 0 ? 256 : d->info.dpPalColors;
    nstatic = d->info.dpPalReserved;
    ((DRVGETPALETTE)d->fn[DRV_GETPALETTE])(0, nsys, (void __far *)sys);
    for (i = 0; i < nsys; i++) {
        sown[i] = 0;
        if (is_static(i)) {
            sflag[i] = SF_STATIC;
            sys[i].peFlags = 0;
        } else {
            WORD k = i - nstatic / 2 + 1;
            sflag[i] = 0;
            set_rgb(&sys[i], 0x3F + 0x20 * (k % 7), 0x3F + 0x20 * (k / 7 % 7),
                    0x3F + 0x20 * (k / 49 % 7));
        }
    }
    pal_dev = 1;
    drv_put(nstatic / 2, nsys - nstatic);
    mem_copy(before, sys, sizeof sys);
    mem_copy(first, sys, sizeof sys);
}

/** The square of two bytes' difference, at most 65025: a 16-bit product. */
#define SQUARE(a, b) ((WORD)(((int)(a) - (int)(b)) * ((int)(a) - (int)(b))))

/** @brief Has an entry of the system palette the colour of a palette's? */
static BOOL same_rgb(const PALETTEENTRY *a, const PALETTEENTRY __far *b)
{
    return a->peRed == b->peRed && a->peGreen == b->peGreen && a->peBlue == b->peBlue;
}

/**
 * @brief The nearest entry of the system palette that holds a colour
 *        (static or a palette's, not one being animated).
 * @param r   the colour
 * @param g   ...
 * @param b   ...
 * @param own a palette whose animated entries count too, or 0
 * @return the entry
 */
static WORD nearest(BYTE r, BYTE g, BYTE b, HPALETTE own)
{
    const PALETTEENTRY *e = sys;
    WORD i, best = 0;
    DWORD bd = 0xFFFFFFFFL;
    for (i = 0; i < nsys; i++, e++) {
        DWORD d;
        if (!(sflag[i] & (SF_STATIC | SF_USED)) || ((sflag[i] & SF_RESERVED) && sown[i] != own))
            continue;
        d = SQUARE(e->peGreen, g);
        if (d >= bd)
            continue;
        d += SQUARE(e->peRed, r);
        d += SQUARE(e->peBlue, b);
        if (d < bd) {
            bd = d;
            best = i;
            if (!d)
                break;
        }
    }
    return best;
}

/**
 * @brief A DIB colour table entry as the driver wants it on a palette
 *        device: the system index of an RGB (nearest).
 */
WORD pal_match(BYTE r, BYTE g, BYTE b)
{
    return nearest(r, g, b, 0);
}

/**
 * @brief A colour the driver gave back (ColorInfo): an index (FFh in the
 *        high byte) is the system palette's colour.
 */
COLORREF pal_rgb(COLORREF c)
{
    if (pal_dev && (BYTE)(c >> 24) == 0xFF) {
        const PALETTEENTRY *e = &sys[(BYTE)c];
        return RGB(e->peRed, e->peGreen, e->peBlue);
    }
    return c;
}

/* ---- the palette objects ---- */

/* UNVERIFIED: the default palette's 20 entries (the static colours) */
static const PALETTEENTRY defpal[20] = {
    {0, 0, 0, 0}, {128, 0, 0, 0}, {0, 128, 0, 0}, {128, 128, 0, 0},
    {0, 0, 128, 0}, {128, 0, 128, 0}, {0, 128, 128, 0}, {192, 192, 192, 0},
    {192, 220, 192, 0}, {166, 202, 240, 0}, {255, 251, 240, 0}, {160, 160, 164, 0},
    {128, 128, 128, 0}, {255, 0, 0, 0}, {0, 255, 0, 0}, {255, 255, 0, 0},
    {0, 0, 255, 0}, {255, 0, 255, 0}, {0, 255, 255, 0}, {255, 255, 255, 0}
};

/** @brief A palette's object. @return it, or NULL for another handle */
static LPPALOBJ pal_get(HPALETTE h)
{
    return obj_get(h, PAL_MAGIC);
}

/** @brief A palette's entries. */
static PALETTEENTRY __far *pal_entries(LPPALOBJ p)
{
    return xptr(p->xEntries);
}

/** @brief How many of n entries from start on a palette of size entries has. */
static WORD pal_count(WORD start, WORD n, WORD size)
{
    return start < size ? min(n, size - start) : 0;
}

/**
 * @brief Makes a palette. Its entries are in GDI's heaps (GD4: 3.1's palette
 *        took 1Ah bytes of DGROUP with 16 entries and with 256).
 * @param n  its entries
 * @param pe they
 * @return the palette, or 0
 */
static HPALETTE pal_new(WORD n, const PALETTEENTRY __far *pe)
{
    XP x = n <= PAL_MAX ? xalloc(n * sizeof(PALETTEENTRY)) : 0;
    HANDLE h;
    LPPALOBJ p;
    if (!x)
        return 0;
    h = obj_alloc(PAL_MAGIC, sizeof(PALOBJ));
    if (!h) {
        xfree(x);
        return 0;
    }
    p = pal_get(h);
    p->palVersion = 0x300;
    p->nEntries = n;
    p->xEntries = x;
    mem_copy(xptr(x), pe, n * sizeof(PALETTEENTRY));
    return h;
}

/** @brief Makes the stock palette. */
HPALETTE pal_default(void)
{
    return pal_new(sizeof defpal / sizeof defpal[0], defpal);
}

/**
 * @brief Frees a palette. Its entries of the system palette stay as they are
 *        (the colours on the screen), owned by nobody.
 */
void pal_free(HPALETTE h)
{
    LPPALOBJ p = pal_get(h);
    WORD i;
    if (!p)
        return;
    for (i = 0; i < 256; i++)
        if (sown[i] == h)
            sown[i] = 0;
    if (fgpal == h)
        fgpal = 0;
    mf_palette_gone(h);
    xfree(p->xXlat);
    xfree(p->xEntries);
    obj_free(h);
}

/**
 * @brief CreatePalette.
 * @param lp the LOGPALETTE
 * @return the palette; 0 for no entries (US50), or a version other than 300h
 *         (GD18, "pal")
 */
HPALETTE GDIAPI CreatePalette(const LOGPALETTE __far *lp)          /* GDI.360 */
{
    if (!lp || lp->palVersion != 0x300 || !lp->palNumEntries)
        return 0;
    return pal_new(lp->palNumEntries, lp->pe);
}

/**
 * @brief GetPaletteEntries.
 * @param h     the palette
 * @param start the first entry
 * @param n     how many
 * @param pe    receives them, or NULL to ask how many there are
 * @return the entries copied, or their count
 */
WORD GDIAPI GetPaletteEntries(HPALETTE h, WORD start, WORD n, PALETTEENTRY __far *pe) /* GDI.363 */
{
    LPPALOBJ p = pal_get(h);
    if (!p)
        return 0;
    if (!pe)
        return p->nEntries;
    n = pal_count(start, n, p->nEntries);
    mem_copy(pe, pal_entries(p) + start, n * sizeof(PALETTEENTRY));
    return n;
}

/** @brief SetPaletteEntries. @return the entries set (GD5: 3.1 does not change DEFAULT_PALETTE) */
WORD GDIAPI SetPaletteEntries(HPALETTE h, WORD start, WORD n, const PALETTEENTRY __far *pe) /* GDI.364 */
{
    LPPALOBJ p = pal_get(h);
    if (!p || h == stock[DEFAULT_PALETTE] || !pe)
        return 0;
    n = pal_count(start, n, p->nEntries);
    mem_copy(pal_entries(p) + start, pe, n * sizeof(PALETTEENTRY));
    return n;
}

/**
 * @brief ResizePalette. The palette's mapping is made anew when it is
 *        realized next (SV1 on 3.1: all its entries count as mapped then).
 * @param h the palette
 * @param n its new number of entries (GD18: TRUE for none; w16 leaves it one)
 * @return FALSE for no palette, the stock one, or too many
 */
BOOL GDIAPI ResizePalette(HPALETTE h, WORD n)                      /* GDI.368 */
{
    LPPALOBJ p = pal_get(h);
    XP x;
    if (!p || h == stock[DEFAULT_PALETTE] || n > PAL_MAX)
        return FALSE;
    n = max(n, 1);
    x = xalloc(n * sizeof(PALETTEENTRY));
    if (!x)
        return FALSE;
    mem_copy(xptr(x), pal_entries(p), min(p->nEntries, n) * sizeof(PALETTEENTRY));
    xfree(p->xEntries);
    xfree(p->xXlat);                    /* (it is as long as the palette was) */
    p->xXlat = 0;
    p->xEntries = x;
    p->nEntries = n;
    mf_palette_changed(h, MR_RESIZEPALETTE, 1, &n);
    return TRUE;
}

/**
 * @brief GetNearestPaletteIndex.
 * @param h the palette
 * @param c the colour; a PALETTEINDEX is that entry (GD18)
 * @return the nearest entry, the first of equal ones
 */
WORD GDIAPI GetNearestPaletteIndex(HPALETTE h, COLORREF c)         /* GDI.370 */
{
    LPPALOBJ p = pal_get(h);
    const PALETTEENTRY __far *e;
    BYTE r = (BYTE)c, g = (BYTE)(c >> 8), b = (BYTE)(c >> 16);
    WORD i, best = 0;
    DWORD bd = 0xFFFFFFFFL;
    if (!p)
        return 0;
    if ((BYTE)(c >> 24) == PALETTEINDEX_KIND)
        return LOWORD(c) < p->nEntries ? LOWORD(c) : 0;
    e = pal_entries(p);
    for (i = 0; bd && i < p->nEntries; i++, e++) {
        DWORD d = SQUARE(e->peGreen, g);
        if (d >= bd)
            continue;
        d += SQUARE(e->peRed, r);
        d += SQUARE(e->peBlue, b);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* ---- realizing ---- */

/** @brief A palette's translation table, made when first needed. @return it, or NULL */
static WORD __far *xlat_of(LPPALOBJ p)
{
    if (!p->xXlat) {
        p->xXlat = xalloc(p->nEntries * sizeof(WORD));
        if (!p->xXlat)
            return 0;
        mem_set(xptr(p->xXlat), 0xFF, p->nEntries * sizeof(WORD));      /* UNMAPPED */
    }
    return xptr(p->xXlat);
}

/**
 * @brief UnrealizeObject for a palette: its entries are looked for anew
 *        when it is realized next, wherever they were.
 * @param h the palette
 */
void pal_unrealize(HPALETTE h)
{
    LPPALOBJ p = pal_get(h);
    if (p && p->xXlat)
        mem_set(xptr(p->xXlat), 0xFF, p->nEntries * sizeof(WORD));      /* UNMAPPED */
}

/** @brief An entry of the system palette becomes a palette's. @param e the palette's entry */
static void take(WORD k, const PALETTEENTRY __far *e, HPALETTE h)
{
    sflag[k] = e->peFlags & PC_RESERVED ? SF_USED | SF_RESERVED : SF_USED;
    sown[k] = h;
}

/**
 * @brief The entry of the system palette that has a palette entry's colour
 *        already.
 * @param e the palette's entry
 * @param h the palette
 * @return it, or UNMAPPED
 */
static WORD find_exact(const PALETTEENTRY __far *e, HPALETTE h)
{
    WORD k;
    if (e->peFlags & (PC_RESERVED | PC_NOCOLLAPSE))
        return UNMAPPED;
    for (k = 0; k < nsys; k++)
        if (sflag[k] && !(sflag[k] & SF_RESERVED) && same_rgb(&sys[k], e)) {
            if (sflag[k] == SF_OLD)
                take(k, e, h);
            return k;
        }
    return UNMAPPED;
}

/**
 * @brief Takes an entry of the system palette for a palette's: the one it
 *        had before (SV1 on 3.1: a palette that comes back to the foreground
 *        has the mapping it had), else a free one, else an old one.
 * @param e   the palette's entry
 * @param h   the palette
 * @param was the entry it had, or UNMAPPED
 * @return it, filled, or UNMAPPED: there is none
 */
static WORD take_free(const PALETTEENTRY __far *e, HPALETTE h, WORD was)
{
    WORD k = was, old = UNMAPPED;
    if (was >= nsys || (sflag[was] && sflag[was] != SF_OLD)) {
        for (k = 0; k < nsys && sflag[k]; k++)
            if (sflag[k] == SF_OLD && old == UNMAPPED)
                old = k;
        if (k == nsys)
            k = old;
    }
    if (k != UNMAPPED) {
        set_rgb(&sys[k], e->peRed, e->peGreen, e->peBlue);
        take(k, e, h);
    }
    return k;
}

/** @brief Another palette comes to the foreground: every entry others held may be taken. */
static void take_back(HPALETTE h)
{
    WORD i;
    for (i = 0; i < nsys; i++)
        if (sflag[i] & SF_USED) {
            sflag[i] = SF_OLD;
            sown[i] = 0;
        }
    fgpal = h;
}

/**
 * @brief Realizes a DC's palette on a palette device.
 * @param dc the DC
 * @param bk in the background
 * @return the entries mapped to a different system entry than before, and
 *         in the high word whether the system palette changed (USER then
 *         sends WM_PALETTECHANGED)
 */
static DWORD pal_realize(LPDC dc, BOOL bk)
{
    HPALETTE h = dc->hPal;
    LPPALOBJ p = pal_get(h);
    WORD __far *t = p ? xlat_of(p) : 0;
    const PALETTEENTRY __far *e;
    WORD i, mapped = 0, lo = UNMAPPED, hi = 0;
    if (!t)
        return 0;
    if (h == stock[DEFAULT_PALETTE]) {
        /* (UNVERIFIED: what 3.1 counts for it; SV1 saw 0) */
        for (i = 0; i < p->nEntries; i++)
            t[i] = static_index(i);
        return 0;
    }
    mem_copy(before, sys, sizeof sys);
    if (!bk && fgpal != h)
        take_back(h);
    e = pal_entries(p);
    for (i = 0; i < p->nEntries; i++, e++) {
        WORD was = t[i], s;
        if (e->peFlags & PC_EXPLICIT)
            s = (WORD)((e->peRed | (e->peGreen << 8)) % nsys);
        else if (was < nsys && sown[was] == h && (sflag[was] & SF_USED) && same_rgb(&sys[was], e))
            s = was;                    /* its own from before, still its */
        else if ((s = find_exact(e, h)) == UNMAPPED) {
            s = take_free(e, h, was);
            if (s == UNMAPPED)
                s = nearest(e->peRed, e->peGreen, e->peBlue, h);
            else {
                lo = min(lo, s);
                hi = max(hi, s);
            }
        }
        if (was != s) {
            mapped++;
            t[i] = s;
        }
    }
    if (lo <= hi)
        drv_put(lo, hi - lo + 1);
    return MAKELONG(mapped, lo <= hi ? 1 : 0);
}

/**
 * @brief The system index of an entry of the DC's palette.
 * @param dc the DC
 * @param i  the entry; one it has not is its first
 * @return its index; for a palette not realized yet the nearest colour's
 */
WORD pal_index(LPDC dc, WORD i)
{
    HPALETTE h = dc->hPal;
    LPPALOBJ p = pal_get(h);
    const PALETTEENTRY __far *e;
    if (!p || !p->nEntries)
        return 0;
    if (i >= p->nEntries)
        i = 0;
    if (h == stock[DEFAULT_PALETTE])
        return static_index(i);
    if (p->xXlat) {
        WORD s = ((WORD __far *)xptr(p->xXlat))[i];
        if (s < nsys)
            return s;
    }
    e = pal_entries(p) + i;
    return nearest(e->peRed, e->peGreen, e->peBlue, h);
}

/**
 * @brief A logical colour as the driver gets it on a palette device.
 * @param dc the DC
 * @param c  the colour
 * @return a system index (0xFF0000ss) for PALETTEINDEX and PALETTERGB; an RGB
 *         as it is (the driver matches it with the static colours)
 */
COLORREF pal_color(LPDC dc, COLORREF c)
{
    BYTE kind = (BYTE)(c >> 24);
    c &= 0xFFFFFFL;
    if (kind == PALETTEINDEX_KIND)
        return INDEX_COLOR | pal_index(dc, LOWORD(c));
    if (kind == PALETTERGB_KIND)
        return INDEX_COLOR | pal_index(dc, GetNearestPaletteIndex(dc->hPal, c));
    return c;
}

/**
 * @brief SelectPalette, through USER.
 * @param hdc the DC
 * @param h   the palette
 * @param bk  it is to be realized in the background
 * @return the DC's palette before, or 0 (for a metafile DC mf_select_palette's)
 */
HPALETTE GDIAPI GDISelectPalette(HDC hdc, HPALETTE h, BOOL bk)     /* GDI.361 */
{
    LPDC dc;
    HPALETTE old;
    if (!pal_get(h))
        return 0;
    if (mf_dc(hdc))
        return mf_select_palette(hdc, h);
    dc = dc_get(hdc);
    if (!dc)
        return 0;
    old = dc->hPal;
    dc->hPal = h;
    if (bk)
        dc->flags |= DCF_PALBK;
    else
        dc->flags &= ~DCF_PALBK;
    if (pal_on(dc) && old != h)
        dc_palette_changed(h);
    return old;
}

/**
 * @brief RealizePalette, through USER. A DWORD (Schulman: DWORD
 *        GdiRealizePalette): 3.1 returned 0 in DX:AX on the VGA, and USER
 *        took a nonzero DX as a palette change (GD2, Calculator's menu).
 * @param hdc the DC
 * @return pal_realize's; 0 on a device without a palette; 1 for a metafile
 *         DC (GD9)
 */
DWORD GDIAPI GDIRealizePalette(HDC hdc)                            /* GDI.362 */
{
    LPDC dc;
    DWORD r;
    if (mf_dc(hdc))
        return mf_rec0(hdc, MR_REALIZEPALETTE);
    dc = dc_get(hdc);
    if (!pal_on(dc))
        return 0;
    r = pal_realize(dc, (dc->flags & DCF_PALBK) != 0);
    if (LOWORD(r) && (dc = dc_get(hdc)) != 0)
        dc_palette_changed(dc->hPal);
    return r;
}

/**
 * @brief RealizeDefaultPalette. UNVERIFIED on a palette device: what 3.1's
 *        USER uses it for (here the default palette selected and realized).
 * @return the entries mapped anew
 */
int GDIAPI RealizeDefaultPalette(HDC hdc)                          /* GDI.365 */
{
    if (!pal_on(dc_get(hdc)))
        return 0;
    GDISelectPalette(hdc, stock[DEFAULT_PALETTE], TRUE);
    return LOWORD(GDIRealizePalette(hdc));
}

/** @brief IsDCCurrentPalette: is the DC's palette the one realized in the foreground? */
BOOL GDIAPI IsDCCurrentPalette(HDC hdc)                            /* GDI.412 */
{
    LPDC dc = dc_get(hdc);
    return dc && pal_dev && dc->hPal == fgpal;
}

/* ---- AnimatePalette ---- */

/**
 * @brief AnimatePalette's record in the metafiles the palette is listed in
 *        (meta.c). GD9 on 3.1: the start and the count, then not the entries
 *        but as many words of AnimatePalette's own arguments as the entries
 *        would take, as they lie on the stack (Pascal order): the entries'
 *        offset and selector, the count, the start, the palette (and past
 *        that what follows on 3.1's stack; zeros here).
 * @param h     the palette
 * @param start AnimatePalette's arguments
 * @param n     ...
 * @param pe    ...
 */
static void animate_record(HPALETTE h, WORD start, WORD n, const PALETTEENTRY __far *pe)
{
    XP x = n < 0x3FF0 ? xalloc((2 + 2 * n) * sizeof(WORD)) : 0;
    WORD __far *w;
    WORD frame[5];
    if (!x)
        return;
    frame[0] = OFFSETOF(pe);
    frame[1] = SELECTOROF(pe);
    frame[2] = n;
    frame[3] = start;
    frame[4] = h;
    w = xptr(x);
    w[0] = start;
    w[1] = n;
    mem_set(w + 2, 0, n * (2 * sizeof(WORD)));
    mem_copy(w + 2, frame, min(2 * n, 5) * sizeof(WORD));
    mf_palette_changed(h, MR_ANIMATEPALETTE, 2 + 2 * n, w);
    xfree(x);
}

/**
 * @brief AnimatePalette: PC_RESERVED entries change, in the palette and in
 *        the system palette, of a palette that is realized. GD18 ("pal"): on
 *        a device without a palette, where none ever is, 3.1 leaves the
 *        palette's entries as they were.
 * @param h     the palette
 * @param start the first entry
 * @param n     how many
 * @param pe    their new colours
 */
void GDIAPI AnimatePalette(HPALETTE h, WORD start, WORD n, const PALETTEENTRY __far *pe) /* GDI.367 */
{
    LPPALOBJ p = pal_get(h);
    WORD i;
    if (!p || !pe)
        return;
    animate_record(h, start, n, pe);
    if (!p->xXlat)
        return;
    n = pal_count(start, n, p->nEntries);
    for (i = 0; i < n; i++) {
        PALETTEENTRY __far *e = pal_entries(p) + start + i;
        WORD s = ((WORD __far *)xptr(p->xXlat))[start + i];
        if (!(e->peFlags & PC_RESERVED))
            continue;
        *e = pe[i];
        if (pal_dev && s < nsys && sown[s] == h && (sflag[s] & SF_RESERVED) &&
            (e->peFlags & PC_RESERVED)) {
            set_rgb(&sys[s], e->peRed, e->peGreen, e->peBlue);
            drv_put(s, 1);
        }
    }
}

/* ---- the system palette for programs ---- */

/** @brief GetSystemPaletteUse. @return SYSPAL_*; 0 on the VGA (GD18) and for no DC (US50) */
WORD GDIAPI GetSystemPaletteUse(HDC hdc)                           /* GDI.374 */
{
    return hdc && pal_dev ? sysuse : 0;
}

/**
 * @brief SetSystemPaletteUse.
 * @param hdc the DC
 * @param u   SYSPAL_NOSTATIC leaves black and white only static,
 *            SYSPAL_STATIC puts the static colours back, as the driver had
 *            them at the start
 * @return the use before; 0 for no DC (US50), no palette (GD18) or another u
 */
WORD GDIAPI SetSystemPaletteUse(HDC hdc, WORD u)                   /* GDI.373 */
{
    WORD old = sysuse, i;
    if (!hdc || !pal_on(dc_get(hdc)) || (u != SYSPAL_STATIC && u != SYSPAL_NOSTATIC))
        return 0;
    sysuse = u;
    for (i = 1; i < nsys - 1; i++) {
        if (!is_static(i))
            continue;
        sown[i] = 0;
        sflag[i] = 0;
        if (u == SYSPAL_STATIC) {
            sflag[i] = SF_STATIC;
            sys[i] = first[i];
        }
    }
    if (u == SYSPAL_STATIC && old == SYSPAL_NOSTATIC)
        drv_put(0, nsys);
    return old;
}

/**
 * @brief GetSystemPaletteEntries. On a device without a palette (GD18,
 *        "pal") the sixteen colours of the VGA.
 * @param hdc   a DC, not looked at
 * @param start the first entry
 * @param n     how many
 * @param pe    receives them, or NULL to ask how many there are
 * @return the entries copied, or their count
 */
WORD GDIAPI GetSystemPaletteEntries(HDC hdc, WORD start, WORD n, PALETTEENTRY __far *pe) /* GDI.375 */
{
    WORD size = pal_dev ? nsys : 16;
    const PALETTEENTRY __far *from = pal_dev ? sys : (const PALETTEENTRY __far *)vga16;
    (void)hdc;
    if (!pe)
        return size;
    n = pal_count(start, n, size);
    mem_copy(pe, from + start, n * sizeof(PALETTEENTRY));
    return n;
}

/**
 * @brief UpdateColors: the DC's window, every pixel mapped from the colour it
 *        had before the last change of the system palette to the nearest entry
 *        now (the driver's UpdateColors).
 * @return 1 when done, 0 on a device without a palette or a memory DC
 */
int GDIAPI UpdateColors(HDC hdc)                                   /* GDI.366 */
{
    LPDC dc = dc_get(hdc);
    DRVUPDATECOLORS fn;
    WORD to[256], i, k;
    LPRGN rao;
    if (!pal_on(dc) || !display->fn[DRV_UPDATECOLORS] || (dc->flags & DCF_MEMORY))
        return 0;
    fn = (DRVUPDATECOLORS)display->fn[DRV_UPDATECOLORS];
    for (i = 0; i < nsys; i++)
        to[i] = nearest(before[i].peRed, before[i].peGreen, before[i].peBlue, 0);
    rao = dc_rao(dc);
    for (k = 0; k < rao->n; k++) {
        RECT r = rao->r[k];
        fn(r.left, r.top, r.right - r.left, r.bottom - r.top, (WORD __far *)to);
        rao = rgn_ptr(dc->hRao);
    }
    return 1;
}
