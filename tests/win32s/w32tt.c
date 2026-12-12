/*
 * w32tt.c - W32TT.EXE, a Win32 probe of Win32s's COMCTL32 tooltips
 * (ARCHITECTURE.md 12.23a): a window with two tools (a rectangle with its
 * own text, and a child window whose text comes from TTN_NEEDTEXT), the
 * pointer moved onto the first and the tooltip left showing, to be
 * compared (tests/win32s/ownrun.sh's screen.ppm, 3.1's Win32s against
 * w16's own). C:\W32TT.LOG gets the tooltip's answers.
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
    HANDLE f = CreateFileA("C:\\W32TT.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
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

static HWND tip;
static DWORD t0;

static int shown;

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NOTIFY) {
        NMHDR *n = (NMHDR *)l;
        char b[64];
        wsprintfA(b, "notify %d %d (%lu ms)\r\n", (int)n->code, (int)n->idFrom, GetTickCount() - t0);
        put(b);
        if (n->code == TTN_NEEDTEXTA) {
            TOOLTIPTEXTA *t = (TOOLTIPTEXTA *)l;
            lstrcpyA(t->szText, "From a callback");
        }
        if (n->code == TTN_SHOW) {
            shown++;
            if (shown == 1)
                PostMessageA(h, WM_USER + 1, 0, 0); /* (its place, once shown) */
        }
        return 0;
    }
    if (m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_LBUTTONUP) {
        MSG msg;
        msg.hwnd = h;
        msg.message = m;
        msg.wParam = w;
        msg.lParam = l;
        msg.time = GetMessageTime();
        msg.pt.x = (short)LOWORD(GetMessagePos());
        msg.pt.y = (short)HIWORD(GetMessagePos());
        SendMessageA(tip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
    }
    if (m == WM_USER + 1) {
        RECT r;
        char b[64];
        line("tt.visible", IsWindowVisible(tip));
        {
            POINT c;
            GetCursorPos(&c);
            wsprintfA(b, "tt.cursor %d,%d\r\n", c.x, c.y);
            put(b);
        }
        GetWindowRect(tip, &r);
        wsprintfA(b, "tt.rect %d,%d %dx%d\r\n", r.left, r.top, r.right - r.left, r.bottom - r.top);
        put(b);
        SetTimer(h, 1, 500, NULL);      /* (its pixels, once it has painted) */
        return 0;
    }
    if (m == WM_TIMER && w == 1) {
        /* the tip's pixels and a 2-pixel margin, a line a row
           (C:\W32TT.PIX: the screen there, compared as it is) */
        RECT r;
        HDC dc = GetDC(NULL);
        HANDLE f = CreateFileA("C:\\W32TT.PIX", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        char b[16];
        DWORD n;
        int x, y;
        KillTimer(h, 1);
        GetWindowRect(tip, &r);
        for (y = r.top - 2; y < r.bottom + 2; y++) {
            for (x = r.left - 2; x < r.right + 2; x++) {
                wsprintfA(b, "%06lX ", GetPixel(dc, x, y) & 0xFFFFFFUL);
                WriteFile(f, b, 7, &n, NULL);
            }
            WriteFile(f, "\r\n", 2, &n, NULL);
        }
        CloseHandle(f);
        ReleaseDC(NULL, dc);
        put("tt.pixels\r\n");
        return 0;
    }
    if (m == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

void w32ttmain(void)
{
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HWND w, c;
    MSG msg;
    TOOLINFOA ti;
    RECT r;
    char b[128];

    CloseHandle(CreateFileA("C:\\W32TT.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    InitCommonControls();
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "W32TT";
    RegisterClassA(&wc);
    w = CreateWindowA("W32TT", "W32TT", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 300, NULL, NULL, hi, NULL);
    c = CreateWindowA("BUTTON", "Child", WS_CHILD | WS_VISIBLE, 300, 40, 100, 30, w, (HMENU)7, hi, NULL);
    tip = CreateWindowExA(0, TOOLTIPS_CLASSA, NULL, TTS_ALWAYSTIP, 0, 0, 0, 0, w, NULL, hi, NULL);
    line("tt.create", tip != 0);
    line("tt.style", GetWindowLongA(tip, GWL_STYLE));
    line("tt.exstyle", GetWindowLongA(tip, GWL_EXSTYLE));
    line("tt.owner", GetWindow(tip, GW_OWNER) == w);
    ZeroMemory(&ti, sizeof ti);
    ti.cbSize = 40;                     /* (the first version's TOOLINFO: Win32s's only) */
    ti.uFlags = 0;
    ti.hwnd = w;
    ti.uId = 1;
    SetRect(&ti.rect, 20, 40, 220, 90);
    ti.hinst = hi;
    ti.lpszText = "A tool's tip";
    {
        /* (which sizes Win32s's tooltip takes: logged, then the 44 kept) */
        static const UINT sz[] = { 0, 44, 48, 52, 36 };
        int k;
        for (k = 0; k < 5; k++) {
            char nb[32];
            ti.cbSize = sz[k];
            ti.uId = 100 + k;
            wsprintfA(nb, "tt.addsize%u", sz[k]);
            line(nb, SendMessageA(tip, TTM_ADDTOOLA, 0, (LPARAM)&ti));
        }
        ti.cbSize = 40;
        ti.uId = 1;
    }
    {
        /* the 40-byte TOOLINFO's fields: a tool's read back raw */
        DWORD raw[12];
        char nb[40];
        int k;
        for (k = 0; k < 12; k++)
            raw[k] = 0xCCCCCCCCUL;
        raw[0] = 40;
        line("tt.rawenum", SendMessageA(tip, TTM_ENUMTOOLSA, 0, (LPARAM)raw));
        raw[2] = raw[2] == (DWORD)w;    /* (handles: whether they are the ones given) */
        raw[8] = raw[8] == (DWORD)hi;
        for (k = 0; k < 11; k++) {
            wsprintfA(nb, "tt.raw%d", k);
            line(nb, raw[k]);
        }
    }
    line("tt.add1", SendMessageA(tip, TTM_ADDTOOLA, 0, (LPARAM)&ti));
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.uId = (UINT)c;
    ti.lpszText = LPSTR_TEXTCALLBACKA;
    line("tt.add2", SendMessageA(tip, TTM_ADDTOOLA, 0, (LPARAM)&ti));
    line("tt.count", SendMessageA(tip, TTM_GETTOOLCOUNT, 0, 0));
    ZeroMemory(&ti, sizeof ti);
    ti.cbSize = 40;                     /* (the first version's TOOLINFO: Win32s's only) */
    ti.hwnd = w;
    ti.uId = 1;
    ti.lpszText = b;
    b[0] = 0;
    SendMessageA(tip, TTM_GETTEXTA, 0, (LPARAM)&ti);
    put("tt.text ");
    put(b);
    put("\r\n");
    ti.lpszText = b;
    line("tt.enum0", SendMessageA(tip, TTM_ENUMTOOLSA, 0, (LPARAM)&ti));
    line("tt.enum0.id", ti.uId);
    line("tt.enum0.flags", ti.uFlags);
    line("tt.enum2", SendMessageA(tip, TTM_ENUMTOOLSA, 2, (LPARAM)&ti));
    {
        TTHITTESTINFOA ht;
        ZeroMemory(&ht, sizeof ht);
        ht.hwnd = w;
        ht.pt.x = 30;
        ht.pt.y = 50;
        ht.ti.cbSize = 40;
        line("tt.hit", SendMessageA(tip, TTM_HITTESTA, 0, (LPARAM)&ht));
        line("tt.hit.id", ht.ti.uId);
        ht.pt.x = 250;
        line("tt.miss", SendMessageA(tip, TTM_HITTESTA, 0, (LPARAM)&ht));
    }
    SendMessageA(tip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 32000);   /* (shown until the screen is taken) */
    /* the pointer onto the first tool; the messages relayed until the tip shows */
    r.left = 60;
    r.top = 60;
    ClientToScreen(w, (POINT *)&r);
    SetCursorPos(r.left, r.top);
    t0 = GetTickCount();
    put("W32TT end\r\n");
    while (GetMessageA(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}
