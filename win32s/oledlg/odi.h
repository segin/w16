/**
 * @file odi.h
 * @brief w16's OLEDLG: what its parts share (oledlg.c).
 */
#ifndef ODI_H
#define ODI_H

#include <windows.h>
#include <ole2.h>
#include <oledlg.h>

/** The fields every OLEUI...A structure starts with. */
typedef struct {
    DWORD cbStruct;
    DWORD dwFlags;
    HWND hWndOwner;
    LPCSTR lpszCaption;
    LPFNOLEUIHOOK lpfnHook;
    LPARAM lCustData;
    HINSTANCE hInstance;
    LPCSTR lpszTemplate;
    HRSRC hResource;
} OLEUISTD;

/** A dialog template's control, in dialog units. */
typedef struct {
    LPCSTR cls;                         /* an atom (0x80 button ...) or a class name */
    int id;
    DWORD style;
    short x, y, cx, cy;
    const char *text;
} OD_CTL;

/** A dialog template, in dialog units. */
typedef struct {
    const char *caption;
    short x, y, cx, cy;
    int n;
    const OD_CTL *c;
    DWORD style;                        /* (more styles: DS_ABSALIGN for the busy box) */
} OD_DLG;

#define C_BUTTON ((LPCSTR)0x80)
#define C_EDIT ((LPCSTR)0x81)
#define C_STATIC ((LPCSTR)0x82)
#define C_LISTBOX ((LPCSTR)0x83)

/** @name The icon box's and result image's messages (w16's own numbers) */
/** @{ */
#define IBXM_IMAGESET (WM_USER + 0)
#define IBXM_IMAGEGET (WM_USER + 1)
#define IBXM_IMAGEFREE (WM_USER + 2)
#define RIM_IMAGESET (WM_USER + 0)
#define RIM_IMAGEQUERY (WM_USER + 1)
#define RESULTIMAGE_NONE 0xFFFF
#define RESULTIMAGE_PASTE 0
#define RESULTIMAGE_EMBED 1
#define RESULTIMAGE_EMBEDICON 2
#define RESULTIMAGE_LINK 3
#define RESULTIMAGE_LINKICON 4
/** @} */

extern HINSTANCE od_inst;

UINT od_check(const void *p, DWORD size);
INT_PTR od_run(const OD_DLG *d, const OLEUISTD *s, DLGPROC proc, LPARAM l);
HGLOBAL od_template(const OD_DLG *d, LPCSTR caption);
BOOL od_can_convert(REFCLSID c, WORD fmt);    /* convert.c */
HICON od_hicon_of_class(REFCLSID clsid);      /* icon.c */
HGLOBAL od_template_(const OD_DLG *d, LPCSTR caption, int kind);
void od_usertype(REFCLSID clsid, char *out, int n);
void od_clsid_str(REFCLSID clsid, char *out);
BOOL od_str_clsid(const char *s, CLSID *clsid);
void od_draw_metapict(HDC dc, HGLOBAL g, const RECT *r);
void od_plain_font(HWND d, const int *ids);     /* these controls in the dialog font, normal weight */
void OleUIMetafilePictIconFree(HGLOBAL g);
HGLOBAL od_icon_of_class(REFCLSID clsid, const char *label);
HGLOBAL od_icon_of_file(const char *file, BOOL link);

#endif
