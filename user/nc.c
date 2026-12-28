/**
 * @file nc.c
 * @brief The window frame: its geometry, its drawing, hit testing, and the
 *        caption's buttons.
 *
 * The frame is drawn the way Windows 3.1 draws it on VGA, measured from
 * screenshots of the reference system (ARCHITECTURE.md 10.4): a sizing frame of
 * SM_CXFRAME pixels is a black line, ActiveBorder colour, and a black line, with
 * notches where the caption and the caption buttons meet it; the caption
 * (SM_CYCAPTION including one black line above and one below, the frame's inner
 * line being the upper one) holds the system menu box (the left half of the
 * display's OBM_CLOSE, then a black line) and the minimise/maximise buttons
 * (OBM_REDUCE, OBM_ZOOM, OBM_RESTORE, each with its own black line on the left);
 * the title is centred between them in the system font. The menu bar (SM_CYMENU)
 * follows, with a black line under it.
 */
#include "user.h"

/** What is round a window; an icon has nothing. */
#define FRAME_NONE      0
#define FRAME_LINE      1       /* WS_BORDER: a black line */
#define FRAME_DLG       2       /* a black line and the dialog frame (US4) */
#define FRAME_THICK     3       /* the sizing frame */

/** The frame's bitmaps (frame_bitmap); a button's pressed one is the next. */
#define FB_CLOSE        0
#define FB_RESTORE      1
#define FB_REDUCE       3
#define FB_ZOOM         5
#define FB_COUNT        7

/** The characters a caption asks for, the NUL included. */
#define CAP_TEXT        80

void nc_draw_scrollbars(HDC hdc, PWND w);       /* scroll.c */

/** The window whose system menu is open: its box is inverted (US4). */
HWND hwndSysMenuOpen;

/** The caption button held down (nc_track_button): drawn pressed while the
 *  pointer is on it. */
static HWND btn_hwnd;
static int btn_hit;
static BOOL btn_down;

/** nc_ask_caption's last answer: what the caption drawn next shows (it was thrown
 *  away, and a window answering WM_GETTEXT with other text than it was given
 *  showed the given text: USER audit, H14; UNVERIFIED which 3.1 draws). */
static HWND cap_hwnd;
static char cap_text[CAP_TEXT];

/* ---- geometry ---- */

/** @brief The frame that styles ask for. */
static int frame_kind(DWORD style, DWORD exstyle)
{
    if (style & WS_MINIMIZE)
        return FRAME_NONE;
    if (style & WS_THICKFRAME)
        return FRAME_THICK;
    if ((style & WS_CAPTION) == WS_DLGFRAME || (exstyle & WS_EX_DLGMODALFRAME))
        return FRAME_DLG;
    return (style & WS_BORDER) ? FRAME_LINE : FRAME_NONE;
}

/** @brief A window's frame. */
static int frame_of(PWND w)
{
    return frame_kind(w->style, w->exstyle);
}

/** @brief Whether a window shows a caption. */
BOOL nc_has_caption(PWND w)
{
    return (w->style & (WS_CAPTION | WS_MINIMIZE)) == WS_CAPTION;
}

/** @brief Whether a window has a menu bar. */
static BOOL has_menu(PWND w)
{
    return !(w->style & (WS_CHILD | WS_MINIMIZE)) && w->hMenu;
}

/** @brief How wide a frame is on each side, outside the caption. */
static void frame_size(int kind, int *cx, int *cy)
{
    *cx = *cy = 0;
    switch (kind) {
    case FRAME_THICK:
        *cx = sysmet[SM_CXFRAME];
        *cy = sysmet[SM_CYFRAME];
        break;
    case FRAME_DLG:
        *cx = sysmet[SM_CXDLGFRAME] + sysmet[SM_CXBORDER];
        *cy = sysmet[SM_CYDLGFRAME] + sysmet[SM_CYBORDER];
        break;
    case FRAME_LINE:
        *cx = sysmet[SM_CXBORDER];
        *cy = sysmet[SM_CYBORDER];
        break;
    }
}

/**
 * @brief How much of a window is above its menu bar or client area: the frame and
 *        the caption.
 *
 * In a dialog frame the caption's top line is white and one row into the frame
 * (US4: client 24 below the top, 5 inside the other edges); else its upper line is
 * the frame's inner line, if there is a frame.
 */
static int frame_top(int kind, BOOL caption)
{
    int fx, fy;
    frame_size(kind, &fx, &fy);
    if (!caption)
        return fy;
    if (kind == FRAME_DLG)
        return sysmet[SM_CYCAPTION] + sysmet[SM_CYDLGFRAME];
    return fy + sysmet[SM_CYCAPTION] - (fy ? sysmet[SM_CYBORDER] : 0);
}

/** @brief Works out a window's client area: WM_NCCALCSIZE. @param r the window's
 *         rectangle; changed */
void nc_calcsize(PWND w, RECT *r)
{
    int kind = frame_of(w), fx, fy;
    if (w->style & WS_MINIMIZE)
        return;
    frame_size(kind, &fx, &fy);
    r->left += fx;
    r->right -= fx;
    r->bottom -= fy;
    r->top += frame_top(kind, nc_has_caption(w));
    if (has_menu(w))
        r->top += menu_bar_height(w, r->right - r->left);
    /* a bar's outer line on the frame's, if there is one (US45 on 3.1:
       a borderless 100 x 80 child with both bars has an 83 x 63 client
       area) */
    if (w->style & WS_VSCROLL)
        r->right -= sysmet[SM_CXVSCROLL] - (fx ? sysmet[SM_CXBORDER] : 0);
    if (w->style & WS_HSCROLL)
        r->bottom -= sysmet[SM_CYHSCROLL] - (fy ? sysmet[SM_CYBORDER] : 0);
    r->bottom = max(r->bottom, r->top);
    r->right = max(r->right, r->left);
}

/**
 * @brief USER.454: the window rectangle for a client rectangle, nc_calcsize the
 *        other way round.
 *
 * With a one-line menu bar when menu is set (3.1 SDK; scroll bars not counted).
 * Calculator sizes itself with it: 259 x 230 client, WS_CAPTION | WS_SYSMENU |
 * WS_MINIMIZEBOX and a menu, 261 x 270 on 3.1. A bad RECT: left as it was; the
 * fields of one at a segment's edge that can be read are changed (3.1, US27).
 */
void WINAPI AdjustWindowRectEx(RECT FAR *rp, DWORD style, BOOL menu, DWORD exstyle)
{
    int kind = frame_kind(style & ~WS_MINIMIZE, exstyle), fx, fy;
    RECT r;
    WORD n = gp_copy(&r, rp, sizeof r) & ~1;
    frame_size(kind, &fx, &fy);
    r.left -= fx;
    r.right += fx;
    r.bottom += fy;
    r.top -= frame_top(kind, (style & WS_CAPTION) == WS_CAPTION);
    if (menu)
        r.top -= sysmet[SM_CYMENU] + sysmet[SM_CYBORDER];
    gp_copy(rp, &r, n);
}

/** @brief USER.102. */
void WINAPI AdjustWindowRect(RECT FAR *r, DWORD style, BOOL menu)
{
    AdjustWindowRectEx(r, style, menu, 0);
}

/** @brief The caption, its two black lines included, in window coordinates. */
static void caption_rect(PWND w, RECT *r)
{
    int kind = frame_of(w), fx, fy;
    frame_size(kind, &fx, &fy);
    if (kind == FRAME_DLG) {
        r->left = fx;
        r->top = 1 + sysmet[SM_CYDLGFRAME] - sysmet[SM_CYBORDER];
    } else {
        r->left = fx ? fx - sysmet[SM_CXBORDER] : 0;
        r->top = fy ? fy - sysmet[SM_CYBORDER] : 0;
    }
    r->right = w->rcWindow.right - w->rcWindow.left - r->left;
    r->bottom = r->top + sysmet[SM_CYCAPTION];
}

/** @brief The system-menu box, in window coordinates. */
void sysbox_rect(PWND w, RECT *r)
{
    caption_rect(w, r);
    r->left++;
    r->top++;
    r->right = r->left + sysmet[SM_CXSIZE];
    r->bottom--;
}

/** @brief A caption button, its black line included, in window coordinates.
 *         @param hit HTMINBUTTON or HTMAXBUTTON @return whether the window has it;
 *         where it would be if not */
static BOOL button_rect(PWND w, int hit, RECT *r)
{
    const int cx = sysmet[SM_CXSIZE] + 1;
    caption_rect(w, r);
    r->right--;
    if (hit == HTMINBUTTON && (w->style & WS_MAXIMIZEBOX))
        r->right -= cx;
    r->left = r->right - cx;
    r->top++;
    r->bottom--;
    return (w->style & (hit == HTMAXBUTTON ? WS_MAXIMIZEBOX : WS_MINIMIZEBOX)) != 0;
}

/* ---- drawing ---- */

/** @brief One of the frame's bitmaps, for the MDI controls in a frame's menu bar
 *         too (mdi.c and menu.c). @param which FB_, 1 more for a pressed button */
HBITMAP frame_bitmap(int which)
{
    static const WORD ids[FB_COUNT] = {
        OBM_CLOSE, OBM_RESTORE, OBM_RESTORED, OBM_REDUCE, OBM_REDUCED, OBM_ZOOM, OBM_ZOOMD
    };
    static HBITMAP bm[FB_COUNT];
    if (!bm[which])
        bm[which] = LoadBitmap(0, MAKEINTRESOURCE(ids[which]));
    return bm[which];
}

/** @brief Copies a bitmap, from column sx of it, into a rectangle. */
static void blt_bitmap(HDC hdc, HBITMAP bm, const RECT *r, int sx)
{
    HBITMAP old = SelectObject(hdcMem, bm);
    BitBlt(hdc, r->left, r->top, r->right - r->left, r->bottom - r->top, hdcMem, sx, 0, SRCCOPY);
    SelectObject(hdcMem, old);
}

/** @brief Fills a rectangle with the DC's brush. */
static void pat(HDC hdc, int x, int y, int cx, int cy)
{
    PatBlt(hdc, x, y, cx, cy, PATCOPY);
}

/** @brief Fills a rectangle with one of USER's colours. */
static void fill(HDC hdc, int x, int y, int cx, int cy, int color)
{
    HBRUSH old = SelectObject(hdc, sysbrush[color]);
    pat(hdc, x, y, cx, cy);
    SelectObject(hdc, old);
}

/** @brief Draws a rectangle's four edges, a pixel wide, with the DC's brush. */
static void outline(HDC hdc, int x, int y, int cx, int cy)
{
    pat(hdc, x, y, cx, 1);
    pat(hdc, x, y + cy - 1, cx, 1);
    pat(hdc, x, y, 1, cy);
    pat(hdc, x + cx - 1, y, 1, cy);
}

/** @brief Draws a caption button's bitmap: pressed while it is held down. */
static void draw_button(HDC hdc, PWND w, int hit, const RECT *r)
{
    int b = hit == HTMINBUTTON ? FB_REDUCE : (w->style & WS_MAXIMIZE) ? FB_RESTORE : FB_ZOOM;
    if (btn_down && btn_hit == hit && HW(w) == btn_hwnd)
        b++;
    blt_bitmap(hdc, frame_bitmap(b), r, 0);
}

/** @brief Draws the lines round a caption: black; white above and at the ends in a
 *         dialog frame (US4). */
static void draw_caption_lines(HDC hdc, const RECT *r, BOOL dlg)
{
    int cx = r->right - r->left, cy = r->bottom - r->top;
    int edge = dlg ? COLOR_WINDOW : COLOR_WINDOWFRAME;
    fill(hdc, r->left, r->top, cx, 1, edge);
    fill(hdc, r->left, r->top, 1, cy, edge);
    fill(hdc, r->right - 1, r->top, 1, cy, edge);
    fill(hdc, r->left + dlg, r->bottom - 1, cx - 2 * dlg, 1, COLOR_WINDOWFRAME);
}

/** @brief Draws a window's title. @param t the caption between its buttons */
static void draw_title(HDC hdc, PWND w, const RECT *t, BOOL active)
{
    char title[128];
    HFONT old;
    COLORREF c;
    int n, x, mode;
    if (cap_hwnd && cap_hwnd == HW(w)) {
        lstr_cpyn(title, cap_text, sizeof title);
        cap_hwnd = 0;
    } else
        def_gettext(w, sizeof title, title);
    if (!title[0])
        return;
    n = lstr_len(title);
    old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    mode = SetBkMode(hdc, TRANSPARENT);
    c = SetTextColor(hdc, syscolor[active ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT]);
    x = t->left + (t->right - t->left - (int)LOWORD(GetTextExtent(hdc, title, n))) / 2;
    /* a title too long for the caption starts a pixel in (3.1, US43's
       window B: its first letter one pixel right of w16's) */
    if (x < t->left)
        x = t->left + 1;
    SaveDC(hdc);
    IntersectClipRect(hdc, t->left, t->top, t->right, t->bottom);
    TextOut(hdc, x, t->top + (t->bottom - t->top - cySysChar) / 2, title, n);
    RestoreDC(hdc, -1);
    SetTextColor(hdc, c);
    SetBkMode(hdc, mode);
    SelectObject(hdc, old);
}

/** @brief Draws a window's caption. */
static void draw_caption(HDC hdc, PWND w, BOOL active)
{
    BOOL dlg = frame_of(w) == FRAME_DLG;
    RECT r, t, b;
    caption_rect(w, &r);
    draw_caption_lines(hdc, &r, dlg);
    t = r;
    InflateRect(&t, -1, -1);
    if (w->style & WS_SYSMENU) {
        sysbox_rect(w, &b);
        blt_bitmap(hdc, frame_bitmap(FB_CLOSE), &b, (w->style & WS_CHILD) ? sysmet[SM_CXSIZE] : 0);
        if (HW(w) == hwndSysMenuOpen)
            InvertRect(hdc, &b);
        /* in a dialog frame the white top line runs over it (US4) */
        fill(hdc, b.right, r.top + dlg, 1, r.bottom - r.top - dlg, COLOR_WINDOWFRAME);
        t.left = b.right + 1;
    }
    if (button_rect(w, HTMAXBUTTON, &b)) {
        draw_button(hdc, w, HTMAXBUTTON, &b);
        t.right = b.left;
    }
    if (button_rect(w, HTMINBUTTON, &b)) {
        draw_button(hdc, w, HTMINBUTTON, &b);
        t.right = b.left;
    }
    fill(hdc, t.left, t.top, t.right - t.left, t.bottom - t.top,
         active ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION);
    draw_title(hdc, w, &t, active);
}

/** @brief Draws the inside of a sizing frame: its colour, the inner black line, and
 *         the notches at the sizing corners. @param cx, cy the window's size */
static void draw_thick(HDC hdc, int cx, int cy, BOOL active)
{
    int fx = sysmet[SM_CXFRAME], fy = sysmet[SM_CYFRAME];
    int n = sysmet[SM_CXSIZE] + fx, m = sysmet[SM_CYSIZE] + fy;     /* a notch's distance */
    SelectObject(hdc, sysbrush[active ? COLOR_ACTIVEBORDER : COLOR_INACTIVEBORDER]);
    pat(hdc, 1, 1, cx - 2, fy - 2);
    pat(hdc, 1, cy - fy + 1, cx - 2, fy - 2);
    pat(hdc, 1, 1, fx - 2, cy - 2);
    pat(hdc, cx - fx + 1, 1, fx - 2, cy - 2);
    SelectObject(hdc, sysbrush[COLOR_WINDOWFRAME]);
    outline(hdc, fx - 1, fy - 1, cx - 2 * fx + 2, cy - 2 * fy + 2);
    pat(hdc, n, 1, 1, fy - 1);
    pat(hdc, cx - n - 1, 1, 1, fy - 1);
    pat(hdc, n, cy - fy, 1, fy - 1);
    pat(hdc, cx - n - 1, cy - fy, 1, fy - 1);
    pat(hdc, 1, m, fx - 1, 1);
    pat(hdc, cx - fx, m, fx - 1, 1);
    pat(hdc, 1, cy - m - 1, fx - 1, 1);
    pat(hdc, cx - fx, cy - m - 1, fx - 1, 1);
}

/** @brief Draws the inside of a dialog frame (US4, a message box): the active
 *         caption's colour (UNVERIFIED for an inactive one), 3 rows at the top, 4
 *         pixels elsewhere. @param cx, cy the window's size */
static void draw_dlgframe(HDC hdc, int cx, int cy, BOOL active)
{
    int d = sysmet[SM_CXDLGFRAME];
    SelectObject(hdc, sysbrush[active ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION]);
    pat(hdc, 1, 1, cx - 2, d - 1);
    pat(hdc, 1, cy - 1 - d, cx - 2, d);
    pat(hdc, 1, 1, d, cy - 2);
    pat(hdc, cx - 1 - d, 1, d, cy - 2);
}

/** @brief Draws a window's frame, without its caption. */
static void draw_frame(HDC hdc, PWND w, BOOL active)
{
    int kind = frame_of(w), fx, fy;
    int cx = w->rcWindow.right - w->rcWindow.left, cy = w->rcWindow.bottom - w->rcWindow.top;
    HBRUSH old;
    frame_size(kind, &fx, &fy);
    if (!fx && !fy)
        return;
    old = SelectObject(hdc, sysbrush[COLOR_WINDOWFRAME]);
    outline(hdc, 0, 0, cx, cy);
    if (fx > 1 && kind == FRAME_THICK)
        draw_thick(hdc, cx, cy, active);
    else if (fx > 1)
        draw_dlgframe(hdc, cx, cy, active);
    SelectObject(hdc, old);
}

/** @brief Leaves a window's client area alone. @param cr receives it, in window
 *         coordinates */
static void keep_client(HDC hdc, PWND w, RECT *cr)
{
    *cr = w->rcClient;
    OffsetRect(cr, -w->rcWindow.left, -w->rcWindow.top);
    ExcludeClipRect(hdc, cr->left, cr->top, cr->right, cr->bottom);
}

/** @brief Draws the frame, caption, menu bar and scroll bars. @param hdc a DC whose
 *         origin is the window's top left (also the Alt+Tab switch window's drawing
 *         of a window that is not on top: switch.c) */
void nc_draw(HDC hdc, PWND w, BOOL active)
{
    int fx, fy, cx;
    RECT cr;
    keep_client(hdc, w, &cr);
    draw_frame(hdc, w, active);
    if (nc_has_caption(w))
        draw_caption(hdc, w, active);
    if (has_menu(w)) {
        /* as wide as the frame's inside, over the vertical scroll bar too
           (US4) */
        frame_size(frame_of(w), &fx, &fy);
        cx = w->rcWindow.right - w->rcWindow.left - 2 * fx;
        menu_draw_bar(hdc, w, cr.left, cr.top - menu_bar_height(w, cx), cx);
    }
    if (w->style & (WS_VSCROLL | WS_HSCROLL))
        nc_draw_scrollbars(hdc, w);
}

/** @brief Whether a window has a frame on the screen. */
static BOOL frame_shows(PWND w)
{
    return w && !(w->style & WS_MINIMIZE) && is_visible(w);
}

/** @brief Paints a window's frame. @param rgn not used: all of it is */
void nc_paint(HWND h, HRGN rgn, BOOL active)
{
    PWND w = valid_wnd(h);
    HDC hdc;
    (void)rgn;
    if (!frame_shows(w))
        return;
    hdc = get_dc(h, TRUE, 0, 0);
    nc_draw(hdc, w, active);
    release_dc(h, hdc);
}

/**
 * @brief Asks a window for its caption's text with WM_GETTEXT, 79 characters at
 *        most, before it is drawn (3.1, US46 and US47: WM_NCPAINT's and
 *        WM_NCACTIVATE's caption sends it, nested in them).
 * @return FALSE if the window went away
 */
static BOOL ask_caption(HWND h)
{
    PWND w = valid_wnd(h);
    cap_hwnd = 0;
    if (w && nc_has_caption(w)) {
        cap_text[0] = 0;
        send_message(h, WM_GETTEXT, sizeof cap_text - 1, (LPARAM)(LPSTR)cap_text);
        cap_text[sizeof cap_text - 1] = 0;
        cap_hwnd = h;
    }
    return valid_wnd(h) != 0;
}

/** @brief WM_NCPAINT: the caption's text asked for, the frame painted. (Not
 *         WM_SETTEXT's caption: US46 on 3.1, DefFrameProc's new title sent no
 *         WM_GETTEXT.) */
void nc_paint_asked(HWND h)
{
    if (frame_shows(valid_wnd(h)) && ask_caption(h))
        nc_paint(h, 0, (PW(h)->flags & WF_ACTIVEFRAME) != 0);
}

/**
 * @brief WM_NCACTIVATE's painting.
 *
 * Observed on 3.1 (US41): the caption is repainted, the menu bar and a thick frame
 * of the default colours are not (Win32s's Freecell writes "Cards Left" into its
 * menu bar, which w16's whole non-client repaint wiped when a message box took the
 * activation). The frame is repainted here when its colour changes with the
 * activation (UNVERIFIED: 3.1's default colours give it none).
 */
void nc_activate_paint(HWND h, BOOL active)
{
    PWND w;
    HDC hdc;
    RECT cr;
    BOOL frame;
    if (!frame_shows(valid_wnd(h)) || !ask_caption(h))
        return;
    w = PW(h);
    hdc = get_dc(h, TRUE, 0, 0);
    keep_client(hdc, w, &cr);
    if (frame_of(w) == FRAME_THICK)
        frame = syscolor[COLOR_ACTIVEBORDER] != syscolor[COLOR_INACTIVEBORDER];
    else
        frame = syscolor[COLOR_ACTIVECAPTION] != syscolor[COLOR_INACTIVECAPTION];
    if (frame)
        draw_frame(hdc, w, active);
    if (nc_has_caption(w))
        draw_caption(hdc, w, active);
    release_dc(h, hdc);
}

/* ---- hit testing ---- */

/** @brief The part of a sizing frame at a point. @param x, y it, in window
 *         coordinates @param cx, cy the window's size */
static LONG hit_thick(int x, int y, int cx, int cy)
{
    int fx = sysmet[SM_CXFRAME], fy = sysmet[SM_CYFRAME];
    int n = sysmet[SM_CXSIZE] + fx, m = sysmet[SM_CYSIZE] + fy;     /* the corners' */
    if (y < m) {
        if (x < n)
            return HTTOPLEFT;
        if (x >= cx - n)
            return HTTOPRIGHT;
    }
    if (y >= cy - m) {
        if (x < n)
            return HTBOTTOMLEFT;
        if (x >= cx - n)
            return HTBOTTOMRIGHT;
    }
    if (x < fx)
        return HTLEFT;
    if (x >= cx - fx)
        return HTRIGHT;
    return y < fy ? HTTOP : HTBOTTOM;
}

/** @brief The part of a caption at a column of the window. */
static LONG hit_caption(PWND w, int x)
{
    RECT b;
    sysbox_rect(w, &b);
    if ((w->style & WS_SYSMENU) && x < b.right)
        return HTSYSMENU;
    if (button_rect(w, HTMAXBUTTON, &b) && x >= b.left)
        return HTMAXBUTTON;
    if (button_rect(w, HTMINBUTTON, &b) && x >= b.left)
        return HTMINBUTTON;
    return HTCAPTION;
}

/** @brief The part of a window at a point: WM_NCHITTEST. @param pt it, on the
 *         screen */
LONG nc_hittest(PWND w, POINT pt)
{
    int kind = frame_of(w), fx, fy;
    int x = pt.x - w->rcWindow.left, y = pt.y - w->rcWindow.top;
    int cx = w->rcWindow.right - w->rcWindow.left, cy = w->rcWindow.bottom - w->rcWindow.top;
    RECT c;
    if (!PtInRect(&w->rcWindow, pt))
        return HTNOWHERE;
    if (w->style & WS_MINIMIZE)
        return HTCAPTION;
    if (PtInRect(&w->rcClient, pt))
        return HTCLIENT;
    frame_size(kind, &fx, &fy);
    if (x < fx || y < fy || x >= cx - fx || y >= cy - fy)
        return kind == FRAME_THICK ? hit_thick(x, y, cx, cy) : HTBORDER;
    if (nc_has_caption(w)) {
        caption_rect(w, &c);
        if (y < c.bottom)
            return hit_caption(w, x);
    }
    if (has_menu(w) && pt.y < w->rcClient.top)
        return HTMENU;
    if ((w->style & WS_VSCROLL) && pt.x >= w->rcClient.right)
        return HTVSCROLL;
    if ((w->style & WS_HSCROLL) && pt.y >= w->rcClient.bottom)
        return HTHSCROLL;
    return HTBORDER;
}

/* ---- the caption's buttons ---- */

/** @brief Draws a caption button again as it is now. */
static void redraw_button(HWND h, int hit)
{
    PWND w = valid_wnd(h);
    HDC hdc;
    RECT b;
    if (!frame_shows(w) || !nc_has_caption(w) || (hdc = GetWindowDC(h)) == 0)
        return;
    button_rect(w, hit, &b);
    draw_button(hdc, w, hit, &b);
    ReleaseDC(h, hdc);
}

/**
 * @brief Follows the mouse while a caption button is held.
 *
 * Anything else queued: painting and the rest dispatched, keys dropped while the
 * button is held (a timer's message stayed queued, WaitMessage came straight back
 * and the loop took the whole processor: USER audit, H14).
 * @param b  the button, on the screen
 * @param pt receives where the mouse was released
 * @return TRUE if it was released on the button; FALSE too when the capture was
 *         taken away or the window went
 */
static BOOL button_loop(HWND h, int hit, const RECT *b, POINT *pt)
{
    BOOL in;
    MSG m;
    while (valid_wnd(h)) {
        if (!PeekMessage(&m, 0, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {
            if (!PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
                if (GetCapture() != h)
                    return FALSE;
                WaitMessage();
            } else if (m.message == WM_QUIT) {
                PostQuitMessage(m.wParam);
                return FALSE;
            } else if (m.message < WM_KEYFIRST || m.message > WM_KEYLAST)
                DispatchMessage(&m);
            continue;
        }
        if (m.message == WM_MOUSEMOVE || m.message == WM_LBUTTONUP) {
            in = PtInRect(b, m.pt);
            if (in != btn_down) {
                btn_down = in;
                redraw_button(h, hit);
            }
        }
        if (m.message == WM_LBUTTONUP) {
            *pt = m.pt;
            return btn_down;
        }
    }
    return FALSE;
}

/**
 * @brief The minimize or maximize (restore) button pressed.
 *
 * Drawn pressed while the pointer is on it, raised when it leaves, the command sent
 * on a release on it, nothing on a release elsewhere (3.1, US26: SC_MAXIMIZE came
 * after the release; a release off the minimize button sent nothing; the "D"
 * bitmaps while held).
 * @param hit HTMINBUTTON or HTMAXBUTTON
 */
void nc_track_button(HWND h, int hit)
{
    PWND w = valid_wnd(h);
    WPARAM cmd;
    BOOL chosen;
    POINT pt;
    RECT b;
    if (!w)
        return;
    button_rect(w, hit, &b);
    OffsetRect(&b, w->rcWindow.left, w->rcWindow.top);
    btn_hwnd = h;
    btn_hit = hit;
    btn_down = TRUE;
    redraw_button(h, hit);
    SetCapture(h);
    chosen = button_loop(h, hit, &b, &pt);
    btn_down = FALSE;
    btn_hwnd = 0;
    if (GetCapture() == h)
        ReleaseCapture();
    redraw_button(h, hit);
    if (!chosen || !(w = valid_wnd(h)))
        return;
    cmd = hit == HTMINBUTTON ? SC_MINIMIZE : (w->style & WS_MAXIMIZE) ? SC_RESTORE : SC_MAXIMIZE;
    send_message(h, WM_SYSCOMMAND, cmd, MAKELONG(pt.x, pt.y));
}
