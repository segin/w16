/*
 * dlg.c - dialog boxes: templates, the dialog manager (DefDlgProc, class
 * #32770), modal and modeless dialogs, IsDialogMessage, dialog items.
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
#define DW_MODAL    26
#define DW_EDITSEG  28          /* the edit controls' segment (no DS_LOCALEDIT) */

HANDLE edit_segment(void);

/* the dialog going (win.c, after its children): its edit controls'
   segment with it (3.1: GlobalSize 0 after DestroyWindow, US20), and the
   font made for DS_SETFONT (it stayed, a GDI object per dialog: USER
   audit, C12; the only font DW_FONT holds is that one) */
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

HBRUSH sys_brush(HBRUSH b);

void button_click(HWND h);

/* ---- base units of a dialog font (also LB_SETTABSTOPS's: listbox.c) ---- */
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

/* v * u / d rounded to the nearest, as MulDiv (US4: a Run dialog with
   base units 7 x 13 puts x 6, y 20 at 11, 33) */
static int du(int v, int u, int d)
{
    long p = (long)v * u;
    return (int)(p >= 0 ? (p + d / 2) / d : -((-p + d / 2) / d));
}

/* a bad RECT: left as it was (3.1, US27) */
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
static LONG call_dlgproc(HWND h, UINT msg, WPARAM wp, LPARAM lp, BOOL *handled)
{
    DLGPROC f = (DLGPROC)GetWindowLong(h, DW_PROC);
    LONG r = 0;
    *handled = FALSE;
    if (f) {
        PWND w = valid_wnd(h);
        if (app_exit_skips(w, (FARPROC)f))      /* msg.c: its task ends */
            return 0;
        r = call_wndproc((WNDPROC)f, w ? (WORD)w->hInstance : 0, h, msg, wp, lp);
        *handled = LOWORD(r) != 0;
    }
    return r;
}

static HWND first_tab(HWND dlg)
{
    HWND c;
    for (c = GetWindow(dlg, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        LONG s = GetWindowLong(c, GWL_STYLE);
        if ((s & WS_TABSTOP) && (s & WS_VISIBLE) && !(s & WS_DISABLED))
            return c;
    }
    return 0;
}

static BOOL is_button_type(HWND c, UINT type)
{
    char cls[16];
    GetClassName(c, cls, sizeof cls);
    return !lstrcmpi(cls, "Button") && (GetWindowLong(c, GWL_STYLE) & 0x0F) == type;
}

static void set_dlg_focus(HWND dlg, HWND c)
{
    char cls[16];
    if (!c)
        return;
    SetFocus(c);
    GetClassName(c, cls, sizeof cls);
    if (!lstrcmpi(cls, "Edit"))
        SendMessage(c, EM_SETSEL, 0, MAKELONG(0, 0x7FFF));
    (void)dlg;
}

/* the default push button follows the focus among push buttons */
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

LRESULT WINAPI DefDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    BOOL handled;
    LONG r;
    if (!IsWindow(h))
        return 0;               /* no window: 0, nothing called (3.1, US50) */
    SetWindowLong(h, DW_RESULT, 0);
    r = call_dlgproc(h, msg, wp, lp, &handled);
    switch (msg) {
    case WM_CTLCOLOR:
    case WM_COMPAREITEM:
    case WM_VKEYTOITEM:
    case WM_CHARTOITEM:
    case WM_QUERYDRAGICON:
    case WM_INITDIALOG:
        /* without a dialog procedure: TRUE, the focus as usual */
        if (msg == WM_INITDIALOG)
            return GetWindowLong(h, DW_PROC) ? r : TRUE;
        if (handled)
            return r;
        break;
    default:
        if (handled)
            return GetWindowLong(h, DW_RESULT);
    }
    switch (msg) {
    case WM_ERASEBKGND: {
        RECT rc;
        HBRUSH b = (HBRUSH)(WORD)send_message(h, WM_CTLCOLOR, wp, MAKELONG(h, CTLCOLOR_DLG));
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, b ? b : sysbrush[COLOR_WINDOW]);
        return 1;
    }
    case WM_SETFOCUS: {
        HWND f = (HWND)GetWindowWord(h, DW_FOCUS);
        if (!f || !IsChild(h, f))
            f = first_tab(h);
        set_dlg_focus(h, f);
        return 0;
    }
    case WM_ACTIVATE:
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
        return 0;
    case WM_CLOSE: {
        HWND c = GetDlgItem(h, IDCANCEL);
        if (!c || IsWindowEnabled(c))
            PostMessage(h, WM_COMMAND, IDCANCEL, MAKELONG(c, BN_CLICKED));
        return 0;
    }
    case WM_NEXTDLGCTL: {
        HWND c = lp ? (HWND)wp : GetNextDlgTabItem(h, hwndFocus, wp != 0);
        set_dlg_focus(h, c);
        update_default(h, c);
        return 0;
    }
    case DM_GETDEFID:
        return MAKELONG(GetWindowWord(h, DW_DEFID), DC_HASDEFID);
    case DM_SETDEFID:
        SetWindowWord(h, DW_DEFID, wp);
        update_default(h, hwndFocus);
        return 1;
    case WM_GETFONT:
        return GetWindowWord(h, DW_FONT);
    case WM_CTLCOLOR:
        return DefWindowProc(h, msg, wp, lp);
    }
    return DefWindowProc(h, msg, wp, lp);
}

LRESULT WINAPI U_DEFDLGPROC(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefDlgProc(h, msg, wp, lp);
}

/* ---- template parsing ---- */
static const BYTE __far *skip_sz(const BYTE __far *p, LPCSTR *out)
{
    *out = (LPCSTR)p;
    while (*p)
        p++;
    return p + 1;
}

static const char *item_class(BYTE c)
{
    switch (c) {
    case 0x80: return "Button";
    case 0x81: return "Edit";
    case 0x82: return "Static";
    case 0x83: return "ListBox";
    case 0x84: return "ScrollBar";
    case 0x85: return "ComboBox";
    }
    return "Static";
}

static BOOL template_fits(const BYTE __far *t);

static HWND create_dialog_body(HINSTANCE hinst, const BYTE __far *t, HWND owner,
                               DLGPROC proc, LPARAM param, BOOL modal);

/**
 * @brief Creates a dialog from a template (a resource's or a caller's);
 * one that runs past its segment's end makes none (template_fits).
 */
HWND create_dialog(HINSTANCE hinst, const BYTE __far *t, HWND owner, DLGPROC proc,
                   LPARAM param, BOOL modal)
{
    if (!template_fits(t))
        return 0;
    return create_dialog_body(hinst, t, owner, proc, param, modal);
}

static HWND create_dialog_body(HINSTANCE hinst, const BYTE __far *t, HWND owner,
                               DLGPROC proc, LPARAM param, BOOL modal)
{
    DWORD style = *(const DWORD __far *)t;
    int n = t[4], x = ((const int __far *)(t + 5))[0], y = ((const int __far *)(t + 5))[1];
    int cx = ((const int __far *)(t + 5))[2], cy = ((const int __far *)(t + 5))[3];
    const BYTE __far *p = t + 13;
    LPCSTR menu = 0, cls = 0, caption, face = 0;
    int pts = 0, ux, uy, i;
    HFONT font = 0;
    HWND h, focus = 0;
    RECT r;
    HMENU hmenu = 0;
    /* menu */
    if (*p == 0xFF) {
        menu = MAKEINTRESOURCE(*(const WORD __far *)(p + 1));
        p += 3;
    } else if (*p) {
        p = skip_sz(p, &menu);
    } else
        p++;
    /* class */
    if (*p)
        p = skip_sz(p, &cls);
    else
        p++;
    p = skip_sz(p, &caption);
    if (style & DS_SETFONT) {
        pts = *(const WORD __far *)p;
        p = skip_sz(p + 2, &face);
        {
            LOGFONT lf;
            fmemset(&lf, 0, sizeof lf);
            /* the height rounded, and "Helv" made "MS Sans Serif" (3.1:
               Terminal's dialogs, 8-point Helv in their templates, have a
               font whose LOGFONT reads MS Sans Serif, height -11; w16
               kept Helv and truncated 10.67 to -10) */
            lf.lfHeight = -((pts * GetDeviceCaps(hdcScreen, LOGPIXELSY) + 36) / 72);
            lf.lfWeight = FW_BOLD;      /* UNVERIFIED: 3.1 dialog fonts are bold */
            if (!lstr_cmpi(face, "Helv"))
                face = "MS Sans Serif";
            lstr_cpyn(lf.lfFaceName, face, LF_FACESIZE);
            font = CreateFontIndirect(&lf);
            /* a face the system does not have: the System face at that
               height (US48 on 3.1: "MS Shell Dlg" and "No Such Face" at 8
               points give a font whose face is System, 16 high, base
               units 8 x 16; 7-Zip's installer's template names "MS Shell
               Dlg", and w16 had the mapper's nearest face, a smaller
               dialog in another letter) */
            if (font) {
                char got[LF_FACESIZE];
                HFONT old = SelectObject(hdcScreen, font);
                got[0] = 0;
                GetTextFace(hdcScreen, sizeof got, got);
                SelectObject(hdcScreen, old);
                if (lstr_cmpi(got, lf.lfFaceName)) {
                    DeleteObject(font);
                    lstr_cpyn(lf.lfFaceName, "System", LF_FACESIZE);
                    font = CreateFontIndirect(&lf);
                }
            }
        }
    }
    font_base(font, &ux, &uy);
    {
        /* [w16] userlog=1: the template's header and the units it gets */
        char b[160];
        wsprintf(b, "dialog: style %08lX %d,%d %dx%d items %d font %d \"%s\" units %d,%d\r\n",
                 style, x, y, cx, cy, n, pts, face ? face : (LPCSTR)"", ux, uy);
        ulog(b);
    }
    SetRect(&r, du(x, ux, 4), du(y, uy, 8), 0, 0);
    r.right = r.left + du(cx, ux, 4);
    r.bottom = r.top + du(cy, uy, 8);
    /* the window rectangle around that client area */
    {
        /* a dialog frame for DS_MODALFRAME or WS_DLGFRAME without
           WS_BORDER; WS_CAPTION (WS_BORDER | WS_DLGFRAME) alone is a
           border, as for any window (adjust_rect, defwnd.c): Calculator's
           template, 00CA0000h at 310,65 for 240 x 158 units, comes up on
           3.1 at 154,110, 261 x 269 (probe TM1, ARCHITECTURE.md 15.5);
           with a dialog frame w16 had it at 150,106, 265 x 276. The same
           with DS_SETFONT (TM4: Character Map's template, 16,34, 611 x
           213; US33 dlgf: child and popup templates with and without a
           font, 175 x 98 of client in 177 x 119 for a caption). Until
           2026-11-20 w16 gave a DS_SETFONT template with a caption a
           dialog frame's size around a border's frame, 8 pixels too wide
           and too high: QuickTime's Control Panel, whose pages are such
           child templates whose size it makes its own, came 8 pixels
           bigger each way (tests/qtcpl.sh). Top-level dialogs as well: the
           stray glyph Character Map left on the desktop with its window
           there came from the focus (DefDlgProc, WM_ACTIVATE). A thick frame counts its
           width less the border (US33: 200 x 120 units' worth of client
           in a 206 x 126 window, the client 198 x 118) */
        BOOL dlgf = (style & DS_MODALFRAME) || (style & WS_CAPTION) == WS_DLGFRAME;
        int fx = (style & WS_THICKFRAME) ? sysmet[SM_CXFRAME] - sysmet[SM_CXBORDER] :
                 dlgf ? sysmet[SM_CXDLGFRAME] + sysmet[SM_CXBORDER] :
                 (style & WS_BORDER) ? sysmet[SM_CXBORDER] : 0;
        int fy = (style & WS_THICKFRAME) ? sysmet[SM_CYFRAME] - sysmet[SM_CYBORDER] :
                 dlgf ? sysmet[SM_CYDLGFRAME] + sysmet[SM_CYBORDER] :
                 (style & WS_BORDER) ? sysmet[SM_CYBORDER] : 0;
        int top = fy;
        if ((style & WS_CAPTION) == WS_CAPTION)
            top += sysmet[SM_CYCAPTION] - sysmet[SM_CYBORDER];
        if (menu)
            top += sysmet[SM_CYMENU] + sysmet[SM_CYBORDER];
        /* the template places the client area (US4: a dialog at 10,10
           dialog units has its client area at 20,20 less the alignment) */
        r.left -= fx;
        r.right += fx;
        r.top -= top;
        r.bottom += fy;
    }
    if (!(style & WS_CHILD) && owner) {
        /* position relative to the owner's client area (3.1 SDK) */
        PWND o = valid_wnd(owner);
        if (o && !(style & DS_ABSALIGN))
            OffsetRect(&r, o->rcClient.left, o->rcClient.top);
    }
    /* kept on the screen (US4: the dialog at y 10 units starts at 0).
       On the right SM_CXDLGFRAME short of the edge: Calculator's, 240 x
       158 units at 310,65, 482 wide, comes up on 3.1 at 154,110, and
       dialogs (#32770, byte-aligned) of that template at 152; 490 wide
       at 144 (probes TM1, TM4: ARCHITECTURE.md 15.5). The bottom keeps
       SM_CYDLGFRAME too (probe US34's d2 and d3, 300 pixels of client
       below a 300x150 owner at 300,150: 3.1's frame ends at 475 of 480) */
    if (!(style & WS_CHILD) && r.right > sysmet[SM_CXSCREEN] - sysmet[SM_CXDLGFRAME])
        OffsetRect(&r, sysmet[SM_CXSCREEN] - sysmet[SM_CXDLGFRAME] - r.right, 0);
    if (!(style & WS_CHILD) && r.bottom > sysmet[SM_CYSCREEN] - sysmet[SM_CYDLGFRAME])
        OffsetRect(&r, 0, sysmet[SM_CYSCREEN] - sysmet[SM_CYDLGFRAME] - r.bottom);
    if (!(style & WS_CHILD) && r.top < 0)
        OffsetRect(&r, 0, -r.top);
    if (!(style & WS_CHILD) && r.left < 0)
        OffsetRect(&r, -r.left, 0);
    /* a child dialog starts inside its parent's client area too (US33
       dlgf: a captioned child template at 6,4 units, whose caption would
       start at -12, comes at 0) */
    if ((style & WS_CHILD) && r.top < 0)
        OffsetRect(&r, 0, -r.top);
    if ((style & WS_CHILD) && r.left < 0)
        OffsetRect(&r, -r.left, 0);
    if (menu)
        hmenu = LoadMenu(hinst, menu);
    /* the style keeps DS_SETFONT and DS_MODALFRAME, and the controls get
       WS_EX_NOPARENTNOTIFY (3.1: Terminal's and COMMDLG's dialogs read
       back 14C800C0h and 40800040h, their controls exstyle 4) */
    h = create_window((style & DS_MODALFRAME) ? WS_EX_DLGMODALFRAME : 0,
                      cls ? cls : MAKEINTRESOURCE(32770), caption,
                      style & ~(WS_VISIBLE | DS_ABSALIGN |
                                DS_SYSMODAL | DS_LOCALEDIT | DS_NOIDLEMSG),
                      r.left, r.top, r.right - r.left, r.bottom - r.top, owner, hmenu,
                      hinst, NULL);
    if (!h) {
        /* (the font and menu made for it went nowhere: USER audit, C12) */
        if (font)
            DeleteObject(font);
        if (hmenu)
            DestroyMenu(hmenu);
        return 0;
    }
    PW(h)->flags |= WF_DLG;
    SetWindowLong(h, DW_PROC, (LONG)proc);
    SetWindowWord(h, DW_FONT, (WORD)font);
    SetWindowWord(h, DW_CX, ux);
    SetWindowWord(h, DW_CY, uy);
    SetWindowWord(h, DW_DEFID, IDOK);
    SetWindowWord(h, DW_MODAL, modal | (modal && (style & DS_SYSMODAL) ? 4 : 0));
    /* the items */
    for (i = 0; i < n; i++) {
        int ix = ((const int __far *)p)[0], iy = ((const int __far *)p)[1];
        int icx = ((const int __far *)p)[2], icy = ((const int __far *)p)[3];
        UINT id = ((const WORD __far *)p)[4];
        DWORD is = *(const DWORD __far *)(p + 10);
        LPCSTR icls, text;
        const BYTE __far *q = p + 14;
        HWND c;
        if (*q & 0x80) {
            icls = item_class(*q);
            q++;
        } else
            q = skip_sz(q, &icls);
        if (*q == 0xFF) {
            text = MAKEINTRESOURCE(*(const WORD __far *)(q + 1));
            q += 3;
        } else
            q = skip_sz(q, &text);
        {
            char b[160];
            wsprintf(b, "  item %04X \"%s\" %08lX %d,%d %dx%d\r\n", id, icls,
                     is, ix, iy, icx, icy);
            ulog(b);
        }
        {
            BYTE extra = *q++;
            HINSTANCE ihinst = hinst;
            /* edit controls keep their text in a segment of the dialog's
               own, one for all of them, unless DS_LOCALEDIT (3.1 SDK;
               US20: both edits' hInstance a 2000-byte segment, the
               dialog's the application's) */
            if (!(style & DS_LOCALEDIT) && !lstr_cmpi(icls, "Edit")) {
                HANDLE g = (HANDLE)GetWindowWord(h, DW_EDITSEG);
                if (!g && (g = edit_segment()) != 0)
                    SetWindowWord(h, DW_EDITSEG, (WORD)g);
                if (g)
                    ihinst = (HINSTANCE)g;
            }
            c = create_window(WS_EX_NOPARENTNOTIFY, icls, text, is | WS_CHILD, du(ix, ux, 4), du(iy, uy, 8),
                              du(icx, ux, 4), du(icy, uy, 8), h, (HMENU)id, ihinst,
                              extra ? (void __far *)q : NULL);
            q += extra;
        }
        p = q;
        if (!c)
            continue;
        if (font)
            send_message(c, WM_SETFONT, (WPARAM)font, FALSE);
        /* a list box (a superclass of one too) is sized again to whole
           items of the dialog's font, from the height the system font's
           gave it (US32 on 3.1: 73 asked, 64 of 16, then 65 of 13; 120
           asked, 112, then 104: QuickTime's Control Panel) */
        if (font && valid_wnd(c) && (PW(c)->flags & WF_LISTBOX))
            listbox_refit(c, !modal);
        if ((is & 0x0F) == BS_DEFPUSHBUTTON && !lstr_cmpi(icls, "Button"))
            SetWindowWord(h, DW_DEFID, id);
        if (!focus && (is & WS_TABSTOP) && !(is & WS_DISABLED))
            focus = c;
    }
    if (font)
        send_message(h, WM_SETFONT, (WPARAM)font, FALSE);
    /* WM_INITDIALOG goes to the window, so a dialog of its own class
       (Calculator: CLASS "SciCalc", no dialog procedure) gets it in its
       class's procedure; DefDlgProc hands it on to the dialog procedure.
       It was called straight, NULL included: a GP fault in USER */
    /* none without a dialog procedure, whatever the class (US33 idf on
       3.1: a dialog of its own class made with a NULL procedure gets no
       WM_INITDIALOG, and the first tab stop has the focus once it is
       shown; w16 sent it to the class's procedure) */
    /* a BOOL: AX alone (a dialog procedure leaves DX as it happens to be) */
    if (proc && LOWORD(send_message(h, WM_INITDIALOG, (WPARAM)focus, param)) && valid_wnd(h)) {
        /* TRUE: the focus goes to the first tab stop even where the
           procedure set it elsewhere meanwhile (3.1: Program Manager's
           Exit dialog sets it to Cancel and answers TRUE, and OK has
           it) */
        /* also when the focus is not in the dialog yet: the first tab
           stop gets it, and with it the dialog becomes the active
           window, shown or not (US37 on 3.1: a dialog made hidden, or
           then shown with SWP_NOACTIVATE as Microsoft Setup's are, has
           the focus and is active; w16 left the focus where it was, and
           Return never reached Setup's dialogs) */
        /* (a modal one keeps w16's way, the focus given when it is
           shown: giving it here too left Program Manager's Run box's
           focus on Browse... after Microsoft's COMMDLG Open box, where
           3.1 has it in the command line, boot-test case runbrowse.
           UNVERIFIED how 3.1 tells the two apart) */
        if (focus) {
            SetWindowWord(h, DW_FOCUS, (WORD)focus);
            if (!modal || (hwndFocus && IsChild(h, hwndFocus)))
                set_dlg_focus(h, focus);
        }
    }
    if (!valid_wnd(h))
        return 0;
    if (style & WS_VISIBLE) {
        ShowWindow(h, SW_SHOWNORMAL);
        UpdateWindow(h);
    }
    return h;
}

static const BYTE __far *find_template(HINSTANCE hinst, LPCSTR name, HGLOBAL *g)
{
    HRSRC r = FindResource(hinst, name, RT_DIALOG);
    if (!r)
        return 0;
    *g = LoadResource(hinst, r);
    return (const BYTE __far *)LockResource(*g);
}

/**
 * @brief Whether a template can be read to its end within its segment:
 * the header, the menu, class, caption and font, and each item (its 14
 * bytes, class, text and extra bytes), the strings to their NULs.
 * create_dialog reads all of it with no checks of its own.
 * @param t the template
 * @return TRUE if all of it lies within the segment's limit
 */
static BOOL template_fits(const BYTE __far *t)
{
    DWORD lim = seg_limit(FP_SEG(t)), o = FP_OFF(t);
    WORD n, i;
    DWORD style;
#define AT(k)   (o + (k) <= lim)
#define BYTEAT  (t[(WORD)(o - FP_OFF(t))])
#define SZ()    do { while (AT(0) && BYTEAT) o++; if (!AT(0)) return FALSE; o++; } while (0)
    if (!lim || !AT(12))
        return FALSE;
    style = *(const DWORD __far *)t;
    n = t[4];
    o += 13;
    if (!AT(0))
        return FALSE;
    if (BYTEAT == 0xFF) {
        if (!AT(2))
            return FALSE;
        o += 3;
    } else
        SZ();                           /* menu */
    if (!AT(0))
        return FALSE;
    SZ();                               /* class */
    if (!AT(0))
        return FALSE;
    SZ();                               /* caption */
    if (style & DS_SETFONT) {
        if (!AT(2))
            return FALSE;
        o += 2;
        SZ();                           /* face */
    }
    for (i = 0; i < n; i++) {
        if (!AT(14))
            return FALSE;
        o += 14;
        if (BYTEAT & 0x80)    /* class */
            o++;
        else
            SZ();
        if (!AT(0))
            return FALSE;
        if (BYTEAT == 0xFF) {  /* text */
            if (!AT(2))
                return FALSE;
            o += 3;
        } else
            SZ();
        if (!AT(0))
            return FALSE;
        o += 1 + BYTEAT;      /* the extra bytes */
        if (o - 1 > lim)
            return FALSE;
    }
    return TRUE;
#undef AT
#undef BYTEAT
#undef SZ
}

/* A caller's template whose header (style, item count, position and
   size: 13 bytes) cannot be read: no dialog, 0 (3.1, US27: a freed or
   not-present selector, 4 bytes before a segment's end). One that runs
   past its segment's end further on: no dialog either (3.1 faults there,
   ending the task; w16 refuses it, as for a bad header) */
static BOOL template_ok(const void __far *t)
{
    BYTE h[13];
    return gp_copy(h, t, sizeof h) == sizeof h && template_fits((const BYTE __far *)t);
}

HWND WINAPI CreateDialogIndirectParam(HINSTANCE hinst, const void __far *t, HWND owner,
                                      DLGPROC proc, LPARAM param)
{
    if (!template_ok(t))
        return 0;
    return create_dialog(hinst, (const BYTE __far *)t, owner, proc, param, FALSE);
}

HWND WINAPI CreateDialogIndirect(HINSTANCE hinst, const void __far *t, HWND owner, DLGPROC proc)
{
    if (!template_ok(t))
        return 0;
    return create_dialog(hinst, (const BYTE __far *)t, owner, proc, 0, FALSE);
}

HWND WINAPI CreateDialogParam(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param)
{
    HGLOBAL g;
    const BYTE __far *t = find_template(hinst, name, &g);
    HWND h;
    if (!t)
        return 0;
    h = create_dialog(hinst, t, owner, proc, param, FALSE);
    GlobalUnlock(g);
    FreeResource(g);
    return h;
}

HWND WINAPI CreateDialog(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc)
{
    return CreateDialogParam(hinst, name, owner, proc, 0);
}

/* the modal loop: the owner disabled, messages through IsDialogMessage */
static int modal_loop(HWND h, HWND owner)
{
    MSG m;
    int code;
    BOOL ownerwas = FALSE;
    /* DS_SYSMODAL: the system-modal window while it runs (3.1 SDK;
       Program Manager's Exit dialog: a click on Program Manager does
       nothing) */
    BOOL sysmodal = (GetWindowWord(h, DW_MODAL) & 4) != 0;
    HWND oldsm;
    /* ended already, in its WM_INITDIALOG: destroyed without being shown
       or its owner disabled (3.1 SDK, EndDialog; it was shown and painted
       first: USER audit, H17) */
    if (valid_wnd(h) && GetWindowWord(h, DW_ENDED)) {
        code = (int)GetWindowWord(h, DW_ENDCODE);
        DestroyWindow(h);
        return code;
    }
    oldsm = sysmodal ? SetSysModalWindow(h) : 0;
    if (owner && valid_wnd(owner)) {
        ownerwas = !EnableWindow(owner, FALSE);
    }
    /* bit 1: EndDialog enables the owner again (it was enabled before);
       bit 2: system modal */
    SetWindowWord(h, DW_MODAL, (ownerwas ? 3 : 1) | (sysmodal ? 4 : 0));
    ShowWindow(h, SW_SHOWNORMAL);
    UpdateWindow(h);
    while (valid_wnd(h) && !GetWindowWord(h, DW_ENDED)) {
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
        if (valid_wnd(h) && !GetWindowWord(h, DW_ENDED) && !PeekMessage(&m, 0, 0, 0, PM_NOREMOVE | PM_NOYIELD))
            send_message(owner ? owner : h, WM_ENTERIDLE, MSGF_DIALOGBOX, MAKELONG(h, 0));
    }
    code = valid_wnd(h) ? (int)GetWindowWord(h, DW_ENDCODE) : -1;
    if (sysmodal)
        SetSysModalWindow(oldsm);
    if (owner && valid_wnd(owner) && ownerwas)
        EnableWindow(owner, TRUE);
    if (valid_wnd(h)) {
        if (owner && valid_wnd(owner) && GetActiveWindow() == h)
            SetActiveWindow(owner);
        DestroyWindow(h);
    }
    return code;
}

/* MessageBox's dialog (msgbox.c): shown, focus on the default button */
int dialog_run(HWND dlg, HWND owner, HWND focus)
{
    SetWindowWord(dlg, DW_MODAL, 1);
    if (focus)
        SetWindowWord(dlg, DW_FOCUS, (WORD)focus);
    return modal_loop(dlg, owner);
}

int WINAPI DialogBoxIndirectParam(HINSTANCE hinst, HGLOBAL ht, HWND owner, DLGPROC proc, LPARAM param)
{
    const BYTE __far *t = (const BYTE __far *)GlobalLock(ht);
    HWND h;
    if (!t)
        return -1;
    if (!template_ok(t)) {              /* (one cut short: -1, no dialog) */
        GlobalUnlock(ht);
        return -1;
    }
    h = create_dialog(hinst, t, owner, proc, param, TRUE);
    GlobalUnlock(ht);
    return h ? modal_loop(h, owner) : -1;
}

int WINAPI DialogBoxIndirect(HINSTANCE hinst, HGLOBAL ht, HWND owner, DLGPROC proc)
{
    return DialogBoxIndirectParam(hinst, ht, owner, proc, 0);
}

int WINAPI DialogBoxParam(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param)
{
    HGLOBAL g;
    const BYTE __far *t = find_template(hinst, name, &g);
    HWND h;
    if (!t)
        return -1;
    h = create_dialog(hinst, t, owner, proc, param, TRUE);
    GlobalUnlock(g);
    FreeResource(g);
    return h ? modal_loop(h, owner) : -1;
}

int WINAPI DialogBox(HINSTANCE hinst, LPCSTR name, HWND owner, DLGPROC proc)
{
    return DialogBoxParam(hinst, name, owner, proc, 0);
}

void WINAPI EndDialog(HWND h, int code)
{
    if (!valid_wnd(h))
        return;
    SetWindowWord(h, DW_ENDED, 1);
    SetWindowWord(h, DW_ENDCODE, code);
    if (!GetWindowWord(h, DW_MODAL))
        return;
    /* the owner enabled before the dialog hides, so the activation goes
       back to it (ShellAbout's dialog left Program Manager inactive and
       deaf otherwise); a dialog its program hid already (Program
       Manager's Run, before WinExec) is not active and gives nothing */
    {
        PWND w = valid_wnd(h);
        if ((GetWindowWord(h, DW_MODAL) & 2) && w && w->hwndOwner && valid_wnd(w->hwndOwner))
            EnableWindow(w->hwndOwner, TRUE);
    }
    ShowWindow(h, SW_HIDE);
    PostMessage(h, WM_NULL, 0, 0);      /* wake the modal loop */
}

/* ---- items ---- */
HWND WINAPI GetDlgItem(HWND h, int id)
{
    HWND c;
    for (c = GetWindow(h, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
        if (GetWindowWord(c, GWW_ID) == (WORD)id)
            return c;
    return 0;
}

int WINAPI GetDlgCtrlID(HWND h)
{
    return GetWindowWord(h, GWW_ID);
}

LRESULT WINAPI SendDlgItemMessage(HWND h, int id, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND c = GetDlgItem(h, id);
    return c ? send_message(c, msg, wp, lp) : 0;
}

void WINAPI SetDlgItemText(HWND h, int id, LPCSTR s)
{
    HWND c = GetDlgItem(h, id);
    if (c)
        SetWindowText(c, s);
}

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

void WINAPI SetDlgItemInt(HWND h, int id, UINT v, BOOL sign)
{
    char b[8];
    wsprintf(b, sign ? "%d" : "%u", v);
    SetDlgItemText(h, id, b);
}

/* a bad lpTranslated: 0 (3.1) */
UINT WINAPI GetDlgItemInt(HWND h, int id, BOOL __far *ok, BOOL sign)
{
    /* (USER audit, H17: +32768 passed as signed and came back -32768; a
       long string of digits wrapped the sum to a small value that passed;
       a number longer than the buffer was read as its first digits; and
       an error still returned what was read, where the 3.1 SDK says 0) */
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

void WINAPI CheckDlgButton(HWND h, int id, UINT c)
{
    SendDlgItemMessage(h, id, BM_SETCHECK, c, 0);
}

UINT WINAPI IsDlgButtonChecked(HWND h, int id)
{
    return (UINT)SendDlgItemMessage(h, id, BM_GETCHECK, 0, 0);
}

void WINAPI CheckRadioButton(HWND h, int first, int last, int check)
{
    /* (a long, not an int: last 32767 made i <= last true for ever; USER
       audit, H17) */
    long i;
    for (i = first; i <= last; i++)
        SendDlgItemMessage(h, (int)i, BM_SETCHECK, i == check, 0);
}

HWND WINAPI GetNextDlgTabItem(HWND dlg, HWND c, BOOL prev)
{
    HWND s, best = 0, first = 0, last = 0;
    BOOL after = FALSE;
    for (s = GetWindow(dlg, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT)) {
        LONG st = GetWindowLong(s, GWL_STYLE);
        BOOL ok = (st & WS_TABSTOP) && (st & WS_VISIBLE) && !(st & WS_DISABLED);
        if (ok) {
            if (!first)
                first = s;
            last = s;
        }
        if (s == c) {
            if (prev && best)
                return best;
            after = TRUE;
            continue;
        }
        if (!ok)
            continue;
        if (!prev && after)
            return s;
        if (prev)
            best = s;
    }
    return prev ? (best ? best : last) : first;
}

/* a dialog item's group: from the item with WS_GROUP at or before it (or
   the first) to the one before the next WS_GROUP (or the last) */
static BOOL group_mark(HWND s)
{
    return (GetWindowLong(s, GWL_STYLE) & WS_GROUP) != 0;
}

static HWND group_next(HWND s, HWND first)
{
    HWND n = GetWindow(s, GW_HWNDNEXT);
    return !n || group_mark(n) ? first : n;
}

static HWND group_prev(HWND s, HWND first)
{
    HWND n;
    if (s != first)
        return GetWindow(s, GW_HWNDPREV);
    while ((n = GetWindow(s, GW_HWNDNEXT)) != 0 && !group_mark(n))
        s = n;
    return s;
}

HWND WINAPI GetNextDlgGroupItem(HWND dlg, HWND c, BOOL prev)
{
    /* the items between WS_GROUP marks around c, cycling (walked in
       place: a list of 64 cut longer groups; USER audit, M5) */
    HWND first, s, p;
    if (!c || GetParent(c) != dlg)
        return c;
    for (first = c; !group_mark(first) && (p = GetWindow(first, GW_HWNDPREV)) != 0; first = p)
        ;
    for (s = prev ? group_prev(c, first) : group_next(c, first); s && s != c;
         s = prev ? group_prev(s, first) : group_next(s, first))
        if (IsWindowVisible(s) && IsWindowEnabled(s))
            return s;
    return c;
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
    HWND s;
    char text[64], *p;
    ch = (char)(DWORD)AnsiUpper((LPSTR)MAKELP(0, (BYTE)ch));
    for (s = GetWindow(dlg, GW_CHILD); s; s = GetWindow(s, GW_HWNDNEXT)) {
        UINT code;
        if (!IsWindowVisible(s) || !IsWindowEnabled(s))
            continue;
        code = (UINT)send_message(s, WM_GETDLGCODE, 0, 0);
        if (code & (DLGC_HASSETSEL | DLGC_WANTCHARS))
            continue;
        if ((code & DLGC_STATIC) && (GetWindowLong(s, GWL_STYLE) & SS_NOPREFIX))
            continue;
        GetWindowText(s, text, sizeof text);
        for (p = text; *p; p++) {
            if (*p == '&' && p[1] == '&') {
                p++;                    /* "&&": a plain "&" (USER audit, M8) */
                continue;
            }
            if (*p == '&' && p[1]) {
                if ((char)(DWORD)AnsiUpper((LPSTR)MAKELP(0, (BYTE)p[1])) == ch)
                    return s;
                break;
            }
        }
    }
    return 0;
}

/* Enter and Esc not the control's own: a multi-line Edit control (or a
   superclass of one) without ES_WANTRETURN. Any other control that wants
   all keys has them. */
extern LRESULT WINAPI __loadds EditWndProc(HWND, UINT, WPARAM, LPARAM);
static BOOL edit_wants_return(HWND h)
{
    PWND w = valid_wnd(h);
    char cls[16];
    if (!w || (w->style & (ES_MULTILINE | ES_WANTRETURN)) != ES_MULTILINE)
        return TRUE;
    GetClassName(h, cls, sizeof cls);
    return lstr_cmpi(cls, "Edit") && ((PCLS)w->cls)->lpfnWndProc != (WNDPROC)EditWndProc;
}

BOOL WINAPI IsDialogMessage(HWND dlg, MSG __far *m)
{
    UINT code;
    HWND c;
    if (GP_BAD(m))                      /* a bad MSG: FALSE (3.1, US27) */
        return FALSE;
    if (!valid_wnd(dlg) || (m->hwnd != dlg && !IsChild(dlg, m->hwnd)))
        return FALSE;
    if (m->message != WM_KEYDOWN && m->message != WM_CHAR && m->message != WM_SYSCHAR) {
        TranslateMessage(m);
        DispatchMessage(m);
        return TRUE;
    }
    code = (UINT)send_message(m->hwnd, WM_GETDLGCODE, m->wParam, (LPARAM)m);
    /* a multi-line edit without ES_WANTRETURN says it wants all keys (3.1,
       US54) but Enter presses the default button (3.1 SDK, ES_WANTRETURN)
       and Esc cancels as in any other control (UNVERIFIED on 3.1) */
    if ((code & DLGC_WANTALLKEYS) && m->message == WM_KEYDOWN &&
        (m->wParam == VK_RETURN || m->wParam == VK_ESCAPE) && !edit_wants_return(m->hwnd))
        code &= ~DLGC_WANTALLKEYS;
    if (code & DLGC_WANTMESSAGE) {
        TranslateMessage(m);
        DispatchMessage(m);
        return TRUE;
    }
    if (m->message == WM_KEYDOWN) {
        switch (m->wParam) {
        case VK_TAB:
            if (!(code & DLGC_WANTTAB)) {
                send_message(dlg, WM_NEXTDLGCTL, (GetKeyState(VK_SHIFT) & 0x8000) != 0, 0);
                return TRUE;
            }
            break;
        case VK_LEFT:
        case VK_RIGHT:
        case VK_UP:
        case VK_DOWN:
            if (!(code & DLGC_WANTARROWS)) {
                c = GetNextDlgGroupItem(dlg, m->hwnd, m->wParam == VK_LEFT || m->wParam == VK_UP);
                set_dlg_focus(dlg, c);
                if (send_message(c, WM_GETDLGCODE, 0, 0) & DLGC_RADIOBUTTON)
                    button_click(c);
                return TRUE;
            }
            break;
        case VK_RETURN: {
            DWORD def = send_message(dlg, DM_GETDEFID, 0, 0);
            UINT id = HIWORD(def) == DC_HASDEFID ? LOWORD(def) : IDOK;
            /* a push button with the focus is the one pressed, whatever
               the default (US37 on 3.1: Return with the focus on the
               first of two buttons, the second the DEFPUSHBUTTON, gave
               the first's id; w16 gave the default's) */
            if (code & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON))
                id = GetWindowWord(m->hwnd, GWW_ID);
            c = GetDlgItem(dlg, id);
            if (!(code & DLGC_WANTALLKEYS)) {
                if (!c || IsWindowEnabled(c))
                    send_message(dlg, WM_COMMAND, id, MAKELONG(c, BN_CLICKED));
                return TRUE;
            }
            break;
        }
        case VK_ESCAPE:
            if (!(code & DLGC_WANTALLKEYS)) {
                c = GetDlgItem(dlg, IDCANCEL);
                if (!c || IsWindowEnabled(c))
                    send_message(dlg, WM_COMMAND, IDCANCEL, MAKELONG(c, BN_CLICKED));
                return TRUE;
            }
            break;
        }
    }
    if ((m->message == WM_CHAR && !(code & (DLGC_WANTCHARS | DLGC_HASSETSEL))) ||
        m->message == WM_SYSCHAR) {
        c = mnemonic_item(dlg, (char)m->wParam);
        if (c) {
            UINT dc = (UINT)send_message(c, WM_GETDLGCODE, 0, 0);
            if (dc & DLGC_STATIC) {
                /* a label or a group box: the next control after it that
                   is no label itself (3.1: Desktop's "Cursor Blink &Rate"
                   group box, then the labels Slow and Fast, then the bar:
                   Alt+R moves the bar, tests/scripts/cpl/dkblk*.txt) */
                HWND n = GetWindow(c, GW_HWNDNEXT);
                while (n && (!IsWindowVisible(n) || !IsWindowEnabled(n) ||
                             (send_message(n, WM_GETDLGCODE, 0, 0) & DLGC_STATIC)))
                    n = GetWindow(n, GW_HWNDNEXT);
                if (n)
                    set_dlg_focus(dlg, n);
            } else if (dc & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)) {
                /* a push button is clicked where the focus is: it stays
                   (US39 dlg.mb on 3.1: Alt+B with the focus in an edit,
                   the edit had it in the button's WM_COMMAND and after;
                   Program Manager's Run box after Browse... came back
                   with its caret in the command line) */
                button_click(c);
            } else if (dc & DLGC_BUTTON) {
                set_dlg_focus(dlg, c);
                button_click(c);
            } else
                set_dlg_focus(dlg, c);
            return TRUE;
        }
        if (m->message == WM_SYSCHAR)
            return FALSE;
    }
    TranslateMessage(m);
    DispatchMessage(m);
    return TRUE;
}
