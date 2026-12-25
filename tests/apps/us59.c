/**
 * @file us59.c
 * @brief US59.EXE: disabled labels and buttons with several lines, tabs, no
 * prefix, centred, to the right, longer than their place, in the system font
 * and in Helv 8; then the same enabled. Each screen is saved as C:\US59_n.BMP
 * (tests/userscreens.sh with USERSCREENS_PROBE=US59).
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static int shot;
static char name[16] = "C:\\US59_00.BMP";

typedef struct { BITMAPINFOHEADER h; RGBQUAD pal[16]; } BMI16;

static void snap(void)
{
    int cx = GetSystemMetrics(SM_CXSCREEN), cy = GetSystemMetrics(SM_CYSCREEN), y;
    WORD stride = (WORD)(((cx * 4 + 31) / 32) * 4);
    HDC scr = GetDC(NULL), mem = CreateCompatibleDC(scr);
    HBITMAP bm = CreateCompatibleBitmap(scr, cx, cy), old;
    HGLOBAL hb = GlobalAlloc(GMEM_MOVEABLE, (DWORD)stride * 32);
    BYTE FAR *buf = (BYTE FAR *)GlobalLock(hb);
    static BMI16 bmi;
    BITMAPFILEHEADER fh;
    HFILE f;
    shot++;
    name[8] = (char)('0' + shot / 10);
    name[9] = (char)('0' + shot % 10);
    old = SelectObject(mem, bm);
    BitBlt(mem, 0, 0, cx, cy, scr, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    bmi.h.biSize = sizeof bmi.h;
    bmi.h.biWidth = cx;
    bmi.h.biHeight = cy;
    bmi.h.biPlanes = 1;
    bmi.h.biBitCount = 4;
    bmi.h.biSizeImage = 0;
    for (y = 0; y < cy; y++)
        bmi.h.biSizeImage += stride;
    f = _lcreat(name, 0);
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof fh + sizeof bmi;
    fh.bfSize = fh.bfOffBits + bmi.h.biSizeImage;
    fh.bfReserved1 = fh.bfReserved2 = 0;
    _llseek(f, fh.bfOffBits, 0);
    for (y = 0; y < cy; y += 32) {
        GetDIBits(scr, bm, y, 32, buf, (BITMAPINFO FAR *)&bmi, DIB_RGB_COLORS);
        _lwrite(f, buf, stride * 32);
    }
    _llseek(f, 0, 0);
    _lwrite(f, (LPCSTR)&fh, sizeof fh);
    _lwrite(f, (LPCSTR)&bmi, sizeof bmi);
    _lclose(f);
    GlobalUnlock(hb);
    GlobalFree(hb);
    DeleteObject(bm);
    DeleteDC(mem);
    ReleaseDC(NULL, scr);
}

static void pump(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    MSG msg;
    do {
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    } while ((long)(GetTickCount() - end) < 0);
}


static const struct { DWORD style; LPCSTR class, text; int cx, cy; } K[] = {
    { SS_LEFT, "STATIC", "(optional)\nDDE Application &Not Running:", 210, 36 },
    { SS_LEFT, "STATIC", "One long line of words that has to be wrapped to fit in here", 150, 60 },
    { SS_CENTER, "STATIC", "Centred\nin two &lines", 180, 40 },
    { SS_RIGHT, "STATIC", "To the right\nof &it", 180, 40 },
    { SS_LEFTNOWORDWRAP, "STATIC", "Not wrapped\nbut two lines and long too", 150, 40 },
    { SS_SIMPLE, "STATIC", "Simple &text\nand more", 180, 20 },
    { SS_LEFT | SS_NOPREFIX, "STATIC", "No &prefix\there", 180, 20 },
    { SS_LEFT, "STATIC", "A\ttab\r\nand &CR LF", 180, 40 },
    { SS_LEFT, "STATIC", "Cut off on the right, one line", 90, 16 },
    { SS_LEFT, "STATIC", "Cut off\nbelow", 90, 24 },
    { SS_LEFT, "STATIC", "&Plain:", 100, 20 },
    { BS_PUSHBUTTON, "BUTTON", "Two\nli&nes", 100, 40 },
    { BS_PUSHBUTTON, "BUTTON", "A long text on a small button", 100, 24 },
    { BS_CHECKBOX, "BUTTON", "Check\n&box", 120, 40 },
    { BS_GROUPBOX, "BUTTON", "&Group\tbox", 120, 40 },
};
int __cdecl tmain(void)
{
    WNDCLASS wc;
    HWND w, c;
    HFONT f;
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    int k, on, x, y, col, small;
    WaitEvent(0);
    InitApp(hi);
    f = CreateFont(-11, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, FF_SWISS, "Helv");
    wc.style = 0; wc.lpfnWndProc = DefWindowProc; wc.cbClsExtra = wc.cbWndExtra = 0; wc.hInstance = hi;
    wc.hIcon = 0; wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL; wc.lpszClassName = "US59";
    RegisterClass(&wc);
    SetCursorPos(639, 479);
    for (on = 0; on < 2; on++) for (small = 0; small < 2; small++) {
        w = CreateWindow("US59", "Labels", WS_OVERLAPPEDWINDOW, 0, 0, 640, 440, NULL, NULL, hi, NULL);
        for (k = 0, x = y = 10, col = 0; k < sizeof K / sizeof K[0]; k++) {
            c = CreateWindow(K[k].class, K[k].text, WS_CHILD | WS_VISIBLE | K[k].style | (on ? 0 : WS_DISABLED), x, y, K[k].cx, K[k].cy, w, (HMENU)(k + 1), hi, NULL);
            if (small) SendMessage(c, WM_SETFONT, (WPARAM)f, 0);
            y += K[k].cy + 10;
            if (++col == 7) { x = 320; y = 10; col = 0; }
        }
        ShowWindow(w, SW_SHOWNORMAL); UpdateWindow(w);
        pump(500);
        snap();
        DestroyWindow(w);
    }
    DeleteObject(f);
    return 0;
}
