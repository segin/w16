/**
 * @file drivers.c
 * @brief DRIVERS.CPL, the Drivers applet: CPlApplet, the list of installed
 * drivers, Remove and Setup (add.c: Add; inf.c: INF files).
 *
 * Observed on Windows 3.1 (SNAP scripts tests/scripts/cpl/dr*.txt, the
 * drivers DCTA to DCTC, tests/drv/dct.c, that log every message they get;
 * ARCHITECTURE.md 14.10):
 *
 * The list. Every key of SYSTEM.INI [mci], then of [drivers], whose file
 * is there. A file named by several keys is listed once. Its description: CONTROL.INI [drivers.desc] <file>=, else SETUP.INF's
 * for the file, else what follows the ':' of the module's description
 * ("WAVE,MIDI:text"), else "<file>[No Driver Description]"; what was
 * not in [drivers.desc] is written there. Setup is
 * enabled for a driver that answers DRV_QUERYCONFIGURE with nonzero; it is
 * asked when the driver is first selected, once.
 *
 * Remove asks first: a driver with an alias in CONTROL.INI
 * [Userinstallable.drivers] plainly, any other as one the system requires.
 * Then DRV_REMOVE (the driver opened for it), every key of that file out
 * of its section, its [drivers.desc], [Userinstallable.drivers] and
 * [related.desc] keys gone, the files [related.desc] named for it removed
 * the same way, and System Setting Change whatever the driver answered.
 * The file, and VxDs in [386Enh], stay.
 *
 * Setup sends DRV_CONFIGURE with the section and first alias; DRVCNF_RESTART
 * brings up System Setting Change. Cancel reads Close once Add, Remove or
 * Setup was pressed, whatever came of it.
 */
#include "drivers.h"

extern void FAR PASCAL DOS3Call(void);      /* KERNEL.102: INT 21h */

HINSTANCE g_hinst;
UINT g_helpmsg;
INSTALLED FAR *g_inst;
int g_ninst;
BOOL g_restart;
static HGLOBAL inst_mem;
static int inst_cap;
static HWND main_list;                  /* the main dialog's list box, NULL without one */
static BOOL running;                    /* the applet is open */
static char rs_text[256];

const char s_sysini[] = "SYSTEM.INI", s_ctlini[] = "CONTROL.INI";
const char s_desc[] = "drivers.desc", s_user[] = "Userinstallable.drivers",
           s_related[] = "related.desc";
static const char s_mci[] = "MCI", s_drivers[] = "Drivers";

/** @brief lstrcpyn for a far destination. */
void far_cpyn(char FAR *d, LPCSTR s, int size)
{
    while (--size > 0 && *s)
        *d++ = *s++;
    *d = 0;
}

/** @brief Runs one of this file's dialogs. @return its result */
int dialog(HWND parent, int id, DLGPROC proc)
{
    return DialogBox(g_hinst, MAKEINTRESOURCE(id), parent, proc);
}

/** @brief WM_SELFIRST's focus: the dialog shown (DialogBox does it only
 * once no message waits), then the focus given again, so that the list box
 * draws its rectangle. */
void focus_list(HWND lb)
{
    ShowWindow(GetParent(lb), SW_SHOW);
    SetFocus(NULL);
    SetFocus(lb);
}

/** @brief A Help button or F1: CONTROL.HLP at the dialog's topic. */
void ask_help(HWND dlg, DWORD topic)
{
    WinHelp(dlg, "control.hlp", HELP_CONTEXT, topic);
}

/* ---- System Setting Change ---- */

/** @brief Sets the text of the next run_restart(): string id, %s desc. */
void restart_dialog_text(int id, LPCSTR desc)
{
    char f[200];
    LoadString(g_hinst, id, f, sizeof f);
    wsprintf(rs_text, f, desc);
}

BOOL FAR PASCAL __loadds RestartProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDC_RSTEXT, rs_text);
        SendDlgItemMessage(dlg, -1, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_EXCLAMATION), 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK || wp == IDCANCEL) {
            EndDialog(dlg, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief Asks to restart Windows. @return IDOK for Restart Now, which also
 * sets g_restart */
int run_restart(HWND parent)
{
    int r = dialog(parent, DLG_RESTART, RestartProc);
    if (r == IDOK)
        g_restart = TRUE;
    return r;
}

/* ---- the installed drivers ---- */

/** @brief The entry whose file is file; -1 none. */
int inst_find(LPCSTR file)
{
    int i;
    for (i = 0; i < g_ninst; i++)
        if (g_inst[i].used && !lstrcmpi(g_inst[i].file, file))
            return i;
    return -1;
}

/** @brief Adds an entry, to the list box too. @return its index, -1 when
 * out of memory */
int inst_add(const INSTALLED *d)
{
    int i, at;
    for (i = 0; i < g_ninst && g_inst[i].used; i++)
        ;
    if (i == inst_cap) {
        int c = inst_cap ? inst_cap * 2 : 16;
        HGLOBAL h;
        if (c > 256)
            return -1;
        if (inst_mem) {
            GlobalUnlock(inst_mem);
            h = GlobalReAlloc(inst_mem, (DWORD)c * sizeof *g_inst, GMEM_MOVEABLE | GMEM_ZEROINIT);
        } else
            h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)c * sizeof *g_inst);
        if (!h) {
            if (inst_mem)
                g_inst = (INSTALLED FAR *)GlobalLock(inst_mem);
            return -1;
        }
        inst_mem = h;
        g_inst = (INSTALLED FAR *)GlobalLock(h);
        inst_cap = c;
    }
    g_inst[i] = *d;
    g_inst[i].used = TRUE;
    if (i >= g_ninst)
        g_ninst = i + 1;
    if (main_list) {
        at = (int)SendMessage(main_list, LB_ADDSTRING, 0, (LPARAM)(LPCSTR)g_inst[i].desc);
        if (at >= 0)
            SendMessage(main_list, LB_SETITEMDATA, at, i);
        SendMessage(main_list, LB_SETCURSEL, 0, 0);
    }
    return i;
}

/** @brief Takes entry i out, of the list box too. */
void inst_drop(int i)
{
    int k, n = main_list ? (int)SendMessage(main_list, LB_GETCOUNT, 0, 0) : 0;
    for (k = 0; k < n; k++)
        if ((int)SendMessage(main_list, LB_GETITEMDATA, k, 0) == i) {
            SendMessage(main_list, LB_DELETESTRING, k, 0);
            break;
        }
    g_inst[i].used = FALSE;
}

/** @brief A SYSTEM.INI value's file name: up to the first blank. */
static void value_file(char *v)
{
    while (*v && *v != ' ' && *v != '\t')
        v++;
    *v = 0;
}

/** @brief The description of a driver's file (see the top of this file). */
static void describe(const char *file, char *desc)
{
    char path[MAX_PATHLEN], raw[128], *p;
    if (GetPrivateProfileString(s_desc, file, "", desc, MAX_DESC, s_ctlini))
        return;
    cpl_sysdir(path, sizeof path);
    lstrcat(path, "SETUP.INF");
    if (inf_desc(path, file, desc, MAX_DESC)) {
        WritePrivateProfileString(s_desc, file, desc, s_ctlini);
        return;
    }
    if (cpl_ne_desc(file, raw, sizeof raw)) {
        for (p = raw; *p && *p != ':'; p++)
            ;
        if (*p) {
            for (p++; *p == ' '; p++)
                ;
            if (*p) {
                lstrcpyn(desc, p, MAX_DESC);
                WritePrivateProfileString(s_desc, file, desc, s_ctlini);
                return;
            }
        }
    }
    lstrcpyn(desc, file, MAX_FILE);
    LoadString(g_hinst, IDS_NODESC, desc + lstrlen(desc), MAX_DESC - lstrlen(desc));
    WritePrivateProfileString(s_desc, file, desc, s_ctlini);
}

/** @brief Reads one section of SYSTEM.INI into the list. */
static void read_section(BOOL mci)
{
    const char *sec = mci ? s_mci : s_drivers;
    HGLOBAL h = cpl_section_keys(s_sysini, sec);
    const char FAR *k;
    if (!h)
        return;
    for (k = GlobalLock(h); *k; k += lstrlen(k) + 1) {
        static INSTALLED d;
        char v[128];
        OFSTRUCT of;
        if (!GetPrivateProfileString(sec, k, "", v, sizeof v, s_sysini))
            continue;
        value_file(v);
        if (OpenFile(v, &of, OF_EXIST) == HFILE_ERROR || inst_find(v) >= 0)
            continue;
        lstrcpyn(d.file, v, sizeof d.file);
        lstrcpyn(d.alias, k, sizeof d.alias);
        describe(d.file, d.desc);
        d.mci = mci;
        d.config = -1;
        if (inst_add(&d) < 0)
            break;
    }
    GlobalUnlock(h);
    GlobalFree(h);
}

/** @brief Frees the list. */
static void inst_free(void)
{
    if (inst_mem) {
        GlobalUnlock(inst_mem);
        GlobalFree(inst_mem);
    }
    inst_mem = NULL;
    g_inst = NULL;
    g_ninst = inst_cap = 0;
}

/** @brief The section entry i's keys are in. */
static const char *section_of(int i)
{
    return g_inst[i].mci ? s_mci : s_drivers;
}

/**
 * @brief Removes entry i: DRV_REMOVE, its keys in SYSTEM.INI and
 * CONTROL.INI, and the related drivers CONTROL.INI names for it.
 * @param parent unused window for the drivers' own boxes
 * @param i the entry
 */
void inst_remove(HWND parent, int i)
{
    const char *sec = section_of(i);
    char alias[32], file[MAX_FILE], related[128];
    HGLOBAL h;
    HDRVR dr;
    char *p, *q;
    (void)parent;
    lstrcpy(alias, g_inst[i].alias);
    lstrcpy(file, g_inst[i].file);
    if ((dr = OpenDriver(alias, sec, 0)) != NULL) {
        SendDriverMessage(dr, DRV_REMOVE, 0, 0);
        CloseDriver(dr, 0, 0);
    }
    related[0] = 0;
    if ((h = cpl_section_keys(s_sysini, sec)) != NULL) {
        const char FAR *k;
        for (k = GlobalLock(h); *k; k += lstrlen(k) + 1) {
            char v[128];
            GetPrivateProfileString(sec, k, "", v, sizeof v, s_sysini);
            value_file(v);
            if (lstrcmpi(v, file))
                continue;
            WritePrivateProfileString(sec, k, NULL, s_sysini);
            WritePrivateProfileString(s_user, k, NULL, s_ctlini);
            if (!related[0])
                GetPrivateProfileString(s_related, k, "", related, sizeof related, s_ctlini);
            WritePrivateProfileString(s_related, k, NULL, s_ctlini);
        }
        GlobalUnlock(h);
        GlobalFree(h);
    }
    WritePrivateProfileString(s_desc, file, NULL, s_ctlini);
    inst_drop(i);
    for (p = related; *p; p = q) {          /* "a.drv,b.drv," */
        int r;
        for (q = p; *q && *q != ','; q++)
            ;
        if (*q)
            *q++ = 0;
        if (*p && (r = inst_find(p)) >= 0)
            inst_remove(parent, r);
    }
}

/* ---- the Drivers dialog ---- */

/** @brief The selected entry; -1 none. */
static int selected(void)
{
    int k = (int)SendMessage(main_list, LB_GETCURSEL, 0, 0);
    return k < 0 ? -1 : (int)SendMessage(main_list, LB_GETITEMDATA, k, 0);
}

/** @brief The buttons for the selected driver: Setup when it can be
 * configured (asked the first time), Remove when there is one. */
static void update_buttons(HWND dlg)
{
    int i = selected();
    if (i >= 0 && g_inst[i].config < 0) {
        HDRVR dr = OpenDriver(g_inst[i].alias, section_of(i), 0);
        g_inst[i].config = 0;
        if (dr) {
            g_inst[i].config = SendDriverMessage(dr, DRV_QUERYCONFIGURE, 0, 0) != 0;
            CloseDriver(dr, 0, 0);
        }
    }
    EnableWindow(GetDlgItem(dlg, IDC_SETUP), i >= 0 && g_inst[i].config > 0);
    EnableWindow(GetDlgItem(dlg, IDC_REMOVE), i >= 0);
}

/** @brief The first driver selected, the buttons with it. */
static void select_first(HWND dlg)
{
    SendMessage(main_list, LB_SETCURSEL, 0, 0);
    update_buttons(dlg);
}

/** @brief Cancel reads Close from now on. */
static void set_close(HWND dlg)
{
    char t[16];
    LoadString(g_hinst, IDS_CLOSE, t, sizeof t);
    SetDlgItemText(dlg, IDCANCEL, t);
}

/** @brief Remove: the question, then the driver taken out. */
static void remove_driver(HWND dlg)
{
    int i = selected();
    char f[200], t[320], title[20], desc[MAX_DESC];
    BOOL user = FALSE;
    HGLOBAL h;
    if (i < 0)
        return;
    lstrcpy(desc, g_inst[i].desc);
    /* one of its keys in [Userinstallable.drivers]? */
    if ((h = cpl_section_keys(s_ctlini, s_user)) != NULL) {
        const char FAR *k;
        for (k = GlobalLock(h); *k && !user; k += lstrlen(k) + 1) {
            char file[128];
            GetPrivateProfileString(section_of(i), k, "", file, sizeof file, s_sysini);
            value_file(file);
            user = !lstrcmpi(file, g_inst[i].file);
        }
        GlobalUnlock(h);
        GlobalFree(h);
    }
    LoadString(g_hinst, IDS_REMOVE, title, sizeof title);
    LoadString(g_hinst, user ? IDS_REMOVEQ : IDS_REQUIREDQ, f, sizeof f);
    wsprintf(t, f, (LPSTR)desc);
    if (MessageBox(dlg, t, title, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
        return;
    set_close(dlg);
    inst_remove(dlg, i);
    restart_dialog_text(IDS_REMOVED, desc);
    if (run_restart(dlg) == IDOK) {
        EndDialog(dlg, 1);
        return;
    }
    select_first(dlg);
    SetFocus(main_list);
}

/** @brief Setup: DRV_CONFIGURE. */
static void setup_driver(HWND dlg)
{
    int i = selected();
    HDRVR dr;
    DRVCONFIGINFO c;
    LRESULT r = 0;
    if (i < 0)
        return;
    if ((dr = OpenDriver(g_inst[i].alias, section_of(i), 0)) == NULL)
        return;
    c.dwDCISize = sizeof c;
    c.lpszDCISectionName = (LPSTR)section_of(i);
    c.lpszDCIAliasName = g_inst[i].alias;
    r = SendDriverMessage(dr, DRV_CONFIGURE, (LPARAM)(UINT)dlg, (LPARAM)(LPDRVCONFIGINFO)&c);
    CloseDriver(dr, 0, 0);
    set_close(dlg);
    if (r == DRVCNF_RESTART) {
        restart_dialog_text(IDS_CHANGED, "");
        if (run_restart(dlg) == IDOK)
            EndDialog(dlg, 1);
    }
}

BOOL FAR PASCAL __loadds DriversProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_helpmsg && msg) {
        ask_help(dlg, HC_DRIVERS);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG: {
        HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
        main_list = GetDlgItem(dlg, IDC_INSTALLED);
        read_section(TRUE);
        read_section(FALSE);
        PostMessage(dlg, WM_SELFIRST, 0, 0);
        SetCursor(old);
        return TRUE;                    /* the focus to the list */
    }
    case WM_SELFIRST:
        select_first(dlg);
        focus_list(main_list);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_INSTALLED:
            if (HIWORD(lp) == LBN_SELCHANGE)
                update_buttons(dlg);
            else if (HIWORD(lp) == LBN_DBLCLK && IsWindowEnabled(GetDlgItem(dlg, IDC_SETUP)))
                setup_driver(dlg);
            return TRUE;
        case IDC_ADD:
            add_driver(dlg);
            set_close(dlg);
            if (g_restart) {
                EndDialog(dlg, 1);
                return TRUE;
            }
            /* (a driver that did not load leaves nothing selected: drinst) */
            update_buttons(dlg);
            SetFocus(main_list);
            return TRUE;
        case IDC_REMOVE:
            remove_driver(dlg);
            return TRUE;
        case IDC_SETUP:
            setup_driver(dlg);
            return TRUE;
        case HC_DRIVERS:
            ask_help(dlg, HC_DRIVERS);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, 0);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        main_list = NULL;
        break;
    }
    return FALSE;
}

/** @brief Makes dir ("C:\DIR") the current drive and directory. */
static void set_dir(const char *dir)
{
    char d[MAX_PATHLEN];
    WORD dseg = SELECTOROF((char FAR *)d), doff = OFFSETOF((char FAR *)d);
    BYTE drive;
    int n;
    lstrcpyn(d, dir, sizeof d);
    n = lstrlen(d);
    if (n < 3 || d[1] != ':')
        return;
    if (n > 3 && d[n - 1] == '\\')
        d[n - 1] = 0;
    drive = (BYTE)((d[0] & 0xDF) - 'A');
    _asm {
        mov dl, drive
        mov ah, 0Eh
        call DOS3Call
        push ds
        mov dx, doff
        mov ds, dseg
        mov ah, 3Bh
        call DOS3Call
        pop ds
    }
}

/** @brief The applet, with the System directory current meanwhile; Restart
 * Now ends Windows and starts it again. */
static void drivers_applet(HWND parent)
{
    char was[MAX_PATHLEN], sys[MAX_PATHLEN];
    int r;
    if (running) {
        MessageBeep(0);
        return;
    }
    running = TRUE;
    g_restart = FALSE;
    cpl_curdir(was, sizeof was);
    if (cpl_sysdir(sys, sizeof sys))
        set_dir(sys);
    r = dialog(parent, DLG_DRIVERS, DriversProc);
    set_dir(was);
    inst_free();
    running = FALSE;
    if (r == 1)
        ExitWindows(EW_RESTARTWINDOWS, 0);
}

/**
 * @brief The Control Panel interface: one applet, described by
 * CPL_NEWINQUIRE only.
 */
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
        p->dwHelpContext = HC_DRIVERS;
        p->lData = 0;
        p->hIcon = LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_DRIVERS));
        LoadString(g_hinst, IDS_NAME, p->szName, sizeof p->szName);
        LoadString(g_hinst, IDS_INFO, p->szInfo, sizeof p->szInfo);
        lstrcpy(p->szHelpFile, "control.hlp");
        return 0;
    }
    case CPL_DBLCLK:
        drivers_applet(hwnd);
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
