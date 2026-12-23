/**
 * @file us56.c
 * @brief Probe US56: UpdateWindow of a child while its parent waits to be
 * painted too.
 *
 * Each case makes a popup A (client 200 x 120, no frame) with the children
 * C (20,20 80x60) and D (110,20 60x60) and C's child G (10,10 40x30),
 * paints everything, invalidates what the case says, then calls
 * UpdateWindow (or the like) for the windows the case names, in turn, and
 * at last takes the queue's messages. Character Map does this when its
 * zoom box moves: the dialog and its grid invalidated, the grid updated
 * first. Lines:
 *   T <case>
 *   I / R <window>   after the invalidation / after a window's update: each
 *                    window's update region
 *   <window> <map>   the region as rows of 20 places (10 pixels each) of
 *                    A's client area, "#" within it, rows joined by "/",
 *                    empty rows "-"
 *   PAINT, ERASE <window> <map>   the message, the places its DC draws on
 *   Q                the queue's messages follow
 * Run as the shell (boot-test case childupd: on 3.1 and with w16's USER,
 * the logs the same).
 */
#include <windows.h>

#define TK_REF "us56ref.h"
#include "tklog.h"

extern BOOL FAR PASCAL InitApp(HINSTANCE);

enum { A, C, D, G, NW };
static HWND hw[NW];
static HINSTANCE hi;
static int logon;

/** @brief A window's letter. */
static char letter(HWND h)
{
    int i;
    for (i = 0; i < NW; i++)
        if (hw[i] == h)
            return "ACDG"[i];
    return '?';
}

/**
 * @brief Logs a region or what a DC draws on, as places of A.
 * @param what the line's start
 * @param h    the window whose coordinates they are in
 * @param rgn  the region, or 0 for the DC
 * @param dc   the DC
 */
static void map(const char *what, HWND h, HRGN rgn, HDC dc)
{
    char b[300];
    int x, y, n, any = 0;
    n = wsprintf(b, "%s %c ", (LPSTR)what, letter(h));
    for (y = 0; y < 12; y++) {
        int s = n, hit = 0;
        for (x = 0; x < 20; x++) {
            POINT p;
            BOOL in;
            p.x = x * 10 + 5;
            p.y = y * 10 + 5;
            MapWindowPoints(hw[A], h, &p, 1);
            in = rgn ? PtInRegion(rgn, p.x, p.y) : PtVisible(dc, p.x, p.y);
            hit |= in;
            b[n++] = in ? '#' : '.';
        }
        if (!hit) {
            n = s;
            b[n++] = '-';
        }
        any |= hit;
        b[n++] = '/';
    }
    b[n - 1] = '\r';
    b[n++] = '\n';
    b[n] = 0;
    if (!any)
        wsprintf(b, "%s %c nothing\r\n", (LPSTR)what, letter(h));
    out(b);
}

/** @brief Every window's update region. */
static void regions(const char *what)
{
    int i;
    out(what);
    out("\r\n");
    for (i = 0; i < NW; i++) {
        HRGN r = CreateRectRgn(0, 0, 0, 0);
        if (GetUpdateRgn(hw[i], r, FALSE) != NULLREGION)
            map(" ", hw[i], r, 0);
        DeleteObject(r);
    }
}

/** @brief The windows' procedure. */
LRESULT CALLBACK __export us56_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    PAINTSTRUCT ps;
    switch (m) {
    case WM_ERASEBKGND:
        if (logon)
            map("ERASE", h, 0, (HDC)w);
        return TRUE;
    case WM_PAINT:
        BeginPaint(h, &ps);
        if (logon)
            map("PAINT", h, 0, ps.hdc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/** @brief Takes every message there is. */
static void pump(void)
{
    MSG m;
    while (PeekMessage(&m, 0, 0, 0, PM_REMOVE))
        DispatchMessage(&m);
}

/**
 * @brief One case.
 * @param name  its name
 * @param style A's further style
 * @param cs    C's further style
 * @param inv   what is invalidated: a = part of A (and its children under
 *              it), k = a part under C alone, e = the same without erasing, A = all of A, c = part
 *              of C, C = all of C, g = all of G, n = A alone (RDW_NOCHILDREN),
 *              r = a by RedrawWindow without RDW_ERASE, R = r with
 *              RDW_ALLCHILDREN, E = R with RDW_ERASE
 * @param upd   the windows updated in turn (A, C, D, G); c: C alone
 *              (RDW_UPDATENOW | RDW_NOCHILDREN), p: C drawn on by
 *              BeginPaint directly, s: C's RDW_ERASENOW, v: GetUpdateRect of C with erase
 */
static void run(const char *name, DWORD style, DWORD cs, const char *inv, const char *upd)
{
    static const RECT part = { 10, 30, 130, 50 }, cpart = { 0, 0, 40, 40 },
                      under = { 30, 60, 80, 80 };
    char b[40];
    PAINTSTRUCT ps;
    RECT r;
    hw[A] = CreateWindow("US56", "", WS_POPUP | WS_VISIBLE | style, 20, 20, 200, 120, 0, 0, hi, 0);
    hw[C] = CreateWindow("US56", "", WS_CHILD | WS_VISIBLE | cs, 20, 20, 80, 60, hw[A], (HMENU)1, hi, 0);
    hw[D] = CreateWindow("US56", "", WS_CHILD | WS_VISIBLE | cs, 110, 20, 60, 60, hw[A], (HMENU)2, hi, 0);
    hw[G] = CreateWindow("US56", "", WS_CHILD | WS_VISIBLE, 10, 10, 40, 30, hw[C], (HMENU)3, hi, 0);
    pump();
    wsprintf(b, "T %s\r\n", (LPSTR)name);
    out(b);
    logon = 1;
    for (; *inv; inv++)
        switch (*inv) {
        case 'a': InvalidateRect(hw[A], &part, TRUE); break;
        case 'e': InvalidateRect(hw[A], &part, FALSE); break;
        case 'A': InvalidateRect(hw[A], NULL, TRUE); break;
        case 'k': InvalidateRect(hw[A], &under, TRUE); break;
        case 'c': InvalidateRect(hw[C], &cpart, TRUE); break;
        case 'C': InvalidateRect(hw[C], NULL, TRUE); break;
        case 'g': InvalidateRect(hw[G], NULL, TRUE); break;
        case 'r': RedrawWindow(hw[A], &part, 0, RDW_INVALIDATE); break;
        case 'R': RedrawWindow(hw[A], &part, 0, RDW_INVALIDATE | RDW_ALLCHILDREN); break;
        case 'E': RedrawWindow(hw[A], &part, 0, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN); break;
        case 'n': RedrawWindow(hw[A], &part, 0, RDW_INVALIDATE | RDW_ERASE | RDW_NOCHILDREN); break;
        }
    regions("I");
    for (; *upd; upd++) {
        switch (*upd) {
        case 'A': UpdateWindow(hw[A]); break;
        case 'C': UpdateWindow(hw[C]); break;
        case 'D': UpdateWindow(hw[D]); break;
        case 'G': UpdateWindow(hw[G]); break;
        case 'c': RedrawWindow(hw[C], NULL, 0, RDW_UPDATENOW | RDW_NOCHILDREN); break;
        case 'p': BeginPaint(hw[C], &ps); EndPaint(hw[C], &ps); break;
        case 's': RedrawWindow(hw[C], NULL, 0, RDW_ERASENOW); break;
        case 'v': GetUpdateRect(hw[C], &r, TRUE); break;
        }
        wsprintf(b, "R %c", *upd);
        regions(b);
    }
    out("Q\r\n");
    pump();
    logon = 0;
    DestroyWindow(hw[A]);
    pump();
}

/** @brief The probe. @return 0 */
int __cdecl tmain(void)
{
    WNDCLASS wc;
    hi = (HINSTANCE)init_regs[5];
    InitApp(hi);
    wc.style = 0;
    wc.lpfnWndProc = us56_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = 0;
    wc.lpszMenuName = 0;
    wc.lpszClassName = "US56";
    RegisterClass(&wc);
    out("US56 start\r\n");
    run("queue", 0, 0, "a", "");
    run("parent", 0, 0, "a", "A");
    run("child", 0, 0, "a", "C");
    run("child-parent", 0, 0, "a", "CA");
    run("children-parent", 0, 0, "a", "CDA");
    run("grandchild", 0, 0, "a", "G");
    run("grandchild-parent", 0, 0, "a", "GA");
    run("grandchild-child-parent", 0, 0, "a", "GCA");
    run("more", 0, 0, "ac", "CA");
    run("allchild", 0, 0, "aC", "CA");
    run("noerase", 0, 0, "e", "CA");
    run("all", 0, 0, "A", "CA");
    run("alone", 0, 0, "n", "CA");
    run("alone-child", 0, 0, "nc", "CA");
    run("childonly", 0, 0, "c", "CA");
    run("gonly", 0, 0, "ng", "GA");
    run("gonly-c", 0, 0, "ng", "CA");
    run("under", 0, 0, "k", "CA");
    run("erasenow", 0, 0, "a", "sA");
    run("nochildren", 0, 0, "a", "cA");
    run("beginpaint", 0, 0, "a", "pA");
    run("getupdaterect", 0, 0, "a", "vA");
    run("clipsib", 0, WS_CLIPSIBLINGS, "a", "CA");
    run("clipchild", WS_CLIPCHILDREN, 0, "a", "CA");
    run("clipchild-c", WS_CLIPCHILDREN, 0, "ac", "CA");
    run("cclip", 0, WS_CLIPCHILDREN, "a", "CA");
    run("cclip-g", 0, WS_CLIPCHILDREN, "ag", "GA");
    run("rdw", 0, 0, "r", "A");
    run("rdw-all", 0, 0, "R", "A");
    run("rdw-cclip", 0, WS_CLIPCHILDREN, "r", "A");
    run("rdw-all-cclip", 0, WS_CLIPCHILDREN, "R", "A");
    run("rdw-alle-cclip", 0, WS_CLIPCHILDREN, "E", "A");
    run("rdw-all-clip", WS_CLIPCHILDREN, 0, "R", "A");
    run("alone-g", 0, 0, "ngc", "CA");
    out("US56 end\r\n");
    return 0;
}
