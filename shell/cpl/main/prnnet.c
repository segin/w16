/**
 * @file prnnet.c
 * @brief Printers - Network Connections: which network queues LPT1: to
 * LPT3: go to (Printers' Network button, Print Manager's Network
 * Connections, CPlApplet's 65h; ARCHITECTURE.md 14.11).
 *
 * Observed on Windows 3.1 with a network driver that logs its calls
 * (tests/drv/nett.c): the driver's own dialog (WNetConnectionDialog) when it
 * has one, else this one. Port has the ports not connected yet; Connect
 * (the default button while there are a path and a port) is
 * WNetAddConnection. A connection made is kept in WIN.INI [Network]
 * ("LPT3=\\SERVER\QUEUE", made again as Windows starts) unless the driver
 * restores them itself, and its path in CONTROL.INI [Previous], which
 * Previous lists. Disconnect asks once more when files are still open.
 */
#include "printers.h"

/* USER's calls to the network driver (Windows 3.1 DDK) */
extern WORD FAR PASCAL WNetGetCaps(WORD);                               /* USER.513 */
extern WORD FAR PASCAL WNetConnectionDialog(HWND, WORD);                /* USER.527 */
extern WORD FAR PASCAL WNetBrowseDialog(HWND, WORD, LPSTR);             /* USER.515 */
extern WORD FAR PASCAL WNetGetError(WORD FAR *);                        /* USER.519 */
extern WORD FAR PASCAL WNetGetErrorText(WORD, LPSTR, UINT FAR *);       /* USER.520 */
#define CAP_NETTYPE    2
#define CAP_CONNECTION 6
#define CON_RESTORE    0x0020
#define CAP_DIALOG     8
#define DLG_CAP_CONNECTION 0x0040
#define WNTYPE_PRINTER 3

static const char s_network[] = "Network", s_previous[] = "Previous", s_ini[] = "CONTROL.INI";
static const char s_hlp[] = "PRINTMAN.HLP";
#define HC_NETCONNECT  13021L           /* PRINTMAN.HLP's topics (observed) */
#define HC_NETPREVIOUS 13032L

/** @brief A box with a network function's error: the driver's words for a
 * network error, else Control Panel's. */
static void net_box(HWND dlg, WORD err)
{
    char s[300], t[24];
    WORD code;
    UINT n = sizeof s;
    s[0] = 0;
    if (err != WN_NET_ERROR || WNetGetError(&code) || WNetGetErrorText(code, s, &n) || !s[0])
        if (!LoadString(g_hinst, IDS_PR_WN + err, s, sizeof s))
            LoadString(g_hinst, IDS_PR_WN + WN_NOT_CONNECTED, s, sizeof s);
    LoadString(g_hinst, IDS_PR_NETERROR, t, sizeof t);
    MessageBox(dlg, s, t, MB_OK | MB_ICONSTOP);
}

/** @brief Enables Connect and Previous; the default button. */
static void buttons(HWND dlg)
{
    char s[8];
    HWND c = GetDlgItem(dlg, IDC_NC_CONNECT);
    BOOL can = GetWindowTextLength(GetDlgItem(dlg, IDC_NC_PATH)) &&
               SendDlgItemMessage(dlg, IDC_NC_PORT, CB_GETCURSEL, 0, 0) != CB_ERR;
    EnableWindow(c, can);
    SendMessage(c, BM_SETSTYLE, can ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
    SendDlgItemMessage(dlg, IDOK, BM_SETSTYLE, can ? BS_PUSHBUTTON : BS_DEFPUSHBUTTON, TRUE);
    SendMessage(dlg, DM_SETDEFID, can ? IDC_NC_CONNECT : IDOK, 0);
    EnableWindow(GetDlgItem(dlg, IDC_NC_PREVIOUS), GetPrivateProfileString(s_previous, NULL, "", s, sizeof s, s_ini) != 0);
    EnableWindow(GetDlgItem(dlg, IDC_NC_DISCONNECT), SendDlgItemMessage(dlg, IDC_NC_LIST, LB_GETCOUNT, 0, 0) > 0);
}

/** @brief The connections there are, and the ports without one. */
static void fill(HWND dlg)
{
    HWND list = GetDlgItem(dlg, IDC_NC_LIST), port = GetDlgItem(dlg, IDC_NC_PORT);
    char s[100], path[80];
    int i;
    SendMessage(list, LB_RESETCONTENT, 0, 0);
    SendMessage(port, CB_RESETCONTENT, 0, 0);
    for (i = 1; i <= 3; i++) {
        char dev[8];
        UINT n = sizeof path;
        wsprintf(dev, "LPT%d:", i);
        if (WNetGetConnection(dev, path, &n))
            SendMessage(port, CB_ADDSTRING, 0, (LPARAM)(LPSTR)dev);
        else {
            wsprintf(s, "%s   %s", (LPSTR)dev, (LPSTR)path);
            SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
        }
    }
    SendMessage(list, LB_SETCURSEL, 0, 0);
    SendMessage(port, CB_SETCURSEL, 0, 0);
    buttons(dlg);
}

/** @brief Connect. */
static void connect(HWND dlg)
{
    char path[80], pass[40], port[8];
    WORD err;
    GetDlgItemText(dlg, IDC_NC_PATH, path, sizeof path);
    GetDlgItemText(dlg, IDC_NC_PASSWORD, pass, sizeof pass);
    GetDlgItemText(dlg, IDC_NC_PORT, port, sizeof port);
    port[4] = 0;                        /* (without its colon) */
    err = WNetAddConnection(path, pass, port);
    if (err) {
        if (err != WN_CANCEL)
            net_box(dlg, err);
        return;
    }
    if (!(WNetGetCaps(CAP_CONNECTION) & CON_RESTORE))
        WriteProfileString(s_network, port, path);
    WritePrivateProfileString(s_previous, path, "", s_ini);
    SetDlgItemText(dlg, IDC_NC_PASSWORD, "");
    fill(dlg);
    SendMessage(dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(dlg, IDOK), TRUE);
}

/** @brief Disconnect. */
static void disconnect(HWND dlg)
{
    HWND list = GetDlgItem(dlg, IDC_NC_LIST);
    char s[100], path[80], t[32];
    int k = (int)SendMessage(list, LB_GETCURSEL, 0, 0);
    BOOL force = FALSE;
    UINT n = sizeof path;
    WORD err;
    if (k == LB_ERR || SendMessage(list, LB_GETTEXTLEN, k, 0) >= sizeof s)
        return;
    SendMessage(list, LB_GETTEXT, k, (LPARAM)(LPSTR)s);
    s[4] = 0;                           /* "LPT2" */
    WNetGetConnection(s, path, &n);
    while ((err = WNetCancelConnection(s, force)) == WN_OPEN_FILES) {
        char q[200];
        LoadString(g_hinst, IDS_PR_NETFILES, q, sizeof q);
        LoadString(g_hinst, IDS_CONTROLPANEL, t, sizeof t);
        if (MessageBox(dlg, q, t, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
            return;
        force = TRUE;
    }
    if (err) {
        net_box(dlg, err);
        return;
    }
    WriteProfileString(s_network, s, NULL);
    fill(dlg);
    if (k >= (int)SendMessage(list, LB_GETCOUNT, 0, 0))
        k--;
    SendMessage(list, LB_SETCURSEL, k, 0);
    SendMessage(dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(dlg, IDC_NC_PATH), TRUE);
    buttons(dlg);
}

/** @brief The network paths of Previous. @return how many */
static int previous(HWND list)
{
    HGLOBAL h = GlobalAlloc(GHND, 2048);
    LPSTR p = h ? GlobalLock(h) : NULL, k;
    int n = 0;
    if (!p)
        return 0;
    GetPrivateProfileString(s_previous, NULL, "", p, 2048, s_ini);
    for (k = p; *k; k += lstrlen(k) + 1, n++)
        SendMessage(list, LB_ADDSTRING, 0, (LPARAM)k);
    GlobalUnlock(h);
    GlobalFree(h);
    return n;
}

static char chosen[80];                 /* Previous' choice */

/** @brief Previous Network Connections. */
BOOL FAR PASCAL __loadds PreviousProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND list = GetDlgItem(dlg, IDC_NC_PREVIOUS);
    int k;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        previous(list);
        SendMessage(list, LB_SETCURSEL, 0, 0);
        return TRUE;
    case WM_COMMAND:
        k = (int)SendMessage(list, LB_GETCURSEL, 0, 0);
        switch (wp) {
        case IDC_NC_PREVIOUS:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDOK:
            if (k != LB_ERR && SendMessage(list, LB_GETTEXTLEN, k, 0) < sizeof chosen)
                SendMessage(list, LB_GETTEXT, k, (LPARAM)(LPSTR)chosen);
            EndDialog(dlg, k != LB_ERR ? IDOK : IDCANCEL);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_NC_DELETE:
            if (k != LB_ERR && SendMessage(list, LB_GETTEXTLEN, k, 0) < sizeof chosen) {
                SendMessage(list, LB_GETTEXT, k, (LPARAM)(LPSTR)chosen);
                WritePrivateProfileString(s_previous, chosen, NULL, s_ini);
                SendMessage(list, LB_DELETESTRING, k, 0);
                if (k >= (int)SendMessage(list, LB_GETCOUNT, 0, 0))
                    k--;
                SendMessage(list, LB_SETCURSEL, k, 0);
                SetFocus(list);
            }
            return TRUE;
        case IDC_HELP:
            WinHelp(dlg, s_hlp, HELP_CONTEXT, HC_NETPREVIOUS);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief Printers - Network Connections. */
BOOL FAR PASCAL __loadds NetConnectProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char path[80];
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        SendDlgItemMessage(dlg, IDC_NC_PATH, EM_LIMITTEXT, sizeof path - 1, 0);
        SendDlgItemMessage(dlg, IDC_NC_PASSWORD, EM_LIMITTEXT, 39, 0);
        fill(dlg);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_NC_PATH:
            if (HIWORD(lp) == EN_CHANGE)
                buttons(dlg);
            return TRUE;
        case IDC_NC_PORT:
            if (HIWORD(lp) == CBN_SELCHANGE)
                buttons(dlg);
            return TRUE;
        case IDC_NC_CONNECT:
            connect(dlg);
            return TRUE;
        case IDC_NC_PREVIOUS:
            if (cpl_dialog(dlg, DLG_NETPREVIOUS, PreviousProc) == IDOK)
                SetDlgItemText(dlg, IDC_NC_PATH, chosen);
            buttons(dlg);
            return TRUE;
        case IDC_NC_BROWSE: {
            char s[128];
            WORD err;
            s[0] = 0;
            err = WNetBrowseDialog(dlg, WNTYPE_PRINTER, s);
            if (!err)
                SetDlgItemText(dlg, IDC_NC_PATH, s);
            else if (err != WN_CANCEL)
                net_box(dlg, err);
            return TRUE;
        }
        case IDC_NC_DISCONNECT:
            disconnect(dlg);
            return TRUE;
        case IDC_HELP:
            WinHelp(dlg, s_hlp, HELP_CONTEXT, HC_NETCONNECT);
            return TRUE;
        case IDOK:
        case IDCANCEL:
            EndDialog(dlg, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief The connections of the network's printers; a box without a network. */
void printers_network(HWND parent)
{
    if (!WNetGetCaps(CAP_NETTYPE)) {
        prn_box(parent, IDS_PR_NONET, NULL);
        return;
    }
    if ((WNetGetCaps(CAP_DIALOG) & DLG_CAP_CONNECTION) &&
        WNetConnectionDialog(parent, WNTYPE_PRINTER) != WN_NOT_SUPPORTED)
        return;
    cpl_dialog(parent, DLG_NETCONNECT, NetConnectProc);
}
