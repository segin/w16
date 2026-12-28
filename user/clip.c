/**
 * @file clip.c
 * @brief The clipboard: OpenClipboard, CloseClipboard, EmptyClipboard, SetClipboardData,
 *        GetClipboardData, the format enumeration, registered formats and the viewer
 *        chain.
 *
 * Behaviour from the Windows 3.1 SDK's documentation of these functions
 * and messages (the published API): one window (or task) has the
 * clipboard open at a time; EmptyClipboard makes the opener the owner and
 * sends the old owner WM_DESTROYCLIPBOARD; SetClipboardData with a NULL
 * handle promises the data (delayed rendering): GetClipboardData then
 * sends the owner WM_RENDERFORMAT, and the owner's destruction
 * WM_RENDERALLFORMATS; CloseClipboard after a change sends the first
 * viewer WM_DRAWCLIPBOARD. Registered formats are atoms from C000h up, as
 * registered window messages. Windows Write needs the clipboard at start:
 * with the functions stubbed (returning 0) it ended at once, before its
 * window showed (RegisterClipboardFormat was the first stub it called:
 * [w16] userlog=1).
 *
 * CF_TEXT without CF_OEMTEXT, or the other way round, gets the other
 * format at CloseClipboard, made when GetClipboardData asks for it (3.1,
 * US54: CountClipboardFormats 1 while open, 2 after, EnumClipboardFormats
 * 1 then 7, "Hi\xE9!" read as CF_OEMTEXT "Hi\x82!").
 * UNVERIFIED: GetClipboardData and EnumClipboardFormats need the clipboard
 * opened by the caller's task.
 */
#include "user.h"

/** A format on the clipboard. */
typedef struct {
    UINT   fmt;                 /* CF_, or a registered one */
    HANDLE h;                   /* the data; 0: promised (delayed rendering);
                                   CLIP_SYNTH */
} CLIPFMT;
/** A format CloseClipboard added, made from the other text format when asked for (3.1
 *  marks it so: SetClipboardData refuses this handle, US54). */
#define CLIP_SYNTH      ((HANDLE)0xFFFF)
/** The first list, in formats; it doubles. */
#define FIRST_FMTS      8
/** Registered formats' numbers: atoms. */
#define FIRST_ATOM      0xC000

static CLIPFMT __near *clip_fmts;       /* LocalAlloc'd, clip_n used of clip_cap */
static WORD clip_n, clip_cap;
static HWND hwndClipOpen;               /* who has it open, if clip_is_open */
static HQUEUE hqClipOpen;
static BOOL clip_is_open;
static BOOL clip_changed;               /* since it was opened */
static HWND hwndClipOwner;
static HWND hwndClipViewer;             /* the first of the chain */
static UINT clip_rendering;             /* the format WM_RENDERFORMAT asks for */
static BOOL clip_render_all;            /* in WM_RENDERALLFORMATS */

/* ---- the list of formats ---- */

/**
 * @brief A format's entry, NULL if it is not there; good until another is added.
 */
static CLIPFMT *find_fmt(UINT fmt)
{
    WORD i;
    for (i = 0; i < clip_n; i++)
        if (clip_fmts[i].fmt == fmt)
            return &clip_fmts[i];
    return NULL;
}

/** @brief Adds a format, its handle CLIP_SYNTH. @return NULL without memory */
static CLIPFMT *add_fmt(UINT fmt)
{
    CLIPFMT __near *n;
    CLIPFMT *f;
    WORD cap;
    if (clip_n == clip_cap) {
        cap = clip_cap ? clip_cap * 2 : FIRST_FMTS;
        n = clip_fmts
            ? (CLIPFMT __near *)LocalReAlloc((HLOCAL)clip_fmts, cap * sizeof(CLIPFMT), LMEM_MOVEABLE)
            : (CLIPFMT __near *)LocalAlloc(LMEM_FIXED, cap * sizeof(CLIPFMT));
        if (!n)
            return NULL;
        clip_fmts = n;
        clip_cap = cap;
    }
    f = &clip_fmts[clip_n++];
    f->fmt = fmt;
    f->h = CLIP_SYNTH;
    return f;
}

/** @brief Takes the formats with a handle out: 0 the promised, CLIP_SYNTH the made
 *         ones. */
static void drop_fmts(HANDLE h)
{
    WORD i = 0;
    while (i < clip_n)
        if (clip_fmts[i].h == h)
            clip_fmts[i] = clip_fmts[--clip_n];
        else
            i++;
}

/** @brief Whether a format has data of its own, or a promise of it. */
static BOOL has_own(UINT fmt)
{
    CLIPFMT *f = find_fmt(fmt);
    return f && f->h != CLIP_SYNTH;
}

/* ---- the data ---- */

/** @brief Whether a format's data is a GDI object. */
static BOOL is_gdi(UINT fmt)
{
    return fmt == CF_BITMAP || fmt == CF_DSPBITMAP || fmt == CF_PALETTE;
}

/** @brief Whether a format's data is a METAFILEPICT. */
static BOOL is_metafile(UINT fmt)
{
    return fmt == CF_METAFILEPICT || fmt == CF_DSPMETAFILEPICT;
}

/** @brief The metafile in a METAFILEPICT's block, 0 for none. */
static HMETAFILE metafile_of(HANDLE h)
{
    METAFILEPICT FAR *mp = (METAFILEPICT FAR *)GlobalLock(h);
    HMETAFILE mf = 0;
    if (mp) {
        mf = mp->hMF;
        GlobalUnlock(h);
    }
    return mf;
}

/** @brief Frees a format's data. (The private and the GDI object ranges too: 3.1 frees
 *         them as memory whatever the SDK says, US61.) */
static void free_data(UINT fmt, HANDLE h)
{
    HMETAFILE mf;
    if (!h || h == CLIP_SYNTH || fmt == CF_OWNERDISPLAY)
        return;
    if (is_gdi(fmt)) {
        DeleteObject(h);
        return;
    }
    if (is_metafile(fmt) && (mf = metafile_of(h)) != 0)
        DeleteMetaFile(mf);
    GlobalFree(h);
}

/**
 * @brief Makes a format's data USER's.
 *
 * Every global handle (GD9 on 3.1: CF_TEXT given in a block of the program's own, and in
 * a shared one, is USER's after; w16 did it for METAFILEPICT only, and a program's text
 * went with it: USER audit, H10), a METAFILEPICT's metafile too, so that they outlive the
 * program; EmptyClipboard frees both. Not the GDI objects' formats.
 */
static void take_data(UINT fmt, HANDLE h)
{
    HMETAFILE mf;
    if (!h || is_gdi(fmt))
        return;
    K_FARSETOWNER(h, hModUser);
    if (is_metafile(fmt) && (mf = metafile_of(h)) != 0)
        K_FARSETOWNER(mf, hModUser);
}

/* ---- opening and closing ---- */

/** @brief Whether the caller's task has the clipboard open. */
static BOOL opened_by_caller(void)
{
    return clip_is_open && hqClipOpen == cur_hq();
}

/** @brief The clipboard is no longer open. */
static void not_open(void)
{
    clip_is_open = FALSE;
    hwndClipOpen = 0;
    hqClipOpen = 0;
}

/**
 * @brief USER.137. Again by the window that has it open: TRUE, nothing changed (3.1,
 *        US54); by any other, or by none (NULL), FALSE
 */
BOOL WINAPI OpenClipboard(HWND h)
{
    if (clip_is_open)
        return h == hwndClipOpen;
    if (h && !valid_wnd(h))
        return FALSE;
    clip_is_open = TRUE;
    clip_changed = FALSE;
    hwndClipOpen = h;
    hqClipOpen = cur_hq();
    return TRUE;
}

/** @brief USER.138. */
BOOL WINAPI CloseClipboard(void)
{
    BOOL changed = clip_changed;
    if (!clip_is_open)
        return FALSE;
    /* the other text format, made later from this one */
    if (find_fmt(CF_TEXT) && !find_fmt(CF_OEMTEXT))
        add_fmt(CF_OEMTEXT);
    else if (find_fmt(CF_OEMTEXT) && !find_fmt(CF_TEXT))
        add_fmt(CF_TEXT);
    clip_changed = FALSE;
    not_open();
    if (changed)
        send_message(hwndClipViewer, WM_DRAWCLIPBOARD, 0, 0);
    return TRUE;
}

/** @brief USER.139. */
BOOL WINAPI EmptyClipboard(void)
{
    WORD i;
    if (!opened_by_caller())
        return FALSE;
    send_message(hwndClipOwner, WM_DESTROYCLIPBOARD, 0, 0);
    for (i = 0; i < clip_n; i++)
        free_data(clip_fmts[i].fmt, clip_fmts[i].h);
    clip_n = 0;
    hwndClipOwner = hwndClipOpen;
    clip_changed = TRUE;
    return TRUE;
}

/**
 * @brief USER.141. The caller has it open, or the owner renders promised data.
 * @param h the data, 0 to promise it
 * @return h; 0 if it was not taken
 */
HANDLE WINAPI SetClipboardData(UINT fmt, HANDLE h)
{
    CLIPFMT *f;
    if (!opened_by_caller() && !clip_rendering && !clip_render_all)
        return 0;
    if (!fmt || h == CLIP_SYNTH)
        return 0;
    f = find_fmt(fmt);
    if (!f)
        f = add_fmt(fmt);
    else if (f->h != h)
        free_data(fmt, f->h);
    if (!f)
        return 0;
    f->h = h;
    take_data(fmt, h);
    if (clip_is_open)
        clip_changed = TRUE;
    return h;
}

/** @brief Makes CF_TEXT from CF_OEMTEXT, or CF_OEMTEXT from CF_TEXT, kept in the format's
 *         entry (USER's block). @return 0 when the other cannot be had */
static HANDLE synth_text(UINT fmt)
{
    HANDLE src = GetClipboardData(fmt == CF_TEXT ? CF_OEMTEXT : CF_TEXT);
    CLIPFMT *f;
    HGLOBAL g;
    LPSTR s, d;
    DWORD n;
    if (!src || src == CLIP_SYNTH || (n = GlobalSize(src)) == 0)
        return 0;
    n = min(n, 0xFFFFL);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n);
    if (!g)
        return 0;
    f = find_fmt(fmt);
    s = f ? (LPSTR)GlobalLock(src) : NULL;
    if (!s) {
        GlobalFree(g);
        return 0;
    }
    d = (LPSTR)GlobalLock(g);
    if (fmt == CF_TEXT)
        KB_OEMTOANSIBUFF(s, d, (UINT)n);
    else
        KB_ANSITOOEMBUFF(s, d, (UINT)n);
    GlobalUnlock(g);
    GlobalUnlock(src);
    K_FARSETOWNER(g, hModUser);
    f->h = g;
    return g;
}

/** @brief USER.142. */
HANDLE WINAPI GetClipboardData(UINT fmt)
{
    CLIPFMT *f;
    UINT was;
    if (!opened_by_caller())
        return 0;
    f = find_fmt(fmt);
    if (!f)
        return 0;
    if (f->h == CLIP_SYNTH)
        return synth_text(fmt);
    if (!f->h) {
        was = clip_rendering;
        clip_rendering = fmt;
        send_message(hwndClipOwner, WM_RENDERFORMAT, fmt, 0);
        clip_rendering = was;
        f = find_fmt(fmt);
    }
    return f ? f->h : 0;
}

/* ---- what is there ---- */

/** @brief USER.143. */
int WINAPI CountClipboardFormats(void)
{
    return clip_n;
}

/** @brief USER.144. @param fmt the one before, 0 for the first */
UINT WINAPI EnumClipboardFormats(UINT fmt)
{
    WORD i;
    if (!opened_by_caller())
        return 0;
    if (!fmt)
        return clip_n ? clip_fmts[0].fmt : 0;
    for (i = 0; i + 1 < clip_n; i++)
        if (clip_fmts[i].fmt == fmt)
            return clip_fmts[i + 1].fmt;
    return 0;
}

/** @brief USER.193. */
BOOL WINAPI IsClipboardFormatAvailable(UINT fmt)
{
    return find_fmt(fmt) != NULL;
}

/**
 * @brief USER.402. @return the first of the list that is there, 0 for an empty
 *        clipboard, -1 for none of them
 */
int WINAPI GetPriorityClipboardFormat(UINT FAR *list, int n)
{
    int i;
    if (!clip_n)
        return 0;
    for (i = 0; i < n; i++)
        if (find_fmt(list[i]))
            return list[i];
    return -1;
}

/** @brief USER.140. */
HWND WINAPI GetClipboardOwner(void)
{
    return hwndClipOwner;
}

/** @brief USER.248. */
HWND WINAPI GetOpenClipboardWindow(void)
{
    return clip_is_open ? hwndClipOpen : 0;
}

/** @brief USER.145. */
UINT WINAPI RegisterClipboardFormat(LPCSTR name)
{
    return AddAtom(name);
}

/** @brief USER.146. A bad buffer: 0 (3.1, US27) */
int WINAPI GetClipboardFormatName(UINT fmt, LPSTR buf, int n)
{
    if (fmt < FIRST_ATOM || GP_BADP(buf))
        return 0;
    return GetAtomName((ATOM)fmt, buf, n);
}

/* ---- the viewers ---- */

/** @brief USER.147. The new viewer is told at once (3.1, US61). */
HWND WINAPI SetClipboardViewer(HWND h)
{
    HWND old = hwndClipViewer;
    hwndClipViewer = h;
    send_message(h, WM_DRAWCLIPBOARD, hwndClipOwner, 0);
    return old;
}

/** @brief USER.148. */
HWND WINAPI GetClipboardViewer(void)
{
    return hwndClipViewer;
}

/** @brief USER.149. The first one leaves: TRUE, nobody told (3.1, US61); another: the
 *         first is told. @return FALSE without a viewer to tell (observed: US50) */
BOOL WINAPI ChangeClipboardChain(HWND remove, HWND next)
{
    HWND first = hwndClipViewer;
    if (first && remove == first) {
        hwndClipViewer = next;
        return TRUE;
    }
    return (BOOL)send_message(first, WM_CHANGECBCHAIN, remove, MAKELONG(next, 0));
}

/** @brief The owner goes: it renders what it promised (WM_RENDERALLFORMATS). What is
 *         still only promised can no longer be rendered, nor a text format made from one
 *         of those (3.1, US61: no format left). */
static void owner_gone(void)
{
    WORD i;
    for (i = 0; i < clip_n && clip_fmts[i].h; i++)
        ;
    if (i < clip_n) {
        clip_render_all = TRUE;
        send_message(hwndClipOwner, WM_RENDERALLFORMATS, 0, 0);
        clip_render_all = FALSE;
    }
    drop_fmts(0);
    if (!has_own(CF_TEXT) && !has_own(CF_OEMTEXT))
        drop_fmts(CLIP_SYNTH);
    hwndClipOwner = 0;
}

/** @brief A window goes away (destroy_window): the owner stops owning; an opener's
 *         clipboard closes; a viewer at the head of the chain leaves it (UNVERIFIED: 3.1
 *         leaves the chain to the application). */
void clip_window_destroyed(HWND h)
{
    if (h == hwndClipOwner)
        owner_gone();
    if (clip_is_open && h == hwndClipOpen)
        not_open();
    if (h == hwndClipViewer)
        hwndClipViewer = 0;
}

/* ---- Print Screen ---- */

/** @brief Copies the screen, or a window with its frame and caption (GetWindowRect's
 *         size), into a bitmap. @param h the window, 0 for the screen @return 0 without
 *         memory */
static HBITMAP grab(HWND h)
{
    int cx = sysmet[SM_CXSCREEN], cy = sysmet[SM_CYSCREEN];
    HDC hdc = h ? GetWindowDC(h) : GetDC(0), mem;
    HBITMAP hb, ob;
    RECT r;
    if (!hdc)
        return 0;
    if (h) {
        GetWindowRect(h, &r);
        cx = r.right - r.left;
        cy = r.bottom - r.top;
    }
    hb = cx > 0 && cy > 0 ? CreateCompatibleBitmap(hdc, cx, cy) : 0;
    mem = hb ? CreateCompatibleDC(hdc) : 0;
    if (mem) {
        ob = SelectObject(mem, hb);
        BitBlt(mem, 0, 0, cx, cy, hdc, 0, 0, SRCCOPY);
        SelectObject(mem, ob);
        DeleteDC(mem);
    } else if (hb) {
        DeleteObject(hb);
        hb = 0;
    }
    ReleaseDC(h, hdc);
    return hb;
}

/**
 * @brief Print Screen (VK_SNAPSHOT, at task time as the key is taken): puts a copy of the
 *        screen on the clipboard as CF_BITMAP, in place of what was there.
 *
 * Windows 3.1, boot-test case kbdsnap: 640 x 480, KB2's 400 x 300 window. Nothing happens
 * while the clipboard is open. UNVERIFIED: the clipboard's owner afterwards (none here).
 * @param window TRUE for the active window alone
 */
void clip_snapshot(BOOL window)
{
    HWND h = window ? top_level(hwndActive) : 0;
    HBITMAP hb;
    if (clip_is_open || (window && !h) || (hb = grab(h)) == 0)
        return;
    OpenClipboard(0);
    EmptyClipboard();
    SetClipboardData(CF_BITMAP, hb);
    CloseClipboard();
}
