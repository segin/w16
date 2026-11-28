/*
 * us44.c - probe US44: the order in which DestroyWindow sends WM_DESTROY
 * and WM_NCDESTROY through a tree of windows, and what a window procedure
 * can still reach of the tree meanwhile, also under WM_MDIDESTROY. Found
 * with Adobe Acrobat Reader 2.0 (an MFC program: a window's C++ object
 * goes at its WM_NCDESTROY): closing its document window faulted in its
 * window procedure on w16, which sent each child WM_NCDESTROY right after
 * its WM_DESTROY. Run as the shell (on 3.1 and with w16's USER; boot-test
 * case destroytree), its log compared with 3.1's. Lines:
 *   D X / N X        X got WM_DESTROY / WM_NCDESTROY
 *     (with "parent P" its parent then, "child C" its first child, "-"
 *     none; "linked 0|1": X is among its parent's children (in N lines
 *     the parent it had at WM_DESTROY, and only for the window
 *     DestroyWindow was called on: on 3.1 a child's first sibling is
 *     still among them at its WM_NCDESTROY, the later ones are not, which
 *     w16 does not copy), "pwin 0|1" IsWindow of that parent, "win 0|1"
 *     IsWindow of X itself)
 *   U X              X's procedure got WM_USER (sent from a WM_DESTROY)
 *   S X = I R        from A's WM_DESTROY while P is destroyed (B's subtree
 *                    has had its WM_DESTROY by then): IsWindow(X) and what
 *                    SendMessage WM_USER to X returned (44h: its procedure
 *                    answered)
 *   PN X C destroy   X got WM_PARENTNOTIFY of WM_DESTROY about child C
 * Windows (all of class US44 but the MDI client): P, a top-level window
 * with children A (children A1, A2) and B (child B1); then DestroyWindow
 * of A alone, then of P. MDI: frame F, its client, child M maximised with
 * a child M1, a second child K; WM_MDIDESTROY of M, then of K.
 * (The other messages of WM_MDIDESTROY differ on w16: 3.1 hides the child
 * first and moves the maximised state and the focus in another order. Not
 * logged here.)
 */
#include <windows.h>

#define TK_REF "us44ref.h"
#include "tklog.h"

extern BOOL FAR PASCAL InitApp(HINSTANCE);

#define NW 12
static HWND hw[NW];
static const char *nm[NW] = { "P", "A", "A1", "A2", "B", "B1", "F", "C", "M", "M1", "K", "?" };

static const char *name_of(HWND h)
{
    int i;
    if (!h)
        return "-";
    for (i = 0; i < NW - 1; i++)
        if (hw[i] == h)
            return nm[i];
    return "?";
}

static void line(const char *a, HWND h, const char *b, HWND x, const char *c, HWND y)
{
    out(a);
    out(name_of(h));
    if (b) {
        out(b);
        out(name_of(x));
    }
    if (c) {
        out(c);
        out(name_of(y));
    }
    out("\r\n");
}

static HWND parent_had[NW];

/* is h among p's children (p 0: the top-level windows)? */
static BOOL linked(HWND p, HWND h)
{
    HWND c;
    if (p && !IsWindow(p))
        return FALSE;
    for (c = GetWindow(p ? p : GetDesktopWindow(), GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
        if (c == h)
            return TRUE;
    return FALSE;
}
static BOOL check_b;
static HWND droot;              /* the window DestroyWindow is called on */

LRESULT FAR PASCAL __export __loadds us44_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int i;
    switch (m) {
    case WM_DESTROY:
        line("D ", h, " parent ", GetParent(h), " child ", GetWindow(h, GW_CHILD));
        out(linked(GetParent(h), h) ? "  linked 1\r\n" : "  linked 0\r\n");
        for (i = 0; i < NW - 1; i++)
            if (hw[i] == h)
                parent_had[i] = GetParent(h);
        if (h == hw[1] && check_b) {    /* A, after B's subtree */
            static const int at[2] = { 4, 5 };
            for (i = 0; i < 2; i++) {
                HWND x = hw[at[i]];
                char b[40];
                BOOL is = IsWindow(x);
                LONG r = is ? SendMessage(x, WM_USER, 0, 0) : -1;
                wsprintf(b, "S %s = %d %lX\r\n", (LPSTR)nm[at[i]], is, r);
                out(b);
            }
        }
        break;
    case WM_NCDESTROY: {
        HWND had = 0;
        for (i = 0; i < NW - 1; i++)
            if (hw[i] == h)
                had = parent_had[i];
        line("N ", h, " parent ", GetParent(h), " child ", GetWindow(h, GW_CHILD));
        out(IsWindow(had) ? "  pwin 1" : "  pwin 0");
        out(IsWindow(h) ? " win 1" : " win 0");
        if (h == droot)
            out(linked(had, h) ? " linked 1" : " linked 0");
        out("\r\n");
        for (i = 0; i < NW - 1; i++)
            if (hw[i] == h)
                hw[i] = (HWND)-1;       /* its handle can come back */
        break;
    }
    case WM_USER:
        line("U ", h, 0, 0, 0, 0);
        return 0x44;
    case WM_PARENTNOTIFY:
        if (w == WM_DESTROY) {
            line("PN ", h, " ", (HWND)LOWORD(l), " destroy", 0);
        }
        break;
    }
    if (GetParent(h) && GetParent(h) == hw[7])
        return DefMDIChildProc(h, m, w, l);
    if (h == hw[6])
        return DefFrameProc(h, hw[7], m, w, l);
    return DefWindowProc(h, m, w, l);
}

static void pump(int n)
{
    MSG m;
    while (n-- > 0) {
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        Yield();
    }
}

static HWND child(int i, HWND parent, int x, int y)
{
    hw[i] = CreateWindow("US44", nm[i], WS_CHILD | WS_VISIBLE | WS_BORDER, x, y, 60, 40,
                         parent, (HMENU)(100 + i), (HINSTANCE)init_regs[5], NULL);
    return hw[i];
}

static HWND mdi_child(int i, DWORD style)
{
    MDICREATESTRUCT mc;
    mc.szClass = "US44";
    mc.szTitle = nm[i];
    mc.hOwner = (HINSTANCE)init_regs[5];
    mc.x = mc.y = mc.cx = mc.cy = CW_USEDEFAULT;
    mc.style = style;
    mc.lParam = 0;
    hw[i] = (HWND)LOWORD(SendMessage(hw[7], WM_MDICREATE, 0, (LPARAM)(LPVOID)&mc));
    return hw[i];
}

int __cdecl tmain(void)
{
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    WNDCLASS wc;
    CLIENTCREATESTRUCT cc;
    HMENU bar, win;

    InitApp(hi);
    out("US44 start\r\n");
    wc.style = 0;
    wc.lpfnWndProc = us44_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US44";
    RegisterClass(&wc);

    out("T tree\r\n");
    hw[0] = CreateWindow("US44", "P", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 400, 300,
                         0, 0, hi, NULL);
    child(1, hw[0], 10, 10);
    child(2, hw[1], 0, 0);
    child(3, hw[1], 0, 20);
    child(4, hw[0], 100, 10);
    child(5, hw[4], 0, 0);
    pump(10);
    out("T destroy A\r\n");
    droot = hw[1];
    DestroyWindow(hw[1]);
    child(1, hw[0], 10, 10);
    child(2, hw[1], 0, 0);
    child(3, hw[1], 0, 20);
    pump(10);
    out("T destroy P\r\n");
    check_b = TRUE;
    droot = hw[0];
    DestroyWindow(hw[0]);
    pump(10);

    out("T mdi\r\n");
    bar = CreateMenu();
    win = CreatePopupMenu();
    AppendMenu(win, MF_STRING, 1, "&Tile");
    AppendMenu(bar, MF_POPUP, (UINT)win, "&Window");
    hw[6] = CreateWindow("US44", "F", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE,
                         0, 0, 500, 360, 0, bar, hi, NULL);
    cc.hWindowMenu = win;
    cc.idFirstChild = 1000;
    hw[7] = CreateWindow("MDICLIENT", NULL, WS_CHILD | WS_CLIPCHILDREN | WS_VISIBLE,
                         0, 0, 480, 300, hw[6], (HMENU)1, hi, (LPVOID)&cc);
    mdi_child(10, 0);
    mdi_child(8, WS_MAXIMIZE);
    child(9, hw[8], 0, 0);
    pump(10);
    out("T mdidestroy M\r\n");
    droot = hw[8];
    SendMessage(hw[7], WM_MDIDESTROY, (WPARAM)hw[8], 0);
    pump(10);
    out("T mdidestroy K\r\n");
    droot = hw[10];
    SendMessage(hw[7], WM_MDIDESTROY, (WPARAM)hw[10], 0);
    pump(10);
    droot = hw[6];
    DestroyWindow(hw[6]);
    out("US44 end\r\n");
    return failures;
}
