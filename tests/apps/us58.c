/**
 * @file us58.c
 * @brief US58: a menu bar whose items are USER's own bitmaps by number
 * (MF_BITMAP with 0 to 5), plain above, each chosen in turn below, for a
 * screenshot (boot-test case menubits).
 */
#include <windows.h>

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
extern WORD __cdecl init_regs[7];

/** @brief The windows' procedure. */
LRESULT CALLBACK __export proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProc(h, m, w, l);
}

/** @brief The program. */
int __cdecl tmain(void)
{
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    WNDCLASS wc;
    MSG m;
    int i, on;
    BYTE *b = (BYTE *)&wc;
    WaitEvent(0);
    InitApp(hi);
    for (i = 0; i < sizeof wc; i++) b[i] = 0;
    wc.lpfnWndProc = proc;
    wc.hInstance = hi;
    wc.lpszClassName = "US58";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClass(&wc);
    for (i = 0; i < 6; i++)
        for (on = 0; on < 2; on++) {
            HMENU u = CreateMenu();
            char t[8];
            HWND h;
            t[0] = (char)('0' + i); t[1] = 0;
            AppendMenu(u, MF_BITMAP, 100, (LPSTR)(DWORD)i);
            AppendMenu(u, MF_STRING, 101, "Text");
            h = CreateWindow("US58", t, WS_OVERLAPPED | WS_CAPTION | WS_VISIBLE, i * 104, on * 100, 100, 80, 0, u, hi, NULL);
            UpdateWindow(h);
            if (on) HiliteMenuItem(h, u, 0, MF_BYPOSITION | MF_HILITE);
        }
    while (GetMessage(&m, 0, 0, 0)) DispatchMessage(&m);
    return 0;
}
