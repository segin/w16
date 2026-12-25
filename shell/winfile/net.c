/**
 * @file net.c
 * @brief w16 File Manager: the network, where a network driver offers it
 * (WfW's look only, g_wfw): connecting drives, sharing directories, the
 * shared folders' pictures, Properties' network buttons.
 *
 * Everything goes through USER's documented WNet* functions (the 3.1 DDK's
 * network driver interface; found by ordinal, so that File Manager runs
 * without them), whose capabilities say which there are: WNNC_DIALOG
 * connect and disconnect (4, 8), connections (40h), property buttons (20h),
 * WNNC_ADMIN directory types (1) and notifications (2). Sharing is Windows
 * for Workgroups' addition: WNNC_DIALOG bits 100h and 200h, and functions
 * of the driver itself (its handle: WNetGetCaps(FFFFh)) at ordinals 141 to
 * 148. Their arguments were measured on WFWNET.DRV (obs WN4) and seen from
 * Microsoft's File Manager by a stand-in driver, tests/apps/fnet.c (obs
 * FN1). File sharing turned off ([Network] FileSharing in SYSTEM.INI) or
 * forbidden (WfW's Admin Config: SCONFIG.DLL's WSecGetAllItems) takes the
 * two sharing bits away, as in the original.
 */
#include "winfile.h"

#define WNNC_CONNECTION     6
#define WNNC_CON_ADD        0x0001
#define WNNC_CON_CANCEL     0x0002
#define WNNC_CON_BROWSE     0x0010
#define WNNC_CON_RESTORE    0x0020
#define WNNC_DIALOG         8
#define WNNC_DLG_CONNECT    0x0004
#define WNNC_DLG_DISCONNECT 0x0008
#define WNNC_DLG_PROPERTY   0x0020
#define WNNC_DLG_CONNECTION 0x0040
#define WNNC_DLG_VIEWSHARES 0x0100      /* View Shared Directories (WFWNET.DRV has it not) */
#define WNNC_DLG_SHAREAS    0x0200      /* Share As, Stop Sharing */
#define WNNC_ADMIN          9
#define WNNC_ADM_DIRTYPE    0x0001
#define WNNC_ADM_NOTIFY     0x0002
#define WNNC_ADM_LONGNAMES  0x0004
#define WNNC_ADM_DEFDRIVE   0x0008      /* WNetSetDefaultDrive (WfW's) */
#define WNTYPE_DRIVE        1
#define WNTYPE_FILE         2
#ifndef WN_OPEN_FILES
#define WN_OPEN_FILES       0x0031
#endif

typedef WORD (WINAPI *PCAPS)(WORD);
typedef WORD (WINAPI *PGETCONN)(LPSTR, LPSTR, WORD FAR *);
typedef WORD (WINAPI *PDIALOG)(HWND, WORD);
typedef WORD (WINAPI *PRESTORE)(HWND, LPSTR);
typedef WORD (WINAPI *PPROPDLG)(HWND, WORD, WORD, LPSTR, WORD);
typedef WORD (WINAPI *PDIRTYPE)(LPSTR, int FAR *);
typedef WORD (WINAPI *PNOTIFY)(HWND, LPSTR, WORD);
typedef WORD (WINAPI *PPROPTEXT)(WORD, WORD, LPSTR, LPSTR, WORD, WORD);
typedef WORD (WINAPI *PSHARE)(HWND, WORD, LPSTR);
typedef WORD (WINAPI *PCOUNT)(WORD);
typedef WORD (WINAPI *PSHARENAME)(LPSTR, LPSTR, WORD);
typedef WORD (WINAPI *PLASTCONN)(WORD, WORD FAR *);
typedef WORD (WINAPI *PBROWSE)(HWND, WORD, LPSTR);
typedef WORD (WINAPI *PADD)(LPSTR, LPSTR, LPSTR);
typedef WORD (WINAPI *PCANCEL)(LPSTR, BOOL);
typedef WORD (WINAPI *PERRTEXT)(WORD, LPSTR, WORD);

static WORD dialogs, admin, conncaps;   /* the capabilities */
static HINSTANCE driver;
static PGETCONN get_conn;
static PDIRTYPE dir_type;
static PNOTIFY notify;
static PSHARE share_as, stop_share;
static PCOUNT share_count, set_default;
static PDIALOG view_shares;
static PSHARENAME share_name;
static PLASTCONN last_conn;

static FARPROC user(int ord)
{
    return GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(ord));
}

static FARPROC drv(int ord)
{
    return driver ? GetProcAddress(driver, MAKEINTRESOURCE(ord)) : NULL;
}

/** @brief Whether this machine may share files: SYSTEM.INI's setting and
 *  WfW's Admin Config policy, when SCONFIG.DLL is there. */
static BOOL may_share(void)
{
    char t[8];
    HINSTANCE h;
    UINT mode;
    BOOL ok = TRUE;
    GetPrivateProfileString("Network", "FileSharing", "", t, sizeof t, "SYSTEM.INI");
    if ((t[0] | 0x20) != 'y' && (t[0] | 0x20) != 't' && t[0] != '1')
        return FALSE;
    mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    h = LoadLibrary("SCONFIG.DLL");
    SetErrorMode(mode);
    if (h >= HINSTANCE_ERROR) {
        /* all the policy's items: 65 words, the first not 0 when files must
           not be shared (0 with no policy: obs CC4, where Microsoft's
           offers sharing) */
        typedef WORD (WINAPI *PALL)(LPVOID);
        PALL all = (PALL)GetProcAddress(h, MAKEINTRESOURCE(12));
        WORD items[0x41];
        items[0] = 0;
        if (all && (all(items) || items[0]))
            ok = FALSE;
        FreeLibrary(h);
    }
    return ok;
}

/** @brief What the network driver has, at the start. */
void net_init(void)
{
    PCAPS caps = (PCAPS)user(513);
    if (!g_wfw || !caps)
        return;
    dialogs = caps(WNNC_DIALOG);
    admin = caps(WNNC_ADMIN);
    conncaps = caps(WNNC_CONNECTION);
    get_conn = (PGETCONN)user(512);
    if (admin & WNNC_ADM_DIRTYPE)
        dir_type = (PDIRTYPE)user(530);
    if (admin & WNNC_ADM_NOTIFY)
        notify = (PNOTIFY)user(531);
    driver = (HINSTANCE)caps(0xFFFF);
    if ((UINT)driver < 32)
        driver = NULL;
    if ((dialogs & (WNNC_DLG_VIEWSHARES | WNNC_DLG_SHAREAS)) && may_share()) {
        if (dialogs & WNNC_DLG_VIEWSHARES)
            view_shares = (PDIALOG)drv(140);
        if (dialogs & WNNC_DLG_SHAREAS) {
        share_as = (PSHARE)drv(141);
        stop_share = (PSHARE)drv(142);
        }
        share_count = (PCOUNT)drv(144);
        share_name = (PSHARENAME)drv(145);
    }
    if (admin & WNNC_ADM_DEFDRIVE)
        set_default = (PCOUNT)drv(143);
    last_conn = (PLASTCONN)drv(148);
    if ((admin & WNNC_ADM_LONGNAMES) && lfn_wanted())
        lfn_init(driver);
}

BOOL net_has(int what)
{
    switch (what) {
    case NET_CONNECT:
        return (dialogs & WNNC_DLG_CONNECT) != 0 && (dialogs & WNNC_DLG_DISCONNECT) != 0;
    case NET_CONNECTIONS:
        /* one box for both: the driver's, or File Manager's own where it
           can only connect and disconnect (netbox.c; obs FN2) */
        return ((dialogs & WNNC_DLG_CONNECTION) || (conncaps & (WNNC_CON_ADD | WNNC_CON_CANCEL))) &&
               !net_has(NET_CONNECT);
    case NET_BROWSE:
        return (conncaps & WNNC_CON_BROWSE) != 0;
    case NET_BUTTONS:
        return (dialogs & WNNC_DLG_PROPERTY) != 0;
    case NET_SHARE:
        return share_as != NULL && stop_share != NULL;
    }
    return FALSE;
}

/** @brief The network items in the Disk menu, before Select Drive, and
 *  Open New Window on Connect in Options. */
void net_menus(HMENU bar)
{
    HMENU disk = GetSubMenu(bar, MENU_DISK), opt = GetSubMenu(bar, MENU_OPTIONS);
    if (net_has(NET_CONNECT)) {
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_STRING, IDM_CONNECT, load_str(IDS_MCONNECT));
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_STRING, IDM_DISCONNECT, load_str(IDS_MDISCONNECT));
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_SEPARATOR, 0, NULL);
    } else if (net_has(NET_CONNECTIONS)) {
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_STRING, IDM_CONNECTIONS, load_str(IDS_MCONNECTIONS));
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_SEPARATOR, 0, NULL);
    }
    if (net_has(NET_SHARE)) {
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_STRING, IDM_SHAREAS, load_str(IDS_MSHAREAS));
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_STRING, IDM_STOPSHARE, load_str(IDS_MSTOPSHARE));
    }
    if (view_shares)
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_STRING, IDM_VIEWSHARES, load_str(IDS_MVIEWSHARES));
    if (net_has(NET_SHARE) || view_shares)
        InsertMenu(disk, IDM_DRIVESMORE, MF_BYCOMMAND | MF_SEPARATOR, 0, NULL);
    if (net_has(NET_CONNECT) || net_has(NET_CONNECTIONS))
        InsertMenu(opt, IDM_MINONRUN, MF_BYCOMMAND | MF_STRING, IDM_NEWWINCONN, load_str(IDS_MNEWWINCONN));
}

/* ---- network drives ---- */

/** @brief Says what the network answered: USER's text for it (WNetErrorText,
 *  USER.499; the driver's own for WN_NET_ERROR), nothing for a success, a
 *  cancelled box and WN_CONTINUE (the driver has said it).
 *  @param title 0: "Network Error" with a stop sign (obs FN3), else that
 *  string and an exclamation mark (a drive's, obs FN5) */
void net_error(HWND h, WORD r, UINT title)
{
    PERRTEXT f = (PERRTEXT)user(499);
    char t[256], c[48];
    if (r == WN_SUCCESS || r == WN_CANCEL || r == WN_CONTINUE)
        return;
    t[0] = 0;
    if (r == WN_OPEN_FILES)
        LoadString(g_hinst, IDS_NETOPENFILES, t, sizeof t);
    else if (f)
        f(r, t, sizeof t);
    if (!t[0])
        LoadString(g_hinst, IDS_NETERROR, t, sizeof t);
    LoadString(g_hinst, title ? title : IDS_NETERRORT, c, sizeof c);
    MessageBox(h, t, c, MB_OK | (title ? MB_ICONEXCLAMATION : MB_ICONSTOP));
}

/** @brief WNetAddConnection, @return its answer */
WORD net_add(LPSTR path, LPSTR password, LPSTR dev)
{
    PADD f = (PADD)user(517);
    return f ? f(path, password, dev) : WN_NOT_SUPPORTED;
}

/** @brief WNetCancelConnection, not by force. @return its answer */
WORD net_cancel(LPSTR dev)
{
    PCANCEL f = (PCANCEL)user(518);
    return f ? f(dev, FALSE) : WN_NOT_SUPPORTED;
}

/** @brief WNetBrowseDialog for a disk. @param path 128 characters */
WORD net_browse(HWND h, LPSTR path)
{
    PBROWSE f = (PBROWSE)user(515);
    return f ? f(h, WNTYPE_DRIVE, path) : WN_NOT_SUPPORTED;
}

/** @brief Whether the driver makes connections again by itself; without it
 *  WIN.INI [Network] has them. */
BOOL net_remembers(void)
{
    return (conncaps & WNNC_CON_RESTORE) != 0;
}

/** @brief The resource a drive is connected to.
 *  @return 0: not a network drive, 1: connected, 2: remembered but not
 *  connected now */
int net_connection(int drive, LPSTR out, int n)
{
    char dev[4];
    WORD size = n, r;
    out[0] = 0;
    if (!get_conn || !g_wfw)
        return 0;
    dev[0] = (char)('A' + drive);
    dev[1] = ':';
    dev[2] = 0;
    r = get_conn(dev, out, &size);
    if (r == WN_SUCCESS && out[0])
        return 1;
    if (r == WN_CONNECTION_CLOSED)
        return 2;
    out[0] = 0;
    /* a driver that cannot make connections again: WIN.INI [Network] has
       the permanent ones (DDK; obs FN4, WK07) */
    if (!net_remembers() && (conncaps & WNNC_CON_ADD) && GetProfileString("Network", dev, "", out, n) > 0)
        return 2;
    return 0;
}

/** @brief Whether a drive is a network's, connected now or not. */
BOOL net_drive(int drive)
{
    int i = drive_index(drive);
    return i >= 0 && (g_drivepic[i] == BM_DRVNET || g_drivepic[i] == BM_DRVNETOFF);
}

/** @brief Whether any drive is a network drive (Disconnect's state). */
BOOL net_drives(void)
{
    int i;
    for (i = 0; i < g_ndrives; i++)
        if (g_drivepic[i] == BM_DRVNET || g_drivepic[i] == BM_DRVNETOFF)
            return TRUE;
    return FALSE;
}

/** @brief A remembered drive connected again when it is wanted (USER does
 *  it with WNetAddConnection for a driver that cannot). A drive that stays
 *  away is shown all the same: "The network drive is not available."
 *  (dir.c; obs FN5).
 *  @return FALSE if it is not there (the user has been told) */
BOOL net_restore(int drive)
{
    char dev[4], t[128];
    WORD r;
    PRESTORE restore = (PRESTORE)user(523);
    int k = drive_index(drive);
    if (k < 0 || net_connection(drive, t, sizeof t) != 2)
        return TRUE;
    if (!restore)
        return FALSE;
    dev[0] = (char)('A' + drive);
    dev[1] = ':';
    dev[2] = 0;
    r = restore(g_frame, dev);
    if (r == WN_SUCCESS) {
        g_drivepic[k] = BM_DRVNET;
        InvalidateRect(g_drives, NULL, TRUE);
        return TRUE;
    }
    net_error(g_frame, r, IDS_SELDRIVE);
    return FALSE;
}

/** @brief The drives there are, after connecting or disconnecting: the
 *  bars, and the windows of drives that are gone closed. */
void net_drives_again(void)
{
    HWND w, next;
    drives_scan();
    bars_drives();
    for (w = GetWindow(g_mdi, GW_CHILD); w; w = next) {
        LPDIRWIN d = dirwin_of(w);
        next = GetWindow(w, GW_HWNDNEXT);
        if (d && drive_index(d->drive) < 0)
            SendMessage(g_mdi, WM_MDIDESTROY, (WPARAM)w, 0);
        else if (d)
            treewin_title(d);
    }
    bars_update();
}

/** @brief Disk > Connect, Disconnect Network Drive, Network Connections:
 *  the driver's boxes. After a connection a window on the new drive, when
 *  Open New Window on Connect is checked. */
void net_command(WPARAM id)
{
    /* (the driver's box, called whether or not it says that it has one:
       obs FN2) */
    PDIALOG f = (PDIALOG)user(id == IDM_CONNECT ? 525 : id == IDM_DISCONNECT ? 526 : 527);
    BYTE had[26], had_n = (BYTE)g_ndrives;
    int i, now = -1;
    WORD r, drive;
    if (id == IDM_VIEWSHARES) {
        if (view_shares)
            view_shares(g_frame, WNTYPE_DRIVE);
        return;
    }
    if (id == IDM_CONNECTIONS && !(dialogs & WNNC_DLG_CONNECTION))
        f = NULL;
    if (set_default && g_bardrive >= 0)
        set_default(g_bardrive);        /* (the boxes start with it: obs WN3) */
    for (i = 0; i < g_ndrives; i++)
        had[i] = g_drivelist[i];
    r = f ? f(g_frame, WNTYPE_DRIVE) : WN_NOT_SUPPORTED;
    if (r == WN_NOT_SUPPORTED) {
        net_box();                      /* our own (obs FN2) */
        return;
    }
    if (r != WN_SUCCESS) {
        net_error(g_frame, r, 0);
        return;
    }
    net_drives_again();
    if (id != IDM_CONNECT || !g_newwinnet)      /* (obs FN5: not after the one box) */
        return;
    if (last_conn && last_conn(WNTYPE_DRIVE, &drive) == WN_SUCCESS && drive_index(drive) >= 0) {
        now = drive;
    } else {
        /* the first drive that was not there before */
        for (i = 0; i < g_ndrives && now < 0; i++) {
            int k;
            for (k = 0; k < had_n && had[k] != g_drivelist[i]; k++)
                ;
            if (k == had_n)
                now = g_drivelist[i];
        }
    }
    if (now >= 0)
        treewin_open_drive(now);
}

/* ---- sharing ---- */

/** @brief The name a directory is shared by. @return whether it is (asked
 *  only for one the network shows apart, as the original does) */
BOOL net_sharename(LPCSTR path, LPSTR out, int n)
{
    out[0] = 0;
    return share_name && net_shared(path) && share_name((LPSTR)path, out, n) == WN_SUCCESS && out[0];
}

/** @brief Whether any directory is shared (Stop Sharing's state). */
BOOL net_shares(void)
{
    if (!stop_share)
        return FALSE;
    if (!share_count)
        return TRUE;
    return share_count(WNTYPE_DRIVE) != 0;
}

/** @brief Whether a directory is one the network shows apart: shared. The
 *  DDK's WNDT_NETWORK (1) is not (obs FN6: 2 and every larger number gets
 *  the picture, 1 and a negative one not). */
BOOL net_shared(LPCSTR path)
{
    int type = 0;
    return dir_type && dir_type((LPSTR)path, &type) == WN_SUCCESS && type > 1;
}

/** @brief Disk > Share As, Stop Sharing: the driver's boxes for the
 *  directory chosen in the active window; the folders' pictures after. */
void net_share(LPDIRWIN d, WPARAM id)
{
    char path[PATHLEN];
    HWND w;
    WORD r;
    PSHARE f = id == IDM_SHAREAS ? share_as : stop_share;
    if (!f)
        return;
    path[0] = 0;
    if (d) {
        LPDENTRY one = NULL;
        DWORD bytes;
        s_cpy(path, d->path, sizeof path);
        /* the one directory selected in the list, when that is in use */
        if (d->lastpane == ID_DIRLIST && dir_selected_one(d, &bytes, &one) == 1 && one &&
            (one->attr & ATTR_DIR))
            full_path(d, one->name, path);
    }
    r = f(g_frame, WNTYPE_DRIVE, path);
    if (r != WN_SUCCESS)
        return;
    for (w = GetWindow(g_mdi, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        if ((d = dirwin_of(w)) != NULL) {
            tree_shares(d);
            dir_shares(d);
        }
    bars_update();
}

/** @brief Tells the driver what is about to happen to a directory.
 *  @param op 1 made, 2 removed, 3 renamed
 *  @return 0 do it, 1 the driver did it, -1 do not */
int net_notify(LPCSTR path, int op)
{
    WORD r;
    if (!notify)
        return 0;
    r = notify(g_frame, (LPSTR)path, op);
    if (r == WN_SUCCESS || r == WN_NOT_SUPPORTED)
        return 0;
    if (r == WN_CONTINUE)
        return 1;
    net_error(g_frame, r, 0);
    return -1;
}

/* ---- Properties' buttons ---- */

/** @brief The driver's button number i for the files in `names`.
 *  @param sel 0 a file, 1 a directory, 2 several
 *  @return FALSE when it has no more */
BOOL net_button(int i, int sel, LPSTR names, LPSTR out, int n)
{
    PPROPTEXT f = (PPROPTEXT)user(532);
    out[0] = 0;
    return (dialogs & WNNC_DLG_PROPERTY) && f && f(i, sel, names, out, n, WNTYPE_FILE) == WN_SUCCESS && out[0];
}

void net_property(HWND box, int i, int sel, LPSTR names)
{
    PPROPDLG f = (PPROPDLG)user(529);
    if (f)
        f(box, i, sel, names, WNTYPE_FILE);
}
