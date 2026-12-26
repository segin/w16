/*
 * clip.c - the clipboard: OpenClipboard, CloseClipboard, EmptyClipboard,
 * SetClipboardData, GetClipboardData, the format enumeration, registered
 * formats and the viewer chain.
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

typedef struct {
    UINT   fmt;
    HANDLE h;                   /* 0: promised (delayed rendering) */
} CLIPFMT;

static CLIPFMT __near *clip_fmts;      /* LocalAlloc'd, clip_n used */
static WORD clip_n, clip_cap;
static HWND hwndClipOpen, hwndClipOwner, hwndClipViewer;
static HQUEUE hqClipOpen;
static BOOL clip_is_open, clip_changed;
static UINT clip_rendering;     /* the format WM_RENDERFORMAT asks for */
static BOOL clip_render_all;    /* in WM_RENDERALLFORMATS */

/* a format CloseClipboard added, made from the other text format when
   asked for (3.1 marks it so: SetClipboardData refuses this handle, US54) */
#define CLIP_SYNTH ((HANDLE)0xFFFF)

static CLIPFMT *find_fmt(UINT fmt)
{
    WORD i;
    for (i = 0; i < clip_n; i++)
        if (clip_fmts[i].fmt == fmt)
            return &clip_fmts[i];
    return NULL;
}

static BOOL opened_by_caller(void)
{
    return clip_is_open && hqClipOpen == cur_hq();
}

static void free_data(UINT fmt, HANDLE h)
{
    if (!h || h == CLIP_SYNTH)
        return;
    switch (fmt) {
    case CF_BITMAP:
    case CF_DSPBITMAP:
    case CF_PALETTE:
        DeleteObject(h);
        break;
    case CF_METAFILEPICT:
    case CF_DSPMETAFILEPICT: {
        METAFILEPICT FAR *mp = (METAFILEPICT FAR *)GlobalLock(h);
        if (mp) {
            if (mp->hMF)
                DeleteMetaFile(mp->hMF);
            GlobalUnlock(h);
        }
        GlobalFree(h);
        break;
    }
    case CF_OWNERDISPLAY:
        break;
    default:
        /* (the private and the GDI object ranges too: 3.1 frees them as
           memory whatever the SDK says, US61) */
        GlobalFree(h);
        break;
    }
}

BOOL WINAPI OpenClipboard(HWND h)
{
    /* again by the window that has it open: TRUE, nothing changed (3.1,
       US54); by any other, or by none (NULL), FALSE */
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

static CLIPFMT *add_fmt(UINT fmt);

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
    clip_is_open = FALSE;
    clip_changed = FALSE;
    hwndClipOpen = 0;
    hqClipOpen = 0;
    if (changed && hwndClipViewer && valid_wnd(hwndClipViewer))
        send_message(hwndClipViewer, WM_DRAWCLIPBOARD, 0, 0);
    return TRUE;
}

BOOL WINAPI EmptyClipboard(void)
{
    WORD i;
    if (!opened_by_caller())
        return FALSE;
    if (hwndClipOwner && valid_wnd(hwndClipOwner))
        send_message(hwndClipOwner, WM_DESTROYCLIPBOARD, 0, 0);
    for (i = 0; i < clip_n; i++)
        free_data(clip_fmts[i].fmt, clip_fmts[i].h);
    clip_n = 0;
    hwndClipOwner = hwndClipOpen;
    clip_changed = TRUE;
    return TRUE;
}

/* a new entry for fmt, its handle CLIP_SYNTH; NULL without memory */
static CLIPFMT *add_fmt(UINT fmt)
{
    CLIPFMT *f;
    if (clip_n == clip_cap) {
        WORD cap = clip_cap ? clip_cap * 2 : 8;
        CLIPFMT __near *n = clip_fmts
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

HANDLE WINAPI SetClipboardData(UINT fmt, HANDLE h)
{
    CLIPFMT *f;
    /* the caller has it open, or the owner renders promised data */
    if (!opened_by_caller() && !clip_rendering && !clip_render_all)
        return 0;
    if (!fmt || h == CLIP_SYNTH)
        return 0;
    f = find_fmt(fmt);
    if (f) {
        if (f->h && f->h != h)
            free_data(fmt, f->h);
    } else if ((f = add_fmt(fmt)) == NULL)
        return 0;
    f->h = h;
    /* every global handle becomes USER's (GD9 on 3.1: CF_TEXT given in a
       block of the program's own, and in a shared one, is USER's after;
       w16 did it for METAFILEPICT only, and a program's text went with
       it: USER audit, H10). Not the GDI objects' formats */
    if (h && fmt != CF_BITMAP && fmt != CF_PALETTE && fmt != CF_DSPBITMAP &&
        fmt != CF_METAFILEPICT && fmt != CF_DSPMETAFILEPICT)
        K_FARSETOWNER(h, hModUser);
    if (h && (fmt == CF_METAFILEPICT || fmt == CF_DSPMETAFILEPICT)) {
        /* GD9 on 3.1: the METAFILEPICT and its metafile become USER's (so
           they outlive the program; EmptyClipboard frees both) */
        METAFILEPICT FAR *mp = (METAFILEPICT FAR *)GlobalLock(h);
        K_FARSETOWNER(h, hModUser);
        if (mp) {
            if (mp->hMF)
                K_FARSETOWNER(mp->hMF, hModUser);
            GlobalUnlock(h);
        }
    }
    if (clip_is_open)
        clip_changed = TRUE;
    return h;
}

/* CF_TEXT made from CF_OEMTEXT, or CF_OEMTEXT from CF_TEXT, kept in the
   format's entry (USER's block); 0 when the other cannot be had */
static HANDLE synth_text(UINT fmt)
{
    HANDLE src = GetClipboardData(fmt == CF_TEXT ? CF_OEMTEXT : CF_TEXT);
    HGLOBAL g;
    LPSTR s, d;
    DWORD n;
    CLIPFMT *f;
    if (!src || src == CLIP_SYNTH || (n = GlobalSize(src)) == 0)
        return 0;
    if (n > 0xFFFFL)
        n = 0xFFFFL;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n);
    if (!g)
        return 0;
    s = (LPSTR)GlobalLock(src);
    d = (LPSTR)GlobalLock(g);
    if (!s || !d) {
        if (s)
            GlobalUnlock(src);
        GlobalFree(g);
        return 0;
    }
    if (fmt == CF_TEXT)
        KB_OEMTOANSIBUFF(s, d, (UINT)n);
    else
        KB_ANSITOOEMBUFF(s, d, (UINT)n);
    GlobalUnlock(g);
    GlobalUnlock(src);
    K_FARSETOWNER(g, hModUser);
    f = find_fmt(fmt);
    if (!f) {
        GlobalFree(g);
        return 0;
    }
    f->h = g;
    return g;
}

HANDLE WINAPI GetClipboardData(UINT fmt)
{
    CLIPFMT *f;
    if (!opened_by_caller())
        return 0;
    f = find_fmt(fmt);
    if (!f)
        return 0;
    if (f->h == CLIP_SYNTH)
        return synth_text(fmt);
    if (!f->h && hwndClipOwner && valid_wnd(hwndClipOwner)) {
        UINT was = clip_rendering;
        clip_rendering = fmt;
        send_message(hwndClipOwner, WM_RENDERFORMAT, fmt, 0);
        clip_rendering = was;
        f = find_fmt(fmt);
        if (!f)
            return 0;
    }
    return f->h;
}

int WINAPI CountClipboardFormats(void)
{
    return clip_n;
}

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

BOOL WINAPI IsClipboardFormatAvailable(UINT fmt)
{
    return find_fmt(fmt) != NULL;
}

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

HWND WINAPI GetClipboardOwner(void)
{
    return hwndClipOwner;
}

HWND WINAPI GetOpenClipboardWindow(void)
{
    return clip_is_open ? hwndClipOpen : 0;
}

UINT WINAPI RegisterClipboardFormat(LPCSTR name)
{
    return AddAtom(name);
}

int WINAPI GetClipboardFormatName(UINT fmt, LPSTR buf, int n)
{
    if (fmt < 0xC000 || GP_BADP(buf))   /* a bad buffer: 0 (3.1, US27) */
        return 0;
    return GetAtomName((ATOM)fmt, buf, n);
}

HWND WINAPI SetClipboardViewer(HWND h)
{
    HWND old = hwndClipViewer;
    hwndClipViewer = h;
    /* the new viewer is told at once (3.1, US61) */
    if (h && valid_wnd(h))
        send_message(h, WM_DRAWCLIPBOARD, hwndClipOwner, 0);
    return old;
}

HWND WINAPI GetClipboardViewer(void)
{
    return hwndClipViewer;
}

BOOL WINAPI ChangeClipboardChain(HWND remove, HWND next)
{
    HWND first = hwndClipViewer;
    if (!first)
        return FALSE;
    if (remove == first) {              /* (3.1, US61: TRUE, nobody told) */
        hwndClipViewer = next;
        return TRUE;
    }
    if (first && first != remove && valid_wnd(first))
        return (BOOL)send_message(first, WM_CHANGECBCHAIN, remove, MAKELONG(next, 0));
    return FALSE;                       /* observed (US50): no viewer told, FALSE */
}

/* destroy_window: a window going away. The owner renders what it promised
   (WM_RENDERALLFORMATS) and stops owning; an opener's clipboard closes;
   a viewer at the head of the chain leaves it (UNVERIFIED: 3.1 leaves
   the chain to the application) */
void clip_window_destroyed(HWND h)
{
    if (h == hwndClipOwner) {
        WORD i;
        BOOL promised = FALSE;
        for (i = 0; i < clip_n; i++)
            if (!clip_fmts[i].h)
                promised = TRUE;
        if (promised) {
            clip_render_all = TRUE;
            send_message(h, WM_RENDERALLFORMATS, 0, 0);
            clip_render_all = FALSE;
        }
        /* what is still only promised can no longer be rendered */
        for (i = 0; i < clip_n; )
            if (!clip_fmts[i].h)
                clip_fmts[i] = clip_fmts[--clip_n];
            else
                i++;
        /* nor a text format made from one of those (3.1, US61: no format
           left) */
        if (!(find_fmt(CF_TEXT) && find_fmt(CF_TEXT)->h != CLIP_SYNTH) &&
            !(find_fmt(CF_OEMTEXT) && find_fmt(CF_OEMTEXT)->h != CLIP_SYNTH))
            for (i = 0; i < clip_n; )
                if (clip_fmts[i].h == CLIP_SYNTH)
                    clip_fmts[i] = clip_fmts[--clip_n];
                else
                    i++;
        hwndClipOwner = 0;
    }
    if (clip_is_open && h == hwndClipOpen) {
        clip_is_open = FALSE;
        hwndClipOpen = 0;
        hqClipOpen = 0;
    }
    if (h == hwndClipViewer)
        hwndClipViewer = 0;
}

/* Print Screen (VK_SNAPSHOT, at task time as the key is taken): a copy of
   the whole screen, or with window TRUE of the active window (frame and
   caption: GetWindowRect's size), put on the clipboard as CF_BITMAP in
   place of what was there (Windows 3.1, boot-test case kbdsnap: 640 x 480,
   KB2's 400 x 300 window). Nothing happens while the clipboard is open.
   UNVERIFIED: the clipboard's owner afterwards (none here). */
void clip_snapshot(BOOL window)
{
    HWND h = 0;
    HDC hdc, mem;
    HBITMAP hb, ob;
    RECT r;
    int cx, cy;
    if (clip_is_open)
        return;
    if (window) {
        if (!hwndActive || !valid_wnd(hwndActive))
            return;
        h = top_level(hwndActive);
        GetWindowRect(h, &r);
        cx = r.right - r.left;
        cy = r.bottom - r.top;
        hdc = GetWindowDC(h);
    } else {
        cx = sysmet[SM_CXSCREEN];
        cy = sysmet[SM_CYSCREEN];
        hdc = GetDC(0);
    }
    if (!hdc)
        return;
    hb = cx > 0 && cy > 0 ? CreateCompatibleBitmap(hdc, cx, cy) : 0;
    mem = hb ? CreateCompatibleDC(hdc) : 0;
    if (mem) {
        ob = SelectObject(mem, hb);
        BitBlt(mem, 0, 0, cx, cy, hdc, 0, 0, SRCCOPY);
        SelectObject(mem, ob);
        DeleteDC(mem);
    }
    ReleaseDC(h, hdc);
    if (!mem) {
        if (hb)
            DeleteObject(hb);
        return;
    }
    if (!OpenClipboard(0)) {
        DeleteObject(hb);
        return;
    }
    EmptyClipboard();
    SetClipboardData(CF_BITMAP, hb);
    CloseClipboard();
}
