/*
 * us44.c - probe US44: WM_NCCALCSIZE's wParam and NCCALCSIZE_PARAMS, and
 * the order of the position messages, for each way a window moves.
 * Found with Acrobat Reader 2.0: its page view lays out its vertical
 * scroll bar and status bar (children of the view's parent) in its own
 * WM_NCCALCSIZE when wParam is TRUE; w16 sent FALSE always, and Reader's
 * scroll bar and status bar stayed at 0,0 behind the page.
 *
 * A top-level window (class US44, its own procedure) holds children
 * (class US44C) with IDs; every child's position message is logged with
 * its ID: WM_WINDOWPOSCHANGING (P), WM_NCCALCSIZE (N), WM_WINDOWPOSCHANGED
 * (C), WM_MOVE (M), WM_SIZE (S), WM_GETMINMAXINFO (G). N logs wParam and
 * rgrc[0], and with wParam TRUE rgrc[1], rgrc[2] and the WINDOWPOS
 * (whether hwnd is the window, hwndInsertAfter as 0/T/B/other, x, y, cx,
 * cy, flags); P and C log the WINDOWPOS's flags. The steps:
 * CreateWindow (visible and hidden), MoveWindow (new size, same size,
 * nothing changed), SetWindowPos (move only, size only, SWP_FRAMECHANGED
 * alone, SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER, SWP_SHOWWINDOW,
 * SWP_HIDEWINDOW), a child that makes its client area smaller (child 5
 * takes 4 off each side of rgrc[0]) and one that changes rgrc[0]'s origin
 * (child 6, 10 down), a DeferWindowPos of three children
 * (BeginDeferWindowPos .. EndDeferWindowPos: the order across windows),
 * ShowWindow of the top-level window maximised and restored. After each
 * step the children's client rectangles (GetClientRect, and the client
 * origin relative to the window) are logged. Run as the shell on 3.1 and
 * with w16's USER, the logs equal (boot-test case nccalc).
 */
#include <windows.h>

extern BOOL FAR PASCAL InitApp(HINSTANCE);

#define TK_REF "us44ref.h"
#include "tklog.h"

static HWND top;
static int logging;

static void outint(int v)
{
    char b[8];
    int n = 0;
    unsigned u = v < 0 ? -v : v;
    if (v < 0)
        out("-");
    do
        b[n++] = (char)('0' + u % 10);
    while ((u /= 10) != 0);
    while (n) {
        char c[2];
        c[0] = b[--n];
        c[1] = 0;
        out(c);
    }
}

static void outrect(const RECT FAR *r)
{
    outint(r->left);
    out(",");
    outint(r->top);
    out(",");
    outint(r->right);
    out(",");
    outint(r->bottom);
}

static void outafter(HWND a)
{
    if (a == 0)
        out("0");
    else if (a == (HWND)1)
        out("B");
    else if (a == (HWND)-1)
        out("TM");
    else if (a == (HWND)-2)
        out("NTM");
    else if (IsWindow(a) && GetParent(a) == top)
        outhex(GetWindowWord(a, GWW_ID));
    else
        out("other");
}

static void outpos(HWND h, const WINDOWPOS FAR *p)
{
    out(p->hwnd == h ? " self" : " other");
    out(" after=");
    outafter(p->hwndInsertAfter);
    out(" ");
    outint(p->x);
    out(",");
    outint(p->y);
    out(" ");
    outint(p->cx);
    out("x");
    outint(p->cy);
    out(" fl=");
    outhex(p->flags);
}

static void tag(HWND h, const char *what)
{
    out("MSG ");
    outhex(GetWindowWord(h, GWW_ID));
    out(" ");
    out(what);
}

LRESULT FAR PASCAL __export __loadds US44C(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (!logging)
        return DefWindowProc(h, m, w, l);
    switch (m) {
    case WM_WINDOWPOSCHANGING:
    case WM_WINDOWPOSCHANGED:
        tag(h, m == WM_WINDOWPOSCHANGING ? "P" : "C");
        outpos(h, (const WINDOWPOS FAR *)l);
        out("\r\n");
        break;
    case WM_GETMINMAXINFO:
        tag(h, "G\r\n");
        break;
    case WM_MOVE:
        tag(h, "M ");
        outint((int)LOWORD(l));
        out(",");
        outint((int)HIWORD(l));
        out("\r\n");
        break;
    case WM_SIZE:
        tag(h, "S ");
        outhex(w);
        out(" ");
        outint((int)LOWORD(l));
        out("x");
        outint((int)HIWORD(l));
        out("\r\n");
        break;
    case WM_NCCALCSIZE: {
        NCCALCSIZE_PARAMS FAR *p = (NCCALCSIZE_PARAMS FAR *)l;
        LRESULT r;
        int id = GetWindowWord(h, GWW_ID);
        tag(h, "N wp=");
        outhex(w);
        out(" r0=");
        outrect(&p->rgrc[0]);
        if (w) {
            out(" r1=");
            outrect(&p->rgrc[1]);
            out(" r2=");
            outrect(&p->rgrc[2]);
            out(" pos");
            if (p->lppos)
                outpos(h, p->lppos);
            else
                out(" none");
        }
        r = DefWindowProc(h, m, w, l);
        out(" -> ");
        outhex((WORD)r);
        out(" ");
        outrect(&p->rgrc[0]);
        out("\r\n");
        if (id == 5)
            InflateRect(&p->rgrc[0], -4, -4);
        else if (id == 6)
            p->rgrc[0].top += 10;
        return r;
    }
    }
    return DefWindowProc(h, m, w, l);
}

LRESULT FAR PASCAL __export __loadds US44W(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProc(h, m, w, l);
}

static HWND kid[8];

static void state(const char *step)
{
    int i;
    RECT r, wr;
    POINT pt;
    out("STEP ");
    out(step);
    out("\r\n");
    for (i = 1; i < 8; i++) {
        if (!kid[i] || !IsWindow(kid[i]))
            continue;
        GetClientRect(kid[i], &r);
        GetWindowRect(kid[i], &wr);
        pt.x = pt.y = 0;
        ClientToScreen(kid[i], &pt);
        out("RECT ");
        outhex(i);
        out(" client=");
        outrect(&r);
        out(" origin=");
        outint(pt.x - wr.left);
        out(",");
        outint(pt.y - wr.top);
        out(" size=");
        outint(wr.right - wr.left);
        out("x");
        outint(wr.bottom - wr.top);
        out(IsWindowVisible(kid[i]) ? " vis" : " hid");
        out("\r\n");
    }
}

static HWND child(int id, DWORD style, int x, int y, int cx, int cy)
{
    return CreateWindow("US44C", "", WS_CHILD | style, x, y, cx, cy, top, (HMENU)id,
                        (HINSTANCE)init_regs[5], NULL);
}

int __cdecl tmain(void)
{
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    WNDCLASS wc;
    HDWP d;
    out("US44 start\r\n");
    InitApp(hi);                        /* a message queue (no C runtime) */
    wc.style = 0;
    wc.lpfnWndProc = (WNDPROC)US44W;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = 0;
    wc.hCursor = 0;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US44";
    RegisterClass(&wc);
    wc.lpfnWndProc = (WNDPROC)US44C;
    wc.lpszClassName = "US44C";
    RegisterClass(&wc);
    top = CreateWindow("US44", "US44", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, 400, 300,
                       0, 0, hi, NULL);
    logging = 1;
    out("STEP create\r\n");
    kid[1] = child(1, WS_VISIBLE | WS_BORDER, 10, 10, 100, 50);
    kid[2] = child(2, WS_BORDER, 10, 70, 100, 50);
    kid[3] = child(3, WS_VISIBLE | WS_VSCROLL | WS_HSCROLL, 120, 10, 100, 80);
    kid[5] = child(5, WS_VISIBLE, 230, 10, 60, 60);
    kid[6] = child(6, WS_VISIBLE | WS_BORDER, 230, 80, 60, 60);
    state("created");
    MoveWindow(kid[1], 12, 14, 110, 60, TRUE);
    state("move-size");
    MoveWindow(kid[1], 15, 14, 110, 60, TRUE);
    state("move-only");
    MoveWindow(kid[1], 15, 14, 110, 60, TRUE);
    state("move-same");
    SetWindowPos(kid[1], 0, 20, 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    state("swp-nosize");
    SetWindowPos(kid[1], 0, 0, 0, 90, 40, SWP_NOMOVE | SWP_NOZORDER);
    state("swp-nomove");
    SetWindowPos(kid[1], 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    state("swp-frame");
    SetWindowPos(kid[1], 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    state("swp-nothing");
    SetWindowPos(kid[1], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    state("swp-zorder");
    SetWindowPos(kid[2], 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW);
    state("swp-show");
    SetWindowPos(kid[2], 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_HIDEWINDOW);
    state("swp-hide");
    MoveWindow(kid[2], 10, 72, 100, 52, TRUE);
    state("move-hidden");
    MoveWindow(kid[3], 120, 12, 104, 84, TRUE);
    state("move-scroll");
    MoveWindow(kid[5], 230, 12, 64, 64, TRUE);
    state("move-shrink");
    MoveWindow(kid[6], 232, 80, 60, 60, TRUE);
    state("move-down");
    MoveWindow(kid[6], 232, 80, 64, 70, TRUE);
    state("size-down");
    d = BeginDeferWindowPos(3);
    d = DeferWindowPos(d, kid[1], 0, 10, 10, 100, 50, SWP_NOZORDER | SWP_NOACTIVATE);
    d = DeferWindowPos(d, kid[3], 0, 122, 10, 100, 80, SWP_NOZORDER | SWP_NOACTIVATE);
    d = DeferWindowPos(d, kid[5], 0, 232, 12, 64, 64, SWP_NOZORDER | SWP_NOACTIVATE);
    EndDeferWindowPos(d);
    state("defer");
    ShowWindow(top, SW_SHOWMAXIMIZED);
    state("max");
    ShowWindow(top, SW_RESTORE);
    state("restore");
    logging = 0;
    DestroyWindow(top);
    out("US44 end\r\n");
    return failures;
}
