/*
 * winfile.h - w16 File Manager.
 *
 * A clean-room File Manager for Windows 3.1. Everything it shows and does
 * comes from black-box observation of the original on the reference
 * install (SNAP.EXE scripts, tests/wfobs.sh, the probes in
 * tests/scripts/winfile/obs/: window classes, styles and rectangles,
 * menus with their IDs, dialogs' controls, screenshots, the WINFILE.INI
 * it writes) and from the Windows 3.1 SDK (the File Manager extension
 * interface, Programmer's Reference vol. 1 ch. "File Manager
 * extensions", facts only). No code, resource or data of the original
 * was read. Medium model, no C runtime, Windows 3.1 only.
 */
#ifndef WINFILE_H
#define WINFILE_H

#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
/* SHELL.22, documented in the 3.1 SDK; not in every shellapi.h */
int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);

/* ---- resources ---- */
#define IDM_MAIN            500         /* the menu */
#define IDA_MAIN            1
#define IDM_MAINWFW         501         /* the same in WfW 3.11's look (g_wfw) */
#define IDA_MAINWFW         2
#define IDI_WINFILE         200         /* the program */
#define IDI_TREE            201         /* a minimised window: tree only, */
#define IDI_DIR             202         /* file list only, */
#define IDI_TREEDIR         204         /* both (WF04: 3.1's IDs) */
#define IDB_STRIP           100         /* the small pictures (tools/mkwfbmp.py) */
#define IDB_TOOLS           101         /* the toolbar's, small drives (tools/mkwftool.py) */
#define IDC_SPLIT           303         /* the split cursor (w16's art) */
#define IDC_DRAGFILE        300         /* dragging: a file, */
#define IDC_DRAGFILES       301         /* several, */
#define IDC_DRAGDIR         302         /* a directory; */
#define IDC_COPYFILE        310         /* the same when copying */
#define IDC_COPYFILES       311
#define IDC_COPYDIR         312

/* ---- menu commands: the original's IDs (WF1 dumpmenu) ---- */
#define IDM_OPEN            101
#define IDM_PRINT           102
#define IDM_ASSOCIATE       103
#define IDM_SEARCH          104
#define IDM_RUN             105
#define IDM_MOVE            106
#define IDM_COPY            107
#define IDM_DELETE          108
#define IDM_RENAME          109
#define IDM_ATTRIBS         110
#define IDM_MAKEDIR         111
#define IDM_EXIT            115
#define IDM_SELECT          116
#define IDM_UNDELETE        117         /* WfW: with an undelete library */
#define IDM_DISKCOPY        201
#define IDM_LABEL           202
#define IDM_FORMAT          203
#define IDM_SYSDISK         204
#define IDM_CONNECT         205
#define IDM_DISCONNECT      206
#define IDM_DRIVESMORE      251
#define IDM_CONNECTIONS     252         /* WfW's look, by the network driver (net.c) */
#define IDM_VIEWSHARES      253
#define IDM_SHAREAS         254
#define IDM_STOPSHARE       255
#define IDM_EXPONE          301
#define IDM_EXPSUB          302
#define IDM_EXPALL          303
#define IDM_COLLAPSE        304
#define IDM_VNAME           401
#define IDM_VDETAILS        402
#define IDM_VOTHER          403
#define IDM_BYNAME          404
#define IDM_BYTYPE          405
#define IDM_BYSIZE          406
#define IDM_BYDATE          407
#define IDM_VINCLUDE        409
#define IDM_TREEONLY        411
#define IDM_DIRONLY         412
#define IDM_BOTH            413
#define IDM_SPLIT           414
#define IDM_CONFIRM         501
#define IDM_STATUSBAR       503
#define IDM_MINONRUN        504
#define IDM_EXPANDTREE      505
#define IDM_DRIVEBAR        507         /* WfW's look */
#define IDM_TOOLBAR         508
#define IDM_NEWWINCONN      509
#define IDM_FONT            510
#define IDM_SAVESETTINGS    511
#define IDM_TOOLBARCUST     512         /* WfW's look */
#define IDM_CASCADE         1001
#define IDM_TILE            1002
#define IDM_REFRESH         1003
#define IDM_ARRANGE         1004
#define IDM_NEWWINDOW       1005
#define IDM_CHILDSTART      1006        /* the MDI window list */
#define IDM_HELPINDEX       1101
#define IDM_HELPHELP        1102
#define IDM_ABOUT           1103
#define IDM_HELPSEARCH      30
/* the Window and Help menus' IDs in WfW's look (its extensions' items may
   go to 1099), translated to the ones above by command (main.c) */
#define IDW_CASCADE         1101
#define IDW_TILEVERT        1102
#define IDW_TILEHORZ        1103
#define IDW_REFRESH         1104
#define IDW_ARRANGE         1105
#define IDW_NEWWINDOW       1106
#define IDW_CHILDSTART      1107
#define IDW_HELPINDEX       1201
#define IDW_HELPHELP        1202
#define IDW_ABOUT           1203
#define IDM_TILEHORZ        29997       /* ours: what they become */
#define IDM_TILEVERT        29998
#define IDM_DROPDRIVES      2000        /* F2: the toolbar's drive box */
#define IDM_HELPCONTEXT     29999       /* ours: F1 on a menu item (lp: its ID) */

/* the menu bar's popups, left to right */
#define MENU_FILE           0
#define MENU_DISK           1
#define MENU_TREE           2
#define MENU_VIEW           3
#define MENU_OPTIONS        4
#define MENU_WINDOW         5
#define MENU_HELP           6

/* ---- strings ---- */
#define IDS_APPNAME         1           /* "File Manager" */
#define IDS_HELPFILE        2           /* "WINFILE.HLP" */
#define IDS_DRIVEFREE       3           /* the status bar's drive part */
#define IDS_TOTAL           4           /* "Total %d file(s) (%s bytes)" */
#define IDS_SELECTED        5           /* "Selected %d file(s) (%s bytes)" */
#define IDS_DRIVELABEL      6           /* "%c: [%s]" */
#define IDS_DRIVENOLABEL    7           /* "%c:" */
#define IDS_NOTEXIST        8           /* "Drive %c does not exist." ... */
#define IDS_READING         9           /* "Reading Directory ..." */
#define IDS_NOFILES         10          /* "No files found." */
#define IDS_ABOUTOTHER      11          /* ShellAbout's second line */
#define IDS_AM              12
#define IDS_PM              13
#define IDS_SELDRIVE        14          /* "Error Selecting Drive" */
#define IDS_CURDIR          15
#define IDS_REPLACE         16
#define IDS_CONFREPLACE     17
#define IDS_DELDIR          18
#define IDS_CONFDELDIR      19
#define IDS_DELFILE         20
#define IDS_CONFDEL         21
#define IDS_MOVE            22
#define IDS_COPY            23
#define IDS_RENAME          24
#define IDS_PROPERTIES      25
#define IDS_BYTES           26
#define IDS_DELFILELABEL    27
#define IDS_DELDIRLABEL     28
#define IDS_DELETING        29
#define IDS_COPYING         30
#define IDS_MOVING          31
#define IDS_NONE            32
#define IDS_PROGFILTER      33
#define IDS_SEARCHTITLE     34
#define IDS_FOUND           35
#define IDS_NOTFOUND        36
#define IDS_SEARCHBOX       37
#define IDS_MOUSECOPY       38
#define IDS_MOUSEMOVE       39
#define IDS_CONFMOUSE       40
#define IDS_COPYDISKCONF    41
#define IDS_COPYDISKCONFT   42
#define IDS_INSERTSRC       43
#define IDS_INSERTDST       44
#define IDS_COPYDISK        45
#define IDS_COPYDISKERR     46
#define IDS_COPYDISKERRT    47
#define IDS_LABELERR        48
#define IDS_LABELDISK       49
#define IDS_FORMATCONF      50
#define IDS_FORMATCONFT     51
#define IDS_FORMATERR       52
#define IDS_FORMATERRT      53
#define IDS_SYSCONF         54
#define IDS_SYSDISK         55
#define IDS_SYSERR          56
#define IDS_SYSERRT         57
#define IDS_SYSWRITEERR     58
#define IDS_DRIVEIN         59
#define IDS_CAP1440         60
#define IDS_CAP720          61
#define IDS_CAP1200         62
#define IDS_CAP360          63
#define IDS_CAPUNKNOWN      64
#define IDS_SEARCHCHANGED   65
#define IDS_DRIVECDROM      66          /* "%c: CD-ROM" */
#define IDS_COPYERRT        67
#define IDS_MOVEERRT        68
#define IDS_COPYSUBDIR      69
#define IDS_MOVESUBDIR      70

#define IDS_NBYTES          71          /* WfW's look: "%ld bytes" ... */
#define IDS_DRIVEFREESIZE   72
#define IDS_SELECTEDSIZE    73
#define IDS_TOTALSIZE       74
#define IDS_SHAREDAS        75
#define IDS_NOTSHARED       76
#define IDS_CDROM           77
#define IDS_MCONNECT        78          /* the network's menu items */
#define IDS_MDISCONNECT     79
#define IDS_MCONNECTIONS    80
#define IDS_MSHAREAS        81
#define IDS_MSTOPSHARE      82
#define IDS_MNEWWINCONN     83
#define IDS_NETERROR        84
#define IDS_NETERRORT       85
#define IDS_NOTMARKED       86
#define IDS_ROOTDIR         87
#define IDS_NOTAPPLICABLE   88
#define IDS_DIRNAME         89
#define IDS_MUNDELETE       90
#define IDS_CUSTOMIZING     91
#define IDS_MVIEWSHARES     92
#define IDS_NETOPENFILES    93
#define IDS_NTLOADER        97
#define IDS_ONENAME         96
#define IDS_NOPATH          95
#define IDS_NETNODRIVE      94          /* in the list of a drive that is away */
/* the status bar's help on the menus: MH_BASE + a command's ID, MH_POPUPS
   + File...Options' place, Window, Help */
#define MH_POPUPS           3984
#define MH_WINDOWMENU       3994
#define MH_HELPMENU         3995
#define MH_BASE             4000

/* ---- WINFILE.INI ([Settings]; WF1, WF2, WF4) ---- */
#define INI_FILE            "WINFILE.INI"
#define INI_SETTINGS        "Settings"

/* the view field of dirN= (WF4): which details are shown */
#define VIEW_NAMEONLY       0x0000
#define VIEW_SIZE           0x0002
#define VIEW_DATE           0x0004
#define VIEW_TIME           0x0008
#define VIEW_FLAGS          0x0010
#define VIEW_EVERYTHING     (VIEW_SIZE | VIEW_DATE | VIEW_TIME | VIEW_FLAGS)
/* Tree > Indicate Expandable Branches: a bit of the view, so per window,
   and View > Name or All File Details clears it (WF2 A12, WF4 dir1) */
#define VIEW_PLUSES         0x0020
#define VIEW_DETAILMASK     VIEW_EVERYTHING
#define VIEW_DETAILS        VIEW_EVERYTHING

/* the sort field: the IDs of the sort commands less 203 (201 name,
   202 type, 203 size, 204 date; WF4) */
#define SORT_NAME           201
#define SORT_TYPE           202
#define SORT_SIZE           203
#define SORT_DATE           204

/* the attribute field: which files are listed (WF4: 1905 by default,
   768 with Directories and Other Files off) */
#define ATTR_READONLY       0x0001
#define ATTR_HIDDEN         0x0002
#define ATTR_SYSTEM         0x0004
#define ATTR_VOLUME         0x0008
#define ATTR_DIR            0x0010
#define ATTR_ARCHIVE        0x0020
#define ATTR_NORMAL         0x0040
#define ATTR_PROGS          0x0100
#define ATTR_DOCS           0x0200
#define ATTR_OTHER          0x0400
#define ATTR_HS             (ATTR_HIDDEN | ATTR_SYSTEM)
#define ATTR_OTHERS         (ATTR_OTHER | ATTR_NORMAL | ATTR_ARCHIVE | ATTR_READONLY)
#define ATTR_DEFAULT        (ATTR_DIR | ATTR_PROGS | ATTR_DOCS | ATTR_OTHERS)

/* the panes a directory window shows */
#define PANES_BOTH          0
#define PANES_TREE          1
#define PANES_DIR           2

/* ---- child window IDs (WF1 dump) ---- */
#define ID_DRIVES           1
#define ID_DIR              2
#define ID_TREELIST         3
#define ID_TREE             5
#define ID_DIRLIST          6

/* the pictures of the strip: index of a 16 x 16 picture */
#define BM_PROGRAM          0
#define BM_DOC              1
#define BM_FILE             2
#define BM_SYSFILE          3
#define BM_PARENT           4
#define BM_CLOSED           5
#define BM_CLOSEDPLUS       6
#define BM_OPEN             7
#define BM_OPENPLUS         8
#define BM_OPENMINUS        9
#define BM_CLOSEDMINUS      10
#define BM_SHARED           11          /* a shared directory, closed, open */
#define BM_SHAREDOPEN       12
/* the drive pictures: index into the third row */
#define BM_DRVCDROM         0
#define BM_DRVFLOPPY        1
#define BM_DRVHARD          2
#define BM_DRVRAM           3
#define BM_DRVNET           4
#define BM_DRVNETOFF        5

#define CX_BM               16
#define CY_BM               16
#define CX_DRIVEBM          27
#define CY_DRIVEBM          14
#define CX_BARDRIVE         23          /* in WfW's look */

/* a path with a pattern, its end included: the bound of the network
   drivers' long file names (DDK: 260); DOS's own is less */
#define PATHLEN             260
/* the longest path DOS takes: "C:\", 63 more and the 0; a recursion one
   directory a level (copy, delete, search) is no deeper than FS_MAXDEPTH,
   each level at least a backslash and a letter (lfn.c, fs_maxpath) */
#define DOS_PATHMAX         67
#define FS_MAXDEPTH         ((PATHLEN - 3) / 2)

/* ---- a growing store of small records (a directory's files, a drive's
   tree): blocks of global memory, freed together ---- */
typedef struct tagARENA {
    HGLOBAL first;                      /* the newest block (a chain) */
    LPBYTE base;                        /* its address */
    WORD used, size;                    /* in the newest block */
} ARENA;
LPVOID arena_alloc(ARENA FAR *a, WORD n);
void   arena_free(ARENA FAR *a);

/* ---- a directory entry (the file list's items) ---- */
typedef struct tagDENTRY {
    DWORD size;
    WORD  date, time;
    BYTE  attr;
    BYTE  pic;                          /* BM_* */
    BYTE  sel;                          /* scratch */
    BYTE  islong;                       /* a name DOS cannot have (lfn.c) */
    char  name[1];                      /* as long as it is */
} DENTRY, FAR *LPDENTRY;

/* ---- a directory of the tree (the tree's items) ---- */
typedef struct tagTNODE FAR *LPTNODE;
typedef struct tagTNODE {
    LPTNODE parent;
    BYTE    level;
    BYTE    flags;
    WORD    room;                       /* for the name, its end included */
    char    name[1];
} TNODE;
#define TF_EXPANDED         0x01        /* its subdirectories are listed */
#define TF_LASTCHILD        0x02        /* the last of its parent's */
#define TF_HASKIDS          0x04        /* has subdirectories */
#define TF_SCANNED          0x08        /* TF_HASKIDS is known */
#define TF_SHARED           0x10        /* the network shows it apart (net.c) */
#define TF_LONG             0x20        /* a name DOS cannot have (lfn.c) */

/* The status bar's left box shows the drive, the selection or nothing;
   which one changes on events, not with the focus: a selection change in
   the list shows the selection, a new directory or drive the drive,
   Directory Only the selection if the list gets the focus else nothing,
   Tree Only the drive; Tab changes nothing (WF02, WF03, WF5, WF6). */
#define ST_DRIVE            0
#define ST_SELECTED         1
#define ST_NONE             2

/* ---- a directory window (class WFS_Tree) ---- */
typedef struct tagDIRWIN {
    HWND hwnd, drives, tree, treelb, dir, dirlb;
    int  drive;                         /* 0 = A: */
    char path[PATHLEN];                 /* "C:\WINDOWS" */
    char spec[PATHLEN];                 /* "*.*" */
    WORD view, sort, attribs;
    int  split;                         /* the tree pane's right edge */
    int  panes;
    ARENA tarena, darena;               /* tree nodes, the list's entries */
    int  nfiles;                        /* in the list (not "..", not dirs) */
    DWORD bytes;
    int  colw;                          /* the list's column width */
    int  number;                        /* ":n" in the title, 0 none */
    BOOL lowerdrives;                   /* the drive letters' case */
    int  drivefocus;                    /* the drive bar's keyboard place */
    int  lastpane;                      /* ID_TREELIST or ID_DIRLIST: had the focus last */
    LPTNODE tfree;                      /* tree nodes a collapse gave back */
    int  treeext;                       /* the tree's width (its scroll bar) */
    int  stleft;                        /* what the status bar's left box
                                           says: ST_* */
    BOOL ready;
    BOOL counted;                       /* the list was shown: its total stays
                                           in the status bar (WfW, Tree Only) */
} DIRWIN, FAR *LPDIRWIN;

/* ---- globals (main.c) ---- */
extern HINSTANCE g_hinst;
extern HWND g_frame, g_mdi;
extern HFONT g_font;
extern int g_dytext, g_dxtext;          /* the font's height, average width */
extern int g_dyitem;                    /* a list item's height */
extern BOOL g_statusbar, g_minonrun, g_lower, g_saveonexit;
extern BOOL g_confdel, g_confsubdel, g_confreplace, g_confmouse, g_confdisk;
extern int g_dystatus;
extern DWORD g_free_unknown;            /* FileCdr: free bytes unknown */
extern HBITMAP g_strip;

/* main.c */
LPSTR load_str(UINT ids);
void  status_update(void);
void  status_set(LPDIRWIN d, int what);
void  status_invalidate(void);
HWND  active_dirwin(void);
LPDIRWIN dirwin_of(HWND w);
void  frame_layout(void);

/* dialogs.c */
void  dlg_other(LPDIRWIN d);
void  dlg_include(LPDIRWIN d);
void  dlg_confirm(void);
void  dlg_font(void);
void  frame_newfont(void);

/* fileops.c */
void  file_command(LPDIRWIN d, WPARAM id);
void  file_open(LPDIRWIN d);
void  file_associate(LPDIRWIN d);

/* search.c */
extern int g_found;
BOOL  search_register(void);
BOOL  is_search(HWND w);
void  file_search(LPDIRWIN d);
HGLOBAL search_selected(void);
void  search_changed(char drive);
WORD  search_getview(void);
void  search_setview(WORD view);
void  search_refresh(void);
int   search_sel(int want, LPSTR name, LPVOID fmsel, BOOL all);
LPCSTR search_start(void);

/* ext.c: the extension interface (FMEXT) */
#define FM_ATTR_LONG        0x80        /* FMS_GETFILESEL.bAttr: a long name */
#define FM_GETFOCUS         (WM_USER + 0x200)
#define FM_GETDRIVEINFO     (WM_USER + 0x201)
#define FM_GETSELCOUNT      (WM_USER + 0x202)
#define FM_GETSELCOUNTLFN   (WM_USER + 0x203)
#define FM_GETFILESEL       (WM_USER + 0x204)
#define FM_GETFILESELLFN    (WM_USER + 0x205)
#define FM_REFRESH_WINDOWS  (WM_USER + 0x206)
#define FM_RELOAD_EXTENSIONS (WM_USER + 0x207)
void  ext_load(void);
void  ext_unload(BOOL menus);
void  ext_reload(void);
void  ext_selchange(void);
void  ext_refresh(void);
void  ext_initmenu(HMENU m);
BOOL  ext_command(WPARAM id);
LRESULT ext_message(UINT msg, WPARAM wp, LPARAM lp);

void  ext_buttons(void);
void  ext_names(LPSTR out, int n);
BOOL  ext_button(int i, int FAR *cmd, int FAR *pic, BYTE FAR *style, LPSTR name, int n);
BOOL  ext_help(int cmd, HMENU menu, LPSTR out, int n);
BOOL  ext_popuphelp(HMENU menu, LPSTR out, int n);
BOOL  ext_menuhelp(int cmd);

/* bars.c: WfW 3.11's look */
extern BOOL g_wfw, g_toolbar, g_drivebar, g_newwinnet;
extern HWND g_drives;
void  bars_init(void);
void  bars_free(void);
void  bars_create(void);
void  bars_buttons(void);
void  bars_layout(void);
void  bars_update(void);
void  bars_drives(void);
void  bars_menuselect(WPARAM wp, LPARAM lp);
BOOL  bars_command(WPARAM id, LPARAM lp, LRESULT FAR *res);
BOOL  bars_drawitem(UINT msg, LPARAM lp);
BOOL  bars_key(const MSG FAR *m);
extern int g_bardrive;
void  bars_customize(void);
void  bars_dropdrives(void);
void  bars_colors(void);
int   bars_addbitmap(int n, HINSTANCE inst, WORD id);
void  bars_addbutton(int cmd, int pic, BYTE style);
void  bars_dropbuttons(int lo, int hi);
void  bars_drawdrive(HDC dc, int x, int y, int pic);
void  drive_name(int drive, LPSTR out, int n, BOOL look);
LPSTR s_size(LPSTR out, DWORD n);

/* net.c */
#define NET_CONNECT         1           /* Connect, Disconnect Network Drive */
#define NET_CONNECTIONS     2           /* one box for both */
#define NET_SHARE           3           /* Share As, Stop Sharing */
#define NET_BUTTONS         4           /* buttons for Properties */
#define NET_BROWSE          5           /* a box to choose a resource */
void  net_init(void);
BOOL  net_has(int what);
void  net_menus(HMENU bar);
int   net_connection(int drive, LPSTR out, int n);
BOOL  net_drive(int drive);
BOOL  net_drives(void);
BOOL  net_restore(int drive);
void  net_drives_again(void);
void  net_error(HWND h, WORD r, UINT title);
WORD  net_add(LPSTR path, LPSTR password, LPSTR dev);
WORD  net_cancel(LPSTR dev);
WORD  net_browse(HWND h, LPSTR path);
BOOL  net_remembers(void);
void  net_command(WPARAM id);
BOOL  net_sharename(LPCSTR path, LPSTR out, int n);
BOOL  net_shares(void);
BOOL  net_shared(LPCSTR path);
void  net_share(LPDIRWIN d, WPARAM id);
int   net_notify(LPCSTR path, int op);
BOOL  net_button(int i, int sel, LPSTR names, LPSTR out, int n);
void  net_property(HWND box, int i, int sel, LPSTR names);

/* netbox.c */
void  net_box(void);

#define IDD_VERLIST         263         /* Properties' version items, */
#define IDD_VERTEXT         264         /* their text, */
#define IDD_VERFRAME        262         /* the group */
#define IDD_VERSION         259
#define IDD_COPYRIGHT       265
/* version.c: Properties' version information */
void  version_init(HWND box, LPCSTR path);
void  version_select(HWND box);
void  version_free(void);

/* undel.c */
void  undelete_init(HMENU bar);
void  undelete_command(LPDIRWIN d);
void  undelete_free(void);

/* disk.c */
void  disk_copy(void);
void  disk_label(void);
void  disk_format(void);
void  disk_sysdisk(void);
void  disk_select(void);

/* dnd.c */
void  dnd_subclass(HWND lb);
LRESULT dnd_query(HWND w, LPARAM lp);
LRESULT dnd_drop(HWND w, LPARAM lp);
void  file_transfer(LPDIRWIN d, LPCSTR list, LPCSTR dest, int kind);
HGLOBAL selected_text(LPDIRWIN d, BOOL tree);
BOOL  next_name(LPCSTR FAR *p, LPSTR buf, int n);
int   run_dialog(LPCSTR name, FARPROC proc);
void  full_path(LPDIRWIN d, LPCSTR name, LPSTR out);
void  refresh_all(void);
BOOL  dos_match(LPCSTR name, LPCSTR pat);

/* ini.c */
void  ini_load(void);
BOOL  lfn_wanted(void);
void  ini_save(void);
void  ini_write_int(LPCSTR key, int v);
void  ini_write_str(LPCSTR key, LPCSTR v);
void  ini_restore_windows(int cmdshow);
void  ini_font(LOGFONT FAR *lf);

/* treewin.c */
BOOL  treewin_register(void);
HWND  treewin_create(LPCSTR path, LPCSTR spec, WORD view, WORD sort, WORD attribs,
                     int split, const RECT FAR *rc, int showcmd, POINT FAR *icon);
void  treewin_layout(LPDIRWIN d);
void  treewin_set_panes(LPDIRWIN d, int panes);
void  treewin_split(LPDIRWIN d);
int   treewin_split_of(LPDIRWIN d);
void  treewin_title(LPDIRWIN d);
void  treewin_change_dir(LPDIRWIN d, LPCSTR path);
void  treewin_set_drive(LPDIRWIN d, int drive);
void  treewin_open_drive(int drive);
void  drive_keepdir(LPDIRWIN d);
BOOL  drive_dir(int drive, LPSTR out);
int   pane_top(void);
LRESULT treewin_command(LPDIRWIN d, WPARAM id);

/* drives.c */
BOOL  drives_register(void);
void  drives_scan(void);
extern int g_ndrives, g_dxdrive;
extern BYTE g_drivelist[26];
extern BYTE g_drivepic[26];
int   drive_index(int drive);
BOOL  drive_away(int drive);
int   drives_height(void);
void  drives_paint_label(LPDIRWIN d);
BOOL  volume_label(int drive, LPSTR out, int n);
int   drive_free(int drive, DWORD FAR *fr, DWORD FAR *tot);
void  drive_forget(int drive);

/* tree.c */
BOOL  tree_register(void);
void  tree_read(LPDIRWIN d);
void  tree_clone(LPDIRWIN d, LPDIRWIN src);
void  tree_refresh(LPDIRWIN d);
void  tree_shares(LPDIRWIN d);
void  tree_select_path(LPDIRWIN d, LPCSTR path);
void  tree_expand(LPDIRWIN d, int item, int how);
void  tree_collapse(LPDIRWIN d, int item);
void  tree_toggle(LPDIRWIN d);
void  tree_path_of(LPTNODE n, LPSTR buf, int drive);
void  tree_made(LPCSTR path);
void  treewin_clone_next(LPDIRWIN src);
void  tree_widths(LPDIRWIN d);
void  search_newfont(void);

/* dir.c */
BOOL  dir_register(void);
void  dir_read(LPDIRWIN d);
void  dir_set_view(LPDIRWIN d);
void  dir_columns(LPDIRWIN d);
int   dir_selected(LPDIRWIN d, DWORD FAR *bytes);
int   dir_selected_one(LPDIRWIN d, DWORD FAR *bytes, LPDENTRY FAR *one);
void  dir_shares(LPDIRWIN d);
void  dir_renamed(LPDIRWIN d, int i, LPCSTR name);
BOOL  dir_empty(LPDIRWIN d);
void  dir_details(HDC dc, int x, int ty, WORD view, const DENTRY FAR *e);
int   find_name(HWND lb, int ch, LPCSTR (*name)(HWND, int));
LPDENTRY dir_item(LPDIRWIN d, int i);
HGLOBAL dir_sel_save(LPDIRWIN d);
void  dir_sel_restore(LPDIRWIN d, HGLOBAL h);

/* bitmap.c */
void  bm_load(void);
void  bm_free(void);
void  bm_draw(HDC dc, int x, int y, int pic, BOOL hilite);
void  bm_draw_drive(HDC dc, int x, int y, int pic);

/* util.c */
int   s_len(LPCSTR s);
void  s_cpy(LPSTR d, LPCSTR s, int n);
void  s_cat(LPSTR d, LPCSTR s, int n);
int   s_icmp(LPCSTR a, LPCSTR b);
void  s_lower(LPSTR s);
LPSTR show_name(LPSTR out, LPCSTR name, BOOL islong);
void  s_upper(LPSTR s);
int   s_atoi(LPCSTR s);
LPSTR s_utoa(LPSTR buf, DWORD v);
LPSTR s_commas(LPSTR buf, DWORD v);
LPCSTR s_ext(LPCSTR name);
int   fmt(LPSTR out, int n, LPCSTR f, ...);
void  fmt_date(LPSTR out, WORD date);
void  fmt_time(LPSTR out, WORD time);
void  fmt_attr(LPSTR out, BYTE attr);
void  path_add(LPSTR path, LPCSTR name, int n);
void  path_strip(LPSTR path);
BOOL  is_program(LPCSTR name);
BOOL  is_document(LPCSTR name);
void  doc_forget(void);
void  util_init(void);
void  fill_sys(HDC dc, const RECT FAR *r, int color);
extern char g_thousand;

/* DOS (shell/start.asm, dosfn.asm) */
typedef struct tagFINDBUF {             /* the DOS find buffer (DTA), and */
    BYTE  reserved[21];
    BYTE  attr;
    WORD  time, date;
    DWORD size;
    char  dosname[13];
    WORD  h;                            /* lfn.c's: the driver's search, 0 DOS's */
    LPSTR name;                         /* the name found, until the next call */
} FINDBUF;
/* lfn.c: the files, by DOS or a network driver's long file names */
void  lfn_init(HINSTANCE driver);
void  lfn_forget(void);
BOOL  lfn_drive(int drive);
BOOL  lfn_path(LPCSTR path);
BOOL  lfn_name(LPCSTR name);
int   lfn_copy(LPCSTR from, LPCSTR to);
BOOL  lfn_label(int drive, LPSTR out);
int   fs_maxpath(LPCSTR path);
int   fs_findfirst(LPCSTR spec, int attr, FINDBUF FAR *f);
int   fs_findnext(FINDBUF FAR *f);
void  fs_findclose(FINDBUF FAR *f);
int   fs_stat(LPCSTR path, FINDBUF FAR *f);
void  path_upper(LPSTR path);
int   fs_getattr(LPCSTR path);
int   fs_setattr(LPCSTR path, int attr);
int   fs_unlink(LPCSTR path);
int   fs_mkdir(LPCSTR path);
int   fs_rmdir(LPCSTR path);
int   fs_rename(LPCSTR from, LPCSTR to);
extern int __cdecl dos_findfirst(const char FAR *spec, int attr, FINDBUF FAR *d);
extern int __cdecl dos_findnext(FINDBUF FAR *d);
extern int __cdecl dos_getcwd(int drive, char FAR *buf);
extern int __cdecl dos_getdrive(void);
extern int __cdecl dos_setdrive(int drive);
extern int __cdecl dos_chdir(const char FAR *path);
extern int __cdecl dos_drivetype(int drive);
extern int __cdecl dos_freespace(int drive, DWORD FAR *freeb, DWORD FAR *totalb);
extern int __cdecl dos_mkdir(const char FAR *path);
extern int __cdecl dos_rmdir(const char FAR *path);
extern int __cdecl dos_unlink(const char FAR *path);
extern int __cdecl dos_rename(const char FAR *from, const char FAR *to);
extern int __cdecl dos_getattr(const char FAR *path);
extern int __cdecl dos_setattr(const char FAR *path, int attr);
extern int __cdecl dos_open(const char FAR *path, int mode);
extern int __cdecl dos_create(const char FAR *path, int attr);
extern int __cdecl dos_read(int h, void FAR *buf, unsigned n);
extern int __cdecl dos_write(int h, const void FAR *buf, unsigned n);
extern void __cdecl dos_close(int h);
extern DWORD __cdecl dos_getftime(int h);
extern void __cdecl dos_setftime(int h, DWORD datetime);

#endif
