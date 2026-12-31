/**
 * @file gd22.c
 * @brief GD22.EXE: the DS and AX a callback gets that is neither exported nor made with MakeProcInstance
 *        (GitHub issue 2). Its prologue, "mov ax,ds ... mov ds,ax", makes that DS its own. Each function is called
 *        with the program's DS and with another one ("other"); the log, C:\GD22.LOG, says whose DS arrived: own,
 *        other (the caller's), GDI's, USER's or a number.
 * Run as the shell; ends Windows.
 */
#include <windows.h>
#include <string.h>

extern WORD __cdecl entry_regs[];
extern WORD __cdecl cb_n, __cdecl cb_ds, __cdecl cb_es, __cdecl cb_ax;
extern void __cdecl __far cb4(void), __cdecl __far cb6(void), __cdecl __far cb8(void), __cdecl __far cb10(void), __cdecl __far cb14(void), __cdecl __far cb16(void);
extern WORD __cdecl __far call_with(WORD ds, FARPROC f, WORD n, const WORD FAR *words);

static HFILE lf;
static char line[200];
static WORD own, other, gdi, user, w[16], nw;

static void lg(const char *fmt, ...)
{
    int n = wvsprintf(line, fmt, (LPSTR)(&fmt + 1));
    line[n++] = '\r';
    line[n++] = '\n';
    _lwrite(lf, line, n);
}

static LPSTR whose(WORD s)
{
    static char t[8][12];
    static int i;
    i = (i + 1) & 7;
    s &= ~3;                            /* (whatever its privilege bits) */
    lstrcpy(t[i], s == (own & ~3) ? "own" : s == (other & ~3) ? "other" : s == (gdi & ~3) ? "GDI's" : s == (user & ~3) ? "USER's" : s ? "?" : "0");
    return t[i];
}

static void W(WORD v) { w[nw++] = v; }
#define P(p) (W(HIWORD((DWORD)(p))), W(LOWORD((DWORD)(p))))

/** @brief Calls it twice and tells. */
static void both(LPCSTR name, FARPROC f)
{
    int i;
    for (i = 0; i < 2; i++) {
        cb_n = cb_ds = cb_ax = 0;
        call_with(i ? other : own, f, nw, w);
        if (cb_n) lg("%s, called with DS %s: DS %s, ES %s, AX %s", name, whose(i ? other : own), whose(cb_ds), whose(cb_es), whose(cb_ax));
        else lg("%s, called with DS %s: no callback", name, whose(i ? other : own));
    }
    nw = 0;
}

int __cdecl __far tmain(void)
{
    HINSTANCE hi = (HINSTANCE)entry_regs[5];
    HDC dc, mdc;
    HWND h;
    HMETAFILE mf;
    WNDCLASS wc;
    MSG msg;
    DWORD t;
    int i;
    {
        typedef BOOL (FAR PASCAL *INITAPP)(HINSTANCE);
        ((INITAPP)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(5)))(hi);
    }
    lf = _lcreat("C:\\GD22.LOG", 0);
    own = HIWORD((DWORD)(LPVOID)&own);
    other = HIWORD((DWORD)GlobalLock(GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 0x100)));
    gdi = (WORD)LoadLibrary("GDI.EXE") | 1;
    user = (WORD)LoadLibrary("USER.EXE") | 1;
    _fmemset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProc;
    wc.hInstance = hi;
    wc.lpszClassName = "GD22";
    RegisterClass(&wc);
    h = CreateWindow("GD22", "", WS_OVERLAPPED, 0, 0, 100, 60, 0, 0, hi, NULL);
    CreateWindow("static", "", WS_CHILD, 0, 0, 10, 10, h, 0, hi, NULL);
    SetProp(h, "GD22", 1);
    dc = GetDC(h);
    mdc = CreateMetaFile(NULL);
    Rectangle(mdc, 1, 1, 5, 5);
    mf = CloseMetaFile(mdc);
    W((WORD)dc); P(NULL); P(cb14); P(NULL); both("EnumFonts", (FARPROC)EnumFonts);
    W((WORD)dc); P("Courier"); P(cb14); P(NULL); both("EnumFonts of a face", (FARPROC)EnumFonts);
    W((WORD)dc); P(NULL); P(cb14); P(NULL); both("EnumFontFamilies", (FARPROC)EnumFontFamilies);
    W((WORD)dc); W(OBJ_PEN); P(cb8); P(NULL); both("EnumObjects", (FARPROC)EnumObjects);
    W(0); W(0); W(3); W(3); P(cb8); P(NULL); both("LineDDA", (FARPROC)LineDDA);
    W((WORD)dc); W((WORD)mf); P(cb16); P(NULL); both("EnumMetaFile", (FARPROC)EnumMetaFile);
    P(cb6); P(NULL); both("EnumWindows", (FARPROC)EnumWindows);
    W((WORD)h); P(cb6); P(NULL); both("EnumChildWindows", (FARPROC)EnumChildWindows);
    W((WORD)GetCurrentTask()); P(cb6); P(NULL); both("EnumTaskWindows", (FARPROC)EnumTaskWindows);
    W((WORD)h); P(cb8); both("EnumProps", (FARPROC)EnumProps);
    W((WORD)dc); W((WORD)GetStockObject(BLACK_BRUSH)); P(cb8); P("x"); W(1); W(0); W(0); W(8); W(8); both("GrayString", (FARPROC)GrayString);
    if (SetAbortProc(dc, (ABORTPROC)cb4) > 0) { W((WORD)dc); W(0); both("QueryAbort", (FARPROC)QueryAbort); }
    else lg("no SetAbortProc on this DC");
    for (i = 0; i < 2; i++) {
        SetTimer(h, 1, 55, (TIMERPROC)cb10);
        cb_n = 0;
        for (t = GetTickCount(); !cb_n && GetTickCount() - t < 2000; ) {
            if (!PeekMessage(&msg, h, WM_TIMER, WM_TIMER, PM_REMOVE)) continue;
            P(&msg);
            call_with(i ? other : own, (FARPROC)DispatchMessage, nw, w);
            nw = 0;
        }
        lg("a timer's, DispatchMessage called with DS %s: DS %s, AX %s", whose(i ? other : own), whose(cb_ds), whose(cb_ax));
        KillTimer(h, 1);
    }
    lg("end");
    _lclose(lf);
    ReleaseDC(h, dc);
    DestroyWindow(h);
    return 0;
}
