/**
 * @file prnadd.c
 * @brief The Printers applet: Install, the list of printers, the disk
 * prompts, a driver's files copied (ARCHITECTURE.md 14.11).
 *
 * The list is CONTROL.INF's [io.device] in the System directory, in its
 * order, "Install Unlisted or Updated Printer" first:
 *     <disk>:<driver file>[, <disk>:<file>]..., "<printer>", "<scaling>"...
 *     [io.dependent] <driver file> = <disk>:<file>[, <disk>:<file>]...
 * The disks' names are SETUP.INF's [disks]. The unlisted ones come from a
 * disk's OEMSETUP.INF, which has the same sections and [disks].
 *
 * Observed on Windows 3.1 (tests/scripts/cpl/pr*.txt):
 * - The disk of a listed printer is asked for whether or not the driver is
 *   in the System directory, and again, without a word, until the file is
 *   there; the path stays, a backslash after it. The unlisted ones' disk is
 *   asked for with A:\ each time; their files then come from there without
 *   a question.
 * - A printer goes on the first of [ports] that it is not on. One of that
 *   name already installed: Install Printer asks for the current port (only
 *   the files are copied) or a new one.
 * - DevInstall(printer, NULL, port), CONTROL.INI [installed] 3.1=yes.
 *
 * w16's own: a line without a disk is a driver w16 comes with; when the
 * System directory has it, nothing is asked or copied. (3.1's lines all
 * have disks.)
 */
#include "printers.h"
#include <commdlg.h>

#define DEV_MAX 600

/** @brief An [io.device] line. */
typedef struct {
    char files[52];                     /* "6:a.drv,6:b.dll", the driver first */
    char name[PR_NAME];
} DEVLINE;

/** @brief An INF file's printers. */
typedef struct {
    char path[INFL_PATH];
    HGLOBAL h;
    DEVLINE FAR *d;
    int n;
} DEVLIST;

static DEVLIST listed, unlisted;
static char path[INFL_PATH];            /* the disk prompt's */
static BOOL path_known;                 /* the files are there: not asked */
static char prompt[240];
static BOOL browsed;
static char browse_dir[INFL_PATH];

/** @brief Gives an INF file's list back. */
static void list_free(DEVLIST *l)
{
    if (l->h) {
        GlobalUnlock(l->h);
        GlobalFree(l->h);
    }
    l->h = NULL;
    l->n = 0;
}

/** @brief Reads an INF file's [io.device]. @return its printers' number */
static int list_read(DEVLIST *l, const char *file)
{
    static INFLINES f;
    static char line[256];
    BOOL in = FALSE;
    list_free(l);
    lstrcpyn(l->path, file, sizeof l->path);
    l->h = GlobalAlloc(GMEM_MOVEABLE, (DWORD)DEV_MAX * sizeof(DEVLINE));
    if (!l->h)
        return 0;
    l->d = (DEVLINE FAR *)GlobalLock(l->h);
    if (!infl_open(&f, file))
        return 0;
    while (l->n < DEV_MAX && infl_next(&f, line, sizeof line)) {
        char *p = infl_skip(line), spec[32], name[80];
        DEVLINE e;
        if (*p == '[') {
            in = infl_section(p, "io.device");
            continue;
        }
        if (!in || !*p || *p == ';')
            continue;
        /* the files, up to the quoted name */
        e.files[0] = 0;
        for (p = infl_skip(p); *p && *p != '"'; p = infl_skip(p)) {
            infl_field(&p, spec, sizeof spec);
            if (lstrlen(e.files) + lstrlen(spec) + 2 < (int)sizeof e.files) {
                if (e.files[0])
                    lstrcat(e.files, ",");
                lstrcat(e.files, spec);
            }
        }
        infl_field(&p, name, sizeof name);
        lstrcpyn(e.name, name, sizeof e.name);
        if (e.files[0] && e.name[0])
            l->d[l->n++] = e;
    }
    _lclose(f.f);
    return l->n;
}

/** @brief Fills the list box with CONTROL.INF's printers. @return FALSE when
 * there are none */
BOOL prn_list(HWND dlg, HWND lb)
{
    char file[INFL_PATH], s[80];
    int i;
    (void)dlg;
    cpl_sysdir(file, sizeof file - 14);
    lstrcat(file, "CONTROL.INF");
    if (!list_read(&listed, file))
        return FALSE;
    SendMessage(lb, WM_SETREDRAW, FALSE, 0);
    LoadString(g_hinst, IDS_PR_UNLISTED, s, sizeof s);
    SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
    for (i = 0; i < listed.n; i++)
        SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)listed.d[i].name);
    SendMessage(lb, WM_SETREDRAW, TRUE, 0);
    return TRUE;
}

/** @brief Gives the lists back. */
void prn_list_free(void)
{
    list_free(&listed);
    list_free(&unlisted);
}

/* ---- the disk prompt ---- */

/** @brief Browse's hook: the prompt's text, OK takes the directory shown. */
UINT FAR PASCAL __loadds PrnBrowseHook(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == g_helpmsg && msg) {
        cpl_help(dlg, HC_PRNBROWSE);
        return TRUE;
    }
    if (msg == WM_INITDIALOG) {
        SetDlgItemText(dlg, 0x500, prompt);
        return TRUE;
    }
    if (msg == WM_COMMAND && wp == IDC_HELP) {
        cpl_help(dlg, HC_PRNBROWSE);
        return TRUE;
    }
    if (msg == WM_COMMAND && wp == IDOK) {
        HWND lb = GetDlgItem(dlg, 0x461);
        if (SendMessage(lb, LB_GETCURSEL, 0, 0) != LB_ERR)
            SendMessage(dlg, WM_COMMAND, 0x461, MAKELPARAM(lb, LBN_DBLCLK));
        browsed = cpl_curdir(browse_dir, sizeof browse_dir - 2);
        EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief s with a backslash at its end, unless it is empty. */
static void slash(char *s)
{
    int n = lstrlen(s);
    if (n && s[n - 1] != '\\' && s[n - 1] != ':')
        lstrcpy(s + n, "\\");
}

/** @brief Browse: a directory chosen in COMMDLG's dialog into the path. */
static void browse(HWND dlg)
{
    OPENFILENAME o;
    char file[INFL_PATH];
    char *z = (char *)&o;
    int k;
    for (k = 0; k < (int)sizeof o; k++)
        z[k] = 0;
    file[0] = 0;
    o.lStructSize = sizeof o;
    o.hwndOwner = dlg;
    o.hInstance = g_hinst;
    o.lpstrFilter = "Inf Files(*.inf)\0*.inf\0Drv Files(*.drv)\0*.drv\0";
    o.nFilterIndex = 1;
    o.lpstrFile = file;
    o.nMaxFile = sizeof file;
    o.lpfnHook = (UINT (CALLBACK *)(HWND, UINT, WPARAM, LPARAM))PrnBrowseHook;
    o.lpTemplateName = MAKEINTRESOURCE(DLG_PRNBROWSE);
    o.Flags = OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    browsed = FALSE;
    GetOpenFileName(&o);                /* (0: the hook ends it) */
    if (browsed) {
        slash(browse_dir);
        SetDlgItemText(dlg, IDC_DK_PATH, browse_dir);
        SetFocus(GetDlgItem(dlg, IDC_DK_PATH));
    }
}

BOOL FAR PASCAL __loadds PrnDiskProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDC_DK_PROMPT, prompt);
        SetDlgItemText(dlg, IDC_DK_PATH, path);
        SendDlgItemMessage(dlg, IDC_DK_PATH, EM_LIMITTEXT, sizeof path - 20, 0);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDOK:
            GetDlgItemText(dlg, IDC_DK_PATH, path, sizeof path - 2);
            slash(path);
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_DK_BROWSE:
            browse(dlg);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_PRNDISK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief One file into the System directory, its disk asked for until the
 * file is there.
 * @param l the INF file it is of
 * @param disk its disk's key; "" none: w16 has it
 * @param file its name
 * @return FALSE when the user gave up or it cannot be written
 */
static BOOL get_file(HWND dlg, const DEVLIST *l, const char *disk, const char *file)
{
    char name[80], sub[80], f[120], up[16], t[INFL_PATH];
    int r = 0;
    if (!disk[0]) {
        cpl_sysdir(t, sizeof t - 16);
        lstrcat(t, file);
        if (cpl_file_size(t) >= 0)
            return TRUE;
    }
    infl_disk(l->path, disk, name, sub, sizeof name);
    if (!lstrcmp(name, disk)) {         /* CONTROL.INF has no [disks] */
        cpl_sysdir(t, sizeof t - 14);
        lstrcat(t, "SETUP.INF");
        infl_disk(t, disk, name, sub, sizeof name);
    }
    lstrcpyn(up, file, sizeof up);
    AnsiUpper(up);
    LoadString(g_hinst, IDS_PR_DISK, f, sizeof f);
    wsprintf(prompt, f, (LPSTR)name, (LPSTR)up);
    if (path_known)
        r = cpl_install_file(path, file);
    while (r == 0) {
        if (cpl_dialog(dlg, DLG_PRNDISK, PrnDiskProc) != IDOK)
            return FALSE;
        r = cpl_install_file(path, file);
        if (r == 0 && sub[0]) {         /* a copy of all the disks */
            cpl_join(t, sizeof t, path, sub);
            r = cpl_install_file(t, file);
        }
        if (r > 0)
            path_known = TRUE;
    }
    if (r < 0) {
        prn_box(dlg, IDS_PR_NOCOPY, up);
        return FALSE;
    }
    return TRUE;
}

/** @brief The files of a list "<disk>:<file>, ...", a disk left out when w16
 * has the file. */
static BOOL get_files(HWND dlg, const DEVLIST *l, char *p)
{
    char spec[32], *c;
    while (*infl_skip(p)) {
        infl_field(&p, spec, sizeof spec);
        if (!spec[0])
            break;
        for (c = spec; *c && *c != ':'; c++)
            ;
        if (*c)
            *c++ = 0;
        else
            c = spec;
        if (!get_file(dlg, l, c == spec ? "" : spec, c))
            return FALSE;
    }
    return TRUE;
}

/** @brief A line's first file, the driver, without its disk. */
static void driver_of(const DEVLINE *e, char *d, int size)
{
    const char *c = e->files, *k;
    int n = 0;
    for (k = c; *k && *k != ','; k++)
        if (*k == ':')
            c = k + 1;
    for (; *c && *c != ',' && n < size - 1; c++)
        d[n++] = *c;
    d[n] = 0;
}

/** @brief The files [io.dependent] names for a driver. */
static BOOL get_dependents(HWND dlg, const DEVLIST *l, const char *driver)
{
    static INFLINES f;
    static char line[256];
    BOOL in = FALSE;
    char *p = NULL, key[20];
    if (!infl_open(&f, l->path))
        return TRUE;
    while (infl_next(&f, line, sizeof line)) {
        char *q = infl_skip(line);
        if (*q == '[')
            in = infl_section(q, "io.dependent");
        else if (in && (q = infl_key(q, key, sizeof key)) != NULL && !lstrcmpi(key, driver)) {
            p = q;
            break;
        }
    }
    _lclose(f.f);
    return !p || get_files(dlg, l, p);
}

/* ---- installing ---- */

BOOL FAR PASCAL __loadds PrnAgainProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SendDlgItemMessage(dlg, IDC_AG_ICON, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_QUESTION), 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDC_AG_CURRENT || wp == IDC_AG_NEW || wp == IDCANCEL) {
            EndDialog(dlg, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief The first of [ports] name is not on; LPT1: without any. */
static void free_port(LPCSTR name, char *port)
{
    HGLOBAL h = cpl_section_keys(NULL, "ports");
    char FAR *k;
    lstrcpy(port, "LPT1:");
    if (!h)
        return;
    for (k = GlobalLock(h); *k; k += lstrlen(k) + 1)
        if (!prn_on_port(name, k)) {
            prn_far(port, k, PR_PORT);
            break;
        }
    GlobalUnlock(h);
    GlobalFree(h);
}

/** @brief Installs a printer of a list: its files, then its line. */
static void install(HWND dlg, const DEVLIST *l, int n)
{
    DEVLINE e = l->d[n];
    PRINTER p;
    char file[PR_DRIVER];
    int i, old = prn_find(e.name), r = IDC_AG_NEW;
    if (old >= 0 && (r = cpl_dialog(dlg, DLG_PRNAGAIN, PrnAgainProc)) == IDCANCEL)
        return;
    WritePrivateProfileString("installed", "3.1", "yes", "CONTROL.INI");
    driver_of(&e, file, sizeof file);
    if (!get_files(dlg, l, e.files) || !get_dependents(dlg, l, file))
        return;
    if (old >= 0 && r == IDC_AG_CURRENT)
        i = old;
    else {
        lstrcpy(p.name, e.name);
        lstrcpy(p.driver, file);
        for (i = 0; p.driver[i] && p.driver[i] != '.'; i++)
            ;
        p.driver[i] = 0;
        free_port(p.name, p.port);
        p.select = GetProfileInt("windows", "DeviceNotSelectedTimeout", 15);
        p.retry = GetProfileInt("windows", "TransmissionRetryTimeout", 45);
        if ((i = prn_add(dlg, &p)) < 0)
            return;
        prn_devinstall(dlg, &p, NULL, p.port);
    }
    {
        HWND lb = GetDlgItem(dlg, IDC_PR_INSTALLED);
        int k = (int)SendMessage(lb, LB_GETCOUNT, 0, 0);
        while (k-- > 0)
            if ((int)SendMessage(lb, LB_GETITEMDATA, k, 0) == i)
                SendMessage(lb, LB_SETCURSEL, k, 0);
    }
    prn_changed(dlg);
}

BOOL FAR PASCAL __loadds PrnUnlistedProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND lb = GetDlgItem(dlg, IDC_UN_LIST);
    int i, k;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        for (i = 0; i < unlisted.n; i++) {
            k = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)unlisted.d[i].name);
            SendMessage(lb, LB_SETITEMDATA, k, i);
        }
        SendMessage(lb, LB_SETCURSEL, 0, 0);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_UN_LIST:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDOK:
            k = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
            EndDialog(dlg, k < 0 ? 0 : 1 + (int)SendMessage(lb, LB_GETITEMDATA, k, 0));
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, 0);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_PRNUNLISTED);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Install.
 * @param dlg the Printers dialog
 * @param line the listed printer; -1 an unlisted one
 */
void prn_install(HWND dlg, int line)
{
    char name[INFL_PATH + 16];
    int k;
    path_known = FALSE;
    lstrcpy(path, "A:\\");
    if (line >= 0) {
        if (line < listed.n)
            install(dlg, &listed, line);
        return;
    }
    for (;;) {
        LoadString(g_hinst, IDS_PR_ANYDISK, prompt, sizeof prompt);
        if (cpl_dialog(dlg, DLG_PRNDISK2, PrnDiskProc) != IDOK)
            return;
        cpl_join(name, sizeof name, path, "OEMSETUP.INF");
        if (cpl_file_there(name) && list_read(&unlisted, name))
            break;
        lstrcpy(path, "A:\\");
    }
    path_known = TRUE;
    if ((k = cpl_dialog(dlg, DLG_PRNUNLISTED, PrnUnlistedProc)) > 0)
        install(dlg, &unlisted, k - 1);
    else
        prn_changed(dlg);               /* (so 3.1, for a cancelled list) */
}
