/**
 * @file netbox.c
 * @brief w16 File Manager: Network Connections, the box for a network
 * driver that has none of its own (or whose answers WN_NOT_SUPPORTED), and
 * Previous Network Connections under it. WfW's look only.
 *
 * Observed on WfW 3.11 with the stand-in driver FNET.DRV (obs FN2-FN5,
 * scenarios WK06, WK07): the drives offered are the letters from C: on that
 * are neither drives nor connected; Connect takes the path's text, then
 * WNetAddConnection(path, password, drive), and on success the connection is
 * selected in the list, the path and password are emptied and the first free
 * drive is chosen again. WINFILE.INI [Previous] gets the path as a key with
 * no value; WIN.INI [Network] the drive, only when the driver cannot restore
 * connections itself (WNNC_CON_RestoreConnection). Disconnect is
 * WNetCancelConnection(drive, not by force), and empties the drive's key in
 * WIN.INI (w16: only when the driver did it; Microsoft's before asking).
 * Previous is greyed as long as [Previous] was empty when the box came up;
 * its Select fills in the path and goes to the password. No window is opened
 * on a drive connected here.
 */
#include "winfile.h"

#define IDD_DRIVE       222
#define IDD_NETPATH     223
#define IDD_PASSWORD    224
#define IDD_PREVIOUS    226             /* and the list in that box */
#define IDD_BROWSE      227
#define IDD_CONNS       245
#define IDD_DISCONNECT  255
#define IDD_HELP        254
#define IDD_PREVDELETE  219

#define NETPATHLEN      128             /* what WNetBrowseDialog may fill (DDK) */
#define SEC_PREVIOUS    "Previous"
#define SEC_NETWORK     "Network"

static BOOL box_changed;                /* a connection made or ended */

/** @brief The free drives in the box's list, the first chosen. */
static void fill_drives(HWND h)
{
    HWND c = GetDlgItem(h, IDD_DRIVE);
    char t[4];
    int d;
    SendMessage(c, CB_RESETCONTENT, 0, 0);
    t[1] = ':';
    t[2] = 0;
    /* (B: is no drive of its own with one floppy drive: never offered) */
    for (d = 2; d < 26; d++)
        if (drive_index(d) < 0) {
            t[0] = (char)('A' + d);
            SendMessage(c, CB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
    SendMessage(c, CB_SETCURSEL, 0, 0);
}

/** @brief The connections there are, "D: \\SERVER\DISK", the first
 *  selected (a new one too: WK07). */
static void fill_connections(HWND h)
{
    HWND l = GetDlgItem(h, IDD_CONNS);
    char t[NETPATHLEN + 4];
    int d;
    SendMessage(l, LB_RESETCONTENT, 0, 0);
    for (d = 0; d < 26; d++)
        if (net_connection(d, t + 3, sizeof t - 3)) {
            t[0] = (char)('A' + d);
            t[1] = ':';
            t[2] = ' ';
            SendMessage(l, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
    SendMessage(l, LB_SETCURSEL, 0, 0);
    EnableWindow(GetDlgItem(h, IDD_DISCONNECT), SendMessage(l, LB_GETCOUNT, 0, 0) > 0);
}

/** @brief The default button: Connect once there is a path, else Close. */
static void connect_state(HWND h)
{
    BOOL on = GetWindowTextLength(GetDlgItem(h, IDD_NETPATH)) > 0;
    HWND c = GetDlgItem(h, IDOK);
    if (!on && GetFocus() == c)
        SetFocus(GetDlgItem(h, IDCANCEL));
    EnableWindow(c, on);
    SendDlgItemMessage(h, on ? IDCANCEL : IDOK, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
    SendMessage(h, DM_SETDEFID, on ? IDOK : IDCANCEL, 0);
    SendDlgItemMessage(h, on ? IDOK : IDCANCEL, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
}

/** @brief All keys of WINFILE.INI [Previous], one after the other.
 *  @return a block to free with GlobalFree, NULL without memory */
static HGLOBAL previous_keys(void)
{
    WORD n;
    for (n = 1024;; n *= 2) {
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n);
        LPSTR p;
        int got;
        if (!g)
            return NULL;
        p = (LPSTR)GlobalLock(g);
        got = GetPrivateProfileString(SEC_PREVIOUS, NULL, "", p, n, INI_FILE);
        GlobalUnlock(g);
        if ((WORD)got < n - 2 || n >= 0x4000)
            return g;
        GlobalFree(g);
    }
}

/** @brief Whether there is anything for Previous to show. */
static BOOL have_previous(void)
{
    char t[4];
    return GetPrivateProfileString(SEC_PREVIOUS, NULL, "", t, sizeof t, INI_FILE) > 0;
}

/** @brief Previous Network Connections; ends with 1 and the path in the
 *  buffer its lParam names, or 0. */
BOOL CALLBACK _export PreviousDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    static LPSTR out;
    HWND l = GetDlgItem(h, IDD_PREVIOUS);
    int i;
    switch (msg) {
    case WM_INITDIALOG: {
        HGLOBAL g = previous_keys();
        out = (LPSTR)lp;
        if (g) {
            LPSTR p = (LPSTR)GlobalLock(g);
            for (; *p; p += s_len(p) + 1)
                SendMessage(l, LB_ADDSTRING, 0, (LPARAM)p);
            GlobalUnlock(g);
            GlobalFree(g);
        }
        SendMessage(l, LB_SETCURSEL, 0, 0);
        SetFocus(GetDlgItem(h, IDOK));
        return FALSE;
    }
    case WM_COMMAND:
        i = (int)SendMessage(l, LB_GETCURSEL, 0, 0);
        switch (wp) {
        case IDD_PREVIOUS:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDOK:
            if (i == LB_ERR || SendMessage(l, LB_GETTEXTLEN, i, 0) >= NETPATHLEN) {
                EndDialog(h, 0);
                return TRUE;
            }
            SendMessage(l, LB_GETTEXT, i, (LPARAM)out);
            EndDialog(h, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(h, 0);
            return TRUE;
        case IDD_PREVDELETE:
            if (i != LB_ERR) {
                char t[NETPATHLEN];
                int n;
                if (SendMessage(l, LB_GETTEXTLEN, i, 0) < NETPATHLEN) {
                    SendMessage(l, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
                    WritePrivateProfileString(SEC_PREVIOUS, t, NULL, INI_FILE);
                }
                SendMessage(l, LB_DELETESTRING, i, 0);
                n = (int)SendMessage(l, LB_GETCOUNT, 0, 0);
                SendMessage(l, LB_SETCURSEL, i < n ? i : n - 1, 0);
            }
            return TRUE;
        case IDD_HELP:
            WinHelp(g_frame, load_str(IDS_HELPFILE), HELP_CONTEXT, 5000L + IDM_CONNECTIONS);    /* UNVERIFIED */
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief A box over another one. */
static int box_over(HWND h, LPCSTR name, FARPROC proc, LPARAM lp)
{
    FARPROC p = MakeProcInstance(proc, g_hinst);
    int r = DialogBoxParam(g_hinst, name, h, (DLGPROC)p, lp);
    FreeProcInstance(p);
    return r;
}

/** @brief Connect: what the box says. */
static void do_connect(HWND h)
{
    char path[NETPATHLEN], pw[64], dev[4];
    WORD r;
    GetDlgItemText(h, IDD_NETPATH, path, sizeof path);
    GetDlgItemText(h, IDD_PASSWORD, pw, sizeof pw);
    GetDlgItemText(h, IDD_DRIVE, dev, sizeof dev);
    if (!dev[0]) {
        MessageBeep(0);                 /* no letter is left */
        return;
    }
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    r = net_add(path, pw, dev);
    SetCursor(LoadCursor(NULL, IDC_ARROW));
    if (r != WN_SUCCESS) {
        net_error(h, r, 0);
        return;
    }
    box_changed = TRUE;
    WritePrivateProfileString(SEC_PREVIOUS, path, "", INI_FILE);
    if (!net_remembers())
        WriteProfileString(SEC_NETWORK, dev, path);
    net_drives_again();
    fill_drives(h);
    fill_connections(h);
    SetDlgItemText(h, IDD_PASSWORD, "");
    SetDlgItemText(h, IDD_NETPATH, "");
}

/** @brief Disconnect: the selected connection. */
static void do_disconnect(HWND h)
{
    char t[NETPATHLEN + 4];
    HWND l = GetDlgItem(h, IDD_CONNS), edit;
    int i = (int)SendMessage(l, LB_GETCURSEL, 0, 0);
    WORD r;
    if (i == LB_ERR)
        return;
    SendMessage(l, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
    t[2] = 0;
    r = net_cancel(t);
    if (r != WN_SUCCESS) {
        net_error(h, r, 0);
        return;
    }
    box_changed = TRUE;
    WriteProfileString(SEC_NETWORK, t, "");
    net_drives_again();
    fill_drives(h);
    fill_connections(h);
    /* (Disconnect may be grey now: the focus to the path, all of it
       selected) */
    edit = GetDlgItem(h, IDD_NETPATH);
    SetFocus(edit);
    SendMessage(edit, EM_SETSEL, 0, MAKELPARAM(0, -1));
    connect_state(h);
}

/** @brief Network Connections. */
BOOL CALLBACK _export ConnectDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    char path[NETPATHLEN];
    WORD r;
    switch (msg) {
    case WM_INITDIALOG:
        SendDlgItemMessage(h, IDD_NETPATH, EM_LIMITTEXT, NETPATHLEN - 1, 0);
        SendDlgItemMessage(h, IDD_PASSWORD, EM_LIMITTEXT, 63, 0);
        fill_drives(h);
        fill_connections(h);
        EnableWindow(GetDlgItem(h, IDD_PREVIOUS), have_previous());
        EnableWindow(GetDlgItem(h, IDD_BROWSE), net_has(NET_BROWSE));
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDD_NETPATH:
            if (HIWORD(lp) == EN_CHANGE)
                connect_state(h);
            return TRUE;
        case IDOK:
            if (IsWindowEnabled(GetDlgItem(h, IDOK)))
                do_connect(h);
            return TRUE;
        case IDCANCEL:
            EndDialog(h, box_changed);
            return TRUE;
        case IDD_PREVIOUS:
            if (box_over(h, "DLG_PREVIOUS", (FARPROC)PreviousDlgProc, (LPARAM)(LPSTR)path) == 1) {
                SetDlgItemText(h, IDD_NETPATH, path);
                SetFocus(GetDlgItem(h, IDD_PASSWORD));
            }
            return TRUE;
        case IDD_BROWSE:
            path[0] = 0;
            r = net_browse(h, path);
            if (r == WN_SUCCESS)
                SetDlgItemText(h, IDD_NETPATH, path);
            else
                net_error(h, r, 0);
            return TRUE;
        case IDD_DISCONNECT:
            do_disconnect(h);
            return TRUE;
        case IDD_HELP:
            WinHelp(g_frame, load_str(IDS_HELPFILE), HELP_CONTEXT, 5000L + IDM_CONNECTIONS);    /* UNVERIFIED */
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief Disk > Network Connections without a box of the driver's. */
void net_box(void)
{
    box_changed = FALSE;
    box_over(g_frame, "DLG_CONNECT", (FARPROC)ConnectDlgProc, 0);
}
