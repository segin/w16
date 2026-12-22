/**
 * @file pmx.c
 * @brief PMX.EXE: stands in for PRINTMAN.EXE (copied over it) to record
 * what GDI's spooler says to Print Manager (ARCHITECTURE.md 11.15).
 *
 * Registers the class "PrintManager" and its window with GDI as Print
 * Manager does (GetSpoolJob SP_REGISTER), and writes to C:\PMX.LOG: the
 * command line and show state it was started with, what GetSpoolJob says,
 * and every message of its window that GDI sends (WM_USER and up,
 * WM_SPOOLERSTATUS, 0040h), with the job's block (the global memory the
 * message names): data GDI made of the test's own job. C:\PMX.INI [PMX]
 * Ret1001=, Ret1004= are its answers (1, 0), Print=1: it does Print
 * Manager's part of a job (see print_job).
 */
#include <windows.h>

DWORD FAR PASCAL GetSpoolJob(int, LONG);                /* GDI.245 */
BOOL FAR PASCAL QueryJob(int, HANDLE);                  /* GDI.248 */

static HWND me;
static HFILE lf;
static HANDLE jobs[8];
static int njobs;

static void out(LPCSTR s) { _lwrite(lf, s, lstrlen(s)); }

/** @brief Hexadecimal lines of n bytes, with their text. */
static void dump(const BYTE FAR *p, WORD n)
{
    char s[100];
    WORD i, j;
    for (i = 0; i < n; i += 16) {
        int k = wsprintf(s, "    %03X ", i);
        BOOL any = FALSE;
        for (j = i; j < i + 16; j++) {
            if (j < n && p[j])
                any = TRUE;
            k += j < n ? wsprintf(s + k, " %02X", p[j]) : wsprintf(s + k, "   ");
        }
        k += wsprintf(s + k, "  ");
        for (j = i; j < i + 16 && j < n; j++)
            s[k++] = (char)(p[j] >= 32 && p[j] < 127 ? p[j] : '.');
        lstrcpy(s + k, "\r\n");
        if (any)
            out(s);
    }
}

/** @brief A global block's contents; pages: then the blocks of the pages
 * the job's lists (words from 13Ah on). */
static void block(HANDLE h, BOOL pages)
{
    int i;
    char s[60];
    DWORD n = GlobalSize(h);
    BYTE FAR *p = (BYTE FAR *)GlobalLock(h);
    wsprintf(s, "  block %s, %lu bytes, flags %04X\r\n", (LPSTR)(p ? "ok" : "none"), n, GlobalFlags(h));
    out(s);
    if (p) {
        dump(p, (WORD)(n > 700 ? 700 : n));
        for (i = 0x13A; pages && i + 2 <= (int)n && i < 0x142 && *(WORD FAR *)(p + i); i += 2)
            block(*(HANDLE FAR *)(p + i), FALSE);
        GlobalUnlock(h);
    }
}

/** @brief GetSpoolJob's answer to an option. */
static void ask(int opt, LONG l, LPCSTR what)
{
    char s[100];
    wsprintf(s, "GetSpoolJob(%d, %ld) = %08lX  %s\r\n", opt, l, GetSpoolJob(opt, l), what);
    out(s);
}

LRESULT CALLBACK __export PmxProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    char s[100];
    if (msg >= WM_USER || msg == 0x40 || msg == WM_SPOOLERSTATUS || msg == WM_WININICHANGE
            || msg == WM_DEVMODECHANGE) {
        wsprintf(s, "MSG %04X wp %04X lp %04X:%04X insend %d time %lu\r\n", msg, wp, HIWORD(lp),
                 LOWORD(lp), InSendMessage(), GetTickCount());
        out(s);
        if (msg == 0x1001) {
            if (njobs < 8)
                jobs[njobs++] = (HANDLE)wp;
            block((HANDLE)wp, TRUE);
            return GetPrivateProfileInt("PMX", "Ret1001", 1, "C:\\PMX.INI");
        }
        if (msg >= WM_USER) {
            if (njobs)
                block(jobs[njobs - 1], TRUE);
            return GetPrivateProfileInt("PMX", "Ret1004", 0, "C:\\PMX.INI");
        }
    }
    if (msg == WM_DESTROY)
        PostQuitMessage(0);
    return DefWindowProc(w, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG m;
    char s[160];
    static BYTE buf[600];
    HANDLE h;
    {
        OFSTRUCT of;
        lf = OpenFile("C:\\PMX.LOG", &of, OF_EXIST) == HFILE_ERROR
                ? _lcreat("C:\\PMX.LOG", 0) : _lopen("C:\\PMX.LOG", OF_WRITE);
        _llseek(lf, 0, 2);
    }
    wsprintf(s, "PMX cmd \"%s\" show %d\r\n", cmd, show);
    out(s);
    if (prev) {
        out("PMX second instance\r\n");
        return 0;
    }
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = PmxProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = inst;
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "PrintManager";
    RegisterClass(&wc);
    me = CreateWindow("PrintManager", "Print Manager", WS_OVERLAPPEDWINDOW, 100, 300, 300, 100,
                      NULL, NULL, inst, NULL);
    ShowWindow(me, show);
    ask(29, 0, "SP_LISTEDPORTCNT");
    ask(25, 0, "SP_CONNECTEDPORTCNT");
    ask(28, 0, "SP_INIT");
    *(WORD *)buf = sizeof buf;
    wsprintf(s, "GetSpoolJob(20) = %08lX  SP_PRINTERNAME\r\n", GetSpoolJob(20, (LONG)(LPSTR)buf));
    out(s);
    dump(buf, sizeof buf);
    ask(33, 0, "SP_DNSTIMEOUT");
    ask(32, 0, "SP_TXTIMEOUT");
    ask(33, 1, "SP_DNSTIMEOUT");
    ask(32, 1, "SP_TXTIMEOUT");
    ask(33, 9, "SP_DNSTIMEOUT");
    ask(26, 0, "SP_QUERYDISKUSAGE");
    ask(27, 0, "SP_DISKFREED");
    ask(30, 0, "CP_ISPORTFREE");
    ask(30, (LONG)(LPSTR)"C:\\OUT1.PRN", "CP_ISPORTFREE name");
    ask(34, 0, "CP_CHECKSPOOLER");
    ask(99, 0, "none such");
    ask(21, (LONG)me, "SP_REGISTER");
    ask(34, 0, "CP_CHECKSPOOLER");
    ask(26, 0, "SP_QUERYDISKUSAGE");
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
        for (h = 0; (int)h < njobs; h++)
            if (m.message >= WM_USER) {
                wsprintf(s, "  QueryJob(1E, job) = %d (1002) = %d\r\n", QueryJob(0x1E, jobs[h]), QueryJob(0x1002, jobs[h]));
                out(s);
            }
    }
    ask(21, 0, "SP_REGISTER 0");
    out("PMX end\r\n");
    _lclose(lf);
    return 0;
}
