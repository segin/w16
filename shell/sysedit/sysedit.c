/**
 * @file sysedit.c
 * @brief w16's SYSEDIT.EXE, the System Configuration Editor: SYSTEM.INI,
 * WIN.INI, CONFIG.SYS and AUTOEXEC.BAT in a window each (ARCHITECTURE.md
 * 15.22). Written from a specification of Windows 3.1's and Windows for
 * Workgroups'; what is different on purpose is listed there.
 *
 * Every text field is an EDIT control whose text lies in this program's own
 * local heap (EM_GETHANDLE), all of them together below 64 KB.
 */
#include <windows.h>
#include <drivinit.h>
#include <shellapi.h>
#include "sysedit.h"

/* a document window's extra words */
#define GWW_EDIT        0               /* its text field */
#define GWW_CHANGED     2
#define GWW_PARTIAL     4               /* the file is not all here: never saved over it */
#define TITLE_MAX       130

int FAR PASCAL ShellAbout(HWND owner, LPCSTR name, LPCSTR other, HICON icon);    /* (not in shellapi.h) */

static HINSTANCE inst;
static HWND frame, client, active;      /* active: the active document, or 0 */
static char app[40], findtext[160];
static BOOL matchcase;
static HACCEL keys;

/* ---- messages ---- */

/** @brief A message about a file or a text. @param flags MessageBox's
 *  @param ids its text, with a %s @param arg what goes there @return the button */
static int say(UINT flags, UINT ids, LPCSTR arg)
{
    char fmt[128], text[300];
    LoadString(inst, ids, fmt, sizeof fmt);
    wsprintf(text, fmt, arg);
    return MessageBox(frame, text, app, flags);
}

/* ---- DOS ---- */

static UINT dos_attr(const char __far *name);
#pragma aux dos_attr = "push ds" "mov ds, cx" "mov ax, 4300h" "int 21h" "pop ds" "jnc L1" "xor cx, cx" "L1:" \
    parm [cx dx] value [cx] modify [ax cx];
static UINT dos_rename(const char __far *from, const char __far *to);
#pragma aux dos_rename = "push ds" "mov ds, cx" "mov ah, 56h" "int 21h" "pop ds" "jc L1" "xor ax, ax" "L1:" \
    parm [cx dx] [es di] value [ax] modify [ax cx];

/* ---- files ---- */

/** @brief A file into a new window's text field. When that fails its window
 *         stays, empty. @param name its path @return TRUE if it worked */
static BOOL load(HWND doc, LPSTR name)
{
    HWND edit = (HWND)GetWindowWord(doc, GWW_EDIT);
    OFSTRUCT of;
    HFILE f;
    LONG size;
    HLOCAL h, n;
    char *p;
    UINT got;
    f = OpenFile(name, &of, OF_READ);
    if (f == HFILE_ERROR) {
        say(MB_OK | MB_ICONHAND, IDS_OPEN, name);
        return FALSE;
    }
    size = _llseek(f, 0L, 2);
    _llseek(f, 0L, 0);
    h = (HLOCAL)SendMessage(edit, EM_GETHANDLE, 0, 0L);
    n = size > 60000L ? 0 : LocalReAlloc(h, (UINT)size + 1, LMEM_MOVEABLE | LMEM_ZEROINIT);
    if (!n) {
        _lclose(f);
        SetWindowWord(doc, GWW_PARTIAL, 1);
        say(MB_OK | MB_ICONHAND, IDS_TOOBIG, name);
        return FALSE;
    }
    p = LocalLock(n);
    got = _lread(f, p, (UINT)size);
    if (got == (UINT)HFILE_ERROR)
        got = 0;
    p[got] = 0;
    /* (a zero byte would end the text there) */
    if (got != (UINT)size || lstrlen(p) != (int)got)
        SetWindowWord(doc, GWW_PARTIAL, 1);
    LocalUnlock(n);
    SendMessage(edit, EM_SETHANDLE, (WPARAM)n, 0L);
    _lclose(f);
    SetWindowWord(doc, GWW_CHANGED, 0);
    if (GetWindowWord(doc, GWW_PARTIAL)) {
        say(MB_OK | MB_ICONHAND, IDS_READ, name);
        return FALSE;
    }
    return TRUE;
}

/** @brief A window for a file. */
static void open(LPSTR name)
{
    MDICREATESTRUCT m;
    HWND doc;
    AnsiUpper(name);
    m.szClass = "mpchild"; m.szTitle = name; m.hOwner = inst;
    m.x = m.y = m.cx = m.cy = CW_USEDEFAULT;
    m.style = 0; m.lParam = 0;
    doc = (HWND)LOWORD(SendMessage(client, WM_MDICREATE, 0, (LPARAM)(LPMDICREATESTRUCT)&m));
    if (doc)
        load(doc, name);
}

/** @brief The files, the last one on top: first those only Windows for
 *         Workgroups has, if they are there. */
static void open_all(void)
{
    static const char *const names[] = { "schdplus.ini", "msmail.ini", "protocol.ini", "system.ini", "win.ini" };
    char path[TITLE_MAX + 14];
    OFSTRUCT of;
    int i, n;
    for (i = 0; i < 5; i++) {
        n = GetWindowsDirectory(path, TITLE_MAX - 14);
        if (n && path[n - 1] != '\\')
            path[n++] = '\\';
        lstrcpy(path + n, names[i]);
        if (i < 3 && OpenFile(path, &of, OF_EXIST) == HFILE_ERROR)
            continue;
        open(path);
    }
    lstrcpy(path, "c:\\config.sys");
    open(path);
    lstrcpy(path, "c:\\autoexec.bat");
    open(path);
}

/** @brief Save a document: written to a new file first; then the old one
 *         becomes NAME.SYD and the new one takes its place.
 *  @return TRUE if it is saved */
static BOOL save(HWND doc)
{
    HWND edit = (HWND)GetWindowWord(doc, GWW_EDIT);
    char name[TITLE_MAX], back[TITLE_MAX + 4], temp[144], oem[TITLE_MAX], oem2[TITLE_MAX + 4];
    OFSTRUCT of;
    HFILE f;
    HLOCAL h;
    UINT len, put;
    LPSTR p, dot;
    GetWindowText(doc, name, sizeof name);
    if (GetWindowWord(doc, GWW_PARTIAL)) {
        say(MB_OK | MB_ICONHAND, IDS_READ, name);
        return FALSE;
    }
    AnsiToOem(name, oem);
    if (dos_attr(oem) & 1) {
        say(MB_OK | MB_ICONHAND, IDS_READONLY, name);
        return FALSE;
    }
    lstrcpy(back, name);
    for (p = dot = back; *p; p = AnsiNext(p)) {
        if (*p == '\\')
            dot = back;
        if (*p == '.')
            dot = p;
    }
    lstrcpy(dot == back ? p : dot, ".SYD");
    GetTempFileName((BYTE)(name[0] | TF_FORCEDRIVE), "syd", 0, temp);
    f = OpenFile(temp, &of, OF_CREATE | OF_WRITE);
    if (f == HFILE_ERROR) {
        say(MB_OK | MB_ICONHAND, IDS_CREATE, name);
        return FALSE;
    }
    len = GetWindowTextLength(edit);
    h = (HLOCAL)SendMessage(edit, EM_GETHANDLE, 0, 0L);
    put = len ? _lwrite(f, LocalLock(h), len) : 0;
    if (len)
        LocalUnlock(h);
    if (_lclose(f) || put != len) {
        OpenFile(temp, &of, OF_DELETE);
        say(MB_OK | MB_ICONHAND, IDS_WRITE, name);
        return FALSE;
    }
    AnsiToOem(back, oem2);
    if (OpenFile(name, &of, OF_EXIST) != HFILE_ERROR) {
        OpenFile(back, &of, OF_DELETE);
        if (OpenFile(back, &of, OF_EXIST) != HFILE_ERROR || dos_rename(oem, oem2)) {
            OpenFile(temp, &of, OF_DELETE);
            say(MB_OK | MB_ICONHAND, IDS_BACKUP, name);
            return FALSE;
        }
    }
    AnsiToOem(temp, temp);
    if (dos_rename(temp, oem)) {
        dos_rename(oem2, oem);
        OpenFile(temp, &of, OF_DELETE);
        say(MB_OK | MB_ICONHAND, IDS_WRITE, name);
        return FALSE;
    }
    SetWindowWord(doc, GWW_CHANGED, 0);
    return TRUE;
}

/** @brief May a document go? A changed one is asked about.
 *  @return FALSE: it stays (Cancel, or it could not be saved) */
static BOOL may_close(HWND doc)
{
    char name[TITLE_MAX];
    if (!GetWindowWord(doc, GWW_CHANGED))
        return TRUE;
    GetWindowText(doc, name, sizeof name);
    switch (say(MB_YESNOCANCEL | MB_ICONQUESTION, IDS_CHANGED, name)) {
    case IDYES:
        return save(doc);
    case IDNO:
        return TRUE;
    }
    return FALSE;
}
/** @brief The same for all, the uppermost first. */
static BOOL may_close_all(void)
{
    HWND w;
    for (w = GetWindow(client, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        if (!GetWindow(w, GW_OWNER) && !SendMessage(w, WM_QUERYENDSESSION, 0, 0L))      /* (an icon's title has an owner) */
            return FALSE;
    return TRUE;
}

/* ---- searching ---- */

static char fold(char c) { return matchcase ? c : (char)(WORD)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)c); }

/** @brief Find the text from the selection on, or before it; not round the
 *         end. @param back towards the beginning */
static void find(BOOL back)
{
    HWND edit = active ? (HWND)GetWindowWord(active, GWW_EDIT) : 0;
    DWORD sel;
    HLOCAL h;
    char *t;
    UINT len, n = lstrlen(findtext), at, k;
    BOOL found = FALSE;
    if (!edit || !n)
        return;
    sel = SendMessage(edit, EM_GETSEL, 0, 0L);
    len = GetWindowTextLength(edit);
    h = (HLOCAL)SendMessage(edit, EM_GETHANDLE, 0, 0L);
    t = LocalLock(h);
    at = back ? LOWORD(sel) : HIWORD(sel);
    if (n <= len) {
        if (back && at > len - n + 1)
            at = len - n + 1;
        while (!found && (back ? at > 0 : at <= len - n)) {
            if (back)
                at--;
            for (k = 0; k < n && fold(t[at + k]) == fold(findtext[k]); k++)
                ;
            if (k == n)
                found = TRUE;
            else if (!back)
                at++;
        }
    }
    LocalUnlock(h);
    if (found)
        SendMessage(edit, EM_SETSEL, 0, MAKELPARAM(at, at + n));
    else
        say(MB_OK | MB_ICONEXCLAMATION, IDS_NOTFOUND, findtext);
}

/** @brief The Find box. It ends with 1 (Next), 2 (Previous) or 0. */
BOOL FAR PASCAL __export FindDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    BOOL some;
    if (msg == WM_INITDIALOG) {
        SendDlgItemMessage(dlg, IDC_TEXT, EM_LIMITTEXT, sizeof findtext - 1, 0L);
        SetDlgItemText(dlg, IDC_TEXT, findtext);
        CheckDlgButton(dlg, IDC_CASE, matchcase);
    } else if (msg != WM_COMMAND)
        return FALSE;
    if (msg == WM_INITDIALOG || wp == IDC_TEXT && HIWORD(lp) == EN_CHANGE) {
        some = GetWindowTextLength(GetDlgItem(dlg, IDC_TEXT)) != 0;
        EnableWindow(GetDlgItem(dlg, IDOK), some);
        EnableWindow(GetDlgItem(dlg, IDC_PREV), some);
        return TRUE;
    }
    switch (wp) {
    case IDC_CASE:
        CheckDlgButton(dlg, IDC_CASE, !IsDlgButtonChecked(dlg, IDC_CASE));
        return TRUE;
    case IDOK:
    case IDC_PREV:
        matchcase = IsDlgButtonChecked(dlg, IDC_CASE) != 0;
        GetDlgItemText(dlg, IDC_TEXT, findtext, sizeof findtext);
        EndDialog(dlg, wp == IDOK ? 1 : 2);
        return TRUE;
    case IDCANCEL:
        EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/* ---- printing ---- */

static char prname[80], *prdriver, *prport;     /* WIN.INI's printer */
static int printer;                     /* 0 none, 1 there is one, 2 it can be set up */
static HLOCAL devmode;                  /* Print Setup's */
static BOOL aborted;
static HWND printbox;
typedef int (FAR PASCAL *EXTDEVMODE)(HWND, HMODULE, LPDEVMODE, LPSTR, LPSTR, LPDEVMODE, LPSTR, WORD);

/** @brief The printer's driver. @return it, below 32: none; to be freed */
static HINSTANCE driver(void)
{
    char file[80];
    wsprintf(file, "%s.drv", (LPSTR)prdriver);
    return LoadLibrary(file);
}
/** @brief A device context for the printer. */
static HDC printer_dc(void)
{
    DEVMODE *m = devmode ? (DEVMODE *)LocalLock(devmode) : 0;
    HDC dc;
    if (m && lstrcmpi(m->dmDeviceName, prname)) {       /* another printer's by now */
        LocalUnlock(devmode);
        LocalFree(devmode);
        devmode = 0;
        m = 0;
    }
    dc = CreateDC(prdriver, prname, prport, (LPSTR)(LPDEVMODE)m);
    if (m)
        LocalUnlock(devmode);
    return dc;
}
/** @brief Which printer there is, at the start and when WIN.INI changes. */
static void look_printer(void)
{
    char *p;
    HDC dc;
    HINSTANCE h;
    printer = 0;
    prdriver = prport = "";
    if (!GetProfileString("windows", "device", "", prname, sizeof prname))
        return;
    for (p = prname; *p; p++)
        if (*p == ',') {
            *p = 0;
            if (!*prdriver) prdriver = p + 1; else { prport = p + 1; break; }
        }
    dc = printer_dc();
    if (!dc)
        return;
    DeleteDC(dc);
    printer = 1;
    h = driver();
    if (h >= HINSTANCE_ERROR) {
        if (GetProcAddress(h, "EXTDEVICEMODE"))
            printer = 2;
        FreeLibrary(h);
    }
}
/** @brief Print Setup: the driver's own box. */
static void setup(void)
{
    HINSTANCE h = driver();
    EXTDEVMODE ext;
    HLOCAL n;
    DEVMODE *in = 0, *out;
    int size;
    if (h < HINSTANCE_ERROR)
        return;
    ext = (EXTDEVMODE)GetProcAddress(h, "EXTDEVICEMODE");
    size = ext ? ext(frame, h, 0, prname, prport, 0, 0, 0) : 0;
    if (size > 0 && (n = LocalAlloc(LHND, size)) != 0) {
        out = (DEVMODE *)LocalLock(n);
        if (devmode)
            in = (DEVMODE *)LocalLock(devmode);
        size = ext(frame, h, out, prname, prport, in, 0, in ? DM_IN_BUFFER | DM_IN_PROMPT | DM_OUT_BUFFER : DM_IN_PROMPT | DM_OUT_BUFFER);
        LocalUnlock(n);
        if (in)
            LocalUnlock(devmode);
        if (size == IDOK) {
            if (devmode)
                LocalFree(devmode);
            devmode = n;
        } else
            LocalFree(n);
    }
    FreeLibrary(h);
}
BOOL FAR PASCAL __export PrintDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char fmt[20], text[80];
    (void)wp;
    if (msg == WM_INITDIALOG) {
        SetDlgItemText(dlg, IDC_TITLE, (LPCSTR)lp);
        LoadString(inst, IDS_ONTHE, fmt, sizeof fmt);
        wsprintf(text, fmt, (LPSTR)prname);
        SetDlgItemText(dlg, IDC_DEVICE, text);
        LoadString(inst, IDS_ON, fmt, sizeof fmt);
        wsprintf(text, fmt, (LPSTR)prport);
        SetDlgItemText(dlg, IDC_PORT, text);
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        aborted = TRUE;
        return TRUE;
    }
    return FALSE;
}
BOOL FAR PASCAL __export AbortProc(HDC dc, int code)
{
    MSG m;
    (void)dc, (void)code;
    while (!aborted && PeekMessage(&m, 0, 0, 0, PM_REMOVE))
        if (!IsDialogMessage(printbox, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    return !aborted;
}
/** @brief Print a document, all of it: the printer's own font, from the
 *         paper's edge, nothing above or below. */
static void print(HWND doc)
{
    HWND edit = (HWND)GetWindowWord(doc, GWW_EDIT);
    char title[TITLE_MAX], job[TITLE_MAX + 12], line[256];
    FARPROC boxproc, abortproc;
    DOCINFO di;
    HDC dc;
    int lines = (int)SendMessage(edit, EM_GETLINECOUNT, 0, 0L), i, n, y = 0, dy, page;
    BOOL ok = FALSE;
    GetWindowText(doc, title, sizeof title);
    dc = printer_dc();
    if (!dc) {
        say(MB_OK | MB_ICONEXCLAMATION, IDS_NOPRINT, title);
        return;
    }
    wsprintf(job, "SysEdit - %s", (LPSTR)title);
    job[31] = 0;                        /* (StartDoc's most) */
    dy = HIWORD(GetTextExtent(dc, "CC", 2));
    page = GetDeviceCaps(dc, VERTRES);
    aborted = FALSE;
    boxproc = MakeProcInstance((FARPROC)PrintDlgProc, inst);
    abortproc = MakeProcInstance((FARPROC)AbortProc, inst);
    printbox = CreateDialogParam(inst, MAKEINTRESOURCE(IDD_PRINT), frame, (DLGPROC)boxproc, (LPARAM)(LPSTR)title);
    ShowWindow(printbox, SW_SHOW);
    UpdateWindow(printbox);
    EnableWindow(frame, FALSE);
    SetAbortProc(dc, (ABORTPROC)abortproc);
    di.cbSize = sizeof di; di.lpszDocName = job; di.lpszOutput = 0;
    if (StartDoc(dc, &di) > 0) {
        ok = StartPage(dc) > 0;
        for (i = 0; ok && !aborted && i < lines; i++) {
            if (y + dy > page) {
                ok = EndPage(dc) > 0 && StartPage(dc) > 0;
                y = 0;
            }
            *(WORD *)line = sizeof line;
            n = (int)SendMessage(edit, EM_GETLINE, i, (LPARAM)(LPSTR)line);
            if (ok && n)
                TabbedTextOut(dc, 0, y, line, n, 0, 0, 0);
            y += dy;
        }
        if (ok && !aborted)
            ok = EndPage(dc) > 0 && EndDoc(dc) > 0;
        else
            AbortDoc(dc);
    }
    EnableWindow(frame, TRUE);
    DestroyWindow(printbox);
    DeleteDC(dc);
    FreeProcInstance(boxproc);
    FreeProcInstance(abortproc);
    if (!ok && !aborted)
        say(MB_OK | MB_ICONEXCLAMATION, IDS_NOPRINT, title);
}

/* ---- windows ---- */

/** @brief The menu as it is about to be seen. */
static void menu(HMENU m)
{
    static const UINT any[] = { IDM_SAVE, IDM_ALL, IDM_FIND, IDM_TILE, IDM_CASCADE, IDM_ARRANGE };
    HWND edit = active ? (HWND)GetWindowWord(active, GWW_EDIT) : 0;
    DWORD sel = edit ? SendMessage(edit, EM_GETSEL, 0, 0L) : 0;
    int i;
#define ENABLE(id, when) EnableMenuItem(m, id, (when) ? MF_ENABLED : MF_GRAYED)
    for (i = 0; i < 6; i++)
        ENABLE(any[i], edit);
    ENABLE(IDM_PRINT, edit && printer >= 1);
    ENABLE(IDM_SETUP, edit && printer >= 2);
    ENABLE(IDM_UNDO, edit && SendMessage(edit, EM_CANUNDO, 0, 0L));
    ENABLE(IDM_CUT, HIWORD(sel) != LOWORD(sel));
    ENABLE(IDM_COPY, HIWORD(sel) != LOWORD(sel));
    ENABLE(IDM_CLEAR, HIWORD(sel) != LOWORD(sel));
    ENABLE(IDM_PASTE, edit && IsClipboardFormatAvailable(CF_TEXT));
    ENABLE(IDM_NEXT, edit && findtext[0]);
    ENABLE(IDM_PREV, edit && findtext[0]);
}

/** @brief A menu item, or a key that stands for one. @return FALSE: none of ours */
static BOOL command(UINT id)
{
    HWND edit = active ? (HWND)GetWindowWord(active, GWW_EDIT) : 0;
    FARPROC p;
    int r;
    switch (id) {
    case IDM_EXIT:
        SendMessage(frame, WM_CLOSE, 0, 0L);
        return TRUE;
    case IDM_ABOUT: {
        char name[20];
        LoadString(inst, IDS_NAME, name, sizeof name);
        ShellAbout(frame, name, "", LoadIcon(inst, MAKEINTRESOURCE(1)));
        return TRUE;
    }
    case IDM_SAVE: if (edit) save(active); return TRUE;
    case IDM_PRINT: if (edit && printer >= 1) print(active); return TRUE;
    case IDM_SETUP: if (edit && printer >= 2) setup(); return TRUE;
    case IDM_UNDO: if (edit) SendMessage(edit, EM_UNDO, 0, 0L); return TRUE;
    case IDM_CUT: if (edit) SendMessage(edit, WM_CUT, 0, 0L); return TRUE;
    case IDM_COPY: if (edit) SendMessage(edit, WM_COPY, 0, 0L); return TRUE;
    case IDM_PASTE: if (edit) SendMessage(edit, WM_PASTE, 0, 0L); return TRUE;
    case IDM_CLEAR: if (edit) SendMessage(edit, EM_REPLACESEL, 0, (LPARAM)(LPSTR)""); return TRUE;
    case IDM_ALL: if (edit) SendMessage(edit, EM_SETSEL, 0, MAKELPARAM(0, 0xFFFF)); return TRUE;
    case IDM_FIND:
        if (!edit)
            return TRUE;
        p = MakeProcInstance((FARPROC)FindDlgProc, inst);
        r = DialogBox(inst, MAKEINTRESOURCE(IDD_FIND), frame, (DLGPROC)p);
        FreeProcInstance(p);
        if (r > 0)
            find(r == 2);
        return TRUE;
    case IDM_NEXT: find(FALSE); return TRUE;
    case IDM_PREV: find(TRUE); return TRUE;
    case IDM_TILE: SendMessage(client, WM_MDITILE, 0, 0L); return TRUE;
    case IDM_CASCADE: SendMessage(client, WM_MDICASCADE, 0, 0L); return TRUE;
    case IDM_ARRANGE: SendMessage(client, WM_MDIICONARRANGE, 0, 0L); return TRUE;
    }
    return FALSE;
}

LRESULT FAR PASCAL __export FrameProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    CLIENTCREATESTRUCT cc;
    switch (msg) {
    case WM_CREATE:
        cc.hWindowMenu = GetSubMenu(GetMenu(w), 3);
        cc.idFirstChild = IDM_CHILD;
        client = CreateWindow("mdiclient", 0, WS_CHILD | WS_CLIPCHILDREN | WS_VSCROLL | WS_HSCROLL,
                              0, 0, 0, 0, w, (HMENU)ID_EDIT, inst, (LPSTR)(LPCLIENTCREATESTRUCT)&cc);
        if (!client)
            return -1;
        ShowWindow(client, SW_SHOW);
        return 0;
    case WM_INITMENU:
        menu((HMENU)wp);
        return 0;
    case WM_COMMAND:
        if (command(wp))
            return 0;
        break;
    case WM_WININICHANGE:
    case WM_DEVMODECHANGE:
        look_printer();
        break;
    case WM_QUERYENDSESSION:
        return may_close_all();
    case WM_CLOSE:
        if (may_close_all())
            DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefFrameProc(w, client, msg, wp, lp);
}

LRESULT FAR PASCAL __export ChildProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND edit = (HWND)GetWindowWord(w, GWW_EDIT);
    switch (msg) {
    case WM_CREATE:
        edit = CreateWindow("edit", 0, WS_CHILD | WS_VISIBLE | WS_MAXIMIZE | WS_VSCROLL | WS_HSCROLL
                            | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL, 0, 0, 0, 0, w, (HMENU)ID_EDIT, inst, 0);
        if (!edit)
            return -1;
        SetWindowWord(w, GWW_EDIT, (WORD)edit);
        SetFocus(edit);
        break;
    case WM_MDIACTIVATE:
        active = wp ? w : 0;
        break;
    case WM_SETFOCUS:
        SetFocus(edit);
        break;
    case WM_SIZE:
        MoveWindow(edit, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        break;
    case WM_COMMAND:
        if (wp == ID_EDIT && HIWORD(lp) == EN_CHANGE)
            SetWindowWord(w, GWW_CHANGED, 1);
        else if (wp == ID_EDIT && (HIWORD(lp) == EN_ERRSPACE || HIWORD(lp) == EN_MAXTEXT))
            MessageBeep(0);
        return 0;
    case WM_QUERYENDSESSION:
        return may_close(w);
    case WM_CLOSE:
        if (!may_close(w))
            return 0;
        break;
    case WM_DESTROY:
        if (active == w)
            active = 0;
        break;
    }
    return DefMDIChildProc(w, msg, wp, lp);
}

/* ---- the start ---- */

/** @brief The first copy's window again. */
static void show_first(HINSTANCE first)
{
    HWND popup;
    GetInstanceData(first, (BYTE NEAR *)&frame, sizeof frame);
    if (!IsWindow(frame))
        return;
    popup = GetLastActivePopup(frame);
    BringWindowToTop(frame);
    if (IsIconic(frame))
        ShowWindow(frame, SW_RESTORE);
    else
        SetActiveWindow(popup);
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE hprev, LPSTR cmd, int show)
{
    typedef void (FAR PASCAL *PENAPP)(WORD, BOOL);
    HMODULE pen = (HMODULE)GetSystemMetrics(SM_PENWINDOWS);
    PENAPP penapp = pen ? (PENAPP)GetProcAddress(pen, "RegisterPenApp") : 0;
    WNDCLASS c;
    MSG m;
    (void)cmd;
    inst = hi;
    if (hprev) {
        show_first(hprev);
        return 0;
    }
    LoadString(hi, IDS_APP, app, sizeof app);
    c.style = 0; c.lpfnWndProc = FrameProc; c.cbClsExtra = c.cbWndExtra = 0; c.hInstance = hi;
    c.hIcon = LoadIcon(hi, MAKEINTRESOURCE(1)); c.hCursor = LoadCursor(0, IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_APPWORKSPACE + 1); c.lpszMenuName = MAKEINTRESOURCE(1); c.lpszClassName = "mpframe";
    if (!RegisterClass(&c))
        return 0;
    c.lpfnWndProc = ChildProc; c.cbWndExtra = 8; c.hIcon = LoadIcon(hi, MAKEINTRESOURCE(2));
    c.lpszMenuName = 0; c.lpszClassName = "mpchild";
    if (!RegisterClass(&c))
        return 0;
    if (penapp)
        penapp(1, TRUE);
    look_printer();
    keys = LoadAccelerators(hi, MAKEINTRESOURCE(1));
    frame = CreateWindow("mpframe", app, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, 0, 0, hi, 0);
    if (!frame)
        return 0;
    ShowWindow(frame, show);
    UpdateWindow(frame);
    open_all();
    while (GetMessage(&m, 0, 0, 0))
        if (!TranslateMDISysAccel(client, &m) && !TranslateAccelerator(frame, keys, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    if (penapp)
        penapp(1, FALSE);
    return m.wParam;
}
