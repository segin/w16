/*
 * main.c - MAIN.CPL's CPlApplet, the applet table and the cpArrow control.
 *
 * Observed on Windows 3.1 with Control Panel's calls logged (the CP1
 * probe, ARCHITECTURE.md 14): the names and descriptions are string
 * resources; both CPL_NEWINQUIRE and CPL_INQUIRE are answered, the first
 * with the applet's help topic (F1 on its icon, scenario cthelp). The
 * Mouse applet's icon and texts are the mouse driver's when it has an
 * applet; Network is there only with a network driver that has a type
 * (WNetGetCaps) and is that driver's own dialog. Each applet's dialog is
 * modal, owned by the window Control Panel passes (NULL from
 * "CONTROL MAIN.CPL").
 */
#include "maincpl.h"

/* USER's calls to the network driver (Windows 3.1 DDK) */
#define WNNC_NET_TYPE 2                 /* the network's type; 0 none */
extern WORD FAR PASCAL WNetGetCaps(WORD);       /* USER.513 */
extern WORD FAR PASCAL WNetDeviceMode(HWND);    /* USER.514 */

/* messages of MAIN.CPL's own, for Print Manager and Setup */
#define CPL_PRINTERS    100             /* the Printers dialog */
#define CPL_NETPRINTERS 101             /* its connections to the network */

HINSTANCE g_hinst;
UINT g_helpmsg;
static int applets = AP_COUNT - 1;      /* 10 with a network */

static const int name_ids[AP_COUNT] = {
    IDS_NAME_COLOR, IDS_NAME_FONTS, IDS_NAME_PORTS, IDS_NAME_MOUSE, IDS_NAME_DESKTOP,
    IDS_NAME_KEYBOARD, IDS_NAME_PRINTERS, IDS_NAME_INTL, IDS_NAME_DATETIME,
    IDS_NAME_NETWORK
};

int cpl_dialog(HWND parent, int id, DLGPROC proc)
{
    return DialogBox(g_hinst, MAKEINTRESOURCE(id), parent, proc);
}

/* observed (cphelp, cphelpco, cphelpfn: THELP standing in for WinHelp):
   each Help button asks HELP_CONTEXT of "control.hlp" with its dialog's
   topic (HC_* in maincpl.h); the applet never sends HELP_QUIT (Control
   Panel does, as it closes) */
void cpl_help(HWND dlg, DWORD topic)
{
    WinHelp(dlg, "control.hlp", HELP_CONTEXT, topic);
}

static void run(HWND parent, int applet)
{
    switch (applet) {
    case AP_COLOR:
        color_applet(parent);
        break;
    case AP_DESKTOP:
        desktop_applet(parent);
        break;
    case AP_MOUSE:
        mouse_applet(parent);
        break;
    case AP_KEYBOARD:
        keyboard_applet(parent);
        break;
    case AP_FONTS:
        fonts_applet(parent);
        break;
    case AP_PORTS:
        ports_applet(parent);
        break;
    case AP_INTL:
        intl_applet(parent);
        break;
    case AP_DATETIME:
        datetime_applet(parent);
        break;
    case AP_NETWORK:
        WNetDeviceMode(parent);
        break;
    case AP_PRINTERS:
        printers_applet(parent);
        break;
    }
}

/** @brief The Control Panel interface: nine applets, ten with a network. */
LONG FAR PASCAL __loadds CPlApplet(HWND hwnd, UINT msg, LPARAM l1, LPARAM l2)
{
    int i = (int)l1;
    switch (msg) {
    case CPL_INIT:
        g_helpmsg = RegisterWindowMessage("ShellHelp");
        applets = WNetGetCaps(WNNC_NET_TYPE) ? AP_COUNT : AP_COUNT - 1;
        return 1;
    case CPL_GETCOUNT:
        return applets;
    case CPL_INQUIRE: {
        LPCPLINFO p = (LPCPLINFO)l2;
        if (i < 0 || i >= applets)
            return 1;
        p->idIcon = IDI_APPLET + i;
        p->idName = name_ids[i];
        p->idInfo = IDS_INFO_COLOR + name_ids[i] - IDS_NAME_COLOR;
        p->lData = name_ids[i] - IDS_NAME_COLOR;
        return 0;
    }
    case CPL_NEWINQUIRE: {
        LPNEWCPLINFO p = (LPNEWCPLINFO)l2;
        int k;
        if (i < 0 || i >= applets)
            return 1;
        k = name_ids[i] - IDS_NAME_COLOR;
        if (i != AP_MOUSE || !mouse_inquire(hwnd, p)) {
            p->hIcon = LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_APPLET + i));
            LoadString(g_hinst, name_ids[i], p->szName, sizeof p->szName);
            LoadString(g_hinst, IDS_INFO_COLOR + k, p->szInfo, sizeof p->szInfo);
        }
        p->dwSize = sizeof *p;
        p->dwFlags = 0;
        p->dwHelpContext = HC_COLOR + k;
        p->lData = k;
        lstrcpy(p->szHelpFile, "control.hlp");
        return 0;
    }
    case CPL_PRINTERS:
        printers_message(hwnd, l1, l2);
        return 0;
    case CPL_NETPRINTERS:
        printers_network(hwnd);
        return 0;
    case CPL_DBLCLK:
        if (i >= 0 && i < applets)
            run(hwnd, i);
        return 0;
    }
    return 0;
}

int __cdecl __far cpl_libmain(HINSTANCE h)
{
    g_hinst = h;
    arrow_register(h);
    return 1;
}

int FAR PASCAL __loadds WEP(int exit)
{
    (void)exit;
    arrow_unregister(g_hinst);
    return 1;
}
