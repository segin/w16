/**
 * @file terminal.h
 * @brief w16 Terminal: what its Windows parts share (ARCHITECTURE.md 15.38).
 */
#ifndef W16_TERMINAL_H
#define W16_TERMINAL_H

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include "emul.h"
#include "proto.h"
#include "trm.h"

int FAR PASCAL ShellAbout(HWND, LPCSTR, LPCSTR, HICON);   /* SHELL.22 */

#define IDI_TERMINAL    1
#define IDM_MENU        1

/* the menu's, as 3.1's */
#define IDM_NEW         257
#define IDM_OPEN        258
#define IDM_SEARCH      261
#define IDM_SAVE        273
#define IDM_SAVEAS      274
#define IDM_PRSETUP     290
#define IDM_PRECHO      305
#define IDM_TIMER       306
#define IDM_EXIT        511
#define IDM_SELALL      529
#define IDM_COPY        546
#define IDM_PASTE       547
#define IDM_CLEAR       548
#define IDM_SEND        577
#define IDM_PHONE       1025            /* and the next seven settings */
#define IDM_EMUL        1026
#define IDM_PREFS       1027
#define IDM_KEYS        1028
#define IDM_TEXT        1029
#define IDM_BINARY      1030
#define IDM_COMM        1031
#define IDM_MODEM       1032
#define IDM_DIAL        1281
#define IDM_HANGUP      1282
#define IDM_SENDTEXT    1537
#define IDM_RECVTEXT    1538
#define IDM_VIEWTEXT    1539
#define IDM_SENDBIN     1553
#define IDM_RECVBIN     1554
#define IDM_PAUSE       1569
#define IDM_RESUME      1570
#define IDM_STOP        1571
#define IDM_SHOWKEYS    2066
#define IDM_ABOUT       2559
#define IDM_CONTENTS    0xFFFF
#define IDM_HELPHELP    0xFFFC

#define IDD_PHONE       20
#define IDD_EMUL        21
#define IDD_PREFS       22
#define IDD_KEYS        23
#define IDD_TEXT        24
#define IDD_BINARY      25
#define IDD_COMM        26
#define IDD_MODEM       27
#define IDD_PORT        28
#define IDD_DIAL        29
#define IDD_FILESEND    30              /* COMMDLG's with boxes of ours */
#define IDD_FILERECV    31

#define IDC_LF_ADD      0x2B3           /* Append LF; Append File */
#define IDC_LF_STRIP    0x2B4           /* Strip LF; Save Controls */
#define IDC_TABLE       0x2B5

/* the keys' bar */
#define IDC_CLOCK       9
#define IDC_KEY1        10
#define IDC_LEVEL       24
#define KEYS_HEIGHT     40
/* the transfer's bar */
#define IDC_STOP        100
#define IDC_PAUSE       101
#define IDC_WHAT        102
#define IDC_HOWMUCH     103
#define IDC_ERRORS      104
#define STAT_HEIGHT     22

/* what is under way */
#define BUSY_NO         0
#define BUSY_TEXTSEND   1
#define BUSY_TEXTVIEW   2
#define BUSY_TEXTRECV   3
#define BUSY_PASTE      4
#define BUSY_BINARY     5
#define BUSY_DIAL       6
#define BUSY_SCRIPT     7               /* a function key's text */

/* main.c */
extern HINSTANCE hinst;
extern HWND hwndMain, hwndTerm, hwndStat;
extern char szApp[];
extern TBYTE trm[TRM_SIZE];
extern BOOL dirty, echo_printer;
extern int busy;
extern int level;
void layout(void);
void keys_titles(void);
void say(LPCSTR text, UINT how);
void set_busy(int what);
void poll(void);
BOOL pause_ms(DWORD ms);
void mem_zero(void FAR *p, int n);
BOOL mem_differ(const void FAR *a, const void FAR *b, int n);
void apply_settings(void);
int run_dialog(int id, FARPROC proc);
void center(HWND dlg);

/* view.c */
BOOL view_register(void);
BOOL view_memory(void);
void view_font(void);
void view_settings(void);
void view_update(void);
void view_take(const TBYTE FAR *s, int n);
void view_copy(void);
BOOL view_selected(void);
void view_select_all(void);
void view_clear(void);
void view_flash(void);
void view_bars(void);
extern int cxChar, cyChar;

/* comm.c */
BOOL comm_open(BOOL tell);
void comm_close(void);
BOOL comm_is_open(void);
BOOL comm_mode(BOOL binary);
int comm_read(TBYTE *s, int n);
void comm_send(const TBYTE *s, int n);
int comm_room(void);
void comm_pump(void);
void comm_break(int units);
BOOL comm_carrier(void);
void type_bytes(const TBYTE *s, int n);
void type_char(int c);
void run_command(const char *s);
int unhat(const char *s, TBYTE *out, int room);
void modem_text(int which);
void dial(void);
void hang_up(void);
void dial_take(const TBYTE *s, int n);

/* xfer.c */
void text_send(BOOL view);
void text_receive(void);
void text_paste(void);
void text_take(const TBYTE *s, int n);
void binary(BOOL send);
void binary_take(const TBYTE *s, int n);
void xfer_step(void);
void xfer_stop(void);
void xfer_pause(BOOL on);
extern BOOL paused;
BOOL file_dialog(BOOL save, int id, char *name, LPCSTR title, LPCSTR filter, LPCSTR ext, int *boxes);

/* dlgs.c */
BOOL settings_dialog(int id);
BOOL port_dialog(void);

/* print.c */
BOOL print_start(void);
void print_take(const TBYTE *s, int n);
void print_end(void);
void print_setup(void);

#endif
