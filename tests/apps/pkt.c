/**
 * @file pkt.c
 * @brief PKT.EXE: Object Packager driven from outside (boot-test case
 *        packager). Packages made here, by the format's description, are
 *        put on the clipboard, pasted into a running PACKAGER.EXE and
 *        copied out again: what comes back, the formats beside it, the
 *        picture's size and records, and the menu are logged, to be the
 *        same with 3.1's Packager and w16's. Then a packaged text file is
 *        opened and, its program closed, taken back. Run as the shell.
 */
#include <windows.h>
#include <shellapi.h>

extern WORD __cdecl init_regs[7];      /* ax bx cx dx si di es */
/* (closed after each line: the log is whole when something stops) */
BOOL FAR PASCAL InitApp(HINSTANCE);

static void out(const char *t)
{
    HFILE f = _lopen("TK.LOG", 1);
    if (f == HFILE_ERROR)
        f = _lcreat("TK.LOG", 0);
    _llseek(f, 0, 2);
    _lwrite(f, t, lstrlen(t));
    _lclose(f);
}

static BYTE made[700];
static WORD len;
static HWND me, pk;
static UINT native, owner, fname;

static void b1(BYTE b) { made[len++] = b; }
static void w(WORD v) { b1((BYTE)v); b1((BYTE)(v >> 8)); }
static void d(DWORD v) { w(LOWORD(v)); w(HIWORD(v)); }
static void s(LPCSTR t) { do b1(*t); while (*t++); }

static void wait(int ms)
{
    DWORD t = GetTickCount();
    MSG m;
    while (GetTickCount() - t < (DWORD)ms)
        if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
}

static HGLOBAL block(const void FAR *p, WORD n)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, n);
    hmemcpy(GlobalLock(h), p, n);
    GlobalUnlock(h);
    return h;
}

static void give(void)
{
    static const char own[] = "Package\0Generic\0Generic\0";
    OpenClipboard(me);
    EmptyClipboard();
    SetClipboardData(native, block(made, len));
    SetClipboardData(owner, block(own, sizeof own));
    CloseClipboard();
}

static void hexline(const char *name, const BYTE FAR *p, WORD n)
{
    static char line[120];
    WORD i, j, k;
    for (i = 0; i < n; i += 24) {
        k = wsprintf(line, "%s %03X", (LPSTR)name, i);
        for (j = i; j < n && j < i + 24; j++)
            k += wsprintf(line + k, " %02X", p[j]);
        lstrcpy(line + k, "\r\n");
        out(line);
    }
}

int CALLBACK __export record(HDC dc, HANDLETABLE FAR *t, METARECORD FAR *r, int n, LPARAM l)
{
    static char line[120];
    WORD i, k;
    dc = dc, t = t, n = n, l = l;
    /* (the icon's bits are each Packager's own way to draw it) */
    if ((r->rdFunction & 0xFF) == 0x40 || (r->rdFunction & 0xFF) == 0x41 || (r->rdFunction & 0xFF) == 0x43 ||
        (r->rdFunction & 0xFF) == 0x22 || (r->rdFunction & 0xFF) == 0x23)
        return 1;
    k = wsprintf(line, "  rec %04X", r->rdFunction);
    if (r->rdFunction != META_CREATEFONTINDIRECT)
        for (i = 0; i < r->rdSize - 3 && i < 8; i++)
            k += wsprintf(line + k, " %04X", r->rdParm[i]);
    lstrcpy(line + k, "\r\n");
    out(line);
    return 1;
}

static void menu(void)
{
    static const WORD ids[] = { 257, 259, 512, 513, 514, 518, 515, 516, 525, 520, 522, 523 };
    static char line[120];
    HMENU m = GetMenu(pk);
    int i, k;
    SendMessage(pk, WM_INITMENU, (WPARAM)m, 0);
    k = wsprintf(line, " menu");
    for (i = 0; i < 12; i++)
        k += wsprintf(line + k, " %d", GetMenuState(m, ids[i], MF_BYCOMMAND) & 3);
    lstrcpy(line + k, "\r\n");
    out(line);
}

static void got(WORD want)
{
    static char line[120], name[40];
    HGLOBAL h;
    UINT f = 0;
    if (!OpenClipboard(me)) { out(" no clipboard\r\n"); return; }
    while ((f = EnumClipboardFormats(f)) != 0) {
        if (!GetClipboardFormatName(f, name, sizeof name)) wsprintf(name, "%d", f);
        wsprintf(line, " format %s\r\n", (LPSTR)name);
        out(line);
    }
    h = GetClipboardData(native);
    if (h) hexline(" ", GlobalLock(h), (WORD)min((DWORD)want, GlobalSize(h))), GlobalUnlock(h);
    h = GetClipboardData(owner);
    if (h) hexline(" own", GlobalLock(h), 25), GlobalUnlock(h);
    h = GetClipboardData(CF_METAFILEPICT);
    if (h) {
        LPMETAFILEPICT p = (LPMETAFILEPICT)GlobalLock(h);
        FARPROC f1 = MakeProcInstance((FARPROC)record, (HINSTANCE)init_regs[5]);
        HDC dc = GetDC(me);
        wsprintf(line, " picture mm %d %d x %d\r\n", p->mm, p->xExt, p->yExt);
        out(line);
        EnumMetaFile(dc, p->hMF, (MFENUMPROC)f1, 0);
        ReleaseDC(me, dc);
        FreeProcInstance(f1);
        GlobalUnlock(h);
    }
    CloseClipboard();
}

/* (3.1's does some of them a moment later) */
static void order(UINT id)
{
    SendMessage(pk, WM_COMMAND, id, 0);
    wait(150);
}

/* Copy Package, if the menu has it */
static BOOL copied(void)
{
    SendMessage(pk, WM_INITMENU, (WPARAM)GetMenu(pk), 0);
    if (GetMenuState(GetMenu(pk), 525, MF_BYCOMMAND) & 3)
        return FALSE;
    SendMessage(pk, WM_COMMAND, 525, 0);
    wait(100);
    return TRUE;
}

static void clear(void)
{
    if (OpenClipboard(me)) { EmptyClipboard(); CloseClipboard(); }
}

/* what is made: through Packager and back */
static void go(const char *name)
{
    static char line[60];
    WORD n = len;
    wsprintf(line, "-- %s\r\n", (LPSTR)name);
    out(line);
    give();
    SendMessage(pk, WM_COMMAND, 515, 0);
    wait(200);
    menu();
    clear();
    if (copied())
        got(n);
    clear();
    len = 0;
}

static void icon(LPCSTR label, LPCSTR file, WORD i) { len = 0; w(2); s(label); s(file); w(i); }
static void file(LPCSTR name, LPCSTR data, WORD n) { WORD i; w(3); d(lstrlen(name) + 1); s(name); d(n); for (i = 0; i < n; i++) b1(data[i]); }

static HWND find(LPCSTR part)
{
    char t[100];
    HWND h;
    int i, n = lstrlen(part);
    for (h = GetWindow(GetDesktopWindow(), GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        GetWindowText(h, t, sizeof t);
        for (i = 0; t[i]; i++) {
            char c = t[i + n];
            t[i + n] = 0;
            if (!lstrcmpi(t + i, part) && IsWindowVisible(h)) return h;
            t[i + n] = c;
            if (!c) break;
        }
    }
    return 0;
}

/* a text file in a package opened, changed on the disk by us, and its program closed */
static void edited(void)
{
    static char line[200], path[144];
    HWND n;
    HFILE f;
    int i, k;
    out("-- opened and taken back\r\n");
    icon("T.TXT", "notepad.exe", 0);
    file("C:\\T.TXT", "before", 6);
    give();
    SendMessage(pk, WM_COMMAND, 515, 0);
    wait(300);
    clear();
    PostMessage(GetTopWindow(pk), WM_LBUTTONDBLCLK, 0, MAKELONG(5, 5));
    for (i = 0, n = 0; i < 40 && !n; i++) { wait(250); n = find("~PKG"); }
    wsprintf(line, " a window: %d\r\n", n != 0);
    out(line);
    if (!n) return;
    /* its title: NAME.EXT, in the temporary directory */
    GetWindowText(n, line, sizeof line);
    for (i = 0; line[i] && line[i] != '~'; i++) ;
    for (k = i; line[k] && line[k] != ' '; k++) ;
    line[k] = 0;
    GetTempFileName(0, "x", 1, path);
    for (k = lstrlen(path); k && path[k - 1] != '\\'; k--) ;
    lstrcpy(path + k, line + i);
    f = _lcreat(path, 0);
    wsprintf(line, " extension %s, written %d\r\n", (LPSTR)path + lstrlen(path) - 4, f != HFILE_ERROR);
    out(line);
    _lwrite(f, "after it all", 12);
    _lclose(f);
    PostMessage(n, WM_CLOSE, 0, 0);
    wait(3000);
    f = _lopen(path, 0);
    wsprintf(line, " the file is still there: %d\r\n", f != HFILE_ERROR);
    out(line);
    if (f != HFILE_ERROR) _lclose(f);
    if (copied())
        got(60);
}

int __cdecl tmain(void)
{
    HINSTANCE inst = (HINSTANCE)init_regs[5];
    static char title[60], line[90];
    int i;
    InitApp(inst);
    me = CreateWindow("STATIC", "PKT", WS_OVERLAPPEDWINDOW, 0, 300, 200, 100, 0, 0, inst, 0);
    native = RegisterClipboardFormat("Native");
    owner = RegisterClipboardFormat("OwnerLink");
    fname = RegisterClipboardFormat("FileName");
    i = (int)WinExec("PACKAGER.EXE C:\\T.TXT", SW_SHOWNORMAL) > 32;
    for (; i && !pk && i < 40; i++) { wait(250); pk = FindWindow("AppClass", NULL); }
    GetWindowText(pk, title, sizeof title);
    wsprintf(line, "PKT start: %d \"%s\"\r\n", pk != 0, (LPSTR)title);
    out(line);
    if (!pk) return 1;
    menu();
    icon("TINY.TXT", "notepad.exe", 0), file("C:\\TINY.TXT", "Hello, Packager!\r\n", 18), go("a file");
    icon("", "notepad.exe", 0), file("C:\\ONE.TXT", "X", 1), go("no label, one byte");
    icon("BIN.DAT", "notepad.exe", 0), file("C:\\BIN.DAT", "\0\1\377\376\0", 5), go("bytes of 0");
    icon("Run Notepad", "progman.exe", 2), w(1), w(0), s("notepad.exe C:\\TINY.TXT"), go("a command");
    icon("A linked file", "notepad.exe", 0), w(1), w(1), s("C:\\TINY.TXT"), go("a link");
    len = 0, w(0), file("C:\\TINY.TXT", "abc", 3), go("no appearance");
    icon("only", "notepad.exe", 0), w(0), go("no content");
    icon("what", "notepad.exe", 0), w(9), go("a content nobody knows");
    icon("TINY.TXT", "notepad.exe", 0), file("C:\\TINY.TXT", "abc", 3), go("before the others");
    order(518), out("deleted\r\n"), menu();
    order(512), out("undone\r\n"), menu();
    order(528), out("the other pane\r\n"), menu();
    order(514), out("its copy\r\n"), got(0);
    order(528);
    order(262), out("new\r\n"), menu();
    /* File Manager's Copy */
    clear();
    i = _lcreat("C:\\T.TXT", 0);
    _lwrite(i, "a text", 6);
    _lclose(i);
    for (i = 515; i <= 516; i++) {
        order(262);
        OpenClipboard(me);
        EmptyClipboard();
        SetClipboardData(fname, block("C:\\T.TXT", 9));
        CloseClipboard();
        out(i == 515 ? "-- a file's name pasted\r\n" : "-- ... linked\r\n");
        menu();
        SendMessage(pk, WM_COMMAND, i, 0);
        wait(200);
        if (copied())
            got(51);
    }
    edited();
    PostMessage(pk, WM_CLOSE, 0, 0);
    wait(1000);
    wsprintf(line, "PKT end: %d\r\n", IsWindow(pk));
    out(line);
    return 0;
}
