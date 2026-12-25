/**
 * @file rec.h
 * @brief w16 Recorder: what RECORDER.EXE and RECORDER.DLL share: macros in
 * memory and in .REC files (Windows 3.1's format, version 6), the library's
 * functions and the messages it posts (ARCHITECTURE.md 15.26).
 *
 * A macro's events are one block: event 0 says how many there are, the
 * windows' names ("PROGMAN!Progman": a program file's name, a class) come
 * after the last one, each once.
 */
#ifndef W16_REC_H
#define W16_REC_H
#include <windows.h>

/* a macro's flags */
#define MF_SHIFT_       0x0001          /* its shortcut key */
#define MF_CTRL_        0x0002
#define MF_ALT_         0x0004
#define MF_KEYS_        0x0007
#define MF_WINDOW       0x0008          /* the mouse relative to windows, not the screen */
#define MF_SAMEAPP      0x0010          /* played to the programs it was recorded in */
#define MF_TIMED        0x0020          /* at the speed it was recorded at */
#define MF_NEST         0x0040          /* shortcut keys work while it plays */
#define MF_LOOP         0x0080
#define MF_CAPS         0x0100          /* these were on when it was recorded */
#define MF_NUM          0x0200
#define MF_SCROLL       0x0400

#define EVF_ACTIVATE    0x8000          /* with an event's message: its window comes to the top first */
#define EVF_RESTORE     0x4000          /* and is opened if it is an icon */

/* which mouse events are recorded */
#define MOUSE_CLICKS    0               /* buttons, moves only while one is down */
#define MOUSE_ALL       1
#define MOUSE_NONE      2

#pragma pack(1)
/** an event; event 0: msg the macro's flags, lo how many events with it */
typedef struct { WORD msg, lo, hi, time, win; } RECEVENT;
/** a macro in a file's directory */
typedef struct {
    BYTE key;
    WORD flags, cbcode;
    DWORD code;
    WORD cbtext;
    DWORD text;
    WORD cx, cy;                        /* the screen; 0: no mouse in it */
    char name[41];
} FILEMACRO;
/** a file's beginning */
typedef struct { WORD magic, version; DWORD dir; WORD n; } FILEHEAD;
/** what StopRecord gives */
typedef struct { HGLOBAL h; WORD cb, flags, cx, cy; } RECORDED;
#pragma pack()
#define MAGIC_FILE      0x1776
#define MAGIC_DIR       0x1969
#define MAGIC_CODE      0x1789
#define MAGIC_TEXT      0x1492
#define REC_VERSION     6
#define TICK            55              /* ms in an event's time */
#define MAXEVENTS       50000u          /* bytes of events in a macro */
#define DLLVERSION      8

/* posted to RECORDER.EXE's window */
#define WM_PLAYERROR    (WM_USER + 2)   /* wParam the error, lParam the event, the macro */
#define WM_PLAYKEY      (WM_USER + 3)   /* a shortcut key: lParam the key, its flags */
#define WM_WANTWINDOW   (WM_USER + 4)   /* wParam 0 find, 1 to the top, 2 and open; lParam the event, the block */
#define WM_PLAYSTOPPED  (WM_USER + 5)   /* Ctrl+Break */
#define WM_RECBREAK     (WM_USER + 6)   /* recording pauses: wParam 0 Ctrl+Break, else why */
#define WM_RECFAILED    (WM_USER + 7)
#define WM_PLAYDONE     (WM_USER + 8)   /* wParam the macro */

/* errors (also their texts' numbers) */
#define E_NOMEMORY      2000
#define E_NOPOINT       2008            /* the mouse cannot go to that window */
#define E_GONE          2009
#define E_NESTED        2010
#define E_TOODEEP       2011
#define E_TOOLONG       2013
#define E_OFFSCREEN     2016
#define E_COVERED       2018
#define E_NOWINDOW      2020
#define E_RECMODAL      2022
#define E_PLAYMODAL     2023

/* RECORDER.DLL; ordinals 1 to 16 as 3.1's */
LRESULT FAR PASCAL JRHook(int code, WPARAM wp, LPARAM lp);
void FAR PASCAL StartRecord(HGLOBAL h, int mouse, WORD flags);
int  FAR PASCAL StopRecord(RECORDED FAR *r, BOOL keep);
int  FAR PASCAL StartPlayback(HGLOBAL h, BYTE id);
void FAR PASCAL StopPlayback(BOOL all, BOOL byuser);
LRESULT FAR PASCAL JPHook(int code, WPARAM wp, LPARAM lp);
LRESULT FAR PASCAL KHook(int code, WPARAM wp, LPARAM lp);
BOOL FAR PASCAL AddHotKey(BYTE key, WORD flags, BYTE id);
BOOL FAR PASCAL DelHotKey(BYTE key, WORD flags);
void FAR PASCAL EnaHotKeys(BOOL on);
WORD FAR PASCAL InitRDLL(HWND h, BOOL pmode);
void FAR PASCAL SuspendRecord(BOOL on);
void FAR PASCAL Wait(BOOL on);
void FAR PASCAL SetPBWindow(HWND h);
void FAR PASCAL EnableBreak(BOOL on);
void FAR PASCAL CloseRDLL(void);
/** @brief "MODULE!Class" of a window. (18, w16's own) */
void FAR PASCAL WindowId(HWND h, LPSTR to);
#endif
