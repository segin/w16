/**
 * @file blank.c
 * @brief SCRNSAVE.SCR, the "Blank Screen" saver: a black screen until a
 * key, a button or the mouse. It stands alone (no Setup, no password, not
 * on scrnsave.c), as Windows 3.1's.
 *
 * Observed on 3.1's (tests/scripts/ss/blank.txt): /s, a topmost black
 * window over the screen, "Default Screen Saver" its class and its title;
 * anything else, a message that there are no options. A second one while
 * one runs ends at once, as does the saver when another program becomes
 * active; mouse moves of up to 3 pixels, across and down together, are
 * let pass (a clean-room description of 3.1's).
 * Not done: what 3.1's does with an IWLIB.DLL (a third party's saver kit)
 * when there is one: how its functions are called is not known.
 */
#include <windows.h>
#include "blank.h"

static POINT first;                     /* where the pointer was */

/** @brief The black window. */
LRESULT FAR PASCAL __export DefaultProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    POINT p;
    switch (msg) {
    case WM_CREATE:
        GetCursorPos(&first);
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    case WM_ACTIVATE:
    case WM_ACTIVATEAPP:
        if (!wp)
            PostMessage(w, WM_CLOSE, 0, 0);
        break;
    case WM_SETCURSOR:
        SetCursor(NULL);
        return 0;
    case WM_MOUSEMOVE:
        GetCursorPos(&p);
        p.x -= first.x;
        p.y -= first.y;
        if ((p.x < 0 ? -p.x : p.x) + (p.y < 0 ? -p.y : p.y) > 3)
            PostMessage(w, WM_CLOSE, 0, 0);
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_CHAR:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        PostMessage(w, WM_CLOSE, 0, 0);
        break;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/** @brief The saver. @return 0 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char title[40], text[80];
    WNDCLASS wc;
    HWND w;
    MSG m;
    (void)show;
    if (prev)
        return 0;
    LoadString(inst, IDS_TITLE, title, sizeof title);
    while (*cmd == ' ')
        cmd++;
    if ((*cmd != '/' && *cmd != '-') || (cmd[1] | 0x20) != 's') {
        LoadString(inst, IDS_NOOPTIONS, text, sizeof text);
        MessageBox(GetActiveWindow(), text, title, MB_OK | MB_ICONEXCLAMATION);
        return 0;
    }
    wc.style = 0;
    wc.lpfnWndProc = DefaultProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = inst;
    wc.hIcon = NULL;
    wc.hCursor = NULL;
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = title;
    if (!RegisterClass(&wc))
        return 0;
    w = CreateWindowEx(WS_EX_TOPMOST, title, title, WS_POPUP | WS_VISIBLE, 0, 0,
                       GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, inst, NULL);
    if (!w)
        return 0;
    SetCursor(NULL);
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return 0;
}
