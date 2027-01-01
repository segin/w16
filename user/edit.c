/**
 * @file edit.c
 * @brief The EDIT class: single-line and multi-line edit controls.
 *
 * The state (ED) is a block of USER's object heap (uheap.c), not of
 * DGROUP (3.1's edit control costs DGROUP only its WND: US15), the
 * window's first extra word the state's handle, reached through E() on
 * every use (nothing in the heap is held across a call that allocates in
 * it or sends a message).
 *
 * The text, as on 3.1 (probe US20), is a moveable local block, never
 * locked, in the local heap of the data segment the window's hInstance
 * names - the application's own DS for a control it creates, so that
 * EM_GETHANDLE gives it a handle it can LocalLock, LocalReAlloc and give
 * back with EM_SETHANDLE (Notepad reads and writes files so). A dialog
 * without DS_LOCALEDIT gives its edit controls a 2000-byte segment of
 * their own instead (dlg.c); a control whose hInstance has no local heap
 * gets a private one. The block is len + 33 bytes when made or grown
 * (3.1: 34 empty, 30038 for 30005 characters; never shrunk by WM_SETTEXT;
 * EM_SETHANDLE sizes the new block so, 20 bytes holding 8 characters
 * became 42); EM_SETHANDLE leaves the old block to the application and
 * clears the modified flag; DestroyWindow frees the block. Its characters
 * are read where they are each time, the length is the control's (3.1:
 * text changed behind the control's back is seen up to the old length).
 * A pointer into it is made by lh_deref (LocalLock, LocalUnlock) and is
 * good until the next allocation in that heap. Single-line controls keep
 * their text the same way, but EM_GETHANDLE gives them 0 (3.1).
 *
 * A multi-line control keeps its lines' starts in a second block of the
 * same heap, 2 bytes a line (3.1 keeps them there too: Notepad's limit
 * depends on the number of lines, US21, ARCHITECTURE.md 15.1), made again
 * whenever the text, the width or the font changes. Without
 * ES_AUTOHSCROLL its lines wrap at its format rectangle (probe US35 on
 * Windows 3.1, ARCHITECTURE.md 10.4):
 *   - a line holds what fits (a character fits while the line's width
 *     with it is no more than the rectangle's); then it breaks after the
 *     last space or tab before the character that did not fit, or after
 *     that character when it is itself the first space after a word (one
 *     space may hang past the edge), else at that character (a word
 *     longer than the line is cut; at least one character a line);
 *     hyphens and other punctuation are no break;
 *   - CR LF ends a line, and so does CR CR LF (EM_FMTLINES' soft break);
 *     a lone CR or LF is a character like any other; neither belongs to
 *     the line (EM_LINELENGTH, EM_GETLINE);
 *   - EM_FMTLINES TRUE writes CR CR LF into the text at every soft
 *     break, FALSE takes every CR CR LF out again;
 *   - a position at a soft break is the next line's start; the caret is
 *     shown at the end of the line before after End, Up, Down or a click
 *     past the line's end, and after typing there.
 * The format rectangle (EM_GETRECT) is the client area, 4 pixels in with
 * WS_BORDER (whose frame the control draws in its client area, as a
 * single-line one), cut to whole lines; EM_SETRECT sets it (the border's
 * inset applied again), a resize puts it back to the client area.
 *
 * Undo (EM_UNDO, WM_UNDO, Alt+Backspace; EM_CANUNDO, EM_EMPTYUNDOBUFFER):
 * one record, what the last change inserted and deleted; see undo_*.
 *
 * Drawing (measured on US4's dialogs; UNVERIFIED in detail): the text
 * starts 1 pixel inside the border, the selection in the Highlight colours.
 *
 * Window extra bytes (3.1's class has 6, US2): word 0 the state block.
 */
#include "user.h"

/** The text's limit at the start (3.1 SDK; US20). */
#define DEF_LIMIT   30000
/** The most a text's block can hold: its size, len + 33, is a WORD. */
#define TEXT_SPARE  33
#define TEXT_MAX    (0xFFFF - TEXT_SPARE)
/** The size of edit_segment's segment (3.1: 7D0h). */
#define SEG_SIZE    2000
/** Tab stops kept on the stack; more go in a block. */
#define TABS_NEAR   16
/** The id of a combo box's edit (combo.c). */
#define COMBO_EDIT  1001
/** Where the caret goes when its line is out of view (US35 on 3.1). */
#define CARET_AWAY  (-20000)
/** The key state's bit for a key that is down. */
#define KEY_DOWN    0x8000
/** EM_GETHANDLE and EM_SETHANDLE; EM_GETTHUMB is a message and, in WM_VSCROLL
 *  and WM_HSCROLL, a scroll code (Schulman ch. 7). */
#define EM_SETHANDLE_ (WM_USER + 12)
#define EM_GETHANDLE_ (WM_USER + 13)
#define EM_GETTHUMB   (WM_USER + 14)
/** Characters of WM_CHAR that are commands. */
#define CH_COPY     0x03
#define CH_PASTE    0x16
#define CH_CUT      0x18
#define CH_UNDO     0x1A

/** What a change is, for undo. */
#define K_OTHER   0             /* paste, cut, clear */
#define K_TYPE    1             /* a character typed */
#define K_BACK    2             /* Backspace */
#define K_DEL     3             /* Delete */
#define K_NOUNDO  4             /* EM_REPLACESEL */

HWND edit_kill_to;              /* the window a WM_KILLFOCUS gave the focus to */
BOOL combo_key(HWND combo, UINT msg, WPARAM wp, LPARAM lp);    /* combo.c */

/** A control's state. */
typedef struct ED {
    WORD   text;                /* moveable local block of hseg, NUL-terminated */
    HANDLE hseg;                /* the segment its heap is in (a global handle) */
    WORD   sel;                 /* its selector, taken again after each allocation */
    HANDLE own;                 /* a private segment, freed with the control */
    WORD   len;
    WORD   sel0, sel1;          /* selection; sel1 is the caret */
    WORD   first;               /* first visible character (single line) */
    int    topline;             /* first visible line (multi-line) */
    int    xoff;                /* pixels scrolled off at the left (multi-line) */
    WORD   multi;               /* ES_MULTILINE */
    WORD   ntabs;               /* EM_SETTABSTOPS: 0 the default */
    WORD   tabs;                /* local block of ntabs stops, in dialog units */
    WORD   limit;
    HFONT  font;
    int    lh;                  /* the font's height, 0: to be measured */
    WORD   focus;
    WORD   modified;
    char   password;
    HWND   parent;
    BYTE   framed;              /* draws its own frame (see fmt_rect) */
    BYTE   forcesel;            /* shows its selection unfocused (edit_show_sel) */
    BYTE   grayed;              /* single-line: disabled by WM_ENABLE (US48) */
    /* multi-line */
    WORD   lines;               /* moveable local block of hseg: the lines' starts */
    WORD   nlines;
    int    max_w;               /* cached widest line width (-1: dirty) */
    int    max_line;            /* line index achieving max_w (-1: unknown) */
    RECT   fmt;                 /* the format rectangle */
    BYTE   eol;                 /* the caret shown at the end of the line before */
    BYTE   fmtlines;            /* EM_FMTLINES TRUE */
    BYTE   wrapmode;            /* its lines wrap (no ES_AUTOHSCROLL, WS_HSCROLL) */
    BYTE   ro;                  /* read-only (EM_SETREADONLY; ES_READONLY for 3.1 programs) */
    FARPROC wbp;                /* EM_SETWORDBREAKPROC */
    /* undo */
    BYTE   ukind;               /* 0 nothing to undo */
    BYTE   utyped;              /* the record is typing that may go on */
    WORD   upos, uins;          /* uins characters inserted at upos */
    WORD   ubuf, udel;          /* udel characters deleted there (block of hseg) */
} ED;
typedef WORD PED;               /* the state block's handle (object heap) */
/** A single-line control holds at most 32766 characters, whatever its
 *  limit: WM_SETTEXT cuts longer text there, and nothing is added past it
 *  even after EM_LIMITTEXT 0 (US36 on 3.1). A multi-line one takes what
 *  its heap holds (60000 in a 64K segment). */
#define SL_MAX  0x7FFE
/** The state; good until the next allocation in the object heap. */
#define E(e)    ((ED __far *)UH_PTR(&uhObj, (e)))

/** @brief A control's state. */
static PED ed_of(HWND h)
{
    return (PED)GetWindowWord(h, 0);
}

/** @brief A control's style. */
static DWORD estyle(HWND h)
{
    return GetWindowLong(h, GWL_STYLE);
}

/** @brief A segment's selector now. @param h it, or 0 */
static WORD seg_sel(HANDLE h)
{
    return h ? HIWORD(GlobalHandle((UINT)h)) : 0;
}

/** @brief The text now: good until the next allocation in its heap. */
static char __far *text(PED e)
{
    WORD sel = E(e)->sel;
    return (char __far *)MK_FP(sel, lh_deref(sel, E(e)->text));
}

/** @brief The control's font. */
static HFONT efont(PED e)
{
    return E(e)->font ? E(e)->font : GetStockObject(SYSTEM_FONT);
}

/** @brief Whether a control is still there, after a message that may have
 *         destroyed it. */
static BOOL alive(HWND h, PED e)
{
    return valid_wnd(h) && ed_of(h) == e;
}

/** @brief The selection, its start first. */
static void sel_range(PED e, WORD *s0, WORD *s1)
{
    *s0 = min(E(e)->sel0, E(e)->sel1);
    *s1 = max(E(e)->sel0, E(e)->sel1);
}

/** @brief Whether the control has a selection. */
static BOOL has_sel(PED e)
{
    return E(e)->sel0 != E(e)->sel1;
}

/** @brief Sets the caret and, with keep, only the selection's end. */
static void set_caret(PED e, WORD p, BYTE eol, BOOL keep)
{
    E(e)->sel1 = p;
    if (!keep)
        E(e)->sel0 = p;
    E(e)->eol = eol;
}

/** @brief The length of a line break at p: 2 for CR LF, 3 for CR CR LF
 *         (EM_FMTLINES' soft break), 0 for none. @param len the text's length */
static WORD break_at(const char __far *t, WORD p, WORD len)
{
    WORD n = p < len ? len - p : 0;
    if (n < 2 || t[p] != '\r')
        return 0;
    if (t[p + 1] == '\n')
        return 2;
    return n > 2 && t[p + 1] == '\r' && t[p + 2] == '\n' ? 3 : 0;
}

/** @brief The length of a line break that ends at p, 0 for none. */
static WORD break_before(const char __far *t, WORD p)
{
    if (p < 2 || t[p - 1] != '\n' || t[p - 2] != '\r')
        return 0;
    return p > 2 && t[p - 3] == '\r' ? 3 : 2;
}

/**
 * @brief Makes a 2000-byte segment with a local heap, for edit controls' text
 *        (3.1: a dialog's without DS_LOCALEDIT, GlobalSize 7D0h).
 * @return it, 0 if there is no memory
 */
HANDLE edit_segment(void)
{
    HANDLE g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, SEG_SIZE);
    if (g && !LocalInit(seg_sel(g), 0x12, SEG_SIZE - 1)) {
        GlobalFree(g);
        g = 0;
    }
    return g;
}

/** @brief Whether segment h has a local heap (an instance's data segment has
 *         its heap's offset at 6, Pietrek ch. 2; a module database starts
 *         "NE"). */
static BOOL has_heap(HANDLE h)
{
    WORD sel = seg_sel(h);
    DWORD n = sel ? GlobalSize(h) : 0;
    const WORD __far *p = (const WORD __far *)MK_FP(sel, 0);
    return n >= 0x10 && p[0] != 0x454E && p[3] != 0 && p[3] < n;
}

/** @brief Tells the parent. @param code an EN_ code */
static void notify(HWND h, PED e, WORD code)
{
    send_message(E(e)->parent, WM_COMMAND, GetWindowWord(h, GWW_ID), MAKELONG(h, code));
}

/**
 * @brief Makes the text's block n bytes.
 *
 * KERNEL's LocalReAlloc grows a block in place only into a free block after it,
 * and otherwise needs room for a copy, which a 31.5K text in a 53K segment never
 * has (US20 part H: no flags grow a 31501-byte block at the heap's end by 32, on
 * 3.1 either); yet 3.1's edit control grows it there when text is added (US20
 * part G; US21: Notepad's segment grew by 3744 bytes, the text in place, free
 * space after it), though not when another block follows it (part F). So with
 * force, when the plain LocalReAlloc fails, a block too big for the free space
 * there is is allocated, which makes KERNEL grow the heap at its end, freed, and
 * the LocalReAlloc tried again in place (flags 0: joined with a free block after
 * it, which there is only if the text was the last block). UNVERIFIED how 3.1
 * does it (its segment grew by less).
 * @return FALSE if there is no room
 */
static BOOL resize(PED e, WORD n, BOOL force)
{
    WORD b, cur, t;
    int tries;
    for (tries = 0;; tries++) {
        /* the retry in place only: with the text not the heap's last
           block 3.1 does not grow it (US20 part F) */
        b = lh_realloc(E(e)->sel, E(e)->text, n, tries ? 0 : LMEM_MOVEABLE);
        E(e)->sel = seg_sel(E(e)->hseg);
        if (b || tries || !force)
            break;
        cur = lh_size(E(e)->sel, E(e)->text);
        if (n <= cur)
            break;
        t = lh_alloc(E(e)->sel, LMEM_FIXED, n - cur > 4096 - 64 ? n - cur + 64 : 4096);
        E(e)->sel = seg_sel(E(e)->hseg);
        if (!t)
            break;
        lh_free(E(e)->sel, t);
    }
    if (!b)
        return FALSE;
    E(e)->text = b;
    return TRUE;
}

/**
 * @brief Makes room for a text of need characters and the NUL.
 * @param step typing: 32 bytes more than the block has if that is enough (3.1:
 *             31502, 31534, 31566 while 40 characters were typed; WM_SETTEXT
 *             of 30005 characters: 30038)
 * @return FALSE if there is none
 */
static BOOL grow(PED e, WORD need, BOOL step)
{
    WORD cur = lh_size(E(e)->sel, E(e)->text);
    /* (need < cur, not need + 1 <= cur: FFFFh + 1 wrapped to 0; USER
       audit, C9) */
    if (need < cur)
        return TRUE;
    if (need > TEXT_MAX)
        return FALSE;
    if (step && cur <= 0xFFFF - 32 && need + 1 <= cur + 32)
        return resize(e, cur + 32, TRUE);
    return resize(e, need + TEXT_SPARE, TRUE);
}

/** @brief The control's DC with its font. @param old receives the font it
 *         had, for free_dc */
static HDC font_dc(HWND h, PED e, HFONT *old)
{
    HDC hdc = ctl_dc(h);
    *old = SelectObject(hdc, efont(e));
    return hdc;
}

/** @brief Gives font_dc's DC back. */
static void free_dc(HWND h, HDC hdc, HFONT old)
{
    SelectObject(hdc, old);
    ReleaseDC(h, hdc);
}

/**
 * @brief The font's height, at least 1; measured once, kept until WM_SETFONT.
 *
 * UNVERIFIED: Windows 3.1 highlights a selection in MS Sans Serif 8 (13 high)
 * over 14 rows (US4's Run dialog); the rule is not known.
 */
static int line_height(HWND h, PED e)
{
    TEXTMETRIC tm;
    HFONT old;
    HDC hdc;
    BOOL ok;
    if (E(e)->lh)
        return E(e)->lh;
    hdc = font_dc(h, e, &old);
    ok = GetTextMetrics(hdc, &tm);
    free_dc(h, hdc, old);
    if (!ok || tm.tmHeight < 1)
        return 1;
    return E(e)->lh = tm.tmHeight;
}

/** @brief Whether the control is a single-line one with its own frame. */
static BOOL framed_line(PED e)
{
    return E(e)->framed && !E(e)->multi;
}

/**
 * @brief A single-line edit with WS_BORDER, and a combo box's edit (which has no
 * WS_BORDER), draw their frame themselves, in the client area, which is
 * the whole window (probe US34 on 3.1: GetClientRect 42 x 20 for a field
 * 42 x 20; a combo box's edit painted alone keeps its frame). The text's
 * rectangle (EM_GETRECT) is then fixed by the font, not by the height:
 * q = min(f, s) / 4 in from the top (f the font's height, s the system
 * font's) and as far from left and right (half the average width for a
 * fixed-pitch font: 4 for SYSTEM_FIXED_FONT, where q is 3), f high but
 * no lower than q from the bottom (3 3 39 16 in MS Sans Serif 8 and
 * 42 x 20, 23 high too; 3 3 39 13 when 16 high; 4 4 44 20 in the system
 * font, 48 x 24 or 28). Without the frame it is the font's height at the
 * top of the client area (US35: 0 0 130 16 in the system font)
 */
static void fmt_rect(HWND h, PED e, RECT *r)
{
    HFONT old;
    HDC hdc = font_dc(h, e, &old);
    TEXTMETRIC tm;
    int qv, qh;
    GetTextMetrics(hdc, &tm);
    free_dc(h, hdc, old);
    GetClientRect(h, r);
    if (!E(e)->framed) {
        if (tm.tmHeight < r->bottom)
            r->bottom = tm.tmHeight;
        return;
    }
    qv = min(tm.tmHeight, cySysChar) / 4;
    qh = (tm.tmPitchAndFamily & TMPF_FIXED_PITCH) ? qv : tm.tmAveCharWidth / 2;
    r->left = qh;
    r->right -= qh;
    r->bottom = min(qv + tm.tmHeight, r->bottom - qv);
    r->top = qv;
}

/**
 * @brief A single-line field's caret width (US34 on 3.1: 1 in MS Sans Serif 8,
 * 2 in the system font and in MS Sans Serif 10; f + 1 high in a framed
 * field): min(f, s) / 8, at least 1. UNVERIFIED beyond those three.
 */
static int caret_w(HWND h, PED e)
{
    int w = min(line_height(h, e), cySysChar) / 8;
    return max(w, 1);
}

/** @brief Where the text starts inside a single-line edit: a framed one's
 *         rectangle (fmt_rect); another's half the room the font leaves, both
 *         across and down. */
static void text_origin(HWND h, PED e, POINT *p)
{
    RECT r;
    int d;
    if (E(e)->framed) {
        fmt_rect(h, e, &r);
        p->x = r.left;
        p->y = r.top;
        return;
    }
    GetClientRect(h, &r);
    d = (r.bottom - r.top - line_height(h, e)) / 2;
    p->x = p->y = max(d, 0);
}

/* ---- tabs ---- */

/** @brief The font's average width as dialogs take it (dlg.c). */
static int base_width(HDC hdc)
{
    static char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    return (LOWORD(GetTextExtent(hdc, letters, 52)) / 26 + 1) / 2;
}

/** The stops for one measuring or drawing pass, in pixels: n of them at st,
 *  which is buf or a block of its own, then one every deftab. */
typedef struct TABS {
    int n, *st, buf[TABS_NEAR], deftab;
} TABS;

/**
 * @brief Readies a control's tab stops, for TabbedTextOut and tab_next.
 *
 * A multi-line control expands tabs (3.1 SDK, EM_SETTABSTOPS: stops in dialog
 * units, every 32 by default), the units its own font's (US35 on 3.1: a bold
 * MS Sans Serif 8's tabs every 56 pixels, the system font's every 64).
 * @param hdc a DC with the font
 * @param tc  receives them, for tabs_end
 */
static void tabs_begin(HDC hdc, PED e, TABS *tc)
{
    int bx = base_width(hdc), i;
    const int __far *units;
    tc->st = tc->buf;
    /* past the last of several: TabbedTextOut's default (rect.c) */
    tc->deftab = 8 * bx;
    tc->n = E(e)->tabs ? E(e)->ntabs : 0;
    if (!tc->n) {
        tc->n = 1;
        tc->buf[0] = 32 * bx / 4;
        return;
    }
    if (tc->n > TABS_NEAR) {
        tc->st = (int __near *)LocalAlloc(LPTR, tc->n * sizeof(int));
        if (!tc->st) {
            tc->st = tc->buf;
            tc->n = TABS_NEAR;
        }
    }
    units = (const int __far *)UH_PTR(&uhObj, E(e)->tabs);
    for (i = 0; i < tc->n; i++)
        tc->st[i] = units[i] * bx / 4;
}

/** @brief Ends tabs_begin's pass. */
static void tabs_end(TABS *tc)
{
    if (tc->st != tc->buf)
        LocalFree((HLOCAL)tc->st);
}

/**
 * @brief The next of stops every tw pixels, as TabbedTextOut's (rect.c next_stop).
 */
static int next_stop(int x, int tw)
{
    if (tw < 0)
        return (int)((WORD)x / (WORD)tw + 1) * tw;
    return (x / tw + 1) * tw;
}

/** @brief Where a tab at x goes. */
static int tab_next(const TABS *tc, int x)
{
    int k;
    if (tc->n > 1) {
        for (k = 0; k < tc->n; k++)
            if (tc->st[k] > x)
                return tc->st[k];
        return tc->deftab ? next_stop(x, tc->deftab) : x;
    }
    return tc->st[0] ? next_stop(x, tc->st[0]) : x;
}

/* ---- measuring ---- */

/** The characters' widths: one table, kept for the last font measured (a block
 *  of USER's object heap), and which font that was. */
static WORD cwtab;
static HFONT cwfont;
static int cwkey[4];

/**
 * @brief The characters' widths in a font. @param hdc a DC with it @param f it
 * @return 256 of them, good until the next allocation in the object heap; NULL if
 *         there is no memory
 */
static int __far *widths(HDC hdc, HFONT f)
{
    TEXTMETRIC tm;
    int __far *t;
    char c;
    int i;
    GetTextMetrics(hdc, &tm);
    if (cwtab && cwfont == f && cwkey[0] == tm.tmHeight && cwkey[1] == tm.tmAveCharWidth &&
        cwkey[2] == tm.tmMaxCharWidth && cwkey[3] == tm.tmWeight)
        return (int __far *)UH_PTR(&uhObj, cwtab);
    if (!cwtab)
        cwtab = uh_alloc(&uhObj, LMEM_FIXED, 256 * sizeof(int));
    if (!cwtab)
        return 0;
    t = (int __far *)UH_PTR(&uhObj, cwtab);
    for (i = 0; i < 256; i++) {
        c = (char)i;
        /* how far a character advances: its extent less the overhang */
        t[i] = LOWORD(GetTextExtent(hdc, &c, 1)) - tm.tmOverhang;
    }
    cwfont = f;
    cwkey[0] = tm.tmHeight;
    cwkey[1] = tm.tmAveCharWidth;
    cwkey[2] = tm.tmMaxCharWidth;
    cwkey[3] = tm.tmWeight;
    return t;
}

/** A measuring pass: the DC with the font, the widths, the tab stops. */
typedef struct MEAS {
    HDC hdc;
    HFONT old;
    int __far *cw;
    TABS tc;
} MEAS;

/** @brief Starts a measuring pass. @param m receives it, for meas_end */
static void meas_begin(HWND h, PED e, MEAS *m)
{
    m->hdc = font_dc(h, e, &m->old);
    m->cw = widths(m->hdc, efont(e));
    tabs_begin(m->hdc, e, &m->tc);
}

/** @brief Ends a measuring pass. */
static void meas_end(HWND h, MEAS *m)
{
    tabs_end(&m->tc);
    free_dc(h, m->hdc, m->old);
}

/** @brief How far a character advances. */
static int ch_w(MEAS *m, BYTE c)
{
    char ch;
    if (m->cw)
        return m->cw[c];
    ch = (char)c;
    return LOWORD(GetTextExtent(m->hdc, &ch, 1));
}

/** @brief How far text [a, b) goes: its end's x when it starts at 0. */
static int span_w(MEAS *m, PED e, WORD a, WORD b)
{
    const char __far *t = text(e);
    int x = 0;
    for (; a < b; a++)
        x = t[a] == '\t' ? tab_next(&m->tc, x) : x + ch_w(m, (BYTE)t[a]);
    return x;
}

/* ---- the lines of a multi-line control ---- */
/**
 * @brief The table of the lines' starts now: good until the next allocation in
 *        its heap.
 */
static WORD __far *ltab(PED e)
{
    WORD sel = E(e)->sel;
    return (WORD __far *)MK_FP(sel, lh_deref(sel, E(e)->lines));
}

/** @brief Where line i starts; the text's end for one past the last. */
static WORD lstart(PED e, int i)
{
    if (i <= 0 || !E(e)->lines)
        return 0;
    if (i >= (int)E(e)->nlines)
        return E(e)->len;
    return ltab(e)[i];
}

/** @brief How many lines there are, at least 1. */
static int line_count(PED e)
{
    return E(e)->nlines ? E(e)->nlines : 1;
}

/** @brief Where line i's characters end: before the CR LF (or CR CR LF) that
 *         ends it, if one does. */
static WORD line_end(PED e, int i)
{
    WORD s = lstart(e, i), end = i + 1 < line_count(e) ? lstart(e, i + 1) : E(e)->len;
    return end - break_before(text(e) + s, end - s);
}

/**
 * @brief Does line i end in a break of the text's own (CR LF), not a wrap?
 */
static BOOL line_hard(PED e, int i)
{
    return i + 1 >= line_count(e) || line_end(e, i) != lstart(e, i + 1);
}

/** @brief The line position p is on (a soft break's position is the next
 *         line's start). */
static int line_of(PED e, WORD p)
{
    int lo = 0, hi = line_count(e) - 1, mid;
    const WORD __far *lt;
    if (!E(e)->lines || hi <= 0)
        return 0;
    lt = ltab(e);
    while (lo < hi) {
        mid = (lo + hi + 1) / 2;
        if (lt[mid] <= p)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

/** @brief How wide line i is. */
static int line_w(MEAS *m, PED e, int i)
{
    return span_w(m, e, lstart(e, i), line_end(e, i));
}

/**
 * @brief The line the caret is shown on: the line before when it stands at a
 * soft break with eol.
 */
static int caret_line(PED e)
{
    WORD p = E(e)->sel1;
    int i = line_of(e, p);
    if (E(e)->eol && i > 0 && p == lstart(e, i) && !line_hard(e, i - 1))
        i--;
    return i;
}

/** @brief Whether a character ends a word. */
static BOOL is_delim(char c)
{
    return c == ' ' || c == '\t';
}

/**
 * @brief The application's word-break procedure (3.1 SDK, EM_SETWORDBREAKPROC:
 * the text, a position, the text's length, WB_LEFT/WB_RIGHT/
 * WB_ISDELIMITER); 3.1 passes the whole text and its length (US35).
 * Positions are WORDs, past 32767 too (US36): what WB_LEFT and WB_RIGHT
 * answer is taken as one.
 */
static WORD call_wbp(PED e, WORD ich, int code)
{
    FARPROC f = E(e)->wbp;
    return (WORD)((int (__far __pascal *)(LPSTR, int, int, int))f)(text(e), (int)ich, (int)E(e)->len, code);
}

/**
 * @brief Where the application's procedure breaks a line (wrap_break's
 *        arguments).
 *
 * 3.1 asks WB_ISDELIMITER of that character (a break after it), then of the
 * one before (a break at it), then WB_LEFT (US35).
 */
static WORD wrap_break_proc(PED e, WORD s, WORD c)
{
    WORD r;
    /* a delimiter that is a space hangs; another starts the next line (US35:
       a hyphen) */
    if (call_wbp(e, c, WB_ISDELIMITER))
        return text(e)[c] == ' ' ? c + 1 : c;
    if (c > s && call_wbp(e, c - 1, WB_ISDELIMITER))
        return c;
    r = call_wbp(e, c, WB_LEFT);
    if (r > s && r <= c)
        return r;
    return c > s ? c : s + 1;
}

/** @brief Where a line from s breaks when character c does not fit (see the
 *         top). */
static WORD wrap_break(PED e, WORD s, WORD c)
{
    const char __far *t;
    WORD p;
    if (E(e)->wbp)
        return wrap_break_proc(e, s, c);
    t = text(e);
    if (c > s && is_delim(t[c]) && !is_delim(t[c - 1]))
        return c + 1;
    /* back to the last space or tab; a lone CR or LF stops the search
       (US35: "and lone" CR "C" cut after the C) */
    for (p = c; p > s; p--) {
        if (is_delim(t[p - 1]))
            return p;
        if (t[p - 1] == '\r' || t[p - 1] == '\n')
            break;
    }
    return c > s ? c : s + 1;
}

/**
 * @brief Finds where the line from s ends.
 * @param m    the measuring pass
 * @param wrap whether lines wrap
 * @param W    the width they wrap at
 * @param more receives FALSE when it is the last line
 * @return the next line's start
 */
static WORD scan_line(PED e, MEAS *m, WORD s, BOOL wrap, int W, BOOL *more)
{
    const char __far *t = text(e);
    WORD i, n, len = E(e)->len;
    int x = 0;
    char c;
    *more = FALSE;
    for (i = s; i < len; i++) {
        c = t[i];
        if (c == '\r' && (n = break_at(t, i, len)) != 0) {
            *more = TRUE;
            return i + n;
        }
        if (!wrap)
            continue;
        x = c == '\t' ? tab_next(&m->tc, x) : x + (m->cw ? m->cw[(BYTE)c] : ch_w(m, (BYTE)c));
        if (x > W) {
            i = wrap_break(e, s, i);
            /* a break just before a CR LF takes it (US35: "abcdefghij "
               CR LF "xyz" with 10 characters a line: two lines) */
            i += break_at(text(e), i, len);
            *more = i < len;
            return i;
        }
    }
    return len;
}

/**
 * @brief Whether the control's lines wrap: not with ES_AUTOHSCROLL or WS_HSCROLL
 *        (US35 on 3.1: a control with a horizontal bar keeps its lines whole).
 */
static BOOL wrapping(HWND h)
{
    /* not with ES_AUTOHSCROLL or WS_HSCROLL (US35 on 3.1: a control with a
       horizontal bar keeps its lines whole) */
    return !(estyle(h) & (ES_AUTOHSCROLL | WS_HSCROLL));
}

/**
 * @brief Makes room in the table of lines for n. @return FALSE if there is none
 */
static BOOL ltab_room(PED e, WORD n)
{
    WORD cap, b;
    if (!E(e)->lines) {
        b = lh_alloc(E(e)->sel, LMEM_MOVEABLE, 64 * sizeof(WORD));
        E(e)->sel = seg_sel(E(e)->hseg);
        if (!b)
            return FALSE;
        E(e)->lines = b;
    }
    cap = lh_size(E(e)->sel, E(e)->lines) / 2;
    if (n <= cap)
        return TRUE;
    if (n > 0x7FF0)
        return FALSE;
    b = lh_realloc(E(e)->sel, E(e)->lines, (n + 64) * 2, LMEM_MOVEABLE);
    E(e)->sel = seg_sel(E(e)->hseg);
    if (!b)
        return FALSE;
    E(e)->lines = b;
    return TRUE;
}

/**
 * @brief Makes all lines again from the text, the format rectangle's width and
 *        the font.
 */
static void relayout(HWND h, PED e)
{
    MEAS m;
    WORD s = 0, n = 0;
    int W;
    BOOL wrap, more;
    if (!E(e)->multi)
        return;
    wrap = wrapping(h);
    E(e)->wrapmode = (BYTE)wrap;
    W = E(e)->fmt.right - E(e)->fmt.left;
    meas_begin(h, e, &m);
    /* the table is made only for a second line (an empty control has
       none: US20 part F, where its 128 bytes changed what LocalReAlloc
       could do with the block EM_SETHANDLE gave) */
    for (;;) {
        if (n) {
            if (!ltab_room(e, n + 1))
                break;          /* no room: the rest stays on the last line */
            if (n == 1)
                ltab(e)[0] = 0;
            ltab(e)[n] = s;
        }
        n++;
        s = scan_line(e, &m, s, wrap, W, &more);
        if (!more)
            break;
    }
    meas_end(h, &m);
    E(e)->nlines = n ? n : 1;
    E(e)->max_w = -1;
    E(e)->max_line = -1;
}

/** @brief The line, of lo to hi, that starts at p, -1 for none. */
static int line_starting(PED e, int lo, int hi, WORD p)
{
    const WORD __far *lt = ltab(e);
    int mid;
    while (lo <= hi) {
        mid = (lo + hi) / 2;
        if (lt[mid] == p)
            return mid;
        if (lt[mid] < p)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

/**
 * @brief Brings the widest line kept up to date after some lines were made
 *        again.
 * @param first   the first of them
 * @param cnt     how many there are now
 * @param old_end the line after them, before the change
 */
static void update_widest(HWND h, PED e, int first, int cnt, int old_end)
{
    int best = 0, at = first, i, x, line = E(e)->max_line;
    MEAS m;
    if (E(e)->max_w < 0)
        return;
    meas_begin(h, e, &m);
    for (i = first; i < first + cnt; i++) {
        x = line_w(&m, e, i);
        if (x > best) {
            best = x;
            at = i;
        }
    }
    meas_end(h, &m);
    if (best >= E(e)->max_w && (best > E(e)->max_w || (line >= first && line < old_end))) {
        E(e)->max_w = best;
        E(e)->max_line = at;
    } else if (line >= old_end)
        E(e)->max_line = line + first + cnt - old_end;
    else if (line >= first)
        E(e)->max_w = E(e)->max_line = -1;      /* it was one of them */
}

/** The most lines relayout_change makes again before it makes all again. */
#define RL_MAX 48

/**
 * @brief Makes the lines again after a change: from the change's line until a
 *        line starts where an old one did (shifted), the rest moved.
 *
 * Typing at the end of a 20K text took 38 ms a character with the whole text
 * wrapped again, 3.1 5 ms. From the change's line, not the one before: a
 * change does not pull words back up to it (3.1's Notepad: "thirteen", typed
 * before "hello", went to the next line with it and stayed there as "
 * fourteen" was typed and Backspace pressed after it, though it would fit on
 * the first line again).
 * @param pos where
 * @param rem how many characters were taken out
 * @param ins how many were put in
 */
static void relayout_change(HWND h, PED e, WORD pos, WORD rem, WORD ins)
{
    MEAS m;
    WORD starts[RL_MAX], s, old, k, cnt = 0, tail;
    WORD delta = ins - rem;
    int first, n = E(e)->nlines, same, W;
    BOOL wrap, more;
    WORD __far *lt;
    if (!E(e)->multi)
        return;
    if (!E(e)->lines || n < 2) {
        relayout(h, e);
        return;
    }
    first = line_of(e, pos);            /* (the old table, old positions) */
    s = lstart(e, first);
    wrap = wrapping(h);
    W = E(e)->fmt.right - E(e)->fmt.left;
    same = -1;
    more = TRUE;
    meas_begin(h, e, &m);
    while (more && same < 0 && cnt < RL_MAX) {
        starts[cnt++] = s;
        s = scan_line(e, &m, s, wrap, W, &more);
        old = s - delta;
        if (more && s > pos + ins && old > pos + rem)
            same = line_starting(e, first + 1, n - 1, old);
    }
    meas_end(h, &m);
    if (same < 0)
        same = n;                       /* none: all lines to the end new */
    tail = n - same;
    if ((more && !tail) || !ltab_room(e, first + cnt + tail)) {
        relayout(h, e);
        return;
    }
    lt = ltab(e) + first;
    fmemcpy(lt + cnt, lt + (same - first), tail * sizeof(WORD));
    for (k = 0; k < tail; k++)
        lt[cnt + k] += delta;
    fmemcpy(lt, starts, cnt * sizeof(WORD));
    E(e)->nlines = first + cnt + tail;
    update_widest(h, e, first, cnt, same);
}

/* ---- the format rectangle (multi-line) ---- */
/**
 * @brief How far a border sets the format rectangle in. UNVERIFIED on other
 *        displays: 4 on VGA in every font (US35).
 */
static int border_in(HWND h)
{
    /* UNVERIFIED on other displays: 4 on VGA in every font (US35) */
    return (estyle(h) & WS_BORDER) ? cySysChar / 4 : 0;
}

/**
 * @brief Sets a multi-line control's format rectangle: r less the border's inset,
 *        cut to whole lines.
 *
 * One narrower than a pixel is not taken (US35: a 4-pixel-wide control keeps the
 * lines it had).
 * @param r in client coordinates; NULL for the client area
 */
static void set_fmt(HWND h, PED e, const RECT __far *r)
{
    RECT c;
    int in = border_in(h), lh = line_height(h, e), n;
    if (r)
        c = *r;
    else
        GetClientRect(h, &c);
    InflateRect(&c, -in, -in);
    if (c.right - c.left < 1 && E(e)->fmt.right > E(e)->fmt.left)
        return;
    n = (c.bottom - c.top) / lh;
    c.bottom = c.top + max(n, 1) * lh;
    E(e)->fmt = c;
}

/** @brief How many lines the format rectangle shows, at least 1. */
static int visible_lines(HWND h, PED e)
{
    int n = (E(e)->fmt.bottom - E(e)->fmt.top) / line_height(h, e);
    return max(n, 1);
}

/**
 * @brief A line's offset for ES_CENTER and ES_RIGHT: half the room the line
 *        leaves, or all of it less a pixel, the line's trailing spaces counted
 *        (US35 on 3.1).
 */
static int align_x(HWND h, PED e, MEAS *m, int i)
{
    DWORD s = estyle(h);
    int w, W;
    if (!(s & (ES_CENTER | ES_RIGHT)))
        return 0;
    W = E(e)->fmt.right - E(e)->fmt.left;
    w = line_w(m, e, i);
    /* never left of the rectangle (US35: a line wider than it at 0) */
    if (w >= W)
        return 0;
    if (s & ES_RIGHT)
        return W - w - 1;
    return (W - w) / 2;
}

/** @brief The x of position p on line i, from the format rectangle's left. */
static int pos_x(HWND h, PED e, MEAS *m, int i, WORD p)
{
    WORD s = lstart(e, i), le = line_end(e, i);
    if (p > le)
        p = le;
    return align_x(h, e, m, i) + span_w(m, e, s, max(p, s)) - E(e)->xoff;
}

/**
 * @brief The position on line i at an x.
 *
 * The nearest, the left one when x is half way (US35 on 3.1: Up from x 106 to
 * positions at 102 and 110 took 102, from 66 to 64 and 68 took 64).
 * @param x     from the format rectangle's left
 * @param eol   receives whether that is the end of a wrapped line
 * @param floor TRUE for the last position whose x is not past it (Page Down
 *              from 32 to 29 and 33 took 29)
 */
static WORD pos_at(HWND h, PED e, int i, int x, BYTE *eol, BOOL floor)
{
    MEAS m;
    WORD p = lstart(e, i), end = line_end(e, i);
    int cx = 0, nx;
    const char __far *t;
    meas_begin(h, e, &m);
    x -= align_x(h, e, &m, i) - E(e)->xoff;     /* from the line's start */
    t = text(e);
    for (; p < end; p++, cx = nx) {
        nx = t[p] == '\t' ? tab_next(&m.tc, cx) : cx + ch_w(&m, (BYTE)t[p]);
        if (floor ? x < nx : 2 * x <= cx + nx)
            break;
    }
    meas_end(h, &m);
    *eol = (BYTE)(p == end && !line_hard(e, i));
    return p;
}

/* ---- single-line measuring ---- */

/**
 * @brief How far n characters of a single-line control's text from start on
 *        advance: their extent less the font's overhang (a synthesized bold's;
 *        US34 on 3.1, "(None)" in MS Sans Serif 8: the caret 38 after it, its
 *        highlight 39 wide; w16 had 39 and 40).
 */
static int text_x(HDC hdc, PED e, WORD start, WORD n)
{
    TEXTMETRIC tm;
    char c = E(e)->password;
    int x;
    if (!n)
        return 0;
    GetTextMetrics(hdc, &tm);
    if (c) {
        /* n of the password character, however many (64 at most were
           measured: USER audit, M5) */
        x = (int)((DWORD)n * (LOWORD(GetTextExtent(hdc, &c, 1)) - tm.tmOverhang)) + tm.tmOverhang;
    } else
        x = LOWORD(GetTextExtent(hdc, text(e) + start, n));
    return x - tm.tmOverhang;
}

/**
 * @brief How far one character of a single-line control advances: a tab is a
 *        character like any other, all are the password's if there is one.
 * @param m a measuring pass
 * @param c the character
 */
static int one_w(MEAS *m, PED e, char c)
{
    return ch_w(m, (BYTE)(E(e)->password ? E(e)->password : c));
}

/* ---- drawing ---- */

/** @brief Writes n characters from start on in the DC's colours. @param x, y
 *         where @param origin the x tabs count from */
static void out_text(HDC hdc, PED e, int x, int y, WORD start, WORD n, int origin)
{
    char buf[64];
    TEXTMETRIC tm;
    TABS tc;
    WORD k;
    if (E(e)->multi) {
        tabs_begin(hdc, e, &tc);
        TabbedTextOut(hdc, x, y, text(e) + start, n, tc.n, tc.st, origin);
        tabs_end(&tc);
        return;
    }
    if (!E(e)->password) {
        TextOut(hdc, x, y, text(e) + start, n);
        return;
    }
    /* in pieces of 64 (64 at most were drawn: USER audit, M5) */
    GetTextMetrics(hdc, &tm);
    fmemset(buf, E(e)->password, sizeof buf);
    for (; n; n -= k) {
        k = min(n, sizeof buf);
        TextOut(hdc, x, y, buf, k);
        x += LOWORD(GetTextExtent(hdc, buf, k)) - tm.tmOverhang;
    }
}

/** The text and background colours the parent's WM_CTLCOLOR left in the
 *  DC (DefWindowProc's: COLOR_WINDOWTEXT, COLOR_WINDOW), for the text that
 *  is not selected (3.1 SDK, WM_CTLCOLOR; w16 drew it black on white
 *  whatever the parent chose: USER audit, H19). */
static COLORREF ctl_text, ctl_back;

/** @brief Writes n characters that are not selected (out_text's arguments). */
static void draw_run(HDC hdc, PED e, int x, int y, WORD start, WORD n, int origin)
{
    if (!n)
        return;
    SetBkMode(hdc, OPAQUE);
    SetBkColor(hdc, ctl_back);
    SetTextColor(hdc, ctl_text);
    out_text(hdc, e, x, y, start, n, origin);
}

/**
 * @brief Draws one line.
 *
 * The selection: its background the text's extent, the overhang of a
 * synthesized bold font included (US4: "notepad" selected in MS Sans Serif 8,
 * 47 pixels for text advancing 46; US34: 39 for "(None)" advancing 38, but 38
 * for system-font text advancing 38), a row more than the font's height in a
 * framed field (US34: 14 rows of MS Sans Serif 8, as far as the clip lets).
 * @param m      the measuring pass of a multi-line control, else NULL
 * @param x, y   where
 * @param a, z   the line's text
 * @param s0, s1 what is highlighted; the same for nothing
 */
static void paint_line(HDC hdc, HWND h, PED e, MEAS *m, int x, int y, WORD a, WORD z,
                       WORD s0, WORD s1)
{
    TEXTMETRIC tm;
    int x0, x1;
    RECT b;
    if (s1 > s0 && s0 < z && s1 > a) {
        s0 = max(s0, a);
        s1 = min(s1, z);
        if (m) {
            x0 = x + span_w(m, e, a, s0);
            x1 = x + span_w(m, e, a, s1);
        } else {
            x0 = x + text_x(hdc, e, a, s0 - a);
            x1 = x0 + text_x(hdc, e, s0, s1 - s0);
        }
        draw_run(hdc, e, x, y, a, s0 - a, x);
        draw_run(hdc, e, x1, y, s1, z - s1, x);
        GetTextMetrics(hdc, &tm);
        SetRect(&b, x0, y, x1 + tm.tmOverhang, y + line_height(h, e) + (framed_line(e) ? 1 : 0));
        FillRect(hdc, &b, sysbrush[COLOR_HIGHLIGHT]);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, syscolor[COLOR_HIGHLIGHTTEXT]);
        out_text(hdc, e, x0, y, s0, s1 - s0, x);
    } else if (!IsWindowEnabled(h)) {
        /* a disabled edit control's text is drawn as usual (US4), but
           in COLOR_GRAYTEXT in a single-line control that WM_ENABLE
           disabled (US48 on 3.1: made with WS_DISABLED it is black, after
           EnableWindow(FALSE) gray, and a multi-line one black either way:
           7-Zip's installer disables its folder's field while it works) */
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, E(e)->grayed ? syscolor[COLOR_GRAYTEXT] : ctl_text);
        out_text(hdc, e, x, y, a, z - a, x);
    } else
        draw_run(hdc, e, x, y, a, z - a, x);
}

/** @brief Draws a control's own frame; a multi-line one's goes round its
 *         scroll bars too (US35 on 3.1): its line beside a bar is the bar's
 *         own. @param r the client area */
static void paint_frame(HWND h, HDC hdc, const RECT *r)
{
    RECT f = *r;
    DWORD st = estyle(h);
    if (st & WS_VSCROLL)
        f.right++;
    if (st & WS_HSCROLL)
        f.bottom++;
    FrameRect(hdc, &f, sysbrush[COLOR_WINDOWFRAME]);
}

/** @brief Draws the visible lines of a multi-line control. @param s0, s1 what
 *         is highlighted */
static void paint_lines(HWND h, PED e, HDC hdc, WORD s0, WORD s1)
{
    RECT f = E(e)->fmt;
    int i = E(e)->topline, lh = line_height(h, e), last, y;
    MEAS m;
    last = min(line_count(e), i + visible_lines(h, e));
    IntersectClipRect(hdc, f.left, f.top, f.right, f.bottom);
    /* the measuring DC is another; this one keeps its own font */
    meas_begin(h, e, &m);
    for (y = f.top; i < last; i++, y += lh)
        paint_line(hdc, h, e, &m, f.left + align_x(h, e, &m, i) - E(e)->xoff, y,
                   lstart(e, i), line_end(e, i), s0, s1);
    meas_end(h, &m);
}

/** @brief WM_PAINT. */
static void paint(HWND h, PED e)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    HFONT old = SelectObject(hdc, efont(e));
    HBRUSH b = (HBRUSH)(WORD)send_message(E(e)->parent, WM_CTLCOLOR, (WPARAM)hdc,
                                          MAKELONG(h, CTLCOLOR_EDIT));
    WORD s0, s1;
    RECT r, f;
    POINT p;
    ctl_text = GetTextColor(hdc);
    ctl_back = GetBkColor(hdc);
    GetClientRect(h, &r);
    FillRect(hdc, &r, b ? b : sysbrush[COLOR_WINDOW]);
    if (E(e)->framed)
        paint_frame(h, hdc, &r);
    SetTextColor(hdc, ctl_text);
    sel_range(e, &s0, &s1);
    if (!E(e)->focus && !E(e)->forcesel && !(estyle(h) & ES_NOHIDESEL))
        s1 = s0;
    if (E(e)->multi)
        paint_lines(h, e, hdc, s0, s1);
    else {
        text_origin(h, e, &p);
        if (E(e)->framed) {
            /* the text inside its rectangle down to q from the bottom
               (US34 on 3.1: a 16-high field's MS Sans Serif text cut at
               13, the selection's highlight at 17 in a 20-high one) */
            fmt_rect(h, e, &f);
            IntersectClipRect(hdc, f.left, f.top, f.right, r.bottom - f.top);
        }
        paint_line(hdc, h, e, NULL, p.x, p.y, E(e)->first, E(e)->len, s0, s1);
    }
    SelectObject(hdc, old);
    EndPaint(h, &ps);
}

/* ---- the caret ---- */

/** @brief The caret's x from the format rectangle's left. */
static int caret_x(HWND h, PED e)
{
    MEAS m;
    int x;
    meas_begin(h, e, &m);
    x = pos_x(h, e, &m, caret_line(e), E(e)->sel1);
    meas_end(h, &m);
    return x;
}

/** @brief Puts the caret where it belongs, if the control has the focus. */
static void place_caret(HWND h, PED e)
{
    RECT f = E(e)->fmt;
    int row, x;
    HFONT old;
    HDC hdc;
    POINT p;
    if (!E(e)->focus)
        return;
    if (E(e)->multi) {
        /* a caret on a line out of view is put far off */
        row = caret_line(e) - E(e)->topline;
        if (row < 0 || row >= visible_lines(h, e)) {
            SetCaretPos(CARET_AWAY, CARET_AWAY);
            return;
        }
        /* never past the rectangle's right edge less the caret's width
           (US35 on 3.1: 124 in a rectangle ending at 126) */
        x = f.left + caret_x(h, e);
        SetCaretPos(min(x, f.right - 2), f.top + row * line_height(h, e));
        return;
    }
    text_origin(h, e, &p);
    if (E(e)->sel1 > E(e)->first) {
        hdc = font_dc(h, e, &old);
        p.x += text_x(hdc, e, E(e)->first, E(e)->sel1 - E(e)->first);
        free_dc(h, hdc, old);
    }
    SetCaretPos(p.x, p.y);
}

/** @brief Makes the caret in the font's size, shown. */
static void make_caret(HWND h, PED e)
{
    /* two pixels wide in Notepad's multi-line control, one in the Run
       dialog's single-line one (3.1; UNVERIFIED which of style and font
       decides) */
    CreateCaret(h, 0, E(e)->multi ? 2 : caret_w(h, e),
                line_height(h, e) + (framed_line(e) ? 1 : 0));
    place_caret(h, e);
    ShowCaret(h);
}

/** @brief Brings a multi-line control's caret into view. */
static void view_caret_multi(HWND h, PED e)
{
    int line = caret_line(e), rows = visible_lines(h, e), step, x, d;
    DWORD st = estyle(h);
    RECT c;
    /* only with ES_AUTOVSCROLL or a scroll bar (US35 on 3.1: Ctrl+End
       in a two-line control without either left the view at the
       top, the caret out of it) */
    if (st & (ES_AUTOVSCROLL | WS_VSCROLL)) {
        if (line < E(e)->topline)
            E(e)->topline = line;
        else if (line >= E(e)->topline + rows)
            E(e)->topline = line - rows + 1;
    }
    if (!(st & (ES_AUTOHSCROLL | WS_HSCROLL)))
        return;
    /* a third of the width at a time, while the caret is left of
       the client area or at or past its right edge (US35 on 3.1:
       40 pixels in a 122-pixel rectangle to the left, the caret 1
       pixel from the client's left edge and 129 in a 130-pixel
       one still shown. UNVERIFIED: to the right 3.1 moved 128
       pixels in three steps) */
    step = (E(e)->fmt.right - E(e)->fmt.left) / 3;
    step = max(step, 1);
    x = E(e)->fmt.left + caret_x(h, e);
    GetClientRect(h, &c);
    while (x < 0 && E(e)->xoff > 0) {
        d = min(E(e)->xoff, step);
        E(e)->xoff -= d;
        x += d;
    }
    while (x >= c.right) {
        E(e)->xoff += step;
        x -= step;
    }
}

/** @brief Brings a single-line control's caret into view. */
static void view_caret_line(HWND h, PED e)
{
    WORD p = E(e)->sel1, first = E(e)->first;
    const char __far *t;
    RECT r;
    MEAS m;
    int x;
    if (p < first) {
        E(e)->first = p;
        return;
    }
    /* only with ES_AUTOHSCROLL (US34 on 3.1: a combo box's edit without
       CBS_AUTOHSCROLL, its text wider than the field and selected
       whole, shows it from the start, cut at the right) */
    if (p == first || !(estyle(h) & ES_AUTOHSCROLL))
        return;
    GetClientRect(h, &r);
    if (E(e)->framed)
        r.right -= 2;           /* as when the frame was outside the client */
    /* more characters than the width has pixels (each at least one,
       with room for the overhang) do not fit: start there, not a
       character at a time from far back (US36) */
    if (r.right > 0 && p - first > (WORD)r.right + 16)
        first = p - ((WORD)r.right + 16);
    meas_begin(h, e, &m);
    x = text_x(m.hdc, e, first, p - first);
    t = text(e);
    while (first < p && x > r.right - 2)
        x -= one_w(&m, e, t[first++]);
    meas_end(h, &m);
    E(e)->first = first;
}

/** @brief Brings the caret into view, as far as the style lets. */
static void scroll_to_caret(HWND h, PED e)
{
    if (E(e)->multi)
        view_caret_multi(h, e);
    else
        view_caret_line(h, e);
}

/* ---- scrolling a multi-line control (probe US6, Windows 3.1):
   its scroll bars always run 0-100; the vertical one's position is the
   first visible line * 100 / (lines - 1), and the first visible line
   goes down to the last line; WM_VSCROLL's SB_THUMBTRACK and
   SB_THUMBPOSITION take a position on that scale (40 of 51 lines: line
   20); a page is the lines shown less one; EM_LINESCROLL's low word is
   lines, its high word characters. The control notifies EN_VSCROLL
   (and EN_HSCROLL after EM_LINESCROLL) once the position has changed;
   not while the thumb is tracked. UNVERIFIED: the horizontal scale (here
   the widest line's width is 100) and the width of a character step
   (here the font's average width). ---- */
/** @brief A character step's width: the font's average as dialogs take it
 *         (US35 on 3.1: 8 pixels a character in the system font, whose
 *         tmAveCharWidth is 7). */
static int char_w(HWND h, PED e)
{
    HFONT old;
    HDC hdc = font_dc(h, e, &old);
    int w = base_width(hdc);
    free_dc(h, hdc, old);
    return max(w, 1);
}

/** @brief The widest line's width, kept until the lines change. */
static int widest(HWND h, PED e)
{
    MEAS m;
    int w = 0, at = 0, i, x;
    if (E(e)->max_w >= 0)
        return E(e)->max_w;
    meas_begin(h, e, &m);
    for (i = line_count(e); i-- > 0; ) {
        x = line_w(&m, e, i);
        if (x >= w) {
            w = x;
            at = i;
        }
    }
    meas_end(h, &m);
    E(e)->max_line = at;
    return E(e)->max_w = w;
}

/** @brief Shows the view's place in a multi-line control's scroll bars. */
static void set_scrollbars(HWND h, PED e)
{
    DWORD st = estyle(h);
    int n;
    if (!(st & ES_MULTILINE))
        return;
    if (st & WS_VSCROLL) {
        n = line_count(e) - 1;
        SetScrollRange(h, SB_VERT, 0, 100, FALSE);
        SetScrollPos(h, SB_VERT, n > 0 ? (int)((long)E(e)->topline * 100 / n) : 0, TRUE);
    }
    if (st & WS_HSCROLL) {
        n = widest(h, e);
        SetScrollRange(h, SB_HORZ, 0, 100, FALSE);
        SetScrollPos(h, SB_HORZ, n > 0 ? (int)((long)E(e)->xoff * 100 / n) : 0, TRUE);
    }
}

/**
 * @brief Scrolls a multi-line control.
 * @param top   the first line to show
 * @param xoff  the pixels scrolled off at the left
 * @param nv    notify EN_VSCROLL
 * @param nh    notify EN_HSCROLL
 * @param force notify also when nothing moved
 */
static void scroll_to(HWND h, PED e, int top, int xoff, BOOL nv, BOOL nh, BOOL force)
{
    RECT f = E(e)->fmt;
    long dy;
    int dx;
    top = min(top, line_count(e) - 1);
    top = max(top, 0);
    xoff = max(xoff, 0);
    /* (in long: thousands of lines times the height overflowed an int; a move
       past the view's height scrolls nothing in and is painted whole; USER
       audit, H19) */
    dy = (long)(E(e)->topline - top) * line_height(h, e);
    dx = E(e)->xoff - xoff;
    if (dx || dy) {
        E(e)->topline = top;
        E(e)->xoff = xoff;
        HideCaret(h);
        if (E(e)->multi && f.right > f.left && dy < f.bottom - f.top && -dy < f.bottom - f.top)
            ScrollWindow(h, dx, (int)dy, &f, &f);
        else
            InvalidateRect(h, NULL, TRUE);
        place_caret(h, e);
        ShowCaret(h);
        set_scrollbars(h, e);
    } else if (!force)
        return;
    if (nv)
        notify(h, e, EN_VSCROLL);
    if (nh)
        notify(h, e, EN_HSCROLL);
}

/**
 * @brief Shows a change: the caret in view, the control painted again.
 *
 * Invalidated, not painted now: a dialog's focus goes to its edit control
 * (selecting its text) while the dialog itself is still to be painted, and the
 * dialog, without WS_CLIPCHILDREN, would paint over it (US4's Run dialog).
 */
static void refresh(HWND h, PED e)
{
    /* invalidated, not painted now: a dialog's focus goes to its edit
       control (selecting its text) while the dialog itself is still to be
       painted, and the dialog, without WS_CLIPCHILDREN, would paint over
       it (US4's Run dialog) */
    int top = E(e)->topline, xoff = E(e)->xoff;
    scroll_to_caret(h, e);
    HideCaret(h);
    InvalidateRect(h, NULL, TRUE);
    place_caret(h, e);
    ShowCaret(h);
    set_scrollbars(h, e);
    /* a scroll made by keys or typing is reported too (3.1: Notepad's
       bars follow Ctrl+End and typing, taken on EN_VSCROLL/EN_HSCROLL:
       ARCHITECTURE.md 15.1) */
    if (E(e)->multi && E(e)->topline != top)
        notify(h, e, EN_VSCROLL);
    if (E(e)->multi && E(e)->xoff != xoff)
        notify(h, e, EN_HSCROLL);
}

/* ---- undo ---- */
/** @brief Forgets the deleted text. */
static void undo_drop(PED e)
{
    if (E(e)->ubuf)
        lh_free(E(e)->sel, E(e)->ubuf);
    E(e)->ubuf = 0;
    E(e)->udel = 0;
}

/** @brief Empties the undo record. */
static void undo_empty(PED e)
{
    undo_drop(e);
    E(e)->uins = 0;
    E(e)->ukind = 0;
    E(e)->utyped = 0;
}

/** @brief The deleted text. */
static char __far *undo_text(PED e)
{
    WORD sel = E(e)->sel;
    return (char __far *)MK_FP(sel, lh_deref(sel, E(e)->ubuf));
}

/**
 * @brief Keeps deleted text.
 * @param pos   where it is
 * @param n     how much
 * @param front TRUE to put it before what is kept, else after it
 * @return FALSE if there is no room
 */
static BOOL undo_keep(PED e, WORD pos, WORD n, BOOL front)
{
    WORD b, old = E(e)->udel;
    char __far *d;
    if (!n)
        return TRUE;
    if (E(e)->ubuf)
        b = lh_realloc(E(e)->sel, E(e)->ubuf, old + n, LMEM_MOVEABLE);
    else
        b = lh_alloc(E(e)->sel, LMEM_MOVEABLE, old + n);
    E(e)->sel = seg_sel(E(e)->hseg);
    if (!b)
        return FALSE;
    E(e)->ubuf = b;
    d = undo_text(e);
    if (front) {
        fmemcpy(d + n, d, old);
        fmemcpy(d, text(e) + pos, n);
    } else
        fmemcpy(d + old, text(e) + pos, n);
    E(e)->udel = old + n;
    return TRUE;
}

/** @brief Starts a new record. @param s0, s1 what is deleted @param n how
 *         much is inserted */
static void undo_start(PED e, WORD s0, WORD s1, WORD n)
{
    undo_empty(e);
    E(e)->ukind = 1;
    E(e)->upos = s0;
    E(e)->uins = n;
    undo_keep(e, s0, s1 - s0, FALSE);
}

/**
 * @brief Joins a deletion to the record, if that is a deletion it touches.
 * @param before it may end where the record's starts
 * @param after  it may start there
 * @return FALSE if it was not joined
 */
static BOOL undo_join(PED e, WORD s0, WORD s1, BOOL before, BOOL after)
{
    WORD pos = E(e)->upos;
    if (!E(e)->ukind || E(e)->uins)
        return FALSE;
    before = before && s1 == pos;
    if (!before && !(after && s0 == pos))
        return FALSE;
    undo_keep(e, s0, s1 - s0, before);
    if (before)
        E(e)->upos = s0;
    return TRUE;
}

/**
 * @brief Records a change about to be made.
 *
 * A multi-line control whose lines wrap (US35 on 3.1) keeps one change: an
 * insertion alone (a character typed, a paste: the selection it replaced is
 * not kept, and every character typed is a change of its own), or a deletion
 * (Backspace, Delete, a cut), joined to the deletion before it when the two
 * touch (Backspace after Backspace, Delete after Delete, a cut at the place an
 * undone paste was); EM_REPLACESEL empties it. A single-line control, and a
 * multi-line one that does not wrap, keeps the run typed with the text it
 * replaced, and Backspaces and Deletes with it (3.1's Notepad without Word
 * Wrap: "abc" typed over a selection undone whole, the selection put back;
 * tests/scripts/np/undo.txt).
 * @param s0, s1 what is replaced
 * @param n      by how many characters
 * @param kind   what the change is (K_)
 */
static void undo_record(PED e, WORD s0, WORD s1, WORD n, int kind)
{
    if (kind == K_NOUNDO) {
        undo_empty(e);
        return;
    }
    if (E(e)->multi && E(e)->wrapmode) {
        if (n || !undo_join(e, s0, s1, TRUE, TRUE))
            undo_start(e, s0, n ? s0 : s1, n);
        return;
    }
    /* typing, or a paste, right after the text the record inserted joins
       it (3.1's Notepad: a paste at the end of "abc" typed over "ld",
       then Undo, put back "ld") */
    if ((kind == K_TYPE || kind == K_OTHER) && n && s0 == s1 && E(e)->ukind && E(e)->uins &&
        s0 == E(e)->upos + E(e)->uins) {
        E(e)->uins += n;
        return;
    }
    /* Backspace after typing starts a deletion, the typing forgotten
       (3.1's Notepad: "hello world", two Backspaces, Undo: "ld" back) */
    if (s1 == s0 + 1 && E(e)->utyped && undo_join(e, s0, s1, kind == K_BACK, kind == K_DEL))
        return;
    undo_start(e, s0, s1, n);
    E(e)->utyped = kind != K_OTHER;
}

/* ---- changing the text ---- */

/**
 * @brief The case ES_UPPERCASE or ES_LOWERCASE wants (both: lower case)
 *        given to n characters of the text from p on. 3.1 does it to every
 *        text that comes in: the window's own at its creation, WM_SETTEXT,
 *        EM_REPLACESEL and pasting, not only what is typed (SimCity's name
 *        for a new city).
 */
static void set_case(HWND h, PED e, WORD p, WORD n)
{
    DWORD st = estyle(h);
    if (!n || !(st & (ES_UPPERCASE | ES_LOWERCASE)))
        return;
    if (st & ES_LOWERCASE)
        AnsiLowerBuff((LPSTR)(text(e) + p), n);
    else
        AnsiUpperBuff((LPSTR)(text(e) + p), n);
}

/** @brief Puts the caret and the view at the text's start: it is a new one. */
static void to_start(PED e)
{
    E(e)->sel0 = E(e)->sel1 = 0;
    E(e)->first = 0;
    E(e)->topline = 0;
    E(e)->xoff = 0;
    E(e)->eol = 0;
    E(e)->fmtlines = 0;
}

/** @brief Gives the control a new text, if there is room. @param s it, or
 *         NULL */
static void set_text(HWND h, PED e, LPCSTR s)
{
    WORD n = s ? lstr_len(s) : 0;
    if (!E(e)->multi)
        n = min(n, SL_MAX);
    if (!grow(e, n, FALSE))
        return;
    fmemcpy(text(e), s, n);
    set_case(h, e, 0, n);
    text(e)[n] = 0;
    E(e)->len = n;
    to_start(e);
    undo_empty(e);
    relayout(h, e);
}

/** @brief A single-line control's text has been set: EN_UPDATE and EN_CHANGE,
 *         as 3.1 sends them also when it is created with one (US62). */
static void text_set(HWND h, PED e)
{
    if (GetWindowWord(h, GWW_ID) == COMBO_EDIT && is_combo(GetParent(h)))
        return;                         /* (a combo box's: nothing) */
    notify(h, e, EN_UPDATE);
    if (alive(h, e))
        notify(h, e, EN_CHANGE);
}

/**
 * @brief Replaces s0-s1, the caret after what came in; EN_UPDATE and EN_CHANGE
 *        are sent.
 * @param s    the new characters, outside the text's heap
 * @param n    how many
 * @param kind what the change is (K_)
 * @return FALSE when the control went away meanwhile or there was no room
 */
static BOOL change(HWND h, PED e, WORD s0, WORD s1, LPCSTR s, WORD n, int kind)
{
    WORD len = E(e)->len;
    char __far *t;
    if (!grow(e, len - (s1 - s0) + n, TRUE)) {
        notify(h, e, EN_ERRSPACE);
        return FALSE;
    }
    undo_record(e, s0, s1, n, kind);
    t = text(e) + s0;
    fmemcpy(t + n, t + (s1 - s0), len - s1 + 1);
    fmemcpy(t, s, n);
    set_case(h, e, s0, n);
    E(e)->len = len - (s1 - s0) + n;
    E(e)->modified = 1;
    relayout_change(h, e, s0, s1 - s0, n);
    /* typed at a soft break: the caret stays at the end of the line it
       typed on (US35) */
    set_caret(e, s0 + n, kind == K_TYPE, FALSE);
    notify(h, e, EN_UPDATE);
    if (!alive(h, e))
        return FALSE;
    refresh(h, e);
    notify(h, e, EN_CHANGE);
    return alive(h, e);
}

/** @brief A key or paste in a control with EM_FMTLINES TRUE: 3.1 takes nothing
 *         in; EN_UPDATE, EN_CHANGE and EN_MAXTEXT come and the text is marked
 *         changed, as it was (US35), until EM_FMTLINES FALSE or new text. */
static void refuse(HWND h, PED e)
{
    E(e)->modified = 1;
    notify(h, e, EN_UPDATE);
    if (alive(h, e))
        notify(h, e, EN_CHANGE);
    if (alive(h, e))
        notify(h, e, EN_MAXTEXT);
}

/**
 * @brief Replaces the selection.
 *
 * Past the limit what fits goes in (3.1: 5 characters replacing nothing at
 * 29998 left 30000), then EN_MAXTEXT (US35: "UCM" for a paste cut short, "M"
 * alone for a key that did not fit).
 * @param s    the new characters, outside the text's heap
 * @param n    how many
 * @param kind what the change is (K_)
 */
static void replace_sel_n(HWND h, PED e, LPCSTR s, WORD n, int kind)
{
    WORD s0, s1, limit, keep;
    BOOL cut;
    if (E(e)->multi && E(e)->fmtlines) {
        refuse(h, e);
        return;
    }
    sel_range(e, &s0, &s1);
    s1 = min(s1, E(e)->len);
    s0 = min(s0, s1);
    limit = E(e)->limit ? E(e)->limit : 0xFFFF;
    if (!E(e)->multi)
        limit = min(limit, SL_MAX);
    keep = E(e)->len - (s1 - s0);
    cut = (DWORD)keep + n > limit;
    if (cut)
        n = keep < limit ? limit - keep : 0;
    /* a multi-line control takes a selection out and puts the new text
       in as two changes (US35: EN_UPDATE and EN_CHANGE twice) */
    if (E(e)->multi && E(e)->wrapmode && s1 > s0 && n) {
        if (!change(h, e, s0, s1, "", 0, kind == K_NOUNDO ? K_NOUNDO : K_OTHER))
            return;
        s1 = s0;
    }
    if ((s0 != s1 || n) && !change(h, e, s0, s1, s, n, kind))
        return;
    if (cut)
        notify(h, e, EN_MAXTEXT);
}

/** @brief Replaces the selection with a string. @param kind what the change is
 *         (K_) */
static void replace_sel(HWND h, PED e, LPCSTR s, int kind)
{
    replace_sel_n(h, e, s, s ? lstr_len(s) : 0, kind);
}

/** @brief Deletes the selection, but not from a read-only control. */
static void clear_sel(HWND h, PED e)
{
    if (!E(e)->ro)
        replace_sel(h, e, "", K_OTHER);
}

/**
 * @brief EM_UNDO: what the record inserted is taken out, what it deleted put
 *        back, selected (US35); the record is turned round (a second undo
 *        redoes).
 * @return FALSE if there is nothing to undo, or no memory
 */
static BOOL undo(HWND h, PED e)
{
    WORD pos = E(e)->upos, ins = E(e)->uins, del = E(e)->udel, len = E(e)->len;
    HGLOBAL g = 0;
    char __far *back = 0, __far *t;
    if (!E(e)->ukind || pos > len || ins > len - pos)
        return FALSE;
    /* the deleted text, copied out of the heap the change allocates in, to a
       global block (in USER's DGROUP a large deletion's copy did not fit and
       could not be undone; USER audit, H19) */
    if (del) {
        g = GlobalAlloc(GMEM_MOVEABLE, del);
        if (!g)
            return FALSE;
        back = (char __far *)GlobalLock(g);
        fmemcpy(back, undo_text(e), del);
    }
    if (grow(e, len - ins + del, FALSE)) {
        /* what goes is kept, what comes is inserted */
        undo_drop(e);
        undo_keep(e, pos, ins, FALSE);
        E(e)->uins = del;
        E(e)->utyped = 0;
        t = text(e) + pos;
        fmemcpy(t + del, t + ins, len - pos - ins + 1);
        fmemcpy(t, back, del);
        E(e)->len = len - ins + del;
    } else
        pos = 0xFFFF;                   /* no room */
    if (g) {
        GlobalUnlock(g);
        GlobalFree(g);
    }
    if (pos == 0xFFFF)
        return FALSE;
    E(e)->modified = 1;
    relayout_change(h, e, pos, ins, del);
    E(e)->sel0 = pos;
    E(e)->sel1 = pos + del;
    E(e)->eol = 0;
    notify(h, e, EN_UPDATE);
    if (!alive(h, e))
        return TRUE;
    refresh(h, e);
    notify(h, e, EN_CHANGE);
    return TRUE;
}

/* ---- EM_FMTLINES ---- */
/**
 * @brief EM_FMTLINES TRUE: CR CR LF goes in at every soft break.
 * @return FALSE if the text stays as it was: there is none, or no room, or it
 *         would be longer than a WORD can say (the sums wrapped and the copy
 *         wrote past the block; USER audit, C9)
 */
static BOOL put_soft_breaks(PED e)
{
    int i, n = line_count(e);
    char __far *t;
    DWORD len = E(e)->len;
    WORD b;
    for (i = 0; i + 1 < n; i++)
        if (!line_hard(e, i))
            len += 3;
    if (len > TEXT_MAX && len != E(e)->len)
        return FALSE;
    E(e)->fmtlines = 1;
    if (len == E(e)->len || !grow(e, (WORD)len, FALSE))
        return FALSE;
    /* from the end: the line table stays good for the lines before */
    for (i = n - 2; i >= 0; i--)
        if (!line_hard(e, i)) {
            b = lstart(e, i + 1);
            t = text(e) + b;
            fmemcpy(t + 3, t, E(e)->len - b + 1);
            fmemcpy(t, "\r\r\n", 3);
            E(e)->len += 3;
        }
    return TRUE;
}

/** @brief EM_FMTLINES FALSE: every CR CR LF goes out. */
static void take_soft_breaks(PED e)
{
    char __far *t = text(e);
    WORD i, k = 0, len = E(e)->len;
    E(e)->fmtlines = 0;
    for (i = 0; i < len; i++) {
        if (break_at(t, i, len) == 3)
            i += 2;
        else
            t[k++] = t[i];
    }
    t[k] = 0;
    E(e)->len = k;
}

/** @brief EM_FMTLINES. */
static void fmt_lines(HWND h, PED e, BOOL on)
{
    if (!on)
        take_soft_breaks(e);
    else if (!put_soft_breaks(e))
        return;
    E(e)->sel0 = min(E(e)->sel0, E(e)->len);
    E(e)->sel1 = min(E(e)->sel1, E(e)->len);
    relayout(h, e);
    InvalidateRect(h, NULL, TRUE);
}

/* ---- the clipboard ---- */
/**
 * @brief Copies the selection to the clipboard, but not a password.
 * @return how many characters
 */
static WORD copy_sel(HWND h, PED e)
{
    WORD s0, s1;
    HGLOBAL g;
    LPSTR p;
    sel_range(e, &s0, &s1);
    if (s1 <= s0 || E(e)->password)
        return 0;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, (DWORD)(s1 - s0) + 1);
    if (!g)
        return 0;
    p = GlobalLock(g);
    fmemcpy(p, text(e) + s0, s1 - s0);
    p[s1 - s0] = 0;
    GlobalUnlock(g);
    if (!OpenClipboard(h)) {
        GlobalFree(g);
        return 0;
    }
    EmptyClipboard();
    SetClipboardData(CF_TEXT, g);
    CloseClipboard();
    return s1 - s0;
}

/**
 * @brief Replaces the selection with the clipboard's text, but not in a
 *        read-only control.
 */
static void paste(HWND h, PED e)
{
    HANDLE g;
    LPSTR p;
    DWORD size;
    WORD n, i;
    if (E(e)->ro || !OpenClipboard(h))
        return;
    g = GetClipboardData(CF_TEXT);
    p = g ? GlobalLock(g) : NULL;
    if (p) {
        /* no further than the block (a text of 64K or more without its
           NUL in the first 64K went round for ever: USER audit, H19) */
        size = GlobalSize(g);
        n = LOWORD(gp_strlen(p, size > 0xFFFFL ? 0xFFFF : (WORD)size));
        /* a single-line control takes the first line (UNVERIFIED) */
        if (!E(e)->multi) {
            for (i = 0; i < n && p[i] != '\r' && p[i] != '\n'; i++)
                ;
            n = i;
        }
        replace_sel_n(h, e, p, n, K_OTHER);
        GlobalUnlock(g);
    }
    CloseClipboard();
}

/* ---- moving ---- */

/** @brief The position after p: a line break is one. */
static WORD next_pos(PED e, WORD p)
{
    WORD len = E(e)->len, n = E(e)->multi ? break_at(text(e), p, len) : 0;
    return p < len ? p + max(n, 1) : p;
}

/** @brief The position before p: a line break is one. */
static WORD prev_pos(PED e, WORD p)
{
    WORD n = E(e)->multi ? break_before(text(e), p) : 0;
    return p ? p - max(n, 1) : 0;
}

/**
 * @brief The start of the word after p (the application's procedure's WB_RIGHT,
 *        over the whole text).
 */
static WORD word_right(PED e, WORD p)
{
    const char __far *t;
    WORD len = E(e)->len, a, r;
    if (E(e)->wbp) {
        /* 3.1 asks WB_ISDELIMITER of p, WB_LEFT of p and WB_RIGHT of
           one past that (US35), nothing at the end */
        if (p >= len)
            return len;
        call_wbp(e, p, WB_ISDELIMITER);
        a = call_wbp(e, p, WB_LEFT);
        if (a >= len)
            a = len - 1;
        r = call_wbp(e, a + 1, WB_RIGHT);
        return min(r, len);
    }
    t = text(e);
    if (p < len && t[p] == '\r') {
        /* a line break is a word of its own */
        while (p < len && (t[p] == '\r' || t[p] == '\n'))
            p++;
        return p;
    }
    while (p < len && !is_delim(t[p]) && t[p] != '\r')
        p++;
    while (p < len && is_delim(t[p]))
        p++;
    return p;
}

/**
 * @brief The start of the word at or before p (the application's procedure's
 *        WB_LEFT, over the whole text).
 */
static WORD word_left(PED e, WORD p)
{
    const char __far *t;
    WORD r;
    if (E(e)->wbp) {
        /* WB_LEFT of p, then WB_RIGHT of one past that (US35), nothing
           at the start */
        if (!p)
            return 0;
        r = call_wbp(e, p, WB_LEFT);
        r = min(r, p);
        if (r < E(e)->len)
            call_wbp(e, r + 1, WB_RIGHT);
        return r;
    }
    t = text(e);
    if (p > 0 && t[p - 1] == '\n') {
        while (p > 0 && (t[p - 1] == '\r' || t[p - 1] == '\n'))
            p--;
        return p;
    }
    while (p > 0 && is_delim(t[p - 1]))
        p--;
    while (p > 0 && !is_delim(t[p - 1]) && t[p - 1] != '\n')
        p--;
    return p;
}

/** @brief The position at a point. @param lp it, as a mouse message has it
 *         @param eol receives whether that is the end of a wrapped line */
static WORD pos_from_point(HWND h, PED e, LPARAM lp, BYTE *eol)
{
    int x = (int)LOWORD(lp), y = (int)HIWORD(lp), line, w;
    const char __far *t;
    WORD p, len = E(e)->len;
    POINT o;
    MEAS m;
    *eol = 0;
    if (E(e)->multi) {
        y -= E(e)->fmt.top;
        line = E(e)->topline + (y < 0 ? -1 : y / line_height(h, e));
        line = min(line, line_count(e) - 1);
        return pos_at(h, e, max(line, 0), x - E(e)->fmt.left, eol, FALSE);
    }
    text_origin(h, e, &o);
    meas_begin(h, e, &m);
    t = text(e);
    for (p = E(e)->first; p < len; p++, o.x += w) {
        w = one_w(&m, e, t[p]);
        if (o.x + w - w / 2 > x)
            break;
    }
    meas_end(h, &m);
    return p;
}

/**
 * @brief A combo box's edit, its list dropped: the selection shows, focus or
 *        not, until the edit next loses the focus (US34 on 3.1: a drop-down box
 *        in a window, the focus elsewhere, dropped and closed with
 *        CB_SHOWDROPDOWN: its text highlighted).
 */
void edit_show_sel(HWND h)
{
    PED e = valid_wnd(h) ? ed_of(h) : 0;
    if (!e || E(e)->forcesel)
        return;
    E(e)->forcesel = 1;
    InvalidateRect(h, NULL, TRUE);
}

/* ---- keys ---- */

/** @brief Up and Down. @param dir -1 or 1 @param eol receives where the caret
 *         shows (ED) @return the position */
static WORD line_move(HWND h, PED e, int dir, BYTE *eol)
{
    int from = caret_line(e), to = from + dir, x;
    *eol = E(e)->eol;
    if (to < 0 || to >= line_count(e))
        return E(e)->sel1;
    /* the caret's x kept (US35 on 3.1: the x it has now, past the rectangle's
       edge where it is shown, not a column remembered past a shorter line);
       from the end of a wrapped line a tie goes right (US35: x 123 between 121
       and the line's end at 125 took the end; UNVERIFIED as a rule) */
    x = caret_x(h, e) + (E(e)->eol && from != line_of(e, E(e)->sel1));
    return pos_at(h, e, to, x, eol, FALSE);
}

/** @brief Page Up and Page Down: a page (the lines shown less one), the caret
 *         and the view together (3.1: Notepad, two Page Downs from the top
 *         showed line 43 at the top with the caret on it. UNVERIFIED near the
 *         ends). @param dir -1 or 1 @param extend TRUE with Shift */
static void page_move(HWND h, PED e, int dir, BOOL extend)
{
    int last = line_count(e) - 1, page = visible_lines(h, e) - 1, line, top;
    WORD p;
    BYTE eol;
    page = dir * max(page, 1);
    line = min(caret_line(e) + page, last);
    top = min(E(e)->topline + page, last);
    p = pos_at(h, e, max(line, 0), caret_x(h, e), &eol, TRUE);
    set_caret(e, p, eol, extend);
    scroll_to(h, e, max(top, 0), E(e)->xoff, TRUE, FALSE, FALSE);
    refresh(h, e);
}

/** @brief Delete, and Shift+Delete, cut. */
static void key_delete(HWND h, PED e, BOOL cut)
{
    if (E(e)->ro)
        return;
    if (cut) {
        copy_sel(h, e);
        clear_sel(h, e);
        return;
    }
    if (!has_sel(e))
        E(e)->sel1 = next_pos(e, E(e)->sel0);
    replace_sel(h, e, "", K_DEL);
}

/** @brief WM_KEYDOWN. @param vk the key */
static void key_down(HWND h, PED e, WORD vk)
{
    BOOL shift = (GetKeyState(VK_SHIFT) & KEY_DOWN) != 0;
    BOOL ctrl = (GetKeyState(VK_CONTROL) & KEY_DOWN) != 0;
    BOOL in_line = E(e)->multi && !ctrl;
    WORD p = E(e)->sel1;
    BYTE eol = 0;
    int i;
    switch (vk) {
    case VK_LEFT:
        p = ctrl ? word_left(e, p) : prev_pos(e, p);
        break;
    case VK_RIGHT:
        p = ctrl ? word_right(e, p) : next_pos(e, p);
        break;
    /* with Ctrl, the start and the end of the text (3.1: Notepad,
       Ctrl+Home after typing 45 lines went to the first) */
    case VK_HOME:
        p = in_line ? lstart(e, caret_line(e)) : 0;
        break;
    case VK_END:
        p = E(e)->len;
        if (in_line) {
            /* the end of a wrapped line: the next line's start, the caret
               at this line's end (US35) */
            i = caret_line(e);
            p = line_end(e, i);
            eol = (BYTE)!line_hard(e, i);
        }
        break;
    case VK_UP:
    case VK_DOWN:
        if (!E(e)->multi)
            return;
        p = line_move(h, e, vk == VK_UP ? -1 : 1, &eol);
        break;
    case VK_PRIOR:
    case VK_NEXT:
        if (E(e)->multi)
            page_move(h, e, vk == VK_PRIOR ? -1 : 1, shift);
        return;
    case VK_DELETE:
        key_delete(h, e, shift);
        return;
    case VK_INSERT:
        if (shift)
            paste(h, e);
        else if (ctrl)
            copy_sel(h, e);
        return;
    default:
        return;
    }
    set_caret(e, p, eol, shift);
    refresh(h, e);
}

/** @brief WM_CHAR. @param ch the character @return its result */
static LRESULT type_char(HWND h, PED e, WPARAM ch)
{
    char s[2];
    if (ch == CH_COPY) {
        copy_sel(h, e);
        return 1;
    }
    if (E(e)->ro)
        return 0;
    switch (ch) {
    case VK_BACK:
        if (!has_sel(e))
            E(e)->sel0 = prev_pos(e, E(e)->sel1);
        replace_sel(h, e, "", K_BACK);
        return 1;
    case CH_UNDO:                       /* (US35) */
        return undo(h, e);
    case CH_CUT:
        copy_sel(h, e);
        clear_sel(h, e);
        return 1;
    case CH_PASTE:
        paste(h, e);
        return 1;
    case '\r':
        if (E(e)->multi)
            replace_sel(h, e, "\r\n", K_TYPE);
        return 0;
    }
    if (ch >= ' ' || ch == '\t') {
        s[0] = (char)ch;
        s[1] = 0;
        replace_sel(h, e, s, K_TYPE);
    }
    return 0;
}

/* ---- the mouse ---- */

/**
 * @brief WM_LBUTTONDBLCLK: selects the word left of the place clicked, with
 *        the spaces after it, not before the line's start; the caret at its end
 *        (US35 on 3.1: a click at the start of "jumps" took "fox ").
 */
static void select_word(HWND h, PED e, LPARAM lp)
{
    BYTE eol;
    WORD p = pos_from_point(h, e, lp, &eol), a, b, start;
    SetFocus(h);
    if (E(e)->wbp) {
        /* WB_LEFT of the place, WB_RIGHT of one past that (US35) */
        a = call_wbp(e, p, WB_LEFT);
        a = min(a, p);
        b = a < E(e)->len ? call_wbp(e, a + 1, WB_RIGHT) : a;
        b = min(max(a, b), max(a, E(e)->len));
    } else {
        a = word_left(e, p);
        start = E(e)->multi ? lstart(e, line_of(e, p)) : 0;
        a = max(a, start);
        b = word_right(e, a);
    }
    E(e)->sel0 = a;
    E(e)->sel1 = b;
    E(e)->eol = 0;
    refresh(h, e);
}

/** @brief WM_LBUTTONDOWN. @param extend TRUE with Shift */
static void press(HWND h, PED e, LPARAM lp, BOOL extend)
{
    BYTE eol;
    WORD p;
    SetFocus(h);
    p = pos_from_point(h, e, lp, &eol);
    set_caret(e, p, eol, extend);
    SetCapture(h);
    refresh(h, e);
}

/** @brief WM_MOUSEMOVE with the capture: extends the selection. */
static void drag(HWND h, PED e, LPARAM lp)
{
    BYTE eol;
    WORD p = pos_from_point(h, e, lp, &eol);
    if (p == E(e)->sel1)
        return;
    set_caret(e, p, eol, TRUE);
    refresh(h, e);
}

/* ---- made and destroyed ---- */

/**
 * @brief Whether a control draws its own frame: a single-line one without
 *        scroll bars that has WS_BORDER or is a combo box's; or a multi-line
 *        one with WS_BORDER (US35: its client area the window less its scroll
 *        bars).
 */
static BOOL own_frame(PED e, DWORD st)
{
    if (E(e)->multi)
        return (st & WS_BORDER) != 0;
    return !(st & (WS_VSCROLL | WS_HSCROLL)) && ((st & WS_BORDER) || is_combo(E(e)->parent));
}

/** @brief Makes a control's state with an empty text. @param hinst the
 *         window's, whose heap the text goes in @return it, 0 if there is no
 *         memory */
static PED new_state(HANDLE hinst)
{
    HANDLE own = has_heap(hinst) ? 0 : edit_segment(), seg = own ? own : hinst;
    WORD t;
    PED e;
    if (!own && !has_heap(hinst))
        return 0;
    t = lh_alloc(seg_sel(seg), LMEM_MOVEABLE | LMEM_ZEROINIT, TEXT_SPARE);
    e = t ? uh_alloc(&uhObj, LMEM_FIXED | LMEM_ZEROINIT, sizeof(ED)) : 0;
    if (!e) {
        if (t)
            lh_free(seg_sel(seg), t);
        if (own)
            GlobalFree(own);
        return 0;
    }
    E(e)->text = t;
    E(e)->hseg = seg;
    E(e)->sel = seg_sel(seg);
    E(e)->own = own;
    E(e)->limit = DEF_LIMIT;
    E(e)->max_w = -1;
    E(e)->max_line = -1;
    return e;
}

/** @brief WM_NCCREATE. @return FALSE if there is no memory */
static BOOL create(HWND h, const CREATESTRUCT __far *cs)
{
    PED e = new_state((HANDLE)GetWindowWord(h, GWW_HINSTANCE));
    DWORD st = estyle(h);
    if (!e)
        return FALSE;
    E(e)->multi = (st & ES_MULTILINE) != 0;
    E(e)->parent = parent_or_owner(h);
    if (st & ES_PASSWORD)
        E(e)->password = '*';
    /* ES_READONLY counts for a program marked for 3.1 only (US35, a
       3.0 program's controls made with it took typing, Delete and
       pastes; EM_SETREADONLY stopped them) */
    E(e)->ro = (st & ES_READONLY) && q_of(cur_hq())->expwinver >= 0x030A;
    E(e)->framed = (BYTE)own_frame(e, st);
    /* a single-line edit drawing its own frame keeps no WS_BORDER in
       its style (3.1, W32OD: OLEDLG's bordered fields read back
       without it) */
    if (framed_line(e))
        PW(h)->style &= ~WS_BORDER;
    SetWindowWord(h, 0, (WORD)e);
    if (E(e)->multi)
        SetRect(&E(e)->fmt, 0, 0, cs->cx, cs->cy);
    if (cs->lpszName && !ISATOM(cs->lpszName))
        set_text(h, e, cs->lpszName);
    return TRUE;
}

/** @brief WM_NCDESTROY. */
static void destroy(HWND h, PED e)
{
    WORD sel = E(e)->sel;
    uh_free(&uhObj, E(e)->tabs);
    undo_drop(e);
    if (E(e)->lines)
        lh_free(sel, E(e)->lines);
    lh_free(sel, E(e)->text);
    if (E(e)->own)
        GlobalFree(E(e)->own);
    uh_free(&uhObj, e);
    SetWindowWord(h, 0, 0);
}

/* ---- the size, the font, the frame ---- */

/** @brief Makes a multi-line control's rectangle and lines again. @param r the
 *         rectangle, NULL for the client area */
static void reformat(HWND h, PED e, const RECT __far *r)
{
    set_fmt(h, e, r);
    relayout(h, e);
}

/** @brief WM_SIZE. */
static void size(HWND h, PED e)
{
    if (!E(e)->multi)
        return;
    reformat(h, e, NULL);
    E(e)->topline = min(E(e)->topline, line_count(e) - 1);
    InvalidateRect(h, NULL, TRUE);
    place_caret(h, e);
}

/** @brief WM_SETFONT. @return 1 from a multi-line control (US35) */
static LRESULT set_font(HWND h, PED e, HFONT f, BOOL redraw)
{
    E(e)->font = f;
    E(e)->lh = 0;
    if (E(e)->multi) {
        /* the rectangle's lines counted again in the new font (US35:
           4,4,196,95 after 4,4,196,84 in MS Sans Serif 8) */
        reformat(h, e, NULL);
        if (E(e)->focus) {
            DestroyCaret();
            make_caret(h, e);
        }
    }
    if (redraw)
        InvalidateRect(h, NULL, TRUE);
    return E(e)->multi;
}

/** @brief WM_NCCALCSIZE of a framed control: its frame is in its client area
 *         (US34); a multi-line one's client area is the window less its scroll
 *         bars (US35: 113 x 43 of 130 x 60 with both). */
static void calc_size(HWND h, PED e, RECT __far *r)
{
    DWORD st = estyle(h);
    if (!E(e)->multi)
        return;
    if (st & WS_VSCROLL)
        r->right -= sysmet[SM_CXVSCROLL];
    if (st & WS_HSCROLL)
        r->bottom -= sysmet[SM_CYHSCROLL];
    r->right = max(r->right, r->left);
    r->bottom = max(r->bottom, r->top);
}

/** @brief WM_NCPAINT of a framed control: the scroll bars only. DefWindowProc
 *         would draw the border too, inside the client area's frame. */
static LRESULT paint_bars(HWND h, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    DWORD st = w->style;
    LRESULT r;
    if (!(st & (WS_VSCROLL | WS_HSCROLL)))
        return 0;
    w->style &= ~WS_BORDER;
    r = DefWindowProc(h, WM_NCPAINT, wp, lp);
    w = valid_wnd(h);
    if (w)
        w->style = (w->style & ~WS_BORDER) | (st & WS_BORDER);
    return r;
}

/* ---- scrolling ---- */

/** @brief a * 100 / b rounded, 0 if b is not above 0. */
static int percent(int a, int b)
{
    return b > 0 ? (int)(((long)a * 200 + b) / (2L * b)) : 0;
}

/**
 * @brief WM_VSCROLL and WM_HSCROLL.
 * @param v    TRUE for WM_VSCROLL
 * @param code the scroll code. EM_GETTHUMB: the position for its parent's bar,
 *             which Notepad takes after a scroll; the first line * 100 / (lines
 *             - 1) rounded (3.1: Notepad, 45 lines, first line 32: its thumb
 *             at 73)
 * @param pos  the thumb's position
 * @return 3.1 answers the lines asked for in the low word, TRUE in the high
 *         one; 0 for SB_TOP and SB_BOTTOM, which do nothing there (US35)
 */
static LRESULT scroll_message(HWND h, PED e, BOOL v, WPARAM code, int pos)
{
    int last = line_count(e) - 1, unit, page, by, to;
    int cur = v ? E(e)->topline : E(e)->xoff;
    BOOL tell = code != SB_THUMBTRACK;
    if (!E(e)->multi)
        return 0;
    if (code == EM_GETTHUMB)
        return percent(cur, v ? last : widest(h, e));
    /* a step, and a page of steps */
    unit = v ? 1 : char_w(h, e);
    page = v ? visible_lines(h, e) - 1 : 8;
    page = max(page, 1);
    switch (code) {
    case SB_LINEUP:   to = cur - unit; break;
    case SB_LINEDOWN: to = cur + unit; break;
    case SB_PAGEUP:   to = cur - page * unit; break;
    case SB_PAGEDOWN: to = cur + page * unit; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        /* rounded to the nearest line (3.1: Notepad's 45 lines
           dragged, every screen a line further than truncating gave) */
        to = v ? (int)(((long)pos * last + 50) / 100) : (int)((long)pos * widest(h, e) / 100);
        break;
    default:
        return 0;
    }
    by = (to - cur) / unit;
    /* line and page scrolls notify even when nothing moved;
       SB_THUMBPOSITION too (US6, US35) */
    if (v)
        scroll_to(h, e, to, E(e)->xoff, tell, FALSE, tell);
    else
        scroll_to(h, e, E(e)->topline, to, FALSE, tell, tell);
    return MAKELONG(by, 1);
}

/** @brief EM_LINESCROLL: across only with ES_AUTOHSCROLL or WS_HSCROLL (US35
 *         on 3.1). @param lines, chars how far */
static void line_scroll(HWND h, PED e, int lines, int chars)
{
    int x = E(e)->xoff;
    if (!E(e)->multi)
        return;
    if (!wrapping(h))
        x += chars * char_w(h, e);
    scroll_to(h, e, E(e)->topline + lines, x, TRUE, TRUE, TRUE);
}

/* ---- EM_ and WM_ messages about the text ---- */

/**
 * @brief EM_SETSEL.
 *
 * Positions are WORDs (US36 on 3.1): past the text (32768 to FFFEh too) the
 * text's end; a start of FFFFh (-1) alone is special, the selection taken
 * away, the caret where it was (whatever the end); the caret goes to the end
 * given, before the start when the end is smaller. The caret is brought into
 * view whatever wParam says (US35).
 */
static void set_sel(HWND h, PED e, WORD a, WORD b)
{
    WORD len = E(e)->len;
    if (a == 0xFFFF)
        E(e)->sel0 = E(e)->sel1;
    else {
        E(e)->sel0 = min(a, len);
        E(e)->sel1 = min(b, len);
    }
    E(e)->eol = 0;
    refresh(h, e);
}

/** @brief EM_LIMITTEXT. @param n the limit; 0: as much as fits @return the
 *         limit (3.1: 65535 for 0, US35; a single-line control's no more than
 *         32766, US36) */
static WORD limit_text(PED e, WORD n)
{
    if (!n)
        n = 0xFFFF;
    if (!E(e)->multi)
        n = min(n, SL_MAX);
    return E(e)->limit = n;
}

/** @brief EM_SETHANDLE of a multi-line control. @param t the new text's block,
 *         in the control's heap */
static void set_handle(HWND h, PED e, WORD t)
{
    WORD n;
    E(e)->text = t;
    n = lstr_len(text(e));
    /* the line table made again after the new block is sized (it
       would otherwise take the room the block may move into:
       US20 part F, 31502 bytes on 3.1) */
    if (E(e)->lines) {
        lh_free(E(e)->sel, E(e)->lines);
        E(e)->lines = 0;
        E(e)->nlines = 0;
    }
    /* the block sized to the text, if KERNEL can (3.1: 20
       bytes holding 8 characters became 42, 3000 holding 2900
       2934; a 31502-byte one at the end of a full heap stayed) */
    if (n <= TEXT_MAX)
        resize(e, n + TEXT_SPARE, FALSE);
    E(e)->len = n;
    E(e)->modified = 0;
    to_start(e);
    undo_empty(e);
    relayout(h, e);
    refresh(h, e);
}

/** @brief WM_GETTEXT: the control's length of what is in the block (US20).
 *         @param size buf's size, a WORD (US36 on 3.1: 65535 copies all of
 *         60000; 0 writes nothing) @return how many characters */
static WORD get_text(PED e, LPSTR buf, WORD size)
{
    WORD n;
    if (!size || GP_BADP(buf))
        return 0;
    n = min(E(e)->len, size - 1);
    fmemcpy(buf, text(e), n);
    buf[n] = 0;
    return n;
}

/** @brief EM_LINEINDEX. @param line -1: the line the caret shows on (US35: at
 *         a wrapped line's end, that line's start) @return its start, -1 if
 *         there is no such line */
static LRESULT line_index(PED e, int line)
{
    if (!E(e)->multi)
        return 0;
    if (line == -1)
        line = caret_line(e);
    return line < 0 || line >= line_count(e) ? -1L : (LRESULT)lstart(e, line);
}

/** @brief EM_LINELENGTH. @param p a position on the line; -1: the characters on
 *         the selection's lines not selected (3.1 SDK), with no selection the
 *         caret's line's */
static WORD line_length(PED e, WORD p)
{
    WORD s0, s1, end;
    int i;
    if (!E(e)->multi)
        return E(e)->len;
    sel_range(e, &s0, &s1);
    if (p == 0xFFFF && s0 != s1) {
        end = line_end(e, line_of(e, s1));
        return s0 - lstart(e, line_of(e, s0)) + (end > s1 ? end - s1 : 0);
    }
    i = line_of(e, p == 0xFFFF ? s0 : min(p, E(e)->len));
    return line_end(e, i) - lstart(e, i);
}

/** @brief EM_LINEFROMCHAR. @param p a position, past the text (FFFEh too) the
 *         last line's; -1: the selection's start's (US36 on 3.1: 39990-40100
 *         gave 39990's; EM_LINEINDEX -1 the caret's) */
static int line_from_char(PED e, WORD p)
{
    WORD s0, s1;
    if (!E(e)->multi)
        return 0;
    sel_range(e, &s0, &s1);
    return line_of(e, p == 0xFFFF ? s0 : min(p, E(e)->len));
}

/** @brief EM_GETLINE. @param buf receives the line without a NUL; its first
 *         word is its size @return how many characters */
static WORD get_line(PED e, int line, LPSTR buf)
{
    WORD start = 0, n = E(e)->len, size;
    if (GP_BADP(buf))
        return 0;
    size = *(const WORD __far *)buf;
    if (E(e)->multi) {
        if (line < 0 || line >= line_count(e))
            return 0;
        start = lstart(e, line);
        n = line_end(e, line) - start;
    }
    n = min(n, size);
    fmemcpy(buf, text(e) + start, n);
    return n;
}

/**
 * @brief EM_SETTABSTOPS.
 * @param n     how many; 0: the default, 1: a stop every that many (3.1 SDK;
 *              TabbedTextOut repeats a single stop)
 * @param stops they, in dialog units
 * @return FALSE from a single-line control, or without memory
 */
static BOOL set_tabs(HWND h, PED e, WORD n, const int __far *stops)
{
    WORD b;
    uh_free(&uhObj, E(e)->tabs);
    E(e)->tabs = 0;
    E(e)->ntabs = 0;
    if (!(estyle(h) & ES_MULTILINE))
        return FALSE;
    if (n && stops) {
        if (n > 0x7FF0 / sizeof(int))
            return FALSE;       /* n * 2 would wrap (USER audit, sweep) */
        b = uh_alloc(&uhObj, LMEM_FIXED, n * sizeof(int));
        if (!b)
            return FALSE;
        fmemcpy(UH_PTR(&uhObj, b), stops, n * sizeof(int));
        E(e)->tabs = b;
        E(e)->ntabs = n;
    }
    relayout(h, e);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

/** @brief EM_SETREADONLY. */
static void set_readonly(HWND h, PED e, BOOL on)
{
    PWND w = valid_wnd(h);
    if (on)
        w->style |= ES_READONLY;
    else
        w->style &= ~ES_READONLY;
    E(e)->ro = (BYTE)on;
}

/** @brief EM_GETRECT. */
static void get_rect(HWND h, PED e, RECT __far *out)
{
    RECT r;
    if (GP_BAD(out))
        return;
    if (E(e)->multi)
        r = E(e)->fmt;
    else
        fmt_rect(h, e, &r);
    *out = r;
}

/** @brief The EM_ messages, and what is none of the control's. @return the
 *         message's result */
static LRESULT em_message(HWND h, PED e, UINT msg, WPARAM wp, LPARAM lp)
{
    BOOL multi = E(e)->multi;
    WORD s0, s1;
    switch (msg) {
    case EM_GETSEL:
        sel_range(e, &s0, &s1);
        return MAKELONG(s0, s1);
    case EM_SETSEL:
        set_sel(h, e, LOWORD(lp), HIWORD(lp));
        return 1;
    case EM_REPLACESEL:
        if (GP_BAD(lp))
            return 0;
        /* empties the undo record (US35 wrapping; US36 with
           ES_AUTOHSCROLL and single-line) */
        replace_sel(h, e, (LPCSTR)lp, K_NOUNDO);
        return 1;
    case EM_LIMITTEXT:
        return limit_text(e, wp);
    case EM_GETHANDLE_:
        return multi ? E(e)->text : 0;          /* (US20) */
    case EM_SETHANDLE_:
        if (!multi || !wp)
            return 0;
        set_handle(h, e, wp);
        return 1;                               /* (US35) */
    case EM_GETLINECOUNT:
        return multi ? line_count(e) : 1;
    case EM_LINEINDEX:
        return line_index(e, (int)wp);
    case EM_LINELENGTH:
        return line_length(e, wp);
    case EM_LINEFROMCHAR:
        return line_from_char(e, wp);
    case EM_GETLINE:
        return get_line(e, (int)wp, (LPSTR)lp);
    case EM_GETMODIFY:
        return E(e)->modified;
    case EM_SETMODIFY:
        E(e)->modified = wp != 0;
        return 0;
    case EM_SETREADONLY:
        set_readonly(h, e, wp != 0);
        return 1;
    case EM_SETPASSWORDCHAR:
        E(e)->password = (char)wp;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case EM_GETPASSWORDCHAR:
        return (BYTE)E(e)->password;
    case EM_CANUNDO:
        return E(e)->ukind != 0;
    case EM_UNDO:
    case WM_UNDO:
        return undo(h, e);
    case EM_EMPTYUNDOBUFFER:
        undo_empty(e);
        return 0;
    case EM_FMTLINES:
        if (multi)
            fmt_lines(h, e, wp != 0);
        return wp != 0;
    case EM_SETWORDBREAKPROC:
        E(e)->wbp = (FARPROC)lp;
        if (multi) {
            relayout(h, e);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    case EM_GETWORDBREAKPROC:
        return (LRESULT)E(e)->wbp;
    case EM_GETFIRSTVISIBLELINE:
        return multi ? E(e)->topline : E(e)->first;
    case EM_LINESCROLL:
        line_scroll(h, e, (int)LOWORD(lp), (int)HIWORD(lp));
        return 1;
    case EM_SETTABSTOPS:
        return set_tabs(h, e, wp, (const int __far *)lp);
    case EM_GETTHUMB:
        /* WM_USER+14, internal in the 3.1 DDK's WINDOWS.H (Schulman ch.
           7 lists it): probe US6 got 0 from Windows 3.1's edit control
           every time - scrolled, after thumb messages, from inside
           EN_VSCROLL/EN_HSCROLL, and while the thumb was dragged with
           mouse_event input */
        return 0;
    case EM_GETRECT:
        get_rect(h, e, (RECT __far *)lp);
        return 0;
    case EM_SETRECT:
    case EM_SETRECTNP:
        /* multi-line only (US35: a single-line control keeps its own) */
        if (multi && !GP_BAD(lp)) {
            reformat(h, e, (const RECT __far *)lp);
            if (msg == EM_SETRECT)
                InvalidateRect(h, NULL, TRUE);
            place_caret(h, e);
        }
        return 1;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/** @brief The EDIT class's window procedure. */
LRESULT WINAPI __loadds EditWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PED e;
    if (!valid_wnd(h))
        return 0;
    if (msg == WM_NCCREATE && !create(h, (const CREATESTRUCT __far *)lp))
        return 0;
    e = ed_of(h);
    if (!e)
        return DefWindowProc(h, msg, wp, lp);
    switch (msg) {
    case WM_CREATE:
        if (E(e)->multi)
            reformat(h, e, NULL);
        else if (E(e)->len)
            text_set(h, e);             /* (its own text, US62) */
        return 0;
    case WM_NCDESTROY:
        destroy(h, e);
        return 0;
    case WM_PAINT:
        paint(h, e);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCCALCSIZE:
        if (!E(e)->framed)
            break;
        calc_size(h, e, (RECT __far *)lp);
        return 0;
    case WM_NCPAINT:
        if (!E(e)->framed)
            break;
        return paint_bars(h, wp, lp);
    case WM_SIZE:
        size(h, e);
        return 0;
    case WM_ENABLE:
        if (!E(e)->multi) {
            E(e)->grayed = !wp;
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    case WM_SETFONT:
        return set_font(h, e, (HFONT)wp, LOWORD(lp) != 0);
    case WM_GETFONT:
        return (LONG)(WORD)E(e)->font;
    case WM_SETTEXT:
        /* a bad string, a bad buffer (WM_GETTEXT, EM_GETLINE, EM_REPLACESEL):
           0, the text as it was (3.1) */
        if (GP_BAD(lp))
            return 0;
        set_text(h, e, (LPCSTR)lp);
        E(e)->modified = 0;
        refresh(h, e);
        /* a multi-line control notifies nothing (US35) */
        if (!E(e)->multi)
            text_set(h, e);
        return 1;
    case WM_GETTEXT:
        return get_text(e, (LPSTR)lp, wp);
    case WM_GETTEXTLENGTH:
        return E(e)->len;
    case WM_SETFOCUS:
        E(e)->focus = 1;
        make_caret(h, e);
        InvalidateRect(h, NULL, TRUE);
        notify(h, e, EN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        E(e)->focus = 0;
        E(e)->forcesel = 0;
        DestroyCaret();
        InvalidateRect(h, NULL, TRUE);
        edit_kill_to = (HWND)wp;        /* (for a combo box: combo.c) */
        notify(h, e, EN_KILLFOCUS);
        return 0;
    case WM_GETDLGCODE:
        /* a multi-line edit wants all keys, ES_WANTRETURN or not, whatever
           the key (3.1, US54: 8Dh); IsDialogMessage keeps Enter and Esc
           for the dialog without ES_WANTRETURN (dlg.c, edit_wants_return) */
        return DLGC_WANTCHARS | DLGC_HASSETSEL | DLGC_WANTARROWS |
               ((estyle(h) & ES_MULTILINE) ? DLGC_WANTALLKEYS : 0);
    case WM_LBUTTONDOWN:
        press(h, e, lp, (wp & MK_SHIFT) != 0);
        return 0;
    case WM_LBUTTONDBLCLK:
        select_word(h, e, lp);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == h)
            drag(h, e, lp);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_SYSCHAR:
        /* Alt+Backspace: undo (3.1 SDK, Edit controls) */
        if (wp != VK_BACK)
            break;
        if (!E(e)->ro)
            undo(h, e);
        return 0;
    case WM_CHAR:
        return type_char(h, e, wp);
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        /* a combo box's edit: the keys that move in its list or open it
           are the box's (3.1, US54: Down in a CBS_DROPDOWN's or a
           CBS_SIMPLE's edit selects the next item, CBN_SELCHANGE) */
        if (GetWindowWord(h, GWW_ID) == COMBO_EDIT && combo_key(GetParent(h), msg, wp, lp))
            return 0;
        if (msg == WM_SYSKEYDOWN)
            break;
        key_down(h, e, wp);
        return 0;
    case WM_VSCROLL:
    case WM_HSCROLL:
        return scroll_message(h, e, msg == WM_VSCROLL, wp, (int)LOWORD(lp));
    /* (US35: WM_CUT, WM_CLEAR and WM_PASTE answer 1, WM_COPY the
       characters copied) */
    case WM_CUT:
        copy_sel(h, e);
        clear_sel(h, e);
        return 1;
    case WM_CLEAR:
        clear_sel(h, e);
        return 1;
    case WM_COPY:
        return copy_sel(h, e);
    case WM_PASTE:
        paste(h, e);
        return 1;
    default:
        return em_message(h, e, msg, wp, lp);
    }
    return DefWindowProc(h, msg, wp, lp);
}
