/**
 * @file charmap.c
 * @brief w16 Character Map (CHARMAP.EXE): the main window, a dialog of
 * class MyDlgClass, and its status line, keystroke hints, clipboard and
 * WIN.INI setting.
 *
 * As Windows 3.1's (observed with SNAP on 3.1): the "CHARMAP" dialog,
 * 348 x 118 dialog units in 8-point MS Sans Serif; Font (an owner-drawn
 * sorted drop-down list of every face, TrueType ones marked), Characters
 * to Copy (an edit box in the chosen font), Close, Select (the default),
 * Copy (disabled while there is nothing to copy), Help; the grid
 * (grid.c); a status line under them, its left pane naming the focused
 * control, its right one the keystroke for the selected character
 * ("Spacebar", the character itself, "Ctrl+" and the character, or
 * "Alt+0" and its three digits). Copy puts "Rich Text Format" (the text in
 * the chosen font), CF_OWNERDISPLAY and CF_TEXT on the clipboard. Close
 * writes [MSCharMap] Font= to WIN.INI (default Symbol). Tab order: grid,
 * Font, Characters to Copy, Close, Select, Copy, Help.
 */
#include "charmap.h"

HINSTANCE g_inst;
static HWND hdlg, hgrid, hcombo, hedit;
static HFONT hbarfont, heditfont;
static LOGFONT curlf;
static HWND lastfocus;
static char barleft[96], barright[48];
static UINT cf_rtf;
static char cliptext[256];              /* what Copy put there (owner display) */
static BOOL tabbing;                    /* a Tab key is being handled */
static HBITMAP hbmtt;

/* the status line (client coordinates), placed by bar_layout: a black
   line 23 pixels from the bottom, the button face below it, two sunken
   panes (3.1's on VGA: 169; 8-427 and 448-602, 172-190) */
static int barline, pane1r, pane2l, pane2r;
#define PANE1_L    8
#define PANE1_R    pane1r
#define PANE2_L    pane2l
#define PANE2_R    pane2r
#define BAR_LINE   barline
#define PANE_T     (barline + 3)
#define PANE_B     (barline + 21)

/**
 * @brief A string resource.
 * @param id its ID
 * @param buf where
 * @param cb buffer size
 * @return its length
 */
int rstr(UINT id, LPSTR buf, int cb)
{
    int n = LoadString(g_inst, id, buf, cb);
    if (n <= 0)
        buf[0] = 0;
    return n < 0 ? 0 : n;
}

/* ---- fonts ---- */

typedef struct {
    BYTE pitch;                         /* lfPitchAndFamily */
    BYTE charset;
    BYTE truetype;
} FACEINFO;

/**
 * @brief EnumFonts' callback: each face once into the Font list, its
 * pitch, character set and TrueType-ness kept as the item's data.
 */
int FAR PASCAL __export FontLoadProc(const LOGFONT FAR *lf, const TEXTMETRIC FAR *tm,
                                     int type, LPARAM lp)
{
    DWORD data;
    (void)tm, (void)lp;
    if (SendMessage(hcombo, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)lf->lfFaceName) != CB_ERR)
        return 1;
    data = MAKELONG((WORD)lf->lfPitchAndFamily | ((WORD)lf->lfCharSet << 8),
                    (type & TRUETYPE_FONTTYPE) ? 1 : 0);
    {
        int i = (int)SendMessage(hcombo, CB_ADDSTRING, 0, (LPARAM)lf->lfFaceName);
        if (i >= 0)
            SendMessage(hcombo, CB_SETITEMDATA, i, data);
    }
    return 1;
}

/**
 * @brief Fills the Font list.
 */
static void load_fonts(void)
{
    HDC dc = GetDC(hdlg);
    FARPROC p = MakeProcInstance((FARPROC)FontLoadProc, g_inst);
    EnumFonts(dc, NULL, (FONTENUMPROC)p, 0);
    FreeProcInstance(p);
    ReleaseDC(hdlg, dc);
}

/**
 * @brief Shows the grid and Characters to Copy in list item i's face.
 * @param i the item
 */
static void use_font(int i)
{
    DWORD data;
    if (i < 0)
        return;
    data = SendMessage(hcombo, CB_GETITEMDATA, i, 0);
    {
        BYTE FAR *z = (BYTE FAR *)&curlf;
        WORD k;
        for (k = 0; k < sizeof curlf; k++)
            z[k] = 0;
    }
    SendMessage(hcombo, CB_GETLBTEXT, i, (LPARAM)(LPSTR)curlf.lfFaceName);
    /* (3.1's edit box: lfHeight 14 on VGA, the face's pitch and set, weight 0) */
    curlf.lfHeight = grid_font_height();
    curlf.lfPitchAndFamily = LOBYTE(LOWORD(data));
    curlf.lfCharSet = HIBYTE(LOWORD(data));
    if (heditfont)
        DeleteObject(heditfont);
    heditfont = CreateFontIndirect(&curlf);
    SendMessage(hedit, WM_SETFONT, (WPARAM)heditfont, MAKELPARAM(TRUE, 0));
    grid_set_font(hgrid, &curlf);
}

/* ---- the status line ---- */

/**
 * @brief Draws a sunken pane with its text.
 * @param dc the window's DC
 * @param l left
 * @param r right (exclusive)
 * @param tx the text's offset from l
 * @param bl where its white bottom line starts, from l
 * @param text its text
 */
static void pane(HDC dc, int l, int r, int tx, int bl, LPCSTR text)
{
    HPEN dark = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_BTNSHADOW)), old;
    HPEN light = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    RECT rc;
    old = SelectObject(dc, dark);
    MoveTo(dc, l, PANE_B - 1);
    LineTo(dc, l, PANE_T);
    LineTo(dc, r, PANE_T);
    SelectObject(dc, light);
    MoveTo(dc, l + bl, PANE_B - 1);
    LineTo(dc, r - 1, PANE_B - 1);
    LineTo(dc, r - 1, PANE_T - 1);
    SelectObject(dc, old);
    DeleteObject(dark);
    DeleteObject(light);
    SetRect(&rc, l + 1, PANE_T + 1, r - 1, PANE_B - 1);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    ExtTextOut(dc, l + tx, PANE_T + 1, ETO_CLIPPED, &rc, text, lstrlen(text), NULL);
}

/**
 * @brief Paints the status line.
 * @param dc the window's DC
 */
static void paint_bar(HDC dc)
{
    RECT r, c;
    HBRUSH face = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
    HFONT o;
    GetClientRect(hdlg, &c);
    frame_bar(dc, 0, BAR_LINE, c.right, 1);
    SetRect(&r, 0, BAR_LINE + 1, c.right, c.bottom);
    FillRect(dc, &r, face);
    DeleteObject(face);
    o = SelectObject(dc, hbarfont);
    /* (the text 3 pixels into the left pane, 4 into the right one; the
       left pane's white bottom from its first pixel, the right one's
       from its second: 3.1's) */
    pane(dc, PANE1_L, PANE1_R, 3, 0, barleft);
    pane(dc, PANE2_L, PANE2_R, 4, 1, barright);
    SelectObject(dc, o);
}

/**
 * @brief Changes a pane's text and redraws it.
 * @param left the left pane, else the right one
 * @param text the text
 */
static void bar_set(BOOL left, LPCSTR text)
{
    RECT r;
    LPSTR d = left ? barleft : barright;
    if (lstrcmp(d, text) == 0)
        return;
    lstrcpyn(d, text, left ? sizeof barleft : sizeof barright);
    SetRect(&r, left ? PANE1_L : PANE2_L, PANE_T, left ? PANE1_R : PANE2_R, PANE_B);
    InvalidateRect(hdlg, &r, TRUE);
}

/**
 * @brief The keystroke for the selected character: "Spacebar"; the
 * character itself when a key gives it unshifted or with Shift; "Ctrl+",
 * "Ctrl+Alt+" or "Shift+Ctrl+Alt+" and the key's code (VkKeyScan's low
 * byte) as a character; else "Alt+0" and its three digits (3.1, every
 * case seen with Arial on a US keyboard).
 */
static void show_keystroke(void)
{
    char s[48], t[24];
    int c = FIRSTCHAR + grid_selected(hgrid), n;
    WORD k;
    n = rstr(IDS_KEYSTROKE, s, sizeof s);
    if (c == ' ') {
        rstr(IDS_SPACEBAR, t, sizeof t);
        lstrcpy(s + n, t);
    } else {
        k = (WORD)VkKeyScan((WORD)c);
        if (k == 0xFFFF) {
            rstr(IDS_ALT0, t, sizeof t);
            wsprintf(s + n, "%s%03d", (LPSTR)t, c);
        } else {
            BYTE sh = HIBYTE(k);
            t[0] = 0;
            if (sh == 2)
                rstr(IDS_CTRL, t, sizeof t);
            else if (sh == 6)
                rstr(IDS_CTRLALT, t, sizeof t);
            else if (sh == 7)
                rstr(IDS_SHIFTCTRLALT, t, sizeof t);
            /* with Ctrl the key's code as a character ("Ctrl+6" for 9Eh,
               VK_BACK's box for DEL), else the character itself (3.1) */
            wsprintf(s + n, "%s%c", (LPSTR)t, t[0] ? LOBYTE(k) : c);
        }
    }
    bar_set(FALSE, s);
}

/**
 * @brief The focus moved: the left pane names the control it is in.
 */
static void focus_check(void)
{
    HWND f = GetFocus();
    char s[96];
    int id;
    if (f == lastfocus)
        return;
    lastfocus = f;
    if (!f || GetParent(f) != hdlg) {
        /* (a combo box's own edit or list: the combo box) */
        if (f && GetParent(f) == hcombo)
            f = hcombo;
        else
            return;
    }
    id = GetDlgCtrlID(f);
    if (id < IDC_HELP || id > IDC_GRID)
        return;
    rstr(IDS_TOPIC + id - IDC_HELP, s, sizeof s);
    bar_set(TRUE, s);
}

/* ---- the commands ---- */

/**
 * @brief Adds the selected character to Characters to Copy.
 */
static void select_char(void)
{
    char c[2];
    int n = GetWindowTextLength(hedit);
    c[0] = (char)(FIRSTCHAR + grid_selected(hgrid));
    c[1] = 0;
    SendMessage(hedit, EM_SETSEL, 0, MAKELPARAM(n, n));
    SendMessage(hedit, EM_REPLACESEL, 0, (LPARAM)(LPSTR)c);
}

/**
 * @brief The RTF family word for the chosen face (froman, fswiss, ...).
 * @return the word, with its blank
 */
static LPCSTR rtf_family(void)
{
    /* a symbol set: ftech whatever its family (3.1: Symbol, FF_ROMAN) */
    if (curlf.lfCharSet == SYMBOL_CHARSET)
        return "ftech ";
    switch (curlf.lfPitchAndFamily & 0xF0) {
    case FF_ROMAN:      return "froman ";
    case FF_SWISS:      return "fswiss ";
    case FF_MODERN:     return "fmodern ";
    case FF_SCRIPT:     return "fscript ";
    case FF_DECORATIVE: return "fdecor ";
    }
    return "ftech ";
}

/**
 * @brief Copy: Characters to Copy (or the selected character when it is
 * empty) as Rich Text Format in the chosen face, CF_OWNERDISPLAY and
 * CF_TEXT, in that order (3.1's clipboard after Copy).
 */
static void copy(void)
{
    char text[256];
    int n = GetWindowText(hedit, text, sizeof text), i;
    HGLOBAL g, gr;
    LPSTR p;
    if (n == 0) {
        text[0] = (char)(FIRSTCHAR + grid_selected(hgrid));
        text[1] = 0;
        n = 1;
    }
    /* the RTF: at most 4 bytes for each character, the frame around it */
    gr = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, (DWORD)n * 4 + 128 + LF_FACESIZE);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n + 1);
    if (!g || !gr) {
        if (g)
            GlobalFree(g);
        if (gr)
            GlobalFree(gr);
        return;
    }
    p = GlobalLock(gr);
    p += wsprintf(p, "{\\rtf1\\ansi {\\fonttbl{\\f0\\%s%s;}}\\sectd\\pard\\plain\\f0 ",
                  (LPSTR)rtf_family(), (LPSTR)curlf.lfFaceName);
    for (i = 0; i < n; i++) {
        BYTE c = (BYTE)text[i];
        if (c == '\\' || c == '{' || c == '}') {
            *p++ = '\\';
            *p++ = c;
        } else if (c >= 0x80)
            p += wsprintf(p, "\\'%02x", c);
        else
            *p++ = c;
    }
    *p++ = '}';
    *p = 0;
    GlobalUnlock(gr);
    p = GlobalLock(g);
    lstrcpy(p, text);
    GlobalUnlock(g);
    lstrcpy(cliptext, text);
    if (!OpenClipboard(hdlg)) {
        GlobalFree(g);
        GlobalFree(gr);
        return;
    }
    EmptyClipboard();
    SetClipboardData(cf_rtf, gr);
    SetClipboardData(CF_OWNERDISPLAY, NULL);
    SetClipboardData(CF_TEXT, g);
    CloseClipboard();
}

/**
 * @brief Close: the face to WIN.INI, the window gone.
 */
static void close_app(void)
{
    char sec[16], key[8];
    rstr(IDS_INISECTION, sec, sizeof sec);
    rstr(IDS_INIKEY, key, sizeof key);
    WriteProfileString(sec, key, curlf.lfFaceName);
    DestroyWindow(hdlg);
}

/* ---- the font list's items ---- */

/**
 * @brief The TrueType mark (COMMDLG's bitmap from tools/mkcdart.py: its
 * first 20 x 12 cell, the top row for a plain item, the bottom one for a
 * selected one), its blue made the window colour and its magenta the
 * highlight colour, as COMMDLG's Font dialog does.
 * @return the bitmap, NULL if it cannot be made
 */
static HBITMAP load_mark(void)
{
    HRSRC r = FindResource(g_inst, MAKEINTRESOURCE(BMP_FONTTYPE), RT_BITMAP);
    HGLOBAL h, hc;
    LPBITMAPINFOHEADER b;
    RGBQUAD FAR *pal;
    HBITMAP bm = NULL;
    DWORD size, k;
    int ncol, i;
    HDC dc;
    if (!r || !(h = LoadResource(g_inst, r)))
        return NULL;
    size = SizeofResource(g_inst, r);
    b = (LPBITMAPINFOHEADER)LockResource(h);
    hc = GlobalAlloc(GMEM_MOVEABLE, size);
    if (b && hc) {
        BYTE FAR *c = (BYTE FAR *)GlobalLock(hc);
        for (k = 0; k < size; k++)
            c[(WORD)k] = ((BYTE FAR *)b)[(WORD)k];
        b = (LPBITMAPINFOHEADER)c;
        ncol = b->biClrUsed ? (int)b->biClrUsed : 1 << b->biBitCount;
        pal = (RGBQUAD FAR *)((BYTE FAR *)b + (WORD)b->biSize);
        for (i = 0; i < ncol; i++) {
            COLORREF k2 = RGB(pal[i].rgbRed, pal[i].rgbGreen, pal[i].rgbBlue), n;
            if (k2 == RGB(0, 0, 255))
                n = GetSysColor(COLOR_WINDOW);
            else if (k2 == RGB(255, 0, 255))
                n = GetSysColor(COLOR_HIGHLIGHT);
            else
                continue;
            pal[i].rgbRed = GetRValue(n);
            pal[i].rgbGreen = GetGValue(n);
            pal[i].rgbBlue = GetBValue(n);
        }
        dc = GetDC(NULL);
        bm = CreateDIBitmap(dc, b, CBM_INIT, (BYTE FAR *)pal + ncol * sizeof(RGBQUAD),
                            (LPBITMAPINFO)b, DIB_RGB_COLORS);
        ReleaseDC(NULL, dc);
        GlobalUnlock(hc);
    }
    if (hc)
        GlobalFree(hc);
    if (b)
        UnlockResource(h);
    FreeResource(h);
    return bm;
}

/**
 * @brief Draws a Font list item: the TrueType mark for a TrueType face
 * (its first 20 x 12 cell), the name 20 pixels in.
 * @param d the item
 */
static void draw_item(const DRAWITEMSTRUCT FAR *d)
{
    char name[LF_FACESIZE];
    BOOL hil = (d->itemState & ODS_SELECTED) != 0;
    RECT r = d->rcItem;
    DWORD data;
    if (d->itemID == (UINT)-1)
        return;
    SendMessage(d->hwndItem, CB_GETLBTEXT, d->itemID, (LPARAM)(LPSTR)name);
    data = SendMessage(d->hwndItem, CB_GETITEMDATA, d->itemID, 0);
    {
        HBRUSH b = CreateSolidBrush(GetSysColor(hil ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        FillRect(d->hDC, &r, b);
        DeleteObject(b);
    }
    if (HIWORD(data) && hbmtt) {
        HDC m = CreateCompatibleDC(d->hDC);
        HBITMAP o = SelectObject(m, hbmtt);
        BitBlt(d->hDC, r.left, r.top + (r.bottom - r.top - 12) / 2, 20, 12, m, 0, hil ? 12 : 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
    }
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, GetSysColor(hil ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    TextOut(d->hDC, r.left + 20, r.top, name, lstrlen(name));
    /* (no focus rectangle: 3.1's) */
}

/**
 * @brief The main window's procedure (MyDlgClass: dialog messages go on
 * to DefDlgProc).
 */
LRESULT FAR PASCAL __export CharMapWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        paint_bar(dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT FAR *m = (MEASUREITEMSTRUCT FAR *)lp;
        HDC dc = GetDC(w);
        TEXTMETRIC tm;
        HFONT o = SelectObject(dc, (HFONT)SendMessage(w, WM_GETFONT, 0, 0));
        GetTextMetrics(dc, &tm);
        SelectObject(dc, o);
        ReleaseDC(w, dc);
        m->itemHeight = tm.tmHeight;
        return TRUE;
    }
    case WM_DRAWITEM:
        draw_item((const DRAWITEMSTRUCT FAR *)lp);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_GRID:
            if (HIWORD(lp) == GN_SELCHANGE)
                show_keystroke();
            else if (HIWORD(lp) == GN_DBLCLK)
                select_char();
            return 0;
        case IDC_SELECT:
            select_char();
            return 0;
        case IDC_COPY:
            copy();
            return 0;
        case IDC_CLOSE:
        case IDCANCEL:
            close_app();
            return 0;
        case IDC_HELP: {
            char f[16];
            rstr(IDS_HELPFILE, f, sizeof f);
            WinHelp(w, f, HELP_INDEX, 0);
            return 0;
        }
        case IDC_FONT:
            if (HIWORD(lp) == CBN_SELCHANGE)
                use_font((int)SendMessage(hcombo, CB_GETCURSEL, 0, 0));
            return 0;
        case IDC_TOCOPY:
            if (HIWORD(lp) == EN_SETFOCUS && tabbing) {
                /* reached with Tab: the caret at the end, nothing selected
                   (3.1's: " k" after a space and "k"); with Alt+A all of
                   it selected, as the dialog manager does ("m" replaced
                   it) */
                int len = GetWindowTextLength(hedit);
                PostMessage(hedit, EM_SETSEL, 0, MAKELPARAM(len, len));
                return 0;
            }
            if (HIWORD(lp) == EN_CHANGE)
                EnableWindow(GetDlgItem(w, IDC_COPY), GetWindowTextLength(hedit) != 0);
            return 0;
        }
        break;
    case WM_PAINTCLIPBOARD: {
        /* the owner display (Copy's CF_OWNERDISPLAY): the copied text in
           the chosen font, as 3.1's shows it in the Clipboard Viewer */
        PAINTSTRUCT FAR *ps = (PAINTSTRUCT FAR *)GlobalLock((HGLOBAL)LOWORD(lp));
        if (ps) {
            HFONT o = SelectObject(ps->hdc, heditfont);
            SetBkMode(ps->hdc, TRANSPARENT);
            SetTextColor(ps->hdc, GetSysColor(COLOR_WINDOWTEXT));
            TextOut(ps->hdc, 0, 0, cliptext, lstrlen(cliptext));
            SelectObject(ps->hdc, o);
            GlobalUnlock((HGLOBAL)LOWORD(lp));
        }
        return 0;
    }
    case WM_CLOSE:
        close_app();
        return 0;
    case WM_DESTROY: {
        char f[16];
        rstr(IDS_HELPFILE, f, sizeof f);
        WinHelp(w, f, HELP_QUIT, 0);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefDlgProc(w, msg, wp, lp);
}

/**
 * @brief The dialog's own base units (its font's: 7 x 13 for 8-point MS
 * Sans Serif on VGA), from MapDialogRect.
 * @param d the dialog
 * @return width in the low word, height in the high
 */
static DWORD GetDialogBaseUnitsOf(HWND d)
{
    RECT r;
    SetRect(&r, 0, 0, 4, 8);
    MapDialogRect(d, &r);
    return MAKELONG(r.right, r.bottom);
}

/**
 * @brief Places the status line for the dialog's size and base units
 * (3.1's: the panes' edges go with the dialog font's width).
 */
static void bar_layout(void)
{
    RECT c;
    int bx = LOWORD(GetDialogBaseUnitsOf(hdlg));
    GetClientRect(hdlg, &c);
    barline = c.bottom - 23;
    pane1r = 60 * bx + 7;
    pane2l = 65 * bx - 7;
    pane2r = c.right - 7;
}

/**
 * @brief Sets the controls up: the grid's size and place, the fonts, the
 * face from WIN.INI.
 */
static void init_dialog(void)
{
    char sec[16], key[8], def[LF_FACESIZE], face[LF_FACESIZE];
    int cx, cy, w, i;
    DWORD du;
    RECT r;
    hcombo = GetDlgItem(hdlg, IDC_FONT);
    hedit = GetDlgItem(hdlg, IDC_TOCOPY);
    /* the grid, made here (3.1's has no WS_EX_NOPARENTNOTIFY: not from the
       template; the last window, so last in the tab order): the largest
       cells that fit 294 x 77 dialog units, centred in that width from 7
       and between 20 and the status line (12, 40 on VGA). Fitted to 3.1's
       program with dialog base units of 7 x 13 (VGA), 6 x 13 and 8 x 16 */
    bar_layout();
    du = GetDialogBaseUnitsOf(hdlg);
    w = (294 * LOWORD(du) + 2) / 4;
    grid_size(w, MulDiv(77, HIWORD(du), 8), &cx, &cy);
    r.left = (7 * LOWORD(du) + 2) / 4 + (w - cx) / 2;
    r.top = (MulDiv(20, HIWORD(du), 8) + barline - cy) / 2;
    hgrid = CreateWindow("CharGridWClass", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                         r.left, r.top, cx, cy, hdlg, (HMENU)IDC_GRID, g_inst, NULL);
    hbarfont = CreateFont(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, 0,
                          VARIABLE_PITCH | FF_SWISS, "MS Sans Serif");
    load_fonts();
    rstr(IDS_INISECTION, sec, sizeof sec);
    rstr(IDS_INIKEY, key, sizeof key);
    rstr(IDS_DEFFONT, def, sizeof def);
    GetProfileString(sec, key, def, face, sizeof face);
    i = (int)SendMessage(hcombo, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)(LPSTR)face);
    if (i < 0)
        i = 0;
    SendMessage(hcombo, CB_SETCURSEL, i, 0);
    use_font(i);
    EnableWindow(GetDlgItem(hdlg, IDC_COPY), FALSE);
    show_keystroke();
}

/**
 * @brief The program.
 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG m;
    (void)cmd;
    g_inst = inst;
    if (!prev) {
        wc.style = 0;
        wc.lpfnWndProc = CharMapWndProc;
        wc.cbClsExtra = 0;
        wc.cbWndExtra = DLGWINDOWEXTRA;
        wc.hInstance = inst;
        wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_CHARMAP));
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszMenuName = NULL;
        wc.lpszClassName = "MyDlgClass";
        if (!RegisterClass(&wc) || !grid_register(inst))
            return 0;
    }
    hbmtt = load_mark();
    {
        char t[32];
        rstr(IDS_RTF, t, sizeof t);
        cf_rtf = RegisterClipboardFormat(t);
    }
    hdlg = CreateDialog(inst, "CHARMAP", NULL, NULL);
    if (!hdlg)
        return 0;
    init_dialog();
    ShowWindow(hdlg, show);
    SetFocus(hgrid);
    focus_check();
    while (GetMessage(&m, NULL, 0, 0)) {
        tabbing = m.message == WM_KEYDOWN && m.wParam == VK_TAB;
        if (!IsDialogMessage(hdlg, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        tabbing = FALSE;
        focus_check();
    }
    if (hbarfont)
        DeleteObject(hbarfont);
    if (heditfont)
        DeleteObject(heditfont);
    if (hbmtt)
        DeleteObject(hbmtt);
    return m.wParam;
}
