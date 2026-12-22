/**
 * @file charmap.h
 * @brief w16 Character Map: shared definitions (ARCHITECTURE.md 15.16).
 *
 * The Windows 3.1 Character Map's window, controls, texts, keystroke
 * hints and clipboard formats, observed on 3.1 with SNAP (dumps,
 * screenshots, the clipboard's bytes, WIN.INI); the icon is w16's own.
 */
#ifndef W16_CHARMAP_H
#define W16_CHARMAP_H

#include <windows.h>

/* resources */
#define IDI_CHARMAP     1
#define BMP_FONTTYPE    2               /* the TrueType mark (tools/mkcdart.py) */

/* the dialog's controls (3.1's IDs) */
#define IDC_HELP        100
#define IDC_CLOSE       101
#define IDC_COPY        102
#define IDC_SELECT      103
#define IDC_TOCOPY      104
#define IDC_FONT        105
#define IDC_FONTLABEL   106
#define IDC_COPYLABEL   107
#define IDC_GRID        108

/* strings */
#define IDS_TITLE       1
#define IDS_HELPFILE    2
#define IDS_RTF         3               /* "Rich Text Format" */
#define IDS_KEYSTROKE   4               /* "Keystroke: " */
#define IDS_SPACEBAR    5
#define IDS_CTRL        6
#define IDS_CTRLALT     7
#define IDS_SHIFTCTRLALT 8
#define IDS_ALT0        9               /* "Alt+0" */
#define IDS_INISECTION  10              /* "MSCharMap" */
#define IDS_INIKEY      11              /* "Font" */
#define IDS_DEFFONT     12              /* "Symbol" */
#define IDS_TOPIC       100             /* + control ID - IDC_HELP: the status line */

#define NCOLS           32
#define NROWS           7
#define FIRSTCHAR       0x20

/* grid.c */
BOOL grid_register(HINSTANCE inst);
void grid_set_font(HWND grid, const LOGFONT FAR *lf);
int grid_selected(HWND grid);
void grid_size(int w, int h, int *cx, int *cy);
int grid_font_height(void);
void frame_bar(HDC dc, int x, int y, int w, int h);

/* the grid tells its parent (WM_COMMAND, this ID's notification codes) */
#define GN_SELCHANGE    1               /* the selected character changed */
#define GN_DBLCLK       2               /* double click: append it */

/* charmap.c */
extern HINSTANCE g_inst;
int rstr(UINT id, LPSTR buf, int cb);

#endif
