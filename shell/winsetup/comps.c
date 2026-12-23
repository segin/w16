/**
 * @file comps.c
 * @brief Add/Remove Components: SETUP.INF [components] names up to six,
 *        each a section of lines "Title", bytes, group, files...; a check
 *        box for all of one, a list for some of it.
 */
#include <windows.h>
#include "winsetup.h"

#define MAXITEM 24

typedef struct {
    char title[40];             /* as its icon's */
    char group[24];             /* Program Manager's group, "" none */
    char files[80];             /* its files, with their disks, commas between */
    DWORD size;
    BOOL is, want;
} ITEM;
typedef struct {
    char name[40];
    ITEM far *item;
    HGLOBAL g;
    int n;
} COMP;

static COMP comp[6];
static int ncomp, current;

/** @brief A number with commas between the thousands. */
static void commas(DWORD v, char *b)
{
    char t[16];
    int n = wsprintf(t, "%lu", v), i;
    for (i = 0; i < n; i++) { *b++ = t[i]; if ((n - i - 1) % 3 == 0 && i < n - 1) *b++ = ','; }
    *b = 0;
}

/** @brief The n-th of an item's files. @return FALSE: no more */
static BOOL nth(ITEM far *it, int n, char *spec, int size)
{
    char f[80];
    lstrcpy(f, it->files);
    return inf_field(f, n, spec, size) && spec[0];
}

/** @brief Its file name without the disk, in the Windows directory. */
static void place(const char *spec, char *path) { join(path, win_dir, spec[1] == ':' ? spec + 2 : spec); }

/** @brief Read SETUP.INF and see what is there. */
static void load(void)
{
    char l[200], sec[40], t[80], spec[40], path[180];
    LPSTR c, d;
    int n, k;
    ncomp = 0;
    for (c = inf_section(&setup_inf, "components"); ncomp < 6 && inf_line(&c, l, sizeof l); ncomp++) {
        COMP *p = &comp[ncomp];
        inf_key(l, sec, sizeof sec);
        inf_field(l, 0, p->name, sizeof p->name);
        p->n = 0;
        p->g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)sizeof(ITEM) * MAXITEM);
        if (!p->g) break;
        p->item = (ITEM far *)GlobalLock(p->g);
        for (d = inf_section(&setup_inf, sec); p->n < MAXITEM && inf_line(&d, l, sizeof l); p->n++) {
            ITEM far *it = &p->item[p->n];
            inf_field(l, 0, t, sizeof t); lstrcpyn(it->title, t, sizeof it->title);
            inf_field(l, 1, t, sizeof t);
            for (it->size = 0, k = 0; t[k] >= '0' && t[k] <= '9'; k++) it->size = it->size * 10 + t[k] - '0';
            inf_field(l, 2, t, sizeof t); lstrcpyn(it->group, t, sizeof it->group);
            it->files[0] = 0;
            for (n = 3; inf_field(l, n, t, sizeof t); n++) {
                if (n > 3) lstrcat(it->files, ",");
                if (lstrlen(it->files) + lstrlen(t) < sizeof it->files - 1) lstrcat(it->files, t);
            }
            it->is = nth(it, 0, spec, sizeof spec);
            if (it->is) { place(spec, path); it->is = exists(path); }
            it->want = it->is;
        }
    }
}

/** @brief Give the lists back. */
static void unload(void)
{
    int k;
    for (k = 0; k < ncomp; k++) { GlobalUnlock(comp[k].g); GlobalFree(comp[k].g); }
}

/** @brief The numbers and check boxes as the choice is now. */
static void show(HWND h)
{
    DWORD used = 0, more = 0, sum;
    char t[24];
    int k, i, on;
    for (k = 0; k < ncomp; k++) {
        for (i = on = 0, sum = 0; i < comp[k].n; i++) {
            ITEM far *it = &comp[k].item[i];
            if (it->want) { on++; sum += it->size; }
            if (it->is) used += it->size;
            if (it->want && !it->is) more += it->size;
        }
        CheckDlgButton(h, IDC_COMP0 + k, !on ? 0 : on == comp[k].n ? 1 : 2);
        commas(sum, t);
        SetDlgItemText(h, IDC_SIZE0 + k, t);
    }
    commas(used, t); SetDlgItemText(h, IDC_USED, t);
    commas(more, t); SetDlgItemText(h, IDC_NEEDED, t);
}

/** @brief INT 21h AH=36h: a drive's sectors per cluster (AX), free
 *         clusters (BX), bytes per sector (CX). @param d 1 = A: */
static DWORD clusters(unsigned d, unsigned *bytes);
#pragma aux clusters = "mov ah, 36h" "int 21h" "mov [si], cx" "mov dx, bx" parm [dx] [si] value [dx ax] modify [bx cx];

/** @brief The bytes free on the Windows directory's drive. */
static DWORD disk_free(void)
{
    static unsigned bytes;
    DWORD r = clusters((win_dir[0] | 32) - 'a' + 1, &bytes);
    if (LOWORD(r) == 0xFFFF) return 0;
    return (DWORD)HIWORD(r) * (LOWORD(r) * bytes);
}

/** @brief Select Files: what is wanted at the right, what not at the left. */
BOOL CALLBACK _export FilesDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    COMP *c = &comp[current];
    char t[60];
    int i, from, to, k;
    switch (m) {
    case WM_INITDIALOG:
        center(h);
        SetDlgItemText(h, IDC_TEXT, c->name);
        for (i = 0; i < c->n; i++) {
            k = (int)SendDlgItemMessage(h, c->item[i].want ? IDC_LIST2 : IDC_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)c->item[i].title);
            SendDlgItemMessage(h, c->item[i].want ? IDC_LIST2 : IDC_LIST, LB_SETITEMDATA, k, i);
        }
        return TRUE;
    case WM_COMMAND:
        from = 0;
        if (wp == IDC_ADD || wp == IDC_ADDALL || (wp == IDC_LIST && HIWORD(lp) == LBN_DBLCLK)) from = IDC_LIST, to = IDC_LIST2;
        if (wp == IDC_REMOVE || (wp == IDC_LIST2 && HIWORD(lp) == LBN_DBLCLK)) from = IDC_LIST2, to = IDC_LIST;
        if (from) {
            for (i = (int)SendDlgItemMessage(h, from, LB_GETCOUNT, 0, 0) - 1; i >= 0; i--) {
                if (wp != IDC_ADDALL && !SendDlgItemMessage(h, from, LB_GETSEL, i, 0)) continue;
                k = (int)SendDlgItemMessage(h, from, LB_GETITEMDATA, i, 0);
                SendDlgItemMessage(h, from, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
                SendDlgItemMessage(h, from, LB_DELETESTRING, i, 0);
                SendDlgItemMessage(h, to, LB_SETITEMDATA, (WPARAM)SendDlgItemMessage(h, to, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t), k);
            }
            return TRUE;
        }
        if (wp == IDOK) {
            for (i = 0; i < c->n; i++) c->item[i].want = FALSE;
            for (i = (int)SendDlgItemMessage(h, IDC_LIST2, LB_GETCOUNT, 0, 0) - 1; i >= 0; i--)
                c->item[(int)SendDlgItemMessage(h, IDC_LIST2, LB_GETITEMDATA, i, 0)].want = TRUE;
            EndDialog(h, IDOK);
            return TRUE;
        }
        if (wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

/** @brief Take what is no longer wanted away, add what is. @return FALSE: given up */
static BOOL carry_out(HWND h)
{
    char spec[40], path[180], t[40], g[24];
    int k, i, n;
    BOOL pm = FALSE, ok = TRUE;
    OFSTRUCT of;
    for (k = 0; k < ncomp; k++) for (i = 0; i < comp[k].n && ok; i++) {
        ITEM far *it = &comp[k].item[i];
        if (it->want == it->is) continue;
        for (n = 0; nth(it, n, spec, sizeof spec) && ok; n++) {
            place(spec, path);
            if (it->want) ok = install_file(h, &setup_inf, spec, win_dir);
            else if (GetModuleHandle(path) && GetModuleUsage(GetModuleHandle(path))) {
                say(h, MB_ICONEXCLAMATION, "%s is running and stays.", (LPSTR)path);
                break;
            } else OpenFile(path, &of, OF_DELETE);
        }
        nth(it, 0, spec, sizeof spec);
        place(spec, path);
        if (exists(path) != it->want) continue;
        it->is = it->want;
        if (!it->group[0]) continue;
        if (!pm) pm = pm_begin();
        lstrcpy(t, it->title); lstrcpy(g, it->group);
        pm_exec("[CreateGroup(%s)]", (LPSTR)g);
        if (it->is) pm_exec("[AddItem(%s,%s)]", (LPSTR)(spec[1] == ':' ? spec + 2 : spec), (LPSTR)t);
        else pm_exec("[DeleteItem(%s)]", (LPSTR)t);
    }
    if (pm) pm_end();
    status(0);
    return ok;
}

/** @brief The box. */
BOOL CALLBACK _export ComponentsDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char t[24];
    int k, i, gone;
    switch (m) {
    case WM_INITDIALOG:
        center(h);
        for (k = 0; k < 6; k++) {
            int s = k < ncomp ? SW_SHOW : SW_HIDE;
            if (k < ncomp) SetDlgItemText(h, IDC_COMP0 + k, comp[k].name);
            ShowWindow(GetDlgItem(h, IDC_COMP0 + k), s);
            ShowWindow(GetDlgItem(h, IDC_SIZE0 + k), s);
            ShowWindow(GetDlgItem(h, IDC_FILES0 + k), s);
        }
        commas(disk_free(), t);
        SetDlgItemText(h, IDC_FREE, t);
        show(h);
        return TRUE;
    case WM_COMMAND:
        if (wp >= IDC_COMP0 && wp < (WPARAM)(IDC_COMP0 + ncomp)) {
            k = wp - IDC_COMP0;
            gone = IsDlgButtonChecked(h, wp) != 1;      /* (some or none: all of it) */
            for (i = 0; i < comp[k].n; i++) comp[k].item[i].want = gone;
            show(h);
            return TRUE;
        }
        if (wp >= IDC_FILES0 && wp < (WPARAM)(IDC_FILES0 + ncomp)) {
            current = wp - IDC_FILES0;
            if (run_dialog(h, DLG_FILES, (FARPROC)FilesDlg, 0) == IDOK) show(h);
            return TRUE;
        }
        if (wp == IDOK) {
            for (k = gone = 0; k < ncomp; k++) for (i = 0; i < comp[k].n; i++) if (comp[k].item[i].is && !comp[k].item[i].want) gone++;
            if (gone && say(h, MB_ICONQUESTION | MB_YESNO, "Setup will delete %d of the components from your hard disk. Do you want to go on?", gone) != IDYES) return TRUE;
            SetCursor(LoadCursor(NULL, IDC_WAIT));
            if (carry_out(h)) EndDialog(h, IDOK); else show(h);
            return TRUE;
        }
        if (wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
        if (wp == IDC_HELPBTN) WinHelp(h, "SETUP.HLP", HELP_CONTENTS, 0);
    }
    lp = lp;
    return FALSE;
}

/** @brief The command. */
void components(HWND h)
{
    load();
    run_dialog(h, DLG_COMPONENTS, (FARPROC)ComponentsDlg, 0);
    unload();
}
