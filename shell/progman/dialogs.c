/*
 * dialogs.c - Run and About dialogs, program execution.
 */
#include "progman.h"

#ifdef PM_DEBUGLOG
void dbg(const char FAR *s, int v)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\PMDEBUG.LOG", &of, OF_WRITE);
    char n[8];
    if (f == HFILE_ERROR)
        f = OpenFile("C:\\PMDEBUG.LOG", &of, OF_CREATE | OF_WRITE);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, s_len(s));
    s_itoa(n, v);
    _lwrite(f, " ", 1);
    _lwrite(f, n, s_len(n));
    _lwrite(f, "\r\n", 2);
    _lclose(f);
}
#endif

/* Windows 2.x: plain radio buttons and check boxes (PM_RADIO, PM_CHECK)
   do not check themselves; do it on BN_CLICKED. TRUE if it was one. */
static BOOL manual_button(HWND dlg, WPARAM id, LPARAM lp)
{
#ifdef W16_WIN2
    if (HIWORD(lp) != BN_CLICKED)
        return FALSE;
    if (id == IDC_NEWGROUP || id == IDC_NEWITEM) {
        if (IsWindowEnabled(GetDlgItem(dlg, id)))
            CheckRadioButton(dlg, IDC_NEWGROUP, IDC_NEWITEM, id);
        return TRUE;
    }
    if (id == IDC_RUNMIN || id == IDC_ITEMMIN) {
        CheckDlgButton(dlg, id, !IsDlgButtonChecked(dlg, id));
        return TRUE;
    }
#else
    (void)dlg;
    (void)id;
    (void)lp;
#endif
    return FALSE;
}

int run_dialog(HWND owner, FARPROC proc, int id)
{
    FARPROC thunk = MakeProcInstance(proc, g_hinst);
    int r;
#ifdef PM_DEBUGLOG
    dbg("DialogBox id", id);
#endif
    r = DialogBox(g_hinst, MAKEINTRESOURCE(id), owner, (DLGPROC)thunk);
#ifdef PM_DEBUGLOG
    dbg("DialogBox returned", r);
#endif
    FreeProcInstance(thunk);
    if (r == -1)                        /* could not be created */
        message(owner, IDS_DLGFAIL, NULL);
    return r;
}

/* Start a program. cmd is a command line; a document name is opened with
   the program associated with its extension (WinExec does not do that,
   ShellExecute does, Windows 3.1). dir, if given, becomes the current
   directory first. run: from File > Run (the error text differs).
   Observed on Windows 3.1 (boot-test case missingdll; probe screenshots):
   when the program or a DLL it imports is not found (2) Program Manager
   says "Cannot find file %s (or one of its components)..." in an
   "Application Execution Error" box (exclamation icon, OK), %s being an
   item's command line as stored ("CARDFILE.EXE"), and for File > Run
   the program, a blank and the parameters ("nosuch foo", and "nosuch "
   with none: two blanks before "(or"). A document whose extension has
   no association (ShellExecute's 31) starts nothing: "No application is
   associated with the specified file. Create an association by using
   File Manager." in the same box (boot-test case runassoc); a directory,
   a missing file or an association to a missing program is error 2, the
   box above; a directory with an extension is 5: "Access to the
   specified device, path, or file is denied.". The box has a thin frame
   (system modal: pixel for pixel the box Microsoft's USER draws for
   MB_SYSTEMMODAL, runassoc) and the Run dialog is hidden while it is up,
   then shown again, active, the command line as typed.
   UNVERIFIED: an item with parameters; the texts of the other errors
   (w16: IDS_EXECFAIL). */
static void exec_error(HWND owner, BOOL run, int ids, const char FAR *arg)
{
    /* hidden with SetWindowPos, which leaves the activation alone (the
       box takes it; ShowWindow would hand it to another window first) */
    if (run)
        SetWindowPos(owner, 0, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE |
                     SWP_NOSIZE | SWP_NOZORDER);
    ask(owner, IDS_EXECERROR, ids, arg, MB_OK | MB_ICONEXCLAMATION | MB_SYSTEMMODAL);
    if (run) {
        SetWindowPos(owner, 0, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE |
                     SWP_NOZORDER);
        SetActiveWindow(owner);
    }
}

static BOOL exec_here(HWND owner, const char FAR *cmd, BOOL minimized, BOOL run);

HINSTANCE pm_last_inst;                 /* the instance the last pm_exec started */

extern int __cdecl dos_getcwd(int drive, char FAR *buf);
extern int __cdecl dos_getdrive(void);

/* A drive's current directory as "X:\dir" in buf (DOS bounds it: 64
   bytes, OFSTRUCT's 128 hold it); FALSE if it cannot be read. */
static BOOL drive_cwd(int drive, char *buf)
{
    buf[0] = (char)('A' + drive);
    buf[1] = ':';
    buf[2] = '\\';
    return dos_getcwd(drive + 1, buf + 3) == 0;
}

/* Start a program, in directory dir if one is given. Program Manager's
   own directory is put back afterwards (observed, tests/scripts/pm/
   audcwd.txt: after an item with working directory C:\TMP ran, 3.1's
   File > Run of X.TXT, which is only in C:\TMP, did not find it). */
BOOL pm_exec(HWND owner, const char FAR *cmd, const char FAR *dir, BOOL minimized,
             BOOL run)
{
    char here[144], there[144];         /* DOS paths (OFSTRUCT's bound) */
    int drive = dos_getdrive(), to = -1;
    BOOL saved, saved2 = FALSE, ok;

    if (!dir || !dir[0])
        return exec_here(owner, cmd, minimized, run);
    saved = drive_cwd(drive, here);
    if (dir[1] == ':') {
        char d = dir[0];
        if (d >= 'a' && d <= 'z')
            d -= 'a' - 'A';
        if (d >= 'A' && d <= 'Z') {     /* a drive letter, else none */
            to = d - 'A';
            if (to != drive)
                saved2 = drive_cwd(to, there);
            dos_setdrive(to);
        }
    }
    dos_chdir(dir);                     /* (as 3.1: started anyway if it fails) */
    ok = exec_here(owner, cmd, minimized, run);
    if (saved2)
        dos_chdir(there);
    dos_setdrive(drive);
    if (saved)
        dos_chdir(here);
    return ok;
}

static BOOL exec_here(HWND owner, const char FAR *cmd, BOOL minimized, BOOL run)
{
    LPSTR line, params, rdir = NULL;
    UINT r;
    int show = minimized ? SW_SHOWMINNOACTIVE : SW_SHOWNORMAL;
    const char FAR *dir = NULL;         /* (the run-from-path rule below) */
    while (*cmd == ' ')
        cmd++;
    line = s_dup(cmd);
    if (!line)
        return FALSE;
    /* ShellExecute takes the file and its parameters separately (DOS
       names have no spaces, so the first blank ends the file name) */
    for (params = line; *params && *params != ' '; params++)
        ;
    if (*params)
        *params++ = 0;
    /* File > Run: a program named by a full path starts in its directory
       (Windows 3.1, probe SH5 run from File > Run: "C:\TMP\SH5.EXE a b"
       in C:\TMP, "c:\tmp\sub\sh5 f" in C:\TMP\SUB; a bare "SH5X.EXE"
       found in the Windows directory in Program Manager's own directory,
       C:\WINDOWS, before and after those, so that stays). QuickTime's
       installer, run as C:\TMP\QTINSTAL.EXE, starts its Movie Player,
       whose Open box then begins in C:\TMP (tests/qtplay.sh).
       ShellExecute's directory is the started program's and is left
       again (shelldll/exec.c). UNVERIFIED: a relative path with a
       directory ("SUB\X.EXE"), and a document. */
    if (run && !(dir && dir[0]) && (line[0] == '\\' || (line[0] && line[1] == ':'))) {
        LPSTR p, slash = NULL;
        for (p = line; *p; p++)
            if (*p == '\\')
                slash = p;
        if (slash) {
            UINT n = (UINT)(slash - line);
            if (n == 0 || (n == 2 && line[1] == ':'))
                n++;                    /* a root keeps its backslash */
            rdir = s_dup(line);
            if (rdir)
                rdir[n] = 0;
        }
    }
    r = (UINT)ShellExecute(owner, NULL, line, *params ? params : NULL, rdir, show);
    pm_last_inst = r > 32 ? (HINSTANCE)r : 0;
    if (pm_last_inst)
        group_forget_inst(pm_last_inst);
    if (rdir)
        mem_free(rdir);
    if (r == 31) {
        /* no association (SE_ERR_NOASSOC): nothing starts. WinExec would
           hand the document to WINOLDAP and DOS would run it as a .COM
           program (Windows 3.1's WinExec does that too: probe SH14) */
        exec_error(owner, run, IDS_NOASSOCRUN, NULL);
        mem_free(line);
        return FALSE;
    }
    if (r == 2) {
        LPSTR t = NULL;
        if (run) {
            t = mem_alloc(s_len(line) + s_len(params) + 2);
            if (t) {
                lstrcpy(t, line);
                lstrcat(t, " ");
                lstrcat(t, params);
            }
        }
        exec_error(owner, run, IDS_EXECNOTFOUND, t ? t : cmd);
        if (t)
            mem_free(t);
        mem_free(line);
        return FALSE;
    }
    if (r == 5) {
        exec_error(owner, run, IDS_EXECDENIED, NULL);
        mem_free(line);
        return FALSE;
    }
    if (r == 21) {
        /* a 32-bit program (a PE file) and no Win32s: w16's KERNEL gives
           21 for it with [w16] PEError=1 (its default; kernel/loader.c).
           Windows 3.1's ShellExecute runs the program's MS-DOS stub
           instead, and Program Manager 3.1, given a 21 (by w16's KERNEL),
           says "Unexpected DOS error: 21." in this box: the text is w16's
           own */
        exec_error(owner, run, IDS_EXECWIN32, line);
        mem_free(line);
        return FALSE;
    }
    if (r < 32) {
        message(owner, IDS_EXECFAIL, cmd);
        mem_free(line);
        return FALSE;
    }
    mem_free(line);
    return TRUE;
}

BOOL CALLBACK __export RunDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    LPSTR cmd;
    int n;
    (void)lp;
    if (help_commdlg(dlg, msg))
        return TRUE;
    switch (msg) {
    case WM_INITDIALOG:
        EnableWindow(GetDlgItem(dlg, IDOK), FALSE);
        return TRUE;
    case WM_COMMAND:
        if (manual_button(dlg, wp, lp))
            return TRUE;
        switch (wp) {
        case IDC_RUNCMD:
            if (HIWORD(lp) == EN_CHANGE)
                EnableWindow(GetDlgItem(dlg, IDOK),
                             GetWindowTextLength(GetDlgItem(dlg, IDC_RUNCMD)) > 0);
            return TRUE;
        case IDOK:
            n = GetWindowTextLength(GetDlgItem(dlg, IDC_RUNCMD)) + 1;
            cmd = mem_alloc(n);
            if (!cmd)
                return TRUE;
            GetDlgItemText(dlg, IDC_RUNCMD, cmd, n);
            if (pm_exec(dlg, cmd, NULL, IsDlgButtonChecked(dlg, IDC_RUNMIN), TRUE)) {
                EndDialog(dlg, IDOK);
                if (g_minonrun)
                    ShowWindow(g_frame, SW_MINIMIZE);
            }
            mem_free(cmd);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_BROWSE: {
            /* observed: "Programs" / "All Files"; the command line becomes
               the file's full path */
            LPSTR f;
            help_browse_topic(HELP_BROWSE_RUN);
            f = browse_file(dlg, IDS_FILTER_PROGRAMS);
            if (f) {
                SetDlgItemText(dlg, IDC_RUNCMD, f);
                mem_free(f);
            }
            /* observed: the focus goes to OK */
            SendMessage(dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(dlg, IDOK), 1L);
            return TRUE;
        }
        case IDC_HELPBTN:
            help_topic(dlg, HELP_RUN);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* Help > About. Observed (tests/apps/snap.c shellabout, and the
   original's About box dumped): the original calls SHELL's ShellAbout
   with its name, "Program Manager" (the box's caption "About Program
   Manager" and first line "Microsoft Windows Program Manager" are
   SHELL's doing; a name with '#' would set the caption itself), no other
   text (the line under the copyright is empty) and no icon (its icon is
   pixel for pixel the one ShellAbout shows for NULL). UNVERIFIED: whether
   the original passes "" or NULL for the other text; both show the same.
   The Windows 2.x build has no SHELL.DLL: a dialog of its own. */
void cmd_about(HWND frame)
{
#ifdef W16_WIN2
    run_dialog(frame, (FARPROC)AboutDlgProc, IDD_ABOUT);
#else
    char name[32];
    LoadString(g_hinst, IDS_APPNAME, name, sizeof name);
    ShellAbout(frame, name, NULL, NULL);
#endif
}

#ifdef W16_WIN2
BOOL CALLBACK __export AboutDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char kb[12], fmt[24], text[40];
    int i, j;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        /* free memory as ShellAbout shows it: "<n> KB Free", with
           thousands separators */
        {
            /* GetFreeSpace is not in 2.11 (docs/exports/KERNEL.txt): the
               largest free block instead */
            DWORD k = GlobalCompact(0) / 1024;
            char d[12];
            int n = 0, c = 0;
            do {
                d[n++] = (char)('0' + (int)(k % 10));
                k /= 10;
            } while (k);
            for (i = 0; n > 0; i++) {
                kb[c++] = d[--n];
                if (n && n % 3 == 0)
                    kb[c++] = ',';
            }
            kb[c] = 0;
        }
        LoadString(g_hinst, IDS_ABOUTMEM, fmt, sizeof fmt);
        for (i = j = 0; fmt[i] && j < (int)sizeof text - 12; i++) {
            if (fmt[i] == '%' && fmt[i + 1] == 's') {
                s_cpy(text + j, kb, sizeof text - j);
                j += s_len(kb);
                i++;
            } else {
                text[j++] = fmt[i];
            }
        }
        text[j] = 0;
        SetDlgItemText(dlg, IDC_ABOUTMEM, text);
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
#endif

/* ---- File > New ---- */

/* New Program Object: IDOK -> IDC_NEWGROUP or IDC_NEWITEM chosen. */
static int new_choice;

BOOL CALLBACK __export NewDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        /* observed: Program Item is preselected when there is a group to
           put it in. With no group at all, Program Item is disabled and
           Program Group chosen (the user's specification). */
        new_choice = SendMessage(g_client, WM_MDIGETACTIVE, 0, 0) ? IDC_NEWITEM : IDC_NEWGROUP;
        EnableWindow(GetDlgItem(dlg, IDC_NEWITEM), new_choice == IDC_NEWITEM);
        CheckRadioButton(dlg, IDC_NEWGROUP, IDC_NEWITEM, new_choice);
        SetFocus(GetDlgItem(dlg, new_choice));
        return FALSE;
    case WM_COMMAND:
        if (manual_button(dlg, wp, lp))
            return TRUE;
        switch (wp) {
        case IDOK:
            new_choice = IsDlgButtonChecked(dlg, IDC_NEWGROUP) ? IDC_NEWGROUP : IDC_NEWITEM;
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELPBTN:
            help_topic(dlg, HELP_NEW);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* Text of a dialog control in a new global block. */
LPSTR dlg_text(HWND dlg, int id)
{
    int n = GetWindowTextLength(GetDlgItem(dlg, id)) + 1;
    LPSTR s = mem_alloc(n);
    if (s)
        GetDlgItemText(dlg, id, s, n);
    return s;
}

static BOOL is_blank(const char FAR *s)
{
    while (*s == ' ')
        s++;
    return !*s;
}

/* The file for a new group: as typed (default directory: Windows', and
   extension .GRP), or made from the description: its first eight letters
   and digits, upper case, everything else dropped (observed with
   tests/scripts/dde/names.txt: "Test Group" -> TESTGROU.GRP, "7-Zip
   26.05 - 16-bit" -> 7ZIP2605.GRP, "Q<c>Z" -> QZ.GRP for every other
   printable character and 80h, "x.y.z.w" -> XYZW.GRP; until 2026-11-15
   w16 kept the punctuation, made 7-ZIP26..GRP and failed the 7-Zip 16-bit
   installer's CreateGroup). A name already in use gets a digit from 0,
   appended or replacing the eighth character (observed: MAIN0.GRP next
   to MAIN.GRP, COLLIDE0.GRP next to COLLIDET.GRP); UNVERIFIED after 9.
   UNVERIFIED: a name with no letter or digit ("---") and letters above
   7Fh ("Q\xE9Z"): 3.1 acknowledged CreateGroup but made no group. */
/* dir, a backslash unless it ends in one, name, ext: a new string, or
   NULL when out of memory */
static LPSTR join_path(const char FAR *dir, const char FAR *name, const char FAR *ext)
{
    LPSTR p = s_dup(dir);
    int n = p ? s_len(p) : 0;
    if (p && ((n && p[n - 1] != '\\' && !s_append(&p, "\\")) || !s_append(&p, name) ||
              !s_append(&p, ext))) {
        mem_free(p);
        p = NULL;
    }
    return p;
}

static LPSTR group_file_name(const char FAR *desc, const char FAR *typed)
{
    char windir[144];                   /* DOS path bound (OFSTRUCT) */
    char base[9];
    LPSTR path = NULL;
    OFSTRUCT of;
    unsigned tries;
    int n = 0;

    GetWindowsDirectory(windir, sizeof windir);
    if (typed && !is_blank(typed)) {
        BOOL dirpart = FALSE, ext = FALSE;
        const char FAR *c;
        while (*typed == ' ')
            typed++;
        for (c = typed; *c; c++) {
            if (*c == '\\' || *c == ':') {
                dirpart = TRUE;
                ext = FALSE;
            } else if (*c == '.') {
                ext = TRUE;
            }
        }
        if (!dirpart) {
            path = join_path(windir, typed, ext ? "" : ".GRP");
        } else {
            path = s_dup(typed);
            if (path && !ext && !s_append(&path, ".GRP")) {
                mem_free(path);
                path = NULL;
            }
        }
        return path;
    }
    for (; *desc && n < 8; desc++) {
        char ch = *desc;
        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))
            base[n++] = ch;
    }
    if (!n)
        base[n++] = 'G';
    base[n] = 0;
    for (tries = 0;; tries++) {
        char name[16], digits[6];
        mem_free(path);
        s_cpy(name, base, sizeof name);
        if (tries) {
            int d;
            s_utoa(digits, tries - 1);
            d = s_len(digits);
            s_cpy(name + (n + d > 8 ? 8 - d : n), digits, sizeof name - 8 + d);
        }
        path = join_path(windir, name, ".GRP");
        if (!path || OpenFile(path, &of, OF_EXIST) == HFILE_ERROR || tries == 0xFFFFu)
            return path;
    }
}

/* The group being edited by Properties, or NULL for File > New. */
static HWND props_group;

/* [Restrictions] EditLevel in the Properties dialogs (observed, see
   main.c): the listed controls disabled; if OK is among them, Cancel
   becomes the default button and has the focus. FALSE then: the dialog
   procedure must not set the focus itself. */
static BOOL restrict_dialog(HWND dlg, const int *ids, int n)
{
    BOOL ok_off = FALSE;
    int i;
    for (i = 0; i < n; i++) {
        EnableWindow(GetDlgItem(dlg, ids[i]), FALSE);
        if (ids[i] == IDOK)
            ok_off = TRUE;
    }
    if (ok_off) {
        SendDlgItemMessage(dlg, IDOK, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
        SendMessage(dlg, DM_SETDEFID, IDCANCEL, 0);
        SendDlgItemMessage(dlg, IDCANCEL, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
        SetFocus(GetDlgItem(dlg, IDCANCEL));
    }
    return !ok_off;
}

/* A new group (New Program Group, DDE CreateGroup): its file (as typed,
   or made from the name), its PROGMAN.INI entry, its window. */
HWND create_group_named(const char FAR *name, const char FAR *file)
{
    LPSTR path = group_file_name(name, file);
    HWND w = NULL;
    int n;
    if (!path)
        return NULL;
    n = ini_add_group(path);
    w = group_create(name, path, n);
    if (w)
        ini_groups_changed();
    else
        ini_remove_group(n, NULL);
    mem_free(path);
    return w;
}

/* Delete a group: its window, its file, its PROGMAN.INI entry. */
void delete_group(HWND g)
{
    LPSTR path = s_dup(group_path(g));
    LPSTR order = order_string(FALSE);  /* before the window goes */
    int n = group_ininum(g);
    OFSTRUCT of;
    SendMessage(g_client, WM_MDIDESTROY, (WPARAM)g, 0);
    if (path) {
        OpenFile(path, &of, OF_DELETE);
        mem_free(path);
    }
    ini_remove_group(n, order);
    mem_free(order);
}

BOOL CALLBACK __export GroupPropsDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    LPSTR desc, file, path;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        if (props_group) {              /* observed: name and file shown */
            static const int locked[] = { IDC_DESC, IDC_GROUPFILE, IDOK };
            SetDlgItemText(dlg, IDC_DESC, group_name(props_group));
            SetDlgItemText(dlg, IDC_GROUPFILE, group_path(props_group));
            if (g_editlevel >= 1)       /* no group changes */
                return restrict_dialog(dlg, locked, 3);
        } else {
            EnableWindow(GetDlgItem(dlg, IDOK), FALSE);   /* observed */
        }
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_DESC:
            if (HIWORD(lp) == EN_CHANGE)
                EnableWindow(GetDlgItem(dlg, IDOK),
                             GetWindowTextLength(GetDlgItem(dlg, IDC_DESC)) > 0);
            return TRUE;
        case IDOK:
            desc = dlg_text(dlg, IDC_DESC);
            if (props_group) {
                file = dlg_text(dlg, IDC_GROUPFILE);
                path = file && desc ? group_file_name(desc, file) : NULL;
                /* the file first: if it cannot be written, nothing has
                   changed */
                if (!desc || !path || !group_set_file(props_group, path) ||
                    !group_rename(props_group, desc))
                    message(dlg, IDS_CANTWRITE, path ? path : group_path(props_group));
                else
                    EndDialog(dlg, IDOK);
                mem_free(desc);
                mem_free(file);
                mem_free(path);
                return TRUE;
            }
            file = dlg_text(dlg, IDC_GROUPFILE);
            if (desc && file) {
                if (create_group_named(desc, file))
                    EndDialog(dlg, IDOK);
                else
                    message(dlg, IDS_CANTWRITE, file);
            }
            mem_free(desc);
            mem_free(file);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELPBTN:
            help_topic(dlg, HELP_GROUPPROPS);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Change Icon ---- */

/* in: the file and index to show; out (IDOK): the chosen ones */
static LPSTR ci_path;
static WORD ci_index;
static LPSTR ci_loaded;                 /* the file the list now shows */

/* observed: columns 44 pixels wide, items 36 high, each icon centred;
   the highlight and focus rectangle are the icon's, 2 pixels larger */
#define ICON_COLUMN     44
#define ICON_ROW        36

static void free_icon_list(HWND dlg)
{
    HWND lb = GetDlgItem(dlg, IDC_ICONLIST);
    int n = (int)SendMessage(lb, LB_GETCOUNT, 0, 0), i;
    for (i = 0; i < n; i++) {
        HICON h = (HICON)LOWORD(SendMessage(lb, LB_GETITEMDATA, i, 0));
        if (h)                          /* (an icon that could not be read) */
            DestroyIcon(h);
    }
    SendMessage(lb, LB_RESETCONTENT, 0, 0);
}

/* Fill the list with the icons of `name`; the number found. */
static int load_icon_list(HWND dlg, const char FAR *name)
{
    HWND lb = GetDlgItem(dlg, IDC_ICONLIST);
    LPSTR path = icon_file(name);
    int n, i;
    free_icon_list(dlg);
    n = path ? icon_count(path) : 0;
    for (i = 0; i < n; i++) {
        HICON h = icon_extract(path, i);
        if ((int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(DWORD)(WORD)h) < 0 && h)
            DestroyIcon(h);             /* not listed: nothing else frees it */
    }
    InvalidateRect(lb, NULL, TRUE);
    mem_free(path);
    mem_free(ci_loaded);
    ci_loaded = s_dup(name);
    return n;
}

BOOL CALLBACK __export ChangeIconDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    LPSTR name;
    if (help_commdlg(dlg, msg))
        return TRUE;
    switch (msg) {
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT FAR *)lp)->itemHeight = ICON_ROW;
        return TRUE;
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT FAR *d = (const DRAWITEMSTRUCT FAR *)lp;
        HBRUSH b;
        RECT r;
        int cx = GetSystemMetrics(SM_CXICON), cy = GetSystemMetrics(SM_CYICON);
        if ((int)d->itemID < 0)
            return TRUE;
        r.left = d->rcItem.left + (d->rcItem.right - d->rcItem.left - cx) / 2;
        r.top = d->rcItem.top + (d->rcItem.bottom - d->rcItem.top - cy) / 2;
        r.right = r.left + cx;
        r.bottom = r.top + cy;
        InflateRect(&r, 2, 2);
        b = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
        FillRect(d->hDC, &d->rcItem, b);
        DeleteObject(b);
        if (d->itemState & ODS_SELECTED) {
            b = CreateSolidBrush(GetSysColor(PM_COLOR_HIGHLIGHT));
            FillRect(d->hDC, &r, b);
            DeleteObject(b);
        }
        if (LOWORD(d->itemData))
            DrawIcon(d->hDC, r.left + 2, r.top + 2, (HICON)LOWORD(d->itemData));
        if (d->itemState & ODS_FOCUS) {
            /* observed: on the highlight the dots come out black, as with
               the background colour set to the highlight's */
            COLORREF bk = 0;
            if (d->itemState & ODS_SELECTED)
                bk = SetBkColor(d->hDC, GetSysColor(PM_COLOR_HIGHLIGHT));
            DrawFocusRect(d->hDC, &r);
            if (d->itemState & ODS_SELECTED)
                SetBkColor(d->hDC, bk);
        }
        return TRUE;
    }
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDC_ICONFILE, ci_path);
        SendDlgItemMessage(dlg, IDC_ICONLIST, LB_SETCOLUMNWIDTH, ICON_COLUMN, 0);
        load_icon_list(dlg, ci_path);
        SendDlgItemMessage(dlg, IDC_ICONLIST, LB_SETCURSEL, ci_index, 0);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_ICONLIST:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through: a double click chooses */
        case IDOK:
            name = dlg_text(dlg, IDC_ICONFILE);
            if (!name)
                return TRUE;
            /* a different file name: show its icons first (UNVERIFIED:
               the original's behaviour and its message for no icons) */
            if (!ci_loaded || s_icmp(name, ci_loaded)) {
                if (!load_icon_list(dlg, name))
                    message(dlg, IDS_NOICONS, name);
                SendDlgItemMessage(dlg, IDC_ICONLIST, LB_SETCURSEL, 0, 0);
                mem_free(name);
                return TRUE;
            }
            if (SendDlgItemMessage(dlg, IDC_ICONLIST, LB_GETCOUNT, 0, 0) <= 0) {
                message(dlg, IDS_NOICONS, name);
                mem_free(name);
                return TRUE;
            }
            mem_free(ci_path);
            ci_path = name;
            ci_index = (WORD)SendDlgItemMessage(dlg, IDC_ICONLIST, LB_GETCURSEL, 0, 0);
            if ((int)ci_index < 0)
                ci_index = 0;
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_BROWSE:
            /* observed: the chosen file's name goes in and its icons are
               listed at once */
            help_browse_topic(HELP_BROWSE_ICON);
            name = browse_file(dlg, IDS_FILTER_ICONS);
            if (name) {
                SetDlgItemText(dlg, IDC_ICONFILE, name);
                if (!load_icon_list(dlg, name))
                    message(dlg, IDS_NOICONS, name);
                SendDlgItemMessage(dlg, IDC_ICONLIST, LB_SETCURSEL, 0, 0);
                mem_free(name);
            }
            /* observed (after a file was chosen): the focus goes to OK */
            SendMessage(dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(dlg, IDOK), 1L);
            return TRUE;
        case IDC_HELPBTN:
            help_topic(dlg, HELP_CHGICON);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        free_icon_list(dlg);
        mem_free(ci_loaded);
        ci_loaded = NULL;
        break;
    }
    return FALSE;
}

#ifdef W16_WIN2
/* ---- the 2.x icon list ----
 * Windows 2.x list boxes are neither owner-drawn nor multi-column. This
 * control is a one-row strip of items with a horizontal scroll bar that
 * answers the list box messages Change Icon uses and asks its parent to
 * draw each item (WM_DRAWITEM), as an owner-drawn list box would. */
typedef struct {
    DWORD FAR *data;                    /* item data; no limit on count */
    int n, cur, first, colw;
} iconlist;

static const char cls_iconlist[] = "pmiconlist";

static int il_visible(HWND w, const iconlist FAR *l)
{
    RECT rc;
    int v;
    GetClientRect(w, &rc);
    v = rc.right / (l->colw > 0 ? l->colw : 1);
    return v > 0 ? v : 1;
}

static void il_scrollbar(HWND w, iconlist FAR *l)
{
    int max = l->n - il_visible(w, l);
    if (max < 0)
        max = 0;
    if (l->first > max)
        l->first = max;
    if (l->first < 0)
        l->first = 0;
    SetScrollRange(w, SB_HORZ, 0, max ? max : 1, FALSE);
    SetScrollPos(w, SB_HORZ, l->first, TRUE);
}

static void il_select(HWND w, iconlist FAR *l, int i)
{
    if (i >= l->n)
        i = l->n - 1;
    if (i < 0)
        i = l->n ? 0 : -1;
    l->cur = i;
    if (i >= 0) {                       /* keep it in view */
        if (i < l->first)
            l->first = i;
        else if (i >= l->first + il_visible(w, l))
            l->first = i - il_visible(w, l) + 1;
    }
    il_scrollbar(w, l);
    InvalidateRect(w, NULL, TRUE);
}

LRESULT CALLBACK __export IconListProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    HGLOBAL hl = (HGLOBAL)GetWindowWord(w, 0);
    iconlist FAR *l = hl ? (iconlist FAR *)GlobalLock(hl) : NULL;
    LRESULT r = 0;
    DWORD FAR *grown;
    PAINTSTRUCT ps;
    RECT rc;
    int i;

    if (!l && msg != WM_CREATE)
        return DefWindowProc(w, msg, wp, lp);
    switch (msg) {
    case WM_CREATE:
        hl = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(iconlist));
        if (!hl)
            return -1;
        SetWindowWord(w, 0, (WORD)hl);
        l = (iconlist FAR *)GlobalLock(hl);
        l->cur = -1;
        l->colw = ICON_COLUMN;
        il_scrollbar(w, l);
        break;
    case WM_DESTROY:
        mem_free((LPSTR)l->data);
        GlobalUnlock(hl);
        GlobalFree(hl);
        SetWindowWord(w, 0, 0);
        return 0;
    case LB_RESETCONTENT:
        mem_free((LPSTR)l->data);
        l->data = NULL;
        l->n = 0;
        l->cur = -1;
        l->first = 0;
        il_scrollbar(w, l);
        InvalidateRect(w, NULL, TRUE);
        break;
    case LB_ADDSTRING:
        grown = (DWORD FAR *)mem_realloc((LPSTR)l->data, (DWORD)(l->n + 1) * sizeof(DWORD));
        if (!grown) {
            r = LB_ERRSPACE;
            break;
        }
        l->data = grown;
        l->data[l->n] = lp;
        r = l->n++;
        il_scrollbar(w, l);
        break;
    case LB_GETCOUNT:
        r = l->n;
        break;
    case LB_GETITEMDATA:
        r = (int)wp >= 0 && (int)wp < l->n ? (LRESULT)l->data[wp] : LB_ERR;
        break;
    case LB_SETCURSEL:
        il_select(w, l, (int)wp);
        r = l->cur;
        break;
    case LB_GETCURSEL:
        r = l->cur;
        break;
    case LB_SETCOLUMNWIDTH:
        l->colw = wp ? (int)wp : 1;
        il_scrollbar(w, l);
        break;
    case WM_GETDLGCODE:
        r = DLGC_WANTARROWS;
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(w, NULL, TRUE);
        break;
    case WM_KEYDOWN:
        switch (wp) {
        case VK_LEFT: il_select(w, l, l->cur - 1); break;
        case VK_RIGHT: il_select(w, l, l->cur + 1); break;
        case VK_HOME: il_select(w, l, 0); break;
        case VK_END: il_select(w, l, l->n - 1); break;
        }
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(w);
        i = l->first + LOWORD(lp) / l->colw;
        if (i < l->n) {
            il_select(w, l, i);
            if (msg == WM_LBUTTONDBLCLK)
                SendMessage(GetParent(w), WM_COMMAND, GetWindowWord(w, GWW_ID),
                            MAKELPARAM(w, LBN_DBLCLK));
        }
        break;
    case WM_HSCROLL:
        switch (wp) {
        case SB_LINEUP: l->first--; break;
        case SB_LINEDOWN: l->first++; break;
        case SB_PAGEUP: l->first -= il_visible(w, l); break;
        case SB_PAGEDOWN: l->first += il_visible(w, l); break;
        case SB_THUMBPOSITION: l->first = LOWORD(lp); break;
        }
        il_scrollbar(w, l);
        InvalidateRect(w, NULL, TRUE);
        break;
    case WM_PAINT:
        BeginPaint(w, &ps);
        GetClientRect(w, &rc);
        for (i = l->first; i < l->n && (i - l->first) * l->colw < rc.right; i++) {
            DRAWITEMSTRUCT d;
            d.CtlType = ODT_LISTBOX;
            d.CtlID = GetWindowWord(w, GWW_ID);
            d.itemID = i;
            d.itemAction = ODA_DRAWENTIRE;
            d.itemState = (i == l->cur ? ODS_SELECTED : 0) |
                          (i == l->cur && GetFocus() == w ? ODS_FOCUS : 0);
            d.hwndItem = w;
            d.hDC = ps.hdc;
            d.rcItem.left = (i - l->first) * l->colw;
            d.rcItem.right = d.rcItem.left + l->colw;
            d.rcItem.top = 0;
            d.rcItem.bottom = rc.bottom;
            d.itemData = l->data[i];
            SendMessage(GetParent(w), WM_DRAWITEM, d.CtlID, (LPARAM)(DRAWITEMSTRUCT FAR *)&d);
        }
        EndPaint(w, &ps);
        break;
    default:
        r = DefWindowProc(w, msg, wp, lp);
        break;
    }
    if (hl && msg != WM_DESTROY)
        GlobalUnlock(hl);
    return r;
}

/* "pmicon": shows one icon (STM_SETICON), as an SS_ICON static does on
   3.x; the icon is the sender's */
LRESULT CALLBACK __export IconViewProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (msg) {
    case STM_SETICON:
        SetWindowWord(w, 0, (WORD)wp);
        InvalidateRect(w, NULL, TRUE);
        return 0;
    case WM_PAINT:
        BeginPaint(w, &ps);
        if (GetWindowWord(w, 0))
            DrawIcon(ps.hdc, 0, 0, (HICON)GetWindowWord(w, 0));
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

BOOL iconlist_register(void)
{
    WNDCLASS wc;
    wc.style = 0;
    wc.lpfnWndProc = IconViewProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = sizeof(WORD);
    wc.hInstance = g_hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "pmicon";
    if (!RegisterClass(&wc))
        return FALSE;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = IconListProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = sizeof(WORD);
    wc.hInstance = g_hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = cls_iconlist;
    return RegisterClass(&wc) != 0;
}
#endif

/* ---- Program Item Properties ---- */

static LPSTR pi_iconpath;               /* the item's icon file, or chosen */
static WORD pi_iconindex;
static BOOL pi_icon_chosen;             /* Change Icon was confirmed */
static HICON pi_shown;                  /* an icon we made for the dialog */
static LPSTR pi_cmd0;                   /* the command line as it was */

BOOL CALLBACK __export ItemPropsDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    itemprops ip;
    HWND group;
    BOOL ok;
    (void)lp;
    if (help_commdlg(dlg, msg))
        return TRUE;
    switch (msg) {
    case WM_INITDIALOG:
        pi_iconpath = NULL;
        pi_iconindex = 0;
        pi_icon_chosen = FALSE;
        pi_shown = NULL;
        pi_cmd0 = NULL;
        if (props_group && group_get_props(props_group, &ip)) {
            pi_iconpath = group_selected_icon(props_group, &pi_iconindex);
            pi_cmd0 = s_dup(ip.cmd);
            /* observed: the fields filled in, the item's icon shown */
            SetDlgItemText(dlg, IDC_DESC, ip.desc);
            SetDlgItemText(dlg, IDC_CMDLINE, ip.cmd);
            SetDlgItemText(dlg, IDC_WORKDIR, ip.dir);
            SendDlgItemMessage(dlg, IDC_HOTKEY, HKM_SETHOTKEY, ip.hotkey, 0);
            CheckDlgButton(dlg, IDC_ITEMMIN, ip.minimized);
            SendDlgItemMessage(dlg, IDC_ITEMICON, STM_SETICON, (WPARAM)ip.icon, 0);
            itemprops_free(&ip);
            /* select the description, as a dialog does for its first edit */
            SendDlgItemMessage(dlg, IDC_DESC, EM_SETSEL, 0, MAKELPARAM(0, 0x7FFF));
            if (g_editlevel >= 4) {     /* nothing may change */
                static const int locked[] = { IDC_DESC, IDC_CMDLINE, IDC_WORKDIR, IDC_HOTKEY,
                                              IDC_ITEMMIN, IDOK, IDC_BROWSE, IDC_CHANGEICON };
                return restrict_dialog(dlg, locked, 8);
            }
            if (g_editlevel >= 3) {     /* not the command line */
                static const int locked[] = { IDC_CMDLINE, IDC_BROWSE };
                restrict_dialog(dlg, locked, 2);
            }
            return TRUE;
        }
        /* observed for a new item: OK and Change Icon start disabled, and
           no icon is shown yet */
        EnableWindow(GetDlgItem(dlg, IDOK), FALSE);
        EnableWindow(GetDlgItem(dlg, IDC_CHANGEICON), FALSE);
        return TRUE;
    case WM_COMMAND:
        if (manual_button(dlg, wp, lp))
            return TRUE;
        switch (wp) {
        case IDC_CMDLINE:
            /* UNVERIFIED: OK and Change Icon become available once there
               is a command */
            if (HIWORD(lp) == EN_CHANGE) {
                BOOL any = GetWindowTextLength(GetDlgItem(dlg, IDC_CMDLINE)) > 0;
                EnableWindow(GetDlgItem(dlg, IDOK), any);
                EnableWindow(GetDlgItem(dlg, IDC_CHANGEICON), any);
            }
            return TRUE;
        case IDC_CHANGEICON: {
            /* the item's icon file; observed: once the command line has
               been changed (and no icon chosen), the new program's */
            LPSTR cmd = dlg_text(dlg, IDC_CMDLINE);
            if (pi_iconpath && (pi_icon_chosen || !cmd || !pi_cmd0 || !s_icmp(cmd, pi_cmd0))) {
                ci_path = s_dup(pi_iconpath);
                ci_index = pi_iconindex;
                mem_free(cmd);
            } else {                    /* the command's program */
                /* after any blanks (3.1: "  NOTEPAD.EXE" shows
                   C:\WINDOWS\NOTEPAD.EXE, the audit's probe audchgicon) */
                int n = 0, b = 0;
                while (cmd && cmd[b] == ' ')
                    b++;
                while (cmd && cmd[b + n] && cmd[b + n] != ' ')
                    n++;
                if (cmd)
                    cmd[b + n] = 0;
                ci_path = cmd ? icon_file(cmd + b) : NULL;
                mem_free(cmd);
                if (ci_path)            /* shown as a full path, capitals */
                    AnsiUpper(ci_path);
                ci_index = 0;
            }
            if (ci_path && run_dialog(dlg, (FARPROC)ChangeIconDlgProc, IDD_CHGICON) == IDOK) {
                LPSTR full = icon_file(ci_path);
                HICON h = full ? icon_extract(full, ci_index) : NULL;
                mem_free(full);
                mem_free(pi_iconpath);
                pi_iconpath = ci_path;
                pi_iconindex = ci_index;
                pi_icon_chosen = TRUE;
                if (h) {
                    SendDlgItemMessage(dlg, IDC_ITEMICON, STM_SETICON, (WPARAM)h, 0);
                    if (pi_shown)
                        DestroyIcon(pi_shown);
                    pi_shown = h;
                }
            } else {
                mem_free(ci_path);
            }
            ci_path = NULL;
            /* observed (after OK): the focus goes to OK; UNVERIFIED after
               Cancel */
            SendMessage(dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(dlg, IDOK), 1L);
            return TRUE;
        }
        case IDOK:
            group = props_group ? props_group
                                : (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
            ip.desc = dlg_text(dlg, IDC_DESC);
            ip.cmd = dlg_text(dlg, IDC_CMDLINE);
            ip.dir = dlg_text(dlg, IDC_WORKDIR);
            ip.hotkey = (WORD)SendDlgItemMessage(dlg, IDC_HOTKEY, HKM_GETHOTKEY, 0, 0);
            {   /* another item's shortcut key: asked first; Cancel (the
                   default) goes back to the field (3.1, pmhotdup.txt) */
                LPCSTR in, gn;
                if (ip.hotkey && group_key_used(ip.hotkey, props_group, &in, &gn) &&
                    ask2(dlg, IDS_DUPKEYTITLE, IDS_DUPKEY, in, gn,
                         MB_OKCANCEL | MB_ICONEXCLAMATION | MB_DEFBUTTON2) != IDOK) {
                    mem_free(ip.desc);
                    mem_free(ip.cmd);
                    mem_free(ip.dir);
                    SetFocus(GetDlgItem(dlg, IDC_HOTKEY));
                    return TRUE;
                }
            }
            ip.minimized = IsDlgButtonChecked(dlg, IDC_ITEMMIN);
            /* only an icon chosen with Change Icon replaces the cached one */
            ip.iconpath = pi_icon_chosen && pi_iconpath ? s_dup(pi_iconpath) : NULL;
            ip.iconindex = pi_iconindex;
            ip.has_pos = FALSE;
            ip.dde = FALSE;
            ok = ip.desc && ip.cmd && ip.dir && group &&
                 (props_group ? group_edit_selected(group, &ip) : group_add_item(group, &ip));
            if (ok)
                EndDialog(dlg, IDOK);
            else if (group)
                message(dlg, IDS_CANTWRITE, group_path(group));
            itemprops_free(&ip);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_BROWSE: {
            /* observed: the command line becomes the file's full path */
            LPSTR f;
            help_browse_topic(HELP_BROWSE_ITEM);
            f = browse_file(dlg, IDS_FILTER_PROGRAMS);
            if (f) {
                SetDlgItemText(dlg, IDC_CMDLINE, f);
                mem_free(f);
            }
            /* observed (after a file was chosen): the focus goes to OK */
            SendMessage(dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(dlg, IDOK), 1L);
            return TRUE;
        }
        case IDC_HELPBTN:
            help_topic(dlg, HELP_ITEMPROPS);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        mem_free(pi_iconpath);
        pi_iconpath = NULL;
        mem_free(pi_cmd0);
        pi_cmd0 = NULL;
        if (pi_shown)
            DestroyIcon(pi_shown);
        pi_shown = NULL;
        break;
    }
    return FALSE;
}

void cmd_new(HWND frame)
{
    HWND g = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
    props_group = NULL;
    if (g_editlevel >= 2)
        return;
    if (g_editlevel == 1) {             /* observed: items only, no question */
        if (g && !IsIconic(g))
            run_dialog(frame, (FARPROC)ItemPropsDlgProc, IDD_ITEMPROPS);
        return;
    }
    if (run_dialog(frame, (FARPROC)NewDlgProc, IDD_NEW) != IDOK)
        return;
    if (new_choice == IDC_NEWGROUP)
        run_dialog(frame, (FARPROC)GroupPropsDlgProc, IDD_GROUPPROPS);
    else if (SendMessage(g_client, WM_MDIGETACTIVE, 0, 0))
        run_dialog(frame, (FARPROC)ItemPropsDlgProc, IDD_ITEMPROPS);
    else
        message(frame, IDS_NOGROUP, NULL);
}

/* ---- File > Properties ---- */

/* Observed: on a selected item in an open group, Program Item Properties;
   on a minimized group, Program Group Properties. UNVERIFIED: an open
   group without items (taken to be the group's properties here). */
void cmd_properties(HWND frame)
{
    HWND g = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
    if (!g)
        return;
    props_group = g;
    if (!IsIconic(g) && group_selected_name(g))
        run_dialog(frame, (FARPROC)ItemPropsDlgProc, IDD_ITEMPROPS);
    else
        run_dialog(frame, (FARPROC)GroupPropsDlgProc, IDD_GROUPPROPS);
    props_group = NULL;
}

/* ---- File > Move, File > Copy ---- */

/* Windows 2.x has no combo box control (3.0 and later): its dialog has a
   sorted list box instead. */
#ifdef W16_WIN2
#define TO_ADD      LB_ADDSTRING
#define TO_SETSEL   LB_SETCURSEL
#define TO_GETSEL   LB_GETCURSEL
#define TO_GETTEXT  LB_GETTEXT
#define TO_TEXTLEN  LB_GETTEXTLEN
#else
#define TO_ADD      CB_ADDSTRING
#define TO_SETSEL   CB_SETCURSEL
#define TO_GETSEL   CB_GETCURSEL
#define TO_GETTEXT  CB_GETLBTEXT
#define TO_TEXTLEN  CB_GETLBTEXTLEN
#endif

static HWND mc_from;
static BOOL mc_copy;

/* Observed: "Move Program Item" lists every group but the item's own,
   "Copy Program Item:" lists all of them; both sorted, the first chosen. */
BOOL CALLBACK __export MoveCopyDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char text[64];                      /* our own resource strings */
    HWND w;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        LoadString(g_hinst, mc_copy ? IDS_COPYTITLE : IDS_MOVETITLE, text, sizeof text);
        SetWindowText(dlg, text);
        LoadString(g_hinst, mc_copy ? IDS_COPYLABEL : IDS_MOVELABEL, text, sizeof text);
        SetDlgItemText(dlg, IDC_MC_LABEL, text);
        SetDlgItemText(dlg, IDC_MC_ITEM, group_selected_name(mc_from));
        SetDlgItemText(dlg, IDC_MC_GROUP, group_name(mc_from));
        for (w = GetWindow(g_client, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
            if (group_name(w) && (mc_copy || w != mc_from))
                SendDlgItemMessage(dlg, IDC_MC_TO, TO_ADD, 0, (LPARAM)group_name(w));
        SendDlgItemMessage(dlg, IDC_MC_TO, TO_SETSEL, 0, 0);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDOK: {
            LONG i = SendDlgItemMessage(dlg, IDC_MC_TO, TO_GETSEL, 0, 0);
            LONG n = i < 0 ? -1 : SendDlgItemMessage(dlg, IDC_MC_TO, TO_TEXTLEN, (WPARAM)i, 0);
            LPSTR name = n >= 0 ? mem_alloc(n + 1) : NULL;
            HWND to = NULL;
            if (name) {
                SendDlgItemMessage(dlg, IDC_MC_TO, TO_GETTEXT, (WPARAM)i, (LPARAM)name);
                /* UNVERIFIED: groups with the same name; the first wins */
                for (w = GetWindow(g_client, GW_CHILD); w && !to; w = GetWindow(w, GW_HWNDNEXT))
                    if (group_name(w) && (mc_copy || w != mc_from) && !s_icmp(group_name(w), name))
                        to = w;
                mem_free(name);
            }
            if (to && !group_transfer_selected(mc_from, to, mc_copy))
                message(dlg, IDS_CANTWRITE, group_path(to));
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELPBTN:
            help_topic(dlg, mc_copy ? HELP_COPY : HELP_MOVE);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* UNVERIFIED: with no item selected (a minimized or empty group) the
   original greys these commands; here they do nothing. */
void cmd_movecopy(HWND frame, BOOL copy_only)
{
    HWND g = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
    if (!g || IsIconic(g) || !group_selected_name(g) || g_editlevel >= 2)
        return;
    mc_from = g;
    mc_copy = copy_only;
    run_dialog(frame, (FARPROC)MoveCopyDlgProc, IDD_MOVECOPY);
}

/* ---- Exit Windows (as the shell) ---- */

BOOL CALLBACK __export ExitWinDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    RECT r;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        /* observed: centred on the screen */
        GetWindowRect(dlg, &r);
        SetWindowPos(dlg, NULL,
                     (GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) / 2,
                     (GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) / 2,
                     0, 0, SWP_NOSIZE | SWP_NOZORDER);
#ifndef W16_WIN2
        SendDlgItemMessage(dlg, IDC_EXITICON, STM_SETICON,
                           (WPARAM)LoadIcon(NULL, IDI_ASTERISK), 0);
#endif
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

/* ---- File > Delete ---- */

/* Observed: in an open group with a selected item, Delete asks "Are you
   sure you want to delete the item '<name>'?"; in an empty or minimized
   group, "...the group '<name>'?" (box title "Delete", Yes/No,
   exclamation icon). Deleting a group removes its file and its
   PROGMAN.INI entry. */
void cmd_delete(HWND frame)
{
    HWND g = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
    LPCSTR name;
    if (!g)
        return;
    if (g_editlevel >= 2)
        return;
    if (!IsIconic(g) && (name = group_selected_name(g)) != NULL) {
        if (ask(frame, IDS_DELETE, IDS_DELITEM, name, MB_YESNO | MB_ICONEXCLAMATION) == IDYES &&
            !group_delete_selected(g))
            message(frame, IDS_CANTWRITE, group_path(g));
        return;
    }
    if (g_editlevel >= 1)               /* no group deleted */
        return;
    if (ask(frame, IDS_DELETE, IDS_DELGROUP, group_name(g), MB_YESNO | MB_ICONEXCLAMATION) == IDYES)
        delete_group(g);
}
