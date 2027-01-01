/**
 * @file main.c
 * @brief w16 Terminal: the frame window, the menus, settings files, the
 * function keys' bar and the clock (ARCHITECTURE.md 15.38).
 *
 * The port is looked at by a timer, and as often as possible while a file is
 * transferred. busy says what is under way; poll() carries it on.
 */
#include "terminal.h"

#define TIMER_POLL  1
#define TIMER_CLOCK 2

HINSTANCE hinst;
HWND hwndMain, hwndTerm, hwndStat;
static HWND hwndKeys;
static HFONT hfontBar;
char szApp[] = "Terminal";
static char szHelp[] = "TERMINAL.HLP";
TBYTE trm[TRM_SIZE];
BOOL dirty, echo_printer;
int busy, level;
static char file[128];                  /* the settings' file, "" none yet */
static BOOL stopwatch;
static DWORD watch0;

/* ---- small things ---- */

void mem_zero(void FAR *p, int n)
{
    BYTE FAR *b = p;
    while (n-- > 0)
        *b++ = 0;
}

BOOL mem_differ(const void FAR *a, const void FAR *b, int n)
{
    const BYTE FAR *p = a, FAR *q = b;
    while (n-- > 0)
        if (*p++ != *q++)
            return TRUE;
    return FALSE;
}

void say(LPCSTR text, UINT how)
{
    MessageBox(hwndMain, text, szApp, MB_OK | how);
}

/** @brief A dialog in the middle of the window, as far as the screen goes. */
void center(HWND dlg)
{
    RECT d, m;
    int x, y;
    GetWindowRect(dlg, &d);
    GetWindowRect(hwndMain, &m);
    x = (m.left + m.right - (d.right - d.left)) / 2;
    y = (m.top + m.bottom - (d.bottom - d.top)) / 2;
    if (x > GetSystemMetrics(SM_CXSCREEN) - (d.right - d.left))
        x = GetSystemMetrics(SM_CXSCREEN) - (d.right - d.left);
    if (y > GetSystemMetrics(SM_CYSCREEN) - (d.bottom - d.top))
        y = GetSystemMetrics(SM_CYSCREEN) - (d.bottom - d.top);
    SetWindowPos(dlg, NULL, x < 0 ? 0 : x, y < 0 ? 0 : y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/** @brief Runs a dialog. @return what it ended with */
int run_dialog(int id, FARPROC proc)
{
    FARPROC p = MakeProcInstance(proc, hinst);
    int r = DialogBox(hinst, MAKEINTRESOURCE(id), hwndMain, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}

static void title(void)
{
    char s[160], full[128];
    LPSTR p = full, b = full;
    lstrcpy(full, file);
    for (; *p; p = AnsiNext(p))
        if (*p == '\\' || *p == ':')
            b = p + 1;
    wsprintf(s, "%s - %s", (LPSTR)szApp, *file ? (LPSTR)b : (LPSTR)"(Untitled)");
    SetWindowText(hwndMain, s);
}

/** @brief Something begins or has ended: the transfer's bar. */
void set_busy(int what)
{
    BOOL bar = what >= BUSY_TEXTSEND && what <= BUSY_BINARY && what != BUSY_PASTE;
    busy = what;
    if (!hwndStat || (IsWindowVisible(hwndStat) != 0) == bar)
        return;
    ShowWindow(hwndStat, bar ? SW_SHOW : SW_HIDE);
    layout();
    InvalidateRect(hwndTerm, NULL, TRUE);
    view_bars();
}

/* ---- what comes in ---- */

/** @brief Takes what the port has, and carries on what is under way. */
void poll(void)
{
    static BOOL within;
    static TBYTE b[512];
    int n, i, k;
    if (within)
        return;
    within = TRUE;
    for (k = 0; k < 4 && (n = comm_read(b, sizeof b)) > 0; k++) {
        if (busy == BUSY_BINARY) {
            binary_take(b, n);
            continue;
        }
        if (trm[T_PARITY] != 0x29 || trm[T_DATABITS] < 0x19)
            for (i = 0; i < n; i++)
                b[i] &= 0x7F;
        text_take(b, n);
        if (busy == BUSY_DIAL)
            dial_take(b, n);
        if (echo_printer)
            print_take(b, n);
        view_take(b, n);
    }
    if (busy == BUSY_BINARY)            /* (time goes by) */
        binary_take(b, 0);
    xfer_step();
    comm_pump();
    within = FALSE;
}

/** @brief Time goes by, and the program goes on. @return FALSE: it has ended,
 * or what was under way was stopped */
BOOL pause_ms(DWORD ms)
{
    DWORD t0 = GetTickCount();
    int was = busy;
    MSG m;
    while (GetTickCount() - t0 < ms) {
        if (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) {
                PostQuitMessage(m.wParam);
                return FALSE;
            }
            TranslateMessage(&m);
            DispatchMessage(&m);
        } else
            WaitMessage();              /* (the timer's at the latest) */
        if (!IsWindow(hwndMain) || busy != was)
            return FALSE;
    }
    return TRUE;
}

/* ---- the function keys' bar ---- */

/** @brief The names on the buttons. */
void keys_titles(void)
{
    char s[16];
    int i;
    for (i = 0; i < 8; i++)
        SetDlgItemText(hwndKeys, IDC_KEY1 + i, (LPSTR)trm + T_TITLES + TITLE_LEN * (8 * level + i));
    wsprintf(s, "Level: %d", level + 1);
    SetDlgItemText(hwndKeys, IDC_LEVEL, s);
}

/** @brief The time, or how long. */
static void clock(void)
{
    static char last[24];
    char s[24], sep[4], am[6];
    DWORD t;
    int h;
    if (!hwndKeys || !IsWindowVisible(hwndKeys))
        return;
    if (stopwatch) {
        t = (GetTickCount() - watch0) / 1000;
        wsprintf(s, "%02lu:%02lu:%02lu", t / 3600, t / 60 % 60, t % 60);
    } else {
        struct { BYTE m, h, hs, s; } now;
        _asm {
            mov ah, 2Ch
            int 21h
            mov word ptr now, cx
            mov word ptr now + 2, dx
        }
        h = now.h;
        GetProfileString("intl", "sTime", ":", sep, sizeof sep);
        am[0] = 0;
        if (!GetProfileInt("intl", "iTime", 0)) {
            am[0] = ' ';
            GetProfileString("intl", h < 12 ? "s1159" : "s2359", h < 12 ? "AM" : "PM", am + 1, sizeof am - 1);
            h = h % 12 ? h % 12 : 12;
        }
        wsprintf(s, "%02d%s%02d%s%02d%s",
                 h, (LPSTR)sep, now.m, (LPSTR)sep, now.s, (LPSTR)am);
    }
    if (lstrcmp(s, last)) {
        lstrcpy(last, s);
        SetDlgItemText(hwndKeys, IDC_CLOCK, s);
    }
}

LONG FAR PASCAL __export BarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_COMMAND && HIWORD(lp) == BN_CLICKED) {
        SetFocus(hwndTerm);
        PostMessage(hwndMain, WM_USER, wp, 0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

static HWND bar(HWND parent, int id)
{
    return CreateWindow("w16TermBar", "", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent, (HMENU)id, hinst, NULL);
}

static void button(HWND parent, LPCSTR text, int id, int x, int y, int cx, int cy)
{
    HWND h = CreateWindow("Button", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, x, y, cx, cy, parent, (HMENU)id, hinst, NULL);
    (void)h;
}

static void label(HWND parent, int id, int x, int cx)
{
    CreateWindow("Static", "", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, x, 3, cx, STAT_HEIGHT - 5, parent, (HMENU)id, hinst, NULL);
}

static BOOL make_bars(void)
{
    int i;
    HFONT f;
    HWND w;
    f = CreateFont(-11, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         DEFAULT_QUALITY, VARIABLE_PITCH | FF_SWISS, "MS Sans Serif");
    hfontBar = f;
    hwndKeys = bar(hwndMain, 1);
    hwndStat = bar(hwndTerm, 2);
    if (!hwndKeys || !hwndStat)
        return FALSE;
    for (i = 0; i < 8; i++)
        button(hwndKeys, "", IDC_KEY1 + i, 0, 0, 0, 0);
    button(hwndKeys, "", IDC_LEVEL, 0, 0, 0, 0);
    button(hwndKeys, "", IDC_CLOCK, 0, 0, 0, 0);
    button(hwndStat, "Stop", IDC_STOP, 1, 1, 64, STAT_HEIGHT - 2);
    button(hwndStat, "Pause", IDC_PAUSE, 66, 1, 70, STAT_HEIGHT - 2);
    label(hwndStat, IDC_WHAT, 146, 110);
    label(hwndStat, IDC_HOWMUCH, 262, 130);
    label(hwndStat, IDC_ERRORS, 400, 100);
    for (w = GetWindow(hwndKeys, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        SendMessage(w, WM_SETFONT, f, 0);
    for (w = GetWindow(hwndStat, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        SendMessage(w, WM_SETFONT, f, 0);
    return TRUE;
}

/** @brief Everything in its place in the frame. */
void layout(void)
{
    RECT r;
    BOOL keys = (trm[T_TERM] & 0x80) != 0;
    int i, w;
    GetClientRect(hwndMain, &r);
    if (IsIconic(hwndMain) || !hwndTerm)
        return;
    if (keys) {
        w = r.right / 5;
        MoveWindow(hwndKeys, 0, r.bottom - KEYS_HEIGHT, r.right, KEYS_HEIGHT, TRUE);
        for (i = 0; i < 10; i++)
            MoveWindow(GetDlgItem(hwndKeys, i < 8 ? IDC_KEY1 + i : i == 8 ? IDC_LEVEL : IDC_CLOCK),
                       i / 2 * w, (i & 1) * (KEYS_HEIGHT / 2), i < 8 ? w : r.right - 4 * w, KEYS_HEIGHT / 2, TRUE);
        r.bottom -= KEYS_HEIGHT;
    }
    ShowWindow(hwndKeys, keys ? SW_SHOW : SW_HIDE);
    MoveWindow(hwndTerm, 0, 0, r.right, r.bottom > 0 ? r.bottom : 0, TRUE);
    GetClientRect(hwndTerm, &r);
    MoveWindow(hwndStat, 0, r.bottom - STAT_HEIGHT, r.right, STAT_HEIGHT, TRUE);
}

/* ---- settings files ---- */

/** @brief WIN.INI's port, 0 none. @return FALSE: it does not say */
static BOOL ini_port(int *port)
{
    char s[16];
    GetProfileString(szApp, "Port", "", s, sizeof s);
    AnsiUpper(s);
    *port = s[0] == 'C' && s[1] == 'O' && s[2] == 'M' && s[3] >= '1' && s[3] <= '4' ? s[3] - '0' : 0;
    return *port || !lstrcmp(s, "NONE");
}

static void defaults(void)
{
    int port;
    char s[32];
    ini_port(&port);
    trm_default(trm, GetProfileInt("intl", "iCountry", 1), port);
    trm_put(trm, T_BUFFER, GetProfileInt(szApp, "Buffer", 100));
    if (GetProfileString(szApp, "Font", "", s, sizeof s))
        trm_text(trm, T_FONT, s, 32);
    trm_mend(trm);
    file[0] = 0;
    dirty = FALSE;
}

/** @brief All the settings are others: the window and the port follow. */
void apply_settings(void)
{
    level = 0;
    keys_titles();
    layout();
    view_settings();
    title();
    comm_open(TRUE);
}

/** @brief Reads a settings file. */
static BOOL load(LPCSTR name)
{
    static TBYTE b[TRM_SIZE];
    HFILE h = _lopen(name, OF_READ);
    long size;
    char s[220];
    if (h == HFILE_ERROR) {
        wsprintf(s, "%s cannot be opened.", name);
        say(s, MB_ICONEXCLAMATION);
        return FALSE;
    }
    size = _llseek(h, 0, 2);
    _llseek(h, 0, 0);
    if (size != TRM_SIZE && size != TRM_OLDSIZE || _lread(h, (LPSTR)b, (UINT)size) != (UINT)size) {
        _lclose(h);
        wsprintf(s, "%s is not a file with Terminal's settings.", name);
        say(s, MB_ICONEXCLAMATION);
        return FALSE;
    }
    _lclose(h);
    if (size == TRM_SIZE)
        hmemcpy(trm, b, TRM_SIZE);
    else
        trm_old(trm, b, GetProfileInt("intl", "iCountry", 1));
    trm_mend(trm);
    lstrcpy(file, name);
    dirty = FALSE;
    return TRUE;
}

/** @brief File, Save and Save As. @return FALSE: not saved */
static BOOL save(BOOL ask)
{
    char name[128], s[220];
    int none[3] = { 0, 0, 0 };
    HFILE h;
    BOOL ok;
    lstrcpy(name, *file ? (LPSTR)file : (LPSTR)"*.TRM");
    if (ask || !*file) {
        if (!file_dialog(TRUE, 0, name, "File Save As", "Terminal Files(*.TRM)\0*.TRM\0All files(*.*)\0*.*\0", "TRM", none))
            return FALSE;
        if (lstrcmpi(name, file)) {
            OFSTRUCT of;
            if (OpenFile(name, &of, OF_EXIST) != HFILE_ERROR) {
                wsprintf(s, "%s is there already. Replace it?", (LPSTR)name);
                if (MessageBox(hwndMain, s, szApp, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
                    return FALSE;
            }
        }
    }
    h = _lcreat(name, 0);
    ok = h != HFILE_ERROR && _lwrite(h, (LPSTR)trm, TRM_SIZE) == TRM_SIZE;
    if (h != HFILE_ERROR && _lclose(h) == HFILE_ERROR)
        ok = FALSE;
    if (!ok) {
        wsprintf(s, "%s cannot be written. The disk may be full.", (LPSTR)name);
        say(s, MB_ICONEXCLAMATION);
        return FALSE;
    }
    lstrcpy(file, name);
    dirty = FALSE;
    title();
    return TRUE;
}

/** @brief What is under way, and settings not saved: may they go? */
static BOOL may_go(void)
{
    if (busy && busy != BUSY_SCRIPT && busy != BUSY_DIAL) {
        if (MessageBox(hwndMain, "A transfer is under way. Stop it?", szApp, MB_OKCANCEL | MB_ICONEXCLAMATION) != IDOK)
            return FALSE;
        xfer_stop();
    }
    if (dirty)
        switch (MessageBox(hwndMain, "Do you want to save the changes to the terminal settings?", szApp,
                           MB_YESNOCANCEL | MB_ICONEXCLAMATION)) {
        case IDYES: return save(FALSE);
        case IDCANCEL: return FALSE;
        }
    return TRUE;
}

/* ---- commands ---- */

static void command(int id)
{
    char name[128];
    int none[3] = { 0, 0, 0 };
    if (busy && !(id == IDM_EXIT || id == IDM_COPY || id == IDM_SELALL || id == IDM_PAUSE || id == IDM_RESUME
                  || id == IDM_STOP || id == IDM_TIMER || id == IDM_SHOWKEYS || id == IDM_CONTENTS || id == IDM_ABOUT
                  || id == IDM_CLEAR))
        return;
    switch (id) {
    case IDM_NEW:
        if (may_go()) {
            defaults();
            apply_settings();
        }
        break;
    case IDM_OPEN:
        if (!may_go())
            break;
        lstrcpy(name, "*.TRM");
        if (file_dialog(FALSE, 0, name, "Open", "Terminal Files(*.TRM)\0*.TRM\0All files(*.*)\0*.*\0", "TRM", none)
                && load(name))
            apply_settings();
        break;
    case IDM_SAVE: save(FALSE); break;
    case IDM_SAVEAS: save(TRUE); break;
    case IDM_PRSETUP: print_setup(); break;
    case IDM_EXIT: PostMessage(hwndMain, WM_CLOSE, 0, 0); break;
    case IDM_COPY: view_copy(); break;
    case IDM_PASTE: text_paste(); break;
    case IDM_SEND:
        view_copy();
        text_paste();
        break;
    case IDM_SELALL: view_select_all(); break;
    case IDM_CLEAR: view_clear(); break;
    case IDM_PHONE:
    case IDM_EMUL:
    case IDM_PREFS:
    case IDM_KEYS:
    case IDM_TEXT:
    case IDM_BINARY:
    case IDM_COMM:
    case IDM_MODEM:
        if (!settings_dialog(id))
            break;
        if (id == IDM_COMM)
            comm_open(TRUE);
        else if (id == IDM_EMUL || id == IDM_PREFS)
            view_settings();
        else if (id == IDM_KEYS) {
            keys_titles();
            layout();
        }
        break;
    case IDM_PRECHO:
        if (echo_printer) {
            echo_printer = FALSE;
            print_end();
        } else
            echo_printer = print_start();
        break;
    case IDM_TIMER:
        stopwatch = !stopwatch;
        watch0 = GetTickCount();
        clock();
        break;
    case IDM_SHOWKEYS:
        trm[T_TERM] ^= 0x80;
        dirty = TRUE;
        layout();
        clock();
        break;
    case IDM_DIAL: dial(); break;
    case IDM_HANGUP: hang_up(); break;
    case IDM_SENDTEXT: text_send(FALSE); break;
    case IDM_VIEWTEXT: text_send(TRUE); break;
    case IDM_RECVTEXT: text_receive(); break;
    case IDM_SENDBIN: binary(TRUE); break;
    case IDM_RECVBIN: binary(FALSE); break;
    case IDM_PAUSE: xfer_pause(TRUE); break;
    case IDM_RESUME: xfer_pause(FALSE); break;
    case IDM_STOP: xfer_stop(); break;
    case IDM_CONTENTS: WinHelp(hwndMain, szHelp, HELP_INDEX, 0); break;
    case IDM_SEARCH: WinHelp(hwndMain, szHelp, HELP_PARTIALKEY, (DWORD)(LPSTR)""); break;
    case IDM_HELPHELP: WinHelp(hwndMain, NULL, HELP_HELPONHELP, 0); break;
    case IDM_ABOUT:
        ShellAbout(hwndMain, szApp, "w16 Terminal", LoadIcon(hinst, MAKEINTRESOURCE(IDI_TERMINAL)));
        break;
    }
}

/** @brief A button of one of the bars. */
static void bar_button(int id)
{
    switch (id) {
    case IDC_STOP: xfer_stop(); break;
    case IDC_PAUSE: xfer_pause(!paused); break;
    case IDC_CLOCK: command(IDM_TIMER); break;
    case IDC_LEVEL:
        level = level + 1 & 3;
        keys_titles();
        break;
    default:
        if (id >= IDC_KEY1 && id < IDC_KEY1 + 8)
            run_command((char *)trm + T_COMMANDS + COMMAND_LEN * (8 * level + id - IDC_KEY1));
    }
}

/** @brief Which items can be chosen now. */
static void menus(HMENU m)
{
    static const int idle[] = { IDM_NEW, IDM_OPEN, IDM_SAVE, IDM_SAVEAS, IDM_PRSETUP, IDM_PHONE, IDM_EMUL, IDM_PREFS, IDM_KEYS,
        IDM_TEXT, IDM_BINARY, IDM_COMM, IDM_MODEM, IDM_PRECHO, IDM_DIAL, IDM_HANGUP, IDM_SENDTEXT, IDM_RECVTEXT, IDM_VIEWTEXT,
        IDM_SENDBIN, IDM_RECVBIN };
    BOOL text = busy >= BUSY_TEXTSEND && busy <= BUSY_PASTE;
    int i;
#define GRAY(id, on) EnableMenuItem(m, id, (on) ? MF_ENABLED : MF_GRAYED)
    for (i = 0; i < (int)(sizeof idle / sizeof *idle); i++)
        GRAY(idle[i], !busy);
    GRAY(IDM_COPY, view_selected());
    GRAY(IDM_SEND, !busy && view_selected());
    GRAY(IDM_PASTE, !busy && IsClipboardFormatAvailable(CF_TEXT));
    GRAY(IDM_PAUSE, text && !paused);
    GRAY(IDM_RESUME, text && paused);
    GRAY(IDM_STOP, busy && busy != BUSY_DIAL);
    CheckMenuItem(m, IDM_PRECHO, echo_printer ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_TIMER, stopwatch ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_SHOWKEYS, trm[T_TERM] & 0x80 ? MF_CHECKED : MF_UNCHECKED);
}

LONG FAR PASCAL __export MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
            layout();
        return 0;
    case WM_SETFOCUS:
        if (hwndTerm)
            SetFocus(hwndTerm);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_CLOCK)
            clock();
        else
            poll();
        return 0;
    case WM_INITMENU:
        menus((HMENU)wp);
        return 0;
    case WM_COMMAND:
        command(wp);
        return 0;
    case WM_USER:
        bar_button(wp);
        return 0;
    case WM_SYSCOLORCHANGE:
        if (hwndTerm)
            InvalidateRect(hwndTerm, NULL, TRUE);
        return 0;
    case WM_QUERYENDSESSION:
        return may_go();
    case WM_ENDSESSION:
        if (wp) {
            comm_close();
            print_end();
        }
        return 0;
    case WM_CLOSE:
        if (may_go())
            DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_POLL);
        KillTimer(hwnd, TIMER_CLOCK);
        set_busy(BUSY_NO);
        comm_close();
        print_end();
        DeleteObject(hfontBar);
        WinHelp(hwnd, szHelp, HELP_QUIT, 0);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

static BOOL classes(void)
{
    WNDCLASS wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainWndProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hinst;
    wc.hIcon = LoadIcon(hinst, MAKEINTRESOURCE(IDI_TERMINAL));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_APPWORKSPACE + 1);
    wc.lpszMenuName = MAKEINTRESOURCE(IDM_MENU);
    wc.lpszClassName = szApp;
    if (!RegisterClass(&wc))
        return FALSE;
    wc.style = 0;
    wc.lpfnWndProc = BarWndProc;
    wc.hIcon = NULL;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "w16TermBar";
    return RegisterClass(&wc) && view_register();
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    MSG m;
    char name[128], s[32];
    int port, n, w, h;
    hinst = inst;
    if (!prev && !classes())
        return 1;
    SetMessageQueue(32);
    defaults();
    w = GetSystemMetrics(SM_CXSCREEN);
    h = GetSystemMetrics(SM_CYSCREEN);
    /* (80 columns of Fixedsys and the bars, on VGA 636 by 408 as 3.1's) */
    hwndMain = CreateWindow(szApp, szApp, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, prev ? CW_USEDEFAULT : 0, 0,
                            w < 636 ? w : 636, h < 408 ? h : 408, NULL, NULL, inst, NULL);
    if (!hwndMain)
        return 1;
    hwndTerm = CreateWindow("DC_Term", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_CLIPCHILDREN, 0, 0, 0, 0,
                            hwndMain, (HMENU)3, inst, NULL);
    if (!hwndTerm || !make_bars() || !view_memory()
            || !SetTimer(hwndMain, TIMER_POLL, 55, NULL) || !SetTimer(hwndMain, TIMER_CLOCK, 900, NULL)) {
        say("There is not enough memory, or there are too many timers in use. Close another program and try again.", MB_ICONHAND);
        return 1;
    }
    title();
    if (GetProfileInt(szApp, "Maximized", 0) && show != SW_SHOWMINNOACTIVE && show != SW_SHOWMINIMIZED)
        show = SW_SHOWMAXIMIZED;
    ShowWindow(hwndMain, show);
    UpdateWindow(hwndMain);
    if (!GetProfileString("extensions", "trm", "", s, sizeof s))
        WriteProfileString("extensions", "trm", "terminal.exe ^.trm");
    while (*cmdline == ' ')
        cmdline++;
    for (n = 0; *cmdline > ' ' && n < (int)sizeof name - 5; n++)
        name[n] = *cmdline++;
    name[n] = 0;
    if (!ini_port(&port)) {             /* never asked before */
        port_dialog();
        wsprintf(s, trm[T_CONNECT] ? "COM%d" : "None", trm[T_PORT]);
        WriteProfileString(szApp, "Port", s);
    }
    if (n) {
        LPSTR p = name + n;
        while (p > (LPSTR)name && p[-1] != '.' && p[-1] != '\\' && p[-1] != ':')
            p--;
        if (p == (LPSTR)name || p[-1] != '.')
            lstrcat(name, ".TRM");
        AnsiUpper(name);
        load(name);
    }
    apply_settings();
    for (;;) {
        if (busy == BUSY_BINARY || busy == BUSY_TEXTSEND || busy == BUSY_TEXTRECV) {
            if (!PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
                poll();                 /* (others get their turn in PeekMessage) */
                continue;
            }
        } else
            GetMessage(&m, NULL, 0, 0);
        if (m.message == WM_QUIT)
            break;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return m.wParam;
}
