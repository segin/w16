/**
 * @file blank.c
 * @brief SCRNSAVE.SCR, the "Blank Screen" saver: a black screen until a
 * key, a button or the mouse. It stands alone (no Setup, no password, not
 * on scrnsave.c), as Windows 3.1's.
 *
 * Observed on 3.1's (tests/scripts/ss/blank.txt): /s, a topmost black
 * window over the screen, "Default Screen Saver" its class and its title;
 * anything else, a message that there are no options. A second one while
 * one runs ends at once, as does the saver when another program becomes
 * active; mouse moves of up to 3 pixels, across and down together, are
 * let pass (a clean-room description of 3.1's).
 * With IdleWild (Microsoft Entertainment Pack): a file named beside the
 * switch, an IdleWild module, is shown by IWLIB.DLL when there is one. Its
 * functions and their arguments are as a logging IWLIB.DLL saw 3.1's saver
 * call them (tests/apps/iwlib.c, tests/scripts/ss/iw*.txt). Different on
 * purpose: '-' and '/' are switches only where a word starts (3.1's takes
 * the one in A-C.IW for one and does not find the file), and an IWLIB.DLL
 * without the functions needed is left alone (3.1's calls them anyway).
 */
#include <windows.h>
#include "blank.h"

static POINT first;                     /* where the pointer was */

/** @brief The black window. */
LRESULT FAR PASCAL __export DefaultProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    POINT p;
    switch (msg) {
    case WM_CREATE:
        GetCursorPos(&first);
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    case WM_ACTIVATE:
    case WM_ACTIVATEAPP:
        if (!wp)
            PostMessage(w, WM_CLOSE, 0, 0);
        break;
    case WM_SETCURSOR:
        SetCursor(NULL);
        return 0;
    case WM_MOUSEMOVE:
        GetCursorPos(&p);
        p.x -= first.x;
        p.y -= first.y;
        if ((p.x < 0 ? -p.x : p.x) + (p.y < 0 ? -p.y : p.y) > 3)
            PostMessage(w, WM_CLOSE, 0, 0);
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_CHAR:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        PostMessage(w, WM_CLOSE, 0, 0);
        break;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/** IWLIB.DLL's functions used here; what they give back counts for the first two. */
static struct {
    HINSTANCE lib;
    BOOL (FAR PASCAL *init)(HINSTANCE inst, HINSTANCE prev);    /* FInitScrSave */
    BOOL (FAR PASCAL *load)(LPCSTR module);                     /* ScrLoadServer */
    void (FAR PASCAL *term)(void);                              /* TermScrSave */
    void (FAR PASCAL *blank)(BOOL on);                          /* ScrBlank */
    void (FAR PASCAL *ignore)(BOOL on);                         /* ScrSetIgnore */
    void (FAR PASCAL *dialog)(HINSTANCE inst, HWND owner);      /* ScrInvokeDlg */
} iw;

/**
 * @brief Have IWLIB.DLL load an IdleWild module.
 * @param inst this program
 * @param module the module's file name
 * @return whether it did; if not, nothing of it is left
 */
static BOOL iw_open(HINSTANCE inst, LPCSTR module)
{
    OFSTRUCT of;
    if (!*module || OpenFile(module, &of, OF_EXIST) == HFILE_ERROR ||
        OpenFile("IWLIB.DLL", &of, OF_EXIST) == HFILE_ERROR)
        return FALSE;
    iw.lib = LoadLibrary("IWLIB.DLL");
    if (iw.lib < HINSTANCE_ERROR)
        return FALSE;
    *(FARPROC *)&iw.init = GetProcAddress(iw.lib, "FInitScrSave");
    *(FARPROC *)&iw.load = GetProcAddress(iw.lib, "ScrLoadServer");
    *(FARPROC *)&iw.term = GetProcAddress(iw.lib, "TermScrSave");
    *(FARPROC *)&iw.blank = GetProcAddress(iw.lib, "ScrBlank");
    *(FARPROC *)&iw.ignore = GetProcAddress(iw.lib, "ScrSetIgnore");
    *(FARPROC *)&iw.dialog = GetProcAddress(iw.lib, "ScrInvokeDlg");
    if (iw.init && iw.load && iw.term && iw.blank && iw.ignore && iw.dialog && iw.init(inst, NULL)) {
        if (iw.load(module))
            return TRUE;
        iw.term();
    }
    FreeLibrary(iw.lib);
    return FALSE;
}

/** @brief Dispatch messages until WM_QUIT. */
static void run(void)
{
    MSG m;
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
}

/**
 * @brief Take the switches out of the command line.
 * @param cmd the command line; the file name's place in it afterwards
 * @return whether /s (the last of /s and /c) is there
 */
static BOOL switches(LPSTR FAR *cmd)
{
    LPSTR p;
    BOOL on = FALSE, start = TRUE;
    for (p = *cmd; *p; p = AnsiNext(p)) {
        if (start && (*p == '/' || *p == '-') && p[1]) {
            if ((p[1] | 0x20) == 's')
                on = TRUE;
            else if ((p[1] | 0x20) == 'c')
                on = FALSE;
            p[0] = p[1] = ' ';
        }
        start = *p == ' ';
    }
    while (**cmd == ' ')
        ++*cmd;                 /* (blanks behind it stay, as in 3.1's) */
    return on;
}

/** @brief The saver. @return 0 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char title[40], text[80];
    WNDCLASS wc;
    HWND w, owner = GetActiveWindow();
    BOOL on;
    (void)show;
    if (prev)
        return 0;
    LoadString(inst, IDS_TITLE, title, sizeof title);
    on = switches(&cmd);
    if (iw_open(inst, cmd)) {
        if (on) {               /* the library ends it with WM_QUIT */
            iw.ignore(TRUE);
            iw.blank(TRUE);
            run();
        } else
            iw.dialog(inst, owner);
        iw.term();
        FreeLibrary(iw.lib);
        return 0;
    }
    if (!on) {
        LoadString(inst, IDS_NOOPTIONS, text, sizeof text);
        MessageBox(owner, text, title, MB_OK | MB_ICONEXCLAMATION);
        return 0;
    }
    wc.style = 0;
    wc.lpfnWndProc = DefaultProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = inst;
    wc.hIcon = NULL;
    wc.hCursor = NULL;
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = title;
    if (!RegisterClass(&wc))
        return 0;
    w = CreateWindowEx(WS_EX_TOPMOST, title, title, WS_POPUP | WS_VISIBLE, 0, 0,
                       GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, inst, NULL);
    if (!w)
        return 0;
    SetCursor(NULL);
    run();
    return 0;
}
