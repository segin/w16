/**
 * @file main.c
 * @brief w16 Media Player: the window, its menu, keys and settings.
 */
#include "mplayer.h"

HINSTANCE inst;
HWND wnd;
BOOL first_copy, show_tracks = TRUE, window_active;
char app_name[32], sign_decimal, sign_time;

static HHOOK hook;
static const char ini[] = "MPLAYER.INI", options[] = "Options";

/** @brief A text of the resources; the last four stay. */
LPCSTR text(UINT id)
{
    static char b[4][160];
    static int n;
    n = (n + 1) & 3;
    b[n][0] = 0;
    LoadString(inst, id, b[n], sizeof b[n]);
    return b[n];
}

int say(LPCSTR what)
{
    return MessageBox(wnd, what, app_name, MB_OK | MB_ICONEXCLAMATION);
}

static void help(UINT what, DWORD data)
{
    WinHelp(wnd, "MPLAYER.HLP", what, data);
}

/** @brief The International settings: the signs in 1.50 and 1:30. */
static void read_signs(void)
{
    char b[4];
    GetProfileString("intl", "sDecimal", ".", b, sizeof b);
    sign_decimal = b[0] ? b[0] : '.';
    GetProfileString("intl", "sTime", ":", b, sizeof b);
    sign_time = b[0] ? b[0] : ':';
}

static void choose_scale(BOOL tracks)
{
    HMENU m = GetMenu(wnd);
    show_tracks = tracks;
    CheckMenuItem(m, CMD_TIME, tracks ? MF_UNCHECKED : MF_CHECKED);
    CheckMenuItem(m, CMD_TRACKS, tracks ? MF_CHECKED : MF_UNCHECKED);
    InvalidateRect(GetDlgItem(wnd, ID_SCALE), NULL, FALSE);
}

/** @brief Where the first copy's window was. */
static void place_window(void)
{
    char b[32], *p = b;
    int v[2], i;
    if (!GetPrivateProfileString(options, "DisplayPosition", "", b, sizeof b, ini))
        return;
    for (i = 0; i < 2; i++) {
        while (*p == ' ' || *p == ',') p++;
        if (*p < '0' || *p > '9')
            return;
        for (v[i] = 0; *p >= '0' && *p <= '9' && v[i] < 3000; p++)
            v[i] = v[i] * 10 + *p - '0';
    }
    if (v[0] < GetSystemMetrics(SM_CXSCREEN) && v[1] < GetSystemMetrics(SM_CYSCREEN))
        SetWindowPos(wnd, NULL, v[0], v[1], 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void save_settings(void)
{
    WINDOWPLACEMENT p;
    char b[24];
    if (!first_copy)
        return;
    WritePrivateProfileString(options, "Scale", show_tracks ? "1" : "0", ini);
    p.length = sizeof p;
    if (GetWindowPlacement(wnd, &p)) {
        wsprintf(b, "%d,%d", p.rcNormalPosition.left, p.rcNormalPosition.top);
        WritePrivateProfileString(options, "DisplayPosition", b, ini);
    }
}

/** @brief The registration database: MIDI files open with this program, if nobody has them. */
static void register_files(void)
{
    HKEY k;
    if (RegOpenKey(HKEY_CLASSES_ROOT, "mplayer", &k) == ERROR_SUCCESS) {
        RegCloseKey(k);
        return;
    }
    if (RegSetValue(HKEY_CLASSES_ROOT, "mplayer", REG_SZ, app_name, 0) == ERROR_SUCCESS)
        RegSetValue(HKEY_CLASSES_ROOT, "mplayer\\shell\\open\\command", REG_SZ, "mplayer.exe %1", 0);
    if (RegOpenKey(HKEY_CLASSES_ROOT, ".rmi", &k) == ERROR_SUCCESS) {
        RegCloseKey(k);
        return;
    }
    RegSetValue(HKEY_CLASSES_ROOT, ".rmi", REG_SZ, "mplayer", 0);
    RegSetValue(HKEY_CLASSES_ROOT, ".mid", REG_SZ, "mplayer", 0);
}

static void dropped(HDROP h)
{
    char b[PATH_MAX];
    UINT n = DragQueryFile(h, 0, b, sizeof b - 1);
    DragFinish(h);
    if (!n)
        return;
    SetActiveWindow(wnd);
    if (open_medium(0, b))
        PostMessage(wnd, WM_COMMAND, ID_PLAY, 0);
}

static void chosen(UINT id)
{
    switch (id) {
    case CMD_OPEN: ask_medium(0); break;
    case CMD_EXIT: PostMessage(wnd, WM_CLOSE, 0, 0); break;
    case CMD_TIME: choose_scale(FALSE); break;
    case CMD_TRACKS: choose_scale(TRUE); break;
    case CMD_HELP: help(HELP_INDEX, 0); break;
    case CMD_SEARCH: help(HELP_PARTIALKEY, (DWORD)(LPSTR)""); break;
    case CMD_HELPHELP: help(HELP_HELPONHELP, 0); break;
    case CMD_ABOUT: ShellAbout(wnd, app_name, "", LoadIcon(inst, MAKEINTRESOURCE(ICO_APP))); break;
    case ID_PLAY:
    case ID_PAUSE:
    case ID_STOP:
    case ID_EJECT: command(id); break;
    default:
        if (id > CMD_DEVICE && id <= CMD_DEVICE + device_count)
            open_medium(id - CMD_DEVICE, NULL);
    }
}

/** @brief The window's dialog procedure. */
BOOL CALLBACK __export MainProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG:
        wnd = w;
        return FALSE;
    case WM_COMMAND:
        chosen(wp);
        return TRUE;
    case WM_HSCROLL:
        scrolled(wp, LOWORD(lp));
        return TRUE;
    case WM_TIMER: {
        MSG m;
        refresh(FALSE);
        PeekMessage(&m, w, WM_TIMER, WM_TIMER, PM_REMOVE);      /* (one that came meanwhile) */
        return TRUE;
    }
    case WM_ACTIVATE:
        window_active = wp != WA_INACTIVE;
        player_timer();
        if (window_active && !HIWORD(lp)) {
            refresh(TRUE);
            focus();
            return TRUE;
        }
        return FALSE;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE)
            KillTimer(w, 1);
        else if ((wp & 0xFFF0) == SC_RESTORE)
            PostMessage(w, WM_USER, 0, 0);
        return FALSE;
    case WM_USER:                       /* (open again) */
        player_timer();
        return TRUE;
    case MM_MCINOTIFY:
        if (wp == MCI_NOTIFY_FAILURE)
            say(text(TXT_FAILED));
        return TRUE;
    case WM_DROPFILES:
        dropped((HDROP)wp);
        return TRUE;
    case WM_CTLCOLOR:
        if (HIWORD(lp) != CTLCOLOR_DLG && HIWORD(lp) != CTLCOLOR_STATIC)
            return FALSE;
        SetBkColor((HDC)wp, GetSysColor(COLOR_BTNFACE));
        SetTextColor((HDC)wp, GetSysColor(COLOR_BTNTEXT));
        return (BOOL)br_face;
    case WM_SYSCOLORCHANGE: {
        static const BYTE ids[] = { ID_SCALE, ID_BAR, ID_PLAY, ID_PAUSE, ID_STOP, ID_EJECT };
        int i;
        colours();
        for (i = 0; i < sizeof ids; i++)
            InvalidateRect(GetDlgItem(w, ids[i]), NULL, FALSE);
        return TRUE;
    }
    case WM_WININICHANGE:
        if (!lp || !lstrcmpi((LPCSTR)lp, "intl")) {
            read_signs();
            InvalidateRect(GetDlgItem(w, ID_SCALE), NULL, FALSE);
        }
        return TRUE;
    case WM_ENDSESSION:
        if (wp) {
            save_settings();
            player_close();
        }
        return TRUE;
    case WM_CLOSE:
        save_settings();
        DestroyWindow(w);
        return TRUE;
    case WM_DESTROY:
        help(HELP_QUIT, 0);
        player_close();
        DragAcceptFiles(w, FALSE);
        PostQuitMessage(0);
        return TRUE;
    }
    return FALSE;
}

/** @brief F1 in a menu or a box: Help's contents. */
LRESULT CALLBACK __export HelpHook(int code, WPARAM wp, LPARAM lp)
{
    MSG FAR *m = (MSG FAR *)lp;
    if (code >= 0 && m->message == WM_KEYDOWN && m->wParam == VK_F1)
        SendMessage(wnd, WM_COMMAND, CMD_HELP, 0);
    return CallNextHookEx(hook, code, wp, lp);
}

/** @brief Pen Windows is told of us, if it is there. */
static void pen(BOOL here)
{
    typedef void (WINAPI *REGISTER)(UINT, BOOL);
    HINSTANCE h = (HINSTANCE)GetSystemMetrics(SM_PENWINDOWS);
    REGISTER p = h ? (REGISTER)GetProcAddress(h, "RegisterPenApp") : NULL;
    if (p)
        p(1, here);
}

static BOOL start(HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS c;
    FARPROC proc;
    LoadString(inst, TXT_APP, app_name, sizeof app_name);
    first_copy = !prev;
    if (first_copy) {
        _fmemset(&c, 0, sizeof c);
        c.style = CS_HREDRAW | CS_VREDRAW;
        c.lpfnWndProc = DefDlgProc;
        c.cbWndExtra = DLGWINDOWEXTRA;
        c.hInstance = inst;
        c.hIcon = LoadIcon(inst, MAKEINTRESOURCE(ICO_APP));
        c.hCursor = LoadCursor(NULL, IDC_ARROW);
        c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        c.lpszClassName = "Media Player";
        if (!RegisterClass(&c))
            return FALSE;
        show_tracks = GetPrivateProfileInt(options, "Scale", 1, ini) != 0;
        register_files();
    } else
        GetInstanceData(prev, (BYTE NEAR *)&show_tracks, sizeof show_tracks);
    read_signs();
    if (!register_controls() || !find_devices(prev)) {
        say(text(TXT_MEMORY));
        return FALSE;
    }
    proc = MakeProcInstance((FARPROC)MainProc, inst);
    if (!CreateDialog(inst, MAKEINTRESOURCE(DLG_MAIN), NULL, (DLGPROC)proc))
        return FALSE;
    devices_menu(GetMenu(wnd));
    choose_scale(show_tracks);
    if (first_copy)
        place_window();
    DragAcceptFiles(wnd, TRUE);
    refresh(TRUE);
    ShowWindow(wnd, show);
    if (!device_count) {
        say(text(TXT_NODEVICE));
        PostMessage(wnd, WM_CLOSE, 0, 0);
    } else if (*cmd)
        open_medium(0, cmd);
    return TRUE;
}

/** @brief The program. */
int PASCAL WinMain(HINSTANCE i, HINSTANCE prev, LPSTR cmd, int show)
{
    MSG m;
    HACCEL keys;
    FARPROC proc;
    inst = i;
    keys = LoadAccelerators(inst, MAKEINTRESOURCE(ACC_MAIN));
    if (!start(prev, cmd, show))
        return 0;
    proc = MakeProcInstance((FARPROC)HelpHook, inst);
    hook = SetWindowsHookEx(WH_MSGFILTER, (HOOKPROC)proc, inst, GetCurrentTask());
    pen(TRUE);
    while (GetMessage(&m, NULL, 0, 0)) {
        /* the cursor keys are the position bar's, whichever control has the focus */
        if ((m.message == WM_KEYDOWN || m.message == WM_KEYUP) && m.wParam >= VK_PRIOR && m.wParam <= VK_DOWN &&
            (m.hwnd == wnd || GetParent(m.hwnd) == wnd)) {
            SendDlgItemMessage(wnd, ID_BAR, m.message, m.wParam, m.lParam);
            continue;
        }
        if (TranslateAccelerator(wnd, keys, &m) || IsDialogMessage(wnd, &m))
            continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    pen(FALSE);
    UnhookWindowsHookEx(hook);
    end_controls();
    return m.wParam;
}
