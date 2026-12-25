/**
 * @file lfn.c
 * @brief w16 File Manager: the file functions its commands use, by DOS or,
 * on a network volume with long file names, by the network driver.
 *
 * The driver's functions are the 3.1 DDK's long file name interface: its
 * ordinals 100 to 113, there when WNetGetCaps(WNNC_ADMIN) has
 * WNNC_ADM_LongNames (4). LFNVolumeType says whether a drive has such
 * names; everything on it then goes through the LFN functions, copies to
 * and from it too (LFNCopy). WfW's look only. Seen on Microsoft's File
 * Manager with FNET.DRV, whose "LongDrive=" is such a volume
 * (tests/apps/fnet.c; obs LF1-LF5): a name LFNParse calls long (2) is
 * shown as it is, the others in lower case as DOS's; names with blanks
 * stand in quotes in the boxes.
 *
 * Without such a drive every function here is the DOS one.
 */
#include "winfile.h"

#define LFN_FIRST       100
#define LFN_COUNT       14
enum { L_FINDFIRST, L_FINDNEXT, L_FINDCLOSE, L_GETATTR, L_SETATTR, L_COPY, L_MOVE, L_DELETE, L_MKDIR, L_RMDIR,
       L_GETLABEL, L_SETLABEL, L_PARSE, L_VOLTYPE };

#pragma pack(1)
/** @brief FILEFINDBUF2, one entry of it (DDK). */
typedef struct {
    WORD  cdate, ctime, adate, atime, wdate, wtime;
    DWORD size, alloc;
    WORD  attr;
    DWORD list;
    BYTE  len;
    char  name[PATHLEN];
} FIND2;
#pragma pack()

typedef WORD (WINAPI *PFIRST)(LPCSTR, WORD, int FAR *, int FAR *, WORD, FIND2 FAR *);
typedef WORD (WINAPI *PNEXT)(WORD, int FAR *, WORD, FIND2 FAR *);
typedef WORD (WINAPI *PWORD1)(WORD);
typedef WORD (WINAPI *PGETATTR)(LPCSTR, int FAR *);
typedef WORD (WINAPI *PSETATTR)(LPCSTR, WORD);
typedef WORD (WINAPI *PCOPY)(LPCSTR, LPCSTR, FARPROC);
typedef WORD (WINAPI *PMOVE)(LPCSTR, LPCSTR);
typedef WORD (WINAPI *PPATH)(LPCSTR);
typedef WORD (WINAPI *PGETLABEL)(WORD, LPSTR);
typedef WORD (WINAPI *PPARSE)(LPCSTR, LPCSTR, LPSTR);
typedef WORD (WINAPI *PVOLTYPE)(WORD, int FAR *);

static FARPROC fn[LFN_COUNT];
static BOOL have;                       /* the driver has all of them */
static DWORD asked, is_long;            /* bit n: drive 'A' + n */

/** @brief The driver's long file name functions, at the start.
 *  @param driver its module, or NULL: none */
void lfn_init(HINSTANCE driver)
{
    int i;
    have = driver != NULL;
    for (i = 0; i < LFN_COUNT && have; i++) {
        fn[i] = GetProcAddress(driver, MAKEINTRESOURCE(LFN_FIRST + i));
        if (!fn[i])
            have = FALSE;
    }
}

/** @brief The drives may have changed: each asked again when it is used. */
void lfn_forget(void)
{
    asked = 0;
}

/** @brief Whether a drive (0: A:) has long file names. */
BOOL lfn_drive(int drive)
{
    DWORD bit;
    int type = 0;
    if (!have || drive < 0 || drive > 25)
        return FALSE;
    bit = 1UL << drive;
    if (!(asked & bit)) {
        asked |= bit;
        is_long &= ~bit;
        if (net_drive(drive) && ((PVOLTYPE)fn[L_VOLTYPE])(drive + 1, &type) == 0 && type == 1)
            is_long |= bit;
    }
    return (is_long & bit) != 0;
}

/** @brief Whether a full path is on such a drive. */
BOOL lfn_path(LPCSTR path)
{
    return have && path[0] && path[1] == ':' && lfn_drive((path[0] | 0x20) - 'a');
}

/** @brief Whether a name is one that DOS cannot have (LFNParse says 2). */
BOOL lfn_name(LPCSTR name)
{
    return have && ((PPARSE)fn[L_PARSE])(name, NULL, NULL) == 2;
}

/** @brief The longest path on a file's drive, its end included. */
int fs_maxpath(LPCSTR path)
{
    return lfn_path(path) ? PATHLEN : DOS_PATHMAX;
}

/* ---- finding files: DOS's 4Eh and 4Fh, LFNFindFirst and LFNFindNext one
   entry at a time ---- */

static FIND2 __far found;               /* the last entry: FINDBUF.name points
                                           there until the next call */

static int take(FINDBUF FAR *f)
{
    f->attr = (BYTE)found.attr;
    f->time = found.wtime;
    f->date = found.wdate;
    f->size = found.size;
    f->name = found.name;
    return 0;
}

int fs_findnext(FINDBUF FAR *f)
{
    int n = 1;
    if (!f->h) {
        f->name = f->dosname;
        return dos_findnext(f);
    }
    if (((PNEXT)fn[L_FINDNEXT])(f->h, &n, sizeof found, &found) == 0 && n > 0)
        return take(f);
    fs_findclose(f);
    return -1;
}

/** @brief The first match. @return 0, or not 0: none. What it found is to
 *  be read to the end with fs_findnext, or given up with fs_findclose. */
int fs_findfirst(LPCSTR spec, int attr, FINDBUF FAR *f)
{
    int n = 1, h = 0;
    f->h = 0;
    f->name = f->dosname;
    if (!lfn_path(spec))
        return dos_findfirst(spec, attr, f);
    if (((PFIRST)fn[L_FINDFIRST])(spec, attr, &n, &h, sizeof found, &found) != 0)
        return -1;
    f->h = h;
    return n > 0 ? take(f) : fs_findnext(f);
}

/** @brief A search given up before its end. */
void fs_findclose(FINDBUF FAR *f)
{
    if (f->h)
        ((PWORD1)fn[L_FINDCLOSE])(f->h);
    f->h = 0;
}

/** @brief What a file or directory's entry says. @return 0, or not 0: none */
int fs_stat(LPCSTR path, FINDBUF FAR *f)
{
    int r = fs_findfirst(path, ATTR_HS | ATTR_READONLY | ATTR_ARCHIVE | ATTR_DIR, f);
    if (r == 0)
        fs_findclose(f);
    return r;
}

/** @brief A path as DOS has it, in capitals; with long file names as it is. */
void path_upper(LPSTR path)
{
    if (!lfn_path(path))
        s_upper(path);
}

/* ---- the others: DOS's answers, 0 or not ---- */

int fs_getattr(LPCSTR path)
{
    int a = 0;
    if (!lfn_path(path))
        return dos_getattr(path);
    return ((PGETATTR)fn[L_GETATTR])(path, &a) == 0 ? a : -1;
}

int fs_setattr(LPCSTR path, int attr)
{
    return lfn_path(path) ? ((PSETATTR)fn[L_SETATTR])(path, attr) : dos_setattr(path, attr);
}

int fs_unlink(LPCSTR path)
{
    return lfn_path(path) ? ((PPATH)fn[L_DELETE])(path) : dos_unlink(path);
}

int fs_mkdir(LPCSTR path)
{
    return lfn_path(path) ? ((PPATH)fn[L_MKDIR])(path) : dos_mkdir(path);
}

int fs_rmdir(LPCSTR path)
{
    return lfn_path(path) ? ((PPATH)fn[L_RMDIR])(path) : dos_rmdir(path);
}

/** @brief A file or directory's new name, on the same drive. */
int fs_rename(LPCSTR from, LPCSTR to)
{
    return lfn_path(from) ? ((PMOVE)fn[L_MOVE])(from, to) : dos_rename(from, to);
}

/** @brief What LFNCopy calls now and then: whether to stop. */
BOOL CALLBACK _export LfnAbort(void)
{
    return FALSE;
}

/** @brief A copy to or from a volume with long names, by the driver.
 *  @return 1 made, 0 failed, -1 neither is on such a drive */
int lfn_copy(LPCSTR from, LPCSTR to)
{
    static FARPROC abort;
    if (!lfn_path(from) && !lfn_path(to))
        return -1;
    if (!abort)
        abort = MakeProcInstance((FARPROC)LfnAbort, g_hinst);
    return ((PCOPY)fn[L_COPY])(from, to, abort) == 0;
}

/** @brief The volume label of a drive with long names. @param out 12 or
 *  more characters. @return FALSE: not such a drive */
BOOL lfn_label(int drive, LPSTR out)
{
    if (!lfn_drive(drive))
        return FALSE;
    out[0] = 0;
    ((PGETLABEL)fn[L_GETLABEL])(drive + 1, out);
    return TRUE;
}
