/*
 * w32ps.c - W32PS.EXE, a Win32 probe of Win32s's COMCTL32 property sheet
 * (ARCHITECTURE.md 12.23a): a modeless sheet, "Sheet", of two pages from
 * templates in memory (a static text and a check box; an edit), left on
 * the screen to be compared (tests/win32s/ownrun.sh's screen.ppm, 3.1's
 * Win32s against w16's own). C:\W32PS.LOG gets the sheet's answers, its
 * parts' places and the notifications the pages see.
 */
#include <windows.h>
#include <commctrl.h>

/* (no C library: ZeroMemory's) */
void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32PS.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

static void line(const char *what, DWORD v)
{
    char b[96];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

static HWND sheet;

static void place(const char *what, HWND h)
{
    RECT r;
    char b[96];
    if (!h) {
        wsprintfA(b, "%s none\r\n", what);
        put(b);
        return;
    }
    GetWindowRect(h, &r);
    MapWindowPoints(HWND_DESKTOP, sheet, (POINT *)&r, 2);
    wsprintfA(b, "%s %d,%d %dx%d\r\n", what, r.left, r.top, r.right - r.left, r.bottom - r.top);
    put(b);
}

/* a dialog template in memory: WORD-aligned header and items, wide strings */
static WORD *wstr(WORD *p, const char *s)
{
    do
        *p++ = (WORD)(BYTE)*s;
    while (*s++);
    return p;
}

static WORD *align4(WORD *p)
{
    return (WORD *)(((DWORD)p + 3) & ~3UL);
}

static WORD *item(WORD *p, DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls,
                  const char *text)
{
    DLGITEMTEMPLATE *t;
    p = align4(p);
    t = (DLGITEMTEMPLATE *)p;
    t->style = style | WS_CHILD | WS_VISIBLE;
    t->dwExtendedStyle = 0;
    t->x = x;
    t->y = y;
    t->cx = cx;
    t->cy = cy;
    t->id = id;
    p = (WORD *)(t + 1);
    *p++ = 0xFFFF;
    *p++ = cls;
    p = wstr(p, text);
    *p++ = 0;                           /* (no creation data) */
    return p;
}

static WORD tpl[3][256];

static DLGTEMPLATE *page_tpl(int k)
{
    DLGTEMPLATE *t = (DLGTEMPLATE *)align4(tpl[k]);
    WORD *p;
    t->style = WS_CHILD | WS_DISABLED | WS_CAPTION | DS_SETFONT;
    t->dwExtendedStyle = 0;
    t->cdit = k ? 1 : 2;
    t->x = 0;
    t->y = 0;
    t->cx = 180;
    t->cy = 80;
    p = (WORD *)(t + 1);
    *p++ = 0;                           /* no menu */
    *p++ = 0;                           /* the dialog class */
    p = wstr(p, k ? "Second" : "First");
    *p++ = 8;
    p = wstr(p, "MS Sans Serif");
    if (!k) {
        p = item(p, SS_LEFT, 7, 7, 100, 8, 0xFFFF, 0x0082, "Hello");
        item(p, BS_AUTOCHECKBOX | WS_TABSTOP, 7, 20, 60, 10, 100, 0x0080, "Check");
    } else
        item(p, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 7, 7, 100, 12, 101, 0x0081, "");
    return t;
}

/* a plain dialog beside the sheet, no COMCTL32 in it: how Win32s's USER32
   shows a 32-bit dialog of its own (its font's weight, its colours) */
static DLGTEMPLATE *plain_tpl(void)
{
    DLGTEMPLATE *t = (DLGTEMPLATE *)align4(tpl[2]);
    WORD *p;
    t->style = WS_POPUP | WS_CAPTION | WS_VISIBLE | DS_SETFONT;
    t->dwExtendedStyle = 0;
    t->cdit = 3;
    t->x = 240;
    t->y = 190;
    t->cx = 120;
    t->cy = 50;
    p = (WORD *)(t + 1);
    *p++ = 0;
    *p++ = 0;
    p = wstr(p, "Plain");
    *p++ = 8;
    p = wstr(p, "MS Sans Serif");
    p = item(p, SS_LEFT, 7, 7, 100, 8, 0xFFFF, 0x0082, "Hello");
    p = item(p, BS_AUTOCHECKBOX | WS_TABSTOP, 7, 20, 60, 10, 100, 0x0080, "Check");
    item(p, BS_PUSHBUTTON | WS_TABSTOP, 70, 30, 40, 14, IDOK, 0x0080, "OK");
    return t;
}

static BOOL CALLBACK plainproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)h, (void)w, (void)l;
    return m == WM_INITDIALOG;
}

static BOOL CALLBACK pageproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[64];
    (void)w;
    if (m == WM_INITDIALOG) {
        PROPSHEETPAGEA *ps = (PROPSHEETPAGEA *)l;
        wsprintfA(b, "p%ld.init\r\n", ps ? ps->lParam : -1L);
        put(b);
        SetWindowLongA(h, DWL_USER, ps ? ps->lParam : -1L);
        return TRUE;
    }
    if (m == WM_NOTIFY) {
        NMHDR *n = (NMHDR *)l;
        wsprintfA(b, "p%ld.notify %d\r\n", GetWindowLongA(h, DWL_USER), (int)n->code);
        put(b);
        SetWindowLongA(h, DWL_MSGRESULT, 0);
        return TRUE;
    }
    return FALSE;
}

/* a fault's code and place, before Win32s ends the process without a word */
static LONG WINAPI filter(EXCEPTION_POINTERS *x)
{
    line("fault", x->ExceptionRecord->ExceptionCode);
    line("fault.at", (DWORD)x->ExceptionRecord->ExceptionAddress);
    line("fault.esp", x->ContextRecord->Esp);
    line("fault.comctl32", (DWORD)GetModuleHandleA("COMCTL32"));
    line("fault.user32", (DWORD)GetModuleHandleA("USER32"));
    line("fault.kernel32", (DWORD)GetModuleHandleA("KERNEL32"));
    line("fault.exe", (DWORD)GetModuleHandleA(NULL));
    return EXCEPTION_EXECUTE_HANDLER;
}

void w32psmain(void)
{
    PROPSHEETPAGEA pg[2];
    BYTE pages[80];                     /* (the pages at the first version's size, 40) */
    PROPSHEETHEADERA hd;
    HWND tab, cur;
    MSG msg;
    int i;

    CloseHandle(CreateFileA("C:\\W32PS.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    InitCommonControls();
    SetUnhandledExceptionFilter(filter);
    for (i = 0; i < 2; i++) {
        ZeroMemory(&pg[i], sizeof pg[i]);
        pg[i].dwSize = 40;              /* (the first version's size: Win32s's) */
        pg[i].dwFlags = PSP_DLGINDIRECT;
        pg[i].hInstance = GetModuleHandleA(NULL);
        pg[i].pResource = page_tpl(i);
        pg[i].pfnDlgProc = (DLGPROC)pageproc;
        pg[i].lParam = i;
        CopyMemory(pages + 40 * i, &pg[i], 40);
    }
    ZeroMemory(&hd, sizeof hd);
    hd.dwSize = 40;                     /* (the first version's size) */
    hd.dwFlags = PSH_PROPSHEETPAGE | PSH_MODELESS;
    hd.hInstance = GetModuleHandleA(NULL);
    hd.pszCaption = "Sheet";
    hd.nPages = 2;
    hd.nStartPage = 0;
    hd.ppsp = (LPCPROPSHEETPAGEA)pages;
    sheet = (HWND)PropertySheetA(&hd);
    line("ps.sheet", sheet != 0 && sheet != (HWND)-1);
    if (!sheet || sheet == (HWND)-1)
        return;
    {
        RECT r;
        char b[96];
        GetWindowRect(sheet, &r);
        wsprintfA(b, "ps.rect %d,%d %dx%d\r\n", r.left, r.top, r.right - r.left, r.bottom - r.top);
        put(b);
        GetClientRect(sheet, &r);
        wsprintfA(b, "ps.client %dx%d\r\n", r.right, r.bottom);
        put(b);
        GetWindowTextA(sheet, b, sizeof b);
        put("ps.title ");
        put(b);
        put("\r\n");
        line("ps.style", GetWindowLongA(sheet, GWL_STYLE));
        line("ps.exstyle", GetWindowLongA(sheet, GWL_EXSTYLE));
    }
    tab = (HWND)SendMessageA(sheet, PSM_GETTABCONTROL, 0, 0);
    line("ps.tab", tab != 0);
    line("ps.font", SendMessageA(sheet, WM_GETFONT, 0, 0) != 0);
    line("ps.tabfont", tab && SendMessageA(tab, WM_GETFONT, 0, 0) == SendMessageA(sheet, WM_GETFONT, 0, 0));
    line("ps.okfont", SendMessageA(GetDlgItem(sheet, IDOK), WM_GETFONT, 0, 0) ==
                      SendMessageA(sheet, WM_GETFONT, 0, 0));
    if (tab) {
        line("ps.tabs", SendMessageA(tab, TCM_GETITEMCOUNT, 0, 0));
        line("ps.cursel", SendMessageA(tab, TCM_GETCURSEL, 0, 0));
        line("ps.tabid", GetDlgCtrlID(tab));
    }
    place("ps.tabplace", tab);
    cur = (HWND)SendMessageA(sheet, PSM_GETCURRENTPAGEHWND, 0, 0);
    place("ps.page", cur);
    place("ps.ok", GetDlgItem(sheet, IDOK));
    place("ps.cancel", GetDlgItem(sheet, IDCANCEL));
    place("ps.apply", GetDlgItem(sheet, 0x3021));
    place("ps.help", GetDlgItem(sheet, 0x0009));
    line("ps.helpvis", IsWindowVisible(GetDlgItem(sheet, 0x0009)));
    line("ps.applyon", IsWindowEnabled(GetDlgItem(sheet, 0x3021)));
    line("ps.setcur", SendMessageA(sheet, PSM_SETCURSEL, 1, 0));
    line("ps.setcur0", SendMessageA(sheet, PSM_SETCURSEL, 0, 0));
    SendMessageA(sheet, PSM_CHANGED, (WPARAM)SendMessageA(sheet, PSM_GETCURRENTPAGEHWND, 0, 0), 0);
    line("ps.applyon2", IsWindowEnabled(GetDlgItem(sheet, 0x3021)));
    {
        HWND pl = CreateDialogIndirectParamA(GetModuleHandleA(NULL), plain_tpl(), NULL, (DLGPROC)plainproc, 0);
        HFONT f = (HFONT)SendMessageA(pl, WM_GETFONT, 0, 0);
        LOGFONTA lf;
        line("plain", pl != 0);
        ZeroMemory(&lf, sizeof lf);
        GetObjectA(f, sizeof lf, &lf);
        line("plain.weight", lf.lfWeight);
        line("plain.height", lf.lfHeight);
        f = (HFONT)SendMessageA(sheet, WM_GETFONT, 0, 0);
        GetObjectA(f, sizeof lf, &lf);
        line("ps.weight", lf.lfWeight);
    }
    put("W32PS end\r\n");
    while (GetMessageA(&msg, NULL, 0, 0)) {
        if (sheet && PropSheet_IsDialogMessage(sheet, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}
