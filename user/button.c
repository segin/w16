/**
 * @file button.c
 * @brief The BUTTON and STATIC classes.
 *
 * Push buttons as Windows 3.1 draws them on VGA (measured, probe US4: the
 * OK button of a message box): a black border with its four corner
 * pixels left out (two pixels thick, only the outermost corners left out,
 * for the default button), inside it two pixels of ButtonHighlight on the
 * top and left and two of ButtonShadow on the bottom and right, meeting
 * diagonally, the face ButtonFace, the text centred, and with the focus a
 * dotted rectangle around the text. Check boxes and radio buttons use the
 * display driver's OBM_CHECKBOXES bitmap (14x13 cells).
 *
 * Window extra bytes (Windows 3.1's class has 3, US2): byte 0 the state
 * (BST_* check bits 0-1, 4 pushed, 8 focus), bytes 1-2 the font.
 */
#include "user.h"

/** A button's state. */
#define ST_CHECK    3
#define ST_PUSHED   4
#define ST_FOCUS    8

/** A style's low bits: the kind of button or static. */
#define TYPE_MASK   0x0F

/** A cell of OBM_CHECKBOXES, and what of it is the box. */
#define CELL_CX     14
#define CELL_CY     13
#define BOX_SIZE    13

/** A click by message (3.1, US54). */
#define BM_DOCLICK  0x0463

/** A button's font; a static's font and icon. */
#define BTN_FONT(w)    (*(HFONT __far *)(WND_EXTRA(w) + 1))
#define STATIC_FONT(w) (*(HFONT __far *)WND_EXTRA(w))
#define STATIC_ICON(w) (*(HICON __far *)(WND_EXTRA(w) + 2))

extern HWND hwndErrorBox;       /* msgbox.c: SysErrorBox's */

/** OBM_CHECKBOXES, loaded when first drawn. */
static HBITMAP bmChecks;
/** The font for gray_out. */
static HFONT gray_font;

/* ---- a button's state ---- */

/** @brief A button's state, ST_ bits. */
static BYTE state(HWND h)
{
    return (BYTE)(GetWindowWord(h, 0) & 0xFF);
}

/** @brief Sets a button's state. @param s ST_ bits */
static void set_state(HWND h, BYTE s)
{
    PWND w = valid_wnd(h);
    if (w)
        WND_EXTRA(w)[0] = s;
}

/** @brief A button's kind, a BS_ style. */
static UINT btype(HWND h)
{
    return (UINT)(GetWindowLong(h, GWL_STYLE) & TYPE_MASK);
}

/** @brief Whether a BS_ style is a radio button's. */
static BOOL is_radio(UINT type)
{
    return type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON;
}

/** @brief Whether a BS_ style is a three-state box's. */
static BOOL is_3state(UINT type)
{
    return type == BS_3STATE || type == BS_AUTO3STATE;
}

/* ---- drawing ---- */

/**
 * @brief The background brush for a control, by WM_CTLCOLOR.
 * @param h    the control
 * @param hdc  its DC; the parent may set its colours
 * @param type CTLCOLOR_BTN or CTLCOLOR_STATIC
 * @return the parent's brush, or DefWindowProc's
 */
static HBRUSH ctl_brush(HWND h, HDC hdc, int type)
{
    HWND p = GetParent(h);
    HBRUSH b = 0;
    if (p)
        b = (HBRUSH)(WORD)send_message(p, WM_CTLCOLOR, (WPARAM)hdc, MAKELONG(h, type));
    if (!b)
        b = (HBRUSH)(WORD)DefWindowProc(h, WM_CTLCOLOR, (WPARAM)hdc, MAKELONG(h, type));
    return b;
}

/** @brief Fills a rectangle with the DC's brush. */
static void fill(HDC hdc, int x, int y, int cx, int cy)
{
    PatBlt(hdc, x, y, cx, cy, PATCOPY);
}

/** @brief Fills one pixel. @param b the brush; a bad one draws nothing */
static void fill_pixel(HDC hdc, int x, int y, HBRUSH b)
{
    RECT r;
    SetRect(&r, x, y, x + 1, y + 1);
    FillRect(hdc, &r, b);
}

/** @brief GrayString's output function for a label: DrawText in the bitmap. */
static BOOL CALLBACK __loadds gray_out(HDC hdc, LPARAM data, int n)
{
    RECT r;
    SetRect(&r, 0, 0, LOWORD(n), 32767);
    SelectObject(hdc, gray_font);
    DrawText(hdc, (LPCSTR)data, -1, &r, DT_SINGLELINE | DT_LEFT | DT_TOP);
    return TRUE;
}

/**
 * @brief Draws a text grayed with GrayString's checkerboard, a disabled
 *        button's: it is not drawn in COLOR_GRAYTEXT (US4: "Radio 3", the
 *        "Gray" button).
 * @param rc  where
 * @param fmt DT_ flags; of them the place's count
 */
static void draw_gray(HDC hdc, LPSTR text, const RECT *rc, UINT fmt)
{
    RECT c;
    int x = rc->left, y = rc->top;
    SetRect(&c, 0, 0, 0, 0);
    DrawText(hdc, text, -1, &c, DT_CALCRECT | DT_SINGLELINE);
    if (fmt & DT_CENTER)
        x = (rc->left + rc->right - c.right) / 2;
    else if (fmt & DT_RIGHT)
        x = rc->right - c.right;
    if (fmt & DT_VCENTER)
        y = (rc->top + rc->bottom - c.bottom) / 2;
    /* the DC's font, taken by putting another in its place */
    gray_font = (HFONT)SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    SelectObject(hdc, gray_font);
    GrayString(hdc, NULL, (GRAYSTRINGPROC)gray_out, (LPARAM)text, c.right, x, y, c.right, c.bottom);
}

/**
 * @brief Draws a control's text with its mnemonic.
 *
 * A longer text than the buffer whole, as 3.1 shows it (a message box's: the
 * 7-Zip 16-bit installer's failure report, 377 characters; the buffer cut it
 * at 255, ending "...CreateGroup.\r\nWA").
 * @param h    the control
 * @param hdc  its DC
 * @param rc   where
 * @param fmt  DT_ flags
 * @param gray TRUE to gray it with GrayString
 */
static void draw_label(HWND h, HDC hdc, RECT *rc, UINT fmt, BOOL gray)
{
    char buf[256];
    LPSTR text = buf;
    HGLOBAL big = 0;
    int n = GetWindowTextLength(h);
    if (n >= (int)sizeof buf && (big = GlobalAlloc(GMEM_MOVEABLE, (DWORD)n + 1)) != 0)
        text = (LPSTR)GlobalLock(big);
    GetWindowText(h, text, big ? n + 1 : sizeof buf);
    if (gray)
        draw_gray(hdc, text, rc, fmt);
    else
        DrawText(hdc, text, -1, rc, fmt);
    if (big) {
        GlobalUnlock(big);
        GlobalFree(big);
    }
}

/**
 * @brief Measures a control's text as one line.
 * @param r receives its size, from 0,0
 * @return FALSE for an empty text
 */
static BOOL label_size(HWND h, HDC hdc, RECT *r)
{
    char text[256];
    GetWindowText(h, text, sizeof text);
    SetRect(r, 0, 0, 0, 0);
    DrawText(hdc, text, -1, r, DT_CALCRECT | DT_SINGLELINE);
    return text[0] != 0;
}

/** @brief Draws a dot of hard_dots. @param odd its screen x + y, odd: white */
static void hard_dot(HDC hdc, int x, int y, int odd)
{
    SetPixel(hdc, x, y, odd & 1 ? RGB(255, 255, 255) : RGB(0, 0, 0));
}

/**
 * @brief The focus rectangle in SysErrorBox's box: black and white dots
 *        (3.1, probe MBH), black where the screen's x + y is even.
 */
static void hard_dots(HWND h, HDC hdc, const RECT *r)
{
    int right = r->right - 1, bottom = r->bottom - 1, x, y, o;
    POINT p;
    p.x = p.y = 0;
    ClientToScreen(h, &p);
    o = p.x + p.y;
    for (x = r->left; x <= right; x++) {
        hard_dot(hdc, x, r->top, o + x + r->top);
        hard_dot(hdc, x, bottom, o + x + bottom);
    }
    for (y = r->top; y <= bottom; y++) {
        hard_dot(hdc, r->left, y, o + r->left + y);
        hard_dot(hdc, right, y, o + right + y);
    }
}

/* ---- the kinds of buttons ---- */

/**
 * @brief Draws a push button's border, without its corner pixels.
 *
 * The corners get the WM_CTLCOLOR brush (3.1, Win32s's property sheet in
 * W32PS: white corners, the default brush, on the sheet's face-coloured
 * client).
 * @param r     the button
 * @param thick TRUE for the default button's
 */
static void paint_border(HWND h, HDC hdc, const RECT *r, BOOL thick)
{
    HBRUSH b = ctl_brush(h, hdc, CTLCOLOR_BTN), old;
    int right = r->right - 1, bottom = r->bottom - 1, cx = r->right - r->left, cy = r->bottom - r->top;
    fill_pixel(hdc, r->left, r->top, b);
    fill_pixel(hdc, right, r->top, b);
    fill_pixel(hdc, r->left, bottom, b);
    fill_pixel(hdc, right, bottom, b);
    old = SelectObject(hdc, sysbrush[COLOR_WINDOWFRAME]);
    fill(hdc, r->left + 1, r->top, cx - 2, 1);
    fill(hdc, r->left + 1, bottom, cx - 2, 1);
    fill(hdc, r->left, r->top + 1, 1, cy - 2);
    fill(hdc, right, r->top + 1, 1, cy - 2);
    if (thick) {
        fill(hdc, r->left, r->top + 1, cx, 1);
        fill(hdc, r->left, bottom - 1, cx, 1);
        fill(hdc, r->left + 1, r->top, 1, cy);
        fill(hdc, right - 1, r->top, 1, cy);
    }
    SelectObject(hdc, old);
}

/** @brief Draws a push button's face and edges. @param r what is inside the
 *         border */
static void paint_face(HDC hdc, const RECT *r, BOOL pushed)
{
    int x = r->left, y = r->top, cx = r->right - x, cy = r->bottom - y, i;
    HBRUSH old = SelectObject(hdc, sysbrush[COLOR_BTNFACE]);
    fill(hdc, x, y, cx, cy);
    if (pushed) {
        /* UNVERIFIED: the pushed look (a shadow line top and left) */
        SelectObject(hdc, sysbrush[COLOR_BTNSHADOW]);
        fill(hdc, x, y, cx, 1);
        fill(hdc, x, y, 1, cy);
    } else {
        for (i = 0; i < 2; i++) {
            SelectObject(hdc, sysbrush[COLOR_BTNHIGHLIGHT]);
            fill(hdc, x, y + i, cx - 1 - i, 1);
            fill(hdc, x + i, y, 1, cy - 1 - i);
            SelectObject(hdc, sysbrush[COLOR_BTNSHADOW]);
            fill(hdc, r->right - 1 - i, y + i, 1, cy - i);
            fill(hdc, x + i, r->bottom - 1 - i, cx - i, 1);
        }
    }
    SelectObject(hdc, old);
}

/** @brief Draws a push button. */
static void paint_push(HWND h, HDC hdc)
{
    RECT r, in, c;
    BYTE s = state(h);
    BOOL pushed = (s & ST_PUSHED) != 0;
    BOOL hard = hwndErrorBox && PW(h)->hwndParent == hwndErrorBox;
    /* a push button with the focus has the default button's border too
       (US4: Push focused, OK still bold) */
    BOOL thick = btype(h) == BS_DEFPUSHBUTTON || (s & ST_FOCUS);
    int b = thick ? 2 : 1, cx, cy;
    GetClientRect(h, &r);
    paint_border(h, hdc, &r, thick);
    in = r;
    InflateRect(&in, -b, -b);
    paint_face(hdc, &in, pushed);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, syscolor[COLOR_BTNTEXT]);
    if (!hard)                  /* (SysErrorBox's: in the middle, MBH) */
        r.right -= 2;           /* centred left of the shadow (US4) */
    if (pushed)
        OffsetRect(&r, 1, 1);
    draw_label(h, hdc, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE, !IsWindowEnabled(h));
    if (!(s & ST_FOCUS))
        return;
    /* UNVERIFIED: the focus rectangle 2 pixels around the text (US4: 19 high
       with the system font) */
    label_size(h, hdc, &c);
    cx = c.right;
    cy = c.bottom;
    c.left = r.left + (r.right - r.left - cx) / 2 - 2;
    c.top = r.top + (r.bottom - r.top - cy) / 2 - 1;
    c.right = c.left + cx + 4;
    c.bottom = c.top + cy + 3;
    if (hard)
        hard_dots(h, hdc, &c);
    else
        DrawFocusRect(hdc, &c);
}

/**
 * @brief Draws a check box's or radio button's mark.
 *
 * OBM_CHECKBOXES has 4 columns and 3 rows of cells: rows check box, radio
 * button, three-state; columns unchecked, checked, pushed, pushed checked
 * (UNVERIFIED: the cell meanings). The box's inside is the background colour
 * WM_CTLCOLOR left (3.1, a property sheet page's face colour in W32PS).
 * @param x, y where
 * @param type the button's kind
 * @param s    its state
 */
static void paint_mark(HDC hdc, int x, int y, UINT type, BYTE s)
{
    int row = 0, col = ((s & ST_CHECK) ? 1 : 0) + ((s & ST_PUSHED) ? 2 : 0);
    COLORREF tc;
    HBITMAP old;
    if (is_radio(type))
        row = 1;
    else if (is_3state(type) && (s & ST_CHECK) == 2)
        row = 2, col = 1;
    if (!bmChecks)
        bmChecks = LoadBitmap(0, MAKEINTRESOURCE(OBM_CHECKBOXES));
    old = SelectObject(hdcMem, bmChecks);
    tc = SetTextColor(hdc, RGB(0, 0, 0));
    BitBlt(hdc, x, y, BOX_SIZE, BOX_SIZE, hdcMem, col * CELL_CX, row * CELL_CY, SRCCOPY);
    SetTextColor(hdc, tc);
    SelectObject(hdcMem, old);
}

/** @brief Draws a check box, a radio button or a three-state box. */
static void paint_check(HWND h, HDC hdc)
{
    RECT r, c;
    BYTE s = state(h);
    GetClientRect(h, &r);
    FillRect(hdc, &r, ctl_brush(h, hdc, CTLCOLOR_BTN));
    paint_mark(hdc, r.left, r.top + (r.bottom - r.top - BOX_SIZE) / 2, btype(h), s);
    /* the text one pixel lower and 5 right of the box (US4: a 20-pixel
       high check box, system font; UNVERIFIED as a rule) */
    r.left += BOX_SIZE + cxSysChar / 2 + 1;
    r.top += 2;
    SetBkMode(hdc, TRANSPARENT);
    draw_label(h, hdc, &r, DT_VCENTER | DT_SINGLELINE | DT_LEFT, !IsWindowEnabled(h));
    if (s & ST_FOCUS) {
        label_size(h, hdc, &c);
        OffsetRect(&c, r.left - 1, r.top + (r.bottom - r.top - c.bottom) / 2 - 1);
        c.right += 2;
        c.bottom += 2;
        DrawFocusRect(hdc, &c);
    }
}

/** @brief Draws a group box. */
static void paint_group(HWND h, HDC hdc)
{
    RECT r, t, gap;
    TEXTMETRIC tm;
    HBRUSH bg, old;
    int y;
    /* the line half the font's height down (US34 on 3.1: 6 in MS Sans
       Serif 8, 8 in the system font); the font before WM_CTLCOLOR */
    GetTextMetrics(hdc, &tm);
    GetClientRect(h, &r);
    y = r.top + tm.tmHeight / 2;
    bg = ctl_brush(h, hdc, CTLCOLOR_BTN);
    old = SelectObject(hdc, sysbrush[COLOR_WINDOWFRAME]);
    fill(hdc, r.left, y, r.right - r.left, 1);
    fill(hdc, r.left, r.bottom - 1, r.right - r.left, 1);
    fill(hdc, r.left, y, 1, r.bottom - y);
    fill(hdc, r.right - 1, y, 1, r.bottom - y);
    SelectObject(hdc, old);
    if (!label_size(h, hdc, &t))
        return;
    /* the text 9 pixels in and 3 down, the line cleared 2 pixels before and
       after it (US4, system font; UNVERIFIED for others) */
    OffsetRect(&t, r.left + 9, r.top + 3);
    SetRect(&gap, t.left - 2, r.top, t.right + 2, t.bottom);
    FillRect(hdc, &gap, bg);
    SetBkMode(hdc, TRANSPARENT);
    draw_label(h, hdc, &t, DT_SINGLELINE | DT_LEFT, !IsWindowEnabled(h));
}

/** @brief Has the parent draw an owner-drawn button. */
static void paint_owner(HWND h, HDC hdc)
{
    DRAWITEMSTRUCT di;
    BYTE s = state(h);
    di.CtlType = ODT_BUTTON;
    di.CtlID = GetWindowWord(h, GWW_ID);
    di.itemID = 0;
    di.itemAction = ODA_DRAWENTIRE;
    di.itemState = 0;
    if (s & ST_PUSHED)
        di.itemState |= ODS_SELECTED;
    if (s & ST_FOCUS)
        di.itemState |= ODS_FOCUS;
    if (!IsWindowEnabled(h))
        di.itemState |= ODS_DISABLED;
    di.hwndItem = h;
    di.hDC = hdc;
    GetClientRect(h, &di.rcItem);
    di.itemData = 0;
    send_message(GetParent(h), WM_DRAWITEM, di.CtlID, (LPARAM)(DRAWITEMSTRUCT __far *)&di);
}

/** @brief Draws a button. */
static void paint_button(HWND h, HDC hdc)
{
    PWND w = valid_wnd(h);
    HFONT f = w ? BTN_FONT(w) : 0, old = 0;
    if (f)
        old = SelectObject(hdc, f);
    switch (btype(h)) {
    case BS_PUSHBUTTON:
    case BS_DEFPUSHBUTTON:
        paint_push(h, hdc);
        break;
    case BS_GROUPBOX:
        paint_group(h, hdc);
        break;
    case BS_OWNERDRAW:
        paint_owner(h, hdc);
        break;
    default:
        paint_check(h, hdc);
    }
    if (f)
        SelectObject(hdc, old);
}

/** @brief Draws a button at once, if it shows. */
static void redraw(HWND h)
{
    HDC hdc;
    if (!IsWindowVisible(h))
        return;
    hdc = ctl_dc(h);
    paint_button(h, hdc);
    ReleaseDC(h, hdc);
}

/* ---- a button's behaviour ---- */

/** @brief Pushes a button or lets it up, and draws it. */
static void set_pushed(HWND h, BOOL pushed)
{
    BYTE s = state(h);
    set_state(h, (BYTE)(pushed ? s | ST_PUSHED : s & ~ST_PUSHED));
    redraw(h);
}

/** @brief Tells the parent. @param code a BN_ code */
static void notify(HWND h, WORD code)
{
    send_message(GetParent(h), WM_COMMAND, GetWindowWord(h, GWW_ID), MAKELONG(h, code));
}

/**
 * @brief Unchecks the other radio buttons of a button's group.
 *
 * At most as many steps as the parent has children: GetNextDlgGroupItem keeps
 * 64, and with more before h it never came back to h (USER audit, sweep).
 */
static void uncheck_others(HWND h)
{
    HWND p = GetParent(h), c = h;
    int guard = 0;
    if (!p)                             /* (its siblings would be all the programs' windows) */
        return;
    do {
        c = GetNextDlgGroupItem(p, c, FALSE);
        /* (a radio button: a listbox or edit with that style nibble got
           BM_SETCHECK, to them another message; USER audit, H22) */
        if (c != h && btype(c) == BS_AUTORADIOBUTTON &&
            (send_message(c, WM_GETDLGCODE, 0, 0) & DLGC_RADIOBUTTON))
            send_message(c, BM_SETCHECK, 0, 0);
    } while (c && c != h && ++guard < 1024);
}

/** @brief A click: an automatic button's check changes, the parent is told. */
static void clicked(HWND h)
{
    BYTE s = state(h), check = s & ST_CHECK;
    switch (btype(h)) {
    case BS_AUTOCHECKBOX:
        check = !check;
        break;
    case BS_AUTO3STATE:
        check = (BYTE)((check + 1) % 3);
        break;
    case BS_AUTORADIOBUTTON:
        uncheck_others(h);
        check = 1;
        break;
    }
    set_state(h, (BYTE)((s & ~ST_CHECK) | check));
    redraw(h);
    notify(h, BN_CLICKED);
}

/** @brief A click from the dialog manager (a mnemonic, an arrow key). */
void button_click(HWND h)
{
    char cls[16];
    GetClassName(h, cls, sizeof cls);
    if (!lstr_cmpi(cls, "Button"))
        clicked(h);
}

/**
 * @brief BM_SETCHECK: any non-zero value checks; 2 and up make a 3-state box
 *        indeterminate; push buttons and group boxes keep no check (3.1,
 *        US54).
 */
static void set_check(HWND h, WPARAM check)
{
    UINT type = btype(h);
    BYTE s = state(h), v = check != 0;
    if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON || type == BS_GROUPBOX)
        return;
    if (check >= 2 && is_3state(type))
        v = 2;
    set_state(h, (BYTE)((s & ~ST_CHECK) | v));
    if (v != (s & ST_CHECK))
        redraw(h);
}

/** @brief WM_GETDLGCODE's answer for a kind of button. */
static UINT dlg_code(UINT type)
{
    if (is_radio(type))
        return DLGC_BUTTON | DLGC_RADIOBUTTON;
    switch (type) {
    case BS_DEFPUSHBUTTON:
        return DLGC_BUTTON | DLGC_DEFPUSHBUTTON;
    case BS_PUSHBUTTON:
        return DLGC_BUTTON | DLGC_UNDEFPUSHBUTTON;
    case BS_GROUPBOX:
        return DLGC_STATIC;
    }
    return DLGC_BUTTON;
}

/** @brief WM_PAINT of a button. */
static void button_paint(HWND h)
{
    PAINTSTRUCT ps;
    BeginPaint(h, &ps);
    paint_button(h, ps.hdc);
    EndPaint(h, &ps);
}

/** @brief WM_MOUSEMOVE with the capture: pushed while the pointer is over the
 *         button. */
static void mouse_move(HWND h, LPARAM lp)
{
    RECT r;
    POINT pt;
    BOOL in;
    GetClientRect(h, &r);
    pt.x = (int)LOWORD(lp);
    pt.y = (int)HIWORD(lp);
    in = PtInRect(&r, pt);
    if (in != ((state(h) & ST_PUSHED) != 0))
        set_pushed(h, in);
}

/** @brief WM_CHAR: '+' and '=' check a box, '-' unchecks it. */
static void type_char(HWND h, WPARAM ch)
{
    UINT type = btype(h);
    if (ch != '+' && ch != '=' && ch != '-')
        return;
    if (type == BS_CHECKBOX || type == BS_AUTOCHECKBOX || is_3state(type)) {
        send_message(h, BM_SETCHECK, ch != '-', 0);
        notify(h, BN_CLICKED);
    }
}

/** @brief The BUTTON class's window procedure. */
LRESULT WINAPI __loadds ButtonWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    LRESULT r;
    BYTE s;
    if (!w)
        return 0;
    s = state(h);
    switch (msg) {
    case WM_CREATE:
        /* BS_USERBUTTON in a program marked for 3.10 is a push button
           (US18 on 3.1: made by such a program, by CreateWindow or a
           dialog template, it reads back 0; by one marked 3.00 it stays
           8. Terminal's status bar, Stop and Pause, are such buttons) */
        if ((w->style & TYPE_MASK) == BS_USERBUTTON &&
            K_GETEXPWINVER(K_GETEXEPTR(w->hInstance)) >= 0x030A)
            w->style &= ~(DWORD)TYPE_MASK;
        set_state(h, 0);
        return 0;
    case WM_PAINT:
        button_paint(h);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_ENABLE:
        redraw(h);
        return 0;
    case WM_SETTEXT:
        r = DefWindowProc(h, msg, wp, lp);
        redraw(h);
        return r;
    case WM_SETFONT:
        BTN_FONT(w) = (HFONT)wp;
        if (LOWORD(lp))
            redraw(h);
        return 0;
    case WM_GETFONT:
        return (LONG)(WORD)BTN_FONT(w);
    case WM_SETFOCUS:
        set_state(h, (BYTE)(s | ST_FOCUS));
        redraw(h);
        return 0;
    case WM_KILLFOCUS:
        set_state(h, (BYTE)(s & ~(ST_FOCUS | ST_PUSHED)));
        if (GetCapture() == h)
            ReleaseCapture();
        redraw(h);
        return 0;
    case WM_GETDLGCODE:
        return dlg_code(btype(h));
    case WM_NCHITTEST:
        /* a group box lets the mouse through to what it frames (on 3.1 the
           controls inside a group box that comes first in the dialog
           template take clicks: Control Panel's Keyboard, Mouse, Desktop,
           Color dialogs, Microsoft's MAIN.CPL as w16's) */
        if (btype(h) == BS_GROUPBOX)
            return HTTRANSPARENT;
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        if (btype(h) == BS_GROUPBOX)
            return 0;
        SetFocus(h);
        SetCapture(h);
        set_pushed(h, TRUE);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == h)
            mouse_move(h, lp);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h) {
            ReleaseCapture();
            set_pushed(h, FALSE);
            if (s & ST_PUSHED)
                clicked(h);
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_SPACE && !(s & ST_PUSHED))
            set_pushed(h, TRUE);
        return 0;
    case WM_KEYUP:
        if (wp == VK_SPACE && (s & ST_PUSHED)) {
            set_pushed(h, FALSE);
            clicked(h);
        }
        return 0;
    case WM_CHAR:
        type_char(h, wp);
        return 0;
    case BM_GETCHECK:
        return s & ST_CHECK;
    case BM_SETCHECK:
        set_check(h, wp);
        return 0;
    case BM_DOCLICK:
        /* WM_LBUTTONDOWN and WM_LBUTTONUP at 0,0 (3.1, US54: the parent has
           BN_CLICKED before SendMessage returns) */
        send_message(h, WM_LBUTTONDOWN, 0, 0);
        if (valid_wnd(h))
            send_message(h, WM_LBUTTONUP, 0, 0);
        return 0;
    case BM_GETSTATE:
        return s;
    case BM_SETSTATE:
        set_pushed(h, wp != 0);
        return 0;
    case BM_SETSTYLE:
        w->style = (w->style & ~(DWORD)TYPE_MASK) | (wp & TYPE_MASK);
        if (LOWORD(lp))
            redraw(h);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/* ---- STATIC: extra bytes 0-1 the font, 2-3 the icon (US2: 6 bytes) ---- */

/**
 * @brief The icon an SS_ICON control's text names.
 *
 * An icon not the program's own is a system one (3.1: Program Manager's Exit
 * dialog names icon 32516 and shows IDI_ASTERISK); "#n" is n.
 * @param hinst the program
 * @param name  the text, or a number (MAKEINTRESOURCE); NULL for none
 * @return the icon, 0 if there is none
 */
static HICON named_icon(HINSTANCE hinst, LPCSTR name)
{
    HICON ic;
    LPCSTR s;
    WORD n = 0;
    if (!name)
        return 0;
    ic = LoadIcon(hinst, name);
    if (!ic && HIWORD((DWORD)name) && *name == '#') {
        for (s = name + 1; *s >= '0' && *s <= '9'; s++)
            n = n * 10 + (*s - '0');
        name = MAKEINTRESOURCE(n);
        ic = LoadIcon(hinst, name);
    }
    return ic ? ic : LoadIcon(0, name);
}

/** @brief Makes an SS_ICON control an icon's size. */
static void size_to_icon(HWND h)
{
    SetWindowPos(h, 0, 0, 0, sysmet[SM_CXICON], sysmet[SM_CYICON],
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/**
 * @brief Draws a static's text.
 *
 * Disabled: in the system's gray, with its lines, not GrayString's pattern as
 * a button's; a simple one looks as ever (US59).
 * @param type its SS_ style
 * @param r    its client area
 */
static void static_text(HWND h, PWND w, HDC hdc, UINT type, RECT *r)
{
    HBRUSH bg = ctl_brush(h, hdc, CTLCOLOR_STATIC);
    UINT fmt = DT_EXPANDTABS;
    BOOL gray = FALSE;
    COLORREF ink, dim = 0;
    switch (type) {
    case SS_LEFT:   fmt |= DT_LEFT | DT_WORDBREAK; break;
    case SS_CENTER: fmt |= DT_CENTER | DT_WORDBREAK; break;
    case SS_RIGHT:  fmt |= DT_RIGHT | DT_WORDBREAK; break;
    case SS_SIMPLE: fmt |= DT_LEFT | DT_SINGLELINE; break;
    }
    if (w->style & SS_NOPREFIX)
        fmt |= DT_NOPREFIX;
    if (type != SS_SIMPLE) {
        FillRect(hdc, r, bg);
        if (!IsWindowEnabled(h)) {
            dim = GetSysColor(COLOR_GRAYTEXT);
            gray = !dim;
        }
    }
    SetBkMode(hdc, TRANSPARENT);
    if (dim)
        ink = SetTextColor(hdc, dim);
    draw_label(h, hdc, r, fmt, gray);
    if (dim)
        SetTextColor(hdc, ink);
}

/** @brief WM_PAINT of a static. */
static void static_paint(HWND h, PWND w, UINT type)
{
    PAINTSTRUCT ps;
    RECT r;
    HDC hdc = BeginPaint(h, &ps);
    HFONT f = STATIC_FONT(w), old = 0;
    GetClientRect(h, &r);
    if (f)
        old = SelectObject(hdc, f);
    switch (type) {
    case SS_LEFT:
    case SS_CENTER:
    case SS_RIGHT:
    case SS_LEFTNOWORDWRAP:
    case SS_SIMPLE:
        static_text(h, w, hdc, type, &r);
        break;
    case SS_ICON:
        FillRect(hdc, &r, ctl_brush(h, hdc, CTLCOLOR_STATIC));
        if (STATIC_ICON(w))
            DrawIcon(hdc, 0, 0, STATIC_ICON(w));
        break;
    case SS_BLACKRECT:  FillRect(hdc, &r, sysbrush[COLOR_WINDOWFRAME]); break;
    case SS_GRAYRECT:   FillRect(hdc, &r, sysbrush[COLOR_BACKGROUND]); break;
    case SS_WHITERECT:  FillRect(hdc, &r, sysbrush[COLOR_WINDOW]); break;
    case SS_BLACKFRAME: FrameRect(hdc, &r, sysbrush[COLOR_WINDOWFRAME]); break;
    case SS_GRAYFRAME:  FrameRect(hdc, &r, sysbrush[COLOR_BACKGROUND]); break;
    case SS_WHITEFRAME: FrameRect(hdc, &r, sysbrush[COLOR_WINDOW]); break;
    }
    if (f)
        SelectObject(hdc, old);
    EndPaint(h, &ps);
}

/** @brief The STATIC class's window procedure. */
LRESULT WINAPI __loadds StaticWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    UINT type;
    LRESULT r;
    if (!w)
        return 0;
    type = (UINT)(w->style & TYPE_MASK);
    switch (msg) {
    case WM_CREATE:
        if (type == SS_ICON) {
            const CREATESTRUCT __far *cs = (const CREATESTRUCT __far *)lp;
            HICON ic = named_icon(cs->hInstance, cs->lpszName);
            STATIC_ICON(w) = ic;
            /* the icon's size once it has one: here or by STM_SETICON (3.1,
               US54: made with "" it keeps its size, 32 x 32 after
               STM_SETICON; W32OD: OLEDLG's icon statics, given theirs by
               STM_SETICON, 32 x 32 where their units made 32 x 33) */
            if (ic)
                size_to_icon(h);
        }
        return 0;
    case WM_PAINT:
        static_paint(h, w, type);
        return 0;
    case WM_ERASEBKGND:
        return 0;               /* (3.1, US54; WM_PAINT fills it) */
    case WM_SETTEXT:
        r = DefWindowProc(h, msg, wp, lp);
        InvalidateRect(h, NULL, TRUE);
        return r;
    case WM_ENABLE:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_SETFONT:
        STATIC_FONT(w) = (HFONT)wp;
        if (LOWORD(lp))
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LONG)(WORD)STATIC_FONT(w);
    case STM_SETICON:
        r = (LONG)(WORD)STATIC_ICON(w);
        STATIC_ICON(w) = (HICON)wp;
        size_to_icon(h);
        InvalidateRect(h, NULL, TRUE);
        return r;
    case STM_GETICON:
        return (LONG)(WORD)STATIC_ICON(w);
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_GETDLGCODE:
        return DLGC_STATIC;
    }
    return DefWindowProc(h, msg, wp, lp);
}
