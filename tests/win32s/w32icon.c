/**
 * @file w32icon.c
 * @brief W32ICON.EXE, a Win32 probe of LoadIconA's choice of image and a
 *        class icon shown minimised (USER32's res.c: group_pick,
 *        icon_from_image).
 *
 * Its icon (tests/win32s/mkw32icon.py) holds three 32 x 32 images, each
 * its own colour in the middle: monochrome black, 16 colours red, 256
 * colours green. The probe registers a class with LoadIconA's icon, draws
 * that icon with DrawIcon in a window at 100,100 and makes a second
 * window of the class minimised; C:\W32ICON.LOG gets the colour of the
 * drawn icon's middle and of its transparent corner (GetPixel) and the
 * display's depth. The screen shows the minimised one. Reported:
 * Photoshop 4.0.1 minimised showed a white square on w16's Win32s.
 */
#include <windows.h>

/** @brief A line appended to C:\W32ICON.LOG. @param s the line */
static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32ICON.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    WriteFile(f, "\r\n", 2, &n, NULL);
    CloseHandle(f);
}

static HICON icon;

/**
 * @brief The windows' procedure: the icon drawn in the normal one.
 * @param h the window @param m the message @param wp @param lp its parameters
 * @return DefWindowProc's answer
 */
static LRESULT CALLBACK w32icon_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT && !IsIconic(h)) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        DrawIcon(dc, 10, 10, icon);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

void w32iconmain(void)
{
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HWND w, wm;
    HDC dc;
    MSG msg;
    char b[96];
    icon = LoadIconA(hi, MAKEINTRESOURCEA(1));
    wsprintfA(b, "LoadIconA %s", icon ? "an icon" : "none");
    put(b);
    wc.style = 0;
    wc.lpfnWndProc = w32icon_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = icon;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "W32ICON";
    RegisterClassA(&wc);
    w = CreateWindowA("W32ICON", "Drawn", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 200, 100,
                      NULL, NULL, hi, NULL);
    wm = CreateWindowA("W32ICON", "W32ICON", WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_MINIMIZE,
                       300, 100, 200, 100, NULL, NULL, hi, NULL);
    (void)wm;
    UpdateWindow(w);
    dc = GetDC(w);
    {
        COLORREF mid = GetPixel(dc, 10 + 16, 10 + 16), corner = GetPixel(dc, 10 + 2, 10 + 2);
        wsprintfA(b, "display %d bits; middle %06lX corner %06lX",
                  GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES),
                  (DWORD)mid, (DWORD)corner);
        put(b);
    }
    ReleaseDC(w, dc);
    put("end");
    while (GetMessageA(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    ExitProcess(0);
}
