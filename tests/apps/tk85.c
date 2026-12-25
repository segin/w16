/*
 * tk85.c - a program's fault: Windows 3.1's Application Error box, and what
 * Windows does after it (ARCHITECTURE.md 9.7, KERNEL's faults).
 *
 * Run as the shell (no command tail): TK85 reads its cases from C:\TK85.ARG
 * (one letter each) and runs each in TK85A.EXE, the same program as a
 * module of its own (WinExec "C:\TK85A.EXE x"). Before each case its own
 * window's title says "TK85 next x" and it waits for a space typed into it
 * (a test's script types it, takes the screen with the box, closes the
 * box), so the screens and the cases stay in step. A case makes a visible
 * window, loads C:\TK85D.DLL and faults:
 *   g  a general protection fault (DS loaded with FFFFh) in its own code
 *   u  an invalid opcode (FF FF)          z  a divide by zero
 *   Z  a divide by zero with an INT 0 handler of its own (INT 21h
 *      AH=25h), which steps over the DIV
 *   s  SS loaded with a not-present selector (a stack fault)
 *   n  ES loaded with a not-present selector
 *   p  a read from a selector whose memory (DPMI 0501h) was freed
 *   3  INT 3                              2  g twice (after an Ignore)
 *   G  g in TK85D.DLL's D_GP
 *   L  LoadLibrary("C:\TK85L.DLL"), whose initialisation faults (g)
 *   W  LoadLibrary and FreeLibrary of C:\TK85W.DLL, whose WEP faults (g)
 *   K  KERNEL's hmemcpy from a freed selector
 *   U  USER: LB_ADDSTRING with a freed selector's string
 *   D  GDI: Polyline with a freed selector's points
 *   C  g in an EnumWindows callback
 *   T  g in a TIMERPROC (DispatchMessage)
 *   M  g in its window procedure, in a SendMessage from the shell (TK85)
 *   F  no fault, no box: FatalAppExit after SetErrorMode(
 *      SEM_NOGPFAULTERRORBOX); the program ends, Windows goes on
 *   O  no fault: C:\TK85O.DLL and TK85Q.DLL loaded and left so: their WEPs
 *      run as Windows ends (after X), each logging "O WEP w" (w its
 *      argument, 1: WEP_SYSTEM_EXIT)
 *   P  no fault: C:\TK85B.EXE, this program importing TK85P.DLL, run to its
 *      end: "P WEP w", then the stack its WEP has, as the check Microsoft's
 *      C compiler puts into DLLs looks at it: "P S n", n 1 SP is above the
 *      word at SS:0Ah, 2 that is not 0, 4 SP is not above the word at SS:0Eh
 *   4-9  no fault: USER's SysErrorBox ("Application Error", Close) with
 *      the text in line 0-5 of C:\TK85.TXT (\n, \r in it: LF, CR)
 *   X  (the shell itself, after the cases and another n: g in TK85;
 *      3.1 ends Windows once its box is closed)
 * A first character '+' in TK85.ARG: TK85 also registers a TOOLHELP
 * interrupt callback (InterruptRegister), which passes every fault on;
 * '0': no TOOLHELP at all (no notification callback either).
 * Logged, C:\TK85.LOG:
 *   x S             the case started (its window up, the DLL loaded)
 *   x F             the case is about to fault
 *   x A / x A2      it went on past the fault (Ignore) / past the second
 *   x R n           what a call that faulted returned, when it did
 *   x Z             the case ended by itself (after its faults)
 *   x E 1           the case's module is gone
 *   x W n           IsWindow of its window afterwards (0: destroyed)
 *   x D n           TK85D.DLL still loaded (1) or freed (0)
 *   x N ...         TOOLHELP's notifications while it ran (NFY_*: 3 a
 *                   DLL started, 4 a task, 5 a task ended (:exit code),
 *                   6 a module deleted, 7 RIP (:exit code), 11 a debug
 *                   string, 12 LogError, 13 LogParamError (:error code));
 *                   segment loads and frees left out
 *   x I n:ip:cs ... interrupt callbacks (with '+')
 *   x M n           what the shell's SendMessage returned (case M)
 * and "T done"; C:\TK85.END tells the test to stop.
 */
#include <windows.h>
#include <toolhelp.h>
#include <dos.h>

extern WORD __cdecl init_regs[7];       /* InitTask's ax bx cx dx si di es */
extern BOOL FAR PASCAL INITAPP(HINSTANCE inst);                 /* USER.5 */
extern void __cdecl __far flt_gp(void);
extern void __cdecl __far flt_ud(void);
extern void __cdecl __far flt_de(void);
extern void __cdecl __far flt_ss(WORD sel);
extern void __cdecl __far flt_np(WORD sel);
extern void __cdecl __far flt_rd(WORD sel);
extern void __cdecl __far flt_i3(void);
extern void __cdecl __far set_int0(void);
extern DWORD __cdecl __far mem_alloc(WORD __far *h);
extern void __cdecl __far mem_free(WORD si, WORD di);
extern void __far int_cb(void);
extern WORD __cdecl ic_n, ic_rec[24];
#pragma aux int_cb "_*"

static WORD hinst;
static char mode;                       /* the case; 0 in the shell */
static HWND wnd;

static void put(const char *s)
{
    HFILE f = _lopen("C:\\TK85.LOG", OF_READWRITE);
    int n = 0;
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\TK85.LOG", 0);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    while (s[n])
        n++;
    _lwrite(f, s, n);
    _lclose(f);
}

static char *hex(char *t, WORD v)
{
    int i;
    for (i = 12; i >= 0; i -= 4)
        *t++ = "0123456789ABCDEF"[(v >> i) & 15];
    return t;
}

/* "x TAG" or "x TAG hhhh" */
static void line(char c, const char *tag, int has, WORD v)
{
    char t[40], *p = t;
    *p++ = c;
    *p++ = ' ';
    while (*tag)
        *p++ = *tag++;
    if (has) {
        *p++ = ' ';
        p = hex(p, v);
    }
    *p++ = '\r';
    *p++ = '\n';
    *p = 0;
    put(t);
}

/* ---- DPMI ---- */
static WORD dpmi_alloc(void);
#pragma aux dpmi_alloc = "xor ax, ax" "mov cx, 1" "int 31h" "jnc l1" "xor ax, ax" "l1:" \
    value [ax] modify [cx];
static void dpmi_set_base(WORD sel, WORD hi, WORD lo);
#pragma aux dpmi_set_base = "mov ax, 7" "int 31h" parm [bx] [cx] [dx] modify [ax];
static void dpmi_set_limit(WORD sel, WORD hi, WORD lo);
#pragma aux dpmi_set_limit = "mov ax, 8" "int 31h" parm [bx] [cx] [dx] modify [ax];
static WORD dpmi_set_rights(WORD sel, WORD rights);
#pragma aux dpmi_set_rights = "mov ax, 9" "int 31h" "sbb ax, ax" parm [bx] [cx] value [ax];
static DWORD mem_lin;
static WORD mem_h[2];
/* a selector for a 4 KB data segment at base, with the rights given */
static WORD mksel(DWORD base, WORD rights)
{
    WORD s = dpmi_alloc();
    if (!s)
        return 0;
    dpmi_set_base(s, HIWORD(base), LOWORD(base));
    dpmi_set_limit(s, 0, 0x0FFF);
    if (dpmi_set_rights(s, rights))
        line(mode, "rights refused", 0, 0);
    return s;
}

static WORD freed_sel(void)
{
    HGLOBAL g = GlobalAlloc(GMEM_FIXED, 64);
    WORD s = SELECTOROF(GlobalLock(g));
    GlobalUnlock(g);
    GlobalFree(g);
    return s;
}

/* ---- the case ---- */
static void pump_for(DWORD ms)
{
    MSG msg;
    DWORD t = GetTickCount();
    do {
        while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        Yield();
    } while (GetTickCount() - t < ms);
}

LRESULT FAR PASCAL __export __loadds TK85_A(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_USER + 5) {
        line(mode, "F", 0, 0);
        flt_gp();
        line(mode, "A", 0, 0);
        return 0x1234;
    }
    if (m == WM_DESTROY && mode == 'M')
        PostQuitMessage(0);
    return DefWindowProc(h, m, w, l);
}

BOOL FAR PASCAL __export __loadds cb_enum(HWND h, LPARAM l)
{
    (void)h;
    (void)l;
    line(mode, "F", 0, 0);
    flt_gp();
    line(mode, "A", 0, 0);
    return FALSE;
}

static int timer_done;

void FAR PASCAL __export __loadds cb_timer(HWND h, UINT m, UINT id, DWORD t)
{
    (void)m;
    (void)t;
    KillTimer(h, id);
    line(mode, "F", 0, 0);
    flt_gp();
    line(mode, "A", 0, 0);
    timer_done = 1;
}

static void reg(const char *name, WNDPROC p)
{
    WNDCLASS wc;
    wc.style = 0;
    wc.lpfnWndProc = p;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)hinst;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = name;
    RegisterClass(&wc);
}

static void run_case(void)
{
    char title[] = "TK85A x";
    HWND s;
    MSG msg;
    WORD sel;
    HINSTANCE lib;
    title[6] = mode;
    reg("TK85A", (WNDPROC)TK85_A);
    wnd = CreateWindow("TK85A", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 80, 300, 160,
                       0, 0, (HINSTANCE)hinst, NULL);
    s = FindWindow("TK85S", NULL);
    if (s)
        SendMessage(s, WM_USER + 2, 0, (LPARAM)(WORD)wnd);
    LoadLibrary("C:\\TK85D.DLL");
    pump_for(300);
    line(mode, "S", 0, 0);
    switch (mode) {
    case 'g': case '2':
        line(mode, "F", 0, 0);
        flt_gp();
        line(mode, "A", 0, 0);
        if (mode == '2') {
            flt_gp();
            line(mode, "A2", 0, 0);
        }
        break;
    case 'u':
        line(mode, "F", 0, 0);
        flt_ud();
        line(mode, "A", 0, 0);
        break;
    case 'Z':
        set_int0();
        /* fall through */
    case 'z':
        line(mode, "F", 0, 0);
        flt_de();
        line(mode, "A", 0, 0);
        break;
    case '3':
        line(mode, "F", 0, 0);
        flt_i3();
        line(mode, "A", 0, 0);
        break;
    case 's': case 'n':
        sel = mksel(0, 0x73);           /* data, writable, not present */
        line(mode, "F", 0, 0);
        if (mode == 's')
            flt_ss(sel);
        else
            flt_np(sel);
        line(mode, "A", 0, 0);
        break;
    case 'p':
        mem_lin = mem_alloc(mem_h);
        if (!mem_lin) {
            line(mode, "no 0501h", 0, 0);
            break;
        }
        sel = mksel(mem_lin, 0xF3);
        mem_free(mem_h[1], mem_h[0]);
        line(mode, "F", 0, 0);
        flt_rd(sel);
        line(mode, "A", 0, 0);
        break;
    case 'G': {
        void (FAR PASCAL *f)(void) = (void (FAR PASCAL *)(void))
            GetProcAddress(GetModuleHandle("TK85D"), "D_GP");
        line(mode, "F", 0, 0);
        if (f)
            f();
        line(mode, "A", 0, 0);
        break;
    }
    case 'L':
        line(mode, "F", 0, 0);
        lib = LoadLibrary("C:\\TK85L.DLL");
        line(mode, "R", 1, (WORD)lib);
        break;
    case 'W':
        lib = LoadLibrary("C:\\TK85W.DLL");
        line(mode, "F", 0, 0);
        FreeLibrary(lib);
        line(mode, "A", 0, 0);
        break;
    case 'K': {
        char buf[16];
        sel = freed_sel();
        line(mode, "F", 0, 0);
        hmemcpy(buf, MAKELP(sel, 0), 16);
        line(mode, "A", 0, 0);
        break;
    }
    case 'U': {
        HWND lb = CreateWindow("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 10, 10, 100, 60,
                               wnd, (HMENU)1, (HINSTANCE)hinst, NULL);
        sel = freed_sel();
        line(mode, "F", 0, 0);
        line(mode, "R", 1, (WORD)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)MAKELP(sel, 0)));
        break;
    }
    case 'D': {
        HDC dc = GetDC(wnd);
        sel = freed_sel();
        line(mode, "F", 0, 0);
        line(mode, "R", 1, (WORD)Polyline(dc, (POINT FAR *)MAKELP(sel, 0), 3));
        ReleaseDC(wnd, dc);
        break;
    }
    case 'C':
        EnumWindows((WNDENUMPROC)MakeProcInstance((FARPROC)cb_enum, (HINSTANCE)hinst), 0);
        break;
    case 'T':
        SetTimer(0, 0, 100, (TIMERPROC)MakeProcInstance((FARPROC)cb_timer, (HINSTANCE)hinst));
        while (!timer_done && GetMessage(&msg, 0, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        break;
    case 'F': {
        void (FAR PASCAL *f)(WORD, LPCSTR) = (void (FAR PASCAL *)(WORD, LPCSTR))
            GetProcAddress(GetModuleHandle("KERNEL"), MAKEINTRESOURCE(137));
        SetErrorMode(SEM_NOGPFAULTERRORBOX);
        line(mode, "F", 0, 0);
        f(0, "TK85");
        line(mode, "A", 0, 0);
        break;
    }
    case 'O':
        line(mode, "R", 1, LoadLibrary("C:\\TK85O.DLL") >= (HINSTANCE)32);
        line(mode, "R", 1, LoadLibrary("C:\\TK85Q.DLL") >= (HINSTANCE)32);
        break;
    case 'P':
        line(mode, "R", 1, WinExec("C:\\TK85B.EXE o", SW_SHOWNORMAL) >= 32);
        do
            pump_for(200);
        while (GetModuleHandle("TK85B"));
        break;
    case '4': case '5': case '6': case '7': case '8': case '9': {
        /* USER's SysErrorBox ("Application Error", Close) with line
           0-5 of C:\TK85.TXT (\n in it LF, \r CR): how its texts are
           laid out */
        static char t[512];
        int (FAR PASCAL *f)(LPCSTR, LPCSTR, WORD, WORD, WORD) =
            (int (FAR PASCAL *)(LPCSTR, LPCSTR, WORD, WORD, WORD))
            GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(320));
        HFILE h = _lopen("C:\\TK85.TXT", OF_READ);
        int n = h == HFILE_ERROR ? 0 : _lread(h, t, sizeof t - 1), i, k = 0, ln = 0;
        if (h != HFILE_ERROR)
            _lclose(h);
        for (i = 0; i < n; i++) {
            char c = t[i];
            if (c == '\r')
                continue;
            if (c == '\n') {
                if (ln++ == mode - '4')
                    break;
                continue;
            }
            if (ln != mode - '4')
                continue;
            if (c == '\\' && i + 1 < n) {
                c = t[++i];
                c = c == 'n' ? '\n' : c == 'r' ? '\r' : c;
            }
            t[k++] = c;
        }
        t[k] = 0;
        line(mode, "R", 1, f(t, "Application Error", 0, 0x8008, 0));
        break;
    }
    case 'M':
        while (GetMessage(&msg, 0, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        break;
    }
    pump_for(300);
    line(mode, "Z", 0, 0);
}

/* ---- the shell ---- */
static HWND rep;                        /* the case's window */
static int go;

LRESULT FAR PASCAL __export __loadds TK85_S(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_USER + 2)
        rep = (HWND)LOWORD(l);
    if (m == WM_CHAR && w == 'n')
        go = 1;
    return DefWindowProc(h, m, w, l);
}

/* TOOLHELP's notifications while a case runs */
static int nf_on;
static WORD nf_n, nf_id[48], nf_v[48];

BOOL FAR PASCAL __export __loadds notify_cb(WORD id, DWORD data)
{
    WORD v = 0;
    if (!nf_on || id == NFY_LOADSEG || id == NFY_FREESEG || id == NFY_TASKIN ||
        id == NFY_TASKOUT || nf_n >= 48)
        return FALSE;
    if (id == NFY_EXITTASK)
        v = LOWORD(data);
    else if (id == NFY_RIP)
        v = ((NFYRIP FAR *)data)->wExitCode;
    else if (id == NFY_LOGERROR)
        v = ((NFYLOGERROR FAR *)data)->wErrCode;
    else if (id == NFY_LOGPARAMERROR)
        v = ((NFYLOGPARAMERROR FAR *)data)->wErrCode;
    nf_id[nf_n] = id;
    nf_v[nf_n++] = v;
    return FALSE;
}

static void pump(void)
{
    MSG msg;
    while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
}

static void log_list(char c, char tag, WORD n, const WORD *a, const WORD *b, const WORD *b2,
                     int step)
{
    char t[300], *p = t;
    WORD i;
    *p++ = c;
    *p++ = ' ';
    *p++ = tag;
    for (i = 0; i < n && p < t + 270; i++) {
        *p++ = ' ';
        p = hex(p, a[i * step]);
        if (b && (b[i * step] || tag == 'I')) {
            *p++ = ':';
            p = hex(p, b[i * step]);
        }
        if (b2) {
            *p++ = ':';
            p = hex(p, b2[i * step]);
        }
    }
    *p++ = '\r';
    *p++ = '\n';
    *p = 0;
    put(t);
}

static char tailchar(void)
{
    BYTE __far *t = (BYTE __far *)MK_FP(init_regs[6], 0x81);
    int i;
    for (i = 0; i < 16 && t[i] != '\r'; i++)
        if (t[i] > ' ')
            return (char)t[i];
    return 0;
}

typedef BOOL (FAR PASCAL *nreg_fn)(HTASK, LPFNNOTIFYCALLBACK, WORD);
typedef BOOL (FAR PASCAL *ireg_fn)(HTASK, FARPROC);

int __cdecl tmain(void)
{
    char cases[48], cmd[20], title[] = "TK85 next x";
    HWND sh;
    HFILE f;
    HINSTANCE th = 0;
    int i, n = 0, ints = 0, tool = 1;
    DWORD t;

    hinst = init_regs[5];
    INITAPP((HINSTANCE)hinst);
    mode = tailchar();
    if (mode) {
        run_case();
        return 0;
    }
    put("T start\r\n");
    f = _lopen("C:\\TK85.ARG", OF_READ);
    if (f != HFILE_ERROR) {
        n = _lread(f, cases, sizeof cases - 1);
        _lclose(f);
    }
    if (n < 0)
        n = 0;
    cases[n] = 0;
    i = 0;
    if (cases[0] == '+')
        ints = 1, i = 1;
    else if (cases[0] == '0')
        tool = 0, i = 1;
    if (tool) {
        th = LoadLibrary("TOOLHELP.DLL");
        if ((UINT)th >= 32) {
            nreg_fn nr = (nreg_fn)GetProcAddress(th, "NotifyRegister");
            ireg_fn ir = (ireg_fn)GetProcAddress(th, "InterruptRegister");
            if (nr)
                line('T', "notify", 1, nr(0, (LPFNNOTIFYCALLBACK)MakeProcInstance((FARPROC)notify_cb,
                                          (HINSTANCE)hinst), NF_NORMAL | NF_RIP));
            if (ints && ir)
                line('T', "interrupt", 1, ir(0, (FARPROC)int_cb));
        }
    }
    reg("TK85S", (WNDPROC)TK85_S);
    sh = CreateWindow("TK85S", "TK85", WS_OVERLAPPED | WS_CAPTION | WS_VISIBLE, 340, 0, 300, 60,
                      0, 0, (HINSTANCE)hinst, NULL);
    for (; cases[i] > ' '; i++) {
        char c = cases[i];
        if (c == 'X')
            break;
        title[10] = c;
        SetWindowText(sh, title);
        SetActiveWindow(sh);
        SetFocus(sh);
        go = 0;
        while (!go) {
            WaitMessage();
            pump();
        }
        SetWindowText(sh, "TK85");
        lstrcpy(cmd, "C:\\TK85A.EXE x");
        cmd[13] = c;
        rep = 0;
        nf_n = 0;
        ic_n = 0;
        nf_on = 1;
        if (WinExec(cmd, SW_SHOWNORMAL) < 32) {
            nf_on = 0;
            line(c, "WinExec failed", 0, 0);
            continue;
        }
        /* the case's module goes when it ends; at most about 90 s */
        t = GetTickCount();
        while (GetModuleHandle("TK85A") && GetTickCount() - t < 90000) {
            pump();
            if (c == 'M' && rep) {
                HWND r = rep;
                rep = 0;
                line(c, "M", 1, (WORD)SendMessage(r, WM_USER + 5, 0, 0));
                rep = r;
            }
            Yield();
        }
        pump();
        nf_on = 0;
        line(c, "E", 1, GetModuleHandle("TK85A") == 0);
        line(c, "W", 1, rep ? IsWindow(rep) != 0 : 9);
        line(c, "D", 1, GetModuleHandle("TK85D") != 0);
        log_list(c, 'N', nf_n, nf_id, nf_v, NULL, 1);
        if (ints)
            log_list(c, 'I', ic_n < 8 ? ic_n : 8, ic_rec, ic_rec + 1, ic_rec + 2, 3);
    }
    SetWindowText(sh, "TK85 done");
    put("T done\r\n");
    _lclose(_lcreat("C:\\TK85.END", 0));
    if (cases[i] == 'X') {
        SetWindowText(sh, "TK85 next X");
        SetActiveWindow(sh);
        SetFocus(sh);
        go = 0;
        while (!go) {
            WaitMessage();
            pump();
        }
        put("T F\r\n");
        flt_gp();
        put("T A\r\n");
    }
    return 0;
}
