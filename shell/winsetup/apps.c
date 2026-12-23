/**
 * @file apps.c
 * @brief Set Up Applications: programs found on the path and the drives,
 *        or named by the user, put into Program Manager's Applications
 *        group; a DOS program gets a .PIF made from APPS.INF.
 *
 * APPS.INF [dos.apps]: "NAME.EXE = "Title", KB needed, KB wanted, options",
 * the options words: win or full (window or whole screen), bgd (runs in
 * the background), exc (alone), gra (graphics), xms=KB, ems=KB, noclose
 * (the window stays at the end).
 */
#include <windows.h>
#include <commdlg.h>
#include <string.h>
#include "winsetup.h"
#include "../pifedit/pif.h"

#define MAXAPP 100

typedef struct {
    char title[44];
    char path[100];
    BOOL dos;
} APP;

static HGLOBAL gapp;
static APP far *app;
static int napp;
static INF apps_inf;
static BOOL stop;

#pragma pack(1)
static struct { char res[21]; BYTE attr; WORD time, date; DWORD size; char name[13]; } dta[12];
#pragma pack()

/** @brief INT 21h AH=1Ah, then 4Eh or 4Fh. @return 0: found */
static int find_dos(unsigned ax, const char *spec, void *d);
#pragma aux find_dos = "push ax" "mov dx, di" "mov ah, 1Ah" "int 21h" "pop ax" "mov dx, si" "mov cx, 10h" "int 21h" "sbb ax, ax" \
    parm [ax] [si] [di] value [ax] modify [cx dx];

/* (the PIF Editor's file code wants these) */
HINSTANCE g_inst;
HWND g_frame, g_view, g_adv;
BOOL g_enh = TRUE, g_dirty;
int rstr(UINT id, LPSTR buf, int cb) { id = id; if (cb) buf[0] = 0; return 0; }
int msgbox(HWND owner, UINT id, UINT flags) { owner = owner; id = id; flags = flags; return IDOK; }

/** @brief What a program file is.
 *  @param title its description, when it is Windows'
 *  @return 'W' a Windows program, 'D' DOS's, 0 neither */
static int kind_of(const char *path, char *title, int size)
{
    HFILE f = _lopen(path, OF_READ | OF_SHARE_DENY_NONE);
    BYTE h[64], n;
    WORD w;
    DWORD ne, at;
    int r = 'D';
    title[0] = 0;
    if (f == HFILE_ERROR) return 0;
    if (_lread(f, (LPSTR)h, 64) == 64 && h[0] == 'M' && h[1] == 'Z' && *(WORD *)(h + 24) >= 0x40) {
        ne = *(DWORD *)(h + 60);
        _llseek(f, ne, 0);
        if (_lread(f, (LPSTR)h, 64) == 64 && h[0] == 'N' && h[1] == 'E') {
            w = *(WORD *)(h + 12);
            r = 0;                      /* (a library; OS/2's) */
            if (!(w & 0x8000) && (h[54] == 2 || h[54] == 0)) {
                r = 'W';
                at = *(DWORD *)(h + 44);        /* the first of the non-resident names */
                if (at) {
                    _llseek(f, at, 0);
                    if (_lread(f, (LPSTR)&n, 1) == 1 && n) {
                        if (n > size - 1) n = (BYTE)(size - 1);
                        _lread(f, title, n);
                        title[n] = 0;
                    }
                }
            }
        } else if (h[0] == 'P' && h[1] == 'E') r = 'W';
    }
    _lclose(f);
    return r;
}

/** @brief One more program, unless it is there. */
static void add_app(const char *title, const char *path, BOOL dos)
{
    int i;
    char t[44];
    for (i = 0; i < napp; i++) if (!lstrcmpi(app[i].path, path)) return;
    if (napp == MAXAPP || lstrlen(path) >= sizeof app[0].path) return;
    lstrcpyn(t, title, sizeof t);
    for (i = 0; t[i]; i++) if (t[i] == ',' || t[i] == '(' || t[i] == ')' || t[i] == '"' || t[i] < ' ') t[i] = ' ';
    lstrcpy(app[napp].title, t);
    lstrcpy(app[napp].path, path);
    app[napp++].dos = dos;
}

/** @brief One file of a search: a program worth showing? */
static void consider(const char *dir, const char *name)
{
    char p[180], l[200], t[60];
    int k = lstrlen(name), kind;
    if (k < 5 || (lstrcmpi(name + k - 4, ".EXE") && lstrcmpi(name + k - 4, ".COM") && lstrcmpi(name + k - 4, ".BAT"))) return;
    if (!lstrcmpi(name + k - 4, ".EXE") || inf_find(&apps_inf, "dos.apps", name, l, sizeof l)) {
        join(p, dir, name);
        kind = !lstrcmpi(name + k - 4, ".EXE") ? kind_of(p, t, sizeof t) : 'D';
        if (kind == 'W') {
            if (!t[0]) lstrcpyn(t, name, k - 3);
            add_app(t, p, FALSE);
        } else if (kind == 'D' && inf_find(&apps_inf, "dos.apps", name, l, sizeof l)) {
            inf_field(l, 0, t, sizeof t);
            add_app(t, p, TRUE);
        }
    }
}

/** @brief A directory, and those in it. @param depth 0: only itself */
static void search(char *dir, int depth, int level)
{
    char spec[180];
    int n = lstrlen(dir), r;
    MSG m;
    if (level >= 12 || n > 80 || stop) return;
    if (!lstrcmpi(dir, win_dir) || !lstrcmpi(dir, sys_dir)) return;     /* (those have their groups) */
    while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
    status(dir);
    join(spec, dir, "*.*");
    for (r = find_dos(0x4E00, spec, &dta[level]); !r && !stop; r = find_dos(0x4F00, spec, &dta[level])) {
        AnsiUpper(dta[level].name);
        if (!(dta[level].attr & 0x10)) consider(dir, dta[level].name);
        else if (depth && dta[level].name[0] != '.') {
            join(dir + n, "", "");
            lstrcpy(spec, dir);
            join(dir, spec, dta[level].name);
            search(dir, depth, level + 1);
            dir[n] = 0;
            join(spec, dir, "*.*");
        }
    }
}

/** @brief A number in a list of options: "xms=1024". */
static int option(const char *l, const char *name)
{
    char t[24];
    int n, k = lstrlen(name), v;
    for (n = 3; inf_field(l, n, t, sizeof t); n++) {
        if (!lstrcmpi(t, name)) return 1;
        if (t[k] == '=') {
            t[k] = 0;
            if (!lstrcmpi(t, name)) { for (v = 0, k++; t[k] >= '0' && t[k] <= '9'; k++) v = v * 10 + t[k] - '0'; return v; }
        }
    }
    return 0;
}

/** @brief A DOS program's .PIF, in the Windows directory. @param pif its path @return FALSE: cannot */
static BOOL make_pif(APP far *a, char *pif)
{
    PIFVIEW v;
    char l[200], t[20], base[16], path[100];
    int k, e, n;
    BOOL enh;
    lstrcpy(path, a->path);
    for (k = lstrlen(path); k && path[k - 1] != '\\' && path[k - 1] != ':'; k--) ;
    lstrcpyn(base, path + k, 13);
    if (!inf_find(&apps_inf, "dos.apps", base, l, sizeof l)) lstrcpy(l, "x = \"\", 128, 640, full");
    for (e = 0; base[e] && base[e] != '.'; e++) ;
    lstrcpy(base + e, ".PIF");
    for (n = 0; n < 10; n++) {          /* another program's file is left alone */
        join(pif, win_dir, base);
        if (!exists(pif)) break;
        base[e > 7 ? 7 : e] = (char)('1' + n);
        lstrcpy(base + (e > 7 ? 8 : e + 1), ".PIF");
    }
    pif_new();
    for (enh = 0; enh < 2; enh++) {
        pif_get(&v, enh);
        lstrcpyn(v.title, a->title, sizeof v.title);
        lstrcpyn(v.program, path, sizeof v.program);
        lstrcpyn(v.dir, path, k > 3 ? k : k + 1);
        inf_field(l, 1, t, sizeof t);
        for (v.memreq = 0, n = 0; t[n] >= '0' && t[n] <= '9'; n++) v.memreq = v.memreq * 10 + t[n] - '0';
        if (enh) {
            inf_field(l, 2, t, sizeof t);
            for (v.memdes = 0, n = 0; t[n] >= '0' && t[n] <= '9'; n++) v.memdes = v.memdes * 10 + t[n] - '0';
            if (!v.memdes) v.memdes = 640;
            if (option(l, "win")) v.flags386 &= ~0x08; else v.flags386 |= 0x08;
            if (option(l, "bgd")) v.flags386 |= 0x02;
            if (option(l, "exc")) v.flags386 |= 0x04;
            if (option(l, "gra")) v.video386 |= 0x40;
            if ((n = option(l, "ems")) != 0) v.emslim = n;
        }
        if ((n = option(l, "xms")) != 0) v.xmslim = n;
        v.closeset = TRUE;
        if (option(l, "noclose")) v.f63 &= ~0x10; else v.f63 |= 0x10;
        pif_put(&v, enh);
    }
    return pif_save(pif);
}

/** @brief One program into a group. @return FALSE: refused */
static BOOL set_up(APP far *a, const char *group)
{
    char pif[180], t[44], p[100];
    lstrcpy(t, a->title);
    lstrcpy(p, a->path);
    pm_exec("[CreateGroup(%s)]", (LPSTR)group);
    pm_exec("[ReplaceItem(%s)]", (LPSTR)t);
    if (!a->dos) return pm_exec("[AddItem(%s,%s)]", (LPSTR)p, (LPSTR)t);
    return make_pif(a, pif) && pm_exec("[AddItem(%s,%s)]", (LPSTR)pif, (LPSTR)t);
}

/** @brief Which drives to search. */
BOOL CALLBACK _export SearchDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char t[40];
    int d;
    if (m == WM_INITDIALOG) {
        center(h);
        SendDlgItemMessage(h, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)"Path");
        for (d = 2; d < 26; d++) {
            UINT k = GetDriveType(d);
            if (k != DRIVE_FIXED && k != DRIVE_REMOTE) continue;
            wsprintf(t, "%c: (%s Drive)", d + 'A', (LPSTR)(k == DRIVE_FIXED ? "Local" : "Network"));
            SendDlgItemMessage(h, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
        return TRUE;
    }
    if (m == WM_COMMAND && wp == IDOK) {
        char dir[180], path[600];
        int n = (int)SendDlgItemMessage(h, IDC_LIST, LB_GETCOUNT, 0, 0), i, k;
        if (!SendDlgItemMessage(h, IDC_LIST, LB_GETSELCOUNT, 0, 0)) { say(h, MB_ICONINFORMATION, "Choose where Setup is to search first."); return TRUE; }
        SetCursor(LoadCursor(NULL, IDC_WAIT));
        for (i = 0; i < n && !stop; i++) {
            if (!SendDlgItemMessage(h, IDC_LIST, LB_GETSEL, i, 0)) continue;
            SendDlgItemMessage(h, IDC_LIST, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
            if (t[1] == ':') { wsprintf(dir, "%c:\\", t[0]); search(dir, 1, 0); continue; }
            {   LPSTR e = GetDOSEnvironment();  /* PATH= */
                while (*e && !(e[0] == 'P' && e[1] == 'A' && e[2] == 'T' && e[3] == 'H' && e[4] == '=')) e += lstrlen(e) + 1;
                lstrcpyn(path, *e ? e + 5 : e, sizeof path); }
            for (k = 0; path[k] && !stop;) {
                int o = 0;
                while (path[k] && path[k] != ';') { if (o < 80) dir[o++] = path[k]; k++; }
                if (path[k]) k++;
                while (o > 3 && dir[o - 1] == '\\') o--;
                dir[o] = 0;
                if (o) { AnsiUpper(dir); search(dir, 0, 0); }
            }
        }
        status(0);
        EndDialog(h, IDOK);
        return TRUE;
    }
    if (m == WM_COMMAND && wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    if (m == WM_COMMAND && wp == IDC_HELPBTN) WinHelp(h, "SETUP.HLP", HELP_CONTENTS, 0);
    lp = lp;
    return FALSE;
}

/** @brief The programs found: those at the right are set up. */
BOOL CALLBACK _export SelectDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char t[60], p[100];
    int i, k, from = 0, to = 0, n;
    switch (m) {
    case WM_INITDIALOG:
        center(h);
        for (i = 0; i < napp; i++) {
            lstrcpy(t, app[i].title);
            k = (int)SendDlgItemMessage(h, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
            SendDlgItemMessage(h, IDC_LIST, LB_SETITEMDATA, k, i);
        }
        return TRUE;
    case WM_COMMAND:
        if (wp == IDC_ADD || wp == IDC_ADDALL || (wp == IDC_LIST && HIWORD(lp) == LBN_DBLCLK)) from = IDC_LIST, to = IDC_LIST2;
        if (wp == IDC_REMOVE || (wp == IDC_LIST2 && HIWORD(lp) == LBN_DBLCLK)) from = IDC_LIST2, to = IDC_LIST;
        if (!from && (wp == IDC_LIST || wp == IDC_LIST2) && HIWORD(lp) == LBN_SELCHANGE) {
            i = (int)SendDlgItemMessage(h, wp, LB_GETCARETINDEX, 0, 0);
            k = (int)SendDlgItemMessage(h, wp, LB_GETITEMDATA, i, 0);
            if (i >= 0 && k >= 0 && k < napp) { lstrcpy(p, app[k].path); SetDlgItemText(h, IDC_PATH, p); }
            return TRUE;
        }
        if (from) {
            for (i = (int)SendDlgItemMessage(h, from, LB_GETCOUNT, 0, 0) - 1; i >= 0; i--) {
                if (wp != IDC_ADDALL && !SendDlgItemMessage(h, from, LB_GETSEL, i, 0)) continue;
                k = (int)SendDlgItemMessage(h, from, LB_GETITEMDATA, i, 0);
                SendDlgItemMessage(h, from, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
                SendDlgItemMessage(h, from, LB_DELETESTRING, i, 0);
                n = (int)SendDlgItemMessage(h, to, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
                SendDlgItemMessage(h, to, LB_SETITEMDATA, n, k);
            }
            return TRUE;
        }
        if (wp == IDOK) {
            n = (int)SendDlgItemMessage(h, IDC_LIST2, LB_GETCOUNT, 0, 0);
            SetCursor(LoadCursor(NULL, IDC_WAIT));
            if (n && pm_begin()) {
                for (i = 0; i < n; i++) {
                    k = (int)SendDlgItemMessage(h, IDC_LIST2, LB_GETITEMDATA, i, 0);
                    lstrcpy(t, app[k].title);
                    status(t);
                    if (!set_up(&app[k], "Applications")) { say(h, MB_ICONEXCLAMATION, "Setup cannot set up %s.", (LPSTR)t); break; }
                }
                pm_end();
                status(0);
            }
            EndDialog(h, IDOK);
            return TRUE;
        }
        if (wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
        if (wp == IDC_HELPBTN) WinHelp(h, "SETUP.HLP", HELP_CONTENTS, 0);
    }
    return FALSE;
}

/** @brief A program the user names, and its group. */
BOOL CALLBACK _export SpecifyDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char p[130], g[60], t[60];
    HGLOBAL list;
    LPSTR s;
    int n, k;
    if (m == WM_INITDIALOG) {
        center(h);
        SendDlgItemMessage(h, IDC_PATH, EM_LIMITTEXT, 98, 0);
        if (pm_begin()) {
            if ((list = pm_groups()) != 0) {
                for (s = (LPSTR)GlobalLock(list); *s;) {
                    for (n = 0; *s && *s != '\r' && *s != '\n'; s++) if (n < sizeof g - 1) g[n++] = *s;
                    g[n] = 0;
                    while (*s == '\r' || *s == '\n') s++;
                    if (n) SendDlgItemMessage(h, IDC_GROUPS, CB_ADDSTRING, 0, (LPARAM)(LPSTR)g);
                }
                GlobalUnlock(list);
                GlobalFree(list);
            }
            pm_end();
        }
        if ((int)SendDlgItemMessage(h, IDC_GROUPS, CB_FINDSTRINGEXACT, -1, (LPARAM)(LPSTR)"Applications") < 0)
            SendDlgItemMessage(h, IDC_GROUPS, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"Applications");
        SendDlgItemMessage(h, IDC_GROUPS, CB_SELECTSTRING, -1, (LPARAM)(LPSTR)"Applications");
        return TRUE;
    }
    if (m != WM_COMMAND) return FALSE;
    if (wp == IDC_BROWSE) {
        OPENFILENAME of;
        memset(&of, 0, sizeof of);
        p[0] = 0;
        of.lStructSize = sizeof of; of.hwndOwner = h; of.lpstrFile = p; of.nMaxFile = 98;
        of.lpstrFilter = "Programs (*.EXE;*.COM;*.BAT)\0*.EXE;*.COM;*.BAT\0All Files (*.*)\0*.*\0";
        of.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
        if (GetOpenFileName(&of)) SetDlgItemText(h, IDC_PATH, p);
        return TRUE;
    }
    if (wp == IDOK) {
        GetDlgItemText(h, IDC_PATH, p, sizeof p);
        AnsiUpper(p);
        GetDlgItemText(h, IDC_GROUPS, g, sizeof g);
        if (!p[0] || p[1] != ':' || !exists(p)) { say(h, MB_ICONEXCLAMATION, "Setup cannot find the program. Give its whole path, such as C:\\DOS\\EDIT.COM."); return TRUE; }
        k = kind_of(p, t, sizeof t);
        n = lstrlen(p);
        if (!k && n > 4) k = 'D';
        if (!t[0]) {
            char l[200];
            for (; n && p[n - 1] != '\\' && p[n - 1] != ':'; n--) ;
            if (k == 'D' && inf_find(&apps_inf, "dos.apps", p + n, l, sizeof l)) inf_field(l, 0, t, sizeof t);
            else { lstrcpyn(t, p + n, 13); for (n = 0; t[n] && t[n] != '.'; n++) ; t[n] = 0; }
        }
        napp = 0;
        add_app(t, p, k == 'D');
        SetCursor(LoadCursor(NULL, IDC_WAIT));
        if (pm_begin()) {
            if (!set_up(&app[0], g[0] ? g : "Applications")) say(h, MB_ICONEXCLAMATION, "Setup cannot set up %s.", (LPSTR)p);
            pm_end();
        }
        EndDialog(h, IDOK);
        return TRUE;
    }
    if (wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    lp = lp;
    return FALSE;
}

/** @brief Search, or be told? */
BOOL CALLBACK _export AppsDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_INITDIALOG) { center(h); CheckRadioButton(h, IDC_SEARCH, IDC_SPECIFY, IDC_SEARCH); return TRUE; }
    if (m == WM_COMMAND && wp == IDOK) { EndDialog(h, IsDlgButtonChecked(h, IDC_SEARCH) ? IDC_SEARCH : IDC_SPECIFY); return TRUE; }
    if (m == WM_COMMAND && wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    if (m == WM_COMMAND && wp == IDC_HELPBTN) WinHelp(h, "SETUP.HLP", HELP_CONTENTS, 0);
    lp = lp;
    return FALSE;
}

/** @brief The list's memory and APPS.INF. */
static BOOL begin(void)
{
    char p[180];
    napp = 0; stop = FALSE;
    join(p, sys_dir, "APPS.INF");
    inf_open(&apps_inf, p);
    if ((gapp = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)sizeof(APP) * MAXAPP)) == 0) return FALSE;
    app = (APP far *)GlobalLock(gapp);
    return TRUE;
}
static void end(void)
{
    GlobalUnlock(gapp);
    GlobalFree(gapp);
    inf_close(&apps_inf);
}

/** @brief Search, then let the user choose. */
void search_apps(HWND h)
{
    if (!begin()) return;
    if (run_dialog(h, DLG_SEARCH, (FARPROC)SearchDlg, 0) == IDOK) {
        if (napp) run_dialog(h, DLG_SELECT, (FARPROC)SelectDlg, 0);
        else say(h, MB_ICONINFORMATION, "Setup did not find any applications it could set up for use with w16.");
    }
    end();
}

/** @brief The command. */
void setup_apps(HWND h)
{
    int r = run_dialog(h, DLG_APPS, (FARPROC)AppsDlg, 0);
    if (r == IDC_SEARCH) search_apps(h);
    else if (r == IDC_SPECIFY && begin()) { run_dialog(h, DLG_SPECIFY, (FARPROC)SpecifyDlg, 0); end(); }
}
