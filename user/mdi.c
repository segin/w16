/**
 * @file mdi.c
 * @brief The multiple document interface (3.1 SDK): the MDICLIENT class,
 *        DefFrameProc, DefMDIChildProc, TranslateMDISysAccel,
 *        CalcChildScroll, ArrangeIconicWindows, and icon titles (class
 *        #32772).
 *
 * The MDI client keeps its state in its window extra bytes (Windows 3.1's
 * class has 16: US2) - w16's layout of them is its own: the active child,
 * the window menu, the first child id, the number of children, and whether
 * the active child is maximised.
 */
#include "user.h"

#ifndef MDIS_ALLCHILDSTYLES
#define MDIS_ALLCHILDSTYLES 0x0001      /* the client's style: children as asked (3.1) */
#endif

/** MDICLIENT's extra bytes (w16's layout). */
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

/** The icon titles' class, as an atom, and where GetClassWord has it. */
#define TITLE_CLASS   32772
#define CLASS_ATOM    (-32)
/** The bitmaps of a maximised child's controls (frame_bitmap). */
#define FB_CLOSE      0
#define FB_RESTORE    1
/** The most of the frame's title that is shown. */
#define FRAME_TEXT    120
/** The children the window menu lists. */
#define MDI_LISTMAX   9
/** The windows Tile and Cascade take, and the icons that are arranged. */
#define DESK_MAX      128
#define ICONS_MAX     48
/** A scroll bar's line. */
#define SCROLL_LINE   8
/** What an icon asks its owner before its title is drawn (0035h: Schulman,
 *  Undocumented Windows). */
#define WM_ISACTIVEICON 0x0035
/** An icon's title is cut to this, with its NUL. */
#define TITLE_TEXT    80
/** The style of a window whose place and size stay, and its Z order. */
#define SWP_STAY      (SWP_NOMOVE | SWP_NOSIZE)
/** A visible icon's style. */
#define WS_ICON       (WS_MINIMIZE | WS_VISIBLE)
/** The key state's bit for a key that is down. */
#define KEY_DOWN      0x8000

LONG def_gettext(PWND w, WORD n, LPSTR buf);    /* win.c: a window's own text */
HBITMAP frame_bitmap(int which);                /* defwnd.c */
void menu_track_bar_at(HWND h, int i);          /* menu.c */
void restore_noactivate(HWND h);                /* pos.c, as these */
void minimize_new(HWND h);
void maximize_hidden(HWND h);
void icon_title_up(HWND h);
extern BOOL no_byte_align;
BOOL icon_title_wrap(void);                     /* misc.c */
void WINAPI U_SCROLLCHILDREN(HWND h, UINT msg, WPARAM wp, LPARAM lp);
void WINAPI CalcChildScroll(HWND h, WORD sb);

static BOOL mdi_creating;       /* WM_MDICREATE under way */

/* ---- the client and its children ---- */

/** @brief A child's MDI client, 0 for a bad window. */
static HWND client_of(HWND child)
{
    PWND w = valid_wnd(child);
    return w ? w->hwndParent : 0;
}

/** @brief The client's active child, 0 for none. */
static HWND active_child(HWND client)
{
    return (HWND)GetWindowWord(client, MDI_ACTIVE);
}

/** @brief The child whose controls are in the frame's bar, 0 for none. */
static HWND maxed_child(HWND client)
{
    HWND m = (HWND)GetWindowWord(client, MDI_MAXED);
    return m && valid_wnd(m) ? m : 0;
}

/** @brief Whether a window in the client is a child, not an icon's title. */
static BOOL is_mdi_child(HWND s)
{
    return !GetWindow(s, GW_OWNER) && GetClassWord(s, CLASS_ATOM) != TITLE_CLASS;
}

/** @brief The first child from s on, down the Z order; 0 for none. */
static HWND child_from(HWND s)
{
    while (s && !is_mdi_child(s))
        s = GetWindow(s, GW_HWNDNEXT);
    return s;
}

/** @brief The client's topmost child; 0 for none. */
static HWND first_child(HWND client)
{
    return child_from(GetWindow(client, GW_CHILD));
}

/** @brief The child under s; 0 for none. */
static HWND child_below(HWND s)
{
    return child_from(GetWindow(s, GW_HWNDNEXT));
}

/** @brief A maximised child's rectangle: its frame and caption outside the
 *         client. @param r receives it, in the client */
static void max_rect(HWND client, RECT *r)
{
    int fx = sysmet[SM_CXFRAME], fy = sysmet[SM_CYFRAME];
    GetClientRect(client, r);
    InflateRect(r, fx, fy);
    r->top -= sysmet[SM_CYCAPTION] - sysmet[SM_CYBORDER];
}

/** @brief How far apart cascaded windows are (22 on VGA). */
static int cascade_step(void)
{
    return sysmet[SM_CYCAPTION] + 2 * sysmet[SM_CYBORDER];
}

/** @brief The whole square root of n, at least 1. */
static int whole_root(int n)
{
    int s = 1;
    while ((s + 1) * (s + 1) <= n)
        s++;
    return s;
}

/** @brief How many of n windows column i of cols has: the last ones one more
 *         where they do not go even. */
static int column_count(int n, int cols, int i)
{
    return n / cols + (i >= cols - n % cols ? 1 : 0);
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

/**
 * @brief Shows the frame's own title (DefFrameProc's WM_SETTEXT keeps it), and
 *        the maximised child's in brackets after it.
 *
 * US18: "US18 - [Three]"; a new frame title while maximised gives "Frame2 -
 * [Renamed]". The frame is not sent WM_SETTEXT for it. The child's own text,
 * not WM_GETTEXT (TK75 on 3.1, a child maximised while hidden got none).
 */
static void frame_text(HWND client)
{
    HWND frame = GetParent(client), m = maxed_child(client);
    WORD t = GetWindowWord(client, MDI_FRAMETEXT);
    char buf[200];
    int n;
    if (!frame)
        return;
    if (!t) {
        GetWindowText(frame, buf, FRAME_TEXT);
        t = uh_strdup(buf);
        SetWindowWord(client, MDI_FRAMETEXT, t);
    }
    buf[0] = 0;
    if (t)
        lstr_cpyn(buf, (LPCSTR)UH_PTR(&uhStr, t), FRAME_TEXT);
    if (m) {
        n = lstr_len(buf);
        lstr_cpyn(buf + n, " - [", 5);
        n += 4;
        def_gettext(PW(m), sizeof buf - n - 2, buf + n);
        n = lstr_len(buf);
        buf[n] = ']';
        buf[n + 1] = 0;
    }
    DefWindowProc(frame, WM_SETTEXT, 0, (LPARAM)(LPSTR)buf);
}

/** What a child's system menu has enabled, for sys_states. */
#define SYS_RESTORE 1
#define SYS_MOVE    2
#define SYS_SIZE    4
#define SYS_MIN     8
#define SYS_MAX     16

/** @brief Enables a child's system menu's items, the others grayed. @param on
 *         SYS_ bits */
static void sys_states(HWND child, int on)
{
    HMENU m = GetSystemMenu(child, FALSE);
    EnableMenuItem(m, SC_RESTORE, on & SYS_RESTORE ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, SC_MOVE, on & SYS_MOVE ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, SC_SIZE, on & SYS_SIZE ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, SC_MINIMIZE, on & SYS_MIN ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, SC_MAXIMIZE, on & SYS_MAX ? MF_ENABLED : MF_GRAYED);
}

/**
 * @brief Puts a child's controls into the frame's bar.
 *
 * The system box's bitmap is OBM_CLOSE, which menu.c draws as a child's box (its
 * right half and a black line, 19 x 18).
 */
static void bar_add(HWND client, HWND child)
{
    HMENU bar = GetMenu(GetParent(client)), s = GetSystemMenu(child, FALSE);
    if (!bar || !s)
        return;
    InsertMenu(bar, 0, MF_BYPOSITION | MF_POPUP | MF_BITMAP, (UINT)s,
               (LPCSTR)MAKELONG(frame_bitmap(FB_CLOSE), 0));
    AppendMenu(bar, MF_HELP | MF_BITMAP, SC_RESTORE, (LPCSTR)MAKELONG(frame_bitmap(FB_RESTORE), 0));
}

/**
 * @brief Takes a child's controls out of a menu bar.
 * @param bar the bar, may be 0
 * @return TRUE if its system menu was there
 */
static BOOL bar_remove(HMENU bar, HWND child)
{
    PWND w = valid_wnd(child);
    BOOL was;
    int last;
    if (!bar || !IsMenu(bar))
        return FALSE;
    was = w && w->hSysMenu && GetSubMenu(bar, 0) == (HMENU)w->hSysMenu;
    if (was)
        RemoveMenu(bar, 0, MF_BYPOSITION);
    last = GetMenuItemCount(bar) - 1;
    if (last >= 0 && GetMenuItemID(bar, last) == SC_RESTORE &&
        (GetMenuState(bar, last, MF_BYPOSITION) & MF_BITMAP))
        RemoveMenu(bar, last, MF_BYPOSITION);
    return was;
}

/**
 * @brief SetWindowPos(SWP_FRAMECHANGED) alone: a child whose system menu went to the
 *        bar or came back, the frame whose caption changed (US46 on 3.1:
 *        WM_WINDOWPOSCHANGING 0037h, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED).
 */
static void frame_changed(HWND h)
{
    if (valid_wnd(h))
        set_window_pos(h, 0, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOSIZE | SWP_NOMOVE |
                       SWP_NOZORDER | SWP_NOACTIVATE);
}

/**
 * @brief Makes a child no longer the maximised one: its controls leave the
 *        bar, its system menu comes back, its frame is drawn again (US46 on
 *        3.1: the bar's items gone at the child's WM_WINDOWPOSCHANGING 0037h).
 *
 * A child without a system menu had none in the bar, and its frame stays as it
 * is (US46 on 3.1, MDIS_ALLCHILDSTYLES, WS_CAPTION alone).
 * @param restored TRUE to gray its Restore
 * @param drawn    FALSE for a child being destroyed
 */
static void unmax(HWND client, HWND child, BOOL restored, BOOL drawn)
{
    BOOL was;
    SetWindowWord(client, MDI_MAXED, 0);
    was = bar_remove(GetMenu(GetParent(client)), child);
    if (was && valid_wnd(child))
        PW(child)->style |= WS_SYSMENU;
    if (restored)
        sys_states(child, SYS_MOVE | SYS_SIZE | SYS_MIN | SYS_MAX);
    if (drawn && was)
        frame_changed(child);
}

/**
 * @brief Shows the frame's caption and bar after a change of the maximised child.
 *
 * US46 on 3.1: SetWindowPos(SWP_FRAMECHANGED) of the frame, once more when a
 * child stops being maximised with none in its place.
 * @param twice TRUE for that
 */
static void frame_redraw(HWND client, BOOL twice)
{
    HWND frame = GetParent(client);
    if (twice)
        DrawMenuBar(frame);
    frame_text(client);
    frame_changed(frame);
}

/**
 * @brief Restores the child that was maximised before another one: without
 *        being drawn meanwhile, or it goes back to its icon if it was one.
 *
 * US46 on 3.1, in the new one's WM_SIZE: WM_SETREDRAW FALSE, its frame, its
 * restore with SWP_NOACTIVATE, WM_SETREDRAW TRUE; US18: back to its icon,
 * WM_SIZE minimised, 36 x 36.
 */
static void give_way(HWND client, HWND m)
{
    BOOL icon = (HWND)GetWindowWord(client, MDI_FROMICON) == m;
    send_message(m, WM_SETREDRAW, FALSE, 0);
    unmax(client, m, TRUE, TRUE);
    if (valid_wnd(m)) {
        if (icon)
            ShowWindow(m, SW_SHOWMINNOACTIVE);
        else
            restore_noactivate(m);
    }
    if (valid_wnd(m))
        send_message(m, WM_SETREDRAW, TRUE, 0);
}

/**
 * @brief A child has been maximised: it is the maximised one now.
 *
 * Its system menu goes to the frame's bar: a frame without a menu leaves it
 * WS_SYSMENU (TK75 on 3.1); one without a system menu puts nothing there (US46
 * on 3.1).
 */
static void child_maxed(HWND client, HWND h)
{
    HWND m = maxed_child(client);
    PWND w;
    if (m == h)
        return;
    if (m)
        give_way(client, m);
    w = valid_wnd(h);
    if (!w)
        return;
    SetWindowWord(client, MDI_MAXED, (WORD)h);
    if (GetMenu(GetParent(client)) && (w->style & WS_SYSMENU)) {
        w->style &= ~WS_SYSMENU;
        sys_states(h, SYS_RESTORE | SYS_MIN);
        bar_add(client, h);
        frame_changed(h);
    } else
        sys_states(h, SYS_RESTORE | SYS_MIN);
    frame_redraw(client, FALSE);
}

static HWND next_child(HWND client, HWND h);
static void child_activate(HWND client, HWND child);

/**
 * @brief DefMDIChildProc's WM_SIZE.
 *
 * The active child minimised gives the activation to the next one that is not
 * (US18: 3.1's maximised child minimised, WM_SIZE minimised, then it got
 * WM_MDIACTIVATE(0) and the restored child WM_MDIACTIVATE(1), not maximised).
 * @param how WM_SIZE's wParam
 */
static void child_sized(HWND client, HWND h, WPARAM how)
{
    HWND n;
    if (how == SIZE_MAXIMIZED)
        child_maxed(client, h);
    else if (maxed_child(client) == h) {
        /* its states stay (US18: only a child that gives the maximised
           state to another gets Restore grayed again) */
        unmax(client, h, FALSE, TRUE);
        SetWindowWord(client, MDI_FROMICON, 0);
        frame_redraw(client, TRUE);
    } else if (how == SIZE_MINIMIZED)   /* (not from maximised: US18) */
        sys_states(h, SYS_RESTORE | SYS_MOVE | SYS_MAX);
    if (how == SIZE_MINIMIZED && active_child(client) == h) {
        n = next_child(client, h);
        if (n && !IsIconic(n))
            child_activate(client, n);
    }
}

/**
 * @brief The maximised child of an MDI client, 0 for none (Alt+-: defwnd.c).
 */
HWND mdi_maxed_child(HWND client)
{
    return valid_wnd(client) ? maxed_child(client) : 0;
}

/**
 * @brief Alt+- in an MDI child whose controls are in the frame's bar: its system
 *        menu opens there (3.1: Program Manager's maximised group, the popup
 *        under the bitmap, the bitmap inverted, Restore selected).
 * @return FALSE if it is not maximised
 */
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
/** @brief Takes the children out of a window menu, and their separator. @param
 *         wm the menu, may be 0 */
static void winmenu_clear(HWND client, HMENU wm)
{
    UINT first = GetWindowWord(client, MDI_FIRSTID), id;
    int i, at = -1;
    if (!wm || !IsMenu(wm))
        return;
    for (i = GetMenuItemCount(wm) - 1; i >= 0; i--) {
        id = GetMenuItemID(wm, i);
        if (id >= first && id <= first + MDI_LISTMAX &&
            !(GetMenuState(wm, i, MF_BYPOSITION) & (MF_POPUP | MF_SEPARATOR))) {
            RemoveMenu(wm, i, MF_BYPOSITION);
            at = i;
        }
    }
    if (at > 0 && (GetMenuState(wm, at - 1, MF_BYPOSITION) & MF_SEPARATOR))
        RemoveMenu(wm, at - 1, MF_BYPOSITION);
}

/** @brief The child with an id; 0 for none. */
static HWND child_by_id(HWND client, UINT id)
{
    HWND s = first_child(client);
    while (s && GetWindowWord(s, GWW_ID) != id)
        s = child_below(s);
    return s;
}

/** @brief Makes the window menu's list of children again. */
static void winmenu_update(HWND client)
{
    HMENU wm = (HMENU)GetWindowWord(client, MDI_WINMENU);
    UINT first = GetWindowWord(client, MDI_FIRSTID), count = GetWindowWord(client, MDI_COUNT), k;
    HWND act = active_child(client), s;
    BOOL listed = FALSE;
    char t[90];
    if (!wm || !IsMenu(wm))
        return;
    winmenu_clear(client, wm);
    for (k = 0; k < MDI_LISTMAX && k < count; k++) {
        s = child_by_id(client, first + k);
        if (!s)
            continue;
        if (!listed)
            AppendMenu(wm, MF_SEPARATOR, 0, NULL);
        listed = TRUE;
        t[0] = '&';
        t[1] = (char)('1' + k);
        t[2] = ' ';
        /* (its own text: no WM_GETTEXT, US46 on 3.1) */
        def_gettext(PW(s), sizeof t - 3, t + 3);
        AppendMenu(wm, MF_STRING | (s == act ? MF_CHECKED : 0), first + k, t);
    }
}

/* ---- activation ---- */

/**
 * @brief The child to activate after h: the first visible one that is not
 *        minimised, else a minimised one.
 *
 * US18: Windows 3.1, with the maximised child closed, activated the restored
 * one, not the icon in front of it; the same after the active child is
 * minimised.
 */
static HWND next_child(HWND client, HWND h)
{
    HWND s, icon = 0;
    for (s = first_child(client); s; s = child_below(s)) {
        if (s == h || !IsWindowVisible(s))
            continue;
        if (!IsIconic(s))
            return s;
        if (!icon)
            icon = s;
    }
    return icon;
}

/**
 * @brief Gives a newly active child what goes with it while the frame is
 *        active: WM_NCACTIVATE, then the focus to the client, which gives it to
 *        its active child unless that is an icon.
 *
 * US46 on 3.1: from the old child, the client's WM_SETFOCUS, then the new
 * child's. With the focus on the client already, its WM_SETFOCUS (wParam
 * itself) when another child was active before, nothing when none was (US46 on
 * 3.1, the active icon destroyed with the focus on the client: the next child
 * got it; TK75 on 3.1, a child made or activated with the focus on the frame
 * got WM_NCACTIVATE, WM_SETFOCUS, WM_MDIACTIVATE, with it on the client, as a
 * child destroyed leaves it, the new active child did not get it. w16 gave it
 * after WM_MDICREATE had returned, and File Manager's directory window, whose
 * tree had taken the focus by then, put it back and read the root of the
 * drive). With the frame inactive neither, and the new child's caption stays
 * inactive (US46).
 * @param old the child that was active, 0 for none
 */
static void child_focus(HWND client, HWND child, HWND old)
{
    send_message(child, WM_NCACTIVATE, TRUE, 0);
    if (!valid_wnd(client) || !valid_wnd(child))
        return;
    if (hwndFocus != client)
        set_focus(client);
    else if (old)
        send_message(client, WM_SETFOCUS, (WPARAM)client, 0);
}

/** @brief Makes a child the active one. @param child it, 0 for none */
static void child_activate(HWND client, HWND child)
{
    HWND old = active_child(client);
    BOOL frame_active, icon;
    if (old == child)
        return;
    frame_active = top_level(client) == hwndActive;
    SetWindowWord(client, MDI_ACTIVE, (WORD)child);
    if (old && valid_wnd(old)) {
        send_message(old, WM_NCACTIVATE, FALSE, 0);
        send_message(old, WM_MDIACTIVATE, FALSE, MAKELONG(child, old));
    }
    /* the maximised child deactivated: the new one is maximised, and the
       old one restored in the new one's WM_SIZE (child_maxed; US18, 3.1's
       order: old WM_MDIACTIVATE(0), new WM_SIZE maximised, old WM_SIZE
       restored, new WM_MDIACTIVATE(1); US46 on 3.1, the old one's WM_SIZE
       inside the new one's). A child maximised so from its icon goes back
       to its icon when it gives the state away (US18: WM_SIZE minimised,
       36 x 36, in place of restored) */
    if (old && old == maxed_child(client) && child && valid_wnd(child)) {
        icon = IsIconic(child);
        ShowWindow(child, SW_SHOWMAXIMIZED);
        SetWindowWord(client, MDI_FROMICON, icon ? (WORD)child : 0);
    }
    if (child && valid_wnd(child)) {
        set_window_pos(child, HWND_TOP, 0, 0, 0, 0, SWP_STAY | SWP_NOACTIVATE);
        if (frame_active)
            child_focus(client, child, old);
        if (valid_wnd(child))
            send_message(child, WM_MDIACTIVATE, TRUE, MAKELONG(child, old));
    } else if (frame_active && !mdi_creating && valid_wnd(client))
        /* none in its place: the focus to the client (US46 on 3.1: the
           last child destroyed, its WM_MDIACTIVATE(0), then the client's
           WM_SETFOCUS) */
        set_focus(client);
    if (!mdi_creating)
        winmenu_update(client);         /* the check mark */
}

/**
 * @brief Where a new child goes by default.
 *
 * With step the cascade's (22), the client's height holds k = height / (3 step)
 * steps; the size is the client's less k steps each way, the i-th child
 * k-cycling down and right by a step (Windows 3.1: File Manager's first
 * directory window in a 632 x 411 client, 500 x 279 at 0,0; the formula is also
 * Wine's, its 16-bit MDI). i counts every child the client has made, those at a
 * place of their own and those destroyed since too (probe US28 on 3.1, a 592 x
 * 373 client, k = 5: three children at 0, 22, 44; the second destroyed, the
 * next at 66; all destroyed, the next at 88; one made at 10,10, the next one
 * step further on; after 110 back to 0. QuickTime's Movie Player: a movie closed
 * and opened again comes back a step lower). UNVERIFIED: past 255 children (w16
 * keeps a byte).
 * @param mc what is asked for, CW_USEDEFAULT for the default
 * @param r  receives the place, and in right and bottom the size
 */
static void new_place(HWND client, const MDICREATESTRUCT __far *mc, RECT *r)
{
    int step = cascade_step(), i = (WORD)GetWindowWord(client, MDI_SCROLL) >> 8, k;
    RECT c;
    GetClientRect(client, &c);
    k = c.bottom / (3 * step);
    SetRect(r, mc->x, mc->y, mc->cx, mc->cy);
    if (mc->x == (int)CW_USEDEFAULT)
        r->left = r->top = step * (i % (k + 1));
    if (mc->cx == (int)CW_USEDEFAULT) {
        r->right = c.right - step * k;
        r->bottom = c.bottom - step * k;
    }
}

/**
 * @brief Shows a new child: maximised or minimised while still hidden, then
 *        shown, then placed on top without SWP_NOACTIVATE.
 *
 * Its WM_CHILDACTIVATE, which DefMDIChildProc turns into its activation, comes
 * last (TK75 on 3.1: WM_GETMINMAXINFO, the move, WM_MOVE, WM_SIZE;
 * WM_SHOWWINDOW, WM_SETVISIBLE, the show; WM_WINDOWPOSCHANGING,
 * WM_CHILDACTIVATE. A child procedure that does not pass WM_CHILDACTIVATE on
 * stays inactive (TK71), and a hidden one is neither shown nor activated; w16
 * showed and activated every new child itself, and StarView's new document
 * window, active before its controls were made, faulted in its own message
 * 046Eh).
 * @param style WS_VISIBLE, WS_MAXIMIZE and WS_MINIMIZE as asked for
 */
static void show_new(HWND h, DWORD style)
{
    int show = SW_SHOW;
    if (style & WS_MINIMIZE) {
        if (valid_wnd(h)) {
            PW(h)->style |= WS_MINIMIZE;
            minimize_new(h);
        }
        show = SW_SHOWMINNOACTIVE;
    } else if (style & WS_MAXIMIZE)
        maximize_hidden(h);
    if (!(style & WS_VISIBLE))
        return;
    if (valid_wnd(h))
        ShowWindow(h, show);
    if (valid_wnd(h))
        set_window_pos(h, HWND_TOP, 0, 0, 0, 0, SWP_STAY);
    if (valid_wnd(h) && IsIconic(h))
        icon_title_up(h);
}

/**
 * @brief WM_MDICREATE.
 *
 * The style (TK75 on 3.1, GetWindowLong after WM_MDICREATE): a child with a
 * clipped caption, system menu, thick frame and both boxes, visible, whatever
 * else it is given (WS_POPUP dropped); with MDIS_ALLCHILDSTYLES in the client's
 * style (0001h) the style given, a child clipped from its siblings, visible
 * only with WS_VISIBLE (StarOffice 3.1's StarView makes its documents' windows
 * so, hidden, and shows them once their controls are made).
 * @return the child, 0 on failure
 */
static HWND mdi_create(HWND client, MDICREATESTRUCT __far *mc)
{
    PWND cw = valid_wnd(client);
    int n = GetWindowWord(client, MDI_COUNT);
    DWORD style;
    HWND h;
    RECT r;
    if (!cw)
        return 0;
    style = (mc->style & ~WS_POPUP) | WS_CHILD | WS_CLIPSIBLINGS;
    if (!(cw->style & MDIS_ALLCHILDSTYLES))
        style |= WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX |
                 WS_VISIBLE;
    new_place(client, mc, &r);
    /* a maximised child is restored first, and the new one is not
       maximised (US18: 3.1's maximised child got WM_SIZE restored before
       the new child's first WM_SIZE) */
    if (maxed_child(client))
        restore_noactivate(maxed_child(client));
    mdi_creating = TRUE;
    h = create_window(0, mc->szClass, mc->szTitle, style & ~(WS_ICON | WS_MAXIMIZE), r.left, r.top,
                      r.right, r.bottom, client, (HMENU)(GetWindowWord(client, MDI_FIRSTID) + n),
                      mc->hOwner, (void __far *)mc);
    if (h) {
        SetWindowWord(client, MDI_COUNT, n + 1);
        SetWindowWord(client, MDI_SCROLL, (WORD)GetWindowWord(client, MDI_SCROLL) + 0x100);
        /* a new child's system menu has Minimize grayed until it is first
           maximised (US18: 3.1's GetMenuState on a new child's system menu,
           also for one that never passes WM_SIZE on; UNVERIFIED why) */
        EnableMenuItem(GetSystemMenu(h, FALSE), SC_MINIMIZE, MF_GRAYED);
        show_new(h, style);
    }
    mdi_creating = FALSE;
    if (!h || !valid_wnd(h))
        return 0;
    winmenu_update(client);
    return h;
}

/**
 * @brief Gives the activation of a child that goes to the next one: that one to
 *        the top and the child to the bottom in one deferred move.
 *
 * The client is hidden meanwhile when the child was maximised, and shown again
 * (mdi_destroy).
 */
static void pass_on_active(HWND client, HWND child, HWND next)
{
    PWND cw = valid_wnd(client);
    BOOL hid = maxed_child(client) == child && cw && (cw->style & WS_VISIBLE);
    HDWP d;
    if (hid)
        cw->style &= ~WS_VISIBLE;
    d = BeginDeferWindowPos(2);
    if (d)
        d = DeferWindowPos(d, next, HWND_TOP, 0, 0, 0, 0, SWP_STAY);
    if (d)
        d = DeferWindowPos(d, child, HWND_BOTTOM, 0, 0, 0, 0, SWP_STAY | SWP_NOACTIVATE);
    if (d)
        EndDeferWindowPos(d);
    cw = valid_wnd(client);
    if (hid && cw && !(cw->style & WS_VISIBLE))
        ShowWindow(client, SW_SHOW);
}

/** @brief Takes a child's id out of the row: it gets the last one, those after
 *         it move down one. */
static void renumber(HWND client, HWND child)
{
    UINT first = GetWindowWord(client, MDI_FIRSTID), count = GetWindowWord(client, MDI_COUNT);
    UINT id = GetWindowWord(child, GWW_ID), k;
    HWND s;
    if (!count)
        return;
    for (s = first_child(client); s; s = child_below(s)) {
        k = GetWindowWord(s, GWW_ID);
        if (s != child && k > id && k < first + count)
            SetWindowWord(s, GWW_ID, k - 1);
    }
    if (id >= first && id < first + count)
        SetWindowWord(child, GWW_ID, first + count - 1);
    SetWindowWord(client, MDI_COUNT, count - 1);
}

/**
 * @brief WM_MDIDESTROY (US46 on 3.1, every message in order).
 *
 *   - the active child gives the activation to the next one: that one to
 *     the top and the child to the bottom in one deferred move (both
 *     WM_WINDOWPOSCHANGING, the next one's WM_CHILDACTIVATE and with it
 *     its activation, both WM_WINDOWPOSCHANGED), the client hidden
 *     meanwhile when the child was maximised (its WS_VISIBLE taken away,
 *     no message; the next one maximised there, the child restored), then
 *     the client shown again (WM_SHOWWINDOW, WM_SETVISIBLE, the show);
 *   - the last child: hidden (ShowWindow), its controls out of the frame's
 *     bar if it was maximised (its frame, the frame's twice), deactivated
 *     (WM_NCACTIVATE, WM_MDIACTIVATE(0)), the focus to the client;
 *   - the children's ids: the child gets the last one, those after it move
 *     down one (its WM_PARENTNOTIFY carries the last id);
 *   - WM_MDISETMENU(TRUE) to the client, the window menu's list made again
 *     without it;
 *   - DestroyWindow, which hides it if it is still visible.
 */
static void mdi_destroy(HWND client, HWND child)
{
    HWND next;
    if (!valid_wnd(child))
        return;
    if (active_child(client) == child) {
        next = next_child(client, child);
        if (next)
            pass_on_active(client, child, next);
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
    if (!valid_wnd(child))
        return;
    renumber(client, child);
    send_message(client, WM_MDISETMENU, TRUE, 0);
    if (valid_wnd(child))
        DestroyWindow(child);
}

/* ---- Window > Cascade and Tile ---- */

/** @brief Places a window, its Z order as it was. */
static void place(HWND h, int x, int y, int cx, int cy)
{
    set_window_pos(h, 0, x, y, cx, cy, SWP_NOACTIVATE | SWP_NOZORDER);
}

/** @brief Cascades n children. @param c the area */
static void cascade(const HWND *list, int n, const RECT *c)
{
    int step = cascade_step(), w = c->right - n * step, h = c->bottom - n * step, i;
    w = max(w, sysmet[SM_CXMIN]);
    h = max(h, sysmet[SM_CYMIN]);
    for (i = 0; i < n; i++)
        place(list[i], i * step, i * step, w, h);
}

/** @brief Tiles n children. @param c the area @param swap TRUE for rows and
 *         columns swapped */
static void tile(const HWND *list, int n, const RECT *c, BOOL swap)
{
    int rows = whole_root(n), row, col, cols, k = 0;
    int across = swap ? c->bottom : c->right, down = swap ? c->right : c->bottom;
    int a0, a1, d0, d1;
    for (row = 0; row < rows; row++) {
        cols = column_count(n, rows, row);
        d0 = down * row / rows;
        d1 = down * (row + 1) / rows;
        for (col = 0; col < cols; col++, k++) {
            a0 = across * col / cols;
            a1 = across * (col + 1) / cols;
            if (swap)
                place(list[k], d0, a0, d1 - d0, a1 - a0);
            else
                place(list[k], a0, d0, a1 - a0, d1 - d0);
        }
    }
}

/**
 * @brief WM_MDICASCADE and WM_MDITILE.
 *
 * Window > Cascade and Tile (WM_MDICASCADE, WM_MDITILE), as Windows 3.1
 * arranges Program Manager's groups (tests/scripts/user/mditile.txt:
 * StartUp, Main and Games open, Games active, Accessories minimised, in
 * a 504x290 client area):
 * - the visible children that are not minimised take part; the row of
 *   icons at the bottom (SM_CYICONSPACING) is left out of the area when
 *   there are minimised ones;
 * - cascade: the children from the bottom of the Z order up, the active
 *   one last; the i-th at i steps of 22 (SM_CYCAPTION + 2) right and
 *   down, all the size of the area less n steps: StartUp at 0,0, Main
 *   at 22,22, Games at 44,44, all 438x152; the Z order stays;
 * - tile (vertical, the default): the active child first, then the
 *   others from the top; floor(sqrt(n)) rows of n / rows columns (the
 *   extra ones in the last rows): Games, Main, StartUp as three columns
 *   of 168x218.
 * UNVERIFIED beyond that sample: the step's derivation, the order of
 * extra windows, MDITILE_HORIZONTAL (rows and columns swapped here). A
 * maximised child is restored first.
 * @param tiled TRUE for WM_MDITILE
 * @param how   its wParam
 */
static void arrange(HWND client, BOOL tiled, WPARAM how)
{
    PWND cw = valid_wnd(client), w;
    HWND *list, s, act = active_child(client);
    int n = 0, m = 0, i;
    BOOL icons = FALSE;
    RECT c;
    if (!cw)
        return;
    if (act && IsZoomed(act))
        ShowWindow(act, SW_RESTORE);
    if (act && (!valid_wnd(act) || !(PW(act)->style & WS_VISIBLE) || IsIconic(act)))
        act = 0;
    for (s = cw->hwndChild; s; s = PW(s)->hwndNext)
        m++;
    list = (HWND __near *)LocalAlloc(LPTR, (m + 1) * sizeof(HWND));
    if (!list)
        return;
    /* from the top for Tile, the active one first; from the bottom for
       Cascade, the active one last */
    if (act)
        list[tiled ? n++ : m] = act;
    for (s = cw->hwndChild, i = m; s; s = PW(s)->hwndNext) {
        w = PW(s);
        if (w->hwndOwner || !(w->style & WS_VISIBLE) || s == act)
            continue;
        if (w->style & WS_MINIMIZE)
            icons = TRUE;
        else if (tiled)
            list[n++] = s;
        else
            list[--i] = s;
    }
    if (!tiled) {
        n = m - i + (act != 0);
        fmemcpy(list, list + i, n * sizeof(HWND));
    }
    if (n) {
        GetClientRect(client, &c);
        if (icons)
            c.bottom -= sysmet[SM_CYICONSPACING];
        c.bottom = max(c.bottom, sysmet[SM_CYCAPTION]);
        if (tiled)
            tile(list, n, &c, (how & MDITILE_HORIZONTAL) != 0);
        else
            cascade(list, n, &c);
    }
    LocalFree((HLOCAL)list);
    if (n)
        CalcChildScroll(client, SB_BOTH);
}

/* ---- the client's messages ---- */

/** @brief WM_CREATE. Its scroll bars show only when children go past its edges:
 *         none at first (Program Manager's MDI client has the styles and no
 *         bars). */
static void client_create(HWND h, const CREATESTRUCT __far *cs)
{
    const CLIENTCREATESTRUCT __far *cc = (const CLIENTCREATESTRUCT __far *)cs->lpCreateParams;
    PWND w = valid_wnd(h);
    DWORD bars = w ? w->style & (WS_VSCROLL | WS_HSCROLL) : 0;
    if (cc) {
        SetWindowWord(h, MDI_WINMENU, (WORD)cc->hWindowMenu);
        SetWindowWord(h, MDI_FIRSTID, cc->idFirstChild);
    }
    if (bars) {
        SetWindowWord(h, MDI_SCROLL, HIWORD(bars));
        w->style &= ~bars;
        calc_client(w);
    }
}

/** @brief Keeps the frame's own title. @param s it, NULL to forget it */
static void keep_title(HWND client, LPCSTR s)
{
    WORD t = GetWindowWord(client, MDI_FRAMETEXT);
    if (t)
        uh_free(&uhStr, t);
    SetWindowWord(client, MDI_FRAMETEXT, s ? uh_strdup(s) : 0);
}

/**
 * @brief WM_MDINEXT.
 *
 * Next: the child under it in Z order, the current one going to the bottom
 * (Windows 3.1, tests/scripts/user/mditile.txt: from Main over StartUp, Games,
 * Accessories, two Ctrl+F6 activate StartUp, then Games, leaving Games,
 * Accessories, Main, StartUp); previous: the bottom one (UNVERIFIED).
 * @param cur  the child to start at, 0 for the active one
 * @param prev TRUE for the previous one
 */
static void mdi_next(HWND client, HWND cur, BOOL prev)
{
    HWND s, last = 0;
    if (!cur)
        cur = active_child(client);
    if (!cur)
        return;
    if (prev) {
        for (s = first_child(client); s; s = child_below(s))
            last = s;
        if (last && last != cur)
            child_activate(client, last);
        return;
    }
    s = child_below(cur);
    if (s) {
        child_activate(client, s);
        set_window_pos(cur, HWND_BOTTOM, 0, 0, 0, 0, SWP_STAY | SWP_NOACTIVATE);
    }
}

/**
 * @brief WM_MDISETMENU.
 *
 * The window menu's list leaves the old window menu, a maximised child's
 * controls the old bar, and both go into the new ones (US18).
 * @param again TRUE: the list made again, the menus as they are
 * @param bar   the frame's new menu, 0 for the same
 * @param wm    the new window menu, 0 for the same
 * @return the frame's old menu
 */
static HMENU mdi_set_menu(HWND client, BOOL again, HMENU bar, HMENU wm)
{
    HWND frame = GetParent(client), m = maxed_child(client);
    HMENU old = GetMenu(frame);
    if (!again) {
        if (bar && m)
            bar_remove(old, m);
        if (wm) {
            winmenu_clear(client, (HMENU)GetWindowWord(client, MDI_WINMENU));
            SetWindowWord(client, MDI_WINMENU, (WORD)wm);
        }
        if (bar) {
            SetMenu(frame, bar);
            if (m)
                bar_add(client, m);
        }
    }
    winmenu_update(client);
    return old;
}

/**
 * @brief WM_SIZE: the maximised child fills the client.
 *
 * Or the active child, zoomed before it had a WM_SIZE to say so (TK75 "all0 sv
 * client grown" on 3.1, maximised in a 0 x 0 client and the client then grown,
 * it filled the client). Else the bars follow the area (3.1: File Manager made
 * narrower than its directory window shows a horizontal bar, thumb at the
 * left).
 */
static void client_size(HWND h, WPARAM how)
{
    HWND a = maxed_child(h);
    RECT r;
    if (!a)
        a = active_child(h);
    if (a && valid_wnd(a) && IsZoomed(a)) {
        max_rect(h, &r);
        MoveWindow(a, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
    } else if (how != SIZE_MINIMIZED)
        CalcChildScroll(h, SB_BOTH);
}

/** @brief The MDICLIENT class's window procedure. */
LRESULT WINAPI __loadds MDIClientWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND a, m;
    switch (msg) {
    case WM_CREATE:
        client_create(h, (const CREATESTRUCT __far *)lp);
        return 0;
    case WM_NCDESTROY:
        /* (the frame's title stayed in the string heap: USER audit, C13) */
        keep_title(h, NULL);
        break;
    case WM_MDICREATE:
        return (LONG)(WORD)mdi_create(h, (MDICREATESTRUCT __far *)lp);
    case WM_MDIDESTROY:
        mdi_destroy(h, (HWND)wp);
        return 0;
    case WM_MDIACTIVATE:
        child_activate(h, (HWND)wp);
        return 0;
    case WM_NCACTIVATE:                 /* (DefFrameProc's: on to the active child) */
        a = active_child(h);
        if (a)
            send_message(a, WM_NCACTIVATE, wp, lp);
        return 1;
    case WM_MDIGETACTIVE:
        /* (a maximised child still hidden, none active: 0 and TRUE, TK75
           on 3.1) */
        a = active_child(h);
        m = maxed_child(h);
        return MAKELONG(a, m && (a == m || !a));
    case WM_MDIMAXIMIZE:
        ShowWindow((HWND)wp, SW_SHOWMAXIMIZED);
        return 0;
    case WM_MDIRESTORE:
        ShowWindow((HWND)wp, SW_RESTORE);
        return 0;
    case WM_MDINEXT:
        mdi_next(h, (HWND)wp, lp != 0);
        return 0;
    case WM_MDISETMENU:
        return (LONG)(WORD)mdi_set_menu(h, wp != 0, (HMENU)LOWORD(lp), (HMENU)HIWORD(lp));
    case WM_MDICASCADE:
    case WM_MDITILE:
        arrange(h, msg == WM_MDITILE, wp);
        return 1;
    case WM_MDIICONARRANGE:
        ArrangeIconicWindows(h);
        return 0;
    case WM_HSCROLL:
    case WM_VSCROLL:
        U_SCROLLCHILDREN(h, msg, wp, lp);
        return 0;
    case WM_SETFOCUS:
        a = active_child(h);
        if (a && valid_wnd(a) && !IsIconic(a))
            set_focus(a);
        return 0;
    case WM_SIZE:
        client_size(h, wp);
        break;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/* ---- the frame's and the children's messages ---- */

/** @brief The frame's WM_COMMAND: a child chosen from the window menu, or a
 *         maximised child's system menu. @param r receives the result @return
 *         FALSE for any other command */
static BOOL frame_command(HWND client, WPARAM id, LPARAM lp, LRESULT *r)
{
    UINT first = GetWindowWord(client, MDI_FIRSTID);
    HWND c;
    *r = 0;
    if (id >= first && id < first + GetWindowWord(client, MDI_COUNT)) {
        c = child_by_id(client, id);
        if (c) {
            if (IsIconic(c))
                ShowWindow(c, SW_RESTORE);
            child_activate(client, c);
        }
        return TRUE;
    }
    c = id >= 0xF000 ? active_child(client) : 0;
    if (!c)
        return FALSE;
    *r = send_message(c, WM_SYSCOMMAND, id, lp);
    return TRUE;
}

/** @brief USER.445. @param client the frame's MDI client, or 0 */
LRESULT WINAPI DefFrameProc(HWND h, HWND client, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT r;
    RECT c;
    HWND a;
    if (!client || !valid_wnd(client))
        return DefWindowProc(h, msg, wp, lp);
    switch (msg) {
    case WM_COMMAND:
        if (frame_command(client, wp, lp, &r))
            return r;
        break;
    case WM_SETFOCUS:
        /* on to the client (and its active child) only when there is
           an active child: with none the frame keeps it, and the first
           child made takes it in its activation (TK75 on 3.1: with the
           focus on the client a new child did not get it, with it on
           the frame it did; Program Manager makes its groups after its
           frame has the focus, and its active group answers keys.
           UNVERIFIED: with an icon active, the frame keeps it too) */
        a = active_child(client);
        if (a && !IsIconic(a))
            set_focus(client);
        return 0;
    case WM_SETTEXT:
        /* the frame's own title kept; with a maximised child its
           title follows in brackets (US18) */
        keep_title(client, lp ? (LPCSTR)lp : "");
        if (!maxed_child(client))
            break;
        frame_text(client);
        return 1;
    case WM_SIZE:
        GetClientRect(h, &c);
        MoveWindow(client, 0, 0, c.right, c.bottom, TRUE);
        return 0;
    case WM_NCACTIVATE:
        /* through the client (3.1, W32MG) */
        send_message(client, WM_NCACTIVATE, wp, lp);
        break;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/** @brief WM_SYSCOMMAND of a child. @param r receives the result @return FALSE
 *         for a command that is DefWindowProc's */
static BOOL child_command(HWND client, HWND h, WPARAM wp, LPARAM lp, LRESULT *r)
{
    *r = 0;
    switch (wp & 0xFFF0) {
    case SC_MAXIMIZE:
        if (client)
            send_message(client, WM_MDIMAXIMIZE, (WPARAM)h, 0);
        return TRUE;
    case SC_NEXTWINDOW:
    case SC_PREVWINDOW:
        /* (TranslateMDISysAccel's Ctrl+Shift+F6: the previous child,
           not DefWindowProc's other application: USER audit, H16) */
        if (client)
            send_message(client, WM_MDINEXT, 0, (wp & 0xFFF0) == SC_PREVWINDOW);
        return TRUE;
    case SC_KEYMENU:
        if (!client || !GetParent(client))
            return FALSE;
        *r = send_message(GetParent(client), WM_SYSCOMMAND, wp, lp);
        return TRUE;
    }
    return FALSE;
}

/** @brief WM_GETMINMAXINFO of a child: maximised, it fills the client. */
static void child_minmax(HWND client, MINMAXINFO __far *mm)
{
    RECT r;
    max_rect(client, &r);
    mm->ptMaxPosition.x = r.left;
    mm->ptMaxPosition.y = r.top;
    mm->ptMaxSize.x = r.right - r.left;
    mm->ptMaxSize.y = r.bottom - r.top;
    mm->ptMaxTrackSize = mm->ptMaxSize;
}

/** @brief USER.447. */
LRESULT WINAPI DefMDIChildProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND client = client_of(h);
    LRESULT r;
    switch (msg) {
    case WM_SIZE:
        if (client)
            child_sized(client, h, wp);
        break;
    case WM_SETTEXT:
        r = DefWindowProc(h, msg, wp, lp);
        if (client) {
            if (maxed_child(client) == h)
                frame_text(client);
            winmenu_update(client);
        }
        return r;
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
        if (client)
            child_activate(client, h);
        break;
    case WM_CHILDACTIVATE:
        if (client)
            child_activate(client, h);
        return 0;
    case WM_MOUSEACTIVATE:
        r = DefWindowProc(h, msg, wp, lp);
        if (client)
            child_activate(client, h);
        return r;
    case WM_CLOSE:
        if (client)
            send_message(client, WM_MDIDESTROY, (WPARAM)h, 0);
        return 0;
    case WM_SYSCOMMAND:
        if (child_command(client, h, wp, lp, &r))
            return r;
        break;
    case WM_GETMINMAXINFO:
        if (client)
            child_minmax(client, (MINMAXINFO __far *)lp);
        return 0;
    case WM_MENUCHAR:
        return MAKELONG(0, 2);
    }
    return DefWindowProc(h, msg, wp, lp);
}

/** @brief USER.451: Ctrl+F4, Ctrl+F6 and Ctrl+Tab, with Shift too. @return
 *         FALSE if the message is none of them */
BOOL WINAPI TranslateMDISysAccel(HWND client, MSG __far *m)
{
    WPARAM cmd;
    HWND a;
    if (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN)
        return FALSE;
    if (!(GetKeyState(VK_CONTROL) & KEY_DOWN) || !valid_wnd(client))
        return FALSE;
    a = active_child(client);
    if (!a || !IsWindowEnabled(a))
        return FALSE;
    switch (m->wParam) {
    case VK_F4:
        cmd = SC_CLOSE;
        break;
    case VK_F6:
    case VK_TAB:
        cmd = (GetKeyState(VK_SHIFT) & KEY_DOWN) ? SC_PREVWINDOW : SC_NEXTWINDOW;
        break;
    default:
        return FALSE;
    }
    PostMessage(a, WM_SYSCOMMAND, cmd, 0);
    return TRUE;
}

/* ---- the client's scroll bars ---- */

BOOL bars_stay;                         /* SPI_SETBORDER: no bars come or go (misc.c) */

/**
 * @brief Shows one of the client's scroll bars, or hides it.
 * @param bar SB_HORZ or SB_VERT
 * @param lo  how far children go past the left or upper edge, not above 0
 * @param hi  how far past the other one, not below 0
 */
static void set_bar(HWND h, int bar, int lo, int hi)
{
    DWORD style = bar == SB_HORZ ? WS_HSCROLL : WS_VSCROLL;
    BOOL shown = (PW(h)->style & style) != 0;
    if (!((WORD)GetWindowWord(h, MDI_SCROLL) & HIWORD(style)))
        return;
    if (!lo && !hi) {
        if (shown)
            ShowScrollBar(h, bar, FALSE);
        return;
    }
    SetScrollRange(h, bar, lo, hi, FALSE);
    SetScrollPos(h, bar, 0, FALSE);
    if (shown)
        RedrawWindow(h, NULL, NULL, RDW_FRAME | RDW_INVALIDATE);
    else
        ShowScrollBar(h, bar, TRUE);
}

/**
 * @brief USER.462: the MDI client's scroll bars (made with WS_HSCROLL and
 *        WS_VSCROLL, kept in MDI_SCROLL), shown while children reach past its
 *        edges.
 *
 * The range runs over the children's extent and the client area, the position 0
 * being where the children are now (UNVERIFIED: Windows 3.1's exact ranges and
 * which children count - here the visible, not minimised ones).
 * @param sb SB_HORZ, SB_VERT or SB_BOTH
 */
void WINAPI CalcChildScroll(HWND h, WORD sb)
{
    PWND w = valid_wnd(h), cw;
    RECT u, c, r;
    HWND s;
    if (bars_stay || !w || !((WORD)GetWindowWord(h, MDI_SCROLL) & 0xFF))
        return;
    GetClientRect(h, &c);
    u = c;
    for (s = w->hwndChild; s; s = cw->hwndNext) {
        cw = PW(s);
        if ((cw->style & WS_ICON) != WS_VISIBLE || cw->hwndOwner)
            continue;
        r = cw->rcWindow;
        OffsetRect(&r, -w->rcClient.left, -w->rcClient.top);
        UnionRect(&u, &u, &r);
    }
    if (sb == SB_BOTH || sb == SB_HORZ)
        set_bar(h, SB_HORZ, u.left, u.right - c.right);
    if (sb == SB_BOTH || sb == SB_VERT)
        set_bar(h, SB_VERT, u.top, u.bottom - c.bottom);
}

/** @brief USER.463, ScrollChildren: the MDI client's WM_HSCROLL and WM_VSCROLL
 *         - the children move. */
void WINAPI U_SCROLLCHILDREN(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    BOOL v = msg == WM_VSCROLL;
    int bar = v ? SB_VERT : SB_HORZ, lo, hi, pos, to, page;
    RECT c;
    if (!valid_wnd(h))
        return;
    GetScrollRange(h, bar, &lo, &hi);
    pos = GetScrollPos(h, bar);
    GetClientRect(h, &c);
    page = v ? c.bottom : c.right;
    switch (wp) {
    case SB_LINEUP:   to = pos - SCROLL_LINE; break;
    case SB_LINEDOWN: to = pos + SCROLL_LINE; break;
    case SB_PAGEUP:   to = pos - page; break;
    case SB_PAGEDOWN: to = pos + page; break;
    case SB_TOP:      to = lo; break;
    case SB_BOTTOM:   to = hi; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        to = (int)LOWORD(lp);
        break;
    case SB_ENDSCROLL:
        CalcChildScroll(h, bar);
        return;
    default:
        return;
    }
    to = max(to, lo);
    to = min(to, hi);
    if (to == pos)
        return;
    SetScrollPos(h, bar, to, TRUE);
    ScrollWindow(h, v ? 0 : pos - to, v ? pos - to : 0, NULL, NULL);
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
/** The windows Tile and Cascade arrange. */
typedef struct {
    HWND *list;                 /* down the Z order; a block to free */
    int   n;
    int   cx, cy;               /* the area */
} DESK;

/**
 * @brief Finds the windows to arrange, and the area.
 * @param flags MDITILE_SKIPDISABLED or not
 * @param d     receives them
 * @return FALSE for a bad parent, or without memory
 */
static BOOL desk_find(HWND parent, WORD flags, DESK *d)
{
    PWND p = valid_wnd(parent), w;
    HWND s;
    DWORD never = (flags & MDITILE_SKIPDISABLED) ? WS_DISABLED : 0;
    if (!p)
        return FALSE;
    d->list = (HWND __near *)LocalAlloc(LPTR, DESK_MAX * sizeof(HWND));
    if (!d->list)
        return FALSE;
    d->n = 0;
    d->cx = p->rcClient.right - p->rcClient.left;
    d->cy = p->rcClient.bottom - p->rcClient.top;
    for (s = p->hwndChild; s; s = w->hwndNext) {
        w = PW(s);
        if (!(w->style & WS_VISIBLE) || w->hwndOwner)
            continue;
        if (w->style & WS_MINIMIZE)     /* a row of icons left out, once */
            d->cy = p->rcClient.bottom - p->rcClient.top - sysmet[SM_CYICONSPACING];
        else if (!(w->style & never) && d->n < DESK_MAX)
            d->list[d->n++] = s;
    }
    return TRUE;
}

/**
 * @brief Places a window, exactly there: on 3.1 tiled Notepad, CS_BYTEALIGNCLIENT,
 *        stays at x 0, its client at 4 (boot-test case taskman). A maximised one
 *        is restored first; one without WS_THICKFRAME is only moved.
 */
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

/** @brief USER.199. @param flags MDITILE_ flags @return 1; 0 for a bad window,
 *         or without memory */
WORD WINAPI TileChildWindows(HWND parent, WORD flags)
{
    int root, cols, col, row, rows, k = 0;
    DESK d;
    if (!desk_find(parent, flags, &d))
        return 0;
    root = whole_root(d.n);
    cols = (flags & MDITILE_HORIZONTAL) ? root : d.n / root;
    for (col = 0; col < cols && k < d.n; col++) {
        rows = column_count(d.n, cols, col);
        for (row = 0; row < rows; row++, k++)
            desk_place(d.list[k], col * (d.cx / cols), row * (d.cy / rows), d.cx / cols, d.cy / rows);
    }
    LocalFree((HLOCAL)d.list);
    return 1;
}

/** @brief USER.198. @param flags MDITILE_SKIPDISABLED or not @return 1; 0 for a
 *         bad window, or without memory */
WORD WINAPI CascadeChildWindows(HWND parent, WORD flags)
{
    int step = cascade_step(), k, i, at;
    DESK d;
    if (!desk_find(parent, flags, &d))
        return 0;
    /* (a client lower than its icons' row: USER audit, C10) */
    k = d.cy / 3 / step + 1;
    k = max(k, 1);
    for (i = 0; i < d.n; i++) {
        at = ((d.n - 1 - i) % k) * step;
        desk_place(d.list[i], at, at, d.cx - (k - 1) * step, d.cy - (k - 1) * step);
    }
    LocalFree((HLOCAL)d.list);
    return 1;
}

/** @brief The row of icons nearest to a place, from 0 at the bottom. @param y
 *         the place @param h the area's height */
static int icon_row(int y, int h)
{
    int cy = sysmet[SM_CYICONSPACING], row, best = 0, d, least = 0x7FFF;
    for (row = 0; h - cy * row > 0; row++) {
        d = iabs(y - (h - cy * (row + 1)));
        if (d < least) {
            least = d;
            best = row;
        }
    }
    return best;
}

/** @brief Places a window's icons in rows. @return how many */
static UINT desk_icons(PWND p)
{
    HWND list[ICONS_MAX], s;
    int key[ICONS_MAX], cx = sysmet[SM_CXICONSPACING], cy = sysmet[SM_CYICONSPACING];
    int h = p->rcClient.bottom - p->rcClient.top, per, n = 0, i, k;
    PWND w;
    for (s = p->hwndChild; s && n < ICONS_MAX; s = w->hwndNext) {
        w = PW(s);
        if ((w->style & WS_ICON) != WS_ICON)
            continue;
        /* sorted in by the row, then the left edge */
        k = icon_row(w->rcWindow.top - p->rcClient.top, h) * 2048 +
            w->rcWindow.left - p->rcClient.left + 1024;
        for (i = n++; i > 0 && key[i - 1] > k; i--) {
            key[i] = key[i - 1];
            list[i] = list[i - 1];
        }
        key[i] = k;
        list[i] = s;
    }
    per = (p->rcClient.right - p->rcClient.left) / cx;
    per = max(per, 1);
    for (i = 0; i < n; i++)
        set_window_pos(list[i], 0, (i % per) * cx + (cx - sysmet[SM_CXICON]) / 2, h - cy * (1 + i / per),
                       0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    return n;
}

/**
 * @brief USER.170: minimised children in rows along the bottom, in the desktop's
 *        order and places.
 *
 * 3.1, Program Manager's Window > Arrange Icons with a group icon active:
 * Accessories at 21,218, StartUp at 171,218 and Games dragged to 330,215 went to
 * 21, 96 and 171 in that order, each at the row's top, 218 in a 290-line client;
 * w16 took them in Z order, Games first, 2 lines lower.
 * @return the desktop's: how many (TM3); another window's: the height of a row, 0
 *         without icons (UNVERIFIED)
 */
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

/** @brief The icon titles' font, made when first used. */
static HFONT icon_font(void)
{
    LOGFONT lf;
    if (!hfontIconTitle) {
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

/** @brief Sizes and places the titles of a window's icons anew. */
static void retitle_in(HWND parent)
{
    HWND h;
    for (h = PW(parent)->hwndChild; h; h = PW(h)->hwndNext)
        if ((PW(h)->style & WS_ICON) == WS_ICON)
            replace_icon_title(h);
}

/** @brief Every icon's title sized and placed anew: another font or format. */
void retitle_icons(void)
{
    HWND h;
    retitle_in(hwndDesktop);
    for (h = PW(hwndDesktop)->hwndChild; h; h = PW(h)->hwndNext)
        retitle_in(h);
}

/**
 * @brief Places an icon's title.
 *
 * An icon title is a window of class #32772 in the minimised window's parent,
 * owned by it, just under the icon, sized to its text (word wrapped to the icon
 * spacing); it shows the owner's text, white on the active caption colour when
 * the owner is active, else black on the parent's background (measured on
 * Windows 3.1; UNVERIFIED in detail). Its width is the text's plus 4, centred
 * under the icon (Windows 3.1: "Accessories", 57 pixels, under the icon at
 * 93-129 is a title window at 81-142, 13 high: SNAP's window dump).
 * @param t the title
 * @param w its icon
 */
static void title_place(HWND t, PWND w)
{
    char text[TITLE_TEXT];
    HFONT old;
    RECT r;
    int cx, x, y;
    def_gettext(w, sizeof text, text);  /* its own text, not WM_GETTEXT: title_draw */
    old = SelectObject(hdcScreen, icon_font());
    SetRect(&r, 0, 0, sysmet[SM_CXICONSPACING] - 2, 0);
    DrawText(hdcScreen, text, -1, &r, DT_CALCRECT | title_format());
    SelectObject(hdcScreen, old);
    cx = r.right - r.left + 4;
    x = (w->rcWindow.left + w->rcWindow.right) / 2 - cx / 2;
    y = w->rcWindow.bottom;
    if (w->style & WS_CHILD) {
        x -= PW(w->hwndParent)->rcClient.left;
        y -= PW(w->hwndParent)->rcClient.top;
    }
    set_window_pos(t, HW(w), x, y, cx, r.bottom - r.top, SWP_NOACTIVATE);
}

/**
 * @brief Makes a minimised window's title and shows it.
 *
 * A child icon's just above it (US46 on 3.1, an MDI child made minimised, its
 * title before it in the client's list).
 * @param h the window
 * @return the title, 0 on failure
 */
HWND make_icon_title(HWND h)
{
    PWND w = valid_wnd(h);
    BOOL child = w && (w->style & WS_CHILD);
    HWND t, after = h;
    if (!w)
        return 0;
    t = create_window(WS_EX_NOPARENTNOTIFY, MAKEINTRESOURCE(TITLE_CLASS), NULL,
                      (child ? WS_CHILD : WS_POPUP) | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                      child ? w->hwndParent : h, 0, hInstUser, NULL);
    if (!t)
        return 0;
    PW(t)->hwndOwner = h;
    /* (the icon's queue, whichever task minimised it: a title made for
       another task's ShowWindow belonged to that task and went with it,
       leaving the icon without one) */
    PW(t)->hq = PW(h)->hq;
    title_place(t, PW(h));
    if (child) {
        after = GetWindow(h, GW_HWNDPREV);
        if (!after)
            after = HWND_TOP;
    }
    set_window_pos(t, after, 0, 0, 0, 0, SWP_STAY | SWP_SHOWWINDOW | SWP_NOACTIVATE);
    return t;
}

/**
 * @brief Places an icon's title again. @param t the title @param h the icon
 */
void move_icon_title(HWND t, HWND h)
{
    if (valid_wnd(t) && valid_wnd(h))
        title_place(t, PW(h));
}

/* set while WM_NCACTIVATE redraws an icon's title (pos.c) */
BOOL icon_title_known;

static BOOL title_drawn;        /* title_draw was called */

/**
 * @brief Draws an icon's title.
 *
 * The owner is asked whether it is the active icon (WM_ISACTIVEICON), unless its
 * WM_NCACTIVATE redraws the title, and for its text with WM_GETTEXT, 80 characters
 * (3.1, US46: an MDI child's icon; WM_GETTEXT alone from its WM_NCACTIVATE); then
 * the owner's own text is drawn.
 */
static void title_draw(HWND h, HDC hdc)
{
    PWND w = valid_wnd(h), o;
    HWND oh;
    char text[TITLE_TEXT];
    RECT r;
    BOOL active;
    HFONT old;
    title_drawn = TRUE;
    if (!w || !(o = valid_wnd(oh = w->hwndOwner)))
        return;
    if (!icon_title_known)
        send_message(oh, WM_ISACTIVEICON, 0, 0);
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

/** @brief WM_PAINT of an icon's title: drawn with its background, if that is
 *         still to be erased. */
static void title_paint(HWND h)
{
    PAINTSTRUCT ps;
    title_drawn = FALSE;
    BeginPaint(h, &ps);
    if (!title_drawn && valid_wnd(h))
        title_draw(h, ps.hdc);
    EndPaint(h, &ps);
}

/** @brief The window procedure of icons' titles (class #32772). */
LRESULT WINAPI __loadds IconTitleWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    /* drawn with its background (3.1, US46: the title of an MDI child's
       icon uncovered asked its owner 0035h and WM_GETTEXT within the
       SetWindowPos that uncovered it, when backgrounds are erased) */
    case WM_ERASEBKGND:
        title_draw(h, (HDC)wp);
        return 1;
    case WM_PAINT:
        title_paint(h);
        return 0;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    }
    return DefWindowProc(h, msg, wp, lp);
}
