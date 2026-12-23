/*
 * gd17.c - the screen read back, round after round (ARCHITECTURE.md 11.4):
 * a window's pixels copied with BitBlt from its DC (or from the screen DC)
 * into a memory bitmap and read with GetDIBits as a 4-bit DIB in bands of
 * at most 16K, the way probe US46 hashes its frame after each case; then
 * the same bitmap as an 8-bit DIB in one call (lines across 64K).
 *
 * w16's VGA.DRV took three to five times 3.1's time over it (GetDIBits
 * tested each pixel's bit in each plane; BitBlt from a place off a byte
 * boundary checked each source byte against the segment's limit): US46,
 * which reads its frame back after each of its 23 cases, went quiet for
 * more than two seconds at a time, and the tests, which end a run when
 * its log has not changed for two seconds, took it as stopped.
 *
 * Run as the shell (boot-test case gdiread: on 3.1, with w16's GDI and
 * VGA.DRV on 3.1, and on w16's tree), the log compared with 3.1's. Each
 * round makes a window of the next size and place, paints its client area
 * (a stripe of each of 16 colours, solid and dithered, and a hatch) and
 * reads the client area back; the lines:
 *   R <n> <cx>x<cy> <src> h=<hash> [h8=<hash>]
 *                    round n, the client area's size, the DC read (c the
 *                    window's, s the screen's), the hash of the 4-bit
 *                    DIB's pixels (the bytes holding pixels: not the
 *                    padding), of the 8-bit DIB's (the large rounds)
 *   M <dx>,<dy> h=<hash>  a window's client area copied onto itself, moved
 *                    by dx, dy, through a clip region of four rectangles
 *                    (two bands of two), then read back
 *   ~H end ...       GDI's free resources and its heap's free bytes, before
 *                    and after the rounds (not compared)
 *   S gdi kept|lost  the heap's free bytes after the rounds against before:
 *                    lost when 600 fewer (3.1 takes 354 in the first
 *                    rounds, w16 280, then no more; GetFreeSystemResources
 *                    counts whole kilobytes, so a few bytes can be 2%)
 *   ~T <ms>          the time the read-backs took (not compared)
 *   GD17 end         every round done
 * The first 16 rounds' 4-bit DIBs are also written to C:\GD17-NN.BMP.
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];
extern void __cdecl log_write(const char FAR *buf, WORD len);
extern WORD __cdecl __far get_ahincr(void);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
DWORD WINAPI GetHeapSpaces(HMODULE);    /* KERNEL.138: free low, total high */

static void out(const char FAR *s)
{
    WORD n = 0;
    while (s[n])
        n++;
    log_write(s, n);
}

static HINSTANCE hi;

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

static long FAR PASCAL wproc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r, q;
        HBRUSH b;
        int i;
        HDC dc = BeginPaint(hw, &ps);
        GetClientRect(hw, &r);
        /* every colour, solid and dithered, so that the hash sees each
           plane */
        for (i = 0; i < 16; i++) {
            b = CreateSolidBrush(RGB((i & 1) * 255, (i & 2) * 127, (i & 4) * 63 + (i & 8) * 7));
            q.left = r.right * i / 16;
            q.right = r.right * (i + 1) / 16;
            q.top = 0;
            q.bottom = r.bottom / 2;
            FillRect(dc, &q, b);
            DeleteObject(b);
        }
        b = CreateHatchBrush(HS_DIAGCROSS, RGB(0, 0, 128));
        q.left = 3;
        q.top = r.bottom / 2 + 3;
        q.right = r.right - 5;
        q.bottom = r.bottom - 2;
        FillRect(dc, &q, b);
        DeleteObject(b);
        EndPaint(hw, &ps);
        return 0;
    }
    return DefWindowProc(hw, msg, wp, lp);
}

static DWORD hashb(DWORD hsh, BYTE FAR *p, WORD n)
{
    while (n--)
        hsh = ((hsh << 5) | (hsh >> 27)) ^ *p++;
    return hsh;
}

static DWORD tall;

/* hw's client area: BitBlt into a memory bitmap, then GetDIBits (US46's
   pixels()); h8: the 8-bit DIB's hash as well */
static DWORD readback(HWND hw, int scr, int dump, DWORD *h8)
{
    RECT cr;
    POINT o;
    int cx, cy, y, rows;
    HDC wdc, mdc;
    HBITMAP bm, old;
    struct { BITMAPINFOHEADER h; RGBQUAD q[256]; } bi;
    WORD stride, used;
    HGLOBAL g;
    BYTE FAR *buf;
    DWORD hall = 0x811C9DC5UL, t0 = GetTickCount();
    HFILE f = HFILE_ERROR;

    GetClientRect(hw, &cr);
    o.x = o.y = 0;
    ClientToScreen(hw, &o);
    cx = cr.right;
    cy = cr.bottom;
    wdc = scr ? GetDC(NULL) : GetDC(hw);
    mdc = CreateCompatibleDC(wdc);
    bm = CreateCompatibleBitmap(wdc, cx, cy);
    old = SelectObject(mdc, bm);
    BitBlt(mdc, 0, 0, cx, cy, wdc, scr ? o.x : 0, scr ? o.y : 0, SRCCOPY);
    SelectObject(mdc, old);
    ReleaseDC(scr ? NULL : hw, wdc);
    stride = (WORD)((cx * 4 + 31) / 32 * 4);
    used = (cx * 4 + 7) / 8;
    rows = (int)(16384U / stride);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)(stride * rows));
    buf = (BYTE FAR *)GlobalLock(g);
    {
        BYTE FAR *z = (BYTE FAR *)&bi;
        for (y = 0; y < (int)sizeof bi; y++)
            z[y] = 0;
    }
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = cx;
    bi.h.biHeight = cy;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 4;
    if (dump) {
        BITMAPFILEHEADER fh;
        char fn[20];
        wsprintf(fn, "C:\\GD17-%02d.BMP", dump - 1);
        f = _lcreat(fn, 0);
        fh.bfType = 0x4D42;
        fh.bfSize = sizeof fh + sizeof bi.h + 16 * sizeof(RGBQUAD);
        for (y = 0; y < cy; y++)
            fh.bfSize += stride;
        fh.bfReserved1 = fh.bfReserved2 = 0;
        fh.bfOffBits = sizeof fh + sizeof bi.h + 16 * sizeof(RGBQUAD);
        _lwrite(f, (LPCSTR)&fh, sizeof fh);
        _lwrite(f, (LPCSTR)&bi, sizeof bi.h + 16 * sizeof(RGBQUAD));
    }
    /* bottom-up, in bands */
    for (y = 0; y < cy; y += rows) {
        int n = cy - y < rows ? cy - y : rows, k;
        GetDIBits(mdc, bm, y, n, buf, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS);
        for (k = 0; k < n; k++)
            hall = hashb(hall, buf + (WORD)k * stride, used);
        if (f != HFILE_ERROR)
            _lwrite(f, (LPCSTR)buf, stride * n);
    }
    if (f != HFILE_ERROR) {
        _llseek(f, sizeof(BITMAPFILEHEADER), 0);
        _lwrite(f, (LPCSTR)&bi, sizeof bi.h + 16 * sizeof(RGBQUAD));
        _lclose(f);
    }
    GlobalUnlock(g);
    GlobalFree(g);
    if (h8) {
        /* 8 bits, every line at once: a block over 64K, lines across
           its segments */
        WORD s8 = (WORD)((cx + 3) & ~3), sel, ah = get_ahincr();
        DWORD size = 0, off = 0;
        for (y = 0; y < cy; y++)
            size += s8;
        *h8 = 0x811C9DC5UL;
        bi.h.biBitCount = 8;
        bi.h.biSizeImage = 0;
        g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size);
        buf = (BYTE FAR *)GlobalLock(g);
        sel = SELECTOROF(buf);
        GetDIBits(mdc, bm, 0, cy, buf, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS);
        for (y = 0; y < cy; y++, off += s8) {
            /* the line's bytes, a piece in each segment */
            WORD left = (WORD)cx, at = (WORD)off;
            WORD seg = (WORD)(off >> 16);
            while (left) {
                WORD k = at ? (WORD)(0 - at) : 0xFFFF;
                if (k > left)
                    k = left;
                *h8 = hashb(*h8, (BYTE FAR *)MAKELP(sel + seg * ah, at), k);
                left -= k;
                at += k;
                if (!at)
                    seg++;
            }
        }
        GlobalUnlock(g);
        GlobalFree(g);
    }
    DeleteDC(mdc);
    DeleteObject(bm);
    tall += GetTickCount() - t0;
    return hall;
}

int __cdecl tmain(void)
{
    WNDCLASS wc;
    char b[80];
    int i;
    WORD gdi0, gdi1, free0, free1;
    static const short sz[][2] = {
        { 500, 360 }, { 320, 200 }, { 600, 440 }, { 124, 78 }, { 498, 302 }, { 560, 420 },
        { 10, 10 }, { 256, 254 },
    };
    hi = (HINSTANCE)init_regs[5];
    InitApp(hi);
    out("GD17 start\r\n");
    /* (where US46 keeps the pointer) */
    SetCursorPos(639, 479);
    wc.style = 0;
    wc.lpfnWndProc = wproc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "GD17";
    RegisterClass(&wc);
    pump(10);
    gdi0 = GetFreeSystemResources(GFSR_GDIRESOURCES);
    free0 = LOWORD(GetHeapSpaces(GetModuleHandle("GDI")));
    for (i = 0; i < 48; i++) {
        /* each size at eight places, every x mod 8 among them: from the
           window's DC, then from the screen's */
        int k = i % (sizeof sz / sizeof sz[0]), scr = (i / 8) & 1;
        HWND hw = CreateWindow("GD17", "GD17", WS_OVERLAPPEDWINDOW | WS_VISIBLE, (i * 7) % 40,
                               (i * 5) % 30, sz[k][0], sz[k][1], 0, 0, hi, NULL);
        DWORD h, h8;
        RECT cr;
        UpdateWindow(hw);
        pump(20);
        h = readback(hw, scr, i < 16 ? i + 1 : 0, k == 2 || k == 5 ? &h8 : NULL);
        GetClientRect(hw, &cr);
        wsprintf(b, "R %d %dx%d %c h=%08lX", i, cr.right, cr.bottom, scr ? 's' : 'c', h);
        out(b);
        if (k == 2 || k == 5) {
            wsprintf(b, " h8=%08lX", h8);
            out(b);
        }
        out("\r\n");
        DestroyWindow(hw);
        pump(5);
    }
    /* the screen copied onto itself through a clip region of several
       rectangles, two to a band (a window's bits moved, as USER does),
       in eight directions, by an odd number of pixels and by whole bytes */
    {
        static const short mv[][2] = {
            { 13, 0 }, { -13, 0 }, { 0, 11 }, { 0, -11 }, { 21, 9 }, { -21, -9 },
            { 16, -24 }, { -16, 24 },
        };
        HWND hw = CreateWindow("GD17", "GD17", WS_POPUP | WS_VISIBLE, 40, 40, 400, 300, 0, 0, hi,
                               NULL);
        for (i = 0; i < (int)(sizeof mv / sizeof mv[0]); i++) {
            HDC dc;
            HRGN a, b2;
            DWORD h;
            InvalidateRect(hw, NULL, TRUE);
            UpdateWindow(hw);
            dc = GetDC(hw);
            /* four blocks: two bands of two, apart by gaps narrower than
               the move */
            a = CreateRectRgn(20, 20, 190, 140);
            b2 = CreateRectRgn(198, 20, 380, 140);
            CombineRgn(a, a, b2, RGN_OR);
            DeleteObject(b2);
            b2 = CreateRectRgn(20, 146, 190, 280);
            CombineRgn(a, a, b2, RGN_OR);
            DeleteObject(b2);
            b2 = CreateRectRgn(198, 146, 380, 280);
            CombineRgn(a, a, b2, RGN_OR);
            DeleteObject(b2);
            SelectClipRgn(dc, a);
            DeleteObject(a);
            BitBlt(dc, 20 + mv[i][0], 20 + mv[i][1], 360, 260, dc, 20, 20, SRCCOPY);
            ReleaseDC(hw, dc);
            h = readback(hw, 0, 0, NULL);
            wsprintf(b, "M %d,%d h=%08lX\r\n", mv[i][0], mv[i][1], h);
            out(b);
        }
        DestroyWindow(hw);
        pump(5);
    }
    gdi1 = GetFreeSystemResources(GFSR_GDIRESOURCES);
    free1 = LOWORD(GetHeapSpaces(GetModuleHandle("GDI")));
    wsprintf(b, "~H end %u%% %u -> %u%% %u\r\n", gdi0, free0, gdi1, free1);
    out(b);
    wsprintf(b, "S gdi %s\r\n~T %ld\r\n", (LPSTR)(free1 + 600 >= free0 ? "kept" : "lost"), tall);
    out(b);
    out("GD17 end\r\n");
    return 0;
}
