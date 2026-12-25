/**
 * @file draglist.c
 * @brief COMMCTRL.DLL: drag lists: a list box whose lines can be dragged
 * (MakeDragList, 13), the line under a point (LBItemFromPt, 14), the mark
 * between two lines (DrawInsert, 15).
 *
 * The list's parent gets the registered message "commctrl_DragListMsg" with
 * the list's ID and a DRAGLISTINFO: the notification, the list, the
 * pointer's place on the screen. Observed on WfW 3.11's (tests/apps/ccq.c,
 * obs CC5, CC6): 48Ah begins with the button down on a line, TRUE lets it
 * go on; 48Bh again and again (with the pointer still too), its answer says
 * which cursor; 48Ch the button up; 48Dh Escape or the right button.
 */
#include "cc.h"

#define DL_BEGINDRAG        0x048A
#define DL_DRAGGING         0x048B
#define DL_DROPPED          0x048C
#define DL_CANCELDRAG       0x048D
#define DL_STOPCURSOR       1           /* DL_DRAGGING's answers */
#define DL_COPYCURSOR       2
#define DL_MOVECURSOR       3

#define DL_TIMER            0x7716
#define DL_TICK             50          /* ms */
#define PROP_OLD            "w16_draglist"
#define PROP_OLD2           "w16_draglist2"

/** @brief What the parent gets. */
typedef struct {
    UINT code;
    HWND hwnd;
    POINT at;
} DRAGLISTINFO;

static HCURSOR stop_cursor(void);

static UINT message;
static HWND dragging;                   /* the list a line is dragged from */

static WNDPROC old_proc(HWND w)
{
    return (WNDPROC)MAKELONG(GetProp(w, PROP_OLD), GetProp(w, PROP_OLD2));
}

static LRESULT tell(HWND w, UINT code, LPARAM lp)
{
    DRAGLISTINFO d;
    d.code = code;
    d.hwnd = w;
    d.at.x = (int)LOWORD(lp);
    d.at.y = (int)HIWORD(lp);
    ClientToScreen(w, &d.at);
    return SendMessage(GetParent(w), message, GetDlgCtrlID(w), (LPARAM)(LPVOID)&d);
}

static void drag_on(HWND w, LPARAM lp)
{
    switch (LOWORD(tell(w, DL_DRAGGING, lp))) {
    case DL_STOPCURSOR:
        SetCursor(stop_cursor());
        break;
    case DL_COPYCURSOR:
        SetCursor(LoadCursor(cc_inst, MAKEINTRESOURCE(IDC_DLCOPY)));
        break;
    case DL_MOVECURSOR:
        SetCursor(LoadCursor(cc_inst, MAKEINTRESOURCE(IDC_DLMOVE)));
        break;
    }
}

static void drag_end(HWND w, UINT code, LPARAM lp)
{
    dragging = NULL;
    KillTimer(w, DL_TIMER);
    ReleaseCapture();
    tell(w, code, lp);
    SetCursor(LoadCursor(NULL, IDC_ARROW));
}

/** @brief A drag list's window procedure, before the list box's. */
LRESULT CCAPI DragListProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    WNDPROC old = old_proc(w);
    LRESULT r;
    POINT p;
    switch (m) {
    case WM_DESTROY:
        if (dragging == w)
            drag_end(w, DL_CANCELDRAG, 0);
        RemoveProp(w, PROP_OLD);
        RemoveProp(w, PROP_OLD2);
        SetWindowLong(w, GWL_WNDPROC, (LONG)old);
        break;
    case WM_LBUTTONDOWN:
        if (dragging == w)
            return 0;
        /* the list box selects the line first; it lets go of the mouse by
           the button up it is given at once */
        r = CallWindowProc((FARPROC)old, w, m, wp, lp);
        CallWindowProc((FARPROC)old, w, WM_LBUTTONUP, wp, lp);
        p.x = (int)LOWORD(lp);
        p.y = (int)HIWORD(lp);
        ClientToScreen(w, &p);
        if (LBItemFromPt(w, p, FALSE) >= 0 && tell(w, DL_BEGINDRAG, lp)) {
            dragging = w;
            SetCapture(w);
            SetTimer(w, DL_TIMER, DL_TICK, NULL);
        }
        return r;
    case WM_MOUSEMOVE:
        if (dragging == w) {
            drag_on(w, lp);
            return 0;
        }
        break;
    case WM_TIMER:
        if (wp == DL_TIMER) {
            if (dragging == w) {
                GetCursorPos(&p);
                ScreenToClient(w, &p);
                drag_on(w, MAKELPARAM(p.x, p.y));
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (dragging == w) {
            drag_end(w, DL_DROPPED, lp);
            return 0;
        }
        break;
    case WM_RBUTTONDOWN:
        if (dragging == w) {
            drag_end(w, DL_CANCELDRAG, lp);
            return 0;
        }
        break;
    case WM_CANCELMODE:
        if (dragging == w)
            drag_end(w, DL_CANCELDRAG, 0);
        break;
    case WM_KEYDOWN:
        if (dragging == w) {
            if (wp == VK_ESCAPE) {
                GetCursorPos(&p);
                ScreenToClient(w, &p);
                drag_end(w, DL_CANCELDRAG, MAKELPARAM(p.x, p.y));
            }
            return 0;
        }
        break;
    }
    return CallWindowProc((FARPROC)old, w, m, wp, lp);
}

/** @brief MakeDragList (13). @return whether it is one now */
BOOL CCAPI MakeDragList(HWND lb)
{
    LONG old;
    if (!IsWindow(lb))
        return FALSE;
    if (!message)
        message = RegisterWindowMessage("commctrl_DragListMsg");
    if (GetProp(lb, PROP_OLD2))
        return TRUE;
    old = GetWindowLong(lb, GWL_WNDPROC);
    if (!SetProp(lb, PROP_OLD, (HANDLE)LOWORD(old)) || !SetProp(lb, PROP_OLD2, (HANDLE)HIWORD(old)))
        return FALSE;
    SetWindowLong(lb, GWL_WNDPROC, (LONG)(FARPROC)DragListProc);
    return TRUE;
}

/**
 * @brief LBItemFromPt (14): the line under a point.
 * @param lb the list @param at the point on the screen
 * @param scroll scroll the list by a line, now and then, while the point is
 * above or below it
 * @return the line, or -1
 */
int CCAPI LBItemFromPt(HWND lb, POINT at, BOOL scroll)
{
    static DWORD last;
    RECT c, r;
    int i, n;
    DWORD now;
    ScreenToClient(lb, &at);
    GetClientRect(lb, &c);
    i = (int)SendMessage(lb, LB_GETTOPINDEX, 0, 0);
    if (PtInRect(&c, at)) {
        n = (int)SendMessage(lb, LB_GETCOUNT, 0, 0);
        for (; i < n; i++) {
            if (SendMessage(lb, LB_GETITEMRECT, i, (LPARAM)(LPRECT)&r) == LB_ERR || r.top >= c.bottom)
                break;
            if (PtInRect(&r, at))
                return i;
        }
        return -1;
    }
    if (!scroll || at.x < 0 || at.x >= c.right)
        return -1;
    now = GetTickCount();
    if (now - last > 200) {
        last = now;
        SendMessage(lb, LB_SETTOPINDEX, at.y < 0 ? max(i - 1, 0) : i + 1, 0);
    }
    return -1;
}

/** @brief DrawInsert (15): the mark, an arrow left of the list, before line
 *  `item`; the one drawn before goes. -1: none.
 *  @param parent the list's parent, drawn on */
void CCAPI DrawInsert(HWND parent, HWND lb, int item)
{
    static HWND was_on;
    static RECT was;
    RECT r;
    POINT p;
    HDC dc;
    int i;
    if (was_on) {
        if (IsWindow(was_on)) {
            InvalidateRect(was_on, &was, TRUE);
            UpdateWindow(was_on);
        }
        was_on = NULL;
    }
    if (item < 0 || SendMessage(lb, LB_GETITEMRECT, item, (LPARAM)(LPRECT)&r) == LB_ERR)
        return;
    p.x = r.left;
    p.y = r.top;
    ClientToScreen(lb, &p);
    ScreenToClient(parent, &p);
    /* bent, pointing at the gap over the line: 9 x 7 pixels (obs CC7) */
    SetRect(&was, p.x - 12, p.y - 4, p.x - 3, p.y + 3);
    was_on = parent;
    dc = GetDC(parent);
    cc_fill(dc, was.left, was.top, was.left + 2, was.top + 5, COLOR_WINDOWFRAME);
    cc_fill(dc, was.left, was.top + 2, was.right - 1, was.top + 5, COLOR_WINDOWFRAME);
    for (i = 0; i < 4; i++)
        cc_fill(dc, was.right - 4 + i, was.top + i, was.right - 3 + i, was.bottom - i, COLOR_WINDOWFRAME);
    ReleaseDC(parent, dc);
}

/** @brief The cursor that says "not here": a crossed circle. */
static HCURSOR stop_cursor(void)
{
    static HCURSOR c;
    BYTE and[128], xor[128];
    int x, y;
    if (c)
        return c;
    for (x = 0; x < 128; x++) {
        and[x] = 0xFF;
        xor[x] = 0;
    }
    for (y = -10; y <= 10; y++)
        for (x = -10; x <= 10; x++) {
            int d = x * x + y * y, at = (y + 12) * 32 + x + 12;
            if (d <= 104 && (d >= 60 || (x - y <= 1 && y - x <= 1)))
                and[at / 8] &= ~(0x80 >> (at % 8));
        }
    c = CreateCursor(cc_inst, 12, 12, 32, 32, and, xor);
    return c;
}
