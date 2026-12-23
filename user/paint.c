/*
 * paint.c - update regions, WM_PAINT, BeginPaint/EndPaint.
 *
 * A window's update region (WND.hrgnUpdate) is kept in screen coordinates
 * and covers the whole window, so it also says when the frame needs
 * painting (WF_UPDATENC). A window with something to paint counts once in
 * its queue's paint count, which makes GetMessage produce WM_PAINT when it
 * has nothing else (Pietrek, Windows Internals, ch. 7).
 */
#include "user.h"

static void paint_desktop(HRGN r)
{
    PWND d = PW(hwndDesktop);
    HDC hdc = get_dc(hwndDesktop, FALSE, r, 0);
    call_wnd(d, hwndDesktop, WM_ERASEBKGND, (WPARAM)hdc, 0);
    release_dc(hwndDesktop, hdc);
}

static void need_paint(PWND w)
{
    if (!(w->flags & WF_INPAINT)) {
        w->flags |= WF_INPAINT;
        inc_paint(w->hq);
    }
}

static void no_paint(PWND w)
{
    if (w->flags & WF_INPAINT) {
        w->flags &= ~WF_INPAINT;
        dec_paint(w->hq);
    }
}

/* SetWindowPos's region for the windows it touches (pos.c): upd_skip's
   tree is left out, and upd_partial keeps a region, not "the whole
   window", whatever it covers */
HWND upd_skip, upd_partial, upd_clip, upd_noclip;

/* A window whose children each keep their own places: upd_clip, or one
   with WS_CLIPCHILDREN whose visible children all have WS_CLIPSIBLINGS
   (an MDI client). Its own region leaves out what they cover, and each
   child's what the siblings above it cover (3.1, US46: an MDI client
   shown again over its maximised child, only that child painted; US47:
   with children without WS_CLIPSIBLINGS a WS_CLIPCHILDREN parent keeps
   the region under them, WM_ERASEBKGND with an empty clip box) */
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

/* Add rgn (screen coordinates, or NULL for the whole window) to the
   window's update region; with children, also to every visible child it
   touches. As on 3.1 (US47) the region is kept as given, not cut to the
   window: WM_NCPAINT's region is the whole of what the call invalidated
   (a window under one that went away gets that window's rectangle, past
   its own edges). A window the region covers entirely is invalid as a
   whole (WF_UPDATEALL: WM_NCPAINT's wParam 1). Top-level windows take
   what is left after the ones above them; a child gets its parent's
   region within the parent's client area, always with its background to
   be erased (3.1, US56: InvalidateRect(parent, rc, FALSE) too). children:
   KIDS_NONE, KIDS_ALL, or KIDS_PLAIN, not past a WS_CLIPCHILDREN window
   (3.1, US56: InvalidateRect, and RedrawWindow without RDW_ALLCHILDREN). */
#define KIDS_NONE  0
#define KIDS_ALL   1
#define KIDS_PLAIN 2
static void add_update(PWND w, HRGN rgn, BOOL erase, int children)
{
    HRGN r, inwin, own;
    HWND c;
    RECT box;
    BOOL all;
    if (!(w->style & WS_VISIBLE))
        return;
    inwin = CreateRectRgnIndirect(&w->rcWindow);
    if (rgn) {
        r = CreateRectRgn(0, 0, 0, 0);
        CombineRgn(r, rgn, 0, RGN_COPY);
        CombineRgn(inwin, inwin, rgn, RGN_AND);
    } else
        r = CreateRectRgnIndirect(&w->rcWindow);
    savebits_invalidated(HW(w), inwin);     /* an image kept under a menu goes */
    if (GetRgnBox(inwin, &box) == NULLREGION)
        goto done;
    if (!w->hwndParent) {
        paint_desktop(inwin);
        goto kids;
    }
    own = r;
    if (clips_kids(w)) {
        /* (what its children cover is theirs) */
        own = CreateRectRgn(0, 0, 0, 0);
        CombineRgn(own, r, 0, RGN_COPY);
        for (c = w->hwndChild; c; c = PW(c)->hwndNext)
            if (PW(c)->style & WS_VISIBLE) {
                SetRectRgn(hrgnTmp1, PW(c)->rcWindow.left, PW(c)->rcWindow.top,
                           PW(c)->rcWindow.right, PW(c)->rcWindow.bottom);
                CombineRgn(own, own, hrgnTmp1, RGN_DIFF);
                CombineRgn(inwin, inwin, hrgnTmp1, RGN_DIFF);
            }
        if (GetRgnBox(inwin, &box) == NULLREGION) {
            DeleteObject(own);
            own = 0;
            goto kids;
        }
    }
    /* the whole window: no part of it that shows in its parent left out
       (3.1, US47: children partly outside a window sized smaller) */
    {
        RECT wr = w->rcWindow;
        PWND pw = PW(w->hwndParent);
        if (pw->hwndParent)
            IntersectRect(&wr, &wr, &pw->rcClient);
        SetRectRgn(hrgnTmp1, wr.left, wr.top, wr.right, wr.bottom);
    }
    all = HW(w) != upd_partial && CombineRgn(hrgnTmp1, hrgnTmp1, own, RGN_DIFF) == NULLREGION;
    if (!w->hrgnUpdate) {
        w->hrgnUpdate = CreateRectRgn(0, 0, 0, 0);
        G_MAKEOBJECTPRIVATE(w->hrgnUpdate, TRUE);
        w->flags &= ~WF_UPDATEALL;
        if (all)
            w->flags |= WF_UPDATEALL;
    } else if (all)
        w->flags |= WF_UPDATEALL;
    CombineRgn(w->hrgnUpdate, w->hrgnUpdate, own, RGN_OR);
    if (own != r)
        DeleteObject(own);
    /* the frame too, when the region reaches it */
    SetRectRgn(hrgnTmp1, w->rcClient.left, w->rcClient.top, w->rcClient.right, w->rcClient.bottom);
    if ((all && !EqualRect(&w->rcWindow, &w->rcClient)) ||
        CombineRgn(hrgnTmp1, inwin, hrgnTmp1, RGN_DIFF) != NULLREGION)
        w->flags |= WF_UPDATENC;
    if (erase)
        w->flags = (w->flags | WF_ERASEBKGND) & ~WF_ERASEFAILED;
    need_paint(w);
kids:
    /* a minimised window's children are not shown (3.1: only the icon,
       or what the window paints itself; Notepad's edit control, Program
       Manager's groups and Character Map's controls were painted over
       their icons) */
    if (children && !(w->style & WS_MINIMIZE) &&
        (children != KIDS_PLAIN || !(w->style & WS_CLIPCHILDREN))) {
        HRGN k = CreateRectRgnIndirect(&w->rcClient);
        BOOL top = !w->hwndParent, clip = clips_kids(w);
        HWND n;
        CombineRgn(k, k, r, RGN_AND);
        for (c = w->hwndChild; c; c = n) {
            PWND cw = PW(c);
            n = cw->hwndNext;
            if (!(cw->style & WS_VISIBLE))
                continue;
            SetRectRgn(hrgnTmp2, cw->rcWindow.left, cw->rcWindow.top,
                       cw->rcWindow.right, cw->rcWindow.bottom);
            if (c != upd_skip && CombineRgn(hrgnTmp2, hrgnTmp2, k, RGN_AND) != NULLREGION)
                add_update(cw, k, TRUE, children);
            /* (a top-level window hides what is under it; in upd_clip, a
               child what is under it of its WS_CLIPSIBLINGS siblings) */
            if (top || (clip && n && (PW(n)->style & WS_CLIPSIBLINGS))) {
                SetRectRgn(hrgnTmp2, cw->rcWindow.left, cw->rcWindow.top,
                           cw->rcWindow.right, cw->rcWindow.bottom);
                if (CombineRgn(k, k, hrgnTmp2, RGN_DIFF) == NULLREGION)
                    break;
            }
        }
        DeleteObject(k);
    }
done:
    DeleteObject(inwin);
    DeleteObject(r);
}

/* SetWindowPos's region (screen) in a window and, with children, in its
   children (pos.c) */
void add_update_rgn(PWND w, HRGN rgn, BOOL children)
{
    add_update(w, rgn, TRUE, children);
}

/* rgn/rc in client coordinates of h (both NULL: the client area);
   nc: include the frame */
void invalidate(HWND h, HRGN rgn, const RECT *rc, BOOL erase, BOOL children, BOOL nc)
{
    PWND w = h ? valid_wnd(h) : PW(hwndDesktop);
    HRGN r;
    if (!w)
        return;
    if (rgn) {
        r = CreateRectRgn(0, 0, 0, 0);
        CombineRgn(r, rgn, 0, RGN_COPY);
        OffsetRgn(r, w->rcClient.left, w->rcClient.top);
    } else if (rc) {
        r = CreateRectRgn(rc->left + w->rcClient.left, rc->top + w->rcClient.top,
                          rc->right + w->rcClient.left, rc->bottom + w->rcClient.top);
    } else
        r = CreateRectRgnIndirect(nc ? &w->rcWindow : &w->rcClient);
    if (!nc) {
        SetRectRgn(hrgnTmp1, w->rcClient.left, w->rcClient.top, w->rcClient.right,
                   w->rcClient.bottom);
        CombineRgn(r, r, hrgnTmp1, RGN_AND);
    }
    add_update(w, r, erase, children);
    DeleteObject(r);
}

/* everything on screen within rc (screen coordinates), frames too */
void invalidate_screen(const RECT *rc)
{
    HRGN r = CreateRectRgnIndirect(rc);
    add_update(PW(hwndDesktop), r, TRUE, TRUE);
    DeleteObject(r);
}

/* rgn (screen coordinates) in the window, its frame and children */
void invalidate_window_screen_rgn(HWND h, HRGN rgn)
{
    PWND w = valid_wnd(h);
    if (w)
        add_update(w, rgn, TRUE, TRUE);
}

/* the same for rc less except (what a window moved or shown now covers) */
void invalidate_screen_except(const RECT *rc, const RECT *except)
{
    HRGN r = CreateRectRgnIndirect(rc);
    SetRectRgn(hrgnTmp1, except->left, except->top, except->right, except->bottom);
    if (CombineRgn(r, r, hrgnTmp1, RGN_DIFF) != NULLREGION)
        add_update(PW(hwndDesktop), r, TRUE, TRUE);
    DeleteObject(r);
}

void redraw_screen(void)
{
    invalidate_screen(&PW(hwndDesktop)->rcWindow);
}

void validate_all(PWND w)
{
    if (w->hrgnUpdate) {
        delete_private(w->hrgnUpdate);
        w->hrgnUpdate = 0;
    }
    w->flags &= ~(WF_UPDATENC | WF_ERASEBKGND | WF_ERASEFAILED | WF_UPDATEALL | WF_INTERNALPAINT);
    no_paint(w);
}

static int children_of(HWND parent)
{
    return (PW(parent)->style & WS_CLIPCHILDREN) ? KIDS_NONE : KIDS_PLAIN;
}

/* A caller's RECT through gp_copy (gp.asm). A bad one: nothing
   invalidated or validated; GetUpdateRect, RedrawWindow FALSE (3.1, US27) */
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

void WINAPI InvalidateRgn(HWND h, HRGN rgn, BOOL erase)
{
    if (!valid_wnd(h))
        return;
    invalidate(h, rgn, 0, erase, children_of(h), FALSE);
}

/**
 * @brief Takes a region out of a window's update region.
 * @param w the window (with an update region)
 * @param r the region, in screen coordinates (changed here)
 */
static void cut_update(PWND w, HRGN r)
{
    /* nothing left in the client area: no WM_PAINT, the frame's part only
       its WM_NCPAINT still to come (3.1, US54: a loop of PeekMessage and
       ValidateRect(h, NULL) for each WM_PAINT ended; on w16 the new
       window's frame kept its WM_PAINT coming for ever) */
    CombineRgn(w->hrgnUpdate, w->hrgnUpdate, r, RGN_DIFF);
    SetRectRgn(r, w->rcClient.left, w->rcClient.top, w->rcClient.right, w->rcClient.bottom);
    if (CombineRgn(r, r, w->hrgnUpdate, RGN_AND) == NULLREGION) {
        delete_private(w->hrgnUpdate);
        w->hrgnUpdate = 0;
        w->flags &= ~(WF_ERASEBKGND | WF_ERASEFAILED | WF_UPDATEALL);
        if (!(w->flags & WF_INTERNALPAINT))
            no_paint(w);
    } else
        w->flags &= ~WF_UPDATEALL;
}

static void validate(HWND h, HRGN rgn, const RECT *rc)
{
    PWND w = valid_wnd(h);
    HRGN r;
    if (!w || !w->hrgnUpdate)
        return;
    if (!rgn && !rc) {
        /* the client area */
        r = CreateRectRgnIndirect(&w->rcClient);
    } else if (rgn) {
        r = CreateRectRgn(0, 0, 0, 0);
        CombineRgn(r, rgn, 0, RGN_COPY);
        OffsetRgn(r, w->rcClient.left, w->rcClient.top);
    } else
        r = CreateRectRgn(rc->left + w->rcClient.left, rc->top + w->rcClient.top,
                          rc->right + w->rcClient.left, rc->bottom + w->rcClient.top);
    cut_update(w, r);
    DeleteObject(r);
}

/**
 * @brief Before UpdateWindow (or RedrawWindow's RDW_UPDATENOW) paints a
 * child: its whole rectangle is taken out of its parents' update
 * regions, up to a parent with WS_CLIPCHILDREN, so that a parent painted
 * later does not erase what the child drew (3.1, US56; BeginPaint alone
 * does not do it). Character Map's grid was wiped by its dialog as the
 * zoom box moved.
 * @param w the child
 */
static void validate_parents(PWND w)
{
    HWND h;
    HRGN mine, r;
    if (!w->hrgnUpdate)
        return;
    mine = CreateRectRgnIndirect(&w->rcWindow);
    r = CreateRectRgn(0, 0, 0, 0);
    for (h = w->hwndParent; h && h != hwndDesktop; h = PW(h)->hwndParent) {
        PWND p = PW(h);
        if (p->style & WS_CLIPCHILDREN)
            break;
        SetRectRgn(r, p->rcClient.left, p->rcClient.top, p->rcClient.right, p->rcClient.bottom);
        if (CombineRgn(mine, mine, r, RGN_AND) == NULLREGION)
            break;
        if (p->hrgnUpdate) {
            CombineRgn(r, mine, 0, RGN_COPY);
            cut_update(p, r);
        }
    }
    DeleteObject(r);
    DeleteObject(mine);
}

void WINAPI ValidateRect(HWND h, const RECT __far *rc)
{
    RECT r;
    if (rc && gp_copy(&r, rc, sizeof r) != sizeof r)
        return;
    validate(h, 0, rc ? &r : 0);
}

void WINAPI ValidateRgn(HWND h, HRGN rgn)
{
    validate(h, rgn, 0);
}

BOOL WINAPI GetUpdateRect(HWND h, RECT __far *rc, BOOL erase)
{
    PWND w = valid_wnd(h);
    RECT r;
    if (!w || GP_BAD(rc))
        return FALSE;
    if (!w->hrgnUpdate) {
        if (rc)
            SetRectEmpty(rc);
        return FALSE;
    }
    /* the box of the region's part in the client area; with none, the
       region's bounding box within the client area (3.1, US47: a child
       whose frame alone was invalid got its whole client area, the
       window under one made smaller only its uncovered part) */
    SetRectRgn(hrgnTmp1, w->rcClient.left, w->rcClient.top, w->rcClient.right, w->rcClient.bottom);
    if (CombineRgn(hrgnTmp1, hrgnTmp1, w->hrgnUpdate, RGN_AND) != NULLREGION)
        GetRgnBox(hrgnTmp1, &r);
    else {
        GetRgnBox(w->hrgnUpdate, &r);
        IntersectRect(&r, &r, &w->rcClient);
    }
    OffsetRect(&r, -w->rcClient.left, -w->rcClient.top);
    if (rc)
        *rc = r;
    if (erase && (w->flags & WF_ERASEBKGND)) {
        HDC hdc = get_dc(h, FALSE, w->hrgnUpdate, 0);
        w->flags &= ~WF_ERASEBKGND;
        send_message(h, WM_ERASEBKGND, hdc, 0);
        release_dc(h, hdc);
    }
    return !IsRectEmpty(&r);
}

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
    SetRectRgn(rgn, w->rcClient.left, w->rcClient.top, w->rcClient.right, w->rcClient.bottom);
    r = CombineRgn(rgn, rgn, w->hrgnUpdate, RGN_AND);
    OffsetRgn(rgn, -w->rcClient.left, -w->rcClient.top);
    (void)erase;
    return r;
}

/* the next window of this queue with something to paint, parents first */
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

/* the windows of this queue waiting to paint that do not show (hidden,
   or inside a hidden or minimised window) leave the paint count; they
   keep their update regions, and showing them invalidates them again */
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

BOOL paint_message(HQUEUE hq, HWND hf, MSG __far *m)
{
    HWND h;
    QUEUE __far *q = q_of(hq);
    if (!q->npaint)
        return FALSE;
    h = find_paint(hf ? hf : hwndDesktop, hq);
    if (!h) {
        if (!hf) {
            /* nothing that shows has anything to paint: what is counted
               are windows that do not show. Their counts go with their
               flags: the count was once set to 0 here with the flags
               left, and the hidden windows, destroyed later, took their
               counts from windows that did need painting (Control
               Panel's status line, left with the Color dialog's sample
               on it after the scheme box's dropped list, invalidated by
               the selection, was hidden: 2026-11-16) */
            drop_hidden_paints(hwndDesktop, hq, TRUE);
            q->npaint = 0;
            q->wakebits &= ~QS_PAINT;
        }
        return FALSE;
    }
    m->hwnd = h;
    /* a minimised window of a class with an icon gets WM_PAINTICON, which
       DefWindowProc answers by drawing the icon (3.1 SDK), wParam 1 (3.1,
       US43) */
    m->message = ((PW(h)->style & WS_MINIMIZE) && ((PCLS)PW(h)->cls)->hIcon) ? WM_PAINTICON : WM_PAINT;
    m->wParam = m->message == WM_PAINTICON;
    m->lParam = 0;
    m->time = GetTickCount();
    m->pt = ptCursor;
    return TRUE;
}

/* WM_NCPAINT: wParam 1 when the whole window is invalid, else a copy of
   the update region (3.1, US47) */
static void send_ncpaint(HWND h)
{
    PWND w = PW(h);
    if (w->hrgnUpdate && !(w->flags & WF_UPDATEALL)) {
        HRGN nc = CreateRectRgn(0, 0, 0, 0);
        CombineRgn(nc, w->hrgnUpdate, 0, RGN_COPY);
        send_message(h, WM_NCPAINT, (WPARAM)nc, 0);
        DeleteObject(nc);
    } else
        send_message(h, WM_NCPAINT, 1, 0);
}

/* a bad PAINTSTRUCT: 0, the update region left (3.1, US27) */
HDC WINAPI BeginPaint(HWND h, PAINTSTRUCT __far *ps)
{
    PWND w = valid_wnd(h);
    HRGN upd;
    BOOL erase;
    if (!w || GP_BADP(ps))
        return 0;
    HideCaret(h);
    if (w->flags & WF_UPDATENC) {
        w->flags &= ~WF_UPDATENC;
        send_ncpaint(h);
        if (!(w = valid_wnd(h)))
            return 0;
    }
    upd = CreateRectRgnIndirect(&w->rcClient);
    if (w->hrgnUpdate)
        CombineRgn(upd, upd, w->hrgnUpdate, RGN_AND);
    else if (!(w->flags & WF_INTERNALPAINT))
        SetRectRgn(upd, 0, 0, 0, 0);
    erase = (w->flags & WF_ERASEBKGND) != 0;
    w->flags &= ~WF_PAINTPENDING;
    validate_all(w);
    /* USER's own controls paint in their own area, as they did before
       GetDC gave them their parent's (CS_PARENTDC, dc.c) */
    ps->hdc = get_dc(h, FALSE, upd, ((PCLS)w->cls)->hModule == hModUser ? DCX_OWNCLIENT : 0);
    DeleteObject(upd);
    /* rcPaint is the DC's clip box, and the background is erased only
       when it is not empty; fErase is 4 when WM_ERASEBKGND answered 0
       (3.1, US47: a parent with WS_CLIPCHILDREN whose update region lies
       under its children got rcPaint 0,0,0,0 and no WM_ERASEBKGND; a
       class without a brush, fErase 4; Pietrek's InternalBeginPaint) */
    ps->fErase = 0;
    if (GetClipBox(ps->hdc, &ps->rcPaint) == NULLREGION)
        SetRectEmpty(&ps->rcPaint);
    else if (erase && !send_message(h, ((w->style & WS_MINIMIZE) && ((PCLS)w->cls)->hIcon) ?
                                    WM_ICONERASEBKGND : WM_ERASEBKGND, (WPARAM)ps->hdc, 0))
        ps->fErase = 4;
    ps->fRestore = 0;
    ps->fIncUpdate = 0;
    return ps->hdc;
}

/* a bad PAINTSTRUCT: nothing (3.1, US27) */
void WINAPI EndPaint(HWND h, const PAINTSTRUCT __far *ps)
{
    if (GP_BAD(ps))
        return;
    release_dc(h, ps->hdc);
    ShowCaret(h);
}

/* paint now: send WM_PAINT to the window (and children) if it has an
   update region */
void update_window(HWND h, BOOL children)
{
    PWND w = valid_wnd(h);
    HWND c;
    if (!w || !(w->style & WS_VISIBLE))
        return;
    if (w->flags & WF_INPAINT) {
        /* validated by hand only when the window did not call BeginPaint
           (as DispatchMessage, msg.c): one that did and invalidated itself
           while it painted keeps its new update region for the next
           WM_PAINT (StarChart's chart window does so; it draws the chart
           in that second WM_PAINT) */
        if (w->hq == cur_hq() || !booted) {
            /* (an icon's: WM_PAINTICON, as GetMessage's below; 3.1,
               US43: UpdateWindow of a window shown minimised) */
            BOOL icon = (w->style & WS_MINIMIZE) && ((PCLS)w->cls)->hIcon;
            validate_parents(w);
            w->flags |= WF_PAINTPENDING;
            send_message(h, icon ? WM_PAINTICON : WM_PAINT, icon, 0);
        }
        if ((w = valid_wnd(h)) != 0 && (w->flags & WF_INPAINT) && (w->flags & WF_PAINTPENDING) &&
            (w->hq == cur_hq() || !booted)) {
            PAINTSTRUCT ps;
            BeginPaint(h, &ps);
            EndPaint(h, &ps);
        }
        if ((w = valid_wnd(h)) != 0)
            w->flags &= ~WF_PAINTPENDING;
    }
    /* the next sibling taken before each child paints, and the walk ended
       if that one is gone or moved elsewhere: a WM_PAINT that destroyed
       its window had the loop read the freed WND's link (USER audit,
       sweep) */
    if (children && (w = valid_wnd(h)) != 0 && !(w->style & WS_MINIMIZE)) {
        HWND n;
        for (c = w->hwndChild; c; c = n) {
            n = PW(c)->hwndNext;
            update_window(c, TRUE);
            if (n && (!valid_wnd(n) || PW(n)->hwndParent != h))
                break;
        }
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

/* the window's own frame and background, if they wait */
static void send_ncpaint(HWND h);
static void sync_self(HWND h)
{
    PWND w = valid_wnd(h);
    if (!w)
        return;
    if (w->flags & WF_UPDATENC) {
        w->flags &= ~WF_UPDATENC;
        send_ncpaint(h);
        if (!(w = valid_wnd(h)))
            return;
    }
    /* the background whether any of it is invalid or not (3.1, US47: a
       window sized smaller, its client area kept, WM_ERASEBKGND with an
       empty clip box), once; answered 0, BeginPaint erases again */
    if ((w->flags & (WF_ERASEBKGND | WF_ERASEFAILED)) == WF_ERASEBKGND && w->hrgnUpdate) {
        HRGN upd = CreateRectRgnIndirect(&w->rcClient);
        HDC hdc;
        BOOL icon = (w->style & WS_MINIMIZE) && ((PCLS)w->cls)->hIcon;
        LRESULT r;
        CombineRgn(upd, upd, w->hrgnUpdate, RGN_AND);
        hdc = get_dc(h, FALSE, upd, ((PCLS)w->cls)->hModule == hModUser ? DCX_OWNCLIENT : 0);
        r = send_message(h, icon ? WM_ICONERASEBKGND : WM_ERASEBKGND, (WPARAM)hdc, 0);
        release_dc(h, hdc);
        DeleteObject(upd);
        if (!(w = valid_wnd(h)))
            return;
        if (r)
            w->flags &= ~WF_ERASEBKGND;
        else
            w->flags |= WF_ERASEFAILED;
    }
    /* nothing left in the client area: no WM_PAINT (3.1, US47: a frame
       changed, its client area kept) */
    if (w->hrgnUpdate && !(w->flags & WF_INTERNALPAINT)) {
        SetRectRgn(hrgnTmp1, w->rcClient.left, w->rcClient.top, w->rcClient.right, w->rcClient.bottom);
        if (CombineRgn(hrgnTmp1, hrgnTmp1, w->hrgnUpdate, RGN_AND) == NULLREGION)
            validate_all(w);
    }
}

/* the children sync_tree goes on to: a WS_CLIPCHILDREN window's (and
   the desktop's) alone. A plain parent's background, erased, covers its
   children's places, which paint later (3.1, US46: a child shown over a
   parent without WS_CLIPCHILDREN gave the parent WM_ERASEBKGND and the
   child nothing within the call; an MDI client shown in a frame with
   WS_CLIPCHILDREN, its maximised child WM_NCPAINT and WM_ERASEBKGND;
   DoSyncPaint's flags 4, Pietrek, read as "the clipped windows") */
static BOOL sync_kids(PWND w)
{
    return !w->hwndParent || (w->style & WS_CLIPCHILDREN);
}

/* anything waiting in the window or in the windows sync_tree visits */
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

/* the window, then those of its children it clips, in Z order (not a
   minimised window's); cross: another task's window gets WM_SYNCPAINT */
static void sync_tree(HWND h, BOOL cross)
{
    PWND w = valid_wnd(h);
    HWND c, n;
    if (!w || !sync_waits(w))
        return;
    if (cross && booted && w->hq && cur_hq() && w->hq != cur_hq()) {
        send_message(h, WM_SYNCPAINT, 0x17, 0);
        return;
    }
    if (h != hwndDesktop)
        sync_self(h);
    if (!(w = valid_wnd(h)) || (w->style & WS_MINIMIZE) || !sync_kids(w))
        return;
    for (c = w->hwndChild; c; c = n) {
        n = PW(c)->hwndNext;
        sync_tree(c, cross);
        if (n && (!valid_wnd(n) || PW(n)->hwndParent != h))
            break;
    }
}

/* SetWindowPos's, from the parent of the window it moved (cross), and
   DefWindowProc's WM_SYNCPAINT, in its own window */
void sync_paint(HWND h, BOOL cross)
{
    sync_tree(h ? h : hwndDesktop, cross);
}

void WINAPI UpdateWindow(HWND h)
{
    update_window(h, TRUE);
}

BOOL WINAPI RedrawWindow(HWND h, const RECT __far *rc, HRGN rgn, UINT flags)
{
    RECT r;
    if (!h)
        h = hwndDesktop;
    if (!valid_wnd(h))
        return FALSE;
    if (rc && gp_copy(&r, rc, sizeof r) != sizeof r)
        return FALSE;
    if (flags & RDW_INVALIDATE)
        invalidate(h, rgn, rc ? &r : 0, (flags & RDW_ERASE) != 0,
                   (flags & RDW_ALLCHILDREN) ? KIDS_ALL :
                   (flags & RDW_NOCHILDREN) ? KIDS_NONE : children_of(h),
                   (flags & RDW_FRAME) != 0);
    if (flags & RDW_INTERNALPAINT) {
        PW(h)->flags |= WF_INTERNALPAINT;
        need_paint(PW(h));
    }
    if (flags & RDW_VALIDATE) {
        PWND w;
        validate(h, rgn, rc ? &r : 0);
        /* what is still pending of the frame, the background and an
           internal paint, dropped as asked (3.1 SDK, RedrawWindow) */
        if ((w = valid_wnd(h)) != 0) {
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
    }
    /* RDW_UPDATENOW: WM_PAINT too; RDW_ERASENOW alone: the frames and
       backgrounds only (3.1 SDK; it sent WM_PAINT: USER audit, H12) */
    if (flags & RDW_UPDATENOW)
        update_window(h, !(flags & RDW_NOCHILDREN));
    else if (flags & RDW_ERASENOW)
        sync_paint(h, FALSE);
    return TRUE;
}

/* move a window's children (and theirs: rectangles are on the screen),
   their update regions with them */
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

void refresh_dcs(void);
HWND caret_window(void);

/*
 * ScrollWindow and ScrollWindowEx (3.1, US54): the bits of the scroll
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
 */
static int scroll_window(HWND h, int dx, int dy, const RECT *rc, const RECT *clip, HRGN hupd,
                         RECT *rupd, BOOL kids, BOOL inval, BOOL erase)
{
    PWND w = valid_wnd(h);
    RECT sr, cr, box;
    HRGN vis, moved, inv;
    HDC hdc;
    int ox, oy, type;
    BOOL caret;
    POINT cp;
    if (!w)
        return ERROR;
    ox = w->rcClient.left;
    oy = w->rcClient.top;
    sr = w->rcClient;
    if (rc) {
        sr = *rc;
        OffsetRect(&sr, ox, oy);
    }
    if (clip) {
        cr = *clip;
        OffsetRect(&cr, ox, oy);
    } else
        cr = sr;
    IntersectRect(&cr, &cr, &w->rcClient);
    caret = caret_window() == h;
    if (caret)
        HideCaret(h);
    vis = visible_rgn(w, TRUE, (w->style & WS_CLIPCHILDREN) && !kids);
    SetRectRgn(hrgnTmp1, cr.left, cr.top, cr.right, cr.bottom);
    CombineRgn(vis, vis, hrgnTmp1, RGN_AND);    /* what shows of the clip rectangle */
    moved = CreateRectRgnIndirect(&sr);
    inv = CreateRectRgn(0, 0, 0, 0);
    if (w->hrgnUpdate && CombineRgn(hrgnTmp1, hrgnTmp1, w->hrgnUpdate, RGN_AND) != NULLREGION) {
        /* (an update region there: all of it) */
        SetRectRgn(moved, 0, 0, 0, 0);
    } else {
        CombineRgn(moved, moved, vis, RGN_AND);
        OffsetRgn(moved, dx, dy);
        CombineRgn(moved, moved, vis, RGN_AND);
    }
    if (GetRgnBox(moved, &box) != NULLREGION) {
        /* the bits, on the screen's DC, clipped to where they land */
        hdc = get_dc(0, TRUE, 0, 0);
        if (hdc) {
            SelectClipRgn(hdc, moved);
            BitBlt(hdc, box.left, box.top, box.right - box.left, box.bottom - box.top, hdc,
                   box.left - dx, box.top - dy, SRCCOPY);
            SelectClipRgn(hdc, 0);
            release_dc(hwndDesktop, hdc);
        }
    }
    CombineRgn(inv, vis, moved, RGN_DIFF);
    /* the update region within the scroll rectangle moves */
    if (w->hrgnUpdate) {
        HRGN in = CreateRectRgnIndirect(&sr);
        CombineRgn(in, in, w->hrgnUpdate, RGN_AND);
        SetRectRgn(hrgnTmp1, sr.left, sr.top, sr.right, sr.bottom);
        CombineRgn(w->hrgnUpdate, w->hrgnUpdate, hrgnTmp1, RGN_DIFF);
        OffsetRgn(in, dx, dy);
        SetRectRgn(hrgnTmp1, cr.left, cr.top, cr.right, cr.bottom);
        CombineRgn(in, in, hrgnTmp1, RGN_AND);
        if (CombineRgn(w->hrgnUpdate, w->hrgnUpdate, in, RGN_OR) == NULLREGION &&
            !(w->flags & WF_UPDATENC))
            validate_all(w);
        DeleteObject(in);
    }
    if (kids && w->hwndChild) {
        offset_children(w, dx, dy);
        refresh_dcs();
    }
    if (caret) {
        GetCaretPos(&cp);
        if (cp.x + ox >= sr.left && cp.x + ox < sr.right && cp.y + oy >= sr.top && cp.y + oy < sr.bottom)
            SetCaretPos(cp.x + dx, cp.y + dy);
    }
    type = GetRgnBox(inv, &box);
    if (inval && type != NULLREGION)
        add_update(w, inv, erase, TRUE);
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
    DeleteObject(vis);
    DeleteObject(moved);
    DeleteObject(inv);
    if (caret)
        ShowCaret(h);
    return type;
}

/* a bad RECT: nothing (3.1, US27) */
void WINAPI ScrollWindow(HWND h, int dx, int dy, const RECT __far *rc, const RECT __far *clip)
{
    RECT r, c;
    if (!valid_wnd(h) || GP_BAD(rc) || GP_BAD(clip))
        return;
    if ((rc && gp_copy(&r, rc, sizeof r) != sizeof r) || (clip && gp_copy(&c, clip, sizeof c) != sizeof c))
        return;
    scroll_window(h, dx, dy, rc ? &r : 0, clip ? &c : 0, 0, 0, !rc, TRUE, TRUE);
}

/* ScrollWindowEx (USER.319; 3.1 SDK): flags SW_SCROLLCHILDREN (1),
   SW_INVALIDATE (2), SW_ERASE (4); the invalid part's type, ERROR for a
   bad window or RECT */
int WINAPI ScrollWindowEx(HWND h, int dx, int dy, const RECT __far *rc, const RECT __far *clip,
                          HRGN hupd, RECT __far *rupd, UINT flags)
{
    RECT r, c, u;
    int t;
    if (!valid_wnd(h) || GP_BAD(rc) || GP_BAD(clip) || GP_BAD(rupd))
        return ERROR;
    if ((rc && gp_copy(&r, rc, sizeof r) != sizeof r) || (clip && gp_copy(&c, clip, sizeof c) != sizeof c))
        return ERROR;
    t = scroll_window(h, dx, dy, rc ? &r : 0, clip ? &c : 0, hupd, &u, (flags & SW_SCROLLCHILDREN) != 0,
                      (flags & SW_INVALIDATE) != 0, (flags & SW_ERASE) != 0);
    if (rupd)
        gp_copy(rupd, &u, sizeof u);
    return t;
}

/* UNVERIFIED: w16 does not yet exclude the update region from hdc */
/* the window's update region (within its client area) taken out of the
   DC's clip region; the result's complexity, ERROR for a bad window or DC
   (US50: 3.1 gives 0 for NULLs; w16 always said SIMPLEREGION) */
int WINAPI ExcludeUpdateRgn(HDC hdc, HWND h)
{
    PWND w = valid_wnd(h);
    RECT box;
    HRGN ex, clip, cur;
    DWORD org;
    int r;
    if (!w || !hdc || GetClipBox(hdc, &box) == ERROR)
        return ERROR;
    if (!w->hrgnUpdate)
        return GetClipBox(hdc, &box);
    /* the update region's part in the client area, in the DC's device
       coordinates (its origin is the screen point GetDCOrg gives) */
    org = GetDCOrg(hdc);
    ex = CreateRectRgn(w->rcClient.left, w->rcClient.top, w->rcClient.right,
                       w->rcClient.bottom);
    clip = CreateRectRgn(0, 0, 0, 0);
    if (!ex || !clip) {
        if (ex)
            DeleteObject(ex);
        if (clip)
            DeleteObject(clip);
        return ERROR;
    }
    CombineRgn(ex, ex, w->hrgnUpdate, RGN_AND);
    /* the DC's clip region (screen coordinates), or all of it */
    cur = G_GETCLIPRGN(hdc);
    if (cur)
        CombineRgn(clip, cur, 0, RGN_COPY);
    else
        SetRectRgn(clip, -16384, -16384, 16384, 16384);  /* (room for the offset below) */
    CombineRgn(clip, clip, ex, RGN_DIFF);
    OffsetRgn(clip, -(int)LOWORD(org), -(int)HIWORD(org));
    r = SelectClipRgn(hdc, clip);
    DeleteObject(ex);
    DeleteObject(clip);
    return r;
}

/* ScrollDC: the bits of lprcScroll (the DC's clip box if NULL) moved by
   dx, dy within the DC, only where they land inside lprcClip (the same
   box if NULL); what the move uncovers there goes to hrgnUpdate and its
   bounding box to lprcUpdate (SDK). Write imports it. UNVERIFIED: parts of
   the source that are not visible (covered windows) are not added to the
   update region; coordinates are taken as the DC's logical ones */
BOOL WINAPI ScrollDC(HDC hdc, int dx, int dy, const RECT __far *scroll,
                     const RECT __far *clip, HRGN update, RECT __far *rcupdate)
{
    RECT box, src, cl, dst;
    HRGN a, b;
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
        a = CreateRectRgnIndirect(&cl);
        b = CreateRectRgnIndirect(&dst);
        if (a && b) {
            CombineRgn(a, a, b, RGN_DIFF);
            if (update)
                CombineRgn(update, a, 0, RGN_COPY);
            if (rcupdate)
                GetRgnBox(a, rcupdate);
        }
        if (a)
            DeleteObject(a);
        if (b)
            DeleteObject(b);
    }
    return TRUE;
}
