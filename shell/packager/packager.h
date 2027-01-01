/**
 * @file packager.h
 * @brief w16 Object Packager (PACKAGER.EXE), internal definitions
 *        (ARCHITECTURE.md 15.36).
 *
 * A package has two halves, each in a pane of the window: its appearance
 * (an icon with a label, or an OLE object's picture) and its content (a
 * file, a link to one, a command line, or an OLE object).
 */
#ifndef W16_PACKAGER_H
#define W16_PACKAGER_H

#ifndef RC_INVOKED
#include <windows.h>
#include <ole.h>
#include <shellapi.h>
#include <commdlg.h>
#include <string.h>

int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);              /* SHELL.22 */
HICON WINAPI ExtractAssociatedIcon(HINSTANCE, LPSTR, WORD FAR *);        /* SHELL.36 */
#endif

/* menu, accelerator and control numbers: 3.1's (programs that drive
   Packager by WM_COMMAND find them) */
#define IDM_UPDATE      257
#define IDM_IMPORT      258
#define IDM_SAVECONT    259
#define IDM_EXIT        260
#define IDM_NEW         262
#define IDM_UNDO        512
#define IDM_CUT         513
#define IDM_COPY        514
#define IDM_PASTE       515
#define IDM_PASTELINK   516
#define IDM_DELETE      518
#define IDM_LINKS       520
#define IDM_INSERTICON  521
#define IDM_LABEL       522
#define IDM_COMMAND     523
#define IDM_COPYPACK    525
#define IDM_PICTURE     526
#define IDM_DESCRIPTION 527
#define IDM_OTHERPANE   528
#define IDM_VERB        545             /* to 560 */
#define VERBS           16
#define IDM_HELPCONT    640
#define IDM_HELPSEARCH  641
#define IDM_HELPHELP    642
#define IDM_ABOUT       643
#define OBJECT_POS      12              /* Edit's Object item */

/* dialogs and their controls */
#define IDD_LINKS       1
#define IDD_LABEL       5
#define IDD_ICON        6
#define IDD_COMMAND     85
#define IDD_UPDATE      86
#define IDC_TEXT        99
#define IDC_FILE        100
#define IDC_ICONS       102
#define IDC_BROWSE      112
#define IDC_GOON        127
#define IDC_UPDATEEXIT  128
#define IDC_LIST        768
#define IDC_AUTO        769
#define IDC_MANUAL      770
#define IDC_EDITLINK    771
#define IDC_CANCELLINK  772
#define IDC_UPDATENOW   773
#define IDC_CHANGE      774
#define IDC_EDIT        776
#define IDC_ACTIVATE    778
#define IDC_COMMAND     779

/* strings */
#define IDS_APP         1
#define IDS_PACKAGE     2
#define IDS_IN          3
#define IDS_APPEARANCE  4
#define IDS_CONTENT     5
#define IDS_COPYOF      6
#define IDS_LINKTO      7
#define IDS_FROZEN      8
#define IDS_AOBJECT     9
#define IDS_ALLFILES    10
#define IDS_IMPORT      11
#define IDS_SAVECONT    12
#define IDS_BROWSE      13
#define IDS_BROWSEF     14
#define IDS_CHANGEICON  15
#define IDS_NOICONS     16
#define IDS_UPDATEQ     17
#define IDS_EXISTS      18
#define IDS_BADNAME     19
#define IDS_READFILE    20
#define IDS_SAVEFILE    21
#define IDS_NOASSOC     22
#define IDS_COMMANDBAD  23
#define IDS_MEMORY      24
#define IDS_PASTEBAD    25
#define IDS_OLEBAD      26
#define IDS_NOSERVER    27
#define IDS_BUSY        28
#define IDS_OBJECT      29
#define IDS_VERB1       30
#define IDS_VERBN       31
#define IDS_EDITVERB    32
#define IDS_AUTO        33
#define IDS_MANUAL      34
#define IDS_CANCELED    35
#define IDS_CHANGELINK  36
#define IDS_ONLYEXIT    37
#define IDS_CLASSNAME   38
#define IDS_VERB0TEXT   39
#define IDS_VERB1TEXT   40
#define IDS_UNTITLED    41
#define IDS_BINSERT     100
#define IDS_VIEW        101
#define IDS_BDESC       102
#define IDS_BPICT       103

#ifndef RC_INVOKED

/* the frame's own messages */
#define WM_RUNCONTENT   (WM_USER + 1)   /* wParam: the verb */
#define TIMER_RUN       1

/* what a pane holds */
enum { NOTHING, ICONPIC, OLEOBJ, EMBFILE, LINKFILE, CMDLINE };

#define LABELMAX 64
#define TEXTMAX  500

/** What one half of a package is, or was (its undo). */
typedef struct {
    int kind;
    char label[LABELMAX];               /* ICONPIC: the text under it */
    char text[TEXTMAX];                 /* the icon's file, the file's name, the command */
    WORD index;                         /* ICONPIC: which icon */
    HICON icon;
    HGLOBAL data;                       /* EMBFILE: its bytes (NULL when there are none) */
    DWORD size;
    LPOLEOBJECT ole;                    /* OLEOBJ */
    LONG oletype;                       /* OT_LINK, OT_EMBEDDED, OT_STATIC */
    int cx, cy;                         /* its size in pixels */
    char temp[128];                     /* EMBFILE being edited: the file on the disk */
    HTASK task;                         /* ... and the program that has it */
    LPOLEOBJECT player;                 /* ... or the link to it its server has */
} THING;

enum { APPEAR, CONTENT };

typedef struct {
    HWND wnd, head;
    THING now, undo;
    int sx, sy;                         /* scrolled by */
} PANE;

extern HINSTANCE inst;
extern HWND frame;
extern PANE panes[2];
extern HFONT labelfont, boldfont;
extern int dpix, dpiy;
extern BOOL dirty, embedded, aspicture;
extern UINT cfNative, cfOwnerLink, cfObjectLink, cfFileName;

/* main.c */
int active(void);
void activate(int which);
LPSTR str(UINT id);
int say(UINT id, LPCSTR arg, UINT flags);
void set_title(LPCSTR doc);
void update_all(void);
BOOL pump(void);
BOOL ask_update(void);
void show_frame(BOOL focus);

/* thing.c */
void thing_free(THING *t);
void set_thing(int which, THING *t);
void drop_thing(int which);
void undo_thing(int which);
LPCSTR basename(LPCSTR path);
BOOL icon_of(THING *t, LPCSTR path, WORD index, LPCSTR label);
BOOL read_file(LPCSTR path, HGLOBAL *data, DWORD *size);
BOOL write_file(LPCSTR path, HGLOBAL data, DWORD size, BOOL ansi);
BOOL take_file(LPCSTR path, BOOL link);
void icon_if_none(LPCSTR path);
void new_package(void);

/* run.c */
void run_content(int verb);
BOOL poll_running(void);
void end_running(THING *t);

/* object.c: OLE objects in a pane */
BOOL ole_start(void);
void ole_stop(void);
OLESTATUS ole_wait(LPOLEOBJECT o, OLESTATUS st);
void ole_release(LPOLEOBJECT o);
BOOL ole_adopt(int which, LPOLEOBJECT o);
void ole_measure(THING *t);
BOOL ole_paste(int which, BOOL link);
BOOL ole_can_paste(void);
BOOL ole_can_link(void);
void ole_describe(THING *t, LPSTR out);
LPOLEOBJECT ole_link_file(LPCSTR path, LPCSTR cls);
BOOL ole_freeze(int which);
void ole_act(THING *t, int verb, int which);
BOOL ole_class(LPOLEOBJECT o, LPSTR cls);
void class_name(LPCSTR cls, LPSTR out, int size);
void object_menu(HMENU edit, THING *t);

/* a block of memory written to and read from as a stream */
typedef struct {
    OLESTREAM s;                        /* (first: OLECLI gets its address) */
    HGLOBAL h;
    DWORD size, pos;                    /* bytes in it, and where we are */
} MEM;
void mem_init(MEM *m);
BOOL mem_put(MEM FAR *m, const void FAR *p, DWORD n);
BOOL mem_get(MEM FAR *m, void FAR *p, DWORD n);
BOOL ole_load(MEM *m, LPOLEOBJECT *o);
BOOL ole_store(MEM *m, LPOLEOBJECT o);

/* package.c: the package as data, and its picture */
HGLOBAL package_data(void);
BOOL package_read(HGLOBAL h);
HGLOBAL package_picture(void);
HGLOBAL package_owner(void);
BOOL copy_package(void);
BOOL paste_package(void);
void label_size(HDC dc, LPCSTR label, int *cx, int *cy);

/* pane.c */
LRESULT CALLBACK _export PaneWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp);
LRESULT CALLBACK _export SubtitleWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp);
void pane_bars(int which);

/* dialogs.c */
BOOL dlg_label(void);
BOOL dlg_command(void);
BOOL dlg_icon(void);
void dlg_links(int which);
BOOL dlg_cantupdate(void);

/* server.c */
BOOL server_start(void);
void server_stop(void);
void server_closed(void);               /* the client gets the package, we end */
OLESTATUS server_update(void);
BOOL server_open_file(LPCSTR path);
void server_newdoc(void);
extern char hostapp[80];

#endif
#endif
