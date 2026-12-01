/*
 * db1.c - DB1: an observer of the windowed DOS box (black-box probe for
 * WINOA386, ARCHITECTURE.md 12.11; tests/woaobs.sh).
 *
 * Started from WIN.INI run= (it has no visible window), it looks every
 * 250 ms at the top-level windows of module WINOLDAP's tasks (the DOS
 * box's window and any dialog or menu window of that task) and appends a
 * record to C:\DB1.LOG whenever what it sees of one has changed:
 *     == T <ms> win <hwnd> class <name> style <hex> ex? title "<text>"
 *     rect l t r b client w h icon i zoom z
 *     scroll h min max pos | v min max pos
 *     minmax <WM_GETMINMAXINFO's five points, ? where left as preset>
 *     sysmenu: each item "  [pos] id <hex> state <hex> "<text>"", popups
 *              indented below their item
 *     dialog children: class, id, style, rect (pixels in the client and
 *              dialog units), text; list boxes their items and selection,
 *              buttons their check state
 * The minimum and maximum it asks with WM_GETMINMAXINFO are preset to
 * 7777 so that the fields the window procedure leaves alone show as "?".
 * Nothing is changed in the windows it looks at (GetSystemMenu(FALSE) of
 * a window that has its own system menu returns it as it is).
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];
extern WORD FAR PASCAL K_WAITEVENT(HTASK);
extern BOOL FAR PASCAL U_INITAPP(HINSTANCE);

#define NSLOT 8
#define RECMAX 6000
static HWND slot_w[NSLOT];
static char *slot_r[NSLOT];
static char rec[RECMAX];
static int rn;
static HMODULE woa;

static void add(const char *s)
{
    int n = lstrlen(s);
    if (rn + n >= RECMAX - 1)
        n = RECMAX - 1 - rn;
    if (n > 0) {
        int i;
        for (i = 0; i < n; i++)
            rec[rn + i] = s[i];
        rn += n;
    }
    rec[rn] = 0;
}

static char line[400];

static void out_log(const char *s)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\DB1.LOG", &of, OF_WRITE);
    if (f == HFILE_ERROR)
        f = OpenFile("C:\\DB1.LOG", &of, OF_CREATE | OF_WRITE);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lclose(f);
}

static void menu(HMENU m, int depth)
{
    int i, n = GetMenuItemCount(m);
    char t[80], ind[12];
    for (i = 0; i < depth * 2 + 2 && i < 11; i++)
        ind[i] = ' ';
    ind[i] = 0;
    for (i = 0; i < n; i++) {
        UINT st = GetMenuState(m, i, MF_BYPOSITION);
        UINT id = GetMenuItemID(m, i);
        t[0] = 0;
        GetMenuString(m, i, t, sizeof t, MF_BYPOSITION);
        {
            /* the tab as \t */
            char u[100];
            int a, b = 0;
            for (a = 0; t[a] && b < 96; a++) {
                if (t[a] == '\t') { u[b++] = '\\'; u[b++] = 't'; }
                else u[b++] = t[a];
            }
            u[b] = 0;
            wsprintf(line, "%s[%d] id %04X state %04X \"%s\"\r\n", (LPSTR)ind, i, id, st, (LPSTR)u);
        }
        add(line);
        if (id == 0xFFFF) {
            HMENU s = GetSubMenu(m, i);
            if (s && depth < 3)
                menu(s, depth + 1);
        }
    }
}

static int dux, duy, sdux, sduy;

static void children(HWND d)
{
    HWND c;
    POINT o;
    o.x = o.y = 0;
    ClientToScreen(d, &o);
    for (c = GetWindow(d, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        char cls[32], t[100];
        RECT r;
        DWORD st = GetWindowLong(c, GWL_STYLE);
        GetClassName(c, cls, sizeof cls);
        t[0] = 0;
        SendMessage(c, WM_GETTEXT, sizeof t, (LPARAM)(LPSTR)t);
        GetWindowRect(c, &r);
        OffsetRect(&r, -o.x, -o.y);
        wsprintf(line, "  ctl %s id %d style %08lX px %d,%d %dx%d du %d,%d %dx%d \"%s\"",
                 (LPSTR)cls, GetDlgCtrlID(c), st, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 MulDiv(r.left, 4, dux), MulDiv(r.top, 8, duy),
                 MulDiv(r.right - r.left, 4, dux), MulDiv(r.bottom - r.top, 8, duy), (LPSTR)t);
        add(line);
        if (!lstrcmpi(cls, "Button")) {
            wsprintf(line, " check %d", (int)SendMessage(c, BM_GETCHECK, 0, 0));
            add(line);
        }
        if (!IsWindowEnabled(c))
            add(" disabled");
        add("\r\n");
        if (!lstrcmpi(cls, "ListBox")) {
            int i, n = (int)SendMessage(c, LB_GETCOUNT, 0, 0);
            wsprintf(line, "    count %d sel %d top %d\r\n", n, (int)SendMessage(c, LB_GETCURSEL, 0, 0),
                     (int)SendMessage(c, LB_GETTOPINDEX, 0, 0));
            add(line);
            for (i = 0; i < n && i < 40; i++) {
                t[0] = 0;
                if (SendMessage(c, LB_GETTEXTLEN, i, 0) < (LRESULT)sizeof t)
                    SendMessage(c, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
                wsprintf(line, "    [%d] \"%s\"\r\n", i, (LPSTR)t);
                add(line);
            }
        }
    }
}

static void describe(HWND w)
{
    char cls[32], t[100];
    RECT r, c;
    DWORD st = GetWindowLong(w, GWL_STYLE);
    rn = 0;
    rec[0] = 0;
    GetClassName(w, cls, sizeof cls);
    GetWindowText(w, t, sizeof t);
    GetWindowRect(w, &r);
    GetClientRect(w, &c);
    wsprintf(line, "win %04X class %s style %08lX owner %04X title \"%s\"\r\n", (WORD)w, (LPSTR)cls, st,
             (WORD)GetWindow(w, GW_OWNER), (LPSTR)t);
    add(line);
    wsprintf(line, "rect %d %d %d %d (%dx%d) client %dx%d icon %d zoom %d visible %d active %d focus %04X\r\n",
             r.left, r.top, r.right, r.bottom, r.right - r.left, r.bottom - r.top, c.right, c.bottom,
             IsIconic(w), IsZoomed(w), IsWindowVisible(w), GetActiveWindow() == w, (WORD)GetFocus());
    add(line);
    if (GetClassWord(w, GCW_HMODULE) == (WORD)woa && !(st & WS_CHILD)) {
        int a, b;
        MINMAXINFO mm;
        int i;
        int *p = (int *)&mm;
        GetScrollRange(w, SB_HORZ, &a, &b);
        wsprintf(line, "scroll h %d %d %d", a, b, GetScrollPos(w, SB_HORZ));
        add(line);
        GetScrollRange(w, SB_VERT, &a, &b);
        wsprintf(line, " | v %d %d %d\r\n", a, b, GetScrollPos(w, SB_VERT));
        add(line);
        for (i = 0; i < 10; i++)
            p[i] = 7777;
        SendMessage(w, WM_GETMINMAXINFO, 0, (LPARAM)(MINMAXINFO FAR *)&mm);
        add("minmax");
        for (i = 0; i < 10; i++) {
            if (p[i] == 7777)
                lstrcpy(line, " ?");
            else
                wsprintf(line, " %d", p[i]);
            add(line);
        }
        add(" (reserved, maxsize, maxpos, mintrack, maxtrack)\r\n");
        {
            HMENU m = GetSystemMenu(w, FALSE);
            if (m) {
                add("sysmenu\r\n");
                menu(m, 0);
            }
        }
    } else if (!(st & WS_CHILD)) {
        HFONT f = (HFONT)SendMessage(w, WM_GETFONT, 0, 0);
        dux = sdux;
        duy = sduy;
        if (f) {
            LOGFONT lf;
            TEXTMETRIC tm;
            HDC dc = GetDC(NULL);
            HFONT o = SelectObject(dc, f);
            GetTextMetrics(dc, &tm);
            SelectObject(dc, o);
            ReleaseDC(NULL, dc);
            GetObject(f, sizeof lf, &lf);
            wsprintf(line, "font \"%s\" height %d width %d weight %d charset %d pitch %02X; tm height %d ave %d max %d\r\n",
                     (LPSTR)lf.lfFaceName, lf.lfHeight, lf.lfWidth, lf.lfWeight, lf.lfCharSet, lf.lfPitchAndFamily,
                     tm.tmHeight, tm.tmAveCharWidth, tm.tmMaxCharWidth);
            add(line);
            dux = tm.tmAveCharWidth;
            duy = tm.tmHeight;
        }
        children(w);
    }
}

static void look(void)
{
    HWND w;
    int i;
    BOOL seen[NSLOT];
    for (i = 0; i < NSLOT; i++)
        seen[i] = FALSE;
    for (w = GetWindow(GetDesktopWindow(), GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT)) {
        HTASK t = GetWindowTask(w);
        HWND x;
        BOOL ours = GetClassWord(w, GCW_HMODULE) == (WORD)woa;
        /* a window of a WINOLDAP task (its dialogs): a task one of whose
           windows has WINOLDAP's class */
        if (!ours)
            for (x = GetWindow(GetDesktopWindow(), GW_CHILD); x; x = GetWindow(x, GW_HWNDNEXT))
                if (GetClassWord(x, GCW_HMODULE) == (WORD)woa && GetWindowTask(x) == t) {
                    ours = TRUE;
                    break;
                }
        if (!ours)
            continue;
        describe(w);
        for (i = 0; i < NSLOT; i++)
            if (slot_w[i] == w)
                break;
        if (i == NSLOT)
            for (i = 0; i < NSLOT; i++)
                if (!slot_w[i])
                    break;
        if (i == NSLOT)
            continue;
        seen[i] = TRUE;
        if (slot_w[i] != w || !slot_r[i] || lstrcmp(slot_r[i], rec)) {
            wsprintf(line, "== T %lu\r\n", GetTickCount());
            out_log(line);
            out_log(rec);
            if (!slot_r[i])
                slot_r[i] = (char *)LocalAlloc(LPTR, RECMAX);
            if (slot_r[i])
                lstrcpy(slot_r[i], rec);
            slot_w[i] = w;
        }
    }
    for (i = 0; i < NSLOT; i++)
        if (slot_w[i] && !seen[i]) {
            wsprintf(line, "== T %lu\r\ngone %04X\r\n", GetTickCount(), (WORD)slot_w[i]);
            out_log(line);
            slot_w[i] = 0;
            if (slot_r[i])
                slot_r[i][0] = 0;
        }
}

LRESULT FAR PASCAL DbWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    static BOOL busy;
    if (msg == WM_TIMER) {
        if (!busy) {
            busy = TRUE;
            woa = GetModuleHandle("WINOLDAP");
            if (woa)
                look();
            busy = FALSE;
        }
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

void __cdecl __far tmain(void)
{
    HINSTANCE hinst = (HINSTANCE)init_regs[5];
    WNDCLASS wc;
    MSG msg;
    HWND h;
    DWORD b;

    K_WAITEVENT(0);
    U_INITAPP(hinst);
    b = GetDialogBaseUnits();
    sdux = LOWORD(b);
    sduy = HIWORD(b);
    wsprintf(line, "DB1 started, dialog base units %d %d\r\n", sdux, sduy);
    out_log(line);
    {
        BYTE *z = (BYTE *)&wc;
        int i;
        for (i = 0; i < sizeof wc; i++)
            z[i] = 0;
    }
    wc.lpfnWndProc = DbWndProc;
    wc.hInstance = hinst;
    wc.lpszClassName = "DB1";
    if (!RegisterClass(&wc))
        return;
    h = CreateWindow("DB1", "DB1", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, hinst, NULL);
    SetTimer(h, 1, 250, NULL);
    while (GetMessage(&msg, NULL, 0, 0))
        DispatchMessage(&msg);
}
