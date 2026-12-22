/**
 * @file reversi.h
 * @brief w16 Reversi: the window's definitions and resource IDs
 * (ARCHITECTURE.md 15.17). The traditional game with w16's own board,
 * menus, computer player and texts; no other program's game copied
 * (ARCHITECTURE.md 6.8).
 */
#ifndef W16_REVERSI_H
#define W16_REVERSI_H

#include <windows.h>
#include <shellapi.h>
#include "game.h"

int FAR PASCAL ShellAbout(HWND, LPCSTR, LPCSTR, HICON);   /* SHELL.22 */

#define IDI_REVERSI     1
#define IDM_MENU        1
#define IDA_ACCEL       1
#define IDD_OPTIONS     100
#define IDD_STATS       101
#define IDD_RULES       102

#define IDM_NEW         100
#define IDM_UNDO        101
#define IDM_HINT        102
#define IDM_OPTIONS     103
#define IDM_STATS       104
#define IDM_EXIT        105
#define IDM_RULES       110
#define IDM_ABOUT       111

#define IDC_BLACK       200             /* three in a row: PLAY_* */
#define IDC_WHITE       201
#define IDC_BOTH        202
#define IDC_LEVEL       210             /* and RV_LEVELS - 1 more */
#define IDC_MARKS       220
#define IDC_ANIMATE     221
#define IDC_STATTEXT    230
#define IDC_CLEAR       231

/* who the person plays */
#define PLAY_BLACK      0
#define PLAY_WHITE      1
#define PLAY_BOTH       2

/** @brief The options, kept in REVERSI.INI. */
typedef struct {
    int play;                           /* PLAY_* */
    int level;
    int marks;                          /* show where one can play */
    int animate;                        /* pieces turn over visibly */
} OPTIONS;

#endif
