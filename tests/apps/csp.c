/**
 * @file csp.c
 * @brief CSP.EXE, a test program: a DDE client by a script, with plain messages, for the
 * ClipBook Server (CLIPSRV.EXE, Microsoft's and w16's; tests/clipsrv.sh).
 *
 * Reads C:\CSP.TXT, one call a line, and writes C:\CSP.LOG, each line with
 * its result. At the end Windows ends.
 *   run PROGRAM             WinExec
 *   conn N SERVICE TOPIC    a conversation, N a digit ("-": an empty topic)
 *   try N SECS SERVICE TOPIC   the same, again and again so long until it is
 *                           there (another computer's: tests/smb/lanclip.sh)
 *   req N ITEM FORMAT       WM_DDE_REQUEST (_ in ITEM is a blank): the
 *                           data, text as text
 *   exec N STRING           WM_DDE_EXECUTE (the rest of the line)
 *   poke N ITEM TEXT        WM_DDE_POKE
 *   adv N ITEM FORMAT       WM_DDE_ADVISE; what comes is logged
 *   disc N
 *   text STRING, link FORMAT, bitmap, wmf, empty   what the clipboard gets
 *   fmt FORMAT STRING       one more format, a string
 *   clip                    what it has, and whose window owns it
 *   shares                  SYSTEM.INI [ClipShares]
 *   files                   C:\WINDOWS\CBK*.CLP: size and first bytes
 *   file NAME, del NAME     one file likewise; deleted
 *   ini SECTION KEY VALUE   in SYSTEM.INI ("-": deleted)
 *   wnd CLASS               is there such a window, its title, shown or not
 *   close CLASS             WM_CLOSE to it
 *   query CLASS             WM_QUERYENDSESSION
 *   raw                     be a server: what a client asks is logged; the
 *                           service is the first answer's item
 *   answer ITEM TEXT        what it gets then (~ a tab, ^ LF, ` CR)
 *   menu CLASS, cmd CLASS ID, active, type ID TEXT, press ID
 *                           another program's menu (CLASS "-": the window
 *                           in front); a command to it; the
 *                           window in front and its controls; text for one
 *                           of those; a button of it
 *   radio ID FIRST LAST    a radio button of the window in front
 *   pick ID N               line N of a list or a combo box of the window in front
 *   key CLASS CHILD VK [N]  a key to a window below it (a list: line N chosen first)
 *   sleep MS
 */
#include <windows.h>
#include <string.h>

static HFILE lf;
static char script[16000], b[6000], w[6][200], rest[300];
static int nw;
static char ans[8][2][200];     /* what "answer" gave: an item, its text */
static int nans;
static HINSTANCE me;

/** @brief Log a string. @param s it */
static void out(LPCSTR s) { _lwrite(lf, s, lstrlen(s)); }

/** @brief Keep what is logged so far, whatever comes. */
static void flush(void)
{
    _lclose(lf);
    lf = _lopen("C:\\CSP.LOG", OF_WRITE);
    _llseek(lf, 0, 2);
}

/** @brief Log data: text to its end, the rest as hex. */
static void show(const BYTE FAR *p, DWORD n, UINT fmt)
{
    DWORD i;
    static char t[40];
    wsprintf(t, "%lu bytes:", n);
    out(t);
    for (i = 0; i < n && i < 300; i++) {
        BYTE c = p[i];
        if (fmt == CF_TEXT) {
            if (!c) { out("|"); if (i + 1 >= n) break; continue; }
            if (c == 9) lstrcpy(t, "<tab>");
            else if (c == 13) lstrcpy(t, "<cr>");
            else if (c == 10) lstrcpy(t, "<lf>");
            else { t[0] = c; t[1] = 0; }
        } else wsprintf(t, " %02x", c);
        out(t);
    }
}

/** @brief A format's number by its name or a decimal number. */
static UINT format(const char *s)
{
    UINT v = 0;
    const char *p = s;
    while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0';
    if (!*p) return v;
    return RegisterClipboardFormat(s);
}

/** @brief Run the message loop for a time. @param ms how long */
static void pump(DWORD ms)
{
    DWORD t = GetTickCount();
    MSG m;
    do {
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        Yield();
    } while (GetTickCount() - t < ms);
}

/** @brief The first window of a class below another. @param c the class @return it, 0 */
static HWND below(HWND h, LPCSTR c)
{
    HWND k, r;
    char t[40];
    for (k = GetWindow(h, GW_CHILD); k; k = GetWindow(k, GW_HWNDNEXT)) {
        GetClassName(k, t, sizeof t);
        if (!lstrcmpi(t, c)) return k;
        if ((r = below(k, c)) != 0) return r;
    }
    return 0;
}

/** @brief The window in front. @return it */
static HWND front(void)
{
    HWND h = GetWindow(GetDesktopWindow(), GW_CHILD);
    while (h && !IsWindowVisible(h)) h = GetWindow(h, GW_HWNDNEXT);
    return h;
}

/** @brief The part of a server ("raw"): what a client asks is logged,
 *         requests answered with what "answer" gave for the item. */
LRESULT CALLBACK _export RawProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static char sv[60], tp[60];
    int k;
    if (m == 0x3E0) {                   /* WM_DDE_INITIATE */
        sv[0] = tp[0] = 0;
        if (LOWORD(lp)) GlobalGetAtomName(LOWORD(lp), sv, 60);
        if (HIWORD(lp)) GlobalGetAtomName(HIWORD(lp), tp, 60);
        if (lstrcmpi(sv, ans[0][0])) return 0;
        out("  {initiate "); out(sv); out("|"); out(tp); out("}\r\n"); flush();
        SendMessage((HWND)wp, 0x3E4, (WPARAM)h, MAKELPARAM(GlobalAddAtom(sv), GlobalAddAtom(tp)));
        return 0;
    }
    if (m == 0x3E6 || m == 0x3E2) {     /* WM_DDE_REQUEST, WM_DDE_ADVISE */
        GlobalGetAtomName(HIWORD(lp), tp, 60);
        out(m == 0x3E6 ? "  {request " : "  {advise "); out(tp); out("}\r\n"); flush();
        if (m == 0x3E2) { PostMessage((HWND)wp, 0x3E4, (WPARAM)h, MAKELPARAM(0x8000, HIWORD(lp))); return 0; }
        for (k = 1; k < nans; k++) if (!lstrcmpi(ans[k][0], tp)) {
            HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, 5 + lstrlen(ans[k][1]));
            WORD FAR *q = (WORD FAR *)GlobalLock(g);
            q[0] = 0x3000; q[1] = CF_TEXT;      /* fRelease, fRequested */
            lstrcpy((LPSTR)(q + 2), ans[k][1]);
            GlobalUnlock(g);
            PostMessage((HWND)wp, 0x3E5, (WPARAM)h, MAKELPARAM(g, HIWORD(lp)));
            return 0;
        }
        PostMessage((HWND)wp, 0x3E4, (WPARAM)h, MAKELPARAM(0, HIWORD(lp)));
        return 0;
    }
    if (m == 0x3E8) {                   /* WM_DDE_EXECUTE */
        LPSTR p = (LPSTR)GlobalLock((HGLOBAL)HIWORD(lp));
        out("  {execute "); if (p) out(p); out("}\r\n"); flush();
        GlobalUnlock((HGLOBAL)HIWORD(lp));
        PostMessage((HWND)wp, 0x3E4, (WPARAM)h, MAKELPARAM(0x8000, HIWORD(lp)));
        return 0;
    }
    if (m == 0x3E1) { out("  {terminate}\r\n"); PostMessage((HWND)wp, 0x3E1, (WPARAM)h, 0); return 0; }
    return DefWindowProc(h, m, wp, lp);
}

/** a conversation of ours, the client: its window's number is its place */
static struct { HWND me, server; int got; WPARAM wp; LPARAM lp; } cv[10];

/** @brief A client conversation's window. What comes is kept for the one
 *         who waits; advise data is logged. */
LRESULT CALLBACK _export CliProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int i;
    for (i = 0; i < 10 && cv[i].me != h; i++) ;
    if (i == 10 || m < 0x3E0 || m > 0x3E8) return DefWindowProc(h, m, wp, lp);
    if (m == 0x3E4 && !cv[i].server) {  /* the answer to WM_DDE_INITIATE */
        cv[i].server = (HWND)wp;
        GlobalDeleteAtom(LOWORD(lp)); GlobalDeleteAtom(HIWORD(lp));
    } else if (m == 0x3E1) {
        if (cv[i].server) { out("  [ended]\r\n"); PostMessage(cv[i].server, 0x3E1, (WPARAM)h, 0); }
        cv[i].server = 0;
    } else if (m == 0x3E5 && LOWORD(lp) && !(*(WORD FAR *)GlobalLock((HGLOBAL)LOWORD(lp)) & 0x1000)) {
        /* not asked for: advise */
        WORD FAR *q = (WORD FAR *)GlobalLock((HGLOBAL)LOWORD(lp));
        GlobalGetAtomName(HIWORD(lp), b, 60);
        out("  [advise "); out(b); out(": ");
        show((LPBYTE)(q + 2), GlobalSize((HGLOBAL)LOWORD(lp)) - 4, q[1]); out("]\r\n");
        if (q[0] & 0x8000) PostMessage((HWND)wp, 0x3E4, (WPARAM)h, MAKELPARAM(0x8000, HIWORD(lp)));
        else GlobalDeleteAtom(HIWORD(lp));
        if (q[0] & 0x2000) GlobalFree((HGLOBAL)LOWORD(lp));
    } else { cv[i].got = m; cv[i].wp = wp; cv[i].lp = lp; }
    return 0;
}

/** @brief Wait for the server's answer. @param n the conversation @return the message, 0 */
static int answer(int n)
{
    DWORD t = GetTickCount();
    MSG m;
    while (!cv[n].got && GetTickCount() - t < 8000) {
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        Yield();
    }
    return cv[n].got;
}

/** @brief Post a message with an item and log the server's answer.
 *  @param m the message @param g its block or format */
static void ask(int n, UINT m, UINT g, const char *item)
{
    ATOM a;
    char it[100], *u;
    lstrcpy(it, item ? item : "");
    for (u = it; *u; u++) if (*u == '_') *u = ' ';
    a = item ? GlobalAddAtom(it) : 0;
    if (!cv[n].server) { out("no conversation"); return; }
    cv[n].got = 0;
    PostMessage(cv[n].server, m, (WPARAM)cv[n].me, MAKELPARAM(m == 0x3E8 ? 0 : g, m == 0x3E8 ? g : a));
    switch (answer(n)) {
    case 0: out("no answer"); break;
    case 0x3E4: { char t[30]; wsprintf(t, "ack %04x", LOWORD(cv[n].lp)); out(t); break; }
    case 0x3E5: {
        WORD FAR *q = (WORD FAR *)GlobalLock((HGLOBAL)LOWORD(cv[n].lp));
        show((LPBYTE)(q + 2), GlobalSize((HGLOBAL)LOWORD(cv[n].lp)) - 4, q[1]);
        GlobalUnlock((HGLOBAL)LOWORD(cv[n].lp));
        if (q[0] & 0x2000) GlobalFree((HGLOBAL)LOWORD(cv[n].lp)); }
    }
}

/** @brief A menu's items, its popups' too. */
static void menu(HMENU h, int in)
{
    int i, n = GetMenuItemCount(h);
    char s[80], t[100];
    for (i = 0; i < n; i++) {
        HMENU sub = GetSubMenu(h, i);
        GetMenuString(h, i, s, sizeof s, MF_BYPOSITION);
        wsprintf(t, "\r\n  %d %u %s", in, sub ? 0 : GetMenuItemID(h, i), (LPSTR)s);
        out(t);
        if (sub) menu(sub, in + 1);
    }
}

/** @brief A file: its size and first bytes. */
static void file(const char *n)
{
    HFILE f = _lopen(n, OF_READ);
    int k;
    char t[60];
    if (f == HFILE_ERROR) { out("none"); return; }
    wsprintf(t, "%ld ", _llseek(f, 0, 2));
    out(t);
    _llseek(f, 0, 0);
    k = _lread(f, b, 300);
    show((LPBYTE)b, k, 0);
    _lclose(f);
}

/** @brief One line. */
static void step(void)
{
    char *c = w[0], t[300];
    int n = w[1][0] - '0', i;
#define IS(s) (!lstrcmp(c, s))
    if (n < 0 || n > 9) n = 0;
    if (IS("run")) { wsprintf(t, "%u", WinExec(rest, SW_SHOW) > 31); out(t); pump(1500); }
    else if (IS("conn") || IS("try")) {
        int more = IS("try");           /* (its words are one further) */
        DWORD secs = more ? format(w[2]) : 0, began = GetTickCount();
        ATOM a1 = GlobalAddAtom(w[2 + more]), a2;
        char *q = rest;                 /* (a topic may have blanks) */
        for (i = 0; i < 2 + more; i++) { while (*q && *q != ' ') q++; while (*q == ' ') q++; }
        a2 = lstrcmp(q, "-") ? GlobalAddAtom(q) : 0;
        if (cv[n].me) DestroyWindow(cv[n].me);
        cv[n].server = 0;
        cv[n].me = CreateWindow("CspConv", "", WS_OVERLAPPED, 0, 0, 1, 1, 0, 0, me, NULL);
        for (;;) {
            SendMessage((HWND)-1, 0x3E0, (WPARAM)cv[n].me, MAKELPARAM(a1, a2));
            if (cv[n].server || GetTickCount() - began >= secs * 1000) break;
            pump(3000);
        }
        GlobalDeleteAtom(a1); if (a2) GlobalDeleteAtom(a2);
        out(cv[n].server ? "ok" : "none");
    } else if (IS("req")) ask(n, 0x3E6, format(w[3]), w[2]);
    else if (IS("adv") || IS("poke")) {
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, 5 + lstrlen(w[3]));
        WORD FAR *q = (WORD FAR *)GlobalLock(g);
        q[0] = IS("poke") ? 0x2000 : 0; q[1] = IS("poke") ? CF_TEXT : format(w[3]);
        if (IS("poke")) lstrcpy((LPSTR)(q + 2), w[3]);
        GlobalUnlock(g);
        ask(n, IS("poke") ? 0x3E7 : 0x3E2, (UINT)g, w[2]);
    } else if (IS("exec")) {
        char *q = rest;
        HGLOBAL g;
        while (*q && *q != ' ') q++;
        while (*q == ' ') q++;
        g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, lstrlen(q) + 1);
        lstrcpy(GlobalLock(g), q); GlobalUnlock(g);
        ask(n, 0x3E8, (UINT)g, NULL);
        GlobalFree(g);
        pump(300);
    } else if (IS("disc")) { PostMessage(cv[n].server, 0x3E1, (WPARAM)cv[n].me, 0); pump(300); }
    else if (IS("text") || IS("link") || IS("bitmap") || IS("wmf") || IS("empty")) {
        HGLOBAL g;
        OpenClipboard(0);
        EmptyClipboard();
        if (IS("text")) {
            g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, lstrlen(rest) + 1);
            lstrcpy(GlobalLock(g), rest); GlobalUnlock(g);
            SetClipboardData(CF_TEXT, g);
        } else if (IS("link")) {
            static char lk[] = "WinWord\0C:\\A\\B.DOC\0ITEM\0";
            g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof lk);
            _fmemcpy(GlobalLock(g), lk, sizeof lk); GlobalUnlock(g);
            SetClipboardData(RegisterClipboardFormat(rest), g);
        } else if (IS("bitmap")) {
            HDC dc = GetDC(0), mdc = CreateCompatibleDC(dc);
            HBITMAP bm = CreateCompatibleBitmap(dc, 40, 30), o = SelectObject(mdc, bm);
            PatBlt(mdc, 0, 0, 40, 30, WHITENESS); PatBlt(mdc, 5, 5, 20, 10, BLACKNESS);
            SelectObject(mdc, o); DeleteDC(mdc); ReleaseDC(0, dc);
            SetClipboardData(CF_BITMAP, bm);
        } else if (IS("wmf")) {
            HDC dc = CreateMetaFile(NULL);
            METAFILEPICT FAR *mp;
            Rectangle(dc, 0, 0, 100, 100);
            g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(METAFILEPICT));
            mp = (METAFILEPICT FAR *)GlobalLock(g);
            mp->mm = MM_ANISOTROPIC; mp->xExt = mp->yExt = 1000; mp->hMF = CloseMetaFile(dc);
            GlobalUnlock(g);
            SetClipboardData(CF_METAFILEPICT, g);
        }
        CloseClipboard();
        out("ok");
    } else if (IS("fmt")) {             /* as text, added to what is there */
        char *q = rest;
        HGLOBAL g;
        while (*q && *q != ' ') q++;
        while (*q == ' ') q++;
        g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, lstrlen(q) + 1);
        lstrcpy(GlobalLock(g), q); GlobalUnlock(g);
        OpenClipboard(0);
        out(SetClipboardData(format(w[1]), g) ? "ok" : "no");
        CloseClipboard();
    } else if (IS("clip")) {
        UINT f = 0;
        HWND o = GetClipboardOwner();
        t[0] = 0; if (o) GetClassName(o, t, 40);
        out("owner "); out(o ? t : "none");
        OpenClipboard(0);
        while ((f = EnumClipboardFormats(f)) != 0) {
            HGLOBAL g;
            if (f >= 0xC000) GetClipboardFormatName(f, t, 60); else wsprintf(t, "%u", f);
            out("\r\n  "); out(t); out(": ");
            g = GetClipboardData(f);
            if (!g) out("no data");
            else if (f == CF_BITMAP) { BITMAP bm; GetObject(g, sizeof bm, &bm); wsprintf(t, "%dx%d", bm.bmWidth, bm.bmHeight); out(t); }
            else if (f == CF_PALETTE || f == CF_DSPBITMAP) out("a handle");
            else if (f == CF_METAFILEPICT) { LPMETAFILEPICT mp = (LPMETAFILEPICT)GlobalLock(g); wsprintf(t, "%d %d %d", mp->mm, mp->xExt, mp->yExt); out(t); GlobalUnlock(g); }
            else { show(GlobalLock(g), GlobalSize(g), f == CF_OEMTEXT ? CF_TEXT : f); GlobalUnlock(g); }
        }
        CloseClipboard();
    } else if (IS("shares")) {
        char *p;
        GetPrivateProfileString("ClipShares", NULL, "", b, sizeof b, "SYSTEM.INI");
        for (p = b; *p; p += lstrlen(p) + 1) {
            GetPrivateProfileString("ClipShares", p, "", t, sizeof t, "SYSTEM.INI");
            out("\r\n  "); out(p); out("="); out(t);
        }
    } else if (IS("files")) {
        int k;
        OFSTRUCT of;
        for (k = 0; k < 40; k++) {
            wsprintf(t, "C:\\WINDOWS\\CBK%04d.CLP", k);
            if (OpenFile(t, &of, OF_EXIST) == HFILE_ERROR) continue;
            out("\r\n  "); out(t + 11); out(" "); file(t);
        }
    } else if (IS("file")) file(rest);
    else if (IS("del")) { OFSTRUCT of; wsprintf(t, "%d", OpenFile(rest, &of, OF_DELETE) != HFILE_ERROR); out(t); }
    else if (IS("ini")) WritePrivateProfileString(w[1], w[2], lstrcmp(w[3], "-") ? w[3] : NULL, "SYSTEM.INI");
    else if (IS("wnd")) {
        HWND h = FindWindow(rest, NULL);
        char s[60];
        if (!h) out("none");
        else { RECT r; GetWindowText(h, s, 60); GetWindowRect(h, &r); wsprintf(t, "\"%s\" %s %dx%d", (LPSTR)s, (LPSTR)(IsWindowVisible(h) ? "shown" : "hidden"), r.right - r.left, r.bottom - r.top); out(t); }
    } else if (IS("close")) { HWND h = FindWindow(rest, NULL); if (h) SendMessage(h, WM_CLOSE, 0, 0); pump(500); }
    else if (IS("query")) { HWND h = FindWindow(rest, NULL); wsprintf(t, "%ld", h ? SendMessage(h, WM_QUERYENDSESSION, 0, 0) : -1L); out(t); }
    else if (IS("raw")) {
        WNDCLASS wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = RawProc; wc.hInstance = me; wc.lpszClassName = "CspRaw";
        RegisterClass(&wc);
        out(CreateWindow("CspRaw", "", WS_OVERLAPPED, 0, 0, 1, 1, 0, 0, me, NULL) ? "ok" : "no window");
    } else if (IS("answer")) {
        char *q = rest, *o = ans[nans][1];
        lstrcpy(ans[nans][0], w[1]);
        while (*q && *q != ' ') q++;
        while (*q == ' ') q++;
        for (; *q; q++) *o++ = *q == '~' ? '\t' : *q == '^' ? '\n' : *q == '`' ? '\r' : *q;
        *o = 0; nans++;
    } else if (IS("menu")) { HWND h = lstrcmp(rest, "-") ? FindWindow(rest, NULL) : front(); if (h) menu(GetMenu(h), 0); }
    else if (IS("cmd")) { HWND h = lstrcmp(w[1], "-") ? FindWindow(w[1], NULL) : front(); PostMessage(h, WM_COMMAND, format(w[2]), 0); pump(1500); }
    else if (IS("active")) {
        HWND h = GetActiveWindow(), k;
        HWND f = GetFocus();
        if (!h || h == 0) h = GetWindow(GetDesktopWindow(), GW_CHILD);
        while (h && !IsWindowVisible(h)) h = GetWindow(h, GW_HWNDNEXT);
        GetClassName(h, b, 40); out(b); GetWindowText(h, b, 80); out(" \""); out(b); out("\"");
        f = f;
        for (k = GetWindow(h, GW_CHILD); k; k = GetWindow(k, GW_HWNDNEXT)) {
            GetClassName(k, b, 40); wsprintf(t, "\r\n  %u %s ", GetWindowWord(k, GWW_ID), (LPSTR)b); out(t);
            b[0] = 0; SendMessage(k, WM_GETTEXT, 100, (LPARAM)(LPSTR)b); out(b);
            {   RECT r; POINT o; int q, c2;
                GetWindowRect(k, &r); o.x = r.left; o.y = r.top; ScreenToClient(h, &o);
                wsprintf(t, " @%d,%d %dx%d%s", o.x, o.y, r.right - r.left, r.bottom - r.top,
                         (LPSTR)(!IsWindowVisible(k) ? " hidden" : !IsWindowEnabled(k) ? " gray" : "")); out(t);
                GetClassName(k, b, 40);
                c2 = !lstrcmpi(b, "ListBox") ? LB_GETCOUNT : !lstrcmpi(b, "ComboBox") ? CB_GETCOUNT : 0;
                if (c2) for (q = 0; q < (int)SendMessage(k, c2, 0, 0) && q < 40; q++) {
                    b[0] = 0; SendMessage(k, c2 == LB_GETCOUNT ? LB_GETTEXT : CB_GETLBTEXT, q, (LPARAM)(LPSTR)b);
                    b[90] = 0; out("\r\n      - "); out(b); } }
        }
    } else if (IS("type") || IS("press") || IS("dump")) {
        HWND h = GetWindow(GetDesktopWindow(), GW_CHILD);
        while (h && !IsWindowVisible(h)) h = GetWindow(h, GW_HWNDNEXT);
        if (IS("press")) { PostMessage(h, WM_COMMAND, format(w[1]), MAKELPARAM(GetDlgItem(h, format(w[1])), BN_CLICKED)); pump(1500); }
        else { char *p = rest; HWND e = GetDlgItem(h, format(w[1])); while (*p && *p != ' ') p++; while (*p == ' ') p++; SendMessage(e, WM_SETTEXT, 0, (LPARAM)(LPSTR)p); }
    } else if (IS("key")) {
        HWND h = FindWindow(w[1], NULL), k = h ? below(h, w[2]) : 0;
        if (!k) out("no such window");
        else {
            if (lstrcmp(w[4], "")) {
                SendMessage(k, LB_SETCURSEL, format(w[4]), 0);
                PostMessage(GetParent(k), WM_COMMAND, GetWindowWord(k, GWW_ID), MAKELPARAM(k, LBN_SELCHANGE));
            }
            PostMessage(k, WM_KEYDOWN, format(w[3]), 1); PostMessage(k, WM_KEYUP, format(w[3]), 0xC0000001ul);
            pump(1500);
        }
    } else if (IS("radio")) {
        CheckRadioButton(front(), format(w[2]), format(w[3]), format(w[1]));
    } else if (IS("pick")) {            /* a line of a list or a combo box */
        HWND k = GetDlgItem(front(), format(w[1]));
        GetClassName(k, b, 40);
        if (!lstrcmpi(b, "ComboBox")) {
            SendMessage(k, CB_SETCURSEL, format(w[2]), 0);
            PostMessage(front(), WM_COMMAND, format(w[1]), MAKELPARAM(k, CBN_SELENDOK));
        } else if (GetWindowLong(k, GWL_STYLE) & (LBS_MULTIPLESEL | LBS_EXTENDEDSEL)) SendMessage(k, LB_SETSEL, TRUE, MAKELPARAM(format(w[2]), 0));
        else SendMessage(k, LB_SETCURSEL, format(w[2]), 0);
        pump(800);
    } else if (IS("sleep")) { long v = 0; char *p = rest; while (*p >= '0') v = v * 10 + *p++ - '0'; pump(v); }
    else out("?");
    i = 0; i = i;
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int sc)
{
    HFILE f;
    char *p = script;
    int n = 0;
    prev = prev; cmd = cmd; sc = sc;
    me = hi;
    if ((f = _lopen("C:\\CSP.LOG", OF_READ)) != HFILE_ERROR) {     /* Windows was restarted */
        lf = _lopen("C:\\CSP.LOG", OF_WRITE);
        _llseek(lf, 0, 2);
        out("Windows started again\r\n");
        ExitWindows(0, 0);
        return 0;
    }
    f = _lopen("C:\\CSP.TXT", OF_READ);
    lf = _lcreat("C:\\CSP.LOG", 0);
    if (f != HFILE_ERROR) { n = _lread(f, script, sizeof script - 1); _lclose(f); }
    script[n] = 0;
    {   WNDCLASS wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = CliProc; wc.hInstance = me; wc.lpszClassName = "CspConv";
        RegisterClass(&wc); }
    pump(3000);
    while (*p) {
        char *e = p, *q;
        while (*e && *e != '\r' && *e != '\n') e++;
        while (*e == '\r' || *e == '\n') *e++ = 0;
        if (*p && *p != '#') {
            int i;
            for (i = 0; i < 6; i++) w[i][0] = 0;
            for (nw = 0, q = p; *q && nw < 6; nw++) {
                int k = 0;
                while (*q == ' ') q++;
                while (*q && *q != ' ' && k < 199) w[nw][k++] = *q++;
                w[nw][k] = 0;
                if (!nw) { char *r = q; while (*r == ' ') r++; lstrcpy(rest, r); }
            }
            out(p); out(": ");
            step();
            out("\r\n");
            flush();
        }
        p = e;
    }
    _lclose(lf);
    ExitWindows(0, 0);
    return 0;
}
