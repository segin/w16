/**
 * @file printers.h
 * @brief The Printers applet's definitions (printers.c, prnadd.c;
 * ARCHITECTURE.md 14.11). The IDs of what 3.1's window dumps show are its.
 */
#ifndef PRINTERS_H
#define PRINTERS_H

#include "maincpl.h"
#include "cplutil.h"
#include "cplinf.h"

#define DLG_PRINTERS    1
#define DLG_CONNECT     12
#define DLG_PRNUNLISTED 29
#define DLG_PRNDISK     30              /* a driver's file */
#define DLG_PRNDISK2    31              /* a disk with an OEMSETUP.INF */
#define DLG_PRNAGAIN    35
#define DLG_PRNBROWSE   38
#define DLG_NETCONNECT  60              /* prnnet.c */
#define DLG_NETPREVIOUS 61

/* Printers */
#define IDC_PR_INSTALLED 300
#define IDC_PR_LIST     301
#define IDC_PR_DEFAULT  302
#define IDC_PR_SETDEF   303
#define IDC_PR_ADD      304
#define IDC_PR_CONNECT  305
#define IDC_PR_SETUP    307
#define IDC_PR_REMOVE   308
#define IDC_PR_PRINTMAN 311
#define IDC_PR_INSTALL  312
#define IDC_PR_LISTLABEL 313
#define IDC_PR_ADVICE   323
/* Connect */
#define IDC_CN_PORTS    306
#define IDC_CN_SETTINGS 307
#define IDC_CN_NAME     314
#define IDC_CN_SELECT   315             /* Device Not Selected */
#define IDC_CN_RETRY    316             /* Transmission Retry */
#define IDC_CN_NETWORK  317
#define IDC_CN_SELLABEL 319
#define IDC_CN_RETLABEL 320
#define IDC_CN_FAST     321
/* Add Unlisted or Updated Printer, Install Driver, Install Printer */
#define IDC_UN_LIST     318
#define IDC_DK_PROMPT   4
#define IDC_DK_PATH     711
#define IDC_DK_BROWSE   120
#define IDC_AG_ICON     8
#define IDC_AG_CURRENT  7
#define IDC_AG_NEW      6
/* Network Connections */
#define IDC_NC_LIST     630
#define IDC_NC_PORT     634
#define IDC_NC_PATH     635
#define IDC_NC_PASSWORD 636
#define IDC_NC_CONNECT  637
#define IDC_NC_DISCONNECT 638
#define IDC_NC_BROWSE   640
#define IDC_NC_PREVIOUS 642             /* Previous..., and its dialog's list */
#define IDC_NC_DELETE   644

/* strings (w16's own numbers) */
#define IDS_PR_NONE     4200            /* No Default Printer */
#define IDS_PR_ON       4201            /* %s on %s */
#define IDS_PR_CONTINUE 4202
#define IDS_PR_REMOVEQ  4203
#define IDS_PR_NODRIVER 4204
#define IDS_PR_NUMBERS  4205
#define IDS_PR_NOINF    4206
#define IDS_PR_NONET    4207
#define IDS_PR_LOCAL    4208
#define IDS_PR_ABSENT   4209
#define IDS_PR_UNLISTED 4210
#define IDS_PR_ANYDISK  4211
#define IDS_PR_DISK     4212
#define IDS_PR_NOCOPY   4213
#define IDS_PR_OPEN     4214
#define IDS_PR_NETERROR 4215
#define IDS_PR_NETFILES 4216
#define IDS_PR_WN       4300            /* + WN_* */

/* CONTROL.HLP's topics (observed) */
#define HC_PRINTERS     0x1389
#define HC_CONNECT      0x1F4C
#define HC_PRNDISK      0x21FF
#define HC_PRNUNLISTED  0x1F5D
#define HC_PRNBROWSE    0x1F66

#define PR_NAME 40
#define PR_DRIVER 32
#define PR_PORT 80
#define PR_MAX 100                      /* entries of the Installed list */

/** @brief A printer on a port: one line of the Installed list. */
typedef struct {
    BOOL used;
    char name[PR_NAME];
    char driver[PR_DRIVER];             /* without .DRV */
    char port[PR_PORT];
    int select, retry;                  /* the timeouts, seconds */
} PRINTER;

extern PRINTER FAR *g_prn;

/* printers.c */
int prn_add(HWND dlg, const PRINTER *p);
void prn_box(HWND owner, int text, LPCSTR arg);
void prn_devinstall(HWND owner, const PRINTER *p, LPCSTR from, LPCSTR to);
BOOL prn_on_port(LPCSTR name, LPCSTR port);
int prn_find(LPCSTR name);
void prn_changed(HWND dlg);
void prn_far(char FAR *d, LPCSTR s, int size);
/* prnadd.c */
BOOL prn_list(HWND dlg, HWND lb);
void prn_list_free(void);
void prn_install(HWND dlg, int line);
/* prnnet.c */
void printers_network(HWND parent);
/* ports.c */
void port_settings(HWND parent, int port);

#endif
