/**
 * @file mplayer.h
 * @brief w16 Media Player (MPLAYER.EXE): shared definitions.
 *
 * Plays whatever has an MCI driver, as Windows 3.1's Media Player does, with the same window, commands to the drivers
 * and settings. Made from a clean-room specification and from 3.1's screens at run time (tests/mmsystem/mprog.sh
 * mplayer). main.c: the window and what the user does; device.c: the list of devices and opening; play.c: the device
 * that is open; ctrls.c: buttons, position bar, scale; scale.c: the scale's arithmetic. Medium model, no C runtime.
 */
#ifndef MPLAYER_H
#define MPLAYER_H

#define OEMRESOURCE
#include <windows.h>
#ifndef RC_INVOKED
#include <mmsystem.h>
#include <shellapi.h>
#include <commdlg.h>
#include <string.h>
#include "scale.h"

int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);
#endif

#define ICO_APP         10
#define DLG_MAIN        11
#define ACC_MAIN        1

/* the controls */
#define ID_SCALE        20
#define ID_BAR          21
#define ID_UNIT         22
#define ID_PLAY         23
#define ID_PAUSE        24
#define ID_STOP         25
#define ID_EJECT        28

/* the menu */
#define CMD_SEARCH      119
#define CMD_OPEN        120
#define CMD_EXIT        121
#define CMD_TIME        122
#define CMD_TRACKS      123
#define CMD_HELP        124
#define CMD_HELPHELP    128
#define CMD_ABOUT       129
#define CMD_DEVICE      130             /* and one for each device behind it */

/* texts */
#define TXT_APP         100
#define TXT_MEMORY      103
#define TXT_INUSE       105
#define TXT_CANTPLAY    108
#define TXT_NOTREADY    132
#define TXT_TITLE       133
#define TXT_NOFORMAT    137
#define TXT_FAILED      138
#define TXT_NODEVICE    143
#define TXT_HOURS       151
#define TXT_MINUTES     152
#define TXT_SECONDS     153
#define TXT_MSEC        154
#define TXT_FRAMES      155
#define TXT_TRACKS      156
#define TXT_NOTRACKS    157
#define TXT_ALLFILES    158

#ifndef RC_INVOKED
#define BAR_RANGE       4096            /* the position bar's */
#define BARM_SETPOS     (WM_USER + 1)   /* its position, in wParam */
#define PATH_MAX        145

/* a device: what it can do (as 3.1 keeps it in MPLAYER.INI) */
#define DEV_SIMPLE      0x01
#define DEV_FILES       0x02
#define DEV_COMPOUND    0x04
#define DEV_PLAYS       0x10
#define DEV_MAX         49
struct device {
    char key[32];               /**< its name in SYSTEM.INI [mci] */
    char name[64];              /**< what the user reads */
    WORD can;                   /**< DEV_ */
};

/** What the player shows. */
enum state { ST_NONE, ST_NOTREADY, ST_STOPPED, ST_PAUSED, ST_PLAYING, ST_OPEN, ST_SEEKING, ST_OTHER };

/** The medium in the device that is open. */
struct medium {
    DWORD start, length;
    UINT tracks, first;         /**< how many, and the first one's number */
    HGLOBAL at;                 /**< where they start (DWORDs) */
    BOOL known;                 /**< asked for since the last change */
};

/* main.c */
extern HINSTANCE inst;
extern HWND wnd;
extern BOOL first_copy, show_tracks, window_active;
extern char app_name[32], sign_decimal, sign_time;
LPCSTR text(UINT id);
int say(LPCSTR what);

/* device.c */
extern struct device devices[DEV_MAX + 1];      /* (0: none, "All files") */
extern int device_count;
BOOL find_devices(HINSTANCE prev);
void devices_menu(HMENU m);
void check_device(void);
BOOL open_medium(int device, LPCSTR file);
BOOL ask_medium(int device);
BOOL CALLBACK __export OpenHook(HWND, UINT, WPARAM, LPARAM);

/* play.c */
extern UINT player;             /**< the MCI device that is open, 0 none */
extern enum state now;
extern struct medium medium;
extern BOOL in_frames;
BOOL player_open(LPCSTR type, LPCSTR file, LPCSTR name);
void player_close(void);
void player_timer(void);
void refresh(BOOL all);
void focus(void);
void command(UINT id);
void scrolled(UINT code, UINT pos);

/* ctrls.c */
BOOL register_controls(void);
void colours(void);
void end_controls(void);
extern HBRUSH br_face;
#endif
#endif
