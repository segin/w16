/*
 * cci.h - w16's COMCTL32.DLL for its own Win32s (ARCHITECTURE.md 12.23a),
 * internal: the common controls Win32s 1.30c has, native Win32 code on
 * w16's USER32 and GDI32, drawn as 3.1's Win32s draws them (W32CC, a
 * screen of each, against 3.1's). The classes are W32C's on 3.1: twelve,
 * all CS_GLOBALCLASS, 4 extra window bytes (a control's data pointer)
 * but the hotkey's 24.
 */
#ifndef CCI_H
#define CCI_H
#define NOGDICAPMASKS
#define WINCOMMCTRLAPI                  /* (COMCTL32 itself: its own functions are not imported) */
#include <windows.h>
#include <commctrl.h>

extern HINSTANCE cc_inst;

/* a control's data, in its window's first extra DWORD */
#define CC_DATA(h, T) ((T *)GetWindowLongA((h), 0))
#define CC_SETDATA(h, p) SetWindowLongA((h), 0, (LONG)(p))

void *cc_alloc(DWORD n);
void cc_free(void *p);

/* drawing: 3.1's colours (COLOR_BTNFACE, BTNSHADOW, BTNHIGHLIGHT,
   WINDOWFRAME); edges one pixel wide */
void cc_fill(HDC dc, const RECT *r, int color);
void cc_frame(HDC dc, const RECT *r, int tl, int br);   /* top-left, bottom-right colours */
void cc_sunken(HDC dc, const RECT *r);                  /* shadow top-left, highlight bottom-right */
void cc_raised(HDC dc, const RECT *r);
void cc_edge_raised(HDC dc, const RECT *r);             /* Windows 95's raised edge in 3.1's colours */
void cc_edge_item(HDC dc, const RECT *r);               /* a header item's, the tab body's */
char *cc_strdup(const char *s);
HFONT cc_font(HWND h);
HFONT cc_small_font(void);                              /* MS Sans Serif 8 */                                  /* the control's font (WM_SETFONT's, else the System font) */

/* notifications to the parent: WM_NOTIFY with an NMHDR first */
LRESULT cc_notify(HWND h, UINT code, NMHDR *nm);
LRESULT cc_command(HWND h, UINT code);

/* the classes' window procedures */
LRESULT CALLBACK progress_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK status_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK trackbar_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK updown_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK hotkey_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK header_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK tab_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK toolbar_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK listview_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK treeview_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK tooltips_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK animate_proc(HWND, UINT, WPARAM, LPARAM);
#endif
