/**
 * @file fnet.c
 * @brief FNET.DRV, a stand-in network driver ([boot] network.drv=) for
 * File Manager's tests: no network, no boxes, but every call of a WNet*
 * function logged with what it was given, in C:\FNET.LOG, so that
 * Microsoft's File Manager and w16's can be compared in DOSBox
 * (tests/wfobs.sh, "; fnet:").
 *
 * The interface is the 3.1 DDK's (ordinals 1 to 32) with Windows for
 * Workgroups' additions at 140 to 148, whose arguments were measured on
 * WFWNET.DRV (obs WN4). What it claims, C:\FNET.INI [FNET]:
 *   Dialog, Admin, Connection   the capabilities 8, 9, 6 (default 36Fh, 3, 7Fh)
 *   X:=NAME                     drive X: is connected to NAME; "-NAME":
 *                               remembered, not connected (0036h)
 * Sharing works on paper: Share As shares the directory it is given as
 * its last component, Stop Sharing the same directory ends that. Connect
 * makes the drive ConnectDrive= (Z:) one of NAME ConnectName=.
 * Notify=N: WNetDirectoryNotify's answer. Button=TEXT: Properties'.
 *   Version=N                   the version it says (default 0A03h: with
 *                               less than 030Dh USER leaves ordinals 23 on
 *                               alone; the FN1 of 2026-12-23 had 030Ah)
 *   ConnectAnswer=, DisconnectAnswer=, ConnectionAnswer=, RestoreAnswer=,
 *   BrowseAnswer=, AddAnswer=, CancelAnswer=   what these return (0); a
 *                               refused one changes nothing
 *   Browse=NAME                 WNetBrowseDialog's choice (none: cancelled)
 *   Password=TEXT               WNetAddConnection wants it (else 6)
 *   OpenFiles=1                 WNetCancelConnection without force: 31h
 *   ErrorText=TEXT              what WNetGetErrorText gives
 *   SharedType=N                WNetGetDirectoryType of a shared directory (2)
 *   C:\\DIR=N                    and of that one (shared then)
 *   LongDrive=X                 the long file name functions (100 to 113)
 *                               work on drive X:, a DOS drive of 8.3 names
 *                               (C:\\FNETLONG.INI [long] SHORT=long name says
 *                               what they stand for); a small tree is made
 *                               there when Windows starts. Admin= needs 4
 *   LogConnections=1            WNetGetConnection logged too
 */
#include <windows.h>

#define NAPI __loadds FAR PASCAL

static char ini[] = "C:\\FNET.INI", sec[] = "FNET";
static char shared[8][80];              /* the shared directories */
static char conn[26][80];               /* the drives' names */
static BOOL loaded;
static int last = -1;

/** @brief A line in the log. */
static void out(LPCSTR f, ...)
{
    char t[400];
    HFILE h = _lopen("C:\\FNET.LOG", OF_WRITE | OF_SHARE_DENY_NONE);
    int n;
    if (h == HFILE_ERROR)
        h = _lcreat("C:\\FNET.LOG", 0);
    if (h == HFILE_ERROR)
        return;
    _llseek(h, 0, 2);
    n = wvsprintf(t, f, (LPSTR)((LPSTR FAR *)&f + 1));
    t[n] = '\r';
    t[n + 1] = '\n';
    _lwrite(h, t, n + 2);
    _lclose(h);
}

static void load(void)
{
    char k[4];
    int i;
    if (loaded)
        return;
    loaded = TRUE;
    for (i = 0; i < 26; i++) {
        k[0] = (char)('A' + i);
        k[1] = ':';
        k[2] = 0;
        GetPrivateProfileString(sec, k, "", conn[i], sizeof conn[i], ini);
    }
}

static WORD setting(LPCSTR key, WORD def)
{
    return GetPrivateProfileInt(sec, key, def, ini);
}

static int find(LPCSTR path)
{
    int i;
    for (i = 0; i < 8; i++)
        if (!lstrcmpi(shared[i], path))
            return i;
    return -1;
}

WORD NAPI N_OpenJob(LPSTR a, LPSTR b, WORD c, LPINT d) { (void)a; (void)b; (void)c; (void)d; return 1; }
WORD NAPI N_CloseJob(WORD a, LPINT b, LPSTR c) { (void)a; (void)b; (void)c; return 1; }
WORD NAPI N_AbortJob(LPSTR a, WORD b) { (void)a; (void)b; return 1; }
WORD NAPI N_HoldJob(LPSTR a, WORD b) { (void)a; (void)b; return 1; }
WORD NAPI N_ReleaseJob(LPSTR a, WORD b) { (void)a; (void)b; return 1; }
WORD NAPI N_CancelJob(LPSTR a, WORD b) { (void)a; (void)b; return 1; }
WORD NAPI N_SetJobCopies(LPSTR a, WORD b, WORD c) { (void)a; (void)b; (void)c; return 1; }
WORD NAPI N_WatchQueue(HWND a, LPSTR b, LPSTR c, WORD d) { (void)a; (void)b; (void)c; (void)d; return 1; }
WORD NAPI N_UnwatchQueue(LPSTR a) { (void)a; return 1; }
WORD NAPI N_LockQueueData(LPSTR a, LPSTR b, LPVOID c) { (void)a; (void)b; (void)c; return 1; }
WORD NAPI N_UnlockQueueData(LPSTR a) { (void)a; return 1; }

WORD NAPI N_GetConnection(LPSTR local, LPSTR remote, WORD FAR *n)
{
    int d = (local[0] | 0x20) - 'a';
    LPSTR s;
    load();
    if (setting("LogConnections", 0))
        out("GetConnection %s size %u", local, *n);
    if (d < 0 || d >= 26 || local[1] != ':' || !conn[d][0])
        return 0x30;                    /* WN_NOT_CONNECTED */
    s = conn[d];
    if (*s == '-')
        s++;
    if (lstrlen(s) >= (int)*n)
        return 3;                       /* WN_MORE_DATA */
    lstrcpy(remote, s);
    *n = lstrlen(s) + 1;
    return conn[d][0] == '-' ? 0x36 : 0;        /* WN_CONNECTION_CLOSED */
}

static HINSTANCE inst;

WORD NAPI N_GetCaps(WORD i)
{
    WORD r = 0;
    switch (i) {
    case 1: r = setting("Version", 0x0A03); break;
    case 2: r = 0x8000; break;          /* (WfW: a multiple network) */
    case 3: r = 0x0310; break;
    case 4: r = 1; break;
    case 6: r = setting("Connection", 0x7F); break;
    case 8: r = setting("Dialog", 0x36F); break;
    case 9: r = setting("Admin", 3); break;
    case 10: r = 3; break;
    case 0xFFFF: r = (WORD)inst; break;
    }
    out("GetCaps %04X -> %04X", i, r);
    return r;
}

WORD NAPI N_DeviceMode(HWND a) { (void)a; return 1; }
WORD NAPI N_BrowseDialog(HWND w, WORD type, LPSTR path)
{
    char t[80];
    GetPrivateProfileString(sec, "Browse", "", t, sizeof t, ini);
    out("BrowseDialog type %u window %d", type, w != 0);
    if (setting("BrowseAnswer", 0))
        return setting("BrowseAnswer", 0);
    if (!t[0])
        return 0x0C;                    /* WN_CANCEL */
    lstrcpy(path, t);
    return 0;
}
WORD NAPI N_GetUser(LPSTR a, LPINT b) { (void)a; (void)b; out("GetUser"); return 1; }

WORD NAPI N_AddConnection(LPSTR name, LPSTR pw, LPSTR local)
{
    char t[32];
    WORD r = setting("AddAnswer", 0);
    int d = local ? (local[0] | 0x20) - 'a' : -1;
    load();
    GetPrivateProfileString(sec, "Password", "", t, sizeof t, ini);
    if (!r && lstrcmp(pw ? pw : "", t))
        r = 6;                          /* WN_BAD_PASSWORD */
    out("AddConnection \"%s\" \"%s\" password %s\"%s\" -> %u", local, name, (LPSTR)(pw ? "" : "NULL "),
        pw ? pw : (LPSTR)"", r);
    if (!r && d >= 0 && d < 26 && local[1] == ':')
        lstrcpy(conn[d], name);
    return r;
}

WORD NAPI N_CancelConnection(LPSTR name, BOOL force)
{
    WORD r = setting("CancelAnswer", 0);
    int d = (name[0] | 0x20) - 'a';
    load();
    if (!r && !force && setting("OpenFiles", 0))
        r = 0x31;                       /* WN_OPEN_FILES */
    out("CancelConnection \"%s\" force %d -> %u", name, force, r);
    if (!r && d >= 0 && d < 26 && name[1] == ':')
        conn[d][0] = 0;
    return r;
}

WORD NAPI N_GetError(LPINT a)
{
    char t[80];
    GetPrivateProfileString(sec, "ErrorText", "", t, sizeof t, ini);
    out("GetError");
    *a = 0x1234;
    return t[0] ? 0 : 1;
}

WORD NAPI N_GetErrorText(WORD e, LPSTR b, LPINT n)
{
    out("GetErrorText %04X size %d", e, *n);
    GetPrivateProfileString(sec, "ErrorText", "", b, *n, ini);
    *n = lstrlen(b) + 1;
    return b[0] ? 0 : 1;
}

static void long_tree(void);

WORD NAPI N_Enable(void)
{
    static BOOL made;
    out("Enable");
    if (!made)
        long_tree();
    made = TRUE;
    return 1;
}
WORD NAPI N_Disable(void) { out("Disable"); return 1; }

WORD NAPI N_RestoreConnection(HWND w, LPSTR dev)
{
    int d;
    WORD r = setting("RestoreAnswer", 0);
    if (HIWORD(dev) == 0) {
        out("RestoreConnection %u window %d", LOWORD(dev), w != 0);
        return 0;
    }
    out("RestoreConnection %s window %d -> %u", dev, w != 0, r);
    if (r)
        return r;
    load();
    d = (dev[0] | 0x20) - 'a';
    if (d >= 0 && d < 26 && conn[d][0] == '-')
        lstrcpy(conn[d], conn[d] + 1);
    return 0;
}

WORD NAPI N_WriteJob(HANDLE a, LPSTR b, LPINT c) { (void)a; (void)b; (void)c; return 1; }

WORD NAPI N_ConnectDialog(HWND w, WORD type)
{
    char t[8];
    WORD r = setting("ConnectAnswer", 0);
    out("ConnectDialog type %u window %d -> %u", type, w != 0, r);
    load();
    if (r)
        return r;
    GetPrivateProfileString(sec, "ConnectDrive", "Z", t, sizeof t, ini);
    last = (t[0] | 0x20) - 'a';
    GetPrivateProfileString(sec, "ConnectName", "\\\\FAKE\\DISK", conn[last], sizeof conn[0], ini);
    return 0;
}

WORD NAPI N_DisconnectDialog(HWND w, WORD type)
{
    WORD r = setting("DisconnectAnswer", 0);
    out("DisconnectDialog type %u window %d -> %u", type, w != 0, r);
    if (r)
        return r;
    if (last >= 0)
        conn[last][0] = 0;
    return 0;
}

WORD NAPI N_ConnectionDialog(HWND w, WORD type)
{
    WORD r = setting("ConnectionAnswer", 0);
    out("ConnectionDialog type %u window %d -> %u", type, w != 0, r);
    return r;
}

WORD NAPI N_ViewQueueDialog(HWND a, LPSTR b) { (void)a; (void)b; return 1; }

WORD NAPI N_PropertyDialog(HWND w, WORD i, WORD sel, LPSTR names, WORD type)
{
    out("PropertyDialog button %u sel %u type %u window %d \"%s\"", i, sel, type, w != 0, names);
    return 0;
}

WORD NAPI N_GetDirectoryType(LPSTR path, LPINT type)
{
    *type = GetPrivateProfileInt(sec, path, find(path) >= 0 ? setting("SharedType", 2) : 0, ini);
    /* (asked very often: the log has them only when it wants them) */
    if (setting("LogTypes", 0))
        out("GetDirectoryType %s", path);
    return 0;
}

WORD NAPI N_DirectoryNotify(HWND w, LPSTR path, WORD op)
{
    out("DirectoryNotify %u window %d %s", op, w != 0, path);
    return setting("Notify", 0);
}

WORD NAPI N_GetPropertyText(WORD i, WORD sel, LPSTR names, LPSTR name, WORD n, WORD type)
{
    out("GetPropertyText button %u sel %u type %u size %u \"%s\"", i, sel, type, n, names);
    name[0] = 0;
    if (i == 0)
        GetPrivateProfileString(sec, "Button", "", name, n, ini);
    return 0;
}

/* ---- Windows for Workgroups' ---- */

WORD NAPI N_SharesDialog(HWND w, WORD type)
{
    out("SharesDialog type %u window %d", type, w != 0);
    return 0;
}

WORD NAPI N_ShareAsDialog(HWND w, WORD type, LPSTR path)
{
    int i;
    out("ShareAsDialog type %u window %d \"%s\"", type, w != 0, path);
    if (find(path) < 0)
        for (i = 0; i < 8; i++)
            if (!shared[i][0]) {
                lstrcpy(shared[i], path);
                break;
            }
    return 0;
}

WORD NAPI N_StopShareDialog(HWND w, WORD type, LPSTR path)
{
    int i = find(path);
    out("StopShareDialog type %u window %d \"%s\"", type, w != 0, path);
    if (i >= 0)
        shared[i][0] = 0;
    return 0;
}

WORD NAPI N_SetDefaultDrive(WORD d)
{
    out("SetDefaultDrive %u", d);
    return 0;
}

WORD NAPI N_GetShareCount(WORD type)
{
    int i, n = 0;
    for (i = 0; i < 8; i++)
        n += shared[i][0] != 0;
    if (setting("LogTypes", 0))
        out("GetShareCount type %u", type);
    return n;
}

WORD NAPI N_GetShareName(LPSTR path, LPSTR name, WORD n)
{
    int i = find(path);
    LPSTR s, p;
    if (setting("LogTypes", 0))
        out("GetShareName \"%s\" size %u", path, n);
    if (i < 0 && !GetPrivateProfileInt(sec, path, 0, ini)) {
        name[0] = 0;
        return 0x30;
    }
    for (s = p = i < 0 ? path : shared[i]; *p; p++)
        if (*p == '\\')
            s = p + 1;
    wsprintf(name, "\\\\FAKE\\%s", s);
    return 0;
}

WORD NAPI N_GetLastConnection(WORD type, WORD FAR *drive)
{
    out("GetLastConnection type %u", type);
    if (last < 0)
        return 0x30;
    *drive = last;
    return 0;
}

/* ---- long file names (DDK: LFNFindFirst...): a volume whose names are kept
   in C:\FNETLONG.INI beside the 8.3 ones DOS has ---- */

static char lini[] = "C:\\FNETLONG.INI", lsec[] = "long";
#define LONGNAME    260
#define SHORTPATH   144

#pragma pack(1)
/** @brief DOS's find buffer. */
typedef struct {
    BYTE  dos[21], attr;
    WORD  time, date;
    DWORD size;
    char  name[13];
} DTA;
/** @brief FILEFINDBUF2, one entry. */
typedef struct {
    WORD  cdate, ctime, adate, atime, wdate, wtime;
    DWORD size, alloc;
    WORD  attr;
    DWORD list;
    BYTE  len;
    char  name[LONGNAME];
} FIND2;
#pragma pack()

/** @brief A DOS function on DS:DX. @return 0 or its error */
WORD dos1(WORD ax, WORD cx, LPVOID p);
#pragma aux dos1 = "push ds" "push es" "pop ds" "int 21h" "pop ds" "jc err" "xor ax, ax" "err:" \
    parm [ax] [cx] [es dx] value [ax] modify [ax bx cx dx si di];
/** @brief The same, giving CX (4300h's attributes); FFFFh: an error. */
WORD dosattr(LPVOID p);
#pragma aux dosattr = "push ds" "push es" "pop ds" "mov ax, 4300h" "int 21h" "pop ds" "jnc ok" "mov cx, 0FFFFh" "ok:" \
    parm [es dx] value [cx] modify [ax bx cx dx si di];
/** @brief DOS's rename. */
WORD dosmove(LPSTR to, LPSTR from);
#pragma aux dosmove = "push ds" "mov ds, cx" "mov ah, 56h" "int 21h" "pop ds" "jc err" "xor ax, ax" "err:" \
    parm [es di] [cx dx] value [ax] modify [ax bx cx dx si di];

/** @brief DOS's find buffer: where it was, and set: the program's stays
 *  its own (Microsoft's File Manager sets it once only). */
LPVOID getdta(void);
#pragma aux getdta = "mov ah, 2Fh" "int 21h" value [es bx] modify [ax];

static DTA found[4];
static BOOL busy[4];

/** @brief The drive that has long names, 'A'..., or 0. */
static char long_drive(void)
{
    char t[4];
    GetPrivateProfileString(sec, "LongDrive", "", t, sizeof t, ini);
    return (char)(t[0] & ~0x20);
}

/** @brief One component's 8.3 name: from FNETLONG.INI, itself when it is
 *  one, or a new one. @param make a new name may be made up */
static void to_short(LPSTR name, LPSTR out, BOOL make)
{
    static char keys[1024];
    char t[LONGNAME];
    LPSTR k;
    int n = 0, dot = -1, i;
    BOOL dosname = TRUE;
    GetPrivateProfileString(lsec, NULL, "", keys, sizeof keys, lini);
    for (k = keys; *k; k += lstrlen(k) + 1, n++) {
        GetPrivateProfileString(lsec, k, "", t, sizeof t, lini);
        if (!lstrcmpi(t, name)) {
            lstrcpy(out, k);
            return;
        }
    }
    for (i = 0; name[i]; i++) {
        if (name[i] == '.' && dot < 0)
            dot = i;
        else if (name[i] == '.' || name[i] == ' ' || (name[i] >= 'a' && name[i] <= 'z'))
            dosname = FALSE;
    }
    if (dot < 0 ? i > 8 : dot > 8 || i - dot > 4)
        dosname = FALSE;
    if (dosname || !make) {
        lstrcpyn(out, name, 13);
        return;
    }
    wsprintf(out, "NEW%05d.LFN", n);
    WritePrivateProfileString(lsec, out, name, lini);
}

/** @brief A path in DOS's names. */
static void short_path(LPSTR path, LPSTR out, BOOL make)
{
    char part[LONGNAME], sh[16];
    int n;
    *out = 0;
    if ((path[0] & ~0x20) != long_drive()) {
        lstrcpy(out, path);
        return;
    }
    while (*path) {
        for (n = 0; *path && *path != '\\'; path++)
            if (n < LONGNAME - 1)
                part[n++] = *path;
        part[n] = 0;
        if (n > 1 && part[1] == ':')
            lstrcpy(sh, part);
        else
            to_short(part, sh, make && !*path);
        lstrcat(out, sh);
        if (*path) {
            lstrcat(out, "\\");
            path++;
        }
    }
}

/** @brief DOS's findings as a FILEFINDBUF2. */
static void give(DTA FAR *d, FIND2 FAR *f)
{
    f->cdate = f->adate = f->wdate = d->date;
    f->ctime = f->atime = f->wtime = d->time;
    f->size = f->alloc = d->size;
    f->attr = d->attr;
    f->list = 0;
    GetPrivateProfileString(lsec, d->name, d->name, f->name, LONGNAME, lini);
    f->len = (BYTE)lstrlen(f->name);
}

WORD NAPI L_FindFirst(LPSTR spec, WORD attr, LPINT n, LPINT h, WORD size, FIND2 FAR *f)
{
    char t[SHORTPATH];
    WORD r;
    int i;
    LPVOID old;
    short_path(spec, t, FALSE);
    for (i = 0; i < 4 && busy[i]; i++)
        ;
    if (i == 4)
        i = 3;
    old = getdta();
    dos1(0x1A00, 0, &found[i]);
    r = dos1(0x4E00, attr, t);
    dos1(0x1A00, 0, old);
    out("LFNFindFirst \"%s\" attr %u count %d size %u -> %u", spec, attr, *n, size, r);
    if (r)
        return r;
    busy[i] = TRUE;
    *h = i + 1;
    *n = 1;
    give(&found[i], f);
    return 0;
}

WORD NAPI L_FindNext(WORD h, LPINT n, WORD size, FIND2 FAR *f)
{
    WORD r;
    LPVOID old = getdta();
    dos1(0x1A00, 0, &found[(h - 1) & 3]);
    r = dos1(0x4F00, 0, &found[(h - 1) & 3]);
    dos1(0x1A00, 0, old);
    if (setting("LogTypes", 0))
        out("LFNFindNext count %d size %u -> %u", *n, size, r);
    if (r)
        return r;
    *n = 1;
    give(&found[(h - 1) & 3], f);
    return 0;
}

WORD NAPI L_FindClose(WORD h)
{
    out("LFNFindClose");
    busy[(h - 1) & 3] = FALSE;
    return 0;
}

WORD NAPI L_GetAttributes(LPSTR path, LPINT attr)
{
    char t[SHORTPATH];
    WORD a;
    short_path(path, t, FALSE);
    a = dosattr(t);
    out("LFNGetAttributes \"%s\" -> %04X", path, a);
    if (a == 0xFFFF)
        return 2;
    *attr = a;
    return 0;
}

WORD NAPI L_SetAttributes(LPSTR path, WORD attr)
{
    char t[SHORTPATH];
    WORD r;
    short_path(path, t, FALSE);
    r = dos1(0x4301, attr, t);
    out("LFNSetAttributes \"%s\" %04X -> %u", path, attr, r);
    return r;
}

WORD NAPI L_Copy(LPSTR from, LPSTR to, FARPROC abort)
{
    static char buf[2048];
    char a[SHORTPATH], b[SHORTPATH];
    HFILE f, g;
    int n;
    short_path(from, a, FALSE);
    short_path(to, b, TRUE);
    out("LFNCopy \"%s\" \"%s\" callback %d", from, to, abort != NULL);
    f = _lopen(a, OF_READ);
    if (f == HFILE_ERROR)
        return 2;
    g = _lcreat(b, 0);
    if (g == HFILE_ERROR) {
        _lclose(f);
        return 5;
    }
    while ((n = _lread(f, buf, sizeof buf)) > 0)
        _lwrite(g, buf, n);
    _lclose(f);
    _lclose(g);
    return 0;
}

WORD NAPI L_Move(LPSTR from, LPSTR to)
{
    char a[SHORTPATH], b[SHORTPATH];
    WORD r;
    short_path(from, a, FALSE);
    short_path(to, b, TRUE);
    r = dosmove(b, a);
    out("LFNMove \"%s\" \"%s\" -> %u", from, to, r);
    return r;
}

/** @brief A function on one path, logged. */
static WORD onpath(LPCSTR fn, WORD ax, LPSTR path, BOOL make)
{
    char t[SHORTPATH];
    WORD r;
    short_path(path, t, make);
    r = dos1(ax, 0, t);
    out("%s \"%s\" -> %u", (LPSTR)fn, path, r);
    return r;
}

WORD NAPI L_Delete(LPSTR path) { return onpath("LFNDelete", 0x4100, path, FALSE); }
WORD NAPI L_MKDir(LPSTR path) { return onpath("LFNMKDir", 0x3900, path, TRUE); }
WORD NAPI L_RMDir(LPSTR path) { return onpath("LFNRMDir", 0x3A00, path, FALSE); }

WORD NAPI L_GetVolumeLabel(WORD drive, LPSTR label)
{
    out("LFNGetVolumeLabel %u", drive);
    lstrcpy(label, "LONGVOLUME");
    return 0;
}

WORD NAPI L_SetVolumeLabel(WORD drive, LPSTR label)
{
    out("LFNSetVolumeLabel %u \"%s\"", drive, label);
    return 5;
}

/** @brief 0 an 8.3 path, 1 but for its case, 2 a long one. */
static WORD kind(LPCSTR p)
{
    WORD r = 0;
    int base = 0, ext = -1;
    if (p[0] && p[1] == ':')
        p += 2;
    for (;; p++) {
        if (*p == '\\' || !*p) {
            if (base > 8 || ext > 3)
                return 2;
            base = 0;
            ext = -1;
            if (!*p)
                return r;
        } else if (*p == '.' && ext < 0 && p[1] != '.' ) {
            ext = 0;
        } else if (*p == '.' || *p == ' ' || *p == '+' || *p == ',' || *p == ';' || *p == '=' || *p == '[' || *p == ']') {
            if (*p != '.' || (p[1] && p[1] != '\\'))
                return 2;
        } else {
            if (*p >= 'a' && *p <= 'z')
                r = 1;
            if (ext >= 0)
                ext++;
            else
                base++;
        }
    }
}

WORD NAPI L_Parse(LPSTR file, LPSTR mask, LPSTR result)
{
    char t[2 * LONGNAME];
    LPSTR name = t, p;
    WORD r;
    lstrcpy(t, file);
    if (mask && mask[0]) {
        for (p = t; *p; p++)
            if (*p == '\\')
                name = p + 1;
        if (mask[1] == ':')
            lstrcpy(t, mask);
        else if (mask[0] == '\\')
            lstrcpy(t + 2, mask);
        else if (lstrcmp(mask, "*") && lstrcmp(mask, "*.*"))
            lstrcpy(name, mask);
    }
    r = kind(t);
    if (setting("LogTypes", 0) || mask)
        out("LFNParse \"%s\" \"%s\" result %d -> %u", file, (LPSTR)(mask ? mask : "(null)"), result != NULL, r);
    if (result)
        lstrcpy(result, t);
    return r;
}

WORD NAPI L_VolumeType(WORD drive, LPINT type)
{
    *type = drive == (WORD)(long_drive() - '@');
    out("LFNVolumeType %u -> %d", drive, *type);
    return 0;
}

/** @brief A file of the test tree. */
static void put(LPSTR path, LPCSTR text)
{
    char t[SHORTPATH];
    HFILE f;
    short_path(path, t, TRUE);
    f = _lcreat(t, 0);
    _lwrite(f, text, lstrlen(text));
    _lclose(f);
}

/** @brief The volume's first files (LongDrive=). */
static void long_tree(void)
{
    char t[SHORTPATH], p[LONGNAME];
    if (!long_drive())
        return;
    wsprintf(p, "%c:\\A Long Directory", long_drive());
    short_path(p, t, TRUE);
    dos1(0x3900, 0, t);
    lstrcat(p, "\\inner file, long.text");
    put(p, "inner");
    wsprintf(p, "%c:\\First long file name.text", long_drive());
    put(p, "first");
    wsprintf(p, "%c:\\MixedCase.txt", long_drive());
    put(p, "mixed case");
    wsprintf(p, "%c:\\PLAIN.TXT", long_drive());
    put(p, "plain");
}

extern WORD __cdecl lib_inst;                   /* (dllstart.asm) */

int __cdecl __far libmain(void)
{
    inst = (HINSTANCE)lib_inst;
    return 1;
}

int NAPI WEP(int how)
{
    (void)how;
    return 1;
}
