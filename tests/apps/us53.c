/**
 * @file us53.c
 * @brief Probe US53: popup menu widths with submenu items (user/menu.c
 *        layout_popup). Run as the shell under tests/scripts/input/
 *        popwidth.txt, which opens each popup and takes a screen.
 *
 * A window at 40,40 with four popups: A (a submenu item "Sub" alone), B
 * ("Sub" and "Two"), C ("Xx" and a submenu item "Long submenu name"), D
 * ("Three" alone, no submenu). TK.LOG gets each item's text width in the
 * system font (GetTextExtent, the mnemonic's & left out), so that the
 * screens' popup widths can be set against them. w16 drew US51's popup
 * (One, Sub, Two, Three) 4 pixels narrower than 3.1.
 */
#include <windows.h>

#define TK_REF "us53ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static const char *const texts[] = { "Sub", "Two", "Xx", "Long submenu name", "Three", 0 };

/** @brief The probe's task. @return 0 */
int __cdecl tmain(void)
{
    WNDCLASS wc;
    HINSTANCE hinst = (HINSTANCE)init_regs[5];
    HMENU bar, m, s;
    HWND hw;
    MSG msg;
    HDC dc;
    int i;
    char b[80];
    WaitEvent(0);
    InitApp(hinst);
    out("US53 start\r\n");
    wc.style = 0;
    wc.lpfnWndProc = DefWindowProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hinst;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US53";
    RegisterClass(&wc);
    bar = CreateMenu();
    s = CreatePopupMenu();
    AppendMenu(s, MF_STRING, 900, "S1");
    m = CreatePopupMenu();
    AppendMenu(m, MF_POPUP, (UINT)s, "Sub");
    AppendMenu(bar, MF_POPUP, (UINT)m, "&A");
    s = CreatePopupMenu();
    AppendMenu(s, MF_STRING, 901, "S1");
    m = CreatePopupMenu();
    AppendMenu(m, MF_POPUP, (UINT)s, "Sub");
    AppendMenu(m, MF_STRING, 101, "Two");
    AppendMenu(bar, MF_POPUP, (UINT)m, "&B");
    s = CreatePopupMenu();
    AppendMenu(s, MF_STRING, 902, "S1");
    m = CreatePopupMenu();
    AppendMenu(m, MF_STRING, 102, "Xx");
    AppendMenu(m, MF_POPUP, (UINT)s, "Long submenu name");
    AppendMenu(bar, MF_POPUP, (UINT)m, "&C");
    m = CreatePopupMenu();
    AppendMenu(m, MF_STRING, 103, "Three");
    AppendMenu(bar, MF_POPUP, (UINT)m, "&D");
    hw = CreateWindow("US53", "US53", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 400, 240,
                      NULL, bar, hinst, NULL);
    dc = GetDC(hw);
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    for (i = 0; texts[i]; i++) {
        wsprintf(b, "width %s %d\r\n", (LPSTR)texts[i],
                 LOWORD(GetTextExtent(dc, texts[i], lstrlen(texts[i]))));
        out(b);
    }
    ReleaseDC(hw, dc);
    out("US53 end\r\n");
    while (GetMessage(&msg, 0, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
