/**
 * @file combo.c
 * @brief The COMBOBOX class: simple, drop-down and drop-down list combo
 *        boxes, built from an EDIT control (or a drawn box for
 *        CBS_DROPDOWNLIST), a LISTBOX (a ComboLBox popup for the drop-down
 *        kinds), and the drop-down button (the display's OBM_COMBO arrow).
 *
 * The layout, as probe US34 measured it on Windows 3.1 (tests/apps/us34.c,
 * boot-test case combo; f the font's height, s the system font's):
 * - the selection field's text height T is f + min(f, s) / 4 - 2, from the
 *   font of the moment (the system font when made, then WM_SETFONT's: 14
 *   in MS Sans Serif 8, 18 in the system font); an owner-drawn box asks
 *   WM_MEASUREITEM (item -1, ODT_COMBOBOX, offered T) once, when made, and
 *   keeps the answer whatever font it is given;
 * - the box's height H is T + 6: a closed drop-down box's window is H high
 *   whatever height it was made with (20 in MS Sans Serif 8, as a 12 dialog
 *   unit edit field; 24 in the system font), and CB_GETITEMHEIGHT(-1) is
 *   H; the height it was made with is the dropped control's
 *   (CB_GETDROPPEDCONTROLRECT);
 * - the list hangs from the box's bottom line (top at H - 1), 8 in from
 *   the left under a CBS_DROPDOWN or CBS_SIMPLE (as wide as the box under
 *   a CBS_DROPDOWNLIST), made cy - H high (a simple box's cy - H - 1) and
 *   so whole items and its border (listbox.c's rounding; an
 *   LBS_OWNERDRAWVARIABLE list as it is); a simple box keeps its height;
 * - the button: SM_CXVSCROLL wide at the right, H high, framed; inside a
 *   raised face (a white line left and top, two lines of shadow right and
 *   bottom) and the OBM_COMBO arrow in the middle;
 * - CBS_DROPDOWNLIST: the box framed whole, the button's frame its right
 *   part; the selection field (2, 2) to (button - 1, H - 2), the
 *   highlight's when the box has the focus, with the focus rectangle on
 *   it; the item drawn at (3, 3) (an owner-drawn one in (3, 3, button - 2,
 *   3 + T));
 * - CBS_DROPDOWN: the edit W - 24 wide and H high, the button standing 7
 *   pixels to its right; CBS_SIMPLE: the edit as wide as the box. The edit
 *   has no WS_BORDER but draws a frame of its own (edit.c), and is the
 *   same as an edit field of that size inside.
 */
#include "user.h"

/** The child windows' ids; edit.c knows a box's edit by its. */
#define LIST_ID     1000
#define EDIT_ID     1001
/** The box's height is its text's and this. */
#define BOX_EDGES   6
/** A list under a CBS_DROPDOWN or CBS_SIMPLE stands this far in. */
#define LIST_INDENT 8
/** Between a CBS_DROPDOWN's edit and its button. */
#define EDIT_GAP    7
/** The item for the selection field, in the owner-draw messages and
 *  CB_GETITEMHEIGHT, CB_SETITEMHEIGHT. */
#define FIELD_ITEM  ((UINT)-1)
/** The key state's bit for a key that is down. */
#define KEY_DOWN    0x8000

/** A combo box's state, in DGROUP; the window's word 0 points to it. */
typedef struct CB {
    HWND edit, list;
    HFONT font;
    WORD dropped, focus;
    int  T;                     /* the selection field's text height */
    int  H;                     /* the closed box's height (T + 6) */
    int  HL;                    /* the H the list's height is figured from */
    int  cy;                    /* the dropped control's height (as made) */
    RECT button;
    WORD od;                    /* CBS_OWNERDRAWFIXED/VARIABLE */
    WORD sizing;                /* the box resizing itself */
    WORD quiet;                 /* the edit's text set by the box: no
                                   CBN_EDITCHANGE (3.1, US54: CB_SETCURSEL) */
    WORD opening;               /* CBN_DROPDOWN being sent */
} CB;
typedef CB __near *PCB;

extern HWND edit_kill_to;       /* edit.c */
void listbox_set_owner(HWND h, HWND owner);
BOOL listbox_clicked(HWND h);
LRESULT WINAPI __loadds ComboBoxWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

/** The button's arrow, loaded when first drawn. */
static HBITMAP bmCombo;

/* ---- small things ---- */

/** @brief A combo box's state. @param h the box @return it, or NULL */
static PCB cb_of(HWND h)
{
    return (PCB)GetWindowWord(h, 0);
}

/**
 * @brief Whether a box is still there, after a message that may have
 *        destroyed it.
 * @param h the box
 * @param c its state before the message
 */
static BOOL alive(HWND h, PCB c)
{
    return valid_wnd(h) && cb_of(h) == c;
}

/** @brief A box's kind. @return CBS_SIMPLE, CBS_DROPDOWN or CBS_DROPDOWNLIST */
static UINT kind(HWND h)
{
    return (UINT)(GetWindowLong(h, GWL_STYLE) & 3);
}

/**
 * @brief Whether a window is a combo box (edit.c: a combo box's edit draws
 *        its own frame).
 */
BOOL is_combo(HWND h)
{
    PWND w = valid_wnd(h);
    char cls[16];
    if (!w)
        return FALSE;
    if (w->lpfnWndProc == (WNDPROC)ComboBoxWndProc)
        return TRUE;
    GetClassName(h, cls, sizeof cls);   /* (a program's own procedure in front) */
    return !lstr_cmpi(cls, "ComboBox");
}

/** @brief Tells the parent. @param h the box @param code a CBN_ code */
static void notify(HWND h, WORD code)
{
    send_message(parent_or_owner(h), WM_COMMAND, GetWindowWord(h, GWW_ID), MAKELONG(h, code));
}

/** @brief Whether w is the box h, its edit or its list, or inside one. */
static BOOL inside(HWND h, PCB c, HWND w)
{
    return w == h || w == c->edit || w == c->list || IsChild(h, w) ||
           (c->list && IsChild(c->list, w));
}

/* ---- sizes ---- */

/**
 * @brief The selection field's text height for a font (US34).
 * @param h the box
 * @param f the font, 0 for the system font
 */
static int text_h(HWND h, HFONT f)
{
    HDC hdc = ctl_dc(h);
    TEXTMETRIC tm;
    HFONT old = SelectObject(hdc, f ? f : GetStockObject(SYSTEM_FONT));
    GetTextMetrics(hdc, &tm);
    SelectObject(hdc, old);
    ReleaseDC(h, hdc);
    return tm.tmHeight + (tm.tmHeight < cySysChar ? tm.tmHeight : cySysChar) / 4 - 2;
}

/** @brief Sets the text height, and the box's heights that follow from it. */
static void set_text_h(PCB c, int t)
{
    c->T = t;
    c->H = c->HL = t + BOX_EDGES;
}

/** @brief Resizes a window where it is, and nothing else. */
static void resize(HWND h, int cx, int cy)
{
    set_window_pos(h, 0, 0, 0, cx, cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/**
 * @brief Resizes the box itself: its WM_SIZE changes nothing else.
 * @return FALSE if the box has gone
 */
static BOOL resize_box(HWND h, PCB c, int cx, int cy)
{
    c->sizing = 1;
    resize(h, cx, cy);
    if (!alive(h, c))
        return FALSE;
    c->sizing = 0;
    return TRUE;
}

/**
 * @brief Places the edit, the list and the button from H, cy and the box's
 *        width; a drop-down box is made H high.
 */
static void layout(HWND h, PCB c)
{
    PWND w = valid_wnd(h);
    UINT k = kind(h);
    int W, height, n;
    if (!w)
        return;
    W = w->rcWindow.right - w->rcWindow.left;
    height = w->rcWindow.bottom - w->rcWindow.top;
    if (k == CBS_SIMPLE) {
        c->cy = height;
        if (c->edit)
            MoveWindow(c->edit, 0, 0, W, c->H, TRUE);
        n = c->cy - c->HL - 1;
        if (c->list)
            MoveWindow(c->list, LIST_INDENT, c->HL - 1, W - LIST_INDENT, n > 0 ? n : 0, TRUE);
        return;
    }
    if (height != c->H && !resize_box(h, c, W, c->H))
        return;
    SetRect(&c->button, W - sysmet[SM_CXVSCROLL], 0, W, c->H);
    if (c->edit)
        MoveWindow(c->edit, 0, 0, c->button.left - EDIT_GAP, c->H, TRUE);
    n = c->cy - c->HL;
    if (c->list)
        resize(c->list, k == CBS_DROPDOWN ? W - LIST_INDENT : W, n > 0 ? n : 0);
}

/**
 * @brief CB_SETITEMHEIGHT for the selection field.
 *
 * US34 on 3.1, a box of MS Sans Serif 8 given 20: a simple one shrinks to
 * its list's bottom, edit and list as they were; a drop-down one stays 20
 * high and says 20, but its list is figured from 26. UNVERIFIED beyond that
 * one case.
 * @param h the box
 * @param c its state
 * @param t the height
 */
static void set_field_height(HWND h, PCB c, int t)
{
    RECT lr, wr;
    int cy;
    if (!c->od && kind(h) == CBS_SIMPLE) {
        if (!c->list)
            return;
        GetWindowRect(c->list, &lr);
        GetWindowRect(h, &wr);
        cy = lr.bottom - wr.top + 1;
        if (resize_box(h, c, wr.right - wr.left, cy))
            c->cy = cy;
        return;
    }
    if (c->od)
        set_text_h(c, t);
    else
        c->HL = t + BOX_EDGES;
    layout(h, c);
    InvalidateRect(h, NULL, TRUE);
}

/* ---- the list and the edit ---- */

/** @brief The list's selected item, -1 for none. */
static int cur_sel(PCB c)
{
    return (int)send_message(c->list, LB_GETCURSEL, 0, 0);
}

/**
 * @brief Opens the list: the parent is told before, CB_GETDROPPEDSTATE still 0,
 *        and the selected item comes to the list's top (3.1, US67).
 */
static void open_list(HWND h, PCB c)
{
    RECT r;
    int i;
    if (c->opening)
        return;
    c->opening = TRUE;
    notify(h, CBN_DROPDOWN);
    if (!alive(h, c))
        return;
    c->opening = FALSE;
    c->dropped = TRUE;
    i = cur_sel(c);
    if (i >= 0)
        send_message(c->list, LB_SETTOPINDEX, i, 0);
    /* its top line on the box's bottom line, sized by layout (US34:
       CB_SETITEMHEIGHT for an item leaves the list as it was) */
    GetWindowRect(h, &r);
    if (kind(h) == CBS_DROPDOWN)
        r.left += LIST_INDENT;
    set_window_pos(c->list, HWND_TOP, r.left, r.top + c->H - 1, 0, 0,
                   SWP_NOSIZE | SWP_NOACTIVATE);
    ShowWindow(c->list, SW_SHOWNA);
    if (c->edit)
        edit_show_sel(c->edit);
    InvalidateRect(h, NULL, FALSE);
}

/**
 * @brief Closes the list and tells the parent, whatever closes it (3.1, US67;
 *        w16 told it of a click alone). The box may be gone after.
 */
static void close_list(HWND h, PCB c)
{
    c->dropped = FALSE;
    if (GetCapture() == h)
        ReleaseCapture();
    /* (a choice being made with the mouse is given up) */
    send_message(c->list, WM_LBUTTONUP, 0, MAKELONG(-1, -1));
    if (!alive(h, c))
        return;
    ShowWindow(c->list, SW_HIDE);
    InvalidateRect(h, NULL, FALSE);
    notify(h, CBN_CLOSEUP);
}

/** @brief Opens or closes the list, if it is not so already. */
static void show_list(HWND h, PCB c, BOOL show)
{
    if (kind(h) == CBS_SIMPLE || !c->list || show == (c->dropped != 0))
        return;
    if (show)
        open_list(h, c);
    else
        close_list(h, c);
}

/**
 * @brief The selected item's text, in a block of its own.
 *
 * An item can be 7FFFh characters long: copied into a 256-byte stack buffer,
 * as it was, a long one ran over the stack (USER audit, item 7; US29 cb: 300
 * characters).
 * @param c the box's state
 * @return the text, for item_free; "" if no item is selected, NULL if there
 *         is no memory
 */
static LPSTR item_text(PCB c)
{
    int i = cur_sel(c);
    LONG n = i < 0 ? 0 : send_message(c->list, LB_GETTEXTLEN, i, 0);
    HGLOBAL g;
    LPSTR p;
    if (n < 4)
        n = 4;                  /* an owner-drawn item's data: 4 bytes */
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n + 1);
    if (!g)
        return NULL;
    p = (LPSTR)GlobalLock(g);
    if (i >= 0)
        send_message(c->list, LB_GETTEXT, i, (LPARAM)p);
    p[n] = 0;
    return p;
}

/** @brief Frees item_text's block. @param p it, or NULL */
static void item_free(LPSTR p)
{
    HGLOBAL g;
    if (!p)
        return;
    g = (HGLOBAL)LOWORD(GlobalHandle(SELECTOROF(p)));
    GlobalUnlock(g);
    GlobalFree(g);
}

/** @brief Shows the list's selected item in the selection field. */
static void sel_to_edit(HWND h, PCB c)
{
    LPSTR t;
    if (c->edit) {
        t = item_text(c);
        c->quiet++;
        SetWindowText(c->edit, t ? t : "");
        c->quiet--;
        send_message(c->edit, EM_SETSEL, 0, MAKELONG(0, -1));
        item_free(t);
    }
    InvalidateRect(h, NULL, FALSE);
}

/**
 * @brief WM_GETTEXT of a CBS_DROPDOWNLIST (US29 cb on 3.1).
 *
 * The size is compared as an int: one of 32768 or more counts as cut, size -
 * 1 bytes copied, a NUL at size - 1, size returned (US36 on 3.1: 3.1 copies
 * what follows the item's text in its heap, w16 zeros).
 * @param c    the box's state
 * @param buf  receives what fits of the selected item's text
 * @param size buf's size
 * @return the text's length, or size when it was cut (20 for 19 characters
 *         of 300)
 */
static LONG get_text(PCB c, LPSTR buf, WORD size)
{
    LPSTR t;
    WORD n;
    if (!size || GP_BADP(buf) || (t = item_text(c)) == NULL)
        return 0;
    n = lstr_len(t);
    lstr_cpyn(buf, t, n < size ? n + 1 : size);
    item_free(t);
    if ((LONG)n < (LONG)(int)size)
        return n;
    if (n + 1 < size)
        fmemset(buf + n + 1, 0, size - n - 1);
    return (LONG)(int)size;
}

/* ---- the focus: the box and its edit are one to the parent ---- */

/**
 * @brief The focus has come to the box or its edit.
 *
 * It is one stay for the parent: CBN_SETFOCUS when it comes, CBN_KILLFOCUS
 * when it leaves both, never for the move between them (3.1, US54: SetFocus
 * of a CBS_DROPDOWN box, CBN_SETFOCUS alone; of another window after,
 * CBN_KILLFOCUS; w16 sent CBN_KILLFOCUS, CBN_SETFOCUS, then nothing: USER
 * audit, H23).
 */
static void focus_came(HWND h, PCB c)
{
    if (c->focus)
        return;
    c->focus = 1;
    InvalidateRect(h, NULL, FALSE);
    notify(h, CBN_SETFOCUS);
}

/**
 * @brief The box or its edit has lost the focus.
 * @param h  the box
 * @param c  its state
 * @param to the window that got it; nothing happens if it is the box's own
 */
static void focus_left(HWND h, PCB c, HWND to)
{
    if (!c->focus || (to && inside(h, c, to)))
        return;
    c->focus = 0;
    show_list(h, c, FALSE);
    if (!alive(h, c))
        return;
    InvalidateRect(h, NULL, FALSE);
    notify(h, CBN_KILLFOCUS);
}

/* ---- painting ---- */

/** @brief Keeps a child window's pixels. @param k the child, or 0 */
static void exclude_child(HWND h, HDC hdc, HWND k)
{
    RECT r;
    if (!k || !IsWindowVisible(k))
        return;
    GetWindowRect(k, &r);
    ScreenToClient(h, (POINT FAR *)&r.left);
    ScreenToClient(h, (POINT FAR *)&r.right);
    ExcludeClipRect(hdc, r.left, r.top, r.right, r.bottom);
}

/**
 * @brief Draws the button's arrow.
 *
 * Only its black: the face, highlight and shadow stay where it lies over
 * them (US34 on 3.1: in an 11-high box the arrow's top over the white line,
 * its underline over the shadow).
 * @param hdc the box's DC
 * @param in  the button inside its frame
 */
static void paint_arrow(HDC hdc, const RECT *in)
{
    COLORREF tc = SetTextColor(hdc, RGB(0, 0, 0)), bc = SetBkColor(hdc, RGB(255, 255, 255));
    HBITMAP old;
    BITMAP bm;
    if (!bmCombo)
        bmCombo = LoadBitmap(0, MAKEINTRESOURCE(OBM_COMBO));
    GetObject(bmCombo, sizeof bm, &bm);
    old = SelectObject(hdcMem, bmCombo);
    BitBlt(hdc, in->left + (in->right - in->left - bm.bmWidth) / 2,
           in->top + (in->bottom - in->top - bm.bmHeight) / 2, bm.bmWidth, bm.bmHeight,
           hdcMem, 0, 0, bm.bmBitsPixel == 1 && bm.bmPlanes == 1 ? SRCAND : SRCCOPY);
    SelectObject(hdcMem, old);
    SetTextColor(hdc, tc);
    SetBkColor(hdc, bc);
}

/** @brief Draws the button (US34). @param b its rectangle, frame included */
static void paint_button(HDC hdc, const RECT *b)
{
    RECT in;
    int w, h;
    HBRUSH old;
    FrameRect(hdc, b, sysbrush[COLOR_WINDOWFRAME]);
    SetRect(&in, b->left + 1, b->top + 1, b->right - 1, b->bottom - 1);
    w = in.right - in.left;
    h = in.bottom - in.top;
    FillRect(hdc, &in, sysbrush[COLOR_BTNFACE]);
    old = SelectObject(hdc, sysbrush[COLOR_BTNHIGHLIGHT]);
    PatBlt(hdc, in.left, in.top, 1, h - 1, PATCOPY);
    PatBlt(hdc, in.left, in.top, w - 1, 1, PATCOPY);
    SelectObject(hdc, sysbrush[COLOR_BTNSHADOW]);
    PatBlt(hdc, in.right - 1, in.top, 1, h, PATCOPY);
    PatBlt(hdc, in.right - 2, in.top + 1, 1, h - 1, PATCOPY);
    PatBlt(hdc, in.left, in.bottom - 1, w, 1, PATCOPY);
    PatBlt(hdc, in.left + 1, in.bottom - 2, w - 1, 1, PATCOPY);
    SelectObject(hdc, old);
    paint_arrow(hdc, &in);
}

/**
 * @brief Has the owner draw the selection field.
 *
 * Observed on 3.1 with Control Panel's Color dialog: one WM_DRAWITEM,
 * ODA_DRAWENTIRE, the item 3 pixels in, T high, ending 2 pixels before the
 * button; with the focus ODS_SELECTED | ODS_FOCUS, without it neither.
 * @param h   the box
 * @param c   its state
 * @param hdc its DC
 * @param hl  whether the field is highlighted
 */
static void draw_owner_item(HWND h, PCB c, HDC hdc, BOOL hl)
{
    DRAWITEMSTRUCT di;
    di.CtlType = ODT_COMBOBOX;
    di.CtlID = GetWindowWord(h, GWW_ID);
    di.itemID = (UINT)cur_sel(c);
    di.itemAction = ODA_DRAWENTIRE;
    di.itemState = hl ? ODS_SELECTED | ODS_FOCUS : 0;
    di.hwndItem = h;
    di.hDC = hdc;
    SetRect(&di.rcItem, 3, 3, c->button.left - 2, 3 + c->T);
    di.itemData = di.itemID == FIELD_ITEM ? 0 : send_message(c->list, LB_GETITEMDATA, di.itemID, 0);
    send_message(parent_or_owner(h), WM_DRAWITEM, di.CtlID, (LPARAM)(DRAWITEMSTRUCT __far *)&di);
}

/**
 * @brief Draws a CBS_DROPDOWNLIST's selection field: 2 in from the frame, a
 *        pixel short of the button (US34).
 *
 * Highlighted with the focus, not while the list is down (US34 on 3.1). The
 * field is filled and the DC's colours set for an owner-drawn item too (US34
 * on 3.1: an owner whose FillRect does nothing gets the highlight all the
 * same), and the focus rectangle's dots take the colours (its dots black and
 * yellow over the highlight, every other one, not every one inverted).
 */
static void paint_field(HWND h, PCB c, HDC hdc)
{
    BOOL hl = c->focus && !c->dropped;
    LPSTR t;
    RECT f;
    SetRect(&f, 2, 2, c->button.left - 1, c->H - 2);
    FillRect(hdc, &f, sysbrush[hl ? COLOR_HIGHLIGHT : COLOR_WINDOW]);
    SetTextColor(hdc, syscolor[hl ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT]);
    SetBkColor(hdc, syscolor[hl ? COLOR_HIGHLIGHT : COLOR_WINDOW]);
    if (c->od) {
        draw_owner_item(h, c, hdc, hl);
        return;
    }
    SetBkMode(hdc, TRANSPARENT);
    t = item_text(c);
    if (t)
        ExtTextOut(hdc, 3, 3, ETO_CLIPPED, &f, t, lstr_len(t), NULL);
    item_free(t);
    if (hl)
        DrawFocusRect(hdc, &f);
}

/** @brief WM_PAINT. */
static void paint(HWND h, PCB c)
{
    PAINTSTRUCT ps;
    UINT k = kind(h);
    HDC hdc;
    HFONT old;
    RECT r;
    BeginPaint(h, &ps);
    hdc = ps.hdc;
    old = SelectObject(hdc, c->font ? c->font : GetStockObject(SYSTEM_FONT));
    GetClientRect(h, &r);
    /* not over the edit and a simple box's list (US34 on 3.1: a simple box
       given a font twice keeps its list's pixels) */
    exclude_child(h, hdc, c->edit);
    if (k == CBS_SIMPLE)
        exclude_child(h, hdc, c->list);
    FillRect(hdc, &r, sysbrush[COLOR_WINDOW]);
    if (k == CBS_DROPDOWNLIST) {
        r.bottom = c->H;
        FrameRect(hdc, &r, sysbrush[COLOR_WINDOWFRAME]);
    }
    if (k != CBS_SIMPLE)
        paint_button(hdc, &c->button);
    if (k == CBS_DROPDOWNLIST)
        paint_field(h, c, hdc);
    SelectObject(hdc, old);
    EndPaint(h, &ps);
}

/* ---- messages ---- */

/**
 * @brief Asks the owner for an owner-drawn box's text height: once, before
 *        the list is made (US34: item -1 offered 18, then the list's items).
 * @param h the box
 * @param t the height offered
 * @return the owner's
 */
static int measure_field(HWND h, int t)
{
    MEASUREITEMSTRUCT mi;
    mi.CtlType = ODT_COMBOBOX;
    mi.CtlID = GetWindowWord(h, GWW_ID);
    mi.itemID = FIELD_ITEM;
    mi.itemWidth = 0;
    mi.itemHeight = t;
    mi.itemData = 0;
    send_message(parent_or_owner(h), WM_MEASUREITEM, mi.CtlID, (LPARAM)(MEASUREITEMSTRUCT __far *)&mi);
    return mi.itemHeight;
}

/**
 * @brief The list's style.
 * @param s the box's; the scroll bar and owner-draw styles have the same
 *          bits in both
 */
static DWORD list_style(DWORD s)
{
    DWORD ls = WS_BORDER | LBS_NOTIFY |
               (s & (WS_VSCROLL | WS_HSCROLL | CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE));
    if (s & CBS_SORT)
        ls |= LBS_SORT;
    if (s & CBS_HASSTRINGS)
        ls |= LBS_HASSTRINGS;
    if (s & CBS_NOINTEGRALHEIGHT)
        ls |= LBS_NOINTEGRALHEIGHT;
    if (s & CBS_DISABLENOSCROLL)
        ls |= LBS_DISABLENOSCROLL;
    return ls;
}

/** @brief Makes the box's edit. @param s the box's style */
static HWND make_edit(HWND h, DWORD s, HINSTANCE hi)
{
    DWORD es = WS_CHILD | WS_VISIBLE;
    if (s & CBS_AUTOHSCROLL)
        es |= ES_AUTOHSCROLL;
    if (s & CBS_OEMCONVERT)
        es |= ES_OEMCONVERT;
    return create_window(0, "Edit", NULL, es, 0, 0, 0, 0, h, (HMENU)EDIT_ID, hi, NULL);
}

/** @brief Makes the box's list. @param s the box's style */
static HWND make_list(HWND h, DWORD s, HINSTANCE hi)
{
    RECT r;
    if (kind(h) == CBS_SIMPLE)
        return create_window(0, "ListBox", NULL, WS_CHILD | WS_VISIBLE | list_style(s),
                             0, 0, 0, 0, h, (HMENU)LIST_ID, hi, NULL);
    GetWindowRect(h, &r);
    return create_window(0, "ComboLBox", NULL, WS_POPUP | list_style(s),
                         r.left, r.bottom, r.right - r.left, 0, h, 0, hi, NULL);
}

/** @brief WM_CREATE. @return 0; -1 if the box can't be made */
static LRESULT create(HWND h, const CREATESTRUCT __far *cs)
{
    DWORD s = cs->style;
    HINSTANCE hi = cs->hInstance;
    PWND w;
    int t;
    PCB c = (PCB)LocalAlloc(LPTR, sizeof(CB));
    if (!c)
        return -1;
    SetWindowWord(h, 0, (WORD)c);
    /* the scroll bar styles are the list's, not the box's (US34: a simple
       box without WS_VSCROLL has a list without one) */
    w = valid_wnd(h);
    w->style &= ~(WS_VSCROLL | WS_HSCROLL);
    calc_client(w);
    c->od = (WORD)(s & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE));
    t = text_h(h, 0);
    if (c->od) {
        t = measure_field(h, t);
        if (!alive(h, c))
            return -1;
    }
    set_text_h(c, t);
    c->cy = cs->cy;
    if (kind(h) != CBS_DROPDOWNLIST)
        c->edit = make_edit(h, s, hi);
    c->list = make_list(h, s, hi);
    if (c->list)
        listbox_set_owner(c->list, h);
    /* a drop-down box is H high, whatever it was made (US34) */
    if (kind(h) != CBS_SIMPLE) {
        w = valid_wnd(h);
        w->rcWindow.bottom = w->rcWindow.top + c->H;
        calc_client(w);
    }
    layout(h, c);
    return 0;
}

/**
 * @brief Passes the list's owner-draw message to the parent as the box's own
 *        (3.1 SDK: CtlType ODT_COMBOBOX, the box's id and handle; US34:
 *        CtlType 3).
 * @param h   the box
 * @param msg WM_MEASUREITEM, WM_DRAWITEM, WM_COMPAREITEM or WM_DELETEITEM
 * @param lp  its structure; all four start with CtlType and CtlID
 * @return the parent's answer
 */
static LRESULT pass_owner_msg(HWND h, UINT msg, LPARAM lp)
{
    MEASUREITEMSTRUCT __far *any = (MEASUREITEMSTRUCT __far *)lp;
    UINT id = GetWindowWord(h, GWW_ID);
    any->CtlType = ODT_COMBOBOX;
    any->CtlID = id;
    if (msg == WM_DRAWITEM)
        ((DRAWITEMSTRUCT __far *)lp)->hwndItem = h;
    else if (msg == WM_COMPAREITEM)
        ((COMPAREITEMSTRUCT __far *)lp)->hwndItem = h;
    else if (msg == WM_DELETEITEM)
        ((DELETEITEMSTRUCT __far *)lp)->hwndItem = h;
    return send_message(parent_or_owner(h), msg, id, lp);
}

/** @brief WM_SETFONT: the box's height from the new font; an owner-drawn box
 *         keeps its own (US34). */
static void set_font(HWND h, PCB c, WPARAM wp, LPARAM lp)
{
    c->font = (HFONT)wp;
    if (c->edit)
        send_message(c->edit, WM_SETFONT, wp, lp);
    if (c->list)
        send_message(c->list, WM_SETFONT, wp, lp);
    if (!c->od)
        set_text_h(c, text_h(h, c->font));
    layout(h, c);
    if (LOWORD(lp))
        InvalidateRect(h, NULL, TRUE);
}

/**
 * @brief WM_LBUTTONDOWN on the box: the list opened or closed.
 *
 * The box has the mouse only until the button is released or the
 * pointer comes to the list (pointer_moved): the open list gets its clicks, its
 * scroll bar's too, itself (3.1, US67).
 */
static void button_down(HWND h, PCB c)
{
    if (c->dropped) {
        show_list(h, c, FALSE);
        return;
    }
    if (!c->focus)
        SetFocus(h);
    if (!alive(h, c))
        return;
    show_list(h, c, TRUE);
    if (alive(h, c) && c->dropped)
        SetCapture(h);
}

/** @brief WM_MOUSEMOVE: held down from the box onto the list, the button is the
 *         list's as if pressed there. */
static void pointer_moved(HWND h, PCB c, WPARAM wp, LPARAM lp)
{
    POINT pt;
    RECT lr;
    if (!c->dropped || GetCapture() != h)
        return;
    pt.x = (int)LOWORD(lp);
    pt.y = (int)HIWORD(lp);
    ClientToScreen(h, &pt);
    ScreenToClient(c->list, &pt);
    GetClientRect(c->list, &lr);
    if (!PtInRect(&lr, pt))
        return;
    ReleaseCapture();
    send_message(c->list, WM_LBUTTONDOWN, wp, MAKELONG(pt.x, pt.y));
}

/** @brief WM_KEYDOWN. Enter and Esc leave the list open (3.1, US67). */
static void key_down(HWND h, PCB c, WPARAM wp, LPARAM lp)
{
    switch (wp) {
    case VK_F4:
        show_list(h, c, !c->dropped);
        break;
    case VK_UP:
    case VK_DOWN:
        if (GetKeyState(VK_MENU) & KEY_DOWN) {
            show_list(h, c, !c->dropped);
            break;
        }
        /* fall through */
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
        /* the list moves and tells the box (LBN_SELCHANGE, from_child),
           which tells the parent once (3.1, US54; w16 told it a second time
           here: USER audit, H23) */
        send_message(c->list, WM_KEYDOWN, wp, lp);
        break;
    }
}

/**
 * @brief edit.c: a key in a CBS_DROPDOWN's or CBS_SIMPLE's edit that is the
 *        box's: Up, Down, Page Up, Page Down, F4, Alt+Up and Alt+Down (3.1
 *        SDK; US54).
 * @param h   the edit's parent
 * @param msg WM_KEYDOWN or WM_SYSKEYDOWN
 * @param wp  the key
 * @param lp  the message's
 * @return TRUE when the box took it
 */
BOOL combo_key(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (wp) {
    case VK_UP:
    case VK_DOWN:
        break;
    case VK_PRIOR:
    case VK_NEXT:
    case VK_F4:
        if (msg != WM_SYSKEYDOWN)
            break;
        /* fall through */
    default:
        return FALSE;
    }
    if (!is_combo(h))
        return FALSE;
    send_message(h, WM_KEYDOWN, wp, lp);
    return TRUE;
}

/**
 * @brief WM_COMMAND: a notification of the list's or the edit's.
 * @param h    the box
 * @param c    its state
 * @param from the window it is from
 * @param code its LBN_ or EN_ code
 */
static void from_child(HWND h, PCB c, HWND from, WORD code)
{
    if (from == c->list) {
        if (code == LBN_SELCHANGE || code == LBN_SELCANCEL) {
            /* a click closes the list first; one let go of outside it changes
               nothing, but the parent is told the same (3.1, US67) */
            if (code == LBN_SELCHANGE)
                sel_to_edit(h, c);
            if (listbox_clicked(from))
                show_list(h, c, FALSE);
            if (alive(h, c))
                notify(h, CBN_SELCHANGE);
            return;
        }
        if (code == LBN_DBLCLK) {
            notify(h, CBN_DBLCLK);
            return;
        }
    }
    if (!c->edit || from != c->edit)
        return;
    switch (code) {
    case EN_CHANGE:
    case EN_UPDATE:
        if (!c->quiet)          /* (US62) */
            notify(h, code == EN_UPDATE ? CBN_EDITUPDATE : CBN_EDITCHANGE);
        break;
    case EN_SETFOCUS:
        focus_came(h, c);
        break;
    case EN_KILLFOCUS:
        focus_left(h, c, edit_kill_to);
        break;
    }
}

/**
 * @brief The list's message for a CB_ message that is only passed on.
 * @return the LB_ message, 0 if msg is none of them
 */
static UINT list_msg(UINT msg)
{
    switch (msg) {
    case CB_ADDSTRING:       return LB_ADDSTRING;
    case CB_DIR:             return LB_DIR;
    case CB_INSERTSTRING:    return LB_INSERTSTRING;
    case CB_DELETESTRING:    return LB_DELETESTRING;
    case CB_GETCOUNT:        return LB_GETCOUNT;
    case CB_GETLBTEXT:       return LB_GETTEXT;
    case CB_GETLBTEXTLEN:    return LB_GETTEXTLEN;
    case CB_FINDSTRING:      return LB_FINDSTRING;
    /* (w16 left it to DefWindowProc, 0: COMMDLG's Font dialog, which looks
       each face up before adding it, found every face at item 0 of its empty
       list and showed none) */
    case CB_FINDSTRINGEXACT: return LB_FINDSTRINGEXACT;
    case CB_GETITEMDATA:     return LB_GETITEMDATA;
    case CB_SETITEMDATA:     return LB_SETITEMDATA;
    case CB_GETCURSEL:       return LB_GETCURSEL;
    }
    return 0;
}

/**
 * @brief The CB_ messages, and what is none of the box's.
 * @param h   the box
 * @param c   its state
 * @param msg the message
 * @param wp  its wParam
 * @param lp  its lParam
 * @return its result
 */
static LRESULT cb_message(HWND h, PCB c, UINT msg, WPARAM wp, LPARAM lp)
{
    UINT lb = list_msg(msg);
    LONG r;
    if (lb)
        return send_message(c->list, lb, wp, lp);
    switch (msg) {
    case CB_RESETCONTENT:
        send_message(c->list, LB_RESETCONTENT, 0, 0);
        if (c->edit)
            SetWindowText(c->edit, "");
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case CB_SETCURSEL:
        r = send_message(c->list, LB_SETCURSEL, wp, lp);
        /* the item chosen comes to the list's top (US34 on 3.1: item 1 of 5
           at the top of a simple box's list two items high) */
        if ((int)r >= 0)
            send_message(c->list, LB_SETTOPINDEX, (WPARAM)r, 0);
        sel_to_edit(h, c);
        return r;
    case CB_SELECTSTRING:
        r = send_message(c->list, LB_SELECTSTRING, wp, lp);
        sel_to_edit(h, c);
        return r;
    case CB_SHOWDROPDOWN:
        show_list(h, c, wp != 0);
        return 1;
    case CB_GETDROPPEDSTATE:
        return c->dropped;
    case CB_GETEDITSEL:
        return c->edit ? send_message(c->edit, EM_GETSEL, 0, 0) : CB_ERR;
    case CB_SETEDITSEL:
        return c->edit ? send_message(c->edit, EM_SETSEL, 0, lp) : CB_ERR;
    case CB_LIMITTEXT:
        return c->edit ? send_message(c->edit, EM_LIMITTEXT, wp, 0) : CB_ERR;
    case CB_GETITEMHEIGHT:
        /* the field's: the box's height (US34: an owner-drawn box answering
           10 to WM_MEASUREITEM is 16 high and says 16) */
        return wp == FIELD_ITEM ? c->H : send_message(c->list, LB_GETITEMHEIGHT, wp, 0);
    case CB_SETITEMHEIGHT:
        /* an item's: the list's, not its size (US34) */
        if (wp == FIELD_ITEM)
            set_field_height(h, c, LOWORD(lp));
        else
            send_message(c->list, LB_SETITEMHEIGHT, wp, lp);
        return CB_OKAY;
    case CB_GETDROPPEDCONTROLRECT:
        /* the box as made (US34) */
        GetWindowRect(h, (RECT __far *)lp);
        ((RECT __far *)lp)->bottom = ((RECT __far *)lp)->top + c->cy;
        return 1;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/** @brief The COMBOBOX class's window procedure. */
LRESULT WINAPI __loadds ComboBoxWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PCB c;
    if (!valid_wnd(h))
        return 0;
    if (msg == WM_CREATE)
        return create(h, (const CREATESTRUCT __far *)lp);
    c = cb_of(h);
    if (!c)
        return DefWindowProc(h, msg, wp, lp);
    switch (msg) {
    case WM_MEASUREITEM:
    case WM_DRAWITEM:
    case WM_COMPAREITEM:
    case WM_DELETEITEM:
        return pass_owner_msg(h, msg, lp);
    case WM_DESTROY:
        if (c->list && kind(h) != CBS_SIMPLE)
            DestroyWindow(c->list);
        return 0;
    case WM_NCDESTROY:
        LocalFree((HLOCAL)c);
        SetWindowWord(h, 0, 0);
        return 0;
    case WM_PAINT:
        paint(h, c);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (c->sizing)
            return 0;
        /* a drop-down box sized: the new height is the dropped control's
           (UNVERIFIED) */
        if (kind(h) != CBS_SIMPLE && (int)HIWORD(lp) != c->H)
            c->cy = (int)HIWORD(lp);
        layout(h, c);
        return 0;
    case WM_SETFONT:
        set_font(h, c, wp, lp);
        return 0;
    case WM_GETFONT:
        return (LONG)(WORD)c->font;
    case WM_SETFOCUS:
        if (c->edit)
            SetFocus(c->edit);  /* (its EN_SETFOCUS tells the parent: US67) */
        else
            focus_came(h, c);
        return 0;
    case WM_KILLFOCUS:
        focus_left(h, c, (HWND)wp);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN:
        button_down(h, c);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_MOUSEMOVE:
        pointer_moved(h, c, wp, lp);
        return 0;
    case WM_SYSKEYDOWN:
        /* Alt+Down or Alt+Up: the list opened or closed (3.1 SDK) */
        if (wp != VK_DOWN && wp != VK_UP)
            break;
        show_list(h, c, !c->dropped);
        return 0;
    case WM_KEYDOWN:
        key_down(h, c, wp, lp);
        return 0;
    case WM_CHAR:
        if (c->edit)
            return send_message(c->edit, msg, wp, lp);
        send_message(c->list, WM_CHAR, wp, lp);
        if (alive(h, c))
            sel_to_edit(h, c);
        return 0;
    case WM_COMMAND:
        from_child(h, c, (HWND)LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_SETTEXT:
    case WM_GETTEXT:
    case WM_GETTEXTLENGTH:
        if (c->edit)
            return send_message(c->edit, msg, wp, lp);
        /* a CBS_DROPDOWNLIST's length is -1 whatever is selected (US29 cb on
           3.1) */
        if (msg == WM_GETTEXTLENGTH)
            return -1;
        return msg == WM_GETTEXT ? get_text(c, (LPSTR)lp, wp) : 0;
    }
    return cb_message(h, c, msg, wp, lp);
}
