/**
 * @file pbrush.h
 * @brief w16 Paintbrush (PBRUSH.EXE): shared declarations.
 *
 * Written from a clean-room behavioural specification of Windows 3.1's
 * Paintbrush and from observation of it (PB1, tests/scripts/pbrush/
 * layout.txt under tests/wrobs.sh: the window classes, their places and
 * styles, the menus). The tool pictures are w16's own.
 *
 * The windows (PB1, 3.1's at its first start, client coordinates of the
 * frame): pbParent (WS_OVERLAPPEDWINDOW, 636 by 408), pbTool (2,2, 57 by
 * 278: two columns of nine tools), pbSize (2,283, 57 by 76, WS_BORDER:
 * the line widths), pbPaint (62,2, 551 by 318, WS_BORDER, both scroll
 * bars: the picture), pbColor (62,322, 550 by 34, WS_BORDER: the colour
 * swatch and the 28 colours).
 */
#ifndef PBRUSH_H
#define PBRUSH_H

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

/** the largest picture side w16 makes, pixels (past it: "Not enough memory
    to edit image.", as Windows 3.1 said for 19200 by 14400) */
#define PB_MAXSIZE 4000

/** PBRUSH.DLL's banded BitBlt (vbm.c) */
BOOL FAR PASCAL VBitBlt(HDC, int, int, int, int, HDC, int, int, DWORD);

int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);   /* SHELL.22 (not in the 3.1 SDK's headers) */

/** @name Menu commands (the specification's numbers) */
/** @{ */
#define CMD_NEW 101
#define CMD_OPEN 102
#define CMD_SAVE 103
#define CMD_SAVEAS 104
#define CMD_PRINT 105
#define CMD_VIEWPIC 106
#define CMD_ATTRIBS 107
#define CMD_EXIT 110
#define CMD_PAGESETUP 111
#define CMD_PRINTSETUP 112
#define CMD_UNDO 201
#define CMD_PASTE 204
#define CMD_COPYTO 205
#define CMD_PASTEFROM 206
#define CMD_CUT 207
#define CMD_COPY 208
#define CMD_FONTS 300
#define CMD_REGULAR 401
#define CMD_BOLD 402
#define CMD_ITALIC 403
#define CMD_UNDERLINE 404
#define CMD_OUTLINE 405
#define CMD_SHADOW 406
#define CMD_FLIPH 601
#define CMD_FLIPV 602
#define CMD_INVERSE 603
#define CMD_SHRINKGROW 604
#define CMD_TILT 605
#define CMD_CLEAR 606
#define CMD_ZOOMIN 701
#define CMD_ZOOMOUT 702
#define CMD_BRUSHES 703
#define CMD_EDITCOLORS 704
#define CMD_GETCOLORS 705
#define CMD_SAVECOLORS 706
#define CMD_CURSORPOS 707
#define CMD_OMITPIC 709
#define CMD_TOOLS 801
#define CMD_PALETTE 802
#define CMD_HELPINDEX 1001
#define CMD_ABOUT 1002
#define CMD_HELPHELP 1003
#define CMD_HELPSEARCH 1004
/** @} */

/** @name Dialog controls (3.1's IDs, PB2) */
/** @{ */
#define ID_WIDTH 100
#define ID_HEIGHT 101
#define ID_IN 102
#define ID_CM 103
#define ID_PELS 104
#define ID_XPOS 111
#define ID_YPOS 112
#define ID_SHAPE0 113
#define ID_RBAR 119
#define ID_GBAR 120
#define ID_BBAR 121
#define ID_DEFAULT 122
#define ID_SAMPLE 123
#define ID_BW 134
#define ID_COLOR 135
#define ID_REDIT 151
#define ID_GEDIT 152
#define ID_BEDIT 153
#define ID_COLORSGRP 157
#define ID_COMMA 211
/** @} */

/** @name The tools, in the toolbox's order (left column, right column, row by row) */
/** @{ */
enum {
    T_SCISSORS, T_PICK, T_AIRBRUSH, T_TEXT, T_COLORERASER, T_ERASER, T_ROLLER, T_BRUSH,
    T_CURVE, T_LINE, T_BOX, T_FBOX, T_RBOX, T_FRBOX, T_ELLIPSE, T_FELLIPSE, T_POLYGON, T_FPOLYGON,
    T_COUNT
};
/** @} */

#define NCOLORS 28
#define NSIZES 8

/** @name The image and the state (main.c) */
/** @{ */
extern HINSTANCE g_inst;
extern HWND g_frame, g_paint, g_tool, g_size, g_color;
extern HDC g_imgdc;                     /**< the picture's memory DC */
extern HBITMAP g_img;                   /**< the picture */
extern int g_imgw, g_imgh;
extern HDC g_undodc;                    /**< the picture before the last operation */
extern HBITMAP g_undo;
extern BOOL g_canundo, g_dirty;
extern int g_tool_cur;                  /**< T_* */
extern int g_size_cur;                  /**< 0..NSIZES-1 */
extern int g_fg, g_bg;                  /**< palette indices */
extern COLORREF g_colors[NCOLORS];
extern int g_brush_shape;               /**< 0 square ... 5 backslash */
extern BOOL g_mono;                     /**< black and white pictures */
extern char g_path[144];
/** @} */

/* main.c */
void pb_zero(void FAR *p, UINT n);
void pb_title(void);
void pb_layout(void);
BOOL pb_new_image(int w, int h);
void pb_undo_save(void);
COLORREF pb_fg(void);
COLORREF pb_bg(void);
int pb_width(void);                     /**< the line width in pixels */

/* tools.c */
BOOL tools_register(HINSTANCE inst);

/* canvas.c */
BOOL canvas_register(HINSTANCE inst);
void canvas_zoom_in(void);
void canvas_zoom_out(void);
void canvas_scrollbars(void);
void canvas_cancel(void);

/* file.c */
/** @name File types (Save As's list, in its order; MSP read only) */
/** @{ */
#define FT_PCX 0
#define FT_BMP1 1
#define FT_BMP4 2
#define FT_BMP8 3
#define FT_BMP24 4
#define FT_MSP 5
/** @} */
/** The Save As types' filter (each type's name, then its pattern). */
#define FT_FILTER "PCX files (*.PCX)\0*.pcx\0Monochrome bitmap (*.BMP)\0*.bmp\0" \
                  "16 Color bitmap (*.BMP)\0*.bmp\0256 Color bitmap (*.BMP)\0*.bmp\0" \
                  "24-bit bitmap (*.BMP)\0*.bmp\0"
extern int g_ftype;                     /**< the picture's file type */
BOOL file_load(LPCSTR path);
BOOL file_save(LPCSTR path);
HBITMAP file_load_bitmap(LPCSTR path, int *w, int *h);
BOOL file_save_bitmap(LPCSTR path, HDC dc, HBITMAP bm, int w, int h, int type);

/* view.c */
BOOL view_register(HINSTANCE inst);
void view_picture(void);
void view_cursorpos_toggle(void);
void view_cursorpos(int x, int y);

/* ole.c */
extern BOOL g_embedded;                 /**< started by OLE (-Embedding) */
BOOL ole_start(LPSTR cmd);
void ole_update(void);
void ole_end(void);
BOOL ole_close_query(void);
void ole_disconnect(void);
void ole_copy_cutout(const RECT FAR *r);

/* print.c */
void print_command(UINT id);

/* dialogs.c */
void options_command(UINT id, BOOL (*ask_save)(void));
void pb_default_size(int *w, int *h);

/* text.c */
void text_click(POINT p);
void text_char(UINT c);
void text_commit(void);
void text_command(UINT id);
void curve_mouse(UINT msg, POINT p, BOOL held);
void curve_cancel(void);

/* cutout.c */
BOOL cut_active(void);
void cut_paint(HDC dc, int ox, int oy);
BOOL cut_mouse(UINT msg, POINT p, BOOL right);
void cut_commit(void);
void cut_command(UINT id);
void cut_paste_bitmap(HBITMAP bm, int w, int h, int x, int y);

#endif
