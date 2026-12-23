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
    case 1: r = 0x030A; break;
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
WORD NAPI N_BrowseDialog(HWND a, WORD b, LPSTR c) { (void)a; (void)b; (void)c; out("BrowseDialog"); return 0x0C; }
WORD NAPI N_GetUser(LPSTR a, LPINT b) { (void)a; (void)b; out("GetUser"); return 1; }

WORD NAPI N_AddConnection(LPSTR name, LPSTR pw, LPSTR local)
{
    (void)pw;
    out("AddConnection %s %s", local, name);
    return 0;
}

WORD NAPI N_CancelConnection(LPSTR name, BOOL force)
{
    out("CancelConnection %s %d", name, force);
    return 0;
}

WORD NAPI N_GetError(LPINT a) { *a = 0; return 0; }
WORD NAPI N_GetErrorText(WORD a, LPSTR b, LPINT c) { (void)a; (void)b; (void)c; return 1; }
WORD NAPI N_Enable(void) { out("Enable"); return 1; }
WORD NAPI N_Disable(void) { out("Disable"); return 1; }

WORD NAPI N_RestoreConnection(HWND w, LPSTR dev)
{
    int d;
    if (HIWORD(dev) == 0) {
        out("RestoreConnection %u", LOWORD(dev));
        return 0;
    }
    out("RestoreConnection %s window %d", dev, w != 0);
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
    out("ConnectDialog type %u window %d", type, w != 0);
    load();
    GetPrivateProfileString(sec, "ConnectDrive", "Z", t, sizeof t, ini);
    last = (t[0] | 0x20) - 'a';
    GetPrivateProfileString(sec, "ConnectName", "\\\\FAKE\\DISK", conn[last], sizeof conn[0], ini);
    return 0;
}

WORD NAPI N_DisconnectDialog(HWND w, WORD type)
{
    out("DisconnectDialog type %u window %d", type, w != 0);
    if (last >= 0)
        conn[last][0] = 0;
    return 0;
}

WORD NAPI N_ConnectionDialog(HWND w, WORD type)
{
    out("ConnectionDialog type %u window %d", type, w != 0);
    return 0;
}

WORD NAPI N_ViewQueueDialog(HWND a, LPSTR b) { (void)a; (void)b; return 1; }

WORD NAPI N_PropertyDialog(HWND w, WORD i, WORD sel, LPSTR names, WORD type)
{
    out("PropertyDialog button %u sel %u type %u window %d \"%s\"", i, sel, type, w != 0, names);
    return 0;
}

WORD NAPI N_GetDirectoryType(LPSTR path, LPINT type)
{
    *type = find(path) >= 0;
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
    if (i < 0) {
        name[0] = 0;
        return 0x30;
    }
    for (s = p = shared[i]; *p; p++)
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
