/**
 * @file savebits.c
 * @brief CS_SAVEBITS: the screen under a window of such a class (USER's menus,
 *        #32768) is kept while it shows and put back when it goes, instead of
 *        the windows under it painting again.
 *
 * 3.1 SDK: CS_SAVEBITS "saves the portion of the screen image obscured by
 * a window"; when the window is removed the image is restored, and the
 * windows under it get no WM_PAINT. Observed on 3.1: Windows Write's ruler
 * kept its highlighted buttons after File > Exit (the File menu had been
 * over the ruler); on w16, which repainted under the menu, Write's ruler
 * painted its buttons plain (its WM_PAINT does not redraw the highlight).
 *
 * The saved image is dropped (and the area painted as before) when
 * anything under it is invalidated meanwhile, or the window moves. Any
 * number of windows can have one (the list grows). UNVERIFIED: whether
 * 3.1 also drops it on drawing under the window that invalidates nothing
 * (w16 does not see such drawing); the caret, which blinks under menus,
 * is left out of the image and shown again after it if on.
 */
#include "user.h"

/** How many images the list first has room for; it doubles. */
#define FIRST_CAP 4
/** A window's hrgnUpdate for the whole window. */
#define WHOLE_WINDOW 1

BOOL caret_screen_rect(RECT *r);        /* misc.c */
void caret_toggle(void);
void caret_invert_in(const RECT *screen);

/** A kept image. */
typedef struct {
    HWND    h;                  /* the window over it */
    RECT    rc;                 /* its place, screen coordinates */
    HBITMAP bm;
} SAVED;

static SAVED __near *saved;
static WORD nsaved, capsaved;

/* ---- the list ---- */

/** @brief Drops an image; the last one takes its place. */
static void drop(WORD i)
{
    delete_private(saved[i].bm);
    saved[i] = saved[--nsaved];
}

/** @brief A window's image. @return its place in the list, -1 for none */
static int find(HWND h)
{
    WORD i;
    for (i = 0; i < nsaved; i++)
        if (saved[i].h == h)
            return i;
    return -1;
}

/** @brief Makes room for one more image. @return FALSE if there is no memory */
static BOOL make_room(void)
{
    WORD cap = capsaved ? capsaved * 2 : FIRST_CAP;
    SAVED __near *n;
    if (nsaved < capsaved)
        return TRUE;
    n = saved ? (SAVED __near *)LocalReAlloc((HLOCAL)saved, cap * sizeof(SAVED), LMEM_MOVEABLE)
              : (SAVED __near *)LocalAlloc(LMEM_FIXED, cap * sizeof(SAVED));
    if (!n)
        return FALSE;
    saved = n;
    capsaved = cap;
    return TRUE;
}

/** @brief Drops a window's image, if it has one. */
void savebits_forget(HWND h)
{
    int i = find(h);
    if (i >= 0)
        drop((WORD)i);
}

/**
 * @brief Drops every image: the screen came back after a switch to a DOS
 *        program (EnableOEMLayer), what was saved is no longer what the screen
 *        showed, and everything paints again.
 */
void savebits_forget_all(void)
{
    while (nsaved)
        drop(nsaved - 1);
}

/* ---- keeping and putting back ---- */

/** @brief The part of a rectangle that is on the screen. @return FALSE for
 *         none */
static BOOL on_screen(RECT *part, const RECT __far *r)
{
    RECT scr;
    SetRect(&scr, 0, 0, sysmet[SM_CXSCREEN], sysmet[SM_CYSCREEN]);
    return IntersectRect(part, r, &scr);
}

/** @brief Whether the caret is on the screen within rc. */
static BOOL caret_in(const RECT *rc)
{
    RECT r;
    return caret_screen_rect(&r) && IntersectRect(&r, &r, rc);
}

/**
 * @brief Whether visible windows still have to paint some of a place.
 * @param s  the first of them; its later siblings and all their children count
 * @param rc the place, screen coordinates
 */
static BOOL pending(HWND s, const RECT *rc)
{
    RECT box;
    PWND w;
    for (; s; s = w->hwndNext) {
        w = PW(s);
        if (!(w->style & WS_VISIBLE))
            continue;
        if ((WORD)w->hrgnUpdate == WHOLE_WINDOW) {
            if (IntersectRect(&box, &w->rcWindow, rc))
                return TRUE;
        } else if (w->hrgnUpdate && RectInRegion(w->hrgnUpdate, rc))
            return TRUE;
        if (w->hwndChild && pending(w->hwndChild, rc))
            return TRUE;
    }
    return FALSE;
}

/** @brief Copies a place of the screen, without the caret. @param rc it
 *         @return the image, 0 on failure */
static HBITMAP grab(const RECT *rc)
{
    int cx = rc->right - rc->left, cy = rc->bottom - rc->top;
    HBITMAP bm = CreateCompatibleBitmap(hdcScreen, cx, cy), old;
    HDC mem;
    BOOL caret;
    if (!bm)
        return 0;
    mem = CreateCompatibleDC(hdcScreen);
    if (!mem) {
        DeleteObject(bm);
        return 0;
    }
    old = (HBITMAP)SelectObject(mem, bm);
    caret = caret_in(rc);
    if (caret)
        caret_toggle();
    BitBlt(mem, 0, 0, cx, cy, hdcScreen, rc->left, rc->top, SRCCOPY);
    if (caret)
        caret_toggle();
    SelectObject(mem, old);
    DeleteDC(mem);
    return bm;
}

/**
 * @brief Keeps the screen under a window that is about to show at its
 *        rcWindow.
 *
 * Not over a place a window under it has yet to paint: the image would be
 * stale, and the paint, which then comes while this window covers the place,
 * validates it (Program Manager's error box over the place its Run dialog had
 * just left: the Run dialog came back over the box's stale image, and its own
 * image, put back when it closed, showed the old dialog).
 * @param h the window
 */
void savebits_show(HWND h)
{
    PWND w = valid_wnd(h);
    HBITMAP bm;
    RECT rc;
    if (!w)
        return;
    savebits_forget(h);
    if (!on_screen(&rc, &w->rcWindow) || pending(w->hwndNext, &rc) || !make_room())
        return;
    bm = grab(&rc);
    if (!bm)
        return;
    G_MAKEOBJECTPRIVATE(bm, TRUE);
    saved[nsaved].h = h;
    saved[nsaved].rc = rc;
    saved[nsaved].bm = bm;
    nsaved++;
}

/** @brief The part of a place that no top-level window above h covers.
 *         @return a region, the caller's to delete */
static HRGN uncovered(HWND h, const RECT *rc)
{
    HRGN rgn = CreateRectRgnIndirect(rc), t;
    HWND s;
    RECT both;
    for (s = PW(hwndDesktop)->hwndChild; s && s != h; s = PW(s)->hwndNext)
        if ((PW(s)->style & WS_VISIBLE) && IntersectRect(&both, &PW(s)->rcWindow, rc)) {
            t = CreateRectRgnIndirect(&both);
            CombineRgn(rgn, rgn, t, RGN_DIFF);
            DeleteObject(t);
        }
    return rgn;
}

/**
 * @brief Puts a window's image back where no other window now shows. The
 *        window has just been hidden.
 * @param h      the window
 * @param oldwin where it was
 * @return FALSE if nothing was kept (the caller invalidates)
 */
BOOL savebits_restore(HWND h, const RECT *oldwin)
{
    int i = find(h);
    HBITMAP old;
    HRGN vis;
    HDC mem;
    RECT rc;
    if (i < 0)
        return FALSE;
    on_screen(&rc, oldwin);
    mem = EqualRect(&rc, &saved[i].rc) ? CreateCompatibleDC(hdcScreen) : 0;
    if (!mem) {
        drop((WORD)i);
        return FALSE;
    }
    vis = uncovered(h, &rc);
    old = (HBITMAP)SelectObject(mem, saved[i].bm);
    SelectClipRgn(hdcScreen, vis);
    BitBlt(hdcScreen, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
           mem, 0, 0, SRCCOPY);
    SelectClipRgn(hdcScreen, 0);
    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteObject(vis);
    drop((WORD)i);
    /* the caret, if on, again over the image (which has none) */
    if (caret_in(&rc))
        caret_invert_in(&rc);
    return TRUE;
}

/* ---- stale images ---- */

/** @brief Whether top-level window a is above top-level window b. */
static BOOL above(HWND a, HWND b)
{
    HWND s;
    for (s = PW(hwndDesktop)->hwndChild; s; s = PW(s)->hwndNext) {
        if (s == b)
            return FALSE;
        if (s == a)
            return TRUE;
    }
    return FALSE;
}

/**
 * @brief Drops the images an invalidated region makes stale.
 *
 * What is invalidated in the window over an image, its children and the
 * windows above it (a cascading menu over a menu) does not count.
 * @param by  the window it is invalidated in
 * @param rgn the region, screen coordinates; 0 for everything
 */
void savebits_invalidated(HWND by, HRGN rgn)
{
    HWND top = by, h;
    WORD i;
    if (!nsaved)
        return;
    while (top && top != hwndDesktop && PW(top)->hwndParent != hwndDesktop)
        top = PW(top)->hwndParent;
    /* from the end: drop puts the last one in a dropped one's place */
    for (i = nsaved; i-- > 0; ) {
        h = saved[i].h;
        if (by == h || IsChild(h, by) || (top != hwndDesktop && above(top, h)))
            continue;
        if (!rgn || RectInRegion(rgn, &saved[i].rc))
            drop(i);
    }
}
