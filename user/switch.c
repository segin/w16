/**
 * @file switch.c
 * @brief Switching windows from the keyboard: Alt+Tab, Alt+Shift+Tab, Alt+Esc,
 *        Alt+Shift+Esc, and the switch window (class #32771).
 *
 * Observed on Windows 3.1 with probe US43 (tests/apps/us43.c: five tasks'
 * windows logging every message, real keys from tests/inputrun.sh;
 * boot-test case alttab; ARCHITECTURE.md 10.4):
 * - The key reaches the focus window as WM_SYSKEYDOWN; DefWindowProc sends
 *   its top-level window WM_SYSCOMMAND SC_PREVWINDOW (Shift up) or
 *   SC_NEXTWINDOW (Shift down) with lParam the key, VK_TAB or VK_ESCAPE;
 *   DefWindowProc's SC_PREVWINDOW/SC_NEXTWINDOW (after WH_CBT's
 *   HCBT_SYSCOMMAND) runs a loop in that task until Alt is let go: the
 *   window has the capture, every message goes through WH_MSGFILTER with
 *   MSGF_NEXTWINDOW (the Tab's own WM_SYSCHAR too), keys and the mouse are
 *   kept from the windows, other messages are dispatched (other tasks run
 *   meanwhile). No window gets anything else until the end.
 * - Alt+Tab with WIN.INI [windows] CoolSwitch=1 (the default; Control
 *   Panel's "Fast Alt+Tab Switching", SPI_GETFASTTASKSWITCH): the switch
 *   window, 400 x 80 in the middle of the screen, shows the next window's
 *   class icon and title; Tab goes on, Shift+Tab back, Esc gives up (when
 *   it is let go), any other key gives up and is left for the window.
 *   With CoolSwitch=0 the same keys show the window itself: its frame is
 *   drawn active (an icon's title highlighted) and, as the switch window,
 *   over the part of it other windows cover, with its class background
 *   for its client area; the active window is drawn inactive meanwhile.
 * - The ring: the top-level windows without an owner, in Z order from the
 *   active window's (its owner's) onwards, round the end and back to it:
 *   visible ones whose last active popup is enabled; icons too. The box
 *   shows the owner, the activation goes to its last active popup.
 * - Alt let go: SetWindowPos(window, HWND_TOP, SWP_NOMOVE | SWP_NOSIZE),
 *   which activates it (the window itself again when nothing else was
 *   chosen); an icon then gets a posted WM_SYSCOMMAND SC_RESTORE.
 * - Alt+Esc: the same loop without the box; let go, the next window comes
 *   to the top and is activated and the active window's group goes to the
 *   bottom (icons stay icons: their titles are highlighted). Alt+Shift+Esc
 *   activates the bottom window, sending nothing down.
 * - The window shown destroyed meanwhile: the box stays as it was; Tab
 *   then starts again from the top of the Z order; Alt let go with it
 *   gone keeps the active window.
 * - With a system-modal window up, nothing (the keys are the box's).
 * The switch window exists from the start, hidden, above all other
 * windows (WM_WINDOWPOSCHANGING's hwndInsertAfter is it for a window
 * brought to the top: pos.c); w16 links it into the Z order only while
 * it shows (switch_init).
 */
#include "user.h"

/** The switch window's class; the atom of icons' titles. */
#define SWITCH_CLASS    MAKEINTRESOURCE(32771)
#define TITLE_ATOM      32772u
/** The box's size, and in it: the inset line's distance from the edge, the icon's
 *  place, the title's from and to (the system font, 16 high). */
#define BOX_CX          400
#define BOX_CY          80
#define INSET           4
#define ICON_X          40
#define ICON_Y          24
#define TITLE_X         104
#define TITLE_CX        192
#define TITLE_Y         32
#define TITLE_CY        16
#define TITLE_END       (BOX_CX - 9)
/** The most windows a walk round the ring looks at. */
#define RING_MAX        2000

/** The switch window (#32771). */
HWND hwndSwitch;
BYTE switch_active;             /* the loop runs */
BYTE switch_activating;         /* its activation (input.c) */
static int coolswitch = -1;     /* WIN.INI CoolSwitch, once read */
static HWND shown;              /* what the switch window shows */
static HWND drawn;              /* CoolSwitch=0: the window drawn active */
static BOOL cool;               /* this loop's kind of display */
extern BYTE __far switch_ended;         /* input.c: the Alt key's release after it */
extern HWND pos_companion, pos_companion_after;     /* pos.c: Alt+Esc's old window */

/** The loop's state. */
typedef struct {
    BOOL tab;                   /* Alt+Tab, not Alt+Esc */
    BOOL alt, esc;              /* the key is down */
    BOOL cancel;                /* given up */
    HWND cand;                  /* the window chosen */
} SWITCHING;

HBRUSH sys_brush(HBRUSH b);     /* rect.c */

/** @brief WIN.INI's CoolSwitch: whether Alt+Tab shows the box. */
int fast_switch(void)
{
    if (coolswitch < 0)
        coolswitch = GetProfileInt("windows", "CoolSwitch", 1) != 0;
    return coolswitch;
}

/** @brief Sets it (SystemParametersInfo). */
void set_fast_switch(BOOL on)
{
    coolswitch = on != 0;
}

/**
 * @brief Makes the switch window at start-up, hidden.
 *
 * 3.1 keeps it hidden above every window (a window brought up reports it as
 * hwndInsertAfter: pos.c); w16 keeps it out of the Z order while hidden: a hidden
 * window first in it changed what Write, Program Manager and Write's font dialog
 * drew (boot-test cases write, mdimax, writefonts).
 */
void switch_init(void)
{
    hwndSwitch = create_window(WS_EX_TOPMOST, SWITCH_CLASS, NULL, WS_POPUP,
                               0, 0, 0, 0, 0, 0, hInstUser, NULL);
    if (valid_wnd(hwndSwitch))
        unlink_window(PW(hwndSwitch));
}

/**
 * @brief The window that stands for one in the ring: its top-level owner. @return 0
 *        if it is gone
 */
static HWND root_of(HWND h)
{
    PWND w;
    h = top_level(h);
    while ((w = valid_wnd(h)) != 0 && w->hwndOwner && valid_wnd(w->hwndOwner))
        h = w->hwndOwner;
    return valid_wnd(h) ? h : 0;
}

/** @brief What is activated for a ring window: its last active popup. */
static HWND popup_of(HWND h)
{
    HWND p = GetLastActivePopup(h);
    PWND w = valid_wnd(p);
    return w && (w->style & WS_VISIBLE) && !(w->style & WS_DISABLED) ? p : h;
}

/**
 * @brief The window of an active window's group to send to the bottom, so
 *        that all of the group goes (pos.c's owner_order): the topmost one
 *        it owns, else itself (US60 on 3.1: A, active, with a popup under
 *        no focus above it, went down with the popup).
 * @param h the active window
 * @return the window
 */
HWND group_head(HWND h)
{
    PWND w = valid_wnd(h);
    HWND s;
    if (!w || (w->hwndOwner && valid_wnd(w->hwndOwner)))
        return h;
    for (s = PW(hwndDesktop)->hwndChild; s; s = PW(s)->hwndNext)
        if (PW(s)->hwndOwner == h && ((PCLS)PW(s)->cls)->atom != TITLE_ATOM)
            return s;
    return h;
}

/** @brief Whether a window is in the ring (above). */
static BOOL in_ring(HWND t)
{
    PWND w = valid_wnd(t), p;
    if (!w || t == hwndSwitch || w->hwndParent != hwndDesktop || w->hwndOwner ||
        !(w->style & WS_VISIBLE) || ((PCLS)w->cls)->atom == TITLE_ATOM)
        return FALSE;
    p = valid_wnd(GetLastActivePopup(t));
    return !((p ? p : w)->style & WS_DISABLED);
}

/**
 * @brief The next ring window after one, or the one before it.
 * @param c    the window; one that is gone starts from the top
 * @param back TRUE for the one before: the last found going round from it
 * @return c itself when there is no other, 0 for none
 */
static HWND ring_step(HWND c, BOOL back)
{
    HWND t, first = PW(hwndDesktop)->hwndChild, last = 0;
    int n;
    if (!valid_wnd(c))
        c = 0;
    t = c ? PW(c)->hwndNext : first;
    for (n = 0; n < RING_MAX; n++) {
        if (!t && c)
            t = first;
        if (!t || t == c)
            break;
        if (in_ring(t)) {
            last = t;
            if (!back)
                break;
        }
        t = PW(t)->hwndNext;
    }
    return last ? last : in_ring(c) ? c : 0;
}

/**
 * @brief Draws a window active or not, whatever it is (an icon: its title).
 */
static void draw_as(HWND h, BOOL active)
{
    PWND w = valid_wnd(h);
    if (!w)
        return;
    if (active)
        w->flags |= WF_ACTIVEFRAME;
    else
        w->flags &= ~WF_ACTIVEFRAME;
    if (!is_visible(w))
        return;
    if (w->style & WS_MINIMIZE)
        redraw_icon_title(h);
    else
        nc_paint(h, 0, active);
}

/** @brief Hides the switch window, and takes it out of the Z order. */
static void box_hide(void)
{
    if (valid_wnd(hwndSwitch) && (PW(hwndSwitch)->style & WS_VISIBLE))
        set_window_pos(hwndSwitch, 0, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE |
                       SWP_NOZORDER | SWP_NOACTIVATE);
    if (valid_wnd(hwndSwitch))
        unlink_window(PW(hwndSwitch));
}

/**
 * @brief Puts the switch window over a rectangle, on top, its paint this task's.
 */
static void box_place(const RECT *rc)
{
    PWND s = valid_wnd(hwndSwitch);
    if (!s)
        return;
    s->hq = cur_hq();
    set_window_pos(hwndSwitch, HWND_TOP, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                   SWP_SHOWWINDOW | SWP_NOACTIVATE);
    if (valid_wnd(hwndSwitch))
        RedrawWindow(hwndSwitch, NULL, 0, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
}

/** @brief Shows the box, for the window chosen. */
static void show_box(void)
{
    RECT rc;
    rc.left = (sysmet[SM_CXSCREEN] - BOX_CX) / 2;
    rc.top = (sysmet[SM_CYSCREEN] - BOX_CY) / 2;
    rc.right = rc.left + BOX_CX;
    rc.bottom = rc.top + BOX_CY;
    box_hide();
    box_place(&rc);
}

/** @brief The part of a window that other windows cover: the box round it. */
static void covered_part(HWND p, RECT *rc)
{
    PWND w = PW(p), sw;
    RECT i;
    HWND s;
    SetRectEmpty(rc);
    if (w->style & WS_MINIMIZE)
        return;
    for (s = PW(hwndDesktop)->hwndChild; s && s != p; s = sw->hwndNext) {
        sw = PW(s);
        if (s != hwndSwitch && (sw->style & WS_VISIBLE) &&
            IntersectRect(&i, &sw->rcWindow, &w->rcWindow))
            UnionRect(rc, rc, &i);
    }
}

/** @brief CoolSwitch=0: shows the window itself, drawn active, the one before it
 *         inactive. */
static void show_window_itself(HWND p)
{
    RECT rc;
    box_hide();
    if (drawn && drawn != p)
        draw_as(drawn, FALSE);
    drawn = p;
    if (!valid_wnd(p))
        return;
    covered_part(p, &rc);
    draw_as(p, TRUE);
    box_place(&rc);
}

/** @brief Shows a ring window: in the box, or itself. */
static void show(HWND c)
{
    shown = c;
    if (cool)
        show_box();
    else
        show_window_itself(popup_of(c));
}

/** @brief Fills a rectangle of the box with one of USER's colours. */
static void box_fill(HDC hdc, int l, int t, int r, int b, int color)
{
    RECT rc;
    SetRect(&rc, l, t, r, b);
    FillRect(hdc, &rc, sysbrush[color]);
}

/** @brief The icon the box shows for a window: its class's. (UNVERIFIED: a window
 *         without one.) */
static HICON box_icon(PWND v)
{
    HICON icon = ((PCLS)v->cls)->hIcon;
    if (!icon)
        icon = (HICON)send_message(shown, WM_QUERYDRAGICON, 0, 0);
    return icon ? icon : LoadIcon(0, IDI_APPLICATION);
}

/** @brief Draws a window's title in the box: in the system font, centred on the
 *         box from 104 to 296, from 104 when longer, cut at 391 (3.1: "US43 C", 48
 *         pixels, at 176; a title of 378 pixels from 104, its last letter cut). */
static void box_title(HDC hdc, PWND v)
{
    HFONT of = SelectObject(hdc, hfontSys);
    char text[80];
    RECT r;
    int n, x;
    def_gettext(v, sizeof text, text);
    n = lstr_len(text);
    x = TITLE_X + (TITLE_CX - (int)LOWORD(GetTextExtent(hdc, text, n))) / 2;
    SetRect(&r, TITLE_X, TITLE_Y, TITLE_END, TITLE_Y + TITLE_CY);
    SetBkColor(hdc, syscolor[COLOR_BTNFACE]);
    SetTextColor(hdc, syscolor[COLOR_BTNTEXT]);
    ExtTextOut(hdc, max(x, TITLE_X), TITLE_Y, ETO_CLIPPED | ETO_OPAQUE, &r, text, n, NULL);
    SelectObject(hdc, of);
}

/** @brief Draws the box. */
static void box_draw(HDC hdc, PWND v)
{
    const int r = BOX_CX - INSET, b = BOX_CY - INSET;
    HICON icon;
    RECT rc;
    SetRect(&rc, 0, 0, BOX_CX, BOX_CY);
    FillRect(hdc, &rc, sysbrush[COLOR_BTNFACE]);
    FrameRect(hdc, &rc, sysbrush[COLOR_WINDOWFRAME]);
    /* the inset: shadow above and left, highlight below and right */
    box_fill(hdc, INSET, INSET, r - 1, INSET + 1, COLOR_BTNSHADOW);
    box_fill(hdc, INSET, INSET, INSET + 1, b - 1, COLOR_BTNSHADOW);
    box_fill(hdc, INSET, b - 1, r, b, COLOR_BTNHIGHLIGHT);
    box_fill(hdc, r - 1, INSET, r, b, COLOR_BTNHIGHLIGHT);
    icon = box_icon(v);
    if ((v = valid_wnd(shown)) == 0)
        return;
    DrawIcon(hdc, ICON_X, ICON_Y, icon);
    box_title(hdc, v);
}

/** @brief CoolSwitch=0: draws the shown window's frame, active, and its client
 *         area's background, where the switch window is over it. */
static void box_draw_window(HDC hdc)
{
    PWND p = valid_wnd(drawn), s = PW(hwndSwitch);
    HBRUSH br;
    RECT cr;
    if (!p || (p->style & WS_MINIMIZE))
        return;
    SaveDC(hdc);
    SetViewportOrg(hdc, p->rcWindow.left - s->rcWindow.left, p->rcWindow.top - s->rcWindow.top);
    br = sys_brush(((PCLS)p->cls)->hbrBackground);
    if (br) {
        cr = p->rcClient;
        OffsetRect(&cr, -p->rcWindow.left, -p->rcWindow.top);
        UnrealizeObject(br);
        SetBrushOrg(hdc, p->rcClient.left, p->rcClient.top);
        FillRect(hdc, &cr, br);
    }
    nc_draw(hdc, p, TRUE);
    RestoreDC(hdc, -1);
}

/** @brief Draws the switch window. The window shown gone: it stays as it was. */
static void box_paint(HDC hdc)
{
    PWND v = valid_wnd(shown);
    if (!v)
        return;
    if (cool)
        box_draw(hdc, v);
    else
        box_draw_window(hdc);
}

/** @brief The switch window's procedure. */
LRESULT WINAPI __loadds SwitchWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (msg) {
    case WM_PAINT:
        box_paint(BeginPaint(h, &ps));
        EndPaint(h, &ps);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTNOWHERE;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/**
 * @brief Activates a ring window (its last active popup), bringing it up. @param
 *        restore TRUE: an icon (chosen by Alt+Tab) is then restored
 */
static void switch_to(HWND t, BOOL restore)
{
    HWND p = popup_of(t);
    if (!valid_wnd(p))
        return;
    switch_activating++;
    SetWindowPos(p, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    switch_activating--;
    if (restore && IsIconic(p))
        PostMessage(p, WM_SYSCOMMAND, SC_RESTORE, 0);
}

/** @brief Whether a message is a key that is none of the loop's: it ends it. */
static BOOL other_key(const MSG *m)
{
    return (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN) && m->wParam != VK_TAB &&
           m->wParam != VK_ESCAPE && m->wParam != VK_SHIFT && m->wParam != VK_MENU;
}

/** @brief Whether a message is a key's or the mouse's: kept from the windows. */
static BOOL is_input(UINT msg)
{
    return (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) ||
           (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
           (msg >= WM_NCMOUSEMOVE && msg <= WM_NCMBUTTONDBLCLK);
}

/** @brief A key went down during the loop. */
static void loop_key_down(SWITCHING *s, WPARAM vk)
{
    if (vk == VK_TAB && s->tab && !s->cancel) {
        s->cand = ring_step(s->cand, GetKeyState(VK_SHIFT) < 0);
        if (s->cand)
            show(s->cand);
    } else if (vk == VK_ESCAPE) {
        s->esc = TRUE;
        if (s->tab)
            s->cancel = TRUE;           /* when it is let go */
    }
}

/** @brief A key came up during the loop. */
static void loop_key_up(SWITCHING *s, WPARAM vk)
{
    if (vk == VK_MENU)
        s->alt = FALSE;
    else if (vk == VK_ESCAPE) {
        s->esc = FALSE;
        if (s->cancel)
            s->alt = FALSE;
    }
}

/** @brief Runs until the keys are let go, or another one gives the switch up. */
static void switch_loop(SWITCHING *s)
{
    MSG m;
    while (s->alt || s->esc) {
        if (!PeekMessage(&m, 0, 0, 0, PM_NOREMOVE)) {
            /* nothing queued and Alt up (its message went elsewhere) */
            if (!((keystate[VK_MENU] | keystate[VK_ESCAPE]) & 0x80))
                return;
            WaitMessage();
            continue;
        }
        if (m.message == WM_QUIT) {
            PostQuitMessage(m.wParam);
            return;
        }
        if (other_key(&m)) {
            /* given up, the key left for the window (3.1: F11 with the
               box up, then WM_SYSKEYDOWN 7Ah to the window) */
            if (!CallMsgFilter(&m, MSGF_NEXTWINDOW)) {
                s->cancel = TRUE;
                return;
            }
            PeekMessage(&m, 0, m.message, m.message, PM_REMOVE | PM_NOYIELD);
            continue;
        }
        if (!PeekMessage(&m, 0, 0, 0, PM_REMOVE | PM_NOYIELD))
            continue;
        /* (USER's own timer, the caret's, goes by the hook: 3.1, US43) */
        if (m.message != WM_SYSTIMER && CallMsgFilter(&m, MSGF_NEXTWINDOW))
            continue;
        if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN)
            loop_key_down(s, m.wParam);
        else if (m.message == WM_KEYUP || m.message == WM_SYSKEYUP)
            loop_key_up(s, m.wParam);
        else if (!is_input(m.message))
            DispatchMessage(&m);
    }
}

/** @brief Takes the display away: the box, the frames as they are again. */
static void end_display(void)
{
    HWND t = drawn;
    box_hide();
    if (valid_wnd(hwndSwitch))
        PW(hwndSwitch)->hq = 0;
    shown = drawn = 0;
    if (cool || !t)
        return;
    draw_as(t, FALSE);
    if (hwndActive)
        draw_as(hwndActive, TRUE);
}

/**
 * @brief Alt+Esc let go: the next window up, the active one's group down;
 *        Alt+Shift+Esc: the bottom one up.
 *
 * 3.1, US43: the next window's WM_WINDOWPOSCHANGING, the active one's and its
 * group's going down, the activation, then their WM_WINDOWPOSCHANGED in that
 * order; Alt+Shift+Esc: the active one under the new one's group, with no
 * WM_WINDOWPOSCHANGED (pos.c). Alt+Shift+Esc from an owned popup moved nothing:
 * from C's popup Cp to B; from A to Cp, A got WM_WINDOWPOSCHANGING.
 * @param cur the active window's ring window, or 0
 */
static void switch_esc(HWND cur, BOOL back)
{
    HWND t = ring_step(cur, back), old;
    if (!t || t == cur)
        return;
    if (cur) {
        old = popup_of(cur);
        if (!back) {
            pos_companion = group_head(old);
            pos_companion_after = HWND_BOTTOM;
        } else if (!GetWindow(old, GW_OWNER)) {
            pos_companion = old;
            pos_companion_after = HWND_TOP;
        }
    }
    switch_to(t, FALSE);
    pos_companion = 0;
}

/**
 * @brief DefWindowProc's SC_PREVWINDOW and SC_NEXTWINDOW.
 * @param h   the top-level window
 * @param cmd which
 * @param lp  low word: the key, VK_TAB or VK_ESCAPE; 0 when sent by a program: at
 *            once
 */
void switch_windows(HWND h, WPARAM cmd, LPARAM lp)
{
    BOOL back = (cmd & 0xFFF0) == SC_NEXTWINDOW;
    HWND cur = root_of(hwndActive ? hwndActive : h);
    SWITCHING s;
    if (GetSysModalWindow() || !valid_wnd(h))
        return;
    s.tab = LOWORD(lp) == VK_TAB;
    s.alt = LOWORD(lp) && GetKeyState(VK_MENU) < 0;
    s.esc = LOWORD(lp) && GetKeyState(VK_ESCAPE) < 0;
    s.cancel = FALSE;
    s.cand = 0;
    cool = fast_switch();
    drawn = 0;
    if (s.tab) {
        s.cand = ring_step(cur, back);
        if (!cool)
            drawn = hwndActive;         /* drawn inactive from now on */
        if (s.cand)
            show(s.cand);
    }
    switch_active++;
    SetCapture(h);
    switch_loop(&s);
    if (GetCapture() == h)
        ReleaseCapture();
    switch_active--;
    switch_ended = 1;
    end_display();
    if (!valid_wnd(cur))
        cur = 0;
    if (!s.tab)
        switch_esc(cur, back);
    else {
        if (s.cancel || !valid_wnd(s.cand))
            s.cand = cur;
        if (s.cand)
            switch_to(s.cand, s.cand != cur);
    }
}

/**
 * @brief The keys with no window active (the active program ended and none took
 *        over): the next window at once.
 */
void switch_window(HWND cur, BOOL tobottom)
{
    HWND t = ring_step(cur ? root_of(cur) : 0, FALSE);
    (void)tobottom;
    if (t)
        switch_to(t, FALSE);
}
