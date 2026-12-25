/**
 * @file recorder.h
 * @brief w16 Recorder (RECORDER.EXE): numbers of menus, dialog boxes and
 * texts, and what its files share (ARCHITECTURE.md 15.26).
 */
#ifndef W16_RECORDER_H
#define W16_RECORDER_H
#include <windows.h>

#define IDI_REC         1
#define IDM_REC         2
#define IDA_REC         3
/* the menus' numbers are 3.1's (observed with help and SNAP) */
#define CM_MERGE        9
#define CM_NEW          10
#define CM_OPEN         11
#define CM_SAVE         12
#define CM_SAVEAS       13
#define CM_EXIT         14
#define CM_ABOUT        15
#define CM_RECORD       16
#define CM_RUN          17
#define CM_DELETE       18
#define CM_PROPS        20
#define CM_KEYS         21
#define CM_PREFS        22
#define CM_BREAK        23
#define CM_MINIMIZE     24
#define CM_CMDLINE      40              /* another instance's command line */
#define CM_LIST         60
#define CM_HELP         0x101
#define CM_HELPSEARCH   0x102
#define CM_HELPHELP     0x103

#define DLG_RECORD      102
#define DLG_PROPS       109
#define DLG_PREFS       112
#define DLG_PAUSED      116
#define DLG_EVENTS      117
#define ID_NEST         11
#define ID_NAME         12
#define ID_EVENTS       15
#define ID_NOTE         17
#define ID_TEXT         18
#define ID_KEY          19
#define ID_SHIFT        20
#define ID_CTRL         21
#define ID_ALT          22
#define ID_SPEED        36
#define ID_LOOP         37
#define ID_TO           40
#define ID_RELATIVE     41
#define ID_MOUSE        42
#define ID_SAVE         50
#define ID_RESUME       51
#define ID_CANCELREC    52

#define S_TITLE         1
#define S_UNTITLED      2
#define S_ERROR         3
#define S_FILTER        4
#define S_ABORTED       5
#define S_STOPPED       6
#define S_NOMOUSE       7
#define S_SCREEN        8
#define S_OTHERSCREEN   9
#define S_CHANGED       1011
#define S_DELETE        1005
#define S_NOEVENTS      1006
#define S_EMPTY         1008
#define S_DUPKEYS       1033
#define S_NEEDNAME      1034
#define S_DUPNAME       1035
#define S_DUPKEY        1036
#define S_BADKEY        1037
#define S_NOOPEN        1038
#define S_NOTREC        1039
#define S_BADFILE       1040
#define S_NOWRITE       1042
#define S_CMDLINE       1043
#define S_KEYNEEDSFILE  1044
#define S_KEYNOTINFILE  1045
#define S_BADDLL        1046
#define S_TOOMANY       1047
#define S_RUNNING       1048
/* playing: E_NOMEMORY... of rec.h are their texts' numbers too */

#ifndef RC_INVOKED
#include <commdlg.h>
#include <shellapi.h>
#include "rec.h"
int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);

#define NAMEMAX         40
#define MAXMACROS       255             /* (their numbers are bytes) */
/** a macro */
typedef struct {
    BYTE key, id;                       /* id: 1 to 255 */
    WORD flags, cx, cy, cb, cbtext;
    HGLOBAL code, text;                 /* text: 0, none */
    char name[NAMEMAX + 1];
} MACRO;

extern HINSTANCE hinst;
extern HWND hmain, hlist;
extern MACRO FAR *macros;               /* in the list box's order */
extern int nmacros;
extern BOOL dirty;
extern char filename[144];              /* "": untitled */
extern WORD defflags;                   /* Options, Preferences */
extern int defmouse;

/* main.c */
/** @brief A message box with one of our texts. @param arg goes to its %s */
int  say(HWND h, int id, LPCSTR arg, UINT flags);
void set_title(void);
void show_list(int sel);
/** @brief The next free number of a macro; 0: none */
BYTE new_id(void);
BOOL add_macro(MACRO FAR *m);
void free_macro(MACRO FAR *m);
void all_keys(void);                    /* the shortcut keys to the library */
/** @brief The macro with this key, but not number except. @return -1: none */
int  by_key(BYTE key, WORD flags, int except);
int  by_name(LPCSTR name, int except);

/* keys.c */
/** @brief "ctrl+shift+F5"; a macro without a key: its name */
void key_text(BYTE key, WORD flags, LPSTR to);
/** @brief A key's name. @param to 20 characters */
void key_name(BYTE key, LPSTR to);
/** @brief The key with this name, or one character. @return 0: none */
BYTE key_find(LPCSTR s);
/** @brief The nth name for a list. @return NULL: no more */
LPCSTR key_nth(int n);

/* file.c */
BOOL file_load(LPCSTR name, BOOL merge);
BOOL file_save(LPCSTR name);
void clear_all(void);
/** @brief Asks for a name. @param kind 0 open, 1 save, 2 merge */
BOOL ask_name(int kind, LPSTR name);

/* dlg.c */
BOOL dlg_record(MACRO FAR *m, int *mouse);
BOOL dlg_props(int i);
void dlg_prefs(void);
void dlg_events(int i);
/** @brief Recording pauses: what now? @return ID_SAVE, ID_RESUME or ID_CANCELREC */
int  dlg_paused(WORD why);
void read_prefs(void);
#endif
#endif
