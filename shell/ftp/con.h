/**
 * @file con.h
 * @brief A window of text with a line to type in, for programs written as if
 * for a terminal (FTP.EXE; ARCHITECTURE.md 15.24).
 */
#ifndef W16_CON_H
#define W16_CON_H
#include <windows.h>

#define IDM_EXIT    1
#define IDM_COPY    2
#define IDM_PASTE   3
#define IDM_ALL     4
#define IDM_CLEAR   5
#define IDM_STOP    6
#define IDM_ABOUT   7

extern HWND con;
extern BOOL con_closing;        /* the user closed the window: end soon */
extern BOOL con_stop;           /* Ctrl+C or Esc: what goes on is to stop */
extern void (*con_interrupt)(void);     /* called with either */

BOOL con_open(HINSTANCE hi, HINSTANCE prev, int how, LPCSTR title);
void con_write(LPCSTR s, int n);
void __cdecl con_print(LPCSTR fmt, ...);        /* wsprintf's; strings far, below 1 KB */
int con_gets(char *b, int size, BOOL echo);     /* a line without its end; -1: closing or stopped */
int con_width(void);                            /* columns */
void con_yield(void);                           /* messages, while something goes on */
#endif
