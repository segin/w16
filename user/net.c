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
 * WIN.INI [Network]'s ("X:=\\SERVER\DIR", "LPT3=\\SERVER\QUEUE") are made
 * again (WNetRestoreConnection below); a driver that restores them itself is
 * called for it with no window and 0:1 for the device. Disable as Windows ends. The
 * driver's ordinals from 23 on are used only when it says version 30Dh or
 * later (0A03h, the major number low, is that: 3.1's own dialogs came only
 * from such a driver).
 *
 * WIN /N (WfW 3.11): no driver is loaded, and the switch is blanked in the
 * command tail before the shell sees it.
 *
 * What the functions refuse, and WNetErrorText and WNetRestoreConnection,
 * are as US57 (tests/apps/us57.c, tests/wnetcmp.sh) found them on Windows
 * 3.1 and WfW 3.11, which are the same there.
 */
#include "user.h"

/** The driver's ordinals; from NET_NEW on, version 30Dh's. */
#define NET_FIRST       1
#define NET_CAPS        13
#define NET_ENABLE      21
#define NET_DISABLE     22
#define NET_NEW         23
#define NET_RESTORE     23
#define NET_LAST        32
#define SPEC_NEW        0x030D
/** WNetGetCaps: the version; connections, and that the driver restores them; dialogs,
 *  and the driver's own (as WfW and 3.1 hide them). */
#define CAP_VERSION     1
#define CAP_CONNECTION  6
#define CON_RESTORE     0x0020
#define CAP_DIALOG      8
#define DLG_OWN         0x004C
/** The driver's instance is asked for with this index. */
#define CAP_INSTANCE    0xFFFF
/** The room for a network name. */
#define PATH_ROOM       128
/** WIN.INI [Network]: connections are being made. */
#define KEY_BUSY        "InRestoreNetConnect"

static FARPROC net_proc[NET_LAST + 1];  /* the driver's, by ordinal */
static HINSTANCE net_mod;               /* the driver, 0 for none */
static BOOL net_off;                    /* WIN /N */
typedef WORD (WINAPI *CAPS)(WORD);
typedef WORD (WINAPI *SWITCH)(void);    /* Enable, Disable */
typedef WORD (WINAPI *RESTORE)(HWND, LPSTR);

/** @brief The driver's function n. @return NULL: none */
#define NET(n) (net_proc[n])

WORD WINAPI U_WNETENABLE(void);
WORD WINAPI U_WNETDISABLE(void);
WORD WINAPI U_WNETGETCAPS(WORD i);
WORD WINAPI U_WNETGETCONNECTION(DWORD l, DWORD r, DWORD n);
WORD WINAPI U_WNETADDCONNECTION(DWORD p, DWORD w, DWORD l);
WORD WINAPI U_WNETCANCELCONNECTION(DWORD p, WORD f);
WORD WINAPI U_WNETERRORTEXT(WORD e, LPSTR buf, WORD n);
WORD WINAPI U_WNETRESTORECONNECTION(HWND h, LPSTR dev);

/** @brief Whether a character of the command tail stands apart: a blank or the
 *         end. */
static BOOL apart(BYTE c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/**
 * @brief WIN /N or -N anywhere in the command tail: no network driver this
 * time. The switch is blanked, so that the shell does not see it. At USER's
 * start, in KERNEL's PDB.
 */
void net_switch(void)
{
    BYTE __far *tail = (BYTE __far *)MAKELP(GetCurrentPDB(), 0x80);
    WORD n = min(tail[0], 0x7F), i;
    for (i = 1; i + 1 <= n; i++)
        if ((tail[i] == '/' || tail[i] == '-') && (tail[i + 1] | 0x20) == 'n' &&
            (i == 1 || (apart(tail[i - 1]) && tail[i - 1] != '\r')) &&
            (i + 2 > n || apart(tail[i + 2]))) {
            tail[i] = tail[i + 1] = ' ';
            net_off = TRUE;
            return;
        }
}

/** @brief Looks some of the driver's functions up. */
static void find_procs(int from, int to)
{
    for (; from <= to; from++)
        net_proc[from] = GetProcAddress(net_mod, MAKEINTRESOURCE(from));
}

/** @brief The driver loaded, at the first InitApp (the shell's). */
void net_open(void)
{
    static BOOL done;
    char name[80];
    UINT old;
    if (done)
        return;
    done = TRUE;
    if (net_off || !GetPrivateProfileString("boot", "network.drv", "", name, sizeof name, "SYSTEM.INI"))
        return;
    old = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    net_mod = LoadLibrary(name);
    SetErrorMode(old);
    if (net_mod < 32) {
        net_mod = 0;
        return;
    }
    find_procs(NET_FIRST, NET_NEW - 1);
    if (U_WNETGETCAPS(CAP_VERSION) >= SPEC_NEW)
        find_procs(NET_NEW, NET_LAST);
    U_WNETENABLE();
    if (!GetProfileInt("windows", "SETUPWIN", 0))
        U_WNETRESTORECONNECTION(0, (LPSTR)MAKELP(0, 1));    /* (all; 3.1's driver gets it so) */
}

/** @brief Windows ends: the driver disabled. */
void net_close(void)
{
    U_WNETDISABLE();
}

/* The functions: each hands its arguments on, or refuses. The arguments
   are passed as words and doublewords of the sizes the driver's take. */
#define NETFN(name, n, params, types, args)                             \
    WORD WINAPI U_WNET##name params                                     \
    {                                                                   \
        return NET(n) ? ((WORD (WINAPI *)types)NET(n))args : WN_NOT_SUPPORTED; \
    }

/* What USER looks at first, before the driver is called (US57): a window
   that is none (NULL passes, but for WatchQueue) gives WN_BAD_VALUE, and so
   does a bad pointer to a function with a window; to another
   WN_BAD_POINTER. NULL pointers go to the driver as they are.
   Without a driver too. */
#define BAD_WND(h)     ((h) && !IsWindow((HWND)(h)))
#define BAD_STR(p)     ((p) && IsBadStringPtr((LPCSTR)(p), 0xFFFF))
#define BAD_BUF(p, n)  ((p) && IsBadWritePtr((LPVOID)(p), n))
/** @brief A buffer whose size is at n. */
#define BAD_SIZED(p, n)  (BAD_BUF(n, 2) || ((n) && BAD_BUF(p, *(WORD __far *)(n))))

/** @brief NETFN with a test that refuses the call. */
#define NETCHK(name, n, params, types, args, bad, err)                  \
    WORD WINAPI U_WNET##name params                                     \
    {                                                                   \
        if (bad)                                                        \
            return err;                                                 \
        return NET(n) ? ((WORD (WINAPI *)types)NET(n))args : WN_NOT_SUPPORTED; \
    }

NETCHK(OPENJOB, 1, (DWORD q, DWORD t, WORD n, DWORD f), (DWORD, DWORD, WORD, DWORD), (q, t, n, f),
       BAD_STR(q) || BAD_STR(t) || BAD_BUF(f, 2), WN_BAD_POINTER)
NETCHK(CLOSEJOB, 2, (WORD f, DWORD i, DWORD q), (WORD, DWORD, DWORD), (f, i, q), BAD_BUF(i, 2) || BAD_STR(q), WN_BAD_POINTER)
NETCHK(ABORTJOB, 3, (DWORD q, WORD f), (DWORD, WORD), (q, f), BAD_STR(q), WN_BAD_POINTER)
NETCHK(HOLDJOB, 4, (DWORD q, WORD i), (DWORD, WORD), (q, i), BAD_STR(q), WN_BAD_POINTER)
NETCHK(RELEASEJOB, 5, (DWORD q, WORD i), (DWORD, WORD), (q, i), BAD_STR(q), WN_BAD_POINTER)
NETCHK(CANCELJOB, 6, (DWORD q, WORD i), (DWORD, WORD), (q, i), BAD_STR(q), WN_BAD_POINTER)
NETCHK(SETJOBCOPIES, 7, (DWORD q, WORD i, WORD n), (DWORD, WORD, WORD), (q, i, n), BAD_STR(q), WN_BAD_POINTER)
NETCHK(WATCHQUEUE, 8, (WORD h, DWORD l, DWORD u, WORD n), (WORD, DWORD, DWORD, WORD), (h, l, u, n),
       !h || BAD_WND(h) || BAD_STR(l) || BAD_STR(u), WN_BAD_VALUE)
NETCHK(UNWATCHQUEUE, 9, (DWORD l), (DWORD), (l), BAD_STR(l), WN_BAD_POINTER)
NETCHK(LOCKQUEUEDATA, 10, (DWORD q, DWORD u, DWORD p), (DWORD, DWORD, DWORD), (q, u, p),
       BAD_STR(q) || BAD_STR(u) || BAD_BUF(p, 4), WN_BAD_POINTER)
NETCHK(UNLOCKQUEUEDATA, 11, (DWORD q), (DWORD), (q), BAD_STR(q), WN_BAD_POINTER)
NETCHK(GETCONNECTION, 12, (DWORD l, DWORD r, DWORD n), (DWORD, DWORD, DWORD), (l, r, n), BAD_STR(l) || BAD_SIZED(r, n), WN_BAD_POINTER)
NETCHK(DEVICEMODE, 14, (WORD h), (WORD), (h), BAD_WND(h), WN_BAD_VALUE)
NETCHK(BROWSEDIALOG, 15, (WORD h, WORD t, DWORD p), (WORD, WORD, DWORD), (h, t, p), BAD_WND(h) || BAD_BUF(p, 1), WN_BAD_VALUE)
NETCHK(GETUSER, 16, (DWORD u, DWORD n), (DWORD, DWORD), (u, n), BAD_SIZED(u, n), WN_BAD_POINTER)
NETCHK(ADDCONNECTION, 17, (DWORD p, DWORD w, DWORD l), (DWORD, DWORD, DWORD), (p, w, l), BAD_STR(p) || BAD_STR(w) || BAD_STR(l), WN_BAD_POINTER)
NETCHK(CANCELCONNECTION, 18, (DWORD p, WORD f), (DWORD, WORD), (p, f), BAD_STR(p), WN_BAD_POINTER)
NETCHK(GETERROR, 19, (DWORD e), (DWORD), (e), BAD_BUF(e, 2), WN_BAD_POINTER)
NETCHK(GETERRORTEXT, 20, (WORD e, DWORD b, DWORD n), (WORD, DWORD, DWORD), (e, b, n), BAD_SIZED(b, n), WN_BAD_POINTER)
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

/**
 * @brief WNetGetCaps (USER.513). Any index goes to the driver but FFFFh, its
 * instance handle. WIN.INI [Network] DefaultDialogs=1 hides from the dialogs
 * (index 8) the driver's own connect, disconnect and browse ones.
 */
WORD WINAPI U_WNETGETCAPS(WORD i)
{
    WORD v;
    if (i == CAP_INSTANCE)
        return (WORD)net_mod;
    v = NET(NET_CAPS) ? ((CAPS)NET(NET_CAPS))(i) : 0;
    if (i == CAP_DIALOG && v && GetProfileInt("Network", "DefaultDialogs", 0))
        v &= ~DLG_OWN;
    return v;
}

/** @brief An error's words (w16's own), NULL for one without. */
static LPCSTR words(WORD e)
{
    switch (e) {
    case WN_SUCCESS: return "The network request succeeded.";
    case WN_NOT_SUPPORTED: return "The network cannot do this.";
    case WN_NET_ERROR: return "The network reported an error.";
    case WN_BAD_PASSWORD: return "The password is not right.";
    case WN_ACCESS_DENIED: return "You do not have access to this.";
    case WN_OUT_OF_MEMORY: return "There is not enough memory.";
    case WN_NOT_CONNECTED: return "This device is not connected.";
    case WN_OPEN_FILES: return "Files on this device are still open.";
    case WN_BAD_NETNAME: return "There is no such network name.";
    case WN_BAD_LOCALNAME: return "There is no such device.";
    case WN_ALREADY_CONNECTED: return "This device is already connected.";
    case WN_DEVICE_ERROR: return "The network device failed.";
    case WN_CONNECTION_CLOSED: return "The connection was closed by the network.";
    }
    return NULL;
}

/**
 * @brief WNetErrorText (USER.499): the text for a WN_ value; for
 * WN_NET_ERROR the driver's own, if it has one.
 * @param e the value @param buf the text's place @param n its size
 * @return the text's length (the driver's as it counts it, with the NUL)
 *
 * 3.1 writes its text for an unknown value past a buffer too small for it;
 * here what fits.
 */
WORD WINAPI U_WNETERRORTEXT(WORD e, LPSTR buf, WORD n)
{
    WORD err = 0, size = n;
    char t[40];
    LPCSTR w = words(e);
    if (e == WN_NET_ERROR && U_WNETGETERROR((DWORD)(LPVOID)&err) == WN_SUCCESS &&
        U_WNETGETERRORTEXT(err, (DWORD)buf, (DWORD)(LPVOID)&size) == WN_SUCCESS)
        return size;
    if (!n || IsBadWritePtr(buf, n))
        return 0;
    if (!w) {
        wsprintf(t, "Unknown network error, number %4.4X", e);
        w = t;
    }
    lstrcpyn(buf, w, n);
    return lstrlen(buf);
}

/* ---- connections made again ---- */

static HWND restore_box;                /* "Connecting ...", while all are made */
static char *restore_password;          /* the password box's answer */
static LPSTR restore_path;

#define ID_DEVICE  100
#define ID_EDIT    101
#define ID_PATH    102
#define ID_LABEL   0xFFFF
#define PASSWORD_MAX 31
#define PASSWORD_WAIT 30000             /* ms: nobody there, Windows goes on starting */
#define TIMER_WAIT 1

/** A dialog template's start and one of its controls (3.1 SDK); after them the strings:
 *  the menu, the class, the caption; the class, the text, and a byte of no data. */
#pragma pack(push, 1)
typedef struct {
    DWORD style;
    BYTE  items;
    WORD  x, y, cx, cy;
} BOXHEAD;
typedef struct {
    WORD  x, y, cx, cy, id;
    DWORD style;
    BYTE  cls;                          /* 80h a button, 81h an edit control, 82h a static */
} BOXITEM;
#pragma pack(pop)
typedef char box_size_check[sizeof(BOXHEAD) == 13 && sizeof(BOXITEM) == 15 ? 1 : -1];
#define CLS_BUTTON 0x80
#define CLS_EDIT   0x81
#define CLS_STATIC 0x82

/** @brief The next string into a dialog template. */
static BYTE __far *t_str(BYTE __far *p, LPCSTR s)
{
    while ((*p++ = *s++) != 0)
        ;
    return p;
}

/** @brief A dialog template's start. @return the place for its first control */
static BYTE __far *t_box(BYTE __far *p, DWORD style, BYTE items, WORD cx, WORD cy)
{
    BOXHEAD __far *b = (BOXHEAD __far *)p;
    b->style = style | WS_POPUP | WS_CAPTION | DS_MODALFRAME;
    b->items = items;
    b->x = b->y = 40;
    b->cx = cx;
    b->cy = cy;
    p = t_str((BYTE __far *)(b + 1), "");       /* no menu */
    p = t_str(p, "");                           /* the dialog class */
    return t_str(p, "Network Connections");
}

/** @brief One control of a dialog template. @param cls CLS_ */
static BYTE __far *t_item(BYTE __far *p, int x, int y, int cx, int cy, WORD id, DWORD style, BYTE cls, LPCSTR text)
{
    BOXITEM __far *i = (BOXITEM __far *)p;
    i->x = x;
    i->y = y;
    i->cx = cx;
    i->cy = cy;
    i->id = id;
    i->style = style | WS_CHILD | WS_VISIBLE;
    i->cls = cls;
    p = t_str((BYTE __far *)(i + 1), text);
    *p++ = 0;
    return p;
}

/** @brief The password box. */
static BOOL CALLBACK __loadds password_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG:
        SetDlgItemText(h, ID_PATH, restore_path);
        SendDlgItemMessage(h, ID_EDIT, EM_LIMITTEXT, PASSWORD_MAX, 0);
        SetTimer(h, TIMER_WAIT, PASSWORD_WAIT, NULL);
        return TRUE;
    case WM_TIMER:                      /* nothing typed */
        KillTimer(h, TIMER_WAIT);
        EndDialog(h, IDCANCEL);
        return TRUE;
    case WM_COMMAND:
        if (wp == ID_EDIT && HIWORD(lp) == EN_CHANGE)
            KillTimer(h, TIMER_WAIT);
        else if (wp == IDOK || wp == IDCANCEL) {
            if (wp == IDOK)
                GetDlgItemText(h, ID_EDIT, restore_password, PASSWORD_MAX + 1);
            EndDialog(h, wp);
        } else
            break;
        return TRUE;
    }
    return FALSE;
}

/** @brief The "Connecting" box: nothing to answer. */
static BOOL CALLBACK __loadds status_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)h; (void)wp; (void)lp;
    return m == WM_INITDIALOG;
}

/** @brief Asks for a connection's password. @return IDOK, with it in pw */
static int ask_password(HWND owner, LPSTR path, char *pw)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 512);
    BYTE __far *p;
    int r;
    if (!g)
        return IDCANCEL;
    p = t_box((BYTE __far *)GlobalLock(g), WS_SYSMENU | WS_VISIBLE, 6, 200, 72);
    p = t_item(p, 8, 8, 184, 8, ID_LABEL, SS_LEFT, CLS_STATIC, "This connection needs a password:");
    p = t_item(p, 8, 20, 184, 8, ID_PATH, SS_LEFT | SS_NOPREFIX, CLS_STATIC, "");
    p = t_item(p, 8, 36, 40, 8, ID_LABEL, SS_LEFT, CLS_STATIC, "&Password:");
    p = t_item(p, 50, 34, 142, 12, ID_EDIT, ES_LEFT | ES_AUTOHSCROLL | ES_PASSWORD | WS_BORDER | WS_TABSTOP, CLS_EDIT, "");
    p = t_item(p, 50, 53, 40, 14, IDOK, BS_DEFPUSHBUTTON | WS_TABSTOP, CLS_BUTTON, "OK");
    t_item(p, 110, 53, 40, 14, IDCANCEL, BS_PUSHBUTTON | WS_TABSTOP, CLS_BUTTON, "Cancel");
    GlobalUnlock(g);
    restore_password = pw;
    restore_path = path;
    r = DialogBoxIndirect(hInstUser, g, owner, (DLGPROC)password_proc);
    GlobalFree(g);
    return r;
}

/** @brief Makes the "Connecting" box. @return it, 0 without memory */
static HWND make_status(void)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 256);
    BYTE __far *t, __far *p;
    HWND h;
    if (!g)
        return 0;
    t = (BYTE __far *)GlobalLock(g);
    p = t_box(t, WS_VISIBLE, 3, 200, 36);
    p = t_item(p, 8, 8, 60, 8, ID_LABEL, SS_LEFT, CLS_STATIC, "Connecting");
    p = t_item(p, 70, 8, 122, 8, ID_DEVICE, SS_LEFT | SS_NOPREFIX, CLS_STATIC, "");
    t_item(p, 8, 20, 184, 8, ID_PATH, SS_LEFT | SS_NOPREFIX, CLS_STATIC, "");
    h = CreateDialogIndirect(hInstUser, t, 0, (DLGPROC)status_proc);
    GlobalUnlock(g);
    GlobalFree(g);
    return h;
}

/** @brief Says which connection is being made, in a box of its own. */
static void say_connecting(LPSTR dev, LPSTR path)
{
    if (!restore_box && (restore_box = make_status()) == 0)
        return;
    SetDlgItemText(restore_box, ID_DEVICE, dev);
    SetDlgItemText(restore_box, ID_PATH, path);
    UpdateWindow(restore_box);
}

/** @brief Forgets a password: overwritten, whatever the compiler thinks of it. */
static void wipe(volatile char *p, WORD n)
{
    while (n--)
        *p++ = 0;
}

/** @brief Makes a connection, the password asked for as often as it is wrong. @param h
 *         the box's owner @return a WN_ value; WN_CANCEL when the user gave up */
static WORD connect(HWND h, LPSTR dev, LPSTR path)
{
    char pw[PASSWORD_MAX + 1];
    WORD r;
    pw[0] = 0;
    for (;;) {
        r = U_WNETADDCONNECTION((DWORD)path, (DWORD)(LPSTR)pw, (DWORD)dev);
        if (r != WN_BAD_PASSWORD && r != WN_ACCESS_DENIED)
            break;
        if (ask_password(h, path, pw) != IDOK) {
            r = WN_CANCEL;
            break;
        }
    }
    wipe(pw, sizeof pw);
    return r;
}

/**
 * @brief One of WIN.INI [Network]'s connections made again.
 * @param h the owner of the password box @param dev "X:" or "LPT1"
 * @param path PATH_ROOM bytes for the network name
 * @return a WN_ value
 */
static WORD restore_one(HWND h, LPSTR dev, LPSTR path)
{
    WORD r, size = PATH_ROOM;
    if (lstrlen(dev) > 4)
        return WN_BAD_VALUE;
    path[0] = 0;
    r = U_WNETGETCONNECTION((DWORD)dev, (DWORD)path, (DWORD)(LPVOID)&size);
    if (r == WN_SUCCESS)
        return r;
    if (r == WN_DEVICE_ERROR || r == WN_CONNECTION_CLOSED) {
        if (U_WNETCANCELCONNECTION((DWORD)dev, FALSE) == WN_OPEN_FILES)
            U_WNETCANCELCONNECTION((DWORD)dev, TRUE);
    } else
        path[0] = 0;
    if (!path[0] && !GetProfileString("Network", dev, "", path, PATH_ROOM))
        return r;
    return connect(h, dev, path);
}

/** @brief One of all of them: what went wrong is said, but not of one that is there.
 *         @param begun the mark in WIN.INI is made */
static void restore_said(LPSTR dev, BOOL *begun)
{
    char path[PATH_ROOM], text[400];
    WORD r;
    if (!GetProfileString("Network", dev, "", path, sizeof path))
        return;
    if (!*begun)
        WriteProfileString("Network", KEY_BUSY, "1");
    *begun = TRUE;
    say_connecting(dev, path);
    r = connect(restore_box, dev, path);
    if (r == WN_SUCCESS || r == WN_ALREADY_CONNECTED || r == WN_CANCEL)
        return;
    wsprintf(text, "%s could not be connected to %s.\n\n", dev, (LPSTR)path);
    U_WNETERRORTEXT(r, text + lstrlen(text), 200);
    MessageBox(restore_box, text, "Network Connections", MB_OK | MB_ICONEXCLAMATION);
}

/**
 * @brief All of WIN.INI [Network]'s connections made again: A: to Z: and LPT1 to LPT3,
 * with a word about each that fails, unless [Network] Restore=0.
 *
 * While they are made, InRestoreNetConnect=1 stands there: found at the next start, that
 * one did not come through, and the user is asked first.
 */
static void restore_all(void)
{
    BOOL begun = GetProfileInt("Network", KEY_BUSY, 0) != 0;
    char name[6];
    int i;
    if (!GetProfileInt("Network", "Restore", 1))
        return;
    if (!begun ||
        MessageBox(0, "w16 did not finish connecting to the network the last time.\n\n"
                      "Choose Retry to make your connections again, or Cancel to go on without them.",
                   "Network Connections", MB_RETRYCANCEL | MB_ICONQUESTION) == IDRETRY) {
        for (i = 0; i < 26; i++) {
            wsprintf(name, "%c:", 'A' + i);
            if (!GetDriveType(i))
                restore_said(name, &begun);
        }
        for (i = 1; i <= 3; i++) {
            wsprintf(name, "LPT%d", i);
            restore_said(name, &begun);
        }
    }
    if (restore_box)
        DestroyWindow(restore_box);
    restore_box = 0;
    if (begun)
        WriteProfileString("Network", KEY_BUSY, NULL);
}

/**
 * @brief WNetRestoreConnection (USER.523): WIN.INI [Network]'s connections,
 * made again by the driver if it can (WNetGetCaps(6) bit 20h), else here.
 * @param h the owner of the password box
 * @param dev one device, or with a selector of 0 all of them, as when
 * Windows starts (restore_all)
 * @return a WN_ value; for all of them WN_SUCCESS
 */
WORD WINAPI U_WNETRESTORECONNECTION(HWND h, LPSTR dev)
{
    char path[PATH_ROOM];
    WORD r = WN_SUCCESS;
    UINT old;
    if (!net_mod)
        return WN_NOT_SUPPORTED;
    if (U_WNETGETCAPS(CAP_CONNECTION) & CON_RESTORE)
        return NET(NET_RESTORE) ? ((RESTORE)NET(NET_RESTORE))(h, dev) : WN_NOT_SUPPORTED;
    old = SetErrorMode(SEM_FAILCRITICALERRORS);
    if (!HIWORD((DWORD)dev))
        restore_all();
    else if (BAD_STR(dev))
        r = WN_BAD_POINTER;
    else
        r = restore_one(h, dev, path);
    SetErrorMode(old);
    return r;
}

/** @brief WNetEnable (USER.521). @return 1 without a driver (US11) */
WORD WINAPI U_WNETENABLE(void)
{
    return NET(NET_ENABLE) ? ((SWITCH)NET(NET_ENABLE))() : 1;
}

/** @brief WNetDisable (USER.522). @return 1 without a driver */
WORD WINAPI U_WNETDISABLE(void)
{
    return NET(NET_DISABLE) ? ((SWITCH)NET(NET_DISABLE))() : 1;
}
