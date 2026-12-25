/*
 * misc.c - GDI's initialisation, palettes (for a non-palette device such
 * as VGA), MulDiv, the priority queue and the small USER services.
 */
#include "gdi.h"

HINSTANCE gdi_inst;

int __cdecl __far gdi_init(WORD hinst)
{
    gdi_inst = hinst;
    /* [w16] ExtendedGdiHeap (gdi.h): read once, before the first object */
    gdi_extended = GetPrivateProfileInt("w16", "ExtendedGdiHeap", 0, "SYSTEM.INI") != 0;
    xheap_init();
    font_init();
    stock_init();
    return 1;
}

/* ---- palettes ---- */

/* UNVERIFIED: the default palette's 20 entries (the static colours) */
static const PALETTEENTRY defpal[20] = {
    {0, 0, 0, 0}, {128, 0, 0, 0}, {0, 128, 0, 0}, {128, 128, 0, 0},
    {0, 0, 128, 0}, {128, 0, 128, 0}, {0, 128, 128, 0}, {192, 192, 192, 0},
    {192, 220, 192, 0}, {166, 202, 240, 0}, {255, 251, 240, 0}, {160, 160, 164, 0},
    {128, 128, 128, 0}, {255, 0, 0, 0}, {0, 255, 0, 0}, {255, 255, 0, 0},
    {0, 0, 255, 0}, {255, 0, 255, 0}, {0, 255, 255, 0}, {255, 255, 255, 0}
};

/* the entries are in GDI's heaps (GD4: 3.1's palette took 1Ah bytes of
   DGROUP with 16 entries and with 256) */
static HPALETTE pal_new(WORD n, const PALETTEENTRY __far *pe)
{
    XP x = n <= 0x3FC0 ? xalloc(n * sizeof(PALETTEENTRY)) : 0;   /* (the size in a word) */
    HANDLE h;
    LPPALOBJ p;
    if (!x)
        return 0;
    h = obj_alloc(PAL_MAGIC, sizeof(PALOBJ));
    if (!h) {
        xfree(x);
        return 0;
    }
    p = obj_get(h, PAL_MAGIC);
    p->palVersion = 0x300;
    p->nEntries = n;
    p->xEntries = x;
    mem_copy(xptr(x), pe, n * sizeof(PALETTEENTRY));
    return h;
}

void pal_free(HPALETTE h)
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    if (!p)
        return;
    pal_gone(h);
    mf_palette_gone(h);
    p = obj_get(h, PAL_MAGIC);
    xfree(p->xEntries);
    obj_free(h);
}

static PALETTEENTRY __far *pal_entries(LPPALOBJ p)
{
    return xptr(p->xEntries);
}

HPALETTE pal_default(void)
{
    return pal_new(20, defpal);
}

typedef struct { WORD palVersion, palNumEntries; PALETTEENTRY pe[1]; } LOGPALETTE;

HPALETTE GDIAPI CreatePalette(const LOGPALETTE __far *lp)          /* GDI.360 */
{
    /* no entries: NULL (observed, US50) */
    /* and for a version other than 300h (GD18, "pal") */
    return lp && lp->palVersion == 0x300 && lp->palNumEntries ? pal_new(lp->palNumEntries, lp->pe) : 0;
}

WORD GDIAPI GetPaletteEntries(HPALETTE h, WORD start, WORD n, PALETTEENTRY __far *pe) /* GDI.363 */
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    WORD i;
    if (!p)
        return 0;
    if (!pe)
        return p->nEntries;
    for (i = 0; i < n && start + i < p->nEntries; i++)
        pe[i] = pal_entries(p)[start + i];
    return i;
}

WORD GDIAPI SetPaletteEntries(HPALETTE h, WORD start, WORD n, const PALETTEENTRY __far *pe) /* GDI.364 */
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    WORD i;
    if (!p || h == stock[15] || !pe)   /* GD5: 3.1 does not change DEFAULT_PALETTE */
        return 0;
    for (i = 0; i < n && start + i < p->nEntries; i++)
        pal_entries(p)[start + i] = pe[i];
    return i;
}

/* AnimatePalette's record in the metafiles the palette is listed in
   (meta.c). GD9 on 3.1: the start and the count, then not the entries
   but as many words of AnimatePalette's own arguments as the entries
   would take, as they lie on the stack (Pascal order): the entries'
   offset and selector, the count, the start, the palette (and past that
   what follows on 3.1's stack; zeros here) */
static void pal_record(HPALETTE h, WORD fn, WORD start, WORD n, const PALETTEENTRY __far *pe)
{
    XP x = n < 0x3FF0 ? xalloc((2 + 2 * n) * 2) : 0;
    WORD __far *w;
    WORD frame[5], i;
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
    for (i = 0; i < 2 * n; i++)
        w[2 + i] = i < 5 ? frame[i] : 0;
    mf_palette_changed(h, fn, 2 + 2 * n, w);
    xfree(x);
}

/**
 * @brief AnimatePalette: PC_RESERVED entries change, in the palette and in
 *        the system palette (pal.c), of a palette that is realized. GD18
 *        ("pal"): on a device without a palette, where none ever is, 3.1
 *        leaves the palette's entries as they were.
 */
void GDIAPI AnimatePalette(HPALETTE h, WORD start, WORD n, const PALETTEENTRY __far *pe) /* GDI.367 */
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    WORD i;
    if (!p || !pe)
        return;
    pal_record(h, MR_ANIMATEPALETTE, start, n, pe);
    p = obj_get(h, PAL_MAGIC);
    if (!p->xXlat)
        return;
    for (i = 0; i < n && start + i < p->nEntries; i++)
        if (pal_entries(p)[start + i].peFlags & 1)      /* PC_RESERVED */
            pal_entries(p)[start + i] = pe[i];
    pal_animate(h, start, n);
}

BOOL GDIAPI ResizePalette(HPALETTE h, WORD n)                      /* GDI.368 */
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    XP x;
    WORD old;
    if (!p || h == stock[15] || n > 0x3FC0)
        return FALSE;
    if (!n)                             /* GD18: TRUE for no entries; w16 leaves it one */
        n = 1;
    x = xalloc(n * sizeof(PALETTEENTRY));
    if (!x)
        return FALSE;
    p = obj_get(h, PAL_MAGIC);
    old = p->nEntries;
    mem_copy(xptr(x), pal_entries(p), (old < n ? old : n) * sizeof(PALETTEENTRY));
    xfree(p->xEntries);
    p->xEntries = x;
    p->nEntries = n;
    mf_palette_changed(h, MR_RESIZEPALETTE, 1, &n);
    return TRUE;
}

HPALETTE GDIAPI GDISelectPalette(HDC hdc, HPALETTE h, BOOL bk)     /* GDI.361 */
{
    LPDC dc = dc_get(hdc);
    HPALETTE old;
    if (mf_dc(hdc))
        return obj_get(h, PAL_MAGIC) ? mf_select_palette(hdc, h) : 0;
    if (!dc || !obj_get(h, PAL_MAGIC))
        return 0;
    old = dc->hPal;
    dc->hPal = h;
    /* realized in the background: the flag USER passes (pal.c) */
    dc->flags = (WORD)(bk ? dc->flags | DCF_PALBK : dc->flags & ~DCF_PALBK);
    if (pal_on(dc) && old != h)
        dc_palette_changed(h);
    return old;
}

/* a non-palette device (VGA: no RC_PALETTE) maps nothing. A DWORD
   (Schulman: DWORD GdiRealizePalette): 3.1 returned 0 in DX:AX, and USER
   took a nonzero DX as a palette change (GD2, Calculator's menu) */
DWORD GDIAPI GDIRealizePalette(HDC hdc)                            /* GDI.362 */
{
    LPDC dc;
    DWORD r;
    if (mf_dc(hdc))                     /* GD9: 1 through USER's RealizePalette */
        return mf_rec0(hdc, MR_REALIZEPALETTE);
    dc = dc_get(hdc);
    if (!pal_on(dc))
        return 0;
    r = pal_realize(dc, (dc->flags & DCF_PALBK) != 0);
    if (LOWORD(r) && (dc = dc_get(hdc)) != 0)
        dc_palette_changed(dc->hPal);
    return r;
}

/* UNVERIFIED on a palette device: what 3.1's USER uses it for (here the
   default palette selected and realized) */
int GDIAPI RealizeDefaultPalette(HDC hdc)                          /* GDI.365 */
{
    LPDC dc = dc_get(hdc);
    if (!pal_on(dc))
        return 0;
    GDISelectPalette(hdc, stock[15], TRUE);
    return LOWORD(GDIRealizePalette(hdc));
}

BOOL GDIAPI IsDCCurrentPalette(HDC hdc)                            /* GDI.412 */
{
    LPDC dc = dc_get(hdc);
    return dc && pal_iscurrent(dc);
}

WORD GDIAPI GetSystemPaletteUse(HDC hdc)                           /* GDI.374 */
{
    if (!hdc)
        return 0;                       /* observed (US50) */
    return pal_getuse();                /* 0 on VGA */
}

WORD GDIAPI SetSystemPaletteUse(HDC hdc, WORD u)                   /* GDI.373 */
{
    if (!hdc)
        return 0;                       /* observed (US50) */
    if (!pal_on(dc_get(hdc)))
        return 0;                       /* GD18: no palette, 0 */
    return pal_setuse(u);
}

WORD GDIAPI GetSystemPaletteEntries(HDC hdc, WORD start, WORD n, PALETTEENTRY __far *pe) /* GDI.375 */
{
    (void)hdc;
    return pal_sysentries(start, n, pe);
}

/* UpdateColors: the window's pixels mapped to the system palette as it is
   now (a palette device; VGA: nothing) */
int GDIAPI UpdateColors(HDC hdc)                                   /* GDI.366 */
{
    LPDC dc = dc_get(hdc);
    return dc ? pal_update(dc) : 0;
}

WORD GDIAPI GetNearestPaletteIndex(HPALETTE h, COLORREF c)         /* GDI.370 */
{
    LPPALOBJ p = obj_get(h, PAL_MAGIC);
    PALETTEENTRY __far *e;
    WORD i, best = 0;
    long bd = 0x7FFFFFFFL;
    if (!p)
        return 0;
    if ((BYTE)(c >> 24) == 1)           /* PALETTEINDEX: that entry (GD18) */
        return LOWORD(c) < p->nEntries ? LOWORD(c) : 0;
    e = pal_entries(p);
    for (i = 0; i < p->nEntries; i++) {
        /* each square at most 65025: 16-bit unsigned products (inline MUL,
           no long multiplications), summed as a long */
        int dr = e[i].peRed - (BYTE)c, dg = e[i].peGreen - (BYTE)(c >> 8);
        int db = e[i].peBlue - (BYTE)(c >> 16);
        long d = (long)((unsigned)dr * (unsigned)dr) + (unsigned)dg * (unsigned)dg
                 + (unsigned)db * (unsigned)db;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* ---- misc ---- */

/* GDI.128: the SDK's MulDiv, rounded; UNVERIFIED overflow result */
int GDIAPI MulDiv(int a, int b, int c)                             /* GDI.128 */
{
    long p = (long)a * b, q;
    if (!c)
        return -32768;
    q = (p < 0) != (c < 0) ? (p - c / 2) / c : (p + c / 2) / c;
    if (q > 32767 || q < -32768)
        return -32768;
    return (int)q;
}

/* ---- a small priority queue (GDI.230-235; Schulman) ----
   As GD18 ("pq") saw it: a queue is made for so many entries, each a tag
   and a key; the least key's tag is looked at (MinPQ) or taken out
   (ExtractPQ), -1 when there is none; InsertPQ answers the queue, -1 when
   it is full; SizePQ makes room for so many more and answers 0. */
typedef struct {
    int n, max;
    struct { int tag, key; } e[1];
} PQ;

static PQ NEAR *pq_of(HANDLE h)
{
    if (!h)
        return 0;
    return (PQ NEAR *)LocalLock(h);
}

HANDLE GDIAPI CreatePQ(int max)                                    /* GDI.230 */
{
    HANDLE h;
    PQ NEAR *q;
    if (max < 0 || max > 0x3FF0)
        return 0;
    h = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, sizeof(PQ) + max * 4);
    q = pq_of(h);
    if (q) {
        q->max = max;
        LocalUnlock(h);
    }
    return h;
}

/** @brief The least key's tag, taken out or only looked at. */
static int pq_min(HANDLE h, BOOL take)
{
    PQ NEAR *q = pq_of(h);
    int i, m = 0, tag = -1;
    if (!q)
        return -1;
    if (q->n) {
        for (i = 1; i < q->n; i++)
            if (q->e[i].key < q->e[m].key)
                m = i;
        tag = q->e[m].tag;
        if (take)
            q->e[m] = q->e[--q->n];
    }
    LocalUnlock(h);
    return tag;
}

int GDIAPI MinPQ(HANDLE h)                                         /* GDI.231 */
{
    return pq_min(h, FALSE);
}

int GDIAPI ExtractPQ(HANDLE h)                                     /* GDI.232 */
{
    return pq_min(h, TRUE);
}

int GDIAPI InsertPQ(HANDLE h, int tag, int key)                    /* GDI.233 */
{
    PQ NEAR *q = pq_of(h);
    int r = -1;
    if (!q)
        return -1;
    if (q->n < q->max) {
        q->e[q->n].tag = tag;
        q->e[q->n++].key = key;
        r = h;
    }
    LocalUnlock(h);
    return r;
}

int GDIAPI SizePQ(HANDLE h, int more)                              /* GDI.234 */
{
    PQ NEAR *q = pq_of(h);
    int max;
    if (!q)
        return -1;
    max = q->max + more;
    if (max < q->n)
        max = q->n;
    LocalUnlock(h);
    if (max > 0x3FF0 || !LocalReAlloc(h, sizeof(PQ) + max * 4, LMEM_MOVEABLE))
        return -1;
    q = pq_of(h);
    q->max = max;
    LocalUnlock(h);
    return 0;
}

BOOL GDIAPI DeletePQ(HANDLE h)                                     /* GDI.235 */
{
    return LocalFree(h) != 0;           /* (0 when it is gone) */
}

/* USER's last initialisation call: the desktop brush (Schulman); nothing
   to do here */
void GDIAPI FinalGdiInit(HBRUSH h)                                 /* GDI.405 */
{
    (void)h;
}

WORD GDIAPI ShrinkGdiHeap(void)                                    /* GDI.354 */
{
    return LocalCompact(0xFFFF);
}



WORD GDIAPI GetRasterizerCaps(void __far *p, int n)               /* GDI.313 */
{
    /* RASTERIZER_STATUS: nSize 6, wFlags, nLanguageID; GD5 on 3.1: nSize
       is 6 and the language 0409h, n bytes of it are written; wFlags
       TT_AVAILABLE | TT_ENABLED (3). w16's: TT_ENABLED only with WIN.INI
       [TrueType] TTEnable on (UNVERIFIED: 3.1's flags then) */
    short rs[3];
    rs[0] = 6;
    rs[1] = tt_enabled ? 3 : 1;
    rs[2] = 0x0409;
    if (n <= 0)
        return 0;                       /* observed (US50): no room, 0 */
    if (p)
        mem_copy(p, rs, n < 6 ? n : 6);
    return 0x0409;                      /* GD13 on 3.1: not 1 (the language?) */
}
