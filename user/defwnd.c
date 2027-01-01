/**
 * @file defwnd.c
 * @brief DefWindowProc, the Task List, the switch to a window, and the desktop
 *        window. (The window frame: nc.c.)
 */
#include "user.h"

/** The atom of icons' titles (class #32772). */
#define TITLE_ATOM      32772u
/** The dragging messages, WM_DROPOBJECT to WM_DRAGMOVE (drag.c). */
#define DRAG_FIRST      0x022A
#define DRAG_LAST       0x022F
/** Where an icon is in its window. */
#define ICON_AT         2
/** The longest text WM_SETTEXT takes. */
#define TEXT_MAX        0x7FFF
/** WM_SYSCHAR's lParam: Alt is down. */
#define ALT_DOWN        0x20000000L
/** WM_SYSCOMMAND's wParam without the low four bits, which USER uses. */
#define SC_OF(wp)       ((wp) & 0xFFF0)
/** GetKeyState: the key is down. */
#define KEY_DOWN(vk)    (GetKeyState(vk) < 0)

BOOL def_settext(PWND w, LPCSTR s);             /* win.c */
LONG def_gettextlength(PWND w);
void minmax(PWND w, MINMAXINFO __far *mm);
HBRUSH sys_brush(HBRUSH b);                     /* rect.c */
void menu_cancel(HWND h);
void menu_track_bar(HWND h, char key);          /* menu.c */
void menu_track_point(HWND h, POINT pt);
void menu_track_sys(HWND h);
void menu_track_icon(HWND h);
BOOL track_window(HWND h, UINT hit, BOOL keyboard);     /* track.c */
void window_scrollbar_rects(PWND w, RECT *v, RECT *h);  /* scroll.c */
void track_scrollbar(HWND hwnd, HWND notify, int bar, RECT *rc, POINT pt);
void scrollbar_menu(HWND hwnd, HWND notify, int bar, RECT *rc, POINT pt);
extern WORD sb_menu_on;
LRESULT WINAPI __loadds MDIClientWndProc(HWND, UINT, WPARAM, LPARAM);   /* mdi.c */
BOOL mdi_sysmenu_key(HWND c);
void follow_icon_title(HWND h);                 /* pos.c */
extern HWND pos_companion, pos_companion_after;
HWND group_head(HWND h);                        /* switch.c */
LRESULT def_drag(PWND w, UINT msg);             /* drag.c */
extern WORD lastkey;                            /* input.c: the last key pressed */
extern int menu_mode;                           /* input.c: menu loops running */

/* ---- the Task List ----
   SYSTEM.INI [boot] taskman.exe= (default taskman.exe; Pietrek, Windows
   Internals ch. 2: USER reads it at start-up), run with WinExec,
   SW_SHOWNORMAL, and the command line "X Y": the point of a double-click
   on the desktop, "0 0" for Ctrl+Esc and the system menu's Switch To
   (probe TM1 as taskman.exe= on 3.1, ARCHITECTURE.md 15.5) */
static char taskman_name[0x82];

/** @brief Reads the Task List's name. */
void load_taskman_name(void)
{
    GetPrivateProfileString("boot", "taskman.exe", "taskman.exe", taskman_name, sizeof taskman_name,
                            "SYSTEM.INI");
}

/** @brief Runs the Task List. @param x, y the point it is given */
void start_taskman(int x, int y)
{
    char cmd[sizeof taskman_name + 16];
    if (!taskman_name[0])
        load_taskman_name();
    wsprintf(cmd, "%s %d %d", (LPSTR)taskman_name, x, y);
    WinExec(cmd, SW_SHOWNORMAL);
}

/* ---- switching ---- */

/**
 * @brief SwitchToThisWindow (USER.172; Schulman, Undocumented Windows): the
 *        Task List's Switch To, a window's hot key. As the switching keys
 *        do it (US60 on 3.1): SetWindowPos to the top, which activates the
 *        window, a disabled one too.
 * @param h the window
 * @param alttab TRUE: as Alt+Tab, an icon then restored (WM_SYSCOMMAND
 *        SC_RESTORE sent); FALSE: as Alt+Esc, the window active until now
 *        and its group to the bottom, an icon stays one
 */
void WINAPI SwitchToThisWindow(HWND h, BOOL alttab)
{
    if (!valid_wnd(h))
        return;
    if (!alttab && hwndActive && hwndActive != h && valid_wnd(hwndActive)) {
        pos_companion = group_head(hwndActive);
        pos_companion_after = HWND_BOTTOM;
    }
    SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    pos_companion = 0;
    if (alttab && IsIconic(h))
        send_message(h, WM_SYSCOMMAND, SC_RESTORE, 0);
}

/**
 * @brief USER.274, GetNextQueueWindow: the top-level window a task switch from
 *        hwnd's would go to.
 *
 * US11 on 3.1 (six top-level windows, one hidden, one disabled, one owned): a hidden
 * or disabled window is passed over, and so is one whose last active popup is another
 * window (its owned popup stands for it: the owner of an active popup never came
 * back); 4 bytes of arguments. Microsoft's WINOLDAP calls it as it starts a DOS
 * program; as a stub that popped nothing it put WINOLDAP's stack out and its C
 * run-time stopped with R6000.
 *
 * An icon's title is passed over (US24 on 3.1, the ring from an icon went main
 * window, icon. w16 gave the title, and Microsoft's WINOLDAP entered it as the
 * Windows application to come back to: after Alt+Esc its icon stayed active).
 * @param way 1: up the Z order (GW_HWNDPREV), 0: down, round the end
 * @return UNVERIFIED: the case with no other window (0 here)
 */
HWND WINAPI U_GETNEXTQUEUEWINDOW(HWND h, int way)
{
    PWND w = valid_wnd(h);
    HWND t;
    if (!w)
        return 0;
    while (w->hwndParent && w->hwndParent != hwndDesktop)
        w = PW(h = w->hwndParent);
    for (t = h;;) {
        t = GetWindow(t, way ? GW_HWNDPREV : GW_HWNDNEXT);
        if (!t)
            t = GetWindow(h, way ? GW_HWNDLAST : GW_HWNDFIRST);
        if (!t || t == h)
            return 0;
        w = PW(t);
        if ((w->style & (WS_VISIBLE | WS_DISABLED)) == WS_VISIBLE && GetLastActivePopup(t) == t &&
            ((PCLS)w->cls)->atom != TITLE_ATOM)
            return t;
    }
}

/* ---- DefWindowProc: the system's commands ---- */

/** @brief One of a window's scroll bars, on the screen. */
static void bar_on_screen(PWND w, BOOL vert, RECT *r)
{
    RECT v, h;
    window_scrollbar_rects(w, &v, &h);
    *r = vert ? v : h;
    OffsetRect(r, w->rcWindow.left, w->rcWindow.top);
}

/**
 * @brief WM_SYSCOMMAND.
 *
 * SC_MOVE: an icon clicked, not dragged: its system menu (3.1: a click on a Program
 * Manager group's icon, or on Program Manager's own on the desktop, put the menu up on
 * the release, Restore selected; a press held still showed nothing).
 *
 * SC_VSCROLL and SC_HSCROLL: a press on a window's scroll bar comes here (3.1, US26:
 * WM_NCLBUTTONDOWN with HTVSCROLL sent WM_SYSCOMMAND SC_VSCROLL before any
 * WM_VSCROLL. UNVERIFIED: its low four bits).
 */
static void sys_command(HWND h, PWND w, WPARAM cmd, LPARAM lp)
{
    UINT low = cmd & 0xF;
    BOOL vert;
    HWND p;
    RECT r;
    switch (SC_OF(cmd)) {
    case SC_CLOSE:
        send_message(h, WM_CLOSE, 0, 0);
        break;
    case SC_MOVE:
        if (track_window(h, HTCAPTION, low == 0) && (w = valid_wnd(h)) != 0 &&
            (w->style & WS_MINIMIZE) && (w->style & WS_SYSMENU))
            menu_track_icon(h);
        break;
    case SC_SIZE:
        track_window(h, low ? HTLEFT + low - 1 : HTBOTTOMRIGHT, low == 0);
        break;
    case SC_VSCROLL:
    case SC_HSCROLL:
        vert = SC_OF(cmd) == SC_VSCROLL;
        bar_on_screen(w, vert, &r);
        track_scrollbar(h, h, vert ? SB_VERT : SB_HORZ, &r, MAKEPOINT(lp));
        break;
    case SC_MINIMIZE:
        ShowWindow(h, SW_MINIMIZE);
        break;
    case SC_MAXIMIZE:
        ShowWindow(h, SW_SHOWMAXIMIZED);
        break;
    case SC_RESTORE:
        ShowWindow(h, SW_RESTORE);
        break;
    case SC_KEYMENU:
        if ((w->style & WS_CHILD) && w->hwndParent)
            send_message(top_level(h), WM_SYSCOMMAND, cmd, lp);
        else
            menu_track_bar(h, (char)LOWORD(lp));
        break;
    case SC_MOUSEMENU:
        if (low == HTSYSMENU)
            menu_track_sys(h);
        else
            menu_track_point(h, MAKEPOINT(lp));
        break;
    case SC_TASKLIST:
        start_taskman(0, 0);
        break;
    case SC_NEXTWINDOW:
    case SC_PREVWINDOW:
        /* (an MDI child's are DefMDIChildProc's) */
        if (!(w->style & WS_CHILD))
            switch_windows(h, cmd, lp);
        break;
    case SC_HOTKEY:
        /* a window's hot key (input.c, hotkey.c), lParam the window: its
           last active popup (3.1, US60) */
        if (valid_wnd(LOWORD(lp))) {
            p = GetLastActivePopup(LOWORD(lp));
            SwitchToThisWindow(valid_wnd(p) ? p : LOWORD(lp), TRUE);
        }
        break;
    case SC_SCREENSAVE:                 /* SYSTEM.INI's saver (3.1 SDK) */
        screensave_run();
        break;
    }
}

/**
 * @brief WM_SYSCOMMAND, before it is carried out.
 *
 * A hot key does nothing while the mouse is captured (a menu, a window being moved,
 * Alt+Tab's box), nor in a disabled window, and WH_CBT is not asked then (3.1, US60);
 * it sees F150h for F155h. Else WH_CBT first; nonzero: nothing (US30 cbt on 3.1: C8
 * with the SC_ value, a refused SC_MAXIMIZE left the window as it was).
 */
static void def_syscommand(HWND h, PWND w, WPARAM cmd, LPARAM lp)
{
    if (SC_OF(cmd) == SC_HOTKEY) {
        if (hwndCapture || menu_mode || (w->style & WS_DISABLED))
            return;
        cmd = SC_HOTKEY;
    }
    if (!cbt_hook(HCBT_SYSCOMMAND, cmd, lp) && (w = valid_wnd(h)) != 0)
        sys_command(h, w, cmd, lp);
}

/* ---- DefWindowProc: the mouse on the frame ---- */

/** @brief A press on a window's frame activates it, but not a child. @return the
 *         window, NULL if it went meanwhile */
static PWND activate_pressed(HWND h)
{
    if (!(PW(h)->style & WS_CHILD) && h != hwndActive)
        activate_window(h, TRUE);
    return valid_wnd(h);
}

/** @brief WM_NCLBUTTONDOWN. @param hit where */
static void nc_press(HWND h, UINT hit, LPARAM lp)
{
    WPARAM cmd = 0;
    PWND w;
    switch (hit) {
    case HTMINBUTTON:
    case HTMAXBUTTON:
        nc_track_button(h, hit);
        return;
    case HTMENU:
        if (h != hwndActive)
            activate_window(h, TRUE);
        send_message(h, WM_SYSCOMMAND, SC_MOUSEMENU, lp);
        return;
    case HTCAPTION:
    case HTCLIENT:
    case HTSYSMENU:
    case HTVSCROLL:
    case HTHSCROLL:
        break;
    default:
        if (hit < HTLEFT || hit > HTBOTTOMRIGHT)
            return;
        cmd = SC_SIZE | (hit - HTLEFT + 1);
    }
    /* a scroll bar activates nothing itself: WM_MOUSEACTIVATE has been
       answered (3.1, US67: a combo box's open list leaves the focus to the
       box) */
    w = hit == HTVSCROLL || hit == HTHSCROLL ? valid_wnd(h) : activate_pressed(h);
    if (!w)
        return;
    if (hit == HTCAPTION && !(w->style & WS_MAXIMIZE))
        cmd = SC_MOVE | HTCAPTION;
    else if (hit == HTSYSMENU && (w->style & WS_SYSMENU))
        cmd = SC_MOUSEMENU | HTSYSMENU;
    else if (hit == HTVSCROLL)
        cmd = SC_VSCROLL;
    else if (hit == HTHSCROLL)
        cmd = SC_HSCROLL;
    if (cmd)
        send_message(h, WM_SYSCOMMAND, cmd, lp);
}

/**
 * @brief WM_NCLBUTTONDBLCLK.
 *
 * An icon double-clicked opens, maximise box or not (3.1: the MS-DOS Prompt's icon,
 * WINOLDAP's window has only a minimise box, w16's WINOLDAP on Microsoft's USER as
 * well; w16 did nothing, and the DOS program could not be restored).
 */
static void nc_double(HWND h, PWND w, UINT hit, LPARAM lp)
{
    WPARAM cmd;
    if (hit == HTSYSMENU)
        cmd = SC_CLOSE;
    else if (hit == HTCAPTION && (w->style & WS_MINIMIZE))
        cmd = SC_RESTORE;
    else if (hit == HTCAPTION && (w->style & WS_MAXIMIZEBOX))
        cmd = (w->style & WS_MAXIMIZE) ? SC_RESTORE : SC_MAXIMIZE;
    else
        return;
    send_message(h, WM_SYSCOMMAND, cmd, lp);
}

/** @brief WM_NCRBUTTONUP: w16's scroll-bar menu (scroll.c); with [w16]
 *         ScrollBarMenu=0 nothing, as on 3.1. */
static void nc_right(HWND h, PWND w, UINT hit, LPARAM lp)
{
    RECT r;
    if (!sb_menu_on || (hit != HTVSCROLL && hit != HTHSCROLL))
        return;
    bar_on_screen(w, hit == HTVSCROLL, &r);
    scrollbar_menu(h, h, hit == HTVSCROLL ? SB_VERT : SB_HORZ, &r, MAKEPOINT(lp));
}

/** @brief WM_SETCURSOR: the parent first; then the class's cursor, or the sizing
 *         borders' arrows (3.1 SDK, DefWindowProc; 3.1: US22, the left border's
 *         left-right arrow, the bottom right corner's diagonal one). @param lp the hit
 *         and the mouse's message @return TRUE if the parent set it */
static BOOL def_setcursor(HWND h, PWND w, WPARAM wp, LPARAM lp)
{
    LPCSTR c = IDC_ARROW;
    HCURSOR own;
    if ((w->style & WS_CHILD) && w->hwndParent && send_message(w->hwndParent, WM_SETCURSOR, wp, lp))
        return TRUE;
    if (!(w = valid_wnd(h)))
        return FALSE;
    switch (LOWORD(lp)) {
    case HTCLIENT:
        own = ((PCLS)w->cls)->hCursor;
        if (own)
            SetCursor(own);
        return FALSE;
    case HTERROR:
        if (HIWORD(lp) == WM_LBUTTONDOWN)
            MessageBeep(0);
        break;
    case HTLEFT:
    case HTRIGHT:
        c = IDC_SIZEWE;
        break;
    case HTTOP:
    case HTBOTTOM:
        c = IDC_SIZENS;
        break;
    case HTTOPLEFT:
    case HTBOTTOMRIGHT:
        c = IDC_SIZENWSE;
        break;
    case HTTOPRIGHT:
    case HTBOTTOMLEFT:
        c = IDC_SIZENESW;
        break;
    }
    SetCursor(load_icon_cursor(0, c, TRUE));
    return FALSE;
}

/* ---- DefWindowProc: the keyboard ---- */

/**
 * @brief WM_SYSKEYDOWN.
 *
 * Alt+Tab, Alt+Esc: the top-level window gets WM_SYSCOMMAND SC_PREVWINDOW,
 * SC_NEXTWINDOW with Shift, lParam the key (3.1, US43: F050h 0009h; Alt+Shift+Esc
 * F040h 001Bh), whose DefWindowProc switches (switch.c).
 */
static void sys_keydown(HWND h, WPARAM vk, LPARAM lp)
{
    if (!(HIWORD(lp) & KF_ALTDOWN))
        return;
    if (vk == VK_F4)
        send_message(top_level(h), WM_SYSCOMMAND, SC_CLOSE, 0);
    else if ((vk == VK_TAB || vk == VK_ESCAPE) && !KEY_DOWN(VK_CONTROL) && !GetSysModalWindow())
        send_message(top_level(h), WM_SYSCOMMAND, KEY_DOWN(VK_SHIFT) ? SC_NEXTWINDOW : SC_PREVWINDOW,
                     vk);
}

/**
 * @brief WM_SYSKEYUP: Alt or F10 pressed and released alone enters the menu (Alt+F4
 *        must not then: it took the next keys).
 *
 * From a child (an edit control with the focus): its top-level window's menu, as
 * Alt+Space's system menu (it did nothing: Alt in Notepad's text did not reach the menu
 * bar; USER audit, H14).
 */
static void sys_keyup(HWND h, WPARAM vk)
{
    if ((vk == VK_MENU || vk == VK_F10) && vk == lastkey)
        send_message(top_level(h), WM_SYSCOMMAND, SC_KEYMENU, 0);
}

/** @brief The MDI child a window is in, or 0. */
static HWND mdi_child_of(HWND h)
{
    PWND w, p;
    for (; h && (w = valid_wnd(h)) != 0; h = w->hwndParent) {
        p = valid_wnd(w->hwndParent);
        if (p && ((PCLS)p->cls)->lpfnWndProc == (WNDPROC)MDIClientWndProc)
            return h;
    }
    return 0;
}

/**
 * @brief WM_SYSCHAR with Alt: a menu.
 *
 * Alt+Space: the top-level window's system menu, from any of its children (the reference
 * opens Program Manager's with the focus in a group); Alt+-: the MDI child's around the
 * focus. Maximised, its system menu is in the frame's bar and opens there (mdi.c).
 */
static void sys_char(HWND h, BYTE ch)
{
    HWND c = ch == '-' ? mdi_child_of(h) : 0;
    if (!c)
        send_message(top_level(h), WM_SYSCOMMAND, SC_KEYMENU, ch);
    else if (!mdi_sysmenu_key(c))
        menu_track_bar(c, ' ');
}

/* ---- DefWindowProc: painting ---- */

/** @brief WM_PAINT and WM_PAINTICON: the class's icon in a minimised window, else
 *         nothing. @param behind TRUE to have the background behind it drawn */
static void def_paint(HWND h, BOOL behind)
{
    PAINTSTRUCT ps;
    HICON icon;
    PWND w;
    BeginPaint(h, &ps);
    w = valid_wnd(h);
    icon = w && (!behind || (w->style & WS_MINIMIZE)) ? ((PCLS)w->cls)->hIcon : 0;
    if (icon) {
        if (behind)
            send_message(h, WM_ICONERASEBKGND, (WPARAM)ps.hdc, 0);
        DrawIcon(ps.hdc, ICON_AT, ICON_AT, icon);
    }
    EndPaint(h, &ps);
}

/** @brief WM_ICONERASEBKGND: draws the parent's background behind an icon; on the
 *         desktop as it is there, pattern and wallpaper (3.1: boot-test case
 *         wallpaper). */
static void icon_background(HWND h, PWND w, HDC hdc)
{
    PWND p = PW(w->hwndParent);
    HBRUSH b;
    DWORD org;
    RECT r;
    if (!p || !p->hwndParent) {
        org = OffsetViewportOrg(hdc, -w->rcClient.left, -w->rcClient.top);
        r = PW(hwndDesktop)->rcWindow;
        desk_paint(hdc, &r);
        SetViewportOrg(hdc, LOWORD(org), HIWORD(org));
        return;
    }
    b = sys_brush(((PCLS)p->cls)->hbrBackground);
    if (!b)
        return;
    GetClientRect(h, &r);
    UnrealizeObject(b);
    FillRect(hdc, &r, b);
}

/**
 * @brief WM_ERASEBKGND: fills the client area with the class's brush.
 *
 * The DC's brush origin back afterwards: it is the window's corner (USER sets it with
 * the DC's origin, dc.c), and what the program draws next in this BeginPaint uses it
 * (StarChart's dithered bars were three rows out of phase with 3.1's).
 * @return FALSE for a class without one
 */
static BOOL def_erase(HWND h, PWND w, HDC hdc)
{
    HBRUSH b = sys_brush(((PCLS)w->cls)->hbrBackground);
    DWORD org;
    RECT r;
    if (!b)
        return FALSE;
    GetClientRect(h, &r);
    UnrealizeObject(b);
    org = SetBrushOrg(hdc, 0, 0);
    FillRect(hdc, &r, b);
    SetBrushOrg(hdc, LOWORD(org), HIWORD(org));
    return TRUE;
}

/** @brief WM_CTLCOLOR: a control's colours. @return its background's brush */
static LONG def_ctlcolor(HDC hdc, int type)
{
    if (type == CTLCOLOR_SCROLLBAR) {
        SetBkColor(hdc, RGB(255, 255, 255));
        SetTextColor(hdc, RGB(0, 0, 0));
        UnrealizeObject(sysbrush[COLOR_SCROLLBAR]);
        return (LONG)(WORD)sysbrush[COLOR_SCROLLBAR];
    }
    SetBkColor(hdc, syscolor[COLOR_WINDOW]);
    SetTextColor(hdc, syscolor[COLOR_WINDOWTEXT]);
    return (LONG)(WORD)sysbrush[COLOR_WINDOW];
}

/** @brief WM_NCACTIVATE. A minimised window's title under the icon: its colours follow
 *         (it was repainted only where something had covered it, so old highlighting
 *         stayed). */
static void def_ncactivate(HWND h, PWND w, BOOL active)
{
    if (active)
        w->flags |= WF_ACTIVEFRAME;
    else
        w->flags &= ~WF_ACTIVEFRAME;
    nc_activate_paint(h, active);
    /* (the caption's WM_GETTEXT may have destroyed it: USER audit, H6) */
    if ((w = valid_wnd(h)) != 0 && (w->style & WS_MINIMIZE))
        redraw_icon_title(h);
}

/** @brief WM_SETTEXT. A text of 32768 characters or more leaves the window none, the old
 *         one gone (US36 on 3.1: a window's, a static's, a button's; 32767 kept). */
static void set_title(HWND h, PWND w, LPCSTR s)
{
    if (s && !GP_BAD(s) && lstr_len(s) > TEXT_MAX)
        s = "";
    if (!def_settext(w, s))
        return;
    if (nc_has_caption(w))
        nc_paint(h, 0, (w->flags & WF_ACTIVEFRAME) != 0);
    if (w->style & WS_MINIMIZE) {
        follow_icon_title(h);           /* sized to the new text */
        redraw_icon_title(h);
    }
}

/* ---- DefWindowProc: place and state ---- */

/**
 * @brief WM_WINDOWPOSCHANGING: a new size for an overlapped or thick-framed window:
 *        WM_GETMINMAXINFO, and the size kept within its tracking sizes, an icon's and a
 *        maximised window's excepted.
 *
 * 3.1 SDK: sent by DefWindowProc's WM_WINDOWPOSCHANGING; US46 on 3.1, inside it. TK75 on
 * 3.1: WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE; an overlapped window sized
 * to 20 x 5 stayed 102 x 26, a thick-framed popup came out 20 x 8; minimised to 36 x 36
 * it was asked too.
 */
static void pos_changing(HWND h, PWND w, WINDOWPOS __far *p)
{
    MINMAXINFO mm;
    if ((p->flags & SWP_NOSIZE) ||
        ((w->style & (WS_CHILD | WS_POPUP)) && !(w->style & WS_THICKFRAME)) ||
        (p->cx == w->rcWindow.right - w->rcWindow.left &&
         p->cy == w->rcWindow.bottom - w->rcWindow.top))
        return;
    minmax(w, &mm);
    send_message(h, WM_GETMINMAXINFO, 0, (LPARAM)(MINMAXINFO __far *)&mm);
    if (!(w = valid_wnd(h)) || (w->style & (WS_MINIMIZE | WS_MAXIMIZE)))
        return;
    p->cx = min(p->cx, mm.ptMaxTrackSize.x);
    p->cy = min(p->cy, mm.ptMaxTrackSize.y);
    p->cx = max(p->cx, mm.ptMinTrackSize.x);
    p->cy = max(p->cy, mm.ptMinTrackSize.y);
}

/** @brief WM_WINDOWPOSCHANGED: WM_MOVE and WM_SIZE, for what changed. */
static void pos_changed(HWND h, PWND w, const WINDOWPOS __far *p)
{
    int x = w->rcClient.left, y = w->rcClient.top;
    PWND parent;
    if (!(p->flags & SWP_NOMOVE)) {
        if ((w->style & WS_CHILD) && w->hwndParent) {
            parent = PW(w->hwndParent);
            x -= parent->rcClient.left;
            y -= parent->rcClient.top;
        }
        send_message(h, WM_MOVE, 0, MAKELONG(x, y));
    }
    if (!(p->flags & SWP_NOSIZE) && (w = valid_wnd(h)) != 0)
        send_message(h, WM_SIZE, (w->style & WS_MINIMIZE) ? SIZE_MINIMIZED :
                     (w->style & WS_MAXIMIZE) ? SIZE_MAXIMIZED : SIZE_RESTORED,
                     MAKELONG(w->rcClient.right - w->rcClient.left,
                              w->rcClient.bottom - w->rcClient.top));
}

/**
 * @brief WM_SHOWWINDOW: an owned popup whose owner is minimised (SW_PARENTCLOSING) is
 *        hidden, and shown again when the owner is restored (SW_PARENTOPENING), as the
 *        3.1 SDK documents WM_SHOWWINDOW's lParam; one hidden by its program stays
 *        hidden.
 *
 * Photoshop 4.0.1 minimised: its palettes stayed up over its icon, which looked a white
 * square. Through ShowWindow: US52 on 3.1, each popup's WM_SHOWWINDOW with
 * SW_PARENTCLOSING is followed by ShowWindow's own, lParam 0; SW_PARENTOPENING likewise.
 */
static void follow_owner(HWND h, PWND w, BOOL show, LPARAM why)
{
    if (!(w->style & WS_POPUP))
        return;
    if (why == SW_PARENTCLOSING && !show && (w->style & WS_VISIBLE)) {
        w->flags |= WF_HIDDENPOPUP;
        ShowWindow(h, SW_HIDE);
    } else if (why == SW_PARENTOPENING && show && (w->flags & WF_HIDDENPOPUP)) {
        w->flags &= ~WF_HIDDENPOPUP;
        ShowWindow(h, SW_SHOWNOACTIVATE);
    }
}

/** @brief WM_NCCREATE: the window's text. @return FALSE without room for it:
 *         CreateWindow fails (3.1: US15) */
static BOOL def_nccreate(PWND w, const CREATESTRUCT __far *cs)
{
    return !cs || !cs->lpszName || ISATOM(cs->lpszName) || def_settext(w, cs->lpszName);
}

/** @brief WM_NCCALCSIZE. @param rp the window's rectangle, changed to its client
 *         area's */
static void def_nccalcsize(PWND w, RECT __far *rp)
{
    RECT r = *rp;
    nc_calcsize(w, &r);
    *rp = r;
}

/** @brief USER.107. */
LRESULT WINAPI DefWindowProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    LONG r;
    if (!w)
        return 0;
    if (msg >= DRAG_FIRST && msg <= DRAG_LAST)
        return def_drag(w, msg);
    switch (msg) {
    case WM_NCCREATE:
        return def_nccreate(w, (const CREATESTRUCT __far *)lp);
    case WM_NCCALCSIZE:
        def_nccalcsize(w, (RECT __far *)lp);
        return 0;
    case WM_NCHITTEST:
        return nc_hittest(w, MAKEPOINT(lp));
    case WM_NCPAINT:
        nc_paint_asked(h);
        return 0;
    case WM_SYNCPAINT:
        /* SetWindowPos's painting, from another task (paint.c) */
        sync_paint(h, FALSE);
        return 0;
    case WM_NCACTIVATE:
        def_ncactivate(h, w, wp != 0);
        return 1;
    case WM_NCLBUTTONDOWN:
        nc_press(h, wp, lp);
        return 0;
    case WM_NCRBUTTONUP:
        nc_right(h, w, wp, lp);
        return 0;
    case WM_NCLBUTTONDBLCLK:
        nc_double(h, w, wp, lp);
        return 0;
    case WM_PAINT:
        def_paint(h, TRUE);
        return 0;
    case WM_PAINTICON:
        def_paint(h, FALSE);
        return 0;
    case WM_ICONERASEBKGND:
        icon_background(h, w, (HDC)wp);
        return 1;
    case WM_ERASEBKGND:
        return def_erase(h, w, (HDC)wp);
    case WM_CTLCOLOR:
        return def_ctlcolor((HDC)wp, HIWORD(lp));
    case WM_SETTEXT:                    /* (0 whatever happens: 3.1, US36) */
        set_title(h, w, (LPCSTR)lp);
        return 0;
    case WM_GETTEXT:
        return def_gettext(w, wp, (LPSTR)lp);
    case WM_GETTEXTLENGTH:
        return def_gettextlength(w);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_QUERYENDSESSION:
    case WM_QUERYOPEN:
        return 1;
    case WM_SETHOTKEY:                  /* (the high word 0 always: 3.1, US60) */
        return hotkey_set(h, wp);
    case WM_GETHOTKEY:
        return hotkey_get(h);
    case WM_SYSCOMMAND:
        def_syscommand(h, w, wp, lp);
        return 0;
    case WM_KEYDOWN:
        /* Ctrl+Esc: the Task List (the system menu's Switch To...) */
        if (wp == VK_ESCAPE && KEY_DOWN(VK_CONTROL))
            send_message(top_level(h), WM_SYSCOMMAND, SC_TASKLIST, 0);
        return 0;
    case WM_SYSKEYDOWN:
        sys_keydown(h, wp, lp);
        return 0;
    case WM_SYSKEYUP:
        sys_keyup(h, wp);
        return 0;
    case WM_SYSCHAR:
        if (lp & ALT_DOWN)
            sys_char(h, (BYTE)wp);
        return 0;
    case WM_WINDOWPOSCHANGING:
        pos_changing(h, w, (WINDOWPOS __far *)lp);
        return 0;
    case WM_WINDOWPOSCHANGED:
        pos_changed(h, w, (const WINDOWPOS __far *)lp);
        return 0;
    case WM_SETCURSOR:
        return def_setcursor(h, w, wp, lp);
    case WM_CANCELMODE:                 /* (3.1 SDK; US64) */
        menu_cancel(h);
        if (GetCapture() == h)
            ReleaseCapture();
        break;
    case WM_MOUSEACTIVATE:
        r = (w->style & WS_CHILD) && w->hwndParent ?
            send_message(w->hwndParent, WM_MOUSEACTIVATE, wp, lp) : 0;
        return r ? r : MA_ACTIVATE;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && !HIWORD(lp))
            SetFocus(h);
        return 0;
    case WM_SHOWWINDOW:
        follow_owner(h, w, wp != 0, lp);
        return 0;
    case WM_SETREDRAW:
        /* WS_VISIBLE taken away or given back, nothing drawn or
           invalidated either way (US33 rd on 3.1: off, IsWindowVisible
           is FALSE, InvalidateRect and SetScrollPos leave the pixels and
           no update region; on, the window visible again with its old
           pixels) */
        if (wp)
            w->style |= WS_VISIBLE;
        else
            w->style &= ~WS_VISIBLE;
        return 0;
    }
    return 0;
}

/* ---- the desktop window ---- */

/** @brief The desktop's window procedure (class #32769). */
LRESULT WINAPI __loadds DesktopWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    RECT r;
    switch (msg) {
    case WM_LBUTTONDBLCLK:
        /* a double-click on the desktop: the Task List (3.1 User's Guide) */
        start_taskman((int)LOWORD(lp), (int)HIWORD(lp));
        return 0;
    case WM_ERASEBKGND:
        GetClientRect(h, &r);
        desk_paint((HDC)wp, &r);        /* pattern, wallpaper (desk.c) */
        deskver_paint((HDC)wp, &r);     /* w16's stamp; off: nothing */
        return 1;
    case WM_NCCALCSIZE:
    case WM_NCPAINT:
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}
