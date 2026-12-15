/*
 * w32re.c - W32RE.EXE, a Win32 probe of Win32s's RICHED32 (the RICHEDIT
 * class, RichEdit 1.0; ARCHITECTURE.md 12.23a): the class's registration,
 * a control's answers to the messages of richedit.h and the edit
 * messages, what it sends its parent, the RTF it writes and reads, and at
 * the end a formatted text left on the screen to be compared
 * (tests/win32s/ownrun.sh's screen.ppm, 3.1's Win32s against w16's own).
 * C:\W32RE.LOG gets every answer.
 */
#include <windows.h>
#include <richedit.h>

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static HANDLE out;

static void put(const char *s)
{
    DWORD n;
    WriteFile(out, s, lstrlenA(s), &n, NULL);
    FlushFileBuffers(out);
}

static void line(const char *what, DWORD v)
{
    char b[160];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

/* a string with its control characters shown (\r \n \t \xNN) */
static void text(const char *what, const char *s, int n)
{
    static char b[5000];
    int k = wsprintfA(b, "%s [", what), i;
    for (i = 0; i < n && k < 4900; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\r') { b[k++] = '\\'; b[k++] = 'r'; }
        else if (c == '\n') { b[k++] = '\\'; b[k++] = 'n'; }
        else if (c == '\t') { b[k++] = '\\'; b[k++] = 't'; }
        else if (c < 32 || c > 126) k += wsprintfA(b + k, "\\x%02X", c);
        else b[k++] = (char)c;
    }
    b[k++] = ']';
    b[k++] = '\r';
    b[k++] = '\n';
    b[k] = 0;
    put(b);
}

static HWND re, frame;

static LRESULT msg(UINT m, WPARAM w, LPARAM l)
{
    return SendMessageA(re, m, w, l);
}

/* the parent: every notification logged */
static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[160];
    if (m == WM_COMMAND && (HWND)l == re) {
        wsprintfA(b, "  parent WM_COMMAND code=%04X id=%u\r\n", HIWORD(w), LOWORD(w));
        put(b);
        return 0;
    }
    if (m == WM_NOTIFY && ((NMHDR *)l)->hwndFrom == re) {
        NMHDR *n = (NMHDR *)l;
        wsprintfA(b, "  parent WM_NOTIFY code=%08lX id=%u", (DWORD)n->code, (UINT)n->idFrom);
        put(b);
        if (n->code == EN_SELCHANGE) {
            SELCHANGE *s = (SELCHANGE *)l;
            wsprintfA(b, " sel=%ld-%ld type=%04X", s->chrg.cpMin, s->chrg.cpMax, s->seltyp);
            put(b);
        } else if (n->code == EN_REQUESTRESIZE) {
            REQRESIZE *r = (REQRESIZE *)l;
            wsprintfA(b, " rc=%d,%d,%d,%d", r->rc.left, r->rc.top, r->rc.right, r->rc.bottom);
            put(b);
        }
        put("\r\n");
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static void charformat(const char *what, BOOL sel)
{
    CHARFORMATA cf;
    char b[300];
    DWORD r;
    ZeroMemory(&cf, sizeof cf);
    cf.cbSize = sizeof cf;
    r = (DWORD)msg(EM_GETCHARFORMAT, sel, (LPARAM)&cf);
    wsprintfA(b, "%s ret=%08lX mask=%08lX eff=%08lX h=%ld off=%ld col=%06lX cs=%u pf=%02X face=[%s]\r\n", what, r,
              cf.dwMask, cf.dwEffects, cf.yHeight, cf.yOffset, cf.crTextColor, cf.bCharSet, cf.bPitchAndFamily,
              cf.szFaceName);
    put(b);
}

static void paraformat(const char *what)
{
    PARAFORMAT pf;
    char b[300];
    DWORD r;
    ZeroMemory(&pf, sizeof pf);
    pf.cbSize = sizeof pf;
    r = (DWORD)msg(EM_GETPARAFORMAT, 0, (LPARAM)&pf);
    wsprintfA(b, "%s ret=%08lX mask=%08lX num=%u start=%ld right=%ld off=%ld align=%u tabs=%d tab0=%ld\r\n", what,
              r, pf.dwMask, pf.wNumbering, pf.dxStartIndent, pf.dxRightIndent, pf.dxOffset, pf.wAlignment,
              pf.cTabCount, pf.cTabCount ? pf.rgxTabs[0] : 0L);
    put(b);
}

static void sel(const char *what)
{
    CHARRANGE cr;
    DWORD a = 0, z = 0;
    char b[120];
    msg(EM_EXGETSEL, 0, (LPARAM)&cr);
    msg(EM_GETSEL, (WPARAM)&a, (LPARAM)&z);
    wsprintfA(b, "%s ex=%ld-%ld sel=%lu-%lu type=%04lX\r\n", what, cr.cpMin, cr.cpMax, a, z,
              (DWORD)msg(EM_SELECTIONTYPE, 0, 0));
    put(b);
}

/* streams: out into a buffer, in from a string */
static char sbuf[4000];
static int slen, spos, scalls;

static DWORD CALLBACK out_cb(DWORD_PTR c, LPBYTE p, LONG n, LONG *done)
{
    (void)c;
    scalls++;
    if (slen + n > (LONG)sizeof sbuf - 1)
        n = sizeof sbuf - 1 - slen;
    CopyMemory(sbuf + slen, p, n);
    slen += n;
    *done = n;
    return 0;
}

static const char *src;

static DWORD CALLBACK in_cb(DWORD_PTR c, LPBYTE p, LONG n, LONG *done)
{
    LONG left = lstrlenA(src) - spos;
    (void)c;
    scalls++;
    if (n > left)
        n = left;
    CopyMemory(p, src + spos, n);
    spos += n;
    *done = n;
    return 0;
}

static void streamout(const char *what, UINT fmt)
{
    EDITSTREAM es;
    char b[100];
    LRESULT r;
    slen = scalls = 0;
    es.dwCookie = 0;
    es.dwError = 0;
    es.pfnCallback = out_cb;
    r = msg(EM_STREAMOUT, fmt, (LPARAM)&es);
    wsprintfA(b, "%s ret=%ld err=%lu calls=%d len=%d\r\n", what, (long)r, es.dwError, scalls, slen);
    put(b);
    text("  data", sbuf, slen);
}

static void streamin(const char *what, UINT fmt, const char *s)
{
    EDITSTREAM es;
    char b[100];
    LRESULT r;
    src = s;
    spos = scalls = 0;
    es.dwCookie = 0;
    es.dwError = 0;
    es.pfnCallback = in_cb;
    r = msg(EM_STREAMIN, fmt, (LPARAM)&es);
    wsprintfA(b, "%s ret=%ld err=%lu calls=%d\r\n", what, (long)r, es.dwError, scalls);
    put(b);
}

static void gettext(const char *what)
{
    char t[600];
    int n = (int)SendMessageA(re, WM_GETTEXT, sizeof t, (LPARAM)t);
    char b[80];
    wsprintfA(b, "%s len=%d gtl=%ld", what, n, (long)SendMessageA(re, WM_GETTEXTLENGTH, 0, 0));
    text(b, t, n);
}

static void lines(const char *what)
{
    char b[300];
    int k = wsprintfA(b, "%s count=%ld first=%ld", what, (long)msg(EM_GETLINECOUNT, 0, 0),
                      (long)msg(EM_GETFIRSTVISIBLELINE, 0, 0)), i;
    for (i = 0; i < 4; i++)
        k += wsprintfA(b + k, " [%d: idx=%ld len=%ld]", i, (long)msg(EM_LINEINDEX, i, 0),
                       (long)msg(EM_LINELENGTH, msg(EM_LINEINDEX, i, 0), 0));
    lstrcatA(b, "\r\n");
    put(b);
}

/* (bitmap faces only, at sizes they have: the two systems' TrueType
   rasterisers differ, their bitmap fonts are the same) */
static const char rtf[] =
    "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\fswiss MS Sans Serif;}{\\f1\\froman MS Serif;}{\\f2\\fmodern Courier;}}"
    "{\\colortbl;\\red255\\green0\\blue0;\\red0\\green0\\blue255;}"
    "\\pard\\qc\\f0\\fs28\\b Rich Edit\\b0\\par"
    "\\pard\\f1\\fs20 Plain, \\b bold\\b0 , \\i italic\\i0 , \\ul underlined\\ul0 , \\strike struck\\strike0 , "
    "\\cf1 red\\cf0  and \\cf2 blue\\cf0 .\\par"
    "\\pard\\li720\\f2\\fs20 Indented Courier\\tab after a tab.\\par"
    "\\pard\\qr\\f0\\fs20 Right \\'e9t\\'e9\\par"
    "\\pard\\fi-360\\li360{\\f0\\fs20 A first line hung back, and a long one that goes on to wrap onto the "
    "next line of the control.}\\par"
    "\\pard\\f0\\fs20 Bulleted one\\par Bulleted two\\par}";

/* GDI as RICHEDIT uses it: for fonts as it asks for them (a negative
   height, the face, weight, italic), the face got, the metrics, widths
   and extents */
static void gdi_fonts(void)
{
    static const char *const faces[] = { "MS Sans Serif", "MS Serif", "Courier", "System" };
    static const int hts[] = { -11, -13, -16, -19 };
    HDC dc = GetDC(NULL);
    int f, k, v;
    for (f = 0; f < 4; f++)
        for (k = 0; k < 4; k++)
            for (v = 0; v < 3; v++) {
                LOGFONTA lf;
                HFONT h, o;
                TEXTMETRICA tm;
                char face[40], b[300];
                int wd[3];
                ZeroMemory(&lf, sizeof lf);
                lf.lfHeight = hts[k];
                lf.lfWeight = v == 1 ? FW_BOLD : FW_NORMAL;
                lf.lfItalic = v == 2;
                lstrcpyA(lf.lfFaceName, faces[f]);
                h = CreateFontIndirectA(&lf);
                o = SelectObject(dc, h);
                GetTextMetricsA(dc, &tm);
                GetTextFaceA(dc, sizeof face, face);
                GetCharWidthA(dc, 'b', 'd', wd);
                wsprintfA(b, "gdi %s %d %s: [%s] h=%ld asc=%ld desc=%ld il=%ld el=%ld ave=%ld max=%ld ovh=%ld wt=%ld it=%d "
                          "cw=%d,%d,%d\r\n", faces[f], hts[k], v == 1 ? "bold" : v == 2 ? "italic" : "plain",
                          face, tm.tmHeight, tm.tmAscent, tm.tmDescent, tm.tmInternalLeading, tm.tmExternalLeading,
                          tm.tmAveCharWidth, tm.tmMaxCharWidth, tm.tmOverhang, tm.tmWeight, tm.tmItalic, wd[0], wd[1],
                          wd[2]);
                put(b);
                SelectObject(dc, o);
                DeleteObject(h);
            }
    ReleaseDC(NULL, dc);
}

void w32remain(void)
{
    WNDCLASSA wc;
    HINSTANCE dll;
    char b[300];
    CHARRANGE cr;
    CHARFORMATA cf;
    PARAFORMAT pf;
    FINDTEXTA ft;
    FINDTEXTEXA fx;
    TEXTRANGEA tr;
    char t[100];
    POINTL pt;
    RECT r;
    MSG m;
    DWORD start;
    out = CreateFileA("C:\\W32RE.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    put("W32RE start\r\n");
    gdi_fonts();
    dll = LoadLibraryA("RICHED32.DLL");
    line("load", dll != 0);
    if (!dll)
        ExitProcess(1);
    ZeroMemory(&wc, sizeof wc);
    {
        /* (its value is the atom table's: whether it is an atom, sign-extended) */
        DWORD r = GetClassInfoA(NULL, "RICHEDIT", &wc);
        line("classinfo.atom", r >= 0xFFFFC000UL);
    }
    wsprintfA(b, "class style=%08X wnd=%d cls=%d cursor=%d bg=%d menu=%d\r\n", wc.style, wc.cbWndExtra,
              wc.cbClsExtra, wc.hCursor != 0, (int)(UINT)(UINT_PTR)wc.hbrBackground, wc.lpszMenuName != 0);
    put(b);
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = frame_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "W32REF";
    RegisterClassA(&wc);
    frame = CreateWindowA("W32REF", "W32RE", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 440, 300, NULL, NULL,
                          wc.hInstance, NULL);
    re = CreateWindowExA(0, "RICHEDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE |
                         ES_AUTOVSCROLL, 8, 8, 400, 240, frame, (HMENU)77, wc.hInstance, NULL);
    line("create", re != 0);
    if (!re)
        ExitProcess(1);
    wsprintfA(b, "style=%08lX ex=%08lX\r\n", GetWindowLongA(re, GWL_STYLE), GetWindowLongA(re, GWL_EXSTYLE));
    put(b);
    line("eventmask", (DWORD)msg(EM_GETEVENTMASK, 0, 0));
    line("limit", (DWORD)msg(EM_GETLIMITTEXT, 0, 0));
    line("options", (DWORD)msg(EM_GETOPTIONS, 0, 0));
    line("modify", (DWORD)msg(EM_GETMODIFY, 0, 0));
    line("canundo", (DWORD)msg(EM_CANUNDO, 0, 0));
    line("canpaste", (DWORD)msg(EM_CANPASTE, 0, 0));
    line("font", SendMessageA(re, WM_GETFONT, 0, 0) != 0);
    {
        /* the OLE interface: whether there is one, its object count */
        struct { struct { DWORD (__stdcall *f[16])(void *); } *v; } *ole = 0;
        DWORD r = (DWORD)msg(EM_GETOLEINTERFACE, 0, (LPARAM)&ole);
        line("oleinterface", r);
        line("oleinterface.ptr", ole != 0);
        if (ole) {
            line("ole.objectcount", ole->v->f[4](ole));
            line("ole.linkcount", ole->v->f[5](ole));
            ole->v->f[2](ole);
        }
        line("olecallback", (DWORD)msg(EM_SETOLECALLBACK, 0, 0));
    }
    msg(EM_GETRECT, 0, (LPARAM)&r);
    wsprintfA(b, "rect %d,%d,%d,%d\r\n", r.left, r.top, r.right, r.bottom);
    put(b);
    charformat("cf.default", FALSE);
    charformat("cf.sel0", TRUE);
    paraformat("pf.default");
    gettext("text.empty");
    lines("lines.empty");

    /* plain text */
    put("settext\r\n");
    line("settext.ret", SendMessageA(re, WM_SETTEXT, 0, (LPARAM)"Hello world\r\nSecond line\r\n\r\nFourth"));
    gettext("text.after");
    lines("lines");
    line("modify", (DWORD)msg(EM_GETMODIFY, 0, 0));
    line("canundo", (DWORD)msg(EM_CANUNDO, 0, 0));
    sel("sel.after-settext");
    line("linefromchar14", (DWORD)msg(EM_LINEFROMCHAR, 14, 0));
    line("exlinefromchar14", (DWORD)msg(EM_EXLINEFROMCHAR, 0, 14));
    line("linefromchar-1", (DWORD)msg(EM_LINEFROMCHAR, (WPARAM)-1, 0));
    cr.cpMin = 6;
    cr.cpMax = 11;
    line("exsetsel", (DWORD)msg(EM_EXSETSEL, 0, (LPARAM)&cr));
    sel("sel.6-11");
    msg(EM_GETSELTEXT, 0, (LPARAM)t);
    text("seltext", t, lstrlenA(t));
    msg(EM_SETSEL, 0, -1);
    sel("sel.all");
    msg(EM_SETSEL, 3, 3);
    sel("sel.3");
    tr.chrg.cpMin = 2;
    tr.chrg.cpMax = 16;
    tr.lpstrText = t;
    line("textrange.ret", (DWORD)msg(EM_GETTEXTRANGE, 0, (LPARAM)&tr));
    text("textrange", t, lstrlenA(t));
    ft.chrg.cpMin = 0;
    ft.chrg.cpMax = -1;
    ft.lpstrText = "line";
    line("findtext", (DWORD)msg(EM_FINDTEXT, 0, (LPARAM)&ft));
    line("findtext.case", (DWORD)msg(EM_FINDTEXT, FR_MATCHCASE, (LPARAM)&ft));
    ft.lpstrText = "LINE";
    line("findtext.LINE", (DWORD)msg(EM_FINDTEXT, 0, (LPARAM)&ft));
    line("findtext.LINEcase", (DWORD)msg(EM_FINDTEXT, FR_MATCHCASE, (LPARAM)&ft));
    fx.chrg.cpMin = 0;
    fx.chrg.cpMax = -1;
    fx.lpstrText = "Second";
    line("findtextex", (DWORD)msg(EM_FINDTEXTEX, 0, (LPARAM)&fx));
    wsprintfA(b, "findtextex.found %ld-%ld\r\n", fx.chrgText.cpMin, fx.chrgText.cpMax);
    put(b);
    line("wordbreak.next3", (DWORD)msg(EM_FINDWORDBREAK, WB_MOVEWORDRIGHT, 3));
    line("wordbreak.prev8", (DWORD)msg(EM_FINDWORDBREAK, WB_MOVEWORDLEFT, 8));
    line("wordbreak.isdelim5", (DWORD)msg(EM_FINDWORDBREAK, WB_ISDELIMITER, 5));
    pt.x = pt.y = 0;
    msg(EM_POSFROMCHAR, (WPARAM)&pt, 13);
    wsprintfA(b, "posfromchar13 %ld,%ld\r\n", pt.x, pt.y);
    put(b);
    msg(EM_POSFROMCHAR, (WPARAM)&pt, 0);
    wsprintfA(b, "posfromchar0 %ld,%ld\r\n", pt.x, pt.y);
    put(b);
    pt.x = 30;
    pt.y = 20;
    line("charfrompos30,20", (DWORD)msg(EM_CHARFROMPOS, 0, (LPARAM)&pt));
    line("getline1", (DWORD)(t[0] = 40, t[1] = 0, msg(EM_GETLINE, 1, (LPARAM)t)));
    text("getline1.text", t, 11);

    /* events */
    line("seteventmask", (DWORD)msg(EM_SETEVENTMASK, 0, ENM_CHANGE | ENM_SELCHANGE | ENM_UPDATE |
                                    ENM_REQUESTRESIZE));
    put("replacesel\r\n");
    msg(EM_SETSEL, 5, 5);
    msg(EM_REPLACESEL, TRUE, (LPARAM)", big");
    gettext("text.replaced");
    sel("sel.replaced");
    line("canundo", (DWORD)msg(EM_CANUNDO, 0, 0));
    line("modify", (DWORD)msg(EM_GETMODIFY, 0, 0));
    put("undo\r\n");
    line("undo.ret", (DWORD)msg(EM_UNDO, 0, 0));
    gettext("text.undone");
    line("canundo", (DWORD)msg(EM_CANUNDO, 0, 0));
    put("requestresize\r\n");
    msg(EM_REQUESTRESIZE, 0, 0);

    /* character formats */
    msg(EM_SETSEL, 0, 5);
    ZeroMemory(&cf, sizeof cf);
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_BOLD | CFM_COLOR;
    cf.dwEffects = CFE_BOLD;
    cf.crTextColor = RGB(255, 0, 0);
    line("setcf.sel", (DWORD)msg(EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf));
    charformat("cf.sel0-5", TRUE);
    msg(EM_SETSEL, 3, 8);
    charformat("cf.sel3-8", TRUE);
    msg(EM_SETSEL, 7, 7);
    charformat("cf.caret7", TRUE);
    charformat("cf.default2", FALSE);
    ZeroMemory(&cf, sizeof cf);
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_ITALIC;
    cf.dwEffects = CFE_ITALIC;
    cf.yHeight = 240;
    lstrcpyA(cf.szFaceName, "MS Serif");
    msg(EM_SETSEL, 12, 18);
    line("setcf.word", (DWORD)msg(EM_SETCHARFORMAT, SCF_SELECTION | SCF_WORD, (LPARAM)&cf));
    charformat("cf.word", TRUE);
    sel("sel.afterword");
    msg(EM_SETSEL, 0, 0);
    paraformat("pf.0");
    ZeroMemory(&pf, sizeof pf);
    pf.cbSize = sizeof pf;
    pf.dwMask = PFM_ALIGNMENT | PFM_STARTINDENT | PFM_TABSTOPS;
    pf.wAlignment = PFA_CENTER;
    pf.dxStartIndent = 360;
    pf.cTabCount = 2;
    pf.rgxTabs[0] = 720;
    pf.rgxTabs[1] = 1440;
    line("setpf", (DWORD)msg(EM_SETPARAFORMAT, 0, (LPARAM)&pf));
    paraformat("pf.0after");
    msg(EM_SETSEL, 14, 14);
    paraformat("pf.line2");
    streamout("out.text", SF_TEXT);
    streamout("out.rtf", SF_RTF);
    msg(EM_SETSEL, 0, 5);
    streamout("out.rtfsel", SF_RTF | SFF_SELECTION);

    /* RTF in */
    streamin("in.rtf", SF_RTF, rtf);
    gettext("text.rtf");
    lines("lines.rtf");
    {
        static const int at[] = { 0, 12, 20, 26, 35, 43, 50, 60, 80 };
        int i;
        for (i = 0; i < (int)(sizeof at / sizeof at[0]); i++) {
            char w[32];
            msg(EM_SETSEL, at[i], at[i] + 1);
            wsprintfA(w, "cf.rtf@%d", at[i]);
            charformat(w, TRUE);
            wsprintfA(w, "pf.rtf@%d", at[i]);
            paraformat(w);
        }
    }
    streamout("out.rtf2", SF_RTF);
    put("selin\r\n");
    msg(EM_SETSEL, 4, 4);
    streamin("in.textsel", SF_TEXT | SFF_SELECTION, "[in]");
    gettext("text.selin");
    line("bkcolor", (DWORD)msg(EM_SETBKGNDCOLOR, 0, RGB(255, 255, 192)));
    line("bkcolor2", (DWORD)msg(EM_SETBKGNDCOLOR, 1, 0));
    {
        /* EM_FORMATRANGE on a memory DC the size of a page at 96 dpi */
        FORMATRANGE fr;
        HDC dc = GetDC(re), mdc = CreateCompatibleDC(dc);
        ZeroMemory(&fr, sizeof fr);
        fr.hdc = fr.hdcTarget = mdc;
        fr.rc.right = fr.rcPage.right = 1440 * 3;
        fr.rc.bottom = fr.rcPage.bottom = 1440 * 1;
        fr.chrg.cpMin = 0;
        fr.chrg.cpMax = -1;
        line("formatrange.measure", (DWORD)msg(EM_FORMATRANGE, FALSE, (LPARAM)&fr));
        wsprintfA(b, "formatrange.rc %d,%d,%d,%d\r\n", fr.rc.left, fr.rc.top, fr.rc.right, fr.rc.bottom);
        put(b);
        {
            /* EM_DISPLAYBAND: that band drawn on a bitmap, its pixels summed */
            HBITMAP bm = CreateCompatibleBitmap(dc, 288, 96), ob = SelectObject(mdc, bm);
            RECT br;
            DWORD sum = 0, black = 0;
            int x, y;
            SetRect(&br, 0, 0, 288, 96);
            FillRect(mdc, &br, GetStockObject(WHITE_BRUSH));
            fr.rc.left = fr.rc.top = 0;
            fr.rc.right = 1440 * 3;
            fr.rc.bottom = 1440;
            msg(EM_FORMATRANGE, FALSE, (LPARAM)&fr);
            line("displayband", (DWORD)msg(EM_DISPLAYBAND, 0, (LPARAM)&br));
            for (y = 0; y < 96; y++)
                for (x = 0; x < 288; x++) {
                    COLORREF c = GetPixel(mdc, x, y);
                    sum += (c & 0xFFFFFF) * (DWORD)(x + 1) + (DWORD)y;
                    black += c == 0;
                }
            wsprintfA(b, "displayband.pixels black=%lu sum=%08lX\r\n", black, sum);
            put(b);
            SelectObject(mdc, ob);
            DeleteObject(bm);
        }
        msg(EM_FORMATRANGE, FALSE, 0);
        DeleteDC(mdc);
        ReleaseDC(re, dc);
    }
    {
        /* the keyboard and the mouse, on a second control in a window of
           its own (outside the compared screen): each key or click sent,
           then the selection and the text */
        static const struct { UINT m; WPARAM w; LPARAM l; BYTE shift, ctrl; } in[] = {
            { WM_KEYDOWN, VK_END, 0, 0, 0 }, { WM_KEYDOWN, VK_HOME, 0, 0, 0 }, { WM_KEYDOWN, VK_RIGHT, 0, 0, 0 },
            { WM_KEYDOWN, VK_RIGHT, 0, 1, 0 }, { WM_KEYDOWN, VK_RIGHT, 0, 1, 0 }, { WM_KEYDOWN, VK_LEFT, 0, 0, 0 },
            { WM_KEYDOWN, VK_RIGHT, 0, 0, 1 }, { WM_KEYDOWN, VK_RIGHT, 0, 0, 1 }, { WM_KEYDOWN, VK_LEFT, 0, 0, 1 },
            { WM_KEYDOWN, VK_DOWN, 0, 0, 0 }, { WM_KEYDOWN, VK_UP, 0, 0, 0 }, { WM_KEYDOWN, VK_END, 0, 0, 1 },
            { WM_KEYDOWN, VK_HOME, 0, 1, 1 }, { WM_CHAR, 'X', 0, 0, 0 }, { WM_KEYDOWN, VK_DELETE, 0, 0, 0 },
            { WM_CHAR, 8, 0, 0, 0 }, { WM_CHAR, 'Y', 0, 0, 0 }, { WM_CHAR, 13, 0, 0, 0 }, { WM_CHAR, 9, 0, 0, 0 },
            { WM_CHAR, 26, 0, 0, 0 }, { WM_CHAR, 26, 0, 0, 0 }, { WM_KEYDOWN, VK_NEXT, 0, 0, 0 },
            { WM_KEYDOWN, VK_PRIOR, 0, 0, 0 }, { WM_KEYDOWN, VK_END, 0, 0, 1 }, { WM_KEYDOWN, VK_BACK, 0, 0, 0 },
            { WM_KEYDOWN, 'Z', 0, 0, 1 }, { WM_KEYDOWN, 'Z', 0, 0, 1 },
            { WM_LBUTTONDOWN, 0, MAKELPARAM(40, 8), 0, 0 }, { WM_LBUTTONUP, 0, MAKELPARAM(40, 8), 0, 0 },
            { WM_LBUTTONDOWN, 0, MAKELPARAM(10, 8), 0, 0 }, { WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(70, 24), 0, 0 },
            { WM_LBUTTONUP, 0, MAKELPARAM(70, 24), 0, 0 }, { WM_LBUTTONDBLCLK, 0, MAKELPARAM(45, 8), 0, 0 },
            { WM_LBUTTONUP, 0, MAKELPARAM(45, 8), 0, 0 }, { WM_LBUTTONDOWN, MK_SHIFT, MAKELPARAM(20, 24), 1, 0 },
            { WM_LBUTTONUP, 0, MAKELPARAM(20, 24), 0, 0 }, { WM_LBUTTONDOWN, 0, MAKELPARAM(300, 100), 0, 0 },
            { WM_LBUTTONUP, 0, MAKELPARAM(300, 100), 0, 0 }
        };
        HWND w2 = CreateWindowA("W32REF", "W32RE2", WS_POPUP | WS_VISIBLE | WS_BORDER, 450, 300, 180, 120, NULL, NULL,
                                GetModuleHandleA(NULL), NULL);
        HWND r2 = CreateWindowExA(0, "RICHEDIT", "", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL, 0, 0,
                                  170, 110, w2, (HMENU)78, GetModuleHandleA(NULL), NULL);
        BYTE ks[256];
        int k;
        HWND keep = re;
        re = r2;
        SendMessageA(r2, WM_SETTEXT, 0, (LPARAM)"one two three\r\nfour five six seven eight\r\nnine");
        SetFocus(r2);
        msg(EM_SETSEL, 0, 0);
        for (k = 0; k < (int)(sizeof in / sizeof in[0]); k++) {
            char what[40];
            GetKeyboardState(ks);
            ks[VK_SHIFT] = in[k].shift ? 0x80 : 0;
            ks[VK_CONTROL] = in[k].ctrl ? 0x80 : 0;
            SetKeyboardState(ks);
            SendMessageA(r2, in[k].m, in[k].w, in[k].l);
            ks[VK_SHIFT] = ks[VK_CONTROL] = 0;
            SetKeyboardState(ks);
            wsprintfA(what, "in.%d %04X/%X%s%s", k, in[k].m, in[k].w, in[k].shift ? "+shift" : "",
                      in[k].ctrl ? "+ctrl" : "");
            sel(what);
            gettext("  text");
        }
        re = keep;
        DestroyWindow(w2);
    }
    {
        /* bullets: PFN_BULLET set on paragraphs, then where the text
           starts, the lines, the RTF written; Word's \pn bullets read */
        static const char three[] = "{\\rtf1\\ansi{\\fonttbl{\\f0\\fswiss MS Sans Serif;}}\\f0\\fs20 One\\par Two"
                                    "\\par Three\\par}";
        static const char word[] = "{\\rtf1\\ansi{\\fonttbl{\\f0\\fswiss MS Sans Serif;}{\\f1\\fnil\\fcharset2 "
                                   "Symbol;}}\\pard{\\pntext\\f1\\'b7\\tab}{\\*\\pn\\pnlvlblt\\pnf1\\pnindent360"
                                   "{\\pntxtb\\'b7}}\\fi-360\\li360\\f0\\fs20 Bulleted\\par\\pard Plain\\par}";
        static const LONG at[4] = { 0, 5, 10, 17 };
        int k;
        streamin("bullet.in", SF_RTF, three);
        msg(EM_SETSEL, 0, 6);
        ZeroMemory(&pf, sizeof pf);
        pf.cbSize = sizeof pf;
        pf.dwMask = PFM_NUMBERING;
        pf.wNumbering = PFN_BULLET;
        line("bullet.setpf", (DWORD)msg(EM_SETPARAFORMAT, 0, (LPARAM)&pf));
        paraformat("bullet.pf.sel");
        for (k = 0; k < 4; k++) {
            char what[40];
            msg(EM_SETSEL, at[k], at[k]);
            wsprintfA(what, "bullet.pf.%ld", at[k]);
            paraformat(what);
            pt.x = pt.y = -1;
            msg(EM_POSFROMCHAR, (WPARAM)&pt, at[k]);
            wsprintfA(b, "bullet.pos.%ld %ld,%ld\r\n", at[k], pt.x, pt.y);
            put(b);
        }
        lines("bullet.lines");
        gettext("bullet.text");
        streamout("bullet.out.rtf", SF_RTF);
        streamout("bullet.out.text", SF_TEXT);
        /* with an offset too */
        msg(EM_SETSEL, 5, 5);
        pf.dwMask = PFM_NUMBERING | PFM_OFFSET;
        pf.dxOffset = 360;
        line("bullet.setpf.off", (DWORD)msg(EM_SETPARAFORMAT, 0, (LPARAM)&pf));
        paraformat("bullet.pf.off");
        pt.x = pt.y = -1;
        msg(EM_POSFROMCHAR, (WPARAM)&pt, 5);
        wsprintfA(b, "bullet.pos.off %ld,%ld\r\n", pt.x, pt.y);
        put(b);
        /* bullets off again */
        msg(EM_SETSEL, 0, 0);
        pf.dwMask = PFM_NUMBERING;
        pf.wNumbering = 0;
        line("bullet.setpf.none", (DWORD)msg(EM_SETPARAFORMAT, 0, (LPARAM)&pf));
        paraformat("bullet.pf.none");
        streamin("bullet.word", SF_RTF, word);
        msg(EM_SETSEL, 0, 0);
        paraformat("bullet.word.pf");
        gettext("bullet.word.text");
        streamout("bullet.word.out", SF_RTF);
        /* SF_TEXT's callback calls: one format with an empty paragraph, a
           bold run in it, a longer text of one format */
        SendMessageA(re, WM_SETTEXT, 0, (LPARAM)"A\r\n\r\nB");
        streamout("textcalls.empty", SF_TEXT);
        msg(EM_SETSEL, 0, 1);
        ZeroMemory(&cf, sizeof cf);
        cf.cbSize = sizeof cf;
        cf.dwMask = CFM_BOLD;
        cf.dwEffects = CFE_BOLD;
        msg(EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        streamout("textcalls.bold", SF_TEXT);
        SendMessageA(re, WM_SETTEXT, 0, (LPARAM)"Hello world, a longer line of one format\r\nand a second");
        streamout("textcalls.long", SF_TEXT);
        msg(EM_SETSEL, 0, 0);
    }
    /* the formatted text, from the top, left on the screen (its last two
       paragraphs bulleted) */
    streamin("in.rtf.final", SF_RTF, rtf);
    ft.chrg.cpMin = 0;
    ft.chrg.cpMax = -1;
    ft.lpstrText = "Bulleted one";
    {
        LONG at = (LONG)msg(EM_FINDTEXT, 0, (LPARAM)&ft);
        msg(EM_SETSEL, at, -1);
        ZeroMemory(&pf, sizeof pf);
        pf.cbSize = sizeof pf;
        pf.dwMask = PFM_NUMBERING;
        pf.wNumbering = PFN_BULLET;
        line("final.bullets", (DWORD)msg(EM_SETPARAFORMAT, 0, (LPARAM)&pf));
    }
    msg(EM_SETSEL, 0, 0);
    SendMessageA(re, WM_VSCROLL, SB_TOP, 0);
    SetFocus(frame);
    put("W32RE end\r\n");
    start = GetTickCount();
    while (GetTickCount() - start < 600000 && GetMessageA(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    ExitProcess(0);
}
