/**
 * @file telnet.c
 * @brief w16's TELNET.EXE: a terminal window on another computer
 * (ARCHITECTURE.md 15.23). Written from a specification of that of Microsoft
 * TCP/IP-32 3.11b; what is different on purpose is listed there. The terminal
 * itself is term.c.
 *
 * Nothing here waits: the host's address, the connection and data come as
 * messages (WSAAsyncGetHostByName, WSAAsyncSelect).
 */
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdlib.h>
#include <string.h>
#include "telnet.h"
#include "term.h"

int FAR PASCAL ShellAbout(HWND owner, LPCSTR name, LPCSTR other, HICON icon);    /* (not in shellapi.h) */

/* ---- Windows Sockets ---- */
typedef WORD SOCK;
#define NOSOCK 0xFFFF
#define WOULDBLOCK 10035
#define FD_READ 1
#define FD_WRITE 2
#define FD_OOB 4
#define FD_CONNECT 0x10
#define FD_CLOSE 0x20
typedef struct { short family; WORD port; DWORD ip; char zero[8]; } ADDR;
static HINSTANCE ws;
static struct {
    int (FAR PASCAL *startup)(WORD, void FAR *);
    int (FAR PASCAL *cleanup)(void);
    int (FAR PASCAL *lasterror)(void);
    SOCK (FAR PASCAL *socket)(int, int, int);
    int (FAR PASCAL *closesocket)(SOCK);
    int (FAR PASCAL *connect)(SOCK, ADDR FAR *, int);
    int (FAR PASCAL *send)(SOCK, const void FAR *, int, int);
    int (FAR PASCAL *recv)(SOCK, void FAR *, int, int);
    int (FAR PASCAL *setsockopt)(SOCK, int, int, const void FAR *, int);
    int (FAR PASCAL *select)(SOCK, HWND, WORD, long);
    HANDLE (FAR PASCAL *hostbyname)(HWND, WORD, LPCSTR, LPSTR, int);
    int (FAR PASCAL *cancel)(HANDLE);
    void FAR *(FAR PASCAL *servbyname)(LPCSTR, LPCSTR);
    DWORD (FAR PASCAL *inet)(LPCSTR);
} s;
static const int ordinals[] = { 115, 116, 111, 23, 3, 4, 19, 16, 21, 101, 103, 108, 55, 10 };

#define WM_FOUND  (WM_USER + 1)
#define WM_SOCKET (WM_USER + 2)
#define WM_START  (WM_USER + 3)

/* ---- the state ---- */
#define MAXHOST 128
#define NLAST 8
typedef struct { char host[MAXHOST], term[32]; int port; } PLACE;
static char section[] = "MSTELNET", app[] = "Telnet";
static HINSTANCE inst;
static HWND wnd;
static PLACE last[NLAST], now;
static int nlast;
static enum { OFF, LOOKING, CONNECTING, ON } state;
static SOCK sock = NOSOCK;
static HANDLE lookup;
static char found[1024];
static BYTE outbuf[4096];               /* what could not be sent yet */
static int nout;
static BOOL gathering;                  /* more comes at once: not sent bit by bit */
static TERM t;
static HGLOBAL cellmem;
static LOGFONT lf;
static HFONT font, bold;
static int cw, ch;                      /* a character */
static int lines = SCREEN, cols = 80;
static DWORD text, back;
static WORD debug, prompts, cursor;     /* WIN.INI's: DebugFlags, PromptFlags, CursorEditFlags */
#define D_NOKEYS    4
#define D_ECHO      0x10
#define D_ARROWS    0x20
#define D_VT52      0x40
#define C_UNDER     1
#define C_BLINK     2
#define C_CLICK     4
static BOOL focus, shown, lit = TRUE;   /* the cursor: drawn now; the blinking's half */
static int crow, ccol;                  /* where it is drawn, in the window's buffer */
static long sel0 = -1, sel1 = -1;       /* selected, as line * cols + column; from where, to where */
static BOOL selecting;
/* telnet's options: ours, theirs; what was said */
#define O_ECHO  1
#define O_SGA   3
#define O_TTYPE 24
#define O_NAWS  31
static BYTE we[32], they[32];
static int nstate;
static BYTE verb, sub[32];
static int nsub;
static BOOL synch;                      /* throw away up to the data mark */

static void say(LPCSTR what, LPCSTR title) { MessageBox(wnd, what, title, MB_OK | MB_ICONEXCLAMATION); }

/* ---- WIN.INI ---- */

static void put(LPCSTR key, long v) { char b[16]; wsprintf(b, "%ld", v); WriteProfileString(section, key, b); }
static long get(LPCSTR key, long def)
{
    char d[16], b[32];
    wsprintf(d, "%ld", def);
    GetProfileString(section, key, d, b, sizeof b);
    return atol(b);
}
static void load(void)
{
    char k[16];
    int i;
    for (i = 0; i < NLAST; i++) {
        PLACE *p = &last[nlast];
        wsprintf(k, "Machine%d", i + 1); GetProfileString(section, k, "", p->host, sizeof p->host);
        wsprintf(k, "TermType%d", i + 1); GetProfileString(section, k, "vt100", p->term, sizeof p->term);
        wsprintf(k, "Service%d", i + 1); p->port = (int)get(k, 23);
        if (p->host[0]) nlast++;
    }
    lines = (int)get("Rows", SCREEN); if (lines < 16 || lines > 9999) lines = SCREEN;
    cols = (int)get("Columns", 80); if (cols < 32 || cols > MAXCOLS) cols = 80;
    text = get("TextColour", GetSysColor(COLOR_WINDOWTEXT));
    back = get("BkgColour", GetSysColor(COLOR_WINDOW));
    GetProfileString(section, "FontName", "Fixedsys", lf.lfFaceName, sizeof lf.lfFaceName);
    lf.lfHeight = (int)get("FontHeight", 0);
    lf.lfWeight = (int)get("FontWeight", 0);
    i = (int)get("FontStyle", 0);
    lf.lfItalic = (BYTE)(i & 1); lf.lfUnderline = (BYTE)(i >> 1 & 1); lf.lfStrikeOut = (BYTE)(i >> 2 & 1);
    lf.lfPitchAndFamily = FIXED_PITCH | FF_DONTCARE;
    debug = (WORD)get("DebugFlags", 0); prompts = (WORD)get("PromptFlags", 4); cursor = (WORD)get("CursorEditFlags", 0);
}
static void store(void)
{
    char k[16];
    RECT r;
    int i;
    GetWindowRect(wnd, &r);
    if (!IsIconic(wnd)) { put("WinPosTop", r.top); put("WinPosLeft", r.left); }
    put("Rows", lines); put("Columns", cols);
    for (i = 0; i < nlast; i++) {
        wsprintf(k, "Machine%d", i + 1); WriteProfileString(section, k, last[i].host);
        wsprintf(k, "TermType%d", i + 1); WriteProfileString(section, k, last[i].term);
        wsprintf(k, "Service%d", i + 1); put(k, last[i].port);
    }
    if (nlast) {
        WriteProfileString(section, "LastMachine", last[0].host);
        WriteProfileString(section, "LastTermType", last[0].term);
        put("LastService", last[0].port);
    }
    if (text != GetSysColor(COLOR_WINDOWTEXT)) put("TextColour", text);
    if (back != GetSysColor(COLOR_WINDOW)) put("BkgColour", back);
    WriteProfileString(section, "FontName", lf.lfFaceName);
    put("FontHeight", lf.lfHeight); put("FontWeight", lf.lfWeight);
    put("FontStyle", lf.lfItalic != 0 | (lf.lfUnderline != 0) << 1 | (lf.lfStrikeOut != 0) << 2);
    put("DebugFlags", debug); put("PromptFlags", prompts); put("CursorEditFlags", cursor);
}

/* ---- the picture ---- */

static int top(void) { return GetScrollPos(wnd, SB_VERT); }
static int left(void) { return GetScrollPos(wnd, SB_HORZ); }
static DWORD colour(BYTE c)
{
    static const DWORD c16[16] = { RGB(0, 0, 0), RGB(128, 0, 0), RGB(0, 128, 0), RGB(128, 128, 0), RGB(0, 0, 128), RGB(128, 0, 128),
        RGB(0, 128, 128), RGB(192, 192, 192), RGB(128, 128, 128), RGB(255, 0, 0), RGB(0, 255, 0), RGB(255, 255, 0), RGB(0, 0, 255),
        RGB(255, 0, 255), RGB(0, 255, 255), RGB(255, 255, 255) };
    return c16[c & 15];
}
/** @brief One of the VT100's graphic characters: lines are drawn, for no
 *         font of Windows has them. @return FALSE: c is to be written */
static BOOL graphic(HDC dc, int x, int y, BYTE c, DWORD fg, BYTE *as)
{
    /* j k l m n, t u v w x: 1 left, 2 down, 4 right, 8 up */
    static const BYTE ways[] = { 9, 3, 6, 12, 15, 0, 0, 0, 0, 0, 14, 11, 13, 7, 10 };
    static const char write[] = "\267\0\0\0\0\0\260\261\0";     /* ` diamond, f degree, g plus or minus */
    int mx = x + cw / 2, my = y + ch / 2, w;
    HBRUSH b, o;
    if (c >= 0x60 && c < 0x69 && write[c - 0x60]) { *as = write[c - 0x60]; return FALSE; }
    if (c == '~') { *as = 0xB7; return FALSE; }
    if (c == '}') { *as = 0xA3; return FALSE; }
    if (c != 'a' && c != 'h' && c != '0' && (c < 'j' || c > 'x')) { *as = c == 'y' ? '<' : c == 'z' ? '>' : c == '{' ? 'p' : c == '|' ? '#' : c; return FALSE; }
    b = CreateSolidBrush(fg); o = SelectObject(dc, b);
    if (c >= 'o' && c <= 's') PatBlt(dc, x, y + (ch - 1) * (c - 'o') / 4, cw, 1, PATCOPY);
    else if (c == 'a' || c == 'h' || c == '0') {
        for (w = 0; w < ch; w++) { int k; for (k = w & 1; k < cw; k += 2) PatBlt(dc, x + k, y + w, 1, 1, PATCOPY); }
    } else {
        w = ways[c - 'j'];
        if (w & 1) PatBlt(dc, x, my, cw / 2 + 1, 1, PATCOPY);
        if (w & 4) PatBlt(dc, mx, my, cw - cw / 2, 1, PATCOPY);
        if (w & 8) PatBlt(dc, mx, y, 1, ch / 2 + 1, PATCOPY);
        if (w & 2) PatBlt(dc, mx, my, 1, ch - ch / 2, PATCOPY);
    }
    SelectObject(dc, o); DeleteObject(b);
    return TRUE;
}
static BOOL selected(long at)
{
    long a = sel0 < sel1 ? sel0 : sel1, b = sel0 < sel1 ? sel1 : sel0;
    return sel0 >= 0 && at >= a && at < b;
}
/** @brief Part of a line. @param from the first column @param to behind the last */
static void line(HDC dc, int r, int from, int to)
{
    char b[MAXCOLS];
    int c, n, y = (r - top()) * ch, x0 = left();
    RECT rc;
    for (c = from; c < to; c += n) {
        CELL k = *CELLP(&t, r, c), m;
        BOOL sel = selected((long)r * cols + c);
        DWORD fg, bg, h;
        for (n = 0; c + n < to; n++) {
            m = *CELLP(&t, r, c + n);
            if (m.attr != k.attr || m.fg != k.fg || m.bg != k.bg || selected((long)r * cols + c + n) != sel) break;
            b[n] = m.ch;
        }
        fg = k.fg == NOCOLOUR ? text : colour(k.attr & A_BOLD && k.fg < 8 ? k.fg + 8 : k.fg);
        bg = k.bg == NOCOLOUR ? back : colour(k.bg);
        if (!(k.attr & A_REVERSE) != !(t.reverse ^ sel)) { h = fg; fg = bg; bg = h; }
        SetTextColor(dc, GetNearestColor(dc, fg)); SetBkColor(dc, GetNearestColor(dc, bg));
        SelectObject(dc, k.attr & A_BOLD ? bold : font);
        SetRect(&rc, (c - x0) * cw, y, (c - x0 + n) * cw, y + ch);
        if (k.attr & A_GRAPH) {
            int i;
            ExtTextOut(dc, rc.left, y, ETO_OPAQUE, &rc, "", 0, NULL);
            for (i = 0; i < n; i++) {
                BYTE as;
                if (!graphic(dc, rc.left + i * cw, y, (BYTE)b[i], fg, &as)) TextOut(dc, rc.left + i * cw, y, (LPSTR)&as, 1);
            }
        } else ExtTextOut(dc, rc.left, y, ETO_OPAQUE | ETO_CLIPPED, &rc, b, n, NULL);
        if (k.attr & (A_UNDER | A_BLINK)) {
            HBRUSH u = CreateSolidBrush(fg), o = SelectObject(dc, u);
            PatBlt(dc, rc.left, y + ch - 1, rc.right - rc.left, 1, PATCOPY);
            SelectObject(dc, o); DeleteObject(u);
        }
    }
}
/** @brief The cursor drawn, or taken away again: the same either way. */
static void invert(HDC dc)
{
    int h = cursor & C_UNDER ? (ch / 4 ? ch / 4 : 1) : ch;
    PatBlt(dc, (ccol - left()) * cw, (crow - top()) * ch + ch - h, cw, h, DSTINVERT);
}
static void hide(void)
{
    HDC dc;
    if (!shown) return;
    dc = GetDC(wnd); invert(dc); ReleaseDC(wnd, dc);
    shown = FALSE;
}
static void show(void)
{
    HDC dc;
    if (shown || t.hidden || !lit || !focus && cursor & C_BLINK || IsIconic(wnd) || !t.cells) return;
    crow = t.lines - t.height + t.row; ccol = t.col;
    dc = GetDC(wnd); invert(dc); ReleaseDC(wnd, dc);
    shown = TRUE;
}
static void paint(void)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(wnd, &ps);
    HFONT old = SelectObject(dc, font);
    int r, r0 = ps.rcPaint.top / ch + top(), r1 = (ps.rcPaint.bottom + ch - 1) / ch + top();
    int c0 = ps.rcPaint.left / cw + left(), c1 = (ps.rcPaint.right + cw - 1) / cw + left();
    if (r1 > t.lines) r1 = t.lines;
    if (c1 > cols) c1 = cols;
    for (r = r0; r < r1; r++) line(dc, r, c0, c1);
    /* (BeginPaint cuts off what is not repainted: the cursor stays right) */
    if (shown) invert(dc);
    SelectObject(dc, old);
    EndPaint(wnd, &ps);
}
/** @brief The scroll bars after a change of the window's size: only those
 *         that are needed. @param end to the last line */
static void bars(BOOL end)
{
    RECT r;
    DWORD style = GetWindowLong(wnd, GWL_STYLE);
    int vb = GetSystemMetrics(SM_CXVSCROLL) - 1, hb = GetSystemMetrics(SM_CYHSCROLL) - 1;
    int w, h, v, z, pos = top(), x = left();
    GetClientRect(wnd, &r);
    w = r.right + (style & WS_VSCROLL ? vb : 0); h = r.bottom + (style & WS_HSCROLL ? hb : 0);
    z = cols * cw > w;
    v = lines * ch > h - (z ? hb : 0);
    if (v) { w -= vb; z = cols * cw > w; }
    if (z) h -= hb;
    v = v ? lines - h / ch : 0; z = z ? cols - w / cw : 0;
    if (v < 0) v = 0;
    SetScrollPos(wnd, SB_HORZ, x > z ? z : x, FALSE);
    SetScrollRange(wnd, SB_HORZ, 0, z, TRUE);
    SetScrollPos(wnd, SB_VERT, end || pos > v ? v : pos, FALSE);
    SetScrollRange(wnd, SB_VERT, 0, v, TRUE);
    SetScrollPos(wnd, SB_VERT, end || pos > v ? v : pos, TRUE);
}
static void moveto(int bar, int pos)
{
    int lo, hi, old = GetScrollPos(wnd, bar);
    GetScrollRange(wnd, bar, &lo, &hi);
    pos = pos < lo ? lo : pos > hi ? hi : pos;
    if (pos == old) return;
    hide();
    SetScrollPos(wnd, bar, pos, TRUE);
    ScrollWindow(wnd, bar == SB_HORZ ? (old - pos) * cw : 0, bar == SB_VERT ? (old - pos) * ch : 0, NULL, NULL);
    UpdateWindow(wnd);
    show();
}
/** @brief What the terminal changed is shown. */
static void update(void)
{
    RECT r;
    if (t.bell) { MessageBeep(0xFFFF); t.bell = 0; }
    if (t.scrolled && sel0 >= 0) {      /* the selection goes up with its lines */
        sel0 -= (long)t.scrolled * cols; sel1 -= (long)t.scrolled * cols;
        if (sel0 < 0 || sel1 < 0) sel0 = sel1 = -1;
    }
    t.scrolled = 0;
    if (t.dirty1 > t.dirty0) {
        GetClientRect(wnd, &r);
        r.bottom = (t.dirty1 - top()) * ch; r.top = (t.dirty0 - top()) * ch;
        InvalidateRect(wnd, &r, FALSE);
    }
    t.dirty0 = t.lines; t.dirty1 = 0;
}
/** @brief Fonts, and the window's size for them. @return FALSE: no such font */
static BOOL setfont(void)
{
    LOGFONT b = lf;
    TEXTMETRIC m;
    HDC dc;
    HFONT f = CreateFontIndirect(&lf), old;
    if (!f) return FALSE;
    b.lfWeight = 700;
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    font = f; bold = CreateFontIndirect(&b);
    dc = GetDC(NULL); old = SelectObject(dc, bold); GetTextMetrics(dc, &m);
    cw = m.tmAveCharWidth; ch = m.tmHeight;
    SelectObject(dc, font); GetTextMetrics(dc, &m);
    if (cw != m.tmAveCharWidth || ch != m.tmHeight) { DeleteObject(bold); bold = CreateFontIndirect(&lf); }     /* (a wider bold one: not used) */
    cw = m.tmAveCharWidth; ch = m.tmHeight;
    SelectObject(dc, old); ReleaseDC(NULL, dc);
    return TRUE;
}
/** @brief The window as large as the terminal, if the screen is. */
static void fit(void)
{
    RECT r;
    int w = cols * cw + 2 * GetSystemMetrics(SM_CXFRAME) + (lines > SCREEN ? GetSystemMetrics(SM_CXVSCROLL) : 0);
    int h = (lines < SCREEN ? lines : SCREEN) * ch + 2 * GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYMENU);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    int fx = GetSystemMetrics(SM_CXFRAME);
    GetWindowRect(wnd, &r);
    if (w > sw + 2 * fx) w = sw;
    if (h > sh) h = sh;
    /* (its frame may lie outside: 80 columns on a screen of 640 dots) */
    SetWindowPos(wnd, 0, w > sw ? (sw - w) / 2 : r.left + w > sw ? sw - w : r.left, r.top + h > sh ? sh - h : r.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    bars(TRUE);
}

/* ---- sending ---- */

static void hangup(void);
/** @brief What waits goes out, as far as it can. */
static void flush(void)
{
    int n;
    while (nout && state == ON) {
        n = s.send(sock, outbuf, nout, 0);
        if (n <= 0) return;             /* (FD_WRITE comes, or FD_CLOSE) */
        nout -= n;
        _fmemmove(outbuf, outbuf + n, nout);
    }
}
/** @brief Bytes to the host. @return FALSE: no room for them now */
static BOOL out(const void FAR *p, int n)
{
    if (state != ON) return TRUE;
    if (n > (int)sizeof outbuf - nout) flush();
    if (n > (int)sizeof outbuf - nout) return FALSE;
    _fmemcpy(outbuf + nout, p, n);
    nout += n;
    if (!gathering) flush();
    return TRUE;
}
/** @brief What was typed: FFh said twice; seen here too if wished. */
static BOOL type(const char FAR *p, int n)
{
    static char b[64];
    int k = 0;
    if (state != ON) { MessageBeep(0); return TRUE; }
    if (n > 30) return FALSE;
    if (debug & D_ECHO) { hide(); term_put(&t, (const unsigned char FAR *)p, n); update(); UpdateWindow(wnd); show(); }
    for (; n--; p++) { b[k++] = *p; if (*p == '\377') b[k++] = *p; }
    return out(b, k);
}
static void answer(const char *p, int n) { out(p, n); }

/* ---- the telnet protocol ---- */

static void option(BYTE what, BYTE o)
{
    BYTE b[3];
    b[0] = 255; b[1] = what; b[2] = o;
    out(b, 3);
}
/** @brief The terminal's size, for a host that wants it. */
static void size(void)
{
    BYTE b[9];
    b[0] = 255; b[1] = 250; b[2] = O_NAWS; b[3] = 0; b[4] = (BYTE)cols; b[5] = 0; b[6] = (BYTE)t.height; b[7] = 255; b[8] = 240;
    if (cols == 255) return;            /* (would have to be said twice; nobody has that) */
    out(b, 9);
}
/** @brief WILL, WONT, DO or DONT. Answered only when something changes, so
 *         that two programs cannot go on for ever. */
static void negotiate(BYTE v, BYTE o)
{
    BOOL known = v == 253 || v == 254 ? o == O_TTYPE || o == O_NAWS || o == O_SGA : o == O_ECHO || o == O_SGA;
    BYTE *st = v == 253 || v == 254 ? we : they;
    BYTE yes = v == 253 || v == 254 ? 251 : 253;        /* WILL, or DO; the next one is the "no" */
    BOOL on = v == 251 || v == 253;
    if (v == 251 && o == 6 || v == 252 && o == 6) { synch = FALSE; return; }    /* (a timing mark) */
    if (!known) { if (on) option((BYTE)(yes + 1), o); return; }
    if (on == st[o]) return;
    st[o] = (BYTE)on;
    option(on ? yes : (BYTE)(yes + 1), o);
    if (on && o == O_NAWS) size();
}
/** @brief IAC SB ... IAC SE: which terminal are you? */
static void subnegotiation(void)
{
    char b[48];
    int n;
    if (nsub < 2 || sub[0] != O_TTYPE || sub[1] != 1) return;
    b[0] = (char)255; b[1] = (char)250; b[2] = O_TTYPE; b[3] = 0;
    lstrcpy(b + 4, now.term);
    n = 4 + lstrlen(now.term);
    b[n++] = (char)255; b[n++] = (char)240;
    out(b, n);
}
/** @brief Data came: the protocol's part taken out, the rest to the terminal. */
static void received(BYTE *b, int n)
{
    BYTE *d = b, *p = b;
    for (; n--; p++) {
        BYTE c = *p;
        switch (nstate) {
        case 0: if (c == 255) nstate = 1; else if (!synch) *d++ = c; break;
        case 1:                         /* behind IAC */
            nstate = 0;
            if (c == 255) { if (!synch) *d++ = c; }
            else if (c == 250) { nstate = 3; nsub = 0; }
            else if (c >= 251) { verb = c; nstate = 2; }
            else if (c == 242) synch = FALSE;
            else if (c == 246) { term_put(&t, b, (int)(d - b)); d = b; out("\r\n[Yes]\r\n", 9); }       /* are you there? */
            break;
        case 2: nstate = 0; negotiate(verb, c); break;
        case 3: if (c == 255) nstate = 4; else if (nsub < (int)sizeof sub) sub[nsub++] = c; break;
        case 4:
            if (c == 240) { nstate = 0; subnegotiation(); }
            else { nstate = 3; if (c == 255 && nsub < (int)sizeof sub) sub[nsub++] = c; }
            break;
        }
    }
    if (d > b) term_put(&t, b, (int)(d - b));
}

/* ---- connecting ---- */

static void title(void)
{
    char b[MAXHOST + 40];
    if (state == OFF) lstrcpy(b, "Telnet - (None)");
    else wsprintf(b, state == ON ? "Telnet - %s" : "Telnet - connecting to %s", (LPSTR)now.host);
    SetWindowText(wnd, b);
    EnableMenuItem(GetMenu(wnd), IDM_REMOTE, state == OFF ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(GetMenu(wnd), IDM_DISCONNECT, state == OFF ? MF_GRAYED : MF_ENABLED);
}
static void hangup(void)
{
    if (lookup) { s.cancel(lookup); lookup = 0; }
    if (sock != NOSOCK) { s.closesocket(sock); sock = NOSOCK; }
    state = OFF; nout = 0;
    title();
}
static void failed(int err)
{
    char b[MAXHOST + 100];
    LPCSTR why = err == 10061 ? "The computer refuses connections there." : err == 10060 ? "The computer does not answer." :
        err == 10051 || err == 10065 ? "There is no way to that network." : err >= 11001 && err <= 11004 ? "There is no computer of that name." :
        err == 10050 ? "The network is not working." : NULL;
    if (why) wsprintf(b, "%s\n\n%s", (LPSTR)now.host, why); else wsprintf(b, "%s\n\nWindows Sockets error %d.", (LPSTR)now.host, err);
    hangup();
    say(b, "Connect failed!");
}
static void reach(DWORD ip)
{
    ADDR a;
    int yes = 1, err;
    state = CONNECTING;
    sock = s.socket(2, 1, 0);
    if (sock == NOSOCK) { failed(s.lasterror()); return; }
    s.setsockopt(sock, 0xFFFF, 8, &yes, sizeof yes);            /* SO_KEEPALIVE */
    s.select(sock, wnd, WM_SOCKET, FD_READ | FD_WRITE | FD_OOB | FD_CONNECT | FD_CLOSE);
    _fmemset(&a, 0, sizeof a);
    a.family = 2; a.port = (WORD)(now.port << 8 | (WORD)now.port >> 8); a.ip = ip;
    if (s.connect(sock, &a, sizeof a) && (err = s.lasterror()) != WOULDBLOCK) failed(err);
}
/** @brief To the host in now. */
static void connect(void)
{
    DWORD ip;
    int i;
    hangup();
    memset(we, 0, sizeof we); memset(they, 0, sizeof they);
    nstate = 0; synch = FALSE;
    /* it is the first one in the list */
    for (i = 0; i < nlast && lstrcmpi(last[i].host, now.host); i++) ;
    if (i == nlast) { if (nlast < NLAST) nlast++; else i--; }
    for (; i; i--) last[i] = last[i - 1];
    last[0] = now;
    state = LOOKING;
    title();
    if ((ip = s.inet(now.host)) != 0xFFFFFFFF) { reach(ip); return; }
    lookup = s.hostbyname(wnd, WM_FOUND, now.host, found, sizeof found);
    if (!lookup) failed(s.lasterror());
}
/** @brief The hosts of late, in the Connect menu. */
static void hosts(HMENU m)
{
    char b[MAXHOST + 8], h[MAXHOST];
    int i, k, j;
    while (GetMenuItemCount(m) > 4) DeleteMenu(m, 4, MF_BYPOSITION);
    if (nlast) AppendMenu(m, MF_SEPARATOR, 0, NULL);
    for (i = 0; i < nlast; i++) {
        for (k = j = 0; last[i].host[k] && j < MAXHOST - 2; k++) { if (last[i].host[k] == '&') h[j++] = '&'; h[j++] = last[i].host[k]; }
        h[j] = 0;
        wsprintf(b, "&%d %s", i + 1, (LPSTR)h);
        AppendMenu(m, MF_STRING | (state == OFF ? 0 : MF_GRAYED), IDM_LAST + i, b);
    }
}
static int portof(char *p)
{
    WORD FAR *e;
    WORD v;
    if (*p >= '0' && *p <= '9') return (int)atol(p);
    e = s.servbyname(p, "tcp");
    if (!e) return 0;
    v = e[4];                           /* behind two far pointers */
    return (int)(v << 8 | v >> 8);
}
static void network(WORD event, int err)
{
    static BYTE b[2048];
    int n;
    switch (event) {
    case FD_CONNECT:
        if (err) { failed(err); return; }
        state = ON;
        t.vt52 = (debug & D_VT52) != 0;
        term_reset(&t); term_clear(&t);
        title();
        hide(); update(); show();
        break;
    case FD_READ:
        n = s.recv(sock, b, sizeof b, 0);
        if (n <= 0) return;
        hide();
        received(b, n);
        update();
        UpdateWindow(wnd);
        show();
        break;
    case FD_WRITE: flush(); break;
    case FD_OOB: n = s.recv(sock, b, 1, 1); if (n == 1 && b[0] != 242) synch = TRUE; break;
    case FD_CLOSE:
        if (state != ON) { failed(err ? err : 10061); return; }
        while ((n = s.recv(sock, b, sizeof b, 0)) > 0) { hide(); received(b, n); update(); }    /* (its last words) */
        hangup();
        show();
        if (!(prompts & 2)) say("Connection to host lost.", app);
        break;
    }
}

/* ---- clipboard ---- */

/** @brief A cell as text: lines drawn become + - and |. */
static char plain(const CELL __huge *c)
{
    BYTE k = c->ch;
    if (!(c->attr & A_GRAPH)) return (char)k;
    return k == 'x' ? '|' : k >= 'o' && k <= 's' ? '-' : k >= 'j' && k <= 'w' ? '+' : k == 'a' || k == 'h' ? '#' : k == 'f' ? (char)0xB0 :
        k == 'g' ? (char)0xB1 : k == '`' || k == '~' ? (char)0xB7 : k == 'y' ? '<' : k == 'z' ? '>' : ' ';
}
static void copy(void)
{
    long a = sel0 < sel1 ? sel0 : sel1, b = sel0 < sel1 ? sel1 : sel0;
    int r, c, from, to;
    HGLOBAL h;
    char __huge *p;
    if (a < 0 || a == b) return;
    h = GlobalAlloc(GMEM_MOVEABLE, b - a + 2 * ((b - a) / cols + 2) + 1);
    if (!h) { say("There is not enough memory for that.", app); return; }
    p = GlobalLock(h);
    for (r = (int)(a / cols); r <= (int)((b - 1) / cols); r++) {
        from = r == (int)(a / cols) ? (int)(a % cols) : 0;
        to = r == (int)((b - 1) / cols) ? (int)((b - 1) % cols) + 1 : cols;
        while (to > from && CELLP(&t, r, to - 1)->ch == ' ') to--;
        for (c = from; c < to; c++) *p++ = plain(CELLP(&t, r, c));
        if (r < (int)((b - 1) / cols)) { *p++ = '\r'; *p++ = '\n'; }
    }
    *p = 0;
    GlobalUnlock(h);
    if (OpenClipboard(wnd)) { EmptyClipboard(); SetClipboardData(CF_TEXT, h); CloseClipboard(); } else GlobalFree(h);
    sel0 = sel1 = -1;
    InvalidateRect(wnd, NULL, FALSE);
}
static HGLOBAL pasting;                 /* what is still to be sent */
static DWORD pasted;
/** @brief The next pieces, as the host takes them (a timer, too). */
static void pasteon(void)
{
    char __huge *p;
    char b[24];
    DWORD size;
    int n;
    if (!pasting) return;
    p = GlobalLock(pasting);
    size = GlobalSize(pasting);
    gathering = TRUE;
    while (state == ON && pasted < size && p[pasted]) {
        for (n = 0; n < 16 && pasted + n < size && p[pasted + n]; n++) b[n] = p[pasted + n];
        {
            char o[40];
            int i, k = 0;
            for (i = 0; i < n; i++) if (b[i] != '\n') { o[k++] = b[i]; if (b[i] == '\r') o[k++] = '\n'; }
            if (k > 30) { n /= 2; for (i = k = 0; i < n; i++) if (b[i] != '\n') { o[k++] = b[i]; if (b[i] == '\r') o[k++] = '\n'; } }
            if (!type(o, k)) { gathering = FALSE; GlobalUnlock(pasting); SetTimer(wnd, 2, 100, NULL); return; }
        }
        pasted += n;
    }
    gathering = FALSE;
    flush();
    GlobalUnlock(pasting); GlobalFree(pasting); pasting = 0;
    KillTimer(wnd, 2);
}
static void paste(void)
{
    HGLOBAL h, c;
    DWORD n;
    if (pasting || state != ON || !OpenClipboard(wnd)) return;
    if ((c = GetClipboardData(CF_TEXT)) != 0 && (n = GlobalSize(c)) != 0 && (h = GlobalAlloc(GMEM_MOVEABLE, n)) != 0) {
        char __huge *d = GlobalLock(h), __huge *q = GlobalLock(c);
        while (n--) *d++ = *q++;
        GlobalUnlock(h); GlobalUnlock(c);
        pasting = h; pasted = 0;
    }
    CloseClipboard();
    pasteon();
}

/* ---- the terminal's memory ---- */

/** @brief A terminal of so many lines; what it showed is kept. */
static BOOL terminal(int n)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (long)n * cols * sizeof(CELL));
    CELL __huge *c;
    TERM old = t;
    int r, k;
    if (!h) return FALSE;
    c = (CELL __huge *)GlobalLock(h);
    t.cells = c; t.lines = n; t.cols = cols; t.first = 0;
    t.height = n < SCREEN ? n : SCREEN;
    t.answer = answer;
    if (!old.cells) term_reset(&t);
    else if (t.height != old.height) { t.top = 0; t.bottom = t.height - 1; if (t.row > t.bottom) t.row = t.bottom; }
    for (r = 0; r < n; r++) for (k = 0; k < cols; k++) {
        CELL e;
        int from = old.lines - n + r;
        e.ch = ' '; e.attr = 0; e.fg = e.bg = NOCOLOUR;
        c[(long)r * cols + k] = old.cells && from >= 0 ? *CELLP(&old, from, k) : e;
    }
    if (cellmem) { GlobalUnlock(cellmem); GlobalFree(cellmem); }
    cellmem = h;
    lines = n;
    sel0 = sel1 = -1;
    return TRUE;
}

/* ---- dialogs ---- */

static void centre(HWND d)
{
    RECT r, p;
    int x, y;
    GetWindowRect(d, &r); GetWindowRect(wnd, &p);
    x = (p.left + p.right - (r.right - r.left)) / 2; y = (p.top + p.bottom - (r.bottom - r.top)) / 2;
    if (x > GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) x = GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left);
    if (y > GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) y = GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top);
    SetWindowPos(d, 0, x < 0 ? 0 : x, y < 0 ? 0 : y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}
BOOL FAR PASCAL __export ConnectProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    static const char *ports[] = { "telnet", "daytime", "echo", "qotd", "chargen" };
    static const char *terms[] = { "vt100", "ansi", "DEC-VT100", "xterm" }, *old[] = { "vt52", "DEC-VT52" };
    char b[MAXHOST];
    int i;
    switch (msg) {
    case WM_INITDIALOG:
        centre(d);
        SendDlgItemMessage(d, IDC_HOST, CB_LIMITTEXT, MAXHOST - 1, 0);
        SendDlgItemMessage(d, IDC_PORT, CB_LIMITTEXT, 31, 0);
        SendDlgItemMessage(d, IDC_TERM, CB_LIMITTEXT, 31, 0);
        for (i = 0; i < nlast; i++) SendDlgItemMessage(d, IDC_HOST, CB_ADDSTRING, 0, (LPARAM)(LPSTR)last[i].host);
        for (i = 0; i < 5; i++) SendDlgItemMessage(d, IDC_PORT, CB_ADDSTRING, 0, (LPARAM)(LPSTR)ports[i]);
        for (i = 0; i < (debug & D_VT52 ? 2 : 4); i++)
            SendDlgItemMessage(d, IDC_TERM, CB_ADDSTRING, 0, (LPARAM)(LPSTR)(debug & D_VT52 ? old : terms)[i]);
        SendDlgItemMessage(d, IDC_PORT, CB_SETCURSEL, 0, 0);
        SendDlgItemMessage(d, IDC_TERM, CB_SETCURSEL, 0, 0);
        if (nlast) {
            SendDlgItemMessage(d, IDC_HOST, CB_SETCURSEL, 0, 0);
            if (last[0].port != 23) { wsprintf(b, "%u", last[0].port); SetDlgItemText(d, IDC_PORT, b); }
        }
        return TRUE;
    case WM_COMMAND:
        if (wp == IDCANCEL) { EndDialog(d, 0); return TRUE; }
        if (wp == IDC_HOST && HIWORD(lp) == CBN_SELCHANGE) {    /* what belongs to that host */
            i = (int)SendDlgItemMessage(d, IDC_HOST, CB_GETCURSEL, 0, 0);
            if (i >= 0 && i < nlast) {
                if (last[i].port == 23) lstrcpy(b, "telnet"); else wsprintf(b, "%u", last[i].port);
                SetDlgItemText(d, IDC_PORT, b); SetDlgItemText(d, IDC_TERM, last[i].term);
            }
        }
        if (wp != IDOK) return FALSE;
        GetDlgItemText(d, IDC_HOST, now.host, sizeof now.host);
        for (i = lstrlen(now.host); i && now.host[i - 1] == ' '; ) now.host[--i] = 0;
        if (!now.host[0]) { MessageBox(d, "No host name specified.", "Connect", MB_OK | MB_ICONEXCLAMATION); SetFocus(GetDlgItem(d, IDC_HOST)); return TRUE; }
        GetDlgItemText(d, IDC_PORT, b, 32);
        now.port = *b ? portof(b) : 23;
        if (!now.port) { MessageBox(d, "There is no such port.", "Connect", MB_OK | MB_ICONEXCLAMATION); SetFocus(GetDlgItem(d, IDC_PORT)); return TRUE; }
        GetDlgItemText(d, IDC_TERM, now.term, sizeof now.term);
        EndDialog(d, 1);
        return TRUE;
    }
    return FALSE;
}
BOOL FAR PASCAL __export PrefsProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    static LOGFONT newlf;
    static DWORD newtext, newback, custom[16];
    CHOOSEFONT cf;
    CHOOSECOLOR cc;
    BOOL ok;
    int n;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        centre(d);
        newlf = lf; newtext = text; newback = back;
        CheckDlgButton(d, IDC_ECHO, (debug & D_ECHO) != 0);
        CheckDlgButton(d, IDC_BLINK, (cursor & C_BLINK) != 0);
        CheckDlgButton(d, IDC_BLOCK, !(cursor & C_UNDER));
        CheckDlgButton(d, IDC_ARROWS, (debug & D_ARROWS) != 0);
        CheckRadioButton(d, IDC_VT52, IDC_VT100, debug & D_VT52 ? IDC_VT52 : IDC_VT100);
        SendDlgItemMessage(d, IDC_LINES, EM_LIMITTEXT, 4, 0);
        SetDlgItemInt(d, IDC_LINES, lines, FALSE);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_FONT:
            _fmemset(&cf, 0, sizeof cf);
            cf.lStructSize = sizeof cf; cf.hwndOwner = d; cf.lpLogFont = &newlf; cf.rgbColors = newtext;
            cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_EFFECTS | CF_LIMITSIZE | CF_FIXEDPITCHONLY | CF_FORCEFONTEXIST;
            cf.nSizeMin = 6; cf.nSizeMax = 24;
            if (ChooseFont(&cf)) newtext = cf.rgbColors;
            return TRUE;
        case IDC_COLOUR:
            _fmemset(&cc, 0, sizeof cc);
            cc.lStructSize = sizeof cc; cc.hwndOwner = d; cc.rgbResult = newback; cc.lpCustColors = custom; cc.Flags = CC_RGBINIT;
            if (ChooseColor(&cc)) newback = cc.rgbResult;
            return TRUE;
        case IDC_HELP: WinHelp(wnd, "TELNET.HLP", HELP_CONTEXT, IDD_PREFS); return TRUE;
        case IDOK:
            n = GetDlgItemInt(d, IDC_LINES, &ok, FALSE);
            if (!ok || n < 16 || n > 9999) {
                MessageBox(d, "The number of lines must be from 16 to 9999.", "Display Lines", MB_OK | MB_ICONEXCLAMATION);
                SetFocus(GetDlgItem(d, IDC_LINES));
                return TRUE;
            }
            hide();
            if (n != lines && !terminal(n)) { MessageBox(d, "There is not enough memory for so many lines.", "Display Lines", MB_OK | MB_ICONEXCLAMATION); show(); return TRUE; }
            debug = debug & ~(D_ECHO | D_ARROWS | D_VT52) | (IsDlgButtonChecked(d, IDC_ECHO) ? D_ECHO : 0)
                | (IsDlgButtonChecked(d, IDC_ARROWS) ? D_ARROWS : 0) | (IsDlgButtonChecked(d, IDC_VT52) ? D_VT52 : 0);
            cursor = cursor & ~(C_UNDER | C_BLINK) | (IsDlgButtonChecked(d, IDC_BLOCK) ? 0 : C_UNDER) | (IsDlgButtonChecked(d, IDC_BLINK) ? C_BLINK : 0);
            t.vt52 = (debug & D_VT52) != 0;
            lf = newlf; text = newtext; back = newback;
            EndDialog(d, 1);
            return TRUE;
        case IDCANCEL: EndDialog(d, 0); return TRUE;
        }
    }
    return FALSE;
}
static int dialog(int id, BOOL (FAR PASCAL *proc)(HWND, UINT, WPARAM, LPARAM))
{
    FARPROC p = MakeProcInstance((FARPROC)proc, inst);
    int r = DialogBox(inst, MAKEINTRESOURCE(id), wnd, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}
static void blinking(void)
{
    KillTimer(wnd, 1);
    lit = TRUE;
    if (cursor & C_BLINK) SetTimer(wnd, 1, 400, NULL);
}
static void prefs(void)
{
    if (!dialog(IDD_PREFS, PrefsProc)) return;
    if (!setfont()) say("Couldn't create font.", app);
    SetClassWord(wnd, GCW_HBRBACKGROUND, (WORD)CreateSolidBrush(back));
    shown = FALSE;
    fit();
    InvalidateRect(wnd, NULL, TRUE);
    blinking();
}

/* ---- keys ---- */

/** @brief A key without a character. @return TRUE: it was one of the terminal's */
static BOOL key(WPARAM k)
{
    static const struct { BYTE key; char *seq; } others[] = { { VK_HOME, "\033[1~" }, { VK_INSERT, "\033[2~" }, { VK_END, "\033[4~" },
        { VK_PRIOR, "\033[5~" }, { VK_NEXT, "\033[6~" }, { VK_F5, "\033[15~" }, { VK_F6, "\033[17~" }, { VK_F7, "\033[18~" },
        { VK_F8, "\033[19~" }, { VK_F9, "\033[20~" }, { VK_F11, "\033[23~" }, { VK_F12, "\033[24~" }, { 0, 0 } };
    BOOL shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    char b[4];
    int n = 0, i;
    if (shift && k == VK_PRIOR) { SendMessage(wnd, WM_VSCROLL, SB_PAGEUP, 0); return TRUE; }
    if (shift && k == VK_NEXT) { SendMessage(wnd, WM_VSCROLL, SB_PAGEDOWN, 0); return TRUE; }
    if (ctrl && k == VK_INSERT) { copy(); return TRUE; }
    if (shift && k == VK_INSERT) { paste(); return TRUE; }
    if (k == VK_DELETE) return type("\177", 1), TRUE;
    if (debug & D_NOKEYS) return FALSE;
    b[n++] = 27;
    if (k >= VK_LEFT && k <= VK_DOWN) {
        if (!t.vt52) b[n++] = t.appkeys || debug & D_ARROWS ? 'O' : '[';
        b[n++] = "DACB"[k - VK_LEFT];
    } else if (k >= VK_F1 && k <= VK_F4) {
        if (!t.vt52) b[n++] = 'O';
        b[n++] = (char)('P' + k - VK_F1);
    } else {
        if (!t.vt52) for (i = 0; others[i].key; i++) if (others[i].key == k) { type(others[i].seq, lstrlen(others[i].seq)); return TRUE; }
        return FALSE;
    }
    type(b, n);
    return TRUE;
}

/* ---- the window ---- */

static long place(LPARAM lp)
{
    int x = (int)LOWORD(lp), y = (int)HIWORD(lp), r, c;
    r = (y < 0 ? -1 : y / ch) + top(); c = (x + cw / 2) / cw + left();
    if (r < 0) return 0;
    if (r >= t.lines) return (long)t.lines * cols;
    return (long)r * cols + (x < 0 ? 0 : c > cols ? cols : c);
}
static void help(int cmd, DWORD what)
{
    OFSTRUCT of;
    if (cmd != HELP_HELPONHELP && OpenFile("TELNET.HLP", &of, OF_EXIST) == HFILE_ERROR) { say("There is no help for Telnet here (TELNET.HLP).", app); return; }
    WinHelp(wnd, cmd == HELP_HELPONHELP ? (LPSTR)NULL : (LPSTR)"TELNET.HLP", cmd, what);
}
static void command(WPARAM id)
{
    switch (id) {
    case IDM_REMOTE: if (state == OFF && dialog(IDD_CONNECT, ConnectProc)) connect(); break;
    case IDM_DISCONNECT: hangup(); break;
    case IDM_EXIT: SendMessage(wnd, WM_CLOSE, 0, 0); break;
    case IDM_COPY: copy(); break;
    case IDM_PASTE: paste(); break;
    case IDM_ALL: sel0 = 0; sel1 = (long)t.lines * cols; InvalidateRect(wnd, NULL, FALSE); break;
    case IDM_PREFS: prefs(); break;
    case IDM_CONTENTS: help(HELP_INDEX, 0); break;
    case IDM_SEARCH: help(HELP_PARTIALKEY, (DWORD)(LPSTR)""); break;
    case IDM_HELPHELP: help(HELP_HELPONHELP, 0); break;
    case IDM_ABOUT: ShellAbout(wnd, app, "A terminal on other computers.", LoadIcon(inst, app)); break;
    default:
        if (id >= IDM_LAST && id < IDM_LAST + (WPARAM)nlast && state == OFF) { now = last[id - IDM_LAST]; connect(); }
    }
}
LRESULT FAR PASCAL __export WndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    int bar = msg == WM_VSCROLL ? SB_VERT : SB_HORZ, page, pos;
    RECT r;
    char c[2];
    long at;
    switch (msg) {
    case WM_START: connect(); return 0;
    case WM_FOUND:
        if (wp != (WPARAM)lookup || state != LOOKING) return 0;
        lookup = 0;
        if (HIWORD(lp)) failed(HIWORD(lp));
        else {
            /* struct hostent: name, aliases, type, length, list of addresses */
            DWORD FAR * FAR *l = *(DWORD FAR * FAR * FAR *)(found + 12);
            if (l && l[0]) reach(*l[0]); else failed(11004);
        }
        return 0;
    case WM_SOCKET: if ((SOCK)wp == sock && sock != NOSOCK) network(LOWORD(lp), HIWORD(lp)); return 0;
    case WM_COMMAND: command(wp); return 0;
    case WM_INITMENUPOPUP:
        if (HIWORD(lp)) break;
        if (LOWORD(lp) == 0) hosts((HMENU)wp);
        EnableMenuItem((HMENU)wp, IDM_COPY, sel0 != sel1 ? MF_ENABLED : MF_GRAYED);
        EnableMenuItem((HMENU)wp, IDM_PASTE, state == ON && !pasting && IsClipboardFormatAvailable(CF_TEXT) ? MF_ENABLED : MF_GRAYED);
        return 0;
    case WM_KEYDOWN: if (key(wp)) return 0; break;
    case WM_CHAR:
        c[0] = (char)wp; c[1] = '\n';
        if (wp == 3 && GetKeyState(VK_CANCEL) < 0) c[0] = 127;  /* Ctrl+Break */
        type(c, wp == '\r' ? 2 : 1);
        moveto(SB_VERT, 32767);
        return 0;
    case WM_LBUTTONDOWN:
        SetCapture(w);
        selecting = TRUE;
        if (sel0 != sel1) InvalidateRect(w, NULL, FALSE);
        sel0 = sel1 = place(lp);
        return 0;
    case WM_MOUSEMOVE: case WM_LBUTTONUP:
        if (!selecting) return 0;
        at = place(lp);
        if (at != sel1) {
            int a = (int)((at < sel1 ? at : sel1) / cols), b = (int)((at < sel1 ? sel1 : at) / cols);
            hide();
            sel1 = at;
            GetClientRect(w, &r);
            r.top = (a - top()) * ch; r.bottom = (b - top() + 1) * ch;
            InvalidateRect(w, &r, FALSE); UpdateWindow(w);
            show();
        }
        if ((int)HIWORD(lp) < 0) moveto(SB_VERT, top() - 1);
        GetClientRect(w, &r);
        if ((int)HIWORD(lp) > r.bottom) moveto(SB_VERT, top() + 1);
        if (msg == WM_LBUTTONUP) { selecting = FALSE; ReleaseCapture(); }
        return 0;
    case WM_VSCROLL: case WM_HSCROLL:
        GetClientRect(w, &r);
        page = bar == SB_VERT ? r.bottom / ch : r.right / cw; pos = GetScrollPos(w, bar);
        switch (wp) {
        case SB_LINEUP: pos--; break;
        case SB_LINEDOWN: pos++; break;
        case SB_PAGEUP: pos -= page > 1 ? page - 1 : 1; break;
        case SB_PAGEDOWN: pos += page > 1 ? page - 1 : 1; break;
        case SB_THUMBPOSITION: case SB_THUMBTRACK: pos = LOWORD(lp); break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = 32767; break;
        }
        moveto(bar, pos);
        return 0;
    case WM_SIZE: if (wp != SIZEICONIC && ch) { shown = FALSE; bars(FALSE); InvalidateRect(w, NULL, FALSE); } return 0;
    case WM_GETMINMAXINFO: break;
    case WM_SETFOCUS: focus = TRUE; show(); return 0;
    case WM_KILLFOCUS: focus = FALSE; if (cursor & C_BLINK) hide(); return 0;
    case WM_TIMER:
        if (wp == 2) { pasteon(); return 0; }
        if (!focus) return 0;
        lit = !lit;
        if (lit) show(); else hide();
        return 0;
    case WM_PAINT: if (t.cells) { paint(); return 0; } break;
    case WM_DESTROY:
        hangup();
        store();
        WinHelp(w, "TELNET.HLP", HELP_QUIT, 0);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/** @brief Windows Sockets. @return FALSE, and said so: it is not there */
static BOOL sockets(void)
{
    static char data[400];
    UINT old = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    int i;
    ws = LoadLibrary("WINSOCK.DLL");
    SetErrorMode(old);
    if (ws < HINSTANCE_ERROR) { ws = 0; say("Windows Sockets (WINSOCK.DLL) is not there. Telnet needs TCP/IP.", app); return FALSE; }
    for (i = 0; i < (int)(sizeof ordinals / sizeof ordinals[0]); i++)
        if (!(((FARPROC *)&s)[i] = GetProcAddress(ws, MAKEINTRESOURCE(ordinals[i])))) { say("This WINSOCK.DLL cannot be used.", app); return FALSE; }
    if (s.startup(0x101, data)) { say("The network is not working (WSOCK.386).", app); return FALSE; }
    return TRUE;
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int how)
{
    WNDCLASS c;
    MSG m;
    char port[32];
    int i, x, y;
    inst = hi;
    load();
    /* TELNET [host [port]] */
    while (*cmd == ' ') cmd++;
    for (i = 0; *cmd && *cmd != ' ' && i < MAXHOST - 1; ) now.host[i++] = *cmd++;
    now.host[i] = 0;
    while (*cmd && *cmd != ' ') cmd++;
    while (*cmd == ' ') cmd++;
    for (i = 0; *cmd && *cmd != ' ' && i < (int)sizeof port - 1; ) port[i++] = *cmd++;
    port[i] = 0;
    if ((now.host[0] == '-' || now.host[0] == '/') && now.host[1] == '?') {
        MessageBox(NULL, "TELNET [computer [port]]\n\ncomputer\tits name or IP address\nport\ta number, or a service's name (telnet)", app, MB_OK);
        return 0;
    }
    if (!prev) {
        _fmemset(&c, 0, sizeof c);
        c.style = CS_HREDRAW | CS_VREDRAW; c.lpfnWndProc = WndProc; c.hInstance = hi;
        c.hIcon = LoadIcon(hi, app); c.hCursor = LoadCursor(NULL, IDC_IBEAM);
        c.hbrBackground = CreateSolidBrush(back); c.lpszMenuName = "TelnetMenu"; c.lpszClassName = "TelnetWClass";
        if (!RegisterClass(&c)) return 1;
    }
    x = (int)get("WinPosLeft", CW_USEDEFAULT); y = (int)get("WinPosTop", CW_USEDEFAULT);
    if (x != CW_USEDEFAULT && (x < 0 || x > GetSystemMetrics(SM_CXSCREEN) - 50 || y < 0 || y > GetSystemMetrics(SM_CYSCREEN) - 50)) x = y = 0;
    wnd = CreateWindow("TelnetWClass", "Telnet - (None)", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME | WS_VSCROLL | WS_HSCROLL,
        x, x == CW_USEDEFAULT ? CW_USEDEFAULT : y, 640, 400, NULL, NULL, hi, NULL);
    if (!wnd) return 1;
    if (!setfont()) { lstrcpy(lf.lfFaceName, "Fixedsys"); lf.lfHeight = 0; setfont(); }
    if (!terminal(lines) && !terminal(SCREEN)) { say("There is not enough memory for Telnet.", app); return 1; }
    t.vt52 = (debug & D_VT52) != 0;
    fit();
    ShowWindow(wnd, how);
    UpdateWindow(wnd);
    title();
    if (!sockets()) { DestroyWindow(wnd); if (ws) FreeLibrary(ws); return 1; }
    blinking();
    if (now.host[0]) {
        now.port = port[0] ? portof(port) : 23;
        if (!now.port) { say("There is no such port.", "Connect"); now.port = 23; }
        else { lstrcpy(now.term, debug & D_VT52 ? "vt52" : "vt100"); PostMessage(wnd, WM_START, 0, 0); }
    }
    while (GetMessage(&m, NULL, 0, 0)) { TranslateMessage(&m); DispatchMessage(&m); }
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    if (cellmem) { GlobalUnlock(cellmem); GlobalFree(cellmem); }
    s.cleanup();
    FreeLibrary(ws);
    return m.wParam;
}
