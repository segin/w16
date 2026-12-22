/**
 * @file add.c
 * @brief DRIVERS.CPL: Add, the disk prompt and its Browse, the driver's
 * files copied, the driver installed.
 *
 * Observed on Windows 3.1 (tests/scripts/cpl/dr*.txt; ARCHITECTURE.md
 * 14.10):
 *
 * Add lists SETUP.INF's drivers, "Unlisted or Updated Driver" first; a
 * SETUP.INF without any goes straight to the disk prompt. The unlisted one
 * asks for a disk until its directory has an OEMSETUP.INF with drivers (a
 * wrong one just asks again; the path stays for the next time, A:\ at
 * first) and lists those. Cancel anywhere returns to the Drivers dialog.
 *
 * A driver: its file already in the System directory brings Driver Exists
 * (New, Current, Cancel). It is copied (expanded, "name.dr_" too) from the
 * directory known, else after the prompt for the disk [disks] names; then
 * its VxDs, over the ones that are there, each with a [386Enh] device=
 * line at the section's end, unless it has one. A driver of the same file in
 * the list is removed first (DRV_REMOVE and all, as Remove does). Then the
 * driver is opened by its file name; when that fails, "Cannot load ..."
 * and nothing in SYSTEM.INI but the VxD lines. DRV_INSTALL (window 0, the
 * section and first alias), DRV_QUERYCONFIGURE and, when it answers
 * nonzero, DRV_CONFIGURE; a DRVCNF_CANCEL from either stops nothing,
 * DRVCNF_RESTART from either brings up System Setting Change at the end.
 * Keys: one per type in [drivers] ([mci] when the description starts with
 * "[MCI]"), with a number after a type that is taken. CONTROL.INI:
 * [drivers.desc] <file>=<description>, [Userinstallable.drivers]
 * <first alias>=<file>, [related.desc] <first alias>=<related files, each
 * with a comma>. The related drivers are installed after it.
 */
#include "drivers.h"
#include <commdlg.h>
#include <lzexpand.h>

extern void FAR PASCAL DOS3Call(void);      /* KERNEL.102: INT 21h */

#define MAX_INF 128                     /* entries read of an INF file */

static HGLOBAL inf_mem;
static INFDRV FAR *inf;                 /* the INF file being used */
static int ninf;
static char inf_path[MAX_PATHLEN];
static char path[MAX_PATHLEN] = "A:\\"; /* the disk prompt's */
static BOOL path_known;                 /* a file was found there */
static char prompt[200];
static char exists_file[16];
static BOOL want_restart;
static BOOL browsed;                    /* Browse's OK: browse_dir */
static char browse_dir[MAX_PATHLEN];

/* ---- the disk prompt ---- */

/** @brief Browse's hook: the prompt's text, Help. */
UINT FAR PASCAL __loadds BrowseHook(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == g_helpmsg && msg) {
        ask_help(dlg, HC_BROWSE);
        return TRUE;
    }
    if (msg == WM_INITDIALOG) {
        SetDlgItemText(dlg, IDC_BRPROMPT, prompt);
        return TRUE;
    }
    if (msg == WM_COMMAND && wp == HC_BROWSE) {
        ask_help(dlg, HC_BROWSE);
        return TRUE;
    }
    if (msg == WM_COMMAND && wp == IDOK) {
        /* the directory selected in the list entered, then taken: COMMDLG
           keeps the one it shows as the current directory */
        HWND lb = GetDlgItem(dlg, 0x461);
        if (SendMessage(lb, LB_GETCURSEL, 0, 0) != LB_ERR)
            SendMessage(dlg, WM_COMMAND, 0x461, MAKELPARAM(lb, LBN_DBLCLK));
        browsed = cpl_curdir(browse_dir, sizeof browse_dir - 2);
        EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief Browse: a directory chosen in COMMDLG's dialog into the path. */
static void browse(HWND dlg)
{
    OPENFILENAME o;
    char file[MAX_PATHLEN];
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
    o.lpfnHook = (UINT (CALLBACK *)(HWND, UINT, WPARAM, LPARAM))BrowseHook;
    o.lpTemplateName = MAKEINTRESOURCE(DLG_BROWSE);
    o.Flags = OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    browsed = FALSE;
    GetOpenFileName(&o);                /* (0: the hook ends it) */
    if (browsed) {
        k = lstrlen(browse_dir);
        if (browse_dir[k - 1] != '\\')
            lstrcpy(browse_dir + k, "\\");
        SetDlgItemText(dlg, IDC_PATH, browse_dir);
        SetFocus(GetDlgItem(dlg, IDC_PATH));
    }
}

BOOL FAR PASCAL __loadds InstallProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == g_helpmsg && msg) {
        ask_help(dlg, HC_INSTALL);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDC_PROMPT, prompt);
        SetDlgItemText(dlg, IDC_PATH, path);
        SendDlgItemMessage(dlg, IDC_PATH, EM_LIMITTEXT, sizeof path - 16, 0);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDOK:
            GetDlgItemText(dlg, IDC_PATH, path, sizeof path);
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_BROWSE:
            browse(dlg);
            return TRUE;
        case HC_INSTALL:
            ask_help(dlg, HC_INSTALL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- files ---- */

/** @brief OpenFile(OF_EXIST) or, of a compressed copy, LZOpenFile, without
 * the critical error box of an empty drive. */
static BOOL file_there(const char *name)
{
    OFSTRUCT of;
    UINT old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    HFILE f = LZOpenFile(name, &of, OF_READ | OF_SHARE_DENY_NONE);
    if (f >= 0)
        LZClose(f);
    SetErrorMode(old);
    return f >= 0;
}

/** @brief INT 21h 56h: renames a file. */
static BOOL dos_rename(const char *from, const char *to)
{
    WORD ok = 0;
    WORD fseg = SELECTOROF((const char FAR *)from), foff = OFFSETOF((const char FAR *)from);
    WORD tseg = SELECTOROF((const char FAR *)to), toff = OFFSETOF((const char FAR *)to);
    _asm {
        push ds
        push di
        mov di, toff
        mov es, tseg
        mov dx, foff
        mov ds, fseg
        mov ah, 56h
        call DOS3Call
        pop di
        pop ds
        mov ax, 1
        jnc rnok
        xor ax, ax
    rnok:
        mov ok, ax
    }
    return ok;
}

/**
 * @brief Copies a file into the System directory, expanded, under a
 * temporary name first (a failed copy leaves the old file).
 * @param dir where it is
 * @param file its name
 * @return 1 done, 0 not there, -1 cannot be written
 */
static int copy_file(const char *dir, const char *file)
{
    char src[MAX_PATHLEN + 16], dst[MAX_PATHLEN], tmp[MAX_PATHLEN];
    OFSTRUCT os, od;
    HFILE hs, hd;
    LONG r;
    UINT old;
    cpl_join(src, sizeof src, dir, file);
    cpl_sysdir(dst, sizeof dst - 14);
    lstrcpy(tmp, dst);
    lstrcat(dst, file);
    lstrcat(tmp, "W16DRV.TMP");
    old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    hs = LZOpenFile(src, &os, OF_READ | OF_SHARE_DENY_NONE);
    SetErrorMode(old);
    if (hs < 0)
        return 0;
    OpenFile(dst, &od, OF_PARSE);
    if (!lstrcmpi(os.szPathName, od.szPathName)) {
        LZClose(hs);                    /* the System directory itself */
        return 1;
    }
    hd = LZOpenFile(tmp, &od, OF_CREATE);
    if (hd < 0) {
        LZClose(hs);
        return -1;
    }
    r = LZCopy(hs, hd);
    LZClose(hs);
    LZClose(hd);
    if (r < 0) {
        cpl_delete(tmp);
        return -1;
    }
    cpl_delete(dst);
    if (!dos_rename(tmp, dst)) {
        cpl_delete(tmp);
        return -1;
    }
    return 1;
}

/**
 * @brief One of a driver's files into the System directory, its disk asked
 * for until it is there.
 * @param dlg the owner of the prompt
 * @param disk the disk's key in the INF file
 * @param file the file
 * @return FALSE when the user gave up or it cannot be written
 */
static BOOL get_file(HWND dlg, const char *disk, const char *file)
{
    char name[80], sub[80], f[100], t[MAX_PATHLEN];
    int r = 0;
    inf_disk(inf_path, disk, name, sub, sizeof name);
    LoadString(g_hinst, IDS_DISK, f, sizeof f);
    wsprintf(prompt, f, (LPSTR)name, (LPSTR)file);
    if (path_known)
        r = copy_file(path, file);
    while (r == 0) {
        if (dialog(dlg, DLG_INSTALL, InstallProc) != IDOK)
            return FALSE;
        r = copy_file(path, file);
        if (r == 0 && sub[0]) {         /* a copy of all the disks */
            cpl_join(t, sizeof t, path, sub);
            r = copy_file(t, file);
        }
        if (r > 0)
            path_known = TRUE;
    }
    if (r < 0) {
        char m[240], title[32];
        LoadString(g_hinst, IDS_ERROR, title, sizeof title);
        LoadString(g_hinst, IDS_NOCOPY, f, sizeof f);
        wsprintf(m, f, (LPSTR)file);
        MessageBox(dlg, m, title, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    return TRUE;
}

/* ---- [386Enh] device= ---- */

/** @brief Do n characters of far a equal b (any case), b ending there? */
static BOOL same_n(const char FAR *a, const char *b, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if ((BYTE)AnsiUpper((LPSTR)(DWORD)(BYTE)a[i]) != (BYTE)AnsiUpper((LPSTR)(DWORD)(BYTE)b[i]))
            return FALSE;
    return b[n] == 0;
}

/**
 * @brief A device= line for a VxD in SYSTEM.INI [386Enh], right before the
 * next section, after a blank line there as 3.1 puts it (WritePrivateProfileString keeps one line per key, so the file is
 * rewritten here), unless a line names the file already.
 * @return FALSE when the file could not be changed
 */
static BOOL add_vxd(const char *vxd)
{
    char ini[MAX_PATHLEN], line[48];
    OFSTRUCT of;
    HFILE f;
    HGLOBAL h;
    char FAR *b;
    UINT n, i, ins = 0, add;
    BOOL in = FALSE, ok = FALSE, have = FALSE, newsec = FALSE;
    if (!cpl_windir(ini, sizeof ini - 12))
        return FALSE;
    lstrcat(ini, s_sysini);
    WritePrivateProfileString(NULL, NULL, NULL, s_sysini);  /* KERNEL's copy written, forgotten */
    if ((f = OpenFile(ini, &of, OF_READ)) == HFILE_ERROR)
        return FALSE;
    n = (UINT)_llseek(f, 0, 2);
    if (_llseek(f, 0, 2) > 0xF000L || !(h = GlobalAlloc(GMEM_MOVEABLE, n + 80L))) {
        _lclose(f);
        return FALSE;
    }
    b = GlobalLock(h);
    _llseek(f, 0, 0);
    if (_lread(f, b, n) != n)
        n = 0;
    _lclose(f);
    for (i = 0; i < n && !have;) {
        UINT s = i, e, x;
        while (i < n && b[i] != '\n')
            i++;
        e = i;
        if (i < n)
            i++;
        while (e > s && (b[e - 1] == '\r' || b[e - 1] == ' '))
            e--;
        while (s < e && b[s] == ' ')
            s++;
        if (s < e && b[s] == '[') {
            if (in && !ins)
                ins = s;                /* the head of the next section */
            in = e - s == 8 && same_n(b + s, "[386Enh]", 8);
            continue;
        }
        if (!in || e - s < 7 || !same_n(b + s, "device", 6))
            continue;
        for (x = s + 6; x < e && b[x] == ' '; x++)
            ;
        if (x == e || b[x] != '=')
            continue;
        for (x = e; x > s && b[x - 1] != '\\' && b[x - 1] != '=' && b[x - 1] != ' '; x--)
            ;
        have = (int)(e - x) == lstrlen(vxd) && same_n(b + x, vxd, e - x);
    }
    if (!have && n) {
        if (!ins) {
            ins = n;
            newsec = !in;
        }
        wsprintf(line, "%s%sdevice=%s\r\n", (LPSTR)(ins && b[ins - 1] != '\n' ? "\r\n" : ""),
                 (LPSTR)(newsec ? "[386Enh]\r\n" : ""), (LPSTR)vxd);
        add = lstrlen(line);
        for (i = n; i > ins; i--)
            b[i + add - 1] = b[i - 1];
        for (i = 0; i < add; i++)
            b[ins + i] = line[i];
        if ((f = OpenFile(ini, &of, OF_WRITE)) != HFILE_ERROR) {
            ok = _lwrite(f, b, n + add) == n + add;
            _lclose(f);
        }
    }
    GlobalUnlock(h);
    GlobalFree(h);
    return ok || have;
}

/* ---- installing ---- */

BOOL FAR PASCAL __loadds ExistsProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        char f[160], t[200];
        LoadString(g_hinst, IDS_EXISTS, f, sizeof f);
        wsprintf(t, f, (LPSTR)exists_file);
        SetDlgItemText(dlg, IDC_EXTEXT, t);
        SendDlgItemMessage(dlg, -1, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_EXCLAMATION), 0);
        return TRUE;
    }
    case WM_COMMAND:
        if (wp == IDC_NEW || wp == IDC_CURRENT || wp == IDCANCEL) {
            EndDialog(dlg, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Takes the next part of a comma-separated list.
 * @param pp the rest; moved on
 * @param d the part, its blanks gone
 * @param size d's size
 * @return FALSE at the end
 */
static BOOL part(const char **pp, char *d, int size)
{
    const char *p = *pp;
    int n = 0;
    while (*p == ' ' || *p == ',')
        p++;
    if (!*p)
        return FALSE;
    for (; *p && *p != ','; p++)
        if (n < size - 1 && *p != ' ' && *p != '\t')
            d[n++] = *p;
    d[n] = 0;
    *pp = p;
    return TRUE;
}

/** @brief The key a type gets: itself, or, when it or it with a number is
 * taken, with the number after the highest one (observed: MIDI1 there and
 * MIDI not gives MIDI2, drtwo). */
static void free_alias(const char *sec, const char *type, char *alias, int size)
{
    char v[4];
    int i, top = -1;
    for (i = 0; i < 20; i++) {
        lstrcpyn(alias, type, size - 4);
        if (i)
            wsprintf(alias + lstrlen(alias), "%d", i);
        if (GetPrivateProfileString(sec, alias, "", v, sizeof v, s_sysini))
            top = i;
    }
    lstrcpyn(alias, type, size - 4);
    if (top >= 0)
        wsprintf(alias + lstrlen(alias), "%d", top + 1);
}

/** @brief An INF line by its key; -1 none. */
static int inf_find(const char *key)
{
    int i;
    for (i = 0; i < ninf; i++)
        if (!lstrcmpi(inf[i].key, key))
            return i;
    return -1;
}

/** @brief "Cannot load the ... driver" */
static void cant_load(HWND dlg, const char *desc)
{
    char f[180], t[280], title[32];
    LoadString(g_hinst, IDS_ERROR, title, sizeof title);
    LoadString(g_hinst, IDS_CANTLOAD, f, sizeof f);
    wsprintf(t, f, (LPSTR)desc);
    MessageBox(dlg, t, title, MB_OK | MB_ICONEXCLAMATION);
}

/**
 * @brief Installs one INF line's driver, its files, its keys, then the
 * related drivers (see the top of this file).
 * @param dlg the dialog the boxes belong to
 * @param n the line
 * @param depth 0; more for a related driver, whose own related ones are
 * left alone
 * @return FALSE when it was given up or failed
 */
static BOOL install(HWND dlg, int n, int depth)
{
    INFDRV e = inf[n];
    INSTALLED d;
    char sysfile[MAX_PATHLEN], item[40], related[128];
    const char *sec, *p;
    BOOL current = FALSE;
    DRVCONFIGINFO c;
    HDRVR dr;
    int i, at;

    cpl_sysdir(sysfile, sizeof sysfile - 16);
    lstrcat(sysfile, e.file);
    if (cpl_file_size(sysfile) >= 0) {
        int r;
        lstrcpy(exists_file, e.file);
        r = dialog(dlg, DLG_EXISTS, ExistsProc);
        if (r != IDC_NEW && r != IDC_CURRENT)
            return FALSE;
        current = r == IDC_CURRENT;
    }
    if (!current && !get_file(dlg, e.disk, e.file))
        return FALSE;
    for (p = e.vxds; part(&p, item, sizeof item);) {
        char *f, disk[8];
        for (f = item; *f && *f != ':'; f++)
            ;
        if (*f) {
            *f++ = 0;
            lstrcpyn(disk, item, sizeof disk);
        } else {
            f = item;
            lstrcpy(disk, e.disk);
        }
        cpl_sysdir(sysfile, sizeof sysfile - 16);
        lstrcat(sysfile, f);
        if (!(current && cpl_file_size(sysfile) >= 0) && !get_file(dlg, disk, f))
            return FALSE;
        add_vxd(f);
    }
    if ((i = inst_find(e.file)) >= 0)
        inst_remove(dlg, i);

    d.mci = lstrlen(e.desc) >= 5 && same_n(e.desc, "[MCI]", 5);
    sec = d.mci ? "MCI" : "Drivers";
    lstrcpy(d.file, e.file);
    lstrcpy(d.desc, e.desc);
    d.alias[0] = 0;
    d.config = 0;
    p = e.types;
    if (part(&p, item, sizeof item - 4))
        free_alias(sec, item, d.alias, sizeof d.alias);
    at = inst_add(&d);
    dr = OpenDriver(e.file, NULL, 0);
    if (!dr || at < 0 || !d.alias[0]) {
        if (dr)
            CloseDriver(dr, 0, 0);
        cant_load(dlg, e.desc);
        if (at >= 0)
            inst_drop(at);
        return FALSE;
    }
    /* the keys */
    for (p = e.types; part(&p, item, sizeof item - 4);) {
        char alias[32];
        free_alias(sec, item, alias, sizeof alias);
        WritePrivateProfileString(sec, alias, e.file, s_sysini);
    }
    related[0] = 0;
    if (!depth)
        for (p = e.related; part(&p, item, sizeof item);)
            if ((i = inf_find(item)) >= 0 && i != n
                    && lstrlen(related) + 16 < (int)sizeof related) {
                far_cpyn(related + lstrlen(related), inf[i].file, 16);
                lstrcat(related, ",");
            }
    WritePrivateProfileString(s_desc, e.file, e.desc, s_ctlini);
    WritePrivateProfileString(s_user, d.alias, e.file, s_ctlini);
    WritePrivateProfileString(s_related, d.alias, related, s_ctlini);
    /* the driver's own part */
    c.dwDCISize = sizeof c;
    c.lpszDCISectionName = (LPSTR)sec;
    c.lpszDCIAliasName = d.alias;
    if (SendDriverMessage(dr, DRV_INSTALL, 0, (LPARAM)(LPDRVCONFIGINFO)&c) == DRVCNF_RESTART)
        want_restart = TRUE;
    if (SendDriverMessage(dr, DRV_QUERYCONFIGURE, 0, 0)) {
        g_inst[at].config = 1;
        if (SendDriverMessage(dr, DRV_CONFIGURE, (LPARAM)(UINT)dlg, (LPARAM)(LPDRVCONFIGINFO)&c)
                == DRVCNF_RESTART)
            want_restart = TRUE;
    }
    CloseDriver(dr, 0, 0);
    if (!depth)
        for (p = e.related; part(&p, item, sizeof item);)
            if ((i = inf_find(item)) >= 0 && i != n && inst_find(inf[i].file) < 0)
                install(dlg, i, 1);
    return TRUE;
}

/** @brief Installs INF line n and asks to restart if its driver wants it. */
static void install_ask(HWND dlg, int n)
{
    char desc[MAX_DESC];
    lstrcpy(desc, inf[n].desc);
    want_restart = FALSE;
    if (install(dlg, n, 0) && want_restart) {
        restart_dialog_text(IDS_ADDED, desc);
        run_restart(dlg);
    }
}

/* ---- the two lists ---- */

/** @brief Reads an INF file into inf. @return the number of its drivers */
static int load_inf(const char *name)
{
    lstrcpyn(inf_path, name, sizeof inf_path);
    ninf = inf_read(name, inf, MAX_INF);
    return ninf;
}

/** @brief Fills a sorted list box with inf's descriptions. */
static void fill_list(HWND lb)
{
    int i, at;
    for (i = 0; i < ninf; i++) {
        at = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPCSTR)inf[i].desc);
        if (at >= 0)
            SendMessage(lb, LB_SETITEMDATA, at, i);
    }
}

BOOL FAR PASCAL __loadds UnlistedProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND lb = GetDlgItem(dlg, IDC_UNLLIST);
    if (msg == g_helpmsg && msg) {
        ask_help(dlg, HC_UNLISTED);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        fill_list(lb);
        PostMessage(dlg, WM_SELFIRST, 0, 0);
        return TRUE;
    case WM_SELFIRST:
        SendMessage(lb, LB_SETCURSEL, 0, 0);
        focus_list(lb);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_UNLLIST:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDOK: {
            int k = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
            if (k >= 0)
                install_ask(dlg, (int)SendMessage(lb, LB_GETITEMDATA, k, 0));
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case HC_UNLISTED:
            ask_help(dlg, HC_UNLISTED);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief Unlisted or Updated Driver: the disk, then its list. */
static void unlisted(HWND dlg)
{
    char name[MAX_PATHLEN + 16];
    LoadString(g_hinst, IDS_ANYDISK, prompt, sizeof prompt);
    for (;;) {
        if (dialog(dlg, DLG_INSTALL, InstallProc) != IDOK)
            return;
        cpl_join(name, sizeof name, path, "OEMSETUP.INF");
        if (file_there(name) && load_inf(name))
            break;
    }
    path_known = TRUE;
    dialog(dlg, DLG_UNLISTED, UnlistedProc);
}

BOOL FAR PASCAL __loadds AddProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND lb = GetDlgItem(dlg, IDC_ADDLIST);
    if (msg == g_helpmsg && msg) {
        ask_help(dlg, HC_ADD);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG: {
        char t[64];
        if (!ninf) {                    /* nothing to list: the disk at once */
            unlisted(dlg);
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        fill_list(lb);
        LoadString(g_hinst, IDS_UNLISTED, t, sizeof t);
        SendMessage(lb, LB_INSERTSTRING, 0, (LPARAM)(LPSTR)t);
        SendMessage(lb, LB_SETITEMDATA, 0, -1);
        PostMessage(dlg, WM_SELFIRST, 0, 0);
        return TRUE;
    }
    case WM_SELFIRST:
        SendMessage(lb, LB_SETCURSEL, 0, 0);
        focus_list(lb);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_ADDLIST:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDOK: {
            int k = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
            if (k >= 0) {
                int n = (int)SendMessage(lb, LB_GETITEMDATA, k, 0);
                if (n < 0)
                    unlisted(dlg);
                else
                    install_ask(dlg, n);
            }
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case HC_ADD:
            ask_help(dlg, HC_ADD);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief Add, from the Drivers dialog. @return ADD_DONE, ADD_NOTHING when
 * out of memory */
int add_driver(HWND parent)
{
    char name[MAX_PATHLEN];
    inf_mem = GlobalAlloc(GMEM_MOVEABLE, (DWORD)MAX_INF * sizeof(INFDRV));
    if (!inf_mem) {
        char m[200], title[32];
        LoadString(g_hinst, IDS_ERROR, title, sizeof title);
        LoadString(g_hinst, IDS_NOMEM, m, sizeof m);
        MessageBox(parent, m, title, MB_OK | MB_ICONEXCLAMATION);
        return ADD_NOTHING;
    }
    inf = (INFDRV FAR *)GlobalLock(inf_mem);
    path_known = FALSE;
    cpl_sysdir(name, sizeof name - 12);
    lstrcat(name, "SETUP.INF");
    load_inf(name);
    dialog(parent, DLG_ADD, AddProc);
    GlobalUnlock(inf_mem);
    GlobalFree(inf_mem);
    inf_mem = NULL;
    inf = NULL;
    ninf = 0;
    return ADD_DONE;
}
