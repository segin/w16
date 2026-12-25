/**
 * @file updown.c
 * @brief COMMCTRL.DLL: the up-down control (class msctls_updown): two
 * arrows that change a number, by themselves or in the edit control beside
 * them, the buddy.
 *
 * The messages and styles are the documented ones; observed on WfW 3.11's
 * with the probe CCQ.EXE (tests/apps/ccq.c, obs CC5, CC6): always 15 pixels
 * wide, against the buddy's right edge over its last pixel, as high as it;
 * UDM_SETPOS takes any number and UDM_GETPOS reads the buddy's text again,
 * bringing it into the range; without a buddy, or when the text was no
 * number in the range, its answer has 1 in the high word. The arrows
 * stand upright and WM_VSCROLL is sent with UDS_HORZ too.
 */
#include "cc.h"

#define UDS_WRAP            0x0001L
#define UDS_SETBUDDYINT     0x0002L
#define UDS_ALIGNRIGHT      0x0004L
#define UDS_ALIGNLEFT       0x0008L
#define UDS_AUTOBUDDY       0x0010L
#define UDS_ARROWKEYS       0x0020L
#define UDS_HORZ            0x0040L

#define UDM_SETRANGE        (WM_USER + 101)
#define UDM_GETRANGE        (WM_USER + 102)
#define UDM_SETPOS          (WM_USER + 103)
#define UDM_GETPOS          (WM_USER + 104)
#define UDM_SETBUDDY        (WM_USER + 105)
#define UDM_GETBUDDY        (WM_USER + 106)
#define UDM_SETACCEL        (WM_USER + 107)
#define UDM_GETACCEL        (WM_USER + 108)
#define UDM_SETBASE         (WM_USER + 109)
#define UDM_GETBASE         (WM_USER + 110)

#define UD_CX               15          /* the control's width */
#define UD_TIMER            1
#define UD_DELAY            500         /* ms an arrow is held until it repeats */
#define UD_REPEAT           50

/** @brief 4 bytes: how long an arrow is held (seconds) until it goes by steps of inc. */
typedef struct {
    UINT sec, inc;
} UDACCEL;

/** @brief A control's data. */
typedef struct {
    HWND hwnd, buddy;
    int upper, lower, pos, base;
    int held;                           /* the arrow the mouse holds: 1 up, -1 down, 0 none */
    BOOL in;                            /* (the pointer on it) */
    DWORD since;                        /* held since */
    HGLOBAL accels;
    int naccel;
    FARPROC edit;                       /* the buddy's procedure, UDS_ARROWKEYS */
} UD, FAR *LPUD;

static LPUD data(HWND w)
{
    HGLOBAL h = (HGLOBAL)GetWindowWord(w, 0);
    return h ? (LPUD)GlobalLock(h) : NULL;
}

/** @brief The buddy's number. @return FALSE: none, or not in the range
 *  (then brought into it) */
static BOOL read_buddy(LPUD u)
{
    char t[40], c;
    LPSTR p = t;
    long v = 0;
    BOOL neg = FALSE, any = FALSE;
    int lo = min(u->lower, u->upper), hi = max(u->lower, u->upper);
    if (!u->buddy || !(GetWindowLong(u->hwnd, GWL_STYLE) & UDS_SETBUDDYINT))
        return FALSE;
    GetWindowText(u->buddy, t, sizeof t);
    while (*p == ' ')
        p++;
    if (*p == '-') {
        neg = TRUE;
        p++;
    }
    if (u->base == 16 && p[0] == '0' && (p[1] | 0x20) == 'x')
        p += 2;
    for (; (c = *p) != 0; p++) {
        int d;
        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (u->base == 16 && (c | 0x20) >= 'a' && (c | 0x20) <= 'f')
            d = (c | 0x20) - 'a' + 10;
        else
            return FALSE;
        if (v < 0x10000L)
            v = (u->base == 16 ? v << 4 : (v << 3) + (v << 1)) + d;
        any = TRUE;
    }
    if (!any)
        return FALSE;
    if (neg)
        v = -v;
    u->pos = v < lo ? lo : v > hi ? hi : (int)v;
    return v == u->pos;
}

static void write_buddy(LPUD u)
{
    char t[16], old[40];
    if (!u->buddy || !(GetWindowLong(u->hwnd, GWL_STYLE) & UDS_SETBUDDYINT))
        return;
    wsprintf(t, u->base == 16 ? "0x%04X" : "%d", u->pos);
    GetWindowText(u->buddy, old, sizeof old);
    if (lstrcmp(t, old))
        SetWindowText(u->buddy, t);
}

/** @brief One step: up or down by the acceleration, told to the parent. */
static void step(LPUD u, int dir)
{
    DWORD style = GetWindowLong(u->hwnd, GWL_STYLE);
    int lo = min(u->lower, u->upper), hi = max(u->lower, u->upper);
    long v;
    int by = 1, i;
    read_buddy(u);
    if (u->accels) {
        UDACCEL FAR *a = (UDACCEL FAR *)GlobalLock(u->accels);
        for (i = 0; i < u->naccel; i++)
            if (GetTickCount() - u->since >= ((DWORD)a[i].sec << 10) - ((DWORD)a[i].sec << 4) - ((DWORD)a[i].sec << 3))
                by = a[i].inc;
        GlobalUnlock(u->accels);
    }
    /* up goes towards the upper end, wherever that is */
    v = (long)u->pos + ((dir > 0) == (u->upper >= u->lower) ? by : -by);
    if (v > hi)
        v = (style & UDS_WRAP) ? lo : hi;
    else if (v < lo)
        v = (style & UDS_WRAP) ? hi : lo;
    if ((int)v == u->pos && !(style & UDS_WRAP)) {
        MessageBeep(0);
    }
    u->pos = (int)v;
    write_buddy(u);
    SendMessage(GetParent(u->hwnd), WM_VSCROLL, SB_THUMBPOSITION, MAKELPARAM(u->pos, u->hwnd));
}

/** @brief Beside its buddy. */
static void place(LPUD u)
{
    DWORD style = GetWindowLong(u->hwnd, GWL_STYLE);
    RECT r, w;
    if (u->buddy && (style & (UDS_ALIGNLEFT | UDS_ALIGNRIGHT))) {
        GetWindowRect(u->buddy, &r);
        ScreenToClient(GetParent(u->hwnd), (LPPOINT)&r.left);
        ScreenToClient(GetParent(u->hwnd), (LPPOINT)&r.right);
        MoveWindow(u->hwnd, (style & UDS_ALIGNLEFT) ? r.left - UD_CX + 1 : r.right - 1, r.top, UD_CX,
                   r.bottom - r.top, TRUE);
        return;
    }
    GetWindowRect(u->hwnd, &w);
    SetWindowPos(u->hwnd, NULL, 0, 0, UD_CX, w.bottom - w.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/** @brief The buddy's arrow keys (UDS_ARROWKEYS). */
LRESULT CCAPI UpDownBuddyProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    HWND ud = (HWND)GetProp(w, "w16_updown");
    LPUD u = ud && IsWindow(ud) ? data(ud) : NULL;
    FARPROC old = u ? u->edit : NULL;
    if (!old)
        return DefWindowProc(w, m, wp, lp);
    if (m == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN)) {
        u->since = GetTickCount();
        step(u, wp == VK_UP ? 1 : -1);
        return 0;
    }
    if (m == WM_DESTROY) {
        RemoveProp(w, "w16_updown");
        SetWindowLong(w, GWL_WNDPROC, (LONG)old);
        u->edit = NULL;
        u->buddy = NULL;
    }
    return CallWindowProc((FARPROC)old, w, m, wp, lp);
}

static HWND set_buddy(LPUD u, HWND b)
{
    HWND old = u->buddy;
    DWORD style = GetWindowLong(u->hwnd, GWL_STYLE);
    if (old && u->edit && IsWindow(old)) {
        SetWindowLong(old, GWL_WNDPROC, (LONG)u->edit);
        RemoveProp(old, "w16_updown");
    }
    u->edit = NULL;
    if (!b && (style & UDS_AUTOBUDDY))
        b = GetWindow(u->hwnd, GW_HWNDPREV);
    u->buddy = b && IsWindow(b) ? b : NULL;
    if (u->buddy && (style & UDS_ARROWKEYS)) {
        SetProp(u->buddy, "w16_updown", (HANDLE)u->hwnd);
        u->edit = (FARPROC)SetWindowLong(u->buddy, GWL_WNDPROC, (LONG)(FARPROC)UpDownBuddyProc);
    }
    place(u);
    return old;
}

/** @brief One arrow in its half: a frame, light above and left, dark below
 *  and right, the triangle in the middle (measured, obs CC5). */
static void draw_half(LPUD u, HDC dc, const RECT FAR *r, int dir)
{
    BOOL down = u->held == dir && u->in;
    int cx = r->right - r->left, cy = r->bottom - r->top, h, i, x, y;
    int color = IsWindowEnabled(u->hwnd) ? COLOR_BTNTEXT : COLOR_BTNSHADOW;
    cc_fill(dc, r->left, r->top, r->right, r->bottom, COLOR_BTNFACE);
    if (down) {
        cc_fill(dc, r->left, r->top, r->right, r->top + 1, COLOR_BTNSHADOW);
        cc_fill(dc, r->left, r->top, r->left + 1, r->bottom, COLOR_BTNSHADOW);
    } else {
        cc_fill(dc, r->left, r->top, r->right, r->top + 1, COLOR_BTNHIGHLIGHT);
        cc_fill(dc, r->left, r->top, r->left + 1, r->bottom, COLOR_BTNHIGHLIGHT);
        cc_fill(dc, r->left, r->bottom - 1, r->right, r->bottom, COLOR_BTNSHADOW);
        cc_fill(dc, r->right - 1, r->top, r->right, r->bottom, COLOR_BTNSHADOW);
    }
    h = (cx - 1) / 2;                   /* rows: 6 in 13 pixels */
    if (h > cy - 4)
        h = cy - 4;
    if (h < 1)
        return;
    x = r->left + cx / 2 + (down ? 1 : 0);
    y = r->top + 1 + (cy - 2 - h) / 2 + (down ? 1 : 0);
    if (dir < 0)
        y = r->top + 1 + (cy - 2 - h + 1) / 2 + (down ? 1 : 0);
    for (i = 0; i < h; i++) {
        int row = dir > 0 ? i : h - 1 - i;
        cc_fill(dc, x - row, y + i, x + row + 1, y + i + 1, color);
    }
}

static void halves(HWND w, RECT FAR *up, RECT FAR *down)
{
    RECT r;
    GetClientRect(w, &r);
    *up = *down = r;
    up->bottom = (r.bottom + 1) / 2;
    down->top = up->bottom + 1;
}

static void paint(LPUD u)
{
    PAINTSTRUCT ps;
    RECT a, b;
    HDC dc = BeginPaint(u->hwnd, &ps);
    halves(u->hwnd, &a, &b);
    draw_half(u, dc, &a, 1);
    cc_fill(dc, a.left, a.bottom, a.right, b.top, COLOR_WINDOWFRAME);
    draw_half(u, dc, &b, -1);
    EndPaint(u->hwnd, &ps);
}

static int hit(HWND w, LPARAM lp)
{
    RECT a, b;
    POINT p;
    p.x = (int)LOWORD(lp);
    p.y = (int)HIWORD(lp);
    halves(w, &a, &b);
    return PtInRect(&a, p) ? 1 : PtInRect(&b, p) ? -1 : 0;
}

static void release(LPUD u)
{
    if (!u->held)
        return;
    KillTimer(u->hwnd, UD_TIMER);
    u->held = 0;
    if (GetCapture() == u->hwnd)
        ReleaseCapture();
    InvalidateRect(u->hwnd, NULL, FALSE);
    SendMessage(GetParent(u->hwnd), WM_VSCROLL, SB_ENDSCROLL, MAKELPARAM(u->pos, u->hwnd));
}

/** @brief The class's window procedure (WfW's ordinal 12). */
LRESULT CCAPI UpDownWndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    LPUD u = data(w);
    LRESULT r = 0;
    int i;
    if (m == WM_CREATE) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(UD));
        if (!h)
            return -1;
        u = (LPUD)GlobalLock(h);
        SetWindowWord(w, 0, (WORD)h);
        u->hwnd = w;
        u->base = 10;
        u->upper = 0;
        u->lower = 100;
        place(u);
        return 0;
    }
    if (!u)
        return DefWindowProc(w, m, wp, lp);
    switch (m) {
    case WM_DESTROY:
        set_buddy(u, NULL);
        if (u->accels)
            GlobalFree(u->accels);
        SetWindowWord(w, 0, 0);
        i = LOWORD(GlobalHandle(SELECTOROF(u)));
        GlobalUnlock((HGLOBAL)i);
        GlobalFree((HGLOBAL)i);
        return 0;
    case WM_PAINT:
        paint(u);
        return 0;
    case WM_ENABLE:
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        i = hit(w, lp);
        if (!i || !IsWindowEnabled(w))
            return 0;
        if (u->buddy)
            SetFocus(u->buddy);
        u->held = i;
        u->in = TRUE;
        u->since = GetTickCount();
        SetCapture(w);
        InvalidateRect(w, NULL, FALSE);
        UpdateWindow(w);
        SetTimer(w, UD_TIMER, UD_DELAY, NULL);
        step(u, i);
        return 0;
    case WM_MOUSEMOVE:
        if (u->held && u->in != (hit(w, lp) == u->held)) {
            u->in = !u->in;
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_TIMER:
        if (u->held) {
            SetTimer(w, UD_TIMER, UD_REPEAT, NULL);
            if (u->in)
                step(u, u->held);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_CANCELMODE:
        release(u);
        return 0;
    case UDM_SETRANGE:
        u->upper = (int)LOWORD(lp);
        u->lower = (int)HIWORD(lp);
        return 0;
    case UDM_GETRANGE:
        return MAKELONG(u->upper, u->lower);
    case UDM_SETPOS:
        r = (WORD)u->pos;
        u->pos = (int)LOWORD(lp);
        write_buddy(u);
        return r;
    case UDM_GETPOS:
        i = !read_buddy(u);
        return MAKELONG(u->pos, i);
    case UDM_SETBUDDY:
        return (LRESULT)(WORD)set_buddy(u, (HWND)wp);
    case UDM_GETBUDDY:
        return (LRESULT)(WORD)u->buddy;
    case UDM_SETACCEL: {
        HGLOBAL h = NULL;
        if (wp) {
            h = GlobalAlloc(GMEM_MOVEABLE, (DWORD)wp << 2);
            if (!h)
                return FALSE;
            cc_copy(GlobalLock(h), (LPVOID)lp, wp * sizeof(UDACCEL));
            GlobalUnlock(h);
        }
        if (u->accels)
            GlobalFree(u->accels);
        u->accels = h;
        u->naccel = wp;
        return TRUE;
    }
    case UDM_GETACCEL:
        i = min((int)wp, u->naccel);
        if (i > 0) {
            cc_copy((LPVOID)lp, GlobalLock(u->accels), i * sizeof(UDACCEL));
            GlobalUnlock(u->accels);
        }
        return u->naccel;
    case UDM_SETBASE:
        r = u->base;
        if (wp == 10 || wp == 16) {
            read_buddy(u);
            u->base = wp;
            write_buddy(u);
        }
        return r;
    case UDM_GETBASE:
        return u->base;
    }
    return DefWindowProc(w, m, wp, lp);
}

/**
 * @brief CreateUpDownControl (16): the control, its buddy, range and
 * position at once. @return its window, or 0
 */
HWND CCAPI CreateUpDownControl(DWORD style, int x, int y, int cx, int cy, HWND parent, int id, HINSTANCE inst,
                               HWND buddy, int upper, int lower, int pos)
{
    HWND w = CreateWindow("msctls_updown", NULL, style, x, y, cx, cy, parent, (HMENU)id, inst, NULL);
    if (w) {
        SendMessage(w, UDM_SETBUDDY, (WPARAM)buddy, 0);
        SendMessage(w, UDM_SETRANGE, 0, MAKELONG(upper, lower));
        SendMessage(w, UDM_SETPOS, 0, MAKELONG(pos, 0));
    }
    return w;
}
