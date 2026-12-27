/**
 * @file dspeed.c
 * @brief DSPEED.EXE, a test program: how long a display driver takes for what
 * programs draw most, to the screen, in C:\DSPEED.LOG: the operation,
 * microseconds each. Every one runs for half a second or more
 * (tests/dspeed.sh). At the end Windows ends.
 */
#include <windows.h>

static HDC dc, mem, mono;
static HBITMAP bmp, mbmp;
static HBRUSH solid, dither_, hatch;
static HICON icon;
static HWND wnd;
static HFILE lf;
static HFONT fixed_;
static int cx, cy;
static char text[] = "The quick brown fox jumps over the lazy dog, 0123456789";

static void fill_big(int i) { SelectObject(dc, solid); PatBlt(dc, i & 7, 0, 400, 300, PATCOPY); }
static void fill_small(int i) { SelectObject(dc, solid); PatBlt(dc, 40 + (i & 63), 50, 13, 11, PATCOPY); }
static void fill_white(int i) { PatBlt(dc, i & 7, 0, 400, 300, WHITENESS); }
static void fill_dither(int i) { SelectObject(dc, dither_); PatBlt(dc, i & 7, 0, 400, 300, PATCOPY); }
static void fill_hatch(int i) { SelectObject(dc, hatch); PatBlt(dc, i & 7, 0, 400, 300, PATCOPY); }
static void invert(int i) { PatBlt(dc, i & 7, 0, 400, 300, DSTINVERT); }
static void scroll_up(int i) { (void)i; BitBlt(dc, 0, 0, 400, 300, dc, 0, 16, SRCCOPY); }
static void move_any(int i) { BitBlt(dc, 3 + (i & 3), 0, 400, 300, dc, 0, 5, SRCCOPY); }
static void put(int i) { BitBlt(dc, i & 7, 0, 200, 150, mem, 0, 0, SRCCOPY); }
static void get(int i) { BitBlt(mem, 0, 0, 200, 150, dc, i & 7, 0, SRCCOPY); }
static void put_mono(int i) { BitBlt(dc, i & 7, 0, 200, 150, mono, 0, 0, SRCCOPY); }
static void put_and(int i) { BitBlt(dc, i & 7, 0, 32, 32, mono, 0, 0, SRCAND); }
static void put_xor(int i) { BitBlt(dc, i & 7, 0, 32, 32, mem, 0, 0, SRCINVERT); }
static void draw_icon(int i) { DrawIcon(dc, 40 + (i & 63), 60, icon); }
static void text_opaque(int i) { SetBkMode(dc, OPAQUE); TextOut(dc, 10 + (i & 7), 100, text, sizeof text - 1); }
static void text_clear(int i) { SetBkMode(dc, TRANSPARENT); TextOut(dc, 10 + (i & 7), 100, text, sizeof text - 1); }
static void text_fixed(int i)
{
    HFONT o = SelectObject(dc, fixed_);
    SetBkMode(dc, OPAQUE);
    TextOut(dc, i & 7, 100, text, sizeof text - 1);
    SelectObject(dc, o);
}
static void line_h(int i) { MoveTo(dc, 0, i % 300); LineTo(dc, 400, i % 300); }
static void line_v(int i) { MoveTo(dc, i % 400, 0); LineTo(dc, i % 400, 300); }
static void line_any(int i) { MoveTo(dc, 0, i % 300); LineTo(dc, 400, 300 - i % 300); }
static void window(int i)
{
    (void)i;
    InvalidateRect(wnd, NULL, TRUE);
    RedrawWindow(wnd, NULL, 0, RDW_FRAME | RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
}

static const struct { const char *name; void (*fn)(int); } ops[] = {
    { "fill 400x300", fill_big }, { "fill 13x11", fill_small }, { "white 400x300", fill_white },
    { "dither 400x300", fill_dither }, { "hatch 400x300", fill_hatch }, { "invert 400x300", invert },
    { "scroll 400x300", scroll_up }, { "move 400x300", move_any }, { "bitmap 200x150", put },
    { "read 200x150", get }, { "mono 200x150", put_mono }, { "and 32x32", put_and }, { "xor 32x32", put_xor },
    { "icon", draw_icon }, { "text opaque", text_opaque }, { "text transparent", text_clear },
    { "text fixed", text_fixed }, { "line level", line_h }, { "line upright", line_v }, { "line slanted", line_any },
    { "window", window }
};

static void out(const char *s) { _lwrite(lf, s, lstrlen(s)); }

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char line[80];
    WNDCLASS wc;
    MSG m;
    DWORD t0, t, n;
    int i, k, j;
    (void)prev; (void)cmd; (void)show;
    wc.style = 0; wc.lpfnWndProc = DefWindowProc; wc.cbClsExtra = wc.cbWndExtra = 0; wc.hInstance = inst;
    wc.hIcon = 0; wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.hbrBackground = COLOR_WINDOW + 1;
    wc.lpszMenuName = NULL; wc.lpszClassName = "dspeed";
    RegisterClass(&wc);
    cx = GetSystemMetrics(SM_CXSCREEN); cy = GetSystemMetrics(SM_CYSCREEN);
    wnd = CreateWindow("dspeed", "Speed", WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_VSCROLL, 100, 60, 420, 330, NULL, NULL, inst, NULL);
    t0 = GetTickCount();                /* (the others have come up) */
    while (GetTickCount() - t0 < 8000)
        if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
    BringWindowToTop(wnd);
    UpdateWindow(wnd);
    dc = GetDC(wnd);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, 200, 150);
    SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, 200, 150, dc, 0, 0, SRCCOPY);
    icon = LoadIcon(NULL, IDI_EXCLAMATION);
    DrawIcon(mem, 0, 0, icon);
    DrawIcon(mem, 100, 60, icon);
    mono = CreateCompatibleDC(dc);
    mbmp = CreateBitmap(200, 150, 1, 1, NULL);
    SelectObject(mono, mbmp);
    BitBlt(mono, 0, 0, 200, 150, mem, 0, 0, SRCCOPY);
    solid = CreateSolidBrush(RGB(0, 0, 128));
    dither_ = CreateSolidBrush(RGB(100, 150, 90));
    hatch = CreateHatchBrush(HS_DIAGCROSS, RGB(255, 0, 0));
    fixed_ = GetStockObject(SYSTEM_FIXED_FONT);
    lf = _lcreat("C:\\DSPEED.LOG", 0);
    wsprintf(line, "screen %dx%dx%d\r\n", cx, cy, GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES));
    out(line);
    for (i = 0; i < sizeof ops / sizeof ops[0]; i++) {
        for (n = 0, k = 1, t0 = GetTickCount(); (t = GetTickCount() - t0) < 500; n += k)
            for (j = 0; j < k; j++) ops[i].fn((int)n + j);
        t = t * 1000 / n;
        wsprintf(line, "%-18s %lu\r\n", (LPSTR)ops[i].name, t);
        out(line);
    }
    _lclose(lf);
    ReleaseDC(wnd, dc);
    ExitWindows(0, 0);
    return 0;
}
