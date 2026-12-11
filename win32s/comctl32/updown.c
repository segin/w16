/*
 * updown.c - w16's COMCTL32: the up-down control (msctls_updown32) and
 * CreateUpDownControl. As 3.1's Win32s draws it (W32CC): two buttons,
 * each Windows 95's raised edge in 3.1's colours (face then highlight
 * top-left, shadow then black bottom-right), a black triangle 5, 3, 1
 * pixels wide in its middle; pressed, the sunken edge and the arrow a
 * pixel down and right. UDS_ALIGNRIGHT/LEFT: 18 pixels wide, the buddy's
 * height, over its border by 2 (the buddy 2 narrower than its width less
 * 18). The range starts 100 to 0; a click moves by 1 and sends the parent
 * UDN_DELTAPOS, then WM_VSCROLL (WM_HSCROLL for UDS_HORZ) with
 * SB_THUMBPOSITION; UDS_SETBUDDYINT writes the position into the buddy.
 */
#include "cci.h"

#define UDW 18

typedef struct {
    int lo, hi, pos;
    HWND buddy;
    int base;
    int pressed;                        /* 0, 1 up, 2 down */
    UDACCEL acc;
} UD;

static void arrow(HDC dc, const RECT *r, int up, int shift)
{
    HPEN p = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_WINDOWFRAME)), o = (HPEN)SelectObject(dc, p);
    int cx = (r->left + r->right) / 2 + shift, cy = (r->top + r->bottom) / 2 + shift, i;
    for (i = 0; i < 3; i++) {
        int y = up ? cy - 1 + i : cy + 1 - i;
        MoveToEx(dc, cx - i, y, NULL);
        LineTo(dc, cx + i + 1, y);
    }
    SelectObject(dc, o);
    DeleteObject(p);
}

static void button(HDC dc, const RECT *r, int up, int down)
{
    RECT in = *r;
    if (down) {
        cc_frame(dc, &in, COLOR_BTNSHADOW, COLOR_BTNHIGHLIGHT);
        InflateRect(&in, -1, -1);
        cc_frame(dc, &in, COLOR_WINDOWFRAME, COLOR_BTNFACE);
    } else
        cc_edge_raised(dc, &in);
    InflateRect(&in, -2, -2);           /* (inside both frames) */
    cc_fill(dc, &in, COLOR_BTNFACE);
    arrow(dc, r, up, down ? 1 : 0);
}

static void halves(HWND h, RECT *u, RECT *d)
{
    RECT c;
    GetClientRect(h, &c);
    *u = *d = c;
    u->bottom = d->top = c.bottom / 2;
}

static void ud_paint(HWND h, UD *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT u, d;
    halves(h, &u, &d);
    button(dc, &u, 1, p->pressed == 1);
    button(dc, &d, 0, p->pressed == 2);
    EndPaint(h, &ps);
}

static void set_buddy_text(HWND h, UD *p)
{
    char b[16];
    if (p->buddy && (GetWindowLongA(h, GWL_STYLE) & UDS_SETBUDDYINT)) {
        wsprintfA(b, p->base == 16 ? "%X" : "%d", p->pos);
        SetWindowTextA(p->buddy, b);
    }
}

/* the buddy's position and size, as UDS_ALIGNRIGHT/LEFT has them */
static void attach(HWND h, UD *p)
{
    RECT r;
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    HWND par;
    POINT a;
    int bw;
    if (!p->buddy || !(st & (UDS_ALIGNRIGHT | UDS_ALIGNLEFT)))
        return;
    par = GetParent(p->buddy);
    GetWindowRect(p->buddy, &r);
    a.x = r.left;
    a.y = r.top;
    ScreenToClient(par, &a);
    bw = r.right - r.left - UDW + 2;
    if (st & UDS_ALIGNRIGHT) {
        SetWindowPos(p->buddy, 0, 0, 0, bw, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(h, 0, a.x + bw - 2, a.y, UDW, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        SetWindowPos(p->buddy, 0, a.x + UDW - 2, a.y, bw, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(h, 0, a.x, a.y, UDW, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static int in_range(UD *p, int v)
{
    int a = p->lo < p->hi ? p->lo : p->hi, b = p->lo < p->hi ? p->hi : p->lo;
    if (v < a)
        return a;
    return v > b ? b : v;
}

static void step(HWND h, UD *p, int up)
{
    NMUPDOWN nm;
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int delta = (p->lo <= p->hi) == !!up ? 1 : -1, v;
    nm.iPos = p->pos;
    nm.iDelta = delta;
    if (cc_notify(h, UDN_DELTAPOS, &nm.hdr))
        return;
    v = p->pos + nm.iDelta;
    if (st & UDS_WRAP) {
        int a = p->lo < p->hi ? p->lo : p->hi, b = p->lo < p->hi ? p->hi : p->lo;
        if (v > b)
            v = a;
        else if (v < a)
            v = b;
    } else
        v = in_range(p, v);
    p->pos = v;
    set_buddy_text(h, p);
    SendMessageA(GetParent(h), (st & UDS_HORZ) ? WM_HSCROLL : WM_VSCROLL,
                 MAKEWPARAM(SB_THUMBPOSITION, p->pos), (LPARAM)h);
}

LRESULT CALLBACK updown_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    UD *p = CC_DATA(h, UD);
    switch (m) {
    case WM_NCCREATE:
        p = (UD *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->lo = 100;                    /* (UD_MINVAL..: 100 down to 0 at the start) */
        p->hi = 0;
        p->base = 10;
        p->acc.nSec = 0;
        p->acc.nInc = 1;
        CC_SETDATA(h, p);
        break;
    case WM_CREATE:
        if (GetWindowLongA(h, GWL_STYLE) & UDS_AUTOBUDDY) {
            p->buddy = GetWindow(h, GW_HWNDPREV);
            attach(h, p);
        }
        return 0;
    case WM_NCDESTROY:
        cc_free(p);
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        ud_paint(h, p);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        RECT u, d;
        POINT pt;
        pt.x = (short)LOWORD(l);
        pt.y = (short)HIWORD(l);
        halves(h, &u, &d);
        p->pressed = PtInRect(&u, pt) ? 1 : 2;
        InvalidateRect(h, NULL, FALSE);
        SetCapture(h);
        step(h, p, p->pressed == 1);
        SetTimer(h, 1, 400, NULL);
        return 0;
    }
    case WM_TIMER:
        if (p->pressed) {
            SetTimer(h, 1, 50, NULL);
            step(h, p, p->pressed == 1);
        }
        return 0;
    case WM_LBUTTONUP:
        if (p->pressed) {
            p->pressed = 0;
            KillTimer(h, 1);
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            SendMessageA(GetParent(h), (GetWindowLongA(h, GWL_STYLE) & UDS_HORZ) ? WM_HSCROLL : WM_VSCROLL,
                         MAKEWPARAM(SB_ENDSCROLL, p->pos), (LPARAM)h);
        }
        return 0;
    case UDM_SETRANGE:
        p->hi = (short)LOWORD(l);
        p->lo = (short)HIWORD(l);
        return 0;
    case UDM_GETRANGE:
        return MAKELONG(p->hi, p->lo);
    case UDM_SETPOS: {
        int o = p->pos;
        p->pos = in_range(p, (short)LOWORD(l));
        set_buddy_text(h, p);
        return o;
    }
    case UDM_GETPOS:
        if (p->buddy && (GetWindowLongA(h, GWL_STYLE) & UDS_SETBUDDYINT)) {
            char b[16];
            int i = 0, v = 0, neg = 0;
            GetWindowTextA(p->buddy, b, sizeof b);
            if (b[0] == '-')
                neg = 1, i = 1;
            if (!b[i])
                return MAKELONG(p->pos, 1);
            for (; b[i]; i++) {
                int dgt = b[i] >= '0' && b[i] <= '9' ? b[i] - '0' :
                          p->base == 16 && b[i] >= 'A' && b[i] <= 'F' ? b[i] - 'A' + 10 :
                          p->base == 16 && b[i] >= 'a' && b[i] <= 'f' ? b[i] - 'a' + 10 : -1;
                if (dgt < 0)
                    return MAKELONG(p->pos, 1);
                v = v * p->base + dgt;
            }
            p->pos = in_range(p, neg ? -v : v);
        }
        return MAKELONG(p->pos, 0);
    case UDM_SETBUDDY: {
        HWND o = p->buddy;
        p->buddy = (HWND)w;
        attach(h, p);
        return (LRESULT)o;
    }
    case UDM_GETBUDDY:
        return (LRESULT)p->buddy;
    case UDM_SETBASE: {
        int o = p->base;
        if (w != 10 && w != 16)
            return 0;
        p->base = (int)w;
        return o;
    }
    case UDM_GETBASE:
        return p->base;
    case UDM_SETACCEL:
        if (w && l)
            p->acc = *(const UDACCEL *)l;
        return TRUE;
    case UDM_GETACCEL:
        if (w && l)
            *(UDACCEL *)l = p->acc;
        return 1;
    }
    return DefWindowProcA(h, m, w, l);
}

HWND WINAPI CreateUpDownControl(DWORD style, int x, int y, int cx, int cy, HWND parent, int id,
                                HINSTANCE inst, HWND buddy, int upper, int lower, int pos)
{
    HWND h = CreateWindowA(UPDOWN_CLASSA, NULL, style, x, y, cx, cy, parent, (HMENU)id, inst, NULL);
    if (h) {
        SendMessageA(h, UDM_SETBUDDY, (WPARAM)buddy, 0);
        SendMessageA(h, UDM_SETRANGE, 0, MAKELONG(upper, lower));
        SendMessageA(h, UDM_SETPOS, 0, MAKELONG(pos, 0));
    }
    return h;
}
