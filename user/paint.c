/**
 * @file paint.c
 * @brief Update regions, WM_PAINT, BeginPaint and EndPaint, scrolling.
 *
 * A window's update region (WND.hrgnUpdate) is kept in screen coordinates
 * and covers the whole window, so it also says when the frame needs
 * painting (WF_UPDATENC). A window with something to paint counts once in
 * its queue's paint count, which makes GetMessage produce WM_PAINT when it
 * has nothing else (Pietrek, Windows Internals, ch. 7).
 */
#include "user.h"

/** Which children add_update goes on to: none, all, or as KIDS_ALL, but not
 *  past a WS_CLIPCHILDREN window (3.1, US56: InvalidateRect, and RedrawWindow
 *  without RDW_ALLCHILDREN). */
#define KIDS_NONE  0
#define KIDS_ALL   1
#define KIDS_PLAIN 2
/** WM_SYNCPAINT's wParam (Schulman, Undocumented Windows ch. 4). */
#define SYNC_FLAGS 0x17
/** fErase when WM_ERASEBKGND answered 0 (3.1, US47). */
#define NOT_ERASED 4
/** A region's coordinates that are as good as endless. */
#define FAR_OFF    16384

/** SetWindowPos's region for the windows it touches (pos.c): upd_skip's
 *  tree is left out, and upd_partial keeps a region, not "the whole
 *  window", whatever it covers; upd_clip's children each keep their own
 *  places, upd_noclip's do not (clips_kids). */
HWND upd_skip, upd_partial, upd_clip, upd_noclip;

HWND caret_window(void);        /* misc.c */
void refresh_dcs(void);         /* dc.c */

/* ---- small things ---- */

/** @brief Makes a region a rectangle's. */
static void set_rgn(HRGN rgn, const RECT __far *r)
{
    SetRectRgn(rgn, r->left, r->top, r->right, r->bottom);
}

/** @brief A copy of a region, the caller's to delete. */
static HRGN copy_rgn(HRGN rgn)
{
    HRGN r = CreateRectRgn(0, 0, 0, 0);
    CombineRgn(r, rgn, 0, RGN_COPY);
    return r;
}

/** @brief Whether two rectangles have a pixel in common. */
static BOOL overlap(const RECT __far *a, const RECT __far *b)
{
    return a->left < b->right && b->left < a->right && a->top < b->bottom && b->top < a->bottom;
}

/** @brief Whether a window shows its class's icon. */
static BOOL shows_icon(PWND w)
{
    return (w->style & WS_MINIMIZE) && ((PCLS)w->cls)->hIcon;
}

/** @brief A DC for painting a window's client area. USER's own controls paint
 *         in their own area, as they did before GetDC gave them their parent's
 *         (CS_PARENTDC, dc.c). @param clip a region to clip to */
static HDC paint_dc(PWND w, HRGN clip)
{
    return get_dc(HW(w), FALSE, clip, ((PCLS)w->cls)->hModule == hModUser ? DCX_OWNCLIENT : 0);
}

/** @brief The part of a window's update region in its client area. @return a
 *         region, the caller's to delete */
static HRGN client_update(PWND w)
{
    HRGN r = CreateRectRgnIndirect(&w->rcClient);
    CombineRgn(r, r, w->hrgnUpdate, RGN_AND);
    return r;
}

/** @brief Whether some of a window's client area is invalid; hrgnTmp1 is then
 *         that part. */
static BOOL client_invalid(PWND w)
{
    set_rgn(hrgnTmp1, &w->rcClient);
    return CombineRgn(hrgnTmp1, hrgnTmp1, w->hrgnUpdate, RGN_AND) != NULLREGION;
}

/* ---- the paint count ---- */

/** @brief Counts a window in its queue's paint count. */
static void need_paint(PWND w)
{
    if (!(w->flags & WF_INPAINT)) {
        w->flags |= WF_INPAINT;
        inc_paint(w->hq);
    }
}

/** @brief Takes a window out of its queue's paint count. */
static void no_paint(PWND w)
{
    if (w->flags & WF_INPAINT) {
        w->flags &= ~WF_INPAINT;
        dec_paint(w->hq);
    }
}

/* ---- update regions ---- */

/**
 * @brief Whether a window's children each keep their own places: upd_clip, or one
 *        with WS_CLIPCHILDREN whose visible children all have WS_CLIPSIBLINGS
 *        (an MDI client).
 *
 * Its own region leaves out what they cover, and each child's what the siblings
 * above it cover (3.1, US46: an MDI client shown again over its maximised child,
 * only that child painted; US47: with children without WS_CLIPSIBLINGS a
 * WS_CLIPCHILDREN parent keeps the region under them, WM_ERASEBKGND with an empty
 * clip box).
 */
static BOOL clips_kids(PWND w)
{
    HWND c;
    if (HW(w) == upd_clip)
        return TRUE;
    if (HW(w) == upd_noclip)
        return FALSE;
    /* (a minimised window's children are not shown: they take nothing of
       its icon. Photoshop 4.0.1's frame, WS_CLIPCHILDREN with its MDI
       client still marked visible over the whole icon, was left no
       update region: never painted, its icon showed the MDI client's
       white from before) */
    if (!w->hwndParent || !(w->style & WS_CLIPCHILDREN) || !w->hwndChild || (w->style & WS_MINIMIZE))
        return FALSE;
    for (c = w->hwndChild; c; c = PW(c)->hwndNext)
        if ((PW(c)->style & (WS_VISIBLE | WS_CLIPSIBLINGS)) == WS_VISIBLE)
            return FALSE;
    return TRUE;
}

/** @brief Paints the desktop now: it has no task. @param r where */
static void paint_desktop(HRGN r)
{
    HDC hdc = get_dc(hwndDesktop, FALSE, r, 0);
    call_wnd(PW(hwndDesktop), hwndDesktop, WM_ERASEBKGND, (WPARAM)hdc, 0);
    release_dc(hwndDesktop, hdc);
}

/** @brief Takes a window's visible children out of a region, and what of it is
 *         in the window. */
static void leave_out_kids(PWND w, HRGN rgn, HRGN inwin)
{
    PWND cw;
    HWND c;
    for (c = w->hwndChild; c; c = cw->hwndNext) {
        cw = PW(c);
        if (!(cw->style & WS_VISIBLE))
            continue;
        set_rgn(hrgnTmp1, &cw->rcWindow);
        CombineRgn(rgn, rgn, hrgnTmp1, RGN_DIFF);
        CombineRgn(inwin, inwin, hrgnTmp1, RGN_DIFF);
    }
}

/** @brief Whether a region leaves no part of a window out that shows in its
 *         parent (3.1, US47: children partly outside a window sized
 *         smaller). */
static BOOL covers(PWND w, HRGN rgn)
{
    PWND parent = PW(w->hwndParent);
    RECT r = w->rcWindow;
    if (parent->hwndParent)
        IntersectRect(&r, &r, &parent->rcClient);
    set_rgn(hrgnTmp1, &r);
    return CombineRgn(hrgnTmp1, hrgnTmp1, rgn, RGN_DIFF) == NULLREGION;
}

/**
 * @brief Adds to a window's own update region (add_update).
 * @param rgn   the region
 * @param inwin what of it is in the window; changed
 * @param clip  whether what its children cover is theirs
 */
static void add_own(PWND w, HRGN rgn, HRGN inwin, BOOL erase, BOOL clip)
{
    HRGN own = clip ? copy_rgn(rgn) : rgn;
    BOOL all;
    RECT box;
    if (clip) {
        leave_out_kids(w, own, inwin);
        if (GetRgnBox(inwin, &box) == NULLREGION) {
            DeleteObject(own);
            return;
        }
    }
    all = HW(w) != upd_partial && covers(w, own);
    if (!w->hrgnUpdate) {
        w->hrgnUpdate = CreateRectRgn(0, 0, 0, 0);
        G_MAKEOBJECTPRIVATE(w->hrgnUpdate, TRUE);
        w->flags &= ~WF_UPDATEALL;
    }
    if (all)
        w->flags |= WF_UPDATEALL;
    CombineRgn(w->hrgnUpdate, w->hrgnUpdate, own, RGN_OR);
    if (clip)
        DeleteObject(own);
    /* the frame too, when the region reaches it */
    set_rgn(hrgnTmp1, &w->rcClient);
    if ((all && !EqualRect(&w->rcWindow, &w->rcClient)) ||
        CombineRgn(hrgnTmp1, inwin, hrgnTmp1, RGN_DIFF) != NULLREGION)
        w->flags |= WF_UPDATENC;
    if (erase)
        w->flags = (w->flags | WF_ERASEBKGND) & ~WF_ERASEFAILED;
    need_paint(w);
}

static void add_update(PWND w, HRGN rgn, BOOL erase, int children);

/**
 * @brief Adds a region to the update regions of a window's children: what of it
 *        is in the client area and not under a sibling that hides it.
 * @param clip whether the children each keep their own places
 */
static void add_kids(PWND w, HRGN rgn, int children, BOOL clip)
{
    HRGN left = CreateRectRgnIndirect(&w->rcClient);
    BOOL top = !w->hwndParent;
    PWND cw;
    HWND c, next;
    RECT box;
    CombineRgn(left, left, rgn, RGN_AND);
    for (c = w->hwndChild; c && GetRgnBox(left, &box) != NULLREGION; c = next) {
        cw = PW(c);
        next = cw->hwndNext;
        if (!(cw->style & WS_VISIBLE) || !overlap(&cw->rcWindow, &box))
            continue;
        set_rgn(hrgnTmp2, &cw->rcWindow);
        if (c != upd_skip && CombineRgn(hrgnTmp2, hrgnTmp2, left, RGN_AND) != NULLREGION)
            add_update(cw, left, TRUE, children);
        /* (a top-level window hides what is under it; in upd_clip, a
           child what is under it of its WS_CLIPSIBLINGS siblings) */
        if (top || (clip && next && (PW(next)->style & WS_CLIPSIBLINGS))) {
            set_rgn(hrgnTmp2, &cw->rcWindow);
            CombineRgn(left, left, hrgnTmp2, RGN_DIFF);
        }
    }
    DeleteObject(left);
}

/**
 * @brief Adds a region to a window's update region, and to its children's.
 *
 * As on 3.1 (US47) the region is kept as given, not cut to the window:
 * WM_NCPAINT's region is the whole of what the call invalidated (a window under
 * one that went away gets that window's rectangle, past its own edges). A
 * window the region covers entirely is invalid as a whole (WF_UPDATEALL:
 * WM_NCPAINT's wParam 1). Top-level windows take what is left after the ones
 * above them; a child gets its parent's region within the parent's client area,
 * always with its background to be erased (3.1, US56: InvalidateRect(parent,
 * rc, FALSE) too). A minimised window's children are not shown (3.1: only the
 * icon, or what the window paints itself; Notepad's edit control, Program
 * Manager's groups and Character Map's controls were painted over their icons).
 * @param rgn      the region, on the screen, not changed; 0 for the whole
 *                 window
 * @param erase    TRUE to have the background erased
 * @param children KIDS_
 */
static void add_update(PWND w, HRGN rgn, BOOL erase, int children)
{
    HRGN r, inwin;
    BOOL clip;
    RECT box;
    if (!(w->style & WS_VISIBLE))
        return;
    r = rgn ? rgn : CreateRectRgnIndirect(&w->rcWindow);
    inwin = CreateRectRgnIndirect(&w->rcWindow);
    CombineRgn(inwin, inwin, r, RGN_AND);
    savebits_invalidated(HW(w), inwin);     /* an image kept under a menu goes */
    if (GetRgnBox(inwin, &box) != NULLREGION) {
        clip = clips_kids(w);
        if (w->hwndParent)
            add_own(w, r, inwin, erase, clip);
        else
            paint_desktop(inwin);
        if (children != KIDS_NONE && !(w->style & WS_MINIMIZE) &&
            (children == KIDS_ALL || !(w->style & WS_CLIPCHILDREN)))
            add_kids(w, r, children, clip);
    }
    DeleteObject(inwin);
    if (!rgn)
        DeleteObject(r);
}

/**
 * @brief Adds SetWindowPos's region (on the screen) to a window's and, with
 *        children, to its children's (pos.c).
 */
void add_update_rgn(PWND w, HRGN rgn, BOOL children)
{
    add_update(w, rgn, TRUE, children ? KIDS_ALL : KIDS_NONE);
}

/** @brief A caller's region or rectangle on the screen. @param rgn, rc in
 *         client coordinates, one or none @return a region, the caller's to
 *         delete; without either the client area */
static HRGN screen_rgn(PWND w, HRGN rgn, const RECT *rc)
{
    HRGN r;
    if (!rgn && !rc)
        return CreateRectRgnIndirect(&w->rcClient);
    r = rgn ? copy_rgn(rgn) : CreateRectRgnIndirect(rc);
    OffsetRgn(r, w->rcClient.left, w->rcClient.top);
    return r;
}

/**
 * @brief Invalidates part of a window.
 * @param h        the window, 0 for the desktop
 * @param rgn, rc  what, in client coordinates; neither for all
 * @param erase    TRUE to have the background erased
 * @param children KIDS_
 * @param nc       TRUE for the frame too
 */
void invalidate(HWND h, HRGN rgn, const RECT *rc, BOOL erase, BOOL children, BOOL nc)
{
    PWND w = h ? valid_wnd(h) : PW(hwndDesktop);
    HRGN r;
    if (!w)
        return;
    r = nc && !rgn && !rc ? CreateRectRgnIndirect(&w->rcWindow) : screen_rgn(w, rgn, rc);
    if (!nc && (rgn || rc)) {
        set_rgn(hrgnTmp1, &w->rcClient);
        CombineRgn(r, r, hrgnTmp1, RGN_AND);
    }
    add_update(w, r, erase, children);
    DeleteObject(r);
}

/** @brief Invalidates everything on the screen within rc, frames too. */
void invalidate_screen(const RECT *rc)
{
    HRGN r = CreateRectRgnIndirect(rc);
    add_update(PW(hwndDesktop), r, TRUE, KIDS_ALL);
    DeleteObject(r);
}

/**
 * @brief Invalidates a region of the screen in a window, its frame and children.
 */
void invalidate_window_screen_rgn(HWND h, HRGN rgn)
{
    PWND w = valid_wnd(h);
    if (w)
        add_update(w, rgn, TRUE, KIDS_ALL);
}

/**
 * @brief Invalidates everything within rc less except (what a window moved or
 *        shown now covers).
 */
void invalidate_screen_except(const RECT *rc, const RECT *except)
{
    HRGN r = CreateRectRgnIndirect(rc);
    set_rgn(hrgnTmp1, except);
    if (CombineRgn(r, r, hrgnTmp1, RGN_DIFF) != NULLREGION)
        add_update(PW(hwndDesktop), r, TRUE, KIDS_ALL);
    DeleteObject(r);
}

/** @brief Invalidates the whole screen. */
void redraw_screen(void)
{
    invalidate_screen(&PW(hwndDesktop)->rcWindow);
}

/** @brief Forgets a window's update region. */
static void drop_update(PWND w)
{
    if (w->hrgnUpdate)
        delete_private(w->hrgnUpdate);
    w->hrgnUpdate = 0;
}

/** @brief Makes all of a window valid. */
void validate_all(PWND w)
{
    drop_update(w);
    w->flags &= ~(WF_UPDATENC | WF_ERASEBKGND | WF_ERASEFAILED | WF_UPDATEALL | WF_INTERNALPAINT);
    no_paint(w);
}

/** @brief Which children InvalidateRect goes on to. */
static int children_of(HWND parent)
{
    return (PW(parent)->style & WS_CLIPCHILDREN) ? KIDS_NONE : KIDS_PLAIN;
}

/**
 * @brief USER.125.
 *
 * This and the functions below: a bad RECT, and nothing is invalidated or
 * validated (3.1, US27).
 * @param h  the window, 0 for the whole screen
 * @param rc in client coordinates, NULL for all
 */
void WINAPI InvalidateRect(HWND h, const RECT __far *rc, BOOL erase)
{
    RECT r;
    if (!h) {
        redraw_screen();
        return;
    }
    if (!valid_wnd(h))
        return;
    if (rc && gp_copy(&r, rc, sizeof r) != sizeof r)
        return;
    invalidate(h, 0, rc ? &r : 0, erase, children_of(h), FALSE);
}

/** @brief USER.126. @param rgn in client coordinates, 0 for all */
void WINAPI InvalidateRgn(HWND h, HRGN rgn, BOOL erase)
{
    if (valid_wnd(h))
        invalidate(h, rgn, 0, erase, children_of(h), FALSE);
}

/**
 * @brief Takes a region out of a window's update region.
 *
 * Nothing left in the client area: no WM_PAINT, the frame's part only its
 * WM_NCPAINT still to come (3.1, US54: a loop of PeekMessage and
 * ValidateRect(h, NULL) for each WM_PAINT ended; on w16 the new window's frame
 * kept its WM_PAINT coming for ever).
 * @param w the window (with an update region)
 * @param r the region, in screen coordinates
 */
static void cut_update(PWND w, HRGN r)
{
    CombineRgn(w->hrgnUpdate, w->hrgnUpdate, r, RGN_DIFF);
    w->flags &= ~WF_UPDATEALL;
    if (client_invalid(w))
        return;
    drop_update(w);
    w->flags &= ~(WF_ERASEBKGND | WF_ERASEFAILED);
    if (!(w->flags & WF_INTERNALPAINT))
        no_paint(w);
}

/** @brief Makes part of a window valid. @param rgn, rc what, in client
 *         coordinates; neither for the client area */
static void validate(HWND h, HRGN rgn, const RECT *rc)
{
    PWND w = valid_wnd(h);
    HRGN r;
    if (!w || !w->hrgnUpdate)
        return;
    r = screen_rgn(w, rgn, rc);
    cut_update(w, r);
    DeleteObject(r);
}

/**
 * @brief Before UpdateWindow (or RedrawWindow's RDW_UPDATENOW) paints a
 *        child: its whole rectangle is taken out of its parents' update
 *        regions, up to a parent with WS_CLIPCHILDREN, so that a parent painted
 *        later does not erase what the child drew (3.1, US56; BeginPaint alone
 *        does not do it). Character Map's grid was wiped by its dialog as the
 *        zoom box moved.
 * @param w the child
 */
static void validate_parents(PWND w)
{
    PWND p;
    HWND h;
    HRGN r;
    RECT mine = w->rcWindow;
    if (!w->hrgnUpdate)
        return;
    for (h = w->hwndParent; h && h != hwndDesktop; h = p->hwndParent) {
        p = PW(h);
        if ((p->style & WS_CLIPCHILDREN) || !IntersectRect(&mine, &mine, &p->rcClient))
            return;
        if (p->hrgnUpdate) {
            r = CreateRectRgnIndirect(&mine);
            cut_update(p, r);
            DeleteObject(r);
        }
    }
}

/** @brief USER.127. @param rc in client coordinates, NULL for all */
void WINAPI ValidateRect(HWND h, const RECT __far *rc)
{
    RECT r;
    if (rc && gp_copy(&r, rc, sizeof r) != sizeof r)
        return;
    validate(h, 0, rc ? &r : 0);
}

/** @brief USER.128. @param rgn in client coordinates, 0 for all */
void WINAPI ValidateRgn(HWND h, HRGN rgn)
{
    validate(h, rgn, 0);
}

/**
 * @brief USER.190.
 *
 * The box of the region's part in the client area; with none, the region's
 * bounding box within the client area (3.1, US47: a child whose frame alone was
 * invalid got its whole client area, the window under one made smaller only its
 * uncovered part).
 * @param rc    receives it, in client coordinates; may be NULL
 * @param erase TRUE to erase the background now
 * @return FALSE if nothing is invalid, or for a bad RECT (3.1, US27)
 */
BOOL WINAPI GetUpdateRect(HWND h, RECT __far *rc, BOOL erase)
{
    PWND w = valid_wnd(h);
    RECT r;
    HDC hdc;
    if (!w || GP_BAD(rc))
        return FALSE;
    if (!w->hrgnUpdate) {
        if (rc)
            SetRectEmpty(rc);
        return FALSE;
    }
    if (client_invalid(w))
        GetRgnBox(hrgnTmp1, &r);
    else {
        GetRgnBox(w->hrgnUpdate, &r);
        IntersectRect(&r, &r, &w->rcClient);
    }
    OffsetRect(&r, -w->rcClient.left, -w->rcClient.top);
    if (rc)
        *rc = r;
    if (erase && (w->flags & WF_ERASEBKGND)) {
        hdc = get_dc(h, FALSE, w->hrgnUpdate, 0);
        w->flags &= ~WF_ERASEBKGND;
        send_message(h, WM_ERASEBKGND, hdc, 0);
        release_dc(h, hdc);
    }
    return !IsRectEmpty(&r);
}

/**
 * @brief USER.237. @param rgn receives it, in client coordinates @return its type
 */
int WINAPI GetUpdateRgn(HWND h, HRGN rgn, BOOL erase)
{
    PWND w = valid_wnd(h);
    int r;
    if (!w)
        return ERROR;
    if (!w->hrgnUpdate) {
        SetRectRgn(rgn, 0, 0, 0, 0);
        return NULLREGION;
    }
    set_rgn(rgn, &w->rcClient);
    r = CombineRgn(rgn, rgn, w->hrgnUpdate, RGN_AND);
    OffsetRgn(rgn, -w->rcClient.left, -w->rcClient.top);
    (void)erase;
    return r;
}

/* ---- WM_PAINT ---- */

/**
 * @brief The next window of a queue with something to paint, parents first.
 * @param h where to look @return 0 for none
 */
static HWND find_paint(HWND h, HQUEUE hq)
{
    HWND c, r;
    PWND w = PW(h);
    if (!(w->style & WS_VISIBLE))
        return 0;
    if (w->hq == hq && (w->flags & WF_INPAINT))
        return h;
    if (w->style & WS_MINIMIZE)
        return 0;
    for (c = w->hwndChild; c; c = PW(c)->hwndNext)
        if ((r = find_paint(c, hq)) != 0)
            return r;
    return 0;
}

/**
 * @brief Takes a queue's windows that wait to paint but do not show (hidden, or
 *        inside a hidden or minimised window) out of the paint count.
 *
 * They keep their update regions, and showing them invalidates them again.
 * @param shown whether h's parents show
 */
static void drop_hidden_paints(HWND h, HQUEUE hq, BOOL shown)
{
    HWND c;
    PWND w = PW(h);
    if (!(w->style & WS_VISIBLE))
        shown = FALSE;
    if (!shown && w->hq == hq)
        no_paint(w);
    if (w->style & WS_MINIMIZE)
        shown = FALSE;
    for (c = w->hwndChild; c; c = PW(c)->hwndNext)
        drop_hidden_paints(c, hq, shown);
}

/**
 * @brief Makes a queue's next WM_PAINT.
 *
 * A minimised window of a class with an icon gets WM_PAINTICON, which
 * DefWindowProc answers by drawing the icon (3.1 SDK), wParam 1 (3.1, US43).
 *
 * When nothing that shows has anything to paint, what is counted are windows
 * that do not show. Their counts go with their flags: the count was once set to
 * 0 here with the flags left, and the hidden windows, destroyed later, took
 * their counts from windows that did need painting (Control Panel's status
 * line, left with the Color dialog's sample on it after the scheme box's
 * dropped list, invalidated by the selection, was hidden: 2026-11-16).
 * @param hf only for this window and its children, 0 for any
 * @param m  receives it
 * @return FALSE if there is none
 */
BOOL paint_message(HQUEUE hq, HWND hf, MSG __far *m)
{
    QUEUE __far *q = q_of(hq);
    BOOL icon;
    HWND h;
    if (!q->npaint)
        return FALSE;
    h = find_paint(hf ? hf : hwndDesktop, hq);
    if (!h) {
        if (!hf) {
            drop_hidden_paints(hwndDesktop, hq, TRUE);
            q->npaint = 0;
            q->wakebits &= ~QS_PAINT;
        }
        return FALSE;
    }
    icon = shows_icon(PW(h));
    m->hwnd = h;
    m->message = icon ? WM_PAINTICON : WM_PAINT;
    m->wParam = icon;
    m->lParam = 0;
    m->time = GetTickCount();
    m->pt = ptCursor;
    return TRUE;
}

/** @brief Sends WM_NCPAINT, if the frame waits: wParam 1 when the whole window
 *         is invalid, else a copy of the update region (3.1, US47). @return the
 *         window, NULL if it has gone */
static PWND paint_frame(HWND h)
{
    PWND w = PW(h);
    HRGN nc;
    if (!(w->flags & WF_UPDATENC))
        return w;
    w->flags &= ~WF_UPDATENC;
    if (w->hrgnUpdate && !(w->flags & WF_UPDATEALL)) {
        nc = copy_rgn(w->hrgnUpdate);
        send_message(h, WM_NCPAINT, (WPARAM)nc, 0);
        DeleteObject(nc);
    } else
        send_message(h, WM_NCPAINT, 1, 0);
    return valid_wnd(h);
}

/** @brief Has a window erase its background. @return its answer */
static LRESULT erase_bkgnd(HWND h, HDC hdc)
{
    return send_message(h, shows_icon(PW(h)) ? WM_ICONERASEBKGND : WM_ERASEBKGND, (WPARAM)hdc, 0);
}

/**
 * @brief USER.39.
 *
 * rcPaint is the DC's clip box, and the background is erased only when it is
 * not empty; fErase is 4 when WM_ERASEBKGND answered 0 (3.1, US47: a parent
 * with WS_CLIPCHILDREN whose update region lies under its children got rcPaint
 * 0,0,0,0 and no WM_ERASEBKGND; a class without a brush, fErase 4; Pietrek's
 * InternalBeginPaint).
 * @return the DC; 0 for a bad PAINTSTRUCT, the update region left (3.1, US27)
 */
HDC WINAPI BeginPaint(HWND h, PAINTSTRUCT __far *ps)
{
    PWND w = valid_wnd(h);
    BOOL erase;
    HRGN upd;
    if (!w || GP_BADP(ps))
        return 0;
    HideCaret(h);
    w = paint_frame(h);
    if (!w)
        return 0;
    if (w->hrgnUpdate)
        upd = client_update(w);
    else if (w->flags & WF_INTERNALPAINT)
        upd = CreateRectRgnIndirect(&w->rcClient);
    else
        upd = CreateRectRgn(0, 0, 0, 0);
    erase = (w->flags & WF_ERASEBKGND) != 0;
    w->flags &= ~WF_PAINTPENDING;
    validate_all(w);
    ps->hdc = paint_dc(w, upd);
    DeleteObject(upd);
    ps->fErase = 0;
    if (GetClipBox(ps->hdc, &ps->rcPaint) == NULLREGION)
        SetRectEmpty(&ps->rcPaint);
    else if (erase && !erase_bkgnd(h, ps->hdc))
        ps->fErase = NOT_ERASED;
    ps->fRestore = 0;
    ps->fIncUpdate = 0;
    return ps->hdc;
}

/** @brief USER.40. A bad PAINTSTRUCT: nothing (3.1, US27) */
void WINAPI EndPaint(HWND h, const PAINTSTRUCT __far *ps)
{
    if (GP_BAD(ps))
        return;
    release_dc(h, ps->hdc);
    ShowCaret(h);
}

/** @brief Whether the current task may paint a window now: its own, or any
 *         while USER starts. */
static BOOL ours(PWND w)
{
    return w->hq == cur_hq() || !booted;
}

/** @brief The child to go on to after one was sent messages: the sibling taken
 *         before that, 0 if it is gone or moved elsewhere (a WM_PAINT that
 *         destroyed its window had the loop read the freed WND's link: USER
 *         audit, sweep). */
static HWND go_on(HWND next, HWND parent)
{
    return next && valid_wnd(next) && PW(next)->hwndParent == parent ? next : 0;
}

/**
 * @brief Sends a window its WM_PAINT now (WM_PAINTICON for an icon, as
 *        GetMessage's; 3.1, US43: UpdateWindow of a window shown minimised).
 *
 * It is validated by hand only when the window did not call BeginPaint (as
 * DispatchMessage, msg.c): one that did and invalidated itself while it painted
 * keeps its new update region for the next WM_PAINT (StarChart's chart window
 * does so; it draws the chart in that second WM_PAINT).
 */
static void paint_now(HWND h)
{
    PWND w = PW(h);
    BOOL icon = shows_icon(w);
    PAINTSTRUCT ps;
    if (ours(w)) {
        validate_parents(w);
        w->flags |= WF_PAINTPENDING;
        send_message(h, icon ? WM_PAINTICON : WM_PAINT, icon, 0);
        w = valid_wnd(h);
    }
    if (w && ours(w) && (w->flags & WF_INPAINT) && (w->flags & WF_PAINTPENDING)) {
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        w = valid_wnd(h);
    }
    if (w)
        w->flags &= ~WF_PAINTPENDING;
}

/** @brief Paints a window now, if it has an update region. @param children TRUE
 *         for its children too */
void update_window(HWND h, BOOL children)
{
    PWND w = valid_wnd(h);
    HWND c, next;
    if (!w || !(w->style & WS_VISIBLE))
        return;
    if (w->flags & WF_INPAINT)
        paint_now(h);
    w = valid_wnd(h);
    if (!children || !w || (w->style & WS_MINIMIZE))
        return;
    for (c = w->hwndChild; c; c = go_on(next, h)) {
        next = PW(c)->hwndNext;
        update_window(c, TRUE);
    }
}

/* ---- the painting within SetWindowPos (3.1, US46 and US47: the frames
   and backgrounds of the windows it moved, showed or uncovered get
   WM_NCPAINT and WM_ERASEBKGND before its WM_WINDOWPOSCHANGED, after the
   activation; WM_PAINT comes later from the queue, the update region
   left as it was). Pietrek's EndDeferWindowPos calls DoSyncPaint between
   SwpActivate and SendChangedMsgs. A window of another task gets
   WM_SYNCPAINT (0088h, wParam 17h) instead, which its DefWindowProc
   turns into the same for it and its children (Schulman, Undocumented
   Windows ch. 4: File Manager's frame, uncovered by another program's
   window, sent WM_SYNCPAINT, its MDI client and child WM_NCPAINT and
   WM_ERASEBKGND from DefFrameProc). ---- */

/**
 * @brief Has a window paint its frame and background, if they wait.
 *
 * The background whether any of it is invalid or not (3.1, US47: a window sized
 * smaller, its client area kept, WM_ERASEBKGND with an empty clip box), once;
 * answered 0, BeginPaint erases again. Nothing left in the client area: no
 * WM_PAINT (3.1, US47: a frame changed, its client area kept).
 */
static void sync_self(HWND h)
{
    PWND w = valid_wnd(h);
    LRESULT r;
    HRGN upd;
    HDC hdc;
    if (!w || (w = paint_frame(h)) == 0)
        return;
    if ((w->flags & (WF_ERASEBKGND | WF_ERASEFAILED)) == WF_ERASEBKGND && w->hrgnUpdate) {
        upd = client_update(w);
        hdc = paint_dc(w, upd);
        r = erase_bkgnd(h, hdc);
        release_dc(h, hdc);
        DeleteObject(upd);
        w = valid_wnd(h);
        if (!w)
            return;
        if (r)
            w->flags &= ~WF_ERASEBKGND;
        else
            w->flags |= WF_ERASEFAILED;
    }
    if (w->hrgnUpdate && !(w->flags & WF_INTERNALPAINT) && !client_invalid(w))
        validate_all(w);
}

/**
 * @brief Whether sync_tree goes on to a window's children: a WS_CLIPCHILDREN
 *        window's (and the desktop's) alone.
 *
 * A plain parent's background, erased, covers its children's places, which paint
 * later (3.1, US46: a child shown over a parent without WS_CLIPCHILDREN gave the
 * parent WM_ERASEBKGND and the child nothing within the call; an MDI client shown
 * in a frame with WS_CLIPCHILDREN, its maximised child WM_NCPAINT and
 * WM_ERASEBKGND; DoSyncPaint's flags 4, Pietrek, read as "the clipped windows").
 */
static BOOL sync_kids(PWND w)
{
    return !w->hwndParent || (w->style & WS_CLIPCHILDREN);
}

/** @brief Whether anything waits in a window or in those sync_tree visits. */
static BOOL sync_waits(PWND w)
{
    HWND c;
    if (!(w->style & WS_VISIBLE))
        return FALSE;
    if (w->flags & (WF_UPDATENC | WF_ERASEBKGND))
        return TRUE;
    if ((w->style & WS_MINIMIZE) || !sync_kids(w))
        return FALSE;
    for (c = w->hwndChild; c; c = PW(c)->hwndNext)
        if (sync_waits(PW(c)))
            return TRUE;
    return FALSE;
}

/**
 * @brief Has a window, then those of its children it clips, paint their frames and
 *        backgrounds, in Z order (not a minimised window's).
 * @param cross TRUE: another task's window gets WM_SYNCPAINT
 */
static void sync_tree(HWND h, BOOL cross)
{
    PWND w = valid_wnd(h);
    HWND c, next;
    if (!w || !sync_waits(w))
        return;
    if (cross && booted && w->hq && cur_hq() && w->hq != cur_hq()) {
        send_message(h, WM_SYNCPAINT, SYNC_FLAGS, 0);
        return;
    }
    if (h != hwndDesktop)
        sync_self(h);
    if (!(w = valid_wnd(h)) || (w->style & WS_MINIMIZE) || !sync_kids(w))
        return;
    for (c = w->hwndChild; c; c = go_on(next, h)) {
        next = PW(c)->hwndNext;
        sync_tree(c, cross);
    }
}

/**
 * @brief sync_tree: SetWindowPos's, from the parent of the window it moved (cross),
 *        and DefWindowProc's WM_SYNCPAINT, in its own window.
 * @param h the window, 0 for the desktop
 */
void sync_paint(HWND h, BOOL cross)
{
    sync_tree(h ? h : hwndDesktop, cross);
}

/** @brief USER.124. */
void WINAPI UpdateWindow(HWND h)
{
    update_window(h, TRUE);
}

/** @brief RedrawWindow's RDW_VALIDATE: what is still pending of the frame, the
 *         background and an internal paint is dropped as asked (3.1 SDK). */
static void redraw_validate(HWND h, HRGN rgn, const RECT *rc, UINT flags)
{
    PWND w = PW(h);
    validate(h, rgn, rc);
    if (flags & RDW_NOFRAME)
        w->flags &= ~WF_UPDATENC;
    if (flags & RDW_NOERASE)
        w->flags &= ~(WF_ERASEBKGND | WF_ERASEFAILED);
    if ((flags & RDW_NOINTERNALPAINT) && (w->flags & WF_INTERNALPAINT)) {
        w->flags &= ~WF_INTERNALPAINT;
        if (!w->hrgnUpdate)
            no_paint(w);
    }
}

/**
 * @brief USER.290.
 *
 * RDW_UPDATENOW: WM_PAINT too; RDW_ERASENOW alone: the frames and backgrounds
 * only (3.1 SDK; it sent WM_PAINT: USER audit, H12).
 * @param h       the window, 0 for the desktop
 * @param rc, rgn what, in client coordinates; neither for all
 * @param flags   RDW_ flags
 * @return FALSE for a bad window or RECT (3.1, US27)
 */
BOOL WINAPI RedrawWindow(HWND h, const RECT __far *rc, HRGN rgn, UINT flags)
{
    int children;
    RECT r;
    if (!h)
        h = hwndDesktop;
    if (!valid_wnd(h) || (rc && gp_copy(&r, rc, sizeof r) != sizeof r))
        return FALSE;
    if (flags & RDW_INVALIDATE) {
        children = (flags & RDW_ALLCHILDREN) ? KIDS_ALL :
                   (flags & RDW_NOCHILDREN) ? KIDS_NONE : children_of(h);
        invalidate(h, rgn, rc ? &r : 0, (flags & RDW_ERASE) != 0, children, (flags & RDW_FRAME) != 0);
    }
    if (flags & RDW_INTERNALPAINT) {
        PW(h)->flags |= WF_INTERNALPAINT;
        need_paint(PW(h));
    }
    if (flags & RDW_VALIDATE)
        redraw_validate(h, rgn, rc ? &r : 0, flags);
    if (flags & RDW_UPDATENOW)
        update_window(h, !(flags & RDW_NOCHILDREN));
    else if (flags & RDW_ERASENOW)
        sync_paint(h, FALSE);
    return TRUE;
}

/* ---- scrolling ---- */

/**
 * @brief Moves a window's children (and theirs: rectangles are on the screen),
 *        their update regions with them.
 */
static void offset_children(PWND w, int dx, int dy)
{
    HWND c;
    for (c = w->hwndChild; c; c = PW(c)->hwndNext) {
        PWND cw = PW(c);
        OffsetRect(&cw->rcWindow, dx, dy);
        OffsetRect(&cw->rcClient, dx, dy);
        if (cw->hrgnUpdate)
            OffsetRgn(cw->hrgnUpdate, dx, dy);
        offset_children(cw, dx, dy);
    }
}

/** @brief Moves the screen's pixels. @param to where they land, on the screen
 *         @param dx, dy how far they came */
static void move_bits(HRGN to, int dx, int dy)
{
    RECT box;
    HDC hdc;
    if (GetRgnBox(to, &box) == NULLREGION)
        return;
    hdc = get_dc(0, TRUE, 0, 0);
    if (!hdc)
        return;
    SelectClipRgn(hdc, to);
    BitBlt(hdc, box.left, box.top, box.right - box.left, box.bottom - box.top, hdc,
           box.left - dx, box.top - dy, SRCCOPY);
    SelectClipRgn(hdc, 0);
    release_dc(hwndDesktop, hdc);
}

/** @brief Moves the part of a window's update region in a scroll rectangle.
 *         @param from the rectangle, on the screen @param clip where it may
 *         land */
static void move_update(PWND w, const RECT *from, const RECT *clip, int dx, int dy)
{
    HRGN in;
    if (!w->hrgnUpdate)
        return;
    in = CreateRectRgnIndirect(from);
    CombineRgn(in, in, w->hrgnUpdate, RGN_AND);
    set_rgn(hrgnTmp1, from);
    CombineRgn(w->hrgnUpdate, w->hrgnUpdate, hrgnTmp1, RGN_DIFF);
    OffsetRgn(in, dx, dy);
    set_rgn(hrgnTmp1, clip);
    CombineRgn(in, in, hrgnTmp1, RGN_AND);
    if (CombineRgn(w->hrgnUpdate, w->hrgnUpdate, in, RGN_OR) == NULLREGION &&
        !(w->flags & WF_UPDATENC))
        validate_all(w);
    DeleteObject(in);
}

/**
 * @brief ScrollWindow and ScrollWindowEx (3.1, US54): the bits of the scroll
 * rectangle (rc; the client area if NULL) that show move by dx, dy within
 * the clip rectangle (clip, within the client area; the scroll rectangle
 * if NULL); the part of the clip rectangle that shows and got no bits
 * (uncovered, or whose bits came from where the window does not show:
 * off the screen, under another window) is the invalid part, its type the
 * result, in hupd and rupd (client coordinates) if given, and added to the
 * update region with inval (erase: WM_ERASEBKGND too). A window with an
 * update region in the clip rectangle gets all of the clip rectangle
 * (US54: 3.1's after InvalidateRect of a small part). The update region in
 * the scroll rectangle moves with the bits; the children move with kids
 * (ScrollWindow without rc; ScrollWindowEx's SW_SCROLLCHILDREN), sent no
 * messages; the caret is hidden meanwhile and moves with the bits it is
 * in (3.1 SDK).
 * @param rc, clip the rectangles, in client coordinates, or NULL
 * @param hupd     receives the invalid part, or 0
 * @param rupd     receives its box, or NULL
 * @param kids     TRUE to move the children
 * @param inval    TRUE to invalidate it
 * @param erase    TRUE to have its background erased
 */
static int scroll_window(HWND h, int dx, int dy, const RECT *rc, const RECT *clip, HRGN hupd,
                         RECT *rupd, BOOL kids, BOOL inval, BOOL erase)
{
    PWND w = valid_wnd(h);
    BOOL caret = caret_window() == h;
    HRGN vis, moved, inv;
    RECT from, to, box;
    int ox, oy, type;
    POINT p;
    if (!w)
        return ERROR;
    ox = w->rcClient.left;
    oy = w->rcClient.top;
    from = w->rcClient;
    if (rc) {
        from = *rc;
        OffsetRect(&from, ox, oy);
    }
    to = from;
    if (clip) {
        to = *clip;
        OffsetRect(&to, ox, oy);
    }
    IntersectRect(&to, &to, &w->rcClient);
    if (caret)
        HideCaret(h);
    /* what shows of the clip rectangle */
    vis = visible_rgn(w, TRUE, (w->style & WS_CLIPCHILDREN) && !kids);
    set_rgn(hrgnTmp1, &to);
    CombineRgn(vis, vis, hrgnTmp1, RGN_AND);
    /* where bits land; an update region there: nowhere */
    if (w->hrgnUpdate && CombineRgn(hrgnTmp1, hrgnTmp1, w->hrgnUpdate, RGN_AND) != NULLREGION)
        moved = CreateRectRgn(0, 0, 0, 0);
    else {
        moved = CreateRectRgnIndirect(&from);
        CombineRgn(moved, moved, vis, RGN_AND);
        OffsetRgn(moved, dx, dy);
        CombineRgn(moved, moved, vis, RGN_AND);
    }
    move_bits(moved, dx, dy);
    inv = CreateRectRgn(0, 0, 0, 0);
    CombineRgn(inv, vis, moved, RGN_DIFF);
    DeleteObject(vis);
    DeleteObject(moved);
    move_update(w, &from, &to, dx, dy);
    if (kids && w->hwndChild) {
        offset_children(w, dx, dy);
        refresh_dcs();
    }
    if (caret) {
        GetCaretPos(&p);
        if (p.x + ox >= from.left && p.x + ox < from.right && p.y + oy >= from.top &&
            p.y + oy < from.bottom)
            SetCaretPos(p.x + dx, p.y + dy);
    }
    type = GetRgnBox(inv, &box);
    if (inval && type != NULLREGION)
        add_update(w, inv, erase, KIDS_ALL);
    if (hupd) {
        CombineRgn(hupd, inv, 0, RGN_COPY);
        OffsetRgn(hupd, -ox, -oy);
    }
    if (rupd) {
        if (type == NULLREGION)
            SetRectEmpty(&box);
        else
            OffsetRect(&box, -ox, -oy);
        *rupd = box;
    }
    DeleteObject(inv);
    if (caret)
        ShowCaret(h);
    return type;
}

/** @brief Copies a caller's rectangle, if there is one. @return FALSE if it is
 *         bad (3.1, US27) */
static BOOL get_rect(RECT *r, const RECT __far *from)
{
    return !from || (!GP_BAD(from) && gp_copy(r, from, sizeof *r) == sizeof *r);
}

/** @brief USER.61 (scroll_window says how). A bad RECT: nothing (3.1, US27) */
void WINAPI ScrollWindow(HWND h, int dx, int dy, const RECT __far *rc, const RECT __far *clip)
{
    RECT r, c;
    if (valid_wnd(h) && get_rect(&r, rc) && get_rect(&c, clip))
        scroll_window(h, dx, dy, rc ? &r : 0, clip ? &c : 0, 0, 0, !rc, TRUE, TRUE);
}

/** @brief USER.319 (scroll_window says how). @param flags SW_SCROLLCHILDREN,
 *         SW_INVALIDATE, SW_ERASE (3.1 SDK) @return the invalid part's type;
 *         ERROR for a bad window or RECT */
int WINAPI ScrollWindowEx(HWND h, int dx, int dy, const RECT __far *rc, const RECT __far *clip,
                          HRGN hupd, RECT __far *rupd, UINT flags)
{
    RECT r, c, u;
    int type;
    if (!valid_wnd(h) || GP_BAD(rupd) || !get_rect(&r, rc) || !get_rect(&c, clip))
        return ERROR;
    type = scroll_window(h, dx, dy, rc ? &r : 0, clip ? &c : 0, hupd, &u,
                         (flags & SW_SCROLLCHILDREN) != 0, (flags & SW_INVALIDATE) != 0,
                         (flags & SW_ERASE) != 0);
    if (rupd)
        gp_copy(rupd, &u, sizeof u);
    return type;
}

/** @brief USER.238: takes the window's update region (within its client area)
 *         out of the DC's clip region. @return the result's complexity; ERROR
 *         for a bad window or DC (US50: 3.1 gives 0 for NULLs; w16 always said
 *         SIMPLEREGION) */
int WINAPI ExcludeUpdateRgn(HDC hdc, HWND h)
{
    PWND w = valid_wnd(h);
    HRGN ex, clip, cur;
    DWORD org;
    RECT box;
    int r;
    if (!w || !hdc)
        return ERROR;
    r = GetClipBox(hdc, &box);
    if (r == ERROR || !w->hrgnUpdate)
        return r;
    ex = client_update(w);
    /* the DC's clip region (screen coordinates), or all of it (room for the
       offset below) */
    cur = G_GETCLIPRGN(hdc);
    clip = cur ? copy_rgn(cur) : CreateRectRgn(-FAR_OFF, -FAR_OFF, FAR_OFF, FAR_OFF);
    CombineRgn(clip, clip, ex, RGN_DIFF);
    /* in the DC's device coordinates: its origin is the screen point GetDCOrg
       gives */
    org = GetDCOrg(hdc);
    OffsetRgn(clip, -(int)LOWORD(org), -(int)HIWORD(org));
    r = SelectClipRgn(hdc, clip);
    DeleteObject(ex);
    DeleteObject(clip);
    return r;
}

/**
 * @brief USER.221: moves the bits of a rectangle within a DC, only where they land
 *        inside another; what the move uncovers there is the update region.
 *
 * Write imports it. UNVERIFIED: parts of the source that are not visible (covered
 * windows) are not added to the update region; coordinates are taken as the DC's
 * logical ones.
 * @param scroll   the rectangle, the DC's clip box if NULL
 * @param clip     the other, the same if NULL
 * @param update   receives the update region, or 0
 * @param rcupdate receives its box, or NULL
 */
BOOL WINAPI ScrollDC(HDC hdc, int dx, int dy, const RECT __far *scroll,
                     const RECT __far *clip, HRGN update, RECT __far *rcupdate)
{
    RECT box, src, cl, dst;
    HRGN left;
    /* a bad selector for any RECT: FALSE; a RECT past its segment's
       limit: TRUE, nothing scrolled (3.1, US27) */
    if (!hdc || GP_BAD(scroll) || GP_BAD(clip) || GP_BAD(rcupdate))
        return FALSE;
    GetClipBox(hdc, &box);
    src = box;
    if (scroll && gp_copy(&src, scroll, sizeof src) != sizeof src)
        return TRUE;
    cl = src;
    if (clip && gp_copy(&cl, clip, sizeof cl) != sizeof cl)
        return TRUE;
    IntersectRect(&src, &src, &cl);
    dst = src;
    OffsetRect(&dst, dx, dy);
    IntersectRect(&dst, &dst, &cl);
    if (!IsRectEmpty(&dst))
        BitBlt(hdc, dst.left, dst.top, dst.right - dst.left, dst.bottom - dst.top,
               hdc, dst.left - dx, dst.top - dy, SRCCOPY);
    /* what the move leaves without bits: the clip rectangle less where
       they landed (3.1, US54: 0,0-100,40 moved 30 down within 0,20-100,60
       gives 0,20-100,50) */
    if (update || rcupdate) {
        left = CreateRectRgnIndirect(&cl);
        set_rgn(hrgnTmp1, &dst);
        CombineRgn(left, left, hrgnTmp1, RGN_DIFF);
        if (update)
            CombineRgn(update, left, 0, RGN_COPY);
        if (rcupdate)
            GetRgnBox(left, rcupdate);
        DeleteObject(left);
    }
    return TRUE;
}
