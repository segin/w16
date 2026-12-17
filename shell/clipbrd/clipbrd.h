/**
 * @file clipbrd.h
 * @brief w16 Clipboard Viewer (CLIPBRD.EXE): shared declarations.
 *
 * A clipboard viewer (SetClipboardViewer chain) that shows the format the
 * Display menu names (Auto: the first it can show), and reads and writes
 * Windows 3.1 .CLP files. The menu's command IDs, the window class
 * ("Clipboard"), the accelerator table's name and the .CLP layout are the
 * original's; Microsoft's CLIPBRD.EXE was observed running on Windows 3.1
 * for its window, menus and boxes (tests/scripts/input/clipbrd.txt).
 */
#ifndef CLIPBRD_H
#define CLIPBRD_H

/* the menu's commands */
#define IDM_AUTO        1024
#define IDM_DELETE      1025
#define IDM_OPEN        1026
#define IDM_SAVEAS      1027
#define IDM_ABOUT       1028
#define IDM_EXIT        1029
#define IDM_HELPINDEX   0xFFFF
#define IDM_HELPSEARCH  33
#define IDM_HELPHELP    0xFFFC

/* the Display menu's place in the menu bar */
#define DISPLAY_POS     2

/* strings */
#define IDS_TITLE       100     /* the window's caption, About's name */
#define IDS_CANTDISPLAY 103     /* a format it knows but cannot show */
#define IDS_UNKNOWN     107     /* a format it does not know */
#define IDS_CLEARTITLE  110     /* the clear prompt's caption */
#define IDS_CLEARASK    111     /* the clear prompt */
#define IDS_FILTER      112     /* the Open and Save As filter */
#define IDS_DEFFILE     113     /* Save As's first name ("*.CLP", as 3.1's) */
#define IDS_DEFEXT      114     /* its default extension */
#define IDS_BADFILE     201     /* an Open of a file that is not a .CLP */
#define IDS_CANTOPEN    202     /* a file that could not be opened */
#define IDS_CANTSAVE    203     /* a file that could not be written */
#define IDS_NOMEMORY    204     /* no memory for a format */
#define IDS_FMTFIRST    300     /* + format: a standard format's menu name */

#define IDI_CLIPBRD     1
#define IDM_MENU        1

/* the .CLP file (Windows 3.1's): a header, then one 85-byte header a
   format, then the formats' data */
#define CLP_ID          0xC350
#define CLP_NAMELEN     75

#pragma pack(1)
typedef struct {
    WORD  id;                   /* CLP_ID */
    WORD  count;                /* format headers that follow */
} CLPHEADER;

typedef struct {
    WORD  format;               /* CF_* or a registered format */
    DWORD len;                  /* its data's bytes */
    DWORD off;                  /* their place in the file */
    char  name[CLP_NAMELEN];    /* a registered format's name ("" otherwise) */
} CLPFORMAT;
#pragma pack()

/* main.c */
extern HINSTANCE hInst;
extern HWND hwndMain;
extern UINT display_fmt;        /* the format shown (0: none) */
extern BOOL auto_fmt;           /* Display > Auto */
int  msg_box(HWND h, UINT text, UINT title, UINT flags);
void refresh(HWND h);

/* render.c */
BOOL fmt_can_show(UINT f);
UINT fmt_auto(void);
void fmt_name(HWND h, UINT f, LPSTR buf, int n);
void render_paint(HWND h, HDC dc, const RECT FAR *rc);
void render_extent(HWND h, HDC dc, int *cx, int *cy, int *line_cy, int *char_cx);
void render_owner_size(HWND h);
BOOL render_owner_scroll(HWND h, UINT msg, WPARAM code, LPARAM lp);
extern int scroll_x, scroll_y;  /* the view's offset, in pixels */

/* clp.c */
BOOL clp_open(HWND h, LPCSTR path);
BOOL clp_save(HWND h, LPCSTR path);

#endif
