/*
 * us49.c - probe US49: does a program spinning on PeekMessage let the
 * other tasks run? (the "background processing" loop of the 3.1 SDK)
 *
 * Two modules from this source (a second module, not a second instance:
 * the window procedures are __loadds):
 *
 *   US49.EXE V    the spinner. V picks the loop (until a 20 s limit, or
 *                 until the global atom US49STOP shows):
 *                   R  PeekMessage(0, 0, 0, PM_REMOVE), dispatching
 *                   N  PeekMessage(PM_NOREMOVE), then GetMessage when one
 *                      is there
 *                   Y  PeekMessage(PM_REMOVE | PM_NOYIELD)
 *                   H  as R, filtered to its own window
 *                   F  as R, filtered to WM_USER .. WM_USER+100 (its own
 *                      window's WM_PAINT is never taken)
 *                   W  as R, without any window
 *                   I  as R, its window iconic
 *                   D  as W (the script starts an MS-DOS Prompt meanwhile)
 *                 Its window (not W) is shown without activation; it
 *                 answers US49_PING.
 *   US49B.EXE V   the other task, started while the spinner spins (from
 *                 Program Manager's File > Run, which must itself
 *                 complete): a window with a 55 ms timer that invalidates
 *                 it; for 6 s it counts its ticks, WM_PAINTs and WM_CHARs
 *                 (the script types 10 keys into it), then sends US49_PING
 *                 to the spinner five times, sets US49STOP and waits for
 *                 the spinner to take it away.
 *
 * Both append lines to C:\US49.LOG (both run at once: TK.LOG's
 * create-at-first-write would lose one's lines); the times are
 * GetTickCount's. With D (and E: the other task alone after a DOS box)
 * both also log "diag" lines: the tick and BIOS counts, the PIC's
 * registers, the 8254's status and the highest count read, and the
 * module on INT 8.
 *
 * Driven by tests/peekyield.sh (tests/scripts/input/peekyield.txt and
 * peekdos.txt; TESTING.md). Windows 3.1 and w16 alike, Standard and 386
 * Enhanced mode (2026-12-06): with every loop but Y the Run dialog ends
 * and the other task starts ~5 s after the spinner (the script's own
 * pace), gets 100-108 of its 55 ms ticks in 6 s, a WM_PAINT for each,
 * all 10 keys, and its 5 SendMessages answered at once; the spinner
 * takes US49STOP within 110-164 ms. With Y nothing else runs until the
 * spinner's 20 s limit (the Run dialog with it).
 */
#include <windows.h>

#define TK_REF "us49ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

#define US49_PING (WM_USER + 49)
#define LIMIT 20000L

static HINSTANCE hi;
static char variant = '0';

static void lg(const char *s)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\US49.LOG", &of, OF_READWRITE | OF_SHARE_DENY_NONE);
    if (f == HFILE_ERROR)
        f = OpenFile("C:\\US49.LOG", &of, OF_CREATE | OF_READWRITE | OF_SHARE_DENY_NONE);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lclose(f);
}

static void get_variant(void)
{
    LPSTR tail = (LPSTR)MAKELP(init_regs[6], init_regs[1]);   /* ES:BX */
    while (*tail == ' ')
        tail++;
    if (*tail > ' ')
        variant = *tail;
}

/* DIAG: the timer's state as the program sees it */
static BYTE imr(void);
#pragma aux imr = "in al, 21h" value [al];
static DWORD vec8(void);
#pragma aux vec8 = "push es" "mov ax, 3508h" "int 21h" "mov dx, es" "mov ax, bx" "pop es" value [dx ax] modify [bx];
static BYTE isr(void);
#pragma aux isr = "pushf" "cli" "mov al, 0Bh" "out 20h, al" "in al, 20h" "mov ah, al" "mov al, 0Ah" "out 20h, al" "mov al, ah" "popf" value [al] modify [ah];
static BYTE irr(void);
#pragma aux irr = "mov al, 0Ah" "out 20h, al" "in al, 20h" value [al];
static WORD pitstat(void);
#pragma aux pitstat = "pushf" "cli" "mov al, 0E2h" "out 43h, al" "in al, 40h" "mov ah, al" "in al, 40h" "mov bl, al" "in al, 40h" "mov bh, al" "popf" "mov al, ah" "xor ah, ah" value [ax] modify [bx];
static WORD pitcount(void);
#pragma aux pitcount = "pushf" "cli" "xor al, al" "out 43h, al" "in al, 40h" "mov ah, al" "in al, 40h" "xchg al, ah" "popf" value [ax];
static WORD flags(void);
#pragma aux flags = "pushf" "pop ax" value [ax];

extern HANDLE FAR PASCAL GetExePtr(HANDLE);

static void diag(const char *what)
{
    char b[160];
    static WORD last;
    DWORD v = vec8();
    if (HIWORD(v) != last) {
        char n[80];
        HANDLE m = GetExePtr((HANDLE)HIWORD(v));
        last = HIWORD(v);
        n[0] = 0;
        if (m)
            GetModuleFileName(m, n, sizeof n);
        wsprintf(b, "%c diag int8 %04X: module %04X %s\r\n", variant, last, m, (LPSTR)n);
        lg(b);
    }
    {
        WORD i, c, mx = 0, st = pitstat();
        for (i = 0; i < 3000; i++)
            if ((c = pitcount()) > mx)
                mx = c;
        wsprintf(b, "%c diag %s tick=%lu bios=%lu imr=%02X isr=%02X irr=%02X pit=%02X max=%04X int8=%04X:%04X fl=%04X\r\n",
                 variant, (LPSTR)what, GetTickCount(), *(DWORD FAR *)MAKELP(0x40, 0x6C), imr(), isr(), irr(), st, mx,
                 HIWORD(v), LOWORD(v), flags());
    }
    lg(b);
}

#ifndef US49_OTHER
static DWORD pings, paints;

LRESULT FAR PASCAL __export __loadds spin_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case US49_PING:
        pings++;
        return 0x4949;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        paints++;
        BeginPaint(h, &ps);
        TextOut(ps.hdc, 2, 2, "spinning", 8);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProc(h, m, w, l);
}

int __cdecl tmain(void)
{
    WNDCLASS wc;
    MSG m;
    HWND hw = 0;
    DWORD t0, t, peeks = 0, got = 0;
    ATOM a = 0;
    char b[160];
    const char *why = "limit";

    hi = (HINSTANCE)init_regs[5];
    get_variant();
    WaitEvent(0);
    InitApp(hi);
    if (variant != 'W' && variant != 'D') {
        wc.style = 0;
        wc.lpfnWndProc = spin_proc;
        wc.cbClsExtra = wc.cbWndExtra = 0;
        wc.hInstance = hi;
        wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszMenuName = NULL;
        wc.lpszClassName = "US49S";
        RegisterClass(&wc);
        hw = CreateWindow("US49S", "US49 spin", WS_OVERLAPPEDWINDOW, 400, 330, 200, 100,
                          0, 0, hi, NULL);
        ShowWindow(hw, variant == 'I' ? SW_SHOWMINNOACTIVE : SW_SHOWNOACTIVATE);
    }
    t0 = GetTickCount();
    wsprintf(b, "%c spin start %lu\r\n", variant, t0);
    lg(b);
    for (;;) {
        BOOL r;
        peeks++;
        switch (variant) {
        case 'N':
            r = PeekMessage(&m, 0, 0, 0, PM_NOREMOVE);
            if (r)
                GetMessage(&m, 0, 0, 0);
            break;
        case 'Y':
            r = PeekMessage(&m, 0, 0, 0, PM_REMOVE | PM_NOYIELD);
            break;
        case 'H':
            r = PeekMessage(&m, hw, 0, 0, PM_REMOVE);
            break;
        case 'F':
            r = PeekMessage(&m, 0, WM_USER, WM_USER + 100, PM_REMOVE);
            break;
        default:
            r = PeekMessage(&m, 0, 0, 0, PM_REMOVE);
            break;
        }
        if (r) {
            got++;
            if (m.message == WM_QUIT) {
                why = "quit";
                break;
            }
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        if (variant == 'D' && (peeks == 1 || !(peeks & 0x3FFFFL)))
            diag("spin");
        if (!(peeks & 31)) {
            if ((a = GlobalFindAtom("US49STOP")) != 0) {
                why = "stop";
                break;
            }
            if ((t = GetTickCount()) - t0 > LIMIT)
                break;
        }
    }
    t = GetTickCount();
    wsprintf(b, "%c spin end %lu %s ms=%lu peeks=%lu got=%lu pings=%lu paints=%lu\r\n", variant, t, (LPSTR)why,
             t - t0, peeks, got, pings, paints);
    lg(b);
    if (hw)
        DestroyWindow(hw);
    if (a)
        GlobalDeleteAtom(a);
    return 0;
}
#else
static DWORD ticks, paints, chars, firstpaint, t0;

static int measuring = 1;

LRESULT FAR PASCAL __export __loadds other_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_TIMER:
        if (measuring)
            ticks++;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CHAR:
        if (measuring)
            chars++;
        if (variant == 'D' || variant == 'E')
            diag("char");
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        char b[40];
        if (!firstpaint)
            firstpaint = GetTickCount();
        if (measuring)
            paints++;
        BeginPaint(h, &ps);
        wsprintf(b, "%5lu %5lu %3lu", ticks, paints, chars);
        TextOut(ps.hdc, 4, 4, b, lstrlen(b));
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProc(h, m, w, l);
}

/* messages for ms milliseconds, GetMessage only (a timer ends it) */
static void pump(UINT ms, HWND h)
{
    MSG m;
    SetTimer(h, 2, ms, NULL);
    while (GetMessage(&m, 0, 0, 0)) {
        if (m.message == WM_TIMER && m.wParam == 2 && m.hwnd == h)
            break;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    KillTimer(h, 2);
}

int __cdecl tmain(void)
{
    WNDCLASS wc;
    HWND h, hs;
    DWORD t, ts, tw;
    LONG r = 0;
    int i, ok = 0;
    ATOM a;
    char b[200];

    t0 = GetTickCount();
    hi = (HINSTANCE)init_regs[5];
    get_variant();
    WaitEvent(0);
    InitApp(hi);
    wsprintf(b, "%c other start %lu\r\n", variant, t0);
    lg(b);
    wc.style = 0;
    wc.lpfnWndProc = other_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US49K";
    RegisterClass(&wc);
    h = CreateWindow("US49K", "US49 other", WS_OVERLAPPEDWINDOW, 40, 300, 300, 100, 0, 0, hi, NULL);
    ShowWindow(h, SW_SHOWNORMAL);
    SetTimer(h, 1, 55, NULL);
    if (variant == 'D' || variant == 'E')
        diag("start");
    t = GetTickCount();
    pump(6000, h);
    t = GetTickCount() - t;
    measuring = 0;
    /* SendMessage from this task to the spinner */
    hs = FindWindow("US49S", NULL);
    ts = GetTickCount();
    for (i = 0; hs && i < 5; i++) {
        r = SendMessage(hs, US49_PING, 0, 0);
        if (r == 0x4949)
            ok++;
    }
    ts = GetTickCount() - ts;
    /* stop the spinner; wait for it to take the atom away */
    a = GlobalAddAtom("US49STOP");
    tw = GetTickCount();
    while (variant != '0' && variant != 'E' && GlobalFindAtom("US49STOP") && GetTickCount() - tw < 25000)
        pump(110, h);
    tw = GetTickCount() - tw;
    if (GlobalFindAtom("US49STOP"))
        GlobalDeleteAtom(a);
    wsprintf(b, "%c other end ms=%lu ticks=%lu paints=%lu chars=%lu firstpaint=%lu spinner=%d pings=%d pingms=%lu stopms=%lu\r\n",
             variant, t, ticks, paints, chars, firstpaint ? firstpaint - t0 : 0L, hs != 0, ok, ts, tw);
    lg(b);
    DestroyWindow(h);
    return 0;
}
#endif
