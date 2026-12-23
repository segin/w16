/**
 * @file settings.c
 * @brief Setup's window: the display, keyboard, mouse and network there
 *        are; Change System Settings, with drivers from an OEMSETUP.INF.
 */
#include <windows.h>
#include "winsetup.h"

/** the three kinds: their control, section, name in [boot.description] */
static const struct { int id; const char *sec, *desc, *other, *what; } kinds[3] = {
    { IDC_DISPLAY, "display", "display.drv", "Other display (Requires disk from OEM)...", "display" },
    { IDC_KEYBOARD, "keyboard.types", "keyboard.typ", "Other keyboard (Requires disk from OEM)...", "keyboard" },
    { IDC_MOUSE, "pointing.device", "mouse.drv", "Other mouse (Requires disk from OEM)...", "mouse" } };

static INF oem[3];              /* an OEM's file for each */
static char picked[3][80];      /* the key chosen in it, "" none */
static const char s_ini[] = "SYSTEM.INI";

/** @brief A line's description: field 1, of a keyboard field 0. */
static void description(int kind, const char *line, char *b, int size) { inf_field(line, kind == 1 ? 0 : 1, b, size); }

/** @brief Show what there is. @param h Setup's window */
void show_settings(HWND h)
{
    char t[100];
    int k;
    for (k = 0; k < 3; k++) {
        GetPrivateProfileString("boot.description", kinds[k].desc, "", t, sizeof t, s_ini);
        SetDlgItemText(h, kinds[k].id, t);
    }
    GetPrivateProfileString("boot.description", "network.drv", "No Network Installed", t, sizeof t, s_ini);
    SetDlgItemText(h, IDC_NETWORK, t);
}

/** @brief A line of an [AdditionalInfo] section: a file, a line of an .INI file taken out, one put in. */
static BOOL additional(HWND h, INF *i, const char *line)
{
    char f[30], d[30], ini[30], sec[40], del[120], ad[120], *q;
    inf_field(line, 0, f, sizeof f); inf_field(line, 1, d, sizeof d); inf_field(line, 2, ini, sizeof ini);
    inf_field(line, 3, sec, sizeof sec); inf_field(line, 4, del, sizeof del); inf_field(line, 5, ad, sizeof ad);
    if (f[0] && !install_file(h, i, f, lstrcmpi(d, "0:system") ? win_dir : sys_dir)) return FALSE;
    if (!ini[0]) return TRUE;
    for (q = del; *q && *q != '=' && *q != '*'; q++) ;
    *q = 0;
    if (del[0]) WritePrivateProfileString(sec, del, NULL, ini);
    for (q = ad; *q && *q != '='; q++) ;
    if (*q) { *q++ = 0; WritePrivateProfileString(sec, ad, q, ini); }
    return TRUE;
}

/** @brief A driver's name without its disk. */
static const char *bare(const char *spec) { return spec[0] && spec[1] == ':' ? spec + 2 : spec; }

/**
 * @brief Install one: its files, then SYSTEM.INI.
 * @param kind 0 to 2 @param i the file it is in @param line its line
 * @return FALSE: given up, nothing written
 */
static BOOL install(HWND h, int kind, INF *i, const char *line)
{
    char f[9][80], l[300], *q;
    LPSTR c;
    int k;
    for (k = 0; k < 9; k++) inf_field(line, k, f[k], sizeof f[k]);
    if (kind == 1) {
        char key[80], type[8], sub[40];
        int n = 0;
        inf_key(line, key, sizeof key);         /* t4s0enha */
        for (q = key + 1; *q >= '0' && *q <= '9' && n < 7; q++) type[n++] = *q;
        type[n] = 0;
        lstrcpyn(sub, *q == 's' || *q == 'S' ? q + 1 : "", sizeof sub);
        for (q = sub; *q >= '0' && *q <= '9'; q++) ;
        *q = 0;
        c = inf_section(i, "keyboard.drivers");
        if (inf_line(&c, l, sizeof l)) {
            inf_field(l, 0, f[1], sizeof f[1]);
            if (!install_file(h, i, f[1], sys_dir)) return FALSE;
            WritePrivateProfileString("boot", "keyboard.drv", bare(f[1]), s_ini);
        }
        c = i == &setup_inf ? 0 : inf_section(i, "keyboard.tables");
        if (inf_line(&c, l, sizeof l)) {
            inf_field(l, 0, f[1], sizeof f[1]);
            if (!install_file(h, i, f[1], sys_dir)) return FALSE;
            WritePrivateProfileString("keyboard", "keyboard.dll", bare(f[1]), s_ini);
        }
        WritePrivateProfileString("keyboard", "type", type, s_ini);
        WritePrivateProfileString("keyboard", "subtype", !lstrcmp(sub, "0") ? "" : sub, s_ini);
        WritePrivateProfileString("boot.description", "keyboard.typ", f[0], s_ini);
        return TRUE;
    }
    if (!install_file(h, i, f[0], sys_dir)) return FALSE;
    if (kind == 0) {
        if (!install_file(h, i, f[3], sys_dir) || !install_file(h, i, f[5], sys_dir) || !install_file(h, i, f[6], sys_dir)) return FALSE;
        inf_field(line, 9, l, 80);
    } else {
        if (!install_file(h, i, f[2], sys_dir)) return FALSE;
        lstrcpyn(l, f[3], 80);
    }
    /* (the section's files too before the first setting is changed) */
    lstrcpy(f[8], l);
    c = f[8][0] ? inf_section(i, f[8]) : 0;
    while (inf_line(&c, l, sizeof l)) if (!additional(h, i, l)) return FALSE;
    if (kind == 0) {
        WritePrivateProfileString("boot", "display.drv", bare(f[0]), s_ini);
        if (f[3][0]) WritePrivateProfileString("boot", "286grabber", bare(f[3]), s_ini);
        if (f[6][0]) WritePrivateProfileString("boot", "386grabber", bare(f[6]), s_ini);
        if (f[5][0]) WritePrivateProfileString("386Enh", "display", bare(f[5]), s_ini);
        WritePrivateProfileString("boot.description", "aspect", f[2], s_ini);
        WritePrivateProfileString("boot.description", "display.drv", f[1], s_ini);
    } else {
        WritePrivateProfileString("boot", "mouse.drv", bare(f[0]), s_ini);
        if (f[2][0]) WritePrivateProfileString("386Enh", "mouse", bare(f[2]), s_ini);
        WritePrivateProfileString("boot.description", "mouse.drv", f[1], s_ini);
    }
    return TRUE;
}

/** @brief The drivers of an OEM's file: one is chosen. lParam: the kind. */
BOOL CALLBACK _export OemDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static int kind;
    char l[300], t[100];
    LPSTR c;
    int n;
    switch (m) {
    case WM_INITDIALOG:
        kind = (int)lp;
        center(h);
        for (c = inf_section(&oem[kind], kinds[kind].sec); inf_line(&c, l, sizeof l);) {
            description(kind, l, t, sizeof t);
            if (t[0]) SendDlgItemMessage(h, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
        SendDlgItemMessage(h, IDC_LIST, LB_SETCURSEL, 0, 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK || (wp == IDC_LIST && HIWORD(lp) == LBN_DBLCLK)) {
            n = (int)SendDlgItemMessage(h, IDC_LIST, LB_GETCURSEL, 0, 0);
            if (n < 0) return TRUE;
            SendDlgItemMessage(h, IDC_LIST, LB_GETTEXT, n, (LPARAM)(LPSTR)picked[kind]);
            EndDialog(h, IDOK);
            return TRUE;
        }
        if (wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

/** @brief A driver from another disk. @return TRUE: chosen (picked, oem) */
static BOOL choose_oem(HWND h, int kind)
{
    char p[180];
    INF *i = &oem[kind];
    inf_close(i);
    lstrcpy(i->dir, "A:\\");
    for (;;) {
        if (!ask_disk(h, i, "", "OEMSETUP.INF")) return FALSE;
        join(p, i->dir, "OEMSETUP.INF");
        if (!inf_open(i, p)) { say(h, MB_ICONEXCLAMATION, "There is no OEMSETUP.INF in %s.", (LPSTR)i->dir); continue; }
        if (inf_section(i, kinds[kind].sec)) break;
        say(h, MB_ICONEXCLAMATION, "The disk has no %s driver for Setup to install.", (LPSTR)kinds[kind].what);
        inf_close(i);
        lstrcpy(i->dir, "A:\\");
    }
    return run_dialog(h, DLG_OEM, (FARPROC)OemDlg, kind) == IDOK;
}

/** @brief A line by its description. @return FALSE: none */
static BOOL by_description(int kind, INF *i, const char *want, char *l, int size)
{
    char t[100];
    LPSTR c = inf_section(i, kinds[kind].sec);
    while (inf_line(&c, l, size)) { description(kind, l, t, sizeof t); if (!lstrcmpi(t, want)) return TRUE; }
    return FALSE;
}

/** @brief Change System Settings. */
BOOL CALLBACK _export SettingsDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static char was[3][100];
    char l[300], t[100];
    LPSTR c;
    int k, n;
    BOOL done = FALSE;
    switch (m) {
    case WM_INITDIALOG:
        center(h);
        for (k = 0; k < 3; k++) {
            HWND b = GetDlgItem(h, kinds[k].id);
            picked[k][0] = 0;
            for (c = inf_section(&setup_inf, kinds[k].sec); inf_line(&c, l, sizeof l);) {
                description(k, l, t, sizeof t);
                if (t[0]) SendMessage(b, CB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
            }
            GetPrivateProfileString("boot.description", kinds[k].desc, "", was[k], sizeof was[k], s_ini);
            n = was[k][0] ? (int)SendMessage(b, CB_FINDSTRINGEXACT, -1, (LPARAM)(LPSTR)was[k]) : CB_ERR;
            if (n < 0 && was[k][0]) n = (int)SendMessage(b, CB_ADDSTRING, 0, (LPARAM)(LPSTR)was[k]);
            SendMessage(b, CB_INSERTSTRING, -1, (LPARAM)(LPSTR)kinds[k].other);
            SendMessage(b, CB_SETCURSEL, n, 0);
        }
        return TRUE;
    case WM_COMMAND:
        for (k = 0; k < 3; k++)
            if ((int)wp == kinds[k].id && HIWORD(lp) == CBN_SELENDOK) {
                HWND b = (HWND)LOWORD(lp);
                n = (int)SendMessage(b, CB_GETCURSEL, 0, 0);
                if (n != (int)SendMessage(b, CB_GETCOUNT, 0, 0) - 1) return TRUE;
                if (choose_oem(h, k)) {
                    n = (int)SendMessage(b, CB_FINDSTRINGEXACT, -1, (LPARAM)(LPSTR)picked[k]);
                    if (n < 0) n = (int)SendMessage(b, CB_INSERTSTRING, 0, (LPARAM)(LPSTR)picked[k]);
                } else n = (int)SendMessage(b, CB_FINDSTRINGEXACT, -1, (LPARAM)(LPSTR)was[k]);
                SendMessage(b, CB_SETCURSEL, n, 0);
                return TRUE;
            }
        if (wp == IDOK) {
            HCURSOR o = SetCursor(LoadCursor(NULL, IDC_WAIT));
            for (k = 0; k < 3; k++) {
                BOOL other;
                GetDlgItemText(h, kinds[k].id, t, sizeof t);
                other = picked[k][0] && !lstrcmpi(t, picked[k]);
                if (!lstrcmpi(t, was[k]) && !other) continue;
                if (!by_description(k, other ? &oem[k] : &setup_inf, t, l, sizeof l)) continue;
                if (!install(h, k, other ? &oem[k] : &setup_inf, l)) { SetCursor(o); status(0); return TRUE; }
                done = TRUE;
                lstrcpyn(was[k], t, sizeof was[k]);
            }
            SetCursor(o);
            status(0);
            EndDialog(h, done ? IDOK : IDCANCEL);
            return TRUE;
        }
        if (wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
        if (wp == IDC_HELPBTN) WinHelp(h, "SETUP.HLP", HELP_CONTENTS, 0);
    }
    return FALSE;
}

/** @brief The command. */
void change_settings(HWND h)
{
    int k;
    if (run_dialog(h, DLG_SETTINGS, (FARPROC)SettingsDlg, 0) == IDOK) {
        WritePrivateProfileString(NULL, NULL, NULL, s_ini);
        show_settings(h);
        restart_box(h);
    }
    for (k = 0; k < 3; k++) inf_close(&oem[k]);
}
