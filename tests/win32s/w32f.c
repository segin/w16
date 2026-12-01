/*
 * W32F.EXE: a 32-bit (PE, Win32) probe of w16's own for a Win32 program's
 * fault that nothing in the program handles, under Win32s (ARCHITECTURE.md
 * 12.20). No C runtime; only documented Win32 calls that Win32s provides.
 *
 * It makes a top-level window "W32F" and a one-second timer; its window
 * procedure, called through USER's DispatchMessage as any program's is,
 * then does what the command line's first letter says:
 *   p   writes to address 0 (a page fault: Win32 0 is not present)
 *   g   loads a selector that is not one into ES (a general protection
 *       fault)
 *   o   nothing wrong: it destroys its window and ends (ExitProcess 0)
 *   w   nothing wrong, for 20 seconds: a line "tick NN" each second (a
 *       Win32 program running beside one that faults), then as o
 * Each step appends a line to C:\W32F.LOG ("W32F MODE start",
 * "W32F MODE window", "W32F MODE fault", "W32F o end"); modes o and w also make
 * C:\W32F.END. After a fault the program's lines stop: what follows is
 * Win32s's and Windows' (the boxes, the program ended).
 *
 * Built by tests/win32s/w32fault.sh: wcc386 -bt=nt -zl, wlink system
 * nt_win, start=_w32fmain, kernel32 and user32.
 */
#include <windows.h>

static char mode = 'p';

static void logline(const char *s)
{
    HANDLE h = CreateFileA("C:\\W32F.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD n = 0, w;
    char b[8];

    if (h == INVALID_HANDLE_VALUE)
        return;
    SetFilePointer(h, 0, NULL, FILE_END);
    b[0] = 'W'; b[1] = '3'; b[2] = '2'; b[3] = 'F'; b[4] = ' ';
    b[5] = mode; b[6] = ' '; b[7] = 0;
    WriteFile(h, b, 7, &w, NULL);
    while (s[n])
        n++;
    WriteFile(h, s, n, &w, NULL);
    WriteFile(h, "\r\n", 2, &w, NULL);
    CloseHandle(h);
}

static void gp_fault(void);
#pragma aux gp_fault = \
    "mov ax, 0FFF4h" \
    "mov es, ax" \
    modify [eax];

static LRESULT CALLBACK wndproc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_TIMER:
        if (mode == 'w') {
            static char t[] = "tick 00";
            static int n;
            n++;
            t[5] = (char)('0' + n / 10);
            t[6] = (char)('0' + n % 10);
            logline(t);
            if (n >= 20) {
                KillTimer(hw, 1);
                DestroyWindow(hw);
            }
            return 0;
        }
        KillTimer(hw, 1);
        if (mode == 'o') {
            DestroyWindow(hw);
            return 0;
        }
        logline("fault");
        if (mode == 'g')
            gp_fault();
        else
            *(volatile DWORD *)0 = 0x12345678;
        logline("after the fault");     /* (never, if nothing resumed) */
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hw, msg, wp, lp);
}

/* the entry point (wlink option start=_w32fmain) */
void __cdecl w32fmain(void)
{
    const char *cl = GetCommandLineA();
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HWND hw;
    MSG m;

    /* the mode: the first argument, else the letter after "W32F" in the
       program's file name (W32FG.EXE: WIN.INI's run= takes no arguments) */
    {
        const char *name = cl, *p;
        char c = 0;

        for (p = cl; *p && *p != ' '; p++)
            if (*p == '\\' || *p == ':' || *p == '"')
                name = p + 1;
        cl = p;
        while (*cl == ' ')
            cl++;
        if (*cl && *cl != '"')
            c = *cl;
        else if (name + 4 < p)
            c = name[4];
        if (c == 'o' || c == 'O') mode = 'o';
        else if (c == 'w' || c == 'W') mode = 'w';
        else if (c == 'g' || c == 'G') mode = 'g';
    }
    logline("start");

    wc.style = 0;
    wc.lpfnWndProc = wndproc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "W32F";
    RegisterClassA(&wc);
    hw = CreateWindowA("W32F", "W32F", WS_OVERLAPPEDWINDOW, 40, 40, 320, 200,
                       NULL, NULL, hi, NULL);
    ShowWindow(hw, SW_SHOWNORMAL);
    UpdateWindow(hw);
    logline("window");
    SetTimer(hw, 1, 1000, NULL);
    while (GetMessageA(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    if (mode == 'o' || mode == 'w') {
        HANDLE h;
        logline("end");
        h = CreateFileA("C:\\W32F.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    ExitProcess(0);
}
