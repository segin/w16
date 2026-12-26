/**
 * @file mbh.c
 * @brief MBH.EXE: MessageBox's system-modal boxes under Windows 3.1's USER
 *        and w16's (boot-test case msgbox, tests/msgboxes.sh).
 *
 * As the shell, it shows a window of its own; each 'n' typed to it opens
 * the box of the next letter in C:\MBH.ARG, and MessageBox's result goes to
 * the log ("MBH a 1"); one 'n' more ends it. Letters with a type of their own are in `kinds`.
 */
#include <windows.h>

extern void __cdecl log_write(const char FAR *buf, WORD len);
extern WORD __cdecl init_regs[7];    /* ax bx cx dx si di es */

extern BOOL FAR PASCAL InitApp(HINSTANCE);

/** One case: its letter, MB_ flags, text and caption. */
struct kind {
    char c;
    UINT type;
    const char *text, *cap;
};

static const char one[] = "Adobe Photoshop requires at least a 256-color display to run.";
static const char two[] = "The first line.\nThe second, longer line of the text.";
static const char three[] = "The first line.\nThe second, longer line of the text.\nThe third.";
static const char iii[] = "i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i "
    "i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i i";
static const char cap[] = "Adobe Photoshop";

static const struct kind kinds[] = {
    { 'a', MB_OK | MB_ICONHAND | MB_SYSTEMMODAL, one, cap },
    { 'b', MB_OK | MB_SYSTEMMODAL, two, cap },
    { 'c', MB_OKCANCEL | MB_ICONHAND | MB_SYSTEMMODAL, three, cap },
    { 'd', MB_ABORTRETRYIGNORE | MB_ICONHAND | MB_SYSTEMMODAL, one, cap },
    { 'e', MB_YESNOCANCEL | MB_ICONHAND | MB_SYSTEMMODAL, one, cap },
    { 'f', MB_YESNO | MB_ICONHAND | MB_SYSTEMMODAL, one, cap },
    { 'g', MB_RETRYCANCEL | MB_ICONHAND | MB_SYSTEMMODAL, one, cap },
    { 'h', MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONHAND | MB_SYSTEMMODAL, one, cap },
    { 'i', MB_YESNOCANCEL | MB_DEFBUTTON3 | MB_SYSTEMMODAL, one, cap },
    { 'j', MB_OKCANCEL | MB_DEFBUTTON3 | MB_SYSTEMMODAL, one, cap },
    { 'k', MB_OK | MB_ICONHAND | MB_SYSTEMMODAL, one, 0 },
    { 'l', MB_OK | MB_ICONHAND | MB_TASKMODAL, one, cap },
    { 'm', MB_OK | MB_ICONEXCLAMATION | MB_SYSTEMMODAL, one, cap },
    { 'o', MB_OK | MB_ICONHAND, one, cap },
    { 'p', MB_OK | MB_ICONHAND | 0x3000, one, cap },
    { 'q', MB_OK | MB_ICONQUESTION, "Short", "Hi" },
    { 'r', MB_OKCANCEL, "Short", "Hi" },
    { 's', MB_YESNOCANCEL | MB_ICONASTERISK, "Short", "Hi" },
    { 't', MB_OK, "Short", "A title that is rather longer than the text is, or the button" },
    { 'u', MB_ABORTRETRYIGNORE, "Odd widths", "Hi" },
    { 'v', MB_OK, iii, "Hi" },
    { 'w', MB_RETRYCANCEL | MB_ICONEXCLAMATION, iii, "Hi" },
    { 'x', MB_YESNO | MB_ICONQUESTION | MB_SYSTEMMODAL, three, cap },
    { 0, 0, 0, 0 }
};

static char arg[64];
static WORD at;
static HWND wnd;

/** @brief Opens the box of letter c and logs what it gave. A capital
 *  letter: the same box with the active caption's colour changed. */
static void run(char c)
{
    const struct kind *k;
    char b[24], low = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    int r;
    int col = COLOR_ACTIVECAPTION;
    COLORREF old = GetSysColor(COLOR_ACTIVECAPTION), red = RGB(128, 0, 0);
    for (k = kinds; k->c && k->c != low; k++)
        ;
    if (!k->c)
        return;
    if (c != low) {
        MSG m;
        SetSysColors(1, &col, &red);
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE))     /* (repainted) */
            DispatchMessage(&m);
    }
    r = MessageBox(wnd, k->text, k->cap, k->type);
    if (c != low)
        SetSysColors(1, &col, &old);
    wsprintf(b, "MBH %c %d\r\n", c, r);
    log_write(b, lstrlen(b));
}

/** @brief The window: 'n' opens the next box, after the last one it ends. */
LRESULT CALLBACK __export __loadds mbh_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_CHAR && w == 'n') {
        if (arg[at] > ' ')
            run(arg[at++]);
        else
            PostQuitMessage(0);         /* (the log on the disk) */
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int __cdecl tmain(void)
{
    WNDCLASS wc;
    MSG m;
    HFILE f = _lopen("C:\\MBH.ARG", OF_READ);
    HINSTANCE inst = (HINSTANCE)init_regs[5];
    if (f != HFILE_ERROR) {
        _lread(f, arg, sizeof arg - 1);
        _lclose(f);
    }
    InitApp(inst);
    wc.style = 0;
    wc.lpfnWndProc = mbh_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = inst;
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = 0;
    wc.lpszClassName = "MBH";
    if (!RegisterClass(&wc))
        log_write("MBH no class\r\n", 14);
    wnd = CreateWindow("MBH", "MBH", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 8, 8, 300, 100, 0, 0, inst, 0);
    log_write("MBH start\r\n", 11);
    while (GetMessage(&m, 0, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return 0;
}
