/**
 * @file copy.c
 * @brief Files from a disk (or a directory): found, compressed or not,
 *        copied by VER.DLL's VerInstallFile, the disk asked for when it is
 *        not there, the user asked before a newer file is replaced.
 */
#include <windows.h>
#include <ver.h>
#include "winsetup.h"

/** what the disk box is about */
typedef struct { const char *disk, *file; char *dir; } ASK;

/** @brief "Insert the following disk": the directory to take files from. */
BOOL CALLBACK _export DiskDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static ASK *a;
    char t[300];
    if (m == WM_INITDIALOG) {
        a = (ASK *)LOWORD(lp);
        center(h);
        wsprintf(t, "Setup needs the file %s, on the following disk:\n\n%s", (LPSTR)a->file, (LPSTR)a->disk);
        SetDlgItemText(h, IDC_TEXT, t);
        SetDlgItemText(h, IDC_PATH, a->dir);
        SendDlgItemMessage(h, IDC_PATH, EM_LIMITTEXT, 120, 0);
        return TRUE;
    }
    if (m == WM_COMMAND && wp == IDOK) { GetDlgItemText(h, IDC_PATH, a->dir, 130); EndDialog(h, IDOK); return TRUE; }
    if (m == WM_COMMAND && wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    return FALSE;
}

/** @brief A newer file is there: keep it? */
BOOL CALLBACK _export ConflictDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_INITDIALOG) { center(h); SetDlgItemText(h, IDC_TEXT, (LPSTR)(char *)LOWORD(lp)); return TRUE; }
    if (m == WM_COMMAND && (wp == IDYES || wp == IDNO || wp == IDCANCEL)) { EndDialog(h, wp); return TRUE; }
    return FALSE;
}

/** @brief Ask where a disk is. @param i gets the directory @param disk its number in [disks]
 *  @param file the file wanted @return FALSE: given up */
BOOL ask_disk(HWND h, INF *i, const char *disk, const char *file)
{
    char l[200], name[100];
    ASK a;
    int n;
    name[0] = 0;
    if (inf_find(i, "disks", disk, l, sizeof l) || inf_find(i, "oemdisks", disk, l, sizeof l)) inf_field(l, 1, name, sizeof name);
    if (!name[0]) lstrcpy(name, "The disk with the driver's files");
    a.disk = name; a.file = file; a.dir = i->dir;
    if (!i->dir[0]) lstrcpy(i->dir, "A:\\");
    if (run_dialog(h, DLG_DISK, (FARPROC)DiskDlg, (LPARAM)(LPVOID)&a) != IDOK) return FALSE;
    n = lstrlen(i->dir);
    if (n && i->dir[n - 1] != '\\' && i->dir[n - 1] != ':') lstrcat(i->dir, "\\");
    return TRUE;
}

/** @brief The version block's file version. @param path the file @param v the two words @return FALSE: none */
static BOOL version(const char *path, DWORD *v)
{
    DWORD d;
    UINT n;
    DWORD size = GetFileVersionInfoSize(path, &d);
    HGLOBAL g;
    VS_FIXEDFILEINFO FAR *f;
    BOOL ok = FALSE;
    if (!size || (g = GlobalAlloc(GMEM_MOVEABLE, size)) == 0) return FALSE;
    if (GetFileVersionInfo(path, d, size, GlobalLock(g)) && VerQueryValue(GlobalLock(g), "\\", (VOID FAR * FAR *)&f, &n) && n) {
        v[0] = f->dwFileVersionMS; v[1] = f->dwFileVersionLS;
        ok = TRUE;
    }
    GlobalUnlock(g); GlobalUnlock(g);
    GlobalFree(g);
    return ok;
}

/**
 * @brief Copy one file.
 * @param h the window @param i the .INF it is named in, with its directory
 *          (w16's: a file that is there is not copied again)
 * @param spec "disk:name", or a name alone; a name with '*' is one of
 *             w16's built in: nothing to do
 * @param dest the directory
 * @return FALSE: not copied, and the user knows why
 */
BOOL install_file(HWND h, INF *i, const char *spec, const char *dest)
{
    char disk[4], src[180], dst[180], tmp[180], file[20], try_[180];
    const char *name = spec;
    DWORD r, a[2], b[2];
    UINT n, flags = 0;
    int k;
    disk[0] = 0;
    if (spec[0] && spec[1] == ':') { disk[0] = spec[0]; disk[1] = 0; name = spec + 2; }
    if (!*name || *name == '*') return TRUE;
    lstrcpyn(file, name, 13);
    join(dst, dest, file);
    if (i == &setup_inf && exists(dst)) return TRUE;    /* (w16's own is there) */
    for (;;) {                          /* as it is, or compressed: NAME.EX_ */
        join(src, i->dir, file);
        if (i->dir[0] && exists(src)) break;
        lstrcpy(try_, src);
        for (k = lstrlen(try_); k && try_[k - 1] != '.' && try_[k - 1] != '\\'; k--) ;
        if (k && try_[k - 1] == '.') try_[lstrlen(try_) - (lstrlen(try_ + k) >= 3)] = 0, lstrcat(try_, "_");
        else lstrcat(try_, "._");
        if (i->dir[0] && exists(try_)) break;
        if (!ask_disk(h, i, disk, file)) return FALSE;
    }
    if (!lstrcmpi(src, dst)) return TRUE;
    for (k = lstrlen(src); k && src[k - 1] != '\\' && src[k - 1] != ':'; k--) ;
    lstrcpy(try_, exists(src) ? src + k : try_ + k);
    status(file);
    for (;;) {
        n = sizeof tmp;
        tmp[0] = 0;
        r = VerInstallFile(flags, try_, file, i->dir, dest, dest, tmp, &n);
        if (!r) return TRUE;
        if (!(r & (VIF_MISMATCH | VIF_SRCOLD | VIF_DIFFLANG | VIF_DIFFCODEPG | VIF_DIFFTYPE)) || (flags & VIFF_FORCEINSTALL)) break;
        {
            char t[400];
            wsprintf(t, "%s is on your computer already", (LPSTR)dst);
            if (version(dst, a)) wsprintf(t + lstrlen(t), ", version %u.%u.%u.%u", HIWORD(a[0]), LOWORD(a[0]), HIWORD(a[1]), LOWORD(a[1]));
            if (version(src, b)) wsprintf(t + lstrlen(t), ". The one Setup would copy is version %u.%u.%u.%u", HIWORD(b[0]), LOWORD(b[0]), HIWORD(b[1]), LOWORD(b[1]));
            lstrcat(t, ".\n\nDo you want to keep the file you have?");
            k = run_dialog(h, DLG_CONFLICT, (FARPROC)ConflictDlg, (LPARAM)(LPVOID)t);
        }
        if ((r & VIF_TEMPFILE) && tmp[0]) { OFSTRUCT of; char p[180]; join(p, dest, tmp); OpenFile(p, &of, OF_DELETE); }
        if (k == IDCANCEL) return FALSE;
        if (k == IDYES) return TRUE;
        flags = VIFF_FORCEINSTALL;
    }
    say(h, MB_ICONEXCLAMATION, r & VIF_FILEINUSE ? "Setup cannot replace %s while it is in use." :
        r & (VIF_OUTOFSPACE | VIF_CANNOTCREATE | VIF_CANNOTRENAME | VIF_CANNOTDELETE | VIF_WRITEPROT | VIF_ACCESSVIOLATION) ?
        "Setup cannot write %s. The disk may be full or protected." : "Setup cannot read the file for %s.", (LPSTR)dst);
    return FALSE;
}
