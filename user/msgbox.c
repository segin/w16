/*
 * msgbox.c - MessageBox, laid out as Windows 3.1 lays it out on VGA with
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
 */
#include "user.h"

HWND create_window(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE,
                   void __far *);

static int mb_result;
/* what IDCANCEL (Esc, the system menu's Close) gives in the box up now:
   IDCANCEL with a Cancel button, IDOK in an OK box, else 0, nothing (it
   ended a Yes/No box with IDCANCEL, which its caller never expects: USER
   audit, H18; UNVERIFIED on 3.1, the rule Windows documents) */
static int mb_cancel;

static BOOL CALLBACK __loadds mb_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_COMMAND && wp == IDCANCEL) {
        if (!mb_cancel)
            return TRUE;
        wp = mb_cancel;
    }
    if (msg == WM_COMMAND && wp >= IDOK && wp <= IDNO) {
        mb_result = wp;
        EndDialog(h, wp);
        return TRUE;
    }
    return msg == WM_INITDIALOG;
}

/**
 * @brief A length in pixels as the dialog template MessageBox makes gives
 *        it back: rounded to dialog units.
 * @param c the system font's average width (dx: 4 units) or height (8)
 */
static int in_units(int v, int c, int units)
{
    return MulDiv(MulDiv(v, units, c), c, units);
}

/* the box: text, an optional icon, n buttons labelled names[i] with
   control ids ids[i], def the default one; returns the id chosen */
static int box(HWND owner, LPCSTR text, LPCSTR caption, LPCSTR iconid, const char *const *names,
               const BYTE *ids, UINT n, UINT def, BOOL sysmodal)
{
    UINT i;
    HICON icon = 0;
    HWND dlg, c;
    RECT tr;
    int tx, cw, ch, top, by, bx, iy = 16, ty = 16, textw, texth, capw;
    HDC hdc;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | (sysmodal ? 0 : DS_MODALFRAME);
    if (iconid)
        icon = LoadIcon(0, iconid);
    if (!text)
        text = "";
    if (!caption)
        caption = "Error";              /* UNVERIFIED */
    /* the text's size */
    hdc = GetDC(0);
    SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    {
        /* at most 5/8 of the screen, wider for the buttons or the title */
        int bw = n * 57 + (n - 1) * 18, most = (sysmet[SM_CXSCREEN] >> 3) * 5 - 38 - (icon ? 50 : 0);
        SetRect(&tr, 0, 0, 0, 0);
        DrawText(hdc, caption, -1, &tr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        capw = tr.right + 36 > bw ? tr.right + 36 : bw;
        if (capw - 38 - (icon ? 50 : 0) > most)
            most = capw - 38 - (icon ? 50 : 0);
        SetRect(&tr, 0, 0, most, 0);
    }
    DrawText(hdc, text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS);
    ReleaseDC(0, hdc);
    textw = tr.right;
    texth = tr.bottom;
    tx = icon ? 68 : 18;
    if (icon) {
        if (texth > 32)
            iy = 16 + (texth - 32) / 2;
        else
            ty = 16 + (32 - texth) / 2;
    }
    top = 16 + (icon && texth < 32 ? 32 : texth);
    if (capw < textw)
        capw = textw;
    capw += 36 + (icon ? 50 : 0);
    cw = in_units(capw - 2, cxSysChar, 4);
    by = top + 22;
    ch = by + 28 + 10;
    {
        int ww = cw + 2 * (sysmodal ? 0 : sysmet[SM_CXDLGFRAME]) + 2 * sysmet[SM_CXBORDER];
        int wh = ch + sysmet[SM_CYCAPTION] + 2 * (sysmodal ? 0 : sysmet[SM_CYDLGFRAME]) + sysmet[SM_CYBORDER];
        int x = (sysmet[SM_CXSCREEN] - ww) / 2, y = (sysmet[SM_CYSCREEN] - wh + 1) / 2;
        /* (a system-modal one has a thin border: 3.1, MBH) */
        dlg = create_window(sysmodal ? 0 : WS_EX_DLGMODALFRAME, MAKEINTRESOURCE(32770), caption, style,
                            x, y, ww, wh, owner, 0, hInstUser, NULL);
    }
    if (!dlg)
        return 0;
    PW(dlg)->flags |= WF_DLG;
    SetWindowLong(dlg, 4, (LONG)(DLGPROC)mb_proc);         /* DWL_DLGPROC */
    if (icon) {
        c = create_window(0, "Static", NULL, WS_CHILD | WS_VISIBLE | SS_ICON, 18, iy, 32, 32, dlg,
                          (HMENU)-1, hInstUser, NULL);
        if (c)
            send_message(c, STM_SETICON, (WPARAM)icon, 0);
    }
    create_window(0, "Static", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, tx, ty,
                  textw + 1, texth, dlg, (HMENU)-1, hInstUser, NULL);
    bx = ((capw - (int)(n * 57 + (n - 1) * 18)) >> 1) - 1;
    for (i = 0; i < n; i++) {
        UINT id = ids[i];
        c = create_window(0, "Button", names[i],
                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i == def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON) |
                          (i == 0 ? WS_GROUP : 0),
                          in_units(bx + i * 75, cxSysChar, 4), by, 58, 28, dlg, (HMENU)id, hInstUser, NULL);
        if (i == def && c)
            SetWindowWord(dlg, 18, id);                     /* the default id */
    }
    if (sysmodal)
        owner = 0;
    {
        HWND f = GetDlgItem(dlg, ids[def]);
        int r;
        extern int dialog_run(HWND dlg, HWND owner, HWND focus);
        HWND oldsm = 0;
        /* (both kept for a box opened from this one's: they were
           clobbered; USER audit, H18) */
        int old_result = mb_result, old_cancel = mb_cancel;
        mb_result = 0;
        mb_cancel = 0;
        for (i = 0; i < n; i++)
            if (ids[i] == IDCANCEL)
                mb_cancel = IDCANCEL;
        if (!mb_cancel && n == 1 && ids[0] == IDOK)
            mb_cancel = IDOK;
        /* MB_SYSTEMMODAL: the system-modal window meanwhile (3.1, US43:
           Alt+Tab and Alt+Esc did nothing while it was up) */
        if (sysmodal)
            oldsm = SetSysModalWindow(dlg);
        r = dialog_run(dlg, owner, f);
        if (sysmodal)
            SetSysModalWindow(oldsm);
        {
            int res = r > 0 ? r : (mb_result ? mb_result : ids[0]);
            mb_result = old_result;
            mb_cancel = old_cancel;
            return res;
        }
    }
}

static int hard_box(LPCSTR text, LPCSTR caption, const char *const *names, const BYTE *ids, UINT n,
                    UINT def);

/**
 * @brief USER.1, MessageBox. A system-modal box with the stop sign or
 *        without an icon is SysErrorBox's: the thick frame, the caption
 *        inside, no icon, the text not wrapped (3.1, probe MBH); the others
 *        are dialogs.
 * @param owner the owner window, 0 for none
 * @param text the text
 * @param caption the title, NULL for "Error"
 * @param type MB_ flags
 * @return the chosen button's ID, 0 when there could be no box
 */
int WINAPI MessageBox(HWND owner, LPCSTR text, LPCSTR caption, UINT type)
{
    static const char *const allnames[] = { "OK", "Cancel", "&Abort", "&Retry", "&Ignore", "&Yes", "&No" };
    static const BYTE sets[6][4] = {
        { IDOK, 0 }, { IDOK, IDCANCEL, 0 }, { IDABORT, IDRETRY, IDIGNORE, 0 },
        { IDYES, IDNO, IDCANCEL, 0 }, { IDYES, IDNO, 0 }, { IDRETRY, IDCANCEL, 0 }
    };
    const char *names[4];
    UINT set = type & MB_TYPEMASK, n = 0, def;
    LPCSTR iconid = 0;
    if (set > 5)
        set = 0;
    while (n < 4 && sets[set][n]) {
        names[n] = allnames[sets[set][n] - 1];
        n++;
    }
    def = (type & MB_DEFMASK) >> 8;
    if (def >= n)
        def = 0;
    if ((type & 0x3000) == MB_SYSTEMMODAL &&
        (!(type & MB_ICONMASK) || (type & MB_ICONMASK) == MB_ICONHAND))
        return cur_hq() ? hard_box(text, caption ? caption : "Error", names, sets[set], n, def) : 0;
    switch (type & MB_ICONMASK) {
    case MB_ICONHAND: iconid = IDI_HAND; break;
    case MB_ICONQUESTION: iconid = IDI_QUESTION; break;
    case MB_ICONEXCLAMATION: iconid = IDI_EXCLAMATION; break;
    case MB_ICONASTERISK: iconid = IDI_ASTERISK; break;
    }
    /* MB_TASKMODAL without an owner: the task's top-level windows that
       are enabled disabled while the box is up (3.1 SDK; w16 ignored it:
       USER audit, H18) */
    if ((type & MB_TASKMODAL) && !owner) {
        HQUEUE hq = cur_hq();
        HWND t;
        WORD k = 0, i;
        HGLOBAL g;
        HWND __far *l = 0;
        int r;
        for (t = PW(hwndDesktop)->hwndChild; t; t = PW(t)->hwndNext)
            if (PW(t)->hq == hq && !(PW(t)->style & WS_DISABLED))
                k++;
        g = k ? GlobalAlloc(GMEM_MOVEABLE, k * sizeof(HWND)) : 0;
        if (g && (l = (HWND __far *)GlobalLock(g)) != 0) {
            i = 0;
            for (t = PW(hwndDesktop)->hwndChild; t && i < k; t = PW(t)->hwndNext)
                if (PW(t)->hq == hq && !(PW(t)->style & WS_DISABLED))
                    l[i++] = t;
            k = i;
            for (i = 0; i < k; i++)
                EnableWindow(l[i], FALSE);
        } else
            k = 0;
        r = box(owner, text, caption, iconid, names, sets[set], n, def, (type & 0x3000) == MB_SYSTEMMODAL);
        for (i = 0; i < k; i++)
            if (valid_wnd(l[i]))
                EnableWindow(l[i], TRUE);
        if (g) {
            GlobalUnlock(g);
            GlobalFree(g);
        }
        return r;
    }
    return box(owner, text, caption, iconid, names, sets[set], n, def,
               (type & 0x3000) == MB_SYSTEMMODAL);
}

/* USER.320, SysErrorBox(text, caption, left, middle, right): up to three
   buttons, each an SEB_ code (1 OK, 2 Cancel, 3 Yes, 4 No, 5 Retry,
   6 Abort, 7 Ignore, 8 Close; 8000h: the default) or 0 for none; returns
   1, 2 or 3, the position chosen (Schulman ch. 6). KERNEL's FatalAppExit,
   its "File Error" and its Application Error boxes use it
   (ARCHITECTURE.md 9.7). The text goes to USER.LOG too.
   As Windows 3.1 draws it on VGA (measured: probe TK85's fault boxes,
   KERNEL's "Cannot find OLECLI.DLL", TK85 cases 4-7 calling it with
   its texts; screen coordinates on 640 x 480): a window 160 high and 459
   wide (wider for a longer line: the widest line + 48), centred on the
   screen; a black line round it, inside it 4 pixels of dark blue, the
   rest white; the caption (system font, black) centred in the line cell
   at 16 from the top; the text's lines (apart at each LF, a last LF
   making no line, not wrapped) centred, in three line cells at 48, 64
   and 80, a fourth line left out: one or two lines from the second cell
   on, three from the first (probe TK85, cases 4-9: "A\n\nB", "\nA\nB",
   "A\nB\n\n" from the first, "A\nB" and "A\nB\n" from the second; a
   line wider than the screen widens the box past it); push buttons 89 x 32 at
   112, centred at a quarter, half and three quarters of the width (the
   quarter rounded down), the default one bold with the focus rectangle.
   It takes neither the activation (the captions stay as they were) nor
   the focus: the keys go to it whichever window has the focus (Return:
   the default button; a button's mnemonic, with Alt or without), the
   mouse to it alone, and only its own messages are dispatched while it
   is up (the program behind it may have just faulted). Its frame has
   the active caption's colour, its inside is white; Tab makes the next
   button the default, with Shift too, Escape is Cancel (probe MBH).
   UNVERIFIED: the mouse's clicks on 3.1, other screen sizes. */
static int seb_n, seb_result;
static const char __far *seb_text;
static const char __far *seb_cap;
HWND hwndErrorBox;              /* input.c: the keys go to it */

static BOOL CALLBACK __loadds seb_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_COMMAND:
        if (wp >= 1 && wp <= 3 && HIWORD(lp) == BN_CLICKED)
            seb_result = wp;
        return TRUE;
    case WM_MOUSEACTIVATE:
        SetWindowLong(h, 0, MA_NOACTIVATE);
        return TRUE;
    case WM_ERASEBKGND: {
        /* (white whatever the window colour is) */
        RECT c;
        GetClientRect(h, &c);
        FillRect((HDC)wp, &c, GetStockObject(WHITE_BRUSH));
        SetWindowLong(h, 0, 1);
        return TRUE;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT c, r;
        HBRUSH b = CreateSolidBrush(GetSysColor(COLOR_ACTIVECAPTION));
        int i, y, first;
        const char __far *s;
        GetClientRect(h, &c);
        SetRect(&r, 0, 0, c.right, 4);
        FillRect(dc, &r, b);
        SetRect(&r, 0, c.bottom - 4, c.right, c.bottom);
        FillRect(dc, &r, b);
        SetRect(&r, 0, 0, 4, c.bottom);
        FillRect(dc, &r, b);
        SetRect(&r, c.right - 4, 0, c.right, c.bottom);
        FillRect(dc, &r, b);
        DeleteObject(b);
        SelectObject(dc, GetStockObject(SYSTEM_FONT));
        SetTextColor(dc, RGB(0, 0, 0));
        SetBkColor(dc, RGB(255, 255, 255));
        SetBkMode(dc, TRANSPARENT);
        SetRect(&r, 0, 15, c.right, 31);
        DrawText(dc, seb_cap, -1, &r, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
        first = seb_n >= 3 ? 0 : 1;
        for (i = 0, s = seb_text, y = 47 + 16 * first; i < seb_n && y < 47 + 48; i++, y += 16) {
            int n = 0;
            while (s[n] && s[n] != '\n')
                n++;
            SetRect(&r, 0, y, c.right, y + 16);
            DrawText(dc, s, n, &r, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
            s += n + (s[n] != 0);
        }
        EndPaint(h, &ps);
        return TRUE;
    }
    }
    return FALSE;
}

/* the mnemonic of a button's name ('C' for "&Close"), 0 for none */
static char seb_key(const char *name)
{
    for (; *name; name++)
        if (name[0] == '&' && name[1])
            return (char)(name[1] >= 'a' && name[1] <= 'z' ? name[1] - 32 : name[1]);
    return 0;
}

/**
 * @brief Shows the box and waits for the choice.
 * @param names the buttons' texts
 * @param ids their places: 1 left, 2 middle, 3 right
 * @param n how many buttons
 * @param def the default one (Tab makes the next one the default)
 * @param esc the button Escape chooses, -1 for none
 * @return the chosen button's place
 */
static int seb_run(LPCSTR text, LPCSTR caption, const char *const *names, const BYTE *ids,
                   UINT n, UINT def, int esc)
{
    HDC hdc;
    RECT tr;
    int w = 459, ww, i, x;
    const char __far *s;
    HWND dlg, btn[3], oldbox = hwndErrorBox;
    const char __far *otext = seb_text, __far *ocap = seb_cap;
    int on = seb_n, ores = seb_result;
    int pressed = -1;                   /* the button held down */
    WORD held = 0;                      /* Return or Space held on the default one */
    MSG m;
    if (!text)
        text = "";
    if (!caption)
        caption = "";
    /* the lines and the widest of them */
    hdc = GetDC(0);
    SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    SetRect(&tr, 0, 0, 0, 0);
    DrawText(hdc, caption, -1, &tr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    ww = tr.right;
    for (seb_n = 0, s = text;; seb_n++) {
        int k = 0;
        while (s[k] && s[k] != '\n')
            k++;
        SetRect(&tr, 0, 0, 0, 0);
        DrawText(hdc, s, k, &tr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        if (tr.right > ww)
            ww = tr.right;
        if (!s[k] || !s[k + 1])         /* (a last LF: no line more) */
            break;
        s += k + 1;
    }
    seb_n++;
    ReleaseDC(0, hdc);
    if (ww + 48 > w)
        w = ww + 48;
    seb_text = text;
    seb_cap = caption;
    seb_result = 0;
    dlg = create_window(0, MAKEINTRESOURCE(32770), caption, WS_POPUP | WS_BORDER,
                        (sysmet[SM_CXSCREEN] - w + 1) / 2, (sysmet[SM_CYSCREEN] - 160) / 2, w, 160,
                        0, 0, hInstUser, NULL);
    if (!dlg) {
        seb_text = otext, seb_cap = ocap, seb_n = on, seb_result = ores;
        return ids[0];
    }
    PW(dlg)->flags |= WF_DLG;
    SetWindowLong(dlg, 4, (LONG)(DLGPROC)seb_proc);        /* DWL_DLGPROC */
    for (i = 0; i < (int)n; i++) {
        x = ids[i] * (w / 4) - 44 - 1;          /* (client coordinates) */
        btn[i] = create_window(0, "Button", names[i],
                               WS_CHILD | WS_VISIBLE | (i == (int)def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                               x, 111, 89, 32, dlg, (HMENU)ids[i], hInstUser, NULL);
    }
    /* (the focus rectangle without the focus) */
    if (btn[def])
        send_message(btn[def], WM_SETFOCUS, 0, 0);
    hwndErrorBox = dlg;
    /* (placed again: the dialog class put its left edge on 8 pixels as
       it was made, CS_BYTEALIGNWINDOW; 3.1's box is not) */
    SetWindowPos(dlg, 0, (sysmet[SM_CXSCREEN] - w + 1) / 2, (sysmet[SM_CYSCREEN] - 160) / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    UpdateWindow(dlg);
    while (!seb_result && valid_wnd(dlg)) {
        if (!PeekMessage(&m, dlg, 0, 0, PM_REMOVE)) {
            WaitMessage();
            continue;
        }
        /* the mouse: the box tracks its buttons itself (pressed while the
           pointer is over the one pressed, chosen on the release over it),
           with the capture on the box. A button left to itself takes the
           focus on a press, which activates the box and sends the
           program that just faulted WM_ACTIVATE, WM_KILLFOCUS ...; a
           window of that program could take the focus back, the button
           then lost its capture and the release did nothing: the box took
           no clicks */
        if (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST) {
            RECT br;
            if ((m.message == WM_LBUTTONDOWN || m.message == WM_LBUTTONDBLCLK) && pressed < 0) {
                for (i = 0; i < (int)n; i++)
                    if (m.hwnd == btn[i] && btn[i]) {
                        pressed = i;
                        SetCapture(dlg);
                        SendMessage(btn[i], BM_SETSTATE, 1, 0);
                    }
            } else if (pressed >= 0 && valid_wnd(btn[pressed])) {
                GetWindowRect(btn[pressed], &br);
                if (m.message == WM_MOUSEMOVE)
                    SendMessage(btn[pressed], BM_SETSTATE, PtInRect(&br, m.pt), 0);
                else if (m.message == WM_LBUTTONUP) {
                    SendMessage(btn[pressed], BM_SETSTATE, 0, 0);
                    if (GetCapture() == dlg)
                        ReleaseCapture();
                    if (PtInRect(&br, m.pt))
                        seb_result = ids[pressed];
                    pressed = -1;
                }
            }
            continue;
        }
        /* Return and Space press the default button, their release chooses
           it; Tab makes the next button the default; Escape is Cancel */
        if (m.message == WM_KEYDOWN && (m.wParam == VK_RETURN || m.wParam == VK_SPACE)) {
            if (!held && pressed < 0) {
                held = m.wParam;
                SendMessage(btn[def], BM_SETSTATE, 1, 0);
            }
            continue;
        }
        if (m.message == WM_KEYUP && held && m.wParam == held) {
            seb_result = ids[def];
            continue;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_TAB) {
            if (n > 1 && !held && pressed < 0) {
                send_message(btn[def], WM_KILLFOCUS, 0, 0);
                SendMessage(btn[def], BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
                def = (def + 1) % n;
                SendMessage(btn[def], BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
                send_message(btn[def], WM_SETFOCUS, 0, 0);
            }
            continue;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
            if (esc >= 0)
                seb_result = ids[esc];
            continue;
        }
        if (m.message == WM_CHAR || m.message == WM_SYSCHAR) {
            char k = (char)(m.wParam >= 'a' && m.wParam <= 'z' ? m.wParam - 32 : m.wParam);
            for (i = 0; i < (int)n; i++)
                if (k && seb_key(names[i]) == k)
                    seb_result = ids[i];
            continue;
        }
        if (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST) {
            TranslateMessage(&m);
            continue;
        }
        DispatchMessage(&m);
    }
    if (pressed >= 0 && GetCapture() == dlg)
        ReleaseCapture();
    hwndErrorBox = oldbox;
    i = seb_result ? seb_result : ids[def];
    if (valid_wnd(dlg))
        DestroyWindow(dlg);
    seb_text = otext, seb_cap = ocap, seb_n = on, seb_result = ores;
    return i;
}

/**
 * @brief MessageBox's box drawn as SysErrorBox's: one button in the middle,
 *        two left and right, three in all places.
 * @param ids the buttons' IDs (IDOK ...)
 * @return the chosen button's ID
 */
static int hard_box(LPCSTR text, LPCSTR caption, const char *const *names, const BYTE *ids, UINT n,
                    UINT def)
{
    BYTE place[3];
    int esc = -1, r;
    UINT i;
    for (i = 0; i < n; i++) {
        place[i] = (BYTE)(n == 1 ? 2 : n == 2 ? 1 + 2 * i : 1 + i);
        if (ids[i] == IDCANCEL)
            esc = i;
    }
    r = seb_run(text, caption, names, place, n, def, esc);
    for (i = 0; i < n; i++)
        if (place[i] == r)
            return ids[i];
    return ids[def];
}

int WINAPI U_SYSERRORBOX(LPCSTR text, LPCSTR caption, WORD b1, WORD b2, WORD b3)
{
    static const char *const seb[] = { "", "OK", "Cancel", "&Yes", "&No", "&Retry", "&Abort",
                                       "&Ignore", "&Close" };
    const char *names[3];
    BYTE ids[3];
    WORD b[3];
    UINT n = 0, def = 0, i;
    int r, esc = -1;
    b[0] = b1, b[1] = b2, b[2] = b3;
    ulog("SysErrorBox: ");
    if (caption)
        ulog(caption);
    ulog(": ");
    if (text)
        ulog(text);
    ulog("\r\n");
    for (i = 0; i < 3; i++) {
        WORD k = b[i] & 0x7FFF;
        if (!k || k > 8)
            continue;
        if (b[i] & 0x8000)
            def = n;
        if (k == 2)
            esc = n;
        names[n] = seb[k];
        ids[n] = (BYTE)(i + 1);
        n++;
    }
    if (!n) {
        names[0] = seb[1];
        ids[0] = 2;
        n = 1;
    }
    r = seb_run(text, caption, names, ids, n, def, esc);
    return r >= 1 && r <= 3 ? r : ids[0];
}
