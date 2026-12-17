/**
 * @file us52.c
 * @brief Probe US52: a window's owned popups while it is minimised and
 *        restored (user/pos.c owned_popups_parent, user/defwnd.c
 *        WM_SHOWWINDOW). Run as the shell (boot-test case ownpopup).
 *
 * An overlapped window A owns two popups, P1 (shown) and P2 (shown, then
 * hidden by the program). A is minimised, then restored. TK.LOG gets each
 * WM_SHOWWINDOW the popups receive (wParam, lParam) and, after each step,
 * whether each popup is visible. Photoshop 4.0.1's palettes stayed up over
 * its icon on w16 (its icon looked a white square).
 */
#include <windows.h>

#define TK_REF "us52ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static HWND a, p1, p2;

/**
 * @brief The popups' procedure: WM_SHOWWINDOW logged, then DefWindowProc.
 * @param h the window @param m the message @param wp @param lp its parameters
 * @return DefWindowProc's answer
 */
LRESULT FAR PASCAL __export __loadds pop_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_SHOWWINDOW && (h == p1 || h == p2)) {
        char b[64];
        wsprintf(b, "%s SHOWWINDOW %u %ld\r\n", h == p1 ? "P1" : "P2", wp, lp);
        out(b);
    }
    return DefWindowProc(h, m, wp, lp);
}

/** @brief The popups' visibility logged. @param step its name */
static void vis(const char *step)
{
    char b[64];
    wsprintf(b, "%s: A %d P1 %d P2 %d\r\n", step, IsWindowVisible(a), IsWindowVisible(p1),
             IsWindowVisible(p2));
    out(b);
}

/** @brief The probe's task. @return 0 */
int __cdecl tmain(void)
{
    WNDCLASS wc;
    HINSTANCE hinst = (HINSTANCE)init_regs[5];
    MSG msg;
    WaitEvent(0);
    InitApp(hinst);
    out("US52 start\r\n");
    wc.style = 0;
    wc.lpfnWndProc = pop_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hinst;
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US52";
    RegisterClass(&wc);
    a = CreateWindow("US52", "A", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 300, 200, NULL, NULL, hinst, NULL);
    p1 = CreateWindow("US52", "P1", WS_POPUP | WS_CAPTION | WS_VISIBLE, 360, 40, 120, 80, a, NULL, hinst, NULL);
    p2 = CreateWindow("US52", "P2", WS_POPUP | WS_CAPTION | WS_VISIBLE, 360, 140, 120, 80, a, NULL, hinst, NULL);
    ShowWindow(p2, SW_HIDE);
    vis("made");
    out("A minimised\r\n");
    ShowWindow(a, SW_MINIMIZE);
    vis("minimised");
    out("A restored\r\n");
    ShowWindow(a, SW_RESTORE);
    vis("restored");
    out("US52 end\r\n");
    while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE))
        DispatchMessage(&msg);
    while (GetMessage(&msg, 0, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
