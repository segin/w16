/**
 * @file ccq.c
 * @brief CCQ.EXE, a probe of the 16-bit COMMCTRL.DLL's other controls
 * (Windows for Workgroups 3.11's, or w16's shell/commctrl): the header, the
 * up-down control, the track bar and the drag lists (CCP.EXE has the
 * toolbar and the status bar). A window with one of each; C:\CCQ.LOG gets
 * what the functions and messages return and what the window is sent.
 *
 * Driven by a SNAP script (tests/scripts/winfile/obs/CC5.txt on), "cmd N":
 *   200 which classes there are, their styles
 *   201 how many bytes of arguments the functions take
 *   202 the up-down control's messages (WM_USER + 101 on), 203 its position
 *       with and without a buddy's text
 *   204 the track bar's messages, 205 with ticks and a selection
 *   206 the header's parts, texts, saved and restored; 207 its parts;
 *       213 its adjusting by the keyboard (WM_USER + 257)
 *   208 LBItemFromPt all over the list, 209 DrawInsert at item 2 (and away)
 *   210 which messages of WM_USER 0 to 300 each control answers
 *   211 what the drag list's message answers: 0; 212 a cursor (the next)
 */
#include <windows.h>

typedef HWND (WINAPI *MKHEAD)(LONG, LPCSTR, HWND, WORD);
typedef HWND (WINAPI *MKUD)(DWORD, int, int, int, int, HWND, int, HINSTANCE, HWND, int, int, int);
typedef BOOL (WINAPI *MKDRAG)(HWND);
typedef int (WINAPI *FROMPT)(HWND, POINT, BOOL);
typedef void (WINAPI *INSERT)(HWND, HWND, int);

static HINSTANCE inst, cc;
static HWND frame, head, ud, ud2, tb, tb2, edit, lb;
static HFILE lf = HFILE_ERROR;
static UINT dragmsg;
static int answer = 1;

/** @brief A line in C:\CCQ.LOG. */
static void out(LPCSTR f, ...)
{
    char t[300];
    int n = wvsprintf(t, f, (LPSTR)((LPSTR FAR *)&f + 1));
    t[n] = '\r';
    t[n + 1] = '\n';
    _lwrite(lf, t, n + 2);
    _lclose(lf);
    lf = _lopen("C:\\CCQ.LOG", OF_WRITE);
    _llseek(lf, 0, 2);
}

static FARPROC func(int ord)
{
    return GetProcAddress(cc, MAKEINTRESOURCE(ord));
}

/** @brief A control's name for the log. */
static LPCSTR who(HWND h)
{
    return h == head ? "header" : h == ud ? "updown" : h == ud2 ? "updown2" : h == tb ? "track" :
           h == tb2 ? "track2" : h == edit ? "edit" : h == lb ? "list" : h == frame ? "frame" : h ? "other" : "none";
}

/** @brief A window's class, style, place in the frame. */
static void about(LPCSTR what, HWND h)
{
    char c[40];
    RECT r;
    WNDCLASS wc;
    if (!h) {
        out("%s: none", what);
        return;
    }
    GetClassName(h, c, sizeof c);
    GetWindowRect(h, &r);
    ScreenToClient(frame, (LPPOINT)&r.left);
    ScreenToClient(frame, (LPPOINT)&r.right);
    out("%s: class %s style %08lX id %d at %d,%d,%d,%d", what, (LPSTR)c, GetWindowLong(h, GWL_STYLE),
        GetDlgCtrlID(h), r.left, r.top, r.right, r.bottom);
    if (GetClassInfo(cc, c, &wc))
        out("  class style %04X extra %d brush %d", wc.style, wc.cbWndExtra, (int)wc.hbrBackground);
}

static LONG sm(HWND h, LPCSTR name, UINT m, WPARAM w, LPARAM l)
{
    LONG r = SendMessage(h, m, w, l);
    out("%s %s %d %08lX -> %08lX", who(h), name, w, l, r);
    return r;
}

static FARPROC fn;
static WORD popped, fnax;

/** @brief Calls fn with twenty words, all 0. popped: how many bytes it took. */
static void call_zeros(void)
{
    _asm {
        push si
        push di
        mov di, sp
        mov cx, 20
        xor ax, ax
    again:
        push ax
        loop again
        call dword ptr fn
        mov fnax, ax
        mov ax, sp
        sub ax, di
        add ax, 40
        mov popped, ax
        mov sp, di
        pop di
        pop si
    }
}

static void updown(HWND h)
{
    sm(h, "SETRANGE", WM_USER + 101, 0, MAKELONG(100, 0));
    sm(h, "GETRANGE", WM_USER + 102, 0, 0);
    sm(h, "SETPOS", WM_USER + 103, 0, MAKELONG(42, 0));
    sm(h, "GETPOS", WM_USER + 104, 0, 0);
    sm(h, "SETPOS far", WM_USER + 103, 0, MAKELONG(400, 0));
    sm(h, "GETPOS", WM_USER + 104, 0, 0);
    out("  buddy %s", who((HWND)LOWORD(sm(h, "SETBUDDY none", WM_USER + 105, 0, 0) ? 0 : 0)));
    out("  buddy now %d", LOWORD(SendMessage(h, WM_USER + 106, 0, 0)) != 0);
    SendMessage(h, WM_USER + 105, (WPARAM)(h == ud ? edit : 0), 0);
    out("  buddy again %s", who((HWND)LOWORD(SendMessage(h, WM_USER + 106, 0, 0))));
    sm(h, "SETBASE 16", WM_USER + 109, 16, 0);
    sm(h, "GETBASE", WM_USER + 110, 0, 0);
    sm(h, "SETPOS 30", WM_USER + 103, 0, MAKELONG(30, 0));
    sm(h, "SETBASE 10", WM_USER + 109, 10, 0);
}

static void track(HWND h)
{
    sm(h, "GETRANGEMIN", WM_USER + 1, 0, 0);
    sm(h, "GETRANGEMAX", WM_USER + 2, 0, 0);
    sm(h, "SETRANGE", WM_USER + 6, TRUE, MAKELONG(10, 60));
    sm(h, "GETRANGEMIN", WM_USER + 1, 0, 0);
    sm(h, "GETRANGEMAX", WM_USER + 2, 0, 0);
    sm(h, "SETPOS", WM_USER + 5, TRUE, 30);
    sm(h, "GETPOS", WM_USER, 0, 0);
    sm(h, "SETPOS far", WM_USER + 5, TRUE, 300);
    sm(h, "GETPOS", WM_USER, 0, 0);
    sm(h, "SETPOS 35", WM_USER + 5, TRUE, 35);
    sm(h, "GETNUMTICS", WM_USER + 16, 0, 0);
}

static void do_cmd(WORD id)
{
    static LPCSTR names[] = { "HeaderWindow", "msctls_updown", "msctls_trackbar", "msctls_statusbar", "ToolbarWindow",
                              "msctls_progress", "msctls_hotkey", "ComboListBox" };
    static const int ords[] = { 3, 5, 9, 13, 14, 15, 16 };
    int i, k;
    RECT r;
    switch (id) {
    case 200:
        for (i = 0; i < sizeof names / sizeof names[0]; i++) {
            WNDCLASS wc;
            k = GetClassInfo(cc, names[i], &wc) || GetClassInfo(inst, names[i], &wc) || GetClassInfo(NULL, names[i], &wc);
            out("%s: %d style %04X", names[i], k, k ? wc.style : 0);
        }
        about("header", head);
        about("updown", ud);
        about("updown2", ud2);
        about("track", tb);
        about("track2", tb2);
        about("edit", edit);
        break;
    case 201:
        for (i = 0; i < sizeof ords / sizeof ords[0]; i++) {
            fn = func(ords[i]);
            if (!fn)
                continue;
            call_zeros();
            out("%d took %u bytes, returned %u", ords[i], popped, fnax);
        }
        break;
    case 202:
        updown(ud);
        updown(ud2);
        break;
    case 203: {
        char t[20];
        SetWindowText(edit, "77");
        sm(ud, "GETPOS of 77", WM_USER + 104, 0, 0);
        SetWindowText(edit, "abc");
        sm(ud, "GETPOS of abc", WM_USER + 104, 0, 0);
        sm(ud, "SETPOS 5", WM_USER + 103, 0, 5);
        GetWindowText(edit, t, sizeof t);
        out("text \"%s\"", (LPSTR)t);
        break;
    }
    case 204:
        track(tb);
        track(tb2);
        break;
    case 205:
        sm(tb, "SETTIC 20", WM_USER + 4, 0, 20);
        sm(tb, "SETTIC 40", WM_USER + 4, 0, 40);
        sm(tb, "GETTIC", WM_USER + 3, 0, 0);
        sm(tb, "SETSEL", WM_USER + 10, TRUE, MAKELONG(20, 40));
        sm(tb, "SELSTART", WM_USER + 17, 0, 0);
        sm(tb, "SELEND", WM_USER + 18, 0, 0);
        sm(tb2, "SETTICFREQ", WM_USER + 20, 10, 0);
        break;
    case 206: {
        /* the status bar's messages, as Print Manager sends them; its
           fifth's text with other flags */
        static int w[] = { 120, 80, 100, 60 };
        static LPCSTR sr[2] = { "CCQ", "CCQ.INI" };
        int g[6];
        out("header SETPARTS -> %08lX", SendMessage(head, WM_USER + 4, 4, (LPARAM)(LPVOID)w));
        for (i = 0; i < 4; i++)
            out("header SETTEXT -> %08lX", SendMessage(head, WM_USER + 1, i ? i : i | 0x400,
                (LPARAM)(LPSTR)(i == 0 ? "Name of it" : i == 1 ? "Size" : i == 2 ? "\tMiddle" : "\t\tRight")));
        for (i = 0; i < 6; i++)
            g[i] = -1;
        out("header GETPARTS -> %08lX", SendMessage(head, WM_USER + 6, 6, (LPARAM)(LPVOID)g));
        out("  %d %d %d %d %d %d", g[0], g[1], g[2], g[3], g[4], g[5]);
        out("header SAVE -> %08lX", SendMessage(head, WM_USER + 256, 1, (LPARAM)(LPVOID)sr));
        w[0] = 200;
        SendMessage(head, WM_USER + 4, 4, (LPARAM)(LPVOID)w);
        out("header RESTORE -> %08lX", SendMessage(head, WM_USER + 256, 0, (LPARAM)(LPVOID)sr));
        SendMessage(head, WM_USER + 6, 6, (LPARAM)(LPVOID)g);
        out("  %d %d %d %d %d %d", g[0], g[1], g[2], g[3], g[4], g[5]);
        about("header", head);
        break;
    }
    case 213:
        out("header ADJUST");
        out("header ADJUST -> %08lX", SendMessage(head, WM_USER + 257, 0, 0));
        break;
    case 207: {
        int g[6];
        for (i = 0; i < 6; i++)
            g[i] = -1;
        SendMessage(head, WM_USER + 6, 6, (LPARAM)(LPVOID)g);
        out("header parts %d %d %d %d %d %d", g[0], g[1], g[2], g[3], g[4], g[5]);
        break;
    }
    case 208: {
        FROMPT f = (FROMPT)func(14);
        POINT p;
        GetWindowRect(lb, &r);
        for (i = -8; i < r.bottom - r.top + 12; i += 9) {
            p.x = r.left + 10;
            p.y = r.top + i;
            out("LBItemFromPt y %d -> %d", i, f(lb, p, FALSE));
        }
        p.x = r.left - 5;
        p.y = r.top + 5;
        out("LBItemFromPt left of it -> %d", f(lb, p, FALSE));
        break;
    }
    case 209:
        ((INSERT)func(15))(frame, lb, 2);
        break;
    case 210: {
        static HWND *const all[] = { &head, &ud, &tb };
        for (k = 0; k < 3; k++)
            for (i = 0; i <= 300; i++) {
                LONG v = SendMessage(*all[k], WM_USER + i, 0, 0);
                if (v)
                    out("%s WM_USER + %d -> %08lX", who(*all[k]), i, v);
            }
        break;
    }
    case 211:
        answer = 0;
        break;
    case 212:
        answer++;
        break;
    }
}

LRESULT CALLBACK _export WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == dragmsg && dragmsg) {
        /* DRAGLISTINFO: the notification, the list, the pointer */
        UINT FAR *d = (UINT FAR *)lp;
        POINT p;
        p.x = d[2];
        p.y = d[3];
        ScreenToClient(frame, &p);
        out("drag list %d: %04X %s at %d,%d", wp, d[0], who((HWND)d[1]), p.x, p.y);
        return answer;
    }
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(lp) == 0 && wp >= 200 && wp < 250) {
            do_cmd(wp);
            return 0;
        }
        if (wp == 301)
            out("header: %04X item %d", HIWORD(lp), LOWORD(lp));
        else if (wp != 304)             /* (the edit's own) */
            out("WM_COMMAND %u from %s, %04X", wp, who((HWND)LOWORD(lp)), HIWORD(lp));
        return 0;
    case WM_HSCROLL:
    case WM_VSCROLL:
        out("%s code %u pos %d from %s", (LPSTR)(m == WM_HSCROLL ? "WM_HSCROLL" : "WM_VSCROLL"), wp, LOWORD(lp),
            who((HWND)HIWORD(lp)));
        return 0;
    case WM_SIZE:
        if (head)
            SendMessage(head, WM_SIZE, 0, 0);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    if (m >= WM_USER && m < 0xC000)
        out("message %04X %04X %08lX", m, wp, lp);
    return DefWindowProc(w, m, wp, lp);
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    int i;
    char t[20];
    FARPROC f;
    (void)prev; (void)cmd;
    inst = hi;
    lf = _lcreat("C:\\CCQ.LOG", 0);
    cc = LoadLibrary("COMMCTRL.DLL");
    if (cc < HINSTANCE_ERROR) {
        out("no COMMCTRL.DLL: %u", cc);
        return 1;
    }
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = hi;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = COLOR_WINDOW + 1;
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "CCQ";
    RegisterClass(&wc);
    if ((f = func(17)) != 0)
        ((void (WINAPI *)(void))f)();
    dragmsg = RegisterWindowMessage("commctrl_DragListMsg");
    frame = CreateWindow("CCQ", "CCQ", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 20, 20, 500, 400, NULL, NULL, hi, NULL);
    if ((f = func(9)) != 0)
        head = ((MKHEAD)f)(WS_CHILD | WS_VISIBLE | WS_BORDER | 1, "One\tTwo\tThree", frame, 301);
    edit = CreateWindow("Edit", "12", WS_CHILD | WS_VISIBLE | WS_BORDER, 20, 60, 80, 24, frame, (HMENU)304, hi, NULL);
    if ((f = func(16)) != 0) {
        /* UDS_SETBUDDYINT 2, UDS_ALIGNRIGHT 4, UDS_ARROWKEYS 20h; alone */
        ud = ((MKUD)f)(WS_CHILD | WS_VISIBLE | WS_BORDER | 0x26, 0, 0, 0, 0, frame, 302, hi, edit, 50, 0, 12);
        ud2 = ((MKUD)f)(WS_CHILD | WS_VISIBLE | WS_BORDER | 0x40, 160, 60, 50, 24, frame, 303, hi, NULL, 50, 0, 12);
    }
    tb = CreateWindow("msctls_trackbar", "", WS_CHILD | WS_VISIBLE, 20, 100, 200, 30, frame, (HMENU)305, hi, NULL);
    tb2 = CreateWindow("msctls_trackbar", "", WS_CHILD | WS_VISIBLE | WS_BORDER | 3, 20, 140, 200, 40, frame,
                       (HMENU)306, hi, NULL);
    lb = CreateWindow("ListBox", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 260, 60, 150, 100, frame,
                      (HMENU)307, hi, NULL);
    for (i = 1; i <= 12; i++) {
        wsprintf(t, "Line %d", i);
        SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
    }
    if ((f = func(13)) != 0)
        out("MakeDragList %d", ((MKDRAG)f)(lb));
    ShowWindow(frame, show);
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    _lclose(lf);
    return 0;
}
