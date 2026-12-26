/*
 * mdi.c - the multiple document interface (3.1 SDK): the MDICLIENT class,
 * DefFrameProc, DefMDIChildProc, TranslateMDISysAccel, CalcChildScroll,
 * ArrangeIconicWindows, and icon titles (class #32772).
 *
 * The MDI client keeps its state in its window extra bytes (Windows 3.1's
 * class has 16: US2) - w16's layout of them is its own: the active child,
 * the window menu, the first child id, the number of children, and whether
 * the active child is maximised.
 */
#include "user.h"
LONG def_gettext(PWND w, WORD n, LPSTR buf);     /* win.c: a window's own text */

void menu_track_bar(HWND h, char key);
HBRUSH sys_brush(HBRUSH b);

#ifndef MDIS_ALLCHILDSTYLES
#define MDIS_ALLCHILDSTYLES 0x0001      /* the client's style: children as asked (3.1) */
#endif

/* MDICLIENT extra bytes (w16's layout) */
#define MDI_ACTIVE    0
#define MDI_WINMENU   2
#define MDI_FIRSTID   4
#define MDI_COUNT     6
#define MDI_MAXED     8         /* the maximised child whose controls are in the frame's bar */
#define MDI_FRAMETEXT 10        /* the frame's own title: a block of the string heap, 0 none */
#define MDI_SCROLL    12        /* low byte: HIWORD of the WS_VSCROLL/WS_HSCROLL it
                                   was made with; high byte: the children made so
                                   far (mdi_create's cascade place) */
#define MDI_FROMICON  14        /* the maximised child was an icon before */

HBITMAP frame_bitmap(int which);
void menu_track_bar_at(HWND h, int i);

static HWND client_of(HWND child)
{
    PWND w = valid_wnd(child);
    return w ? w->hwndParent : 0;
}

static HWND active_child(HWND client)
{
    return (HWND)GetWindowWord(client, MDI_ACTIVE);
}

static HWND maxed_child(HWND client)
{
    HWND m = (HWND)GetWindowWord(client, MDI_MAXED);
    return m && valid_wnd(m) ? m : 0;
}

/* ---- a maximised child (probe US18, tests/apps/us18.c, on Windows 3.1) ----
   While an MDI child is maximised its controls are in the frame's menu
   bar: first a popup holding the child's own system menu, drawn as the
   child's system-menu box (MF_POPUP | MF_BITMAP: GetMenuState 0914h with
   the nine items), last its restore button, a command SC_RESTORE (F120h)
   at the bar's right end (MF_HELP | MF_BITMAP, 4004h); the frame's caption
   is "Frame - [Child]"; the child's style loses WS_SYSMENU; its system
   menu grays Move, Size and Maximize (Restore and Minimize enabled), and
   once restored grays Restore only. It all happens in DefMDIChildProc's
   WM_SIZE: a child that keeps WM_SIZE from it is maximised with no change
   to the bar, the caption or its style, and WM_MDIGETACTIVE then says it
   is not maximised. Choosing either control sends the frame WM_COMMAND
   with the SC_ code, which DefFrameProc passes to the active child as
   WM_SYSCOMMAND. */

/* the frame's own title (DefFrameProc's WM_SETTEXT keeps it), and the
   maximised child's in brackets after it (US18: "US18 - [Three]"; a new
   frame title while maximised gives "Frame2 - [Renamed]"). The frame is
   not sent WM_SETTEXT for it. */
static void frame_text(HWND client)
{
    HWND frame = GetParent(client), m = maxed_child(client);
    WORD t = GetWindowWord(client, MDI_FRAMETEXT);
    char buf[200];
    int n;
    if (!frame)
        return;
    if (!t) {
        GetWindowText(frame, buf, 120);
        t = uh_strdup(buf);
        SetWindowWord(client, MDI_FRAMETEXT, t);
    }
    if (t)
        lstr_cpyn(buf, (LPCSTR)UH_PTR(&uhStr, t), 120);
    else
        buf[0] = 0;
    if (m) {
        n = lstr_len(buf);
        lstr_cpyn(buf + n, " - [", 5);
        n += 4;
        /* (the child's own text, not WM_GETTEXT: TK75 on 3.1, a child
           maximised while hidden got none) */
        {
            PWND mw = valid_wnd(m);
            if (mw)
                def_gettext(mw, sizeof buf - n - 2, buf + n);
            else
                buf[n] = 0;
        }
        n = lstr_len(buf);
        buf[n] = ']';
        buf[n + 1] = 0;
    }
    DefWindowProc(frame, WM_SETTEXT, 0, (LPARAM)(LPSTR)buf);
}

/* the system menu's states: maximised (Move, Size, Maximize grayed) or
   restored (Restore grayed) (US18) */
static void child_sys_states(HWND child, BOOL maxed)
{
    HMENU s = GetSystemMenu(child, FALSE);
    EnableMenuItem(s, SC_RESTORE, maxed ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(s, SC_MOVE, maxed ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(s, SC_SIZE, maxed ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(s, SC_MINIMIZE, MF_ENABLED);
    EnableMenuItem(s, SC_MAXIMIZE, maxed ? MF_GRAYED : MF_ENABLED);
}

/* the child's controls into the frame's bar, or out of it. The system
   box's bitmap is OBM_CLOSE, which menu.c draws as a child's box (its
   right half and a black line, 19 x 18) */
static void bar_add(HWND client, HWND child)
{
    HMENU bar = GetMenu(GetParent(client)), s = GetSystemMenu(child, FALSE);
    if (!bar || !s)
        return;
    InsertMenu(bar, 0, MF_BYPOSITION | MF_POPUP | MF_BITMAP, (UINT)s,
               (LPCSTR)MAKELONG(frame_bitmap(0), 0));
    AppendMenu(bar, MF_HELP | MF_BITMAP, SC_RESTORE, (LPCSTR)MAKELONG(frame_bitmap(1), 0));
}

static BOOL bar_remove_from(HMENU bar, HWND child)
{
    PWND w = valid_wnd(child);
    int n;
    BOOL was = FALSE;
    if (!bar || !IsMenu(bar))
        return FALSE;
    if (w && w->hSysMenu && GetSubMenu(bar, 0) == (HMENU)w->hSysMenu) {
        RemoveMenu(bar, 0, MF_BYPOSITION);
        was = TRUE;
    }
    n = GetMenuItemCount(bar);
    if (n > 0 && GetMenuItemID(bar, n - 1) == SC_RESTORE &&
        (GetMenuState(bar, n - 1, MF_BYPOSITION) & MF_BITMAP))
        RemoveMenu(bar, n - 1, MF_BYPOSITION);
    return was;
}

static BOOL bar_remove(HWND client, HWND child)
{
    return bar_remove_from(GetMenu(GetParent(client)), child);
}

/* SetWindowPos(SWP_FRAMECHANGED) alone: a child whose system menu went
   to the bar or came back, the frame whose caption changed (US46 on 3.1:
   WM_WINDOWPOSCHANGING 0037h, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED) */
static void frame_changed(HWND h)
{
    if (valid_wnd(h))
        set_window_pos(h, 0, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOSIZE | SWP_NOMOVE |
                       SWP_NOZORDER | SWP_NOACTIVATE);
}

/* child stops being the maximised one: its controls leave the bar, its
   system menu comes back, its frame is drawn again (US46 on 3.1: the
   bar's items gone at the child's WM_WINDOWPOSCHANGING 0037h; not for a
   child being destroyed, drawn: DRAWN FALSE) */
static void unmax(HWND client, HWND child, BOOL restored, BOOL drawn)
{
    PWND w;
    BOOL was;
    SetWindowWord(client, MDI_MAXED, 0);
    was = bar_remove(client, child);
    /* (a child without a system menu had none in the bar, and its frame
       stays as it is: US46 on 3.1, MDIS_ALLCHILDSTYLES, WS_CAPTION alone) */
    if ((w = valid_wnd(child)) != 0 && was)
        w->style |= WS_SYSMENU;
    if (restored)
        child_sys_states(child, FALSE);
    if (drawn && was)
        frame_changed(child);
}

/* the frame's caption and bar after a change of the maximised child (US46
   on 3.1: SetWindowPos(SWP_FRAMECHANGED) of the frame, once more when a
   child stops being maximised with none in its place) */
static void frame_redraw(HWND client, BOOL twice)
{
    HWND frame = GetParent(client);
    if (twice)
        DrawMenuBar(frame);
    frame_text(client);
    frame_changed(frame);
}

/* DefMDIChildProc's WM_SIZE */
static void child_size(HWND client, HWND h, WPARAM how)
{
    HWND m = maxed_child(client);
    HWND frame = GetParent(client);
    if (how == SIZE_MAXIMIZED) {
        PWND w;
        if (m == h)
            return;
        /* the one maximised before is restored here, without being
           drawn meanwhile, or goes back to its icon if it was one (US46
           on 3.1, in the new one's WM_SIZE: WM_SETREDRAW FALSE, its
           frame, its restore with SWP_NOACTIVATE, WM_SETREDRAW TRUE;
           US18: back to its icon, WM_SIZE minimised, 36 x 36) */
        if (m) {
            void restore_noactivate(HWND h);
            BOOL oldicon = (HWND)GetWindowWord(client, MDI_FROMICON) == m;
            send_message(m, WM_SETREDRAW, FALSE, 0);
            unmax(client, m, TRUE, TRUE);
            if (valid_wnd(m)) {
                if (oldicon)
                    ShowWindow(m, SW_SHOWMINNOACTIVE);
                else
                    restore_noactivate(m);
            }
            if (valid_wnd(m))
                send_message(m, WM_SETREDRAW, TRUE, 0);
            if (!valid_wnd(h))
                return;
        }
        SetWindowWord(client, MDI_MAXED, (WORD)h);
        /* (its system menu goes to the frame's bar: a frame without a
           menu leaves it WS_SYSMENU, TK75 on 3.1; one without a system
           menu puts nothing there, US46 on 3.1) */
        if ((w = valid_wnd(h)) != 0 && GetMenu(frame) && (w->style & WS_SYSMENU)) {
            w->style &= ~WS_SYSMENU;
            child_sys_states(h, TRUE);
            bar_add(client, h);
            frame_changed(h);
        } else if (w)
            child_sys_states(h, TRUE);
        frame_redraw(client, FALSE);
        return;
    } else if (m == h) {
        /* its states stay (US18: only a child that gives the maximised
           state to another gets Restore grayed again) */
        unmax(client, h, FALSE, TRUE);
        SetWindowWord(client, MDI_FROMICON, 0);
        frame_redraw(client, TRUE);
        return;
    } else if (how == SIZE_MINIMIZED) {
        /* minimised (not from maximised): Size and Minimize grayed (US18) */
        HMENU s = GetSystemMenu(h, FALSE);
        EnableMenuItem(s, SC_RESTORE, MF_ENABLED);
        EnableMenuItem(s, SC_MOVE, MF_ENABLED);
        EnableMenuItem(s, SC_SIZE, MF_GRAYED);
        EnableMenuItem(s, SC_MINIMIZE, MF_GRAYED);
        EnableMenuItem(s, SC_MAXIMIZE, MF_ENABLED);
        return;
    }
}

static HWND next_child(HWND client, HWND h);
static void child_activate(HWND client, HWND child);

/* DefMDIChildProc's WM_SIZE: the active child minimised gives the
   activation to the next one that is not (US18: 3.1's maximised child
   minimised, WM_SIZE minimised, then it got WM_MDIACTIVATE(0) and the
   restored child WM_MDIACTIVATE(1), not maximised) */
static void child_sized(HWND client, HWND h, WPARAM how)
{
    child_size(client, h, how);
    if (how == SIZE_MINIMIZED && active_child(client) == h) {
        HWND n = next_child(client, h);
        if (n && !IsIconic(n))
            child_activate(client, n);
    }
}

/* the maximised child of an MDI client, 0 none (Alt+-: defwnd.c) */
HWND mdi_maxed_child(HWND client)
{
    return valid_wnd(client) ? maxed_child(client) : 0;
}

/* Alt+- in MDI child c whose controls are in the frame's bar: its system
   menu opens there (3.1: Program Manager's maximised group, the popup
   under the bitmap, the bitmap inverted, Restore selected). FALSE: not
   maximised */
BOOL mdi_sysmenu_key(HWND c)
{
    HWND client = client_of(c);
    if (!client || maxed_child(client) != c)
        return FALSE;
    menu_track_bar_at(GetParent(client), 0);
    return TRUE;
}

/* ---- the window menu's list of children (US18) ----
   After the window menu's own items, a separator and one item per child
   in id order, "&1 One", "&2 Two" ..., id the child's (the first child id
   upwards), the active one checked; none at all, separator included,
   with no children. Children's ids stay consecutive: when one goes, those
   after it move down one (3.1: "One", id 500, closed, "Two" became
   "&1 Two", id 500). UNVERIFIED: beyond nine children (3.1 SDK: a "More
   Windows..." item and a dialog) - here the first nine are listed. */
#define MDI_LISTMAX 9

static void winmenu_clear(HWND client, HMENU wm)
{
    UINT first = GetWindowWord(client, MDI_FIRSTID);
    int i, at = -1;
    if (!wm || !IsMenu(wm))
        return;
    for (i = GetMenuItemCount(wm) - 1; i >= 0; i--) {
        UINT id = GetMenuItemID(wm, i);
        if (id >= first && id < first + MDI_LISTMAX + 1 &&
            !(GetMenuState(wm, i, MF_BYPOSITION) & (MF_POPUP | MF_SEPARATOR))) {
            RemoveMenu(wm, i, MF_BYPOSITION);
            at = i;
        }
    }
    if (at > 0 && (GetMenuState(wm, at - 1, MF_BYPOSITION) & MF_SEPARATOR))
        RemoveMenu(wm, at - 1, MF_BYPOSITION);
}

static BOOL is_mdi_child(HWND s)
{
    return !GetWindow(s, GW_OWNER) && GetClassWord(s, -32) != 32772;
}

static void winmenu_update(HWND client, HWND skip)
{
    HMENU wm = (HMENU)GetWindowWord(client, MDI_WINMENU);
    UINT first = GetWindowWord(client, MDI_FIRSTID), k;
    UINT count = GetWindowWord(client, MDI_COUNT);
    HWND s, act = active_child(client);
    BOOL sep = FALSE;
    if (!wm || !IsMenu(wm))
        return;
    winmenu_clear(client, wm);
    for (k = 0; k < MDI_LISTMAX && k < count; k++)
        for (s = GetWindow(client, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT))
            if (s != skip && is_mdi_child(s) && GetWindowWord(s, GWW_ID) == first + k) {
                char t[90];
                int n;
                if (!sep)
                    AppendMenu(wm, MF_SEPARATOR, 0, NULL);
                sep = TRUE;
                t[0] = '&';
                t[1] = (char)('1' + k);
                t[2] = ' ';
                /* (its own text: no WM_GETTEXT, US46 on 3.1) */
                if (valid_wnd(s))
                    def_gettext(valid_wnd(s), sizeof t - 3, t + 3);
                else
                    t[3] = 0;
                n = lstr_len(t);
                (void)n;
                AppendMenu(wm, MF_STRING | (s == act ? MF_CHECKED : 0), first + k, t);
                break;
            }
}

static BOOL mdi_creating;       /* WM_MDICREATE under way */

/* the child to activate after h: the first visible one under it that
   is not minimised, else a minimised one (US18: Windows 3.1, with the
   maximised child closed, activated the restored one, not the icon in
   front of it; the same after the active child is minimised) */
static HWND next_child(HWND client, HWND h)
{
    HWND s, icon = 0;
    for (s = GetWindow(client, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT))
        if (s != h && is_mdi_child(s) && IsWindowVisible(s)) {
            if (!IsIconic(s))
                return s;
            if (!icon)
                icon = s;
        }
    return icon;
}

static void child_activate(HWND client, HWND child)
{
    HWND old = active_child(client);
    BOOL frame_active;
    if (old == child)
        return;
    frame_active = top_level(client) == hwndActive;
    SetWindowWord(client, MDI_ACTIVE, (WORD)child);
    if (old && valid_wnd(old)) {
        send_message(old, WM_NCACTIVATE, FALSE, 0);
        send_message(old, WM_MDIACTIVATE, FALSE, MAKELONG(child, old));
    }
    /* the maximised child deactivated: the new one is maximised, and the
       old one restored in the new one's WM_SIZE (child_size; US18, 3.1's
       order: old WM_MDIACTIVATE(0), new WM_SIZE maximised, old WM_SIZE
       restored, new WM_MDIACTIVATE(1); US46 on 3.1, the old one's WM_SIZE
       inside the new one's). A child maximised so from its icon goes back
       to its icon when it gives the state away (US18: WM_SIZE minimised,
       36 x 36, in place of restored) */
    if (old && child && old == maxed_child(client) && valid_wnd(child)) {
        BOOL wasicon = IsIconic(child);
        ShowWindow(child, SW_SHOWMAXIMIZED);
        SetWindowWord(client, MDI_FROMICON, wasicon ? (WORD)child : 0);
    }
    if (!child || !valid_wnd(child)) {
        /* none in its place: the focus to the client (US46 on 3.1: the
           last child destroyed, its WM_MDIACTIVATE(0), then the client's
           WM_SETFOCUS) */
        if (frame_active && !mdi_creating && valid_wnd(client))
            set_focus(client);
        if (!mdi_creating)
            winmenu_update(client, 0);
        return;
    }
    set_window_pos(child, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    /* the frame active: WM_NCACTIVATE, then the focus to the client,
       which gives it to its active child unless that is an icon (US46
       on 3.1: from the old child, the client's WM_SETFOCUS, then the new
       child's). With the focus on the client already, its WM_SETFOCUS
       (wParam itself) when another child was active before, nothing
       when none was (US46 on 3.1, the active icon destroyed with the
       focus on the client: the next child got it; TK75 on 3.1, a child
       made or activated with the focus on the frame got WM_NCACTIVATE,
       WM_SETFOCUS, WM_MDIACTIVATE, with it on the client, as a child
       destroyed leaves it, the new active child did not get it. w16
       gave it after WM_MDICREATE had returned, and File Manager's
       directory window, whose tree had taken the focus by then, put it
       back and read the root of the drive). With the frame inactive
       neither, and the new child's caption stays inactive (US46) */
    if (frame_active) {
        send_message(child, WM_NCACTIVATE, TRUE, 0);
        if (valid_wnd(client) && valid_wnd(child)) {
            if (hwndFocus != client)
                set_focus(client);
            else if (old)
                send_message(client, WM_SETFOCUS, (WPARAM)client, 0);
        }
    }
    if (valid_wnd(child))
        send_message(child, WM_MDIACTIVATE, TRUE, MAKELONG(child, old));
    if (!mdi_creating)
        winmenu_update(client, 0);          /* the check mark */
}

static HWND mdi_create(HWND client, MDICREATESTRUCT __far *mc)
{
    PWND cw = valid_wnd(client);
    int n = GetWindowWord(client, MDI_COUNT);
    UINT id = GetWindowWord(client, MDI_FIRSTID) + n;
    int x = mc->x, y = mc->y, cx = mc->cx, cy = mc->cy;
    DWORD style, shown;
    HWND h;
    BOOL vis;
    if (!cw)
        return 0;
    /* the style (TK75 on 3.1, GetWindowLong after WM_MDICREATE): a
       child with a clipped caption, system menu, thick frame and both
       boxes, visible, whatever else it is given (WS_POPUP dropped); with
       MDIS_ALLCHILDSTYLES in the client's style (0001h) the style given,
       a child clipped from its siblings, visible only with WS_VISIBLE
       (StarOffice 3.1's StarView makes its documents' windows so, hidden,
       and shows them once their controls are made) */
    style = (mc->style & ~WS_POPUP) | WS_CHILD | WS_CLIPSIBLINGS;
    if (!(cw->style & MDIS_ALLCHILDSTYLES))
        style |= WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX |
                 WS_VISIBLE;
    vis = (style & WS_VISIBLE) != 0;
    {
        /* the default place and size: with step the cascade's (22), the
           client's height holds k = height / (3 step) steps; the size is
           the client's less k steps each way, the i-th child k-cycling
           down and right by a step (Windows 3.1: File Manager's first
           directory window in a 632 x 411 client, 500 x 279 at 0,0;
           the formula is also Wine's, its 16-bit MDI). i counts every
           child the client has made, those at a place of their own and
           those destroyed since too (probe US28 on 3.1, a 592 x 373
           client, k = 5: three children at 0, 22, 44; the second
           destroyed, the next at 66; all destroyed, the next at 88; one
           made at 10,10, the next one step further on; after 110 back to
           0. QuickTime's Movie Player: a movie closed and opened again
           comes back a step lower). UNVERIFIED: past 255 children (w16
           keeps a byte) */
        int step = sysmet[SM_CYCAPTION] + 2 * sysmet[SM_CYBORDER];
        int w = cw->rcClient.right - cw->rcClient.left, ht = cw->rcClient.bottom - cw->rcClient.top;
        int k = ht / (3 * step);
        int i = (WORD)GetWindowWord(client, MDI_SCROLL) >> 8;
        if (x == (int)CW_USEDEFAULT)
            x = y = step * (i % (k + 1));
        if (cx == (int)CW_USEDEFAULT) {
            cx = w - step * k;
            cy = ht - step * k;
        }
    }
    shown = style & (WS_VISIBLE | WS_MAXIMIZE | WS_MINIMIZE);
    style &= ~(WS_VISIBLE | WS_MAXIMIZE | WS_MINIMIZE);
    /* a maximised child is restored first, and the new one is not
       maximised (US18: 3.1's maximised child got WM_SIZE restored before
       the new child's first WM_SIZE) */
    if (maxed_child(client)) {
        void restore_noactivate(HWND h);
        restore_noactivate(maxed_child(client));
    }
    mdi_creating = TRUE;
    h = create_window(0, mc->szClass, mc->szTitle, style, x, y, cx, cy, client, (HMENU)id,
                      mc->hOwner, (void __far *)mc);
    if (!h) {
        mdi_creating = FALSE;
        return 0;
    }
    SetWindowWord(client, MDI_COUNT, n + 1);
    SetWindowWord(client, MDI_SCROLL, (WORD)GetWindowWord(client, MDI_SCROLL) + 0x100);
    /* a new child's system menu has Minimize grayed until it is first
       maximised (US18: 3.1's GetMenuState on a new child's system menu,
       also for one that never passes WM_SIZE on; UNVERIFIED why) */
    EnableMenuItem(GetSystemMenu(h, FALSE), SC_MINIMIZE, MF_GRAYED);
    /* maximised or minimised while still hidden, then shown, then placed
       on top without SWP_NOACTIVATE: its WM_CHILDACTIVATE, which
       DefMDIChildProc turns into its activation, comes last (TK75 on
       3.1: WM_GETMINMAXINFO, the move, WM_MOVE, WM_SIZE; WM_SHOWWINDOW,
       WM_SETVISIBLE, the show; WM_WINDOWPOSCHANGING, WM_CHILDACTIVATE.
       A child procedure that does not pass WM_CHILDACTIVATE on stays
       inactive (TK71), and a hidden one is neither shown nor activated;
       w16 showed and activated every new child itself, and StarView's
       new document window, active before its controls were made, faulted
       in its own message 046Eh) */
    if (shown & WS_MINIMIZE) {
        void minimize_new(HWND h);
        PWND w = valid_wnd(h);
        if (w) {
            w->style |= WS_MINIMIZE;
            minimize_new(h);
        }
        if (vis && valid_wnd(h))
            ShowWindow(h, SW_SHOWMINNOACTIVE);
    } else if (shown & WS_MAXIMIZE) {
        void maximize_hidden(HWND h);
        maximize_hidden(h);
        if (vis && valid_wnd(h))
            ShowWindow(h, SW_SHOW);
    } else if (vis)
        ShowWindow(h, SW_SHOW);
    if (vis && valid_wnd(h))
        set_window_pos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    if (vis && valid_wnd(h) && IsIconic(h)) {
        void icon_title_up(HWND h);
        icon_title_up(h);
    }
    mdi_creating = FALSE;
    if (!valid_wnd(h))
        return 0;
    winmenu_update(client, 0);
    return h;
}

/* WM_MDIDESTROY (US46 on 3.1, every message in order):
   - the active child gives the activation to the next one: that one to
     the top and the child to the bottom in one deferred move (both
     WM_WINDOWPOSCHANGING, the next one's WM_CHILDACTIVATE and with it
     its activation, both WM_WINDOWPOSCHANGED), the client hidden
     meanwhile when the child was maximised (its WS_VISIBLE taken away,
     no message; the next one maximised there, the child restored), then
     the client shown again (WM_SHOWWINDOW, WM_SETVISIBLE, the show);
   - the last child: hidden (ShowWindow), its controls out of the frame's
     bar if it was maximised (its frame, the frame's twice), deactivated
     (WM_NCACTIVATE, WM_MDIACTIVATE(0)), the focus to the client;
   - the children's ids: the child gets the last one, those after it move
     down one (its WM_PARENTNOTIFY carries the last id);
   - WM_MDISETMENU(TRUE) to the client, the window menu's list made again
     without it;
   - DestroyWindow, which hides it if it is still visible. */
static void mdi_destroy(HWND client, HWND child)
{
    UINT id, first, count;
    HWND s;
    if (!valid_wnd(child))
        return;
    if (active_child(client) == child) {
        HWND next = next_child(client, child);
        if (next) {
            PWND cw = valid_wnd(client);
            BOOL hid = FALSE;
            HDWP d;
            if (maxed_child(client) == child && cw && (cw->style & WS_VISIBLE)) {
                cw->style &= ~WS_VISIBLE;
                hid = TRUE;
            }
            d = BeginDeferWindowPos(2);
            if (d)
                d = DeferWindowPos(d, next, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            if (d)
                d = DeferWindowPos(d, child, HWND_BOTTOM, 0, 0, 0, 0,
                                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (d)
                EndDeferWindowPos(d);
            if (hid && (cw = valid_wnd(client)) != 0) {
                if (!(cw->style & WS_VISIBLE))
                    ShowWindow(client, SW_SHOW);
            }
        }
        if (valid_wnd(child) && active_child(client) == child) {
            ShowWindow(child, SW_HIDE);
            if (valid_wnd(child) && maxed_child(client) == child) {
                unmax(client, child, FALSE, TRUE);
                frame_redraw(client, TRUE);
            }
            if (valid_wnd(child))
                child_activate(client, 0);
        }
    }
    if (!valid_wnd(child))
        return;
    first = GetWindowWord(client, MDI_FIRSTID);
    count = GetWindowWord(client, MDI_COUNT);
    id = GetWindowWord(child, GWW_ID);
    /* the ids after it move down one, it takes the last */
    for (s = GetWindow(client, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT))
        if (s != child && is_mdi_child(s) && GetWindowWord(s, GWW_ID) > id &&
            GetWindowWord(s, GWW_ID) < first + count)
            SetWindowWord(s, GWW_ID, GetWindowWord(s, GWW_ID) - 1);
    if (id >= first && id < first + count && count)
        SetWindowWord(child, GWW_ID, first + count - 1);
    if (count)
        SetWindowWord(client, MDI_COUNT, count - 1);
    send_message(client, WM_MDISETMENU, TRUE, 0);
    if (valid_wnd(child))
        DestroyWindow(child);
}

void WINAPI U_SCROLLCHILDREN(HWND h, UINT msg, WPARAM wp, LPARAM lp);
void WINAPI CalcChildScroll(HWND h, WORD sb);

/* Window > Cascade and Tile (WM_MDICASCADE, WM_MDITILE), as Windows 3.1
   arranges Program Manager's groups (tests/scripts/user/mditile.txt:
   StartUp, Main and Games open, Games active, Accessories minimised, in
   a 504x290 client area):
   - the visible children that are not minimised take part; the row of
     icons at the bottom (SM_CYICONSPACING) is left out of the area when
     there are minimised ones;
   - cascade: the children from the bottom of the Z order up, the active
     one last; the i-th at i steps of 22 (SM_CYCAPTION + 2) right and
     down, all the size of the area less n steps: StartUp at 0,0, Main
     at 22,22, Games at 44,44, all 438x152; the Z order stays;
   - tile (vertical, the default): the active child first, then the
     others from the top; floor(sqrt(n)) rows of n / rows columns (the
     extra ones in the last rows): Games, Main, StartUp as three columns
     of 168x218.
   UNVERIFIED beyond that sample: the step's derivation, the order of
   extra windows, MDITILE_HORIZONTAL (rows and columns swapped here). A
   maximised child is restored first. */
static void arrange(HWND client, BOOL tile, WPARAM how)
{
    PWND cw = valid_wnd(client);
    HWND *list, s, act = active_child(client);
    int n = 0, i, step, icons = 0;
    RECT c;
    if (!cw)
        return;
    if (act && IsZoomed(act))
        ShowWindow(act, SW_RESTORE);
    if (act && (!valid_wnd(act) || !(PW(act)->style & WS_VISIBLE)))
        act = 0;
    for (s = cw->hwndChild; s; s = PW(s)->hwndNext)
        n++;
    list = (HWND __near *)LocalAlloc(LPTR, (n + 1) * sizeof(HWND));
    if (!list)
        return;
    n = 0;
    if (act && IsIconic(act)) {
        icons = 1;
        act = 0;
    }
    if (tile && act)
        list[n++] = act;
    for (s = cw->hwndChild; s; s = PW(s)->hwndNext) {
        PWND sw = PW(s);
        if (sw->hwndOwner || !(sw->style & WS_VISIBLE) || s == act)
            continue;
        if (sw->style & WS_MINIMIZE) {
            icons = 1;
            continue;
        }
        list[n++] = s;
    }
    if (!tile) {
        /* from the bottom up, the active one last */
        for (i = 0; i < n / 2; i++) {
            HWND t = list[i];
            list[i] = list[n - 1 - i];
            list[n - 1 - i] = t;
        }
        if (act)
            list[n++] = act;
    }
    if (!n) {
        LocalFree((HLOCAL)list);
        return;
    }
    GetClientRect(client, &c);
    if (icons)
        c.bottom -= sysmet[SM_CYICONSPACING];
    if (c.bottom < sysmet[SM_CYCAPTION])
        c.bottom = sysmet[SM_CYCAPTION];
    if (!tile) {
        int w, h;
        step = sysmet[SM_CYCAPTION] + 2 * sysmet[SM_CYBORDER];
        w = c.right - n * step;
        h = c.bottom - n * step;
        if (w < sysmet[SM_CXMIN]) w = sysmet[SM_CXMIN];
        if (h < sysmet[SM_CYMIN]) h = sysmet[SM_CYMIN];
        for (i = 0; i < n; i++)
            set_window_pos(list[i], 0, i * step, i * step, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
    } else {
        int rows = 1, k = 0, row;
        BOOL horz = (how & MDITILE_HORIZONTAL) != 0;
        while ((rows + 1) * (rows + 1) <= n)
            rows++;
        for (row = 0; row < rows; row++) {
            int cols = n / rows + (row >= rows - n % rows ? 1 : 0), col;
            for (col = 0; col < cols && k < n; col++, k++) {
                int x0, x1, y0, y1;
                if (!horz) {
                    x0 = c.right * col / cols; x1 = c.right * (col + 1) / cols;
                    y0 = c.bottom * row / rows; y1 = c.bottom * (row + 1) / rows;
                } else {
                    y0 = c.bottom * col / cols; y1 = c.bottom * (col + 1) / cols;
                    x0 = c.right * row / rows; x1 = c.right * (row + 1) / rows;
                }
                set_window_pos(list[k], 0, x0, y0, x1 - x0, y1 - y0,
                               SWP_NOACTIVATE | SWP_NOZORDER);
            }
        }
    }
    LocalFree((HLOCAL)list);
    CalcChildScroll(client, SB_BOTH);
}

LRESULT WINAPI __loadds MDIClientWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_NCDESTROY: {
        /* the frame's title kept in the string heap goes with the client
           (it stayed there: USER audit, C13) */
        WORD t = GetWindowWord(h, MDI_FRAMETEXT);
        if (t) {
            SetWindowWord(h, MDI_FRAMETEXT, 0);
            uh_free(&uhStr, t);
        }
        break;
    }
    case WM_CREATE: {
        CLIENTCREATESTRUCT __far *cc =
            (CLIENTCREATESTRUCT __far *)((CREATESTRUCT __far *)lp)->lpCreateParams;
        if (cc) {
            SetWindowWord(h, MDI_WINMENU, (WORD)cc->hWindowMenu);
            SetWindowWord(h, MDI_FIRSTID, cc->idFirstChild);
        }
        /* its scroll bars show only when children go past its edges:
           none at first (Program Manager's MDI client has the styles
           and no bars) */
        {
            PWND w = valid_wnd(h);
            if (w && (w->style & (WS_VSCROLL | WS_HSCROLL))) {
                SetWindowWord(h, MDI_SCROLL, HIWORD(w->style & (WS_VSCROLL | WS_HSCROLL)));
                w->style &= ~(WS_VSCROLL | WS_HSCROLL);
                calc_client(w);
            }
        }
        return 0;
    }
    case WM_MDICREATE:
        return (LONG)(WORD)mdi_create(h, (MDICREATESTRUCT __far *)lp);
    case WM_MDIDESTROY:
        mdi_destroy(h, (HWND)wp);
        return 0;
    case WM_MDIACTIVATE:
        child_activate(h, (HWND)wp);
        return 0;
    case WM_NCACTIVATE:                 /* (DefFrameProc's: on to the active child) */
        if (active_child(h))
            send_message(active_child(h), WM_NCACTIVATE, wp, lp);
        return 1;
    case WM_MDIGETACTIVE: {
        /* (a maximised child still hidden, none active: 0 and TRUE, TK75
           on 3.1) */
        HWND a = active_child(h), m = maxed_child(h);
        return MAKELONG(a, m && (a == m || !a));
    }
    case WM_MDIMAXIMIZE:
        ShowWindow((HWND)wp, SW_SHOWMAXIMIZED);
        return 0;
    case WM_MDIRESTORE:
        ShowWindow((HWND)wp, SW_RESTORE);
        return 0;
    case WM_MDINEXT: {
        HWND cur = wp ? (HWND)wp : active_child(h), s, last = 0;
        if (!cur)
            return 0;
        /* next: the child under it in Z order, the current one going to
           the bottom (Windows 3.1, tests/scripts/user/mditile.txt: from
           Main over StartUp, Games, Accessories, two Ctrl+F6 activate
           StartUp, then Games, leaving Games, Accessories, Main,
           StartUp); previous: the bottom one (UNVERIFIED) */
        if (!lp) {
            s = GetWindow(cur, GW_HWNDNEXT);
            while (s && (GetWindow(s, GW_OWNER) || GetClassWord(s, -32) == 32772))
                s = GetWindow(s, GW_HWNDNEXT);
            if (s) {
                child_activate(h, s);
                set_window_pos(cur, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE |
                               SWP_NOACTIVATE);
            }
        } else {
            for (s = GetWindow(h, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT))
                if (!GetWindow(s, GW_OWNER) && GetClassWord(s, -32) != 32772)
                    last = s;
            if (last && last != cur)
                child_activate(h, last);
        }
        return 0;
    }
    case WM_MDISETMENU: {
        /* wParam TRUE: the window menu's list made again, lParam not
           used; else lParam's frame menu (0: the same) and window menu
           (0: the same). The list leaves the old window menu, a maximised
           child's controls the old bar, and both go into the new ones
           (US18). The old frame menu is returned */
        HWND frame = GetParent(h), m = maxed_child(h);
        HMENU old = GetMenu(frame);
        if (!wp) {
            if (LOWORD(lp) && m)
                bar_remove_from(old, m);
            if (HIWORD(lp)) {
                winmenu_clear(h, (HMENU)GetWindowWord(h, MDI_WINMENU));
                SetWindowWord(h, MDI_WINMENU, HIWORD(lp));
            }
            if (LOWORD(lp)) {
                SetMenu(frame, (HMENU)LOWORD(lp));
                if (m)
                    bar_add(h, m);
            }
        }
        winmenu_update(h, 0);
        return (LONG)(WORD)old;
    }
    case WM_MDICASCADE:
        arrange(h, FALSE, wp);
        return 1;
    case WM_MDITILE:
        arrange(h, TRUE, wp);
        return 1;
    case WM_MDIICONARRANGE:
        ArrangeIconicWindows(h);
        return 0;
    case WM_HSCROLL:
    case WM_VSCROLL:
        U_SCROLLCHILDREN(h, msg, wp, lp);
        return 0;
    case WM_SETFOCUS: {
        HWND a = active_child(h);
        if (a && valid_wnd(a) && !IsIconic(a))
            set_focus(a);
        return 0;
    }
    case WM_SIZE: {
        /* (or the active child, zoomed before it had a WM_SIZE to say so:
           TK75 "all0 sv client grown" on 3.1, maximised in a 0 x 0 client
           and the client then grown, it filled the client) */
        HWND a = maxed_child(h);
        if (!a && (a = active_child(h)) != 0 && !valid_wnd(a))
            a = 0;
        if (a && IsZoomed(a)) {
            RECT r;
            GetClientRect(h, &r);
            MoveWindow(a, -sysmet[SM_CXFRAME], -sysmet[SM_CYFRAME] - sysmet[SM_CYCAPTION] +
                       sysmet[SM_CYBORDER], r.right + 2 * sysmet[SM_CXFRAME],
                       r.bottom + 2 * sysmet[SM_CYFRAME] + sysmet[SM_CYCAPTION] - sysmet[SM_CYBORDER],
                       TRUE);
        } else if (wp != SIZE_MINIMIZED)
            /* the bars follow the area (3.1: File Manager made narrower
               than its directory window shows a horizontal bar, thumb at
               the left) */
            CalcChildScroll(h, SB_BOTH);
        break;
    }
    }
    return DefWindowProc(h, msg, wp, lp);
}

LRESULT WINAPI DefFrameProc(HWND h, HWND client, UINT msg, WPARAM wp, LPARAM lp)
{
    if (client && valid_wnd(client)) {
        switch (msg) {
        case WM_COMMAND: {
            UINT first = GetWindowWord(client, MDI_FIRSTID);
            if (wp >= first && wp < first + GetWindowWord(client, MDI_COUNT)) {
                HWND s;
                for (s = GetWindow(client, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT))
                    if (GetWindowWord(s, GWW_ID) == wp) {
                        if (IsIconic(s))
                            ShowWindow(s, SW_RESTORE);
                        child_activate(client, s);
                        break;
                    }
                return 0;
            }
            if (wp >= 0xF000) {             /* a maximised child's system menu */
                HWND a = active_child(client);
                if (a)
                    return send_message(a, WM_SYSCOMMAND, wp, lp);
            }
            break;
        }
        case WM_SETFOCUS:
            /* on to the client (and its active child) only when there is
               an active child: with none the frame keeps it, and the first
               child made takes it in its activation (TK75 on 3.1: with the
               focus on the client a new child did not get it, with it on
               the frame it did; Program Manager makes its groups after its
               frame has the focus, and its active group answers keys.
               UNVERIFIED: with an icon active, the frame keeps it too) */
            {
                HWND a = active_child(client);
                if (a && !IsIconic(a))
                    set_focus(client);
            }
            return 0;
        case WM_SETTEXT: {
            /* the frame's own title kept; with a maximised child its
               title follows in brackets (US18) */
            WORD t = GetWindowWord(client, MDI_FRAMETEXT);
            if (t)
                uh_free(&uhStr, t);
            SetWindowWord(client, MDI_FRAMETEXT, uh_strdup(lp ? (LPCSTR)lp : ""));
            if (maxed_child(client)) {
                frame_text(client);
                return 1;
            }
            break;
        }
        case WM_SIZE: {
            RECT r;
            GetClientRect(h, &r);
            MoveWindow(client, 0, 0, r.right, r.bottom, TRUE);
            return 0;
        }
        case WM_NCACTIVATE: {
            /* through the client (3.1, W32MG) */
            if (valid_wnd(client))
                send_message(client, WM_NCACTIVATE, wp, lp);
            break;
        }
        case WM_MENUCHAR:
            break;
        }
    }
    return DefWindowProc(h, msg, wp, lp);
}

LRESULT WINAPI DefMDIChildProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND client = client_of(h);
    switch (msg) {
    case WM_SIZE:
        if (client)
            child_sized(client, h, wp);
        break;
    case WM_SETTEXT: {
        LRESULT r = DefWindowProc(h, msg, wp, lp);
        if (client) {
            if (maxed_child(client) == h)
                frame_text(client);
            winmenu_update(client, 0);
        }
        return r;
    }
    case WM_DESTROY:
        /* destroyed while maximised, not by WM_MDIDESTROY */
        if (client && maxed_child(client) == h) {
            unmax(client, h, FALSE, FALSE);
            frame_redraw(client, TRUE);
        }
        break;
    case WM_WINDOWPOSCHANGED:
        /* moved or sized: the client's scroll bars follow */
        if (client && !IsZoomed(h))
            CalcChildScroll(client, SB_BOTH);
        break;
    case WM_SETFOCUS:
        if (client && active_child(client) != h)
            child_activate(client, h);
        break;
    case WM_CHILDACTIVATE:
        if (client)
            child_activate(client, h);
        return 0;
    case WM_MOUSEACTIVATE: {
        LONG r = DefWindowProc(h, msg, wp, lp);
        if (client && active_child(client) != h)
            child_activate(client, h);
        return r;
    }
    case WM_NCACTIVATE:
        break;
    case WM_CLOSE:
        if (client)
            send_message(client, WM_MDIDESTROY, (WPARAM)h, 0);
        return 0;
    case WM_SYSCOMMAND:
        switch (wp & 0xFFF0) {
        case SC_MAXIMIZE:
            if (client)
                send_message(client, WM_MDIMAXIMIZE, (WPARAM)h, 0);
            return 0;
        case SC_NEXTWINDOW:
            if (client)
                send_message(client, WM_MDINEXT, 0, 0);
            return 0;
        case SC_PREVWINDOW:
            /* (TranslateMDISysAccel's Ctrl+Shift+F6: the previous child,
               not DefWindowProc's other application: USER audit, H16) */
            if (client)
                send_message(client, WM_MDINEXT, 0, 1);
            return 0;
        case SC_KEYMENU:
            if (client && GetParent(client))
                return send_message(GetParent(client), WM_SYSCOMMAND, wp, lp);
            break;
        }
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO __far *mm = (MINMAXINFO __far *)lp;
        RECT r;
        if (client) {
            GetClientRect(client, &r);
            mm->ptMaxSize.x = r.right + 2 * sysmet[SM_CXFRAME];
            mm->ptMaxSize.y = r.bottom + 2 * sysmet[SM_CYFRAME] + sysmet[SM_CYCAPTION] -
                              sysmet[SM_CYBORDER];
            mm->ptMaxPosition.x = -sysmet[SM_CXFRAME];
            mm->ptMaxPosition.y = -sysmet[SM_CYFRAME] - sysmet[SM_CYCAPTION] + sysmet[SM_CYBORDER];
            mm->ptMaxTrackSize = mm->ptMaxSize;
        }
        return 0;
    }
    case WM_MENUCHAR:
        return MAKELONG(0, 2);
    }
    return DefWindowProc(h, msg, wp, lp);
}

BOOL WINAPI TranslateMDISysAccel(HWND client, MSG __far *m)
{
    HWND a;
    if (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN)
        return FALSE;
    if (!(GetKeyState(VK_CONTROL) & 0x8000) || !valid_wnd(client))
        return FALSE;
    a = active_child(client);
    if (!a || !IsWindowEnabled(a))
        return FALSE;
    switch (m->wParam) {
    case VK_F4:
        PostMessage(a, WM_SYSCOMMAND, SC_CLOSE, 0);
        return TRUE;
    case VK_F6:
    case VK_TAB:
        PostMessage(a, WM_SYSCOMMAND, (GetKeyState(VK_SHIFT) & 0x8000) ? SC_PREVWINDOW :
                    SC_NEXTWINDOW, 0);
        return TRUE;
    }
    return FALSE;
}

BOOL bars_stay;                         /* SPI_SETBORDER: no bars come or go (misc.c) */

/* The MDI client's scroll bars (made with WS_HSCROLL/WS_VSCROLL, kept in
   MDI_SCROLL): shown while children reach past its edges; the range runs
   over the children's extent and the client area, the position 0 being
   where the children are now (UNVERIFIED: Windows 3.1's exact ranges and
   which children count - here the visible, not minimised ones). */
void WINAPI CalcChildScroll(HWND h, WORD sb)
{
    PWND w = valid_wnd(h);
    WORD want = (WORD)GetWindowWord(h, MDI_SCROLL) & 0xFF;
    RECT u, c;
    HWND s;
    int bar;
    if (bars_stay)
        return;
    if (!w || !want)
        return;
    GetClientRect(h, &c);
    u = c;
    for (s = w->hwndChild; s; s = PW(s)->hwndNext) {
        PWND sw = PW(s);
        RECT r = sw->rcWindow;
        if (!(sw->style & WS_VISIBLE) || (sw->style & WS_MINIMIZE) || sw->hwndOwner)
            continue;
        OffsetRect(&r, -w->rcClient.left, -w->rcClient.top);
        UnionRect(&u, &u, &r);
    }
    for (bar = SB_HORZ; bar <= SB_VERT; bar++) {
        int lo = bar == SB_HORZ ? u.left : u.top;
        int hi = bar == SB_HORZ ? u.right - c.right : u.bottom - c.bottom;
        DWORD style = bar == SB_HORZ ? WS_HSCROLL : WS_VSCROLL;
        if (sb != SB_BOTH && sb != (WORD)bar)
            continue;
        if (!(want & HIWORD(style)))
            continue;
        if (lo < 0 || hi > 0) {
            SetScrollRange(h, bar, lo, hi, FALSE);
            SetScrollPos(h, bar, 0, FALSE);
            if (!(PW(h)->style & style))
                ShowScrollBar(h, bar, TRUE);
            else
                RedrawWindow(h, NULL, NULL, RDW_FRAME | RDW_INVALIDATE);
        } else if (PW(h)->style & style)
            ShowScrollBar(h, bar, FALSE);
    }
}

/* USER.463: the MDI client's WM_HSCROLL/WM_VSCROLL - the children move */
void WINAPI U_SCROLLCHILDREN(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    int bar = msg == WM_VSCROLL ? SB_VERT : SB_HORZ, lo, hi, pos, np;
    RECT c;
    if (!valid_wnd(h))
        return;
    GetScrollRange(h, bar, &lo, &hi);
    pos = GetScrollPos(h, bar);
    GetClientRect(h, &c);
    switch (wp) {
    case SB_LINEUP: np = pos - 8; break;
    case SB_LINEDOWN: np = pos + 8; break;
    case SB_PAGEUP: np = pos - (bar == SB_VERT ? c.bottom : c.right); break;
    case SB_PAGEDOWN: np = pos + (bar == SB_VERT ? c.bottom : c.right); break;
    case SB_TOP: np = lo; break;
    case SB_BOTTOM: np = hi; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: np = (int)LOWORD(lp); break;
    case SB_ENDSCROLL:
        CalcChildScroll(h, bar);
        return;
    default: return;
    }
    if (np < lo)
        np = lo;
    if (np > hi)
        np = hi;
    if (np == pos)
        return;
    SetScrollPos(h, bar, np, TRUE);
    if (bar == SB_VERT)
        ScrollWindow(h, 0, pos - np, NULL, NULL);
    else
        ScrollWindow(h, pos - np, 0, NULL, NULL);
}

/* ---- the desktop's windows: TileChildWindows, CascadeChildWindows and
   ArrangeIconicWindows(desktop), the Task List's Tile, Cascade and
   Arrange Icons. Measured on Windows 3.1 with probe TM3 (tests/apps/
   tm3.c, ARCHITECTURE.md 15.5), 640x480:
   - the windows: the parent's visible children that are not owned and not
     minimised (with MDITILE_SKIPDISABLED, 2, not disabled either); a
     maximised one is restored first; one without WS_THICKFRAME is only
     moved; Z order is kept;
   - the area: the parent's client, less a row of icons
     (SM_CYICONSPACING) at the bottom when a visible child is minimised;
   - Tile: in columns, filled top to bottom, the windows taken from the
     top of the Z order. With s = the integer square root of the count,
     MDITILE_VERTICAL (0) makes count / s columns, MDITILE_HORIZONTAL (1)
     s columns; each column holds count / columns windows, the last
     (count % columns) columns one more. A cell is area / columns wide
     and area / (its column's windows) high, at whole multiples of that
     (3 columns of 640: 213 wide at 0, 213, 426);
   - Cascade: from the bottom of the Z order up, the i-th at (i mod k) *
     step down and right, step SM_CYCAPTION + 2 (22), where k - 1 is the
     area's height / 3 / step (7 on 480 lines, 6 with icons): all of them
     area - (k - 1) * step in size (486 x 326), however many there are;
   - both return 1.
   - ArrangeIconicWindows: the visible minimised children go to slots
     SM_CXICONSPACING apart from the left, rows SM_CYICONSPACING high from
     the bottom up (an icon at x + (spacing - SM_CXICON) / 2, at the row's
     top: 21,408 first); they are taken in the order of the slot row
     nearest to each icon's top (bottom row first), then left to right;
     it returns the number of icons. */
static int desk_list(PWND p, HWND *list, int max, WORD flags, BOOL *icons)
{
    HWND s;
    int n = 0;
    *icons = FALSE;
    for (s = p->hwndChild; s; s = PW(s)->hwndNext) {
        PWND sw = PW(s);
        if (!(sw->style & WS_VISIBLE))
            continue;
        if (sw->style & WS_MINIMIZE) {
            if (!sw->hwndOwner)
                *icons = TRUE;
            continue;
        }
        if (sw->hwndOwner || ((flags & MDITILE_SKIPDISABLED) && (sw->style & WS_DISABLED)))
            continue;
        if (n < max)
            list[n++] = s;
    }
    return n;
}

static void desk_area(PWND p, BOOL icons, RECT *a)
{
    SetRect(a, 0, 0, p->rcClient.right - p->rcClient.left, p->rcClient.bottom - p->rcClient.top);
    if (icons)
        a->bottom -= sysmet[SM_CYICONSPACING];
}

/* (exactly there: on 3.1 tiled Notepad, CS_BYTEALIGNCLIENT, stays at
   x 0, its client at 4; boot-test case taskman) */
extern BOOL no_byte_align;
static void desk_place(HWND h, int x, int y, int cx, int cy)
{
    if (IsZoomed(h))
        ShowWindow(h, SW_RESTORE);
    if (!valid_wnd(h))
        return;
    no_byte_align = TRUE;
    set_window_pos(h, 0, x, y, cx, cy, SWP_NOACTIVATE | SWP_NOZORDER |
                   ((PW(h)->style & WS_THICKFRAME) ? 0 : SWP_NOSIZE));
    no_byte_align = FALSE;
}

#define DESK_MAX 128
WORD WINAPI TileChildWindows(HWND parent, WORD flags)
{
    PWND p = valid_wnd(parent);
    HWND *list;
    BOOL icons;
    RECT a;
    int n, s, cols, col, k = 0;
    if (!p)
        return 0;
    list = (HWND __near *)LocalAlloc(LPTR, DESK_MAX * sizeof(HWND));
    if (!list)
        return 0;
    n = desk_list(p, list, DESK_MAX, flags, &icons);
    desk_area(p, icons, &a);
    for (s = 1; (s + 1) * (s + 1) <= n; s++)
        ;
    cols = (flags & MDITILE_HORIZONTAL) ? s : n / s;
    if (cols < 1)
        cols = 1;
    for (col = 0; col < cols && k < n; col++) {
        int rows = n / cols + (col >= cols - n % cols ? 1 : 0), row;
        int cw = a.right / cols, rh = a.bottom / rows;
        for (row = 0; row < rows && k < n; row++, k++)
            desk_place(list[k], col * cw, row * rh, cw, rh);
    }
    LocalFree((HLOCAL)list);
    return 1;
}

WORD WINAPI CascadeChildWindows(HWND parent, WORD flags)
{
    PWND p = valid_wnd(parent);
    HWND *list;
    BOOL icons;
    RECT a;
    int n, i, step = sysmet[SM_CYCAPTION] + 2 * sysmet[SM_CYBORDER], k;
    if (!p)
        return 0;
    list = (HWND __near *)LocalAlloc(LPTR, DESK_MAX * sizeof(HWND));
    if (!list)
        return 0;
    n = desk_list(p, list, DESK_MAX, flags, &icons);
    desk_area(p, icons, &a);
    k = a.bottom / 3 / step + 1;
    if (k < 1)                          /* (a client lower than its icons' row: USER audit, C10) */
        k = 1;
    for (i = 0; i < n; i++) {
        int o = ((n - 1 - i) % k) * step;
        desk_place(list[i], o, o, a.right - (k - 1) * step, a.bottom - (k - 1) * step);
    }
    LocalFree((HLOCAL)list);
    return 1;
}

static UINT desk_icons(PWND p)
{
    HWND list[48], s;
    int key[48];
    int n = 0, i, j, cx = sysmet[SM_CXICONSPACING], cy = sysmet[SM_CYICONSPACING];
    int h = p->rcClient.bottom - p->rcClient.top, per;
    for (s = p->hwndChild; s && n < 48; s = PW(s)->hwndNext) {
        PWND sw = PW(s);
        int y, row, best = 0, d, bd = 0x7FFF;
        if ((sw->style & (WS_MINIMIZE | WS_VISIBLE)) != (WS_MINIMIZE | WS_VISIBLE))
            continue;
        y = sw->rcWindow.top - p->rcClient.top;
        for (row = 0; h - cy * (row + 1) + cy > 0; row++) {
            d = y - (h - cy * (row + 1));
            if (d < 0)
                d = -d;
            if (d < bd)
                bd = d, best = row;
        }
        /* (the key: the row, then the left edge) */
        key[n] = best * 2048 + (sw->rcWindow.left - p->rcClient.left + 1024) / 1;
        list[n++] = s;
    }
    /* insertion sort, stable */
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && key[j - 1] > key[j]; j--) {
            int t = key[j];
            HWND u = list[j];
            key[j] = key[j - 1], list[j] = list[j - 1];
            key[j - 1] = t, list[j - 1] = u;
        }
    per = (p->rcClient.right - p->rcClient.left) / cx;
    if (per < 1)
        per = 1;
    for (i = 0; i < n; i++)
        set_window_pos(list[i], 0, (i % per) * cx + (cx - sysmet[SM_CXICON]) / 2, h - cy * (1 + i / per),
                       0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    return n;
}

/* minimised children in rows along the bottom, in the desktop's order
   and places (3.1, Program Manager's Window > Arrange Icons with a group
   icon active: Accessories at 21,218, StartUp at 171,218 and Games
   dragged to 330,215 went to 21, 96 and 171 in that order, each at the
   row's top, 218 in a 290-line client; w16 took them in Z order, Games
   first, 2 lines lower). UNVERIFIED: the return value (the height of a
   row, as before; the desktop's is the count, TM3) */
UINT WINAPI ArrangeIconicWindows(HWND parent)
{
    PWND p = valid_wnd(parent);
    UINT n;
    if (!p)
        return 0;
    n = desk_icons(p);
    if (parent == hwndDesktop)
        return n;
    return n ? sysmet[SM_CYICONSPACING] : 0;
}

/* ---- icon titles (#32772): the caption under a minimised window ---- */
static HFONT hfontIconTitle;

static LOGFONT set_font;                /* SPI_SETICONTITLELOGFONT's */
static BOOL font_set;
BOOL icon_title_wrap(void);             /* misc.c */

/**
 * @brief The icon titles' font: the one set, else WIN.INI's.
 * @param lf gets it
 */
void icon_logfont(LOGFONT __far *lf)
{
    char face[LF_FACESIZE];
    int size;
    if (font_set) {
        *lf = set_font;
        return;
    }
    size = GetProfileInt("desktop", "IconTitleSize", 8);
    fmemset(lf, 0, sizeof *lf);
    GetProfileString("desktop", "IconTitleFaceName", "MS Sans Serif", face, sizeof face);
    lstr_cpyn(lf->lfFaceName, face, LF_FACESIZE);
    /* (a size below 0: a height as SPI_SETICONTITLELOGFONT writes it) */
    lf->lfHeight = size < 0 ? size : -(size * GetDeviceCaps(hdcScreen, LOGPIXELSY) / 72);
    lf->lfWeight = GetProfileInt("desktop", "IconTitleStyle", 0) ? FW_BOLD : FW_NORMAL;
}

/** @brief Another font. @param lf NULL: the usual one */
void icon_setfont(const LOGFONT __far *lf)
{
    font_set = lf != 0;
    if (lf)
        set_font = *lf;
    if (hfontIconTitle)
        delete_private(hfontIconTitle);
    hfontIconTitle = 0;
}

static HFONT icon_font(void)
{
    if (!hfontIconTitle) {
        LOGFONT lf;
        icon_logfont(&lf);
        hfontIconTitle = CreateFontIndirect(&lf);
        if (hfontIconTitle)
            G_MAKEOBJECTPRIVATE(hfontIconTitle, TRUE);
    }
    return hfontIconTitle;
}

/** @brief How titles are drawn: in several lines or in one. */
static UINT title_format(void)
{
    return DT_CENTER | DT_NOPREFIX | (icon_title_wrap() ? DT_WORDBREAK : DT_SINGLELINE);
}

/** @brief Every icon's title sized and placed anew: another font or format. */
void retitle_icons(void)
{
    HWND h, c;
    for (h = PW(hwndDesktop)->hwndChild; h; h = PW(h)->hwndNext) {
        if ((PW(h)->style & (WS_MINIMIZE | WS_VISIBLE)) == (WS_MINIMIZE | WS_VISIBLE))
            replace_icon_title(h);
        for (c = PW(h)->hwndChild; c; c = PW(c)->hwndNext)
            if ((PW(c)->style & (WS_MINIMIZE | WS_VISIBLE)) == (WS_MINIMIZE | WS_VISIBLE))
                replace_icon_title(c);
    }
}

/* An icon title is a window of class #32772 in the minimised window's
   parent, owned by it, just under the icon, sized to its text (word
   wrapped to the icon spacing); it shows the owner's text, white on the
   active caption colour when the owner is active, else black on the
   parent's background (measured on Windows 3.1; UNVERIFIED in detail). */
static void title_place(HWND t, PWND w)
{
    HDC hdc = hdcScreen;
    RECT r;
    char text[80];
    HFONT old;
    PWND p = PW(w->hwndParent);
    def_gettext(w, sizeof text, text);  /* its own text, not WM_GETTEXT: see below */
    old = SelectObject(hdc, icon_font());
    SetRect(&r, 0, 0, sysmet[SM_CXICONSPACING] - 2, 0);
    DrawText(hdc, text, -1, &r, DT_CALCRECT | title_format());
    SelectObject(hdc, old);
    {
        /* the text's width plus 4, centred under the icon (Windows 3.1:
           "Accessories", 57 pixels, under the icon at 93-129 is a title
           window at 81-142, 13 high: SNAP's window dump) */
        int cx = r.right - r.left + 4;
        int x = (w->rcWindow.left + w->rcWindow.right) / 2 - cx / 2;
        int y = w->rcWindow.bottom;
        if (w->style & WS_CHILD) {
            x -= p->rcClient.left;
            y -= p->rcClient.top;
        }
        set_window_pos(t, HW(w), x, y, cx, r.bottom - r.top, SWP_NOACTIVATE);
    }
}

HWND make_icon_title(HWND h)
{
    PWND w = valid_wnd(h);
    HWND t;
    if (!w)
        return 0;
    t = create_window(WS_EX_NOPARENTNOTIFY, MAKEINTRESOURCE(32772), NULL,
                      ((w->style & WS_CHILD) ? WS_CHILD : WS_POPUP) | WS_CLIPSIBLINGS,
                      0, 0, 0, 0, (w->style & WS_CHILD) ? w->hwndParent : h, 0,
                      hInstUser, NULL);
    if (!t)
        return 0;
    PW(t)->hwndOwner = h;
    /* (the icon's queue, whichever task minimised it: a title made for
       another task's ShowWindow belonged to that task and went with it,
       leaving the icon without one) */
    PW(t)->hq = w->hq;
    title_place(t, PW(h));
    /* (a child icon's just above it: US46 on 3.1, an MDI child made
       minimised, its title before it in the client's list) */
    if (w->style & WS_CHILD) {
        HWND prev = GetWindow(h, GW_HWNDPREV);
        set_window_pos(t, prev ? prev : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE |
                       SWP_SHOWWINDOW | SWP_NOACTIVATE);
    } else
        set_window_pos(t, h, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE);
    return t;
}

void move_icon_title(HWND t, HWND h)
{
    if (valid_wnd(t) && valid_wnd(h))
        title_place(t, PW(h));
}

/* set while WM_NCACTIVATE redraws an icon's title (pos.c) */
BOOL icon_title_known;

static BOOL title_drawn;

/* the title: the owner asked whether it is the active icon (0035h,
   WM_ISACTIVEICON: Schulman, Undocumented Windows), unless its
   WM_NCACTIVATE redraws the title, and for its text with WM_GETTEXT, 80
   characters (3.1, US46: an MDI child's icon; WM_GETTEXT alone from its
   WM_NCACTIVATE); then the owner's own text drawn */
static void title_draw(HWND h, HDC hdc)
{
    PWND w = valid_wnd(h), o;
    HWND oh;
    char text[80];
    RECT r;
    BOOL active;
    HFONT old;
    title_drawn = TRUE;
    if (!w || !(o = valid_wnd(oh = w->hwndOwner)))
        return;
    if (!icon_title_known)
        send_message(oh, 0x0035, 0, 0);
    if (valid_wnd(oh))
        send_message(oh, WM_GETTEXT, sizeof text, (LPARAM)(LPSTR)text);
    if (!(w = valid_wnd(h)) || !(o = valid_wnd(oh)))
        return;
    active = (o->flags & WF_ACTIVEFRAME) != 0;
    old = SelectObject(hdc, icon_font());
    GetClientRect(h, &r);
    FillRect(hdc, &r, sysbrush[active ? COLOR_ACTIVECAPTION :
                                (w->style & WS_CHILD) ? COLOR_APPWORKSPACE : COLOR_BACKGROUND]);
    /* the owner's own text, not what it answers to WM_GETTEXT (3.1:
       WINOLDAP's window gives GetWindowText "" - probe TM1, and the
       Task List leaves it out - while its icon is titled with the
       program's name: ARCHITECTURE.md 15.5) */
    def_gettext(o, sizeof text, text);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, syscolor[active ? COLOR_CAPTIONTEXT : COLOR_WINDOWTEXT]);
    /* the text one pixel in from the left (Program Manager's icon titles,
       pixel-compared), centred in one pixel more than the text's width:
       Paintbrush's second line "(Untitled)", an odd number of pixels
       narrower, lands half a pixel right (3.1, pixel-compared) */
    r.left += 1;
    r.right -= 2;
    DrawText(hdc, text, -1, &r, title_format());
    SelectObject(hdc, old);
}

LRESULT WINAPI __loadds IconTitleWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    /* drawn with its background (3.1, US46: the title of an MDI child's
       icon uncovered asked its owner 0035h and WM_GETTEXT within the
       SetWindowPos that uncovered it, when backgrounds are erased) */
    case WM_ERASEBKGND:
        title_draw(h, (HDC)wp);
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        title_drawn = FALSE;
        BeginPaint(h, &ps);
        if (!title_drawn && valid_wnd(h))
            title_draw(h, ps.hdc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    }
    return DefWindowProc(h, msg, wp, lp);
}
