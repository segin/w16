/**
 * @file main.c
 * @brief w16 Dr. Watson: the icon, the settings, what the user is asked.
 */
#include "drwatson.h"

int WINAPI SysErrorBox(LPCSTR text, LPCSTR caption, UINT left, UINT middle, UINT right);        /* USER.320 */
#define SEB_IGNORE 7
#define SEB_CLOSE  8
#define SEB_DEFBUTTON 0x8000

HWND wnd;
UINT reports, burst;
struct settings set;
const char title[] = "Dr. Watson 0.80";

static HINSTANCE inst;
static BOOL asking, ended;
static const char app[] = "Dr. Watson";

/** @brief Turns on or off what a list names, by the first three letters. */
static void tokens(LPCSTR key, BYTE on)
{
    static const char names[] = "cludebdiserrinflocmodparregsegsoustasumtastim32b";
    char b[80], *p = b;
    int i;
    GetProfileString(app, key, "", b, sizeof b);
    AnsiLower(b);
    while (*p) {
        while (*p == ' ' || *p == ',')
            p++;
        for (i = 0; i < S_COUNT; i++)
            if (p[0] == names[3 * i] && p[1] == names[3 * i + 1] && p[2] == names[3 * i + 2])
                set.show[i] = on;
        while (*p && *p != ' ' && *p != ',')
            p++;
    }
}

static void read_settings(void)
{
    static const BYTE at_first[S_COUNT] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 1, 1, 1, 1, 1 };
    char b[80], *p;
    BOOL path = FALSE;
    int i;
    set.dislen = GetProfileInt(app, "dislen", 8);
    if (set.dislen > 200)
        set.dislen = 200;
    set.disstack = GetProfileInt(app, "DisStack", 2);
    set.trapzero = GetProfileInt(app, "trapzero", 0);
    set.gpcontinue = GetProfileInt(app, "GPContinue", 1);
    GetProfileString(app, "logfile", "drwatson.log", b, sizeof b);
    for (p = b; *p; p++)
        if (*p == '\\' || *p == ':' || *p == '/')
            path = TRUE;
    if (!path) {
        i = GetWindowsDirectory(set.log, sizeof set.log - sizeof b - 1);
        if (i && set.log[i - 1] != '\\')
            lstrcat(set.log, "\\");
    }
    lstrcat(set.log, b);
    for (i = 0; i < S_COUNT; i++)
        set.show[i] = at_first[i];
    tokens("skipinfo", 0);
    tokens("showinfo", 1);
}

/** @brief The module a fault is in: whether the settings let its programs go on. */
static BOOL may_ignore(void)
{
    char at[40];
    where(r.cs, r.ip, at);
    if (at[0] == 'K' && at[1] == 'E' && at[2] == 'R' && at[3] == 'N' && at[4] == 'E' && at[5] == 'L' && at[6] == ' ')
        return (set.gpcontinue & 4) != 0;
    if (at[0] == 'U' && at[1] == 'S' && at[2] == 'E' && at[3] == 'R' && at[4] == ' ')
        return (set.gpcontinue & 8) != 0;
    return (set.gpcontinue & 1) != 0;
}

/**
 * @brief A program has failed (hook.asm: as that program, on our stack, the registers in r).
 * @return 1: it goes on with r, 0: TOOLHELP passes the fault on
 */
int __cdecl __far fault_seen(void)
{
    static struct insn n;
    static HTASK ignored;
    TASKENTRY t;
    BOOL ignore = FALSE, written;
    char time[32];
    if (trap_number == 0 && !set.trapzero)
        return 0;
    explain(&n);
    if (GetCurrentTask() != ignored)
        burst = 0;                      /* (another program: asked for itself) */
    if (burst && can_go_on(&n) && may_ignore()) {
        burst--;
        go_on(&n);
        return 1;
    }
    if (reports >= 20)
        return 0;
    reports++;
    written = log_open();
    if (written)
        report_head(&n);
    if (can_go_on(&n) && may_ignore()) {
        t.dwSize = sizeof t;
        if (written)
            log_close();                /* (the user may take their time) */
        ignore = SysErrorBox("An error has occurred in your application.\nIf you choose Ignore, you should save your work in a new file.\n"
                             "If you choose Close, your application will terminate.",
                             TaskFindHandle(&t, GetCurrentTask()) ? t.szModule : app, SEB_CLOSE | SEB_DEFBUTTON, 0, SEB_IGNORE) == 3;
        if (written)
            written = log_open();
    }
    if (written) {
        if (!ignore || !(set.gpcontinue & 2))
            report_sections();
        if (ignore) {
            now(time);
            out("Attempting to continue execution at user request, %s\n", (LPSTR)time);
        }
        log_close();
    }
    if (set.show[S_CLU] && !(ignore && set.gpcontinue & 2))
        PostMessage(wnd, WM_CLUES, 0, 0);
    if (!ignore)
        return 0;
    burst = 100;
    ignored = GetCurrentTask();
    go_on(&n);
    return 1;
}

void __cdecl __far parameter_seen(void) { report_parameter(); }

/* ---- the window ---- */

BOOL CALLBACK __export ClueProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    static char line[256];
    (void)lp;
    if (msg == WM_INITDIALOG)
        return TRUE;
    if (msg != WM_COMMAND || (wp != IDOK && wp != IDCANCEL))
        return FALSE;
    if (wp == IDOK && log_open()) {
        HWND e = GetDlgItem(d, ID_CLUES);
        int i, n, count = (int)SendMessage(e, EM_GETLINECOUNT, 0, 0);
        for (i = 0; i < count; i++) {
            *(WORD *)line = sizeof line - 4;
            n = (int)SendMessage(e, EM_GETLINE, i, (LPARAM)(LPSTR)line);
            line[n] = 0;
            out("%d> %s\n", i + 1, (LPSTR)line);
        }
        log_close();
    }
    EndDialog(d, wp == IDOK);
    return TRUE;
}

static void end(void)
{
    if (ended)
        return;
    ended = TRUE;
    start_stop(FALSE);
    InterruptUnRegister(NULL);
    NotifyUnRegister(NULL);
}

LRESULT CALLBACK __export WatsonProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    static char b[300];
    switch (msg) {
    case WM_QUERYOPEN:                  /* it stays an icon */
        PostMessage(w, WM_ABOUT, 0, 0);
        return FALSE;
    case WM_ABOUT:
        if (reports)
            wsprintf(b, "%u new 'Dr. Watson' Failure Reports can be found in file '%s'", reports, (LPSTR)set.log);
        else
            lstrcpy(b, "No Faults Detected");
        lstrcat(b, "\n\nw16, public domain (CC0 1.0)");
        MessageBox(w, b, title, MB_OK | MB_ICONINFORMATION | MB_TASKMODAL);
        return 0;
    case WM_LARGE:
        wsprintf(b, "Your 'Dr. Watson' log file '%s' is getting quite large.", (LPSTR)set.log);
        MessageBox(w, b, title, MB_OK | MB_ICONEXCLAMATION | MB_TASKMODAL);
        return 0;
    case WM_CLUES:
        if (!asking) {
            asking = TRUE;
            DialogBox(inst, MAKEINTRESOURCE(DLG_CLUES), w, (DLGPROC)ClueProc);
            asking = FALSE;
        }
        return 0;
    case WM_ENDSESSION:
        if (wp)
            end();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

static int sorry(LPCSTR text)
{
    MessageBox(NULL, text, title, MB_OK | MB_ICONEXCLAMATION | MB_SYSTEMMODAL);
    return 1;
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR line, int show)
{
    char stack[5120];                   /* the callbacks' */
    WNDCLASS c;
    MSG m;
    (void)line;
    (void)show;
    inst = instance;
    private_sp = (WORD)(stack + sizeof stack) & 0xFFFE;
    is386 = (GetWinFlags() & (WF_CPU386 | WF_CPU486)) != 0;
    if (previous)
        return sorry("A copy of 'Dr. Watson' is already running on the system.");
    _fmemset(&c, 0, sizeof c);
    c.style = CS_VREDRAW | CS_HREDRAW | CS_DBLCLKS;
    c.lpfnWndProc = WatsonProc;
    c.hInstance = instance;
    c.hIcon = LoadIcon(instance, MAKEINTRESOURCE(ICO_APP));
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.hbrBackground = GetStockObject(WHITE_BRUSH);
    c.lpszClassName = app;
    if (!RegisterClass(&c))
        return sorry("Unable to install 'Dr. Watson', can't register window class.");
    wnd = CreateWindow(app, app, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, NULL, NULL, instance, NULL);
    if (!wnd)
        return 1;
    ShowWindow(wnd, SW_SHOWMINNOACTIVE);
    read_settings();
    NotifyRegister(NULL, (LPFNNOTIFYCALLBACK)notify_callback, NF_NORMAL);
    if (!InterruptRegister(NULL, (FARPROC)fault_callback)) {
        NotifyUnRegister(NULL);
        return sorry("Unable to install 'Dr. Watson', may have wrong version of TOOLHELP.DLL");
    }
    start_stop(TRUE);
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
        burst = 0;
    }
    end();
    return 0;
}
