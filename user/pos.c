/**
 * @file pos.c
 * @brief Window position, size, Z order and visibility.
 *
 * SetWindowPos is the one place windows move (3.1 SDK): it asks the window
 * (WM_WINDOWPOSCHANGING), recomputes the client area (WM_NCCALCSIZE), relinks
 * the Z order, and tells it (WM_WINDOWPOSCHANGED, which DefWindowProc turns into
 * WM_MOVE and WM_SIZE). The window's bits that stay on screen are copied to its
 * new place, the rest is invalidated, and frames and backgrounds are painted
 * before WM_WINDOWPOSCHANGED (swp_paint, paint.c sync_paint; 3.1, US47).
 */
#include "user.h"

/** A window's own things changed, not its place in any way. */
#define SWP_STILL       (SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)
#define SWP_INPLACE     (SWP_STILL | SWP_NOZORDER)
/** In WM_WINDOWPOSCHANGED: the client area kept its size, its place (US43). */
#define SWP_SAMECLIENT  0x0800
#define SWP_CLIENTSTAYS 0x1000
/** Before a window is shown or hidden (2.1 SDK). */
#define WM_SETVISIBLE   0x0009
/** The atoms of USER's own classes: popup menus, icon titles. */
#define MENU_ATOM       32768u
#define TITLE_ATOM      32772u
/** An icon's window is this much larger than the icon. */
#define ICON_EDGE       4
/** The most windows that move together in the Z order (pos_group). */
#define NGRP            8

void refresh_dcs(void);                         /* dc.c */
void caret_hidden_with(HWND h);                 /* misc.c */
void byte_align(PWND w, BOOL made);             /* win.c */
void minmax(PWND w, MINMAXINFO __far *mm);
void pointer_changed(const RECT *r);            /* input.c */
extern BOOL activate_in_pos;
extern HWND hwndErrorBox;                       /* msgbox.c: SysErrorBox's */
HWND make_icon_title(HWND h);                   /* mdi.c */
void move_icon_title(HWND t, HWND h);
extern BOOL icon_title_known;
void invalidate_screen(const RECT *rc);         /* paint.c */
void invalidate_window_screen_rgn(HWND h, HRGN rgn);
void add_update_rgn(PWND w, HRGN rgn, BOOL children);
extern HWND upd_skip, upd_partial, upd_clip, upd_noclip;
void savebits_show(HWND h);                     /* savebits.c */
BOOL savebits_restore(HWND h, const RECT *oldwin);
void savebits_forget(HWND h);

HWND icon_title_of(HWND h);
void follow_icon_title(HWND h);
static void icon_title_above(HWND h);

/** One SetWindowPos call. w is good until the next message: it is taken again
 *  after each. */
typedef struct {
    HWND  h;
    PWND  w;
    HWND  after;                /* where in the Z order */
    HWND  shown;                /* the same, as the messages say it */
    UINT  flags;                /* SWP_ */
    WINDOWPOS wp;               /* the messages' */
    int   px, py;               /* a child's parent's client area */
    RECT  oldwin, oldcli;       /* its places before */
    HRGN  oldvis;               /* what of it showed before, or 0 */
    BOOL  wasvis, nowvis;       /* visible before, now */
    BOOL  wasmin;               /* an icon before */
    BOOL  icon;                 /* icon_change's, for this call */
    BOOL  client_rule;          /* max_client_rule's */
    BOOL  hold;                 /* dwp.next's: EndDeferWindowPos's */
    BOOL  restored;             /* the image under it was put back */
    BOOL  zmoved;               /* its place in the Z order changed */
    BOOL  painted;              /* something was invalidated */
    BOOL  tell;                 /* it gets WM_WINDOWPOSCHANGED */
    HWND  grp[NGRP];            /* the windows moved with it (pos_group) */
    WORD  gprev[NGRP];          /* where they were */
    int   ng, k;                /* how many, its own place among them */
} POSCALL;

/** ShowWindow's maximise: WM_SIZE by the client size (settle). */
static BOOL max_client_rule;
/** ShowWindow minimises or opens an icon: what the messages say of it (3.1,
 *  US61: 0170h, then 0130h; 0120h both times). */
static BOOL icon_change;
/** The window SetWindowPos activates, before its WM_WINDOWPOSCHANGED. */
static HWND pos_activate;

/** Alt+Esc's window going down (switch.c), and where. */
HWND pos_companion, pos_companion_after;
/** The WM_WINDOWPOSCHANGED messages held back meanwhile, or not sent. */
static int defer_changed, quiet_changed;
static WINDOWPOS deferred[NGRP + 1];
static int ndeferred;

/** EndDeferWindowPos: the WM_WINDOWPOSCHANGED of its windows held back until all
 *  of them have had WM_WINDOWPOSCHANGING and WM_NCCALCSIZE (3.1, US45); only the
 *  deferred windows' own, not those of windows their messages move. */
static struct {
    WINDOWPOS __far *held;      /* they, or NULL */
    WORD n, room;
    HWND activate;              /* its child's WM_CHILDACTIVATE, held */
    BOOL next;                  /* the next set_window_pos is one of them */
} dwp;

/* ---- small things ---- */

/** @brief The origin of a window's coordinates: a child's parent's client area,
 *         else the screen's corner. */
static void parent_org(PWND w, POINT *o)
{
    PWND p;
    o->x = o->y = 0;
    if ((w->style & WS_CHILD) && w->hwndParent) {
        p = PW(w->hwndParent);
        o->x = p->rcClient.left;
        o->y = p->rcClient.top;
    }
}

/** @brief A window's rectangle in its parent's coordinates. */
static void own_rect(PWND w, RECT __far *r)
{
    POINT o;
    parent_org(w, &o);
    *r = w->rcWindow;
    OffsetRect(r, -o.x, -o.y);
}

/** @brief The first top-level window in the Z order. */
static HWND first_top(void)
{
    return PW(hwndDesktop)->hwndChild;
}

/** @brief Whether two rectangles have the same size. */
static BOOL same_size(const RECT *a, const RECT *b)
{
    return a->right - a->left == b->right - b->left && a->bottom - a->top == b->bottom - b->top;
}

/** @brief A window's client size, as WM_SIZE has it. */
static DWORD client_size(PWND w)
{
    return MAKELONG(w->rcClient.right - w->rcClient.left, w->rcClient.bottom - w->rcClient.top);
}

/** @brief Whether a window is an icon's title. */
static BOOL is_title(HWND h)
{
    return ((PCLS)PW(h)->cls)->atom == TITLE_ATOM;
}

/** @brief Whether a window or one in it has the focus. */
static BOOL has_focus(HWND h)
{
    return hwndFocus && (hwndFocus == h || IsChild(h, hwndFocus));
}

/** @brief A top-level window's owner, if that is a top-level window; else 0. */
static HWND top_owner(PWND w)
{
    HWND o = w->hwndOwner;
    return o && valid_wnd(o) && PW(o)->hwndParent == hwndDesktop ? o : 0;
}

/** @brief How many top-level windows are above one. */
static WORD windows_above(HWND s)
{
    HWND t;
    WORD n = 0;
    for (t = first_top(); t && t != s; t = PW(t)->hwndNext)
        n++;
    return n;
}

/** @brief The next window of a walk over the top-level windows, after a message:
 *         0 if it is gone or moved elsewhere (USER audit, sweep). */
static HWND still_top(HWND n)
{
    return n && valid_wnd(n) && PW(n)->hwndParent == hwndDesktop ? n : 0;
}

/** @brief Deletes a region, if there is one. */
static void drop_rgn(HRGN r)
{
    if (r)
        DeleteObject(r);
}

/* ---- the client area ---- */

/**
 * @brief Sends WM_NCCALCSIZE (3.1, US45), and takes the client area from it.
 *
 * From SetWindowPos (pos set): wParam TRUE, rgrc[0] the new window rectangle,
 * rgrc[1] the old one and rgrc[2] the old client area, all in the parent's
 * client coordinates, and lppos the new place (the WINDOWPOS of
 * WM_WINDOWPOSCHANGING with the place filled in, flags with 1800h and what does
 * not change). Acrobat Reader 2.0's page view lays out its scroll bar and status
 * bar in its own WM_NCCALCSIZE when wParam is TRUE (w16 sent FALSE: they stayed
 * at 0,0 behind the page). From CreateWindow (screen set): wParam FALSE, the
 * window rectangle in screen coordinates. Otherwise (w16's own recalculations)
 * wParam FALSE in the parent's client coordinates.
 * @param w the window; it may be gone afterwards
 */
static void nc_calc(PWND w, const RECT *oldwin, const RECT *oldcli, WINDOWPOS *pos, BOOL screen)
{
    /* (the handle taken before: with ExtendedUserHeap HW(w) reads the
       window's memory, gone if WM_NCCALCSIZE destroyed it; USER audit,
       C11) */
    HWND h = HW(w);
    NCCALCSIZE_PARAMS p;
    POINT o;
    o.x = o.y = 0;
    if (!screen)
        parent_org(w, &o);
    p.rgrc[0] = w->rcWindow;
    OffsetRect(&p.rgrc[0], -o.x, -o.y);
    if (pos) {
        p.rgrc[1] = *oldwin;
        p.rgrc[2] = *oldcli;
        OffsetRect(&p.rgrc[1], -o.x, -o.y);
        OffsetRect(&p.rgrc[2], -o.x, -o.y);
        p.lppos = (WINDOWPOS __far *)pos;
    }
    send_message(h, WM_NCCALCSIZE, pos != 0, (LPARAM)(NCCALCSIZE_PARAMS __far *)&p);
    if ((w = valid_wnd(h)) == 0)
        return;
    OffsetRect(&p.rgrc[0], o.x, o.y);
    p.rgrc[0].right = max(p.rgrc[0].right, p.rgrc[0].left);
    p.rgrc[0].bottom = max(p.rgrc[0].bottom, p.rgrc[0].top);
    w->rcClient = p.rgrc[0];
}

/** @brief Works a window's client area out again. */
void calc_client(PWND w)
{
    nc_calc(w, 0, 0, 0, FALSE);
}

/** @brief CreateWindow's WM_NCCALCSIZE: in screen coordinates (3.1, US45: a
 *         child at 10,10 in a window whose client area starts at 24,43 was asked
 *         for 34,53,134,103). */
void calc_client_create(PWND w)
{
    nc_calc(w, 0, 0, 0, TRUE);
}

/**
 * @brief SetWindowPos's WM_NCCALCSIZE.
 *
 * lppos the place it goes to, flags with 1800h (cleared in
 * WM_WINDOWPOSCHANGED's as the client area moves or changes size), SWP_NOMOVE
 * and SWP_NOSIZE when the window keeps its place or size, and SWP_NOREDRAW when
 * it is hidden or nothing on screen changes (3.1, US45: MoveWindow to the same
 * place 181Fh, a hidden child's 181Ch, SWP_FRAMECHANGED alone 1827h).
 */
static void nc_calc_pos(POSCALL *m)
{
    const UINT nothing = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER;
    WINDOWPOS np = m->wp;       /* (the window may change it) */
    PWND w = m->w;
    np.flags = m->flags | SWP_SAMECLIENT | SWP_CLIENTSTAYS;
    if (w->rcWindow.left == m->oldwin.left && w->rcWindow.top == m->oldwin.top)
        np.flags |= SWP_NOMOVE;
    if (same_size(&w->rcWindow, &m->oldwin))
        np.flags |= SWP_NOSIZE;
    if ((!m->wasvis && !(m->flags & SWP_SHOWWINDOW)) ||
        ((np.flags & nothing) == nothing &&
         !(m->flags & (SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_HIDEWINDOW))))
        np.flags |= SWP_NOREDRAW;
    nc_calc(w, &m->oldwin, &m->oldcli, &np, FALSE);
}

/** @brief Moves a window's children (and theirs: rectangles are on the screen),
 *         their update regions with them. */
static void move_children(PWND w, int dx, int dy)
{
    PWND cw;
    HWND c;
    for (c = w->hwndChild; c; c = cw->hwndNext) {
        cw = PW(c);
        OffsetRect(&cw->rcWindow, dx, dy);
        OffsetRect(&cw->rcClient, dx, dy);
        if (cw->hrgnUpdate)
            OffsetRgn(cw->hrgnUpdate, dx, dy);
        move_children(cw, dx, dy);
    }
}

/* ---- the Z order ---- */

/** @brief Moves a window to a place in the Z order. */
static void relink(HWND h, HWND after)
{
    unlink_window(PW(h));
    link_window(PW(h), after);
}

/** @brief A window sent to the bottom goes just above its owner, and the owner
 *         with all its owned windows, in their order, to the bottom. */
static void group_down(HWND me, HWND owner)
{
    HWND s;
    int n = 0;
    unlink_window(PW(me));
    for (s = first_top(); s && PW(s)->hwndNext != owner; s = PW(s)->hwndNext)
        ;
    link_window(PW(me), first_top() == owner ? HWND_TOP : s);
    for (s = first_top(); s; s = PW(s)->hwndNext)
        if (s == owner || PW(s)->hwndOwner == owner)
            n++;
    /* each time the highest of it not moved yet (those moved are all
       under it) */
    while (n--) {
        for (s = first_top(); s && s != owner && PW(s)->hwndOwner != owner; s = PW(s)->hwndNext)
            ;
        if (!s)
            break;
        relink(s, HWND_BOTTOM);
    }
}

/** @brief Whether a window comes up with another. @param me the other @param
 *         owner its owner, or 0 */
static BOOL comes_up(HWND s, HWND me, HWND owner)
{
    HWND o = PW(s)->hwndOwner;
    return s != me && (o == me || (owner && (s == owner || o == owner)));
}

/** @brief A window brought to the top has the windows it owns put above it, in
 *         their order; an owned one, its owner and the owner's other windows
 *         come up with it, under it (TK75 "z p shown"). */
static void group_up(HWND me, HWND owner)
{
    HWND s, last;
    int n = 0, i, j;
    for (s = first_top(); s; s = PW(s)->hwndNext)
        if (comes_up(s, me, owner))
            n++;
    /* each time the lowest not moved yet goes to the top (those moved
       are the i first) */
    for (i = 0; i < n; i++) {
        for (s = first_top(), j = 0; s && j < i; s = PW(s)->hwndNext, j++)
            ;
        for (last = 0; s; s = PW(s)->hwndNext)
            if (comes_up(s, me, owner))
                last = s;
        if (!last)
            break;
        relink(last, HWND_TOP);
    }
    if (owner)
        relink(me, HWND_TOP);
}

/**
 * @brief Owned top-level windows stay with their owner (TK75 "z ..." on 3.1).
 *
 * StarWriter's floating Stylist, owned by the frame, is sent to the bottom while
 * hidden and then shown: w16 left it under the frame. The windows are moved one
 * at a time, found again each time: a list of 32 left a bigger group's rest where
 * it was (USER audit, M5).
 * @param w     the window, already moved
 * @param after where to
 */
static void owner_order(PWND w, HWND after)
{
    HWND owner = top_owner(w);
    if (after == HWND_BOTTOM) {
        if (owner)
            group_down(HW(w), owner);
    } else if (after == HWND_TOP || after == HWND_TOPMOST || after == HWND_NOTOPMOST)
        group_up(HW(w), owner);
}

/** @brief Whether a window is already where HWND_TOP puts it: first, or under
 *         topmost windows only. */
static BOOL at_top(PWND w)
{
    BOOL top = w->hwndParent == hwndDesktop;
    HWND s, h = HW(w);
    for (s = PW(w->hwndParent)->hwndChild; s && s != h; s = PW(s)->hwndNext) {
        /* (a child icon's own title just above it does not count: US46
           on 3.1, an MDI child made minimised stayed under its title) */
        if (!top && PW(s)->hwndOwner == h && is_title(s))
            continue;
        if (!top || !(PW(s)->exstyle & WS_EX_TOPMOST) || (w->exstyle & WS_EX_TOPMOST))
            return FALSE;
    }
    return s == h;
}

/* ---- the group's messages ---- */

/** @brief Adds the windows one owns to a group. @param n how many are in it
 *         @param room the most there may be @return how many are now */
static int add_owned(POSCALL *m, HWND owner, int n, int room)
{
    HWND s;
    for (s = first_top(); s && n < room; s = PW(s)->hwndNext)
        if (s != m->h && PW(s)->hwndOwner == owner && !is_title(s))
            m->grp[n++] = s;
    return n;
}

/**
 * @brief Finds a top-level window's group: the windows owner_order moves with
 *        it, in the order they end up in.
 *
 * 3.1, US43: Alt+Tab to C's owned popup Cp sent Cp WM_WINDOWPOSCHANGING, then C
 * with hwndInsertAfter Cp and SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE; their
 * WM_WINDOWPOSCHANGED in the same order after the activation; C brought up, Cp
 * first. m->grp gets them, m->k the window's own place, m->ng how many, 0 when it
 * moves alone.
 */
static void pos_group(POSCALL *m)
{
    HWND owner;
    int n = 0;
    m->ng = m->k = 0;
    if ((m->flags & SWP_NOZORDER) || m->w->hwndParent != hwndDesktop ||
        (m->after != HWND_TOP && m->after != HWND_BOTTOM))
        return;
    owner = top_owner(m->w);
    if (owner) {
        /* up: it, its owner's other windows, the owner; down: the
           owner's other windows, it, the owner */
        if (m->after == HWND_TOP)
            m->grp[n++] = m->h;
        n = add_owned(m, owner, n, NGRP - 2);
        if (m->after == HWND_BOTTOM) {
            m->k = n;
            m->grp[n++] = m->h;
        }
        m->grp[n++] = owner;
    } else if (m->after == HWND_TOP) {
        /* up: the windows it owns, then it */
        n = add_owned(m, m->h, 0, NGRP - 1);
        m->k = n;
        m->grp[n++] = m->h;
    }
    if (n < 2)
        m->k = 0;
    else
        m->ng = n;
}

/** @brief Sends a group window's WM_WINDOWPOSCHANGING; the first one's place is
 *         the moved window's. */
static void group_changing(POSCALL *m, int i)
{
    WINDOWPOS g;
    if (!valid_wnd(m->grp[i]))
        return;
    g.hwnd = m->grp[i];
    g.hwndInsertAfter = i ? m->grp[i - 1] : m->shown;
    g.x = g.y = g.cx = g.cy = 0;
    g.flags = SWP_STILL;
    send_message(g.hwnd, WM_WINDOWPOSCHANGING, 0, (LPARAM)(WINDOWPOS __far *)&g);
}

/** @brief Sends a window's WM_WINDOWPOSCHANGED, or keeps it for later. */
static void send_changed_msg(WINDOWPOS *p)
{
    if (quiet_changed)
        return;
    if (defer_changed && ndeferred < NGRP + 1)
        deferred[ndeferred++] = *p;
    else
        send_message(p->hwnd, WM_WINDOWPOSCHANGED, 0, (LPARAM)(WINDOWPOS __far *)p);
}

/** @brief A group window, if its place in the Z order changed. @return NULL if
 *         not, or if it is gone */
static PWND group_moved(POSCALL *m, int i)
{
    PWND gw = valid_wnd(m->grp[i]);
    return gw && windows_above(m->grp[i]) != m->gprev[i] ? gw : (PWND)0;
}

/** @brief Sends a group window's WM_WINDOWPOSCHANGED, when its place changed. */
static void group_changed(POSCALL *m, int i)
{
    PWND gw = group_moved(m, i);
    WINDOWPOS g;
    if (!gw)
        return;
    g.hwnd = m->grp[i];
    g.hwndInsertAfter = i ? m->grp[i - 1] : GetWindow(g.hwnd, GW_HWNDPREV);
    g.x = gw->rcWindow.left;
    g.y = gw->rcWindow.top;
    g.cx = gw->rcWindow.right - gw->rcWindow.left;
    g.cy = gw->rcWindow.bottom - gw->rcWindow.top;
    g.flags = SWP_STILL | SWP_SAMECLIENT | SWP_CLIENTSTAYS;
    send_changed_msg(&g);
}

/** @brief Has the screen drawn again where a group window went in the Z order
 *         (what it covers now, what it covered before). */
static void group_invalidate(POSCALL *m, int i)
{
    PWND gw = group_moved(m, i);
    if (gw && is_visible(gw))
        invalidate_screen(&gw->rcWindow);
}

/* ---- what is painted ----
   What SetWindowPos invalidates, as on 3.1 (US47). The window's bits that
   stay on screen are copied to its new place (all of it when its size
   stays, else its client area; none with SWP_NOCOPYBITS, from or to an
   icon, or across a CS_HREDRAW / CS_VREDRAW size change), and the rest
   of the old and new places is invalidated: in the window (the whole
   window when it was hidden, or sized with nothing kept) and in its
   parent and the parent's other children (top-level windows less those
   above them). A window only moved in the Z order invalidates in itself
   what it shows now and did not, and in the others what it showed and no
   longer does. A window shown gives its place to its parent alone (a
   child shown over a sibling: the sibling got nothing). */

/** @brief Copies the screen's bits within a region, from dx, dy before. */
static void copy_bits(HRGN to, int dx, int dy)
{
    RECT b;
    HDC hdc;
    if ((!dx && !dy) || GetRgnBox(to, &b) == NULLREGION)
        return;
    /* (through the screen's DC from the cache, its visible region the
       bits kept: w16's GDI stopped in BitBlt on USER's own screen DC
       with a clip region selected) */
    hdc = get_dc(hwndDesktop, TRUE, to, 0);
    if (!hdc)
        return;
    BitBlt(hdc, b.left, b.top, b.right - b.left, b.bottom - b.top, hdc, b.left - dx, b.top - dy,
           SRCCOPY);
    release_dc(hwndDesktop, hdc);
}

/** @brief Moves the window's bits that stay to their new place. @param newvis
 *         what of it shows now @return where they are, a region, the caller's to
 *         delete */
static HRGN keep_bits(POSCALL *m, HRGN newvis)
{
    HRGN kept = CreateRectRgn(0, 0, 0, 0), t;
    const RECT *oc = &m->oldcli;
    PWND w = m->w;
    RECT c = w->rcClient;
    int dx, dy;
    UINT cs;
    if (!m->wasvis || !m->nowvis || !m->oldvis || (m->flags & SWP_NOCOPYBITS) || m->wasmin ||
        (w->style & WS_MINIMIZE))
        return kept;
    if (same_size(&m->oldwin, &w->rcWindow) && !(m->flags & SWP_FRAMECHANGED)) {
        dx = w->rcWindow.left - m->oldwin.left;
        dy = w->rcWindow.top - m->oldwin.top;
        CombineRgn(kept, m->oldvis, 0, RGN_COPY);
        OffsetRgn(kept, dx, dy);
    } else {
        cs = ((PCLS)w->cls)->style;
        if (((cs & CS_HREDRAW) && oc->right - oc->left != c.right - c.left) ||
            ((cs & CS_VREDRAW) && oc->bottom - oc->top != c.bottom - c.top))
            return kept;
        dx = c.left - oc->left;
        dy = c.top - oc->top;
        t = CreateRectRgnIndirect(oc);
        CombineRgn(kept, m->oldvis, t, RGN_AND);
        OffsetRgn(kept, dx, dy);
        SetRectRgn(t, c.left, c.top, c.right, c.bottom);
        CombineRgn(kept, kept, t, RGN_AND);
        DeleteObject(t);
    }
    CombineRgn(kept, kept, newvis, RGN_AND);
    copy_bits(kept, dx, dy);
    return kept;
}

/** @brief Invalidates a region of the screen in the window, as a part of it.
 *         @return whether there is any */
static BOOL invalidate_part(HWND h, HRGN r)
{
    RECT b;
    if (GetRgnBox(r, &b) == NULLREGION)
        return FALSE;
    upd_partial = h;
    invalidate_window_screen_rgn(h, r);
    upd_partial = 0;
    return TRUE;
}

/** @brief Invalidates what the window uncovered or came to, in its parent and
 *         the parent's other children. @param r it; changed @return whether
 *         there is any */
static BOOL invalidate_others(POSCALL *m, HRGN r, HRGN newvis)
{
    PWND w = m->w, p = PW(w->hwndParent);
    BOOL clipped;
    RECT b;
    /* (a top-level window shown hides the desktop under it: nothing
       there to paint, and an image kept under another window there
       stays, savebits.c) */
    if (!p || (!m->wasvis && !p->hwndParent))
        return FALSE;
    /* (in a WS_CLIPCHILDREN parent a WS_CLIPSIBLINGS child's own region
       stays its own: US47 on 3.1, such a child grown or brought up gave
       its parent and sibling nothing; the others get what it uncovered) */
    clipped = m->wasvis && p->hwndParent && (p->style & WS_CLIPCHILDREN) &&
              (w->style & WS_CLIPSIBLINGS);
    if (clipped) {
        if (m->oldvis && !(m->restored && !m->nowvis))
            CombineRgn(r, m->oldvis, newvis, RGN_DIFF);
        else
            SetRectRgn(r, 0, 0, 0, 0);
    }
    if (GetRgnBox(r, &b) == NULLREGION)
        return FALSE;
    upd_skip = m->h;
    if (clipped)
        upd_clip = HW(p);
    /* (a child shown: its parent gets its place whatever the other
       children cover, US47 on 3.1) */
    if (!m->wasvis)
        upd_noclip = HW(p);
    add_update_rgn(p, r, m->wasvis);
    upd_skip = upd_clip = upd_noclip = 0;
    return TRUE;
}

/** @brief Moves the bits that stay, and invalidates the rest ("what is painted"
 *         above). @return whether anything was invalidated */
static BOOL swp_paint(POSCALL *m)
{
    PWND w = m->w;
    BOOL sized = !same_size(&m->oldwin, &w->rcWindow), any;
    HRGN newvis = m->nowvis ? visible_rgn(w, FALSE, FALSE) : CreateRectRgn(0, 0, 0, 0);
    HRGN kept = keep_bits(m, newvis), r = CreateRectRgn(0, 0, 0, 0);
    RECT b;
    if (m->wasvis && m->nowvis && EqualRect(&m->oldwin, &w->rcWindow) &&
        !(m->flags & SWP_FRAMECHANGED)) {
        /* the Z order alone */
        CombineRgn(r, newvis, m->oldvis, RGN_DIFF);
        any = invalidate_part(m->h, r);
        CombineRgn(kept, m->oldvis, newvis, RGN_DIFF);
        CombineRgn(r, r, kept, RGN_OR);
    } else {
        if (m->oldvis)
            CombineRgn(r, m->oldvis, newvis, RGN_OR);
        else
            CombineRgn(r, newvis, 0, RGN_COPY);
        CombineRgn(r, r, kept, RGN_DIFF);
        /* (the image under it put back: nothing uncovered) */
        if (m->restored && !m->nowvis)
            SetRectRgn(r, 0, 0, 0, 0);
        any = FALSE;
        if (m->nowvis) {
            if (!m->wasvis || ((sized || m->wasmin != ((w->style & WS_MINIMIZE) != 0)) &&
                               GetRgnBox(kept, &b) == NULLREGION)) {
                invalidate(m->h, 0, 0, TRUE, TRUE, TRUE);
                any = TRUE;
            } else
                any = invalidate_part(m->h, r);
        }
    }
    if (invalidate_others(m, r, newvis))
        any = TRUE;
    DeleteObject(r);
    DeleteObject(kept);
    DeleteObject(newvis);
    return any;
}

/* ---- SetWindowPos, step by step ---- */

/**
 * @brief hwndInsertAfter as the place it goes (3.1, US43).
 *
 * A top-level window brought up goes under the switch window (#32771, always
 * above the others: switch.c), one sent down under the last window.
 */
static HWND shown_place(const POSCALL *m)
{
    HWND s, last = 0;
    if ((m->flags & SWP_NOZORDER) || m->w->hwndParent != hwndDesktop)
        return m->after;
    if (m->after == HWND_TOP && !(m->w->exstyle & WS_EX_TOPMOST)) {
        /* a window with an icon title (shown, or hidden since it was
           restored): under it, as it goes up first (3.1, US43) */
        if ((s = icon_title_of(m->h)) != 0)
            return s;
        for (s = first_top(); s && s != m->h && (PW(s)->exstyle & WS_EX_TOPMOST);
             s = PW(s)->hwndNext)
            last = s;
        /* (the switch window, out of w16's Z order while hidden:
           switch.c) */
        return last || m->h == hwndSwitch ? last : hwndSwitch;
    }
    if (m->after == HWND_BOTTOM) {
        for (s = first_top(); s; s = PW(s)->hwndNext)
            if (s != m->h)
                last = s;
        if (last)
            return last;
    }
    return m->after;
}

/** @brief Sends the window its WM_WINDOWPOSCHANGING. It may change m->wp. */
static void ask_window(POSCALL *m)
{
    const UINT kinds = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW | SWP_HIDEWINDOW |
                       SWP_FRAMECHANGED;
    /* (SWP_FRAMECHANGED alone too: US46 on 3.1, DrawMenuBar's 0037h) */
    if ((m->flags & (kinds | SWP_NOACTIVATE)) == SWP_INPLACE)
        return;
    if (m->icon)
        m->wp.flags = (m->flags & ~SWP_NOZORDER) |
                      ((m->w->style & WS_MINIMIZE) ? SWP_SHOWWINDOW : 0);
    send_message(m->h, WM_WINDOWPOSCHANGING, 0, (LPARAM)(WINDOWPOS __far *)&m->wp);
    if (m->icon)
        m->wp.flags = (m->wp.flags & ~SWP_SHOWWINDOW) |
                      (m->flags & (SWP_NOZORDER | SWP_SHOWWINDOW));
}

/**
 * @brief The WM_WINDOWPOSCHANGING of the window and its group; takes over what
 *        they answer.
 *
 * Not with 0400h (SWP_NOSENDCHANGING: not in the 3.1 SDK, but 3.1 honours it,
 * US54).
 * @return FALSE if the window is gone
 */
static BOOL ask(POSCALL *m)
{
    HWND before;
    int i;
    for (i = 0; i < m->k; i++)
        group_changing(m, i);
    if ((m->w = valid_wnd(m->h)) == 0)
        return FALSE;
    if (!(m->flags & SWP_NOSENDCHANGING)) {
        before = m->k > 0 ? m->grp[m->k - 1] : m->shown;
        m->wp.hwndInsertAfter = before;
        ask_window(m);
        if (m->wp.hwndInsertAfter == before)
            m->wp.hwndInsertAfter = m->shown;
        if (!valid_wnd(m->h))
            return FALSE;
    }
    for (i = m->k + 1; i < m->ng; i++)
        group_changing(m, i);
    if ((m->w = valid_wnd(m->h)) == 0)
        return FALSE;
    m->flags = m->wp.flags;
    if (m->wp.hwndInsertAfter != m->shown)
        m->after = m->wp.hwndInsertAfter;
    return TRUE;
}

/** @brief Notes how things are before the move, and fills the place in. */
static void note_old(POSCALL *m)
{
    PWND w = m->w;
    int i;
    if (m->flags & SWP_NOMOVE) {
        m->wp.x = w->rcWindow.left - m->px;
        m->wp.y = w->rcWindow.top - m->py;
    }
    if (m->flags & SWP_NOSIZE) {
        m->wp.cx = w->rcWindow.right - w->rcWindow.left;
        m->wp.cy = w->rcWindow.bottom - w->rcWindow.top;
    }
    /* (the tracking sizes: DefWindowProc's WM_WINDOWPOSCHANGING, defwnd.c) */
    m->wp.cx = max(m->wp.cx, 0);
    m->wp.cy = max(m->wp.cy, 0);
    m->oldwin = w->rcWindow;
    m->oldcli = w->rcClient;
    m->wasvis = is_visible(w);
    if (m->wasvis && !(m->flags & SWP_NOREDRAW))
        m->oldvis = visible_rgn(w, FALSE, FALSE);
    for (i = 0; i < m->ng; i++)
        m->gprev[i] = valid_wnd(m->grp[i]) ? windows_above(m->grp[i]) : 0;
}

/** @brief Moves the window in the Z order, its group with it. */
static void restack(POSCALL *m)
{
    PWND w = m->w;
    BOOL top = w->hwndParent == hwndDesktop;
    HWND after = m->after, oldnext = w->hwndNext;
    WORD was;
    if (m->flags & SWP_NOZORDER)
        return;
    if (top && after == HWND_TOPMOST)
        w->exstyle |= WS_EX_TOPMOST;
    else if (top && after == HWND_NOTOPMOST)
        w->exstyle &= ~WS_EX_TOPMOST;
    if (after == m->h || !w->hwndParent || (after == HWND_TOP && !m->ng && at_top(w)))
        return;
    was = top ? windows_above(m->h) : 0;
    relink(m->h, after == HWND_TOPMOST || after == HWND_NOTOPMOST ? HWND_TOP : after);
    if (top)
        owner_order(w, after);
    /* (a top-level window put back where it was has not moved: 3.1,
       US43, SetWindowPos(HWND_TOP) of the window already on top sent no
       WM_WINDOWPOSCHANGED; nor has a child sent to the bottom it is at:
       US46 on 3.1, SetWindowPos(HWND_BOTTOM) of a child sent it
       WM_WINDOWPOSCHANGING alone, and so for an MDI child sent down under
       the one activated in its place) */
    m->zmoved = top ? windows_above(m->h) != was : w->hwndNext != oldnext;
}

/**
 * @brief Alt+Esc: the window going down (3.1, US43; switch.c).
 *
 * Its WM_WINDOWPOSCHANGING comes after this one's and its group's, its
 * WM_WINDOWPOSCHANGED after this one's; Alt+Shift+Esc: the old one goes under
 * this one's group, with none.
 * @return FALSE if the window is gone
 */
static BOOL move_companion(POSCALL *m)
{
    HWND c = pos_companion, after = pos_companion_after;
    BOOL quiet = after != HWND_BOTTOM;
    if (!c || c == m->h)
        return TRUE;
    pos_companion = 0;
    if (quiet)
        after = m->ng ? m->grp[m->ng - 1] : m->h;
    defer_changed++;
    quiet_changed += quiet;
    set_window_pos(c, after, 0, 0, 0, 0, SWP_STILL);
    quiet_changed -= quiet;
    defer_changed--;
    m->w = valid_wnd(m->h);
    return m->w != 0;
}

/**
 * @brief Moves and sizes the window: its rectangles, its children, its update
 *        region.
 *
 * WM_NCCALCSIZE only for a call that may size it (3.1, US45: a move with
 * SWP_NOSIZE gets none, its client area moves with it; MoveWindow to the same
 * size does get one). The children go with the client area: a menu bar given
 * with SetMenu moves it down (StarOffice's frames get their menu after their MDI
 * client is made: the client stayed under the caption, 19 pixels too high, and
 * StarWriter laid out its style tree from that).
 * @return FALSE if the window is gone
 */
static BOOL place(POSCALL *m)
{
    BOOL moves = (m->flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE);
    int x = m->wp.x + m->px, y = m->wp.y + m->py;
    PWND w = m->w;
    if (!moves && !(m->flags & SWP_FRAMECHANGED))
        return TRUE;
    if (moves)
        SetRect(&w->rcWindow, x, y, x + m->wp.cx, y + m->wp.cy);
    if (!(m->flags & SWP_NOSIZE) || (m->flags & SWP_FRAMECHANGED))
        nc_calc_pos(m);
    else
        OffsetRect(&w->rcClient, x - m->oldwin.left, y - m->oldwin.top);
    if ((w = m->w = valid_wnd(m->h)) == 0)
        return FALSE;
    if (moves)
        byte_align(w, FALSE);
    if (w->rcClient.left != m->oldcli.left || w->rcClient.top != m->oldcli.top)
        move_children(w, w->rcClient.left - m->oldcli.left, w->rcClient.top - m->oldcli.top);
    if (moves && w->hrgnUpdate)
        OffsetRgn(w->hrgnUpdate, w->rcWindow.left - m->oldwin.left,
                  w->rcWindow.top - m->oldwin.top);
    return TRUE;
}

/**
 * @brief Shows or hides the window: WS_VISIBLE, and what is kept under it.
 *
 * Hidden, the image under a CS_SAVEBITS window comes back now, before another
 * window is activated and comes up over its place (Windows Write's File > Open
 * box: the owner, brought up first, hid the place from the image, and the box
 * stayed on screen).
 *
 * The caret of a window hidden here no longer shows: what was under the window
 * comes back (the image put back, or painted again) without it. Left counted as
 * shown, it was drawn again over the image through a DC whose visible region was
 * still the window's, and stayed there: Control Panel's Keyboard dialog, closed
 * while its scroll bar's gray caret was on, left the thumb over the icon list
 * (boot-test control, tree, KRNL286 only, where the blink phase fell that way).
 *
 * The focus stays (US46 on 3.1, SetWindowPos(SWP_HIDEWINDOW) of a child with the
 * focus left it there, US47 of a top-level window too, no WM_KILLFOCUS), and the
 * active window hidden here stays the active one; ShowWindow(SW_HIDE) moves
 * both (hide).
 */
static void show_or_hide(POSCALL *m)
{
    PWND w = m->w;
    if (m->flags & SWP_SHOWWINDOW) {
        if (!(w->style & WS_CHILD) && (((PCLS)w->cls)->style & CS_SAVEBITS))
            savebits_show(m->h);
        w->style |= WS_VISIBLE;
    }
    if (m->flags & SWP_HIDEWINDOW) {
        w->style &= ~WS_VISIBLE;
        caret_hidden_with(m->h);
        refresh_dcs();
        if (m->wasvis)
            m->restored = savebits_restore(m->h, &m->oldwin);
    }
    m->nowvis = is_visible(w);
}

/**
 * @brief Fills WM_WINDOWPOSCHANGED's WINDOWPOS in: what this call did, decided
 *        now.
 *
 * The messages sent below (WM_SIZE and WM_MOVE held back since CreateWindow,
 * WM_CHILDACTIVATE) can make the window move itself, and that move has a
 * WM_WINDOWPOSCHANGED of its own. w16 compared the place at the end with the one
 * before, so a window shown for the first time that moved itself on its first
 * WM_MOVE got a second WM_MOVE from this call's message, and moved again:
 * QuickTime's movie window, shown by its player, went 32 pixels further right
 * than on 3.1.
 *
 * A child asked to the top it is already at gets none (TK75 on 3.1,
 * SetWindowPos(HWND_TOP, SWP_NOMOVE | SWP_NOSIZE) of the only child sent
 * WM_WINDOWPOSCHANGING and WM_CHILDACTIVATE alone).
 */
static void settle(POSCALL *m)
{
    WINDOWPOS *p = &m->wp;
    PWND w = m->w;
    p->x = w->rcWindow.left - m->px;
    p->y = w->rcWindow.top - m->py;
    p->cx = w->rcWindow.right - w->rcWindow.left;
    p->cy = w->rcWindow.bottom - w->rcWindow.top;
    p->flags = m->flags & ~(SWP_NOMOVE | SWP_NOSIZE);
    m->tell = !EqualRect(&m->oldwin, &w->rcWindow) || m->zmoved ||
              (m->flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW | SWP_FRAMECHANGED));
    /* moved or sized: the window or its client area (US18: on 3.1 a
       scroll bar a window's WM_SIZE takes away gives it a second WM_SIZE
       with the larger client area; w16 sent none, and Program Manager's
       group maximised from its icon kept its scroll bars) */
    if (m->oldwin.left == w->rcWindow.left && m->oldwin.top == w->rcWindow.top &&
        m->oldcli.left == w->rcClient.left && m->oldcli.top == w->rcClient.top)
        p->flags |= SWP_NOMOVE;
    /* (when ShowWindow maximises, the client area's size alone decides:
       TK75 "all0 sv showmax" on 3.1, an MDI child maximised in a 0 x 0
       client went from 102 x 26 to 102 x 27, its client area 94 x 0 both
       times, and got no WM_SIZE, so its client did not count it maximised
       yet; elsewhere a new window size with the same client area does get
       one: US34's 2-pixel lists) */
    if ((m->client_rule || same_size(&m->oldwin, &w->rcWindow)) &&
        same_size(&m->oldcli, &w->rcClient))
        p->flags |= SWP_NOSIZE;
}

/** @brief What changed on the screen: the pointer over it, the images kept under
 *         windows, the painting. */
static void redraw_moved(POSCALL *m)
{
    BOOL moved = !EqualRect(&m->oldwin, &m->w->rcWindow);
    refresh_dcs();
    if (!m->wasvis && !m->nowvis)
        return;
    /* (not for popup menus: a menu opened under the pointer from the
       keyboard keeps its first item selected) */
    if ((moved || m->wasvis != m->nowvis || !(m->flags & SWP_NOZORDER) ||
         (m->flags & SWP_FRAMECHANGED)) && ((PCLS)m->w->cls)->atom != MENU_ATOM) {
        pointer_changed(&m->oldwin);
        if (moved)
            pointer_changed(&m->w->rcWindow);
    }
    if (moved && m->wasvis && m->nowvis)
        savebits_forget(m->h);
    if (!(m->flags & SWP_NOREDRAW))
        m->painted = swp_paint(m);
}

/** @brief Activates the window within the call. @return FALSE if it is gone */
static BOOL activate_moved(POSCALL *m)
{
    activate_in_pos = !(m->flags & SWP_NOZORDER);
    activate_window(m->h, FALSE);
    activate_in_pos = FALSE;
    m->w = valid_wnd(m->h);
    return m->w != 0;
}

/**
 * @brief WM_WINDOWPOSCHANGED's flags for what stayed.
 *
 * The client area kept its size, its place: 0800h, 1000h (3.1, US43: 1803h for a
 * window only brought up; US45: 0815h for a window moved, 1006h for one sized in
 * place). Decided before WM_CHILDACTIVATE, whose MDI activation can move the
 * window (US46 on 3.1: the MDI child brought up in a destroyed maximised one's
 * place, maximised in its WM_CHILDACTIVATE, 180Bh with its old place).
 */
static void flag_kept(POSCALL *m)
{
    PWND w = m->w;
    UINT f = m->wp.flags;
    if (m->oldcli.left == w->rcClient.left && m->oldcli.top == w->rcClient.top)
        f |= SWP_CLIENTSTAYS;
    if (same_size(&m->oldcli, &w->rcClient))
        f |= SWP_SAMECLIENT;
    /* (and SWP_NOREDRAW for a window hidden before and after: US45, a
       hidden child moved, 001Ch) */
    if (!m->wasvis && !m->nowvis)
        f |= SWP_NOREDRAW;
    /* (and SWP_NOZORDER for a place in the Z order asked for that it had
       already: US46 on 3.1, an MDI child maximised with HWND_TOP while on
       top, 0020h, then 002Ch) */
    if (!m->zmoved)
        f |= SWP_NOZORDER;
    if (m->icon)
        f &= ~SWP_NOZORDER;
    m->wp.flags = f;
}

/**
 * @brief A child placed without SWP_NOACTIVATE: WM_CHILDACTIVATE, which
 *        DefMDIChildProc turns into the MDI child's activation, whether anything
 *        changed or not.
 *
 * TK75 on 3.1: SetWindowPos of a plain child with SWP_NOMOVE | SWP_NOSIZE |
 * SWP_NOZORDER sent WM_WINDOWPOSCHANGING and WM_CHILDACTIVATE; with
 * SWP_SHOWWINDOW, WM_CHILDACTIVATE before WM_WINDOWPOSCHANGED; ShowWindow's
 * maximise, minimise and restore send it, its show and hide and MoveWindow do
 * not; US18: WM_MDIMAXIMIZE or ShowWindow SW_SHOWMAXIMIZED on a child that is
 * not the active one activates it before its WM_SIZE.
 *
 * In EndDeferWindowPos after every window's WM_WINDOWPOSCHANGING (US46 on 3.1,
 * the MDI child brought up in a destroyed one's place and the destroyed one sent
 * down, both WM_WINDOWPOSCHANGING, then the first one's WM_CHILDACTIVATE).
 */
static void child_activate(POSCALL *m)
{
    if ((m->flags & SWP_NOACTIVATE) || !(m->w->style & WS_CHILD))
        return;
    if (m->hold && dwp.held)
        dwp.activate = m->h;
    else
        send_message(m->h, WM_CHILDACTIVATE, 0, 0);
}

/**
 * @brief Has an icon's title follow it.
 *
 * An icon moved in the Z order takes its title along, just above it (3.1: a
 * minimised Calculator sent to the bottom left its title under Program Manager
 * with it; w16's stayed on top: boot-test case taskman. TM1 and TM2 on 3.1 list a
 * title right before its icon). A top-level icon's only: an MDI child's icon
 * brought up stays above its title (US46 on 3.1, the icon brought up in a
 * destroyed child's place and the child sent to the bottom under the title).
 */
static void title_follows(POSCALL *m)
{
    PWND w = valid_wnd(m->h);
    if (w && (w->style & WS_MINIMIZE) && !(m->flags & SWP_NOMOVE))
        follow_icon_title(m->h);
    if (m->zmoved && (w = valid_wnd(m->h)) != 0 && (w->style & WS_MINIMIZE) &&
        !(w->style & WS_CHILD))
        icon_title_above(m->h);
}

/** @brief Sends the WM_SIZE and WM_MOVE CreateWindow held back, after the first
 *         show's WM_WINDOWPOSCHANGED (3.1, US61). @return FALSE if the window
 *         went meanwhile */
static BOOL send_held_size(HWND h)
{
    PWND w = valid_wnd(h);
    POINT o;
    if (!w || !(w->flags & WF_SENDSIZE))
        return TRUE;
    parent_org(w, &o);
    w->flags &= ~WF_SENDSIZE;
    send_message(h, WM_SIZE, (w->style & WS_MINIMIZE) ? SIZE_MINIMIZED :
                 (w->style & WS_MAXIMIZE) ? SIZE_MAXIMIZED : SIZE_RESTORED, client_size(w));
    if (!(w = valid_wnd(h)))
        return FALSE;
    send_message(h, WM_MOVE, 0, MAKELONG(w->rcClient.left - o.x, w->rcClient.top - o.y));
    return valid_wnd(h) != 0;
}

/** @brief Sends the WM_WINDOWPOSCHANGED messages kept (move_companion). */
static void flush_deferred(void)
{
    int n = ndeferred, i;
    if (defer_changed || !n)
        return;
    ndeferred = 0;
    for (i = 0; i < n; i++)
        send_message(deferred[i].hwnd, WM_WINDOWPOSCHANGED, 0,
                     (LPARAM)(WINDOWPOS __far *)&deferred[i]);
}

/** @brief Tells the window and its group what was done, in 3.1's order. @return
 *         FALSE if the window went meanwhile */
static BOOL tell_changed(POSCALL *m)
{
    int i;
    for (i = 0; i < m->k; i++)
        group_changed(m, i);
    if (m->tell && valid_wnd(m->h)) {
        if (m->hold && dwp.held && dwp.n < dwp.room)
            dwp.held[dwp.n++] = m->wp;
        else
            send_changed_msg(&m->wp);
    }
    if ((m->flags & SWP_SHOWWINDOW) && !send_held_size(m->h))
        return FALSE;
    for (i = m->k + 1; i < m->ng; i++)
        group_changed(m, i);
    flush_deferred();
    return TRUE;
}

/** @brief Keeps a SysErrorBox over everything while it is up, as 3.1's
 *         system-modal one: another top-level window brought up meanwhile goes
 *         under it (W32UT started again from Program Manager's Run: its File
 *         Error box came up before Program Manager took the activation back, and
 *         Program Manager covered it). */
static void error_box_up(const POSCALL *m)
{
    PWND w;
    if (hwndErrorBox && m->h != hwndErrorBox && valid_wnd(hwndErrorBox) &&
        !(m->flags & SWP_NOZORDER) && (w = valid_wnd(m->h)) != 0 && !(w->style & WS_CHILD))
        set_window_pos(hwndErrorBox, HWND_TOP, 0, 0, 0, 0, SWP_STILL);
}

/** @brief Starts a call: the window, the flags that mean something. @return
 *         FALSE for a window that cannot be moved */
static BOOL pos_begin(POSCALL *m, HWND h, HWND after, UINT flags)
{
    PWND w = valid_wnd(h);
    POINT o;
    m->icon = icon_change;
    m->client_rule = max_client_rule;
    m->hold = dwp.next;
    max_client_rule = icon_change = dwp.next = FALSE;   /* (one call's only) */
    if (!w || h == hwndDesktop)
        return FALSE;
    if (w->style & WS_VISIBLE)
        flags &= ~SWP_SHOWWINDOW;
    else
        flags &= ~SWP_HIDEWINDOW;
    m->h = h;
    m->w = w;
    m->after = after;
    m->flags = flags;
    m->wasmin = (w->style & WS_MINIMIZE) != 0;
    m->oldvis = 0;
    m->restored = m->zmoved = m->painted = FALSE;
    parent_org(w, &o);
    m->px = o.x;
    m->py = o.y;
    m->shown = shown_place(m);
    return TRUE;
}

/** @brief What follows the move: activation, titles, painting, messages. */
static void pos_finish(POSCALL *m)
{
    int i;
    if ((m->flags & SWP_SHOWWINDOW) && !(m->flags & SWP_NOACTIVATE) &&
        !(m->w->style & WS_CHILD) && !activate_moved(m))
        return;
    flag_kept(m);
    child_activate(m);
    title_follows(m);
    if (!(m->w = valid_wnd(m->h)))
        return;
    /* SetWindowPos activating it: the activation between
       WM_WINDOWPOSCHANGING and WM_WINDOWPOSCHANGED (3.1, US43: Alt+Tab's
       SetWindowPos, the window's WM_WINDOWPOSCHANGING, WH_CBT's
       HCBT_ACTIVATE, the old window's deactivation, the new one's
       activation, then its WM_WINDOWPOSCHANGED) */
    if (pos_activate == m->h) {
        pos_activate = 0;
        if (!(m->w->style & WS_CHILD) && is_visible(m->w) && m->h != hwndActive &&
            !activate_moved(m))
            return;
    }
    for (i = 0; i < m->ng; i++)
        if (i != m->k)
            group_invalidate(m, i);
    /* the frames and backgrounds of what changed on screen painted now,
       before WM_WINDOWPOSCHANGED (3.1, US47; EndDeferWindowPos's after
       all its windows) */
    if (m->painted && !(m->hold && dwp.held))
        sync_paint(m->w->hwndParent, TRUE);
    if (valid_wnd(m->h) && tell_changed(m))
        error_box_up(m);
}

/**
 * @brief SetWindowPos, without its activation of a window already shown.
 * @param h     the window
 * @param after where in the Z order: a window, or HWND_
 * @param x, y  the place, in the parent's client coordinates for a child
 * @param cx, cy the size
 * @param flags SWP_
 * @return FALSE for a bad window, or one destroyed before it moved
 */
BOOL set_window_pos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    POSCALL m;
    BOOL ok;
    if (!pos_begin(&m, h, after, flags))
        return FALSE;
    /* the caller's values as given: 0,0 0x0 for SWP_NOMOVE | SWP_NOSIZE
       (3.1, US43: SetWindowPos(HWND_TOP, 0, 0, 0, 0, ...)) */
    m.wp.hwnd = h;
    m.wp.hwndInsertAfter = m.shown;
    m.wp.x = x;
    m.wp.y = y;
    m.wp.cx = cx;
    m.wp.cy = cy;
    m.wp.flags = m.flags;
    pos_group(&m);
    if (!ask(&m))
        return FALSE;
    note_old(&m);
    restack(&m);
    ok = move_companion(&m) && place(&m);
    if (ok) {
        show_or_hide(&m);
        settle(&m);
        redraw_moved(&m);
    }
    drop_rgn(m.oldvis);         /* (it stayed when the window went: USER audit, H7) */
    if (ok)
        pos_finish(&m);
    return ok;
}

/**
 * @brief USER.232.
 *
 * Without SWP_NOACTIVATE a shown top-level window is activated, whether it is
 * shown now or was already (3.1 SDK; US24 on 3.1: with an icon active,
 * SetWindowPos of the main window with SWP_SHOWWINDOW, with SWP_NOZORDER and
 * with neither made it active, with SWP_NOACTIVATE not. Microsoft's WINOLDAP
 * comes back to the Windows application that way; w16 activated only a window
 * being shown, and the DOS program's icon stayed active). Here for the API only:
 * USER's own calls are as they were (UNVERIFIED which of them 3.1 makes without
 * SWP_NOACTIVATE).
 */
BOOL WINAPI SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    PWND w = valid_wnd(h);
    BOOL r;
    if (w && !(flags & (SWP_NOACTIVATE | SWP_HIDEWINDOW | SWP_SHOWWINDOW)) && !(w->style & WS_CHILD))
        pos_activate = h;
    r = set_window_pos(h, after, x, y, cx, cy, flags);
    pos_activate = 0;
    w = valid_wnd(h);
    if (r && w && !(flags & (SWP_NOACTIVATE | SWP_HIDEWINDOW)) && !(w->style & WS_CHILD) &&
        is_visible(w) && h != hwndActive)
        activate_window(h, FALSE);
    return r;
}

/** @brief USER.56. repaint FALSE is SWP_NOREDRAW for a child only (3.1, US47: a
 *         top-level window moved with FALSE got 0014h and painted as with TRUE; a
 *         child 001Ch and nothing). */
BOOL WINAPI MoveWindow(HWND h, int x, int y, int cx, int cy, BOOL repaint)
{
    PWND w = valid_wnd(h);
    UINT quiet = !repaint && w && (w->style & WS_CHILD) ? SWP_NOREDRAW : 0;
    return set_window_pos(h, 0, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE | quiet);
}

/**
 * @brief USER.45.
 *
 * A child: SetWindowPos to the top without SWP_NOACTIVATE, so it gets
 * WM_CHILDACTIVATE, hidden or not, and an MDI child is activated (TK75 on 3.1:
 * "all sv bring", "p bring hidden"; StarChart brings its new hidden document
 * window to the top and waits for that activation before it shows and maximises
 * the window and draws the chart).
 */
BOOL WINAPI BringWindowToTop(HWND h)
{
    PWND w = valid_wnd(h);
    if (!w)
        return FALSE;
    if (w->style & WS_CHILD)
        set_window_pos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    else
        activate_window(h, FALSE);
    return TRUE;
}

/* ---- icons' places ---- */

/** @brief Whether a window is another shown icon beside w. (Hidden icons do not
 *         count: US24 on 3.1, a third icon made while the second was hidden took
 *         the second's place.) */
static BOOL other_icon(HWND s, PWND w)
{
    return s != HW(w) && (PW(s)->style & (WS_MINIMIZE | WS_VISIBLE)) == (WS_MINIMIZE | WS_VISIBLE);
}

/**
 * @brief The next free place for an icon: in a row along the bottom of the
 *        parent (UNVERIFIED: Windows 3.1's arrangement in detail).
 *
 * The icon's window starts a whole spacing above the bottom, on the desktop
 * (US4: 408 on a 480-line screen, its title at 444) and in a parent window alike
 * (TK75 on 3.1: 128 in a 200-line MDI client, 201 in a 273-line window; w16 put
 * a child's icon 24 lines lower).
 * @param pt receives it, in the parent's coordinates
 */
static void icon_place(PWND w, POINT *pt)
{
    PWND parent = PW(w->hwndParent);
    int cx = sysmet[SM_CXICONSPACING], cy = sysmet[SM_CYICONSPACING], n = 0, cols;
    RECT pr;
    HWND s;
    pr = (w->style & WS_CHILD) ? parent->rcClient : PW(hwndDesktop)->rcWindow;
    for (s = parent->hwndChild; s; s = PW(s)->hwndNext)
        if (other_icon(s, w))
            n++;
    /* (a parent narrower than one spacing, or a spacing of 0: one
       column, not a division by zero; USER audit, C10) */
    cols = cx > 0 ? (pr.right - pr.left) / cx : 1;
    cols = max(cols, 1);
    pt->x = (n % cols) * cx + (cx - sysmet[SM_CXICON]) / 2;
    pt->y = (pr.bottom - pr.top) - cy * (1 + n / cols);
}

/** @brief Whether another shown icon of the same parent is at a place. @param pt
 *         it, in the parent's coordinates */
static BOOL icon_taken(PWND w, POINT pt)
{
    HWND s;
    POINT o;
    parent_org(w, &o);
    for (s = PW(w->hwndParent)->hwndChild; s; s = PW(s)->hwndNext)
        if (other_icon(s, w) && PW(s)->rcWindow.left - o.x == pt.x &&
            PW(s)->rcWindow.top - o.y == pt.y)
            return TRUE;
    return FALSE;
}

/** What is kept of a window's other places, in its parent's coordinates. */
typedef struct PLACE {
    RECT  normal;               /* neither minimised nor maximised */
    POINT icon;                 /* as an icon, if hasicon */
    WORD  hasicon;
    HWND  title;                /* the icon's title window */
} PLACE;
/** The window property that has it, w16's own. */
#define PLACEPROP MAKEINTATOM(0x7E16)

/** @brief A window's PLACE. @param create TRUE to make it @return NULL without */
static PLACE *place_of(HWND h, BOOL create)
{
    HLOCAL l = (HLOCAL)GetProp(h, PLACEPROP);
    PLACE *p;
    if (!l) {
        if (!create || (l = LocalAlloc(LPTR, sizeof(PLACE))) == 0)
            return 0;
        SetProp(h, PLACEPROP, (HANDLE)l);
        p = (PLACE *)MAKELP(get_ds(), l);
        own_rect(PW(h), &p->normal);
        return p;
    }
    return (PLACE *)MAKELP(get_ds(), l);
}

/** @brief Keeps a window's place as its icon's. */
static void keep_icon_place(PLACE *pl, PWND w)
{
    RECT r;
    own_rect(w, &r);
    pl->icon.x = r.left;
    pl->icon.y = r.top;
    pl->hasicon = 1;
}

/** @brief Sizes and moves a window to its icon's place. */
static void to_icon(HWND h, POINT pt, UINT flags)
{
    set_window_pos(h, 0, pt.x, pt.y, sysmet[SM_CXICON] + ICON_EDGE, sysmet[SM_CYICON] + ICON_EDGE,
                   SWP_NOZORDER | SWP_FRAMECHANGED | flags);
}

/**
 * @brief CreateWindow of a top-level window with WS_MINIMIZE, after WM_CREATE:
 *        it goes to its icon's place, the size it was given kept as its normal
 *        place.
 *
 * Probe US24 on Windows 3.1: after WM_CREATE a move to 21,408, 36 x 36, WM_MOVE
 * and WM_SIZE SIZE_MINIMIZED, still hidden; GetWindowPlacement then gives the
 * icon's place and the given rectangle as normal. w16 left it at the given place
 * and size: WINOLDAP's icon, made that way, showed as a window of
 * CW_USEDEFAULT's size at 0,0 with the icon in its corner (Alt+Esc or Alt+Tab out
 * of the MS-DOS Prompt). UNVERIFIED: child windows (not done for them); which
 * place 3.1 takes when other icons are hidden (US24's third window went to the
 * second place with a hidden icon there).
 */
void minimize_new(HWND h)
{
    PWND w = valid_wnd(h);
    PLACE *pl;
    POINT pt;
    if (!w)
        return;
    pl = place_of(h, TRUE);
    icon_place(w, &pt);
    if (pl) {
        pl->icon = pt;
        pl->hasicon = 1;
    }
    to_icon(h, pt, SWP_NOACTIVATE);
    if (!(w = valid_wnd(h)) || !(w->flags & WF_SENDSIZE))
        return;
    w->flags &= ~WF_SENDSIZE;
    send_message(h, WM_MOVE, 0, MAKELONG(w->rcClient.left, w->rcClient.top));
    if ((w = valid_wnd(h)) != 0)
        send_message(h, WM_SIZE, SIZE_MINIMIZED, client_size(w));
}

/* ---- icons' titles ----
   The icon title window lives as long as its window (US30 show on 3.1:
   after a restore it is still there, hidden, and the next minimise shows
   the same window again). w16 destroyed it at each restore and made a new
   one at each minimise, which WH_CBT and EnumWindows saw. */

/** @brief Hides an icon's title. */
static void hide_icon_title(PLACE *pl)
{
    if (valid_wnd(pl->title))
        set_window_pos(pl->title, 0, 0, 0, 0, 0, SWP_INPLACE | SWP_HIDEWINDOW);
    else
        pl->title = 0;
}

/** @brief Shows icon h's title, made if there is none yet. */
static void show_icon_title(PLACE *pl, HWND h)
{
    if (!pl->title || !valid_wnd(pl->title)) {
        pl->title = 0;
        pl->title = make_icon_title(h);
        return;
    }
    move_icon_title(pl->title, h);
    set_window_pos(pl->title, h, 0, 0, 0, 0, SWP_STILL | SWP_SHOWWINDOW);
}

/** @brief The title window under an icon (menu.c places an icon's system menu by
 *         it), or 0. */
HWND icon_title_of(HWND h)
{
    PLACE *p = place_of(h, FALSE);
    return p && p->title && valid_wnd(p->title) ? p->title : 0;
}

/**
 * @brief Hides an icon and its title while it is dragged with the mouse, its
 *        picture the pointer, or shows them again at the end (track.c).
 *
 * 3.1: the Games icon and its title gone from their place while it was dragged.
 * The focus it had comes back with it.
 */
void icon_drag_hide(HWND h, BOOL hide)
{
    static HWND hadfocus;
    PLACE *pl = place_of(h, FALSE);
    if (!valid_wnd(h))
        return;
    if (hide) {
        hadfocus = hwndFocus;
        if (pl)
            hide_icon_title(pl);
        set_window_pos(h, 0, 0, 0, 0, 0, SWP_INPLACE | SWP_HIDEWINDOW);
        /* the place painted now: the drag's loop dispatches nothing */
        if (valid_wnd(h))
            RedrawWindow((PW(h)->style & WS_CHILD) ? PW(h)->hwndParent : hwndDesktop, NULL, 0,
                         RDW_UPDATENOW | RDW_ERASENOW | RDW_ALLCHILDREN);
        return;
    }
    set_window_pos(h, 0, 0, 0, 0, 0, SWP_INPLACE | SWP_SHOWWINDOW);
    if (valid_wnd(h) && (PW(h)->style & WS_MINIMIZE) && (pl = place_of(h, FALSE)) != 0)
        show_icon_title(pl, h);
    if (hadfocus && hadfocus != hwndFocus && valid_wnd(hadfocus) && is_visible(PW(hadfocus)))
        set_focus(hadfocus);
    hadfocus = 0;
}

/**
 * @brief Frees the PLACE and the icon title of a window going away.
 * @param quiet TRUE: the title goes without messages (a dead task's window:
 *              destroy_abandoned; it was destroyed with messages to a queue whose
 *              task was gone: USER audit, H9)
 */
void free_place_ex(HWND h, BOOL quiet)
{
    PLACE *p = place_of(h, FALSE);
    HLOCAL l;
    if (!p)
        return;
    if (p->title && valid_wnd(p->title)) {
        if (quiet)
            destroy_abandoned(p->title);
        else
            destroy_window(p->title);
    }
    l = (HLOCAL)RemoveProp(h, PLACEPROP);
    if (l)
        LocalFree(l);
}

/** @brief free_place_ex, with messages. */
void free_place(HWND h)
{
    free_place_ex(h, FALSE);
}

/** @brief Draws a minimised window's title again, whole: it was activated,
 *         deactivated or renamed. */
void redraw_icon_title(HWND h)
{
    HWND t = icon_title_of(h);
    if (!t)
        return;
    icon_title_known = TRUE;
    RedrawWindow(t, NULL, 0, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
    icon_title_known = FALSE;
}

/** @brief A minimised window's title sized and placed anew, and drawn. */
void replace_icon_title(HWND h)
{
    HWND t = icon_title_of(h);
    if (!t)
        return;
    move_icon_title(t, h);
    redraw_icon_title(h);
}

/** @brief A minimised window moved: its title follows. */
void follow_icon_title(HWND h)
{
    PLACE *p = place_of(h, FALSE);
    if (p && p->title)
        move_icon_title(p->title, h);
}

/** @brief Puts an icon's title right above it in the Z order. */
static void icon_title_above(HWND h)
{
    HWND t = icon_title_of(h), prev;
    if (!t || PW(t)->hwndParent != PW(h)->hwndParent)
        return;
    prev = GetWindow(h, GW_HWNDPREV);
    if (prev != t)
        set_window_pos(t, prev ? prev : HWND_TOP, 0, 0, 0, 0, SWP_STILL);
}

/** @brief An MDI child made minimised: its title just above it once it is on top
 *         (US46 on 3.1: the title first in the client's list, the icon next). */
void icon_title_up(HWND h)
{
    if (valid_wnd(h))
        icon_title_above(h);
}

/* ---- who is active next ---- */

/** @brief Can t be made active when h goes? (An icon title, #32772, a popup
 *         owned by a minimised window, not.) */
static BOOL can_activate(HWND t, HWND h)
{
    PWND tw = t && t != h ? valid_wnd(t) : 0;
    if (!tw || !(tw->style & WS_VISIBLE) || (tw->style & (WS_DISABLED | WS_CHILD)) ||
        tw->hwndParent != hwndDesktop)
        return FALSE;
    return !(tw->hwndOwner && valid_wnd(tw->hwndOwner) && (PW(tw->hwndOwner)->style & WS_MINIMIZE));
}

/**
 * @brief The window to activate when h is hidden or destroyed: the one
 *        active before it, else the first in the Z order; icons as the
 *        others (3.1, US61: c hidden, a minimised before it was active, b
 *        open: the icon a).
 */
HWND next_to_activate(HWND h)
{
    HWND t;
    if (can_activate(hwndActivePrev, h))
        return hwndActivePrev;
    for (t = first_top(); t; t = PW(t)->hwndNext)
        if (can_activate(t, h))
            return t;
    return 0;
}

/** @brief The same when h is minimised: the first open window in the Z order,
 *         else the first icon there, not the one active before (3.1, boot-test
 *         case icons: the last open window minimised). */
static HWND next_open(HWND h)
{
    HWND t, icon = 0;
    for (t = first_top(); t; t = PW(t)->hwndNext) {
        if (!can_activate(t, h))
            continue;
        if (!(PW(t)->style & WS_MINIMIZE))
            return t;
        if (!icon)
            icon = t;
    }
    return icon;
}

/* ---- ShowWindow ---- */

/** restore_noactivate or maximize_hidden is under way. */
static BOOL restore_noact, max_hidden;

/** @brief Restores a maximised or minimised window without activating it (an MDI
 *         child giving its maximised state to the one activated: mdi.c). */
void restore_noactivate(HWND h)
{
    restore_noact = TRUE;
    ShowWindow(h, SW_RESTORE);
    restore_noact = FALSE;
}

/** @brief Maximises a hidden window and leaves it hidden, not activated
 *         (WM_MDICREATE of a maximised child: TK75 on 3.1, WM_GETMINMAXINFO and
 *         the move, WM_MOVE and WM_SIZE before WM_SHOWWINDOW; with
 *         MDIS_ALLCHILDSTYLES and no WS_VISIBLE it stays hidden, maximised). */
void maximize_hidden(HWND h)
{
    max_hidden = TRUE;
    ShowWindow(h, SW_SHOWMAXIMIZED);
    max_hidden = FALSE;
}

/**
 * @brief Sends WM_SHOWWINDOW, then WM_SETVISIBLE.
 *
 * TK75 and TK71 on 3.1: 0009h after WM_SHOWWINDOW whenever ShowWindow shows or
 * hides a window, top-level or child; documented in the 2.1 SDK as sent just
 * before a window is made visible or invisible. Only to windows of programs
 * marked older than 3.1 (US61N on 3.1).
 * @return FALSE if the window is gone
 */
BOOL show_msgs(HWND h, BOOL show)
{
    send_message(h, WM_SHOWWINDOW, show, 0);
    if (!valid_wnd(h))
        return FALSE;
    if (K_GETEXPWINVER(K_GETEXEPTR(PW(h)->hInstance)) < 0x030A)
        send_message(h, WM_SETVISIBLE, show, 0);
    return valid_wnd(h) != 0;
}

/**
 * @brief A top-level window's owned popups told that it is minimised or
 *        restored (WM_SHOWWINDOW, lParam SW_PARENTCLOSING or
 *        SW_PARENTOPENING: DefWindowProc hides them and shows them again).
 * @param h the owner @param opening restored (else minimised)
 */
static void owned_popups_parent(HWND h, BOOL opening)
{
    HWND t, n;
    for (t = first_top(); t; t = still_top(n)) {
        n = PW(t)->hwndNext;
        if (PW(t)->hwndOwner == h &&
            (opening ? (PW(t)->flags & WF_HIDDENPOPUP) != 0 : (PW(t)->style & WS_VISIBLE) != 0))
            send_message(t, WM_SHOWWINDOW, opening, opening ? SW_PARENTOPENING : SW_PARENTCLOSING);
    }
}

/**
 * @brief Whether a show command minimises, maximises or restores the window:
 *        WH_CBT's HCBT_MINMAX is called then (US30 cbt on 3.1: 6, 3, 9; not for a
 *        show that changes neither).
 */
static BOOL changes_state(PWND w, int cmd)
{
    switch (cmd) {
    case SW_SHOWMINIMIZED:
    case SW_MINIMIZE:
    case SW_SHOWMINNOACTIVE:
        return !(w->style & WS_MINIMIZE);
    case SW_SHOWMAXIMIZED:
        return !(w->style & WS_MAXIMIZE);
    case SW_SHOWNORMAL:
    case SW_RESTORE:
        return (w->style & (WS_MINIMIZE | WS_MAXIMIZE)) != 0;
    }
    return FALSE;
}

/** @brief Sends the WM_SIZE of a window minimised, maximised or restored to the
 *         size it had. It comes from DefWindowProc's WM_WINDOWPOSCHANGED else,
 *         once (US18: one WM_SIZE per maximise or restore on 3.1; w16 sent a
 *         second). @param before its rectangle before @param how SIZE_ */
static void size_again(HWND h, const RECT *before, WPARAM how)
{
    PWND w = valid_wnd(h);
    RECT now;
    if (!w)
        return;
    now = w->rcWindow;
    if (same_size(before, &now))
        send_message(h, WM_SIZE, how, client_size(w));
}

/**
 * @brief The active window was hidden by ShowWindow: its owner becomes active if
 *        it can take it, else the next visible, enabled top-level window, or
 *        none.
 *
 * SetWindowPos(SWP_HIDEWINDOW), with or without SWP_NOACTIVATE, leaves the hidden
 * window active on 3.1 (throwaway probe: an active popup hidden while its owner
 * was disabled, an icon of the same program shown: SetWindowPos left the popup
 * active, ShowWindow made the icon active; a new window shown then was activated,
 * and destroying the hidden popup with nothing else shown gave the activation to
 * its enabled owner). Program Manager hides its Run dialog with SetWindowPos
 * before WinExec: w16 activated the next window there, with the owner disabled an
 * icon (Notepad's in the boot-test icons), and keys typed before the program's
 * window came up (a loaded machine) went to that icon. With no other window at
 * all it stays active, without the focus (US61).
 */
static void pass_activation(HWND h, PWND w)
{
    HWND t = w->hwndOwner;
    if (!t || !valid_wnd(t) || (PW(t)->style & (WS_VISIBLE | WS_DISABLED)) != WS_VISIBLE)
        t = next_to_activate(h);
    if (t)
        activate_window(t, FALSE);
    else if (has_focus(h))
        set_focus(0);
}

/** @brief SW_HIDE of a visible window. */
static void hide(HWND h)
{
    PWND w;
    if (!show_msgs(h, FALSE))
        return;
    /* (0083h for the active window, 0097h for another: 3.1, US61) */
    set_window_pos(h, 0, 0, 0, 0, 0, SWP_HIDEWINDOW |
                   (h == hwndActive ? SWP_NOMOVE | SWP_NOSIZE : SWP_INPLACE));
    /* a child with the focus gives it to its parent, after the move;
       one whose child has it does not (US46 on 3.1) */
    if ((w = valid_wnd(h)) != 0 && (w->style & WS_CHILD) && h == hwndFocus)
        set_focus(w->hwndParent);
    if (h == hwndActive && (w = valid_wnd(h)) != 0)
        pass_activation(h, w);
}

/**
 * @brief SW_MINIMIZE of the active window: the next one becomes active.
 *
 * Alt+Space N, the minimise box (3.1 SDK; on 3.1 Program Manager is active again
 * after Notepad is minimised - w16 left Notepad's icon active, and the keys went
 * to it). The minimised window goes to the bottom of the Z order: with Notepad,
 * Calculator, Clock, Character Map and Paintbrush minimised in that order,
 * minimising Program Manager makes Notepad's icon active, and Alt+Esc then goes
 * Calculator, Clock (observed on 3.1). Active is then the window active before,
 * if it is open and can take it, else the next open one, else an icon (3.1: US43,
 * US61).
 */
static void leave_minimized(HWND h)
{
    HWND t;
    set_window_pos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_STILL);
    t = hwndActivePrev;
    if (!can_activate(t, h) || (PW(t)->style & WS_MINIMIZE))
        t = next_open(h);
    if (t)
        activate_window(t, FALSE);
}

/**
 * @brief The focus and the activation after a window was minimised.
 *
 * The active window minimised with SW_SHOWMINIMIZED stays active, an icon
 * without the focus (US30 iconopen on 3.1: WM_KILLFOCUS, GetFocus() 0; the keys
 * then go to the icon as WM_SYSKEYDOWN). It kept the focus, so opening the icon
 * again sent no WM_SETFOCUS (restore): Microsoft's WINOA386 gives a box going
 * from full screen to a window the keyboard (SHELL 5) at that WM_SETFOCUS.
 *
 * A child minimised without activation gives the focus it holds to its top-level
 * window (3.1: Program Manager makes its groups shown, then minimises the iconic
 * ones with SW_SHOWMINNOACTIVE; the arrow keys went to the Accessories icon
 * instead of Main. Given to the MDI client, it kept the next group from taking
 * it: TK75 on 3.1, a child activated with the focus on the client does not get
 * it. UNVERIFIED: where 3.1 puts it).
 */
static void after_minimize(HWND h, int cmd)
{
    PWND w = valid_wnd(h);
    if (!w)
        return;
    if (w->style & WS_CHILD) {
        if (cmd != SW_SHOWMINIMIZED && has_focus(h))
            set_focus(top_level(h));
    } else if (h == hwndActive) {
        if (cmd == SW_SHOWMINIMIZED && has_focus(h))
            set_focus(0);
        else if (cmd == SW_MINIMIZE)
            leave_minimized(h);
    }
}

/** @brief Minimises a window. @param cmd the show command @param wasvis whether
 *         it was visible */
static void minimize(HWND h, int cmd, BOOL wasvis)
{
    PLACE *pl = place_of(h, TRUE);
    PWND w = PW(h);
    RECT before;
    POINT pt;
    if (pl && !(w->style & WS_MAXIMIZE))
        own_rect(w, &pl->normal);
    /* its owned popups hidden first (SW_PARENTCLOSING) */
    if (!(w->style & WS_CHILD) && wasvis) {
        owned_popups_parent(h, FALSE);
        if (!(w = valid_wnd(h)))
            return;
    }
    w->style = (w->style & ~WS_MAXIMIZE) | WS_MINIMIZE;
    /* its place as an icon before, unless another icon is there now
       (3.1, US43: D minimised again while B's icon had its old place
       went to the next free one) */
    if (pl && pl->hasicon && !icon_taken(w, pl->icon))
        pt = pl->icon;
    else
        icon_place(w, &pt);
    if (!wasvis && !max_hidden)
        show_msgs(h, TRUE);
    /* the active window's focus goes first (3.1, US61) */
    if ((w = valid_wnd(h)) != 0 && cmd == SW_MINIMIZE && h == hwndActive &&
        !(w->style & WS_CHILD) && has_focus(h))
        set_focus(0);
    if (!(w = valid_wnd(h)))            /* (USER audit, sweep) */
        return;
    before = w->rcWindow;
    icon_change = !(w->style & WS_CHILD);
    to_icon(h, pt, SWP_SHOWWINDOW | SWP_NOCOPYBITS |
            (cmd == SW_SHOWMINIMIZED ? 0 : SWP_NOACTIVATE));
    /* with the icon's client size, as from WM_WINDOWPOSCHANGED (it was
       0 x 0: w16's Clock sized its icon's digits to it, and they came
       out huge and cut off) */
    size_again(h, &before, SIZE_MINIMIZED);
    if (pl && valid_wnd(h))
        show_icon_title(pl, h);
    after_minimize(h, cmd);
}

/** @brief Shows a hidden icon, made by CreateWindow (WS_MINIMIZE): its title too
 *         (3.1: WINOLDAP's icon, "COMMAND" under it). */
static void show_icon(HWND h, int cmd)
{
    const DWORD shown = WS_MINIMIZE | WS_VISIBLE;
    PLACE *pl;
    PWND w;
    if (!show_msgs(h, TRUE))
        return;
    set_window_pos(h, 0, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW |
                   (cmd == SW_SHOWMINNOACTIVE ? SWP_NOACTIVATE : 0));
    if ((w = valid_wnd(h)) != 0 && (w->style & shown) == shown && (pl = place_of(h, FALSE)) != 0)
        show_icon_title(pl, h);
}

/**
 * @brief Asks a window how large it is maximised (WM_GETMINMAXINFO).
 *
 * The screen's size, a child's too (TK75 on 3.1: a plain child maximised in a 400
 * x 300 window came out 648 x 488 at -4,-4; w16 gave it its parent's client area.
 * An MDI child's comes from DefMDIChildProc). Never smaller than the minimum
 * tracking size (TK75 "all0 sv showmax" on 3.1: an MDI child maximised in a 0 x 0
 * client came out 102 x 27, not 8 x 27; StarWriter sizes its document window's
 * controls from that client area's width).
 * @return FALSE if the window is gone
 */
static BOOL ask_max(HWND h, MINMAXINFO *mm)
{
    minmax(PW(h), mm);
    send_message(h, WM_GETMINMAXINFO, 0, (LPARAM)(MINMAXINFO __far *)mm);
    mm->ptMaxSize.x = max(mm->ptMaxSize.x, mm->ptMinTrackSize.x);
    mm->ptMaxSize.y = max(mm->ptMaxSize.y, mm->ptMinTrackSize.y);
    return valid_wnd(h) != 0;
}

/** @brief Asks an icon whether it may be opened (WM_QUERYOPEN: FALSE keeps it an
 *         icon, 3.1 SDK). @return FALSE if not, or if it is gone */
static BOOL may_open(HWND h)
{
    return send_message(h, WM_QUERYOPEN, 0, 0) && valid_wnd(h);
}

/** @brief A child opened from its icon takes the focus, its window active (TK75
 *         on 3.1: a plain child, WM_SETFOCUS after its WM_SIZE; not when restored
 *         from maximised. US46: an MDI child maximised from its icon in a
 *         destroyed one's place). */
static void focus_opened(HWND h)
{
    if (top_level(h) == hwndActive && hwndFocus != h)
        set_focus(h);
}

/**
 * @brief Maximises a window.
 *
 * From its icon WM_QUERYOPEN after WM_GETMINMAXINFO (US18 on 3.1, an MDI child
 * maximised from its icon. Program Manager's groups answer it, and without it a
 * group maximised from its icon kept scroll bars it had no need of), its title
 * gone as when restored (it stayed behind a maximised MDI child made from an
 * icon). A visible child comes to the top in the same call, and from its icon
 * with SWP_NOCOPYBITS (US46 on 3.1: an MDI child maximised in a destroyed one's
 * place, 0020h, from its icon 0120h). A hidden child gets no WM_SHOWWINDOW or
 * WM_SETVISIBLE (TK75 "all sv showmax" and "all0 sv showmax" on 3.1, an MDI child
 * shown with SW_SHOWMAXIMIZED).
 */
static void maximize(HWND h, BOOL wasvis)
{
    PLACE *pl = place_of(h, TRUE);
    PWND w = PW(h);
    BOOL child = (w->style & WS_CHILD) != 0, wasicon;
    UINT flags = SWP_FRAMECHANGED;
    MINMAXINFO mm;
    RECT before;
    if (pl && !(w->style & WS_MINIMIZE))
        own_rect(w, &pl->normal);
    else if (pl)
        keep_icon_place(pl, w);
    if (!ask_max(h, &mm))
        return;
    wasicon = (PW(h)->style & WS_MINIMIZE) != 0;
    if (wasicon) {
        if (!may_open(h))
            return;
        if (pl && pl->title)
            hide_icon_title(pl);
        flags |= SWP_NOCOPYBITS;
    }
    if (!(w = valid_wnd(h)))
        return;
    w->style = (w->style & ~WS_MINIMIZE) | WS_MAXIMIZE;
    if (!wasvis && !max_hidden && !child)
        show_msgs(h, TRUE);
    if (!(w = valid_wnd(h)))            /* (USER audit, sweep) */
        return;
    before = w->rcWindow;
    if (max_hidden)
        flags |= SWP_NOZORDER | SWP_NOACTIVATE;
    else if (!child)
        flags |= SWP_SHOWWINDOW;
    else if (!wasvis)
        flags |= SWP_SHOWWINDOW | SWP_NOZORDER;
    max_client_rule = TRUE;
    set_window_pos(h, HWND_TOP, mm.ptMaxPosition.x, mm.ptMaxPosition.y, mm.ptMaxSize.x,
                   mm.ptMaxSize.y, flags);
    size_again(h, &before, SIZE_MAXIMIZED);
    if (!valid_wnd(h))
        return;
    /* and active (3.1 SDK: SW_SHOWMAXIMIZED activates; US30 cbt on 3.1:
       SC_MAXIMIZE of an inactive window, MINMAX then its ACTIVATE) */
    if (!child && h != hwndActive && !max_hidden)
        activate_window(h, FALSE);
    else if (child && wasicon && wasvis)
        focus_opened(h);
}

/**
 * @brief The activation after a window was restored: activated and on top.
 *
 * 3.1 SDK: SW_RESTORE and SW_SHOWNORMAL activate; a Program Manager group
 * restored from its icon comes up in front, active (a child by its
 * WM_CHILDACTIVATE).
 *
 * The active window's icon opened: no new activation, but the focus and
 * WM_ACTIVATE again, now not minimised (US30 iconopen on 3.1: WM_QUERYOPEN,
 * WM_SETFOCUS, WM_ACTIVATE WA_ACTIVE; no WM_NCACTIVATE or WM_ACTIVATEAPP). w16
 * sent nothing, and Microsoft's WINOA386, whose full-screen box is such an icon,
 * never gave the windowed box the keyboard: the VM kept the Alt of Alt+Enter down
 * and typed letters were lost (boot-test win386tree).
 */
static void after_restore(HWND h, BOOL wasicon)
{
    PWND w = valid_wnd(h);
    if (!w || restore_noact)
        return;
    if (w->style & WS_CHILD) {
        if (wasicon)
            focus_opened(h);
    } else if (wasicon && h == hwndActive) {
        if (hwndFocus != h && !IsChild(h, hwndFocus))
            set_focus(h);
        if (valid_wnd(h) && h == hwndActive)
            send_message(h, WM_ACTIVATE, WA_ACTIVE, MAKELONG(0, 0));
    } else
        activate_window(h, FALSE);
}

/**
 * @brief Restores a minimised or maximised window to its normal place.
 *
 * A child comes to the top in the same call, and gets its WM_CHILDACTIVATE (which
 * an MDI child turns into its activation) from it, before WM_WINDOWPOSCHANGED
 * (TK75 on 3.1: WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE,
 * WM_CHILDACTIVATE, WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE; w16 sent a second
 * WM_CHILDACTIVATE after them). Restored without activation the window may be
 * hidden by WM_SETREDRAW: no WM_SHOWWINDOW then (US46 on 3.1, an MDI child giving
 * its maximised state away, 0074h).
 */
static void restore(HWND h, BOOL wasvis)
{
    PWND w = PW(h);
    BOOL wasicon = (w->style & WS_MINIMIZE) != 0;
    PLACE *pl;
    RECT r, before;
    if (wasicon && !may_open(h))
        return;
    w = PW(h);
    pl = place_of(h, (w->style & WS_MINIMIZE) != 0);
    if (pl && (w->style & WS_MINIMIZE))
        keep_icon_place(pl, w);
    r = pl ? pl->normal : w->rcWindow;
    if (pl && pl->title)
        hide_icon_title(pl);
    w->style &= ~(WS_MINIMIZE | WS_MAXIMIZE);
    if (!wasvis && !max_hidden && !restore_noact)
        show_msgs(h, TRUE);
    if (!(w = valid_wnd(h)))            /* (USER audit, sweep) */
        return;
    before = w->rcWindow;
    icon_change = wasicon && !(w->style & WS_CHILD) && !restore_noact;
    set_window_pos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                   SWP_SHOWWINDOW | SWP_FRAMECHANGED | (wasicon ? SWP_NOCOPYBITS : 0) |
                   (restore_noact ? SWP_NOZORDER | SWP_NOACTIVATE : 0));
    size_again(h, &before, SIZE_RESTORED);
    after_restore(h, wasicon);
}

/**
 * @brief Shows a window as it is: SW_SHOW, SW_SHOWNA, SW_SHOWNOACTIVATE, and
 *        SW_SHOWNORMAL and SW_RESTORE of a normal one.
 *
 * One already visible: an icon is activated, an open window is not (US30 show on
 * 3.1: SW_SHOW, SW_SHOWNORMAL and SW_RESTORE of a visible normal window left
 * another one active).
 *
 * A child keeps its place in the Z order (US18: three hidden children shown with
 * SW_SHOW or SW_SHOWNORMAL stay in the order they were made on 3.1; w16 brought
 * each to the top, and COMMDLG's dialogs, which show their controls one by one,
 * came out with their tab order backwards: Terminal's Send Text File, Tab from
 * the file name went to Strip LF). Nor is it activated: no WM_CHILDACTIVATE (TK75
 * on 3.1: SW_SHOW, SW_SHOWNORMAL and SW_SHOWNA of a hidden child sent
 * WM_SHOWWINDOW, WM_SETVISIBLE, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED; an MDI
 * child shown so stays inactive). A top-level window goes to the top, with
 * SW_SHOWNA too (US47 on 3.1, 0053h after the window on top).
 */
static void show(HWND h, int cmd, BOOL wasvis)
{
    BOOL noact = cmd == SW_SHOWNA || cmd == SW_SHOWNOACTIVATE;
    PWND w = PW(h);
    if (wasvis) {
        if ((cmd == SW_SHOWNORMAL || cmd == SW_SHOW || cmd == SW_RESTORE) &&
            (w->style & (WS_CHILD | WS_MINIMIZE)) == WS_MINIMIZE && h != hwndActive)
            activate_window(h, FALSE);
        return;
    }
    if (!show_msgs(h, TRUE))
        return;
    set_window_pos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW |
                   (noact ? SWP_NOACTIVATE : 0) |
                   ((PW(h)->style & WS_CHILD) ? SWP_NOZORDER | SWP_NOACTIVATE : 0));
}

/** @brief ShowWindow, without the owned popups (ShowWindow). */
static BOOL show_window(HWND h, int cmd)
{
    PWND w = valid_wnd(h);
    BOOL wasvis;
    if (!w)
        return FALSE;
    wasvis = (w->style & WS_VISIBLE) != 0;
    /* (the hook answers nonzero: nothing) */
    if (changes_state(w, cmd) && cbt_hook(HCBT_MINMAX, (WPARAM)h, cmd))
        return wasvis;
    if (!(w = valid_wnd(h)))
        return FALSE;
    switch (cmd) {
    case SW_HIDE:
        if (wasvis)
            hide(h);
        return wasvis;
    case SW_SHOWMINIMIZED:
    case SW_MINIMIZE:
    case SW_SHOWMINNOACTIVE:
        if (!(w->style & WS_MINIMIZE))
            minimize(h, cmd, wasvis);
        else if (!wasvis)
            show_icon(h, cmd);
        return wasvis;
    case SW_SHOWMAXIMIZED:
        if (!(w->style & WS_MAXIMIZE))
            maximize(h, wasvis);
        else if (!wasvis && !max_hidden && show_msgs(h, TRUE))
            set_window_pos(h, 0, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        return wasvis;
    case SW_SHOWNORMAL:
    case SW_RESTORE:
        if (w->style & (WS_MINIMIZE | WS_MAXIMIZE)) {
            restore(h, wasvis);
            return wasvis;
        }
        break;
    }
    show(h, cmd, wasvis);
    return wasvis;
}

/**
 * @brief USER.42: show_window, and a top-level window opened from an
 *        icon gives its owned popups back (SW_PARENTOPENING; minimising
 *        took them away, minimize).
 * @param h the window @param cmd the show command
 * @return whether it was visible before
 */
BOOL WINAPI ShowWindow(HWND h, int cmd)
{
    PWND w = valid_wnd(h);
    BOOL wasmin = w && (w->style & WS_MINIMIZE), r = show_window(h, cmd);
    if (wasmin && (w = valid_wnd(h)) != 0 && !(w->style & (WS_MINIMIZE | WS_CHILD)))
        owned_popups_parent(h, TRUE);
    return r;
}

/** @brief USER.43: minimises a window. */
void WINAPI CloseWindow(HWND h)
{
    ShowWindow(h, SW_MINIMIZE);
}

/** @brief USER.44. */
BOOL WINAPI OpenIcon(HWND h)
{
    return ShowWindow(h, SW_SHOWNORMAL);
}

/** @brief USER.265. */
void WINAPI ShowOwnedPopups(HWND h, BOOL show)
{
    HWND t, n;
    for (t = first_top(); t; t = still_top(n)) {
        n = PW(t)->hwndNext;
        if (PW(t)->hwndOwner == h)
            ShowWindow(t, show ? SW_SHOWNA : SW_HIDE);
    }
}

/* ---- WINDOWPLACEMENT ---- */

/** @brief USER.370. A bad WINDOWPLACEMENT: FALSE (3.1, US27;
 *         SetWindowPlacement too) */
BOOL WINAPI GetWindowPlacement(HWND h, WINDOWPLACEMENT __far *p)
{
    PWND w = valid_wnd(h);
    PLACE *pl;
    RECT r;
    if (!w || GP_BADP(p))
        return FALSE;
    pl = place_of(h, FALSE);
    own_rect(w, &r);
    p->length = sizeof(WINDOWPLACEMENT);
    p->flags = 0;
    p->showCmd = (w->style & WS_MINIMIZE) ? SW_SHOWMINIMIZED :
                 (w->style & WS_MAXIMIZE) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    /* an icon: where it is now, moved or arranged since it was minimised
       (3.1: Program Manager saves a group icon dragged or arranged with
       Window > Arrange Icons at its new place, read from here; w16 gave
       the place it was minimised to) */
    p->ptMinPosition.x = p->ptMinPosition.y = -1;
    if (w->style & WS_MINIMIZE) {
        p->ptMinPosition.x = r.left;
        p->ptMinPosition.y = r.top;
    } else if (pl && pl->hasicon)
        p->ptMinPosition = pl->icon;
    p->ptMaxPosition.x = p->ptMaxPosition.y = -1;
    p->rcNormalPosition = pl && (w->style & (WS_MINIMIZE | WS_MAXIMIZE)) ? pl->normal : r;
    return TRUE;
}

/** @brief USER.371. */
BOOL WINAPI SetWindowPlacement(HWND h, const WINDOWPLACEMENT __far *p)
{
    PWND w = valid_wnd(h);
    PLACE *pl;
    RECT r;
    if (!w || GP_BAD(p) || (pl = place_of(h, TRUE)) == 0)
        return FALSE;
    r = p->rcNormalPosition;
    pl->normal = r;
    if (p->ptMinPosition.x != -1 || p->ptMinPosition.y != -1) {
        pl->icon = p->ptMinPosition;
        pl->hasicon = 1;
    }
    if (!(w->style & (WS_MINIMIZE | WS_MAXIMIZE)))
        set_window_pos(h, 0, r.left, r.top, r.right - r.left, r.bottom - r.top,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, p->showCmd);
    return TRUE;
}

/* ---- BeginDeferWindowPos, DeferWindowPos, EndDeferWindowPos (3.1 SDK):
   the positions are kept in a global block (the handle) and EndDefer-
   WindowPos makes them with SetWindowPos, one window after another in
   the order given. 3.1 asks all windows (WM_WINDOWPOSCHANGING) before it
   moves any, and moves one given twice twice (US61); here each is asked
   and moved in turn, and a second DeferWindowPos for a window replaces the
   first: the same end. UNVERIFIED: what the block is (here a moveable
   global block: count, room, the entries). A bad handle: 0 / FALSE. ---- */

/** A window to move. */
typedef struct DWPENT {
    HWND h, after;
    int  x, y, cx, cy;
    UINT flags;
} DWPENT;
/** The block. */
typedef struct DWPHDR {
    WORD   magic, count, room;
    DWPENT e[1];                /* room of them */
} DWPHDR;
#define DWP_MAGIC 0x5744                /* "DW" */
/** The block's size for n windows. */
#define DWP_BYTES(n) (sizeof(DWPHDR) - sizeof(DWPENT) + (DWORD)(n) * sizeof(DWPENT))

/** @brief Locks a block. @return NULL if the handle is not one */
static DWPHDR __far *dwp_lock(HDWP d)
{
    DWPHDR __far *p = d ? (DWPHDR __far *)GlobalLock((HGLOBAL)d) : (DWPHDR __far *)0;
    if (p && (GlobalSize((HGLOBAL)d) < DWP_BYTES(0) || p->magic != DWP_MAGIC)) {
        GlobalUnlock((HGLOBAL)d);
        return 0;
    }
    return p;
}

/** @brief USER.259. @param n how many windows there will be @return 0 without
 *         memory, or for less than 0 */
HDWP WINAPI BeginDeferWindowPos(int n)
{
    HGLOBAL g;
    DWPHDR __far *p;
    if (n < 0)
        return 0;
    n = max(n, 1);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, DWP_BYTES(n));
    if (!g)
        return 0;
    p = (DWPHDR __far *)GlobalLock(g);
    p->magic = DWP_MAGIC;
    p->room = n;
    GlobalUnlock(g);
    return (HDWP)g;
}

/** @brief Doubles a full, unlocked block. @return it locked; NULL without memory:
 *         the whole sequence fails, the block freed (3.1 SDK) */
static DWPHDR __far *dwp_grow(HDWP *d, WORD room)
{
    HGLOBAL g = GlobalReAlloc((HGLOBAL)*d, DWP_BYTES(room), GMEM_MOVEABLE | GMEM_ZEROINIT);
    DWPHDR __far *p;
    if (!g) {
        GlobalFree((HGLOBAL)*d);
        return 0;
    }
    *d = (HDWP)g;
    p = (DWPHDR __far *)GlobalLock(g);
    p->room = room;
    return p;
}

/** @brief USER.260. @return the block, perhaps another; 0 if this failed */
HDWP WINAPI DeferWindowPos(HDWP d, HWND h, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    DWPHDR __far *p = dwp_lock(d);
    DWPENT __far *e;
    WORD i, room;
    if (!p)
        return 0;
    if (!valid_wnd(h)) {
        GlobalUnlock((HGLOBAL)d);
        return 0;
    }
    for (i = 0; i < p->count && p->e[i].h != h; i++)
        ;
    if (i == p->count) {
        if (i == p->room) {
            room = p->room * 2;
            GlobalUnlock((HGLOBAL)d);
            if ((p = dwp_grow(&d, room)) == 0)
                return 0;
        }
        p->count++;
    }
    e = &p->e[i];
    e->h = h;
    e->after = after;
    e->x = x;
    e->y = y;
    e->cx = cx;
    e->cy = cy;
    e->flags = flags;
    GlobalUnlock((HGLOBAL)d);
    return d;
}

/** @brief Moves a block's windows. @return their parent, where the painting
 *         starts: the desktop's 0 when they have different ones */
static HWND dwp_move(HDWP d, WORD n)
{
    HWND parent = 0, pa;
    DWPHDR __far *p;
    DWPENT e;
    WORD i;
    for (i = 0; i < n; i++) {
        p = (DWPHDR __far *)GlobalLock((HGLOBAL)d);
        e = p->e[i];
        GlobalUnlock((HGLOBAL)d);
        if (!valid_wnd(e.h))
            continue;
        pa = PW(e.h)->hwndParent;
        parent = !i || pa == parent ? pa : 0;
        dwp.next = TRUE;
        SetWindowPos(e.h, e.after, e.x, e.y, e.cx, e.cy, e.flags);
        dwp.next = FALSE;
    }
    return parent;
}

/**
 * @brief USER.261.
 *
 * Every window's WM_WINDOWPOSCHANGING and WM_NCCALCSIZE, in the order given, then
 * their WM_WINDOWPOSCHANGED in the same order (3.1, US45; Acrobat Reader's page
 * view lays out its scroll bar and status bar in its WM_NCCALCSIZE).
 */
BOOL WINAPI EndDeferWindowPos(HDWP d)
{
    DWPHDR __far *p = dwp_lock(d);
    WINDOWPOS __far *held;
    WINDOWPOS c;
    HWND parent, act;
    HGLOBAL g;
    WORD i, n;
    WINDOWPOS __far *outer = dwp.held;  /* (a message may call this again) */
    WORD outer_n = dwp.n, outer_room = dwp.room;
    HWND outer_act = dwp.activate;
    if (!p)
        return FALSE;
    n = p->count;
    GlobalUnlock((HGLOBAL)d);
    g = GlobalAlloc(GMEM_MOVEABLE, (DWORD)max(n, 1) * sizeof(WINDOWPOS));
    held = g ? (WINDOWPOS __far *)GlobalLock(g) : (WINDOWPOS __far *)0;
    dwp.held = held;
    dwp.n = 0;
    dwp.room = held ? n : 0;
    dwp.activate = 0;
    parent = dwp_move(d, n);
    n = dwp.n;
    act = dwp.activate;
    dwp.held = outer;
    dwp.n = outer_n;
    dwp.room = outer_room;
    dwp.activate = outer_act;
    if (act)
        send_message(act, WM_CHILDACTIVATE, 0, 0);
    sync_paint(parent, TRUE);
    for (i = 0; i < n; i++) {
        c = held[i];
        if (valid_wnd(c.hwnd))
            send_changed_msg(&c);
    }
    if (g) {
        GlobalUnlock(g);
        GlobalFree(g);
    }
    GlobalFree((HGLOBAL)d);
    return TRUE;
}
