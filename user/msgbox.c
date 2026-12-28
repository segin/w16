/**
 * @file msgbox.c
 * @brief MessageBox and SysErrorBox.
 *
 * MessageBox is laid out as Windows 3.1 lays it out on VGA with
 * the system font (measured, probe US4's first four screens; client
 * coordinates):
 *   - the icon (IDI_HAND, IDI_QUESTION, IDI_EXCLAMATION, IDI_ASTERISK) at
 *     x 18; the text (DrawText, word-wrapped) at x 68; the taller of the
 *     two at y 16, the other centred on it;
 *   - the width the largest of the text's, the title's + 36 and the
 *     buttons' (57 each, 18 apart), + 36 and 50 for an icon, less 2 and
 *     rounded to dialog units; the text wrapped at 5/8 of the screen less
 *     38 (88 with an icon), or as wide as title or buttons allow;
 *   - buttons 58 x 28, each one's place rounded to dialog units, 22 below
 *     the icon or text, 10 above the bottom;
 *   - the dialog centred on the screen (the class aligns its left edge to
 *     8 pixels: CS_BYTEALIGNWINDOW); a system-modal one with a thin border
 *     instead of the dialog frame.
 * Measured with probe MBH (boot-test case msgbox), VGA's system font.
 *
 * SysErrorBox:
 * As Windows 3.1 draws it on VGA (measured: probe TK85's fault boxes,
 * KERNEL's "Cannot find OLECLI.DLL", TK85 cases 4-7 calling it with
 * its texts; screen coordinates on 640 x 480): a window 160 high and 459
 * wide (wider for a longer line: the widest line + 48), centred on the
 * screen; a black line round it, inside it 4 pixels of dark blue, the
 * rest white; the caption (system font, black) centred in the line cell
 * at 16 from the top; the text's lines (apart at each LF, a last LF
 * making no line, not wrapped) centred, in three line cells at 48, 64
 * and 80, a fourth line left out: one or two lines from the second cell
 * on, three from the first (probe TK85, cases 4-9: "A\n\nB", "\nA\nB",
 * "A\nB\n\n" from the first, "A\nB" and "A\nB\n" from the second; a
 * line wider than the screen widens the box past it); push buttons 89 x 32 at
 * 112, centred at a quarter, half and three quarters of the width (the
 * quarter rounded down), the default one bold with the focus rectangle.
 * It takes neither the activation (the captions stay as they were) nor
 * the focus: the keys go to it whichever window has the focus (Return:
 * the default button; a button's mnemonic, with Alt or without), the
 * mouse to it alone, and only its own messages are dispatched while it
 * is up (the program behind it may have just faulted). Its frame has
 * the active caption's colour, its inside is white; Tab makes the next
 * button the default, with Shift too, Escape is Cancel (probe MBH).
 * UNVERIFIED: the mouse's clicks on 3.1, other screen sizes.
 */
#include "user.h"

/** The dialog class, and where a dialog keeps its default button's id. */
#define DIALOG_CLASS  MAKEINTRESOURCE(32770)
#define DW_DEFID      18

/** MessageBox's measures (see the top): the margin, an icon and its room,
 *  the buttons, how far apart they start, what is added to text or title. */
#define MARGIN        16
#define TEXT_X        18
#define ICON_SIZE     32
#define ICON_ROOM     50
#define BTN_CX        58
#define BTN_CY        28
#define BTN_STEP      75
#define BTN_GAP       18
#define EXTRA_CX      36
/** The mode bits of MessageBox's type. */
#define MODE_MASK     0x3000

/** SysErrorBox's measures: the box, its frame, its line cells. */
#define SEB_CX        459
#define SEB_CY        160
#define SEB_FRAME     4
#define SEB_LINE      16
#define SEB_CAPTION_Y 15
#define SEB_TEXT_Y    47
#define SEB_LINES     3
#define SEB_BTN_CX    89
#define SEB_BTN_CY    32
#define SEB_BTN_Y     111

/** What DrawText does with a line of SysErrorBox's, and a title. */
#define ONE_LINE      (DT_SINGLELINE | DT_NOPREFIX)

/** A box's buttons. */
typedef struct {
    UINT n;                     /* how many: 1 to 3 */
    UINT def;                   /* the default one */
    int  esc;                   /* the one Escape chooses, -1 for none */
    const char *names[3];
    BYTE ids[3];
} BUTTONS;

int dialog_run(HWND dlg, HWND owner, HWND focus);       /* dlg.c */

static int mb_result;
/** What IDCANCEL (Esc, the system menu's Close) gives in the box up now:
 *  IDCANCEL with a Cancel button, IDOK in an OK box, else 0, nothing (it
 *  ended a Yes/No box with IDCANCEL, which its caller never expects: USER
 *  audit, H18; UNVERIFIED on 3.1, the rule Windows documents). */
static int mb_cancel;

/** SysErrorBox's text and choice, for its dialog procedure. */
typedef struct {
    LPCSTR text, caption;
    int    lines;               /* the text's */
    int    result;              /* the button chosen, 0 for none yet */
} SEB;
static SEB seb;
HWND hwndErrorBox;              /* input.c: the keys go to it */

/** @brief The larger of two numbers. */
static int larger(int a, int b)
{
    return a > b ? a : b;
}

/** @brief An ASCII letter's capital; any other character as it is. */
static char up(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

/** @brief The width of a line in the DC's font. @param n its length, -1 to
 *         its end */
static int line_width(HDC hdc, LPCSTR s, int n)
{
    RECT r;
    SetRect(&r, 0, 0, 0, 0);
    DrawText(hdc, s, n, &r, DT_CALCRECT | ONE_LINE);
    return r.right;
}

/* ---- MessageBox's dialog ---- */

/** @brief The box's dialog procedure: a button ends it. */
static BOOL CALLBACK __loadds mb_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg != WM_COMMAND)
        return msg == WM_INITDIALOG;
    if (wp == IDCANCEL) {
        if (!mb_cancel)
            return TRUE;
        wp = mb_cancel;
    }
    if (wp < IDOK || wp > IDNO)
        return FALSE;
    mb_result = wp;
    EndDialog(h, wp);
    return TRUE;
}

/**
 * @brief A length in pixels as the dialog template MessageBox makes gives
 *        it back: rounded to dialog units.
 * @param v     the length
 * @param c     the system font's average width (units 4) or height (8)
 * @param units how many units c is
 */
static int in_units(int v, int c, int units)
{
    return MulDiv(MulDiv(v, units, c), c, units);
}

/**
 * @brief Makes a control of the box.
 * @param style its style, but WS_CHILD and WS_VISIBLE
 */
static HWND control(HWND dlg, LPCSTR cls, LPCSTR text, DWORD style, int x, int y, int cx, int cy,
                    int id)
{
    return create_window(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, cx, cy, dlg, (HMENU)id,
                         hInstUser, NULL);
}

/**
 * @brief Makes the box's window.
 * @param cw, ch    its client area's size
 * @param sysmodal TRUE for a system-modal one: a thin border (3.1, MBH)
 */
static HWND make_dialog(HWND owner, LPCSTR caption, int cw, int ch, BOOL sysmodal)
{
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU, ex = 0;
    int ww = cw + 2 * sysmet[SM_CXBORDER];
    int wh = ch + sysmet[SM_CYCAPTION] + sysmet[SM_CYBORDER];
    HWND dlg;
    if (!sysmodal) {
        style |= DS_MODALFRAME;
        ex = WS_EX_DLGMODALFRAME;
        ww += 2 * sysmet[SM_CXDLGFRAME];
        wh += 2 * sysmet[SM_CYDLGFRAME];
    }
    dlg = create_window(ex, DIALOG_CLASS, caption, style, (sysmet[SM_CXSCREEN] - ww) / 2,
                        (sysmet[SM_CYSCREEN] - wh + 1) / 2, ww, wh, owner, 0, hInstUser, NULL);
    if (dlg) {
        PW(dlg)->flags |= WF_DLG;
        SetWindowLong(dlg, DWL_DLGPROC, (LONG)(DLGPROC)mb_proc);
    }
    return dlg;
}

/**
 * @brief Runs the box.
 * @param b its buttons
 * @return the chosen one's id
 */
static int run_dialog(HWND dlg, HWND owner, const BUTTONS *b, BOOL sysmodal)
{
    /* (both kept for a box opened from this one's: they were clobbered; USER
       audit, H18) */
    int old_result = mb_result, old_cancel = mb_cancel, r;
    HWND focus = GetDlgItem(dlg, b->ids[b->def]), oldsm = 0;
    mb_result = 0;
    mb_cancel = b->esc >= 0 ? IDCANCEL : b->n == 1 && b->ids[0] == IDOK ? IDOK : 0;
    /* MB_SYSTEMMODAL: the system-modal window meanwhile (3.1, US43: Alt+Tab
       and Alt+Esc did nothing while it was up) */
    if (sysmodal)
        oldsm = SetSysModalWindow(dlg);
    r = dialog_run(dlg, sysmodal ? 0 : owner, focus);
    if (sysmodal)
        SetSysModalWindow(oldsm);
    if (r <= 0)
        r = mb_result ? mb_result : b->ids[0];
    mb_result = old_result;
    mb_cancel = old_cancel;
    return r;
}

/**
 * @brief Lays the box out, shows it and waits for the choice.
 * @param owner    the owner window, 0 for none
 * @param text     the text
 * @param caption  the title
 * @param icon     the icon, 0 for none
 * @param b        the buttons
 * @param sysmodal TRUE for a system-modal box
 * @return the chosen button's id, 0 when there could be no box
 */
static int box(HWND owner, LPCSTR text, LPCSTR caption, HICON icon, const BUTTONS *b, BOOL sysmodal)
{
    int room = icon ? ICON_ROOM : 0;            /* the icon's */
    int btns = b->n * BTN_STEP - BTN_GAP;       /* the buttons' width */
    int width, most, texth, tall, y, x;
    HWND dlg, c;
    RECT tr;
    HDC hdc;
    UINT i;
    /* the text at most 5/8 of the screen, wider for the buttons or the title */
    hdc = GetDC(0);
    SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    width = larger(line_width(hdc, caption, -1) + EXTRA_CX, btns);
    most = larger((sysmet[SM_CXSCREEN] >> 3) * 5, width) - 38 - room;
    SetRect(&tr, 0, 0, most, 0);
    DrawText(hdc, text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS);
    ReleaseDC(0, hdc);
    texth = tr.bottom;
    tall = icon ? larger(texth, ICON_SIZE) : texth;
    width = larger(width, tr.right) + EXTRA_CX + room;
    y = MARGIN + tall + 22;                     /* the buttons' */

    dlg = make_dialog(owner, caption, in_units(width - 2, cxSysChar, 4), y + BTN_CY + 10, sysmodal);
    if (!dlg)
        return 0;
    if (icon) {
        c = control(dlg, "Static", NULL, SS_ICON, TEXT_X, MARGIN + (tall - ICON_SIZE) / 2,
                    ICON_SIZE, ICON_SIZE, -1);
        if (c)
            send_message(c, STM_SETICON, (WPARAM)icon, 0);
    }
    control(dlg, "Static", text, SS_LEFT | SS_NOPREFIX, TEXT_X + room, MARGIN + (tall - texth) / 2,
            tr.right + 1, texth, -1);
    x = ((width - btns) >> 1) - 1;
    for (i = 0; i < b->n; i++) {
        c = control(dlg, "Button", b->names[i],
                    WS_TABSTOP | (i ? 0 : WS_GROUP) | (i == b->def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                    in_units(x + i * BTN_STEP, cxSysChar, 4), y, BTN_CX, BTN_CY, b->ids[i]);
        if (i == b->def && c)
            SetWindowWord(dlg, DW_DEFID, b->ids[i]);
    }
    return run_dialog(dlg, owner, b, sysmodal);
}

/* ---- MB_TASKMODAL without an owner ---- */

/** @brief Whether a top-level window is a task's and enabled. */
static BOOL task_window(HWND h, HQUEUE hq)
{
    return PW(h)->hq == hq && !(PW(h)->style & WS_DISABLED);
}

/**
 * @brief Disables the current task's enabled top-level windows (3.1 SDK; w16
 *        ignored it: USER audit, H18).
 * @param count receives how many
 * @return their list, for enable_task; 0 if there are none, or no memory
 */
static HGLOBAL disable_task(WORD *count)
{
    HQUEUE hq = cur_hq();
    HWND first = PW(hwndDesktop)->hwndChild, t, __far *list;
    HGLOBAL g;
    WORD n = 0, i = 0;
    *count = 0;
    for (t = first; t; t = PW(t)->hwndNext)
        if (task_window(t, hq))
            n++;
    g = n ? GlobalAlloc(GMEM_MOVEABLE, n * sizeof(HWND)) : 0;
    if (!g)
        return 0;
    list = (HWND __far *)GlobalLock(g);
    for (t = first; t && i < n; t = PW(t)->hwndNext)
        if (task_window(t, hq))
            list[i++] = t;
    /* (the list first: EnableWindow sends messages) */
    for (n = 0; n < i; n++)
        EnableWindow(list[n], FALSE);
    GlobalUnlock(g);
    *count = i;
    return g;
}

/** @brief Enables the windows disable_task disabled. @param g its list, or 0 */
static void enable_task(HGLOBAL g, WORD count)
{
    HWND __far *list;
    WORD i;
    if (!g)
        return;
    list = (HWND __far *)GlobalLock(g);
    for (i = 0; i < count; i++)
        if (valid_wnd(list[i]))
            EnableWindow(list[i], TRUE);
    GlobalUnlock(g);
    GlobalFree(g);
}

/* ---- SysErrorBox's box ---- */

/** @brief A line's length, up to its LF or the text's end. */
static int line_len(LPCSTR s)
{
    int n = 0;
    while (s[n] && s[n] != '\n')
        n++;
    return n;
}

/** @brief WM_PAINT of the box: its frame in the active caption's colour, the
 *         caption and up to three lines, black. */
static void seb_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HBRUSH old;
    LPCSTR s = seb.text;
    RECT c, r;
    int i, n;
    GetClientRect(h, &c);
    old = SelectObject(dc, sysbrush[COLOR_ACTIVECAPTION]);
    PatBlt(dc, 0, 0, c.right, SEB_FRAME, PATCOPY);
    PatBlt(dc, 0, c.bottom - SEB_FRAME, c.right, SEB_FRAME, PATCOPY);
    PatBlt(dc, 0, 0, SEB_FRAME, c.bottom, PATCOPY);
    PatBlt(dc, c.right - SEB_FRAME, 0, SEB_FRAME, c.bottom, PATCOPY);
    SelectObject(dc, old);
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    SetTextColor(dc, RGB(0, 0, 0));
    SetBkColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    SetRect(&r, 0, SEB_CAPTION_Y, c.right, SEB_CAPTION_Y + SEB_LINE);
    DrawText(dc, seb.caption, -1, &r, DT_CENTER | ONE_LINE);
    /* one or two lines from the second cell on */
    i = seb.lines >= SEB_LINES ? 0 : 1;
    SetRect(&r, 0, SEB_TEXT_Y + i * SEB_LINE, c.right, SEB_TEXT_Y + (i + 1) * SEB_LINE);
    for (n = seb.lines; n && i < SEB_LINES; n--, i++) {
        int k = line_len(s);
        DrawText(dc, s, k, &r, DT_CENTER | ONE_LINE);
        OffsetRect(&r, 0, SEB_LINE);
        s += k + (s[k] != 0);
    }
    EndPaint(h, &ps);
}

/** @brief The box's dialog procedure. */
static BOOL CALLBACK __loadds seb_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    RECT c;
    switch (msg) {
    case WM_COMMAND:
        if (wp >= 1 && wp <= 3 && HIWORD(lp) == BN_CLICKED)
            seb.result = wp;
        return TRUE;
    case WM_MOUSEACTIVATE:
        SetWindowLong(h, DWL_MSGRESULT, MA_NOACTIVATE);
        return TRUE;
    case WM_ERASEBKGND:
        /* (white whatever the window colour is) */
        GetClientRect(h, &c);
        FillRect((HDC)wp, &c, GetStockObject(WHITE_BRUSH));
        SetWindowLong(h, DWL_MSGRESULT, 1);
        return TRUE;
    case WM_PAINT:
        seb_paint(h);
        return TRUE;
    }
    return FALSE;
}

/** The box while it is up. */
typedef struct {
    HWND dlg, btn[3];
    const BUTTONS *b;
    UINT def;                   /* the default button now */
    int  pressed;               /* the button the mouse holds down, or -1 */
    WORD held;                  /* Return or Space held on the default one */
} RUN;

/**
 * @brief The mouse: the box tracks its buttons itself (pressed while the
 *        pointer is over the one pressed, chosen on the release over it),
 *        with the capture on the box.
 *
 * A button left to itself takes the focus on a press, which activates the box
 * and sends the program that just faulted WM_ACTIVATE, WM_KILLFOCUS ...; a
 * window of that program could take the focus back, the button then lost its
 * capture and the release did nothing: the box took no clicks.
 */
static void seb_mouse(RUN *run, const MSG *m)
{
    RECT r;
    HWND btn;
    UINT i;
    if (run->pressed < 0) {
        if (m->message != WM_LBUTTONDOWN && m->message != WM_LBUTTONDBLCLK)
            return;
        for (i = 0; i < run->b->n; i++)
            if (run->btn[i] && m->hwnd == run->btn[i]) {
                run->pressed = i;
                SetCapture(run->dlg);
                SendMessage(run->btn[i], BM_SETSTATE, 1, 0);
            }
        return;
    }
    btn = run->btn[run->pressed];
    if (!valid_wnd(btn))
        return;
    GetWindowRect(btn, &r);
    if (m->message == WM_MOUSEMOVE)
        SendMessage(btn, BM_SETSTATE, PtInRect(&r, m->pt), 0);
    else if (m->message == WM_LBUTTONUP) {
        SendMessage(btn, BM_SETSTATE, 0, 0);
        if (GetCapture() == run->dlg)
            ReleaseCapture();
        if (PtInRect(&r, m->pt))
            seb.result = run->b->ids[run->pressed];
        run->pressed = -1;
    }
}

/** @brief Makes the next button the default one, with the focus rectangle. */
static void next_default(RUN *run)
{
    send_message(run->btn[run->def], WM_KILLFOCUS, 0, 0);
    SendMessage(run->btn[run->def], BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
    run->def = (run->def + 1) % run->b->n;
    SendMessage(run->btn[run->def], BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
    send_message(run->btn[run->def], WM_SETFOCUS, 0, 0);
}

/** @brief A button's mnemonic ('C' for "&Close"), 0 for none. */
static char mnemonic(const char *name)
{
    for (; *name; name++)
        if (name[0] == '&' && name[1])
            return up(name[1]);
    return 0;
}

/**
 * @brief A key: Return and Space press the default button, their release
 *        chooses it; Tab makes the next button the default; Escape is Cancel;
 *        a mnemonic chooses its button.
 */
static void seb_key(RUN *run, const MSG *m)
{
    const BUTTONS *b = run->b;
    BOOL idle = !run->held && run->pressed < 0;
    UINT i;
    char k;
    switch (m->message) {
    case WM_KEYDOWN:
        switch (m->wParam) {
        case VK_RETURN:
        case VK_SPACE:
            if (idle) {
                run->held = m->wParam;
                SendMessage(run->btn[run->def], BM_SETSTATE, 1, 0);
            }
            return;
        case VK_TAB:
            if (idle && b->n > 1)
                next_default(run);
            return;
        case VK_ESCAPE:
            if (b->esc >= 0)
                seb.result = b->ids[b->esc];
            return;
        }
        break;
    case WM_KEYUP:
        if (run->held && m->wParam == run->held) {
            seb.result = b->ids[run->def];
            return;
        }
        break;
    case WM_CHAR:
    case WM_SYSCHAR:
        k = up((char)m->wParam);
        for (i = 0; i < b->n; i++)
            if (k && mnemonic(b->names[i]) == k)
                seb.result = b->ids[i];
        return;
    }
    TranslateMessage(m);
}

/** @brief Takes the box's messages until a button is chosen. */
static void seb_loop(RUN *run)
{
    MSG m;
    while (!seb.result && valid_wnd(run->dlg)) {
        if (!PeekMessage(&m, run->dlg, 0, 0, PM_REMOVE))
            WaitMessage();
        else if (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST)
            seb_mouse(run, &m);
        else if (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST)
            seb_key(run, &m);
        else
            DispatchMessage(&m);
    }
    if (run->pressed >= 0 && GetCapture() == run->dlg)
        ReleaseCapture();
}

/** @brief Counts the text's lines into seb. @return the width of the widest,
 *         or of the caption */
static int measure_lines(void)
{
    HDC hdc = GetDC(0);
    LPCSTR s = seb.text;
    int widest, n;
    SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    widest = line_width(hdc, seb.caption, -1);
    for (seb.lines = 1;; seb.lines++) {
        n = line_len(s);
        widest = larger(widest, line_width(hdc, s, n));
        if (!s[n] || !s[n + 1])         /* (a last LF: no line more) */
            break;
        s += n + 1;
    }
    ReleaseDC(0, hdc);
    return widest;
}

/**
 * @brief Shows the box and waits for the choice.
 * @param text    the text, may be NULL
 * @param caption the caption, may be NULL
 * @param b       the buttons; their ids are their places: 1 left, 2 middle,
 *                3 right
 * @return the chosen button's place
 */
static int seb_run(LPCSTR text, LPCSTR caption, const BUTTONS *b)
{
    SEB old = seb;                      /* a box this one comes over */
    HWND oldbox = hwndErrorBox;
    RUN run;
    int w, x, y, r;
    UINT i;
    seb.text = text ? text : "";
    seb.caption = caption ? caption : "";
    seb.result = 0;
    w = larger(measure_lines() + 48, SEB_CX);
    x = (sysmet[SM_CXSCREEN] - w + 1) / 2;
    y = (sysmet[SM_CYSCREEN] - SEB_CY) / 2;
    run.dlg = create_window(0, DIALOG_CLASS, seb.caption, WS_POPUP | WS_BORDER, x, y, w, SEB_CY,
                            0, 0, hInstUser, NULL);
    if (!run.dlg) {
        seb = old;
        return b->ids[0];
    }
    run.b = b;
    run.def = b->def;
    run.pressed = -1;
    run.held = 0;
    PW(run.dlg)->flags |= WF_DLG;
    SetWindowLong(run.dlg, DWL_DLGPROC, (LONG)(DLGPROC)seb_proc);
    for (i = 0; i < b->n; i++)          /* (client coordinates) */
        run.btn[i] = control(run.dlg, "Button", b->names[i],
                             i == b->def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON,
                             b->ids[i] * (w / 4) - SEB_BTN_CX / 2 - 1, SEB_BTN_Y,
                             SEB_BTN_CX, SEB_BTN_CY, b->ids[i]);
    /* (the focus rectangle without the focus) */
    if (run.btn[b->def])
        send_message(run.btn[b->def], WM_SETFOCUS, 0, 0);
    hwndErrorBox = run.dlg;
    /* (placed again: the dialog class put its left edge on 8 pixels as it was
       made, CS_BYTEALIGNWINDOW; 3.1's box is not) */
    SetWindowPos(run.dlg, 0, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    UpdateWindow(run.dlg);
    seb_loop(&run);
    hwndErrorBox = oldbox;
    r = seb.result ? seb.result : b->ids[run.def];
    if (valid_wnd(run.dlg))
        DestroyWindow(run.dlg);
    seb = old;
    return r;
}

/**
 * @brief MessageBox's box drawn as SysErrorBox's: one button in the middle,
 *        two left and right, three in all places.
 * @param b the buttons, with MessageBox's ids
 * @return the chosen button's id
 */
static int hard_box(LPCSTR text, LPCSTR caption, const BUTTONS *b)
{
    BUTTONS placed = *b;
    UINT i;
    int r;
    for (i = 0; i < b->n; i++)
        placed.ids[i] = (BYTE)(b->n == 1 ? 2 : b->n == 2 ? 1 + 2 * i : 1 + i);
    r = seb_run(text, caption, &placed);
    for (i = 0; i < b->n; i++)
        if (placed.ids[i] == r)
            return b->ids[i];
    return b->ids[b->def];
}

/* ---- the functions ---- */

/** @brief Adds a button to b. @param id its id; Escape chooses it if esc */
static void add_button(BUTTONS *b, const char *name, int id, BOOL esc)
{
    if (esc)
        b->esc = b->n;
    b->names[b->n] = name;
    b->ids[b->n++] = (BYTE)id;
}

/**
 * @brief USER.1, MessageBox. A system-modal box with the stop sign or
 *        without an icon is SysErrorBox's: the thick frame, the caption
 *        inside, no icon, the text not wrapped (3.1, probe MBH); the others
 *        are dialogs.
 * @param owner   the owner window, 0 for none
 * @param text    the text
 * @param caption the title, NULL for "Error" (UNVERIFIED)
 * @param type    MB_ flags
 * @return the chosen button's id, 0 when there could be no box
 */
int WINAPI MessageBox(HWND owner, LPCSTR text, LPCSTR caption, UINT type)
{
    /* by id, from IDOK on */
    static const char *const names[] = { "OK", "Cancel", "&Abort", "&Retry", "&Ignore", "&Yes", "&No" };
    /* by type, MB_OK to MB_RETRYCANCEL */
    static const BYTE sets[6][3] = {
        { IDOK }, { IDOK, IDCANCEL }, { IDABORT, IDRETRY, IDIGNORE },
        { IDYES, IDNO, IDCANCEL }, { IDYES, IDNO }, { IDRETRY, IDCANCEL }
    };
    UINT set = type & MB_TYPEMASK, icon = type & MB_ICONMASK, i;
    BOOL sysmodal = (type & MODE_MASK) == MB_SYSTEMMODAL;
    LPCSTR iconid = 0;
    HGLOBAL others = 0;
    WORD count = 0;
    BUTTONS b;
    int r;
    if (set > MB_RETRYCANCEL)
        set = MB_OK;
    b.n = 0;
    b.esc = -1;
    for (i = 0; i < 3 && sets[set][i]; i++)
        add_button(&b, names[sets[set][i] - IDOK], sets[set][i], sets[set][i] == IDCANCEL);
    b.def = (type & MB_DEFMASK) >> 8;
    if (b.def >= b.n)
        b.def = 0;
    if (!text)
        text = "";
    if (!caption)
        caption = "Error";
    if (sysmodal && (!icon || icon == MB_ICONHAND))
        return cur_hq() ? hard_box(text, caption, &b) : 0;
    switch (icon) {
    case MB_ICONHAND:        iconid = IDI_HAND; break;
    case MB_ICONQUESTION:    iconid = IDI_QUESTION; break;
    case MB_ICONEXCLAMATION: iconid = IDI_EXCLAMATION; break;
    case MB_ICONASTERISK:    iconid = IDI_ASTERISK; break;
    }
    if ((type & MB_TASKMODAL) && !owner)
        others = disable_task(&count);
    r = box(owner, text, caption, iconid ? LoadIcon(0, iconid) : 0, &b, sysmodal);
    enable_task(others, count);
    return r;
}

/**
 * @brief USER.320, SysErrorBox (Schulman ch. 6): KERNEL's FatalAppExit, its
 *        "File Error" and its Application Error boxes use it (ARCHITECTURE.md
 *        9.7). The text goes to USER.LOG too.
 * @param text    the text
 * @param caption the caption
 * @param b1      the left button: an SEB_ code (1 OK, 2 Cancel, 3 Yes, 4 No,
 *                5 Retry, 6 Abort, 7 Ignore, 8 Close; 8000h: the default) or
 *                0 for none
 * @param b2      the middle one
 * @param b3      the right one
 * @return the position chosen: 1, 2 or 3
 */
int WINAPI U_SYSERRORBOX(LPCSTR text, LPCSTR caption, WORD b1, WORD b2, WORD b3)
{
    /* by code, from 1 on */
    static const char *const names[] = { "OK", "Cancel", "&Yes", "&No", "&Retry", "&Abort",
                                         "&Ignore", "&Close" };
    BUTTONS b;
    WORD codes[3], k;
    UINT i;
    int r;
    codes[0] = b1, codes[1] = b2, codes[2] = b3;
    ulog("SysErrorBox: ");
    if (caption)
        ulog(caption);
    ulog(": ");
    if (text)
        ulog(text);
    ulog("\r\n");
    b.n = b.def = 0;
    b.esc = -1;
    for (i = 0; i < 3; i++) {
        k = codes[i] & 0x7FFF;
        if (!k || k > 8)
            continue;
        if (codes[i] & 0x8000)
            b.def = b.n;
        add_button(&b, names[k - 1], i + 1, k == 2);
    }
    if (!b.n)
        add_button(&b, names[0], 2, FALSE);
    r = seb_run(text, caption, &b);
    return r >= 1 && r <= 3 ? r : b.ids[0];
}
