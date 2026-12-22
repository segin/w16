/**
 * @file sound.c
 * @brief SND.CPL, the Sound applet: WIN.INI [sounds], the sound of each
 * system event, and Beep=.
 *
 * Observed on Windows 3.1 (tests/scripts/cpl/sd*.txt; ARCHITECTURE.md
 * 14.12):
 * - Events: [sounds]' lines "key=file,description", by description (a line
 *   without one: its key). Files: the .WAV files of the directory of the
 *   selected event's file (a bare name: where OpenFile finds it), its
 *   directories and the drives, "<none>" first. Choosing a file gives the
 *   event its full path in capitals, "<none>" nothing; an event not touched
 *   keeps its text.
 * - Enter or a double click on a directory goes there, on a file plays it;
 *   Test plays it (gray without a file).
 * - Without a wave device both lists, their labels and Test are gray.
 * - OK writes [sounds] anew, in the list's order, as "key=file,description"
 *   without a blank, and Beep= through SystemParametersInfo when Enable
 *   System Sounds changed.
 */
#include "sound.h"
#include <mmsystem.h>

#define MAX_EVENTS 64
#define WM_SHOWN (WM_USER + 100)
#define MAX_PATHLEN 128

/** @brief A line of [sounds]. */
typedef struct {
    char key[32];
    char desc[48];
    char file[MAX_PATHLEN];
} EVENT;

static HINSTANCE g_hinst;
static UINT g_helpmsg;
static BOOL running;
static HGLOBAL ev_mem;
static EVENT FAR *ev;
static int nev;
static BOOL waves;                      /* there is a wave device */
static char home[MAX_PATHLEN];          /* the current directory before */
static const char s_sounds[] = "sounds";

/** @brief lstrcpyn for a far destination. */
static void copy(char FAR *d, LPCSTR s, int size)
{
    while (--size > 0 && *s)
        *d++ = *s++;
    *d = 0;
}

/** @brief Reads [sounds] into the table. */
static void read_sounds(void)
{
    HGLOBAL h = cpl_section_keys(NULL, s_sounds);
    char FAR *k;
    char v[200], *p, *c;
    nev = 0;
    if (!h)
        return;
    for (k = GlobalLock(h); *k && nev < MAX_EVENTS; k += lstrlen(k) + 1) {
        GetProfileString(s_sounds, k, "", v, sizeof v);
        for (c = v; *c && *c != ','; c++)
            ;
        p = c;
        if (*c) {
            *c = 0;
            for (p = c + 1; *p == ' '; p++)
                ;
        }
        while (c > v && c[-1] == ' ')
            *--c = 0;
        copy(ev[nev].key, k, sizeof ev[nev].key);
        copy(ev[nev].desc, *p ? (LPCSTR)p : (LPCSTR)k, sizeof ev[nev].desc);
        copy(ev[nev].file, v, sizeof ev[nev].file);
        nev++;
    }
    GlobalUnlock(h);
    GlobalFree(h);
}

/** @brief Makes dir (with a drive) the current one. */
static void go(const char *dir)
{
    char s[MAX_PATHLEN];
    int drive;
    UINT old = SetErrorMode(SEM_FAILCRITICALERRORS);
    lstrcpy(s, dir);
    drive = (s[0] | 0x20) - 'a';
    _asm {
        mov ah, 0Eh
        mov dl, byte ptr drive
        int 21h
        push ds
        push ss
        pop ds
        lea dx, s
        mov ah, 3Bh
        int 21h
        pop ds
    }
    SetErrorMode(old);
}

/** @brief The Files list for a directory ("" the current one). */
static void list_files(HWND dlg, const char *dir)
{
    char spec[MAX_PATHLEN + 8], none[16];
    if (dir[0])
        cpl_join(spec, sizeof spec, dir, "*.wav");
    else
        lstrcpy(spec, "*.wav");
    DlgDirList(dlg, spec, IDC_SD_FILES, IDC_SD_DIR, DDL_DIRECTORY | DDL_DRIVES);
    LoadString(g_hinst, IDS_NONE, none, sizeof none);
    SendDlgItemMessage(dlg, IDC_SD_FILES, LB_ADDSTRING, 0, (LPARAM)(LPSTR)none);
}

/** @brief The selected event; -1 none. */
static int event(HWND dlg)
{
    int k = (int)SendDlgItemMessage(dlg, IDC_SD_EVENTS, LB_GETCURSEL, 0, 0);
    return k < 0 ? -1 : (int)SendDlgItemMessage(dlg, IDC_SD_EVENTS, LB_GETITEMDATA, k, 0);
}

/**
 * @brief What is selected in Files.
 * @param name gets a file's full path in capitals, or a directory or drive
 * as DlgDirList takes it
 * @return 0 nothing or "<none>", 1 a file, 2 a directory or drive
 */
static int file_selected(HWND dlg, char *name)
{
    char s[MAX_PATHLEN], none[16], dir[MAX_PATHLEN];
    int k = (int)SendDlgItemMessage(dlg, IDC_SD_FILES, LB_GETCURSEL, 0, 0);
    name[0] = 0;
    if (k < 0)
        return 0;
    SendDlgItemMessage(dlg, IDC_SD_FILES, LB_GETTEXT, k, (LPARAM)(LPSTR)s);
    LoadString(g_hinst, IDS_NONE, none, sizeof none);
    if (!lstrcmp(s, none))
        return 0;
    if (DlgDirSelect(dlg, name, IDC_SD_FILES))
        return 2;
    cpl_curdir(dir, sizeof dir);
    cpl_join(name, MAX_PATHLEN, dir, s);
    AnsiUpper(name);
    return 1;
}

/** @brief Test and Files for the event selected. */
static void show_event(HWND dlg)
{
    int e = event(dlg);
    char f[MAX_PATHLEN], none[16], *b, *q;
    OFSTRUCT of;
    if (e < 0)
        return;
    copy(f, ev[e].file, sizeof f);
    if (f[0]) {
        if (OpenFile(f, &of, OF_EXIST | OF_SHARE_DENY_NONE) != HFILE_ERROR)
            OemToAnsi(of.szPathName, f);
        else
            f[0] = 0;
    }
    if (f[0]) {
        for (b = q = f; *q; q++)
            if (*q == '\\')
                b = q;
        *b = 0;
        if (b == f + 2)                 /* a root */
            lstrcpy(b, "\\");
        go(f);
        list_files(dlg, "");
        copy(f, of.szPathName, sizeof f);
        for (b = q = f; *q; q++)
            if (*q == '\\')
                b = q + 1;
        SendDlgItemMessage(dlg, IDC_SD_FILES, LB_SELECTSTRING, (WPARAM)-1, (LPARAM)(LPSTR)b);
    } else {
        LoadString(g_hinst, IDS_NONE, none, sizeof none);
        SendDlgItemMessage(dlg, IDC_SD_FILES, LB_SELECTSTRING, (WPARAM)-1, (LPARAM)(LPSTR)none);
    }
    EnableWindow(GetDlgItem(dlg, IDC_SD_TEST), waves && file_selected(dlg, f) == 1);
}

/** @brief Test: plays the file selected. */
static void test(HWND dlg)
{
    char f[MAX_PATHLEN], s[120], t[MAX_PATHLEN + 120], title[16];
    if (file_selected(dlg, f) != 1 || sndPlaySound(f, SND_ASYNC | SND_NODEFAULT))
        return;
    LoadString(g_hinst, IDS_NOPLAY, s, sizeof s);
    GetWindowText(dlg, title, sizeof title);
    wsprintf(t, s, (LPSTR)f);
    MessageBox(dlg, t, title, MB_OK | MB_ICONEXCLAMATION);
}

/** @brief Enter or a double click in Files. */
static void take_file(HWND dlg)
{
    char f[MAX_PATHLEN];
    switch (file_selected(dlg, f)) {
    case 1:
        test(dlg);
        break;
    case 2:
        list_files(dlg, f);
        EnableWindow(GetDlgItem(dlg, IDC_SD_TEST), FALSE);
        break;
    }
}

/** @brief OK: WIN.INI written, whatever another program did to it since. */
static void save(HWND dlg)
{
    char v[MAX_PATHLEN + 52];
    BOOL on = IsDlgButtonChecked(dlg, IDC_SD_ENABLE) != 0, old = FALSE;
    int i, n;
    WriteProfileString(s_sounds, NULL, NULL);
    n = (int)SendDlgItemMessage(dlg, IDC_SD_EVENTS, LB_GETCOUNT, 0, 0);
    for (i = 0; i < n; i++) {
        EVENT FAR *e = &ev[(int)SendDlgItemMessage(dlg, IDC_SD_EVENTS, LB_GETITEMDATA, i, 0)];
        wsprintf(v, "%s,%s", (LPSTR)e->file, (LPSTR)e->desc);
        WriteProfileString(s_sounds, e->key, v);
    }
    SendMessage(HWND_BROADCAST, WM_WININICHANGE, 0, (LPARAM)(LPSTR)s_sounds);
    SystemParametersInfo(SPI_GETBEEP, 0, &old, 0);
    if ((old != 0) != on)
        SystemParametersInfo(SPI_SETBEEP, on, NULL, SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE);
}

/** @brief The dialog's start. */
static BOOL start(HWND dlg)
{
    static const int ids[] = { IDC_SD_EVLABEL, IDC_SD_EVENTS, IDC_SD_FLABEL, IDC_SD_FILES, IDC_SD_TEST };
    HWND lb = GetDlgItem(dlg, IDC_SD_EVENTS);
    char dir[MAX_PATHLEN];
    BOOL on = TRUE;
    int i, k;
    waves = waveOutGetNumDevs() != 0;
    read_sounds();
    for (i = 0; i < nev; i++) {
        k = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)ev[i].desc);
        SendMessage(lb, LB_SETITEMDATA, k, i);
    }
    SendMessage(lb, LB_SETCURSEL, 0, 0);
    if (cpl_windir(dir, sizeof dir)) {
        k = lstrlen(dir);
        if (k > 3)
            dir[k - 1] = 0;             /* without its backslash */
        go(dir);
    }
    list_files(dlg, "");
    show_event(dlg);
    SystemParametersInfo(SPI_GETBEEP, 0, &on, 0);
    CheckDlgButton(dlg, IDC_SD_ENABLE, on != 0);
    if (waves) {
        PostMessage(dlg, WM_SHOWN, 0, 0);
        return TRUE;
    }
    for (i = 0; i < 5; i++)
        EnableWindow(GetDlgItem(dlg, ids[i]), FALSE);
    SetFocus(GetDlgItem(dlg, IDOK));
    return FALSE;
}

BOOL FAR PASCAL __loadds SoundProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char f[MAX_PATHLEN];
    int e, r;
    if (msg == g_helpmsg && msg) {
        WinHelp(dlg, "control.hlp", HELP_CONTEXT, HC_SOUND);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        return start(dlg);
    case WM_SHOWN:                      /* on the screen: only then does the list
                                           draw its focus rectangle, as on 3.1 */
        ShowWindow(dlg, SW_SHOW);
        UpdateWindow(dlg);
        SendDlgItemMessage(dlg, IDC_SD_EVENTS, LB_SETCURSEL, 0, 0);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_SD_EVENTS:
            if (HIWORD(lp) == LBN_SELCHANGE)
                show_event(dlg);
            return TRUE;
        case IDC_SD_FILES:
            if (HIWORD(lp) == LBN_DBLCLK)
                take_file(dlg);
            if (HIWORD(lp) != LBN_SELCHANGE)
                return TRUE;
            r = file_selected(dlg, f);
            EnableWindow(GetDlgItem(dlg, IDC_SD_TEST), waves && r == 1);
            if ((e = event(dlg)) >= 0 && r != 2)
                copy(ev[e].file, f, sizeof ev[e].file);
            return TRUE;
        case IDC_SD_TEST:
            test(dlg);
            return TRUE;
        case IDOK:
            if (GetFocus() == GetDlgItem(dlg, IDC_SD_FILES) && !HIWORD(lp)) {
                take_file(dlg);         /* Enter there */
                return TRUE;
            }
            save(dlg);
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case HC_SOUND:
            WinHelp(dlg, "control.hlp", HELP_CONTEXT, HC_SOUND);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief The applet, once at a time. */
static void sound_applet(HWND parent)
{
    if (running || !(ev_mem = GlobalAlloc(GMEM_MOVEABLE, (DWORD)MAX_EVENTS * sizeof(EVENT))))
        return;
    ev = (EVENT FAR *)GlobalLock(ev_mem);
    running = TRUE;
    cpl_curdir(home, sizeof home);
    DialogBox(g_hinst, MAKEINTRESOURCE(DLG_SOUND), parent, SoundProc);
    sndPlaySound(NULL, 0);
    if (home[0])
        go(home);
    running = FALSE;
    GlobalUnlock(ev_mem);
    GlobalFree(ev_mem);
}

/** @brief The Control Panel interface: one applet. */
LONG FAR PASCAL __loadds CPlApplet(HWND hwnd, UINT msg, LPARAM l1, LPARAM l2)
{
    (void)l1;
    switch (msg) {
    case CPL_INIT:
        g_helpmsg = RegisterWindowMessage("ShellHelp");
        return 1;
    case CPL_GETCOUNT:
        return 1;
    case CPL_NEWINQUIRE: {
        LPNEWCPLINFO p = (LPNEWCPLINFO)l2;
        p->dwSize = sizeof *p;
        p->dwFlags = 0;
        p->dwHelpContext = HC_SOUND;
        p->lData = 0;
        p->hIcon = LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_SOUND));
        LoadString(g_hinst, IDS_NAME, p->szName, sizeof p->szName);
        LoadString(g_hinst, IDS_INFO, p->szInfo, sizeof p->szInfo);
        lstrcpy(p->szHelpFile, "control.hlp");
        return 0;
    }
    case CPL_DBLCLK:
        sound_applet(hwnd);
        return 0;
    }
    return 0;
}

/** @brief Called as KERNEL loads the library. @return 1 */
int __cdecl __far cpl_libmain(HINSTANCE h)
{
    g_hinst = h;
    return 1;
}

int FAR PASCAL __loadds WEP(int exit)
{
    (void)exit;
    return 1;
}
