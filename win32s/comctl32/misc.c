/*
 * misc.c - w16's COMCTL32: the functions beside the controls. Drag lists
 * (MakeDragList, LBItemFromPt, DrawInsert): a list box subclassed so a
 * drag from it sends its parent the registered "commctrl_DragListMsg"
 * with a DRAGLISTINFO (DL_BEGINDRAG, DL_DRAGGING, DL_DROPPED,
 * DL_CANCELDRAG), the parent's DL_DRAGGING answer the cursor; DrawInsert
 * an arrow in the parent left of the list box at an item's top. MenuHelp:
 * a menu item's string (its ID plus the offset the pairs give) in a status
 * bar in simple mode while a menu is open. ShowHideMenuCtl and
 * GetEffectiveClientRect over the {menu ID, control ID} pairs: the
 * controls a menu item shows, and the client area they leave.
 */
#include "cci.h"

#define DL_DRAGGING_ (WM_USER + 134)
#define DL_DROPPED_ (WM_USER + 135)
#define DL_CANCELDRAG_ (WM_USER + 136)

static UINT dl_msg;

/* the drag lists (a table: 3.1's window properties hold only 16 bits) */
typedef struct {
    HWND h;
    WNDPROC old;
    int dragging;
    POINT start;
} DL;

#define MAXDL 32
static DL dls[MAXDL];

static DL *dl_of(HWND h)
{
    int i;
    for (i = 0; i < MAXDL; i++)
        if (dls[i].h == h)
            return &dls[i];
    return 0;
}

static LRESULT dl_send(HWND lb, UINT code, POINT pt)
{
    DRAGLISTINFO di;
    di.uNotification = code;
    di.hWnd = lb;
    di.ptCursor = pt;
    return SendMessageA(GetParent(lb), dl_msg, GetDlgCtrlID(lb), (LPARAM)&di);
}

static LRESULT CALLBACK dl_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    DL *d = dl_of(h);
    POINT pt;
    if (!d)
        return DefWindowProcA(h, m, w, l);
    switch (m) {
    case WM_LBUTTONDOWN: {
        LRESULT r = CallWindowProcA(d->old, h, m, w, l);
        GetCursorPos(&pt);
        d->start = pt;
        if (dl_send(h, DL_BEGINDRAG, pt)) {
            d->dragging = 1;
            SetCapture(h);
        }
        return r;
    }
    case WM_MOUSEMOVE:
        if (d->dragging) {
            LRESULT c;
            GetCursorPos(&pt);
            c = dl_send(h, DL_DRAGGING_, pt);
            SetCursor(LoadCursorA(NULL, c == DL_STOPCURSOR ? IDC_NO : IDC_ARROW));
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (d->dragging) {
            d->dragging = 0;
            ReleaseCapture();
            GetCursorPos(&pt);
            dl_send(h, DL_DROPPED_, pt);
            return 0;
        }
        break;
    case WM_KEYDOWN:
    case WM_RBUTTONDOWN:
    case WM_CAPTURECHANGED:
        if (d->dragging && (m != WM_KEYDOWN || w == VK_ESCAPE)) {
            d->dragging = 0;
            if (m != WM_CAPTURECHANGED)
                ReleaseCapture();
            GetCursorPos(&pt);
            dl_send(h, DL_CANCELDRAG_, pt);
            return 0;
        }
        break;
    case WM_NCDESTROY: {
        WNDPROC old = d->old;
        SetWindowLongA(h, GWL_WNDPROC, (LONG)old);
        d->h = 0;
        return CallWindowProcA(old, h, m, w, l);
    }
    }
    return CallWindowProcA(d->old, h, m, w, l);
}

BOOL WINAPI MakeDragList(HWND lb)
{
    DL *d;
    if (!dl_msg)
        dl_msg = RegisterWindowMessageA(DRAGLISTMSGSTRING);
    if (!lb || !IsWindow(lb)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return TRUE;                    /* (3.1's Win32s: TRUE, 57h, W32ALL) */
    }
    if (dl_of(lb))
        return TRUE;
    d = dl_of(0);
    if (!d)
        return FALSE;
    d->h = lb;
    d->dragging = 0;
    d->old = (WNDPROC)GetWindowLongA(lb, GWL_WNDPROC);
    SetWindowLongA(lb, GWL_WNDPROC, (LONG)dl_proc);
    return TRUE;
}

int WINAPI LBItemFromPt(HWND lb, POINT pt, BOOL scroll)
{
    RECT c, r;
    int i, n, top;
    if (!lb || !IsWindow(lb))
        return -1;
    ScreenToClient(lb, &pt);
    GetClientRect(lb, &c);
    top = (int)SendMessageA(lb, LB_GETTOPINDEX, 0, 0);
    if (!PtInRect(&c, pt)) {
        if (scroll && pt.x >= c.left && pt.x < c.right) {
            static DWORD last;
            DWORD now = GetTickCount();
            if (now - last >= 100) {    /* (a step a tenth of a second) */
                last = now;
                if (pt.y < c.top && top > 0)
                    SendMessageA(lb, LB_SETTOPINDEX, top - 1, 0);
                else if (pt.y >= c.bottom)
                    SendMessageA(lb, LB_SETTOPINDEX, top + 1, 0);
            }
        }
        return -1;
    }
    n = (int)SendMessageA(lb, LB_GETCOUNT, 0, 0);
    for (i = top; i < n; i++) {
        if (SendMessageA(lb, LB_GETITEMRECT, i, (LPARAM)&r) == LB_ERR)
            break;
        if (r.top > c.bottom)
            break;
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

/* the insertion arrow: in the parent, left of the list box, its point at
   the item's top (the last one drawn rubbed out first) */
void WINAPI DrawInsert(HWND parent, HWND lb, int item)
{
    static HWND lastp;
    static RECT last;
    RECT r, lr;
    HDC dc;
    POINT pt[7];
    int y, x;
    if (lastp && IsWindow(lastp) && !IsRectEmpty(&last))
        InvalidateRect(lastp, &last, TRUE), UpdateWindow(lastp);
    SetRectEmpty(&last);
    lastp = parent;
    if (!parent || !lb || item < 0)
        return;
    if (SendMessageA(lb, LB_GETITEMRECT, item, (LPARAM)&r) == LB_ERR) {
        int n = (int)SendMessageA(lb, LB_GETCOUNT, 0, 0);
        if (item != n || !n || SendMessageA(lb, LB_GETITEMRECT, n - 1, (LPARAM)&r) == LB_ERR)
            return;
        r.top = r.bottom;
    }
    GetWindowRect(lb, &lr);
    pt[0].x = lr.left;
    pt[0].y = lr.top;
    ScreenToClient(parent, &pt[0]);
    x = pt[0].x - 2;
    MapWindowPoints(lb, parent, (POINT *)&r, 2);
    y = r.top;
    /* a right-pointing arrow 16 wide, 9 high */
    pt[0].x = x;          pt[0].y = y;
    pt[1].x = x - 6;      pt[1].y = y - 4;
    pt[2].x = x - 6;      pt[2].y = y - 2;
    pt[3].x = x - 14;     pt[3].y = y - 2;
    pt[4].x = x - 14;     pt[4].y = y + 2;
    pt[5].x = x - 6;      pt[5].y = y + 2;
    pt[6].x = x - 6;      pt[6].y = y + 4;
    dc = GetDC(parent);
    {
        HBRUSH b = (HBRUSH)SelectObject(dc, GetStockObject(BLACK_BRUSH));
        HPEN p = (HPEN)SelectObject(dc, GetStockObject(BLACK_PEN));
        Polygon(dc, pt, 7);
        SelectObject(dc, b);
        SelectObject(dc, p);
    }
    ReleaseDC(parent, dc);
    last.left = x - 15;
    last.right = x + 1;
    last.top = y - 5;
    last.bottom = y + 5;
}

void WINAPI MenuHelp(UINT m, WPARAM w, LPARAM l, HMENU main, HINSTANCE inst, HWND status, UINT *ids)
{
    char s[256];
    if (!status)
        return;
    if (m == WM_MENUSELECT) {
        UINT id = LOWORD(w), flags = HIWORD(w);
        UINT base = 0;
        (void)main;
        if (flags == 0xFFFF && !l) {    /* (the menu closed) */
            SendMessageA(status, SB_SIMPLE, FALSE, 0);
            return;
        }
        s[0] = 0;
        if (ids) {
            /* pairs: { string offset, menu handle } ... ; the first pair's
               offset for commands */
            base = ids[0];
            if (flags & MF_POPUP) {
                UINT *k;
                id = 0;
                for (k = ids + 2; k[0] || k[1]; k += 2)
                    if ((HMENU)k[1] == GetSubMenu((HMENU)l, LOWORD(w))) {
                        id = k[0];
                        break;
                    }
                base = 0;
            }
        }
        if (id && !(flags & MF_SEPARATOR))
            LoadStringA(inst, base + id, s, sizeof s);
        SendMessageA(status, SB_SIMPLE, TRUE, 0);
        SendMessageA(status, SB_SETTEXTA, 255 | SBT_NOBORDERS, (LPARAM)s);
    } else if (m == WM_COMMAND) {
        SendMessageA(status, SB_SIMPLE, FALSE, 0);
    }
}

/* pairs: { menu item ID, control ID } after a first pair of the menu
   handle and its (unused) ID; a zero ID ends them */
BOOL WINAPI ShowHideMenuCtl(HWND h, UINT_PTR id, LPINT info)
{
    HMENU menu;
    int *k;
    if (!h || !info)
        return FALSE;
    menu = (HMENU)info[0] ? (HMENU)info[0] : GetMenu(h);
    for (k = info + 2; k[0]; k += 2)
        if ((UINT)k[0] == id) {
            HWND c = GetDlgItem(h, k[1]);
            if (GetMenuState(menu, id, MF_BYCOMMAND) & MF_CHECKED) {
                CheckMenuItem(menu, id, MF_BYCOMMAND | MF_UNCHECKED);
                if (c)
                    ShowWindow(c, SW_HIDE);
            } else {
                CheckMenuItem(menu, id, MF_BYCOMMAND | MF_CHECKED);
                if (c)
                    ShowWindow(c, SW_SHOW);
            }
            return TRUE;
        }
    return FALSE;
}

void WINAPI GetEffectiveClientRect(HWND h, LPRECT rc, const INT *info)
{
    const int *k;
    RECT r, x;
    if (!h || !rc) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return;
    }
    GetClientRect(h, rc);
    if (!info)
        return;
    for (k = info + 2; k[0]; k += 2) {
        HWND c = GetDlgItem(h, k[1]);
        if (!c || !IsWindowVisible(c))
            continue;
        GetWindowRect(c, &r);
        MapWindowPoints(HWND_DESKTOP, h, (POINT *)&r, 2);
        SubtractRect(&x, rc, &r);
        *rc = x;
    }
}
