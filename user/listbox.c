/**
 * @file listbox.c
 * @brief The LISTBOX class (and COMBOLBOX, a combo box's list).
 *
 * The state is a block in USER's local heap, its handle in the window's
 * first extra word (Windows 3.1's class has 2 extra bytes: US2); the items
 * are another block of LBITEMs, strings blocks of their own, both in the
 * object heap (uheap.c: 3.1's list box strings cost DGROUP nothing, US15),
 * reached through item() and STR() each time.
 * Items are drawn in the window's font one line apart, the text 2 pixels
 * from the left (UNVERIFIED: US4 to compare), selected items in the
 * Highlight colours, the caret item with a dotted focus rectangle.
 *
 * Probe US32 (tests/apps/us32.c; boot-test case lbclip) measured on 3.1:
 * - the height (without LBS_NOINTEGRALHEIGHT or LBS_OWNERDRAWVARIABLE):
 *   the window, H high, is made floor(H / item height) items + 2 high,
 *   whatever its border (none, WS_BORDER, WS_DLGFRAME: the client area is
 *   then smaller), 0 items too; when made (the item height then the
 *   system font's, or WM_MEASUREITEM's) and whenever it is sized, from the
 *   new height. WM_SETFONT changes the item height but not the window
 *   (a dialog's list box is sized again after: dlg.c). Made, every list
 *   box is a pixel bigger each side than asked, border or not;
 * - the vertical scroll bar's range is always 0-100 (hidden too): the
 *   position is top * 100 / max rounded, max the last top that shows the
 *   last item whole; SB_THUMBPOSITION/THUMBTRACK n goes to
 *   n * (max + 1) / 100 rounded; a page is the whole items shown less one;
 *   LB_SETTOPINDEX stops at max;
 * - a click on the item the bottom edge cuts selects it without
 *   scrolling; LB_SETCURSEL and the keys scroll it into view;
 * - the focus rectangle (the caret) is not drawn on a hidden box nor
 *   before its first paint (caret_on);
 * - how it draws (probe US33, case lbdraw): only what changes, the caret
 *   taken away and put back around each change, scrolls by moving the
 *   pixels ("drawing" below);
 * - LBS_OWNERDRAWVARIABLE: WM_MEASUREITEM for each item as it is added
 *   (itemHeight the font's height), each item its own height; scrolling,
 *   the range and the clicks by those heights.
 */
#include "user.h"

/** To the owner before a press is dealt with: the item and the point (Schulman
 *  ch. 7). */
#define WM_LBTRACKPOINT 0x0131
/** To the owner when a press turns into a drag, and the extended style that
 *  asks for it (Schulman: WES_NOTIFYDRAG; Wine: WS_EX_DRAGDETECT). */
#define WM_BEGINDRAG    0x022C
#define WES_NOTIFYDRAG  2
/** The most bytes the items' block may have: its size is a WORD. */
#define ITEMS_MAX       0xFF00UL
/** The first items' block, in items; it doubles. */
#define FIRST_ALLOC     16
/** A column's width without LB_SETCOLUMNWIDTH, in average characters. */
#define DEF_COLUMN      15
/** The space left of an item's text. */
#define TEXT_LEFT       2
/** Owner-drawn, of either kind. */
#define LBS_OWNERDRAW   (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE)
/** lb->track: the button held since a press on an item; its release being
 *  told to the owner. */
#define TRACK_HELD      1
#define TRACK_TOLD      2
/** The timer that scrolls a list while the pointer is held above or below it,
 *  and its period in ms (3.1: each tick of the clock). */
#define SCROLL_TIMER    2
#define SCROLL_PERIOD   50
/** The key state's bit for a key that is down. */
#define KEY_DOWN        0x8000

void sb_show_disabled(HWND hwnd, int bar);      /* scroll.c */
void sb_range_quiet(HWND hwnd, int bar, int min, int max, int pos);
LRESULT lb_dir(HWND lb, UINT attr, LPCSTR spec);        /* dirlist.c */
BOOL WINAPI U_DRAGDETECT(HWND h, POINT __far *lp);      /* drag.c */
UINT WINAPI U_BEAR11(HWND, UINT, UINT, TIMERPROC);      /* timer.c: SetSystemTimer */
BOOL WINAPI U_BEAR182(HWND, UINT);                      /* KillSystemTimer */

/** An item. */
typedef struct LBITEM {
    WORD  text;                 /* local string (0 for no-string owner-draw) */
    DWORD data;
    WORD  sel;
    WORD  ht;                   /* LBS_OWNERDRAWVARIABLE: its height */
} LBITEM;
typedef LBITEM __far *PLBITEM;
/** An item's text; good until the next allocation in the object heap. */
#define STR(t)  ((LPCSTR)UH_PTR(&uhObj, (t)))

/** A list box's state. */
typedef struct LB {
    WORD   items;               /* local block of LBITEMs */
    int    count, alloc;
    int    top, cur, caret;
    int    itemh;
    HFONT  font;
    WORD   focus;
    WORD   anchor;
    HWND   owner;               /* parent, or the combo box */
    WORD   nredraw;             /* WM_SETREDRAW FALSE: no drawing */
    int    colw;                /* LBS_MULTICOLUMN: a column's width */
    DWORD  bars;                /* WS_VSCROLL/WS_HSCROLL it was made with */
    int    hext;                /* LB_SETHORIZONTALEXTENT */
    BYTE   sizing;              /* integral() resizing it */
    BYTE   caretOn;             /* the focus rectangle is drawn (caret_on) */
    BYTE   painted;             /* WM_PAINT seen */
    BYTE   latesize;            /* sized again by the dialog manager: 1 a
                                   WM_SIZE to post after the first paint,
                                   2 posted (late_size) */
    WORD   tabs;                /* LB_SETTABSTOPS: object-heap block of
                                   ntabs stops in pixels (0: the default) */
    int    ntabs;
    BYTE   track;               /* TRACK_: the mouse held on the list */
    BYTE   scrolling;           /* SCROLL_TIMER runs */
    int    before;              /* cur before the press (a combo box's list) */
} LB;
typedef LB __near *PLB;

/** @brief A list box's state, or NULL. */
static PLB lb_of(HWND h)
{
    return (PLB)GetWindowWord(h, 0);
}

/** @brief Item i; good until the next allocation in the object heap. */
static PLBITEM item(PLB lb, int i)
{
    return (PLBITEM)UH_PTR(&uhObj, lb->items + i * sizeof(LBITEM));
}

/** @brief Whether there is an item i. */
static BOOL has_item(PLB lb, int i)
{
    return i >= 0 && i < lb->count;
}

/** @brief Whether a list box is still there, after a message that may have
 *         destroyed it. */
static BOOL alive(HWND h, PLB lb)
{
    return valid_wnd(h) && lb_of(h) == lb;
}

/** @brief Whether a key is down. */
static BOOL key(int vk)
{
    return (GetKeyState(vk) & KEY_DOWN) != 0;
}

/** @brief A list box's style. */
static DWORD lbstyle(HWND h)
{
    return GetWindowLong(h, GWL_STYLE);
}

/** @brief Whether more than one item can be selected. */
static BOOL multi(HWND h)
{
    return (lbstyle(h) & (LBS_MULTIPLESEL | LBS_EXTENDEDSEL)) != 0;
}

/** @brief Whether the items have texts. */
static BOOL hasstrings(HWND h)
{
    DWORD s = lbstyle(h);
    return !(s & LBS_OWNERDRAW) || (s & LBS_HASSTRINGS);
}

/** @brief Whether a box is owner-drawn. */
static BOOL ownerdraw(HWND h)
{
    return (lbstyle(h) & LBS_OWNERDRAW) != 0;
}

/** @brief Whether a box draws now: visible, and its redraw not turned off. */
static BOOL lb_shown(HWND h)
{
    PLB lb = lb_of(h);
    return IsWindowVisible(h) && !(lb && lb->nredraw);
}

/* ---- where items are ---- */

/** @brief The client area's height. */
static int client_h(HWND h)
{
    RECT r;
    GetClientRect(h, &r);
    return r.bottom;
}

/**
 * @brief Whether each item has a height of its own: LBS_OWNERDRAWVARIABLE (not
 *        with LBS_MULTICOLUMN).
 */
static BOOL varh(HWND h)
{
    return (lbstyle(h) & (LBS_OWNERDRAWVARIABLE | LBS_MULTICOLUMN)) == LBS_OWNERDRAWVARIABLE;
}

/** @brief Item i's height. */
static int item_h(HWND h, PLB lb, int i)
{
    if (varh(h) && has_item(lb, i))
        return item(lb, i)->ht;
    return lb->itemh;
}

/** @brief How many whole items show from the top one on; in columns, how many
 *         one has. */
static int visible_rows(HWND h, PLB lb)
{
    int ch = client_h(h), y = 0, n = 0;
    if (!varh(h))
        return lb->itemh ? ch / lb->itemh : 1;
    while (lb->top + n < lb->count && y + item(lb, lb->top + n)->ht <= ch)
        y += item(lb, lb->top + n++)->ht;
    return n;
}

/** @brief visible_rows, but at least 1. */
static int rows_of(HWND h, PLB lb)
{
    int n = visible_rows(h, lb);
    return max(n, 1);
}

/** @brief The last top item: the one that shows the last item whole. */
static int max_top(HWND h, PLB lb)
{
    int t, y = 0, ch;
    if (!varh(h)) {
        t = lb->count - visible_rows(h, lb);
        return max(t, 0);
    }
    ch = client_h(h);
    for (t = lb->count; t > 0 && y + item(lb, t - 1)->ht <= ch; t--)
        y += item(lb, t - 1)->ht;
    t = min(t, lb->count - 1);
    return max(t, 0);
}

/** @brief v * u / d rounded to the nearest, as MulDiv; 0 for d 0. */
static int mul_div(int v, int u, int d)
{
    long p = (long)v * u;
    if (!d)
        return 0;
    return (int)(p >= 0 ? (p + d / 2) / d : -((-p + d / 2) / d));
}

/**
 * @brief Whether a box has columns: LBS_MULTICOLUMN (File Manager's file list).
 *
 * Items run down a column, then on in the next one to the right, each column
 * colw wide (LB_SETCOLUMNWIDTH); lb->top is the first item of the leftmost
 * column shown, and a horizontal scroll bar moves by columns (3.1 SDK).
 * UNVERIFIED: the default column width (here 15 average characters).
 */
static BOOL multicol(HWND h)
{
    return (lbstyle(h) & LBS_MULTICOLUMN) != 0;
}

/** @brief A column's width. */
static int col_width(PLB lb)
{
    return lb->colw > 0 ? lb->colw : DEF_COLUMN * cxSysChar;
}

/** @brief How many whole columns show, at least 1. */
static int visible_cols(HWND h, PLB lb)
{
    RECT r;
    int n;
    GetClientRect(h, &r);
    n = r.right / col_width(lb);
    return max(n, 1);
}

/** @brief The last column that can be the leftmost. */
static int max_col(HWND h, PLB lb)
{
    int rows = rows_of(h, lb), n = (lb->count + rows - 1) / rows - visible_cols(h, lb);
    return max(n, 0);
}

/** @brief How many items after the top one can show: in columns, a column more
 *         than fit. */
static int reach(HWND h, PLB lb)
{
    return multicol(h) ? rows_of(h, lb) * (visible_cols(h, lb) + 1) : lb->count;
}

/** @brief Item i's rectangle in the client area (it may lie outside it). */
static void item_rect(HWND h, PLB lb, int i, RECT *r)
{
    int k = i - lb->top, rows, col, cw, y = 0;
    GetClientRect(h, r);
    if (multicol(h)) {
        rows = rows_of(h, lb);
        cw = col_width(lb);
        col = k >= 0 ? k / rows : -((-k + rows - 1) / rows);
        y = (k - col * rows) * lb->itemh;
        SetRect(r, col * cw, y, (col + 1) * cw, y + lb->itemh);
        return;
    }
    if (varh(h)) {
        for (k = lb->top; k < i; k++)
            y += item_h(h, lb, k);
        for (k = i; k < lb->top; k++)
            y -= item_h(h, lb, k);
    } else
        y = k * lb->itemh;
    r->top = y;
    r->bottom = y + item_h(h, lb, i);
}

/* ---- the owner ---- */

/** @brief Tells the owner. @param code an LBN_ code */
static void notify(HWND h, PLB lb, WORD code)
{
    if ((lbstyle(h) & LBS_NOTIFY) || GetParent(h) != lb->owner)
        send_message(lb->owner, WM_COMMAND, GetWindowWord(h, GWW_ID), MAKELONG(h, code));
}

/**
 * @brief Tells the owner of an owner-drawn box that item i goes: WM_DELETEITEM
 *        (3.1 SDK: at LB_DELETESTRING, LB_RESETCONTENT and its destruction;
 *        none was sent, and owners that free their items' data there leaked it:
 *        USER audit, H21).
 * @return FALSE if the list box went meanwhile
 */
static BOOL notify_delete(HWND h, PLB lb, int i)
{
    DELETEITEMSTRUCT d;
    if (!ownerdraw(h) || !has_item(lb, i))
        return TRUE;
    d.CtlType = ODT_LISTBOX;
    d.CtlID = GetWindowWord(h, GWW_ID);
    d.itemID = i;
    d.hwndItem = h;
    d.itemData = item(lb, i)->data;
    send_message(lb->owner, WM_DELETEITEM, d.CtlID, (LPARAM)(DELETEITEMSTRUCT __far *)&d);
    return alive(h, lb);
}

/** @brief Asks the owner for an item's height. @param i the item @param data
 *         its data @param ht the height offered */
static int ask_height(HWND h, PLB lb, int i, DWORD data, int ht)
{
    MEASUREITEMSTRUCT mi;
    mi.CtlType = ODT_LISTBOX;
    mi.CtlID = GetWindowWord(h, GWW_ID);
    mi.itemID = i;
    mi.itemWidth = 0;
    mi.itemHeight = ht;
    mi.itemData = data;
    send_message(lb->owner, WM_MEASUREITEM, mi.CtlID, (LPARAM)(MEASUREITEMSTRUCT __far *)&mi);
    return mi.itemHeight;
}

/** @brief Has the owner compare an item's data with item i's. @return below 0
 *         if data comes before it, 0 if they are the same */
static int ask_compare(HWND h, PLB lb, DWORD data, int i)
{
    COMPAREITEMSTRUCT ci;
    ci.CtlType = ODT_LISTBOX;
    ci.CtlID = GetWindowWord(h, GWW_ID);
    ci.hwndItem = h;
    ci.itemID1 = (UINT)-1;
    ci.itemData1 = data;
    ci.itemID2 = i;
    ci.itemData2 = item(lb, i)->data;
    return (int)send_message(lb->owner, WM_COMPAREITEM, ci.CtlID,
                             (LPARAM)(COMPAREITEMSTRUCT __far *)&ci);
}

/* ---- the scroll bars ---- */

/**
 * @brief Shows one of the box's bars, or hides it: 0-100 whatever the count,
 *        hidden too (US32).
 *
 * Hidden, its position is kept (US33: emptied at 40, 0-100 at 40; the
 * horizontal one's position is the column as a share of the last: column 1 of
 * 0-2 at 50, of 0-3 at 33).
 * @param bar SB_VERT or SB_HORZ
 * @param pos what is shown first
 * @param max the last that can be; 0: nothing to scroll
 */
static void set_bar(HWND h, int bar, int pos, int max)
{
    int was;
    if (max) {
        SetScrollRange(h, bar, 0, 100, FALSE);
        SetScrollPos(h, bar, mul_div(min(pos, max), 100, max), TRUE);
    } else if (lbstyle(h) & LBS_DISABLENOSCROLL)
        sb_show_disabled(h, bar);
    else {
        was = GetScrollPos(h, bar);
        SetScrollRange(h, bar, 0, 0, FALSE);            /* hides it */
        if (valid_wnd(h))
            sb_range_quiet(h, bar, 0, 100, was);
    }
}

/**
 * @brief Brings the bars up to date.
 *
 * Not while its redraw is off (US33 rd on 3.1: 37 items added, the bar not
 * shown; WM_SETREDRAW TRUE shows it). The bars it was made with come and go as
 * needed (an empty range hides one, and takes its style away: File Manager's
 * file list, empty when made, then never showed its horizontal bar).
 */
static void update_scroll(HWND h, PLB lb)
{
    RECT c;
    int max;
    if (lb->nredraw)
        return;
    if (multicol(h)) {
        if (lb->bars & WS_HSCROLL)
            set_bar(h, SB_HORZ, lb->top / rows_of(h, lb), max_col(h, lb));
        return;
    }
    /* a single-column box's horizontal bar: LB_SETHORIZONTALEXTENT's
       width less the box's (UNVERIFIED: no horizontal scrolling yet) */
    if (lb->bars & WS_HSCROLL) {
        GetClientRect(h, &c);
        max = lb->hext - c.right;
        if (max <= 0 && (lbstyle(h) & LBS_DISABLENOSCROLL))
            sb_show_disabled(h, SB_HORZ);
        else
            SetScrollRange(h, SB_HORZ, 0, max(max, 0), TRUE);
    }
    if (!(lb->bars & WS_VSCROLL))
        return;
    max = max_top(h, lb);
    /* none when no whole item shows (US34 on 3.1: a combo box's list
       2 high, five items, has no bar; 8 high, items of 6, has one) */
    if (!varh(h) && lb->itemh > 0 && client_h(h) < lb->itemh)
        max = 0;
    set_bar(h, SB_VERT, lb->top, max);
}

/* ---- drawing (probe US33 on 3.1, owner-drawn list boxes: every
   WM_DRAWITEM recorded with its action, state, rectangle and order) ----
   3.1 draws what changes, not the whole list: the focus rectangle (the
   caret) is taken away and put back with ODA_FOCUS around each change, a
   selection change is ODA_SELECT for the items that changed and show, and
   a scroll moves the pixels (ScrollWindow) and has the items that come in
   painted at once, the caret away meanwhile. WM_PAINT draws the items of
   the update region whole (ODA_DRAWENTIRE, without ODS_FOCUS), between an
   ODA_FOCUS that takes the caret away and one that puts it back when it
   is shown. An ODA_FOCUS goes to the owner wherever the caret item is,
   shown or not (its rectangle off the client area). A list box that is
   not owner-drawn does the same with its own drawing: the item filled and
   its text, the focus rectangle an XOR. Until 2026-11-20 w16 drew every
   item shown again for any change, with ODA_DRAWENTIRE: an owner whose
   focus rectangle is an XOR (QuickTime's, US32's) showed other pixels. */

/** @brief Whether item i shows (a selection change is drawn only then): its
 *         rectangle meets the client area; in columns, the items from the top
 *         one through one column more than fit (US33: 3.1 draws the ODA_SELECT
 *         of an item in the column past the right edge, then scrolls it in). */
static BOOL shows(HWND h, PLB lb, int i)
{
    RECT r, c;
    if (!has_item(lb, i))
        return FALSE;
    if (multicol(h))
        return i >= lb->top && i < lb->top + reach(h, lb);
    GetClientRect(h, &c);
    item_rect(h, lb, i, &r);
    return IntersectRect(&r, &r, &c);
}

/** @brief Draws an item that is not owner-drawn: filled, and its text. */
static void plain_item(HWND h, PLB lb, HDC hdc, int i, RECT *r)
{
    PLBITEM it = item(lb, i);
    BOOL sel = it->sel != 0;
    const int __far *tabs;
    LPCSTR s;
    FillRect(hdc, r, sysbrush[sel ? COLOR_HIGHLIGHT : COLOR_WINDOW]);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, syscolor[sel ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT]);
    if (!it->text)
        return;
    s = STR(it->text);
    /* LBS_USETABSTOPS: the stops counted from the item's left edge, the
       text 2 pixels in (US33 tab: a stop of 20 units in the system
       font, 40 pixels, puts the next word at 40) */
    if (lbstyle(h) & LBS_USETABSTOPS) {
        tabs = lb->tabs ? (const int __far *)UH_PTR(&uhObj, lb->tabs) : NULL;
        TabbedTextOut(hdc, r->left + TEXT_LEFT, r->top, s, lstr_len(s), lb->ntabs,
                      (int __far *)tabs, r->left);
    } else
        TextOut(hdc, r->left + TEXT_LEFT, r->top, s, lstr_len(s));
}

/** @brief Has the owner draw an item. @param r where @param action, state
 *         WM_DRAWITEM's */
static void owner_item(HWND h, PLB lb, HDC hdc, int i, const RECT *r, UINT action, UINT state)
{
    DRAWITEMSTRUCT di;
    di.CtlType = ODT_LISTBOX;
    di.CtlID = GetWindowWord(h, GWW_ID);
    di.itemID = i;
    di.itemAction = action;
    di.itemState = state;
    di.hwndItem = h;
    di.hDC = hdc;
    di.rcItem = *r;
    di.itemData = i >= 0 ? item(lb, i)->data : 0;
    send_message(lb->owner, WM_DRAWITEM, di.CtlID, (LPARAM)(DRAWITEMSTRUCT __far *)&di);
}

/**
 * @brief Draws the focus rectangle, or takes it away: it inverts.
 *
 * Black and white: the dots invert the item and the rest is left (3.1: the Task
 * List's selected item, white on blue, has a dotted yellow and blue rectangle:
 * boot-test case taskman; on an unselected item too, US32).
 */
static void plain_focus(HDC hdc, const RECT *r)
{
    COLORREF tc = SetTextColor(hdc, RGB(0, 0, 0)), bc = SetBkColor(hdc, RGB(255, 255, 255));
    DrawFocusRect(hdc, r);
    SetTextColor(hdc, tc);
    SetBkColor(hdc, bc);
}

/**
 * @brief One WM_DRAWITEM, or its equivalent.
 * @param i      the item; one that isn't there: the empty list's focus
 *               rectangle, on the first line
 * @param action ODA_
 * @param state  ODS_ flags
 */
static void draw_one(HWND h, PLB lb, HDC hdc, int i, UINT action, UINT state)
{
    RECT r;
    if (has_item(lb, i))
        item_rect(h, lb, i, &r);
    else {
        GetClientRect(h, &r);
        r.top = 0;
        r.bottom = varh(h) ? 0 : lb->itemh;     /* (variable heights: none, US33) */
        if (multicol(h))
            r.right = col_width(lb);
        i = -1;
    }
    if (ownerdraw(h))
        owner_item(h, lb, hdc, i, &r, action, state);
    else if (action == ODA_FOCUS)
        plain_focus(hdc, &r);
    else if (i >= 0)
        plain_item(h, lb, hdc, i, &r);
}

/** @brief Item i's ODS_SELECTED, or 0. */
static UINT item_state(PLB lb, int i)
{
    return has_item(lb, i) && item(lb, i)->sel ? ODS_SELECTED : 0;
}

/**
 * @brief A DC for drawing outside WM_PAINT: the list box's own client area, its
 *        font, and the owner told (WM_CTLCOLOR) as for a paint.
 * @param old receives the font it had, for end_dc
 */
static HDC draw_dc(HWND h, PLB lb, HFONT *old)
{
    HDC hdc = ctl_dc(h);
    *old = lb->font ? SelectObject(hdc, lb->font) : 0;
    if (!ownerdraw(h))
        send_message(lb->owner, WM_CTLCOLOR, (WPARAM)hdc, MAKELONG(h, CTLCOLOR_LISTBOX));
    return hdc;
}

/** @brief Gives draw_dc's DC back. */
static void end_dc(HWND h, HDC hdc, HFONT old)
{
    if (old)
        SelectObject(hdc, old);
    ReleaseDC(h, hdc);
}

/**
 * @brief Whether the caret's item lies in what is waiting to be painted: its paint
 *        will show the caret.
 *
 * US33 on 3.1: LB_SETSEL of a multiple-selection box moves the caret to the item
 * it invalidates, and only that item's WM_PAINT draws the caret there.
 */
static BOOL caret_pending(HWND h, PLB lb)
{
    RECT r;
    BOOL in;
    HRGN u;
    if (!GetUpdateRect(h, &r, FALSE) || (u = CreateRectRgn(0, 0, 0, 0)) == 0)
        return FALSE;
    GetUpdateRgn(h, u, FALSE);
    item_rect(h, lb, lb->caret, &r);
    /* (the regions' intersection: RectInRegion counts a rectangle that
       only touches the region's edge) */
    SetRectRgn(hrgnTmp2, r.left, r.top, r.right, r.bottom);
    in = CombineRgn(u, u, hrgnTmp2, RGN_AND) > NULLREGION;
    DeleteObject(u);
    return in;
}

/** @brief Draws the caret on its item, or takes it away. */
static void caret_draw(HWND h, PLB lb, BOOL on)
{
    HFONT old;
    HDC hdc;
    UINT state;
    if (caret_pending(h, lb))
        return;
    hdc = draw_dc(h, lb, &old);
    state = lb->count ? item_state(lb, lb->caret) : ODS_SELECTED;
    draw_one(h, lb, hdc, lb->caret, ODA_FOCUS, state | (on ? ODS_FOCUS : 0));
    end_dc(h, hdc, old);
}

/**
 * @brief Shows the caret: only with the focus and while the box is visible (a box
 *        given the focus while hidden, as a dialog's first one is, shows no
 *        caret until it next gets the focus: US32, US33).
 */
static void caret_on(HWND h, PLB lb)
{
    if (!alive(h, lb) || !lb->focus || lb->caretOn || !lb_shown(h))
        return;
    lb->caretOn = 1;
    caret_draw(h, lb, TRUE);
}

/**
 * @brief Takes the caret away. Not drawn while hidden: a dialog destroyed with its
 *        list box focused draws nothing (US32).
 */
static void caret_off(HWND h, PLB lb)
{
    if (!alive(h, lb) || !lb->caretOn)
        return;
    lb->caretOn = 0;
    if (lb_shown(h))
        caret_draw(h, lb, FALSE);
}

/**
 * @brief Moves the caret to item i: away from the old one, shown on the new one.
 */
static void caret_move(HWND h, PLB lb, int i)
{
    caret_off(h, lb);
    lb->caret = i;
    caret_on(h, lb);
}

/** @brief Draws item i's selection as it now is (ODA_SELECT), if it shows. */
static void sel_draw(HWND h, PLB lb, int i)
{
    HFONT old;
    HDC hdc;
    if (!shows(h, lb, i) || !lb_shown(h))
        return;
    hdc = draw_dc(h, lb, &old);
    draw_one(h, lb, hdc, i, ODA_SELECT, item_state(lb, i) |
             (lb->caretOn && i == lb->caret ? ODS_FOCUS : 0));
    end_dc(h, hdc, old);
}

/** @brief Selects item i, or not; draws it if that changes. @param always TRUE
 *         to draw it anyway */
static void set_sel(HWND h, PLB lb, int i, BOOL on, BOOL always)
{
    PLBITEM it;
    if (!has_item(lb, i))
        return;
    it = item(lb, i);
    if ((it->sel != 0) == (on != 0) && !always)
        return;
    it->sel = on != 0;
    sel_draw(h, lb, i);
}

/** @brief Whether item k is one of those from a to b, whichever comes first. */
static BOOL between(int k, int a, int b)
{
    return (k >= a && k <= b) || (k <= a && k >= b);
}

/** @brief Selects the items from the anchor to i, and no others. */
static void sel_range(HWND h, PLB lb, int i)
{
    int a = lb->anchor, k;
    for (k = 0; k < lb->count; k++)
        set_sel(h, lb, k, between(k, a, i), FALSE);
}

/** @brief Unselects every item but one. @param i it, -1 for all */
static void sel_none(HWND h, PLB lb, int i)
{
    int k;
    for (k = 0; k < lb->count; k++)
        if (k != i)
            set_sel(h, lb, k, FALSE, FALSE);
}

/** @brief Moves a single-selection box's selection to item i. @param i -1 for
 *         none */
static void sel_move(HWND h, PLB lb, int i)
{
    if (lb->cur != i)
        set_sel(h, lb, lb->cur, FALSE, FALSE);
    set_sel(h, lb, i, TRUE, FALSE);
    lb->cur = i;
}

/** @brief Has item i painted. */
static void invalidate_item(HWND h, PLB lb, int i, BOOL erase)
{
    RECT r;
    if (lb->nredraw)
        return;
    item_rect(h, lb, i, &r);
    InvalidateRect(h, &r, erase);
}

/**
 * @brief Fills the background where no item is.
 *
 * The items' own area is theirs to draw, erased only by WM_ERASEBKGND (US33 on
 * 3.1, a caret item painted again without erasing keeps its pixels where the
 * owner draws nothing).
 * @param c the client area
 */
static void paint_rest(HWND h, PLB lb, HDC hdc, const RECT *c)
{
    HRGN bg = CreateRectRgnIndirect(c);
    int i, last = min(lb->count, lb->top + reach(h, lb));
    RECT r;
    if (!bg)
        return;
    for (i = lb->top; i < last; i++) {
        item_rect(h, lb, i, &r);
        if (!multicol(h) && r.top >= c->bottom)
            break;
        SetRectRgn(hrgnTmp2, r.left, r.top, r.right, r.bottom);
        CombineRgn(bg, bg, hrgnTmp2, RGN_DIFF);
    }
    FillRgn(hdc, bg, sysbrush[COLOR_WINDOW]);
    DeleteObject(bg);
}

/** @brief WM_PAINT ("drawing" above). @param upd what is to be painted */
static void paint(HWND h, PLB lb, HDC hdc, RECT *upd)
{
    HFONT old = lb->font ? SelectObject(hdc, lb->font) : 0;
    int i, last, mode;
    COLORREF tc, bc;
    RECT c, r, part;
    GetClientRect(h, &c);
    send_message(lb->owner, WM_CTLCOLOR, (WPARAM)hdc, MAKELONG(h, CTLCOLOR_LISTBOX));
    paint_rest(h, lb, hdc, &c);
    tc = GetTextColor(hdc);
    bc = GetBkColor(hdc);
    mode = GetBkMode(hdc);
    if (lb->caretOn)
        draw_one(h, lb, hdc, lb->caret, ODA_FOCUS, item_state(lb, lb->caret));
    /* the items whose rectangles meet the update region */
    if (!alive(h, lb))
        return;
    IntersectRect(&part, upd, &c);
    for (i = lb->top, last = lb->top + reach(h, lb); i < last && i < lb->count; i++) {
        item_rect(h, lb, i, &r);
        if (!multicol(h) && r.top >= c.bottom)
            break;
        if (IntersectRect(&r, &r, &part))
            draw_one(h, lb, hdc, i, ODA_DRAWENTIRE, item_state(lb, i));
        if (!alive(h, lb))
            return;
    }
    if (lb->caretOn) {
        /* the DC's colours and background mode as they were before the
           items (US33 on 3.1: the last ODA_FOCUS of a paint finds OPAQUE
           whatever the owner left; its XOR then undoes the next one) */
        SetTextColor(hdc, tc);
        SetBkColor(hdc, bc);
        SetBkMode(hdc, mode);
        draw_one(h, lb, hdc, lb->caret, ODA_FOCUS, item_state(lb, lb->caret) | ODS_FOCUS);
    }
    if (old)
        SelectObject(hdc, old);
}

/** @brief Has the box painted, unless its redraw is off. */
static void redraw(HWND h)
{
    PLB lb = lb_of(h);
    if (lb && lb->nredraw)
        return;
    InvalidateRect(h, NULL, FALSE);
}

/** @brief Moves the client area's pixels, as ScrollWindow: what comes in is
 *         invalidated, and what was waiting to be painted moves with them. The
 *         whole client area is, when the box is not wholly visible. */
static void scroll_bits(HWND h, int dx, int dy)
{
    HDC hdc = ctl_dc(h);
    HRGN upd, old;
    BOOL whole;
    RECT c, b;
    int had;
    GetClientRect(h, &c);
    whole = GetClipBox(hdc, &b) == SIMPLEREGION && EqualRect(&b, &c);
    if (!whole || iabs(dx) >= c.right || iabs(dy) >= c.bottom) {
        ReleaseDC(h, hdc);
        InvalidateRect(h, NULL, TRUE);
        return;
    }
    upd = CreateRectRgn(0, 0, 0, 0);
    old = CreateRectRgn(0, 0, 0, 0);
    had = GetUpdateRgn(h, old, FALSE);
    ScrollDC(hdc, dx, dy, &c, &c, upd, NULL);
    ReleaseDC(h, hdc);
    if (had != NULLREGION && had != ERROR) {
        OffsetRgn(old, dx, dy);
        CombineRgn(upd, upd, old, RGN_OR);
    }
    InvalidateRgn(h, upd, TRUE);
    DeleteObject(upd);
    DeleteObject(old);
}

/**
 * @brief Makes item t the top one: the pixels scrolled and what comes in
 *        painted at once.
 *
 * One item of variable height at a time is scrolled, more are painted whole
 * (US33). The caller has taken the caret away.
 */
static void scroll_to(HWND h, PLB lb, int t)
{
    int old = lb->top, dx = 0, dy = 0;
    BOOL whole = FALSE;
    if (t == old)
        return;
    if (multicol(h))
        dx = (old - t) / rows_of(h, lb) * col_width(lb);
    else if (!varh(h))
        dy = (old - t) * lb->itemh;
    else if (t == old + 1)
        dy = -item_h(h, lb, old);
    else if (t == old - 1)
        dy = item_h(h, lb, t);
    else
        whole = TRUE;
    lb->top = t;
    update_scroll(h, lb);
    if (lb_shown(h)) {
        if (whole)
            InvalidateRect(h, NULL, TRUE);
        else
            scroll_bits(h, dx, dy);
    }
    if (alive(h, lb))
        UpdateWindow(h);
}

/* ---- adding and removing ---- */

/** @brief Makes room for one more item. @return FALSE if there is none: as many
 *         as fit, then LB_ERRSPACE (the block's size is a WORD: doubled past
 *         6,500 items it wrapped and the block shrank; USER audit, C7) */
static BOOL make_room(PLB lb)
{
    DWORD n = lb->alloc ? (DWORD)lb->alloc * 2 : FIRST_ALLOC;
    WORD blk;
    if (lb->count < lb->alloc)
        return TRUE;
    n = min(n, ITEMS_MAX / sizeof(LBITEM));
    if (n <= (DWORD)lb->count)
        return FALSE;
    blk = uh_realloc(&uhObj, lb->items, (WORD)(n * sizeof(LBITEM)));
    if (!blk)
        return FALSE;
    lb->items = blk;
    lb->alloc = (int)n;
    return TRUE;
}

/**
 * @brief Adds an item.
 * @param at where; the end for a place that isn't there
 * @param s  its text, or its data in a box without strings
 * @return its place; LB_ERRSPACE if there is no room, for the string either (it
 *         was added with no text, and LB_GETTEXT then copied from the heap's
 *         header: USER audit, sweep)
 */
static int add_item(HWND h, PLB lb, int at, LPCSTR s)
{
    BOOL strings = hasstrings(h);
    WORD text = 0;
    PLBITEM it;
    int ht;
    if (!make_room(lb))
        return LB_ERRSPACE;
    if (strings && (text = uh_strdup_in(&uhObj, s)) == 0)       /* before item(): it allocates */
        return LB_ERRSPACE;
    if (at < 0 || at > lb->count)
        at = lb->count;
    it = item(lb, at);
    fmemcpy(it + 1, it, (lb->count - at) * sizeof(LBITEM));
    lb->count++;
    it->sel = 0;
    it->data = strings ? 0 : (DWORD)s;
    it->text = text;
    it->ht = lb->itemh;
    /* a single-selection box keeps the selection's index, the item now
       there selected (US33 on 3.1: an item inserted at the selection's
       place shows selected); a multiple-selection box's flags go with
       their items */
    if (!multi(h) && lb->cur >= at && lb->cur < lb->count) {
        if (lb->cur + 1 < lb->count)
            item(lb, lb->cur + 1)->sel = 0;
        item(lb, lb->cur)->sel = 1;
    }
    if (lbstyle(h) & LBS_OWNERDRAWVARIABLE) {
        /* each item measured as it comes, the font's height offered (US32:
           3.1 asks with 16, the system font's, in a dialog of MS Sans
           Serif too) */
        ht = ask_height(h, lb, at, (DWORD)s, lb->itemh);
        if (alive(h, lb) && at < lb->count)
            item(lb, at)->ht = ht;
    }
    return at;
}

/**
 * @brief The order of a sorted list box: lstrcmpi's, except that an item that
 *        starts with '[' (LB_DIR's directories and drives) comes after every
 *        other.
 *
 * Observed on 3.1 (US42): "_x", "1a", "mixed.txt", "zzz", "[-b-]", "[..]",
 * "[aaa]", "[subdir.x]", although lstrcmpi puts "[a]" before "z" (w16 sorted the
 * bracketed names first).
 */
static int sort_cmp(LPCSTR a, LPCSTR b)
{
    BOOL ba = *a == '[', bb = *b == '[';
    if (ba != bb)
        return ba ? 1 : -1;
    return lstrcmpi(a, b);
}

/** @brief Where an item goes in a sorted box: after those equal to it. @param s
 *         its text, or its data in a box without strings */
static int sorted_pos(HWND h, PLB lb, LPCSTR s)
{
    BOOL strings = hasstrings(h);
    int lo = 0, hi = lb->count, mid, order;
    while (lo < hi) {
        mid = lo + (hi - lo) / 2;
        order = strings ? sort_cmp(s, STR(item(lb, mid)->text)) : ask_compare(h, lb, (DWORD)s, mid);
        if (order < 0)
            hi = mid;
        else
            lo = mid + 1;
        hi = min(hi, lb->count);        /* (the owner may have taken items out) */
        lo = min(lo, hi);
    }
    return lo;
}

/** @brief Takes item i out. */
static void del_item(PLB lb, int i)
{
    PLBITEM it = item(lb, i);
    uh_free(&uhObj, it->text);
    lb->count--;
    fmemcpy(it, it + 1, (lb->count - i) * sizeof(LBITEM));
    if (lb->cur == i)
        lb->cur = -1;
    else if (lb->cur > i)
        lb->cur--;
}

/** @brief Takes all items out, from the last. @return FALSE if the box went
 *         meanwhile */
static BOOL del_all(HWND h, PLB lb)
{
    while (lb->count) {
        if (!notify_delete(h, lb, lb->count - 1))
            return FALSE;
        if (lb->count)
            del_item(lb, lb->count - 1);
    }
    return TRUE;
}

/* ---- bringing into view, selecting ---- */

/**
 * @brief The top item that brings item i into view: the one now, if it shows.
 *
 * Not while the box has no height yet (File Manager's file list, filled while 0
 * high: its top went to the selected item, and ".." at the head of the list was
 * never shown).
 */
static int top_for(HWND h, PLB lb, int i)
{
    int rows = visible_rows(h, lb), t = lb->top, cols, ch;
    RECT r;
    if (i < 0 || (varh(h) ? client_h(h) <= 0 : rows < 1))
        return t;
    if (multicol(h)) {
        cols = visible_cols(h, lb);
        if (i < t)
            t = i / rows * rows;
        else if (i >= t + rows * cols)
            t = (i / rows - cols + 1) * rows;
    } else if (i < t)
        t = i;
    else if (varh(h)) {
        ch = client_h(h);
        item_rect(h, lb, i, &r);
        for (; t < i && r.bottom > ch; t++)
            r.bottom -= item_h(h, lb, t);
    } else if (i >= t + rows)
        t = i - rows + 1;
    return max(t, 0);
}

/** @brief Scrolls item i into view (the caret already away). */
static void bring(HWND h, PLB lb, int i)
{
    scroll_to(h, lb, top_for(h, lb, i));
}

/** @brief Whether nothing is drawn, as 3.1 draws nothing on a hidden window:
 *         the state alone changes, then comes a paint. */
static BOOL quiet(HWND h)
{
    return !lb_shown(h);
}

/** @brief Ends a change of a quiet box: item i into view when it shows. */
static void quiet_view(HWND h, PLB lb, int i)
{
    lb->top = top_for(h, lb, i);
    update_scroll(h, lb);
    redraw(h);
}

/** @brief Selects item i alone, without drawing. */
static void quiet_only(PLB lb, int i)
{
    int k;
    for (k = 0; k < lb->count; k++)
        item(lb, k)->sel = k == i;
}

/**
 * @brief Moves a single-selection box's selection and caret to item i.
 *
 * LB_SETCURSEL (US33 on 3.1): the caret away, the item scrolled into view, the
 * old selection and the new drawn, the caret on the item.
 * @param i -1 for no selection, the caret where it was
 */
static void set_cur(HWND h, PLB lb, int i)
{
    if (quiet(h)) {
        if (has_item(lb, lb->cur))
            item(lb, lb->cur)->sel = 0;
        lb->cur = i;
        if (i >= 0) {
            item(lb, i)->sel = 1;
            lb->caret = i;
        }
        quiet_view(h, lb, i);
        return;
    }
    caret_off(h, lb);
    if (i >= 0)
        bring(h, lb, i);
    sel_move(h, lb, i);
    if (i >= 0)
        lb->caret = i;
    caret_on(h, lb);
}

/**
 * @brief Selects item i the keyboard's way (US33).
 *
 * The caret moved there, then away while the selection changes (single: the old
 * one off, the new one on; extended: every other item off, the new one drawn
 * whether it changed or not, or with Shift the items from the anchor), the item
 * scrolled into view, the caret back. A multiple-selection box's stays.
 * @param shift whether Shift is down
 */
static void key_select(HWND h, PLB lb, int i, BOOL shift)
{
    DWORD st = lbstyle(h);
    if (quiet(h)) {
        lb->caret = i;
        if (!(st & LBS_MULTIPLESEL)) {
            quiet_only(lb, i);
            lb->cur = lb->anchor = i;
        }
        quiet_view(h, lb, i);
        return;
    }
    caret_move(h, lb, i);
    caret_off(h, lb);
    if (st & LBS_MULTIPLESEL)
        ;
    else if (!(st & LBS_EXTENDEDSEL))
        sel_move(h, lb, i);
    else {
        if (shift)
            sel_range(h, lb, i);
        else {
            sel_none(h, lb, i);
            set_sel(h, lb, i, TRUE, TRUE);
            lb->anchor = i;
        }
        lb->cur = i;
    }
    bring(h, lb, i);
    caret_on(h, lb);
}

/**
 * @brief Finds an item.
 *
 * Owner-drawn without LBS_HASSTRINGS: lParam is item data, equal to an item's
 * (or, sorted, WM_COMPAREITEM says 0) - 3.1 SDK. w16 found nothing, so File
 * Manager's tree (LB_SELECTSTRING by its item data) had no selection, and it
 * showed "\*.*", the root, unanswering.
 * @param start the item before the first looked at; the search goes round. One
 *              below -1 or past the end: from the first ((start + i) % n was
 *              negative and read before the items: USER audit, H21)
 * @param s     the text, or the data
 * @param exact TRUE for the whole text, FALSE for how it starts
 * @return its place, LB_ERR for none
 */
static int find(HWND h, PLB lb, int start, LPCSTR s, BOOL exact)
{
    BOOL strings = hasstrings(h), sorted = (lbstyle(h) & LBS_SORT) != 0, same;
    int n = lb->count, k = start < -1 || start >= n ? -1 : start, i;
    LPCSTR t;
    for (i = 0; i < n; i++) {
        if (++k >= n)
            k = 0;
        if (strings) {
            t = item(lb, k)->text ? STR(item(lb, k)->text) : NULL;
            same = t && (exact ? !lstrcmpi(t, s) : lstr_startsi(t, s));
        } else if (sorted)
            same = !ask_compare(h, lb, (DWORD)s, k);
        else
            same = item(lb, k)->data == (DWORD)s;
        if (same)
            return k;
    }
    return LB_ERR;
}

/** @brief The item at a point of the client area, -1 for none. */
static int hit(HWND h, PLB lb, int x, int y)
{
    int i = lb->top, rows, row = y / max(lb->itemh, 1), end = 0;
    if (multicol(h)) {
        rows = rows_of(h, lb);
        if (row >= rows || x < 0 || y < 0)
            return -1;
        i += x / col_width(lb) * rows + row;
    } else if (varh(h)) {
        if (y < 0)
            return -1;
        for (; i < lb->count; i++) {
            end += item(lb, i)->ht;
            if (y < end)
                break;
        }
    } else
        i += row;
    return i < lb->count ? i : -1;
}

/**
 * @brief Items from i on changed (added, inserted, deleted): the list is painted
 *        again when they show or lie above (US33: an item added past the last one
 *        shown draws nothing; in columns the whole box is painted).
 */
static void changed_from(HWND h, PLB lb, int i)
{
    if (lb->nredraw)            /* (US33 rd: nothing invalidated) */
        return;
    if (multicol(h) || i <= lb->top + visible_rows(h, lb))
        InvalidateRect(h, NULL, TRUE);
}

/**
 * @brief Selects item i the mouse's way (US33 on 3.1).
 *
 * The caret away, the selection changed (single: the old item off, this one on;
 * multiple: this one turned over; extended: every other item off and this one
 * on, or with Ctrl this one turned over and the caret moved after, or with Shift
 * first every item off, then the items from the anchor on, the anchor keeping
 * its own state), the caret back on the item. The item the bottom edge cuts is
 * not scrolled into view (US32).
 */
static void click_select(HWND h, PLB lb, int i)
{
    BOOL multiple = (lbstyle(h) & LBS_MULTIPLESEL) != 0;
    BOOL extended = !multiple && (lbstyle(h) & LBS_EXTENDEDSEL);
    BOOL ctrl = extended && key(VK_CONTROL), shift = extended && key(VK_SHIFT);
    int k;
    /* single selection: a click on the item selected draws nothing (US32
       on 3.1: the selected item the bottom edge cuts, clicked) */
    if (!multiple && !extended && i == lb->cur && i == lb->caret)
        return;
    if (quiet(h)) {
        if (multiple || ctrl)
            item(lb, i)->sel ^= 1;
        else
            quiet_only(lb, i);
        lb->caret = lb->cur = lb->anchor = i;
        redraw(h);
        return;
    }
    caret_off(h, lb);
    if (ctrl || shift) {
        if (ctrl)
            set_sel(h, lb, i, !item(lb, i)->sel, TRUE);
        else {
            sel_none(h, lb, -1);
            caret_on(h, lb);
            caret_off(h, lb);
            for (k = 0; k < lb->count; k++)
                if (k != (int)lb->anchor && between(k, lb->anchor, i))
                    set_sel(h, lb, k, TRUE, FALSE);
        }
        caret_on(h, lb);
        caret_move(h, lb, i);
        lb->cur = i;
        if (ctrl)
            lb->anchor = i;
        return;
    }
    if (multiple) {
        set_sel(h, lb, i, !item(lb, i)->sel, TRUE);
        lb->anchor = i;
    } else if (extended) {
        sel_none(h, lb, i);
        set_sel(h, lb, i, TRUE, FALSE);
        lb->cur = lb->anchor = i;
    } else
        sel_move(h, lb, i);
    lb->caret = i;
    caret_on(h, lb);
}

/* ---- the box's height ---- */

/**
 * @brief Makes the window whole items high.
 *
 * Without LBS_NOINTEGRALHEIGHT (or LBS_OWNERDRAWVARIABLE) the window, H high,
 * becomes floor(H / item height) items + 2 high, whatever its frame (US32; US4:
 * a simple combo box's list 50 pixels high, three items and its border, where 57
 * were asked for). From the window's height now: a dialog's list box made with
 * the system font's items and given the dialog's font after is sized again from
 * the first rounding (3.1: QuickTime's Control Panel's Files list, 120 asked,
 * 114 with items of 16, then 106 with items of 13; w16 kept the height asked, 9
 * items of 13 where 3.1 has 8, and the list ran over the static below it).
 */
static void integral(HWND h, PLB lb)
{
    PWND w = valid_wnd(h);
    int cy, whole;
    if (!w || (lbstyle(h) & (LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWVARIABLE)) || lb->itemh <= 0)
        return;
    cy = w->rcWindow.bottom - w->rcWindow.top;
    whole = cy / lb->itemh * lb->itemh + 2 * sysmet[SM_CYBORDER];
    if (whole == cy)
        return;
    lb->sizing = 1;
    set_window_pos(h, 0, 0, 0, w->rcWindow.right - w->rcWindow.left, whole,
                   SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (alive(h, lb))
        lb->sizing = 0;
}

/**
 * @brief The dialog manager has given a list box the dialog's font: its height
 *        again from the window's (dlg.c). @param late TRUE for a modeless
 *        dialog's
 */
void listbox_refit(HWND h, BOOL late)
{
    PLB lb = lb_of(h);
    if (!lb)
        return;
    integral(h, lb);
    /* 3.1 sends such a list box a WM_SIZE after its first paint (US33: a
       dialog's list box of whole items, not one of LBS_NOINTEGRALHEIGHT
       or LBS_OWNERDRAWVARIABLE), and the list box then shows its caret
       (on, off and on again) and paints the caret item again; in columns
       it paints itself whole. w16 posts it then (late_size). UNVERIFIED
       what 3.1 sends it from. Not in a modal dialog (US33 lbf on 3.1: a
       DialogBox's list box, its font MS Sans Serif 8, shows no caret, as
       an OLE dialog's Insert Object list on Win32s; W32OD) */
    if (late && !(lbstyle(h) & (LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWVARIABLE)))
        lb->latesize = 1;
}

/** @brief The WM_SIZE after the first paint (listbox_refit). */
static void late_size(HWND h, PLB lb)
{
    lb->latesize = 0;
    if (multicol(h)) {
        InvalidateRect(h, NULL, TRUE);
        return;
    }
    caret_on(h, lb);
    caret_off(h, lb);
    caret_on(h, lb);
    if (alive(h, lb))
        invalidate_item(h, lb, lb->caret, FALSE);
}

/* ---- made and destroyed ---- */

/** @brief WM_CREATE. @return 0, -1 without memory */
static LRESULT create(HWND h, const CREATESTRUCT __far *cs)
{
    PLB lb = (PLB)LocalAlloc(LPTR, sizeof(LB));
    DWORD st = lbstyle(h);
    if (!lb)
        return -1;
    SetWindowWord(h, 0, (WORD)lb);
    PW(h)->flags |= WF_LISTBOX;
    lb->cur = -1;
    lb->itemh = cySysChar;
    lb->bars = st & (WS_VSCROLL | WS_HSCROLL);
    /* a combo box's popup list: the box, from the start (its
       WM_MEASUREITEM goes to the box's owner as the box's: US34) */
    lb->owner = is_combo(cs->hwndParent) ? cs->hwndParent : GetParent(h);
    if (st & LBS_OWNERDRAWFIXED)
        lb->itemh = ask_height(h, lb, 0, 0, lb->itemh);
    /* (a list box made hidden is not rounded to whole items of the
       system font: 3.1, W32OD's Insert Object, a hidden list 93 high
       of items of 13 kept 93 where w16 made it 82, then 80) */
    if (st & WS_VISIBLE)
        integral(h, lb);
    update_scroll(h, lb);
    return 0;
}

/** @brief WM_DESTROY. */
static void destroy(HWND h, PLB lb)
{
    if (!del_all(h, lb))
        return;
    uh_free(&uhObj, lb->tabs);
    uh_free(&uhObj, lb->items);
    LocalFree((HLOCAL)lb);
    SetWindowWord(h, 0, 0);
}

/** @brief WM_PAINT. */
static void box_paint(HWND h, PLB lb)
{
    PAINTSTRUCT ps;
    RECT c;
    BeginPaint(h, &ps);
    lb->painted = 1;
    paint(h, lb, ps.hdc, &ps.rcPaint);
    EndPaint(h, &ps);
    if (alive(h, lb) && lb->latesize == 1) {
        GetClientRect(h, &c);
        lb->latesize = 2;
        PostMessage(h, WM_SIZE, SIZE_RESTORED, MAKELONG(c.right, c.bottom));
    }
}

/** @brief WM_SETFONT: the item height changes, not the window's (US32: 3.1
 *         leaves it, until it is next sized). */
static void set_font(HWND h, PLB lb, HFONT f, BOOL now)
{
    TEXTMETRIC tm;
    HFONT old;
    HDC hdc;
    lb->font = f;
    if (!ownerdraw(h)) {
        hdc = ctl_dc(h);
        old = SelectObject(hdc, f ? f : GetStockObject(SYSTEM_FONT));
        GetTextMetrics(hdc, &tm);
        SelectObject(hdc, old);
        ReleaseDC(h, hdc);
        lb->itemh = tm.tmHeight;
        update_scroll(h, lb);
    }
    if (now)
        redraw(h);
}

/** @brief WM_SIZE. */
static void size(HWND h, PLB lb)
{
    if (lb->latesize == 2) {
        late_size(h, lb);
        return;
    }
    /* columns start on a whole column again (a top worked out while
       the box was one row high is any item) */
    if (multicol(h))
        lb->top -= lb->top % rows_of(h, lb);
    /* sized: whole items again, from the new height (a scroll bar
       come or gone leaves the window's height, and so the items) */
    if (!lb->sizing)
        integral(h, lb);
    update_scroll(h, lb);
}

/** @brief WM_SETREDRAW: its own, WS_VISIBLE kept (US33 rd on 3.1); off, nothing
 *         drawn, invalidated or scrolled; on again, the scroll bar brought up
 *         to date and the whole box invalidated. UNVERIFIED: the pixels before
 *         the next paint (3.1 has drawn something of the frame by then; US33 rd
 *         logs them as ~rd.lb.on.pixels, not compared). */
static void set_redraw(HWND h, PLB lb, BOOL on)
{
    if (on && lb->nredraw) {
        lb->nredraw = 0;
        update_scroll(h, lb);
        if (alive(h, lb))
            InvalidateRect(h, NULL, TRUE);
    } else if (!on)
        lb->nredraw = 1;
}

/* ---- the mouse ---- */

static void scroll_box(HWND h, PLB lb, int t);

/** @brief Whether a box is a combo box's drop-down list. */
static BOOL drop_list(HWND h, PLB lb)
{
    return GetParent(h) != lb->owner;
}

/** @brief Runs the timer that scrolls a held list, or stops it. */
static void scroll_timer(HWND h, PLB lb, BOOL on)
{
    if (on == (lb->scrolling != 0))
        return;
    lb->scrolling = (BYTE)on;
    if (on)
        U_BEAR11(h, SCROLL_TIMER, SCROLL_PERIOD, NULL);
    else
        U_BEAR182(h, SCROLL_TIMER);
}

/**
 * @brief The button released, or the mouse or the focus lost, after a press on
 *        an item: the owner is told of the selection, once, the mouse released
 *        already (3.1, probe US67; w16 told it at the press and for each item
 *        passed).
 *
 * A combo box's list let go of elsewhere has the item chosen before again, and
 * tells the box LBN_SELCANCEL.
 * @param chosen FALSE for that
 */
static void track_end(HWND h, PLB lb, BOOL chosen)
{
    if (lb->track != TRACK_HELD)
        return;
    lb->track = TRACK_TOLD;
    scroll_timer(h, lb, FALSE);
    if (GetCapture() == h)
        ReleaseCapture();
    chosen = chosen || !drop_list(h, lb);
    if (!chosen) {
        caret_off(h, lb);
        sel_move(h, lb, has_item(lb, lb->before) ? lb->before : -1);
        caret_on(h, lb);
    }
    if (!alive(h, lb))
        return;
    notify(h, lb, chosen ? LBN_SELCHANGE : LBN_SELCANCEL);
    if (alive(h, lb))
        lb->track = 0;
}

/**
 * @brief WM_LBUTTONDOWN and WM_LBUTTONDBLCLK.
 *
 * WM_LBTRACKPOINT: the item and the point to the owner first; a non-zero answer
 * means it does the rest (3.1: File Manager reads Shift and Ctrl here, selects,
 * and starts its drag itself, with the capture on its directory window). Not for
 * a press where no item is, which does nothing but take the focus (US67).
 * UNVERIFIED: sent, not posted, and the answer's use (Wine's list box does so).
 *
 * The box takes the mouse while the button is down, the selection following the
 * pointer, and tells its owner when it is released (track_end). A double click
 * selects nothing new and tells LBN_SELCHANGE and LBN_DBLCLK at once (US67).
 *
 * WES_NOTIFYDRAG: a press that turns into a drag sends the owner WM_BEGINDRAG, 0
 * and 0, LBN_SELCHANGE before it (File Manager does not use it). UNVERIFIED: the
 * parameters and the order.
 * @param down TRUE for WM_LBUTTONDOWN
 * @param lp   the message's
 */
static void press(HWND h, PLB lb, BOOL down, LPARAM lp)
{
    int i = hit(h, lb, (int)LOWORD(lp), (int)HIWORD(lp));
    BOOL child = !drop_list(h, lb);
    POINT pt;
    if (child && GetFocus() != h)
        SetFocus(h);
    if (!alive(h, lb) || !has_item(lb, i))
        return;
    if (down && child && send_message(lb->owner, WM_LBTRACKPOINT, (WPARAM)i, lp))
        return;
    if (!alive(h, lb) || !has_item(lb, i))
        return;
    lb->before = lb->cur;
    if (down || !multi(h))
        click_select(h, lb, i);
    if (!alive(h, lb))
        return;
    if (!down && child) {
        notify(h, lb, LBN_SELCHANGE);
        if (alive(h, lb))       /* (the owner destroyed it: USER audit, sweep) */
            notify(h, lb, LBN_DBLCLK);
        return;
    }
    SetCapture(h);
    if (!(GetWindowLong(h, GWL_EXSTYLE) & WES_NOTIFYDRAG)) {
        lb->track = TRACK_HELD;
        return;
    }
    notify(h, lb, LBN_SELCHANGE);
    pt.x = (int)LOWORD(lp);
    pt.y = (int)HIWORD(lp);
    ClientToScreen(h, &pt);
    if (alive(h, lb) && U_DRAGDETECT(h, &pt) && alive(h, lb))
        send_message(lb->owner, WM_BEGINDRAG, 0, 0);
}

/**
 * @brief The item a held pointer above or below the box stands for, after
 *        scrolling by one (US67: each move of the pointer there scrolls, and
 *        each tick of the timer).
 *
 * Different on purpose: going down, 3.1 takes the item after the last one that
 * shows, and lets a release there choose what nobody sees.
 * @param up TRUE for above
 */
static int drag_past(HWND h, PLB lb, BOOL up)
{
    int t = up ? lb->top - 1 : lb->top + 1;
    if (t >= 0 && t <= max_top(h, lb))
        scroll_box(h, lb, t);
    if (up)
        return lb->top;
    return min(lb->top + rows_of(h, lb), lb->count) - 1;
}

/**
 * @brief The pointer moved with the button held, or the timer ran: the selection
 *        follows, a multiple-selection box's caret alone (US67).
 *
 * Beside the box its height counts as inside; a combo box's list has nothing
 * selected while the pointer is outside. In columns nothing happens outside
 * (UNVERIFIED: 3.1 may scroll there).
 * @param p the pointer, in the client area's coordinates
 */
static void drag(HWND h, PLB lb, POINT p)
{
    BOOL extended = (lbstyle(h) & LBS_EXTENDEDSEL) != 0, in, past;
    RECT c;
    int i;
    GetClientRect(h, &c);
    in = PtInRect(&c, p);
    if (multicol(h)) {
        if (!in)
            return;
        past = FALSE;
    } else
        past = p.y < 0 || p.y >= c.bottom - 1;
    scroll_timer(h, lb, past);
    i = past ? drag_past(h, lb, p.y < 0) : hit(h, lb, p.x, p.y);
    if (i < 0 || !alive(h, lb))
        return;
    if (!in && drop_list(h, lb)) {
        caret_off(h, lb);
        sel_move(h, lb, -1);
    } else if (i == lb->caret && (multi(h) || i == lb->cur))
        return;
    else {
        caret_off(h, lb);
        if (extended) {
            sel_range(h, lb, i);
            lb->cur = i;
        } else if (!multi(h))
            sel_move(h, lb, i);
    }
    lb->caret = i;
    caret_on(h, lb);
}

/** @brief WM_MOUSEMOVE and the scroll timer, with the button held. */
static void track_move(HWND h, PLB lb)
{
    POINT p;
    if (lb->track != TRACK_HELD)
        return;
    if (GetCapture() != h) {    /* (taken from it, e.g. by WM_CANCELMODE) */
        track_end(h, lb, FALSE);
        return;
    }
    GetCursorPos(&p);
    ScreenToClient(h, &p);
    drag(h, lb, p);
}

/** @brief WM_LBUTTONUP. @param lp the message's */
static void release(HWND h, PLB lb, LPARAM lp)
{
    RECT c;
    POINT p;
    if (lb->track == TRACK_HELD) {
        GetClientRect(h, &c);
        p.x = (int)LOWORD(lp);
        p.y = (int)HIWORD(lp);
        track_end(h, lb, PtInRect(&c, p));
    } else if (GetCapture() == h)
        ReleaseCapture();
    if (!alive(h, lb))
        return;
    /* extended selection: the caret away and back (US33) */
    if (lbstyle(h) & LBS_EXTENDEDSEL) {
        caret_off(h, lb);
        caret_on(h, lb);
    }
}

/** @brief Whether a list is telling its combo box of a choice made with the
 *         mouse (combo.c). */
BOOL listbox_clicked(HWND h)
{
    PLB lb = lb_of(h);
    return lb && lb->track == TRACK_TOLD;
}

/* ---- the keyboard ---- */

/** @brief Selects an item for a key, and tells the owner. */
static void go_to(HWND h, PLB lb, int i)
{
    set_cur(h, lb, i);
    if (alive(h, lb))
        notify(h, lb, LBN_SELCHANGE);
}

/** @brief Space in a box of several selections: the caret's item alone selected
 *         (extended), as by the keys; else its selection turned over and brought
 *         into view (US33: the caret moved to itself, then away while the
 *         selection changes and the list scrolls). */
static void key_space(HWND h, PLB lb)
{
    int i = lb->caret;
    if (!multi(h) || !has_item(lb, i))
        return;
    if (lbstyle(h) & LBS_EXTENDEDSEL)
        key_select(h, lb, i, key(VK_SHIFT));
    else if (quiet(h)) {
        item(lb, i)->sel ^= 1;
        quiet_view(h, lb, i);
    } else {
        caret_move(h, lb, i);
        caret_off(h, lb);
        set_sel(h, lb, i, !item(lb, i)->sel, FALSE);
        bring(h, lb, i);
        caret_on(h, lb);
    }
    if (alive(h, lb))
        notify(h, lb, LBN_SELCHANGE);
}

/**
 * @brief The item a key goes to, maybe one past an end.
 *
 * Nothing selected yet: Down or Up selects the caret's item, the first (3.1:
 * COMMDLG's file list, Down twice from no selection went to the second file; w16
 * went to the third). Page Down with variable heights: the caret stays (US33 on
 * 3.1: it does nothing in such a box, single selection; extended, the caret item
 * is selected again).
 * @param to receives it
 * @return FALSE if the key is none that moves
 */
static BOOL key_target(HWND h, PLB lb, WPARAM vk, int *to)
{
    int rows = rows_of(h, lb), i = lb->caret, y = 0, ch, page, step;
    page = (multicol(h) ? rows * visible_cols(h, lb) : rows) - 1;
    step = multi(h) || lb->cur >= 0 ? 1 : 0;
    switch (vk) {
    case VK_UP:    i -= step; break;
    case VK_DOWN:  i += step; break;
    case VK_LEFT:  i -= multicol(h) ? rows : 1; break;
    case VK_RIGHT: i += multicol(h) ? rows : 1; break;
    case VK_HOME:  i = 0; break;
    case VK_END:   i = lb->count - 1; break;
    case VK_PRIOR:
        if (!varh(h))
            i -= page;
        else
            /* back while the items from there to the caret fit */
            for (ch = client_h(h); i > 0 && y + item_h(h, lb, i - 1) <= ch; i--)
                y += item_h(h, lb, i - 1);
        break;
    case VK_NEXT:
        if (!varh(h))
            i += page;
        break;
    default:
        return FALSE;
    }
    *to = i;
    return TRUE;
}

/**
 * @brief WM_KEYDOWN.
 *
 * LBS_WANTKEYBOARDINPUT: the owner first (WM_VKEYTOITEM: -2 done, -1 the list
 * box's own handling, else the item to go to).
 */
static void key_down(HWND h, PLB lb, WPARAM vk)
{
    int i;
    if (lbstyle(h) & LBS_WANTKEYBOARDINPUT) {
        i = (int)send_message(lb->owner, WM_VKEYTOITEM, vk, MAKELONG(h, lb->caret));
        if (!alive(h, lb) || i == -2)
            return;
        if (i >= 0) {
            if (i < lb->count)
                go_to(h, lb, i);
            return;
        }
    }
    if (vk == VK_SPACE) {
        key_space(h, lb);
        return;
    }
    if (!lb->count || !key_target(h, lb, vk, &i))
        return;
    i = max(i, 0);
    i = min(i, lb->count - 1);
    /* single selection: nothing when the item is the one selected
       (US33: Page Down in a box of variable heights draws nothing) */
    if (!multi(h) && i == lb->cur && i == lb->caret)
        return;
    key_select(h, lb, i, key(VK_SHIFT));
    if (alive(h, lb))
        notify(h, lb, LBN_SELCHANGE);
}

/** @brief WM_CHAR: the next item that starts with it. Owner-drawn without
 *         strings and LBS_WANTKEYBOARDINPUT: the owner says (WM_CHARTOITEM; File
 *         Manager's Ctrl+letter drives). */
static void type_char(HWND h, PLB lb, WPARAM ch)
{
    char s[2];
    int i;
    if ((lbstyle(h) & LBS_WANTKEYBOARDINPUT) && !hasstrings(h)) {
        i = (int)send_message(lb->owner, WM_CHARTOITEM, ch, MAKELONG(h, lb->caret));
        if (!alive(h, lb))
            return;
    } else {
        s[0] = (char)ch;
        s[1] = 0;
        i = find(h, lb, lb->caret, s, FALSE);
    }
    if (has_item(lb, i))
        go_to(h, lb, i);
}

/* ---- scrolling ---- */

/**
 * @brief Where a scroll code goes.
 * @param code the code
 * @param pos  the thumb's position: of 0-100, n goes to n * (last + 1) / 100
 *             rounded (US32)
 * @param cur  what is first now
 * @param page how much a page is
 * @param last the last that can be first
 */
static int scroll_target(WPARAM code, int pos, int cur, int page, int last)
{
    switch (code) {
    case SB_LINEUP:   cur--; break;
    case SB_LINEDOWN: cur++; break;
    case SB_PAGEUP:   cur -= page; break;
    case SB_PAGEDOWN: cur += page; break;
    case SB_TOP:      cur = 0; break;
    case SB_BOTTOM:   cur = last; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        cur = mul_div(pos, last + 1, 100);
        break;
    }
    cur = min(cur, last);
    return max(cur, 0);
}

/** @brief Makes item t the top one, the caret away and back whatever the code,
 *         SB_ENDSCROLL and a thumb that did not move too (US33 on 3.1). */
static void scroll_box(HWND h, PLB lb, int t)
{
    caret_off(h, lb);
    scroll_to(h, lb, t);
    caret_on(h, lb);
}

/** @brief LB_SETTOPINDEX: no further than the last top (US32); in columns the
 *         column holding it (US33: 5 in columns of 4 is 4). */
static void set_top(HWND h, PLB lb, int t)
{
    if (multicol(h))
        t -= t % rows_of(h, lb);
    else
        t = min(t, max_top(h, lb));
    t = max(t, 0);
    if (t == lb->top)
        return;
    if (quiet(h)) {
        lb->top = t;
        update_scroll(h, lb);
        redraw(h);
    } else
        scroll_box(h, lb, t);
}

/* ---- the items ---- */

/** @brief LB_ADDSTRING and LB_INSERTSTRING. @param at where @return its place,
 *         LB_ERRSPACE without room */
static int insert(HWND h, PLB lb, int at, LPCSTR s)
{
    at = add_item(h, lb, at, s);
    if (alive(h, lb)) {
        update_scroll(h, lb);
        changed_from(h, lb, at);
    }
    return at;
}

/** @brief LB_DELETESTRING. @return how many are left, LB_ERR for no such
 *         item */
static LRESULT delete_item(HWND h, PLB lb, int i)
{
    int last;
    if (!has_item(lb, i) || !notify_delete(h, lb, i) || !has_item(lb, i))
        return LB_ERR;
    del_item(lb, i);
    /* (the top item and the anchor inside the list: a top past its end
       painted it blank; USER audit, H21) */
    last = max(lb->count - 1, 0);
    if (lb->count)
        lb->caret = min(lb->caret, last);
    lb->top = min(lb->top, last);
    lb->anchor = min((int)lb->anchor, last);
    update_scroll(h, lb);
    changed_from(h, lb, i);
    /* the caret brought into view, the list painted at once (US33 on
       3.1: an item deleted with the caret above the top item) */
    if (!quiet(h) && lb->count && top_for(h, lb, lb->caret) != lb->top)
        scroll_box(h, lb, top_for(h, lb, lb->caret));
    return lb->count;
}

/** @brief LB_RESETCONTENT: invalidated even with its redraw off (US33 rd on
 *         3.1), the scroll bar left as it was then. */
static void reset(HWND h, PLB lb)
{
    if (!del_all(h, lb))
        return;
    lb->top = 0;
    lb->cur = -1;
    lb->caret = 0;
    update_scroll(h, lb);
    InvalidateRect(h, NULL, FALSE);
}

/** @brief LB_GETTEXT. @param buf receives it, or in a box without strings the
 *         item's data @return its length, LB_ERR for no such item */
static LRESULT get_text(HWND h, PLB lb, int i, LPSTR buf)
{
    if (!has_item(lb, i) || GP_BADP(buf))
        return LB_ERR;
    if (!hasstrings(h)) {
        *(DWORD __far *)buf = item(lb, i)->data;
        return sizeof(DWORD);
    }
    buf[0] = 0;
    if (item(lb, i)->text)
        lstr_cpyn(buf, STR(item(lb, i)->text), 0x7FFF);
    return lstr_len(buf);
}

/** @brief LB_GETTEXTLEN. */
static LRESULT text_len(HWND h, PLB lb, int i)
{
    if (!has_item(lb, i))
        return LB_ERR;
    if (!hasstrings(h))
        return sizeof(DWORD);
    return item(lb, i)->text ? lstr_len(STR(item(lb, i)->text)) : 0;
}

/**
 * @brief LB_SETSEL.
 *
 * The caret away; the items that change invalidated, not drawn; selecting an
 * item moves the caret (the focus rectangle) to it (3.1: File Manager selects
 * the file it was pressed on with LB_SETSEL alone, and the rectangle is round
 * it); the caret back (US33: drawn by the item's paint when that is to come).
 * @param i  the item, -1 for all
 * @param on TRUE to select
 * @return LB_ERR for no such item, or from a single-selection box (3.1, US54)
 */
static LRESULT select_items(HWND h, PLB lb, int i, BOOL on)
{
    int k = i == -1 ? 0 : i, last = i == -1 ? lb->count - 1 : i;
    if (!multi(h) || (i != -1 && !has_item(lb, i)))
        return LB_ERR;
    caret_off(h, lb);
    for (; k <= last && k < lb->count; k++) {
        if ((item(lb, k)->sel != 0) == on)
            continue;
        item(lb, k)->sel = on;
        if (shows(h, lb, k))
            invalidate_item(h, lb, k, TRUE);
    }
    if (i != -1 && on)
        lb->caret = i;
    caret_on(h, lb);
    return 0;
}

/** @brief LB_GETSELCOUNT and LB_GETSELITEMS. @param out receives the items, or
 *         NULL @param most how many at most @return how many; LB_ERR from a
 *         single-selection box (3.1 SDK; US54) */
static LRESULT sel_items(HWND h, PLB lb, int __far *out, int most)
{
    int i, n = 0;
    if (!multi(h))
        return LB_ERR;
    for (i = 0; i < lb->count && n < most; i++)
        if (item(lb, i)->sel) {
            if (out)
                out[n] = i;
            n++;
        }
    return n;
}

/** @brief LB_SETITEMHEIGHT. @return LB_ERR for no such item */
static LRESULT set_height(HWND h, PLB lb, int i, int ht)
{
    if (!varh(h))
        lb->itemh = ht;
    else if (has_item(lb, i))
        item(lb, i)->ht = ht;
    else
        return LB_ERR;
    update_scroll(h, lb);
    redraw(h);
    return 0;
}

/** @brief LB_SETCARETINDEX. */
static void set_caret_item(HWND h, PLB lb, int i)
{
    if (quiet(h)) {
        lb->caret = i;
        quiet_view(h, lb, i);
        return;
    }
    caret_off(h, lb);
    lb->caret = i;
    bring(h, lb, i);
    caret_on(h, lb);
}

/**
 * @brief LB_SETTABSTOPS: LBS_USETABSTOPS only (US33: 0 without).
 *
 * None: the default, TabbedTextOut's 8 average characters, the same as the SDK's
 * 32 dialog units; one: a stop every that many. The stops are dialog units of
 * the box's font as it is now, rounded (US33 tab: 13 units of MS Sans Serif,
 * base 7, 23 pixels; of ANSI_VAR_FONT, base 6, 20; a font given after leaves
 * them).
 * @param n     how many
 * @param stops they
 * @return FALSE if they were not set
 */
static BOOL set_tabs(HWND h, PLB lb, int n, const int __far *stops)
{
    int __far *t;
    int i, bx, by;
    if (!(lbstyle(h) & LBS_USETABSTOPS))
        return FALSE;
    uh_free(&uhObj, lb->tabs);
    lb->tabs = 0;
    lb->ntabs = 0;
    if (n > 0 && stops) {
        if (n <= 0x7FF0 / sizeof(int))
            lb->tabs = uh_alloc(&uhObj, LMEM_FIXED, n * sizeof(int));
        if (!lb->tabs)
            return FALSE;
        font_base(lb->font, &bx, &by);
        t = (int __far *)UH_PTR(&uhObj, lb->tabs);
        for (i = 0; i < n; i++)
            t[i] = mul_div(stops[i], bx, 4);
        lb->ntabs = n;
    }
    redraw(h);
    return TRUE;
}

/** @brief The LB_ messages, and what is none of the box's. @return the message's
 *         result */
static LRESULT lb_message(HWND h, PLB lb, UINT msg, WPARAM wp, LPARAM lp)
{
    int i = (int)wp;
    RECT r;
    switch (msg) {
    case LB_ADDSTRING:
        return insert(h, lb, (lbstyle(h) & LBS_SORT) ? sorted_pos(h, lb, (LPCSTR)lp) : lb->count,
                      (LPCSTR)lp);
    case LB_INSERTSTRING:
        return insert(h, lb, i, (LPCSTR)lp);
    case LB_DELETESTRING:
        return delete_item(h, lb, i);
    case LB_RESETCONTENT:
        reset(h, lb);
        return 0;
    case LB_DIR:
        /* a spec that cannot be read: 0, nothing added (US42 bad.*, 3.1;
           CB_DIR too, which comes here: 7-Zip's File Manager, Win32,
           sends a combo box WM_USER+5 with a Win32 pointer) */
        if (lp && (GP_BAD(lp) || HIWORD(gp_strlen((LPCSTR)lp, 0x100))))
            return 0;
        return lb_dir(h, wp, (LPCSTR)lp);
    case LB_GETCOUNT:
        return lb->count;
    case LB_GETTEXT:
        return get_text(h, lb, i, (LPSTR)lp);
    case LB_GETTEXTLEN:
        return text_len(h, lb, i);
    case LB_GETITEMDATA:
        return has_item(lb, i) ? item(lb, i)->data : LB_ERR;
    case LB_SETITEMDATA:
        if (!has_item(lb, i))
            return LB_ERR;
        item(lb, i)->data = lp;
        return 0;
    case LB_SETCURSEL:
        /* (a multiple-selection box: LB_ERR, nothing selected; 3.1, US54) */
        if (i >= lb->count || multi(h))
            return LB_ERR;
        set_cur(h, lb, i);
        return i < 0 ? LB_ERR : i;
    case LB_GETCURSEL:
        return multi(h) ? lb->caret : lb->cur;
    case LB_SETSEL:
        return select_items(h, lb, (int)LOWORD(lp), wp != 0);
    case LB_GETSEL:
        /* (LB_ERR as a long: w16 gave FFFFh, a selected item, for one
           past the end) */
        return has_item(lb, i) ? (LRESULT)item(lb, i)->sel : LB_ERR;
    case LB_GETSELCOUNT:
        return sel_items(h, lb, NULL, 0x7FFF);
    case LB_GETSELITEMS:
        return sel_items(h, lb, (int __far *)lp, i);
    case LB_FINDSTRING:
    case LB_FINDSTRINGEXACT:
        return find(h, lb, i, (LPCSTR)lp, msg == LB_FINDSTRINGEXACT);
    case LB_SELECTSTRING:
        i = find(h, lb, i, (LPCSTR)lp, FALSE);
        if (i >= 0)
            set_cur(h, lb, i);
        return i;
    case LB_SETTOPINDEX:
        set_top(h, lb, i);
        return 0;
    case LB_GETTOPINDEX:
        return lb->top;
    case LB_SETCARETINDEX:
        set_caret_item(h, lb, i);
        return 0;
    case LB_GETCARETINDEX:
        return lb->caret;
    case LB_GETITEMRECT:
        item_rect(h, lb, i, &r);
        *(RECT __far *)lp = r;
        return 0;
    case LB_SETITEMHEIGHT:
        return set_height(h, lb, i, LOWORD(lp));
    case LB_GETITEMHEIGHT:
        /* LBS_OWNERDRAWVARIABLE: that item's (US32) */
        return varh(h) && !has_item(lb, i) ? LB_ERR : item_h(h, lb, i);
    case LB_SETCOLUMNWIDTH:
        /* File Manager's: 0 returned on 3.1 (US-trace) */
        lb->colw = i;
        update_scroll(h, lb);
        redraw(h);
        return 0;
    case LB_SETHORIZONTALEXTENT:
        lb->hext = i;
        update_scroll(h, lb);
        return 0;
    case LB_GETHORIZONTALEXTENT:
        return lb->hext;
    case LB_SETTABSTOPS:
        return set_tabs(h, lb, i, (const int __far *)lp);
    }
    return DefWindowProc(h, msg, wp, lp);
}

/** @brief The LISTBOX class's window procedure. */
LRESULT WINAPI __loadds ListBoxWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    PLB lb;
    RECT c;
    int i;
    if (!w)
        return 0;
    if (msg == WM_NCCREATE)
        /* a pixel more each side than asked for (US4: a list box at
           33,188 70x80 had its frame at 32,187 72x82; US32: in any window,
           with a border, WS_DLGFRAME or none) */
        InflateRect(&w->rcWindow, sysmet[SM_CXBORDER], sysmet[SM_CYBORDER]);
    if (msg == WM_CREATE)
        return create(h, (const CREATESTRUCT __far *)lp);
    lb = lb_of(h);
    if (!lb)
        return DefWindowProc(h, msg, wp, lp);
    switch (msg) {
    case WM_DESTROY:
        destroy(h, lb);
        return 0;
    case WM_PAINT:
        box_paint(h, lb);
        return 0;
    case WM_ERASEBKGND:
        /* the whole client area (US33: an erased paint loses the caret's
           pixels, a paint without erasing keeps them) */
        GetClientRect(h, &c);
        FillRect((HDC)wp, &c, sysbrush[COLOR_WINDOW]);
        return 1;
    case WM_SETFONT:
        set_font(h, lb, (HFONT)wp, LOWORD(lp) != 0);
        return 0;
    case WM_GETFONT:
        return (LONG)(WORD)lb->font;
    case WM_SETREDRAW:
        set_redraw(h, lb, wp != 0);
        return 0;
    case WM_SETFOCUS:
        /* no caret before the box's first paint (US32, US33: 3.1 gives a
           dialog's first list box the focus while the dialog is hidden;
           w16's dialog manager as it is shown) */
        lb->focus = 1;
        if (lb->painted)
            caret_on(h, lb);
        if (alive(h, lb))
            notify(h, lb, LBN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        track_end(h, lb, TRUE);
        caret_off(h, lb);
        if (!alive(h, lb))
            return 0;
        lb->focus = 0;
        notify(h, lb, LBN_KILLFOCUS);
        return 0;
    case WM_SIZE:
        size(h, lb);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        press(h, lb, msg == WM_LBUTTONDOWN, lp);
        return 0;
    case WM_MOUSEMOVE:
        track_move(h, lb);
        return 0;
    case WM_SYSTIMER:
        if (wp != SCROLL_TIMER)
            break;
        track_move(h, lb);
        return 0;
    case WM_LBUTTONUP:
        release(h, lb, lp);
        return 0;
    /* no keys while the button is held (US67) */
    case WM_KEYDOWN:
        if (lb->track != TRACK_HELD)
            key_down(h, lb, wp);
        return 0;
    case WM_CHAR:
        if (lb->track != TRACK_HELD)
            type_char(h, lb, wp);
        return 0;
    case WM_HSCROLL:
        if (multicol(h)) {
            i = rows_of(h, lb);
            scroll_box(h, lb, i * scroll_target(wp, (int)LOWORD(lp), lb->top / i,
                                                visible_cols(h, lb), max_col(h, lb)));
        }
        return 0;
    case WM_VSCROLL:
        /* a page is the whole items shown less one (US32) */
        i = visible_rows(h, lb) - 1;
        scroll_box(h, lb, scroll_target(wp, (int)LOWORD(lp), lb->top, max(i, 1), max_top(h, lb)));
        return 0;
    }
    return lb_message(h, lb, msg, wp, lp);
}

/** @brief The window procedure of a combo box's drop-down list (class
 *         ComboLBox). */
LRESULT WINAPI __loadds ComboLBoxWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    return ListBoxWndProc(h, msg, wp, lp);
}

/** @brief Sets a list's owner, where notifications go (combo.c). */
void listbox_set_owner(HWND h, HWND owner)
{
    PLB lb = lb_of(h);
    if (lb)
        lb->owner = owner;
}
