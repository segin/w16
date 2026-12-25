/*
 * pal.c - the palette manager of a palette device (a display driver whose
 * GDIINFO has RC_PALETTE: w16's SVGA.DRV at 256 colours, drivers/svga).
 * On a device without it (VGA) nothing here acts and misc.c's palette
 * functions keep their VGA behaviour.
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
 * colours, half at each end, and the rest free for logical palettes. A
 * palette realized in the foreground takes back every entry other
 * palettes held, then each of its entries is an exact match of a colour
 * already there (static or its own) unless PC_RESERVED or PC_NOCOLLAPSE,
 * else a free entry (filled), else the nearest; in the background the
 * same without taking anything back. A palette's translation (logical
 * index -> system index) is kept with it (PALOBJ's xXlat); w16 hands the
 * driver system indexes, so its own translation table stays the identity
 * (SetPalTrans is never called).
 */
#include "gdi.h"

typedef void (__far __pascal *DRVSETPALETTE)(WORD, WORD, const void __far *);
typedef void (__far __pascal *DRVUPDATECOLORS)(WORD, WORD, WORD, WORD, const WORD __far *);

#define SF_STATIC 1                     /* one of the reserved colours */
#define SF_USED 2                       /* a logical palette's colour (sysown) */
#define SF_RESERVED 4                   /* PC_RESERVED: for AnimatePalette only */

static BYTE pal_dev;                    /* the display is a palette device */
static WORD nsys, nstatic;
static PALETTEENTRY sys[256], before[256], first[256];
static BYTE sflag[256];
static HPALETTE sown[256];
static HPALETTE fgpal;
static WORD sysuse = 1;                 /* SYSPAL_STATIC */

int pal_on(LPDC dc)
{
    return pal_dev && dc && dc->dev == display;
}

/* entries of sys to the driver: red, green, blue and a flags byte, as
   Windows 3.1's GDI passes them (the DDK writes LPRGBQUAD:
   drivers/svga/vbe.c, SetPalette) */
static void drv_put(WORD start, WORD n)
{
    PALETTEENTRY q[256];
    WORD i;
    if (!display->fn[DRV_SETPALETTE] || !n)
        return;
    for (i = 0; i < n; i++) {
        q[i] = sys[start + i];
        q[i].peFlags = 0;
    }
    ((DRVSETPALETTE)display->fn[DRV_SETPALETTE])(start, n, (void __far *)q);
}

static int is_static(WORD i)
{
    return i < nstatic / 2 || i >= nsys - nstatic / 2;
}

/* the display opened: its palette read (GetPalette) */
void pal_open(NPDEVICE d)
{
    PALETTEENTRY q[256];
    WORD i;
    typedef void (__far __pascal *DRVGETPALETTE)(WORD, WORD, void __far *);
    if (!(d->info.dpRaster & 0x0100) || !d->fn[DRV_SETPALETTE] || !d->fn[DRV_GETPALETTE])
        return;
    nsys = d->info.dpPalColors > 256 || d->info.dpPalColors <= 0 ? 256 : d->info.dpPalColors;
    nstatic = d->info.dpPalReserved;
    ((DRVGETPALETTE)d->fn[DRV_GETPALETTE])(0, nsys, (void __far *)q);
    for (i = 0; i < nsys; i++) {
        sys[i] = q[i];
        sys[i].peFlags = 0;
        sflag[i] = (BYTE)(is_static(i) ? SF_STATIC : 0);
        sown[i] = 0;
    }
    /* the free entries hold a colour cube (Windows 3.1's GDI on SVGA.DRV,
       probe SV1: entry 10 + k is level (k + 1) % 7, (k + 1) / 7 % 7 and
       (k + 1) / 49 of red, green and blue, each 3Fh + 20h a level, set at
       its start: 24-bit DIBs and RGBs find them until palettes take them) */
    for (i = nstatic / 2; i < nsys - nstatic / 2; i++) {
        WORD j = i - nstatic / 2 + 1;
        sys[i].peRed = (BYTE)(0x3F + 0x20 * (j % 7));
        sys[i].peGreen = (BYTE)(0x3F + 0x20 * (j / 7 % 7));
        sys[i].peBlue = (BYTE)(0x3F + 0x20 * (j / 49 % 7));
    }
    pal_dev = 1;
    drv_put(nstatic / 2, nsys - nstatic);
    mem_copy(before, sys, sizeof sys);
    mem_copy(first, sys, sizeof sys);
}

static DWORD dist(const PALETTEENTRY __far *a, BYTE r, BYTE g, BYTE b)
{
    int dr = a->peRed - r, dg = a->peGreen - g, db = a->peBlue - b;
    return (DWORD)(WORD)(dr * dr) + (WORD)(dg * dg) + (WORD)(db * db);
}

/* the nearest entry of the system palette that holds a colour (static
   or a palette's, not one being animated unless own) */
static WORD nearest(BYTE r, BYTE g, BYTE b, HPALETTE own)
{
    WORD i, best = 0;
    DWORD bd = 0xFFFFFFFFL;
    for (i = 0; i < nsys; i++) {
        DWORD d;
        if (!sflag[i] || ((sflag[i] & SF_RESERVED) && sown[i] != own))
            continue;
        d = dist(&sys[i], r, g, b);
        if (d < bd) {
            bd = d;
            best = i;
            if (!d)
                break;
        }
    }
    return best;
}

/* a palette's translation table, made when first needed (0xFFFF: not
   mapped yet) */
static WORD __far *xlat_of(LPPALOBJ p, HPALETTE h)
{
    if (!p->xXlat) {
        XP x = xalloc(p->nEntries * 2 + 2);
        WORD __far *t;
        WORD i;
        p = obj_get(h, PAL_MAGIC);
        if (!x || !p)
            return 0;
        p->xXlat = x;
        t = xptr(x);
        for (i = 0; i < p->nEntries; i++)
            t[i] = 0xFFFF;
    }
    return xptr(p->xXlat);
}

/* GDIRealizePalette: the count of entries mapped to a different system
   entry than before, and in the high word whether the system palette
   changed (USER then sends WM_PALETTECHANGED) */
DWORD pal_realize(LPDC dc, int bk)
{
    HPALETTE h = dc->hPal;
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    WORD __far *t;
    PALETTEENTRY __far *e;
    WORD i, n, mapped = 0, lo = 0xFFFF, hi = 0;
    if (!p)
        return 0;
    t = xlat_of(p, h);
    p = obj_get(h, PAL_MAGIC);
    if (!t || !p)
        return 0;
    n = p->nEntries;
    if (h == stock[15]) {
        /* the default palette: the static colours (UNVERIFIED: what 3.1
           counts for it; SV1 saw 0) */
        for (i = 0; i < n; i++)
            t[i] = i < nstatic / 2 ? i : nsys - nstatic + i;
        return 0;
    }
    mem_copy(before, sys, sizeof sys);
    if (!bk && fgpal != h) {
        /* the foreground: every entry other palettes held is free again */
        for (i = 0; i < nsys; i++)
            if (!(sflag[i] & SF_STATIC)) {
                sflag[i] = 0;
                sown[i] = 0;
            }
        fgpal = h;
    }
    for (i = 0; i < n; i++) {
        WORD s = 0xFFFF, k;
        e = (PALETTEENTRY __far *)xptr(p->xEntries) + i;
        if (e->peFlags & PC_EXPLICIT)
            s = (WORD)((e->peRed | (e->peGreen << 8)) % nsys);
        else {
            /* its own entry from before, still its */
            if (t[i] < nsys && sown[t[i]] == h && (sflag[t[i]] & SF_USED) &&
                !dist(&sys[t[i]], e->peRed, e->peGreen, e->peBlue))
                s = t[i];
            /* an exact match among the colours there */
            if (s == 0xFFFF && !(e->peFlags & (PC_RESERVED | PC_NOCOLLAPSE)))
                for (k = 0; k < nsys; k++)
                    if (sflag[k] && !(sflag[k] & SF_RESERVED) &&
                        !dist(&sys[k], e->peRed, e->peGreen, e->peBlue)) {
                        s = k;
                        break;
                    }
            /* a free entry */
            if (s == 0xFFFF)
                for (k = 0; k < nsys; k++)
                    if (!sflag[k]) {
                        s = k;
                        sys[k].peRed = e->peRed;
                        sys[k].peGreen = e->peGreen;
                        sys[k].peBlue = e->peBlue;
                        sys[k].peFlags = 0;
                        sflag[k] = (BYTE)(SF_USED | ((e->peFlags & PC_RESERVED) ? SF_RESERVED : 0));
                        sown[k] = h;
                        if (k < lo)
                            lo = k;
                        if (k > hi)
                            hi = k;
                        break;
                    }
            if (s == 0xFFFF)
                s = nearest(e->peRed, e->peGreen, e->peBlue, h);
        }
        if (t[i] != s)
            mapped++;
        t[i] = s;
    }
    if (lo <= hi)
        drv_put(lo, hi - lo + 1);
    return MAKELONG(mapped, lo <= hi ? 1 : 0);
}

/* the system index of the DC palette's entry i (not realized yet: the
   nearest colour there) */
WORD pal_index(LPDC dc, WORD i)
{
    HPALETTE h = dc->hPal;
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    PALETTEENTRY __far *e;
    if (!p || !p->nEntries)
        return 0;
    if (i >= p->nEntries)
        i = 0;
    if (h == stock[15])
        return i < nstatic / 2 ? i : nsys - nstatic + i;
    if (p->xXlat) {
        WORD s = ((WORD __far *)xptr(p->xXlat))[i];
        if (s < nsys)
            return s;
    }
    e = (PALETTEENTRY __far *)xptr(p->xEntries) + i;
    return nearest(e->peRed, e->peGreen, e->peBlue, h);
}

WORD GDIAPI GetNearestPaletteIndex(HPALETTE h, COLORREF c);

/* a logical colour as the driver gets it on a palette device:
   PALETTEINDEX and PALETTERGB become system indexes (0xFF0000ss), an RGB
   stays (the driver matches it with the static colours) */
COLORREF pal_color(LPDC dc, COLORREF c)
{
    BYTE kind = (BYTE)(c >> 24);
    if (kind == 1)
        return 0xFF000000L | pal_index(dc, LOWORD(c));
    if (kind == 2)
        return 0xFF000000L | pal_index(dc, GetNearestPaletteIndex(dc->hPal, c & 0xFFFFFFL));
    return c & 0xFFFFFFL;
}

/* a colour the driver gave back (ColorInfo): an index (FFh in the high
   byte) is the system palette's colour */
COLORREF pal_rgb(COLORREF c)
{
    if (pal_dev && (BYTE)(c >> 24) == 0xFF) {
        PALETTEENTRY *e = &sys[(BYTE)c];
        return RGB(e->peRed, e->peGreen, e->peBlue);
    }
    return c;
}

/* a DIB colour table entry as the driver wants it on a palette device:
   the system index of an RGB (nearest) */
WORD pal_match(BYTE r, BYTE g, BYTE b)
{
    return nearest(r, g, b, 0);
}

/* AnimatePalette: a realized palette's PC_RESERVED entries in the system
   palette change too, and on the screen */
void pal_animate(HPALETTE h, WORD start, WORD n)
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    WORD i;
    if (!pal_dev || !p || !p->xXlat)
        return;
    for (i = start; i < start + n && i < p->nEntries; i++) {
        WORD s = ((WORD __far *)xptr(p->xXlat))[i];
        PALETTEENTRY __far *e = (PALETTEENTRY __far *)xptr(p->xEntries) + i;
        if (s < nsys && sown[s] == h && (sflag[s] & SF_RESERVED) && (e->peFlags & PC_RESERVED)) {
            sys[s].peRed = e->peRed;
            sys[s].peGreen = e->peGreen;
            sys[s].peBlue = e->peBlue;
            drv_put(s, 1);
        }
    }
}

/* a palette deleted: its entries stay as they are (the colours on the
   screen), owned by nobody */
void pal_gone(HPALETTE h)
{
    WORD i;
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    if (p && p->xXlat) {
        xfree(p->xXlat);
        p = obj_get(h, PAL_MAGIC);
        if (p)
            p->xXlat = 0;
    }
    for (i = 0; i < 256; i++)
        if (sown[i] == h)
            sown[i] = 0;
    if (fgpal == h)
        fgpal = 0;
}

/**
 * @brief UnrealizeObject for a palette: its entries are looked for anew
 *        when it is realized next, wherever they were.
 * @param h the palette
 */
void pal_unrealize(HPALETTE h)
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    WORD i;
    WORD __far *t;
    if (!p || !p->xXlat)
        return;
    t = xptr(p->xXlat);
    for (i = 0; i < p->nEntries; i++)
        t[i] = 0xFFFF;
}

/**
 * @brief GetSystemPaletteEntries. On a device without a palette (GD18,
 *        "pal") the sixteen colours of the VGA.
 * @param start the first entry
 * @param n     how many
 * @param pe    receives them, or NULL to ask how many there are
 * @return the entries copied, or their count
 */
WORD pal_sysentries(WORD start, WORD n, PALETTEENTRY __far *pe)
{
    WORD i;
    if (!pal_dev) {
        if (!pe)
            return 16;
        for (i = 0; i < n && start + i < 16; i++)
            *(DWORD __far *)&pe[i] = vga16[start + i];
        return i;
    }
    if (!pe)
        return nsys;
    for (i = 0; i < n && start + i < nsys; i++)
        pe[i] = sys[start + i];
    return i;
}

int pal_iscurrent(LPDC dc)
{
    return pal_dev && dc->hPal == fgpal;
}

WORD pal_getuse(void)
{
    return pal_dev ? sysuse : 0;                /* (GD18: 0 on the VGA) */
}

/* SetSystemPaletteUse: SYSPAL_NOSTATIC (2) leaves black and white only
   static; SYSPAL_STATIC (1) puts the static colours back */
WORD pal_setuse(WORD u)
{
    WORD old = sysuse, i;
    if (!pal_dev || (u != 1 && u != 2))
        return 0;
    sysuse = u;
    for (i = 1; i < nsys - 1; i++)
        if (is_static(i)) {
            if (u == 2) {
                sflag[i] = 0;
                sown[i] = 0;
            } else {
                /* the static colours as the driver had them at the start */
                sflag[i] = SF_STATIC;
                sown[i] = 0;
                sys[i] = first[i];
            }
        }
    if (u == 1 && old == 2)
        drv_put(0, nsys);
    return old;
}

/* UpdateColors: the DC's window, every pixel mapped from the colour it
   had before the last change of the system palette to the nearest entry
   now (the driver's UpdateColors) */
int pal_update(LPDC dc)
{
    WORD tr[256], i;
    LPRGN rao;
    WORD k;
    if (!pal_on(dc) || !display->fn[DRV_UPDATECOLORS] || (dc->flags & DCF_MEMORY))
        return 0;
    for (i = 0; i < nsys; i++)
        tr[i] = nearest(before[i].peRed, before[i].peGreen, before[i].peBlue, 0);
    rao = dc_rao(dc);
    for (k = 0; k < rao->n; k++) {
        RECT r = rao->r[k];
        ((DRVUPDATECOLORS)display->fn[DRV_UPDATECOLORS])(r.left, r.top, r.right - r.left,
                                                          r.bottom - r.top, (WORD __far *)tr);
        rao = rgn_ptr(dc->hRao);
    }
    return 1;
}
