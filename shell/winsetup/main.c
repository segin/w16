/**
 * @file main.c
 * @brief WINSETUP.EXE: w16's Setup under Windows, after Windows for
 *        Workgroups' (ARCHITECTURE.md 15.20).
 *
 * Its window shows the display, keyboard, mouse and network, its menu
 * changes them, sets programs up and adds or removes components. With
 * SYSTEM.INI [boot] SetupState=1, or SETUPWIN=1 in the environment, it is
 * the first start's: the user's name, CONFIG.SYS and AUTOEXEC.BAT, the
 * groups, programs. WINSETUP /P makes Program Manager's groups anew.
 */
#include <windows.h>
#include <shellapi.h>
#include <string.h>
#include "winsetup.h"

/* (not in this SHELLAPI.H) */
extern int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);

HINSTANCE inst;
HWND hwndMain;
char win_dir[144], sys_dir[144];
static HWND hstatus;
static const char title[] = "w16 Setup";

/** @brief A box with a formatted text. @return the button */
int say(HWND h, UINT flags, LPCSTR fmt, ...)
{
    char t[500];
    wvsprintf(t, fmt, (LPSTR)(&fmt + 1));
    return MessageBox(h, t, title, flags & 0x0F ? flags : flags | MB_OK);
}

/** @brief A directory and a name together. */
void join(char *to, const char *dir, const char *name)
{
    int n;
    if (to != dir) lstrcpy(to, dir);
    n = lstrlen(to);
    if (n && to[n - 1] != '\\' && to[n - 1] != ':') lstrcat(to, "\\");
    lstrcat(to, name);
}

/** @brief Is there such a file? */
BOOL exists(const char *path)
{
    OFSTRUCT of;
    UINT e = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    BOOL r = OpenFile(path, &of, OF_EXIST) != HFILE_ERROR;
    SetErrorMode(e);
    return r;
}

/** @brief A modal box. @return its result */
int run_dialog(HWND h, int id, FARPROC proc, LPARAM lp)
{
    FARPROC p = MakeProcInstance(proc, inst);
    int r = DialogBoxParam(inst, MAKEINTRESOURCE(id), h, (DLGPROC)p, lp);
    FreeProcInstance(p);
    return r;
}

/** @brief Put a box in the middle of the screen, a little above. */
void center(HWND h)
{
    RECT r;
    GetWindowRect(h, &r);
    SetWindowPos(h, 0, (GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) / 2, (GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) * 2 / 5,
                 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

/** @brief The small window that says what is being done. */
BOOL CALLBACK _export StatusDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    wp = wp; lp = lp;
    if (m == WM_INITDIALOG) center(h);
    return m == WM_INITDIALOG;
}

/** @brief Say what is being done. @param text it, 0: done */
void status(LPCSTR text)
{
    static FARPROC p;
    if (!text) { if (hstatus) DestroyWindow(hstatus); hstatus = 0; return; }
    if (!hstatus) {
        if (!p) p = MakeProcInstance((FARPROC)StatusDlg, inst);
        hstatus = CreateDialog(inst, MAKEINTRESOURCE(DLG_STATUS), GetActiveWindow(), (DLGPROC)p);
    }
    SetDlgItemText(hstatus, IDC_TEXT, text);
    UpdateWindow(hstatus);
}

/** @brief Restart now, or go on? */
BOOL CALLBACK _export RestartDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    lp = lp;
    if (m == WM_INITDIALOG) { center(h); return TRUE; }
    if (m == WM_COMMAND && (wp == IDOK || wp == IDCANCEL)) { EndDialog(h, wp); return TRUE; }
    return FALSE;
}

/** @brief The settings are in SYSTEM.INI: w16 has to start again. @return TRUE: it does */
BOOL restart_box(HWND h)
{
    if (run_dialog(h, DLG_RESTART, (FARPROC)RestartDlg, 0) != IDOK) return FALSE;
    return ExitWindows(EW_RESTARTWINDOWS, 0);
}

/** @brief The user's name and company. */
BOOL CALLBACK _export UserDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static BOOL sure;
    char n[31], c[31];
    lp = lp;
    if (m == WM_INITDIALOG) {
        center(h);
        sure = FALSE;
        SendDlgItemMessage(h, IDC_NAME, EM_LIMITTEXT, 30, 0);
        SendDlgItemMessage(h, IDC_COMPANY, EM_LIMITTEXT, 30, 0);
        GetProfileString("MS User Info", "DefName", "", n, sizeof n);
        GetProfileString("MS User Info", "DefCompany", "", c, sizeof c);
        SetDlgItemText(h, IDC_NAME, n);
        SetDlgItemText(h, IDC_COMPANY, c);
        return TRUE;
    }
    if (m != WM_COMMAND) return FALSE;
    if (wp == IDOK) {
        GetDlgItemText(h, IDC_NAME, n, sizeof n);
        GetDlgItemText(h, IDC_COMPANY, c, sizeof c);
        if (!n[0] && !c[0]) { say(h, MB_ICONEXCLAMATION, "Type your name, your company's, or both."); return TRUE; }
        if (!sure && say(h, MB_ICONQUESTION | MB_YESNO, "This is what you typed:\n\nName:\t%s\nCompany:\t%s\n\nIs it right?", (LPSTR)n, (LPSTR)c) != IDYES) return TRUE;
        WriteProfileString("MS User Info", "DefName", n);
        WriteProfileString("MS User Info", "DefCompany", c);
        EndDialog(h, IDOK);
        return TRUE;
    }
    if (wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    return FALSE;
}

/** @brief The first start: everything in turn. */
static void first_start(void)
{
    if (run_dialog(0, DLG_USER, (FARPROC)UserDlg, 0) != IDOK &&
        say(0, MB_ICONQUESTION | MB_YESNO, "Setup is not done yet. Do you want to go on without your name?") != IDYES) return;
    dos_files(0, TRUE);
    default_groups(0);
    search_apps(0);
    WritePrivateProfileString("boot", "SetupState", NULL, "SYSTEM.INI");
    restart_box(0);
}

/** @brief Setup's window, a dialog. */
BOOL CALLBACK _export MainDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    lp = lp;
    switch (m) {
    case WM_INITDIALOG:
        center(h);
        show_settings(h);
        EnableMenuItem(GetMenu(h), IDM_NETWORK, GetModuleHandle("WFWSETUP") || exists("WFWSETUP.DLL") ? MF_ENABLED : MF_GRAYED);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDM_SETTINGS: change_settings(h); return TRUE;
        case IDM_NETWORK: {             /* Windows for Workgroups' own */
            struct { DWORD size; char res[28]; LPSTR config, autoexec, source; DWORD flags; } i;
            HINSTANCE l = LoadLibrary("WFWSETUP.DLL");
            WORD (FAR PASCAL *setup)(HWND, LPVOID, WORD);
            memset(&i, 0, sizeof i);
            i.size = sizeof i; i.config = "C:\\CONFIG.SYS"; i.autoexec = "C:\\AUTOEXEC.BAT"; i.source = setup_inf.dir; i.flags = 0x8010;
            if (l > HINSTANCE_ERROR) {
                if ((setup = (WORD (FAR PASCAL *)(HWND, LPVOID, WORD))GetProcAddress(l, "WrkgrpSetup")) != 0) setup(h, &i, 3);
                FreeLibrary(l);
                show_settings(h);
            }
            return TRUE; }
        case IDM_APPS: setup_apps(h); return TRUE;
        case IDM_COMPONENTS: components(h); return TRUE;
        case IDM_CONTENTS: WinHelp(h, "SETUP.HLP", HELP_CONTENTS, 0); return TRUE;
        case IDM_SEARCH: WinHelp(h, "SETUP.HLP", HELP_PARTIALKEY, (DWORD)(LPSTR)""); return TRUE;
        case IDM_HELPHELP: WinHelp(h, NULL, HELP_HELPONHELP, 0); return TRUE;
        case IDM_ABOUT: ShellAbout(h, "Setup", NULL, LoadIcon(inst, MAKEINTRESOURCE(IDI_SETUP))); return TRUE;
        case IDCANCEL: case IDM_EXIT: DestroyWindow(h); return TRUE;
        }
        return FALSE;
    case WM_CLOSE: DestroyWindow(h); return TRUE;
    case WM_DESTROY: WinHelp(h, "SETUP.HLP", HELP_QUIT, 0); PostQuitMessage(0); return TRUE;
    }
    return FALSE;
}

/** @brief Read SETUP.INF: in the System directory, else beside the program. */
static BOOL read_inf(void)
{
    char p[180];
    int n;
    join(p, sys_dir, "SETUP.INF");
    if (inf_open(&setup_inf, p)) { setup_inf.dir[0] = 0; return TRUE; }   /* (w16's files' disk is asked for) */
    GetModuleFileName(inst, p, sizeof p);
    for (n = lstrlen(p); n && p[n - 1] != '\\'; n--) ;
    lstrcpy(p + n, "SETUP.INF");
    return inf_open(&setup_inf, p);
}

/** @brief The program. */
int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG m;
    LPSTR e;
    BOOL first = GetPrivateProfileInt("boot", "SetupState", 0, "SYSTEM.INI") != 0, groups = FALSE;
    if (prev) {                         /* one is enough */
        HWND h = FindWindow("mydlg", NULL);
        if (h) { BringWindowToTop(h); if (IsIconic(h)) ShowWindow(h, SW_RESTORE); }
        return 0;
    }
    inst = hi;
    GetWindowsDirectory(win_dir, sizeof win_dir);
    GetSystemDirectory(sys_dir, sizeof sys_dir);
    for (e = GetDOSEnvironment(); *e; e += lstrlen(e) + 1) if (!lstrcmpi(e, "SETUPWIN=1")) first = TRUE;
    for (; *cmd; cmd++) if ((*cmd == '/' || *cmd == '-') && (cmd[1] == 'p' || cmd[1] == 'P')) groups = TRUE;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefDlgProc;
    wc.cbWndExtra = DLGWINDOWEXTRA;
    wc.hInstance = hi;
    wc.hIcon = LoadIcon(hi, MAKEINTRESOURCE(IDI_SETUP));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = COLOR_WINDOW + 1;
    wc.lpszClassName = "mydlg";
    RegisterClass(&wc);
    if (!read_inf()) { say(0, MB_ICONSTOP, "Setup cannot find its file SETUP.INF."); return 1; }
    if (groups) { default_groups(0); return 0; }
    if (first) { first_start(); return 0; }
    hwndMain = CreateDialog(hi, MAKEINTRESOURCE(DLG_MAIN), 0, (DLGPROC)MakeProcInstance((FARPROC)MainDlg, hi));
    if (!hwndMain) return 1;
    ShowWindow(hwndMain, show);
    while (GetMessage(&m, 0, 0, 0)) if (!IsDialogMessage(hwndMain, &m)) { TranslateMessage(&m); DispatchMessage(&m); }
    inf_close(&setup_inf);
    return m.wParam;
}
