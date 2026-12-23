/**
 * @file winsetup.h
 * @brief WINSETUP.EXE, w16's Setup under Windows (ARCHITECTURE.md 15.20):
 *        shared declarations.
 */
#ifndef WINSETUP_H
#define WINSETUP_H

/* the menu (the reference's numbers, seen running) */
#define IDM_SETTINGS    111
#define IDM_NETWORK     119
#define IDM_APPS        113
#define IDM_COMPONENTS  118
#define IDM_EXIT        101
#define IDM_CONTENTS    114
#define IDM_SEARCH      33
#define IDM_HELPHELP    115
#define IDM_ABOUT       103

#define IDI_SETUP       1
#define MENU_SETUP      268

/* dialogs */
#define DLG_MAIN        5000
#define DLG_DISK        5001
#define DLG_CONFLICT    5035
#define DLG_SETTINGS    5008
#define DLG_OEM         5021
#define DLG_RESTART     5012
#define DLG_APPS        5100
#define DLG_SEARCH      5101
#define DLG_SELECT      5102
#define DLG_SPECIFY     5103
#define DLG_COMPONENTS  5104
#define DLG_FILES       5105
#define DLG_USER        5106
#define DLG_CONFIG      5040
#define DLG_REVIEW      5041
#define DLG_STATUS      5107

/* controls */
#define IDC_DISPLAY     16385
#define IDC_KEYBOARD    16386
#define IDC_MOUSE       16388
#define IDC_NETWORK     16392
#define IDC_HELPBTN     4100
#define IDC_TEXT        100
#define IDC_PATH        101
#define IDC_LIST        102
#define IDC_LIST2       103
#define IDC_ADD         104
#define IDC_REMOVE      105
#define IDC_ADDALL      106
#define IDC_BROWSE      107
#define IDC_GROUPS      108
#define IDC_OLD         109
#define IDC_NEW         110
#define IDC_SEARCH      4300
#define IDC_SPECIFY     4301
#define IDC_COMP0       200     /* a component's check box, + its number */
#define IDC_SIZE0       206
#define IDC_FILES0      212
#define IDC_USED        4024
#define IDC_NEEDED      4010
#define IDC_FREE        4011
#define IDC_NAME        111
#define IDC_COMPANY     112
#define IDC_CHANGE      4400
#define IDC_SAVEAS      4401
#define IDC_NOCHANGE    4402

#ifndef RC_INVOKED

/** An .INF file in memory. */
typedef struct {
    HGLOBAL g;
    LPSTR p;                    /* its text, 0 at the end */
    char dir[144];              /* where its files come from, "" unknown */
    char path[144];
} INF;

/* main.c */
extern HINSTANCE inst;
extern HWND hwndMain;
extern char win_dir[144], sys_dir[144];
int say(HWND h, UINT flags, LPCSTR fmt, ...);
void join(char *to, const char *dir, const char *name);
BOOL exists(const char *path);
int run_dialog(HWND h, int id, FARPROC proc, LPARAM lp);
void center(HWND h);
void status(LPCSTR text);
BOOL restart_box(HWND h);

/* inf.c */
extern INF setup_inf;
BOOL inf_open(INF *i, const char *path);
void inf_close(INF *i);
LPSTR inf_section(INF *i, const char *name);
BOOL inf_line(LPSTR *cur, char *b, int size);
BOOL inf_find(INF *i, const char *sec, const char *key, char *b, int size);
BOOL inf_field(const char *line, int n, char *b, int size);
void inf_key(const char *line, char *b, int size);

/* copy.c */
BOOL install_file(HWND h, INF *i, const char *spec, const char *dest);
BOOL ask_disk(HWND h, INF *i, const char *disk, const char *file);

/* settings.c */
void show_settings(HWND h);
void change_settings(HWND h);

/* comps.c */
void components(HWND h);

/* apps.c */
void setup_apps(HWND h);
void search_apps(HWND h);

/* progdde.c */
BOOL pm_begin(void);
BOOL pm_exec(LPCSTR fmt, ...);
HGLOBAL pm_groups(void);
void pm_end(void);
void default_groups(HWND h);

/* dosini.c */
void dos_files(HWND h, BOOL ask);

#endif
#endif
