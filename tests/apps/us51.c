/**
 * @file us51.c
 * @brief Probe US51: a cascading submenu tracked with real mouse input
 *        (user/menu.c: drag_to, to_level_at). Run as the shell under
 *        tests/scripts/input/submenu.txt (boot-test case submenu).
 *
 * A window at 40,40, 320 x 240, with a menu bar of one popup, "Menu":
 * One (101), Sub (a submenu: S1 201, S2 202), Two (102), Three (103). It
 * logs to TK.LOG every WM_MENUSELECT (the item and its flags; the close
 * as "MENUSELECT end") and WM_COMMAND. The script drags down from the
 * bar over One and Sub (its submenu opens) on to Two in the parent and
 * releases there; then clicks Menu, clicks Sub (the submenu stays up
 * after the release) and clicks S1. Reported on w16: the drag stopped
 * working in the parent once the submenu opened, and the click's release
 * closed the submenu.
 */
#include <windows.h>

#define TK_REF "us51ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

/**
 * @brief The window's procedure: menu messages logged.
 * @param h the window @param m the message @param wp @param lp its parameters
 * @return DefWindowProc's answer
 */
LRESULT FAR PASCAL __export __loadds wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char b[80];
    switch (m) {
    case WM_MENUSELECT:
        if (LOWORD(lp) == 0xFFFF && !HIWORD(lp))
            out("MENUSELECT end\r\n");
        else {
            wsprintf(b, "MENUSELECT %u flags %04X\r\n", wp, LOWORD(lp) & ~MF_HILITE);
            out(b);
        }
        break;
    case WM_COMMAND:
        wsprintf(b, "COMMAND %u\r\n", wp);
        out(b);
        return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}

/** @brief The probe's task. @return 0 */
int __cdecl tmain(void)
{
    WNDCLASS wc;
    HINSTANCE hinst = (HINSTANCE)init_regs[5];
    HMENU bar, pop, sub;
    HWND hw;
    MSG msg;
    WaitEvent(0);
    InitApp(hinst);
    out("US51 start\r\n");
    wc.style = 0;
    wc.lpfnWndProc = wnd_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hinst;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US51";
    RegisterClass(&wc);
    sub = CreatePopupMenu();
    AppendMenu(sub, MF_STRING, 201, "S1");
    AppendMenu(sub, MF_STRING, 202, "S2");
    pop = CreatePopupMenu();
    AppendMenu(pop, MF_STRING, 101, "One");
    AppendMenu(pop, MF_POPUP, (UINT)sub, "Sub");
    AppendMenu(pop, MF_STRING, 102, "Two");
    AppendMenu(pop, MF_STRING, 103, "Three");
    bar = CreateMenu();
    AppendMenu(bar, MF_POPUP, (UINT)pop, "Menu");
    hw = CreateWindow("US51", "US51", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 320, 240,
                      NULL, bar, hinst, NULL);
    (void)hw;
    while (GetMessage(&msg, 0, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
