/**
 * @file track.c
 * @brief Moving and sizing windows with the mouse or the keyboard
 *        (DefWindowProc's SC_MOVE and SC_SIZE).
 *
 * A press on the caption or a sizing border sends WM_SYSCOMMAND SC_MOVE
 * or SC_SIZE with the hit-test code in the low four bits (3.1 SDK: "the
 * four low-order bits of wParam are used internally"); from the system
 * menu they come without it and the keyboard drives: the pointer goes to
 * the caption's middle (moving) or the lower right corner (sizing) and
 * the arrow keys move it. Meanwhile a gray frame (the 50% gray pattern,
 * inverted onto the screen) shows where the window would go; the button
 * released or Enter puts it there, Esc leaves it. The window is moved
 * once, at the end (tests/scripts/input/dragpm.txt, screenshots taken
 * mid-drag on 3.1). UNVERIFIED: the keyboard's start points.
 */
#include "user.h"

/** 3.1 sends these around the tracking (probe US31: 231h after
 *  WM_GETMINMAXINFO, 232h after the window was placed, also when Esc left
 *  it; wParam and lParam 0); Win32 later documented them as
 *  WM_ENTERSIZEMOVE and WM_EXITSIZEMOVE. */
#define WM_ENTERSIZEMOVE_ 0x0231
#define WM_EXITSIZEMOVE_  0x0232

/** An arrow key's step, either way (3.1: File Manager moved and sized by 9,
 *  18, 27, 36 and 45). */
#define KEY_STEP 9

/** The edges a sizing moves. */
#define E_LEFT   1
#define E_RIGHT  2
#define E_TOP    4
#define E_BOTTOM 8
#define E_HORZ   (E_LEFT | E_RIGHT)
#define E_VERT   (E_TOP | E_BOTTOM)

/** What the loop has come to. */
enum { T_GOING, T_DROPPED, T_CANCELLED };

/** A tracking. */
typedef struct {
    HWND  h;
    BOOL  moving;               /* moved, not sized */
    BOOL  keyboard;             /* started without the mouse */
    BOOL  icon;                 /* an icon dragged with the mouse */
    BOOL  moved;                /* (an icon: the pointer has moved) */
    BOOL  hidden;               /* the icon is hidden, the pointer its picture */
    BOOL  drawn;                /* the frame is on the screen */
    UINT  edges;                /* E_ bits, for sizing */
    int   thick;                /* the frame's thickness */
    RECT  start;                /* the window when the pointer was at from */
    RECT  now;                  /* where it would go */
    POINT from;
    POINT least, most;          /* the tracking sizes (WM_GETMINMAXINFO) */
    HCURSOR made;               /* the icon's picture, if made for this */
} TRACK;

extern int menu_mode;                           /* input.c */
BOOL journal_active(void);
void minmax(PWND w, MINMAXINFO __far *mm);      /* win.c */
HCURSOR mono_cursor(HCURSOR h);                 /* drag.c */
void icon_drag_hide(HWND h, BOOL hide);         /* pos.c */

/**
 * @brief Waits for the next mouse or keyboard message.
 *
 * 3.1's loop takes input only (US31: the owner's WM_TIMER, WM_PAINT and posted
 * messages wait until the drop, and a WH_GETMESSAGE hook sees only the mouse
 * messages) and lets other tasks run meanwhile (US31's other task got its
 * timer ticks all through the drag). A GetMessage of everything here hung w16
 * under QuickTime's Movie Player: QTIM.DLL's WH_GETMESSAGE hook posts its
 * message to the player again each time it is called, so the queue never ran
 * dry and posted messages, read before input, kept the mouse out; nor did the
 * WM_PAINT left in the queue (never dispatched here) ever let the loop wait
 * (docs/notes/quicktime-handover.md).
 * @param m receives it
 */
static void next_input(MSG *m)
{
    QUEUE __far *q;
    while (!PeekMessage(m, 0, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE | PM_NOYIELD) &&
           !PeekMessage(m, 0, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE | PM_NOYIELD)) {
        /* the mask first, then the look: an event in between still wakes
           the task (set_wakebit) */
        q = q_of(cur_hq());
        q->wakemask = QS_MOUSE | QS_KEY | QS_SENDMESSAGE;
        if (input_pending || (q->wakebits & QS_SENDMESSAGE) || journal_active())
            K_OLDYIELD();       /* another task's input, or polled playback */
        else
            K_WAITEVENT(0);
    }
}

/* ---- the frame ---- */

/** @brief Draws the gray frame, or takes it away. */
static void xor_frame(const TRACK *t)
{
    const RECT *r = &t->now;
    int k = t->thick, cx = r->right - r->left, cy = r->bottom - r->top - 2 * k;
    HBRUSH old = SelectObject(hdcScreen, hbrGray);
    PatBlt(hdcScreen, r->left, r->top, cx, k, PATINVERT);
    PatBlt(hdcScreen, r->left, r->bottom - k, cx, k, PATINVERT);
    PatBlt(hdcScreen, r->left, r->top + k, k, cy, PATINVERT);
    PatBlt(hdcScreen, r->right - k, r->top + k, k, cy, PATINVERT);
    SelectObject(hdcScreen, old);
}

/** @brief Shows where the window would go now. @param r there */
static void show_at(TRACK *t, const RECT *r)
{
    if (EqualRect(r, &t->now))
        return;
    if (t->drawn)
        xor_frame(t);
    t->now = *r;
    if (t->drawn)
        xor_frame(t);
}

/** @brief The edges a hit-test code stands for. */
static UINT edges_of(UINT hit)
{
    switch (hit) {
    case HTLEFT:        return E_LEFT;
    case HTRIGHT:       return E_RIGHT;
    case HTTOP:         return E_TOP;
    case HTTOPLEFT:     return E_TOP | E_LEFT;
    case HTTOPRIGHT:    return E_TOP | E_RIGHT;
    case HTBOTTOM:      return E_BOTTOM;
    case HTBOTTOMLEFT:  return E_BOTTOM | E_LEFT;
    case HTBOTTOMRIGHT: return E_BOTTOM | E_RIGHT;
    }
    return 0;
}

/** @brief Makes a side n long: its low end moves if it has moved from lo0,
 *         else its high end. */
static void set_side(int *lo, int *hi, int lo0, int n)
{
    if (*lo != lo0)
        *lo = *hi - n;
    else
        *hi = *lo + n;
}

/** @brief Keeps a side's length within the tracking sizes. */
static void limit_side(int *lo, int *hi, int lo0, int least, int most)
{
    if (*hi - *lo < least)
        set_side(lo, hi, lo0, least);
    if (*hi - *lo > most)
        set_side(lo, hi, lo0, most);
}

/** @brief Where the window goes for the pointer at p. @param r receives it */
static void rect_for(const TRACK *t, POINT p, RECT *r)
{
    int dx = p.x - t->from.x, dy = p.y - t->from.y;
    *r = t->start;
    if (t->hidden) {
        /* the icon goes where its picture is: centred on the pointer (3.1:
           Program Manager's icon pressed 17 pixels in from its left came
           down 1 pixel left of where the move alone would have put it) */
        OffsetRect(r, p.x - (r->right - r->left) / 2 - r->left,
                   p.y - (r->bottom - r->top) / 2 - r->top);
        return;
    }
    if (t->moving) {
        OffsetRect(r, dx, dy);
        return;
    }
    if (t->edges & E_LEFT)
        r->left += dx;
    if (t->edges & E_RIGHT)
        r->right += dx;
    if (t->edges & E_TOP)
        r->top += dy;
    if (t->edges & E_BOTTOM)
        r->bottom += dy;
    limit_side(&r->left, &r->right, t->start.left, t->least.x, t->most.x);
    limit_side(&r->top, &r->bottom, t->start.top, t->least.y, t->most.y);
}

/* ---- input ---- */

/**
 * @brief An icon's first move with the mouse.
 *
 * 3.1, Program Manager's group icons and its own on the desktop: nothing shows
 * while the button is held still; at the first move the icon and its title go
 * from their place and the pointer becomes the icon's picture, black and
 * white, its middle at the pointer; released, the icon goes to its new place.
 * Released where it was pressed, nothing moves and the caller shows the icon's
 * system menu (track_window returns TRUE). The picture: the class icon, else
 * WM_QUERYDRAGICON's (3.1 SDK); with neither, the gray frame as for a window.
 * @return FALSE if the window has gone
 */
static BOOL lift_icon(TRACK *t)
{
    HCURSOR icon = (HCURSOR)((PCLS)PW(t->h)->cls)->hIcon, cur;
    t->moved = TRUE;
    if (!icon) {
        icon = (HCURSOR)(WORD)send_message(t->h, WM_QUERYDRAGICON, 0, 0);
        if (!valid_wnd(t->h))
            return FALSE;
    }
    cur = icon ? mono_cursor(icon) : 0;
    if (!cur) {
        xor_frame(t);
        t->drawn = TRUE;
        return TRUE;
    }
    if (cur != icon)                    /* (else it is the program's) */
        t->made = cur;
    icon_drag_hide(t->h, TRUE);
    t->hidden = TRUE;
    menu_mode++;                        /* the pointer is the drag's */
    SetCursor(cur);
    return TRUE;
}

/** @brief The mouse has moved, or its button come up. */
static void track_mouse(TRACK *t)
{
    POINT p;
    RECT r;
    GetCursorPos(&p);
    if (t->icon && !t->moved && (p.x != t->from.x || p.y != t->from.y) && !lift_icon(t))
        return;
    rect_for(t, p, &r);
    show_at(t, &r);
}

/**
 * @brief An arrow key: moves the pointer, or picks an edge.
 *
 * Sized from the keyboard, a window has no edge yet: the first arrow picks
 * one, a second at right angles adds the other (a corner), neither moving it
 * (3.1, File Manager: Right then Left x5 took the right edge in 45 pixels;
 * Left, Down, Up x2 moved only the bottom).
 * @param edge the edge the key names
 */
static void track_arrow(TRACK *t, UINT edge)
{
    const RECT *r = &t->now;
    POINT p;
    if (t->keyboard && !t->moving && !(t->edges & (edge & E_HORZ ? E_HORZ : E_VERT))) {
        t->edges |= edge;
        /* the tracking goes on from here: the frame stays, the pointer is at
           the edge */
        p.x = t->edges & E_LEFT ? r->left : t->edges & E_RIGHT ? r->right - 1 : (r->left + r->right) / 2;
        p.y = t->edges & E_TOP ? r->top : t->edges & E_BOTTOM ? r->bottom - 1 : (r->top + r->bottom) / 2;
        t->start = t->now;
        t->from = p;
    } else {
        GetCursorPos(&p);
        switch (edge) {
        case E_LEFT:   p.x -= KEY_STEP; break;
        case E_RIGHT:  p.x += KEY_STEP; break;
        case E_TOP:    p.y -= KEY_STEP; break;
        case E_BOTTOM: p.y += KEY_STEP; break;
        }
    }
    SetCursorPos(p.x, p.y);
}

/**
 * @brief Takes one message; other input than the tracking's is dropped.
 *
 * No WH_MSGFILTER here, though the 3.1 SDK lists MSGF_MOVE and MSGF_SIZE: US30
 * filter on 3.1, the keyboard move and size loops ended by an Escape called
 * none.
 * @return T_GOING, or how the tracking has ended
 */
static int track_step(TRACK *t)
{
    MSG m;
    next_input(&m);
    switch (m.message) {
    case WM_MOUSEMOVE:
    case WM_NCMOUSEMOVE:
        track_mouse(t);
        break;
    case WM_LBUTTONUP:
        track_mouse(t);
        return T_DROPPED;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        switch (m.wParam) {
        case VK_ESCAPE: return T_CANCELLED;
        case VK_RETURN: return T_DROPPED;
        case VK_LEFT:   track_arrow(t, E_LEFT); break;
        case VK_RIGHT:  track_arrow(t, E_RIGHT); break;
        case VK_UP:     track_arrow(t, E_TOP); break;
        case VK_DOWN:   track_arrow(t, E_BOTTOM); break;
        }
        break;
    }
    return T_GOING;
}

/* ---- the whole ---- */

/** @brief Puts the pointer where the keyboard starts: the caption's middle,
 *         or the window's (UNVERIFIED: its place before an edge is picked). */
static void place_pointer(const TRACK *t)
{
    const RECT *r = &t->start;
    int y = t->moving ? r->top + sysmet[SM_CYFRAME] + sysmet[SM_CYCAPTION] / 2
                      : (r->top + r->bottom) / 2;
    SetCursorPos((r->left + r->right) / 2, y);
}

/** @brief Puts the window where it was dropped. */
static void place_window(const TRACK *t)
{
    PWND w = PW(t->h), parent;
    RECT n = t->now;
    if (w->style & WS_CHILD) {
        parent = PW(w->hwndParent);
        OffsetRect(&n, -parent->rcClient.left, -parent->rcClient.top);
    }
    SetWindowPos(t->h, 0, n.left, n.top, n.right - n.left, n.bottom - n.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | (t->moving ? SWP_NOSIZE : 0));
}

/**
 * @brief Readies a tracking: the hook and the window asked and told.
 * @param t   its h, moving, keyboard and edges are set, the rest 0
 * @return FALSE if there is to be none
 */
static BOOL track_begin(TRACK *t)
{
    PWND w = valid_wnd(t->h);
    MINMAXINFO mm;
    if (!w || (w->style & WS_MAXIMIZE) || ((w->style & WS_MINIMIZE) && !t->moving))
        return FALSE;
    t->icon = (w->style & WS_MINIMIZE) && !t->keyboard;
    /* WH_CBT's HCBT_MOVESIZE with the window's rectangle (3.1 SDK; US30
       on 3.1: none for MoveWindow); nonzero: no tracking */
    t->start = w->rcWindow;
    if (cbt_hook(HCBT_MOVESIZE, (WPARAM)t->h, (LPARAM)(RECT __far *)&t->start) ||
        (w = valid_wnd(t->h)) == 0)
        return FALSE;
    t->start = t->now = w->rcWindow;
    /* the frame as thick as the window's border less its black line
       (dragging Program Manager with BorderWidth=3: 3 pixels; UNVERIFIED
       for windows without a sizing border) */
    t->thick = sysmet[SM_CXBORDER];
    if (w->style & WS_THICKFRAME)
        t->thick = sysmet[SM_CXFRAME] - t->thick;
    minmax(w, &mm);
    send_message(t->h, WM_GETMINMAXINFO, 0, (LPARAM)(MINMAXINFO __far *)&mm);
    if (!valid_wnd(t->h))
        return FALSE;
    t->least = mm.ptMinTrackSize;
    t->most = mm.ptMaxTrackSize;
    send_message(t->h, WM_ENTERSIZEMOVE_, 0, 0);
    return valid_wnd(t->h) != 0;
}

/**
 * @brief Moves or sizes a window with the mouse or the keyboard.
 * @param h        the window
 * @param hit      HTCAPTION to move it, HTLEFT to HTBOTTOMRIGHT to size it
 * @param keyboard TRUE from the system menu: the arrow keys drive
 * @return TRUE if it is an icon whose button came up where it was pressed (the
 *         caller shows its system menu)
 */
BOOL track_window(HWND h, UINT hit, BOOL keyboard)
{
    TRACK t;
    POINT pointer;
    int end;
    fmemset(&t, 0, sizeof t);
    t.h = h;
    t.moving = hit == HTCAPTION;
    t.keyboard = keyboard;
    t.edges = keyboard ? 0 : edges_of(hit);
    if (!track_begin(&t))
        return FALSE;
    GetCursorPos(&pointer);
    if (keyboard)
        place_pointer(&t);
    GetCursorPos(&t.from);
    SetCapture(h);
    if (!t.icon) {
        xor_frame(&t);
        t.drawn = TRUE;
    }
    do {
        end = track_step(&t);
        if (!valid_wnd(h)) {
            if (t.hidden)
                menu_mode--;
            return FALSE;
        }
    } while (end == T_GOING);
    if (t.drawn)
        xor_frame(&t);
    if (t.hidden) {
        menu_mode--;
        SetCursor(load_icon_cursor(0, IDC_ARROW, TRUE));
    }
    ReleaseCapture();
    /* from the keyboard, the pointer goes back where it was (3.1: at the
       screen's centre again after File Manager was sized) */
    if (keyboard)
        SetCursorPos(pointer.x, pointer.y);
    /* (against the window, not t.start, which picking a second edge moves on:
       a width sized before it was lost) */
    if (end == T_DROPPED && valid_wnd(h) && !EqualRect(&t.now, &PW(h)->rcWindow))
        place_window(&t);
    if (t.hidden && valid_wnd(h))
        icon_drag_hide(h, FALSE);
    if (t.made)
        DestroyCursor(t.made);
    /* (when Esc left the window where it was, 3.1 sent it a
       WM_WINDOWPOSCHANGING alone before this, US31; w16 places nothing) */
    if (valid_wnd(h))
        send_message(h, WM_EXITSIZEMOVE_, 0, 0);
    return t.icon && end == T_DROPPED && !t.moved && valid_wnd(h);
}
