/**
 * @file drag.c
 * @brief The sender's side of drag and drop: DragObject (USER.464) and
 *        DragDetect (USER.465), and DefWindowProc's answers for the receiver.
 *
 * Schulman (Undocumented Windows ch. 6, 7) names the calls, the messages
 * and the DRAGINFO block; what they do was observed on Windows 3.1 with
 * probe US9 (tests/apps/us9.c: a drag played back over windows that
 * refuse, accept, and accept files):
 *
 * - DragObject(hwndScope, hwndFrom, wFlags, hOfstruct, list, hCursor)
 *   takes the capture for hwndFrom and shows hCursor. At every mouse move
 *   the window under the pointer gets WM_QUERYDROPOBJECT (22Bh), wParam 1
 *   over its non-client area, lParam a DRAGINFO block in USER's memory
 *   (18 bytes: source, target, wFlags, list, hOfstruct, x, y in the
 *   target's client coordinates, a DWORD 0); then the source gets
 *   WM_DRAGLOOP (22Dh), wParam whether the window accepted (non-zero
 *   answer), the block with target 0 and the screen point when it did
 *   not. A window newly accepting gets WM_DRAGSELECT (22Eh) wParam 1, the
 *   one it replaces WM_DRAGSELECT 0 with a copy of its last block (the
 *   second 18 bytes); the same window again gets WM_DRAGMOVE (22Fh) 0.
 *   The cursor is hCursor over an accepting window, else the no-drop one.
 * - On the button's release the capture goes, the arrow comes back, and
 *   an accepting window gets WM_DROPOBJECT (22Ah), wParam the source:
 *   its answer is DragObject's result; with no accepting window there is
 *   no message and the result is 0.
 * - DefWindowProc answers WM_QUERYDROPOBJECT 1 and WM_DROPOBJECT "FILE"
 *   (454C4946h) for a window with WS_EX_ACCEPTFILES, 0 otherwise; the
 *   others 0. WM_DROPFILES is not USER's: the source posts it (File
 *   Manager, on "FILE"; ARCHITECTURE.md 13.3 for the block).
 *
 * UNVERIFIED: the walk from the window under the pointer up through its
 * parents when a child refuses (here: the deepest first, as a program's
 * edit control lies over the window that accepts files), wFlags without
 * 8000h keeping the drag in the source's task (Schulman), Esc. The
 * no-drop cursor is w16's own drawing.
 */
#include "user.h"

#define WM_DROPOBJECT      0x022A
#define WM_QUERYDROPOBJECT 0x022B
#define WM_DRAGLOOP        0x022D
#define WM_DRAGSELECT      0x022E
#define WM_DRAGMOVE        0x022F
/** WM_DROPOBJECT's answer of a window that takes files: "FILE". */
#define DRAG_FILE          0x454C4946L
/** DragObject's flag: windows of other tasks can be dropped on. */
#define DRAG_ANYTASK       0x8000

/** The no-drop cursor's size and middle. */
#define CUR_SIZE   32
#define CUR_MIDDLE 15
#define CUR_BYTES  (CUR_SIZE / 8 * CUR_SIZE)

/** The block the messages' lParam points to. */
typedef struct DRAGINFO {
    WORD hwndSource, hwndSink, wFlags, list, hOfstruct;
    int x, y;
    DWORD unknown;
} DRAGINFO;

/** A drag. */
typedef struct {
    HWND scope, from;           /* the windows it may go to; its source */
    WORD flags;
    HCURSOR hcur;
    HWND sink;                  /* the window accepting now, or 0 */
    DRAGINFO __far *info;       /* the block; the next one is the last that
                                   was accepted */
} DRAG;

/** The head of a cursor or icon in memory; its AND mask and image follow. */
typedef struct {
    int hotx, hoty, cx, cy, wbytes;
    BYTE planes, bpp;
} CURSORHEAD;

extern int menu_mode;           /* input.c */

static HGLOBAL hInfo;           /* two DRAGINFOs, kept for every drag */
static HCURSOR hcurNoDrop;

/* ---- cursors ---- */

/**
 * @brief The no-drop cursor: a ring with a bar across, black with a white
 *        edge (w16's own drawing). Made once.
 */
static HCURSOR no_drop(void)
{
    static BYTE __far andb[CUR_BYTES], __far xorb[CUR_BYTES];
    int x, y, dx, dy, d, bar, at;
    BOOL black, white;
    BYTE m;
    if (hcurNoDrop)
        return hcurNoDrop;
    for (y = 0; y < CUR_SIZE; y++)
        for (x = 0; x < CUR_SIZE; x++) {
            dx = x - CUR_MIDDLE;
            dy = y - CUR_MIDDLE;
            d = dx * dx + dy * dy;
            bar = iabs(dx - dy);        /* from top left to bottom right */
            black = d < 8 * 8 ? bar <= 2 : d <= 11 * 11;
            white = !black && (d < 8 * 8 ? bar <= 3 || d >= 7 * 7 : d <= 12 * 12);
            at = (y * CUR_SIZE + x) / 8;
            m = (BYTE)(0x80 >> (x & 7));
            if (!black && !white)
                andb[at] |= m;
            if (white)
                xorb[at] |= m;
        }
    hcurNoDrop = CreateCursor(hInstUser, CUR_MIDDLE, CUR_MIDDLE, CUR_SIZE, CUR_SIZE, andb, xorb);
    return hcurNoDrop;
}

/**
 * @brief Makes a cursor of a colour icon: its mask, and its image white where
 *        the colour is light, more than half the full intensity on average,
 *        black elsewhere.
 * @param p the icon
 * @return the cursor, 0 on failure
 */
static HCURSOR light_cursor(const CURSORHEAD __far *p)
{
    const BYTE __far *mask = (const BYTE __far *)(p + 1);
    int cx = p->cx, cy = p->cy, i, j;
    WORD masksize = p->wbytes * cy;
    DWORD size = (DWORD)(((cx * p->bpp + 15) / 16) * 2) * cy * p->planes;
    HBITMAP bm = CreateCompatibleBitmap(hdcScreen, cx, cy), old;
    HDC dc = CreateCompatibleDC(hdcScreen);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, masksize);
    BYTE __far *image = g ? (BYTE __far *)GlobalLock(g) : 0;
    BYTE __far *row = image;
    HCURSOR c = 0;
    COLORREF k;
    if (bm && dc && image) {
        SetBitmapBits(bm, size, mask + masksize);
        old = SelectObject(dc, bm);
        for (j = 0; j < cy; j++, row += p->wbytes)
            for (i = 0; i < cx; i++) {
                k = GetPixel(dc, i, j);
                if (GetRValue(k) + GetGValue(k) + GetBValue(k) > 3 * 128)
                    row[i / 8] |= (BYTE)(0x80 >> (i & 7));
            }
        SelectObject(dc, old);
        c = CreateCursor(hInstUser, cx / 2, cy / 2, cx, cy, mask, image);
    }
    if (image)
        GlobalUnlock(g);
    if (g)
        GlobalFree(g);
    if (dc)
        DeleteDC(dc);
    if (bm)
        DeleteObject(bm);
    return c;
}

/**
 * @brief The cursor for dragging an icon or cursor (track.c's too).
 *
 * An icon given as the drag's cursor becomes a black and white cursor
 * (Schulman ch. 6: 3.1 converts it, ColorToMonoIcon; Program Manager drags its
 * items with their icons so): white for yellow, cyan, light grey, white, black
 * elsewhere - UNVERIFIED beyond the Read Me item's pen.
 * @param h the icon or cursor
 * @return a new cursor, the caller's to free; h itself if it is black and
 *         white, or on failure
 */
HCURSOR mono_cursor(HCURSOR h)
{
    const CURSORHEAD __far *p = h ? (const CURSORHEAD __far *)GlobalLock(h) : 0;
    HCURSOR c = 0;
    if (!p)
        return h;
    if (p->planes * p->bpp > 1)
        c = light_cursor(p);
    GlobalUnlock(h);
    return c ? c : h;
}

/* ---- DragObject ---- */

/** @brief Whether a window may be asked: in the drag's scope, and of the
 *         source's task unless the drag's flags allow others. */
static BOOL in_scope(const DRAG *d, HWND w)
{
    return (d->scope == hwndDesktop || d->scope == w || IsChild(d->scope, w)) &&
           ((d->flags & DRAG_ANYTASK) || GetWindowTask(w) == GetWindowTask(d->from));
}

/**
 * @brief Asks the windows at a point, from the deepest up through its
 *        parents.
 * @param d  the drag; its block is filled for the window that accepts
 * @param pt the point, on the screen
 * @return the first that accepts, or 0
 */
static HWND query(DRAG *d, POINT pt)
{
    HWND w = WindowFromPoint(pt);
    PWND pw;
    POINT c;
    while (w && w != hwndDesktop && (pw = valid_wnd(w)) != 0) {
        if (in_scope(d, w)) {
            c = pt;
            ScreenToClient(w, &c);
            d->info->hwndSink = (WORD)w;
            d->info->x = c.x;
            d->info->y = c.y;
            if (send_message(w, WM_QUERYDROPOBJECT, !PtInRect(&pw->rcClient, pt), (LPARAM)d->info) &&
                valid_wnd(w))
                return w;
            /* WM_QUERYDROPOBJECT may have destroyed it (USER audit, sweep) */
            if ((pw = valid_wnd(w)) == 0)
                break;
        }
        if (!(pw->style & WS_CHILD))
            break;
        w = pw->hwndParent;
    }
    return 0;
}

/**
 * @brief One step: the window at a point asked, the source told, the windows
 *        told of the change (see the top).
 * @param d  the drag; its sink becomes the window that accepts
 * @param pt the point, on the screen
 */
static void step(DRAG *d, POINT pt)
{
    DRAGINFO __far *info = d->info, __far *last = info + 1;
    HWND w = query(d, pt), was = d->sink;
    if (!w) {
        info->hwndSink = 0;
        info->x = pt.x;
        info->y = pt.y;
    }
    SetCursor(w ? d->hcur : no_drop());         /* before WM_DRAGLOOP (US9) */
    send_message(d->from, WM_DRAGLOOP, w != 0, (LPARAM)info);
    if (w && w == was)
        send_message(w, WM_DRAGMOVE, 0, (LPARAM)info);
    if (w != was) {
        if (was && valid_wnd(was))
            send_message(was, WM_DRAGSELECT, 0, (LPARAM)last);
        if (w)
            send_message(w, WM_DRAGSELECT, 1, (LPARAM)info);
    }
    if (w) {
        *last = *info;
        last->unknown = 0;
    }
    d->sink = w;
}

/**
 * @brief Follows the mouse until the button comes up, or the drag is given
 *        up; its sink is then the window to drop on, or 0.
 */
static void drag_loop(DRAG *d)
{
    POINT last;
    MSG msg;
    GetCursorPos(&last);
    for (;;) {
        if (!GetMessage(&msg, 0, 0, 0)) {
            PostQuitMessage(msg.wParam);
            return;
        }
        /* the capture taken away (Alt+Tab, another program): no drop, the
           drag over (the button's release went elsewhere and it never
           ended: USER audit, H25) */
        if (GetCapture() != d->from || (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)) {
            d->sink = 0;
            return;
        }
        if (msg.message == WM_LBUTTONUP) {
            step(d, msg.pt);
            return;
        }
        /* a move to where the pointer already was is no step (3.1: no
           query at the press point); the release is one, at its point */
        if (msg.message == WM_MOUSEMOVE) {
            if (msg.pt.x != last.x || msg.pt.y != last.y)
                step(d, msg.pt);
            last = msg.pt;
        } else if (msg.message < WM_MOUSEFIRST || msg.message > WM_MOUSELAST) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
}

/**
 * @brief USER.464, DragObject (see the top).
 * @param scope     the window it may go to, with its children; the desktop, 0
 *                  or a bad one: any
 * @param from      the source
 * @param flags     what is dragged; DRAG_ANYTASK
 * @param hOfstruct the source's, passed on
 * @param list      the source's, passed on
 * @param hcur      the cursor, or an icon
 * @return the accepting window's answer to WM_DROPOBJECT; 0 without one
 */
DWORD WINAPI U_DRAGOBJECT(HWND scope, HWND from, WORD flags, WORD hOfstruct, WORD list, HCURSOR hcur)
{
    DRAG d;
    DWORD r = 0;
    if (!valid_wnd(from))
        return 0;
    if (!hInfo)
        hInfo = GlobalAlloc(GMEM_FIXED | GMEM_SHARE, 2 * sizeof(DRAGINFO));
    if (!hInfo)
        return 0;
    d.scope = scope && valid_wnd(scope) ? scope : hwndDesktop;
    d.from = from;
    d.flags = flags;
    d.sink = 0;
    d.info = (DRAGINFO __far *)GlobalLock(hInfo);
    fmemset(d.info, 0, 2 * sizeof(DRAGINFO));
    d.info->hwndSource = (WORD)from;
    d.info->wFlags = flags;
    d.info->list = list;
    d.info->hOfstruct = hOfstruct;
    SetCapture(from);
    menu_mode++;                /* the cursor is the drag's (as in a menu) */
    d.hcur = mono_cursor(hcur);
    SetCursor(d.hcur);
    drag_loop(&d);
    menu_mode--;
    if (GetCapture() == from)
        ReleaseCapture();
    SetCursor(load_icon_cursor(0, IDC_ARROW, TRUE));
    if (d.sink && valid_wnd(d.sink)) {
        d.info[0] = d.info[1];
        r = send_message(d.sink, WM_DROPOBJECT, (WPARAM)from, (LPARAM)d.info);
    }
    GlobalUnlock(hInfo);
    if (d.hcur != hcur)
        GlobalFree(d.hcur);
    return r;
}

/* ---- DragDetect ---- */

/**
 * @brief USER.465, DragDetect: waits until the pointer leaves a square around
 *        a point, or the left button comes up.
 *
 * Schulman ch. 6: the square is the point inflated by twice the border's
 * width; US9 on 3.1: a point outside it from the start gave TRUE at the first
 * move. The capture is the window's meanwhile.
 * @param h  the window
 * @param lp the point, on the screen
 * @return TRUE if the pointer left it with the button down
 */
BOOL WINAPI U_DRAGDETECT(HWND h, POINT __far *lp)
{
    BOOL left = FALSE;
    RECT r;
    MSG msg;
    if (!valid_wnd(h) || !lp)
        return FALSE;
    SetRect(&r, lp->x, lp->y, lp->x, lp->y);
    InflateRect(&r, 2 * sysmet[SM_CXBORDER], 2 * sysmet[SM_CYBORDER]);
    SetCapture(h);
    for (;;) {
        if (PeekMessage(&msg, 0, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {
            left = msg.message == WM_MOUSEMOVE && !PtInRect(&r, msg.pt);
            if (left || msg.message == WM_LBUTTONUP)
                break;
            continue;
        }
        /* (anything else queued: dispatched, keys dropped; a timer's
           message made WaitMessage come straight back, a busy loop; the
           capture lost or the window gone: no drag. USER audit, H25) */
        if (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                PostQuitMessage(msg.wParam);
                break;
            }
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
                break;
            if (msg.message < WM_KEYFIRST || msg.message > WM_KEYLAST)
                DispatchMessage(&msg);
            continue;
        }
        if (!valid_wnd(h) || GetCapture() != h)
            break;
        WaitMessage();
    }
    if (GetCapture() == h)
        ReleaseCapture();
    return left;
}

/* ---- the receiver ---- */

/**
 * @brief DefWindowProc's answers to the drag messages.
 * @param w   the window
 * @param msg the message
 * @return 0 for a window without WS_EX_ACCEPTFILES
 */
LRESULT def_drag(PWND w, UINT msg)
{
    if (!(w->exstyle & WS_EX_ACCEPTFILES))
        return 0;
    return msg == WM_QUERYDROPOBJECT ? 1 : msg == WM_DROPOBJECT ? DRAG_FILE : 0;
}
