/**
 * @file nett.c
 * @brief NETT.DRV, a network driver without a network, for Print Manager's
 * tests (tests/printmancmp.sh, PN*; ARCHITECTURE.md 15.18).
 *
 * SYSTEM.INI [boot] network.drv=nett.drv loads it. It logs every call to
 * C:\NET.LOG, with what it answered, and answers as C:\NET.INI says, read
 * anew at each call:
 *   [caps]   <index>=<hex>         WNetGetCaps (those of a full driver when
 *            absent; version 0A03h, major low, or 3.1 leaves the dialogs; no
 *            RestoreConnection: USER would call it as Windows starts)
 *   [ret]    <function>=<n>        what a function returns (nothing else is
 *            done then unless n is 0); error=<n>, errortext=<text>: what
 *            WNetGetError and WNetGetErrorText give; user=<name>;
 *            browse=<name>: WNetBrowseDialog's choice
 *   [conn]   LPT1=\\SERVER\QUEUE   the redirected devices
 *   [\\SERVER\QUEUE] comment=, status=, printers=, jobs=<n>, and for each
 *            job <n>=id,user,parms,position,status,submitted,size,copies,
 *            comment (status hexadecimal; size - for none)
 * A job opened is a file, C:\NET1.PRN and so on, its number the job's ID.
 *
 * Source: the Windows 3.1 DDK's documentation of network drivers.
 */
#include <windows.h>

#define NET UINT FAR PASCAL __loadds
#define BAD_QUEUE 0x43                  /* WN_BAD_QUEUE */

#pragma pack(1)
/** @brief A queue, as WNetLockQueueData gives it: jobs and texts follow. */
typedef struct {
    WORD name, comment, status, jobs, printers;
} QUEUE;
/** @brief A job of it. */
typedef struct {
    WORD id, user, parms, position, status;
    DWORD submitted, size;
    WORD copies, comment;
} JOB;
#pragma pack()

static const char ini[] = "C:\\NET.INI";
static char line[500];
static BYTE data[4096];
static int serial;

/** @brief The library's start. @return 1 */
int __cdecl libmain(void)
{
    return 1;
}

/** @brief A string for the log. */
static LPCSTR str(LPCSTR s)
{
    static char near0[8];
    LPCSTR p;
    if (!s)
        return "(null)";
    if (!HIWORD((DWORD)s)) {            /* (a number, no text) */
        wsprintf(near0, "0:%04X", LOWORD((DWORD)s));
        return near0;
    }
    if (IsBadStringPtr(s, 128))
        return "(bad)";
    for (p = s; *p; p++)
        if (*p < ' ' || *p > '~' || p - s > 100)
            return "(not a text)";      /* (memory of others: never logged) */
    return s;
}

/** @brief A window for the log. */
static LPCSTR win(HWND h)
{
    static char c[32];
    if (!IsWindow(h))
        return "none";
    GetClassName(h, c, sizeof c);
    return c;
}

/** @brief The log's line ends with the result. @return it */
static WORD done(int n, WORD r)
{
    HFILE f = _lopen("C:\\NET.LOG", OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\NET.LOG", 0);
    else
        _llseek(f, 0, 2);
    n += wsprintf(line + n, " = %u\r\n", r);
    _lwrite(f, line, n);
    _lclose(f);
    return r;
}

/** @brief [ret]'s answer for a function. */
static WORD ret(LPCSTR fn)
{
    return GetPrivateProfileInt("ret", fn, 0, ini);
}

/** @brief The next field of a job's line. @return it, ended with a NUL */
static char *field(char **p)
{
    char *s = *p;
    while (**p && **p != ',')
        (*p)++;
    if (**p)
        *(*p)++ = 0;
    return s;
}

/** @brief A number of base 10 or 16; "-": none, FFFFFFFFh. */
static DWORD number(const char *s, int base)
{
    DWORD v = 0;
    if (*s == '-')
        return 0xFFFFFFFFL;
    for (; *s; s++)
        v = (base == 16 ? v << 4 : (v << 3) + (v << 1)) +
            (*s >= 'a' ? *s - 'a' + 10 : *s >= 'A' ? *s - 'A' + 10 : *s - '0');
    return v;
}

/** @brief The queue of a device or name. @return FALSE: none */
static BOOL resolve(LPCSTR s, char *d, int size)
{
    char dev[80];
    int n;
    if (!s)
        return FALSE;
    lstrcpyn(dev, s, sizeof dev);
    if (dev[0] == '\\') {
        lstrcpyn(d, dev, size);
        return GetPrivateProfileInt(dev, "jobs", -1, ini) != (UINT)-1;
    }
    n = lstrlen(dev);
    if (n && dev[n - 1] == ':')
        dev[n - 1] = 0;
    return GetPrivateProfileString("conn", dev, "", d, size, ini) != 0;
}

NET Enable(void)
{
    return done(wsprintf(line, "Enable()"), 1);
}

NET Disable(void)
{
    return done(wsprintf(line, "Disable()"), 1);
}

NET WNetOpenJob(LPSTR q, LPSTR title, WORD copies, WORD FAR *pfh)
{
    char name[80], file[20];
    WORD r = ret("OpenJob");
    if (!r && !resolve(q, name, sizeof name))
        r = BAD_QUEUE;
    if (!r) {
        wsprintf(file, "C:\\NET%d.PRN", ++serial);
        *pfh = _lcreat(file, 0);
    }
    return done(wsprintf(line, "OpenJob(%s,%s,%u)", str(q), str(title), copies), r);
}

NET WNetCloseJob(WORD fh, WORD FAR *id, LPSTR q)
{
    WORD r = ret("CloseJob");
    _lclose(fh);
    if (id)
        *id = serial;
    return done(wsprintf(line, "CloseJob(%s)", str(q)), r);
}

NET WNetAbortJob(LPSTR q, WORD fh)
{
    _lclose(fh);
    return done(wsprintf(line, "AbortJob(%s)", str(q)), ret("AbortJob"));
}

/** @brief The functions about a job in a queue. */
static WORD onjob(LPCSTR fn, LPSTR q, WORD id)
{
    return done(wsprintf(line, "%s(%s,%u)", fn, str(q), id), ret(fn));
}

NET WNetHoldJob(LPSTR q, WORD id)
{
    return onjob("HoldJob", q, id);
}

NET WNetReleaseJob(LPSTR q, WORD id)
{
    return onjob("ReleaseJob", q, id);
}

NET WNetCancelJob(LPSTR q, WORD id)
{
    return onjob("CancelJob", q, id);
}

NET WNetSetJobCopies(LPSTR q, WORD id, WORD n)
{
    (void)n;
    return onjob("SetJobCopies", q, id);
}

NET WNetWatchQueue(HWND h, LPSTR local, LPSTR user, WORD n)
{
    return done(wsprintf(line, "WatchQueue(%s,%s,%s,%u)", win(h), str(local), str(user), n), ret("WatchQueue"));
}

NET WNetUnwatchQueue(LPSTR local)
{
    return done(wsprintf(line, "UnwatchQueue(%s)", str(local)), ret("UnwatchQueue"));
}

/** @brief Puts a text at the data's end. @return its place */
static WORD text(int *end, LPCSTR s)
{
    *end -= lstrlen(s) + 1;
    lstrcpy((LPSTR)data + *end, s);
    return *end;
}

NET WNetLockQueueData(LPSTR q, LPSTR user, LPVOID FAR *out)
{
    char name[80], s[160], key[8], *p;
    QUEUE *d = (QUEUE *)data;
    JOB *j = (JOB *)(d + 1);
    int i, end = sizeof data;
    WORD r = ret("LockQueueData");
    if (!r && !resolve(q, name, sizeof name))
        r = BAD_QUEUE;
    if (!r) {
        d->name = text(&end, name);
        GetPrivateProfileString(name, "comment", "", s, sizeof s, ini);
        d->comment = text(&end, s);
        d->status = GetPrivateProfileInt(name, "status", 0, ini);
        d->printers = GetPrivateProfileInt(name, "printers", 1, ini);
        d->jobs = GetPrivateProfileInt(name, "jobs", 0, ini);
        for (i = 1; i <= (int)d->jobs; i++, j++) {
            wsprintf(key, "%d", i);
            GetPrivateProfileString(name, key, "", s, sizeof s, ini);
            p = s;
            j->id = (WORD)number(field(&p), 10);
            j->user = text(&end, field(&p));
            j->parms = text(&end, field(&p));
            j->position = (WORD)number(field(&p), 10);
            j->status = (WORD)number(field(&p), 16);
            j->submitted = number(field(&p), 10);
            j->size = number(field(&p), 10);
            j->copies = (WORD)number(field(&p), 10);
            j->comment = text(&end, field(&p));
        }
        *out = data;
    }
    return done(wsprintf(line, "LockQueueData(%s,%s)", str(q), str(user)), r);
}

NET WNetUnlockQueueData(LPSTR q)
{
    return done(wsprintf(line, "UnlockQueueData(%s)", str(q)), ret("UnlockQueueData"));
}

NET WNetGetConnection(LPSTR local, LPSTR remote, UINT FAR *size)
{
    char name[80];
    WORD r = ret("GetConnection");
    if (!r && (!local || local[0] == '\\' || !resolve(local, name, sizeof name)))
        r = WN_NOT_CONNECTED;
    if (!r) {
        WORD n = lstrlen(name) + 1;
        if (n > *size)
            r = WN_MORE_DATA;
        else
            lstrcpy(remote, name);
        *size = n;
    }
    return done(wsprintf(line, "GetConnection(%s)", str(local)), r);
}

NET WNetGetCaps(WORD i)
{
    char key[8], s[12];
    DWORD v = i == 1 || i == 11 ? 0x0A03 : i == 2 ? 0x0100 : i == 6 ? 0x001F : i == 7 ? 0x3FF6 : 0x007F;
    wsprintf(key, "%u", i);
    if (GetPrivateProfileString("caps", key, "", s, sizeof s, ini))
        v = number(s, 16);
    return done(wsprintf(line, "GetCaps(%u)", i), (WORD)v);
}

NET WNetDeviceMode(HWND h)
{
    return done(wsprintf(line, "DeviceMode(%s)", win(h)), ret("DeviceMode"));
}

NET WNetBrowseDialog(HWND h, WORD type, LPSTR path)
{
    WORD r = ret("BrowseDialog");
    if (!r)
        GetPrivateProfileString("ret", "browse", "\\\\SRV\\BROWSED", path, 64, ini);
    return done(wsprintf(line, "BrowseDialog(%s,%u)", win(h), type), r);
}

NET WNetGetUser(LPSTR user, WORD FAR *size)
{
    WORD r = ret("GetUser");
    if (!r)
        *size = GetPrivateProfileString("ret", "user", "ME", user, *size, ini) + 1;
    return done(wsprintf(line, "GetUser()"), r);
}

NET WNetAddConnection(LPSTR path, LPSTR pass, LPSTR local)
{
    WORD r = ret("AddConnection");
    if (!r)
        WritePrivateProfileString("conn", local, path, ini);
    return done(wsprintf(line, "AddConnection(%s,%s,%s)", str(path), str(pass), str(local)), r);
}

NET WNetCancelConnection(LPSTR name, BOOL force)
{
    WORD r = ret("CancelConnection");
    if (!r)
        WritePrivateProfileString("conn", name, NULL, ini);
    return done(wsprintf(line, "CancelConnection(%s,%u)", str(name), force), r);
}

NET WNetGetError(WORD FAR *e)
{
    WORD r = ret("GetError");
    if (e)
        *e = GetPrivateProfileInt("ret", "error", 0, ini);
    return done(wsprintf(line, e ? "GetError()" : "GetError(null)"), r);
}

NET WNetGetErrorText(WORD e, LPSTR buf, WORD FAR *size)
{
    WORD r = ret("GetErrorText");
    if (!r)
        *size = GetPrivateProfileString("ret", "errortext", "The test network's own words.", buf, *size, ini) + 1;
    return done(wsprintf(line, "GetErrorText(%u)", e), r);
}

NET WNetRestoreConnection(HWND h, LPSTR dev)
{
    return done(wsprintf(line, "RestoreConnection(%s,%s)", win(h), str(dev)), ret("RestoreConnection"));
}

NET WNetWriteJob(WORD fh, LPSTR p, WORD FAR *n)
{
    WORD k = *n, r = ret("WriteJob");
    if (!r)
        *n = _lwrite(fh, p, k);
    return done(wsprintf(line, "WriteJob(%u)", k), r);
}

NET WNetConnectDialog(HWND h, WORD type)
{
    return done(wsprintf(line, "ConnectDialog(%s,%u)", win(h), type), ret("ConnectDialog"));
}

NET WNetDisconnectDialog(HWND h, WORD type)
{
    return done(wsprintf(line, "DisconnectDialog(%s,%u)", win(h), type), ret("DisconnectDialog"));
}

NET WNetConnectionDialog(HWND h, WORD type)
{
    return done(wsprintf(line, "ConnectionDialog(%s,%u)", win(h), type), ret("ConnectionDialog"));
}

NET WNetViewQueueDialog(HWND h, LPSTR q)
{
    return done(wsprintf(line, "ViewQueueDialog(%s,%s)", win(h), str(q)), ret("ViewQueueDialog"));
}

NET WNetPropertyDialog(HWND h, WORD b, WORD sel, LPSTR name, WORD type)
{
    (void)b; (void)sel; (void)name; (void)type;
    return done(wsprintf(line, "PropertyDialog(%s)", win(h)), WN_NOT_SUPPORTED);
}

NET WNetGetDirectoryType(LPSTR name, WORD FAR *type)
{
    (void)type;
    return done(wsprintf(line, "GetDirectoryType(%s)", str(name)), WN_NOT_SUPPORTED);
}

NET WNetDirectoryNotify(HWND h, LPSTR dir, WORD op)
{
    (void)h; (void)op;
    return done(wsprintf(line, "DirectoryNotify(%s)", str(dir)), WN_NOT_SUPPORTED);
}

NET WNetGetPropertyText(WORD b, WORD sel, LPSTR name, LPSTR button, WORD size, WORD type)
{
    (void)b; (void)sel; (void)name; (void)button; (void)size; (void)type;
    return done(wsprintf(line, "GetPropertyText()"), WN_NOT_SUPPORTED);
}
