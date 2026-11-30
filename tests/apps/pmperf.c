/*
 * pmperf.c - how long Program Manager takes to repaint a group window
 * (a timing probe; the second Program Manager audit).
 *
 * Started from WIN.INI's load= with Program Manager as the shell
 * (tests/refrun.sh REFRUN_SHELL=PROGMAN.EXE). It waits for Program
 * Manager's frame, takes the active group (the MDI client's first
 * child), and times with GetTickCount:
 *     sel   N repaints of one item's cell (75 x 72 at the top left), as a
 *           change of the selection makes;
 *     full  M repaints of the whole client area;
 * then the same with the group maximised. Each line goes to TK.LOG:
 *     PMPERF <what> <n> <ms>
 * and Windows is ended (ExitWindows). Only documented calls; the
 * program measured is a black box (its paint time, seen from outside).
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];
extern void __cdecl log_write(const char FAR *buf, WORD len);
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static void out(const char FAR *s)
{
    WORD n = 0;
    while (s[n])
        n++;
    log_write(s, n);
}

static void outnum(WORD v)              /* (no DWORD division: no C library) */
{
    char b[6];
    int i = 5;
    b[5] = 0;
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    out(b + i);
}

static void pump(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    MSG m;
    while ((long)(GetTickCount() - end) < 0) {
        while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
}

static void timed(HWND g, const char *what, int n, BOOL full)
{
    RECT r;
    DWORD t0;
    int i;
    SetRect(&r, 0, 0, 75, 72);
    UpdateWindow(g);
    t0 = GetTickCount();
    for (i = 0; i < n; i++) {
        InvalidateRect(g, full ? NULL : &r, TRUE);
        UpdateWindow(g);
    }
    out("PMPERF ");
    out(what);
    out(" ");
    outnum(n);
    out(" ");
    outnum((WORD)(GetTickCount() - t0));
    out("\r\n");
}

int __cdecl tmain(void)
{
    HWND frame = NULL, client, g;
    int k;
    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[5]);
    for (k = 0; k < 60 && !frame; k++) {
        pump(500);
        frame = FindWindow("Progman", NULL);
    }
    pump(4000);                         /* its groups loaded and painted */
    client = frame ? GetWindow(frame, GW_CHILD) : NULL;
    g = client ? GetWindow(client, GW_CHILD) : NULL;
    if (!g) {
        out("PMPERF no group\r\n");
    } else {
        timed(g, "sel", 200, FALSE);
        timed(g, "full", 50, TRUE);
        SendMessage(client, WM_MDIMAXIMIZE, (WPARAM)g, 0);
        pump(1500);
        timed(g, "maxsel", 200, FALSE);
        timed(g, "maxfull", 50, TRUE);
    }
    out("PMPERF end\r\n");
    ExitWindows(0, 0);
    return 0;
}
