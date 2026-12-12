/*
 * w32an.c - W32AN.EXE, a Win32 probe of Win32s's COMCTL32 animation
 * control (ARCHITECTURE.md 12.23a): two clips it writes itself (C:\A1.AVI,
 * 3 frames of 20x12, uncompressed; C:\A2.AVI, the same frames in RLE8),
 * opened in three controls (one plain, one ACS_CENTER in a bigger box,
 * one ACS_TRANSPARENT) and shown at their second frame. C:\W32AN.LOG gets
 * the answers and notifications; C:\W32AN.PIX the controls' pixels read
 * off the screen.
 */
#include <windows.h>
#include <commctrl.h>

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32AN.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

static void line(const char *what, DWORD v)
{
    char b[96];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

/* ---- the clips ---- */

#define W 20
#define H 12
#define NF 3

static BYTE clip[8192];
static int at;

static void b32(DWORD v)
{
    clip[at++] = (BYTE)v;
    clip[at++] = (BYTE)(v >> 8);
    clip[at++] = (BYTE)(v >> 16);
    clip[at++] = (BYTE)(v >> 24);
}

static void tag(const char *s)
{
    clip[at++] = s[0];
    clip[at++] = s[1];
    clip[at++] = s[2];
    clip[at++] = s[3];
}

static int open_chunk(const char *t)
{
    int k;
    tag(t);
    k = at;
    b32(0);
    return k;
}

static void close_chunk(int k)
{
    DWORD n = at - k - 4;
    clip[k] = (BYTE)n;
    clip[k + 1] = (BYTE)(n >> 8);
    clip[k + 2] = (BYTE)(n >> 16);
    clip[k + 3] = (BYTE)(n >> 24);
    if (at & 1)
        clip[at++] = 0;
}

/* frame f's pixel at x, y (y from the top): a square that moves right on
   a background of colour 1, a border of 2 */
static BYTE pix(int f, int x, int y)
{
    if (x == 0 || y == 0 || x == W - 1 || y == H - 1)
        return 2;
    if (x >= 3 + f * 4 && x < 8 + f * 4 && y >= 3 && y < 8)
        return 3;
    return 1;
}

static void write_clip(const char *name, int rle)
{
    int riff, hdrl, avih, strl, strh, strf, movi, ch, f, x, y, k, idx, fo[NF], fl[NF];
    static const BYTE pal[4][3] = { { 0, 0, 0 }, { 0, 128, 128 }, { 255, 255, 255 }, { 255, 0, 0 } };
    HANDLE fh;
    DWORD n;
    at = 0;
    riff = open_chunk("RIFF");
    tag("AVI ");
    hdrl = open_chunk("LIST");
    tag("hdrl");
    avih = open_chunk("avih");
    b32(200000);                        /* microseconds a frame */
    b32(0); b32(0); b32(0x10);          /* rate, padding, flags (has index: none here) */
    b32(NF); b32(0); b32(1); b32(0);    /* frames, initial, streams, buffer */
    b32(W); b32(H);
    b32(0); b32(0); b32(0); b32(0);
    close_chunk(avih);
    strl = open_chunk("LIST");
    tag("strl");
    strh = open_chunk("strh");
    tag("vids");
    tag(rle ? "RLE " : "DIB ");
    b32(0); b32(0); b32(0);             /* flags, priority+language, initial frames */
    b32(1); b32(5);                     /* scale, rate: 5 a second */
    b32(0); b32(NF); b32(0); b32(0xFFFFFFFFUL); b32(0);
    b32(0); b32(0);                     /* the frame rectangle */
    close_chunk(strh);
    strf = open_chunk("strf");
    b32(40); b32(W); b32(H);
    clip[at++] = 1; clip[at++] = 0;     /* planes */
    clip[at++] = 8; clip[at++] = 0;     /* bits */
    b32(rle ? BI_RLE8 : BI_RGB);
    b32(0); b32(0); b32(0); b32(4); b32(0);
    for (k = 0; k < 4; k++) {
        clip[at++] = pal[k][2];
        clip[at++] = pal[k][1];
        clip[at++] = pal[k][0];
        clip[at++] = 0;
    }
    close_chunk(strf);
    close_chunk(strl);
    close_chunk(hdrl);
    movi = open_chunk("LIST");
    tag("movi");
    for (f = 0; f < NF; f++) {
        ch = open_chunk(rle ? "00dc" : "00db");
        fo[f] = ch - 4 - (movi + 4);    /* (from the 'movi' tag) */
        for (y = H - 1; y >= 0; y--) {  /* (bottom-up) */
            if (rle) {
                /* runs of equal pixels, a row at a time */
                x = 0;
                while (x < W) {
                    int r = 1;
                    while (x + r < W && pix(f, x + r, y) == pix(f, x, y) && r < 255)
                        r++;
                    clip[at++] = (BYTE)r;
                    clip[at++] = pix(f, x, y);
                    x += r;
                }
                clip[at++] = 0;
                clip[at++] = 0;         /* end of the row */
            } else {
                for (x = 0; x < (W + 3) / 4 * 4; x++)
                    clip[at++] = x < W ? pix(f, x, y) : 0;
            }
        }
        if (rle) {
            clip[at++] = 0;
            clip[at++] = 1;             /* end of the frame */
        }
        fl[f] = at - ch - 4;
        close_chunk(ch);
    }
    close_chunk(movi);
    idx = open_chunk("idx1");
    for (f = 0; f < NF; f++) {
        tag(rle ? "00dc" : "00db");
        b32(0x10);                      /* AVIIF_KEYFRAME */
        b32(fo[f]);
        b32(fl[f]);
    }
    close_chunk(idx);
    close_chunk(riff);
    fh = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(fh, clip, at, &n, NULL);
    CloseHandle(fh);
}

static HWND an[3];

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COMMAND && (HWND)l) {
        char b[64];
        wsprintfA(b, "command %d %d\r\n", (int)LOWORD(w), (int)HIWORD(w));
        put(b);
        return 0;
    }
    if (m == WM_TIMER && w == 9) {
        /* the controls' pixels, a line a row, each control after the last */
        HDC dc = GetDC(NULL);
        HANDLE f = CreateFileA("C:\\W32AN.PIX", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        char b[16];
        DWORD n;
        int i, x, y;
        KillTimer(h, 9);
        for (i = 0; i < 3; i++) {
            RECT r;
            GetWindowRect(an[i], &r);
            for (y = r.top - 1; y < r.bottom + 1; y++) {
                for (x = r.left - 1; x < r.right + 1; x++) {
                    wsprintfA(b, "%06lX ", GetPixel(dc, x, y) & 0xFFFFFFUL);
                    WriteFile(f, b, 7, &n, NULL);
                }
                WriteFile(f, "\r\n", 2, &n, NULL);
            }
            WriteFile(f, "\r\n", 2, &n, NULL);
        }
        CloseHandle(f);
        ReleaseDC(NULL, dc);
        put("an.pixels\r\n");
        return 0;
    }
    if (m == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

void w32anmain(void)
{
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HWND w;
    MSG msg;
    RECT r;
    char b[96];
    int i;
    static const DWORD st[3] = { 0, ACS_CENTER, ACS_TRANSPARENT };
    static const char *const files[3] = { "C:\\A1.AVI", "C:\\A1.AVI", "C:\\A2.AVI" };

    CloseHandle(CreateFileA("C:\\W32AN.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    InitCommonControls();
    write_clip("C:\\A1.AVI", 0);
    write_clip("C:\\A2.AVI", 1);
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "W32AN";
    RegisterClassA(&wc);
    w = CreateWindowA("W32AN", "W32AN", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 300, NULL, NULL, hi, NULL);
    for (i = 0; i < 3; i++) {
        an[i] = CreateWindowExA(0, ANIMATE_CLASSA, NULL, WS_CHILD | WS_VISIBLE | st[i], 20 + i * 120, 20, 80, 50, w,
                                (HMENU)(100 + i), hi, NULL);
        wsprintfA(b, "an%d.create", i);
        line(b, an[i] != 0);
        wsprintfA(b, "an%d.style", i);
        line(b, GetWindowLongA(an[i], GWL_STYLE));
        wsprintfA(b, "an%d.open", i);
        line(b, SendMessageA(an[i], ACM_OPENA, 0, (LPARAM)files[i]));
        GetClientRect(an[i], &r);
        wsprintfA(b, "an%d.size %dx%d\r\n", i, r.right, r.bottom);
        put(b);
        wsprintfA(b, "an%d.play", i);
        line(b, SendMessageA(an[i], ACM_PLAY, 1, MAKELONG(1, 1)));
    }
    line("an.openbad", SendMessageA(an[0], ACM_OPENA, 0, (LPARAM)"C:\\NONE.AVI"));
    line("an.reopen", SendMessageA(an[0], ACM_OPENA, 0, (LPARAM)"C:\\A1.AVI"));
    line("an.play0", SendMessageA(an[0], ACM_PLAY, 1, MAKELONG(1, 1)));
    line("an.stop", SendMessageA(an[0], ACM_STOP, 0, 0));
    SetTimer(w, 9, 2000, NULL);
    put("W32AN end\r\n");
    while (GetMessageA(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}
