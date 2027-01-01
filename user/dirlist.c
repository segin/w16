/**
 * @file dirlist.c
 * @brief File lists in list and combo boxes: LB_DIR (CB_DIR), DlgDirList,
 *        DlgDirListComboBox, DlgDirSelect(Ex) and DlgDirSelectComboBox(Ex).
 *
 * After the Windows 3.1 SDK: LB_DIR adds the files matching a file
 * specification with the given attributes (DDL_*; read-write files unless
 * DDL_EXCLUSIVE), subdirectories as [name] (DDL_DIRECTORY) and drives as
 * [-x-] (DDL_DRIVES), and returns the index of the last item added;
 * DlgDirList changes to the drive and directory a path names, leaves only
 * the file specification in the caller's buffer, fills the list box and
 * shows the current directory in a static control. COMMDLG's File Open
 * box calls DlgDirList for its "Directories:" path (Windows Write's File >
 * Open showed it empty on w16, "c:\windows" on 3.1: lowercase).
 *
 * Observed on 3.1 (US42): LB_DIR adds the names in lower case
 * ("mixed.txt", "[subdir.x]"; Adobe Type Manager 3.0's installer writes
 * the font files' names it lists so into ATM.INI), in the order DOS finds
 * them; a sorted box puts the bracketed ones after the rest (listbox.c).
 */
#include "user.h"

/** The longest path taken, with its NUL (DlgDirSelect's buffer too). */
#define PATH_SIZE 128
/** The longest item: [name.ext] or [-x-]. */
#define ITEM_SIZE 20
/** DDL_'s bits that are DOS attributes of files, and DOS's of a directory. */
#define DDL_FILES (DDL_READONLY | DDL_HIDDEN | DDL_SYSTEM | DDL_ARCHIVE)
#define A_SUBDIR  0x10

/** What DOS finds (INT 21h, 4Eh and 4Fh). */
#pragma pack(1)
typedef struct {
    BYTE  reserved[21];
    BYTE  attr;
    WORD  time, date;
    DWORD size;
    char  name[13];
} FINDBUF;
#pragma pack()

/* DOS through INT 21h (DOSX passes these through from protected mode).
   Every far pointer is passed with its selector in ES, named in the parm
   list: Watcom orders a general-register pair itself (CX:DX puts the
   segment in CX, but BX:DX puts it in DX), and dos_findfirst's [bx dx]
   once loaded the offset into DS, a fault when the offset was not a valid
   selector (File > Run > Browse... in an all-w16 session). */
static BYTE dos_getdrive(void);
#pragma aux dos_getdrive = "mov ah, 19h" "int 21h" value [al] modify [ax];
static void dos_setdrive(BYTE d);
#pragma aux dos_setdrive = "mov ah, 0Eh" "int 21h" parm [dl] modify [ax];
static WORD dos_chdir(const char __far *p);
#pragma aux dos_chdir = "push ds" "push es" "pop ds" "mov ah, 3Bh" "int 21h" "sbb ax, ax" "pop ds" \
    parm [es dx] value [ax];
static WORD dos_getcwd(BYTE drive, char __far *buf);
#pragma aux dos_getcwd = "push ds" "push es" "pop ds" "mov ah, 47h" "int 21h" "sbb ax, ax" "pop ds" \
    parm [dl] [es si] value [ax];
static void __far *dos_getdta(void);
#pragma aux dos_getdta = "push es" "mov ah, 2Fh" "int 21h" "mov dx, es" "mov ax, bx" "pop es" \
    value [dx ax] modify [bx];
static void dos_setdta(void __far *p);
#pragma aux dos_setdta = "push ds" "push es" "pop ds" "mov ah, 1Ah" "int 21h" "pop ds" \
    parm [es dx] modify [ax];
static WORD dos_findfirst(const char __far *spec, WORD attr);
#pragma aux dos_findfirst = "push ds" "push es" "pop ds" "mov ah, 4Eh" "int 21h" "sbb ax, ax" "pop ds" \
    parm [es dx] [cx] value [ax];
static WORD dos_findnext(void);
#pragma aux dos_findnext = "mov ah, 4Fh" "int 21h" "sbb ax, ax" value [ax];

/* ---- drives and paths ---- */

/** @brief Whether a path has a wildcard. */
static BOOL has_wildcard(const char *s)
{
    for (; *s; s++)
        if (*s == '*' || *s == '?')
            return TRUE;
    return FALSE;
}

/**
 * @brief Whether a drive is there: DOS makes it current. @param d it, 0 for A:
 */
static BOOL drive_exists(BYTE d)
{
    BYTE cur = dos_getdrive(), now;
    dos_setdrive(d);
    now = dos_getdrive();
    dos_setdrive(cur);
    return now == d;
}

/**
 * @brief Makes the drive a path starts with current. @return FALSE if it is not
 *        there; TRUE for a path without one
 */
static BOOL to_drive(const char *path)
{
    char d;
    if (path[0] == 0 || path[1] != ':')
        return TRUE;
    d = path[0];
    if (d >= 'a' && d <= 'z')
        d -= 'a' - 'A';
    if (d < 'A' || d > 'Z' || !drive_exists((BYTE)(d - 'A')))
        return FALSE;
    dos_setdrive((BYTE)(d - 'A'));
    return TRUE;
}

/** @brief Makes a string's ASCII letters small. */
static void lower(char *s)
{
    for (; *s; s++)
        if (*s >= 'A' && *s <= 'Z')
            *s += 'a' - 'A';
}

/* ---- filling a list ---- */

/** @brief Whether a file found is one asked for. @param a its attributes
 *         @param attr LB_DIR's: read-write files always, unless DDL_EXCLUSIVE;
 *         hidden and system ones only if asked for */
static BOOL wanted(const FINDBUF *f, UINT attr)
{
    BYTE a = f->attr;
    if (a & A_SUBDIR)
        return (attr & DDL_DIRECTORY) && lstrcmp(f->name, ".");
    if (attr & DDL_EXCLUSIVE)
        return (a & attr & DDL_FILES) != 0;
    return !(a & (DDL_HIDDEN | DDL_SYSTEM)) || (a & attr & (DDL_HIDDEN | DDL_SYSTEM));
}

/** @brief Adds a string to the list. @return its index, an LB_ error below 0 */
static LRESULT add(HWND lb, const char *s)
{
    return send_message(lb, LB_ADDSTRING, 0, (LPARAM)(LPCSTR)s);
}

/**
 * @brief LB_DIR.
 * @param lb   the list box
 * @param attr DDL_ flags
 * @param spec the file specification; NULL or empty for all files
 * @return the index of the last item added; an LB_ error, LB_ERR also if none
 *         was
 */
LRESULT lb_dir(HWND lb, UINT attr, LPCSTR spec)
{
    WORD dosattr = (attr & DDL_FILES) | ((attr & DDL_DIRECTORY) ? A_SUBDIR : 0);
    BOOL more;
    LRESULT last = LB_ERR, r;
    char item[ITEM_SIZE];
    void __far *olddta;
    FINDBUF fb;
    BYTE d;
    if (!spec || !*spec)
        spec = "*.*";
    olddta = dos_getdta();
    dos_setdta((void __far *)&fb);
    for (more = !dos_findfirst(spec, dosattr); more; more = !dos_findnext()) {
        if (!wanted(&fb, attr))
            continue;
        wsprintf(item, fb.attr & A_SUBDIR ? "[%s]" : "%s", (LPCSTR)fb.name);
        AnsiLower(item);                /* observed (US42): in lower case */
        last = add(lb, item);
        if (last < 0)
            break;
    }
    dos_setdta(olddta);
    for (d = 0; (attr & DDL_DRIVES) && d < 26; d++)
        if (drive_exists(d)) {
            wsprintf(item, "[-%c-]", 'a' + d);
            r = add(lb, item);
            if (r < 0)
                break;
            last = r;
        }
    return last;
}

/** @brief Makes a directory current. @param dir the path, "" for where we are
 *         @return FALSE if it is not there */
static BOOL to_dir(const char *dir)
{
    return !*dir || !dos_chdir(dir);
}

/** @brief The part of a path after its drive. */
static char *after_drive(char *path)
{
    return path[0] && path[1] == ':' ? path + 2 : path;
}

/**
 * @brief Changes to the path part of a file specification.
 *
 * As on 3.1 (US66): without a wildcard the whole text must name a folder, and
 * when the folder is not there the text is the program's own still. Programs
 * try what was typed as a folder first, and open it as a file when that fails
 * (GitHub issue 7: Procyon).
 * @param spec it; keeps the file part, "*.*" for a directory named without
 *             one; as it was if FALSE is returned
 * @return FALSE if the path is not there; the drive is then as it was
 */
static BOOL go_to(LPSTR spec)
{
    char path[PATH_SIZE], *dir, *p, *cut = NULL;
    LPCSTR file = "*.*";
    BYTE cur = dos_getdrive();
    if (lstrlen(spec) >= (int)sizeof path)
        return FALSE;
    if (!*spec)
        return TRUE;
    lstrcpy(path, spec);
    dir = after_drive(path);
    if (has_wildcard(path)) {
        for (p = path; *p; p++)
            if (*p == '\\' || *p == ':')
                cut = p;
        if (!cut)
            return TRUE;
        file = spec + (int)(cut + 1 - path);
    }
    if (!to_drive(path))
        return FALSE;
    if (cut) {
        if (cut == dir || *cut == ':')  /* \file, X:\file: the root; X:file */
            cut++;
        *cut = 0;
    }
    if (!to_dir(dir)) {
        dos_setdrive(cur);
        return FALSE;
    }
    /* (the file part lies in the text itself, further on) */
    while ((*spec++ = *file++) != 0)
        ;
    return TRUE;
}

/** @brief Shows the current directory, in lower case, in an item. */
static void show_path(HWND dlg, int id)
{
    char cwd[80];
    wsprintf(cwd, "%c:\\", 'A' + dos_getdrive());
    if (dos_getcwd(0, cwd + 3) != 0)
        cwd[3] = 0;
    lower(cwd);
    SetDlgItemText(dlg, id, cwd);
}

/**
 * @brief DlgDirList's and DlgDirListComboBox's work.
 * @param spec     the path; keeps its file part. NULL for all files here
 * @param idList   the list or combo box, 0 for none
 * @param idStatic the item for the current directory, 0 for none
 * @param attr     DDL_ flags
 * @param combo    TRUE for a combo box
 * @return FALSE if the path is not there, or for no dialog (US50) or list
 */
static int dir_list(HWND dlg, LPSTR spec, int idList, int idStatic, UINT attr, BOOL combo)
{
    char all[4];
    HWND lb;
    UINT more;
    if (!IsWindow(dlg))
        return FALSE;
    if (!spec)
        spec = lstrcpy(all, "*.*");
    if (!go_to(spec))
        return FALSE;
    if (idList) {
        lb = GetDlgItem(dlg, idList);
        if (!lb)
            return FALSE;
        /* the files the specification names, then every folder and the
           drives (US66); with DDL_DRIVES alone no files */
        attr &= ~DDL_POSTMSGS;
        if (attr == DDL_DRIVES)
            attr |= DDL_EXCLUSIVE;
        more = attr & (DDL_DIRECTORY | DDL_DRIVES);
        send_message(lb, combo ? CB_RESETCONTENT : LB_RESETCONTENT, 0, 0);
        send_message(lb, combo ? CB_DIR : LB_DIR, attr & ~more, (LPARAM)spec);
        if (more)
            send_message(lb, combo ? CB_DIR : LB_DIR, more | DDL_EXCLUSIVE, (LPARAM)(LPCSTR)"*.*");
    }
    if (idStatic)
        show_path(dlg, idStatic);
    return TRUE;
}

/** @brief USER.100 (dir_list says how). */
int WINAPI DlgDirList(HWND dlg, LPSTR spec, int idList, int idStatic, UINT attr)
{
    return dir_list(dlg, spec, idList, idStatic, attr, FALSE);
}

/** @brief USER.195. */
int WINAPI DlgDirListComboBox(HWND dlg, LPSTR spec, int idList, int idStatic, UINT attr)
{
    return dir_list(dlg, spec, idList, idStatic, attr, TRUE);
}

/**
 * @brief The DlgDirSelect functions' work: the selected item.
 * @param buf    receives it: a directory as "name\", a drive as "x:"
 * @param n      buf's size
 * @param idList the list or combo box
 * @param combo  TRUE for a combo box
 * @return TRUE for a directory or drive, FALSE for a file or none
 */
static BOOL dir_select(HWND dlg, LPSTR buf, int n, int idList, BOOL combo)
{
    HWND lb = GetDlgItem(dlg, idList);
    char item[ITEM_SIZE];
    LRESULT i;
    int len;
    if (!lb || n <= 0 || GP_BADP(buf))
        return FALSE;
    i = send_message(lb, combo ? CB_GETCURSEL : LB_GETCURSEL, 0, 0);
    if (i < 0 || send_message(lb, combo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN, (WPARAM)i, 0) >=
                 (LRESULT)sizeof item)
        return FALSE;
    send_message(lb, combo ? CB_GETLBTEXT : LB_GETTEXT, (WPARAM)i, (LPARAM)(LPSTR)item);
    len = lstrlen(item);
    if (len < 2 || item[0] != '[' || item[len - 1] != ']') {
        lstrcpyn(buf, item, n);
        return FALSE;
    }
    if (len >= 5 && item[1] == '-')
        lstrcpy(item + 3, ":");         /* [-x-] */
    else
        item[len - 1] = '\\';
    lstrcpyn(buf, item + (len >= 5 && item[1] == '-' ? 2 : 1), n);
    return TRUE;
}

/** @brief USER.99 (dir_select says how). */
BOOL WINAPI DlgDirSelect(HWND dlg, LPSTR buf, int idList)
{
    return dir_select(dlg, buf, PATH_SIZE, idList, FALSE);
}

/** @brief USER.422. */
BOOL WINAPI DlgDirSelectEx(HWND dlg, LPSTR buf, int n, int idList)
{
    return dir_select(dlg, buf, n, idList, FALSE);
}

/** @brief USER.194. */
BOOL WINAPI DlgDirSelectComboBox(HWND dlg, LPSTR buf, int idList)
{
    return dir_select(dlg, buf, PATH_SIZE, idList, TRUE);
}

/** @brief USER.423. */
BOOL WINAPI DlgDirSelectComboBoxEx(HWND dlg, LPSTR buf, int n, int idList)
{
    return dir_select(dlg, buf, n, idList, TRUE);
}
