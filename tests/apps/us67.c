/**
 * @file us67.c
 * @brief US67.EXE: what list boxes and drop-down combo boxes tell their parent when they are used with the mouse and the
 *        keyboard, and what is then chosen, open and captured (GitHub issues 11 and 12).
 * Started by run= on QEMU's PC, its input from tests/scripts/qemu/us67.txt (boot-test case listclick); C:\US67.LOG, each line
 * on the disk at once. F9 logs what the controls hold, F8 opens or closes the first combo box by message, F7 takes the focus
 * away from it. The boxes' places are the script's: 1 a CBS_DROPDOWNLIST, 2 a CBS_DROPDOWN, 3 a list box, 4 one with
 * LBS_MULTIPLESEL, 5 one of three items.
 */
#include <windows.h>

#define BOXES 5

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show);

static HWND box[BOXES + 1], drop[BOXES + 1], top;
static char line[200];

static void lg(const char *fmt, ...)
{
    HFILE f = _lopen("C:\\US67.LOG", OF_WRITE);
    int n = wvsprintf(line, fmt, (LPSTR)(&fmt + 1));
    line[n++] = '\r';
    line[n++] = '\n';
    _llseek(f, 0, 2);
    _lwrite(f, line, n);
    _lclose(f);
}

static LPCSTR who(HWND h)
{
    int i;
    for (i = 1; i <= BOXES; i++) {
        if (h == box[i])
            return "box";
        if (h && h == drop[i])
            return "its list";
    }
    return h == top ? "the window" : h ? "another" : "nobody";
}

static int ask(int i, UINT combo, UINT list)
{
    return (int)SendMessage(box[i], i <= 2 ? combo : list, 0, 0);
}

static void state(void)
{
    static int step;
    char t[20];
    int i;
    lg("==%d==", ++step);
    for (i = 1; i <= BOXES; i++) {
        t[0] = 0;
        if (i <= 2)
            GetWindowText(box[i], t, sizeof t);
        lg("%d: chosen %d \"%s\", top %d, selected %d", i, ask(i, CB_GETCURSEL, LB_GETCURSEL), (LPSTR)t,
           (int)SendMessage(i <= 2 ? drop[i] : box[i], LB_GETTOPINDEX, 0, 0), i == 4 ? ask(4, 0, LB_GETSELCOUNT) : 0);
    }
}

static void told(int i, int code)
{
    static const char *const cbn[] = { "0", "SELCHANGE", "DBLCLK", "SETFOCUS", "KILLFOCUS", "EDITCHANGE", "EDITUPDATE", "DROPDOWN",
                                              "CLOSEUP" };
    static const char *const lbn[] = { "0", "SELCHANGE", "DBLCLK", "SELCANCEL", "SETFOCUS", "KILLFOCUS" };
    if (i <= 2)
        lg("%d CBN_%s: chosen %d, %s, mouse %s", i, (LPSTR)(code >= 0 && code < 9 ? cbn[code] : "?"), ask(i, CB_GETCURSEL, 0),
           (LPSTR)(ask(i, CB_GETDROPPEDSTATE, 0) ? "open" : "closed"), who(GetCapture()));
    else
        lg("%d LBN_%s: chosen %d, mouse %s, button %s", i, (LPSTR)(code >= 0 && code < 6 ? lbn[code] : "?"), ask(i, 0, LB_GETCURSEL),
           who(GetCapture()), (LPSTR)(GetKeyState(VK_LBUTTON) < 0 ? "down" : "up"));
}

LRESULT CALLBACK __export TopProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && lp)
        told(wp, HIWORD(lp));
    else if (m == WM_LBUTTONDOWN)
        SetFocus(h);
    return DefWindowProc(h, m, wp, lp);
}

/* a combo box's list is the only ComboLBox that is new */
BOOL CALLBACK __export Found(HWND h, LPARAM i)
{
    char c[20];
    GetClassName(h, c, sizeof c);
    if (lstrcmpi(c, "ComboLBox") || GetWindowTask(h) != GetCurrentTask() || h == drop[1])
        return TRUE;
    drop[(int)i] = h;
    return FALSE;
}

static void make(HINSTANCE inst, int i, DWORD style, int x, int y, int cx, int cy, int items)
{
    char t[20];
    int k;
    box[i] = CreateWindow(i <= 2 ? "COMBOBOX" : "LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | style, x, y, cx, cy, top, (HMENU)i, inst, 0);
    for (k = 0; k < items; k++) {
        wsprintf(t, "Item %d", k);
        SendMessage(box[i], i <= 2 ? CB_ADDSTRING : LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
    }
    if (i > 2)
        return;
    SendMessage(box[i], CB_SETCURSEL, 1, 0);
    EnumWindows((WNDENUMPROC)Found, i);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static WNDCLASS c;
    MSG m;
    (void)prev, (void)cmd, (void)show;
    _lclose(_lcreat("C:\\US67.LOG", 0));
    c.lpfnWndProc = (WNDPROC)TopProc;
    c.hInstance = inst;
    c.hCursor = LoadCursor(0, IDC_ARROW);
    c.hbrBackground = COLOR_WINDOW + 1;
    c.lpszClassName = "US67";
    RegisterClass(&c);
    top = CreateWindow("US67", "US67", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 630, 440, 0, 0, inst, 0);
    make(inst, 1, CBS_DROPDOWNLIST, 20, 20, 200, 130, 30);
    make(inst, 2, CBS_DROPDOWN, 270, 20, 200, 130, 30);
    make(inst, 3, WS_BORDER | LBS_NOTIFY, 20, 220, 150, 100, 40);
    make(inst, 4, WS_BORDER | LBS_NOTIFY | LBS_MULTIPLESEL, 200, 220, 150, 100, 40);
    make(inst, 5, WS_BORDER | LBS_NOTIFY, 380, 220, 150, 100, 3);
    SetFocus(top);
    while (GetMessage(&m, 0, 0, 0)) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_F9)
            state();
        else if (m.message == WM_KEYDOWN && m.wParam == VK_F8)
            SendMessage(box[1], CB_SHOWDROPDOWN, !SendMessage(box[1], CB_GETDROPPEDSTATE, 0, 0), 0);
        else if (m.message == WM_KEYDOWN && m.wParam == VK_F7)
            SetFocus(top);
        else {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    return 0;
}
