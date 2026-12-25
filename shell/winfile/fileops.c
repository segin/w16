/*
 * fileops.c - w16 File Manager: the file commands: Open, Move, Copy,
 * Delete, Rename, Properties, Run, Print, Create Directory, Select Files.
 *
 * Dialogs: the original's layouts as observed (obs WF3, tools/snapdlg.py);
 * the "From:" box holds the selected names in capitals, each followed by
 * a blank ("ARIALI.TTF "); "Current Directory: " and the directory above.
 * The work is done with DOS calls (dosfn.asm); files keep their date,
 * time and attributes when copied.
 */
#include "winfile.h"

#define IDD_CURDIR      101
#define IDD_FROM        102
#define IDD_TO          103
#define IDD_STATUS1     104
#define IDD_NAME        201
#define IDD_STATUS2     201
#define IDD_TOCHECK     257
#define IDD_CLIPBOARD   256
#define IDD_MINIMIZED   214
#define IDD_SIZE        203
#define IDD_DATE        204
#define IDD_PATH        101
#define IDD_READONLY    215
#define IDD_HIDDEN      216
#define IDD_ARCHIVE     217
#define IDD_SYSTEM      218
#define IDD_DESELECT    6
#define IDD_HELP        254

BOOL CALLBACK _export AttribsDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

static LPDIRWIN op_dir;
static int op_kind;                     /* the command */
static HGLOBAL op_from;                 /* the names, a text */

/* ---- the selection as "NAME NAME " ---- */

/** @brief A sign DOS allows in no file name. */
static BOOL quoted_sign(char c)
{
    static const char no[] = "\"*+,./:;<=>?[\\]|";
    LPCSTR p;
    for (p = no; *p; p++)
        if (*p == c)
            return TRUE;
    return FALSE;
}

/** @brief Whether a name stands in quotes in the text: one with a blank
 *  (obs LF2; long file names). */
static BOOL quoted(LPCSTR s)
{
    for (; *s; s++)
        if (*s == ' ')
            return TRUE;
    return FALSE;
}

/** @brief A name in the text, in quotes if need be. @return past it */
static LPSTR put_name(LPSTR p, LPCSTR name)
{
    BOOL q = g_wfw && quoted(name);
    if (q)
        *p++ = '"';
    lstrcpy(p, name);
    p += s_len(p);
    if (q)
        *p++ = '"';
    *p = 0;
    return p;
}

/* item i of the list as it goes in the text (NULL: not at all) and its
   length there with quotes and the blank after it at the most */
static LPDENTRY sel_entry(LPDIRWIN d, int i, int *len)
{
    LPDENTRY e;
    if (SendMessage(d->dirlb, LB_GETSEL, i, 0) <= 0)
        return NULL;
    e = dir_item(d, i);
    if (!e || e->pic == BM_PARENT)
        return NULL;
    /* a directory by its full path (obs WF10: "C:\WFTEST\BETA ") */
    *len = s_len(e->name) + 3;
    if (e->attr & ATTR_DIR)
        *len += s_len(d->path) + 1;
    return e;
}

/* The text is as long as the names need (the block stays within one
   segment: a selection longer than 64 KB gives none) */
HGLOBAL selected_text(LPDIRWIN d, BOOL tree)
{
    int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0), i, len;
    DWORD need = 1;
    HGLOBAL h;
    LPSTR p;
    if (tree) {
        need += s_len(d->path) + 2;
    } else {
        for (i = 0; i < n; i++)
            if (sel_entry(d, i, &len))
                need += len;
    }
    if (need > 0xFFF0L)
        return NULL;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, need);
    if (!h)
        return NULL;
    p = (LPSTR)GlobalLock(h);
    if (tree) {
        /* the tree has the focus: its directory, no blank after it (obs
           WF22: "C:\WFTEST") */
        put_name(p, d->path);
    } else {
        for (i = 0; i < n; i++) {
            LPDENTRY e = sel_entry(d, i, &len);
            if (!e)
                continue;
            if (e->attr & ATTR_DIR) {
                char full[PATHLEN];
                s_cpy(full, d->path, sizeof full);
                path_add(full, e->name, sizeof full);
                p = put_name(p, full);
            } else {
                p = put_name(p, e->name);
            }
            *p++ = ' ';
        }
        *p = 0;
    }
    GlobalUnlock(h);
    return h;
}

static void cur_dir_text(HWND h, LPDIRWIN d)
{
    char t[PATHLEN + 24];
    wsprintf(t, load_str(IDS_CURDIR), (LPSTR)d->path);
    SetDlgItemText(h, IDD_CURDIR, t);
}

/* ---- copying and moving ---- */

/* a copy's chunk: below 32 KB, so that dos_read's count (an int, -1 an
   error) is never negative; whole sectors */
#define COPY_CHUNK  0x7E00U

static BOOL copy_file(LPCSTR from, LPCSTR to)
{
    int a, b, n, attr = lfn_copy(from, to);
    HGLOBAL hb = attr >= 0 ? NULL : GlobalAlloc(GMEM_MOVEABLE, (DWORD)COPY_CHUNK);
    LPBYTE buf;
    DWORD stamp;
    BOOL ok = TRUE;
    if (!hb)
        return attr == 1;               /* (the driver's copy; or no memory) */
    buf = (LPBYTE)GlobalLock(hb);
    attr = dos_getattr(from);
    a = dos_open(from, 0x20);           /* read, deny write */
    if (a < 0) {
        GlobalUnlock(hb);
        GlobalFree(hb);
        return FALSE;
    }
    b = dos_create(to, 0);
    if (b < 0) {
        dos_close(a);
        GlobalUnlock(hb);
        GlobalFree(hb);
        return FALSE;
    }
    for (;;) {
        n = dos_read(a, buf, COPY_CHUNK);
        if (n == 0)
            break;
        if (n < 0) {                    /* a read error: no copy */
            ok = FALSE;
            break;
        }
        if (dos_write(b, buf, n) != n) {
            ok = FALSE;
            break;
        }
    }
    stamp = dos_getftime(a);
    dos_setftime(b, stamp);
    dos_close(a);
    dos_close(b);
    GlobalUnlock(hb);
    GlobalFree(hb);
    if (!ok)
        dos_unlink(to);
    else if (attr >= 0)
        dos_setattr(to, (attr & ~ATTR_DIR) | ATTR_ARCHIVE);
    return ok;
}

/* ---- the operation's box shows what it works on: "Deleting..." (obs
   WF10; "Copying...", "Moving..." UNVERIFIED: too quick to catch in
   DOSBox) and the name, in its lines 104 and 201 ---- */
static HWND op_box;

static void progress(LPCSTR path)
{
    if (!op_box)
        return;
    SetDlgItemText(op_box, 104, load_str(op_kind == IDM_DELETE ? IDS_DELETING :
                                         op_kind == IDM_MOVE ? IDS_MOVING : IDS_COPYING));
    SetDlgItemText(op_box, 201, path);
    UpdateWindow(op_box);
}

/* ---- Confirm File Replace (obs WF7): the file there and the one coming,
   each with "n bytes date time"; Yes, Yes to All (enabled when more
   than one file goes), No, Cancel ---- */

static LPCSTR rep_to, rep_from;
static BOOL rep_many, rep_all;

static void file_line(HWND h, int id, LPCSTR path)
{
    FINDBUF f;
    char t[64], dt[16], tm[16], num[12];
    if (fs_stat(path, &f) != 0)
        return;
    fmt_date(dt, f.date);
    fmt_time(tm, f.time);
    wsprintf(t, "%s bytes %s %s", (LPSTR)s_utoa(num, f.size), (LPSTR)dt, (LPSTR)tm);
    SetDlgItemText(h, id, t);
}

BOOL CALLBACK _export ReplaceDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        char t[PATHLEN + 2];
        SendDlgItemMessage(h, 100, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_EXCLAMATION), 0);
        SetDlgItemText(h, 103, rep_to);
        file_line(h, 105, rep_to);
        s_cpy(t, rep_from, sizeof t);
        s_cat(t, "?", sizeof t);
        SetDlgItemText(h, 102, t);
        file_line(h, 106, rep_from);
        EnableWindow(GetDlgItem(h, 107), rep_many);
        return TRUE;
    }
    case WM_COMMAND:
        if (wp == IDYES || wp == IDNO || wp == IDCANCEL || wp == 107) {
            EndDialog(h, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* IDYES, IDNO or IDCANCEL */
static int confirm_replace(LPCSTR to, LPCSTR from)
{
    FARPROC p;
    int r;
    if (rep_all || !g_confreplace)
        return IDYES;
    rep_to = to;
    rep_from = from;
    p = MakeProcInstance((FARPROC)ReplaceDlgProc, g_hinst);
    r = DialogBox(g_hinst, "DLG_REPLACE", GetActiveWindow(), (DLGPROC)p);
    FreeProcInstance(p);
    if (r == 107) {
        rep_all = TRUE;
        r = IDYES;
    }
    return r;
}

/* Confirm File Delete (WF08) and Confirm Directory Delete (the same box,
   its texts UNVERIFIED): "Delete File:", the path with "?" */
static LPCSTR del_path;
static BOOL del_dir;

BOOL CALLBACK _export DelConfDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        char t[PATHLEN + 2];
        SendDlgItemMessage(h, 100, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_EXCLAMATION), 0);
        SetWindowText(h, load_str(del_dir ? IDS_CONFDELDIR : IDS_CONFDEL));
        SetDlgItemText(h, 103, load_str(del_dir ? IDS_DELDIRLABEL : IDS_DELFILELABEL));
        if (del_dir) {
            /* the longer label pushes the path right (obs WF10) */
            MoveWindow(GetDlgItem(h, 103), 44, 29, 96, 16, FALSE);
            MoveWindow(GetDlgItem(h, 102), 140, 29, 280, 16, FALSE);
        }
        s_cpy(t, del_path, sizeof t);
        s_cat(t, "?", sizeof t);
        SetDlgItemText(h, 102, t);
        EnableWindow(GetDlgItem(h, 107), rep_many);
        return TRUE;
    }
    case WM_COMMAND:
        if (wp == IDYES || wp == IDNO || wp == IDCANCEL || wp == 107) {
            EndDialog(h, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static int confirm_delete(LPCSTR path, BOOL dir)
{
    FARPROC p;
    int r;
    if (rep_all || !(dir ? g_confsubdel : g_confdel))
        return IDYES;
    del_path = path;
    del_dir = dir;
    p = MakeProcInstance((FARPROC)DelConfDlgProc, g_hinst);
    r = DialogBox(g_hinst, "DLG_DELCONF", GetActiveWindow(), (DLGPROC)p);
    FreeProcInstance(p);
    if (r == 107) {
        rep_all = TRUE;
        r = IDYES;
    }
    return r;
}

/* a directory: "C:\" (a root has no entry: DOS's 4300h fails on it)
   and "C:\A\" too */
static BOOL is_dir(LPCSTR path)
{
    char t[PATHLEN];
    int k = s_len(path), a;
    if (k == 3 && path[1] == ':' && path[2] == '\\' && lfn_path(path))
        return TRUE;
    if (k == 3 && path[1] == ':' && path[2] == '\\')
        return dos_getcwd((path[0] | 0x20) - 'a' + 1, t) == 0;
    s_cpy(t, path, sizeof t);
    if (k > 3 && t[k - 1] == '\\')
        t[k - 1] = 0;
    a = fs_getattr(t);
    return a >= 0 && (a & ATTR_DIR);
}

/* The copy works on two paths kept here, not on each level's stack: a
   level of copy_tree holds its find buffer and two lengths, and goes no
   deeper than FS_MAXDEPTH (cp_push keeps the paths within fs_maxpath) */
static char cp_from[PATHLEN], cp_to[PATHLEN];
static BOOL cp_cancel;                  /* Cancel in Confirm File Replace */

/** @brief Select Filename: a name DOS can have for one that it cannot (obs
 *  LF2, LF3). lParam: a buffer with one to begin with. */
BOOL CALLBACK _export GetNameDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    static LPSTR name;
    char t[PATHLEN];
    switch (msg) {
    case WM_INITDIALOG:
        name = (LPSTR)lp;
        SetDlgItemText(h, IDD_FROM, cp_from);
        s_cpy(t, cp_to, sizeof t);
        path_strip(t);
        SetDlgItemText(h, IDD_CURDIR, t);
        SetDlgItemText(h, IDD_TO, name);
        SendDlgItemMessage(h, IDD_TO, EM_SETSEL, 0, MAKELPARAM(0, -1));
        SetFocus(GetDlgItem(h, IDD_TO));
        return FALSE;
    case WM_COMMAND:
        if (wp == IDOK) {
            GetDlgItemText(h, IDD_TO, t, sizeof t);
            if (!t[0] || lfn_name(t)) {
                MessageBeep(0);
                SetFocus(GetDlgItem(h, IDD_TO));
                return TRUE;
            }
            s_cpy(name, t, 13);
            EndDialog(h, 1);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(h, 0);
            return TRUE;
        }
        if (wp == IDD_HELP) {
            WinHelp(g_frame, load_str(IDS_HELPFILE), HELP_CONTEXT, 5000L + op_kind);    /* UNVERIFIED */
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static LPCSTR base_name(LPCSTR path);

/** @brief The last name of cp_to made one that its drive can have: asked
 *  for when it is a long one and the drive DOS's, begun with the name
 *  without its blanks and signs, cut to 8 and 3.
 *  @return FALSE: Cancel */
static BOOL cp_shorten(void)
{
    LPSTR name = (LPSTR)base_name(cp_to);
    LPCSTR ext, p;
    char t[13];
    int n = 0, k = 0;
    FARPROC proc;
    BOOL ok;
    if (lfn_path(cp_to) || !lfn_name(name))
        return TRUE;
    ext = s_ext(name);
    for (p = name; *p && (*ext ? p < ext - 1 : TRUE) && n < 8; p++)
        if (*p > ' ' && !quoted_sign(*p))
            t[n++] = *p;
    if (*ext) {
        t[n++] = '.';
        for (p = ext; *p && k < 3; p++)
            if (*p > ' ' && !quoted_sign(*p)) {
                t[n++] = *p;
                k++;
            }
    }
    t[n] = 0;
    proc = MakeProcInstance((FARPROC)GetNameDlgProc, g_hinst);
    ok = DialogBoxParam(g_hinst, "DLG_GETNAME", GetActiveWindow(), (DLGPROC)proc, (LPARAM)(LPSTR)t) == 1;
    FreeProcInstance(proc);
    if (!ok) {
        cp_cancel = TRUE;
        return FALSE;
    }
    s_upper(t);
    s_cpy(name, t, sizeof cp_to - (int)(name - (LPSTR)cp_to));
    return TRUE;
}

/* name added to both paths; FALSE (nothing added) past the longest path of
   either drive, or when no shorter name was given */
static BOOL cp_push(LPCSTR name)
{
    int n = s_len(name) + 1, kt = s_len(cp_to);
    if (s_len(cp_from) + n >= fs_maxpath(cp_from) || kt + (lfn_path(cp_to) ? n : 13) >= fs_maxpath(cp_to))
        return FALSE;
    path_add(cp_from, name, sizeof cp_from);
    path_add(cp_to, name, sizeof cp_to);
    return cp_shorten();
}

static BOOL same_drive(LPCSTR a, LPCSTR b)
{
    return (a[0] | 0x20) == (b[0] | 0x20);
}

static BOOL copy_tree(BOOL move);

/* one file or directory, cp_from to the full name cp_to */
static BOOL copy_one(BOOL move)
{
    progress(cp_from);
    if (is_dir(cp_from))
        return copy_tree(move);
    if (!lstrcmpi(cp_from, cp_to))
        return FALSE;
    if (fs_getattr(cp_to) >= 0) {
        int r = confirm_replace(cp_to, cp_from);
        if (r == IDCANCEL) {
            cp_cancel = TRUE;
            return FALSE;
        }
        if (r != IDYES)
            return TRUE;
        fs_setattr(cp_to, 0);
        fs_unlink(cp_to);
    }
    if (move && same_drive(cp_from, cp_to) && fs_rename(cp_from, cp_to) == 0)
        return TRUE;
    if (!copy_file(cp_from, cp_to))
        return FALSE;
    if (move) {
        fs_setattr(cp_from, 0);
        fs_unlink(cp_from);
    }
    return TRUE;
}

static BOOL copy_tree(BOOL move)
{
    FINDBUF f;
    int kf = s_len(cp_from), kt = s_len(cp_to), r;
    BOOL ok = TRUE;
    /* a directory moved on its drive is renamed (if DOS will not move
       it to another parent that way, it is copied) */
    if (move && same_drive(cp_from, cp_to) && fs_getattr(cp_to) < 0 &&
        fs_rename(cp_from, cp_to) == 0) {
        tree_made(cp_to);
        return TRUE;
    }
    if (!is_dir(cp_to)) {
        /* the network is told of the directory itself, not of the one it
           goes into (obs LF3) */
        r = net_notify(cp_to, 1);
        if (r < 0) {
            cp_cancel = TRUE;
            return FALSE;
        }
        if (r == 0 && fs_mkdir(cp_to) != 0)
            return FALSE;
        tree_made(cp_to);
    }
    path_add(cp_from, "*.*", sizeof cp_from);
    r = fs_findfirst(cp_from, ATTR_DIR | ATTR_HS | ATTR_READONLY | ATTR_ARCHIVE, &f);
    cp_from[kf] = 0;
    if (r == 0) {
        do {
            if (f.name[0] == '.')
                continue;
            if (!cp_push(f.name)) {
                ok = FALSE;
                cp_from[kf] = 0;
                cp_to[kt] = 0;
                continue;
            }
            if (!copy_one(move))
                ok = FALSE;
            cp_from[kf] = 0;
            cp_to[kt] = 0;
            /* the search continues in our buffer f: DOS keeps its state
               there, so the copies in between do not disturb it */
        } while (!cp_cancel && fs_findnext(&f) == 0);
        fs_findclose(&f);
    }
    if (move && ok)
        fs_rmdir(cp_from);
    return ok;
}

/* to is from or under it (both full, upper case) */
static BOOL path_within(LPCSTR to, LPCSTR from)
{
    int n = s_len(from), i;
    for (i = 0; i < n; i++)
        if (to[i] != from[i])
            return FALSE;
    return to[n] == 0 || to[n] == '\\' || from[n - 1] == '\\';
}

/* "Error Copying File" or "Error Moving File", a STOP box over the
   operation's box (obs WF23, WF25) */
static void copy_error(int kind, LPCSTR path, int ids)
{
    char t[PATHLEN + 120];
    wsprintf(t, load_str(ids), (LPSTR)path);
    MessageBox(GetActiveWindow(), t, load_str(kind == IDM_MOVE ? IDS_MOVEERRT : IDS_COPYERRT),
               MB_OK | MB_ICONSTOP);
}

/* the directory being deleted, one path for every level */
static char del_at[PATHLEN];

/** @brief The directory del_at and what is in it, each file and directory
 *  confirmed as it comes (obs WF10: BETA, then GAMMA.DOC in it).
 *  @return FALSE on Cancel */
static BOOL delete_level(void)
{
    FINDBUF f;
    int r, k = s_len(del_at);
    path_add(del_at, "*.*", sizeof del_at);
    r = fs_findfirst(del_at, ATTR_DIR | ATTR_HS | ATTR_READONLY | ATTR_ARCHIVE, &f);
    del_at[k] = 0;
    if (r == 0) {
        do {
            if (f.name[0] == '.' || k + 1 + s_len(f.name) >= sizeof del_at)
                continue;
            path_add(del_at, f.name, sizeof del_at);
            progress(del_at);
            r = confirm_delete(del_at, (f.attr & ATTR_DIR) != 0);
            if (r == IDCANCEL) {
                fs_findclose(&f);
                return FALSE;
            }
            if (r == IDYES) {
                if (f.attr & ATTR_DIR) {
                    if (!delete_level()) {
                        fs_findclose(&f);
                        return FALSE;
                    }
                } else {
                    fs_setattr(del_at, 0);
                    fs_unlink(del_at);
                }
            }
            del_at[k] = 0;
        } while (fs_findnext(&f) == 0);
        fs_findclose(&f);
    }
    fs_rmdir(del_at);
    return TRUE;
}

static BOOL delete_tree(LPCSTR path)
{
    s_cpy(del_at, path, sizeof del_at);
    return delete_level();
}

/* the next name of a "A B C" list into buf; FALSE at the end. In WfW's
   look a name with blanks stands in quotes (obs LF2) */
BOOL next_name(LPCSTR FAR *p, LPSTR buf, int n)
{
    int k = 0;
    BOOL in = FALSE;
    while (**p == ' ')
        (*p)++;
    if (!**p)
        return FALSE;
    while (**p && (in || **p != ' ')) {
        if (**p == '"' && g_wfw)
            in = !in;
        else if (k < n - 1)
            buf[k++] = **p;
        (*p)++;
    }
    buf[k] = 0;
    return TRUE;
}

/* a name relative to the window's directory, made full */
void full_path(LPDIRWIN d, LPCSTR name, LPSTR out)
{
    if (name[0] && name[1] == ':') {
        s_cpy(out, name, PATHLEN);
    } else if (name[0] == '\\') {
        out[0] = d->path[0];
        out[1] = ':';
        s_cpy(out + 2, name, PATHLEN - 2);
    } else {
        s_cpy(out, d->path, PATHLEN);
        path_add(out, name, PATHLEN);
    }
    path_upper(out);
    if (g_wfw && !lfn_path(out)) {
        /* DOS has no blanks in names: "New Long Dir" becomes NEW_LONG (obs
           LF5) */
        LPSTR q, base = out;
        int len = 0, ext = -1;
        for (q = out; *q; q++)
            if (*q == '\\')
                base = q + 1;
        if (!quoted(base))
            return;
        for (q = base; *q; q++) {
            char c = *q;
            if (c == '.' && ext < 0) {
                ext = 0;
            } else if (ext < 0 ? len >= 8 : ext >= 3) {
                continue;
            } else {
                if (c == ' ' || quoted_sign(c))
                    c = '_';
                if (ext >= 0)
                    ext++;
            }
            base[len++] = c;
        }
        base[len] = 0;
    }
}

/* every window's listing again (the files changed) */
void refresh_all(void)
{
    HWND w;
    for (w = GetWindow(g_mdi, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT)) {
        LPDIRWIN e = dirwin_of(w);
        if (!e)
            continue;
        {
            HGLOBAL sel = dir_sel_save(e);
            dir_read(e);
            dir_sel_restore(e, sel);
        }
    }
    status_update();
}

/* every listing again; with nothing selected after, the line where the
   caret was (or the last) is (Delete: WF08 S12, YYY, the last, gone and
   PICTURE.BMP selected; Move: obs WF23, ZULU moved and A.PIF selected) */
static void refresh_reselect(LPDIRWIN d, int caret)
{
    int n;
    DWORD bytes;
    refresh_all();
    n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0);
    if (n > 0 && dir_selected(d, &bytes) == 0) {
        if (caret >= n)
            caret = n - 1;
        if (caret < 0)
            caret = 0;
        SendMessage(d->dirlb, LB_SETSEL, TRUE, MAKELPARAM(caret, 0));
        SendMessage(d->dirlb, LB_SETCARETINDEX, caret, 0);
    }
}

/* the last component of a full path */
static LPCSTR base_name(LPCSTR path)
{
    int k = s_len(path);
    while (k > 0 && path[k - 1] != '\\' && path[k - 1] != ':')
        k--;
    return path + k;
}

/* Move, Copy, Rename: from names to a destination. A file goes into the
   destination when that is a directory, else becomes it; a directory
   always goes into it as its own name, the destination made if need be
   (obs WF22, WF23: C:\WFTEST copied to D:\WF is D:\WF\WFTEST, BETA to
   a new C:\NEWB is C:\NEWB\BETA); never into itself (WF23) */
static void do_copy(LPDIRWIN d, LPCSTR fromlist, LPCSTR dest, int kind)
{
    char name[PATHLEN], src[PATHLEN], target[PATHLEN];
    LPCSTR p = fromlist;
    BOOL todir;
    HCURSOR oc = SetCursor(LoadCursor(NULL, IDC_WAIT));
    int caret = (int)SendMessage(d->dirlb, LB_GETCARETINDEX, 0, 0);
    full_path(d, dest, target);
    todir = is_dir(target);
    rep_all = FALSE;
    cp_cancel = FALSE;
    rep_many = next_name(&p, name, sizeof name) && next_name(&p, name, sizeof name);
    p = fromlist;
    while (!cp_cancel && next_name(&p, name, sizeof name)) {
        full_path(d, name, src);
        if (kind == IDM_RENAME) {
            if (is_dir(src) && net_notify(src, 3) != 0)
                continue;
            if (fs_rename(src, target) == 0) {
                /* the new name takes the old one's place in the selection
                   (when the old one was in this window's directory) */
                int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0), i;
                LPCSTR old = base_name(src);
                s_cpy(name, src, sizeof name);
                name[old - src] = 0;
                if (old - src > 3)
                    name[old - src - 1] = 0;
                if (!lstrcmpi(name, d->path))
                    for (i = 0; i < n; i++) {
                        LPDENTRY e = dir_item(d, i);
                        if (e && !lstrcmpi(e->name, old))
                            dir_renamed(d, i, base_name(target));
                    }
            }
            continue;
        }
        s_cpy(cp_from, src, sizeof cp_from);
        if (is_dir(src)) {
            s_cpy(cp_to, target, sizeof cp_to);
            path_add(cp_to, base_name(src), sizeof cp_to);
            if (!cp_shorten())
                break;
            if (path_within(cp_to, src)) {
                /* before anything is made (obs WF25: no SUB) */
                copy_error(kind, src, kind == IDM_MOVE ? IDS_MOVESUBDIR : IDS_COPYSUBDIR);
                break;
            }
            if (!todir) {
                if (fs_mkdir(target) != 0)
                    break;
                tree_made(target);
                todir = TRUE;
            }
        } else if (todir) {
            s_cpy(cp_to, target, sizeof cp_to);
            path_add(cp_to, base_name(src), sizeof cp_to);
            if (!cp_shorten())
                break;
        } else {
            s_cpy(cp_to, target, sizeof cp_to);
        }
        copy_one(kind == IDM_MOVE);
    }
    SetCursor(oc);
    if (kind == IDM_MOVE)
        refresh_reselect(d, caret);
    else
        refresh_all();
    /* the tree shows a directory copied too (obs WF23) */
    tree_refresh(d);
}

static void do_delete(LPDIRWIN d, LPCSTR list)
{
    char name[PATHLEN], path[PATHLEN];
    LPCSTR p = list;
    int count = 0, caret = (int)SendMessage(d->dirlb, LB_GETCARETINDEX, 0, 0);
    while (next_name(&p, name, sizeof name))
        count++;
    rep_all = FALSE;
    rep_many = count > 1;
    p = list;
    while (next_name(&p, name, sizeof name)) {
        /* a directory has more inside: Yes to All (obs WF10) */
        full_path(d, name, path);
        if (is_dir(path))
            rep_many = TRUE;
    }
    p = list;
    while (next_name(&p, name, sizeof name)) {
        BOOL dir;
        int r;
        full_path(d, name, path);
        dir = is_dir(path);
        progress(path);
        r = confirm_delete(path, dir);
        if (r == IDCANCEL)
            break;
        if (r != IDYES)
            continue;
        if (dir) {
            r = net_notify(path, 2);
            if (r != 0) {
                if (r < 0)
                    break;
                continue;
            }
            if (!delete_tree(path))
                break;
        } else {
            fs_setattr(path, 0);
            fs_unlink(path);
        }
    }
    refresh_reselect(d, caret);
    tree_refresh(d);
}

void file_transfer(LPDIRWIN d, LPCSTR list, LPCSTR dest, int kind)
{
    do_copy(d, list, dest, kind);
}

/* Copy to Clipboard: the first file's full path in the registered
   "FileName" format (what Packager and other programs read; UNVERIFIED
   which other formats 3.1 adds) */
static void copy_to_clipboard(LPDIRWIN d, LPCSTR list)
{
    char name[PATHLEN], path[PATHLEN];
    LPCSTR p = list;
    HGLOBAL h;
    UINT fmt = RegisterClipboardFormat("FileName");
    if (!next_name(&p, name, sizeof name))
        return;
    full_path(d, name, path);
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, s_len(path) + 1);
    if (!h)
        return;
    lstrcpy((LPSTR)GlobalLock(h), path);
    GlobalUnlock(h);
    if (OpenClipboard(g_frame)) {
        EmptyClipboard();
        SetClipboardData(fmt, h);
        CloseClipboard();
    } else {
        GlobalFree(h);
    }
}

/* ---- the dialogs ---- */

/** @brief The To box's text as one name, without its quotes.
 *  @return FALSE: none, or more than one (told; WfW's look only: a name
 *  with blanks wants quotes) */
static BOOL one_name(LPSTR to)
{
    char name[PATHLEN], more[4];
    LPCSTR p = to;
    if (!g_wfw)
        return to[0] != 0;
    if (!next_name(&p, name, sizeof name))
        return FALSE;
    if (next_name(&p, more, sizeof more)) {
        copy_error(op_kind, "", IDS_ONENAME);
        return FALSE;
    }
    s_cpy(to, name, PATHLEN);
    return TRUE;
}

BOOL CALLBACK _export SuperDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d = op_dir;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        LPSTR from = op_from ? (LPSTR)GlobalLock(op_from) : NULL;
        cur_dir_text(h, d);
        SetDlgItemText(h, IDD_FROM, from ? from : "");
        if (from)
            GlobalUnlock(op_from);
        if (op_kind == IDM_MOVE || op_kind == IDM_COPY || op_kind == IDM_RENAME) {
            SetWindowText(h, load_str(op_kind == IDM_MOVE ? IDS_MOVE :
                                      op_kind == IDM_COPY ? IDS_COPY : IDS_RENAME));
            if (op_kind != IDM_COPY) {
                ShowWindow(GetDlgItem(h, IDD_TOCHECK), SW_HIDE);
                ShowWindow(GetDlgItem(h, IDD_CLIPBOARD), SW_HIDE);
            } else {
                ShowWindow(GetDlgItem(h, IDD_STATUS1), SW_HIDE);
                ShowWindow(GetDlgItem(h, 201), SW_HIDE);
                CheckRadioButton(h, IDD_CLIPBOARD, IDD_TOCHECK, IDD_TOCHECK);
            }
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (wp) {
        case IDOK: {
            char to[PATHLEN];
            int len = GetWindowTextLength(GetDlgItem(h, IDD_FROM)) + 1;
            HGLOBAL hf = GlobalAlloc(GMEM_MOVEABLE, len);
            LPSTR from = hf ? (LPSTR)GlobalLock(hf) : NULL;
            if (!from) {                /* no memory: nothing done */
                if (hf)
                    GlobalFree(hf);
                EndDialog(h, 0);
                return TRUE;
            }
            GetDlgItemText(h, IDD_FROM, from, len);
            to[0] = 0;
            if (op_kind != IDM_DELETE && op_kind != IDM_PRINT)
                GetDlgItemText(h, IDD_TO, to, sizeof to);
            /* the box stays up, disabled, while the work is done (WF08:
               the confirmations come over it); the radio buttons give
               way to the progress lines */
            EnableWindow(GetDlgItem(h, IDD_FROM), FALSE);
            if (GetDlgItem(h, IDD_TO))
                EnableWindow(GetDlgItem(h, IDD_TO), FALSE);
            EnableWindow(GetDlgItem(h, IDOK), FALSE);
            if (op_kind == IDM_COPY) {
                ShowWindow(GetDlgItem(h, IDD_TOCHECK), SW_HIDE);
                ShowWindow(GetDlgItem(h, IDD_CLIPBOARD), SW_HIDE);
                ShowWindow(GetDlgItem(h, IDD_STATUS1), SW_SHOWNA);
                ShowWindow(GetDlgItem(h, 201), SW_SHOWNA);
            }
            EnableWindow(h, FALSE);
            op_box = h;
            switch (op_kind) {
            case IDM_COPY:
                if (IsDlgButtonChecked(h, IDD_CLIPBOARD)) {
                    copy_to_clipboard(d, from);
                    break;
                }
                /* fall through */
            case IDM_MOVE:
            case IDM_RENAME:
                if (one_name(to))
                    do_copy(d, from, to, op_kind);
                break;
            case IDM_DELETE:
                do_delete(d, from);
                break;
            case IDM_PRINT: {
                char name[PATHLEN], path[PATHLEN];
                LPCSTR p = from;
                while (next_name(&p, name, sizeof name)) {
                    full_path(d, name, path);
                    ShellExecute(g_frame, "print", path, NULL, d->path, SW_SHOWMINNOACTIVE);
                }
                break;
            }
            }
            GlobalUnlock(hf);
            GlobalFree(hf);
            op_box = NULL;
            EnableWindow(h, TRUE);
            EndDialog(h, 1);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(h, 0);
            return TRUE;
        case IDD_HELP:
            WinHelp(g_frame, load_str(IDS_HELPFILE), HELP_CONTEXT, 5000L + op_kind);  /* UNVERIFIED */
            return TRUE;
        }
        break;
    }
    return FALSE;
}

BOOL CALLBACK _export MakeDirDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d = op_dir;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        cur_dir_text(h, d);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK) {
            char name[PATHLEN], path[PATHLEN];
            LPCSTR p = path;
            GetDlgItemText(h, IDD_NAME, path, sizeof path);
            EndDialog(h, 1);
            if (next_name(&p, name, sizeof name)) {     /* (the first: obs LF1) */
                full_path(d, name, path);
                if (net_notify(path, 1) == 0)
                    fs_mkdir(path);
                refresh_all();
                tree_refresh(d);
                /* the tree shows the new directory: its parent opens
                   (WF08 S08) */
                tree_expand(d, (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0), 1);
            }
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(h, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

BOOL CALLBACK _export RunDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d = op_dir;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        LPSTR from = op_from ? (LPSTR)GlobalLock(op_from) : NULL;
        char t[PATHLEN];
        cur_dir_text(h, d);
        s_cpy(t, from ? from : "", sizeof t);
        if (t[0] && t[s_len(t) - 1] == ' ')
            t[s_len(t) - 1] = 0;
        SetDlgItemText(h, IDD_NAME, t);
        if (from)
            GlobalUnlock(op_from);
        return TRUE;
    }
    case WM_COMMAND:
        if (wp == IDOK) {
            char cmd[PATHLEN * 2];
            BOOL min = IsDlgButtonChecked(h, IDD_MINIMIZED);
            GetDlgItemText(h, IDD_NAME, cmd, sizeof cmd);
            EndDialog(h, 1);
            if (cmd[0]) {
                /* the program starts in the window's directory (the box says
                   "Current Directory": obs FN9); ours stays as it was, or
                   DOS would not let the directory be removed */
                char was[PATHLEN];
                int drv = dos_getdrive();
                UINT r;
                was[0] = d->path[0];
                was[1] = ':';
                was[2] = '\\';
                was[3] = 0;
                dos_getcwd(d->drive + 1, was + 3);
                dos_chdir(d->path);
                dos_setdrive(d->drive);
                r = WinExec(cmd, min ? SW_SHOWMINNOACTIVE : SW_SHOWNORMAL);
                dos_chdir(was);
                dos_setdrive(drv);
                if (r >= 32 && g_minonrun)
                    ShowWindow(g_frame, SW_MINIMIZE);
            }
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(h, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Properties in WfW's look: a file with its version information, a
   directory, the network's buttons ---- */

#define IDD_NETBUTTON   500             /* the first of up to six */
#define NETBUTTONS      6

static char prop_path[PATHLEN];         /* the one file or directory */
static HGLOBAL prop_names;              /* what the network is asked about */
static int prop_sel;                    /* 0 a file, 1 a directory, 2 several */

/** @brief The network driver's buttons between Cancel and Help, which
 *  goes down for them (obs WN2: "Open by..." for a shared directory). */
static void prop_buttons(HWND h)
{
    int i, dy;
    RECT c, o, l;
    char t[30];
    HWND b, helpw = GetDlgItem(h, IDD_HELP);
    LPSTR names = prop_names ? (LPSTR)GlobalLock(prop_names) : NULL;
    if (!names)
        return;
    GetWindowRect(GetDlgItem(h, IDOK), &o);
    GetWindowRect(GetDlgItem(h, IDCANCEL), &c);
    GetWindowRect(helpw, &l);
    ScreenToClient(h, (LPPOINT)&l.left);
    dy = c.top - o.top;
    ScreenToClient(h, (LPPOINT)&c.left);
    if (net_has(NET_BUTTONS))
        l.top = c.top + dy;             /* (obs WN2) */
    for (i = 0; i < NETBUTTONS && net_button(i, prop_sel, names, t, sizeof t); i++) {
        b = CreateWindow("Button", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, l.left, l.top + i * dy,
                         o.right - o.left, o.bottom - o.top, h, (HMENU)(IDD_NETBUTTON + i), g_hinst, NULL);
        SendMessage(b, WM_SETFONT, (WPARAM)SendMessage(h, WM_GETFONT, 0, 0), 0);
        /* (before Help in the tab order too) */
        SetWindowPos(b, GetWindow(helpw, GW_HWNDPREV), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }
    if (net_has(NET_BUTTONS))
        SetWindowPos(helpw, NULL, l.left, l.top + i * dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    GlobalUnlock(prop_names);
}

BOOL CALLBACK _export PropDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d = op_dir;
    char t[PATHLEN + 24], u[24], v[24];
    FINDBUF f;
    BOOL root = s_len(prop_path) <= 3;
    switch (msg) {
    case WM_INITDIALOG:
        s_cpy(t, prop_path, sizeof t);
        if (!root)
            path_strip(t);
        SetDlgItemText(h, IDD_PATH, t);
        wsprintf(t, load_str(IDS_PROPERTIES), (LPSTR)(root ? (LPCSTR)prop_path : base_name(prop_path)));
        SetWindowText(h, t);
        SetDlgItemText(h, IDD_NAME, root ? load_str(IDS_ROOTDIR) : (LPSTR)base_name(prop_path));
        if (root) {
            int i;
            SetDlgItemText(h, IDD_DATE, load_str(IDS_NOTAPPLICABLE));
            for (i = IDD_READONLY; i <= IDD_SYSTEM; i++)
                EnableWindow(GetDlgItem(h, i), FALSE);
        } else if (fs_stat(prop_path, &f) == 0) {
            fmt_date(u, f.date);
            fmt_time(v, f.time);
            wsprintf(t, "%s  %s", (LPSTR)u, (LPSTR)v);
            SetDlgItemText(h, IDD_DATE, t);
            if (prop_sel == 0) {
                wsprintf(t, load_str(IDS_BYTES), (LPSTR)s_commas(u, f.size));
                SetDlgItemText(h, IDD_SIZE, t);
            }
            CheckDlgButton(h, IDD_READONLY, (f.attr & ATTR_READONLY) != 0);
            CheckDlgButton(h, IDD_HIDDEN, (f.attr & ATTR_HIDDEN) != 0);
            CheckDlgButton(h, IDD_ARCHIVE, (f.attr & ATTR_ARCHIVE) != 0);
            CheckDlgButton(h, IDD_SYSTEM, (f.attr & ATTR_SYSTEM) != 0);
        }
        if (prop_sel == 0)
            version_init(h, prop_path);
        prop_buttons(h);
        return TRUE;
    case WM_COMMAND:
        if (wp >= IDD_NETBUTTON && wp < IDD_NETBUTTON + NETBUTTONS) {
            LPSTR names = prop_names ? (LPSTR)GlobalLock(prop_names) : NULL;
            if (names) {
                net_property(h, wp - IDD_NETBUTTON, prop_sel, names);
                GlobalUnlock(prop_names);
            }
            return TRUE;
        }
        switch (wp) {
        case IDD_VERLIST:
            if (HIWORD(lp) == LBN_SELCHANGE)
                version_select(h);
            return TRUE;
        case IDOK: {
            int a = root ? -1 : fs_getattr(prop_path);
            if (a >= 0) {
                int n = a & ~(ATTR_READONLY | ATTR_HIDDEN | ATTR_ARCHIVE | ATTR_SYSTEM);
                if (IsDlgButtonChecked(h, IDD_READONLY))
                    n |= ATTR_READONLY;
                if (IsDlgButtonChecked(h, IDD_HIDDEN))
                    n |= ATTR_HIDDEN;
                if (IsDlgButtonChecked(h, IDD_ARCHIVE))
                    n |= ATTR_ARCHIVE;
                if (IsDlgButtonChecked(h, IDD_SYSTEM))
                    n |= ATTR_SYSTEM;
                if (n != a) {
                    fs_setattr(prop_path, n & ~ATTR_DIR);
                    EndDialog(h, 1);
                    refresh_all();
                    return TRUE;
                }
            }
            EndDialog(h, 1);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(h, 0);
            return TRUE;
        case IDD_HELP:
            WinHelp(g_frame, load_str(IDS_HELPFILE), HELP_CONTEXT, 5000L + IDM_ATTRIBS);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        version_free();
        break;
    }
    (void)d;
    return FALSE;
}

/** @brief File > Properties in WfW's look, for the selection in op_from:
 *  one file, one directory, or several (3.1's box). */
static void properties(void)
{
    char name[PATHLEN], full[PATHLEN];
    LPSTR from = op_from ? (LPSTR)GlobalLock(op_from) : NULL;
    LPCSTR p = from;
    HGLOBAL all;
    LPSTR q;
    int count = 0;
    prop_path[0] = 0;
    /* the network is asked with full names, a blank between them */
    all = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 0x4000);
    q = all ? (LPSTR)GlobalLock(all) : NULL;
    while (from && next_name(&p, name, sizeof name)) {
        full_path(op_dir, name, full);
        if (count++ == 0)
            s_cpy(prop_path, full, sizeof prop_path);
        if (q && s_len(q) + s_len(full) < 0x3FF0) {
            put_name(q + s_len(q), full);
            if (op_dir->lastpane != ID_TREELIST)
                s_cat(q, " ", 0x4000);  /* (after each, obs LF2; not the tree's) */
        }
    }
    if (from)
        GlobalUnlock(op_from);
    if (!count) {
        s_cpy(prop_path, op_dir->path, sizeof prop_path);
        if (q)
            s_cpy(q, prop_path, 0x4000);
    }
    if (all)
        GlobalUnlock(all);
    prop_names = all;
    prop_sel = count > 1 ? 2 : is_dir(prop_path) || s_len(prop_path) <= 3 ? 1 : 0;
    if (count > 1)
        run_dialog("DLG_ATTRIBS", (FARPROC)AttribsDlgProc);
    else
        run_dialog(prop_sel == 1 ? "DLG_PROPDIR" : "DLG_PROPFILE", (FARPROC)PropDlgProc);
    if (all)
        GlobalFree(all);
    prop_names = NULL;
}

BOOL CALLBACK _export AttribsDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d = op_dir;
    static char path[PATHLEN];
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        LPSTR from = op_from ? (LPSTR)GlobalLock(op_from) : NULL;
        char name[PATHLEN], t[PATHLEN + 24], u[24], v[24];
        LPCSTR p = from;
        FINDBUF f;
        /* nothing selected (".." alone): the window's directory */
        if (!from || !next_name(&p, name, sizeof name))
            name[0] = 0;
        if (from)
            GlobalUnlock(op_from);
        full_path(d, name, path);
        wsprintf(t, load_str(IDS_PROPERTIES), (LPSTR)name);
        SetWindowText(h, t);
        SetDlgItemText(h, IDD_NAME, name);
        SetDlgItemText(h, IDD_PATH, d->path);
        if (fs_stat(path, &f) == 0) {
            char num[16];
            wsprintf(t, load_str(IDS_BYTES), (LPSTR)s_commas(num, f.size));
            SetDlgItemText(h, IDD_SIZE, t);
            fmt_date(u, f.date);
            fmt_time(v, f.time);
            wsprintf(t, "%s  %s", (LPSTR)u, (LPSTR)v);
            SetDlgItemText(h, IDD_DATE, t);
            CheckDlgButton(h, IDD_READONLY, (f.attr & ATTR_READONLY) != 0);
            CheckDlgButton(h, IDD_HIDDEN, (f.attr & ATTR_HIDDEN) != 0);
            CheckDlgButton(h, IDD_ARCHIVE, (f.attr & ATTR_ARCHIVE) != 0);
            CheckDlgButton(h, IDD_SYSTEM, (f.attr & ATTR_SYSTEM) != 0);
        }
        return TRUE;
    }
    case WM_COMMAND:
        if (wp == IDOK) {
            int a = fs_getattr(path);
            if (a >= 0) {
                a &= ~(ATTR_READONLY | ATTR_HIDDEN | ATTR_ARCHIVE | ATTR_SYSTEM);
                if (IsDlgButtonChecked(h, IDD_READONLY))
                    a |= ATTR_READONLY;
                if (IsDlgButtonChecked(h, IDD_HIDDEN))
                    a |= ATTR_HIDDEN;
                if (IsDlgButtonChecked(h, IDD_ARCHIVE))
                    a |= ATTR_ARCHIVE;
                if (IsDlgButtonChecked(h, IDD_SYSTEM))
                    a |= ATTR_SYSTEM;
                fs_setattr(path, a & ~ATTR_DIR);
            }
            EndDialog(h, 1);
            refresh_all();
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(h, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* a letter in capitals (only letters: '@' is not '`') */
static char fold(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

/* does a name match a DOS pattern (* and ?, extension apart)? */
static BOOL match_part(LPCSTR n, int nl, LPCSTR p, int pl)
{
    int i = 0, j = 0;
    while (j < pl) {
        if (p[j] == '*')
            return TRUE;
        if (i >= nl) {
            if (p[j] != '?')
                return FALSE;
        } else if (p[j] != '?' && fold(p[j]) != fold(n[i])) {
            return FALSE;
        }
        i++;
        j++;
    }
    return i >= nl;
}

BOOL dos_match(LPCSTR name, LPCSTR pat)
{
    LPCSTR nd = name, pd = pat;
    int nb, pb;
    while (*nd && *nd != '.')
        nd++;
    while (*pd && *pd != '.')
        pd++;
    nb = (int)(nd - name);
    pb = (int)(pd - pat);
    if (!match_part(name, nb, pat, pb))
        return FALSE;
    if (*nd)
        nd++;
    if (*pd)
        pd++;
    return match_part(nd, s_len(nd), pd, s_len(pd));
}

BOOL CALLBACK _export SelectDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d = op_dir;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(h, IDD_NAME, "*.*");
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK || wp == IDD_DESELECT) {
            char pat[PATHLEN];
            int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0), i, first = -1;
            GetDlgItemText(h, IDD_NAME, pat, sizeof pat);
            for (i = 0; i < n; i++) {
                LPDENTRY e = dir_item(d, i);
                if (!e || e->pic == BM_PARENT || !dos_match(e->name, pat))
                    continue;
                SendMessage(d->dirlb, LB_SETSEL, wp == IDOK, MAKELPARAM(i, 0));
                if (first < 0)
                    first = i;
            }
            if (first >= 0 && wp == IDOK)
                SendMessage(d->dirlb, LB_SETCARETINDEX, first, 0);
            status_set(d, ST_SELECTED);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(h, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

int run_dialog(LPCSTR name, FARPROC proc)
{
    FARPROC p = MakeProcInstance(proc, g_hinst);
    int r = DialogBox(g_hinst, name, g_frame, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}

/* File > Open: a directory is shown, a program run, a document opened
   with its program (ShellExecute) */
void file_open(LPDIRWIN d)
{
    int i = (int)SendMessage(d->dirlb, LB_GETCARETINDEX, 0, 0);
    LPDENTRY e = dir_item(d, i);
    char path[PATHLEN];
    if (d->lastpane == ID_TREELIST) {
        int t = (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0);
        tree_expand(d, t, 1);
        return;
    }
    if (!e)
        return;
    if (e->pic == BM_PARENT) {
        s_cpy(path, d->path, sizeof path);
        path_strip(path);
        tree_select_path(d, path);
        treewin_change_dir(d, path);
        return;
    }
    full_path(d, e->name, path);
    if (e->attr & ATTR_DIR) {
        tree_select_path(d, path);
        treewin_change_dir(d, path);
        return;
    }
    if ((UINT)ShellExecute(g_frame, NULL, path, NULL, d->path, SW_SHOWNORMAL) > 32 && g_minonrun)
        ShowWindow(g_frame, SW_MINIMIZE);
}

/** @brief Whether a selection's text names nothing, or a root directory. */
static BOOL root_only(HGLOBAL h)
{
    char name[PATHLEN];
    LPCSTR p = (LPCSTR)GlobalLock(h);
    BOOL r = !p || !next_name(&p, name, sizeof name) || (s_len(name) == 3 && name[1] == ':');
    GlobalUnlock(h);
    return r;
}

void file_command(LPDIRWIN d, WPARAM id)
{
    /* the pane used last, which keeps its meaning while a dialog has
       had the focus (WF08) */
    BOOL tree = d->lastpane == ID_TREELIST;
    op_dir = d;
    op_kind = (int)id;
    op_from = selected_text(d, tree);
    switch (id) {
    case IDM_MOVE:
    case IDM_COPY:
    case IDM_RENAME:
        run_dialog("DLG_MOVE", (FARPROC)SuperDlgProc);
        break;
    case IDM_DELETE:
        run_dialog("DLG_DELETE", (FARPROC)SuperDlgProc);
        break;
    case IDM_PRINT:
        run_dialog("DLG_PRINT", (FARPROC)SuperDlgProc);
        break;
    case IDM_MAKEDIR:
        run_dialog("DLG_MAKEDIR", (FARPROC)MakeDirDlgProc);
        break;
    case IDM_RUN:
        run_dialog("DLG_RUN", (FARPROC)RunDlgProc);
        break;
    case IDM_ATTRIBS:
        if (g_wfw)
            properties();
        else if (s_len(d->path) <= 3 && (!op_from || root_only(op_from)))
            /* the root has no properties in 3.1's look (obs FN7) */
            MessageBox(g_frame, load_str(IDS_NOPATH), d->path, MB_OK | MB_ICONSTOP);
        else
            run_dialog("DLG_ATTRIBS", (FARPROC)AttribsDlgProc);
        break;
    case IDM_SELECT:
        run_dialog("DLG_SELECT", (FARPROC)SelectDlgProc);
        break;
    case IDM_OPEN:
        file_open(d);
        break;
    }
    if (op_from)
        GlobalFree(op_from);
    op_from = NULL;
}
