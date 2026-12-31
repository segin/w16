/**
 * @file dlg.c
 * @brief Dialog boxes: templates, the dialog manager (DefDlgProc, class
 *        #32770), modal and modeless dialogs, IsDialogMessage, dialog items.
 *
 * Template format (3.1 SDK, DLGTEMPLATE): style (DWORD), item count
 * (BYTE), x, y, cx, cy (dialog units), menu (0, FFh + ordinal, or a
 * string), class (0 or a string), caption, and with DS_SETFONT a point
 * size and a face name; then each item: x, y, cx, cy, id, style (DWORD),
 * class (80h-85h: Button, Edit, Static, ListBox, ScrollBar, ComboBox, or a
 * string), text (FFh + ordinal or a string), and a count of extra bytes
 * that follow. Dialog units: x * cxChar / 4, y * cyChar / 8 with the
 * dialog font's base units (10.4).
 *
 * #32770's window extra bytes (Windows 3.1: 30, US2; DLGWINDOWEXTRA): w16
 * keeps the result, the dialog procedure, the font, the default id and
 * flags in them; DWL_MSGRESULT (0), DWL_DLGPROC (4) and DWL_USER (8) are
 * the SDK's.
 */
#include "user.h"

/** Where #32770 keeps what in its window extra bytes. */
#define DW_RESULT   0           /* DWL_MSGRESULT */
#define DW_PROC     4           /* DWL_DLGPROC */
#define DW_USER     8           /* DWL_USER */
#define DW_FONT     12
#define DW_ENDED    14          /* EndDialog was called */
#define DW_ENDCODE  16
#define DW_DEFID    18
#define DW_FOCUS    20          /* the item that had the focus */
#define DW_CX       22          /* base units */
#define DW_CY       24
#define DW_MODAL    26          /* IS_ bits */
#define DW_EDITSEG  28          /* the edit controls' segment (no DS_LOCALEDIT) */

/** DW_MODAL: a modal dialog; EndDialog enables its owner again (it was
 *  enabled before); it is system modal. */
#define IS_MODAL    1
#define IS_ENABLING  2
#define IS_SYSTEM   4

#define DIALOG_CLASS MAKEINTRESOURCE(32770)
/** A template's bytes: a string that is FFh is an ordinal, two more bytes; a
 *  class of 80h and up is one of USER's. */
#define T_ORDINAL   0xFF
#define T_CLASS     0x80
/** The sizes of a template's header and of an item's, up to their strings. */
#define HEADER_SIZE 13
#define ITEM_SIZE   14
/** The key state's bit for a key that is down. */
#define KEY_DOWN    0x8000

/** A template's header, read. */
typedef struct {
    DWORD  style;
    int    n;                   /* how many items */
    int    x, y, cx, cy;        /* dialog units */
    LPCSTR menu, cls;           /* NULL for none */
    LPCSTR caption;
    LPCSTR face;                /* DS_SETFONT's, NULL without */
    int    pts;
} HEADER;

/** An item of a template, read. */
typedef struct {
    int    x, y, cx, cy;        /* dialog units */
    UINT   id;
    DWORD  style;
    LPCSTR cls, text;
    const BYTE __far *extra;    /* its extra bytes, NULL for none */
} ITEM;

/** What is left of a template's segment. */
typedef struct {
    const BYTE __far *p;
    DWORD left;
} REST;

HANDLE edit_segment(void);      /* edit.c */
extern LRESULT WINAPI __loadds EditWndProc(HWND, UINT, WPARAM, LPARAM);
void button_click(HWND h);      /* button.c */

/**
 * @brief Frees what a dialog that goes has (win.c, after its children): its edit
 *        controls' segment (3.1: GlobalSize 0 after DestroyWindow, US20), and the
 *        font made for DS_SETFONT (it stayed, a GDI object per dialog: USER
 *        audit, C12; the only font DW_FONT holds is that one).
 */
void dlg_free_editseg(HWND h)
{
    HANDLE g = (HANDLE)GetWindowWord(h, DW_EDITSEG);
    HFONT f = (HFONT)GetWindowWord(h, DW_FONT);
    if (g) {
        SetWindowWord(h, DW_EDITSEG, 0);
        GlobalFree(g);
    }
    if (f) {
        SetWindowWord(h, DW_FONT, 0);
        DeleteObject(f);
    }
}

/* ---- dialog units ---- */

/**
 * @brief A font's dialog base units (also LB_SETTABSTOPS's: listbox.c).
 * @param f      the font, 0 for the system font
 * @param cx, cy receive them: the average width, the height
 */
void font_base(HFONT f, int *cx, int *cy)
{
    static char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    TEXTMETRIC tm;
    HFONT old;
    if (!f) {
        *cx = cxSysChar;
        *cy = cySysChar;
        return;
    }
    old = SelectObject(hdcScreen, f);
    GetTextMetrics(hdcScreen, &tm);
    *cy = tm.tmHeight;
    *cx = (LOWORD(GetTextExtent(hdcScreen, letters, 52)) / 26 + 1) / 2;
    SelectObject(hdcScreen, old);
}

/**
 * @brief Dialog units in pixels: v * u / d rounded to the nearest, as MulDiv (US4:
 *        a Run dialog with base units 7 x 13 puts x 6, y 20 at 11, 33).
 * @param v the length @param u the base unit @param d 4 across, 8 down
 */
static int du(int v, int u, int d)
{
    long p = (long)v * u;
    return (int)(p >= 0 ? (p + d / 2) / d : -((-p + d / 2) / d));
}

/** @brief USER.103. A bad RECT is left as it was (3.1, US27). */
void WINAPI MapDialogRect(HWND h, RECT __far *rp)
{
    int cx = GetWindowWord(h, DW_CX), cy = GetWindowWord(h, DW_CY);
    RECT a, *r = &a;
    if (gp_copy(&a, rp, sizeof a) != sizeof a)
        return;
    if (!cx)
        cx = cxSysChar, cy = cySysChar;
    r->left = du(r->left, cx, 4);
    r->right = du(r->right, cx, 4);
    r->top = du(r->top, cy, 8);
    r->bottom = du(r->bottom, cy, 8);
    gp_copy(rp, &a, sizeof a);
}

/* ---- the dialog manager ---- */
/** @brief Calls a dialog's procedure. @param handled receives whether it
 *         answered TRUE @return its answer, 0 without one */
static LONG call_dlgproc(HWND h, UINT msg, WPARAM wp, LPARAM lp, BOOL *handled)
{
    DLGPROC f = (DLGPROC)GetWindowLong(h, DW_PROC);
    PWND w = valid_wnd(h);
    LONG r;
    *handled = FALSE;
    if (!f || app_exit_skips(w, (FARPROC)f))    /* msg.c: its task ends */
        return 0;
    r = call_wndproc((WNDPROC)f, w ? (WORD)w->hInstance : 0, h, msg, wp, lp);
    *handled = LOWORD(r) != 0;
    return r;
}

/** @brief Whether the Tab key goes to an item. */
static BOOL is_tab_stop(HWND c)
{
    return (GetWindowLong(c, GWL_STYLE) & (WS_TABSTOP | WS_VISIBLE | WS_DISABLED)) ==
           (WS_TABSTOP | WS_VISIBLE);
}

/** @brief Whether an item can be used now. */
static BOOL usable(HWND c)
{
    return IsWindowVisible(c) && IsWindowEnabled(c);
}

/** @brief A dialog's first tab stop, 0 for none. */
static HWND first_tab(HWND dlg)
{
    HWND c = GetWindow(dlg, GW_CHILD);
    while (c && !is_tab_stop(c))
        c = GetWindow(c, GW_HWNDNEXT);
    return c;
}

/** @brief Whether an item is a button of a BS_ kind. */
static BOOL is_button_type(HWND c, UINT type)
{
    char cls[16];
    GetClassName(c, cls, sizeof cls);
    return !lstrcmpi(cls, "Button") && (GetWindowLong(c, GWL_STYLE) & 0x0F) == type;
}

/** @brief Gives an item the focus; an edit control's text is selected.
 *         @param c the item, or 0 */
static void set_dlg_focus(HWND c)
{
    char cls[16];
    if (!c)
        return;
    SetFocus(c);
    GetClassName(c, cls, sizeof cls);
    if (!lstrcmpi(cls, "Edit"))
        SendMessage(c, EM_SETSEL, 0, MAKELONG(0, 0xFFFE));
}

/**
 * @brief Makes the default push button follow the focus among push buttons.
 * @param focus the item that has it, or 0
 */
static void update_default(HWND dlg, HWND focus)
{
    HWND c, def = GetDlgItem(dlg, GetWindowWord(dlg, DW_DEFID));
    BOOL push = focus && (is_button_type(focus, BS_PUSHBUTTON) ||
                          is_button_type(focus, BS_DEFPUSHBUTTON));
    for (c = GetWindow(dlg, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        BOOL want = push ? c == focus : c == def;
        if (is_button_type(c, want ? BS_PUSHBUTTON : BS_DEFPUSHBUTTON))
            SendMessage(c, BM_SETSTYLE, want ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
    }
}

/** @brief Whether a message's result is the dialog procedure's own answer, not
 *         DWL_MSGRESULT. */
static BOOL answers_itself(UINT msg)
{
    switch (msg) {
    case WM_CTLCOLOR:
    case WM_COMPAREITEM:
    case WM_VKEYTOITEM:
    case WM_CHARTOITEM:
    case WM_QUERYDRAGICON:
        return TRUE;
    }
    return FALSE;
}

/** @brief WM_ACTIVATE: the focus kept as the dialog is left, given back as it
 *         is active again. */
static void dlg_activate(HWND h, WPARAM wp, LPARAM lp)
{
    if (LOWORD(wp) == WA_INACTIVE) {
        if (hwndFocus && IsChild(h, hwndFocus))
            SetWindowWord(h, DW_FOCUS, (WORD)hwndFocus);
    } else if (hwndFocusPending && IsChild(h, hwndFocusPending)) {
        /* activated by a SetFocus to one of its controls: that one
           gets it, not the first tab stop (3.1: Character Map sets
           the focus to its character grid in WM_INITDIALOG and
           answers FALSE; w16's dialog gave it to the font box first,
           and Character Map drew its status line for that through a
           DC of the screen before its window was up: a stray "F" at
           12,175 on the desktop, boot-test case icons) */
        SetWindowWord(h, DW_FOCUS, (WORD)hwndFocusPending);
    } else if (!HIWORD(lp))
        send_message(h, WM_SETFOCUS, 0, 0);
}

/**
 * @brief USER.308: the dialog class's window procedure.
 * @return 0 for no window, nothing called (3.1, US50)
 */
LRESULT WINAPI DefDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    BOOL handled;
    HBRUSH b;
    HWND c;
    RECT rc;
    LONG r;
    if (!IsWindow(h))
        return 0;
    SetWindowLong(h, DW_RESULT, 0);
    r = call_dlgproc(h, msg, wp, lp, &handled);
    if (msg == WM_INITDIALOG)   /* without a dialog procedure: TRUE, the focus as usual */
        return GetWindowLong(h, DW_PROC) ? r : TRUE;
    if (handled)
        return answers_itself(msg) ? r : GetWindowLong(h, DW_RESULT);
    switch (msg) {
    case WM_ERASEBKGND:
        b = (HBRUSH)(WORD)send_message(h, WM_CTLCOLOR, wp, MAKELONG(h, CTLCOLOR_DLG));
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, b ? b : sysbrush[COLOR_WINDOW]);
        return 1;
    case WM_SETFOCUS:
        c = (HWND)GetWindowWord(h, DW_FOCUS);
        set_dlg_focus(c && IsChild(h, c) ? c : first_tab(h));
        return 0;
    case WM_ACTIVATE:
        dlg_activate(h, wp, lp);
        return 0;
    case WM_CLOSE:
        c = GetDlgItem(h, IDCANCEL);
        if (!c || IsWindowEnabled(c))
            PostMessage(h, WM_COMMAND, IDCANCEL, MAKELONG(c, BN_CLICKED));
        return 0;
    case WM_NEXTDLGCTL:
        c = lp ? (HWND)wp : GetNextDlgTabItem(h, hwndFocus, wp != 0);
        set_dlg_focus(c);
        update_default(h, c);
        return 0;
    case DM_GETDEFID:
        return MAKELONG(GetWindowWord(h, DW_DEFID), DC_HASDEFID);
    case DM_SETDEFID:
        SetWindowWord(h, DW_DEFID, wp);
        update_default(h, hwndFocus);
        return 1;
    case WM_GETFONT:
        return GetWindowWord(h, DW_FONT);
    }
    return DefWindowProc(h, msg, wp, lp);
}

/** @brief DefDlgProc, for the class. */
LRESULT WINAPI U_DEFDLGPROC(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefDlgProc(h, msg, wp, lp);
}

/* ---- templates ---- */

/** @brief Passes n bytes. @return FALSE if there are not so many */
static BOOL skip(REST *r, WORD n)
{
    if (r->left < n)
        return FALSE;
    r->p += n;
    r->left -= n;
    return TRUE;
}

/** @brief Passes a string and its NUL. @return FALSE if it does not end */
static BOOL skip_string(REST *r)
{
    while (r->left && *r->p)
        r->p++, r->left--;
    return skip(r, 1);
}

/** @brief Passes a string or an ordinal. */
static BOOL skip_name(REST *r)
{
    return r->left && *r->p == T_ORDINAL ? skip(r, 3) : skip_string(r);
}

/** @brief Passes an item. */
static BOOL skip_item(REST *r)
{
    if (!skip(r, ITEM_SIZE) || !r->left)
        return FALSE;
    if (!(*r->p & T_CLASS ? skip(r, 1) : skip_string(r)) || !skip_name(r) || !r->left)
        return FALSE;
    return skip(r, 1 + *r->p);          /* the extra bytes, after their count */
}

/**
 * @brief Whether a template can be read to its end within its segment:
 *        the header, the menu, class, caption and font, and each item (its 14
 *        bytes, class, text and extra bytes), the strings to their NULs.
 *        create_dialog reads all of it with no checks of its own.
 */
static BOOL template_fits(const BYTE __far *t)
{
    DWORD limit = seg_limit(FP_SEG(t));
    REST r;
    int n;
    r.p = t;
    r.left = limit && FP_OFF(t) <= limit ? limit - FP_OFF(t) + 1 : 0;
    if (!skip(&r, HEADER_SIZE) || !skip_name(&r) || !skip_string(&r) || !skip_string(&r))
        return FALSE;
    if ((*(const DWORD __far *)t & DS_SETFONT) && (!skip(&r, 2) || !skip_string(&r)))
        return FALSE;
    for (n = t[4]; n > 0; n--)
        if (!skip_item(&r))
            return FALSE;
    return TRUE;
}

/** @brief Reads a string. @param out receives it @return what follows it */
static const BYTE __far *read_string(const BYTE __far *p, LPCSTR *out)
{
    *out = (LPCSTR)p;
    while (*p)
        p++;
    return p + 1;
}

/** @brief Reads a string or an ordinal (MAKEINTRESOURCE). */
static const BYTE __far *read_name(const BYTE __far *p, LPCSTR *out)
{
    if (*p != T_ORDINAL)
        return read_string(p, out);
    *out = MAKEINTRESOURCE(*(const WORD __far *)(p + 1));
    return p + 3;
}

/** @brief Reads a template's header. @return its first item */
static const BYTE __far *read_header(const BYTE __far *t, HEADER *d)
{
    const int __far *v = (const int __far *)(t + 5);
    const BYTE __far *p = t + HEADER_SIZE;
    d->style = *(const DWORD __far *)t;
    d->n = t[4];
    d->x = v[0];
    d->y = v[1];
    d->cx = v[2];
    d->cy = v[3];
    d->menu = d->cls = d->face = NULL;
    d->pts = 0;
    if (*p)
        p = read_name(p, &d->menu);
    else
        p++;
    if (*p)
        p = read_string(p, &d->cls);
    else
        p++;
    p = read_string(p, &d->caption);
    if (d->style & DS_SETFONT) {
        d->pts = *(const WORD __far *)p;
        p = read_string(p + 2, &d->face);
        if (!lstr_cmpi(d->face, "Helv"))
            d->face = "MS Sans Serif";
    }
    return p;
}

/** @brief The class an item's class byte names. */
static LPCSTR class_name(BYTE c)
{
    switch (c) {
    case 0x80: return "Button";
    case 0x81: return "Edit";
    case 0x83: return "ListBox";
    case 0x84: return "ScrollBar";
    case 0x85: return "ComboBox";
    }
    return "Static";                    /* 82h */
}

/** @brief Reads an item. @return the next one */
static const BYTE __far *read_item(const BYTE __far *p, ITEM *it)
{
    const int __far *v = (const int __far *)p;
    BYTE n;
    it->x = v[0];
    it->y = v[1];
    it->cx = v[2];
    it->cy = v[3];
    it->id = v[4];
    it->style = *(const DWORD __far *)(p + 10);
    p += ITEM_SIZE;
    if (*p & T_CLASS)
        it->cls = class_name(*p++);
    else
        p = read_string(p, &it->cls);
    p = read_name(p, &it->text);
    n = *p++;
    it->extra = n ? p : NULL;
    return p + n;
}

/* ---- a dialog made ---- */

/**
 * @brief Makes a dialog's font.
 *
 * The height rounded, and "Helv" made "MS Sans Serif" (read_header; 3.1:
 * Terminal's dialogs, 8-point Helv in their templates, have a font whose
 * LOGFONT reads MS Sans Serif, height -11; w16 kept Helv and truncated 10.67 to
 * -10). A face the system does not have: the System face at that height (US48
 * on 3.1: "MS Shell Dlg" and "No Such Face" at 8 points give a font whose face
 * is System, 16 high, base units 8 x 16; 7-Zip's installer's template names "MS
 * Shell Dlg", and w16 had the mapper's nearest face, a smaller dialog in
 * another letter).
 */
static HFONT dialog_font(LPCSTR face, int pts)
{
    LOGFONT lf;
    char got[LF_FACESIZE];
    HFONT f, old;
    fmemset(&lf, 0, sizeof lf);
    lf.lfHeight = -((pts * GetDeviceCaps(hdcScreen, LOGPIXELSY) + 36) / 72);
    lf.lfWeight = FW_BOLD;              /* UNVERIFIED: 3.1 dialog fonts are bold */
    lstr_cpyn(lf.lfFaceName, face, LF_FACESIZE);
    f = CreateFontIndirect(&lf);
    if (!f)
        return 0;
    old = SelectObject(hdcScreen, f);
    got[0] = 0;
    GetTextFace(hdcScreen, sizeof got, got);
    SelectObject(hdcScreen, old);
    if (!lstr_cmpi(got, lf.lfFaceName))
        return f;
    DeleteObject(f);
    lstr_cpyn(lf.lfFaceName, "System", LF_FACESIZE);
    return CreateFontIndirect(&lf);
}

/**
 * @brief Makes a dialog's client rectangle its window's.
 *
 * A dialog frame for DS_MODALFRAME or WS_DLGFRAME without WS_BORDER; WS_CAPTION
 * (WS_BORDER | WS_DLGFRAME) alone is a border, as for any window (adjust_rect,
 * defwnd.c): Calculator's template, 00CA0000h at 310,65 for 240 x 158 units,
 * comes up on 3.1 at 154,110, 261 x 269 (probe TM1, ARCHITECTURE.md 15.5); with
 * a dialog frame w16 had it at 150,106, 265 x 276. The same with DS_SETFONT
 * (TM4: Character Map's template, 16,34, 611 x 213; US33 dlgf: child and popup
 * templates with and without a font, 175 x 98 of client in 177 x 119 for a
 * caption). Until 2026-11-20 w16 gave a DS_SETFONT template with a caption a
 * dialog frame's size around a border's frame, 8 pixels too wide and too high:
 * QuickTime's Control Panel, whose pages are such child templates whose size it
 * makes its own, came 8 pixels bigger each way (tests/qtcpl.sh). Top-level
 * dialogs as well: the stray glyph Character Map left on the desktop with its
 * window there came from the focus (DefDlgProc, WM_ACTIVATE). A thick frame
 * counts its width less the border (US33: 200 x 120 units' worth of client in a
 * 206 x 126 window, the client 198 x 118).
 * @param menu TRUE if it has a menu
 */
static void add_frame(RECT *r, DWORD style, BOOL menu)
{
    int fx = 0, fy = 0;
    if (style & WS_THICKFRAME) {
        fx = sysmet[SM_CXFRAME] - sysmet[SM_CXBORDER];
        fy = sysmet[SM_CYFRAME] - sysmet[SM_CYBORDER];
    } else if ((style & DS_MODALFRAME) || (style & WS_CAPTION) == WS_DLGFRAME) {
        fx = sysmet[SM_CXDLGFRAME] + sysmet[SM_CXBORDER];
        fy = sysmet[SM_CYDLGFRAME] + sysmet[SM_CYBORDER];
    } else if (style & WS_BORDER) {
        fx = sysmet[SM_CXBORDER];
        fy = sysmet[SM_CYBORDER];
    }
    InflateRect(r, fx, fy);
    if ((style & WS_CAPTION) == WS_CAPTION)
        r->top -= sysmet[SM_CYCAPTION] - sysmet[SM_CYBORDER];
    if (menu)
        r->top -= sysmet[SM_CYMENU] + sysmet[SM_CYBORDER];
}

/**
 * @brief A dialog's window rectangle.
 *
 * The template places the client area (US4: a dialog at 10,10 dialog units has
 * its client area at 20,20 less the alignment), relative to the owner's (3.1
 * SDK). A top-level dialog is kept on the screen (US4: the dialog at y 10 units
 * starts at 0). On the right SM_CXDLGFRAME short of the edge: Calculator's, 240
 * x 158 units at 310,65, 482 wide, comes up on 3.1 at 154,110, and dialogs
 * (#32770, byte-aligned) of that template at 152; 490 wide at 144 (probes TM1,
 * TM4: ARCHITECTURE.md 15.5). The bottom keeps SM_CYDLGFRAME too (probe US34's
 * d2 and d3, 300 pixels of client below a 300x150 owner at 300,150: 3.1's frame
 * ends at 475 of 480). A child dialog starts inside its parent's client area
 * too (US33 dlgf: a captioned child template at 6,4 units, whose caption would
 * start at -12, comes at 0).
 * @param d      the template's header
 * @param ux, uy the base units
 * @param r      receives it
 */
static void dialog_rect(const HEADER *d, int ux, int uy, HWND owner, RECT *r)
{
    int right = sysmet[SM_CXSCREEN] - sysmet[SM_CXDLGFRAME];
    int bottom = sysmet[SM_CYSCREEN] - sysmet[SM_CYDLGFRAME];
    PWND o = valid_wnd(owner);
    r->left = du(d->x, ux, 4);
    r->top = du(d->y, uy, 8);
    r->right = r->left + du(d->cx, ux, 4);
    r->bottom = r->top + du(d->cy, uy, 8);
    add_frame(r, d->style, d->menu != NULL);
    if (!(d->style & WS_CHILD)) {
        if (o && !(d->style & DS_ABSALIGN))
            OffsetRect(r, o->rcClient.left, o->rcClient.top);
        if (r->right > right)
            OffsetRect(r, right - r->right, 0);
        if (r->bottom > bottom)
            OffsetRect(r, 0, bottom - r->bottom);
    }
    if (r->top < 0)
        OffsetRect(r, 0, -r->top);
    if (r->left < 0)
        OffsetRect(r, -r->left, 0);
}

/**
 * @brief The instance an item is made with: the dialog's, but for an edit
 *        control.
 *
 * Edit controls keep their text in a segment of the dialog's own, one for all
 * of them, unless DS_LOCALEDIT (3.1 SDK; US20: both edits' hInstance a
 * 2000-byte segment, the dialog's the application's).
 */
static HINSTANCE item_instance(HWND h, const HEADER *d, LPCSTR cls, HINSTANCE hinst)
{
    HANDLE g;
    if ((d->style & DS_LOCALEDIT) || lstr_cmpi(cls, "Edit"))
        return hinst;
    g = (HANDLE)GetWindowWord(h, DW_EDITSEG);
    if (!g) {
        g = edit_segment();
        if (g)
            SetWindowWord(h, DW_EDITSEG, (WORD)g);
    }
    return g ? (HINSTANCE)g : hinst;
}

/**
 * @brief Makes a dialog's items.
 * @param h     the dialog
 * @param p     the template's first item
 * @param d     its header
 * @param modal TRUE for DialogBox
 * @return the first tab stop, 0 for none
 */
static HWND make_items(HWND h, const BYTE __far *p, const HEADER *d, HINSTANCE hinst, BOOL modal)
{
    int ux = GetWindowWord(h, DW_CX), uy = GetWindowWord(h, DW_CY), i;
    HFONT font = (HFONT)GetWindowWord(h, DW_FONT);
    HWND first = 0, c;
    char b[160];
    ITEM it;
    for (i = 0; i < d->n; i++) {
        p = read_item(p, &it);
        wsprintf(b, "  item %04X \"%s\" %08lX %d,%d %dx%d\r\n", it.id, it.cls, it.style, it.x, it.y,
                 it.cx, it.cy);
        ulog(b);
        /* the controls get WS_EX_NOPARENTNOTIFY (3.1: Terminal's and
           COMMDLG's dialogs' controls read back exstyle 4) */
        c = create_window(WS_EX_NOPARENTNOTIFY, it.cls, it.text, it.style | WS_CHILD,
                          du(it.x, ux, 4), du(it.y, uy, 8), du(it.cx, ux, 4), du(it.cy, uy, 8),
                          h, (HMENU)it.id, item_instance(h, d, it.cls, hinst),
                          (void __far *)it.extra);
        if (!c)
            continue;
        if (font) {
            send_message(c, WM_SETFONT, (WPARAM)font, FALSE);
            /* a list box (a superclass of one too) is sized again to whole
               items of the dialog's font, from the height the system font's
               gave it (US32 on 3.1: 73 asked, 64 of 16, then 65 of 13; 120
               asked, 112, then 104: QuickTime's Control Panel) */
            if (valid_wnd(c) && (PW(c)->flags & WF_LISTBOX))
                listbox_refit(c, !modal);
        }
        if ((it.style & 0x0F) == BS_DEFPUSHBUTTON && !lstr_cmpi(it.cls, "Button"))
            SetWindowWord(h, DW_DEFID, it.id);
        if (!first && (it.style & WS_TABSTOP) && !(it.style & WS_DISABLED))
            first = c;
    }
    return first;
}

/**
 * @brief Sends WM_INITDIALOG, and gives the focus if the answer is TRUE.
 *
 * WM_INITDIALOG goes to the window, so a dialog of its own class (Calculator:
 * CLASS "SciCalc", no dialog procedure) gets it in its class's procedure;
 * DefDlgProc hands it on to the dialog procedure. None without a dialog
 * procedure, whatever the class (US33 idf on 3.1: a dialog of its own class
 * made with a NULL procedure gets no WM_INITDIALOG, and the first tab stop has
 * the focus once it is shown; w16 sent it to the class's procedure). The answer
 * is a BOOL: AX alone (a dialog procedure leaves DX as it happens to be).
 *
 * TRUE: the focus goes to the first tab stop even where the procedure set it
 * elsewhere meanwhile (3.1: Program Manager's Exit dialog sets it to Cancel and
 * answers TRUE, and OK has it); also when the focus is not in the dialog yet:
 * the first tab stop gets it, and with it the dialog becomes the active window,
 * shown or not (US37 on 3.1: a dialog made hidden, or then shown with
 * SWP_NOACTIVATE as Microsoft Setup's are, has the focus and is active; w16
 * left the focus where it was, and Return never reached Setup's dialogs). A
 * modal one keeps w16's way, the focus given when it is shown: giving it here
 * too left Program Manager's Run box's focus on Browse... after Microsoft's
 * COMMDLG Open box, where 3.1 has it in the command line, boot-test case
 * runbrowse. UNVERIFIED how 3.1 tells the two apart.
 * @param first the first tab stop, 0 for none
 */
static void init_dialog(HWND h, DLGPROC proc, HWND first, LPARAM param, BOOL modal)
{
    if (!proc || !LOWORD(send_message(h, WM_INITDIALOG, (WPARAM)first, param)) || !first ||
        !valid_wnd(h))
        return;
    SetWindowWord(h, DW_FOCUS, (WORD)first);
    if (!modal || (hwndFocus && IsChild(h, hwndFocus)))
        set_dlg_focus(first);
}

/**
 * @brief Creates a dialog from a template (a resource's or a caller's).
 * @param hinst the program
 * @param t     the template; one that runs past its segment's end makes none
 * @param owner the owner window, or 0
 * @param proc  the dialog procedure, or NULL
 * @param param WM_INITDIALOG's lParam
 * @param modal TRUE for DialogBox
 * @return the dialog, 0 on failure
 */
static HWND create_dialog(HINSTANCE hinst, const BYTE __far *t, HWND owner, DLGPROC proc,
                          LPARAM param, BOOL modal)
{
    const BYTE __far *items;
    HMENU menu;
    HEADER d;
    HFONT font;
    HWND h, first;
    char b[160];
    int ux, uy;
    RECT r;
    if (!template_fits(t))
        return 0;
    items = read_header(t, &d);
    font = d.face ? dialog_font(d.face, d.pts) : 0;
    font_base(font, &ux, &uy);
    /* [w16] userlog=1: the template's header and the units it gets */
    wsprintf(b, "dialog: style %08lX %d,%d %dx%d items %d font %d \"%s\" units %d,%d\r\n",
             d.style, d.x, d.y, d.cx, d.cy, d.n, d.pts, d.face ? d.face : (LPCSTR)"", ux, uy);
    ulog(b);
    dialog_rect(&d, ux, uy, owner, &r);
    menu = d.menu ? LoadMenu(hinst, d.menu) : 0;
    /* the style keeps DS_SETFONT and DS_MODALFRAME (3.1: Terminal's and
       COMMDLG's dialogs read back 14C800C0h and 40800040h) */
    h = create_window((d.style & DS_MODALFRAME) ? WS_EX_DLGMODALFRAME : 0,
                      d.cls ? d.cls : DIALOG_CLASS, d.caption,
                      d.style & ~(WS_VISIBLE | DS_ABSALIGN | DS_SYSMODAL | DS_LOCALEDIT | DS_NOIDLEMSG),
                      r.left, r.top, r.right - r.left, r.bottom - r.top, owner, menu, hinst, NULL);
    if (!h) {
        /* (the font and menu made for it went nowhere: USER audit, C12) */
        if (font)
            DeleteObject(font);
        if (menu)
            DestroyMenu(menu);
        return 0;
    }
    PW(h)->flags |= WF_DLG;
    SetWindowLong(h, DW_PROC, (LONG)proc);
    SetWindowWord(h, DW_FONT, (WORD)font);
    SetWindowWord(h, DW_CX, ux);
    SetWindowWord(h, DW_CY, uy);
    SetWindowWord(h, DW_DEFID, IDOK);
    SetWindowWord(h, DW_MODAL, !modal ? 0 : (d.style & DS_SYSMODAL) ? IS_MODAL | IS_SYSTEM : IS_MODAL);
    first = make_items(h, items, &d, hinst, modal);
    if (font)
        send_message(h, WM_SETFONT, (WPARAM)font, FALSE);
    init_dialog(h, proc, first, param, modal);
    if (!valid_wnd(h))
        return 0;
    if (d.style & WS_VISIBLE) {
        ShowWindow(h, SW_SHOWNORMAL);
        UpdateWindow(h);
    }
    return h;
}

/**
 * @brief A caller's template whose header (style, item count, position and
 * size: 13 bytes) cannot be read: no dialog, 0 (3.1, US27: a freed or
 * not-present selector, 4 bytes before a segment's end). One that runs
 * past its segment's end further on: no dialog either (3.1 faults there,
 * ending the task; w16 refuses it, as for a bad header)
 */
static BOOL template_ok(const void __far *t)
{
    BYTE h[HEADER_SIZE];
    return gp_copy(h, t, sizeof h) == sizeof h && template_fits((const BYTE __far *)t);
}

/** @brief USER.242. @return 0 for a bad template */
HWND WINAPI CreateDialogIndirectParam(HINSTANCE hinst, const void __far *t, HWND owner,
                                      DLGPROC proc, LPARAM param)
{
    if (!template_ok(t))
        return 0;
    return create_dialog(hinst, (const BYTE __far *)t, owner, proc, param, FALSE);
}

/** @brief USER.219. @return 0 for a bad template */
HWND WINAPI CreateDialogIndirect(HINSTANCE hinst, const void __far *t, HWND owner, DLGPROC proc)
{
    return CreateDialogIndirectParam(hinst, t, owner, proc, 0);
}

/**
 * @brief Creates a dialog from a resource.
 * @param name  its name or number
 * @param modal TRUE for DialogBox
 * @return the dialog, 0 on failure
 */
static HWND resource_dialog(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param,
                            BOOL modal)
{
    HRSRC r = FindResource(hinst, name, RT_DIALOG);
    HGLOBAL g = r ? LoadResource(hinst, r) : 0;
    const BYTE __far *t = r ? (const BYTE __far *)LockResource(g) : 0;
    HWND h;
    if (!t)
        return 0;
    h = create_dialog(hinst, t, owner, proc, param, modal);
    GlobalUnlock(g);
    FreeResource(g);
    return h;
}

/** @brief USER.241. */
HWND WINAPI CreateDialogParam(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param)
{
    return resource_dialog(hinst, name, owner, proc, param, FALSE);
}

/** @brief USER.89. */
HWND WINAPI CreateDialog(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc)
{
    return CreateDialogParam(hinst, name, owner, proc, 0);
}

/** @brief Whether EndDialog was called for a dialog, or it has gone. */
static BOOL has_ended(HWND h)
{
    return !valid_wnd(h) || GetWindowWord(h, DW_ENDED);
}

/**
 * @brief Runs a modal dialog: its owner disabled, messages through
 *        IsDialogMessage; destroys it.
 * @param h     the dialog, not shown yet
 * @param owner its owner, 0 for none
 * @return EndDialog's code, -1 if the dialog was destroyed without it
 */
static int modal_loop(HWND h, HWND owner)
{
    MSG m;
    int code;
    BOOL enables = FALSE;
    /* DS_SYSMODAL: the system-modal window while it runs (3.1 SDK;
       Program Manager's Exit dialog: a click on Program Manager does
       nothing) */
    BOOL sysmodal = (GetWindowWord(h, DW_MODAL) & IS_SYSTEM) != 0;
    HWND oldsm = 0;
    /* ended already, in its WM_INITDIALOG: destroyed without being shown
       or its owner disabled (3.1 SDK, EndDialog; it was shown and painted
       first: USER audit, H17) */
    if (valid_wnd(h) && has_ended(h)) {
        code = (int)GetWindowWord(h, DW_ENDCODE);
        DestroyWindow(h);
        return code;
    }
    if (sysmodal)
        oldsm = SetSysModalWindow(h);
    if (owner && valid_wnd(owner))
        enables = !EnableWindow(owner, FALSE);
    SetWindowWord(h, DW_MODAL, IS_MODAL | (enables ? IS_ENABLING : 0) | (sysmodal ? IS_SYSTEM : 0));
    ShowWindow(h, SW_SHOWNORMAL);
    UpdateWindow(h);
    while (!has_ended(h)) {
        if (!GetMessage(&m, 0, 0, 0)) {
            PostQuitMessage(m.wParam);
            break;
        }
        /* WH_MSGFILTER: every message of the loop, DialogBox's and
           MessageBox's (US30 filter on 3.1: MSGF_DIALOGBOX); nonzero: the
           hook has dealt with it */
        if (CallMsgFilter(&m, MSGF_DIALOGBOX))
            continue;
        if (!IsDialogMessage(h, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        if (!has_ended(h) && !PeekMessage(&m, 0, 0, 0, PM_NOREMOVE | PM_NOYIELD))
            send_message(owner ? owner : h, WM_ENTERIDLE, MSGF_DIALOGBOX, MAKELONG(h, 0));
    }
    code = valid_wnd(h) ? (int)GetWindowWord(h, DW_ENDCODE) : -1;
    if (sysmodal)
        SetSysModalWindow(oldsm);
    if (enables && valid_wnd(owner))
        EnableWindow(owner, TRUE);
    if (valid_wnd(h)) {
        if (owner && valid_wnd(owner) && GetActiveWindow() == h)
            SetActiveWindow(owner);
        DestroyWindow(h);
    }
    return code;
}

/**
 * @brief Runs MessageBox's dialog (msgbox.c): shown, the focus on the default
 *        button. @return EndDialog's code
 */
int dialog_run(HWND dlg, HWND owner, HWND focus)
{
    SetWindowWord(dlg, DW_MODAL, IS_MODAL);
    if (focus)
        SetWindowWord(dlg, DW_FOCUS, (WORD)focus);
    return modal_loop(dlg, owner);
}

/** @brief A modal dialog is to come: the owner drops what it is at (3.1:
 *         MSGL.EXE's log of GitHub issue 2's program, before the dialog's
 *         WM_NCCREATE). UNVERIFIED for MessageBox. */
static void cancel_owner(HWND owner)
{
    if (owner && valid_wnd(owner))
        send_message(owner, WM_CANCELMODE, 0, 0);
}

/** @brief USER.240. @return EndDialog's code; -1 if there is no dialog, also
 *         for a template cut short */
int WINAPI DialogBoxIndirectParam(HINSTANCE hinst, HGLOBAL ht, HWND owner, DLGPROC proc, LPARAM param)
{
    const BYTE __far *t = (const BYTE __far *)GlobalLock(ht);
    HWND h;
    if (!t)
        return -1;
    cancel_owner(owner);
    h = template_ok(t) ? create_dialog(hinst, t, owner, proc, param, TRUE) : 0;
    GlobalUnlock(ht);
    return h ? modal_loop(h, owner) : -1;
}

/** @brief USER.218. */
int WINAPI DialogBoxIndirect(HINSTANCE hinst, HGLOBAL ht, HWND owner, DLGPROC proc)
{
    return DialogBoxIndirectParam(hinst, ht, owner, proc, 0);
}

/** @brief USER.239. @return EndDialog's code; -1 if there is no dialog */
int WINAPI DialogBoxParam(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param)
{
    HWND h;
    cancel_owner(owner);
    h = resource_dialog(hinst, name, owner, proc, param, TRUE);
    return h ? modal_loop(h, owner) : -1;
}

/** @brief USER.87. */
int WINAPI DialogBox(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc)
{
    return DialogBoxParam(hinst, name, owner, proc, 0);
}

/**
 * @brief USER.88.
 *
 * The owner is enabled before the dialog hides, so the activation goes back to
 * it (ShellAbout's dialog left Program Manager inactive and deaf otherwise), and
 * made active first, also when it is disabled (3.1: US64; GitHub issue 2's
 * program disables its windows itself around a box, and w16 made Program Manager
 * active, the program then ignoring its next command); a
 * dialog its program hid already (Program Manager's Run, before WinExec) is not
 * active and gives nothing.
 */
void WINAPI EndDialog(HWND h, int code)
{
    PWND w = valid_wnd(h);
    WORD modal;
    if (!w)
        return;
    SetWindowWord(h, DW_ENDED, 1);
    SetWindowWord(h, DW_ENDCODE, code);
    modal = GetWindowWord(h, DW_MODAL);
    if (!modal)
        return;
    if ((modal & IS_ENABLING) && w->hwndOwner && valid_wnd(w->hwndOwner))
        EnableWindow(w->hwndOwner, TRUE);
    if ((w = valid_wnd(h)) != 0 && h == GetActiveWindow() && valid_wnd(w->hwndOwner))
        SetActiveWindow(w->hwndOwner);
    ShowWindow(h, SW_HIDE);
    PostMessage(h, WM_NULL, 0, 0);      /* wake the modal loop */
}

/* ---- items ---- */
/** @brief USER.91. @return 0 if there is none */
HWND WINAPI GetDlgItem(HWND h, int id)
{
    HWND c;
    for (c = GetWindow(h, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
        if (GetWindowWord(c, GWW_ID) == (WORD)id)
            return c;
    return 0;
}

/** @brief USER.277. */
int WINAPI GetDlgCtrlID(HWND h)
{
    return GetWindowWord(h, GWW_ID);
}

/** @brief USER.101. @return 0 without such an item */
LRESULT WINAPI SendDlgItemMessage(HWND h, int id, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND c = GetDlgItem(h, id);
    return c ? send_message(c, msg, wp, lp) : 0;
}

/** @brief USER.92. */
void WINAPI SetDlgItemText(HWND h, int id, LPCSTR s)
{
    HWND c = GetDlgItem(h, id);
    if (c)
        SetWindowText(c, s);
}

/** @brief USER.93. @return the length copied */
int WINAPI GetDlgItemText(HWND h, int id, LPSTR s, int n)
{
    HWND c = GetDlgItem(h, id);
    if (!c) {
        if (n > 0)
            s[0] = 0;
        return 0;
    }
    return GetWindowText(c, s, n);
}

/** @brief USER.94. @param sign TRUE for a signed number */
void WINAPI SetDlgItemInt(HWND h, int id, UINT v, BOOL sign)
{
    char b[8];
    wsprintf(b, sign ? "%d" : "%u", v);
    SetDlgItemText(h, id, b);
}

/**
 * @brief USER.95.
 *
 * (USER audit, H17: +32768 passed as signed and came back -32768; a long string of
 * digits wrapped the sum to a small value that passed; a number longer than the
 * buffer was read as its first digits; and an error still returned what was read,
 * where the 3.1 SDK says 0.)
 * @param ok   receives whether the text is a number, or NULL; a bad pointer: 0
 *             (3.1)
 * @param sign TRUE for a signed number
 */
UINT WINAPI GetDlgItemInt(HWND h, int id, BOOL __far *ok, BOOL sign)
{
    char b[64], *p = b;
    long v = 0;
    BOOL neg = FALSE, any = FALSE, big = FALSE, good;
    if (GP_BAD(ok))
        return 0;
    if (GetDlgItemText(h, id, b, sizeof b) >= (int)sizeof b - 1)
        big = TRUE;
    while (*p == ' ')
        p++;
    if (sign && *p == '-') {
        neg = TRUE;
        p++;
    }
    while (*p >= '0' && *p <= '9') {
        if (v <= 65535L)
            v = v * 10 + (*p - '0');
        else
            big = TRUE;
        p++;
        any = TRUE;
    }
    /* (3.1, US54: -32768 is out of range too; "12x" gives 12 with *ok
       FALSE, and so does "5 ", with a space after it; "+5" is no number) */
    good = any && !big && (sign ? v <= 32767L : v <= 65535L);
    if (ok)
        *ok = good && !*p;
    if (!good)
        return 0;
    return (UINT)(neg ? -v : v);
}

/** @brief USER.97. */
void WINAPI CheckDlgButton(HWND h, int id, UINT c)
{
    SendDlgItemMessage(h, id, BM_SETCHECK, c, 0);
}

/** @brief USER.98. */
UINT WINAPI IsDlgButtonChecked(HWND h, int id)
{
    return (UINT)SendDlgItemMessage(h, id, BM_GETCHECK, 0, 0);
}

/** @brief USER.96. */
void WINAPI CheckRadioButton(HWND h, int first, int last, int check)
{
    /* (a long, not an int: last 32767 made i <= last true for ever; USER
       audit, H17) */
    long i;
    for (i = first; i <= last; i++)
        SendDlgItemMessage(h, (int)i, BM_SETCHECK, i == check, 0);
}

/** @brief USER.228. @param c the item to start at @param prev TRUE for the one
 *         before it @return the tab stop, round the end; 0 for none */
HWND WINAPI GetNextDlgTabItem(HWND dlg, HWND c, BOOL prev)
{
    HWND s, first = 0, last = 0, before = 0;
    BOOL after = FALSE;
    for (s = GetWindow(dlg, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT)) {
        if (s == c) {
            before = last;
            if (prev && before)
                return before;
            after = TRUE;
        }
        if (!is_tab_stop(s))
            continue;
        if (!prev && after && s != c)
            return s;
        if (!first)
            first = s;
        last = s;
    }
    return prev ? last : first;
}

/* ---- groups: from the item with WS_GROUP at or before one (or the first) to
   the one before the next WS_GROUP (or the last) ---- */

/** @brief Whether an item starts a group. */
static BOOL group_mark(HWND s)
{
    return (GetWindowLong(s, GWL_STYLE) & WS_GROUP) != 0;
}

/**
 * @brief The item after s in its group, round its end. @param first the group's
 *        first
 */
static HWND group_next(HWND s, HWND first)
{
    HWND n = GetWindow(s, GW_HWNDNEXT);
    return !n || group_mark(n) ? first : n;
}

/**
 * @brief The item before s in its group, round its start. @param first the group's
 *        first
 */
static HWND group_prev(HWND s, HWND first)
{
    HWND n;
    if (s != first)
        return GetWindow(s, GW_HWNDPREV);
    while ((n = GetWindow(s, GW_HWNDNEXT)) != 0 && !group_mark(n))
        s = n;
    return s;
}

/**
 * @brief USER.227: the items of c's group, cycling (walked in place: a list of 64
 *        cut longer groups; USER audit, M5). @return c if there is no other
 */
HWND WINAPI GetNextDlgGroupItem(HWND dlg, HWND c, BOOL prev)
{
    HWND first, s, p;
    if (!c || GetParent(c) != dlg)
        return c;
    for (first = c; !group_mark(first) && (p = GetWindow(first, GW_HWNDPREV)) != 0; first = p)
        ;
    s = c;
    do
        s = prev ? group_prev(s, first) : group_next(s, first);
    while (s && s != c && !usable(s));
    return s ? s : c;
}

/* ---- the keyboard ---- */

/** @brief The Windows character set's capital of a character. */
static char capital(char c)
{
    return (char)(DWORD)AnsiUpper((LPSTR)MAKELP(0, (BYTE)c));
}

/** @brief A text's mnemonic, a capital; 0 for none. */
static char mnemonic_of(const char *p)
{
    for (; *p; p++) {
        if (*p != '&' || !p[1])
            continue;
        if (*++p != '&')                /* "&&": a plain "&" (USER audit, M8) */
            return capital(*p);
    }
    return 0;
}

/**
 * @brief The dialog item whose text has ch as its mnemonic ("&X").
 *
 * A control that takes typed characters itself (an edit, a list box, a
 * combo box: DLGC_HASSETSEL or DLGC_WANTCHARS) is no label: its text is
 * what was typed, never a mnemonic (3.1, PB4: Alt+F passes over an edit
 * holding "&fX" to the "&Footer:" label after it); nor is a static with
 * SS_NOPREFIX, whose "&" is a plain one.
 * @param dlg the dialog
 * @param ch  the character
 * @return the item, or 0
 */
static HWND mnemonic_item(HWND dlg, char ch)
{
    char text[64];
    UINT code;
    HWND s;
    ch = capital(ch);
    if (!ch)
        return 0;
    for (s = GetWindow(dlg, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT)) {
        if (!usable(s))
            continue;
        code = (UINT)send_message(s, WM_GETDLGCODE, 0, 0);
        if ((code & (DLGC_HASSETSEL | DLGC_WANTCHARS)) ||
            ((code & DLGC_STATIC) && (GetWindowLong(s, GWL_STYLE) & SS_NOPREFIX)))
            continue;
        GetWindowText(s, text, sizeof text);
        if (mnemonic_of(text) == ch)
            return s;
    }
    return 0;
}

/**
 * @brief Goes to the item a mnemonic names.
 *
 * From a label or a group box to the next control after it that is no label
 * itself (3.1: Desktop's "Cursor Blink &Rate" group box, then the labels Slow
 * and Fast, then the bar: Alt+R moves the bar, tests/scripts/cpl/dkblk*.txt). A
 * push button is clicked where the focus is: it stays (US39 dlg.mb on 3.1:
 * Alt+B with the focus in an edit, the edit had it in the button's WM_COMMAND
 * and after; Program Manager's Run box after Browse... came back with its caret
 * in the command line).
 */
static void go_to(HWND c)
{
    UINT code = (UINT)send_message(c, WM_GETDLGCODE, 0, 0);
    if (code & DLGC_STATIC) {
        do
            c = GetWindow(c, GW_HWNDNEXT);
        while (c && (!usable(c) || (send_message(c, WM_GETDLGCODE, 0, 0) & DLGC_STATIC)));
        set_dlg_focus(c);
        return;
    }
    if (!(code & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)))
        set_dlg_focus(c);
    if (code & (DLGC_BUTTON | DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON))
        button_click(c);
}

/** @brief Whether a control has Enter and Esc for itself: not a multi-line
 *         Edit control (or a superclass of one) without ES_WANTRETURN. Any
 *         other control that wants all keys has them. */
static BOOL edit_wants_return(HWND h)
{
    PWND w = valid_wnd(h);
    char cls[16];
    if (!w || (w->style & (ES_MULTILINE | ES_WANTRETURN)) != ES_MULTILINE)
        return TRUE;
    GetClassName(h, cls, sizeof cls);
    return lstr_cmpi(cls, "Edit") && ((PCLS)w->cls)->lpfnWndProc != (WNDPROC)EditWndProc;
}

/** @brief Presses a button from the keyboard, unless it is disabled: the
 *         dialog's WM_COMMAND, also without such a button. */
static void press_id(HWND dlg, UINT id)
{
    HWND c = GetDlgItem(dlg, id);
    if (!c || IsWindowEnabled(c))
        send_message(dlg, WM_COMMAND, id, MAKELONG(c, BN_CLICKED));
}

/** @brief The id Return presses: a push button with the focus, whatever the
 *         default (US37 on 3.1: Return with the focus on the first of two
 *         buttons, the second the DEFPUSHBUTTON, gave the first's id; w16 gave
 *         the default's), else the default button's. @param code the focus's
 *         WM_GETDLGCODE */
static UINT return_id(HWND dlg, HWND focus, UINT code)
{
    DWORD def = send_message(dlg, DM_GETDEFID, 0, 0);
    if (code & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON))
        return GetWindowWord(focus, GWW_ID);
    return HIWORD(def) == DC_HASDEFID ? LOWORD(def) : IDOK;
}

/**
 * @brief A key the dialog may take.
 * @param h    the control it is for
 * @param vk   the key
 * @param code the control's WM_GETDLGCODE
 * @return FALSE if it is the control's
 */
static BOOL dialog_key(HWND dlg, HWND h, WPARAM vk, UINT code)
{
    UINT id;
    switch (vk) {
    case VK_TAB:
        if (code & DLGC_WANTTAB)
            return FALSE;
        send_message(dlg, WM_NEXTDLGCTL, (GetKeyState(VK_SHIFT) & KEY_DOWN) != 0, 0);
        return TRUE;
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
        if (code & DLGC_WANTARROWS)
            return FALSE;
        h = GetNextDlgGroupItem(dlg, h, vk == VK_LEFT || vk == VK_UP);
        set_dlg_focus(h);
        if (send_message(h, WM_GETDLGCODE, 0, 0) & DLGC_RADIOBUTTON)
            button_click(h);
        return TRUE;
    case VK_RETURN:
        id = return_id(dlg, h, code);
        if (code & DLGC_WANTALLKEYS)
            return FALSE;
        press_id(dlg, id);
        return TRUE;
    case VK_ESCAPE:
        if (code & DLGC_WANTALLKEYS)
            return FALSE;
        press_id(dlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

/** @brief Gives a message to its window. @return TRUE */
static BOOL pass_on(const MSG __far *m)
{
    TranslateMessage(m);
    DispatchMessage(m);
    return TRUE;
}

/** @brief USER.90. @return FALSE if the message is none of the dialog's; for a
 *         bad MSG too (3.1, US27) */
BOOL WINAPI IsDialogMessage(HWND dlg, MSG __far *m)
{
    UINT code;
    HWND c;
    if (GP_BAD(m) || !valid_wnd(dlg) || (m->hwnd != dlg && !IsChild(dlg, m->hwnd)))
        return FALSE;
    if (m->message != WM_KEYDOWN && m->message != WM_CHAR && m->message != WM_SYSCHAR)
        return pass_on(m);
    code = (UINT)send_message(m->hwnd, WM_GETDLGCODE, m->wParam, (LPARAM)m);
    /* a multi-line edit without ES_WANTRETURN says it wants all keys (3.1,
       US54) but Enter presses the default button (3.1 SDK, ES_WANTRETURN)
       and Esc cancels as in any other control (UNVERIFIED on 3.1) */
    if ((code & DLGC_WANTALLKEYS) && m->message == WM_KEYDOWN &&
        (m->wParam == VK_RETURN || m->wParam == VK_ESCAPE) && !edit_wants_return(m->hwnd))
        code &= ~DLGC_WANTALLKEYS;
    if (code & DLGC_WANTMESSAGE)
        return pass_on(m);
    if (m->message == WM_KEYDOWN)
        return dialog_key(dlg, m->hwnd, m->wParam, code) || pass_on(m);
    if (m->message == WM_CHAR && (code & (DLGC_WANTCHARS | DLGC_HASSETSEL)))
        return pass_on(m);
    c = mnemonic_item(dlg, (char)m->wParam);
    if (c) {
        go_to(c);
        return TRUE;
    }
    return m->message == WM_SYSCHAR ? FALSE : pass_on(m);
}
