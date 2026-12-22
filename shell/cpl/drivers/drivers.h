/**
 * @file drivers.h
 * @brief w16's DRIVERS.CPL, the Drivers applet: resources and the shared
 * parts of its sources (ARCHITECTURE.md 14.10).
 *
 * The control IDs are Windows 3.1's, seen in SNAP's window dumps
 * (tests/scripts/cpl/dr*.txt); the dialogs' own numbers likewise.
 */
#ifndef DRIVERS_H
#define DRIVERS_H

#include <windows.h>
#include "../cpl.h"
#include "../cplutil.h"

#define IDI_DRIVERS     6000

/* the dialogs */
#define DLG_DRIVERS     1001
#define DLG_UNLISTED    1002
#define DLG_ADD         1003
#define DLG_RESTART     1004
#define DLG_EXISTS      1005
#define DLG_INSTALL     1006
#define DLG_BROWSE      38

/* Drivers */
#define IDC_LABEL       100
#define IDC_ADD         102
#define IDC_SETUP       103
#define IDC_REMOVE      104
#define IDC_INSTALLED   305
/* Add, Add Unlisted or Updated Driver */
#define IDC_ADDLIST     301
#define IDC_ADDLABEL    304
#define IDC_UNLLIST     306
#define IDC_UNLLABEL    303
/* Install Driver */
#define IDC_PATH        105
#define IDC_PROMPT      106
#define IDC_BROWSE      2029
/* System Setting Change, Driver Exists */
#define IDC_RSTEXT      2015
#define IDC_EXTEXT      4002
#define IDC_NEW         6
#define IDC_CURRENT     4
/* Browse */
#define IDC_BRPROMPT    0x500

/* a list's first entry selected and given the focus once its dialog is on
   the screen: only then does a list box draw the focus rectangle on it, as
   3.1's applet shows it (dropen) */
#define WM_SELFIRST     (WM_USER + 100)

/* the Help buttons: their IDs are their topics */
#define HC_DRIVERS      0x1400
#define HC_ADD          0x20D3
#define HC_UNLISTED     0x2263
#define HC_INSTALL      0x21FF
#define HC_BROWSE       0x1F66

/* strings */
#define IDS_NAME        2001
#define IDS_INFO        2002
#define IDS_NODESC      2013
#define IDS_UNLISTED    2031
#define IDS_CLOSE       2100
#define IDS_REMOVE      2101    /* the question's title */
#define IDS_REMOVEQ     2033
#define IDS_REQUIREDQ   2037
#define IDS_REMOVED     2102
#define IDS_ADDED       2103
#define IDS_CHANGED     2104
#define IDS_ERROR       2105    /* "Driver Error" */
#define IDS_CANTLOAD    2106
#define IDS_ANYDISK     2107
#define IDS_DISK        2108
#define IDS_EXISTS      2109
#define IDS_NOMEM       2110
#define IDS_NOCOPY      2111

#define MAX_FILE        64      /* a driver's file name (and path) in an INI file */
#define MAX_DESC        80
#define MAX_PATHLEN     144

/** @brief A driver SYSTEM.INI [mci] or [drivers] names: one list entry,
 * whatever number of aliases it has. */
typedef struct {
    char file[MAX_FILE];        /* as in SYSTEM.INI, without its parameters */
    char alias[32];             /* its first key */
    char desc[MAX_DESC];
    BOOL mci;                   /* its section: [mci], else [drivers] */
    BOOL used;
    int config;                 /* DRV_QUERYCONFIGURE's answer; -1 not asked yet */
} INSTALLED;

/** @brief An [Installable.Drivers] line of an INF file. */
typedef struct {
    char key[32];
    char disk[8];               /* the disk's key in [disks] */
    char file[16];
    char types[64];             /* "WAVE,MIDI" */
    char desc[MAX_DESC];
    char vxds[96];              /* "1:a.386,1:b.386" */
    char related[96];           /* keys of other lines */
} INFDRV;

extern HINSTANCE g_hinst;
extern UINT g_helpmsg;          /* "ShellHelp" */

/* drivers.c: the main dialog's list */
extern INSTALLED FAR *g_inst;
extern int g_ninst;
int inst_find(LPCSTR file);
int inst_add(const INSTALLED *d);
void inst_drop(int i);
void inst_remove(HWND parent, int i);
void restart_dialog_text(int id, LPCSTR desc);
int run_restart(HWND parent);
int dialog(HWND parent, int id, DLGPROC proc);
void ask_help(HWND dlg, DWORD topic);
void focus_list(HWND lb);
void far_cpyn(char FAR *d, LPCSTR s, int size);
extern const char s_sysini[], s_ctlini[], s_desc[], s_user[], s_related[];
extern BOOL g_restart;          /* Restart Now was chosen */

/* inf.c: INF files */
int inf_read(const char *path, INFDRV FAR *d, int max);
void inf_disk(const char *path, const char *disk, char *name, char *dir, int size);
BOOL inf_desc(const char *path, LPCSTR file, char *desc, int size);

/* add.c: Add and what follows */
#define ADD_NOTHING     0
#define ADD_DONE        1
int add_driver(HWND parent);

#endif
