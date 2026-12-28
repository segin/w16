/**
 * @file dc.c
 * @brief Display contexts for windows.
 *
 * USER makes its DCs at boot with CreateDC("DISPLAY") (US1 saw five cache
 * DCs and a screen DC, each made private to USER with MakeObjectPrivate)
 * and gives one out per GetDC/BeginPaint: it selects the window's visible
 * region into it (GDI's SelectVisRgn), sets its origin to the window's
 * client or window corner in screen coordinates (SetDCOrg) and, when the
 * DC is released, resets it to the default state saved at boot
 * (GetDCState/SetDCState). A window of a CS_OWNDC class keeps a DC of its
 * own. ZOI: the cache grows when all its DCs are out. The DCE records are
 * blocks of the object heap (uheap.c; 3.1 has them in DGROUP, 10h bytes
 * for a CS_OWNDC window: US15), reached through DC_() by handle.
 */
#include "user.h"

/** A DC of USER's. */
typedef struct DCE {
    WORD   next;
    HDC    hdc;
    HWND   hwnd;                /* 0: free (or cached window when !DCE_INUSE) */
    WORD   flags;               /* DCE_* */
    HRGN   clip;                /* extra clipping (BeginPaint's update region) */
    HRGN   vis;                 /* cached visible region (private GDI object) */
} DCE;
typedef DCE __far *PDCE;
/** A DCE by its handle; good until the next allocation in the object heap. */
#define DC_(h)  ((PDCE)UH_PTR(&uhObj, (h)))

/** A DCE's flags. */
#define DCE_WINDOW  1           /* GetWindowDC: the whole window */
#define DCE_OWN     2           /* a CS_OWNDC window's */
#define DCE_INUSE   4
#define DCE_CLIPCHILDREN 8
#define DCE_CLASS   0x10        /* with DCE_OWN: a CS_CLASSDC class's (its
                                   hwnd: the window that had it last) */
#define DCE_PARENT  0x20        /* a CS_PARENTDC window's: the parent's
                                   visible region */
#define DCE_DIRTY   0x40        /* cached visrgn is stale */
#define DCE_LOCKOK  0x80        /* GetDCEx's DCX_LOCKWINDOWUPDATE: draws over
                                   the window LockWindowUpdate locked */
/** What a cached visible region depends on. */
#define DCE_MODE_MASK (DCE_WINDOW | DCE_PARENT | DCE_CLIPCHILDREN | DCE_LOCKOK)

/** get_dc's flag for a DC without the children (user.h has the others). */
#define DCX_NOCHILDREN 1
/** GetDCEx's flags (3.1 SDK). */
#define X_WINDOW        0x00000001L
#define X_CACHE         0x00000002L
#define X_CLIPCHILDREN  0x00000008L
#define X_INTERSECTRGN  0x00000080L
#define X_LOCKUPDATE    0x00000400L
#define X_USESTYLE      0x00010000L

/** The DCs the cache has at the start, and keeps. */
#define DCE_KEEP 5

static WORD dces;
/* the driver name GDI gets; a buffer of its own (UNVERIFIED: GDI appears to
   write into it, see ARCHITECTURE.md 10) */
static char szDisplay[16] = "DISPLAY";
HDC hdcScreen, hdcMem, hdcState;
HRGN hrgnTmp1, hrgnTmp2;
static HWND hwndLocked;         /* LockWindowUpdate's */

/* ---- the DCEs ---- */

/** @brief Adds a new DC to the cache. @return its DCE, 0 on failure */
static WORD new_dce(void)
{
    HDC hdc = CreateDC(szDisplay, NULL, NULL, NULL);
    WORD h;
    PDCE d;
    if (!hdc)
        return 0;
    h = uh_alloc(&uhObj, LMEM_FIXED | LMEM_ZEROINIT, sizeof(DCE));
    if (!h) {
        DeleteDC(hdc);
        return 0;
    }
    G_MAKEOBJECTPRIVATE(hdc, TRUE);
    d = DC_(h);
    d->hdc = hdc;
    d->next = dces;
    dces = h;
    return h;
}

/** @brief Makes USER's DCs: user_init. */
void dc_init(void)
{
    int i;
    hdcScreen = CreateDC(szDisplay, NULL, NULL, NULL);
    G_MAKEOBJECTPRIVATE(hdcScreen, TRUE);
    for (i = 0; i < DCE_KEEP; i++)
        new_dce();
    hdcState = G_GETDCSTATE(hdcScreen);
    hdcMem = CreateCompatibleDC(hdcScreen);
    G_MAKEOBJECTPRIVATE(hdcMem, TRUE);
    hrgnTmp1 = CreateRectRgn(0, 0, 0, 0);
    hrgnTmp2 = CreateRectRgn(0, 0, 0, 0);
}

/** @brief Whether two rectangles have a pixel in common. */
static BOOL overlap(const RECT __far *a, const RECT __far *b)
{
    return a->left < b->right && b->left < a->right && a->top < b->bottom && b->top < a->bottom;
}

/** @brief Cuts a rectangle to another. */
static void cut(RECT *r, const RECT __far *to)
{
    r->left = max(r->left, to->left);
    r->top = max(r->top, to->top);
    r->right = min(r->right, to->right);
    r->bottom = min(r->bottom, to->bottom);
}

/** @brief Takes a rectangle out of a region. */
static void take_out(HRGN rgn, const RECT __far *r)
{
    SetRectRgn(hrgnTmp1, r->left, r->top, r->right, r->bottom);
    CombineRgn(rgn, rgn, hrgnTmp1, RGN_DIFF);
}

/**
 * @brief The part of a window that could show: its rectangle cut to its
 *        ancestors' client areas; for a top-level window the desktop's, the
 *        screen (Windows 3.1's USER does: the GDI agent saw its visible regions
 *        end at the screen's edges).
 * @param client TRUE for its client area
 * @param r      receives it
 * @return FALSE for nothing: also inside a minimised window (its children are
 *         hidden with it; IsWindowVisible still says TRUE)
 */
static BOOL visible_box(PWND w, BOOL client, RECT *r)
{
    PWND p = w;
    *r = client ? w->rcClient : w->rcWindow;
    if (!is_visible(w))
        return FALSE;
    while (p->hwndParent) {
        p = PW(p->hwndParent);
        if (p->style & WS_MINIMIZE)
            return FALSE;
        cut(r, &p->rcClient);
    }
    return r->left < r->right && r->top < r->bottom;
}

/**
 * @brief The visible region of a window, in screen coordinates.
 *
 * What visible_box gives, less the siblings above the window (and above each
 * ancestor) where clipping applies, less its children with clipchildren. Only
 * those that reach into the box take a call of GDI's.
 * @param client       TRUE for its client area
 * @param clipchildren TRUE without its children
 * @return the region, the caller's to delete
 */
HRGN visible_rgn(PWND w, BOOL client, BOOL clipchildren)
{
    RECT box, c;
    PWND p, sw;
    HWND s;
    HRGN r;
    if (!visible_box(w, client, &box))
        return CreateRectRgn(0, 0, 0, 0);
    r = CreateRectRgnIndirect(&box);
    if (!r)
        return 0;
    for (p = w; p->hwndParent; p = PW(p->hwndParent)) {
        if ((p->style & WS_CHILD) && !(p->style & WS_CLIPSIBLINGS))
            continue;
        for (s = PW(p->hwndParent)->hwndChild; s && s != HW(p); s = sw->hwndNext) {
            sw = PW(s);
            if ((sw->style & WS_VISIBLE) && overlap(&sw->rcWindow, &box))
                take_out(r, &sw->rcWindow);
        }
    }
    if (!clipchildren || (w->style & WS_MINIMIZE))
        return r;
    for (s = w->hwndChild; s; s = sw->hwndNext) {
        sw = PW(s);
        if (!(sw->style & WS_VISIBLE))
            continue;
        /* a child shows only inside its parent's client area: one
           placed partly outside (w16's Program Manager puts its MDI
           client at -1,-1) must not hide the parent's frame */
        c = sw->rcWindow;
        cut(&c, &w->rcClient);
        if (c.left < c.right && c.top < c.bottom && overlap(&c, &box))
            take_out(r, &c);
    }
    return r;
}

/** @brief Forgets a DCE's visible region. */
static void drop_vis(PDCE d)
{
    if (d->vis)
        delete_private(d->vis);
    d->vis = 0;
}

/** @brief Forgets a DCE's extra clipping. @return TRUE if it had some */
static BOOL drop_clip(PDCE d)
{
    if (!d->clip)
        return FALSE;
    DeleteObject(d->clip);
    d->clip = 0;
    return TRUE;
}

/**
 * @brief The region a DCE's DC may draw in, in screen coordinates.
 * @param w its window
 * @return the region, the caller's to delete
 */
static HRGN dce_region(PDCE d, PWND w)
{
    BOOL window = (d->flags & DCE_WINDOW) != 0;
    BOOL clipch = (d->flags & DCE_CLIPCHILDREN) || (w->style & WS_CLIPCHILDREN);
    /* the window LockWindowUpdate locked, and its children: nothing
       shows (3.1, US54: GetClipBox of its GetDC NULLREGION) */
    if (hwndLocked && !(d->flags & DCE_LOCKOK) &&
        (HW(w) == hwndLocked || IsChild(hwndLocked, HW(w))))
        return CreateRectRgn(0, 0, 0, 0);
    if ((d->flags & DCE_PARENT) && w->hwndParent)
        return visible_rgn(PW(w->hwndParent), TRUE, FALSE);
    /* the desktop's window DC (GetDC(NULL), GetWindowDC of the desktop or
       of NULL, GetDCEx(desktop, DCX_WINDOW)) is the whole screen, the
       top-level windows too: a simple region, and GetPixel reads what
       they show (US33 gdc on 3.1; GetDC of the desktop window itself
       leaves them out, and so does the desktop's own painting) */
    if (window && w == PW(hwndDesktop))
        clipch = (d->flags & DCE_CLIPCHILDREN) != 0;
    return visible_rgn(w, !window, clipch);
}

/**
 * @brief Makes a DCE's DC the window's: its visible region, its origin.
 *
 * The brush origin at the same corner, as Microsoft's USER sets it (SetBrushOrg
 * right after SetDCOrg, seen in w16's import trace; GD15: GetBrushOrg of a
 * window's DC is its corner, so patterns start at the window's corner, not the
 * screen's).
 */
static void setup_dc(PDCE d, PWND w)
{
    const RECT __far *r = d->flags & DCE_WINDOW ? &w->rcWindow : &w->rcClient;
    if (!d->vis || (d->flags & DCE_DIRTY)) {
        drop_vis(d);
        d->vis = dce_region(d, w);
        if (d->vis)
            G_MAKEOBJECTPRIVATE(d->vis, TRUE);
        d->flags &= ~DCE_DIRTY;
    }
    if (d->clip && d->vis) {
        CombineRgn(hrgnTmp2, d->vis, d->clip, RGN_AND);
        G_SELECTVISRGN(d->hdc, hrgnTmp2);
    } else if (d->vis)
        G_SELECTVISRGN(d->hdc, d->vis);
    G_SETDCORG(d->hdc, r->left, r->top);
    SetBrushOrg(d->hdc, r->left, r->top);
}

/* ---- a DC given out ---- */

/**
 * @brief The DC of a CS_CLASSDC class: one for all its windows, set up for the
 *        one asking, its state kept between them.
 *
 * US29 dc on 3.1: two windows' GetDCs give the same DC, a mode set for one is
 * there for the other, its origin the asking window's; not the cache's, and
 * GetWindowDC gives a cache DC. w16 gave cache DCs (USER audit, item 14).
 * @return its DCE, 0 on failure
 */
static WORD class_dce(HWND h, PWND w)
{
    WORD dh = ((PCLS)w->cls)->hdce;
    if (!dh) {
        dh = new_dce();
        if (!dh)
            return 0;
        ((PCLS)w->cls)->hdce = dh;
        DC_(dh)->flags = DCE_OWN | DCE_CLASS | DCE_DIRTY;
    }
    if (DC_(dh)->hwnd != h) {
        DC_(dh)->hwnd = h;
        DC_(dh)->flags |= DCE_DIRTY;
    }
    return dh;
}

/** @brief The DC of a CS_OWNDC class's window, made when first asked for.
 *         @return its DCE, 0 on failure */
static WORD own_dce(HWND h)
{
    WORD dh;
    for (dh = dces; dh; dh = DC_(dh)->next)
        if ((DC_(dh)->flags & DCE_OWN) && DC_(dh)->hwnd == h)
            return dh;
    dh = new_dce();
    if (dh) {
        DC_(dh)->flags = DCE_OWN | DCE_DIRTY;
        DC_(dh)->hwnd = h;
    }
    return dh;
}

/**
 * @brief A free DC of the cache: the one the window had last, with its visible
 *        region, else an empty one, else any, else a new one.
 * @param mode DCE_MODE_MASK's flags
 * @return its DCE, 0 on failure
 */
static WORD cache_dce(HWND h, WORD mode)
{
    WORD dh, empty = 0, any = 0;
    PDCE d;
    for (dh = dces; dh; dh = d->next) {
        d = DC_(dh);
        if (d->flags & (DCE_INUSE | DCE_OWN))
            continue;
        if (d->hwnd == h && (d->flags & (DCE_MODE_MASK | DCE_DIRTY)) == mode) {
            d->flags = mode | DCE_INUSE;
            return dh;
        }
        if (!d->hwnd && !empty)
            empty = dh;
        if (!any)
            any = dh;
    }
    dh = empty ? empty : any ? any : new_dce();
    if (!dh)
        return 0;
    d = DC_(dh);
    drop_vis(d);
    d->flags = mode | DCE_INUSE | DCE_DIRTY;
    d->hwnd = h;
    return dh;
}

/**
 * @brief Gives out a DC for a window.
 *
 * CS_PARENTDC: a cache DC clipped to the parent's client area, its origin the
 * child's (US29 dc on 3.1: GetClipBox -10 -10 388 269 for a child at 10,10 of a
 * 398 x 279 client area). The system controls' classes have it too, and 3.1's
 * GetDC gives them the parent's area as well (US32: a dialog's list box, -18
 * -16 245 114, the dialog's client area); USER's own drawing in them asks for
 * the control's area (DCX_OWNCLIENT: ctl_dc), as a superclass of them, of the
 * application's module, took the parent's and drew outside itself. BeginPaint
 * clips to the update region, inside the window either way.
 * @param h      the window; 0 for the screen
 * @param window TRUE for the whole window, not its client area
 * @param clip   a region to clip to besides, copied; or 0
 * @param flags  DCX_NOCHILDREN, DCX_OWNCLIENT, DCX_LOCKOK
 * @return the DC, 0 on failure
 */
HDC get_dc(HWND h, BOOL window, HRGN clip, WORD flags)
{
    PWND w = h ? valid_wnd(h) : PW(hwndDesktop);
    BOOL nochildren = (flags & DCX_NOCHILDREN) != 0;
    WORD dh, mode;
    UINT style;
    PDCE d;
    if (!w)
        return 0;
    if (!h) {
        h = hwndDesktop;
        window = TRUE;          /* the screen (dce_region) */
    }
    style = ((PCLS)w->cls)->style;
    if (!window && (style & (CS_OWNDC | CS_CLASSDC))) {
        dh = style & CS_OWNDC ? own_dce(h) : class_dce(h, w);
        if (dh && nochildren && !(DC_(dh)->flags & DCE_CLIPCHILDREN))
            DC_(dh)->flags |= DCE_CLIPCHILDREN | DCE_DIRTY;
    } else {
        mode = window ? DCE_WINDOW : 0;
        if ((style & CS_PARENTDC) && !(flags & DCX_OWNCLIENT) && !window &&
            (w->style & WS_CHILD) && w->hwndParent)
            mode |= DCE_PARENT;
        if (nochildren)
            mode |= DCE_CLIPCHILDREN;
        if (flags & DCX_LOCKOK)
            mode |= DCE_LOCKOK;
        dh = cache_dce(h, mode);
    }
    if (!dh)
        return 0;
    d = DC_(dh);                /* (nothing below allocates in the object heap) */
    drop_clip(d);
    if (clip) {
        d->clip = CreateRectRgn(0, 0, 0, 0);
        CombineRgn(d->clip, clip, 0, RGN_COPY);
    }
    setup_dc(d, w);
    return d->hdc;
}

/** @brief The DCE of a DC, 0 for one that is not USER's. */
static WORD dce_of(HDC hdc)
{
    WORD dh = dces;
    while (dh && DC_(dh)->hdc != hdc)
        dh = DC_(dh)->next;
    return dh;
}

/**
 * @brief Takes a DC back. One from the cache is reset, and keeps its window and
 *        visible region for the next get_dc; an own one stays the window's.
 * @param h not used
 * @return 1; 0 for a DC that is not USER's
 */
int release_dc(HWND h, HDC hdc)
{
    WORD dh = dce_of(hdc);
    PDCE d = DC_(dh);
    BOOL clipped;
    (void)h;
    if (!dh)
        return 0;
    clipped = drop_clip(d);
    if (!(d->flags & DCE_OWN)) {
        G_SETDCSTATE(hdc, hdcState);
        d->flags &= ~DCE_INUSE;
        return 1;
    }
    /* an own DC kept by its window is no longer cut to BeginPaint's
       region (3.1, US54: GetClipBox after EndPaint the whole client
       area; w16 left it at the update region: USER audit, H11) */
    if (clipped && d->vis && !(d->flags & DCE_DIRTY))
        G_SELECTVISRGN(hdc, d->vis);
    else if (clipped && d->hwnd && valid_wnd(d->hwnd))
        setup_dc(d, PW(d->hwnd));
    if (d->flags & DCE_CLIPCHILDREN)
        d->flags = (d->flags & ~DCE_CLIPCHILDREN) | DCE_DIRTY;
    return 1;
}

/**
 * @brief Windows changed: all visible regions are made again when next asked for.
 */
void invalidate_dce_cache(void)
{
    WORD dh;
    for (dh = dces; dh; dh = DC_(dh)->next)
        DC_(dh)->flags |= DCE_DIRTY;
}

/** @brief Puts a DCE back into the cache as new: no window, no regions. */
static void reset_dce(PDCE d)
{
    drop_vis(d);
    drop_clip(d);
    G_SETDCSTATE(d->hdc, hdcState);
    d->hwnd = 0;
    d->flags = 0;
}

/**
 * @brief Gives an own DC back (its window's or its class's): it joins the cache
 *        while the cache has fewer than its first five DCs free, else it is
 *        deleted.
 *
 * Every CS_OWNDC window's DC used to join the cache for good: Write's (one each
 * run) grew it by a DC and the DC's regions in GDI's heap each time
 * (tests/vmtasksoak.sh: five more GDI objects a run), where Windows 3.1 frees a
 * window's own DC with the window.
 */
static void own_dce_gone(WORD dh)
{
    PDCE d = DC_(dh);
    WORD k, spare = 0, __far *link;
    for (k = dces; k; k = DC_(k)->next)
        if (k != dh && !(DC_(k)->flags & (DCE_OWN | DCE_INUSE)))
            spare++;
    if (spare < DCE_KEEP) {
        reset_dce(d);
        return;
    }
    drop_vis(d);
    drop_clip(d);
    for (link = &dces; *link != dh; link = &DC_(*link)->next)
        ;
    *link = d->next;
    G_MAKEOBJECTPRIVATE(d->hdc, FALSE);
    DeleteDC(d->hdc);
    uh_free(&uhObj, dh);
}

/** @brief A window goes: its own DC with it, and a cache DC out for it (GetDC
 *         not released) back to the cache. */
void free_window_dcs(HWND h)
{
    WORD dh, next;
    PDCE d;
    if (h == hwndLocked)
        hwndLocked = 0;         /* the lock goes with the window */
    for (dh = dces; dh; dh = next) {
        d = DC_(dh);
        next = d->next;
        d->flags |= DCE_DIRTY;
        if (d->hwnd != h)
            continue;
        if (d->flags & DCE_CLASS) {     /* it stays the class's, with its state */
            drop_vis(d);
            d->hwnd = 0;
        } else if (d->flags & DCE_OWN)
            own_dce_gone(dh);
        else
            reset_dce(d);
    }
}

/** @brief A CS_CLASSDC class goes: its DC with it (own_dce_gone). */
void free_class_dc(PCLS c)
{
    WORD dh = c->hdce;
    c->hdce = 0;
    if (dh)
        own_dce_gone(dh);
}

/** @brief The window a DC was given out for, 0 for any other DC (a memory DC,
 *         CreateDC's). */
HWND dc_window(HDC hdc)
{
    WORD dh = dce_of(hdc);
    PDCE d = DC_(dh);
    if (!dh || !(d->flags & (DCE_INUSE | DCE_OWN)) || !d->hwnd || !valid_wnd(d->hwnd))
        return 0;
    return d->hwnd;
}

/**
 * @brief Whether the display is a palette device (RC_PALETTE: SVGA.DRV at 256
 *        colours).
 */
BOOL palette_device(void)
{
    static int pd = -1;
    if (pd < 0 && hdcScreen)
        pd = (GetDeviceCaps(hdcScreen, RASTERCAPS) & RC_PALETTE) != 0;
    return pd > 0;
}

/** @brief Windows moved: DCs out for them see the new place. */
void refresh_dcs(void)
{
    PDCE d;
    WORD dh;
    for (dh = dces; dh; dh = d->next) {
        d = DC_(dh);
        d->flags |= DCE_DIRTY;
        if (d->hwnd && valid_wnd(d->hwnd) && (d->flags & (DCE_INUSE | DCE_OWN)))
            setup_dc(d, PW(d->hwnd));
    }
}

/** @brief USER.66. @param h the window, 0 for the screen */
HDC WINAPI GetDC(HWND h)
{
    return get_dc(h, FALSE, 0, 0);
}

/** @brief USER.67. */
HDC WINAPI GetWindowDC(HWND h)
{
    return get_dc(h, TRUE, 0, 0);
}

/** @brief USER.68. @return 0 for a DC that is not USER's */
int WINAPI ReleaseDC(HWND h, HDC hdc)
{
    return release_dc(h, hdc);
}

/**
 * @brief USER.359, GetDCEx.
 *
 * With neither DCX_CACHE nor DCX_USESTYLE: only a window's own or its class's
 * DC (3.1, US54: NULL for a plain window). DCX_LOCKWINDOWUPDATE: through
 * LockWindowUpdate's lock (3.1, US54: SIMPLEREGION where GetDC's is
 * NULLREGION). (w16 took DCX_CACHE for DCX_CLIPCHILDREN: US33 gdc.)
 * @return the DC; 0 for no window and no flags (US50; UNVERIFIED with flags)
 */
HDC WINAPI U_GETDCEX(HWND h, HRGN clip, DWORD flags)
{
    PWND w = h ? valid_wnd(h) : PW(hwndDesktop);
    WORD f = 0;
    if (!w || (!h && !flags))
        return 0;
    if (!(flags & (X_CACHE | X_USESTYLE)) && !(((PCLS)w->cls)->style & (CS_OWNDC | CS_CLASSDC)))
        return 0;
    if (flags & X_CLIPCHILDREN)
        f |= DCX_NOCHILDREN;
    if (flags & X_LOCKUPDATE)
        f |= DCX_LOCKOK;
    return get_dc(h, (flags & X_WINDOW) != 0, (flags & X_INTERSECTRGN) ? clip : 0, f);
}

/**
 * @brief USER.294.
 *
 * One window at a time; its DCs and its children's show nothing while it is locked
 * (dce_region), and it is invalidated whole when unlocked, for what it could not
 * draw meanwhile (3.1, US54: a second lock, of it or of another window, FALSE;
 * GetClipBox NULLREGION).
 * @param h the window, 0 to unlock
 */
BOOL WINAPI LockWindowUpdate(HWND h)
{
    HWND was = hwndLocked;
    /* locked already; nothing to unlock (observed, US50) */
    if (h ? was || !valid_wnd(h) : !was)
        return FALSE;
    hwndLocked = h;
    invalidate_dce_cache();
    if (!h && valid_wnd(was))
        RedrawWindow(was, NULL, 0, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    return TRUE;
}
