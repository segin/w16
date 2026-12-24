/**
 * @file tcp32ui.h
 * @brief w16's TCP32UI.DLL (ARCHITECTURE.md 15.25): the numbers of its dialogs,
 * and what its parts share.
 */
#ifndef W16_TCP32UI_H
#define W16_TCP32UI_H

#define IDD_MAIN        1
#define IDD_DNS         2
#define IDD_ADV         3
#define IDC_HELPTEXT    900
/* the original's numbers; 1000 + number: the help text */
#define IDC_HELP        101
#define IDC_DNS         102
#define IDC_ADV         103
#define IDC_CARD        104
#define IDC_GATEWAY     106
#define IDC_IPL         107
#define IDC_IP          108
#define IDC_MASKL       109
#define IDC_MASK        110
#define IDC_DHCP        111
#define IDC_WINS1       114
#define IDC_WINS2       116
#define IDC_ADAPTER     117
#define IDC_HOST        198
#define IDC_DOMAIN      199
#define IDC_SRV         206
#define IDC_SRVADD      207
#define IDC_SRVDEL      208
#define IDC_SRVLIST     209
#define IDC_SRVUP       210
#define IDC_SRVDOWN     212
#define IDC_SUF         214
#define IDC_SUFADD      215
#define IDC_SUFDEL      216
#define IDC_SUFLIST     217
#define IDC_SUFUP       218
#define IDC_SUFDOWN     219
#define IDC_AIPL        302
#define IDC_AIP         303
#define IDC_AMASKL      304
#define IDC_AMASK       305
#define IDC_IPHEAD      307
#define IDC_MASKHEAD    308
#define IDC_IPLIST      309
#define IDC_AGW         312
#define IDC_GWLIST      315
#define IDC_WINDNS      319
#define IDC_LMHOSTS     320
#define IDC_SCOPE       322
#define IDC_ROUTING     323
#define IDC_PROXY       324
#define IDC_IPADD       325
#define IDC_IPDEL       326
#define IDC_GWADD       327
#define IDC_GWDEL       328
#define IDC_GWUP        329
#define IDC_GWDOWN      330

/* messages */
#define IDS_TITLE       1
#define IDS_NOIP        2
#define IDS_BADIP       3
#define IDS_HOSTPART    4
#define IDS_BADMASK     5
#define IDS_GATEWAY     7
#define IDS_BADADDR     8
#define IDS_DHCP        9
#define IDS_FULL        10
#define IDS_TWICE       11
#define IDS_BADNAME     12
#define IDS_WINS1       13
#define IDS_NEEDDNS     14
#define IDS_OCTET       15
#define IDS_OWNGATEWAY  16
#define IDS_NOCARD      17
#define IDS_NOHELP      18
#define IDS_NOGROUP     19
#define IDS_MASK255     20

#ifndef RC_INVOKED
#include <windows.h>
#define IPCLASS "w16IPAddress"
BOOL ip_register(HINSTANCE hi);         /* ipedit.c: a field for an IP address; its text is 1.2.3.4 or nothing */
extern HINSTANCE inst;
#endif
#endif
