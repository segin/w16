/**
 * @file con.c
 * @brief A window of text with a line to type in (con.h).
 */
#include <windows.h>
#include <string.h>
#include <stdarg.h>
#include "con.h"

int FAR PASCAL ShellAbout(HWND owner, LPCSTR name, LPCSTR other, HICON icon);

#define COLS    80
#define LINES   800                     /* one segment */
#define TYPED   1024

HWND con;
BOOL con_closing, con_stop;
void (*con_interrupt)(void);

static HINSTANCE inst;
static LPCSTR app;
static HGLOBAL mem;
static char FAR *cells;                 /* a ring of lines */
static int first, used = 1, row, col;   /* row counts from the oldest line */
static int cw, ch;
static HFONT font;
static BOOL focus;
static char ahead[TYPED];               /* typed or pasted, not read yet */
static int nahead;
static long sel0 = -1, sel1 = -1;
static BOOL selecting;

static char FAR *cell(int r) { return cells + ((first + r) % LINES) * COLS; }
static int page(void) { RECT r; GetClientRect(con, &r); return r.bottom / ch ? r.bottom / ch : 1; }
static int top(void) { return GetScrollPos(con, SB_VERT); }
static void caret(void) { if (focus) SetCaretPos(col * cw, (row - top()) * ch + ch - 2); }

static void bars(BOOL end)
{
    int max = used - page(), pos = top();
    if (max < 0) max = 0;
    if (end || pos > max) pos = max;
    SetScrollPos(con, SB_VERT, pos, FALSE);
    SetScrollRange(con, SB_VERT, 0, max ? max : 1, FALSE);     /* (always there: the width stays) */
    SetScrollPos(con, SB_VERT, pos, TRUE);
}
static void moveto(int pos)
{
    int old = top(), max = used - page();
    if (pos > max) pos = max;
    if (pos < 0) pos = 0;
    if (pos == old) return;
    if (focus) HideCaret(con);
    SetScrollPos(con, SB_VERT, pos, TRUE);
    ScrollWindow(con, 0, (old - pos) * ch, NULL, NULL);
    UpdateWindow(con);
    if (focus) { caret(); ShowCaret(con); }
}
static void newline(void)
{
    col = 0;
    if (row == LINES - 1) {             /* the oldest one goes */
        first = (first + 1) % LINES;
        if (sel0 >= 0) { sel0 -= COLS; sel1 -= COLS; if (sel0 < 0 || sel1 < 0) sel0 = sel1 = -1; }
        SetScrollPos(con, SB_VERT, top() ? top() - 1 : 0, FALSE);
        InvalidateRect(con, NULL, FALSE);
    } else if (++row == used) used++;
    _fmemset(cell(row), ' ', COLS);
}
void con_write(LPCSTR s, int n)
{
    RECT r;
    int from = row, end = top() >= used - page();
    if (!con) return;
    while (n--) {
        char c = *s++;
        if (c == '\n') newline();
        else if (c == '\r') col = 0;
        else if (c == '\b') { if (col) col--; }
        else if (c == '\t') { do { if (col < COLS) col++; } while (col & 7 && col < COLS); }
        else if (c == 7) MessageBeep(0xFFFF);
        else {
            if (col >= con_width()) newline();
            if (from > row) from = row;
            cell(row)[col++] = c;
        }
    }
    GetClientRect(con, &r);
    r.top = (from - top()) * ch; r.bottom = (row - top() + 1) * ch;
    InvalidateRect(con, &r, FALSE);
    if (end && used - page() > top()) { bars(FALSE); moveto(used); } else bars(FALSE);
    UpdateWindow(con);
    caret();
}
void __cdecl con_print(LPCSTR fmt, ...)
{
    static char b[1100];
    int n = wvsprintf(b, fmt, (LPSTR)(&fmt + 1));
    con_write(b, n);
}
int con_width(void) { RECT r; if (IsIconic(con)) return COLS; GetClientRect(con, &r); r.right /= cw; return r.right > COLS ? COLS : r.right < 20 ? 20 : r.right; }
void con_yield(void)
{
    MSG m;
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
}
int con_gets(char *b, int size, BOOL echo)
{
    MSG m;
    int n = 0, i;
    con_stop = FALSE;
    for (;;) {
        for (i = 0; i < nahead; i++) {
            char c = ahead[i];
            if (c == '\r') {
                memmove(ahead, ahead + i + 1, nahead -= i + 1);
                b[n] = 0;
                con_write("\n", 1);
                return n;
            }
            if (c == '\b') {
                if (n) { n--; if (echo) { if (!col && row) { row--; col = con_width(); } con_write("\b \b", 3); } }
            } else if (c == 21) { while (n) { n--; if (echo) con_write("\b \b", 3); } }
            else if ((BYTE)c >= ' ' && n < size - 1) { b[n++] = c; if (echo) con_write(&c, 1); }
        }
        nahead = 0;
        if (con_closing || con_stop) return -1;
        if (!GetMessage(&m, NULL, 0, 0)) { con_closing = TRUE; return -1; }
        TranslateMessage(&m); DispatchMessage(&m);
    }
}

/* ---- the window ---- */

static void typed(char c) { if (nahead < TYPED) ahead[nahead++] = c; else MessageBeep(0); }
static void copy(void)
{
    long a = sel0 < sel1 ? sel0 : sel1, b = sel0 < sel1 ? sel1 : sel0;
    HGLOBAL h;
    char FAR *p;
    int r, from, to, last;
    DWORD room;
    if (a < 0 || a == b) return;
    room = b - a + 2 * ((b - a) / COLS + 2) + 1;
    if (room > 65000L) { a = b - 63000L; a -= a % COLS; room = 65000L; }        /* (the last part of it) */
    if (!(h = GlobalAlloc(GMEM_MOVEABLE, room))) return;
    p = GlobalLock(h);
    last = (int)((b - 1) / COLS);
    for (r = (int)(a / COLS); r <= last; r++) {
        from = r == (int)(a / COLS) ? (int)(a % COLS) : 0;
        to = r == last ? (int)((b - 1) % COLS) + 1 : COLS;
        while (to > from && cell(r)[to - 1] == ' ') to--;
        if (to > from) { _fmemcpy(p, cell(r) + from, to - from); p += to - from; }
        if (r < last) { *p++ = '\r'; *p++ = '\n'; }
    }
    *p = 0;
    GlobalUnlock(h);
    if (OpenClipboard(con)) { EmptyClipboard(); SetClipboardData(CF_TEXT, h); CloseClipboard(); } else GlobalFree(h);
    sel0 = sel1 = -1;
    InvalidateRect(con, NULL, FALSE);
}
static void paste(void)
{
    HGLOBAL h;
    char FAR *p;
    DWORD n;
    if (!OpenClipboard(con)) return;
    if ((h = GetClipboardData(CF_TEXT)) != 0) {
        for (p = GlobalLock(h), n = GlobalSize(h); n && *p; p++, n--) if (*p != '\n') typed(*p);
        GlobalUnlock(h);
    }
    CloseClipboard();
}
static void halt(void)
{
    con_stop = TRUE; nahead = 0;
    if (con_interrupt) con_interrupt();
}
static void paint(void)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(con, &ps);
    HFONT old = SelectObject(dc, font);
    DWORD ink = GetSysColor(COLOR_WINDOWTEXT), paper = GetSysColor(COLOR_WINDOW);
    long a = sel0 < sel1 ? sel0 : sel1, b = sel0 < sel1 ? sel1 : sel0;
    int r, c, n;
    RECT rc;
    for (r = ps.rcPaint.top / ch + top(); r < used && (r - top()) * ch < ps.rcPaint.bottom; r++)
        for (c = 0; c < COLS; c += n) {
            long at = (long)r * COLS + c;
            BOOL in = at >= a && at < b;
            n = in ? (b - at < COLS - c ? (int)(b - at) : COLS - c) : at < a && a - at < COLS - c ? (int)(a - at) : COLS - c;
            SetTextColor(dc, in ? GetSysColor(COLOR_HIGHLIGHTTEXT) : ink); SetBkColor(dc, in ? GetSysColor(COLOR_HIGHLIGHT) : paper);
            SetRect(&rc, c * cw, (r - top()) * ch, (c + n) * cw, (r - top() + 1) * ch);
            ExtTextOut(dc, rc.left, rc.top, ETO_OPAQUE, &rc, cell(r) + c, n, NULL);
        }
    if ((r - top()) * ch < ps.rcPaint.bottom) { rc = ps.rcPaint; rc.top = (r - top()) * ch; FillRect(dc, &rc, GetClassWord(con, GCW_HBRBACKGROUND)); }
    SelectObject(dc, old);
    EndPaint(con, &ps);
}
static long place(LPARAM lp)
{
    int x = (int)LOWORD(lp), y = (int)HIWORD(lp), r = (y < 0 ? -1 : y / ch) + top(), c = (x + cw / 2) / cw;
    if (r < 0) return 0;
    if (r >= used) return (long)used * COLS;
    return (long)r * COLS + (x < 0 ? 0 : c > COLS ? COLS : c);
}
LRESULT FAR PASCAL __export ConProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    int pos;
    long at;
    switch (msg) {
    case WM_COMMAND:
        switch (wp) {
        case IDM_EXIT: PostMessage(w, WM_CLOSE, 0, 0); break;
        case IDM_COPY: copy(); break;
        case IDM_PASTE: paste(); break;
        case IDM_ALL: sel0 = 0; sel1 = (long)used * COLS; InvalidateRect(w, NULL, FALSE); break;
        case IDM_CLEAR:                 /* but the line that is being typed */
            _fmemcpy(cell(0), cell(row), COLS); row = 0; used = 1; sel0 = sel1 = -1;
            bars(TRUE); InvalidateRect(w, NULL, FALSE); caret();
            break;
        case IDM_STOP: halt(); break;
        case IDM_ABOUT: ShellAbout(w, app, "Files to and from other computers.", LoadIcon(inst, app)); break;
        }
        return 0;
    case WM_INITMENUPOPUP:
        EnableMenuItem((HMENU)wp, IDM_COPY, sel0 != sel1 ? MF_ENABLED : MF_GRAYED);
        EnableMenuItem((HMENU)wp, IDM_PASTE, IsClipboardFormatAvailable(CF_TEXT) ? MF_ENABLED : MF_GRAYED);
        return 0;
    case WM_CHAR:
        if (wp == 3 && sel0 != sel1) copy();
        else if (wp == 3 || wp == 27) halt();
        else if (wp == 22) paste();
        else { typed((char)wp); moveto(used); }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_INSERT && GetKeyState(VK_CONTROL) < 0) copy();
        else if (wp == VK_INSERT && GetKeyState(VK_SHIFT) < 0) paste();
        else if (wp == VK_PRIOR) moveto(top() - page() + 1);
        else if (wp == VK_NEXT) moveto(top() + page() - 1);
        else break;
        PostMessage(w, WM_NULL, 0, 0);
        return 0;
    case WM_LBUTTONDOWN:
        SetCapture(w); selecting = TRUE;
        if (sel0 != sel1) InvalidateRect(w, NULL, FALSE);
        sel0 = sel1 = place(lp);
        return 0;
    case WM_MOUSEMOVE: case WM_LBUTTONUP:
        if (!selecting) return 0;
        at = place(lp);
        if (at != sel1) {
            RECT r;
            GetClientRect(w, &r);
            r.top = ((int)((at < sel1 ? at : sel1) / COLS) - top()) * ch; r.bottom = ((int)((at < sel1 ? sel1 : at) / COLS) - top() + 1) * ch;
            sel1 = at;
            InvalidateRect(w, &r, FALSE);
        }
        if ((int)HIWORD(lp) < 0) moveto(top() - 1);
        if ((int)HIWORD(lp) > page() * ch) moveto(top() + 1);
        if (msg == WM_LBUTTONUP) { selecting = FALSE; ReleaseCapture(); }
        return 0;
    case WM_VSCROLL:
        pos = top();
        switch (wp) {
        case SB_LINEUP: pos--; break;
        case SB_LINEDOWN: pos++; break;
        case SB_PAGEUP: pos -= page(); break;
        case SB_PAGEDOWN: pos += page(); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = LOWORD(lp); break;
        }
        moveto(pos);
        return 0;
    case WM_SIZE: if (cells && wp != SIZEICONIC) { bars(TRUE); InvalidateRect(w, NULL, FALSE); caret(); } return 0;
    case WM_SETFOCUS: focus = TRUE; CreateCaret(w, 0, cw, 2); caret(); ShowCaret(w); return 0;
    case WM_KILLFOCUS: focus = FALSE; DestroyCaret(); return 0;
    case WM_PAINT: if (cells) { paint(); return 0; } break;
    case WM_CLOSE: con_closing = TRUE; halt(); return 0;   /* (the program ends itself) */
    case WM_QUERYENDSESSION: return TRUE;
    }
    return DefWindowProc(w, msg, wp, lp);
}
BOOL con_open(HINSTANCE hi, HINSTANCE prev, int how, LPCSTR title)
{
    WNDCLASS c;
    TEXTMETRIC m;
    HDC dc;
    int w, h, sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    inst = hi; app = title;
    if (!prev) {
        _fmemset(&c, 0, sizeof c);
        c.lpfnWndProc = ConProc; c.hInstance = hi; c.hIcon = LoadIcon(hi, title); c.hCursor = LoadCursor(NULL, IDC_IBEAM);
        c.hbrBackground = COLOR_WINDOW + 1; c.lpszMenuName = title; c.lpszClassName = "w16Console";
        if (!RegisterClass(&c)) return FALSE;
    }
    if (!(mem = GlobalAlloc(GMEM_MOVEABLE, (long)LINES * COLS))) return FALSE;
    font = GetStockObject(SYSTEM_FIXED_FONT);
    dc = GetDC(NULL); SelectObject(dc, font); GetTextMetrics(dc, &m); ReleaseDC(NULL, dc);
    cw = m.tmAveCharWidth; ch = m.tmHeight;
    w = COLS * cw + 2 * GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXVSCROLL);
    h = 25 * ch + 2 * GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYMENU);
    if (h > sh) h = sh;
    if (w > sw) w = sw + 2 * GetSystemMetrics(SM_CXFRAME);
    con = CreateWindow("w16Console", title, WS_OVERLAPPEDWINDOW | WS_VSCROLL, w > sw ? (sw - w) / 2 : CW_USEDEFAULT,
        w > sw ? (sh - h) / 2 : CW_USEDEFAULT, w, h, NULL, NULL, hi, NULL);
    if (!con) return FALSE;
    cells = GlobalLock(mem);
    _fmemset(cells, ' ', LINES * COLS);
    bars(TRUE);
    ShowWindow(con, how);
    UpdateWindow(con);
    return TRUE;
}
