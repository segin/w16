/**
 * @file dc.c
 * @brief Device contexts: creation, attributes, mapping, clipping, the visible region
 *        and the other DC services USER uses, SaveDC/RestoreDC and
 *        GetDCState/SetDCState.
 *
 * Observed on 3.1 (GD1/GD2 at boot, tests/gdi): a new DC gets the physical colours of
 * white (background) and black (text) from the driver's ColorInfo; the default brush
 * (white), pen (black) and font (System) are realized for the device; USER gives each DC
 * it caches a visible region in screen coordinates (SelectVisRgn) and its origin
 * (SetDCOrg), and on ReleaseDC resets it with SetDCState from a state it took with
 * GetDCState at start-up (Schulman ch. 8). Output goes to the driver at screen
 * coordinates (logical -> device + DC origin), clipped to the visible region and the
 * program's clip region.
 *
 * The comment after an exported function's parameters, and the macros' second argument,
 * are its ordinal: tools/mkgdiexp.py makes the export table from them.
 */
#include "gdi.h"

/** What a DC's hook is told (Schulman ch. 8), and SetHookFlags' flags. */
#define DCHC_INVALIDVISRGN 1
#define DCHC_DELETEDC 2
#define DCHF_INVALIDATEVISRGN 1
#define DCHF_VALIDATEVISRGN 2
typedef WORD (__far __pascal *DCHOOK)(HDC, WORD, DWORD, DWORD);

/** boundsFlags: a program's bounds are being accumulated; they were reset (or begun)
 *  once. */
#define BF_ON 1
#define BF_RESET 2
/** GetBoundsRect's and SetBoundsRect's flags (3.1 SDK), and USER's: the bounds of its
 *  own, in screen coordinates. */
#define DCB_RESET       0x0001
#define DCB_ACCUMULATE  0x0002
#define DCB_SET         0x0003
#define DCB_ENABLE      0x0004
#define DCB_DISABLE     0x0008
#define DCB_SCREEN      0x8000

/** Mapping modes; from MM_ISOTROPIC on a program sets the extents. */
#define MM_TEXT         1
#define MM_LOMETRIC     2
#define MM_TWIPS        6
#define MM_ISOTROPIC    7
#define MM_ANISOTROPIC  8
/** A new DC's other modes. */
#define R2_COPYPEN      13
#define OPAQUE          2
#define ABSOLUTE        1
#define ALTERNATE       1
#define BLACKONWHITE    1
/** The stock objects a new DC has. */
#define WHITE_BRUSH     0
#define BLACK_PEN       7
#define SYSTEM_FONT     13
#define DEFAULT_PALETTE 15
/** Brush styles; a pen's last one. */
#define BS_SOLID        0
#define BS_HOLLOW       1
#define BS_HATCHED      2
#define BS_PATTERN      3
#define BS_DIBPATTERN   5
#define PS_LAST         6
/** GetDeviceCaps: TECHNOLOGY, a metafile's; the last index. */
#define TECHNOLOGY      2
#define DT_METAFILE     5
#define CAPS_LAST       0x6C
#define RC_BANDING      0x0002
/** What SetBkColor and others answer for a bad DC. */
#define BAD_COLOR       0x80000000L

static void drop_saved(LPDC dc);

/**
 * @brief A DC, validated: the DC begins with its OBJHDR (one validation, obj_get's).
 *        @return NULL for what is no DC; good until an object is made in GDI's DGROUP
 */
LPDC dc_get(HDC h)
{
    LPOBJHDR o = obj_get(h, 0);
    WORD m;
    if (!o)
        return 0;
    m = o->wMagic & MAGIC_MASK;
    return m == DC_MAGIC || m == DISDC_MAGIC || m == META_MAGIC ? (LPDC)o : (LPDC)0;
}

/* ---- the DC list (DeleteObject's "still selected" check,
   UnrealizeObject), linked through the DCs' hLink ---- */

static HDC dcs;

/** @brief The first DC of the list. */
HDC dc_first(void)
{
    return dcs;
}

/** @brief Puts a DC on the list. */
static void dc_link(HDC h)
{
    dc_get(h)->hLink = dcs;
    dcs = h;
}

/** @brief A walk over the list: the DC of a link. @return NULL at the end */
static LPDC dc_at(HDC h)
{
    return h ? dc_get(h) : (LPDC)0;
}

/** @brief Takes a DC off the list. */
static void dc_unlink(HDC h)
{
    LPDC dc = dc_get(h), p;
    if (dcs == h) {
        dcs = dc->hLink;
        return;
    }
    for (p = dc_at(dcs); p; p = dc_at(p->hLink))
        if (p->hLink == h) {
            p->hLink = dc->hLink;
            return;
        }
}

/** @brief Whether any DC has a pen, brush or font selected. */
int dc_uses(HANDLE h)
{
    LPDC dc;
    for (dc = dc_at(dcs); dc; dc = dc_at(dc->hLink))
        if (dc->hPen == h || dc->hBrush == h || dc->hFont == h)
            return 1;
    return 0;
}

/* ---- realized objects: the driver's blocks, in GDI's heaps ---- */

/** @brief Frees a realized object, the driver told. @param style OBJ_ */
static void phys_free(LPDC dc, XP __far *ph, int style)
{
    BYTE __far *p;
    if (!*ph)
        return;
    p = xptr(*ph);
    ((DRVREALIZE)dc->dev->fn[DRV_REALIZEOBJECT])(dc->lpPDevice, -style, p, p, 0);
    xfree(*ph);
    *ph = 0;
}

/**
 * @brief Has the driver realize an object, in a block of the size it asks for.
 *
 * The DC is in DGROUP, or with ExtendedGdiHeap in GDI's heaps, where a block does not
 * move: its pointer stays good over these allocations.
 * @param style OBJ_
 * @param in    the logical object
 * @param xf    what goes with it: a pen's again, a brush's origin
 * @return the block, 0 if there is none
 */
static XP phys_realize(LPDC dc, int style, void __far *in, LPVOID xf)
{
    DRVREALIZE rz = (DRVREALIZE)dc->dev->fn[DRV_REALIZEOBJECT];
    WORD size = LOWORD(rz(dc->lpPDevice, style, in, 0, xf));
    XP x;
    if (!size || size == 0xFFFF)
        return 0;
    x = xalloc(size);
    if (!x)
        return 0;
    rz(dc->lpPDevice, style, in, xptr(x), xf);
    return x;
}

/** @brief The DC's realized pen, realized now if need be. @return NULL without one */
LPVOID dc_ppen(LPDC dc)
{
    LPPENOBJ p = obj_sel(dc->hPen, PEN_MAGIC);
    LOGPEN lp;
    if (!p)
        return 0;
    if (dc->hPPenOf != dc->hPen || !dc->xPPen) {
        lp = p->lp;
        lp.lopnColor = dev_rgb(dc, lp.lopnColor);
        if (lp.lopnStyle > PS_LAST)     /* (no such style: a solid line) */
            lp.lopnStyle = 0;
        phys_free(dc, &dc->xPPen, OBJ_PEN);
        dc->xPPen = phys_realize(dc, OBJ_PEN, &lp, &lp);
        dc->hPPenOf = dc->hPen;
    }
    return dc->xPPen ? xptr(dc->xPPen) : 0;
}

/** A brush as 3.1 passes it to the driver (GD1). */
#pragma pack(push, 1)
typedef struct {
    short lbStyle;              /* BS_ */
    DWORD lbColor;              /* the logical colour; BS_PATTERN: the far pointer to
                                   the pattern's PBITMAP */
    short lbHatch;              /* the hatch; BS_PATTERN: the bits' global handle */
    DWORD lbBkColor;            /* the DC's physical background colour */
} LBRUSH;
#pragma pack(pop)

/** @brief Describes a brush for the driver. */
static void brush_desc(LPDC dc, LPBRUSHOBJ b, LBRUSH *lb)
{
    lb->lbStyle = b->lb.lbStyle;
    lb->lbHatch = b->lb.lbHatch;
    lb->lbBkColor = dc->dm.bkColor;
    if (lb->lbStyle == BS_PATTERN || lb->lbStyle == BS_DIBPATTERN) {
        lb->lbStyle = BS_PATTERN;       /* (a DIB pattern: as its bitmap's) */
        lb->lbColor = (DWORD)(LPVOID)GlobalLock(b->hPatBits);
        GlobalUnlock(b->hPatBits);
        lb->lbHatch = b->hPatBits;
        return;
    }
    if (lb->lbStyle != BS_HATCHED) {
        lb->lbHatch = 0;
        if (lb->lbStyle != BS_HOLLOW)   /* (no such style: solid) */
            lb->lbStyle = BS_SOLID;
    }
    lb->lbColor = dev_rgb(dc, b->lb.lbColor);
}

/**
 * @brief The origin a brush is realized at: the DC's brush origin when the brush is first
 *        realized, then kept, in this DC and others of the same kind, until
 *        UnrealizeObject.
 *
 * GD15 on 3.1: SetBrushOrg alone changed nothing for a brush already used, nor did
 * another window's DC; a memory DC realized it again at its own origin.
 * @return y in the high word, x in the low one
 */
static LPVOID brush_org(LPDC dc, LPBRUSHOBJ b)
{
    WORD kind = (dc->flags & DCF_MEMORY) ? BRUSH_ORGMEM : 0;
    if (!(b->wOrgLock & BRUSH_ORGLOCK) || (b->wOrgLock & BRUSH_ORGMEM) != kind)
        b->wOrgLock = BRUSH_ORGLOCK | kind | (dc->brushOrg.x & 7) | ((dc->brushOrg.y & 7) << 3);
    return MAKELP((b->wOrgLock >> 3) & 7, b->wOrgLock & 7);
}

/** @brief The DC's realized brush, realized now if need be. @return NULL without one */
LPVOID dc_pbrush(LPDC dc)
{
    LPBRUSHOBJ b = obj_sel(dc->hBrush, BRUSH_MAGIC);
    LPVOID org;
    LBRUSH lb;
    if (!b)
        return 0;
    if (dc->hPBrushOf != dc->hBrush || !dc->xPBrush || dc->lpPDevOfBrush != dc->lpPDevice) {
        brush_desc(dc, b, &lb);
        org = brush_org(dc, b);
        phys_free(dc, &dc->xPBrush, OBJ_BRUSH);
        dc->xPBrush = phys_realize(dc, OBJ_BRUSH, &lb, org);
        dc->hPBrushOf = dc->hBrush;
        dc->lpPDevOfBrush = dc->lpPDevice;
    }
    return dc->xPBrush ? xptr(dc->xPBrush) : 0;
}

/** @brief UnrealizeObject or DeleteObject of a brush: DCs realize it again. */
void dc_brush_changed(HBRUSH h)
{
    LPDC dc;
    for (dc = dc_at(dcs); dc; dc = dc_at(dc->hLink))
        if (dc->hPBrushOf == h)
            dc->hPBrushOf = 0;
}

/** @brief A palette device: a palette was selected or realized again: the DCs using it
 *         map their colours, pens and brushes again. */
void dc_palette_changed(HPALETTE h)
{
    LPDC dc;
    for (dc = dc_at(dcs); dc; dc = dc_at(dc->hLink))
        if (dc->hPal == h && pal_on(dc)) {
            dc->hPPenOf = 0;
            dc->hPBrushOf = 0;
            dc_set_device_colors(dc);
        }
}

/** @brief Maps the DC's background colour; when it changes, the brush is realized again
 *         with it (a hatched brush's background: GD5 on 3.1). */
static void map_bk(LPDC dc)
{
    DWORD pc = dev_colorinfo(dc, dc->dm.LbkColor);
    if (pc != dc->dm.bkColor)
        dc->hPBrushOf = 0;
    dc->dm.bkColor = pc;
}

/** @brief Maps the DC's colours to the device's. */
void dc_set_device_colors(LPDC dc)
{
    map_bk(dc);
    dc->dm.TextColor = dev_colorinfo(dc, dc->dm.LTextColor);
}

/* ---- creation ---- */

/** @brief Gives a DC, its other fields 0, a new one's objects and modes. */
static void dc_defaults(LPDC dc)
{
    dc->hPen = stock[BLACK_PEN];
    dc->hBrush = stock[WHITE_BRUSH];
    dc->hFont = stock[SYSTEM_FONT];
    dc->hPal = stock[DEFAULT_PALETTE];
    dc->dm.Rop2 = R2_COPYPEN;
    dc->dm.bkMode = OPAQUE;
    dc->dm.LbkColor = RGB(255, 255, 255);
    dc->dm.LTextColor = 0;
    dc->wndExt.x = dc->wndExt.y = 1;
    dc->vpExt.x = dc->vpExt.y = 1;
    dc->mapMode = MM_TEXT;
    dc->relAbs = ABSOLUTE;
    dc->polyFill = ALTERNATE;
    dc->stretchMode = BLACKONWHITE;
}

/** @brief Gives a DC a device. */
static void dc_set_dev(LPDC dc, NPDEVICE dev, LPVOID lpPDevice)
{
    dc->dev = dev;
    dc->lpPDevice = lpPDevice;
    dc->planes = (BYTE)dev->info.dpPlanes;
    dc->bitsPixel = (BYTE)dev->info.dpBitsPixel;
}

/** @brief Frees a region, if there is one. */
static void drop_rgn(HRGN h)
{
    if (h)
        rgn_free(h);
}

/** @brief Makes a DC on a device. @param lpPDevice the device's PDEVICE, or a memory
 *         DC's bitmap @param flags DCF_ @return 0 without memory */
static HDC dc_new(NPDEVICE dev, LPVOID lpPDevice, WORD flags)
{
    HRGN vis = rgn_new(0, 0, dev->info.dpHorzRes, dev->info.dpVertRes);
    HRGN rao = vis ? rgn_new(0, 0, 0, 0) : 0;
    HDC h = rao ? obj_alloc(DC_MAGIC, sizeof(DC)) : 0;
    LPDC dc;
    if (!h) {
        drop_rgn(vis);
        drop_rgn(rao);
        return 0;
    }
    dc = dc_get(h);
    dc->flags = flags;
    dc_set_dev(dc, dev, lpPDevice);
    dc->owner = GetCurrentTask();
    dc_defaults(dc);
    dc->hVisRgn = vis;
    dc->hRao = rao;
    dc_set_device_colors(dc);
    dc_pbrush(dc);
    dc_ppen(dc_get(h));
    if (!(flags & DCF_PRINTER))         /* (a printer's when it is first used: GD20) */
        font_realize(dc_get(h));
    dc_link(h);
    return h;
}

/**
 * @brief Is an output the null port, WIN.INI [windows] nullport ("none"
 *        when it is not there)? A printer no port is assigned to has it.
 */
static BOOL null_port(LPCSTR output)
{
    char np[40];
    if (!output)
        return FALSE;
    GetProfileString("windows", "nullport", "none", np, sizeof np);
    return np[0] && !str_icmp(np, output);
}

/**
 * @brief CreateDC and CreateIC.
 *
 * The display ("DISPLAY") is one device all its DCs share; any other
 * driver is a printer's, enabled with the device name, output and DEVMODE
 * given (dev_open_printer).
 *
 * @param driver the driver's module name ("DISPLAY", "PSCRIPT" ...)
 * @param device the device's name, for a printer
 * @param output its port or file, for a printer
 * @param init   its DEVMODE, or NULL for the driver's own
 * @param ic     an information context: an object of type 8, on which
 *               nothing can be drawn (GD18, "ic")
 * @return the DC, or 0
 */
static HDC dc_create(LPCSTR driver, LPCSTR device, LPCSTR output, const void __far *init, BOOL ic)
{
    NPDEVICE d;
    HDC h;
    LPDC dc;
    BOOL printer;
    if (!driver)
        return 0;
    /* nothing can be printed to the null port, though asked about (GD18
       "names", GD20 "open"; the display's DCs too) */
    if (!ic && null_port(output))
        return 0;
    printer = str_icmp(driver, "DISPLAY") != 0;
    d = printer ? dev_open_printer(driver, device, output, (LPVOID)init, ic, FALSE)
                : dev_open(driver);
    if (!d)
        return 0;
    h = dc_new(d, d->lpPDevice, (printer ? DCF_PRINTER : DCF_DISPLAY) | (ic ? DCF_IC : 0));
    if (!h) {
        dev_close(d);                   /* no DC: the device's count back */
        return 0;
    }
    dc = dc_get(h);
    if (ic)
        obj_set_magic(h, DISDC_MAGIC);
    else if (printer && (d->info.dpRaster & RC_BANDING)) {          /* print.c */
        dc->flags |= DCF_BANDING;
        obj_set_magic(h, META_MAGIC);
        band_begin(h);
    }
    return h;
}

/** @brief CreateDC. Exported through atm.asm. */
HDC GDIAPI CreateDC(LPCSTR driver, LPCSTR device, LPCSTR output, const void __far *init) /* GDI.53 */
{
    return dc_create(driver, device, output, init, FALSE);
}

/** @brief CreateIC. */
HDC GDIAPI CreateIC(LPCSTR driver, LPCSTR device, LPCSTR output, const void __far *init) /* GDI.153 */
{
    return dc_create(driver, device, output, init, TRUE);
}

/** @brief CreateCompatibleDC. GD5: 3.1 fails for a handle that is no DC. */
HDC GDIAPI CreateCompatibleDC(HDC hdc)                             /* GDI.52 */
{
    LPDC src = hdc ? dc_get(hdc) : (LPDC)0;
    NPDEVICE d = src ? src->dev : display;
    HDC h;
    LPDC dc;
    if (hdc && !src)
        return 0;                       /* GD5: 3.1 fails for a handle that is no DC */
    if (!d)
        d = dev_open("DISPLAY");        /* (counts its reference) */
    else
        d->refs++;
    if (!d)
        return 0;
    h = dc_new(d, bm_pbitmap(stock_bitmap), DCF_MEMORY);
    dc = dc_get(h);
    if (dc)
        dc->hBitmap = stock_bitmap;
    else
        dev_close(d);
    return h;
}

/** @brief Tells a DC's hook something. */
static void tell_hook(HDC hdc, LPDC dc, WORD code)
{
    ((DCHOOK)dc->hook)(hdc, code, dc->hookData, 0);
}

/** @brief Frees SaveVisRgn's copies. (A chain broken by a program's DeleteObject
 *         ends.) */
static void drop_saved_vis(HRGN vis)
{
    LPOBJHDR v = vis ? obj_get(vis, RGN_MAGIC) : 0, t;
    HRGN top;
    while (v && (top = v->hNext) != 0) {
        t = obj_get(top, RGN_MAGIC);
        v->hNext = t ? t->hNext : 0;
        if (t)
            rgn_free(top);
        v = obj_get(vis, RGN_MAGIC);
    }
}

/** @brief Takes a DC's bitmap out of it. */
static void unselect_bitmap(HDC hdc, HBITMAP h)
{
    LPBITMAPOBJ bm = obj_sel(h, BITMAP_MAGIC);
    if (bm && bm->hdcSel == hdc) {
        bm->hdcSel = 0;
        bm->bSelected = 0;
    }
}

/** @brief DeleteDC. GetDCState's copy has no device reference, regions or realized
 *         objects of its own (state_new), only its clip region. */
BOOL GDIAPI DeleteDC(HDC hdc)                                      /* GDI.68 */
{
    LPDC dc = dc_get(hdc);
    HANDLE had[4];
    int i;
    if (!dc)
        return FALSE;
    if (dc->flags & DCF_STATE) {
        drop_rgn(dc->hClipRgn);
        obj_free(hdc);
        return TRUE;
    }
    if (dc->hook)
        tell_hook(hdc, dc, DCHC_DELETEDC);
    dc = dc_get(hdc);
    if (!dc)
        return FALSE;
    if (dc->flags & DCF_BANDING) {      /* its page, and that one's DC state */
        band_drop(hdc);
        dc = dc_get(hdc);
    }
    drop_saved(dc);
    drop_saved_vis(dc->hVisRgn);
    phys_free(dc, &dc->xPPen, OBJ_PEN);
    phys_free(dc, &dc->xPBrush, OBJ_BRUSH);
    had[0] = dc->hPen;
    had[1] = dc->hBrush;
    had[2] = dc->hFont;
    had[3] = dc->hBitmap;
    unselect_bitmap(hdc, dc->hBitmap);
    drop_rgn(dc->hClipRgn);
    drop_rgn(dc->hVisRgn);
    drop_rgn(dc->hRao);
    dev_close(dc->dev);
    dc_unlink(hdc);
    obj_free(hdc);
    for (i = 0; i < 4; i++)             /* deleted while this DC had them */
        obj_reap(had[i]);
    font_reap();                        /* a removed font this DC kept */
    return TRUE;
}

/* ---- the composite clip region (vis & clip): "Rao" (Schulman) ---- */

/** @brief The composite region must be made again. */
void dc_rao_invalidate(LPDC dc)
{
    dc->raoValid = 0;
}

/** @brief The DC, USER's hook called first when its visible region was invalidated. */
static LPDC dc_validate(HDC hdc)
{
    LPDC dc = dc_get(hdc);
    if (dc && dc->hook && (dc->hookFlags & DCHF_INVALIDATEVISRGN)) {
        dc->hookFlags &= ~DCHF_INVALIDATEVISRGN;
        tell_hook(hdc, dc, DCHC_INVALIDVISRGN);
        dc = dc_get(hdc);
    }
    return dc;
}

/** @brief Cuts a DC's composite region to the device's surface: the screen, or the
 *         selected bitmap. Drivers do not clip to it themselves, and output past x = 639
 *         would wrap into the next scan line. */
static void cut_to_surface(LPDC dc)
{
    LPPBITMAP pb = dc->lpPDevice;
    if (dc->flags & DCF_MEMORY)
        rgn_op_rect(dc->hRao, 0, 0, pb->bmWidth, pb->bmHeight, RGN_AND);
    else
        rgn_op_rect(dc->hRao, 0, 0, dc->dev->info.dpHorzRes, dc->dev->info.dpVertRes, RGN_AND);
}

/** @brief The DC's composite clip region, made now if need be; a GetDCState copy's is
 *         empty. */
LPRGN dc_rao(LPDC dc)
{
    static RGNDATA none;
    if (dc->flags & DCF_STATE)
        return (LPRGN)&none;
    if (!dc->raoValid) {
        rgn_copy(dc->hRao, dc->hClipRgn ? dc->hClipRgn : dc->hVisRgn);
        if (dc->hClipRgn)
            rgn_combine(dc->hRao, dc->hRao, dc->hVisRgn, RGN_AND);
        cut_to_surface(dc);
        dc->raoValid = 1;
    }
    return rgn_ptr(dc->hRao);
}

/**
 * @brief The DC ready for output: the hook called, the composite region current. @return
 *        NULL for no DC, or GetDCState's copy
 */
LPDC dc_out(HDC hdc)
{
    LPDC dc = dc_validate(hdc);
    if (dc && (dc->flags & DCF_STATE))  /* GetDCState's copy: no output */
        return 0;
    if (dc)
        dc_rao(dc);
    return dc;
}

/**
 * @brief The DC of a drawing call: dc_out, but 0 for an information
 *        context, on which 3.1 draws nothing (GD18, "ic").
 */
LPDC dc_draw(HDC hdc)
{
    LPDC dc = dc_get(hdc);
    return dc && !(dc->flags & DCF_IC) ? dc_out(hdc) : 0;
}

/** @brief Whether a bounding rectangle is empty (reset, nothing drawn since). */
static BOOL bounds_empty(const RECT __far *b)
{
    return b->left >= b->right || b->top >= b->bottom;
}

/** @brief A rectangle joined to a bounding one. */
static void bounds_join(RECT __far *to, int l, int t, int r, int b)
{
    if (!bounds_empty(to)) {
        l = min(l, to->left);
        t = min(t, to->top);
        r = max(r, to->right);
        b = max(b, to->bottom);
    }
    to->left = l;
    to->top = t;
    to->right = r;
    to->bottom = b;
}

/**
 * @brief Accumulates output bounds (screen coordinates; GetBoundsRect): USER's always, a
 *        program's while it has them on (DCB_ENABLE).
 */
void dc_update_bounds(LPDC dc, int l, int t, int r, int b)
{
    LPRGN rao = rgn_ptr(dc->hRao);
    if (rao) {
        l = max(l, rao->box.left);
        t = max(t, rao->box.top);
        r = min(r, rao->box.right);
        b = min(b, rao->box.bottom);
    }
    if (l >= r || t >= b)
        return;
    bounds_join(&dc->bounds, l, t, r, b);
    if (dc->boundsFlags & BF_ON) {
        if (!(dc->boundsFlags & BF_RESET))
            l = t = 0;                  /* (GD18, "bounds": never reset, they start at 0, 0) */
        dc->boundsFlags |= BF_RESET;
        bounds_join(&dc->appBounds, l, t, r, b);
    }
}

/* ---- coordinates ---- */

/**
 * @brief The ends of the int range for a value beyond them.
 * @param v the value
 * @return v, or 7FFFh or 8000h
 */
static int sat(long v)
{
    return v > 32767L ? 32767 : v < -32768L ? -32768 : (int)v;
}

/**
 * @brief One coordinate through a mapping, as 3.1's (GD18, "mapx"): the
 *        product rounded to nearest, halves away from zero, in 32 bits, the
 *        origin added, and what passes the int range its end (a wrapped
 *        coordinate would come out on the other side). An odd negative
 *        divisor rounds from half a unit lower, half of it being an
 *        arithmetic shift on 3.1 (window extent -7, viewport 3: 1 gives -1).
 * @param v   the coordinate
 * @param org what it is counted from
 * @param mul the extent it is multiplied by
 * @param div the extent it is divided by
 * @param add the origin it comes to
 * @return the mapped coordinate
 */
static int xform(int v, int org, int mul, int div, long add)
{
    long d = (long)v - org;
    unsigned long n = (unsigned long)(d < 0 ? -d : d), m, q, p;
    int neg = (d < 0) ^ (mul < 0) ^ (div < 0);
    if (!div)
        return (d < 0) != (mul < 0) ? -32768 : 32767;
    m = (unsigned long)(mul < 0 ? -(long)mul : (long)mul);
    q = (unsigned long)(div < 0 ? -(long)div : (long)div);
    /* (n up to 65535, m up to 32768: the product fits, and half with it) */
    p = (n * m + (div < 0 ? (q + 1) >> 1 : q >> 1)) / q;
    if (p > 0x40000000UL)
        p = 0x40000000UL;
    return sat((neg ? -(long)p : (long)p) + add);
}

/**
 * @brief Logical points to device units, more origins added.
 *
 * In MM_TEXT 3.1 takes the difference of the viewport's and the window's
 * origin as an int, which may wrap, and adds it with the ends of the int
 * range kept (GD18, "mapo").
 *
 * @param dc the DC
 * @param p  the points, x and y in turn
 * @param n  how many points
 * @param ox added to each x (the DC's origin on the surface, or 0)
 * @param oy added to each y
 */
static void lp_to(LPDC dc, int __far *p, int n, int ox, int oy)
{
    if (dc->mapMode == MM_TEXT) {
        long dx = (long)(int)(dc->vpOrg.x - dc->wndOrg.x) + ox;
        long dy = (long)(int)(dc->vpOrg.y - dc->wndOrg.y) + oy;
        for (; n-- > 0; p += 2) {
            p[0] = sat(p[0] + dx);
            p[1] = sat(p[1] + dy);
        }
        return;
    }
    for (; n-- > 0; p += 2) {
        p[0] = xform(p[0], dc->wndOrg.x, dc->vpExt.x, dc->wndExt.x, (long)dc->vpOrg.x + ox);
        p[1] = xform(p[1], dc->wndOrg.y, dc->vpExt.y, dc->wndExt.y, (long)dc->vpOrg.y + oy);
    }
}

/** @brief Logical points to the DC's device coordinates (LPtoDP). */
void dc_lp_to_dp(LPDC dc, int __far *p, int n)
{
    lp_to(dc, p, n, 0, 0);
}

/** @brief Logical points to the surface's coordinates (the screen's, for a
 *         window's DC), where the driver draws. */
void dc_lp_to_sp(LPDC dc, int __far *p, int n)
{
    lp_to(dc, p, n, dc->dcOrg.x, dc->dcOrg.y);
}

/** @brief Device coordinates to logical points (DPtoLP). */
void dc_dp_to_lp(LPDC dc, int __far *p, int n)
{
    if (dc->mapMode == MM_TEXT) {
        long dx = (int)(dc->vpOrg.x - dc->wndOrg.x), dy = (int)(dc->vpOrg.y - dc->wndOrg.y);
        for (; n-- > 0; p += 2) {
            p[0] = sat(p[0] - dx);
            p[1] = sat(p[1] - dy);
        }
        return;
    }
    for (; n-- > 0; p += 2) {
        p[0] = xform(p[0], dc->vpOrg.x, dc->wndExt.x, dc->vpExt.x, dc->wndOrg.x);
        p[1] = xform(p[1], dc->vpOrg.y, dc->wndExt.y, dc->vpExt.y, dc->wndOrg.y);
    }
}

/** @brief A logical width in device units (no origin). */
int dc_scale_x(LPDC dc, int x)
{
    return dc->mapMode == MM_TEXT ? x : mul_div(x, dc->vpExt.x, dc->wndExt.x);
}

/** @brief A logical height in device units. */
int dc_scale_y(LPDC dc, int y)
{
    return dc->mapMode == MM_TEXT ? y : mul_div(y, dc->vpExt.y, dc->wndExt.y);
}

/** @brief LPtoDP. Robustness: without points FALSE, where 3.1 faults. */
BOOL GDIAPI LPtoDP(HDC hdc, POINT __far *p, int n)                 /* GDI.99 */
{
    LPDC dc = dc_get(hdc);
    if (!dc)
        return FALSE;
    if (!p && n > 0)
        return FALSE;                   /* robustness: 3.1 faults here */
    dc_lp_to_dp(dc, (int __far *)p, n);
    return TRUE;
}

/** @brief DPtoLP. (As LPtoDP.) */
BOOL GDIAPI DPtoLP(HDC hdc, POINT __far *p, int n)                 /* GDI.67 */
{
    LPDC dc = dc_get(hdc);
    if (!dc)
        return FALSE;
    if (!p && n > 0)
        return FALSE;                   /* robustness: 3.1 faults here */
    dc_dp_to_lp(dc, (int __far *)p, n);
    return TRUE;
}

/* ---- simple attributes ---- */

#define ATTR(name, ord, field, type)                                     \
    type GDIAPI Get##name(HDC hdc)                                       \
    {                                                                    \
        LPDC dc = dc_get(hdc);                                           \
        return dc ? (type)dc->field : 0;                                 \
    }

ATTR(BkMode, 76, dm.bkMode, int)
ATTR(ROP2, 85, dm.Rop2, int)
ATTR(RelAbs, 86, relAbs, int)
ATTR(PolyFillMode, 84, polyFill, int)
ATTR(StretchBltMode, 88, stretchMode, int)
ATTR(MapMode, 81, mapMode, int)
ATTR(TextAlign, 345, textAlign, WORD)
ATTR(BkColor, 75, dm.LbkColor, COLORREF)
ATTR(TextColor, 90, dm.LTextColor, COLORREF)

/* SetBkMode, SetROP2, SetPolyFillMode, SetStretchBltMode, SetRelAbs and
   SetTextAlign take any value (GD18, "attr": SetBkMode(dc, 0) answers the
   old mode and GetBkMode then 0: 3.1 checks nothing here); a mode no
   drawing call knows counts as its other one */
#define SETATTR(fn, ord, field, type, rec)                               \
    type GDIAPI fn(HDC hdc, type v)                                      \
    {                                                                    \
        LPDC dc = dc_get(hdc);                                           \
        type old;                                                        \
        MF_ATTR(DWORD, mf_rec1(mf, rec, v))                              \
        if (!dc)                                                         \
            return 0;                                                    \
        old = dc->field;                                                 \
        dc->field = v;                                                   \
        return old;                                                      \
    }

SETATTR(SetBkMode, 2, dm.bkMode, int, MR_SETBKMODE)
SETATTR(SetROP2, 4, dm.Rop2, int, MR_SETROP2)
SETATTR(SetRelAbs, 5, relAbs, int, MR_SETRELABS)
SETATTR(SetPolyFillMode, 6, polyFill, int, MR_SETPOLYFILLMODE)
SETATTR(SetStretchBltMode, 7, stretchMode, int, MR_SETSTRETCHBLTMODE)
SETATTR(SetTextAlign, 346, textAlign, WORD, MR_SETTEXTALIGN)

/** @brief A number without its sign. */
static long mag(long v)
{
    return v < 0 ? -v : v;
}

/**
 * @brief The character extra in the logical units of the mapping now.
 *
 * GD8 on 3.1 keeps only the device value (set as 6 in MM_TEXT, 3 at 2:1; set as 6 at 2:1,
 * 12 back in MM_TEXT; the drawing as set). GD18: a negative one comes back without its
 * sign, and both ways are cut, not rounded (2 at 9:7 is 2 dots, which are 1).
 */
static int extra_logical(LPDC dc)
{
    long v = mag(dc->dm.CharExtra);
    if (dc->mapMode != MM_TEXT && dc->vpExt.x)
        v = v * mag(dc->wndExt.x) / mag(dc->vpExt.x);
    return (int)v;
}

/**
 * @brief SetTextCharacterExtra. @return the old one; 0 for NULL (observed: US50), 8000h for
 *        a bad DC
 */
int GDIAPI SetTextCharacterExtra(HDC hdc, int x)                   /* GDI.8 */
{
    LPDC dc = dc_get(hdc);
    int old;
    MF_ATTR(DWORD, mf_rec1(mf, MR_SETTEXTCHAREXTRA, x))
    if (!hdc)
        return 0;                       /* observed (US50) */
    if (!dc)
        return 0x8000;
    old = extra_logical(dc);
    dc->charExtra = x;
    if (dc->mapMode == MM_TEXT || !dc->wndExt.x)
        dc->dm.CharExtra = x;
    else
        dc->dm.CharExtra = (short)((long)x * mag(dc->vpExt.x) / mag(dc->wndExt.x));
    return old;
}

/** @brief GetTextCharacterExtra. */
int GDIAPI GetTextCharacterExtra(HDC hdc)                          /* GDI.89 */
{
    LPDC dc = dc_get(hdc);
    return dc ? extra_logical(dc) : 0;
}

/** @brief SetTextJustification. BreakErr on 3.1 (GD8, GD1's log): count / 2 + 1 for
 *         counts 1 to 5, 0 for 0. */
int GDIAPI SetTextJustification(HDC hdc, int extra, int count)     /* GDI.10 */
{
    LPDC dc = dc_get(hdc);
    BOOL some = count > 0;
    MF_ATTR(DWORD, mf_rec2(mf, MR_SETTEXTJUSTIFICATION, count, extra))
    if (!dc)
        return 0;
    extra = dc_scale_x(dc, extra);
    dc->dm.TBreakExtra = extra;
    dc->dm.BreakCount = count;
    dc->dm.BreakExtra = some ? extra / count : 0;
    dc->dm.BreakRem = some ? extra % count : 0;
    dc->dm.BreakErr = some ? count / 2 + 1 : 0;
    return 1;
}

/** @brief SetBkColor. */
COLORREF GDIAPI SetBkColor(HDC hdc, COLORREF c)                    /* GDI.1 */
{
    LPDC dc = dc_get(hdc);
    COLORREF old;
    MF_ATTR(DWORD, mf_rec2(mf, MR_SETBKCOLOR, LOWORD(c), HIWORD(c)))
    if (!dc)
        return BAD_COLOR;
    old = dc->dm.LbkColor;
    dc->dm.LbkColor = c;
    map_bk(dc);
    return old;
}

/**
 * @brief SetTextColor. NULL: 0 (observed: US50; SetBkColor's is 80000000h)
 */
COLORREF GDIAPI SetTextColor(HDC hdc, COLORREF c)                  /* GDI.9 */
{
    LPDC dc = dc_get(hdc);
    COLORREF old;
    MF_ATTR(DWORD, mf_rec2(mf, MR_SETTEXTCOLOR, LOWORD(c), HIWORD(c)))
    if (!hdc)
        return 0;                       /* observed (US50; SetBkColor's is 80000000h) */
    if (!dc)
        return BAD_COLOR;
    old = dc->dm.LTextColor;
    dc->dm.LTextColor = c;
    dc->dm.TextColor = dev_colorinfo(dc, c);
    return old;
}

/** @brief GetNearestColor. A metafile's DC (GD9) and NULL (US50): 0 */
COLORREF GDIAPI GetNearestColor(HDC hdc, COLORREF c)               /* GDI.154 */
{
    LPDC dc = dc_get(hdc);
    DRVCOLORINFO info;
    DWORD pc;
    if (mf_dc(hdc) || !hdc)
        return 0;
    if (!dc)
        return BAD_COLOR;
    info = (DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO];
    if (!info)
        return 0;                       /* robustness: a driver without ColorInfo */
    if (pal_on(dc))
        return pal_rgb(info(dc->lpPDevice, pal_color(dc, c), &pc));
    return info(dc->lpPDevice, dev_rgb(dc, c), &pc);
}

/**
 * @brief GetDeviceCaps: a word of the device's GDIINFO (an odd index is the word there:
 *        GD18). A metafile's DC (GD9): DT_METAFILE, every other index 0.
 */
int GDIAPI GetDeviceCaps(HDC hdc, int i)                           /* GDI.80 */
{
    LPDC dc = dc_get(hdc);
    if (mf_dc(hdc))                     /* GD9: DT_METAFILE, every other index 0 */
        return i == TECHNOLOGY ? DT_METAFILE : 0;
    if (!dc || i < 0 || i > CAPS_LAST)       /* (an odd index is the word there: GD18) */
        return 0;
    return *(short NEAR *)((BYTE NEAR *)&dc->dev->info + i);
}

/* ---- brush origin, DC origin ---- */

/** @brief SetBrushOrg. */
DWORD GDIAPI SetBrushOrg(HDC hdc, int x, int y)                    /* GDI.148 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    if (!dc)
        return 0;
    old = MAKELONG(dc->brushOrg.x, dc->brushOrg.y);
    dc->brushOrg.x = x;
    dc->brushOrg.y = y;
    return old;
}

/** @brief GetBrushOrg. */
DWORD GDIAPI GetBrushOrg(HDC hdc)                                  /* GDI.149 */
{
    LPDC dc = dc_get(hdc);
    return dc ? MAKELONG(dc->brushOrg.x, dc->brushOrg.y) : 0;
}

/**
 * @brief SetDCOrg (USER): the screen position of device point (0, 0).
 *
 * GD8 on 3.1: returns the old origin; the clip region (kept in screen coordinates) moves
 * with the origin.
 */
DWORD GDIAPI SetDCOrg(HDC hdc, int x, int y)                       /* GDI.117 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    if (!dc)
        return 0;
    old = MAKELONG(dc->dcOrg.x, dc->dcOrg.y);
    if (dc->hClipRgn && (x != dc->dcOrg.x || y != dc->dcOrg.y))
        rgn_offset(dc->hClipRgn, x - dc->dcOrg.x, y - dc->dcOrg.y);
    dc->dcOrg.x = x;
    dc->dcOrg.y = y;
    dc_rao_invalidate(dc);
    return old;
}

/** @brief GetDCOrg. */
DWORD GDIAPI GetDCOrg(HDC hdc)                                     /* GDI.79 */
{
    LPDC dc = dc_get(hdc);
    return dc ? MAKELONG(dc->dcOrg.x, dc->dcOrg.y) : 0;
}

/* ---- mapping ---- */

/**
 * @brief Sets the extents of the DC's new mapping mode.
 *
 * The device says those of MM_LOMETRIC to MM_TWIPS, a window's and a viewport's for each
 * in turn (GDIINFO, from dpMLoWin on). MM_ISOTROPIC starts as MM_LOMETRIC;
 * MM_ANISOTROPIC keeps the extents.
 */
static void map_extents(LPDC dc)
{
    const POINT NEAR *p = &dc->dev->info.dpMLoWin;
    if (dc->mapMode == MM_ANISOTROPIC)
        return;
    if (dc->mapMode == MM_TEXT) {
        dc->wndExt.x = dc->wndExt.y = dc->vpExt.x = dc->vpExt.y = 1;
        return;
    }
    if (dc->mapMode <= MM_TWIPS)
        p += 2 * (dc->mapMode - MM_LOMETRIC);
    dc->wndExt = p[0];
    dc->vpExt = p[1];
}

/** @brief SetMapMode. @return the old mode, 0 for a bad one */
int GDIAPI SetMapMode(HDC hdc, int m)                              /* GDI.3 */
{
    LPDC dc = dc_get(hdc);
    int old;
    MF_ATTR(DWORD, mf_rec1(mf, MR_SETMAPMODE, m))
    if (!dc || m < MM_TEXT || m > MM_ANISOTROPIC)
        return 0;
    old = dc->mapMode;
    dc->mapMode = m;
    map_extents(dc);
    return old;
}

/**
 * @brief MM_ISOTROPIC: shrinks the viewport extent so both axes scale alike.
 *
 * The scales are compared exactly (cross-multiplied: every product of two ints fits a
 * long) and the new extent is rounded to nearest (GD18, "mapo"). GD5 on 3.1: window 3,7
 * with viewport 32000,32000 gives 13714,32000; window 32000,1 with viewport 1,32000 gives
 * 1,0 (an extent of 0 is kept).
 */
static void iso_fix(LPDC dc)
{
    long ax = mag(dc->vpExt.x), ay = mag(dc->vpExt.y);
    long wx = mag(dc->wndExt.x), wy = mag(dc->wndExt.y);
    if (dc->mapMode != MM_ISOTROPIC || !wx || !wy)
        return;
    if (ax * wy < ay * wx) {
        ay = (ax * wy + wx / 2) / wx;
        dc->vpExt.y = (int)(dc->vpExt.y < 0 ? -ay : ay);
    } else {
        ax = (ay * wx + wy / 2) / wy;
        dc->vpExt.x = (int)(dc->vpExt.x < 0 ? -ax : ax);
    }
}

#define ORGEXT(fn, ord, field, fix, rec)                                 \
    DWORD GDIAPI fn(HDC hdc, int x, int y)                               \
    {                                                                    \
        LPDC dc = dc_get(hdc);                                           \
        DWORD old;                                                       \
        MF_ATTR(DWORD, mf_rec2(mf, rec, y, x))                           \
        if (!dc)                                                         \
            return 0;                                                    \
        old = MAKELONG(dc->field.x, dc->field.y);                        \
        if (fix && dc->mapMode < MM_ISOTROPIC)                                      \
            return old;                                                  \
        if (fix && (!x || !y))                                           \
            return 0;                                                    \
        dc->field.x = x;                                                 \
        dc->field.y = y;                                                 \
        if (fix)                                                         \
            iso_fix(dc);                                                 \
        return old;                                                      \
    }

ORGEXT(SetWindowOrg, 11, wndOrg, 0, MR_SETWINDOWORG)
ORGEXT(SetWindowExt, 12, wndExt, 1, MR_SETWINDOWEXT)
ORGEXT(SetViewportOrg, 13, vpOrg, 0, MR_SETVIEWPORTORG)
ORGEXT(SetViewportExt, 14, vpExt, 1, MR_SETVIEWPORTEXT)

#define GETPT(fn, ord, field)                                            \
    DWORD GDIAPI fn(HDC hdc)                                             \
    {                                                                    \
        LPDC dc = dc_get(hdc);                                           \
        return dc ? MAKELONG(dc->field.x, dc->field.y) : 0;              \
    }

GETPT(GetWindowOrg, 97, wndOrg)
GETPT(GetWindowExt, 96, wndExt)
GETPT(GetViewportOrg, 95, vpOrg)
GETPT(GetViewportExt, 94, vpExt)
GETPT(GetCurrentPosition, 78, cur)

DWORD GDIAPI OffsetWindowOrg(HDC hdc, int dx, int dy)              /* GDI.15 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    MF_ATTR(DWORD, mf_rec2(mf, MR_OFFSETWINDOWORG, dy, dx))
    if (!dc)
        return 0;
    old = MAKELONG(dc->wndOrg.x, dc->wndOrg.y);
    dc->wndOrg.x += dx;
    dc->wndOrg.y += dy;
    return old;
}

/** @brief OffsetViewportOrg. */
DWORD GDIAPI OffsetViewportOrg(HDC hdc, int dx, int dy)            /* GDI.17 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    MF_ATTR(DWORD, mf_rec2(mf, MR_OFFSETVIEWPORTORG, dy, dx))
    if (!dc)
        return 0;
    old = MAKELONG(dc->vpOrg.x, dc->vpOrg.y);
    dc->vpOrg.x += dx;
    dc->vpOrg.y += dy;
    return old;
}

/** @brief Scales an extent. GD5 on 3.1: one scaled to 0 fails (0, the extents kept);
 *         GD18: rounded to nearest, past the int range its end, as is a zero divisor's by
 *         the sign of the product. @return FALSE if it failed */
static BOOL scale_ext(LPDC dc, POINT __far *ext, int xn, int xd, int yn, int yd)
{
    int x = xform(ext->x, 0, xn, xd, 0), y = xform(ext->y, 0, yn, yd, 0);
    if (!x || !y)
        return FALSE;
    ext->x = x;
    ext->y = y;
    iso_fix(dc);
    return TRUE;
}

/** @brief ScaleWindowExt. */
DWORD GDIAPI ScaleWindowExt(HDC hdc, int xn, int xd, int yn, int yd) /* GDI.16 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    MF_ATTR(DWORD, mf_rec4(mf, MR_SCALEWINDOWEXT, yd, yn, xd, xn))
    if (!dc)
        return 0;
    old = MAKELONG(dc->wndExt.x, dc->wndExt.y);
    if (dc->mapMode < MM_ISOTROPIC)
        return old;
    return scale_ext(dc, &dc->wndExt, xn, xd, yn, yd) ? old : 0;
}

/** @brief ScaleViewportExt. */
DWORD GDIAPI ScaleViewportExt(HDC hdc, int xn, int xd, int yn, int yd) /* GDI.18 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    MF_ATTR(DWORD, mf_rec4(mf, MR_SCALEVIEWPORTEXT, yd, yn, xd, xn))
    if (!dc)
        return 0;
    old = MAKELONG(dc->vpExt.x, dc->vpExt.y);
    if (dc->mapMode < MM_ISOTROPIC)
        return old;
    return scale_ext(dc, &dc->vpExt, xn, xd, yn, yd) ? old : 0;
}

/** @brief MoveTo. */
DWORD GDIAPI MoveTo(HDC hdc, int x, int y)                         /* GDI.20 */
{
    LPDC dc = dc_get(hdc);
    DWORD old;
    MF_ATTR(DWORD, mf_rec2(mf, MR_MOVETO, y, x))
    if (!dc)
        return 0;
    old = MAKELONG(dc->cur.x, dc->cur.y);
    dc->cur.x = x;
    dc->cur.y = y;
    return old;
}

/**
 * @brief MoveToEx (3.1's new form): the old position into *pt when it is not NULL; TRUE
 *        (SDK).
 *
 * It was missing: StarWriter's ruler and StarCalc's grid, drawn with MoveToEx and LineTo,
 * came out as lines from wherever the last line had ended.
 */
BOOL GDIAPI MoveToEx(HDC hdc, int x, int y, POINT __far *pt)       /* GDI.483 */
{
    LPDC dc = dc_get(hdc);
    if (mf_dc(hdc))
        return (BOOL)mf_rec2(hdc, MR_MOVETO, y, x);
    if (!dc)
        return FALSE;
    if (pt)
        *pt = dc->cur;
    dc->cur.x = x;
    dc->cur.y = y;
    return TRUE;
}

/* ---- the "Ex" forms 3.1 added for Win32's sake (SDK 3.1): the plain
   form's result (the old or current value) through a POINT or SIZE
   (NULL: none), TRUE; FALSE for a bad DC, the POINT left alone (US48 on
   3.1: SetWindowExtEx with an extent of 0 is TRUE and gives 0,0). They were
   stubs returning 0: Win32s's COMCTL32 calls SetWindowOrgEx around
   drawing an image list's images (7-Zip's File Manager on w16's tree had
   no icons in its toolbar and file list), and a POINT left as it was
   restored nothing. UNVERIFIED: 3.1's results for a metafile DC ---- */
/** @brief Gives a value through a point. @return TRUE */
static BOOL ex_out(DWORD v, POINT __far *pt)
{
    if (pt) {
        pt->x = (int)LOWORD(v);
        pt->y = (int)HIWORD(v);
    }
    return TRUE;
}

/** @brief Whether a handle is a DC, a metafile's too. */
static BOOL ex_dc(HDC hdc)
{
    return mf_dc(hdc) || dc_get(hdc);
}

/** A getter's (NULL: TRUE with the old function's 0: 3.1, US50), a setter's and a
 *  scaling function's Ex form. */
#define EXGET(fn, ord, plain)                                            \
    BOOL GDIAPI fn(HDC hdc, POINT __far *pt)                             \
    {                                                                    \
        return dc_get(hdc) || !hdc ? ex_out(plain(hdc), pt) : FALSE;     \
    }
#define EXSET(fn, ord, plain)                                            \
    BOOL GDIAPI fn(HDC hdc, int x, int y, POINT __far *pt)               \
    {                                                                    \
        return ex_dc(hdc) ? ex_out(plain(hdc, x, y), pt) : FALSE;        \
    }

EXGET(GetBrushOrgEx, 469, GetBrushOrg)
EXGET(GetCurrentPositionEx, 470, GetCurrentPosition)
EXGET(GetViewportExtEx, 472, GetViewportExt)
EXGET(GetViewportOrgEx, 473, GetViewportOrg)
EXGET(GetWindowExtEx, 474, GetWindowExt)
EXGET(GetWindowOrgEx, 475, GetWindowOrg)
EXSET(OffsetViewportOrgEx, 476, OffsetViewportOrg)
EXSET(OffsetWindowOrgEx, 477, OffsetWindowOrg)
EXSET(SetViewportExtEx, 479, SetViewportExt)
EXSET(SetViewportOrgEx, 480, SetViewportOrg)
EXSET(SetWindowExtEx, 481, SetWindowExt)
EXSET(SetWindowOrgEx, 482, SetWindowOrg)

/** @brief ScaleViewportExt's Ex form. */
BOOL GDIAPI ScaleViewportExtEx(HDC hdc, int xn, int xd, int yn, int yd, POINT __far *pt) /* GDI.484 */
{
    return ex_dc(hdc) ? ex_out(ScaleViewportExt(hdc, xn, xd, yn, yd), pt) : FALSE;
}

/** @brief ScaleWindowExt's Ex form. */
BOOL GDIAPI ScaleWindowExtEx(HDC hdc, int xn, int xd, int yn, int yd, POINT __far *pt) /* GDI.485 */
{
    return ex_dc(hdc) ? ex_out(ScaleWindowExt(hdc, xn, xd, yn, yd), pt) : FALSE;
}

/* ---- selecting objects ---- */

/** @brief Whether a bitmap can be in a DC: monochrome, or in the device's own format. */
static BOOL fits_device(LPDC dc, LPPBITMAP pb)
{
    return (pb->bmPlanes == 1 && pb->bmBitsPixel == 1) ||
           (pb->bmPlanes == dc->dev->info.dpPlanes && pb->bmBitsPixel == dc->dev->info.dpBitsPixel);
}

/** @brief Selects a bitmap into a memory DC. @return the one before; 0 if it cannot be
 *         (SelectObject) */
static HANDLE select_bitmap(HDC hdc, LPDC dc, HBITMAP h)
{
    LPBITMAPOBJ bm = obj_get(h, BITMAP_MAGIC);
    HANDLE old = dc->hBitmap;
    LPPBITMAP pb;
    if (!(dc->flags & DCF_MEMORY) || (bm->hdcSel && bm->hdcSel != hdc && h != stock_bitmap))
        return 0;
    pb = bm_pbitmap(h);
    if (!pb || !fits_device(dc, pb))
        return 0;
    unselect_bitmap(hdc, old);
    if (h != stock_bitmap) {
        bm->hdcSel = hdc;
        bm->bSelected = 1;
    }
    dc->hBitmap = h;
    dc->lpPDevice = pb;
    rgn_set_rect(dc->hVisRgn, 0, 0, pb->bmWidth, pb->bmHeight);
    dc_rao_invalidate(dc);
    dc_set_device_colors(dc);
    dc->hPPenOf = 0;                    /* the pen realized again for this bitmap */
    if (old != h)
        obj_reap(old);
    return old;
}

/**
 * @brief SelectObject.
 * @param hdc the DC
 * @param h   a pen, brush, font or bitmap, or a region (SelectClipRgn)
 * @return the object it takes the place of; for a region the complexity;
 *         0 for a bad handle, a palette, or a bitmap that is in another DC,
 *         for a DC that is not a memory DC, or neither monochrome nor in
 *         the device's own format (GD18, "bmp")
 */
HGDIOBJ GDIAPI SelectObject(HDC hdc, HGDIOBJ h)                    /* GDI.45 */
{
    LPDC dc = dc_get(hdc);
    WORD m = obj_magic(h);
    HANDLE old;
    MF_ATTR(HGDIOBJ, mf_select(mf, h))
    if (!dc || !m)
        return 0;
    switch (m & MAGIC_MASK) {
    case PEN_MAGIC:
        old = dc->hPen;
        dc->hPen = h;
        dc_ppen(dc);
        break;
    case BRUSH_MAGIC:
        old = dc->hBrush;
        dc->hBrush = h;
        dc_pbrush(dc);
        break;
    case FONT_MAGIC:
        old = dc->hFont;
        dc->hFont = h;
        if (!(dc->flags & DCF_PRINTER))
            font_realize(dc);
        break;
    case RGN_MAGIC:
        return SelectClipRgn(hdc, h);
    case BITMAP_MAGIC:
        return select_bitmap(hdc, dc, h);
    default:
        return 0;
    }
    obj_reap(old);
    return old;
}

/** @brief GetCurLogFont. */
HFONT GDIAPI GetCurLogFont(HDC hdc)                                /* GDI.411 */
{
    LPDC dc = dc_get(hdc);
    return dc ? dc->hFont : 0;
}

/* ---- clipping ---- */

/** @brief Takes a DC's clip region away. */
static void no_clip(LPDC dc)
{
    drop_rgn(dc->hClipRgn);
    dc->hClipRgn = 0;
}

/** @brief Sees to it that a DC has a clip region, an empty one if new. @return the DC,
 *         looked up again; its hClipRgn 0 without memory */
static LPDC need_clip(HDC hdc)
{
    LPDC dc = dc_get(hdc);
    HRGN c;
    if (!dc->hClipRgn) {
        c = rgn_new(0, 0, 0, 0);
        dc = dc_get(hdc);
        dc->hClipRgn = c;
    }
    return dc;
}

/** @brief SelectClipRgn. NULL is not recorded in a metafile (0; GD9). @param h the
 *         region, copied; 0 for none @return the new composite region's complexity */
int GDIAPI SelectClipRgn(HDC hdc, HRGN h)                          /* GDI.44 */
{
    LPDC dc;
    MF_ATTR(int, h ? mf_select(mf, h) != 0 : 0)
    dc = dc_validate(hdc);
    if (!dc)
        return ERROR;
    if (!h)
        no_clip(dc);
    else {
        if (!rgn_ptr(h))
            return ERROR;
        dc = need_clip(hdc);
        if (!dc->hClipRgn)
            return ERROR;
        rgn_copy(dc->hClipRgn, h);
        rgn_offset(dc->hClipRgn, dc->dcOrg.x, dc->dcOrg.y);
    }
    dc_rao_invalidate(dc);
    return rgn_complexity(dc_rao(dc));
}

/**
 * @brief Cuts a rectangle out of a DC's clip region, or the region to it.
 *
 * No clip region yet: it starts as the whole device surface, the screen (GD5: 3.1's starts
 * as the screen in screen coordinates, so a window off the screen's left keeps its right
 * part), or a memory DC's bitmap.
 * @param mode RGN_AND or RGN_DIFF
 */
static int clip_rect_op(HDC hdc, int l, int t, int r, int b, int mode)
{
    LPDC dc = dc_get(hdc);
    BOOL fresh = !dc->hClipRgn;
    LPRGN vis;
    int p[4];
    dc = need_clip(hdc);
    if (!dc->hClipRgn)
        return ERROR;
    if (fresh) {
        vis = (dc->flags & DCF_MEMORY) ? rgn_ptr(dc->hVisRgn) : (LPRGN)0;
        if (vis)
            rgn_set_rect(dc->hClipRgn, vis->box.left, vis->box.top, vis->box.right, vis->box.bottom);
        else
            rgn_set_rect(dc->hClipRgn, 0, 0, dc->dev->info.dpHorzRes, dc->dev->info.dpVertRes);
    }
    p[0] = l;
    p[1] = t;
    p[2] = r;
    p[3] = b;
    dc_lp_to_sp(dc, p, 2);
    rgn_op_rect(dc->hClipRgn, p[0], p[1], p[2], p[3], mode);
    dc_rao_invalidate(dc);
    return rgn_complexity(dc_rao(dc));
}

/** @brief IntersectClipRect. */
int GDIAPI IntersectClipRect(HDC hdc, int l, int t, int r, int b)  /* GDI.22 */
{
    LPDC dc = dc_validate(hdc);
    MF_ATTR(DWORD, mf_rec4(mf, MR_INTERSECTCLIPRECT, b, r, t, l))
    return dc ? clip_rect_op(hdc, l, t, r, b, RGN_AND) : ERROR;
}

/** @brief ExcludeClipRect. */
int GDIAPI ExcludeClipRect(HDC hdc, int l, int t, int r, int b)    /* GDI.21 */
{
    LPDC dc = dc_validate(hdc);
    MF_ATTR(DWORD, mf_rec4(mf, MR_EXCLUDECLIPRECT, b, r, t, l))
    return dc ? clip_rect_op(hdc, l, t, r, b, RGN_DIFF) : ERROR;
}

/** @brief OffsetClipRgn. */
int GDIAPI OffsetClipRgn(HDC hdc, int dx, int dy)                  /* GDI.32 */
{
    LPDC dc = dc_validate(hdc);
    MF_ATTR(DWORD, mf_rec2(mf, MR_OFFSETCLIPRGN, dy, dx))
    if (!dc)
        return ERROR;
    if (dc->hClipRgn) {
        rgn_offset(dc->hClipRgn, dc_scale_x(dc, dx), dc_scale_y(dc, dy));
        dc_rao_invalidate(dc);
    }
    return rgn_complexity(dc_rao(dc));
}

/**
 * @brief GetClipBox: the box of the composite clip region, in logical coordinates.
 */
int GDIAPI GetClipBox(HDC hdc, RECT __far *rc)                     /* GDI.77 */
{
    LPDC dc = dc_out(hdc);
    LPRGN r;
    int p[4];
    if (!dc || !rc)
        return ERROR;
    r = dc_rao(dc);
    p[0] = r->box.left - dc->dcOrg.x;
    p[1] = r->box.top - dc->dcOrg.y;
    p[2] = r->box.right - dc->dcOrg.x;
    p[3] = r->box.bottom - dc->dcOrg.y;
    if (!r->n)
        p[0] = p[1] = p[2] = p[3] = 0;
    dc_dp_to_lp(dc, p, 2);
    rc->left = min(p[0], p[2]);
    rc->right = max(p[0], p[2]);
    rc->top = min(p[1], p[3]);
    rc->bottom = max(p[1], p[3]);
    return rgn_complexity(r);
}

/**
 * @brief GetClipRgn: the DC's own clip region, in screen coordinates; USER's DC hook first
 *        (GD8 on 3.1: a CS_OWNDC window moved gets its origin, and the clip region with it,
 *        from the hook GetClipRgn calls).
 */
HRGN GDIAPI GetClipRgn(HDC hdc)                                    /* GDI.173 */
{
    LPDC dc = dc_validate(hdc);
    return dc ? dc->hClipRgn : 0;
}

/**
 * @brief PtVisible.
 * @return 0201h, or 0101h with a clip region selected (US33 pv on 3.1: GetDC(NULL), the
 *         desktop's and a window's DC 0201h whatever their visible regions, 0101h with a
 *         simple or a complex clip region; 0 outside); w16 returned 1
 */
BOOL GDIAPI PtVisible(HDC hdc, int x, int y)                       /* GDI.103 */
{
    LPDC dc = dc_out(hdc);
    int p[2];
    if (!dc)
        return FALSE;
    p[0] = x;
    p[1] = y;
    dc_lp_to_sp(dc, p, 1);
    if (!PtInRegion(dc->hRao, p[0], p[1]))
        return FALSE;
    return dc->hClipRgn ? 0x0101 : 0x0201;
}

/**
 * @brief RectVisible's test for both its exports.
 * @param hdc the DC
 * @param rc  the rectangle, logical
 * @param cs  the caller's code segment (rgn.c, rgn_rect_in)
 * @return 0101h when a part of it is in the composite clip region
 */
static BOOL rect_visible(HDC hdc, const RECT __far *rc, WORD cs)
{
    LPDC dc = dc_out(hdc);
    RECT r;
    if (!dc || !rc)
        return FALSE;
    r = *rc;
    dc_lp_to_sp(dc, (int __far *)&r, 2);
    return rgn_rect_in(rgn_ptr(dc->hRao), &r, cs);
}

/** @brief RectVisible. It and GDI.104 answer alike (GD18, "rectin"). */
BOOL GDIAPI RectVisible(HDC hdc, const RECT __far *rc)             /* GDI.465 */
{
    return rect_visible(hdc, rc, CALLER_CS(rc));
}

/** @brief RectVisible as before 3.1. */
BOOL GDIAPI RectVisibleOld(HDC hdc, const RECT __far *rc)          /* GDI.104 */
{
    return rect_visible(hdc, rc, CALLER_CS(rc));
}

/* ---- the visible region (USER) ---- */

/**
 * @brief SelectVisRgn (USER). @param h the region, copied; 0: left as it is (GD18, "vis")
 */
int GDIAPI SelectVisRgn(HDC hdc, HRGN h)                           /* GDI.105 */
{
    LPDC dc = dc_get(hdc);
    int r;
    if (!dc)
        return ERROR;
    if (!h)                             /* GD18 ("vis"): left as it is */
        return rgn_complexity(rgn_ptr(dc->hVisRgn));
    if (!rgn_ptr(h))
        return ERROR;
    r = rgn_copy(dc->hVisRgn, h);
    dc_rao_invalidate(dc);
    return r;
}

/** @brief InquireVisRgn (USER). */
HRGN GDIAPI InquireVisRgn(HDC hdc)                                 /* GDI.131 */
{
    LPDC dc = dc_get(hdc);
    return dc ? dc->hVisRgn : 0;
}

/**
 * @brief Changes the visible region by a rectangle.
 *
 * It is in the surface's coordinates, as the region is: neither the DC's origin nor its
 * mapping counts (GD18, "vis").
 */
static int vis_rect_op(HDC hdc, int l, int t, int r, int b, int mode)
{
    LPDC dc = dc_get(hdc);
    int res;
    if (!dc)
        return ERROR;
    res = rgn_op_rect(dc->hVisRgn, l, t, r, b, mode);
    dc = dc_get(hdc);
    dc_rao_invalidate(dc);
    return res;
}

/** @brief IntersectVisRect. */
int GDIAPI IntersectVisRect(HDC hdc, int l, int t, int r, int b)   /* GDI.98 */
{
    return vis_rect_op(hdc, l, t, r, b, RGN_AND);
}

/** @brief ExcludeVisRect. */
int GDIAPI ExcludeVisRect(HDC hdc, int l, int t, int r, int b)     /* GDI.73 */
{
    return vis_rect_op(hdc, l, t, r, b, RGN_DIFF);
}

/** @brief OffsetVisRgn. */
int GDIAPI OffsetVisRgn(HDC hdc, int dx, int dy)                   /* GDI.102 */
{
    LPDC dc = dc_get(hdc);
    if (!dc)
        return ERROR;
    rgn_offset(dc->hVisRgn, dx, dy);
    dc_rao_invalidate(dc);
    return rgn_complexity(rgn_ptr(dc->hVisRgn));
}

/**
 * @brief SaveVisRgn: puts a copy of the visible region on a stack kept in the DC (the region
 *        object's hNext field, as the header has one).
 */
HRGN GDIAPI SaveVisRgn(HDC hdc)                                    /* GDI.129 */
{
    LPDC dc = dc_get(hdc);
    HRGN copy;
    LPOBJHDR v, c;
    if (!dc || !dc->hVisRgn)
        return 0;
    copy = rgn_new(0, 0, 0, 0);
    if (!copy)
        return 0;
    dc = dc_get(hdc);
    rgn_copy(copy, dc->hVisRgn);
    v = obj_get(dc->hVisRgn, RGN_MAGIC);
    c = obj_get(copy, RGN_MAGIC);
    if (!v || !c) {
        rgn_free(copy);
        return 0;
    }
    c->hNext = v->hNext;
    v->hNext = copy;
    return copy;
}

/**
 * @brief RestoreVisRgn: takes the top copy again. @return -1 with nothing saved (GD18)
 */
int GDIAPI RestoreVisRgn(HDC hdc)                                  /* GDI.130 */
{
    LPDC dc = dc_get(hdc);
    HRGN top;
    LPOBJHDR v, t;
    int r;
    if (!dc || !dc->hVisRgn)
        return ERROR;
    v = obj_get(dc->hVisRgn, RGN_MAGIC);
    if (!v || (top = v->hNext) == 0)
        return -1;                      /* GD18: nothing saved */
    t = obj_get(top, RGN_MAGIC);
    if (!t) {                           /* robustness: the copy deleted */
        v->hNext = 0;
        return ERROR;
    }
    v->hNext = t->hNext;
    r = rgn_copy(dc->hVisRgn, top);
    rgn_free(top);
    dc_rao_invalidate(dc_get(hdc));
    return r;
}

/* ---- the DC hook (USER; Schulman ch. 8) ---- */

/** @brief SetDCHook (USER). */
BOOL GDIAPI SetDCHook(HDC hdc, FARPROC proc, DWORD data)           /* GDI.190 */
{
    LPDC dc = dc_get(hdc);
    if (!dc)
        return FALSE;
    dc->hook = proc;
    dc->hookData = data;
    return TRUE;
}

/** @brief GetDCHook. @param proc receives the procedure, NULL for not */
DWORD GDIAPI GetDCHook(HDC hdc, FARPROC __far *proc)               /* GDI.191 */
{
    LPDC dc = dc_get(hdc);
    if (!dc)
        return 0;
    if (proc)
        *proc = dc->hook;
    return dc->hookData;
}

/**
 * @brief SetHookFlags: whether the hook is to be called before the visible region is used.
 */
WORD GDIAPI SetHookFlags(HDC hdc, WORD flags)                      /* GDI.192 */
{
    LPDC dc = dc_get(hdc);
    WORD old;
    if (!dc)
        return 0;
    old = dc->hookFlags & DCHF_INVALIDATEVISRGN;
    if (flags & DCHF_INVALIDATEVISRGN)
        dc->hookFlags |= DCHF_INVALIDATEVISRGN;
    else if (flags & DCHF_VALIDATEVISRGN)
        dc->hookFlags &= ~DCHF_INVALIDATEVISRGN;
    return old;
}

/* ---- bounds (3.1 SDK: DCB_RESET 1, DCB_ACCUMULATE 2, DCB_SET 3,
   DCB_ENABLE 4, DCB_DISABLE 8). GD2: USER calls GetBoundsRect(hdc, rc,
   8001h) and got 3 with the rectangle in screen coordinates, or 1 when
   nothing was drawn; 3.1 accumulated for USER's DCs without SetBoundsRect.
   8000h is taken here as "screen coordinates" (UNVERIFIED).

   GD18 ("bounds"): without 8000h a DC accumulates nothing until the
   program asks for it (DCB_ENABLE): GetBoundsRect answers DCB_RESET (1),
   the rectangle left alone, and SetBoundsRect's old state is DCB_RESET |
   DCB_DISABLE (9). So w16 keeps the two apart, USER's and the program's. ---- */

/**
 * @brief Converts a bounding rectangle to the DC's device coordinates, or back.
 *
 * Without 8000h the rectangle is in logical coordinates (3.1 SDK, GetBoundsRect and
 * SetBoundsRect); left <= right and top <= bottom afterwards (the y axis flips in the
 * metric modes). Identity in MM_TEXT at the default origins. UNVERIFIED: 3.1's rounding
 * when the mapping scales.
 */
static void bounds_logical(LPDC dc, RECT __far *rc, int to_dev)
{
    RECT a = *rc;
    if (to_dev)
        dc_lp_to_dp(dc, (int __far *)&a, 2);
    else
        dc_dp_to_lp(dc, (int __far *)&a, 2);
    rc->left = min(a.left, a.right);
    rc->right = max(a.left, a.right);
    rc->top = min(a.top, a.bottom);
    rc->bottom = max(a.top, a.bottom);
}

/** @brief Moves a rectangle by the DC's origin. @param sign 1 to the screen, -1 from
 *         it */
static void shift_rect(LPDC dc, RECT __far *rc, int sign)
{
    rc->left += sign * dc->dcOrg.x;
    rc->right += sign * dc->dcOrg.x;
    rc->top += sign * dc->dcOrg.y;
    rc->bottom += sign * dc->dcOrg.y;
}

/** @brief GetBoundsRect. @param rc receives the bounds, if there are any; NULL for none
 *         @param flags DCB_RESET to reset them, DCB_SCREEN for USER's @return DCB_SET, or
 *         DCB_RESET when they are empty; DCB_SET for NULL (observed: US50), 0 for a bad
 *         DC */
WORD GDIAPI GetBoundsRect(HDC hdc, RECT __far *rc, WORD flags)     /* GDI.194 */
{
    LPDC dc = dc_get(hdc);
    BOOL screen = (flags & DCB_SCREEN) != 0;
    RECT __far *b;
    WORD r;
    if (!hdc)
        return DCB_SET;
    if (!dc)
        return 0;
    b = screen ? &dc->bounds : &dc->appBounds;
    r = bounds_empty(b) ? DCB_RESET : DCB_SET;
    if (r == DCB_SET && rc) {
        *rc = *b;
        if (!screen) {
            shift_rect(dc, rc, -1);
            bounds_logical(dc, rc, 0);
        }
    }
    if (flags & DCB_RESET) {
        mem_set(b, 0, sizeof *b);
        if (!screen)
            dc->boundsFlags |= BF_RESET;
    }
    return r;
}

/** @brief SetBoundsRect. GD2: USER's SetBoundsRect(hdc, NULL, 8003h) returned 8005h
 *         (empty) or 8007h: its 8000h, DCB_ENABLE and DCB_RESET/DCB_SET. @return the state
 *         before; 7 for NULL (observed: US50), 0 for a bad DC */
WORD GDIAPI SetBoundsRect(HDC hdc, const RECT __far *rc, WORD flags) /* GDI.193 */
{
    LPDC dc = dc_get(hdc);
    BOOL screen = (flags & DCB_SCREEN) != 0;
    RECT __far *b;
    RECT t;
    WORD r;
    if (!hdc)
        return DCB_SET | DCB_ENABLE;
    if (!dc)
        return 0;
    b = screen ? &dc->bounds : &dc->appBounds;
    r = bounds_empty(b) ? DCB_RESET : DCB_SET;
    if (screen)
        r |= DCB_SCREEN | DCB_ENABLE;
    else
        r |= (dc->boundsFlags & BF_ON) ? DCB_ENABLE : DCB_DISABLE;
    if (flags & DCB_RESET)
        mem_set(b, 0, sizeof *b);
    if ((flags & DCB_ACCUMULATE) && rc) {
        t = *rc;
        if (!screen) {
            bounds_logical(dc, &t, 1);
            shift_rect(dc, &t, 1);
        }
        if (!bounds_empty(&t))
            bounds_join(b, t.left, t.top, t.right, t.bottom);
    }
    if (screen)
        return r;
    if (flags & DCB_SET)
        dc->boundsFlags |= BF_RESET;
    if (flags & DCB_DISABLE)
        dc->boundsFlags &= ~BF_ON;
    else if (flags & DCB_ENABLE)
        dc->boundsFlags |= BF_ON;
    return r;
}

/* ---- saving state ---- */

/**
 * @brief Copies a DC's state: everything but the device, the physical colours, the clip,
 *        visible and composite regions, the DC origin, the hook, the realized objects and
 *        the save stack. @param bitmap TRUE for the bitmap too
 */
static void state_copy(LPDC dst, LPDC src, int bitmap)
{
    DWORD bk = dst->dm.bkColor, text = dst->dm.TextColor;
    dst->hPen = src->hPen;
    dst->hBrush = src->hBrush;
    dst->hFont = src->hFont;
    dst->hPal = src->hPal;
    dst->dm = src->dm;
    dst->dm.bkColor = bk;
    dst->dm.TextColor = text;
    dst->cur = src->cur;
    dst->wndOrg = src->wndOrg;
    dst->wndExt = src->wndExt;
    dst->vpOrg = src->vpOrg;
    dst->vpExt = src->vpExt;
    dst->mapMode = src->mapMode;
    dst->relAbs = src->relAbs;
    dst->polyFill = src->polyFill;
    dst->stretchMode = src->stretchMode;
    dst->textAlign = src->textAlign;
    dst->brushOrg = src->brushOrg;
    dst->charExtra = src->charExtra;
    dst->mapperFlags = src->mapperFlags;
    dst->raoValid = 0;
    if (bitmap)
        dst->hBitmap = src->hBitmap;
}

/** @brief Gives a DC's clip region other rectangles, saved when the DC's origin was ox,
 *         oy: moved with the origin since (GD8: 3.1's RestoreDC after SetDCOrg). @param x
 *         they, taken; 0: no clip region */
static void clip_take(HDC hdc, XP x, int ox, int oy)
{
    LPDC dc = dc_get(hdc);
    if (!x)
        no_clip(dc);
    else {
        dc = need_clip(hdc);
        if (dc->hClipRgn) {
            rgn_set_data(dc->hClipRgn, x);
            dc = dc_get(hdc);
            if (ox != dc->dcOrg.x || oy != dc->dcOrg.y)
                rgn_offset(dc->hClipRgn, dc->dcOrg.x - ox, dc->dcOrg.y - oy);
        } else
            xfree(x);
    }
    dc_rao_invalidate(dc_get(hdc));
}

/**
 * @brief Makes GetDCState's copy: a DC object (Schulman: the same signature as a DC) with no
 *        device of its own, its clip region a region object.
 */
static HANDLE state_new(HDC hdc)
{
    HANDLE h = obj_alloc(DC_MAGIC, sizeof(DC));
    LPDC s, src;
    HRGN clip = 0;
    if (!h)
        return 0;
    src = dc_get(hdc);
    if (src->hClipRgn) {
        clip = rgn_new(0, 0, 0, 0);
        if (!clip) {
            obj_free(h);
            return 0;
        }
        rgn_copy(clip, dc_get(hdc)->hClipRgn);
    }
    s = dc_get(h);
    src = dc_get(hdc);
    s->flags = DCF_STATE;
    s->dev = src->dev;
    s->lpPDevice = src->lpPDevice;
    state_copy(s, src, 1);
    s->dcOrg = src->dcOrg;              /* the clip region's origin */
    s->hClipRgn = clip;
    return h;
}

/**
 * @brief After a state change: colours and realized objects for the new state. (An object of
 *        the saved state deleted since: the stock one.)
 */
static void state_refresh(HDC hdc)
{
    LPDC dc = dc_get(hdc);
    if (!obj_sel(dc->hPen, PEN_MAGIC))
        dc->hPen = stock[BLACK_PEN];
    if (!obj_sel(dc->hBrush, BRUSH_MAGIC))
        dc->hBrush = stock[WHITE_BRUSH];
    if (!obj_sel(dc->hFont, FONT_MAGIC))
        dc->hFont = stock[SYSTEM_FONT];
    dc_set_device_colors(dc);
    dc_ppen(dc);
    dc = dc_get(hdc);
    dc_pbrush(dc);
    dc = dc_get(hdc);
    if (!(dc->flags & DCF_PRINTER))
        font_realize(dc);
}

/** @brief The objects a DC had before another state came: those deleted
 *         meanwhile go. */
static void state_reap(const HANDLE *old)
{
    int i;
    for (i = 0; i < 3; i++)
        obj_reap(old[i]);
}

/** @brief The DC's pen, brush and font, for state_reap. */
static void state_objects(LPDC dc, HANDLE *old)
{
    old[0] = dc->hPen;
    old[1] = dc->hBrush;
    old[2] = dc->hFont;
}

/** @brief GetDCState (USER). */
HANDLE GDIAPI GetDCState(HDC hdc)                                  /* GDI.179 */
{
    return dc_get(hdc) ? state_new(hdc) : 0;
}

/** @brief SetDCState (USER): gives a DC GetDCState's state again. The brush origin stays
 *         (GD15 on 3.1: Microsoft's USER sets a window DC's brush origin to its corner with
 *         SetBrushOrg right after SetDCOrg, then calls SetDCState, and GetBrushOrg still
 *         gives the corner). */
void GDIAPI SetDCState(HDC hdc, HANDLE hs)                         /* GDI.180 */
{
    LPDC dc = dc_get(hdc), s = dc_get(hs);
    HANDLE was[3];
    XP clip = 0;
    POINT org;
    if (!dc || !s)
        return;
    state_objects(dc, was);
    if (s->hClipRgn)
        clip = rgn_dup_data(s->hClipRgn);
    dc = dc_get(hdc);
    s = dc_get(hs);
    org = dc->brushOrg;
    state_copy(dc, s, 0);
    dc->brushOrg = org;
    clip_take(hdc, clip, s->dcOrg.x, s->dcOrg.y);
    state_refresh(hdc);
    state_reap(was);
}

/** @brief Frees a saved state, off the stack. SaveDC's states are SAVEDDCs in GDI's
 *         heaps, the DC's xSaved the top (3.1 kept DC copies in DGROUP linked through
 *         hNext, Schulman ch. 8; GD4: D0h bytes each, 253 deep). */
static void saved_free(XP x)
{
    XP clip = ((SAVEDDC __far *)xptr(x))->xClip;
    if (clip)
        xfree(clip);
    xfree(x);
}

/** @brief Takes the top state off a DC's stack. @return it, 0 for none */
static XP saved_pop(LPDC dc)
{
    XP x = dc->xSaved;
    if (x) {
        dc->xSaved = ((SAVEDDC __far *)xptr(x))->dc.xSaved;
        dc->saveLevel--;
    }
    return x;
}

/** @brief Frees a DC's whole stack. */
static void drop_saved(LPDC dc)
{
    XP x;
    while ((x = saved_pop(dc)) != 0)
        saved_free(x);
}

/**
 * @brief A DC's state as SaveDC keeps it: its fields and a copy of its clip
 *        region's rectangles.
 * @param hdc the DC
 * @return a SAVEDDC, or 0
 */
XP dc_snapshot(HDC hdc)
{
    LPDC dc = dc_get(hdc);
    SAVEDDC __far *sv;
    XP x, clip = 0;
    if (dc->hClipRgn) {
        clip = rgn_dup_data(dc->hClipRgn);
        if (!clip)
            return 0;
    }
    x = xalloc(sizeof(SAVEDDC));
    if (!x) {
        if (clip)
            xfree(clip);
        return 0;
    }
    dc = dc_get(hdc);
    sv = xptr(x);
    state_copy(&sv->dc, dc, 1);
    sv->dc.dcOrg = dc->dcOrg;           /* the clip region's origin */
    sv->xClip = clip;
    return x;
}

/** @brief Frees what dc_snapshot gave. */
void dc_snapshot_free(XP x)
{
    saved_free(x);
}

/** @brief A copy of a region's rectangles. @return 0 without memory */
static XP dup_rects(XP from)
{
    WORD n = ((LPRGN)xptr(from))->n;
    XP x = xalloc(RGNDATA_SIZE(n));
    if (x) {
        mem_copy(xptr(x), xptr(from), RGNDATA_SIZE(n));
        ((LPRGN)xptr(x))->cap = max(n, 1);
    }
    return x;
}

/**
 * @brief Gives a DC a saved state again; the state itself stays.
 * @param hdc the DC
 * @param x   the SAVEDDC
 */
void dc_apply(HDC hdc, XP x)
{
    LPDC dc = dc_get(hdc);
    SAVEDDC __far *sv = xptr(x);
    HANDLE was[3];
    XP clip = 0;
    state_objects(dc, was);
    if (dc->flags & DCF_MEMORY && sv->dc.hBitmap != dc->hBitmap)
        SelectObject(hdc, sv->dc.hBitmap);
    sv = xptr(x);
    if (sv->xClip)
        clip = dup_rects(sv->xClip);
    dc = dc_get(hdc);
    sv = xptr(x);
    state_copy(dc, &sv->dc, 0);
    clip_take(hdc, clip, sv->dc.dcOrg.x, sv->dc.dcOrg.y);
    state_refresh(hdc);
    state_reap(was);
}

/**
 * @brief Another device for a DC, everything else as in a new one
 *        (ResetDC, print.c).
 * @param hdc the DC, a printer's
 * @param d   the device (its reference becomes the DC's; the old one's is
 *            the caller's to close)
 */
void dc_redevice(HDC hdc, NPDEVICE d)
{
    LPDC dc = dc_get(hdc);
    HANDLE was[3];
    state_objects(dc, was);
    drop_saved(dc);
    phys_free(dc, &dc->xPPen, OBJ_PEN);
    phys_free(dc, &dc->xPBrush, OBJ_BRUSH);
    dc->hPPenOf = dc->hPBrushOf = dc->hFontOf = 0;
    dc->xFont = 0;
    dc_set_dev(dc, d, d->lpPDevice);
    dc->cur.x = dc->cur.y = dc->wndOrg.x = dc->wndOrg.y = dc->vpOrg.x = dc->vpOrg.y = 0;
    dc->brushOrg.x = dc->brushOrg.y = 0;
    dc->textAlign = 0;
    dc->mapperFlags = 0;
    dc->charExtra = 0;
    mem_set(&dc->dm, 0, sizeof dc->dm);
    dc_defaults(dc);
    clip_take(hdc, 0, 0, 0);
    dc = dc_get(hdc);
    rgn_set_rect(dc->hVisRgn, 0, 0, d->info.dpHorzRes, d->info.dpVertRes);
    dc_rao_invalidate(dc);
    state_refresh(hdc);
    state_reap(was);
    font_reap();
}

/** @brief SaveDC. @return the state's number; 1 for a metafile's DC (GD9) */
int GDIAPI SaveDC(HDC hdc)                                         /* GDI.30 */
{
    LPDC dc = dc_get(hdc);
    XP x;
    MF_ATTR(int, mf_rec0(mf, MR_SAVEDC))        /* GD9: 1 */
    if (!dc)
        return 0;
    x = dc_snapshot(hdc);
    if (!x)
        return 0;
    dc = dc_get(hdc);
    ((SAVEDDC __far *)xptr(x))->dc.xSaved = dc->xSaved;
    dc->xSaved = x;
    return ++dc->saveLevel;
}

/**
 * @brief RestoreDC.
 * @param hdc   the DC
 * @param level the state SaveDC gave this number, or, negative, counted
 *              from the last one saved (-1); 0, and one further back than
 *              the first, is the first (GD18, "save")
 * @return FALSE when there is no such state
 */
BOOL GDIAPI RestoreDC(HDC hdc, int level)                          /* GDI.39 */
{
    LPDC dc = dc_get(hdc);
    int have;
    XP x;
    MF_ATTR(BOOL, mf_rec1(mf, MR_RESTOREDC, level))
    if (!dc)
        return FALSE;
    have = dc->saveLevel;
    if (level < 0) {
        if (level < -1 - have)
            return FALSE;
        level += have + 1;
    }
    level = max(level, 1);
    if (level > have)
        return FALSE;
    while ((int)dc->saveLevel > level && (x = saved_pop(dc)) != 0)
        saved_free(x);
    x = saved_pop(dc);
    if (!x)
        return FALSE;
    dc_apply(hdc, x);
    saved_free(x);
    return TRUE;
}

/* ---- tasks: Death/Resurrection (screen switches) and task
   termination (USER) ---- */

/** @brief Death: the display switched to text mode. */
void GDIAPI Death(HDC hdc)                                         /* GDI.121 */
{
    LPDC dc = dc_get(hdc);
    if (dc && dc->dev->fn[DRV_DISABLE])
        ((DRVDISABLE)dc->dev->fn[DRV_DISABLE])(dc->dev->lpPDevice);
}

/** @brief Resurrection: the display switched back. */
void GDIAPI Resurrection(HDC hdc, WORD a, WORD b, WORD c, WORD d, WORD e, WORD f) /* GDI.122 */
{
    LPDC dc = dc_get(hdc);
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
    if (dc)
        ((DRVENABLE)dc->dev->fn[DRV_ENABLE])(dc->dev->lpPDevice, 0, 0, 0, 0);
}

/**
 * @brief GdiTaskTermination (USER). UNVERIFIED: 3.1 frees the task's objects?
 */
void GDIAPI GdiTaskTermination(HTASK t)                            /* GDI.460 */
{
    (void)t;                            
}
