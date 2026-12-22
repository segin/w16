/**
 * @file printers.c
 * @brief The Printers applet: the installed printers, the default one,
 * Connect, Setup, Remove and Use Print Manager (prnadd.c: Add).
 *
 * Observed on Windows 3.1 (tests/scripts/cpl/pr*.txt; ARCHITECTURE.md
 * 14.11):
 * - The list is WIN.INI [PrinterPorts]: "name=driver,port,select,retry
 *   [,port,select,retry]...", a line for each port. Closing the dialog,
 *   changed or not, writes that section and [devices] ("name=driver,port
 *   [,port]...") anew in the list's order (what only [devices] had is gone)
 *   and [windows] device= at the section's end, none without a default,
 *   and tells all windows "devices" and "windows" changed.
 * - The list's double click and Set As Default Printer choose the default.
 *   Removing it leaves none. The first line is selected after Remove; with
 *   no printer left the lower part opens. The first button reads Cancel
 *   until something was done, then Close.
 * - Setup: the driver's ExtDeviceMode (no DEVMODE, DM_PROMPT | DM_UPDATE),
 *   or its DeviceMode. Connect and Remove tell its DevInstall. A driver
 *   that is not there brings a box, and the change is made all the same.
 * - Connect: [ports]' keys, the LPTn: and COMn: with whether they are there
 *   (OpenComm). Device Not Selected is for LPT ports only, Transmission Retry for
 *   both, and both are rounded up to a multiple of 5 and must not be
 *   negative. Fast Printing off is [windows] DosPrint=yes.
 * - Use Print Manager is [windows] spooler=.
 * - 64h, CPlApplet's message for Print Manager and Setup: the same dialog
 *   without Use Print Manager; with both parameters 0 the lower part is
 *   open, the button reads Continue and there is a line of advice.
 */
#include "printers.h"
#include <drivinit.h>

typedef int (FAR PASCAL *EXTDM)(HWND, HINSTANCE, LPDEVMODE, LPSTR, LPSTR, LPDEVMODE, LPSTR, WORD);
typedef void (FAR PASCAL *DEVM)(HWND, HINSTANCE, LPSTR, LPSTR);
typedef int (FAR PASCAL *DEVINST)(HWND, LPSTR, LPSTR, LPSTR);

/* USER's calls to the network driver (Windows 3.1 DDK) */
#define WNNC_DIALOG 8
#define WNNC_DLG_CONNECTION 0x0040
#define WNTYPE_PRINTER 2
extern WORD FAR PASCAL WNetGetCaps(WORD);               /* USER.513 */
extern WORD FAR PASCAL WNetConnectionDialog(HWND, WORD);        /* USER.527 */

PRINTER FAR *g_prn;
static HGLOBAL prn_mem;
static int def = -1;                    /* the default printer, -1 none */
static BOOL running;
static int mode;                        /* MODE_* */
#define MODE_PANEL  0
#define MODE_PLAIN  1                   /* 64h with 1, 1 */
#define MODE_FIRST  2                   /* 64h: the lower part open */
#define WM_SHOWN    (WM_USER + 100)
static BOOL open_;                      /* the lower part is */

static const char s_windows[] = "windows", s_devices[] = "devices", s_pports[] = "PrinterPorts";

/** @brief lstrcpyn for far strings. */
void prn_far(char FAR *d, LPCSTR s, int size)
{
    while (--size > 0 && *s)
        *d++ = *s++;
    *d = 0;
}

/** @brief A box of Control Panel's: text's string, arg in it. */
void prn_box(HWND owner, int text, LPCSTR arg)
{
    char f[300], t[360], title[32];
    LoadString(g_hinst, text, f, sizeof f);
    LoadString(g_hinst, IDS_CONTROLPANEL, title, sizeof title);
    wsprintf(t, f, arg);
    MessageBox(owner, t, title, MB_OK | MB_ICONINFORMATION);
}

/* ---- the list ---- */

/** @brief The next comma-separated part of a value, blanks round it gone. */
static void part(char **pp, char *d, int size)
{
    char *p = *pp;
    int n = 0;
    while (*p == ' ')
        p++;
    for (; *p && *p != ','; p++)
        if (n < size - 1)
            d[n++] = *p;
    while (n && d[n - 1] == ' ')
        n--;
    d[n] = 0;
    *pp = *p ? p + 1 : p;
}

/** @brief A name and port as the dialog shows them. */
static void label(const PRINTER FAR *p, char *s)
{
    char f[16];
    LoadString(g_hinst, IDS_PR_ON, f, sizeof f);
    wsprintf(s, f, (LPSTR)p->name, (LPSTR)p->port);
}

/** @brief Puts p into the table and the list box. @return its number, -1 */
int prn_add(HWND dlg, const PRINTER *p)
{
    char s[PR_NAME + PR_PORT + 16];
    int i, k;
    for (i = 0; i < PR_MAX && g_prn[i].used; i++)
        ;
    if (i == PR_MAX)
        return -1;
    g_prn[i] = *p;
    g_prn[i].used = TRUE;
    label(&g_prn[i], s);
    k = (int)SendDlgItemMessage(dlg, IDC_PR_INSTALLED, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
    SendDlgItemMessage(dlg, IDC_PR_INSTALLED, LB_SETITEMDATA, k, i);
    return i;
}

/** @brief The first printer called name; -1 none. */
int prn_find(LPCSTR name)
{
    int i;
    for (i = 0; i < PR_MAX; i++)
        if (g_prn[i].used && !lstrcmpi(g_prn[i].name, name))
            return i;
    return -1;
}

/** @brief Is a printer of that name on that port? */
BOOL prn_on_port(LPCSTR name, LPCSTR port)
{
    int i;
    for (i = 0; i < PR_MAX; i++)
        if (g_prn[i].used && !lstrcmpi(g_prn[i].name, name) && !lstrcmpi(g_prn[i].port, port))
            return TRUE;
    return FALSE;
}

/** @brief The line of the list box a printer has; -1 none. */
static int line_of(HWND dlg, int prn)
{
    HWND lb = GetDlgItem(dlg, IDC_PR_INSTALLED);
    int i, n = (int)SendMessage(lb, LB_GETCOUNT, 0, 0);
    for (i = 0; i < n; i++)
        if ((int)SendMessage(lb, LB_GETITEMDATA, i, 0) == prn)
            return i;
    return -1;
}

/** @brief The selected printer; -1 none. */
static int selected(HWND dlg)
{
    HWND lb = GetDlgItem(dlg, IDC_PR_INSTALLED);
    int k = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
    return k < 0 ? -1 : (int)SendMessage(lb, LB_GETITEMDATA, k, 0);
}

/** @brief Selects a printer's line. */
static void select(HWND dlg, int prn)
{
    SendDlgItemMessage(dlg, IDC_PR_INSTALLED, LB_SETCURSEL, line_of(dlg, prn), 0);
}

/** @brief Reads WIN.INI: the list and the default. */
static void load(HWND dlg)
{
    HGLOBAL h = cpl_section_keys(NULL, s_pports);
    char FAR *k;
    char v[256], *p, t[16], port[PR_PORT];
    PRINTER e;
    long n;
    int i;
    def = -1;
    if (h) {
        for (k = GlobalLock(h); *k; k += lstrlen(k) + 1) {
            GetProfileString(s_pports, k, "", v, sizeof v);
            prn_far(e.name, k, sizeof e.name);
            p = v;
            part(&p, e.driver, sizeof e.driver);
            while (*p) {
                part(&p, e.port, sizeof e.port);
                part(&p, t, sizeof t);
                e.select = cpl_atol(t, &n) ? (int)n : 15;
                part(&p, t, sizeof t);
                e.retry = cpl_atol(t, &n) ? (int)n : 45;
                if (e.port[0])
                    prn_add(dlg, &e);
            }
        }
        GlobalUnlock(h);
        GlobalFree(h);
    }
    GetProfileString(s_windows, "device", "", v, sizeof v);
    p = v;
    part(&p, e.name, sizeof e.name);
    part(&p, e.driver, sizeof e.driver);
    part(&p, port, sizeof port);
    for (i = 0; e.name[0] && i < PR_MAX; i++)
        if (g_prn[i].used && !lstrcmpi(g_prn[i].name, e.name) && !lstrcmpi(g_prn[i].port, port))
            def = i;
}

/** @brief Writes both sections and the default, and says so. */
static void save(HWND dlg)
{
    static char ports[512], devs[512];
    HWND lb = GetDlgItem(dlg, IDC_PR_INSTALLED);
    int n = (int)SendMessage(lb, LB_GETCOUNT, 0, 0), i, k;
    WriteProfileString(s_pports, NULL, NULL);
    WriteProfileString(s_devices, NULL, NULL);
    for (i = 0; i < n; i++) {
        PRINTER FAR *p = &g_prn[(int)SendMessage(lb, LB_GETITEMDATA, i, 0)];
        for (k = 0; k < i; k++)         /* its other ports: written already */
            if (!lstrcmpi(g_prn[(int)SendMessage(lb, LB_GETITEMDATA, k, 0)].name, p->name))
                break;
        if (k < i)
            continue;
        lstrcpy(ports, p->driver);
        lstrcpy(devs, p->driver);
        for (k = i; k < n; k++) {
            PRINTER FAR *q = &g_prn[(int)SendMessage(lb, LB_GETITEMDATA, k, 0)];
            if (lstrcmpi(q->name, p->name) || lstrlen(ports) + lstrlen(q->port) + 16 > (int)sizeof ports)
                continue;
            wsprintf(ports + lstrlen(ports), ",%s,%d,%d", (LPSTR)q->port, q->select, q->retry);
            wsprintf(devs + lstrlen(devs), ",%s", (LPSTR)q->port);
        }
        WriteProfileString(s_pports, p->name, ports);
        WriteProfileString(s_devices, p->name, devs);
    }
    WriteProfileString(s_windows, "device", NULL);
    if (def >= 0) {
        PRINTER FAR *p = &g_prn[def];
        wsprintf(devs, "%s,%s,%s", (LPSTR)p->name, (LPSTR)p->driver, (LPSTR)p->port);
        WriteProfileString(s_windows, "device", devs);
    }
    SendMessage(HWND_BROADCAST, WM_WININICHANGE, 0, (LPARAM)(LPSTR)s_devices);
    SendMessage(HWND_BROADCAST, WM_WININICHANGE, 0, (LPARAM)(LPSTR)s_windows);
}

/* ---- the dialog's state ---- */

/** @brief The default printer's name in its box. */
static void show_default(HWND dlg)
{
    char s[PR_NAME + PR_PORT + 16];
    if (def >= 0)
        label(&g_prn[def], s);
    else
        LoadString(g_hinst, IDS_PR_NONE, s, sizeof s);
    SetDlgItemText(dlg, IDC_PR_DEFAULT, s);
}

/** @brief Something was done: the first button reads Close. */
void prn_changed(HWND dlg)
{
    char s[24];
    if (mode == MODE_FIRST)
        return;
    LoadString(g_hinst, IDS_CLOSE, s, sizeof s);
    SetDlgItemText(dlg, IDOK, s);
}

/** @brief The buttons for a selected printer: gray without any. */
static void buttons(HWND dlg)
{
    static const int ids[] = { IDC_PR_CONNECT, IDC_PR_SETUP, IDC_PR_REMOVE, IDC_PR_SETDEF };
    BOOL any = SendDlgItemMessage(dlg, IDC_PR_INSTALLED, LB_GETCOUNT, 0, 0) > 0;
    int i;
    for (i = 0; i < 4; i++)
        EnableWindow(GetDlgItem(dlg, ids[i]), any);
}

/**
 * @brief The dialog's height: as far down as what it shows.
 * @param id the last control
 * @param over its top (the control is below the edge), else its bottom and
 * some room
 */
static void height(HWND dlg, int id, BOOL over)
{
    RECT w, c, m;
    GetWindowRect(dlg, &w);
    GetWindowRect(GetDlgItem(dlg, id), &c);
    SetRect(&m, 0, 0, 0, 10);
    MapDialogRect(dlg, &m);
    SetWindowPos(dlg, NULL, 0, 0, w.right - w.left, (over ? c.top : c.bottom + m.bottom + 1) - w.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/** @brief Enter's button: Install while the list of printers has the focus,
 * else the first one. */
static void enter_button(HWND dlg, int id)
{
    SendMessage(dlg, DM_SETDEFID, id, 0);
    SendDlgItemMessage(dlg, id == IDOK ? IDC_PR_INSTALL : IDOK, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
    SendDlgItemMessage(dlg, id, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
}

/** @brief Add: the lower part with the list of printers. */
static void open_list(HWND dlg)
{
    HWND lb = GetDlgItem(dlg, IDC_PR_LIST);
    if (!open_) {
        HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
        BOOL ok = prn_list(dlg, lb);
        SetCursor(old);
        if (!ok) {
            prn_box(dlg, IDS_PR_NOINF, NULL);
            return;
        }
        open_ = TRUE;
        EnableWindow(lb, TRUE);
        EnableWindow(GetDlgItem(dlg, IDC_PR_INSTALL), TRUE);
        EnableWindow(GetDlgItem(dlg, IDC_PR_ADD), FALSE);
        if (mode == MODE_FIRST)
            height(dlg, IDC_PR_ADVICE, FALSE);
        else
            height(dlg, IDC_PR_LIST, FALSE);
    }
    SetFocus(lb);
    if (SendMessage(lb, LB_GETCURSEL, 0, 0) == LB_ERR)
        SendMessage(lb, LB_SETCURSEL, 0, 0);
}

/* ---- the driver ---- */

/** @brief Loads a printer's driver; a box when it is not there. */
static HINSTANCE load_driver(HWND owner, const PRINTER FAR *p)
{
    char f[PR_DRIVER + 8];
    UINT old;
    HINSTANCE h;
    wsprintf(f, "%s.DRV", (LPSTR)p->driver);
    old = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    h = LoadLibrary(f);
    SetErrorMode(old);
    if (h < HINSTANCE_ERROR) {
        prn_box(owner, IDS_PR_NODRIVER, p->driver);
        return NULL;
    }
    return h;
}

/** @brief Tells the driver of a printer added, moved or removed (from or to
 * NULL): its DevInstall, when it has one. */
void prn_devinstall(HWND owner, const PRINTER *p, LPCSTR from, LPCSTR to)
{
    HINSTANCE h = load_driver(owner, p);
    DEVINST f;
    if (!h)
        return;
    if ((f = (DEVINST)GetProcAddress(h, "DevInstall")) != NULL)
        f(owner, (LPSTR)p->name, (LPSTR)from, (LPSTR)to);
    FreeLibrary(h);
}

/** @brief Setup: the driver's own dialog. */
static void setup(HWND dlg, int prn)
{
    PRINTER p = g_prn[prn];
    HINSTANCE h = load_driver(dlg, &p);
    EXTDM e;
    DEVM m;
    if (!h)
        return;
    if ((e = (EXTDM)GetProcAddress(h, "ExtDeviceMode")) != NULL)
        e(dlg, h, NULL, p.name, p.port, NULL, NULL, DM_PROMPT | DM_UPDATE);
    else if ((m = (DEVM)GetProcAddress(h, "DeviceMode")) != NULL)
        m(dlg, h, p.name, p.port);
    FreeLibrary(h);
}

/* ---- Connect ---- */

static int conn;                        /* the printer being connected */

/** @brief The number of an LPTn: or COMn: port. @return 0 if port is none */
static int port_number(LPCSTR port, const char *kind)
{
    int i;
    for (i = 0; i < 3; i++)
        if ((char)(WORD)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)port[i]) != kind[i])
            return 0;
    return port[3] >= '1' && port[3] <= '9' && port[4] == ':' && !port[5] ? port[3] - '0' : 0;
}

/** @brief Is a COMn or LPTn there? The communications driver opens it (3.1
 * calls one present that the BIOS did not find: COM3 on DOSBox-X). */
static BOOL port_there(LPCSTR dev)
{
    int h = OpenComm(dev, 64, 64);
    if (h >= 0)
        CloseComm(h);
    return h >= 0 || h == IE_OPEN;
}

/** @brief Fills Connect's list with [ports] and what each port is. */
static void fill_ports(HWND lb)
{
    HGLOBAL h = cpl_section_keys(NULL, "ports");
    char FAR *k;
    char s[PR_PORT + 80], net[64], dev[8];
    int lpt, com, i;
    UINT n;
    if (!h)
        return;
    for (k = GlobalLock(h); *k; k += lstrlen(k) + 1) {
        prn_far(s, k, PR_PORT);
        lstrcat(s, "\t");
        lpt = port_number(k, "LPT");
        com = port_number(k, "COM");
        if (lpt || com) {
            net[0] = 0;
            n = sizeof net;
            prn_far(dev, k, 5);         /* LPT1, without the colon */
            if (!lpt || !WNetGetCaps(WNNC_DIALOG) || WNetGetConnection(dev, net, &n) || !net[0])
                LoadString(g_hinst, port_there(dev) ? IDS_PR_LOCAL : IDS_PR_ABSENT, net, sizeof net);
            lstrcat(s, net);
        }
        i = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
        if (!lstrcmpi(k, g_prn[conn].port))
            SendMessage(lb, LB_SETCURSEL, i, 0);
    }
    GlobalUnlock(h);
    GlobalFree(h);
}

/** @brief The port selected in Connect. @return FALSE without one */
static BOOL chosen(HWND dlg, char *port)
{
    char s[PR_PORT + 80];
    int k = (int)SendDlgItemMessage(dlg, IDC_CN_PORTS, LB_GETCURSEL, 0, 0), i;
    if (k < 0)
        return FALSE;
    SendDlgItemMessage(dlg, IDC_CN_PORTS, LB_GETTEXT, k, (LPARAM)(LPSTR)s);
    for (i = 0; s[i] && s[i] != '\t' && i < PR_PORT - 1; i++)
        port[i] = s[i];
    port[i] = 0;
    return TRUE;
}

/** @brief The timeouts and Settings for the kind of port selected. */
static void port_kind(HWND dlg)
{
    char port[PR_PORT];
    BOOL any = chosen(dlg, port);
    BOOL lpt = any && port_number(port, "LPT"), com = any && port_number(port, "COM");
    EnableWindow(GetDlgItem(dlg, IDC_CN_SELLABEL), lpt);
    EnableWindow(GetDlgItem(dlg, IDC_CN_SELECT), lpt);
    EnableWindow(GetDlgItem(dlg, IDC_CN_RETLABEL), lpt || com);
    EnableWindow(GetDlgItem(dlg, IDC_CN_RETRY), lpt || com);
    EnableWindow(GetDlgItem(dlg, IDC_CN_SETTINGS), com);
}

/** @brief A timeout field, rounded up to a multiple of 5.
 * @return FALSE, the field selected, when it is no number from 0 up */
static BOOL timeout(HWND dlg, int id, int *v)
{
    char s[16];
    long n;
    GetDlgItemText(dlg, id, s, sizeof s);
    if (!cpl_atol(s, &n) || n < 0) {
        prn_box(dlg, IDS_PR_NUMBERS, NULL);
        SetFocus(GetDlgItem(dlg, id));
        SendDlgItemMessage(dlg, id, EM_SETSEL, 0, MAKELPARAM(0, -1));
        return FALSE;
    }
    *v = ((int)n + 4) / 5 * 5;
    return TRUE;
}

BOOL FAR PASCAL __loadds ConnectProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char port[PR_PORT];
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG: {
        PRINTER p = g_prn[conn];
        SetDlgItemText(dlg, IDC_CN_NAME, p.name);
        fill_ports(GetDlgItem(dlg, IDC_CN_PORTS));
        SendDlgItemMessage(dlg, IDC_CN_SELECT, EM_LIMITTEXT, 3, 0);
        SendDlgItemMessage(dlg, IDC_CN_RETRY, EM_LIMITTEXT, 3, 0);
        SetDlgItemInt(dlg, IDC_CN_SELECT, p.select, TRUE);
        SetDlgItemInt(dlg, IDC_CN_RETRY, p.retry, TRUE);
        GetProfileString(s_windows, "DosPrint", "no", port, sizeof port);
        CheckDlgButton(dlg, IDC_CN_FAST, lstrcmpi(port, "yes") != 0);
        EnableWindow(GetDlgItem(dlg, IDC_CN_NETWORK), WNetGetCaps(WNNC_DIALOG) & WNNC_DLG_CONNECTION);
        port_kind(dlg);
        return TRUE;
    }
    case WM_COMMAND:
        switch (wp) {
        case IDC_CN_PORTS:
            if (HIWORD(lp) == LBN_SELCHANGE)
                port_kind(dlg);
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDOK: {
            int sel, ret;
            PRINTER p = g_prn[conn];
            if (!chosen(dlg, port)) {
                EndDialog(dlg, IDCANCEL);
                return TRUE;
            }
            if (!timeout(dlg, IDC_CN_SELECT, &sel) || !timeout(dlg, IDC_CN_RETRY, &ret))
                return TRUE;
            WriteProfileString(s_windows, "DosPrint", IsDlgButtonChecked(dlg, IDC_CN_FAST) ? "no" : "yes");
            prn_devinstall(dlg, &p, p.port, port);
            prn_far(g_prn[conn].port, port, PR_PORT);
            g_prn[conn].select = sel;
            g_prn[conn].retry = ret;
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_CN_SETTINGS:
            if (chosen(dlg, port) && port_number(port, "COM"))
                port_settings(dlg, port_number(port, "COM") - 1);
            return TRUE;
        case IDC_CN_NETWORK:
            WNetConnectionDialog(dlg, WNTYPE_PRINTER);
            SendDlgItemMessage(dlg, IDC_CN_PORTS, LB_RESETCONTENT, 0, 0);
            fill_ports(GetDlgItem(dlg, IDC_CN_PORTS));
            port_kind(dlg);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_CONNECT);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief Connect: the printer's line anew under its new port. */
static void connect(HWND dlg, int prn)
{
    HWND lb = GetDlgItem(dlg, IDC_PR_INSTALLED);
    char s[PR_NAME + PR_PORT + 16];
    int k;
    conn = prn;
    if (cpl_dialog(dlg, DLG_CONNECT, ConnectProc) != IDOK)
        return;
    SendMessage(lb, LB_DELETESTRING, line_of(dlg, prn), 0);
    label(&g_prn[prn], s);
    k = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
    SendMessage(lb, LB_SETITEMDATA, k, prn);
    SendMessage(lb, LB_SETCURSEL, k, 0);
    show_default(dlg);
    prn_changed(dlg);
}

/* ---- Printers ---- */

/** @brief Remove, asked for first. */
static void remove_printer(HWND dlg, int prn)
{
    HWND lb = GetDlgItem(dlg, IDC_PR_INSTALLED);
    PRINTER p = g_prn[prn];
    char f[80], t[140], title[32];
    LoadString(g_hinst, IDS_PR_REMOVEQ, f, sizeof f);
    LoadString(g_hinst, IDS_CONTROLPANEL, title, sizeof title);
    wsprintf(t, f, (LPSTR)p.name);
    if (MessageBox(dlg, t, title, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
        return;
    SendMessage(lb, LB_DELETESTRING, line_of(dlg, prn), 0);
    g_prn[prn].used = FALSE;
    if (def == prn)
        def = -1;
    SendMessage(lb, LB_SETCURSEL, 0, 0);
    show_default(dlg);
    prn_changed(dlg);
    prn_devinstall(dlg, &p, p.port, NULL);
    buttons(dlg);
    if (SendMessage(lb, LB_GETCOUNT, 0, 0) <= 0)
        open_list(dlg);
}

/** @brief The dialog as it starts. @return FALSE: the focus is set */
static BOOL start(HWND dlg)
{
    char s[24];
    open_ = FALSE;
    load(dlg);
    show_default(dlg);
    select(dlg, def >= 0 ? def : (int)SendDlgItemMessage(dlg, IDC_PR_INSTALLED, LB_GETITEMDATA, 0, 0));
    GetProfileString(s_windows, "spooler", "yes", s, sizeof s);
    CheckDlgButton(dlg, IDC_PR_PRINTMAN, lstrcmpi(s, "no") != 0);
    if (mode != MODE_PANEL) {
        ShowWindow(GetDlgItem(dlg, IDC_PR_PRINTMAN), SW_HIDE);
        EnableWindow(GetDlgItem(dlg, IDC_PR_PRINTMAN), FALSE);
    }
    if (mode == MODE_FIRST) {
        LoadString(g_hinst, IDS_PR_CONTINUE, s, sizeof s);
        SetDlgItemText(dlg, IDOK, s);
    }
    EnableWindow(GetDlgItem(dlg, IDC_PR_LIST), FALSE);
    EnableWindow(GetDlgItem(dlg, IDC_PR_INSTALL), FALSE);
    buttons(dlg);
    height(dlg, IDC_PR_LISTLABEL, TRUE);
    PostMessage(dlg, WM_SHOWN, 0, 0);
    return FALSE;
}

BOOL FAR PASCAL __loadds PrintersProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int prn;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        return start(dlg);
    case WM_SHOWN:                      /* on the screen: only then does a list box
                                           draw its focus rectangle, and a box
                                           comes over the dialog */
        ShowWindow(dlg, SW_SHOW);
        UpdateWindow(dlg);
        prn = selected(dlg);
        SetFocus(GetDlgItem(dlg, IDC_PR_INSTALLED));
        if (prn >= 0)
            select(dlg, prn);
        if (mode == MODE_FIRST || prn < 0)
            open_list(dlg);
        return TRUE;
    case WM_COMMAND:
        prn = selected(dlg);
        switch (wp) {
        case IDC_PR_INSTALLED:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDC_PR_SETDEF:
            if (prn >= 0) {
                def = prn;
                show_default(dlg);
                prn_changed(dlg);
            }
            return TRUE;
        case IDC_PR_PRINTMAN:
            WriteProfileString(s_windows, "spooler",
                               IsDlgButtonChecked(dlg, IDC_PR_PRINTMAN) ? "yes" : "no");
            prn_changed(dlg);
            return TRUE;
        case IDC_PR_CONNECT:
            if (prn >= 0)
                connect(dlg, prn);
            return TRUE;
        case IDC_PR_SETUP:
            if (prn >= 0) {
                setup(dlg, prn);
                prn_changed(dlg);
            }
            return TRUE;
        case IDC_PR_REMOVE:
            if (prn >= 0)
                remove_printer(dlg, prn);
            return TRUE;
        case IDC_PR_ADD:
            open_list(dlg);
            return TRUE;
        case IDC_PR_LIST:
            if (HIWORD(lp) == LBN_SETFOCUS)
                enter_button(dlg, IDC_PR_INSTALL);
            else if (HIWORD(lp) == LBN_KILLFOCUS)
                enter_button(dlg, IDOK);
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDC_PR_INSTALL: {
            int k = (int)SendDlgItemMessage(dlg, IDC_PR_LIST, LB_GETCURSEL, 0, 0);
            if (k < 0)
                return TRUE;
            prn_install(dlg, k - 1);
            if (def < 0) {              /* the first one is the default */
                def = selected(dlg);
                show_default(dlg);
            }
            buttons(dlg);
            return TRUE;
        }
        case IDOK:
        case IDCANCEL:
            save(dlg);
            EndDialog(dlg, wp);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_PRINTERS);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/** @brief Runs the dialog in one of its modes, once at a time. */
static void run(HWND parent, int m)
{
    int i;
    if (running) {
        prn_box(parent, IDS_PR_OPEN, NULL);
        return;
    }
    prn_mem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)PR_MAX * sizeof(PRINTER));
    if (!prn_mem) {
        prn_box(parent, IDS_NOMEM, NULL);
        return;
    }
    g_prn = (PRINTER FAR *)GlobalLock(prn_mem);
    for (i = 0; i < PR_MAX; i++)
        g_prn[i].used = FALSE;
    running = TRUE;
    mode = m;
    cpl_dialog(parent, DLG_PRINTERS, PrintersProc);
    running = FALSE;
    prn_list_free();
    GlobalUnlock(prn_mem);
    GlobalFree(prn_mem);
    g_prn = NULL;
}

/** @brief The applet. */
void printers_applet(HWND parent)
{
    run(parent, MODE_PANEL);
}

/** @brief CPlApplet's 64h: Print Manager's Printer Setup, and Setup's. */
void printers_message(HWND parent, LPARAM l1, LPARAM l2)
{
    run(parent, l1 == 1 && LOWORD(l2) == 1 ? MODE_PLAIN : MODE_FIRST);
}

/** @brief CPlApplet's 65h: the connections to network printers. */
void printers_network(HWND parent)
{
    if (WNetGetCaps(WNNC_DIALOG) & WNNC_DLG_CONNECTION)
        WNetConnectionDialog(parent, WNTYPE_PRINTER);
    else
        prn_box(parent, IDS_PR_NONET, NULL);
}
