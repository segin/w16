/**
 * @file winmine.h
 * @brief w16 Minesweeper: the window's definitions and resource IDs
 * (ARCHITECTURE.md 15.37). Windows 3.1's window, menus and settings; the
 * pictures, texts and code are w16's own (tools/mineart.py).
 */
#ifndef W16_WINMINE_H
#define W16_WINMINE_H

#include <windows.h>
#include <shellapi.h>
#include "game.h"

int FAR PASCAL ShellAbout(HWND, LPCSTR, LPCSTR, HICON);   /* SHELL.22 */

#define IDI_MINE        100
#define IDM_MENU        500
#define IDA_ACCEL       501

/* the pictures; their black and white ones follow each */
#define IDB_CELLS       410
#define IDB_DIGITS      420
#define IDB_FACES       430

#define IDM_NEW         510
#define IDM_EXIT        512
#define IDM_BEGINNER    521             /* and the next two, and Custom */
#define IDM_CUSTOM      524
#define IDM_MARKS       527
#define IDM_BEST        528
#define IDM_COLOR       529
#define IDM_CONTENTS    591
#define IDM_SEARCH      593
#define IDM_HELPHELP    594
#define IDM_ABOUT       596

#define IDD_CUSTOM      80
#define IDC_HEIGHT      141
#define IDC_WIDTH       142
#define IDC_MINES       143
#define IDD_NAME        600
#define IDC_PROMPT      601
#define IDC_NAME        602
#define IDD_BEST        700
#define IDC_TIME1       701             /* time, name; time, name; ... */
#define IDC_RESET       777

/* the strips' pictures, from the top (tools/mineart.py); open cells are
 * their number */
#define CELL_QUERYDOWN  9
#define CELL_MINE       10
#define CELL_WRONG      11
#define CELL_BLOWN      12
#define CELL_QUERY      13
#define CELL_FLAG       14
#define CELL_COVERED    15
#define DIGIT_MINUS     11
#define FACE_SMILE      0
#define FACE_CAREFUL    1
#define FACE_DEAD       2
#define FACE_COOL       3
#define FACE_PRESSED    4

#endif
