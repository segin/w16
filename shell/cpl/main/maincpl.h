/*
 * maincpl.h - w16's MAIN.CPL: the Control Panel applets of Windows 3.1's
 * MAIN.CPL (Color, Fonts, Ports, Mouse, Desktop, Keyboard, Printers,
 * International, Date/Time), each made to match the original's dialogs
 * and the settings it writes (ARCHITECTURE.md 14).
 *
 * Built large model, SS != DS (a DLL), no C runtime.
 */
#ifndef MAINCPL_H
#define MAINCPL_H

#include <windows.h>
#include "cpl.h"
#include "arrow.h"

/* applets, in the original's order in Control Panel */
#define AP_COLOR 0
#define AP_FONTS 1
#define AP_PORTS 2
#define AP_MOUSE 3
#define AP_DESKTOP 4
#define AP_KEYBOARD 5
#define AP_PRINTERS 6
#define AP_INTL 7
#define AP_DATETIME 8
#define AP_NETWORK 9                    /* only with a network driver */
#define AP_COUNT 10

/* icons: 1 + applet */
#define IDI_APPLET          1
#define IDI_COLOR           1
#define IDI_FONTS           2
#define IDI_PORTS           3
#define IDI_MOUSE           4
#define IDI_DESKTOP         5
#define IDI_KEYBOARD        6
#define IDI_PRINTERS        7
#define IDI_INTL            8
#define IDI_DATETIME        9
#define IDI_NETWORK         10

/* strings (the original's numbering, observed with tools/resdump.py) */
#define IDS_NOMEM           0
#define IDS_CONTROLPANEL    1
#define IDS_NAME_COLOR      48
#define IDS_NAME_PRINTERS   49
#define IDS_NAME_FONTS      50
#define IDS_NAME_INTL       51
#define IDS_NAME_PORTS      52
#define IDS_NAME_KEYBOARD   53
#define IDS_NAME_MOUSE      54
#define IDS_NAME_DATETIME   55
#define IDS_NAME_DESKTOP    56
#define IDS_NAME_NETWORK    58
#define IDS_INFO_COLOR      600     /* + the name's offset from 48 */
#define IDS_ELEMENT         4100    /* + scheme index: Screen Element names */
#define IDS_SAMPLE_ACTIVE   93
#define IDS_SAMPLE_INACTIVE 94
#define IDS_SAMPLE_MENU     95
#define IDS_SAMPLE_WINTEXT  96
#define IDS_SAMPLE_DISABLED 97
#define IDS_SAMPLE_HILIGHTED 98
#define IDS_DEFAULT_SCHEME  99
#define IDS_SCHEME_NOREMOVE 100
#define IDS_SAMPLE_OK       108
#define IDS_SCHEME_DEFAULT  104
#define IDS_SCHEME_EQUAL    105
#define IDS_SCHEME_BRACKET  106
#define IDS_SCHEME_BLANK    107
#define IDS_SCHEME_REMOVE   236
#define IDS_DK_REMOVEPAT    239
#define IDS_DK_GRAN         208
#define IDS_DK_BORDER       214
#define IDS_DK_SPACING      218
#define IDS_DK_DELAY        220
/* w16's own numbering */
#define IDS_CLOSE           4001
#define IDS_RS_TRUETYPE     4002
#define IDS_RS_COM          4003
#define IDS_FN_NONE         4010
#define IDS_FN_SCREEN       4011
#define IDS_FN_TRUETYPE     4012
#define IDS_FN_MANY         4013
#define IDS_FN_SIZE         4014
#define IDS_FN_REMOVEQ      4015
#define IDS_FN_INSTALLED    4016
#define IDS_FN_NOTFOUND     4017

/* dialogs (the original's resource IDs) */
#define DLG_KEYBOARD        5
#define DLG_MOUSE           6
#define DLG_DESKTOP         8
#define DLG_EDITPATTERN     34
#define DLG_CUSTOMCOLOR     26
#define DLG_SAVESCHEME      27
#define DLG_COLOR           100
/* w16's own numbering (3.1's are not visible) */
#define DLG_FONTS           40
#define DLG_TRUETYPE        41
#define DLG_REMOVEFONT      42
#define DLG_ADDFONTS        43
#define DLG_RESTART         44
#define DLG_PORTS           45
#define DLG_PORTSET         46
#define DLG_PORTADV         47
#define DLG_INTL            48
#define DLG_INTLDATE        49
#define DLG_INTLTIME        50
#define DLG_INTLCURR        51
#define DLG_INTLNUM         52
#define DLG_INSTALLDRV      53
#define DLG_DATETIME        54


/* common control IDs */
#define IDC_HELP            119

/* Keyboard */
#define IDC_KB_TEST         600
#define IDC_KB_SPEED        601
#define IDC_KB_DELAY        603

/* Color */
#define IDC_CO_SAVE         711
#define IDC_CO_REMOVE       712
#define IDC_CO_PALETTE      714
#define IDC_CO_SCHEMES      715
#define IDC_CO_ELEMENT      716
#define IDC_CO_SAMPLE       717
#define IDC_CO_DEFINE       719
#define IDC_CO_BASIC        32
#define IDC_CO_CUSTOM       80
#define IDC_SS_NAME         711
#define IDC_CC_LUM          702
#define IDC_CC_HUE          703
#define IDC_CC_SAT          704
#define IDC_CC_LUMV         705
#define IDC_CC_RED          706
#define IDC_CC_GREEN        707
#define IDC_CC_BLUE         708
#define IDC_CC_SAMPLE       709
#define IDC_CC_SPECTRUM     710
#define IDC_CC_SOLID        713
#define IDC_CC_HUEA         720
#define IDC_CC_SATA         721
#define IDC_CC_LUMA         722
#define IDC_CC_REDA         723
#define IDC_CC_GREENA       724
#define IDC_CC_BLUEA        725
#define IDC_CC_ADD          731

/* Desktop */
#define IDC_DK_PATTERN      102
#define IDC_DK_EDITPAT      103
#define IDC_DK_WALLPAPER    105
#define IDC_DK_CENTER       107
#define IDC_DK_TILE         108
#define IDC_DK_GRAN         113
#define IDC_DK_GRANA        114
#define IDC_DK_SPACING      116
#define IDC_DK_SPACINGA     117
#define IDC_DK_WRAP         118
#define IDC_DK_COOLSWITCH   121
#define IDC_DK_BORDER       954
#define IDC_DK_BORDERA      955
#define IDC_DK_BLINK        958
#define IDC_DK_BLINKER      959
#define IDC_DK_SAVER        960
#define IDC_DK_DELAY        961
#define IDC_DK_DELAYA       962
#define IDC_DK_TEST         963
#define IDC_DK_SETUP        964
#define IDC_EP_GRID         101
#define IDC_EP_NAME         102
#define IDC_EP_ADD          109
#define IDC_EP_CHANGE       110
#define IDC_EP_REMOVE       111
#define IDC_EP_SAMPLE       115

/* Fonts (IDs as 3.1's dialogs report them) */
#define IDC_FN_LIST         0x190
#define IDC_FN_TEXT         0x191
#define IDC_FN_SAMPLE       0x192
#define IDC_FN_ADD          0x193
#define IDC_FN_REMOVE       0x194
#define IDC_FN_SIZE         0x198
#define IDC_FN_TRUETYPE     0x199
#define IDC_TT_ENABLE       0x199
#define IDC_TT_ONLY         0x1A4
#define IDC_RF_ICON         (-1)
#define IDC_RF_TEXT         0x1A2
#define IDC_RF_DELETE       0x1A3
#define IDC_RF_YESALL       0x7A
#define IDC_RS_TEXT         0x64
#define IDC_RS_ICON         (-1)
/* Add Fonts: COMMDLG's IDs (stc1, lst2, cmb2 ...) and the template's own */
#define IDC_AF_DIR          0x440
#define IDC_AF_DIRS         0x461
#define IDC_AF_DRIVES       0x471
#define IDC_AF_LIST         0x500
#define IDC_AF_SELALL       0x40F
#define IDC_AF_COPY         0x411
#define IDC_AF_STATUS       0x502

/* Ports */
#define IDC_PT_SETTINGS     0x33C
#define IDC_PT_COM1         0x33E
#define IDC_PT_BAUD         0x320
#define IDC_PT_DATA         0x321
#define IDC_PT_PARITY       0x322
#define IDC_PT_STOP         0x323
#define IDC_PT_FLOW         0x324
#define IDC_PT_ADVANCED     0x325
#define IDC_PT_BASE         0x326
#define IDC_PT_IRQ          0x327

/* International (IDs as 3.1's dialogs report them) */
#define IDC_IN_COUNTRY      0xC8
#define IDC_IN_LANGUAGE     0xC9
#define IDC_IN_KEYBOARD     0xCA
#define IDC_IN_MEASURE      0xCB
#define IDC_IN_LIST         0xCD
#define IDC_IN_COUNTRYLB    0xE1    /* hidden: the [country] lines */
#define IDC_IN_LANGUAGELB   0xE2    /* hidden: the [language] lines */
#define IDC_IN_KEYBOARDLB   0xE3    /* hidden: the [keyboard.tables] lines */
#define IDC_IN_DATECHG      0xCF
#define IDC_IN_DATEKEY      0xD0    /* hidden 1-pixel buttons: the groups' */
#define IDC_IN_SDATE        0xD1    /* mnemonics (Alt+D, T, N, U) */
#define IDC_IN_LDATE        0xD2
#define IDC_IN_TIMECHG      0xD4
#define IDC_IN_TIMEKEY      0xD5
#define IDC_IN_TIME         0xD6
#define IDC_IN_NUMCHG       0xD8
#define IDC_IN_NUMKEY       0xD9
#define IDC_IN_NUM          0xDA
#define IDC_IN_CURRCHG      0xDC
#define IDC_IN_CURRKEY      0xDD
#define IDC_IN_CURRPOS      0xDE
#define IDC_IN_CURRNEG      0xDF
#define IDC_ID_SSEP         0xE0
#define IDC_ID_SMDY         0xE7
#define IDC_ID_SDMY         0xE8
#define IDC_ID_SYMD         0xE9
#define IDC_ID_DAYLZ        0xEA
#define IDC_ID_MONLZ        0xEB
#define IDC_ID_CENTURY      0xEC
#define IDC_ID_LMDY         0xED
#define IDC_ID_LDMY         0xEE
#define IDC_ID_LYMD         0xEF
#define IDC_ID_WDAY         0xF0
#define IDC_ID_DAY          0xF1
#define IDC_ID_MONTH        0xF2
#define IDC_ID_YEAR         0xF3
#define IDC_ID_SEP1         0xF4
#define IDC_ID_SEP2         0xF5
#define IDC_ID_SEP3         0xF6
#define IDC_ID_SAMPLE       0xF7
#define IDC_IT_AM           0xFA
#define IDC_IT_PM           0xFB
#define IDC_IT_12           0xFC
#define IDC_IT_24           0xFD
#define IDC_IT_NOLZ         0xFE
#define IDC_IT_LZ           0xFF
#define IDC_IT_SEP          0x100
#define IDC_IN_THOUSAND     0x104
#define IDC_IN_DECIMAL      0x105
#define IDC_IN_DIGITS       0x106
#define IDC_IN_NOLZ         0x107
#define IDC_IN_LZ           0x108
#define IDC_IC_POS          0x10E
#define IDC_IC_NEG          0x112
#define IDC_IC_SYMBOL       0x113
#define IDC_IC_DIGITS       0x114
#define IDC_DR_TEXT         0x04    /* Install Driver */
#define IDC_DR_PATH         0x2C7
#define IDC_DR_BROWSE       0x78

/* Date & Time */
#define IDC_DT_HOUR         0x2BD
#define IDC_DT_MIN          0x2BE
#define IDC_DT_SEC          0x2BF
#define IDC_DT_F1           0x2C0   /* the date's three fields, left to right */
#define IDC_DT_F2           0x2C1
#define IDC_DT_F3           0x2C2
#define IDC_DT_DSEP1        0x2C3
#define IDC_DT_DSEP2        0x2C4
#define IDC_DT_TSEP1        0x2C5
#define IDC_DT_TSEP2        0x2C6
#define IDC_DT_DARROW       0x2C7
#define IDC_DT_TARROW       0x2C8
#define IDC_DT_AMPM         0x2C9
#define IDC_DT_DATEBOX      0x2CA
#define IDC_DT_TIMEBOX      0x2CB

/* Mouse */
#define IDC_MS_SWAP         500
#define IDC_MS_L            503
#define IDC_MS_R            504
#define IDC_MS_BOX          505
#define IDC_MS_LBOX         506
#define IDC_MS_RBOX         507
#define IDC_MS_TRAILS       509
#define IDC_MS_TEST         529
#define IDC_MS_DBLCLK       531
#define IDC_MS_TRACK        532


extern HINSTANCE g_hinst;
extern UINT g_helpmsg;                  /* Control Panel's registered "ShellHelp" */
BOOL mouse_inquire(HWND parent, NEWCPLINFO FAR *p);

/* F1 in a dialog: Control Panel's message filter has it sent "ShellHelp",
   taken as its Help button */
#define F1_HELP(dlg, msg) \
    if ((msg) == g_helpmsg && (msg)) { \
        SendMessage(dlg, WM_COMMAND, IDC_HELP, 0); \
        return TRUE; \
    }

/* main.c */
int cpl_dialog(HWND parent, int id, DLGPROC proc);
/* CONTROL.HLP's topics of the Help buttons (observed) */
#define HC_COLOR        0x1388
#define HC_FONTS        0x138A
#define HC_PORTS        0x138C
#define HC_KEYBOARD     0x138D
#define HC_MOUSE        0x138E
#define HC_DESKTOP      0x1390
#define HC_ADDFONTS     0x1B5A
#define HC_PORTSET      0x1F53
#define HC_PORTADV      0x1F61
#define HC_EDITPATTERN  0x1F62
#define HC_CUSTOMCOLOR  0x1F63
#define HC_TRUETYPE     0x1F64
#define HC_SAVESCHEME   0x1F5B
/* International and Date & Time (inhelp) */
#define HC_INTL         0x138B
#define HC_INTLDATE     0x1F4F
#define HC_INTLTIME     0x1F50
#define HC_INTLNUM      0x1F51
#define HC_INTLCURR     0x1F52
#define HC_INSTALLDRV   0x21FF
#define HC_DATETIME     0x138F
void cpl_help(HWND dlg, DWORD topic);

/* applets */
void keyboard_applet(HWND parent);
void mouse_applet(HWND parent);
void color_applet(HWND parent);
void desktop_applet(HWND parent);
void fonts_applet(HWND parent);
void ports_applet(HWND parent);
void printers_applet(HWND parent);
void printers_message(HWND parent, LPARAM l1, LPARAM l2);
void printers_network(HWND parent);
void intl_applet(HWND parent);
/* intl.c: what Date & Time takes from WIN.INI [intl] */
typedef struct {
    int iDate, iTime, iTLZero, day_lz, month_lz, century;
    char sDate[8], sTime[8], s1159[24], s2359[24];
} INTL_SHORT;
void intl_read(INTL_SHORT *t);
void datetime_applet(HWND parent);

/* ports.c: "System Setting Change", Restart Now / Don't Restart Now */
void cpl_restart_prompt(HWND parent, int text);

#endif
