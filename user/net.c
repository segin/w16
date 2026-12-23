/**
 * @file net.c
 * @brief The network driver: SYSTEM.INI [boot] network.drv= and the
 * functions of USER that go to it (USER.499-532; ARCHITECTURE.md 10, "The network driver").
 *
 * USER.501-532 are the driver's ordinals 1-32 (Windows 3.1 DDK, network
 * drivers), with the same arguments. Without a driver, or where it lacks
 * the function: WNetGetCaps 0 for every index, every other one
 * WN_NOT_SUPPORTED (1) with its buffers untouched (US8 on Windows 3.1:
 * caps 0-12 and FFFFh, WNetGetConnection of A:, C:, D:, Z:, WNetGetUser,
 * WNetGetError, WNetGetDirectoryType, Add/Cancel/RestoreConnection,
 * WNetGetErrorText). They were stubs returning 0, WN_SUCCESS: File Manager
 * took every drive A-Z for a connected network drive.
 *
 * Seen on 3.1 with a driver that logs its calls (tests/drv/nett.c): the
 * driver is asked its version and Enable is called; then, for the shell,
 * its connection capabilities, and unless it restores connections itself,
 * each of WIN.INI [Network]'s ("X:=\\SERVER\DIR", "LPT3=\\SERVER\QUEUE") is
 * made with WNetAddConnection and an empty password. Disable as Windows
 * ends. 3.1 calls the dialogs (25 on) only in a driver whose WNetGetCaps(1)
 * is 0A03h, not 030Ah as the DDK has it; here every driver's.
 */
#include "user.h"

#define NET_FIRST 1
#define NET_LAST  32
#define CAP_CONNECTION 6
#define CON_RESTORE 0x0020

static FARPROC net_proc[NET_LAST + 1];  /* the driver's, by ordinal */
static HINSTANCE net_mod;
typedef WORD (WINAPI *CAPS)(WORD);

/** @brief The driver's function n. @return NULL: none */
#define NET(n) (net_proc[n])

/** @brief WIN.INI's connections made again. */
static void restore(void)
{
    char keys[512], path[128];
    LPSTR k;
    if (!NET(17) || !GetProfileString("Network", NULL, "", keys, sizeof keys))
        return;
    for (k = keys; *k; k += lstrlen(k) + 1) {
        int n = lstrlen(k);
        if (!(n == 2 && k[1] == ':') && !(n == 4 && k[3] >= '1' && k[3] <= '9'))
            continue;                   /* (other settings) */
        if (GetProfileString("Network", k, "", path, sizeof path) && path[0] == '\\')
            ((WORD (WINAPI *)(LPSTR, LPSTR, LPSTR))NET(17))(path, "", k);
    }
}

/** @brief The driver loaded, at the first InitApp (the shell's). */
void net_open(void)
{
    static BOOL done;
    char name[80];
    UINT old;
    int i;
    if (done)
        return;
    done = TRUE;
    if (!GetPrivateProfileString("boot", "network.drv", "", name, sizeof name, "SYSTEM.INI"))
        return;
    old = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    net_mod = LoadLibrary(name);
    SetErrorMode(old);
    if (net_mod < 32) {
        net_mod = 0;
        return;
    }
    for (i = NET_FIRST; i <= NET_LAST; i++)
        net_proc[i] = GetProcAddress(net_mod, MAKEINTRESOURCE(i));
    if (NET(13))
        ((CAPS)NET(13))(1);
    if (NET(21))
        ((WORD (WINAPI *)(void))NET(21))();
    if (NET(13) && (((CAPS)NET(13))(CAP_CONNECTION) & CON_RESTORE) && NET(23))
        ((WORD (WINAPI *)(HWND, LPSTR))NET(23))(0, NULL);
    else
        restore();
}

/** @brief Windows ends: the driver disabled. */
void net_close(void)
{
    if (net_mod && NET(22))
        ((WORD (WINAPI *)(void))NET(22))();
}

/* The functions: each hands its arguments on, or refuses. The arguments
   are passed as words and doublewords of the sizes the driver's take. */
#define NETFN(name, n, params, types, args)                             \
    WORD WINAPI U_WNET##name params                                     \
    {                                                                   \
        return NET(n) ? ((WORD (WINAPI *)types)NET(n))args : WN_NOT_SUPPORTED; \
    }

WORD WINAPI U_WNETERRORTEXT(DWORD d0, DWORD d1)                 /* 499 */
{
    (void)d0; (void)d1;
    return WN_NOT_SUPPORTED;
}

NETFN(OPENJOB, 1, (DWORD q, DWORD t, WORD n, DWORD f), (DWORD, DWORD, WORD, DWORD), (q, t, n, f))
NETFN(CLOSEJOB, 2, (WORD f, DWORD i, DWORD q), (WORD, DWORD, DWORD), (f, i, q))
NETFN(ABORTJOB, 3, (DWORD q, WORD f), (DWORD, WORD), (q, f))
NETFN(HOLDJOB, 4, (DWORD q, WORD i), (DWORD, WORD), (q, i))
NETFN(RELEASEJOB, 5, (DWORD q, WORD i), (DWORD, WORD), (q, i))
NETFN(CANCELJOB, 6, (DWORD q, WORD i), (DWORD, WORD), (q, i))
NETFN(SETJOBCOPIES, 7, (DWORD q, WORD i, WORD n), (DWORD, WORD, WORD), (q, i, n))
NETFN(WATCHQUEUE, 8, (WORD h, DWORD l, DWORD u, WORD n), (WORD, DWORD, DWORD, WORD), (h, l, u, n))
NETFN(UNWATCHQUEUE, 9, (DWORD l), (DWORD), (l))
NETFN(LOCKQUEUEDATA, 10, (DWORD q, DWORD u, DWORD p), (DWORD, DWORD, DWORD), (q, u, p))
NETFN(UNLOCKQUEUEDATA, 11, (DWORD q), (DWORD), (q))
NETFN(GETCONNECTION, 12, (DWORD l, DWORD r, DWORD n), (DWORD, DWORD, DWORD), (l, r, n))
NETFN(DEVICEMODE, 14, (WORD h), (WORD), (h))
NETFN(BROWSEDIALOG, 15, (WORD h, WORD t, DWORD p), (WORD, WORD, DWORD), (h, t, p))
NETFN(GETUSER, 16, (DWORD u, DWORD n), (DWORD, DWORD), (u, n))
NETFN(ADDCONNECTION, 17, (DWORD p, DWORD w, DWORD l), (DWORD, DWORD, DWORD), (p, w, l))
NETFN(CANCELCONNECTION, 18, (DWORD p, WORD f), (DWORD, WORD), (p, f))
NETFN(GETERROR, 19, (DWORD e), (DWORD), (e))
NETFN(GETERRORTEXT, 20, (WORD e, DWORD b, DWORD n), (WORD, DWORD, DWORD), (e, b, n))
NETFN(RESTORECONNECTION, 23, (WORD h, DWORD d), (WORD, DWORD), (h, d))
NETFN(WRITEJOB, 24, (WORD f, DWORD b, DWORD n), (WORD, DWORD, DWORD), (f, b, n))
NETFN(CONNECTDIALOG, 25, (WORD h, WORD t), (WORD, WORD), (h, t))
NETFN(DISCONNECTDIALOG, 26, (WORD h, WORD t), (WORD, WORD), (h, t))
NETFN(CONNECTIONDIALOG, 27, (WORD h, WORD t), (WORD, WORD), (h, t))
NETFN(VIEWQUEUEDIALOG, 28, (WORD h, DWORD q), (WORD, DWORD), (h, q))
NETFN(PROPERTYDIALOG, 29, (WORD h, WORD b, WORD s, DWORD n, WORD t), (WORD, WORD, WORD, DWORD, WORD), (h, b, s, n, t))
NETFN(GETDIRECTORYTYPE, 30, (DWORD n, DWORD t), (DWORD, DWORD), (n, t))
NETFN(DIRECTORYNOTIFY, 31, (WORD h, DWORD d, WORD o), (WORD, DWORD, WORD), (h, d, o))
NETFN(GETPROPERTYTEXT, 32, (WORD b, WORD s, DWORD n, DWORD x, WORD c, WORD t), (WORD, WORD, DWORD, DWORD, WORD, WORD),
      (b, s, n, x, c, t))

WORD WINAPI U_WNETGETCAPS(WORD i)                               /* 513 */
{
    if (i == 0xFFFF)
        return (WORD)net_mod;           /* (not the driver's on 3.1 either) */
    return NET(13) ? ((CAPS)NET(13))(i) : 0;
}

WORD WINAPI U_WNETENABLE(void)                                  /* 521; without a driver 1 (US11) */
{
    return NET(21) ? ((WORD (WINAPI *)(void))NET(21))() : 1;
}

WORD WINAPI U_WNETDISABLE(void)                                 /* 522 */
{
    return NET(22) ? ((WORD (WINAPI *)(void))NET(22))() : 1;
}
