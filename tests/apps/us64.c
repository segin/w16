/**
 * @file us64.c
 * @brief US64.EXE: whose menu SC_KEYMENU opens in a window that has none (GitHub issue 2's program: its tool windows, owned
 *        by the main window, open the main window's). And who becomes active when an active window is destroyed, and when a
 *        dialog ends whose owner its program had disabled before. And SetFocus to the window that has the focus,
 *        and WM_MENUCHAR: when it comes, and what its answers do.
 * Run as the shell (boot-test case uspec); TK.LOG in the Windows directory; ends Windows.
 */
#include <windows.h>

extern WORD __cdecl entry_regs[];
static HFILE lf;
static char line[340], got[220];
static HWND wmain, pop, other;
static int depth;
static DWORD answer;
static HMENU bar, sub;

static void lg(const char *fmt, ...)
{
    int n = wvsprintf(line, fmt, (LPSTR)(&fmt + 1));
    line[n++] = '\r';
    line[n++] = '\n';
    _lwrite(lf, line, n);
}

static LPSTR name(HWND h) { return !h ? "none" : h == wmain ? "main" : h == pop ? "popup" : h == other ? "other" : "box"; }

static void add(LPCSTR what, HWND h)
{
    if (lstrlen(got) < 95) { lstrcat(got, " "); lstrcat(got, what); lstrcat(got, ":"); lstrcat(got, name(h)); }
}

LRESULT CALLBACK __loadds __export proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_MENUCHAR:
    case 0x211:                         /* (a menu's loop begins, ends: no names in 3.1's SDK) */
    case 0x212:
    case WM_MENUSELECT:
    case WM_COMMAND:
        if (depth == 4) {
            LPSTR e = got + lstrlen(got);
            if (lstrlen(got) > 170) break;
            if (m == WM_MENUCHAR) {
                wsprintf(e, " CHAR(%c %04X %s)", w, LOWORD(l), (LPSTR)(HIWORD(l) == (WORD)sub ? "sub" : HIWORD(l) == (WORD)bar ? "bar" :
                         HIWORD(l) == (WORD)GetSystemMenu(h, FALSE) ? "sys" : HIWORD(l) ? "?" : "0"));
                return answer;
            }
            if (m == WM_MENUSELECT)
                wsprintf(e, " sel(%s %04X)", (LPSTR)(w == (WORD)sub ? "sub" : w == 100 ? "100" : w == 101 ? "101" : w == 102 ? "102" : w ? "?" : "0"), LOWORD(l));
            else if (m == WM_COMMAND) wsprintf(e, " COMMAND %d", w);
            else wsprintf(e, " %s(%d)", (LPSTR)(m == 0x211 ? "enter" : "exit"), w);
        }
        break;
    case WM_INITMENU: if (depth != 4) add("INITMENU", h); break;
    case WM_ACTIVATE: if (depth == 2) add(w ? "ACTIVE" : "inactive", h); break;
    case WM_KILLFOCUS:
    case WM_SETFOCUS:
        if (depth == 3) { add(m == WM_SETFOCUS ? "SET" : "kill", h); add("w", (HWND)w); add("focus", GetFocus()); }
        break;
    case WM_ENABLE: if (depth == 2) add(w ? "on" : "off", h); break;
    case WM_DESTROY: if (depth == 2) add("DESTROY", h); break;
    case WM_ACTIVATEAPP: if (depth == 2) add(w ? "APP" : "app-off", h); break;
    case WM_TIMER:                      /* (out of the menu again) */
        if (depth == 4) lstrcat(got, " <cancel>");
        SendMessage(wmain, WM_CANCELMODE, 0, 0L);
        if (pop) SendMessage(pop, WM_CANCELMODE, 0, 0L);
        if (depth == 4) lstrcat(got, " <esc>");
        PostMessage(h, WM_KEYDOWN, VK_ESCAPE, 1L);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/** @brief The box: ends itself, as asked by how (1: hidden before by ShowWindow, 2: by SetWindowPos) */
static int how;
BOOL CALLBACK __loadds __export box(HWND h, UINT m, WPARAM w, LPARAM l)
{
    l = l;
    switch (m) {
    case WM_INITDIALOG:
        PostMessage(h, WM_COMMAND, 77, 0L);
        return TRUE;
    case WM_ACTIVATE:
        add(w ? "ACTIVE" : "inactive", h);
        return FALSE;
    case WM_COMMAND:
        if (w != 77) return FALSE;
        got[0] = 0;
        depth = 2;
        if (how == 1) ShowWindow(h, SW_HIDE);
        if (how == 2) SetWindowPos(h, 0, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        EndDialog(h, 5);
        lstrcat(got, " |");
        add("ended", GetActiveWindow());
        return TRUE;
    }
    return FALSE;
}

/** @brief A dialog of nothing: DLGTEMPLATE, no items, no menu, no class, no caption, no font */
static int run_box(HWND owner)
{
    HGLOBAL g = GlobalAlloc(GHND, 64);
    BYTE FAR *t = (BYTE FAR *)GlobalLock(g);
    int r;
    *(DWORD FAR *)t = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    *(WORD FAR *)(t + 9) = 80;
    *(WORD FAR *)(t + 11) = 30;
    GlobalUnlock(g);
    r = DialogBoxIndirect((HINSTANCE)entry_regs[5], g, owner, (DLGPROC)box);
    GlobalFree(g);
    return r;
}

static HWND make(LPCSTR title, DWORD style, HWND owner, HMENU menu)
{
    return CreateWindow("US64", title, style, 20, 20, 200, 120, owner, menu, (HINSTANCE)entry_regs[5], NULL);
}

static void drain(void)
{
    MSG m;
    while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
}

/** @brief SC_KEYMENU to h, with a the active window */
static void ask(LPCSTR what, HWND h, HWND a, int key)
{
    SetActiveWindow(a);
    drain();
    got[0] = 0;
    SetTimer(wmain, 1, 300, NULL);
    SendMessage(h, WM_SYSCOMMAND, SC_KEYMENU, key);
    KillTimer(wmain, 1);
    drain();
    lg("%s, %s active, key '%c':%s", what, name(a), key ? key : '0', (LPSTR)(got[0] ? got : " nothing"));
}

int __cdecl __far tmain(void)
{
    WNDCLASS wc;
    int i;
    typedef BOOL (FAR PASCAL *INITAPP)(HINSTANCE);
    static const struct { LPCSTR what; DWORD style; BOOL owned; } kinds[] = {
        { "owned popup, system menu", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, TRUE },
        { "owned popup, no system menu", WS_POPUP | WS_CAPTION | WS_VISIBLE, TRUE },
        { "popup without owner", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, FALSE },
        { "overlapped without owner", WS_OVERLAPPEDWINDOW | WS_VISIBLE, FALSE },
        { "owned overlapped", WS_OVERLAPPEDWINDOW | WS_VISIBLE, TRUE },
    };
    ((INITAPP)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(5)))((HINSTANCE)entry_regs[5]);
    GetWindowsDirectory(line, 100);
    lstrcat(line, "\\TK.LOG");
    lf = _lcreat(line, 0);
    wc.style = 0;
    wc.lpfnWndProc = proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)entry_regs[5];
    wc.hIcon = 0;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "US64";
    RegisterClass(&wc);
    bar = CreateMenu();
    sub = CreatePopupMenu();
    AppendMenu(sub, MF_STRING, 100, "&One");
    AppendMenu(sub, MF_STRING, 101, "&Two");
    AppendMenu(bar, MF_POPUP, (UINT)sub, "&File");
    AppendMenu(bar, MF_STRING, 102, "&Go");
    wmain = make("main", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, bar);
    /* who is active next */
    for (i = 0; i < 4; i++) {
        other = make("other", WS_POPUP | WS_CAPTION | WS_VISIBLE, wmain, 0);
        pop = make("popup", WS_POPUP | WS_CAPTION | WS_VISIBLE, i == 1 ? 0 : i == 3 ? other : wmain, 0);
        if (i == 2) EnableWindow(wmain, FALSE);
        SetActiveWindow(pop);
        drain();
        got[0] = 0;
        depth = 2;
        DestroyWindow(pop);
        depth = 0;
        lg("destroyed, %s:%s, now active %s", (LPSTR)(i == 0 ? "owned by main" : i == 1 ? "no owner" : i == 2 ? "owned by main, disabled" : "owned by other"),
           (LPSTR)got, name(GetActiveWindow()));
        pop = 0;
        EnableWindow(wmain, TRUE);
        DestroyWindow(other);
        other = 0;
        drain();
    }
    /* a letter no item has: menu open by key (the bar's popup, the bar alone, the system menu), then the character */
    for (i = 0; i < 15; i++) {
        static const int by[] = { 'f', 0, ' ' };
        static const char *const where[] = { "popup", "bar", "system menu" };
        int a = i / 3;
        if ((a == 2 || a == 3) && i % 3 == 2) continue;         /* (Move waits for the mouse) */
        answer = a == 0 ? 0L : a == 1 ? MAKELONG(0, 1) : a == 2 ? MAKELONG(1, 2) : a == 3 ? MAKELONG(0, 2) : 0L;
        SetActiveWindow(wmain);
        drain();
        got[0] = 0;
        depth = 4;
        PostMessage(wmain, a == 4 ? WM_SYSCHAR : WM_CHAR, 'q', 1L);
        SetTimer(wmain, 1, 500, NULL);
        SendMessage(wmain, WM_SYSCOMMAND, SC_KEYMENU, by[i % 3]);
        KillTimer(wmain, 1);
        drain();
        depth = 0;
        lg("menuchar%s, %s, answer %d %d:%s", (LPSTR)(a == 4 ? " by WM_SYSCHAR" : ""), (LPSTR)where[i % 3], HIWORD(answer), LOWORD(answer), (LPSTR)got);
    }
    /* and a letter the bar does not have, from outside; then its plain command's */
    for (i = 0; i < 4; i++) {
        answer = i == 0 ? 0L : i == 1 ? MAKELONG(0, 1) : MAKELONG(0, 2);
        got[0] = 0;
        depth = 4;
        SetTimer(wmain, 1, 500, NULL);
        SendMessage(wmain, WM_SYSCOMMAND, SC_KEYMENU, i < 3 ? 'x' : 'g');
        KillTimer(wmain, 1);
        drain();
        depth = 0;
        lg("SC_KEYMENU %c, answer %d:%s", i < 3 ? 'x' : 'g', HIWORD(answer), (LPSTR)got);
    }
    /* the focus to the window that has it */
    other = CreateWindow("US64", "", WS_CHILD | WS_VISIBLE, 0, 0, 50, 50, wmain, (HMENU)1, (HINSTANCE)entry_regs[5], NULL);
    for (i = 0; i < 8; i++) {
        HWND r;
        SetActiveWindow(wmain);
        SetFocus(i == 2 || i == 3 ? other : wmain);
        if (i == 4) SetFocus(NULL);
        if (i >= 5) {                   /* (another window active) */
            pop = make("popup", WS_POPUP | WS_CAPTION | WS_VISIBLE, wmain, 0);
            SetActiveWindow(pop);
        }
        drain();
        got[0] = 0;
        depth = 3;
        r = i == 3 || i == 7 ? SetActiveWindow(wmain) : SetFocus(i == 1 || i == 2 || i == 6 ? other : i == 4 ? NULL : wmain);
        depth = 0;
        lg("%s:%s, returns %s", (LPSTR)(i == 0 ? "SetFocus, main has it" : i == 1 ? "SetFocus to the child" : i == 2 ? "SetFocus, the child has it" :
           i == 5 ? "SetFocus to main, popup active" : i == 6 ? "SetFocus to main's child, popup active" :
           i == 7 ? "SetActiveWindow of main, popup active" :
           i == 3 ? "SetActiveWindow, main active, its child has the focus" : "SetFocus(0), none has it"), (LPSTR)got, name(r));
        if (pop) DestroyWindow(pop);
        pop = 0;
    }
    DestroyWindow(other);
    other = 0;
    SetFocus(wmain);
    drain();
    /* a dialog's end: bit 0: the owner disabled before; bit 1: another window of the program can be active; how */
    for (i = 0; i < 16; i++) {
        int r;
        other = (i & 2) ? make("other", WS_POPUP | WS_CAPTION | WS_VISIBLE, wmain, 0) : 0;
        SetActiveWindow(wmain);
        if (i & 1) EnableWindow(wmain, FALSE);
        drain();
        how = i / 4;
        r = run_box(how == 3 ? 0 : wmain);
        depth = 0;
        lg("dialog%s, main %s, other %s:%s, after %s, main %s, %d",
           (LPSTR)(how == 1 ? " hidden by ShowWindow" : how == 2 ? " hidden by SetWindowPos" : how == 3 ? " without owner" : ""),
           (LPSTR)((i & 1) ? "disabled" : "enabled"), (LPSTR)((i & 2) ? "there" : "none"), (LPSTR)got, name(GetActiveWindow()),
           (LPSTR)(IsWindowEnabled(wmain) ? "enabled" : "disabled"), r);
        EnableWindow(wmain, TRUE);
        if (other) DestroyWindow(other);
        other = 0;
        drain();
    }
    for (i = 0; i < sizeof kinds / sizeof *kinds; i++) {
        pop = make("popup", kinds[i].style, kinds[i].owned ? wmain : 0, 0);
        ask(kinds[i].what, pop, pop, 'f');
        ask(kinds[i].what, pop, wmain, 'f');
        ask(kinds[i].what, pop, pop, 'x');
        ask("sent to main", wmain, pop, 'f');
        ask(kinds[i].what, pop, pop, 0);
        DestroyWindow(pop);
        pop = 0;
        drain();
    }
    lg("US64 end");
    _lclose(lf);
    return 0;
}
