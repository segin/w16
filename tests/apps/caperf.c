/*
 * caperf.c - how long Calculator takes to repaint and to work with large
 * exponents (a timing probe; the Calculator audit, docs/notes/
 * calc-audit-triage.md).
 *
 * Runs as the Windows shell (tests/refrun.sh) and starts C:\CALC.EXE if
 * there is one, else CALC.EXE (the reference install's). It switches
 * Calculator to the scientific view and times with GetTickCount:
 *     full   N repaints of the whole client area;
 *     key    N repaints of one key's rectangle (as a partial expose makes);
 *     small  N times C 1 = 1/x 1/x (numbers near 1);
 *     big    N times C 1 Exp 3 0 0 = 1/x 1/x (1e300 and 1e-300: entry and
 *            display of large exponents);
 * the commands are sent (WM_COMMAND, as a menu command) one after the
 * other. Each line goes to TK.LOG:
 *     CAPERF <what> <n> <ms>
 * and Windows is ended (ExitWindows). Only documented calls; the program
 * measured is a black box (its times, seen from outside).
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

static void report(const char *what, int n, DWORD t0)
{
    out("CAPERF ");
    out(what);
    out(" ");
    outnum((WORD)n);
    out(" ");
    outnum((WORD)(GetTickCount() - t0));
    out("\r\n");
}

static void paints(HWND w, const char *what, int n, BOOL full)
{
    RECT r;
    DWORD t0;
    int i;
    SetRect(&r, 6, 108, 45, 136);       /* the first key column's second key */
    UpdateWindow(w);
    t0 = GetTickCount();
    for (i = 0; i < n; i++) {
        InvalidateRect(w, full ? NULL : &r, TRUE);
        UpdateWindow(w);
    }
    report(what, n, t0);
}

static void keys(HWND w, const char *what, int n, const BYTE *seq)
{
    DWORD t0 = GetTickCount();
    int i, k;
    for (i = 0; i < n; i++)
        for (k = 0; seq[k]; k++)
            SendMessage(w, WM_COMMAND, seq[k], 0);
    report(what, n, t0);
    pump(300);
}

static const BYTE small[] = { 81, '1', 111, 106, 106, 0 };
static const BYTE big[] = { 81, '1', 116, '3', '0', '0', 111, 106, 106, 0 };

int __cdecl tmain(void)
{
    HWND w = NULL;
    OFSTRUCT of;
    int k;
    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[5]);
    if (OpenFile("C:\\CALC.EXE", &of, OF_EXIST) != HFILE_ERROR)
        WinExec("C:\\CALC.EXE", SW_SHOWNORMAL);
    else
        WinExec("CALC.EXE", SW_SHOWNORMAL);
    for (k = 0; k < 60 && !w; k++) {
        pump(500);
        w = FindWindow("SciCalc", NULL);
    }
    if (!w) {
        out("CAPERF no calculator\r\n");
    } else {
        SendMessage(w, WM_COMMAND, 305, 0);     /* Scientific */
        pump(1500);
        paints(w, "full", 20, TRUE);
        paints(w, "key", 100, FALSE);
        keys(w, "small", 20, small);
        keys(w, "big", 20, big);
        SendMessage(w, WM_COMMAND, 306, 0);     /* back to Standard */
        pump(500);
    }
    out("CAPERF end\r\n");
    ExitWindows(0, 0);
    return 0;
}
