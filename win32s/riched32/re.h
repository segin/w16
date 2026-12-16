/**
 * @file re.h
 * @brief w16's RICHED32.DLL for its own Win32s (ARCHITECTURE.md 12.23a):
 *        the RICHEDIT class (RichEdit 1.0), native Win32 code on w16's
 *        USER32 and GDI32, behaving as 3.1's Win32s's does (W32RE,
 *        tests/win32s/w32re.c, its answers against 3.1's).
 *
 * The document is one array of characters with, for each, its character
 * format (an index into a table of CHARFORMATs) and its paragraph format
 * (an index into a table of PARAFORMATs; the one at a paragraph's CR is
 * the paragraph's). Paragraphs end in CR LF, counted as two characters as
 * 3.1's does (W32RE: "Second" at 13 after "Hello world\r\n"); a position
 * between the two is taken back to the CR. The document always ends in a
 * paragraph mark of its own, CR LF, not part of the text (WM_GETTEXT and
 * WM_GETTEXTLENGTH leave it out; a selection may reach past it: EM_SETSEL
 * 0, -1 gives 0 to the length plus 2).
 */
#ifndef RE_H
#define RE_H
#define NOGDICAPMASKS
#include <windows.h>
#include <richedit.h>

extern HINSTANCE re_inst;

/** The masks of all a format has, as 3.1's answers them (W32RE). */
#define RE_CFM_ALL 0xF800001FUL
#define RE_PFM_ALL 0x0000003FUL

/** A run of the line layout: a line of the window. */
typedef struct {
    LONG cp;                            /**< its first character */
    LONG n;                             /**< its characters (with the paragraph mark at a paragraph's end) */
    int y;                              /**< its top, in pixels from the document's */
    int h, asc;                         /**< its height and its baseline below its top */
    int x;                              /**< its left, from the formatting rectangle's (alignment, indents) */
    int w;                              /**< its width */
    BOOL par;                           /**< the paragraph's first line */
} LINE;

/** The undo record: the text taken out at cp and how much went in. */
typedef struct {
    BOOL can;
    LONG cp, ins;                       /**< where, and the characters inserted */
    char *txt;                          /**< the characters removed */
    WORD *cf, *pf;
    LONG n;                             /**< their count */
    BOOL typing;                        /**< typing goes on in the same record */
} UNDO;

/** A font of a character format, cached. */
typedef struct {
    HFONT font;
    int asc, desc, h;
    int wd[256];                        /**< each character's advance */
} FONTC;

/**
 * An OLE object in the text: it stands on a space of its own at cp
 * (W32RO: WM_GETTEXT gives "Before  after" with one at 7), its
 * interfaces held (COM pointers kept as void *: re.h has no OLE headers).
 */
typedef struct {
    LONG cp;
    BYTE clsid[16];
    void *obj, *stg, *site;             /**< IOleObject, IStorage, IOleClientSite (each one reference, or NULL) */
    SIZEL size;                         /**< HIMETRIC */
    DWORD aspect, flags, user;
} REOBJ;

/** A control. */
typedef struct {
    HWND h;
    DWORD style;
    /* the document */
    char *txt;
    WORD *cf, *pf;
    LONG len, cap;                      /**< characters, with the final paragraph mark */
    CHARFORMATA *cfs;                   /**< the formats in use */
    int ncfs, capcfs;
    PARAFORMAT *pfs;
    int npfs, cappfs;
    FONTC **fonts;                      /**< by character format */
    int capfonts;
    WORD defcf;                         /**< the default character format */
    WORD inscf;                         /**< the insertion point's, when set apart (0xFFFF: none) */
    LONG selmin, selmax, anchor;        /**< the selection; anchor: where a drag or Shift began */
    LONG limit;
    BOOL modified, readonly, hidesel, focus;
    BOOL edited;                        /**< an undoable edit since the text was last set whole */
    DWORD mask;                         /**< EM_SETEVENTMASK's */
    DWORD options;                      /**< ECO_* */
    COLORREF bk;
    BOOL bksys;
    UNDO undo;
    /* the layout */
    LINE *lines;
    int nlines, caplines;
    BOOL dirty;
    RECT fmt;                           /**< the formatting rectangle (client) */
    BOOL fmtset;                        /**< EM_SETRECT's, not the default */
    int yoff, xoff;                     /**< the scroll, in pixels */
    int dochigh, docwide;
    LONG targetwidth;                   /**< EM_SETTARGETDEVICE's line width (twips; 0 the window) */
    BOOL vbar, hbar;                    /**< scroll bars shown */
    int caretx;                         /**< the column kept by up and down */
    BOOL capture;
    EDITWORDBREAKPROCA wbproc;
    LPVOID olecb;
    int dragmode;                       /**< 0 characters, 1 words */
    FORMATRANGE band;                   /**< the last EM_FORMATRANGE that only measured (EM_DISPLAYBAND's) */
    BOOL hasband;
    REOBJ *objs;                        /**< the OLE objects, by cp */
    int nobjs, capobjs;
} RE;

/* ole.c */
void *re_ole_new(RE *e);
REOBJ *re_obj_at(RE *e, LONG cp);
int re_objs_in(RE *e, LONG a, LONG b);
void re_objs_edit(RE *e, LONG a, LONG b, LONG m);
void re_objs_free(RE *e);
BOOL re_obj_add(RE *e, const REOBJ *o);
void re_obj_draw(REOBJ *o, HDC dc, const RECT *r);
REOBJ *re_obj_hit(RE *e, int x, int y, RECT *r);   /* the object at a client point, its rectangle */
void re_obj_press(REOBJ *o);                        /* the button down on an object */
HRESULT re_obj_activate(RE *e, REOBJ *o, const MSG *m); /* its primary verb (a double click) */
HMETAFILE re_obj_metafile(REOBJ *o);

/* re.c */
BOOL re_insert_object(RE *e, LONG cp, const REOBJ *o);

/* doc.c */
void *re_alloc(DWORD n);
void *re_realloc(void *p, DWORD n);
void re_free(void *p);
BOOL doc_init(RE *e);
void doc_done(RE *e);
WORD cf_add(RE *e, const CHARFORMATA *f);
WORD pf_add(RE *e, const PARAFORMAT *f);
void cf_default_from_font(RE *e, HFONT f);
LONG doc_snap(RE *e, LONG cp);
LONG doc_textlen(RE *e);
LONG doc_parstart(RE *e, LONG cp);
LONG doc_parend(RE *e, LONG cp);
WORD doc_inscf(RE *e);
BOOL doc_replace(RE *e, LONG a, LONG b, const char *s, LONG n, const WORD *cfs, const WORD *pfs, WORD cf,
                 BOOL undoable, BOOL typing);
void doc_set_cf(RE *e, LONG a, LONG b, const CHARFORMATA *f);
void doc_set_pf(RE *e, LONG a, LONG b, const PARAFORMAT *f);
DWORD doc_get_cf(RE *e, LONG a, LONG b, CHARFORMATA *out);
DWORD doc_get_pf(RE *e, LONG a, LONG b, PARAFORMAT *out);
BOOL doc_undo(RE *e);
void doc_undo_clear(RE *e);
LONG doc_wordbreak(RE *e, int code, LONG cp);

/* layout.c */
FONTC *re_font(RE *e, WORD cf);
void re_fonts_clear(RE *e);
void re_layout(RE *e);
void re_paint(RE *e, HDC dc, const RECT *clip);
int re_line_of(RE *e, LONG cp);
void re_pos_of(RE *e, LONG cp, int *x, int *y);  /* client coordinates of a character's top left */
LONG re_cp_at(RE *e, int x, int y);
void re_caret(RE *e);
void re_scrollbars(RE *e);
void re_scroll_to_caret(RE *e);
void re_invalidate(RE *e);
int re_twips_x(int tw);
int re_twips_y(int tw);
LONG re_format_range(RE *e, FORMATRANGE *fr, BOOL render);

/* rtf.c */
LONG rtf_read(RE *e, EDITSTREAM *es, LONG a, LONG b);
LONG text_read(RE *e, EDITSTREAM *es, LONG a, LONG b);
LONG rtf_write(RE *e, EDITSTREAM *es, LONG a, LONG b, BOOL sel);
LONG text_write(RE *e, EDITSTREAM *es, LONG a, LONG b);
HGLOBAL rtf_to_global(RE *e, LONG a, LONG b);
LONG rtf_from_string(RE *e, const char *s, LONG a, LONG b);

/* re.c */
void re_notify_change(RE *e, BOOL selchange);
void re_notify_format(RE *e);
void re_notify_sel(RE *e);
void re_set_sel(RE *e, LONG a, LONG b, BOOL notify);
#endif
