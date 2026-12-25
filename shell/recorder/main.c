/**
 * @file main.c
 * @brief w16 Recorder (RECORDER.EXE): the window with the macros, its
 * menus, recording and playing (the work is RECORDER.DLL's: rec.h), the
 * command line (ARCHITECTURE.md 15.26).
 */
#include "recorder.h"
#ifndef WM_ICONERASEBKGND
#define WM_ICONERASEBKGND 0x0027
#endif

HINSTANCE hinst;
HWND hmain, hlist;
MACRO FAR *macros;
int nmacros;
BOOL dirty;
char filename[144];
WORD defflags;
int defmouse;

static HICON hicon;
static BOOL usekeys = TRUE, usebreak = TRUE, minimize = TRUE;
static MACRO rec;                       /* the one being recorded */
static BOOL recording, pausing, shown = TRUE;
static HWND before;                     /* active when Recorder's icon was chosen */
static WORD wanted, wantmem;            /* a window the library waits for */
static int wanthow;
static DWORD wantuntil;
static HWND found;

int say(HWND h, int id, LPCSTR arg, UINT flags)
{
    char f[256], b[420], t[40];
    LoadString(hinst, id, f, sizeof f);
    wsprintf(b, f, arg ? arg : (LPCSTR)"");
    LoadString(hinst, flags & MB_ICONMASK || flags & MB_TYPEMASK ? S_TITLE : S_ERROR, t, sizeof t);
    return MessageBox(h, b, t, flags);
}
void set_title(void)
{
    char b[200], u[20];
    LPSTR p, q;
    for (p = q = filename; *p; p++)
        if (*p == '\\' || *p == ':')
            q = p + 1;
    LoadString(hinst, S_UNTITLED, u, sizeof u);
    wsprintf(b, "Recorder - %s", filename[0] ? q : (LPSTR)u);
    SetWindowText(hmain, b);
}
void show_list(int sel)
{
    char b[100];
    int i;
    SendMessage(hlist, WM_SETREDRAW, 0, 0L);
    SendMessage(hlist, LB_RESETCONTENT, 0, 0L);
    for (i = 0; i < nmacros; i++) {
        key_text(macros[i].key, macros[i].flags, b);
        lstrcat(b, "\t");
        lstrcat(b, macros[i].name);
        SendMessage(hlist, LB_ADDSTRING, 0, (LPARAM)(LPSTR)b);
    }
    EnableWindow(hlist, nmacros != 0);
    if (nmacros)
        SendMessage(hlist, LB_SETCURSEL, sel < nmacros ? sel : nmacros - 1, 0L);
    SendMessage(hlist, WM_SETREDRAW, 1, 0L);
    InvalidateRect(hlist, NULL, TRUE);
    if (nmacros && GetActiveWindow() == hmain)
        SetFocus(hlist);
}
BYTE new_id(void)
{
    int id, i;
    for (id = 1; id < 256; id++) {
        for (i = 0; i < nmacros && macros[i].id != id; i++) ;
        if (i == nmacros)
            return (BYTE)id;
    }
    return 0;
}
void free_macro(MACRO FAR *m)
{
    if (m->code) GlobalFree(m->code);
    if (m->text) GlobalFree(m->text);
    m->code = m->text = NULL;
}
void all_keys(void)
{
    int i;
    DelHotKey(0, 0);
    for (i = 0; i < nmacros; i++)
        if (macros[i].key)
            AddHotKey(macros[i].key, macros[i].flags & MF_KEYS_, macros[i].id);
}
BOOL add_macro(MACRO FAR *m)
{
    if (nmacros == MAXMACROS)
        return FALSE;
    m->id = new_id();
    macros[nmacros++] = *m;
    if (m->key)
        AddHotKey(m->key, m->flags & MF_KEYS_, m->id);
    return TRUE;
}
int by_key(BYTE key, WORD flags, int except)
{
    int i;
    for (i = 0; i < nmacros; i++)
        if (i != except && macros[i].key == key && !((macros[i].flags ^ flags) & MF_KEYS_))
            return i;
    return -1;
}
int by_name(LPCSTR name, int except)
{
    int i;
    for (i = 0; i < nmacros; i++)
        if (i != except && !macros[i].key && !lstrcmpi(macros[i].name, name))
            return i;
    return -1;
}

/* ---- files ---- */

static BOOL save(BOOL as)
{
    char n[144];
    if (!as && filename[0])
        return file_save(filename);
    return ask_name(1, n) && file_save(n);
}
/** @brief Changes saved, or not wanted. @return FALSE: the user stays */
static BOOL leave(void)
{
    char u[20];
    int r;
    if (!dirty || !nmacros && !filename[0])
        return TRUE;
    LoadString(hinst, S_UNTITLED, u, sizeof u);
    r = say(hmain, S_CHANGED, filename[0] ? filename : (LPSTR)u, MB_YESNOCANCEL | MB_ICONEXCLAMATION);
    return r == IDNO || r == IDYES && save(FALSE);
}

/* ---- recording ---- */

static void blink(BOOL on)
{
    if (on)
        SetTimer(hmain, 1, 500, NULL);
    else {
        KillTimer(hmain, 1);
        InvalidateRect(hmain, NULL, TRUE);
    }
    shown = TRUE;
}
static void begin_record(void)
{
    HGLOBAL h;
    int mouse = defmouse, i;
    if (nmacros == MAXMACROS) {
        say(hmain, S_TOOMANY, NULL, MB_OK);
        return;
    }
    for (i = 0; i < sizeof rec; i++)
        ((char *)&rec)[i] = 0;
    rec.flags = defflags | MF_CTRL_;
    if (!dlg_record(&rec, &mouse))
        return;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, 50 * sizeof(RECEVENT));
    if (!h) {
        say(hmain, E_NOMEMORY, NULL, MB_OK);
        free_macro(&rec);
        return;
    }
    ShowWindow(hmain, SW_MINIMIZE);
    recording = TRUE;
    pausing = FALSE;
    before = NULL;
    blink(TRUE);
    StartRecord(h, mouse, rec.flags);
}
static void back(void)
{
    if (before && IsWindow(before))
        BringWindowToTop(before);
    before = NULL;
}
static void end_record(BOOL keep)
{
    RECORDED r;
    int e = StopRecord(&r, keep);
    recording = FALSE;
    blink(FALSE);
    if (!keep) {
        free_macro(&rec);
        return;
    }
    if (e) {
        say(hmain, e, NULL, MB_OK | MB_ICONEXCLAMATION);
        free_macro(&rec);
        return;
    }
    rec.code = r.h; rec.cb = r.cb; rec.flags = r.flags; rec.cx = r.cx; rec.cy = r.cy;
    add_macro(&rec);
    dirty = TRUE;
    show_list(nmacros - 1);
}
/** @brief Recording pauses. @param why 0 Ctrl+Break, 1 Recorder's icon, else an error */
static void paused(WORD why)
{
    if (!recording || pausing)
        return;
    pausing = TRUE;
    SuspendRecord(TRUE);
    KillTimer(hmain, 1);
    switch (dlg_paused(why)) {
    case ID_RESUME:
        back();
        blink(TRUE);
        SuspendRecord(FALSE);
        break;
    case ID_CANCELREC:
        end_record(FALSE);
        back();
        break;
    default:
        end_record(TRUE);
        back();
    }
    pausing = FALSE;
}

/* ---- playing ---- */

static void play(int i)
{
    int e;
    if (i < 0 || i >= nmacros || recording)
        return;
    if (minimize && !IsIconic(hmain))
        ShowWindow(hmain, SW_MINIMIZE);
    e = StartPlayback(macros[i].code, macros[i].id);
    if (e)
        say(hmain, e, NULL, MB_OK);
}
BOOL CALLBACK __export LookAt(HWND h, LPARAM l)
{
    char id[210];
    if (h == hmain || !IsWindowVisible(h))
        return TRUE;
    WindowId(h, id);
    if (lstrcmpi(id, (LPCSTR)l))
        return TRUE;
    found = h;
    return FALSE;
}
/** @brief The window the library wants, to the top; once more in a while if
 *         it is not there yet. */
static void look(void)
{
    LPSTR p = GlobalLock((HGLOBAL)wantmem), name;
    if (!p)
        return;
    name = p + ((RECEVENT FAR *)(p + wanted))->win;
    found = NULL;
    if (name[0] == '\r')
        found = GetDesktopWindow();
    else
        EnumWindows((WNDENUMPROC)LookAt, (LPARAM)name);
    GlobalUnlock((HGLOBAL)wantmem);
    if (!found && GetTickCount() < wantuntil) {
        SetTimer(hmain, 2, 200, NULL);
        return;
    }
    KillTimer(hmain, 2);
    if (found && found != GetDesktopWindow() && wanthow) {
        if (IsIconic(found) && wanthow == 2)
            ShowWindow(found, SW_RESTORE);
        BringWindowToTop(found);
    }
    wantmem = 0;
    SetPBWindow(found);
}
static void play_failed(WORD error, WORD at, BYTE id)
{
    char b[300], t[40], n[60];
    int i;
    for (i = 0; i < nmacros && macros[i].id != id; i++) ;
    n[0] = 0;
    if (i < nmacros) {
        key_text(macros[i].key, macros[i].flags, n);
        if (!n[0])
            lstrcpy(n, macros[i].name);
    }
    LoadString(hinst, error, b, sizeof b - 80);
    wsprintf(b + lstrlen(b), "\n\nMacro: %s\nEvent: %u", (LPSTR)n, at / (WORD)sizeof(RECEVENT));
    LoadString(hinst, S_ABORTED, t, sizeof t);
    MessageBox(hmain, b, t, MB_OK | MB_ICONEXCLAMATION);
}

/* ---- the command line ---- */

/** @brief The next word; {} keep blanks together. @return FALSE: no more */
static BOOL word(LPSTR *p, char *to)
{
    int n = 0;
    BOOL in = FALSE;
    while (**p == ' ' || **p == '\t') (*p)++;
    if (!**p)
        return FALSE;
    while (**p && (in || **p != ' ' && **p != '\t')) {
        if (**p == '{') in = TRUE;
        if (**p == '}') in = FALSE;
        if (n < 79) to[n++] = **p;
        (*p)++;
    }
    to[n] = 0;
    return TRUE;
}
/** @brief "^{F2}". @return FALSE: not a key */
static BOOL parse_key(char *s, BYTE *key, WORD *flags)
{
    WORD f;
    int n;
    for (*flags = 0; *s == '^' || *s == '%' || *s == '+'; s++) {
        f = *s == '^' ? MF_CTRL_ : *s == '%' ? MF_ALT_ : MF_SHIFT_;
        if (*flags & f)
            return FALSE;
        *flags |= f;
    }
    n = lstrlen(s);
    if (*s == '{' && n > 2 && s[n - 1] == '}') {
        s[n - 1] = 0;
        s++;
    }
    return (*key = key_find(s)) != 0;
}
static void command_line(LPSTR p)
{
    char w[80], file[80], keytext[80];
    BYTE key = 0;
    WORD flags = 0;
    int i;
    file[0] = keytext[0] = 0;
    while (word(&p, w)) {
        if (w[0] == '-' && (w[1] == 'h' || w[1] == 'H') && !keytext[0]) {
            lstrcpy(keytext, w + 2);
            if (keytext[0] || word(&p, keytext)) {
                lstrcpy(w, keytext);
                if (parse_key(w, &key, &flags))
                    continue;
                lstrcpy(w, keytext);
            }
        } else if (w[0] != '-' && !file[0]) {
            lstrcpy(file, w);
            continue;
        }
        say(hmain, S_CMDLINE, w, MB_OK);
        return;
    }
    if (key && !file[0]) {
        say(hmain, S_KEYNEEDSFILE, NULL, MB_OK);
        return;
    }
    if (!file[0] || !leave())
        return;
    for (i = 0; file[i] && file[i] != '.'; i++) ;
    if (!file[i] && i < 75)
        lstrcat(file, ".REC");
    if (!file_load(file, FALSE) || !key)
        return;
    i = by_key(key, flags, -1);
    if (i < 0) {
        say(hmain, S_KEYNOTINFILE, keytext, MB_OK);
        return;
    }
    ShowWindow(hmain, SW_MINIMIZE);
    play(i);
}

/* ---- the window ---- */

static void command(WORD id, LPARAM l)
{
    char n[144];
    int i = (int)SendMessage(hlist, LB_GETCURSEL, 0, 0L);
    switch (id) {
    case CM_NEW:
        if (leave()) {
            clear_all();
            filename[0] = 0;
            dirty = FALSE;
            set_title();
            show_list(0);
        }
        break;
    case CM_OPEN: if (leave() && ask_name(0, n)) file_load(n, FALSE); break;
    case CM_SAVE: save(FALSE); break;
    case CM_SAVEAS: save(TRUE); break;
    case CM_MERGE: if (ask_name(2, n)) file_load(n, TRUE); break;
    case CM_EXIT: SendMessage(hmain, WM_CLOSE, 0, 0L); break;
    case CM_LIST:
        if (HIWORD(l) != LBN_DBLCLK)
            break;
        /* fall through */
    case CM_RUN: play(i); break;
    case CM_RECORD: begin_record(); break;
    case CM_DELETE:
        if (i < 0 || i >= nmacros)
            break;
        key_text(macros[i].key, macros[i].flags, n);
        if (say(hmain, S_DELETE, macros[i].key ? (LPSTR)n : macros[i].name, MB_OKCANCEL | MB_ICONEXCLAMATION) == IDOK) {
            free_macro(&macros[i]);
            for (nmacros--; i < nmacros; i++)
                macros[i] = macros[i + 1];
            all_keys();
            dirty = TRUE;
            show_list((int)SendMessage(hlist, LB_GETCURSEL, 0, 0L));
        }
        break;
    case CM_PROPS:
        if (i < 0 || i >= nmacros)
            break;
        if (GetKeyState(VK_SHIFT) < 0)
            dlg_events(i);
        else if (dlg_props(i)) {
            all_keys();
            dirty = TRUE;
            show_list(i);
        }
        break;
    case CM_KEYS: EnaHotKeys(usekeys = !usekeys); break;
    case CM_BREAK: EnableBreak(usebreak = !usebreak); break;
    case CM_MINIMIZE: minimize = !minimize; break;
    case CM_PREFS: dlg_prefs(); break;
    case CM_HELP: WinHelp(hmain, "RECORDER.HLP", HELP_INDEX, 0L); break;
    case CM_HELPSEARCH: WinHelp(hmain, "RECORDER.HLP", HELP_PARTIALKEY, (DWORD)(LPSTR)""); break;
    case CM_HELPHELP: WinHelp(hmain, NULL, HELP_HELPONHELP, 0L); break;
    case CM_ABOUT: ShellAbout(hmain, "Recorder", "", hicon); break;
    case CM_CMDLINE: {
        HGLOBAL h = (HGLOBAL)LOWORD(l);
        char b[300];
        LPSTR p = GlobalLock(h), q;
        if (!p)
            break;
        /* its directory, a blank, the line */
        lstrcpyn(b, p, sizeof b);
        GlobalUnlock(h);
        for (q = b; *q && *q != ' '; q++) ;
        if (*q) *q++ = 0;
        n[0] = 0;
        if (*q && !recording)
            command_line(q);
        break;
    }
    }
}
LRESULT CALLBACK __export WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE: {
        int tab = 112;
        hmain = h;
        hlist = CreateWindow("ListBox", "", WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_BORDER | WS_GROUP | WS_TABSTOP | LBS_NOTIFY | LBS_USETABSTOPS | LBS_NOINTEGRALHEIGHT,
            0, 0, 0, 0, h, (HMENU)CM_LIST, hinst, NULL);
        SendMessage(hlist, LB_SETTABSTOPS, 1, (LPARAM)(int FAR *)&tab);
        return 0;
    }
    case WM_SIZE:
        if (w != SIZE_MINIMIZED)
            MoveWindow(hlist, -1, -1, LOWORD(l) + 2, HIWORD(l) + 2, TRUE);
        return 0;
    case WM_SETFOCUS:
        if (IsWindowEnabled(hlist) && !IsIconic(h))
            SetFocus(hlist);
        return 0;
    case WM_INITMENU: {
        UINT any = nmacros ? MF_ENABLED : MF_GRAYED;
        HMENU u = (HMENU)w;
        EnableMenuItem(u, CM_SAVE, nmacros || filename[0] ? MF_ENABLED : MF_GRAYED);
        EnableMenuItem(u, CM_SAVEAS, any);
        EnableMenuItem(u, CM_RUN, any);
        EnableMenuItem(u, CM_DELETE, any);
        EnableMenuItem(u, CM_PROPS, any);
        CheckMenuItem(u, CM_KEYS, usekeys ? MF_CHECKED : MF_UNCHECKED);
        CheckMenuItem(u, CM_BREAK, usebreak ? MF_CHECKED : MF_UNCHECKED);
        CheckMenuItem(u, CM_MINIMIZE, minimize ? MF_CHECKED : MF_UNCHECKED);
        return 0;
    }
    case WM_COMMAND:
        command(w, l);
        return 0;
    case WM_ACTIVATE:
        if (w && recording && !pausing && LOWORD(l) && LOWORD(l) != (WORD)h) {
            before = (HWND)LOWORD(l);
            PostMessage(h, WM_RECBREAK, 1, 0L);
        }
        break;
    case WM_QUERYOPEN:
        return !recording;
    /* the icon is ours to draw: it blinks while recording */
    case WM_ERASEBKGND:
        if (IsIconic(h))
            return DefWindowProc(h, WM_ICONERASEBKGND, w, l);
        break;
    case WM_PAINT:
        if (IsIconic(h)) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            DefWindowProc(h, WM_ICONERASEBKGND, (WPARAM)dc, 0L);
            if (shown)
                DrawIcon(dc, 0, 0, hicon);
            EndPaint(h, &ps);
            return 0;
        }
        break;
    case WM_QUERYDRAGICON:
        return (LRESULT)hicon;
    case WM_TIMER:
        if (w == 2)
            look();
        else if (recording) {
            shown = !shown;
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    case WM_RECBREAK:
        if (!before)
            before = GetActiveWindow();
        paused(w);
        return 0;
    case WM_RECFAILED:
        if (recording)
            end_record(FALSE);
        say(h, w, NULL, MB_OK);
        return 0;
    case WM_PLAYKEY:
        Wait(FALSE);
        w = by_key((BYTE)(LOWORD(l) == VK_PAUSE ? VK_NUMLOCK : LOWORD(l)), HIWORD(l), -1);
        play((int)w);
        return 0;
    case WM_WANTWINDOW:
        wanted = LOWORD(l);
        wantmem = HIWORD(l);
        wanthow = w;
        wantuntil = GetTickCount() + 9000;
        look();
        return 0;
    case WM_PLAYERROR:
        play_failed(w, LOWORD(l), (BYTE)HIWORD(l));
        return 0;
    case WM_PLAYSTOPPED:
        say(h, S_STOPPED, NULL, MB_OK | MB_ICONEXCLAMATION);
        return 0;
    case WM_PLAYDONE:
        return 0;
    case WM_QUERYENDSESSION:
        return leave();
    case WM_CLOSE:
        if (recording)
            end_record(FALSE);
        if (leave())
            DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        CloseRDLL();
        clear_all();
        WinHelp(h, "RECORDER.HLP", HELP_QUIT, 0L);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS c;
    HACCEL acc;
    HGLOBAL h;
    MSG m;
    if (prev && (hmain = FindWindow("Recorder", NULL)) != NULL) {
        if (*cmd) {
            h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, 300);
            if (h) {
                LPSTR p = GlobalLock(h);
                OFSTRUCT of;
                OpenFile(".", &of, OF_PARSE);
                lstrcpy(p, (LPCSTR)of.szPathName);
                lstrcat(p, " ");
                lstrcpyn(p + lstrlen(p), cmd, 140);
                GlobalUnlock(h);
                SendMessage(hmain, WM_COMMAND, CM_CMDLINE, MAKELPARAM(h, 0));
                GlobalFree(h);
            }
        } else {
            if (IsIconic(hmain))
                ShowWindow(hmain, SW_RESTORE);
            BringWindowToTop(hmain);
        }
        return 0;
    }
    hinst = hi;
    hicon = LoadIcon(hi, MAKEINTRESOURCE(IDI_REC));
    c.style = CS_HREDRAW | CS_VREDRAW; c.lpfnWndProc = WndProc; c.cbClsExtra = c.cbWndExtra = 0;
    c.hInstance = hi; c.hIcon = NULL; c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); c.lpszMenuName = MAKEINTRESOURCE(IDM_REC); c.lpszClassName = "Recorder";
    if (!RegisterClass(&c))
        return 1;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)MAXMACROS * sizeof(MACRO));
    if (!h)
        return 1;
    macros = (MACRO FAR *)GlobalLock(h);
    if (!CreateWindow("Recorder", "", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, NULL, NULL, hi, NULL))
        return 1;
    if (InitRDLL(hmain, TRUE) != DLLVERSION) {
        say(hmain, S_BADDLL, NULL, MB_OK);
        return 1;
    }
    read_prefs();
    set_title();
    acc = LoadAccelerators(hi, MAKEINTRESOURCE(IDA_REC));
    ShowWindow(hmain, show);
    UpdateWindow(hmain);
    command_line(cmd);
    while (GetMessage(&m, NULL, 0, 0))
        if (!TranslateAccelerator(hmain, acc, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    return m.wParam;
}
