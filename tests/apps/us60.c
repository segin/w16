/**
 * @file us60.c
 * @brief Probe US60: window hot keys (WM_SETHOTKEY, WM_GETHOTKEY,
 *        WM_SYSCOMMAND SC_HOTKEY, SwitchToThisWindow).
 *
 * Run as the shell it is instance A; it starts US60B.EXE (a renamed copy, a
 * module of its own), instance B. A's timer runs the steps below one after
 * the other: what WM_SETHOTKEY answers, then keys, played through
 * WH_JOURNALPLAYBACK (60 ms between two events, as a hand's), so that a run
 * is the same every time; real keys are pmhotlaunch's and pmhotwin's part
 * (tests/scripts/input). Both instances append to C:\US60.LOG: the keyboard,
 * activation, focus and position messages of their windows and their WH_CBT
 * calls, windows by class name; after each step A logs the state: the
 * active, focus and capture windows and the visible top-level windows in Z
 * order (* minimised, + maximised). C:\US60.END says the steps are done.
 * Boot-test case userhotkey compares w16's USER with Windows 3.1's.
 */
#include <windows.h>

#ifndef WM_SETHOTKEY
#define WM_SETHOTKEY 0x0032
#define WM_GETHOTKEY 0x0033
#endif
#ifndef SC_HOTKEY
#define SC_HOTKEY 0xF150
#endif

extern WORD __cdecl init_regs[7];       /* ax bx cx dx si di es */
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
extern void FAR PASCAL SwitchToThisWindow(HWND, BOOL);
extern void __cdecl call_keybd_event(WORD ax, WORD bx);         /* us29s.asm */

static char me = 'A';
static HINSTANCE hi;
static HWND wa, wa2, wap, wah, wac, wb;
static HHOOK cbt, kbd, jrn, shl;
static int step, settle;
static BOOL shown = TRUE, eat, refuse, dead, births;

/* ---- the log ---- */
static void __loadds lg(const char FAR *s)
{
    HFILE f = _lopen("C:\\US60.LOG", OF_READWRITE | OF_SHARE_DENY_NONE);
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\US60.LOG", 0);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lwrite(f, "\r\n", 2);
    _lclose(f);
}

static void wname(HWND h, char FAR *b)
{
    lstrcpy(b, !h ? "0" : h == HWND_BOTTOM ? "BOTTOM" : "-");
    if (h && IsWindow(h))
        GetClassName(h, b, 20);
}

static const struct { UINT m; const char *n; } names[] = {
    { WM_ACTIVATE, "ACTIVATE" }, { WM_SETFOCUS, "SETFOCUS" }, { WM_KILLFOCUS, "KILLFOCUS" },
    { WM_ENABLE, "ENABLE" }, { WM_ACTIVATEAPP, "ACTIVATEAPP" }, { WM_QUERYOPEN, "QUERYOPEN" },
    { WM_CANCELMODE, "CANCELMODE" }, { WM_WINDOWPOSCHANGING, "POSCHANGING" },
    { WM_WINDOWPOSCHANGED, "POSCHANGED" }, { WM_NCACTIVATE, "NCACTIVATE" }, { WM_SIZE, "SIZE" },
    { WM_KEYDOWN, "KEYDOWN" }, { WM_KEYUP, "KEYUP" }, { WM_CHAR, "CHAR" },
    { WM_SYSKEYDOWN, "SYSKEYDOWN" }, { WM_SYSKEYUP, "SYSKEYUP" }, { WM_SYSCHAR, "SYSCHAR" },
    { WM_SYSCOMMAND, "SYSCOMMAND" }, { WM_INITMENU, "INITMENU" }, { WM_MENUSELECT, "MENUSELECT" },
    { WM_SETHOTKEY, "SETHOTKEY" }, { WM_GETHOTKEY, "GETHOTKEY" }, { WM_NCCREATE, "NCCREATE" },
    { WM_CREATE, "CREATE" }, { WM_DESTROY, "DESTROY" }, { WM_NCDESTROY, "NCDESTROY" },
    { WM_SHOWWINDOW, "SHOWWINDOW" }, { 0, 0 }
};

static void logmsg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char b[160], c[24], d[24];
    const char *n = 0;
    int i;
    for (i = 0; names[i].n; i++)
        if (names[i].m == m)
            n = names[i].n;
    if (!n || (!births && (m == WM_NCCREATE || m == WM_CREATE || m == WM_DESTROY || m == WM_NCDESTROY ||
                           m == WM_SHOWWINDOW)))
        return;
    wname(h, c);
    d[0] = 0;
    switch (m) {
    case WM_ACTIVATE:
        wname((HWND)LOWORD(lp), d);
        wsprintf(b, "%c %s %s %d %s %04X", me, (LPSTR)c, (LPSTR)n, wp, (LPSTR)d, HIWORD(lp));
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        wname((HWND)wp, d);
        wsprintf(b, "%c %s %s %s", me, (LPSTR)c, (LPSTR)n, (LPSTR)d);
        break;
    case WM_NCACTIVATE:
    case WM_ACTIVATEAPP:
        wsprintf(b, "%c %s %s %d", me, (LPSTR)c, (LPSTR)n, wp);
        break;
    case WM_WINDOWPOSCHANGING:
    case WM_WINDOWPOSCHANGED: {
        WINDOWPOS FAR *p = (WINDOWPOS FAR *)lp;
        wname(p->hwndInsertAfter, d);
        wsprintf(b, "%c %s %s after=%s %04X", me, (LPSTR)c, (LPSTR)n, (LPSTR)d, p->flags);
        break;
    }
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_HOTKEY)
            wname((HWND)LOWORD(lp), d);
        else
            wsprintf(d, "%04X", LOWORD(lp));
        wsprintf(b, "%c %s %s %04X %s %04X%s", me, (LPSTR)c, (LPSTR)n, wp, (LPSTR)d, HIWORD(lp),
                 (LPSTR)(InSendMessage() ? " sent" : ""));
        break;
    case WM_MENUSELECT:
        if (LOWORD(lp) != 0xFFFF)
            return;
        /* fall through */
    case WM_INITMENU:
    case WM_NCCREATE:
    case WM_CREATE:
    case WM_DESTROY:
    case WM_NCDESTROY:
        wsprintf(b, "%c %s %s", me, (LPSTR)c, (LPSTR)n);
        break;
    default:
        wsprintf(b, "%c %s %s %04X %04X %04X", me, (LPSTR)c, (LPSTR)n, wp, LOWORD(lp), HIWORD(lp));
    }
    lg(b);
}

LRESULT CALLBACK __export __loadds cbt_proc(int code, WPARAM wp, LPARAM lp)
{
    char b[80], c[24];
    if (code == HCBT_SYSCOMMAND) {
        wsprintf(b, "%c CBT SYSCOMMAND %04X", me, wp);
        lg(b);
        if (refuse && (wp & 0xFFF0) == SC_HOTKEY)
            return 1;
    } else if (code == HCBT_ACTIVATE) {
        wname((HWND)wp, c);
        wsprintf(b, "%c CBT ACTIVATE %s", me, (LPSTR)c);
        lg(b);
    } else if (code == HCBT_KEYSKIPPED) {
        wsprintf(b, "%c CBT KEYSKIPPED %04X", me, wp);
        lg(b);
    }
    return CallNextHookEx(cbt, code, wp, lp);
}

/** @brief WH_SHELL, every task's: the windows it is told of. */
LRESULT CALLBACK __export __loadds shell_proc(int code, WPARAM wp, LPARAM lp)
{
    char b[80], c[24];
    wname((HWND)wp, c);
    wsprintf(b, "SHELL %d %s %s%s%08lX", code, (LPSTR)c, (LPSTR)(IsWindowVisible((HWND)wp) ? "visible " : ""),
             (LPSTR)(GetWindow((HWND)wp, GW_OWNER) ? "owned " : ""), lp);
    lg(b);
    return CallNextHookEx(shl, code, wp, lp);
}

/** @brief WH_KEYBOARD of A's own task that throws every key away. */
LRESULT CALLBACK __export __loadds kbd_proc(int code, WPARAM wp, LPARAM lp)
{
    char b[60];
    if (code == HC_ACTION) {
        wsprintf(b, "KBD %04X %s", wp, (LPSTR)(HIWORD(lp) & 0x8000 ? "up" : "down"));
        lg(b);
        return 1;
    }
    return CallNextHookEx(kbd, code, wp, lp);
}

/* ---- keys: a string of them, played through WH_JOURNALPLAYBACK. '^' '%'
   '+' Ctrl, Alt, Shift down for the next key, let go after it; '=' the next
   key pressed three times before it is let go; '~' the next key is a
   virtual key given as two hex digits ---- */
#define NEV 40
static WORD ev[NEV];                    /* the virtual key; 8000h let go */
static int nev, iev;
static BOOL alt;
static DWORD due;

LRESULT CALLBACK __export __loadds jrn_proc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_SKIP) {
        if ((BYTE)ev[iev] == VK_MENU)
            alt = !(ev[iev] & 0x8000);
        due = GetTickCount() + 60;
        if (++iev >= nev) {
            nev = 0;
            UnhookWindowsHookEx(jrn);
            settle = 4;
        }
        return 0;
    }
    if (code == HC_GETNEXT && iev < nev) {
        EVENTMSG FAR *e = (EVENTMSG FAR *)lp;
        WORD vk = (BYTE)ev[iev];
        BOOL up = (ev[iev] & 0x8000) != 0, sys = alt || vk == VK_MENU;
        DWORD now = GetTickCount();
        e->message = up ? (sys ? WM_SYSKEYUP : WM_KEYUP) : (sys ? WM_SYSKEYDOWN : WM_KEYDOWN);
        e->paramL = vk | (MapVirtualKey(vk, 0) << 8);
        e->paramH = 1;
        e->time = due;
        return (long)(due - now) > 0 ? due - now : 0;
    }
    return CallNextHookEx(jrn, code, wp, lp);
}

static int hex(char c)
{
    return c <= '9' ? c - '0' : c - 'A' + 10;
}

static void play(const char *s)
{
    WORD mods[3];
    int nm = 0, rep = 1;
    nev = iev = 0;
    for (; *s; s++) {
        WORD vk;
        if (*s == '^' || *s == '%' || *s == '+') {
            vk = *s == '^' ? VK_CONTROL : *s == '%' ? VK_MENU : VK_SHIFT;
            mods[nm++] = vk;
            ev[nev++] = vk;
            continue;
        }
        if (*s == '=') {
            rep = 3;
            continue;
        }
        vk = *s;
        if (vk == '~') {
            vk = hex(s[1]) * 16 + hex(s[2]);
            s += 2;
        }
        for (; rep; rep--)
            ev[nev++] = vk;
        rep = 1;
        ev[nev++] = vk | 0x8000;
        while (nm)
            ev[nev++] = mods[--nm] | 0x8000;
    }
    due = GetTickCount() + 60;
    jrn = SetWindowsHookEx(WH_JOURNALPLAYBACK, (HOOKPROC)jrn_proc, hi, 0);
}

/**
 * @brief Keys as the keyboard driver reports them, through USER's own event
 *        procedure (USER.289), all at once: 3.1 plays no journal while a
 *        window is system modal.
 */
static void ctrl_alt(WORD vk)
{
    static const WORD mod[2] = { VK_CONTROL, VK_MENU };
    int i;
    for (i = 0; i < 2; i++)
        call_keybd_event(mod[i], MapVirtualKey(mod[i], 0));
    call_keybd_event(vk, MapVirtualKey(vk, 0));
    call_keybd_event(vk | 0x8000, MapVirtualKey(vk, 0));
    for (i = 1; i >= 0; i--)
        call_keybd_event(mod[i] | 0x8000, MapVirtualKey(mod[i], 0));
}

/* ---- the steps ---- */
static void set(const char *what, HWND h, WORD key)
{
    char b[100];
    LRESULT r = SendMessage(h, WM_SETHOTKEY, key, 0), g = SendMessage(h, WM_GETHOTKEY, 0, 0);
    wsprintf(b, "set %s %04X = %08lX, get %08lX", (LPSTR)what, key, r, g);
    lg(b);
}

static void state(void)
{
    char b[300], c[24];
    HWND w;
    lstrcpy(b, "state act=");
    wname(GetActiveWindow(), c);
    lstrcat(b, c);
    lstrcat(b, " foc=");
    wname(GetFocus(), c);
    lstrcat(b, c);
    lstrcat(b, " cap=");
    wname(GetCapture(), c);
    lstrcat(b, c);
    lstrcat(b, " z:");
    for (w = GetWindow(GetDesktopWindow(), GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        if (IsWindowVisible(w) && lstrlen(b) < 240) {
            wname(w, c);
            lstrcat(b, " ");
            lstrcat(b, c);
            if (IsIconic(w))
                lstrcat(b, "*");
            if (IsZoomed(w))
                lstrcat(b, "+");
        }
    lg(b);
}

static HWND make(const char *cls, DWORD style, int x, int y, HWND owner)
{
    WNDCLASS wc;
    LRESULT FAR PASCAL __export __loadds wnd_proc(HWND, UINT, WPARAM, LPARAM);
    wc.style = 0;
    wc.lpfnWndProc = wnd_proc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = LoadIcon(0, IDI_APPLICATION);
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = 0;
    wc.lpszClassName = cls;
    RegisterClass(&wc);
    return CreateWindow(cls, cls, style, x, y, 200, 120, owner, 0, hi, 0);
}

static void clear_all(void)
{
    HWND w;
    for (w = GetWindow(GetDesktopWindow(), GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        SendMessage(w, WM_SETHOTKEY, 0, 0);
}

static void hotkey_cmd(const char *what, HWND to, WPARAM cmd, HWND target)
{
    char b[80];
    wsprintf(b, "send %s %04X = %08lX", (LPSTR)what, cmd,
             SendMessage(to, WM_SYSCOMMAND, cmd, MAKELONG(target, 0)));
    lg(b);
}

/**
 * @brief One step.
 * @param n its number
 * @return its name, or 0 when there are no more
 */
static const char *run(int n)
{
    MSG m;
    char b[80];
    DWORD t;
    HWND h;
    switch (n) {
    case 0:
        lg("== answers");
        set("A Ctrl+Alt+Esc", wa, 0x061B);
        set("A Ctrl+Alt+Space", wa, 0x0620);
        set("A Ctrl+Alt+Tab", wa, 0x0609);
        set("A Tab", wa, 0x0009);
        set("child", wac, 0x0641);
        set("child Esc", wac, 0x061B);
        set("A none, none before", wa, 0);
        set("A F12", wa, 0x007B);
        set("A2 Shift+F11", wa2, 0x017A);
        set("A again", wa, 0x0641);
        set("A2 the same", wa2, 0x0641);
        set("A2 the same again", wa2, 0x0641);
        set("A2 another", wa2, 0x0642);
        set("A A2's", wa, 0x0642);
        set("A its own again", wa, 0x0642);
        set("A none", wa, 0);
        set("A none again", wa, 0);
        set("A ext Insert", wa, 0x0E2D);
        set("A high bits", wa, 0xF641);
        set("A Print Screen", wa, 0x002C);
        set("A modifiers alone", wa, 0x0600);
        set("A Ctrl", wa, 0x0011);
        set("hidden", wah, 0x0648);
        set("A the hidden one's", wa, 0x0648);
        set("popup", wap, 0x0650);
        set("desktop", GetDesktopWindow(), 0x0651);
        set("desktop none", GetDesktopWindow(), 0);
        set("B", wb, 0x0652);
        set("no window", 0, 0x0653);
        h = make("US60X", WS_OVERLAPPED, 0, 0, 0);
        set("X", h, 0x0654);
        set("A X's", wa, 0x0654);
        ShowWindow(h, SW_SHOWNOACTIVATE);
        set("A X's, X visible", wa, 0x0654);
        DestroyWindow(h);
        set("A X's, X gone", wa, 0x0654);
        set("gone", h, 0x0654);
        EnableWindow(wa2, FALSE);
        set("disabled", wa2, 0x0655);
        EnableWindow(wa2, TRUE);
        clear_all();
        return "";
    case 1: set("B", wb, 0x0642); set("A", wa, 0x007B); set("A2", wa2, 0x017A); play("^%B"); return "== B's key from A";
    case 2: play("~7B"); return "== A's F12 from B";
    case 3: play("+~7A"); return "== A2's Shift+F11 from A";
    case 4: play("~7A"); return "== F11 without Shift";
    case 5: play("^%+B"); return "== B's key with Shift too";
    case 6: play("^B"); return "== B's key without Alt";
    case 7: SetFocus(wa); play("~7B"); return "== A's key, A active";
    case 8: play("^%=B"); return "== B's key held down";
    case 9: set("B", wb, 0x0E2D); SetFocus(wa); play("^%~2D"); return "== the extended bit";
    case 10: set("B", wb, 0x002C); play("~2C"); return "== Print Screen";
    case 11: set("B", wb, 0x0011); play("^"); ev[0] = VK_CONTROL; ev[1] = VK_CONTROL | 0x8000; nev = 2; return "== Ctrl alone";
    case 12: SetFocus(wa); set("A2", wa2, 0x064B); set("B", wb, 0x064B); play("^%K"); return "== two windows, one key";
    case 13: SetFocus(wa); set("A2", wa2, 0); play("^%K"); return "== the first one's taken away";
    case 14: SetFocus(wa); clear_all(); set("hidden", wah, 0x0648); set("B", wb, 0x0648); play("^%H");
        return "== the first one hidden";
    case 15: clear_all(); SetFocus(wa); set("B", wb, 0x0642); ShowWindow(wb, SW_SHOWMINNOACTIVE); return "== made an icon";
    case 16: play("^%B"); return "== its key";
    case 17: ShowWindow(wb, SW_SHOWMAXIMIZED); SetFocus(wa); return "== B maximised, A";
    case 18: play("^%B"); return "== its key";
    case 19: ShowWindow(wb, SW_SHOWNORMAL); SetFocus(wa); set("A", wa, 0x0641); return "== B as it was, A";
    case 20: MessageBox(wa, "box", "US60 MB", MB_OK); lg("box gone"); return "";
    case 21: play("^%B"); return "== B's key from A's message box";
    case 22: play("^%A"); return "== A's key, its box up";
    case 23: play("~0D"); return "== Enter";
    case 24: SetFocus(wap); SetFocus(wb); return "== A's popup last active, B";
    case 25: play("^%A"); return "== A's key";
    case 26: SetFocus(wa); eat = TRUE; play("^%B"); return "== A keeps SC_HOTKEY";
    case 27: eat = FALSE; play("% "); return "== A's control menu";
    case 28: play("^%B"); return "== B's key";
    case 29: play("~1B~1B"); return "== Esc";
    case 30: SetFocus(wa); SetCapture(wa); play("^%B"); return "== B's key, A has the capture";
    case 31: ReleaseCapture(); SetFocus(wa); SetSysModalWindow(wa); ctrl_alt('B'); return "== B's key, A system modal";
    case 32: SetSysModalWindow(0); SetFocus(wa);
        kbd = SetWindowsHookEx(WH_KEYBOARD, (HOOKPROC)kbd_proc, hi, GetCurrentTask());
        play("^%B"); return "== WH_KEYBOARD";
    case 33: UnhookWindowsHookEx(kbd); SetFocus(wa); refuse = TRUE; play("^%B"); return "== WH_CBT refuses";
    case 34: refuse = FALSE; play("^%B"); lg("== PM_NOREMOVE");
        for (t = GetTickCount(); GetTickCount() - t < 1500; ) {
            if (!PeekMessage(&m, 0, 0, 0, PM_NOREMOVE))
                continue;
            if (m.message == WM_SYSCOMMAND) {
                wsprintf(b, "peeked SYSCOMMAND %04X", m.wParam);
                lg(b);
                break;
            }
            if (PeekMessage(&m, 0, m.message, m.message, PM_REMOVE) && m.message != WM_TIMER)
                DispatchMessage(&m);
        }
        return "";
    case 35: SetFocus(wa); EnableWindow(wb, FALSE); play("^%B"); return "== B disabled";
    case 36: EnableWindow(wb, TRUE); SetFocus(wa); EnableWindow(wa, FALSE); play("^%B"); return "== A, active, disabled";
    case 37: EnableWindow(wa, TRUE); SetFocus(wa); hotkey_cmd("A2", wa2, SC_HOTKEY, wb); return "== sent to A2";
    case 38: SetFocus(wa); EnableWindow(wa2, FALSE); hotkey_cmd("A2, disabled", wa2, SC_HOTKEY, wb);
        EnableWindow(wa2, TRUE); return "== sent to A2, disabled";
    case 39: SetFocus(wa); hotkey_cmd("the child", wac, SC_HOTKEY + 5, wb); return "== sent to the child, F155";
    case 40: SetFocus(wa); hotkey_cmd("A, no window", wa, SC_HOTKEY, (HWND)0x7FF1); return "== no window";
    case 41: SetFocus(wa); SwitchToThisWindow(wb, FALSE); return "== SwitchToThisWindow, FALSE";
    case 42: SetFocus(wa); SwitchToThisWindow(wa2, TRUE); return "== SwitchToThisWindow, TRUE";
    case 43: SetFocus(wa); ShowWindow(wb, SW_SHOWMINNOACTIVE); SwitchToThisWindow(wb, FALSE);
        return "== SwitchToThisWindow of an icon, FALSE";
    case 44: ShowWindow(wb, SW_SHOWNORMAL); SetFocus(wa); play("% "); return "== A's control menu";
    case 45: play("~12"); return "== Alt alone, the menu up";
    case 46: SetFocus(wa); set("B", wb, 0x007A); play("% "); return "== A's control menu";
    case 47: play("~7A"); return "== B's F11, the menu up";
    case 48: play("~12"); return "== Alt";
    case 49: play("~7A"); return "== B's F11, no menu";
    case 50: SetFocus(wa); births = TRUE; shl = SetWindowsHookEx(WH_SHELL, (HOOKPROC)shell_proc, hi, 0);
        lg("top-level, hidden");
        h = make("US60X", WS_OVERLAPPEDWINDOW, 0, 300, 0);
        lg("shown"); ShowWindow(h, SW_SHOWNOACTIVATE);
        lg("destroyed"); DestroyWindow(h);
        lg("top-level, visible");
        h = make("US60X", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 300, 0);
        lg("minimised"); ShowWindow(h, SW_SHOWMINNOACTIVE);
        lg("destroyed"); DestroyWindow(h);
        lg("popup"); h = make("US60X", WS_POPUP, 0, 300, 0); DestroyWindow(h);
        lg("owned"); h = make("US60X", WS_POPUP, 0, 300, wa); DestroyWindow(h);
        lg("child"); h = make("US60X", WS_CHILD, 0, 300, wa); DestroyWindow(h);
        lg("combo box"); h = CreateWindow("COMBOBOX", "", WS_CHILD | CBS_DROPDOWN, 0, 0, 60, 60, wa, (HMENU)7, hi, 0);
        DestroyWindow(h);
        return "== WH_SHELL";
    case 51: MessageBox(wa, "box", "US60 MB", MB_OK); return "";
    case 52: play("~0D"); return "== Enter";
    case 53: play("% "); return "== a menu";
    case 54: play("~12"); return "== Alt";
    case 55: births = FALSE; UnhookWindowsHookEx(shl); SetFocus(wa); return "== end";
    }
    return 0;
}

LRESULT FAR PASCAL __export __loadds wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_TIMER && wp == 1) {
        int n = step;
        const char *s;
        if (nev || dead)
            return 0;
        if (!wb) {
            if ((wb = FindWindow("US60B", 0)) == 0 || !IsWindowVisible(wb))
                wb = 0;
            settle = 6;
            return 0;
        }
        if (settle > 0) {
            settle--;
            return 0;
        }
        if (!shown) {
            shown = TRUE;
            state();
            return 0;
        }
        shown = FALSE;
        settle = 5;
        step++;
        {
            char b[12];
            wsprintf(b, "step %d", n);
            lg(b);
        }
        s = run(n);
        if (s && *s)
            lg(s);
        if (!s) {
            HFILE f = _lcreat("C:\\US60.END", 0);
            _lwrite(f, "end\r\n", 5);
            _lclose(f);
            dead = TRUE;
        }
        return 0;
    }
    logmsg(h, m, wp, lp);
    if (eat && m == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_HOTKEY)
        return 0;
    return DefWindowProc(h, m, wp, lp);
}

int __cdecl tmain(void)
{
    LPSTR c = MAKELP(init_regs[6], init_regs[1]);
    MSG m;
    while (*c == ' ')
        c++;
    if (*c == 'B')
        me = 'B';
    hi = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hi);
    cbt = SetWindowsHookEx(WH_CBT, (HOOKPROC)cbt_proc, hi, GetCurrentTask());
    if (me == 'B')
        make("US60B", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 300, 200, 0);
    else {
        wa = make("US60A", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 10, 10, 0);
        wac = make("US60Ac", WS_CHILD | WS_VISIBLE, 10, 10, wa);
        ShowWindow(wa, SW_SHOWNORMAL);
        wa2 = make("US60A2", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 150, 0);
        wap = make("US60Ap", WS_POPUP | WS_CAPTION | WS_VISIBLE, 250, 40, wa);
        wah = make("US60Ah", WS_OVERLAPPEDWINDOW, 100, 100, 0);
        SetFocus(wa);
        SetTimer(wa, 1, 110, 0);
        WinExec("US60B.EXE B", SW_SHOWNORMAL);
    }
    while (GetMessage(&m, 0, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return 0;
}
