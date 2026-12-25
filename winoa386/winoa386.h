/* winoa386.h - w16's WINOA386.MOD (public domain, CC0 1.0, LICENSE): resource
   identifiers. The message numbers are w16's own; the texts are Windows
   3.1's as seen on its screens (ARCHITECTURE.md 6.8), "w16" for
   "Windows". */
#define IDS_QUITFIRST       1   /* WM_QUERYENDSESSION */
#define IDS_NOFILE          2
#define IDS_NODIR           3
#define IDS_NOSHELL         4
#define IDS_NOMEM           5
#define IDS_NOGRABBER       6
#define IDS_STILLACTIVE     7
#define IDS_NOWINDOW        8
#define IDS_GPFAULT         9   /* SHELL event 41Bh, wParam 4: a fault ended the VM */
#define IDD_PARAMS          1   /* "?" as the PIF's parameters */
#define IDC_PARAMS          10

/* the control menu (Windows 3.1's WINOA386, DB1 and w16's import trace
   of its USER calls: its own MENU resource 500 is the Edit popup, its
   strings for the standard items have the ids of the commands, and the
   commands' ids are these) */
#define IDM_EDIT            500     /* the Edit popup (MENU resource) */
#define IDM_COPY            0xFFF0
#define IDM_PASTE           0xFFF1
#define IDM_MARK            0xFFF2
#define IDM_SCROLL          0xFFF3
#define IDM_SETTINGS        0xFFF5
#define IDS_EDIT            0xFFF9  /* "&Edit" */
#define IDM_FONTS           0xFFFA
#define IDS_MARK            20      /* the caption's prefixes */
#define IDS_SCROLL          21
#define IDS_SELECT          22
#define IDS_CLOSEACTIVE     23      /* Close with Allow Close When Active */
#define IDS_BADPRIORITY     24
#define IDS_PASTE           25
#define IDS_NOTEXT          27
#define IDS_PASTEERR        28
#define IDS_NOHANDLES       29
#define IDS_NOACCESS        30
#define IDS_SHARING         31
#define IDS_NOTPROGRAM      32
#define IDS_HOTKEY          33  /* WM_SETHOTKEY refused */

/* Settings (3.1's template 4, its control ids: DB1) and Terminate's warning */
#define IDD_SETTINGS        4
#define IDD_TERMINATE       5
#define IDC_WINDOW          5
#define IDC_FULLSCREEN      6
#define IDC_BACKGROUND      8
#define IDC_EXCLUSIVE       9
#define IDC_FGPRIO          10
#define IDC_BGPRIO          11
#define IDC_TERMINATE       12

/* Fonts ("Font Selection": 3.1's control ids, DB1) */
#define IDD_FONTS           6
#define IDC_FONTLIST        101
#define IDC_SAVESET         202
#define IDC_CHARW           207
#define IDC_CHARH           210
#define IDC_WINPREVIEW      500
#define IDC_FONTPREVIEW     501
#define IDS_WINDOWS         26      /* Windows' name in the conflict box */

/* a device two programs want */
#define IDD_CONFLICT        7
#define IDC_OWNER           10
#define IDC_CONTENDER       11
#define IDC_CONFLICT        12
