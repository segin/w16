/**
 * @file cc.h
 * @brief COMMCTRL.DLL, the 16-bit common controls of Windows for
 * Workgroups 3.11, w16's own (ARCHITECTURE.md, COMMCTRL): the toolbar and
 * the status bar with the functions round them, the header, the up-down
 * control, the track bar and the drag lists. w16's File Manager uses it
 * (shell/winfile/bars.c); so can Microsoft's, whose toolbar then is ours.
 *
 * The interface is the documented one (the messages, notifications and
 * structures later versions kept); what those descriptions leave open, and
 * the look, was observed on WfW 3.11's library with the probe CCP.EXE
 * (tests/apps/ccp.c, obs CC1, CC2) and in its File Manager (obs WW1-WW3).
 */
#ifndef CC_H
#define CC_H
#include <windows.h>

#define CCAPI   __loadds FAR PASCAL     /* (exported by commctrl.lnk) */

/* window styles both have */
#define CCS_TOP         0x0001L
#define CCS_NOMOVEY     0x0002L
#define CCS_BOTTOM      0x0003L
#define CCS_NORESIZE    0x0004L
#define CCS_NOHILITE    0x0010L
#define CCS_ADJUSTABLE  0x0020L

/* a toolbar's button; iBitmap of a separator is its width */
typedef struct {
    int iBitmap, idCommand;
    BYTE fsState, fsStyle;
    int iString;
} TBBUTTON, FAR *LPTBBUTTON;

#define TBSTATE_CHECKED 0x01
#define TBSTATE_PRESSED 0x02
#define TBSTATE_ENABLED 0x04
#define TBSTATE_HIDDEN  0x08
#define TBSTYLE_SEP     0x01
#define TBSTYLE_CHECK   0x02
#define TBSTYLE_GROUP   0x04

#define TB_ENABLEBUTTON     (WM_USER + 1)
#define TB_CHECKBUTTON      (WM_USER + 2)
#define TB_PRESSBUTTON      (WM_USER + 3)
#define TB_HIDEBUTTON       (WM_USER + 4)
#define TB_ISBUTTONENABLED  (WM_USER + 9)
#define TB_ISBUTTONCHECKED  (WM_USER + 10)
#define TB_ISBUTTONPRESSED  (WM_USER + 11)
#define TB_ISBUTTONHIDDEN   (WM_USER + 12)
#define TB_SETSTATE         (WM_USER + 17)
#define TB_GETSTATE         (WM_USER + 18)
#define TB_ADDBITMAP        (WM_USER + 19)
#define TB_ADDBUTTONS       (WM_USER + 20)
#define TB_INSERTBUTTON     (WM_USER + 21)
#define TB_DELETEBUTTON     (WM_USER + 22)
#define TB_GETBUTTON        (WM_USER + 23)
#define TB_BUTTONCOUNT      (WM_USER + 24)
#define TB_COMMANDTOINDEX   (WM_USER + 25)
#define TB_SAVERESTORE      (WM_USER + 26)
#define TB_CUSTOMIZE        (WM_USER + 27)

/* WM_COMMAND from the toolbar: wParam its ID, HIWORD(lParam) one of */
#define TBN_BEGINDRAG       0x0201
#define TBN_ENDDRAG         0x0203
#define TBN_BEGINADJUST     0x0204
#define TBN_ADJUSTINFO      0x0205
#define TBN_ENDADJUST       0x0206
#define TBN_RESET           0x0207
#define TBN_QUERYINSERT     0x0208
#define TBN_QUERYDELETE     0x0209
#define TBN_TOOLBARCHANGE   0x020A
#define TBN_CUSTHELP        0x020B

#define SB_SETTEXT          (WM_USER + 1)
#define SB_GETTEXT          (WM_USER + 2)
#define SB_GETTEXTLENGTH    (WM_USER + 3)
#define SB_SETPARTS         (WM_USER + 4)
#define SB_SETBORDERS       (WM_USER + 5)
#define SB_GETPARTS         (WM_USER + 6)
#define SB_GETBORDERS       (WM_USER + 7)
#define SB_SETMINHEIGHT     (WM_USER + 8)
#define SB_SIMPLE           (WM_USER + 9)
#define SBT_NOBORDERS       0x0100
#define SBT_POPOUT          0x0200

/* the cursors of a drag list */
#define IDC_DLCOPY      301
#define IDC_DLMOVE      302

/* CreateMappedBitmap */
typedef struct {
    COLORREF from, to;
} COLORMAP, FAR *LPCOLORMAP;

/* the Customize Toolbar box */
#define DLG_CUSTOMIZE   200
#define IDC_CURRENT     203
#define IDC_AVAILABLE   201
#define IDC_RESET       202
#define IDC_REMOVE      204
#define IDC_APPHELP     205
#define IDC_MOVEUP      206
#define IDC_MOVEDOWN    207
#define IDS_SEPARATOR   1
#define IDS_SYSMENU     0x100           /* + a system command's (id - F000h) / 16 */

/* a toolbar's data */
typedef struct {
    HBITMAP bm;
    int count;
    BOOL own;
} TBBITMAPS;

typedef struct {
    HWND hwnd;
    int n;                              /* buttons */
    HGLOBAL hbtn;                       /* TBBUTTONs */
    int nbm;
    TBBITMAPS bm[16];
    HGLOBAL strings;                    /* TB_ADDSTRING's */
    int pressed;                        /* the button the mouse holds, or -1 */
    BOOL in;                            /* (the pointer on it) */
    int drag;                           /* the button dragged with Shift, or -1 */
    BOOL custom;                        /* the box is up */
} TB, FAR *LPTB;

extern HINSTANCE cc_inst;

/* lib.c */
HBITMAP CCAPI CreateMappedBitmap(HINSTANCE, int, WORD, LPCOLORMAP, int);
BOOL CCAPI WritePrivateProfileStruct(LPCSTR, LPCSTR, LPVOID, UINT, LPCSTR);
BOOL CCAPI GetPrivateProfileStruct(LPCSTR, LPCSTR, LPVOID, UINT, LPCSTR);
HGLOBAL cc_alloc(DWORD n, LPVOID FAR *p);
void cc_free(LPVOID p);
void cc_copy(LPVOID d, const void FAR *s, WORD n);
void cc_fill(HDC dc, int x0, int y0, int x1, int y1, int color);
void cc_edge(HDC dc, const RECT FAR *r, BOOL sunken);
HFONT cc_font(void);

/* header.c, draglist.c */
void header_end(void);
int CCAPI LBItemFromPt(HWND, POINT, BOOL);

/* toolbar.c */
LPTBBUTTON tb_lock(LPTB t);
void tb_unlock(LPTB t);
BOOL tb_insert(LPTB t, int at, const TBBUTTON FAR *b);
BOOL tb_delete(LPTB t, int at);
void tb_draw_button(LPTB t, HDC dc, int x, int y, const TBBUTTON FAR *b);
LRESULT tb_notify(LPTB t, int item, WORD code);
void tb_customize(LPTB t);              /* custom.c */
#define TB_CX   24                      /* a button (its right line the next one's left) */
#define TB_CY   22
#endif
