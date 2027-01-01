/**
 * @file view.c
 * @brief w16 Terminal: the screen's window: drawing, scrolling, the cursor,
 * the selection, the keyboard (ARCHITECTURE.md 15.38).
 */
#include "terminal.h"

#define TIMER_BLINK 1
int cxChar = 8, cyChar = 15;
static HGLOBAL hmem[2];
static HFONT fonts[2][2][3];            /* bold, underlined, size (normal, wide, high) */
static int vtop, hleft;                 /* the first line and column shown */
static BOOL lit, focus, phase;          /* the cursor is drawn; its blinking */
/* the selection: two places, as line * EM_MAXCOLS + column; equal: none */
static long mark, caret;
static BOOL dragging;

/* ---- memory and fonts ---- */

/** @brief Memory for the lines, as many and as wide as wanted now. */
BOOL view_memory(void)
{
    int cols = em.want_cols ? em.want_cols : trm[T_COLUMNS] == 0x20 ? 132 : 80, lines = trm_word(trm, T_BUFFER);
    HGLOBAL h[2];
    TBYTE FAR *p[2];
    DWORD n = em_need(cols, lines);
    int i;
    em.want_cols = 0;
    if (hmem[0] && cols == em.cols && lines == em.lines)
        return TRUE;
    for (i = 0; i < 2; i++) {
        h[i] = GlobalAlloc(GMEM_MOVEABLE, n);
        p[i] = h[i] ? GlobalLock(h[i]) : NULL;
    }
    if (!p[0] || !p[1]) {
        for (i = 0; i < 2; i++)
            if (h[i]) {
                GlobalUnlock(h[i]);
                GlobalFree(h[i]);
            }
        say("There is not enough memory for so many lines.", MB_ICONEXCLAMATION);
        if (hmem[0]) {                  /* (as it was) */
            trm_put(trm, T_BUFFER, em.lines);
            trm[T_COLUMNS] = (TBYTE)(em.cols == 132 ? 0x20 : 0x1F);
        }
        return FALSE;
    }
    if (hmem[0])
        em_resize(p[0], p[1], cols, lines);
    else
        em_setup(p[0], p[1], cols, lines);
    for (i = 0; i < 2; i++) {
        if (hmem[i]) {
            GlobalUnlock(hmem[i]);
            GlobalFree(hmem[i]);
        }
        hmem[i] = h[i];
    }
    trm[T_COLUMNS] = (TBYTE)(cols == 132 ? 0x20 : 0x1F);
    return TRUE;
}

static void drop_fonts(void)
{
    int i;
    HFONT *f = &fonts[0][0][0];
    for (i = 0; i < 12; i++)
        if (f[i]) {
            DeleteObject(f[i]);
            f[i] = 0;
        }
}

/** @brief A font as the settings have it, made when it is first needed. */
static HFONT font(int bold, int under, int size)
{
    HFONT *f = &fonts[bold][under][size];
    if (!*f)
        *f = CreateFont(size == 2 ? 2 * cyChar : cyChar, size ? 2 * cxChar : 0, 0, 0,
                        bold ? FW_BOLD : FW_NORMAL, 0, (BYTE)under, 0,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                        FIXED_PITCH | FF_DONTCARE, (LPSTR)trm + T_FONT);
    return *f ? *f : GetStockObject(SYSTEM_FIXED_FONT);
}

/** @brief The font chosen: its cells' size. */
void view_font(void)
{
    HDC hdc = GetDC(hwndTerm);
    TEXTMETRIC tm;
    HFONT f, old;
    int h = trm_word(trm, T_FONTSIZE);
    drop_fonts();
    if (h < 8)
        h = 8;
    /* (the file has points, or for 3.1's first choice, Fixedsys, 8: its height is 15) */
    cyChar = !lstrcmpi((LPSTR)trm + T_FONT, "Fixedsys") ? 15 : h;
    f = font(0, 0, 0);
    old = SelectObject(hdc, f);
    GetTextMetrics(hdc, &tm);
    cyChar = tm.tmHeight;
    cxChar = tm.tmAveCharWidth;
    SelectObject(hdc, old);
    ReleaseDC(hwndTerm, hdc);
}

/* ---- what is where ---- */

static int rows_shown(void)
{
    RECT r;
    GetClientRect(hwndTerm, &r);
    if (IsWindowVisible(hwndStat))
        r.bottom -= STAT_HEIGHT;
    return r.bottom / cyChar > 0 ? r.bottom / cyChar : 1;
}

static int cols_shown(void)
{
    RECT r;
    GetClientRect(hwndTerm, &r);
    return r.right / cxChar > 0 ? r.right / cxChar : 1;
}

static int cursor_line(void)
{
    return em.used - EM_ROWS + em.row;
}

/** @brief The scroll bars' ranges and places. */
void view_bars(void)
{
    int v = em.used - rows_shown(), h = em.cols - cols_shown();
    if (v < 0)
        v = 0;
    if (h < 0)
        h = 0;
    if (vtop > v)
        vtop = v;
    if (hleft > h)
        hleft = h;
    if (!trm[T_NOSCROLL]) {             /* (an empty range would take the bar away) */
        SetScrollRange(hwndTerm, SB_VERT, 0, v ? v : 1, FALSE);
        SetScrollPos(hwndTerm, SB_VERT, vtop, TRUE);
        SetScrollRange(hwndTerm, SB_HORZ, 0, h ? h : 1, FALSE);
        SetScrollPos(hwndTerm, SB_HORZ, hleft, TRUE);
    }
}

/* ---- drawing ---- */

/** @brief The cursor on or off. */
static void cursor(HDC hdc, BOOL on)
{
    RECT r;
    int w;
    if (on == lit || on && (em.hidden || busy == BUSY_TEXTVIEW))
        return;
    w = em_size(cursor_line()) ? 2 * cxChar : cxChar;
    r.left = em.col * w - hleft * cxChar;
    r.right = r.left + w;
    r.top = (cursor_line() - vtop) * cyChar;
    r.bottom = r.top + cyChar;
    if (trm[T_CURSOR] == 0x2A)
        r.top = r.bottom - 2;
    InvertRect(hdc, &r);
    lit = on;
}

static void cursor_off(void)
{
    HDC hdc;
    if (!lit)
        return;
    hdc = GetDC(hwndTerm);
    cursor(hdc, FALSE);
    ReleaseDC(hwndTerm, hdc);
}

static void cursor_on(void)
{
    HDC hdc;
    if (lit || IsIconic(hwndMain))
        return;
    hdc = GetDC(hwndTerm);
    cursor(hdc, TRUE);
    ReleaseDC(hwndTerm, hdc);
    phase = TRUE;
}

/** @brief One of DEC's line drawing signs in the cell at x, y. */
static void graphic(HDC hdc, int c, int x, int y, int w, int h)
{
    /* from the middle: 1 left, 2 right, 4 up, 8 down */
    static const BYTE lines[] = { 1|4, 1|8, 2|8, 2|4, 15, 0, 0, 3, 0, 0, 2|4|8, 1|4|8, 1|2|4, 1|2|8, 4|8 };
    int mx = x + w / 2, my = y + h / 2, l;
    char s[1];
    if (c >= 'j' && c <= 'x') {
        l = lines[c - 'j'];
        if (c >= 'o' && c <= 's') {     /* a line from side to side, high to low */
            my = y + (h - 1) * (c - 'o') / 4;
            l = 3;
        }
        if (l & 3) {
            MoveTo(hdc, l & 1 ? x : mx, my);
            LineTo(hdc, l & 2 ? x + w : mx + 1, my);
        }
        if (l & 12) {
            MoveTo(hdc, mx, l & 4 ? y : my);
            LineTo(hdc, mx, l & 8 ? y + h : my + 1);
        }
        return;
    }
    s[0] = (char)(c == 'f' ? 0xB0 : c == 'g' ? 0xB1 : c == '}' ? 0xA3 : c == '~' ? 0xB7 : 0);
    if (s[0])
        TextOut(hdc, x, y, s, 1);
    else if (c == '`' || c == 'a') {    /* a diamond, a grey field */
        for (l = 0; l < h; l++)
            for (my = l & 1; my < w; my += 2)
                if (c == 'a' || (2 * my < w ? w - 2 * my : 2 * my - w) * h + (2 * l < h ? h - 2 * l : 2 * l - h) * w < w * h)
                    SetPixel(hdc, x + my, y + l, GetTextColor(hdc));
    } else if (c == 'y' || c == 'z') {
        TextOut(hdc, x, y, c == 'y' ? "<" : ">", 1);
        MoveTo(hdc, x + 1, y + h - 3);
        LineTo(hdc, x + w - 1, y + h - 3);
    } else if (c == '{') {
        MoveTo(hdc, x + 1, y + h / 3), LineTo(hdc, x + w - 1, y + h / 3);
        LineTo(hdc, x + w - 2, y + h - 3);
    }
}

/** @brief Is this place selected? */
static BOOL chosen(long at)
{
    return mark < caret ? at >= mark && at < caret : at >= caret && at < mark;
}

/** @brief A line, its columns from a up to b. */
static void draw_line(HDC hdc, int line, int a, int b)
{
    static int dx[EM_MAXCOLS];
    const TBYTE TFAR *c = em_chars(line), TFAR *at = em_attrs(line);
    int size = em_size(line), w = size ? 2 * cxChar : cxChar, i, n, attr, y = (line - vtop) * cyChar;
    COLORREF ink = GetSysColor(COLOR_WINDOWTEXT), paper = GetSysColor(COLOR_WINDOW);
    BOOL sel, rev;
    RECT r;
    HPEN pen;
    if (size && b > em.cols / 2)
        b = em.cols / 2;
    for (i = 0; i < EM_MAXCOLS; i++)
        dx[i] = w;
    for (; a < b; a += n) {
        attr = at[a];
        sel = chosen((long)line * EM_MAXCOLS + a);
        for (n = 1; a + n < b && at[a + n] == attr && chosen((long)line * EM_MAXCOLS + a + n) == sel; n++)
            ;
        rev = ((attr & EA_REVERSE) != 0) ^ sel ^ (em.reverse != 0);
        SetTextColor(hdc, rev ? paper : ink);
        SetBkColor(hdc, rev ? ink : paper);
        r.left = a * w - hleft * cxChar;
        r.right = r.left + n * w;
        r.top = y;
        r.bottom = y + cyChar;
        SelectObject(hdc, font((attr & (EA_BOLD | EA_BLINK)) != 0, (attr & EA_UNDER) != 0, size > 1 ? 2 : size));
        if (attr & EA_GRAPHIC) {
            ExtTextOut(hdc, r.left, r.top, ETO_OPAQUE, &r, "", 0, NULL);
            pen = SelectObject(hdc, CreatePen(PS_SOLID, 1, rev ? paper : ink));
            for (i = 0; i < n; i++)
                graphic(hdc, c[a + i], r.left + i * w, y, w, cyChar);
            DeleteObject(SelectObject(hdc, pen));
        } else
            ExtTextOut(hdc, r.left, size == EL_BOTTOM ? y - cyChar : y, ETO_OPAQUE | ETO_CLIPPED, &r,
                       (LPCSTR)c + a, n, dx);
    }
}

static void paint(HDC hdc, const RECT *clip)
{
    int l = vtop + clip->top / cyChar, last = vtop + (clip->bottom - 1) / cyChar, a, b;
    HFONT old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    a = hleft + clip->left / cxChar;
    b = hleft + (clip->right - 1) / cxChar + 1;
    if (a < 0)
        a = 0;
    if (b > em.cols)
        b = em.cols;
    for (; l <= last && l < em.used; l++)
        draw_line(hdc, l, em_size(l) ? a / 2 : a, b);
    SelectObject(hdc, old);
}

static void refresh_lines(int a, int b)
{
    RECT r;
    GetClientRect(hwndTerm, &r);
    r.top = (a - vtop) * cyChar;
    r.bottom = (b + 1 - vtop) * cyChar;
    InvalidateRect(hwndTerm, &r, FALSE);
}

/** @brief No selection any more. */
static void unselect(void)
{
    long a = mark < caret ? mark : caret, b = mark < caret ? caret : mark;
    mark = caret = 0;
    dragging = FALSE;
    if (a != b)
        refresh_lines((int)(a / EM_MAXCOLS), (int)(b / EM_MAXCOLS));
}

/** @brief Another first line and column. */
static void scroll_to(int top, int left)
{
    int v = em.used - rows_shown(), h = em.cols - cols_shown(), ov = vtop, oh = hleft;
    if (top > v)
        top = v;
    if (top < 0)
        top = 0;
    if (left > h)
        left = h;
    if (left < 0)
        left = 0;
    if (top == vtop && left == hleft)
        return;
    UpdateWindow(hwndTerm);
    cursor_off();
    vtop = top;
    hleft = left;
    if (IsWindowVisible(hwndStat))
        InvalidateRect(hwndTerm, NULL, FALSE);
    else
        ScrollWindow(hwndTerm, (oh - left) * cxChar, (ov - top) * cyChar, NULL, NULL);
    SetScrollPos(hwndTerm, SB_VERT, vtop, TRUE);
    SetScrollPos(hwndTerm, SB_HORZ, hleft, TRUE);
    UpdateWindow(hwndTerm);
}

/**
 * @brief What the other side has sent is on the screen: the lines changed are
 * drawn, the window follows the cursor.
 */
void view_update(void)
{
    int rows = rows_shown(), top = vtop - em.lost, line, l, want, n = em.scrolled;
    RECT r;
    if ((mark != caret || dragging) && (em.scrolled || em.all))
        unselect();
    line = cursor_line();
    want = top;
    if (em.used - want > EM_ROWS + rows && !n)
        want = top;                     /* (read back: stays, unless something comes below) */
    if (line >= want + rows)
        want = line - rows + 1;
    if (line < want)
        want = line;
    if (want < 0)
        want = 0;
    if (top < 0)
        top = 0, em.all = 1;
    if (em.all || IsIconic(hwndMain) || GetUpdateRect(hwndTerm, &r, FALSE) || want - top >= rows || want < top
            || IsWindowVisible(hwndStat) && want != top) {
        vtop = want;
        InvalidateRect(hwndTerm, NULL, FALSE);
    } else {
        vtop = want;
        if (want != top)
            ScrollWindow(hwndTerm, 0, (top - want) * cyChar, NULL, NULL);
        for (l = vtop; l < vtop + rows + 1 && l < em.used; l++)
            if (em_dirty(l))
                refresh_lines(l, l);
    }
    view_bars();
    em_clean();
    UpdateWindow(hwndTerm);
    while (em.bells) {
        if (trm[T_SOUND])
            MessageBeep(0);
        em.bells = 0;
    }
    if (!IsIconic(hwndMain))
        cursor_on();
}

/** @brief Bytes for the screen. */
void view_take(const TBYTE FAR *s, int n)
{
    static TBYTE b[256];
    int k, i, done;
    cursor_off();
    while (n > 0) {
        k = n < (int)sizeof b ? n : (int)sizeof b;
        for (i = 0; i < k; i++)
            b[i] = s[i];
        if (trm[T_TERM] & 0x40)
            for (i = 0; i < k; i++)
                if (b[i] >= 0x80 && b[i] != 0x9B)
                    OemToAnsiBuff((LPCSTR)b + i, (LPSTR)b + i, 1);
        for (done = 0; done < k; ) {
            done += em_put(b + done, k - done);
            if (em.want_cols) {
                view_memory();
                em.want_cols = 0;
            }
        }
        s += k;
        n -= k;
    }
    view_update();
}

/** @brief The settings have changed. */
void view_settings(void)
{
    cursor_off();
    view_memory();
    em.wrap = trm[T_WRAP];
    em.crlf = trm[T_CRIN];
    em.national = trm_word(trm, T_COUNTRY);
    if (em.kind != trm[T_EMUL])
        em_kind(trm[T_EMUL]);
    view_font();
    ShowScrollBar(hwndTerm, SB_BOTH, !trm[T_NOSCROLL]);
    KillTimer(hwndTerm, TIMER_BLINK);
    if (trm[T_BLINK])
        SetTimer(hwndTerm, TIMER_BLINK, GetCaretBlinkTime() ? GetCaretBlinkTime() : 530, NULL);
    em.all = 1;
    view_update();
}

/* ---- the selection ---- */

BOOL view_selected(void) { return mark != caret; }

void view_select_all(void)
{
    mark = 0;
    caret = (long)em.used * EM_MAXCOLS;
    InvalidateRect(hwndTerm, NULL, FALSE);
}

/** @brief The selection's text, its lines without the blanks at their ends.
 * @param p where to, NULL to count @return how long */
static DWORD selection(char FAR *p)
{
    long a = mark < caret ? mark : caret, b = mark < caret ? caret : mark;
    int l = (int)(a / EM_MAXCOLS), last = (int)(b / EM_MAXCOLS), from, to, e;
    DWORD n = 0;
    for (; l <= last && l < em.used; l++) {
        const TBYTE TFAR *c = em_chars(l);
        from = l == (int)(a / EM_MAXCOLS) ? (int)(a % EM_MAXCOLS) : 0;
        to = l == last ? (int)(b % EM_MAXCOLS) : em.cols;
        if (to > em.cols)
            to = em.cols;
        for (e = to; e > from && c[e - 1] == ' '; e--)
            ;
        for (; from < e; from++, n++)
            if (p)
                p[n] = (char)c[from];
        if (l < last) {
            if (p)
                p[n] = 13, p[n + 1] = 10;
            n += 2;
        }
    }
    if (p)
        p[n] = 0;
    return n;
}

/** @brief Edit, Copy. */
void view_copy(void)
{
    HGLOBAL h;
    DWORD n;
    if (mark == caret)
        return;
    n = selection(NULL);
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n + 1);
    if (!h)
        return;
    selection((char FAR *)GlobalLock(h));
    GlobalUnlock(h);
    if (!OpenClipboard(hwndMain)) {
        GlobalFree(h);
        return;
    }
    EmptyClipboard();
    SetClipboardData(CF_TEXT, h);
    CloseClipboard();
}

/** @brief Edit, Clear Buffer. */
void view_clear(void)
{
    cursor_off();
    unselect();
    em_clear();
    vtop = 0;
    view_update();
}

/** @brief The place under the mouse. */
static long place_at(LPARAM lp)
{
    int x = (int)LOWORD(lp) + hleft * cxChar, y = (int)HIWORD(lp), l, c;
    l = vtop + (y < 0 ? -1 : y / cyChar);
    if (l < 0)
        return 0;
    if (l >= em.used)
        l = em.used - 1, x = em.cols * cxChar;
    c = (x + cxChar / 2) / (em_size(l) ? 2 * cxChar : cxChar);
    return (long)l * EM_MAXCOLS + (c < 0 ? 0 : c > em.cols ? em.cols : c);
}

static void drag_to(LPARAM lp)
{
    long old = caret;
    int y = (int)HIWORD(lp);
    if (y < 0)
        scroll_to(vtop - 1, hleft);
    else if (y >= rows_shown() * cyChar)
        scroll_to(vtop + 1, hleft);
    cursor_off();
    caret = place_at(lp);
    if (old != caret) {
        refresh_lines((int)((old < caret ? old : caret) / EM_MAXCOLS), (int)((old < caret ? caret : old) / EM_MAXCOLS));
        UpdateWindow(hwndTerm);
    }
}

/* ---- the keyboard ---- */

static BOOL down(int vk) { return GetKeyState(vk) < 0; }

/** @brief ESC and what goes with it, for the terminal chosen. */
static void sequence(const char *vt100, const char *vt52)
{
    const char *s = em.kind == EM_VT52 ? vt52 : vt100;
    TBYTE b[6];
    int n = 0;
    if (!s || em.kind == EM_TTY)
        return;
    b[n++] = 27;
    while (*s)
        b[n++] = *s++;
    comm_send(b, n);
}

/** @brief A key that is no character. @return 1: it has been seen to */
static BOOL key(WPARAM vk, LPARAM lp)
{
    BOOL windows = trm[T_WINKEYS] || GetKeyState(VK_SCROLL) & 1, pad = !(HIWORD(lp) & 0x0100);
    char s[3], t[3];
    int i;
    if (vk >= VK_F1 && vk <= VK_F8 && down(VK_CONTROL) && down(VK_MENU)) {
        i = (int)vk - VK_F1;
        run_command((char *)trm + T_COMMANDS + COMMAND_LEN * (8 * level + i));
        return TRUE;
    }
    if (vk == VK_CANCEL) {              /* Ctrl+Break */
        comm_break(down(VK_SHIFT) ? 30 : 2);
        return TRUE;
    }
    if (vk == VK_INSERT && down(VK_CONTROL) && down(VK_SHIFT)) {
        PostMessage(hwndMain, WM_COMMAND, IDM_SEND, 0);
        return TRUE;
    }
    if (windows) {
        switch (vk) {
        case VK_F1: PostMessage(hwndMain, WM_COMMAND, IDM_CONTENTS, 0); return TRUE;
        case VK_UP: scroll_to(vtop - 1, hleft); return TRUE;
        case VK_DOWN: scroll_to(vtop + 1, hleft); return TRUE;
        case VK_LEFT: scroll_to(vtop, hleft - 1); return TRUE;
        case VK_RIGHT: scroll_to(vtop, hleft + 1); return TRUE;
        case VK_PRIOR: scroll_to(vtop - rows_shown() + 1, hleft); return TRUE;
        case VK_NEXT: scroll_to(vtop + rows_shown() - 1, hleft); return TRUE;
        case VK_HOME: scroll_to(down(VK_CONTROL) ? 0 : vtop, 0); return TRUE;
        case VK_END: scroll_to(down(VK_CONTROL) ? em.used : vtop, em.cols); return TRUE;
        }
        return FALSE;
    }
    if (pad && em.app_keypad && (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9 || vk == VK_DECIMAL || vk == VK_SUBTRACT
            || vk == VK_ADD || vk == VK_SEPARATOR)) {
        s[0] = 'O';
        s[1] = (char)(vk <= VK_NUMPAD9 ? 'p' + vk - VK_NUMPAD0 : vk == VK_DECIMAL ? 'n' : vk == VK_SUBTRACT ? 'm' : 'l');
        s[2] = 0;
        lstrcpy(t, s);
        t[0] = '?';
        sequence(s, t);
        return TRUE;
    }
    if (vk >= VK_LEFT && vk <= VK_DOWN) {
        s[0] = (char)(em.app_cursor ? 'O' : '[');
        s[1] = "DACB"[vk - VK_LEFT];
        s[2] = 0;
        sequence(s, s + 1);
        return TRUE;
    }
    if (vk >= VK_F1 && vk <= VK_F4) {
        s[0] = 'O';
        s[1] = (char)('P' + vk - VK_F1);
        s[2] = 0;
        sequence(s, s + 1);
        return TRUE;
    }
    return FALSE;
}

/* ---- the window ---- */

LONG FAR PASCAL __export TermWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    static BOOL eaten;
    PAINTSTRUCT ps;
    int top, left;
    switch (msg) {
    case WM_PAINT:
        cursor_off();
        BeginPaint(hwnd, &ps);
        if (hmem[0])
            paint(ps.hdc, &ps.rcPaint);
        EndPaint(hwnd, &ps);
        if (hmem[0])
            cursor_on();
        return 0;
    case WM_ERASEBKGND:
        lit = FALSE;
        break;
    case WM_SIZE:
        if (hmem[0]) {
            lit = FALSE;
            view_bars();
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;
    case WM_VSCROLL:
    case WM_HSCROLL:
        top = vtop;
        left = hleft;
        {
            int *p = msg == WM_VSCROLL ? &top : &left, page = msg == WM_VSCROLL ? rows_shown() - 1 : cols_shown() - 1;
            switch (wp) {
            case SB_LINEUP: --*p; break;
            case SB_LINEDOWN: ++*p; break;
            case SB_PAGEUP: *p -= page; break;
            case SB_PAGEDOWN: *p += page; break;
            case SB_TOP: *p = 0; break;
            case SB_BOTTOM: *p = 32000; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION: *p = (int)LOWORD(lp); break;
            }
        }
        scroll_to(top, left);
        return 0;
    case WM_TIMER:
        if (focus && trm[T_BLINK]) {
            phase = !phase;
            if (phase)
                cursor_on();
            else
                cursor_off();
        } else
            cursor_on();
        return 0;
    case WM_SETFOCUS:
        focus = TRUE;
        return 0;
    case WM_KILLFOCUS:
        focus = FALSE;
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        cursor_off();
        if (wp & MK_SHIFT && mark != caret)
            drag_to(lp);
        else {
            unselect();
            UpdateWindow(hwnd);
            mark = caret = place_at(lp);
        }
        dragging = TRUE;
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (dragging)
            drag_to(lp);
        return 0;
    case WM_LBUTTONUP:
        if (dragging) {
            dragging = FALSE;
            ReleaseCapture();
            cursor_on();
        }
        return 0;
    case WM_SYSKEYDOWN:
        if (wp >= VK_F1 && wp <= VK_F8 && down(VK_CONTROL) && key(wp, lp))
            return 0;
        break;
    case WM_KEYDOWN:
        eaten = key(wp, lp);
        if (eaten)
            return 0;
        break;
    case WM_CHAR:
        if (eaten && wp == 3) {         /* (Ctrl+Break's) */
            eaten = FALSE;
            return 0;
        }
        if (busy && busy != BUSY_TEXTRECV)
            return 0;
        if (trm[T_WINKEYS] && (wp == 3 && mark != caret || wp == 22)) {
            PostMessage(hwndMain, WM_COMMAND, wp == 3 ? IDM_COPY : IDM_PASTE, 0);
            return 0;
        }
        unselect();
        if (wp == 127)                  /* (Ctrl+Backspace) */
            comm_send((const TBYTE *)"\177", 1);
        else
            type_char(wp);
        if (vtop + rows_shown() <= cursor_line())
            view_update();
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_BLINK);
        drop_fonts();
        for (top = 0; top < 2; top++)
            if (hmem[top]) {
                GlobalUnlock(hmem[top]);
                GlobalFree(hmem[top]);
                hmem[top] = 0;
            }
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

BOOL view_register(void)
{
    WNDCLASS wc;
    wc.style = 0;
    wc.lpfnWndProc = TermWndProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_IBEAM);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "DC_Term";
    return RegisterClass(&wc);
}
