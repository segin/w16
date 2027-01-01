/**
 * @file main.c
 * @brief w16 Minesweeper: the window, the mouse, the menus, dialogs, sound
 * and settings (ARCHITECTURE.md 15.37).
 *
 * The window is Windows 3.1's to the pixel, and WINMINE.INI is the same.
 * Every cell's picture follows from the game and the mouse (picture());
 * shown[] holds what is on the screen, so that only what changes is drawn.
 */
#include "winmine.h"

#define CELL        16
#define XFIELD      12                  /* the first cell's corner */
#define YFIELD      55
#define FACE        24
#define XDIGITS     17
#define YDIGITS     16
#define DIGITW      13
#define DIGITH      23
#define TIMER       1
#define NAMELEN     32

static HINSTANCE hinst;
static HWND hwndMain;
static HMENU hmenu;
static char szApp[] = "Minesweeper", szIni[] = "WINMINE.INI", szHelp[] = "WINMINE.HLP";
static char szNobody[] = "Anonymous";

static MGAME g;
static unsigned long seed;
static int seconds;                     /* on the clock */
static BOOL running;                    /* it goes */

/* settings */
static int level, rows, cols, mines;    /* level 0 to 2, 3 the player's own */
static int marks, color, sound, tick, menu;
static int xpos, ypos;                  /* the client area's corner, + 1 */
static int best[3];
static char names[3][NAMELEN];
static BOOL dirty;                      /* to be written */
static BOOL fitting;                    /* fit() moves the window */

/* the screen */
static BOOL low, mono;                  /* EGA's height; two colours only */
static int cxClient, cyClient;
static HBITMAP hbmCells, hbmDigits, hbmFaces;
static BYTE shown[MG_MAXH + 2][MG_MAXW + 2];
#define NOTHING     255

/* what the mouse does */
#define DRAG_NONE   0
#define DRAG_ONE    1                   /* one cell held down */
#define DRAG_AROUND 2                   /* those around it too */
#define DRAG_FACE   3
static int drag;
static int xat, yat;                    /* the cell under it, or 0, 0 */
static BOOL on_face;

/* the word that shows where mines are */
static const char word[] = "XYZZY";
static int typed;
static BOOL told, always;

/* ---- settings ---- */

/** @brief A number from WINMINE.INI, kept between lo and hi. */
static int ini_get(LPCSTR key, int def, int lo, int hi)
{
    int v = (int)GetPrivateProfileInt(szApp, key, def, szIni);
    return v < lo ? lo : v > hi ? hi : v;
}

static void ini_put(LPCSTR key, int v)
{
    char s[8];
    wsprintf(s, "%d", v);
    WritePrivateProfileString(szApp, key, s, szIni);
}

/** @brief The settings read. */
static void load_settings(void)
{
    char k[8];
    int i;
    level = ini_get("Difficulty", 0, 0, 3);
    rows = ini_get("Height", MG_MINH, MG_MINH, low ? 16 : MG_MAXH);
    cols = ini_get("Width", MG_MINW, MG_MINW, MG_MAXW);
    mines = ini_get("Mines", MG_MINMINES, MG_MINMINES, mg_most(cols, rows));
    xpos = ini_get("Xpos", 80, 0, 32000);
    ypos = ini_get("Ypos", 80, 0, 32000);
    sound = ini_get("Sound", 0, 0, 3);
    marks = ini_get("Mark", 1, 0, 1);
    menu = ini_get("Menu", 0, 0, 2);
    tick = ini_get("Tick", 0, 0, 1);
    color = ini_get("Color", !mono, 0, !mono);
    for (i = 0; i < 3; i++) {
        wsprintf(k, "Time%d", i + 1);
        best[i] = ini_get(k, 999, 0, 999);
        if (!best[i])                   /* (no number: a win takes a second at least) */
            best[i] = 999;
        wsprintf(k, "Name%d", i + 1);
        GetPrivateProfileString(szApp, k, szNobody, names[i], NAMELEN, szIni);
    }
}

/** @brief The settings written, when something has changed. */
static void save_settings(void)
{
    char k[8];
    int i;
    if (!dirty)
        return;
    dirty = FALSE;
    if (sound > 1)
        ini_put("Sound", sound);
    ini_put("Difficulty", level);
    ini_put("Height", rows);
    ini_put("Width", cols);
    ini_put("Mines", mines);
    ini_put("Mark", marks);
    ini_put("Color", color);
    ini_put("Xpos", xpos);
    ini_put("Ypos", ypos);
    for (i = 0; i < 3; i++) {
        wsprintf(k, "Time%d", i + 1);
        ini_put(k, best[i]);
    }
    for (i = 0; i < 3; i++) {
        wsprintf(k, "Name%d", i + 1);
        WritePrivateProfileString(szApp, k, names[i], szIni);
    }
}

/* ---- sound: only when WINMINE.INI asks for it ---- */

static const BYTE tune_won[] = { 25, 29, 32, 37, 32, 37, 0 };
static const BYTE tune_lost[] = { 30, 26, 23, 18, 0 };
static const BYTE tune_tick[] = { 61, 0 };
static BOOL voice;

/** @brief The speaker taken or given back. */
static void sound_on(BOOL on)
{
    if (on && !voice) {
        voice = OpenSound() >= 1;
        if (!voice)
            sound = 2;
    } else if (!on && voice) {
        StopSound();
        CloseSound();
        voice = FALSE;
    }
}

static void play(const BYTE *tune, int length)
{
    if (!voice)
        return;
    StopSound();
    SetVoiceAccent(1, 160, 128, S_LEGATO, 0);
    for (; *tune; tune++)
        SetVoiceNote(1, *tune, length, 0);
    StartSound();
}

/* ---- pictures ---- */

/**
 * @brief A strip of pictures as a bitmap of the screen's. On EGA's 350 lines
 * the greys are one step darker, to keep apart there.
 */
static HBITMAP load_strip(HDC hdc, int id)
{
    struct { BITMAPINFOHEADER h; RGBQUAD q[16]; } bi;
    HRSRC r = FindResource(hinst, MAKEINTRESOURCE(id + !color), RT_BITMAP);
    HGLOBAL h = r ? LoadResource(hinst, r) : 0;
    BYTE FAR *p = h ? LockResource(h) : NULL;
    HBITMAP bm = 0;
    int i;
    if (p) {
        bi = *(struct { BITMAPINFOHEADER h; RGBQUAD q[16]; } FAR *)p;
        for (i = 0; low && color && i < 16; i++)
            if (bi.q[i].rgbRed == bi.q[i].rgbGreen && bi.q[i].rgbRed == bi.q[i].rgbBlue) {
                BYTE v = bi.q[i].rgbRed;
                bi.q[i].rgbRed = bi.q[i].rgbGreen = bi.q[i].rgbBlue = v == 192 ? 128 : v == 128 ? 64 : v;
            }
        bm = CreateDIBitmap(hdc, &bi.h, CBM_INIT, p + sizeof bi, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS);
        UnlockResource(h);
    }
    if (h)
        FreeResource(h);
    return bm;
}

static void free_pictures(void)
{
    if (hbmCells)
        DeleteObject(hbmCells);
    if (hbmDigits)
        DeleteObject(hbmDigits);
    if (hbmFaces)
        DeleteObject(hbmFaces);
    hbmCells = hbmDigits = hbmFaces = 0;
}

/** @brief The pictures for the colours chosen. @return FALSE: no memory */
static BOOL load_pictures(void)
{
    HDC hdc = GetDC(NULL);
    free_pictures();
    hbmCells = load_strip(hdc, IDB_CELLS);
    hbmDigits = load_strip(hdc, IDB_DIGITS);
    hbmFaces = load_strip(hdc, IDB_FACES);
    ReleaseDC(NULL, hdc);
    return hbmCells && hbmDigits && hbmFaces;
}

/** @brief Is this cell held down by the mouse? */
static BOOL held(int x, int y)
{
    if (!xat || drag != DRAG_ONE && drag != DRAG_AROUND)
        return FALSE;
    if (drag == DRAG_ONE)
        return x == xat && y == yat;
    return x >= xat - 1 && x <= xat + 1 && y >= yat - 1 && y <= yat + 1;
}

/** @brief The picture of a cell as it stands. */
static int picture(int x, int y)
{
    int c = g.c[y][x], m = c & MG_LOW;
    if (c & MG_OPEN)
        return m;
    if (c & MG_BLOWN)
        return CELL_BLOWN;
    if (g.state == MG_WON)
        return CELL_FLAG;               /* (only mines are covered) */
    if (g.state == MG_LOST) {
        if (m == MG_FLAG)
            return c & MG_MINE ? CELL_FLAG : CELL_WRONG;
        if (c & MG_MINE)
            return CELL_MINE;
    }
    if (m == MG_FLAG)
        return CELL_FLAG;
    if (held(x, y))
        return m == MG_QUERY ? CELL_QUERYDOWN : 0;
    return m == MG_QUERY ? CELL_QUERY : CELL_COVERED;
}

/** @brief Draws the cells. @param clip those it touches; NULL: those whose
 * picture is another than on the screen */
static void draw_cells(HDC hdc, const RECT *clip)
{
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP old;
    int x, y, xp, yp, p;
    if (!mem)
        return;
    old = SelectObject(mem, hbmCells);
    for (y = 1; y <= g.h; y++) {
        yp = YFIELD + (y - 1) * CELL;
        if (clip && (yp >= clip->bottom || yp + CELL <= clip->top))
            continue;
        for (x = 1; x <= g.w; x++) {
            xp = XFIELD + (x - 1) * CELL;
            p = picture(x, y);
            if (clip ? xp >= clip->right || xp + CELL <= clip->left : p == shown[y][x])
                continue;
            BitBlt(hdc, xp, yp, CELL, CELL, mem, 0, p * CELL, SRCCOPY);
            shown[y][x] = (BYTE)p;
        }
    }
    SelectObject(mem, old);
    DeleteDC(mem);
}

/** @brief A counter: three digits; a minus sign for what is below 0. */
static void draw_number(HDC hdc, int x, int v)
{
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP old;
    int d[3], i;
    if (!mem)
        return;
    if (v < -99)
        v = -99;
    d[0] = v < 0 ? DIGIT_MINUS : v / 100;
    if (v < 0)
        v = -v;
    d[1] = v / 10 % 10;
    d[2] = v % 10;
    old = SelectObject(mem, hbmDigits);
    for (i = 0; i < 3; i++)
        BitBlt(hdc, x + i * DIGITW, YDIGITS, DIGITW, DIGITH, mem, 0, d[i] * DIGITH, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
}

/** @brief Where the clock's digits begin: two pixels further in than the
 * other counter's, as in Windows 3.1. */
static int clock_x(void)
{
    return cxClient - (GetSystemMetrics(SM_CXBORDER) + 1) - 56;
}

static int face_x(void)
{
    return (cxClient - FACE) / 2;
}

static void draw_mines(HDC hdc)
{
    draw_number(hdc, XDIGITS, g.state == MG_WON ? 0 : g.mines - g.flags);
}

static void draw_face(HDC hdc)
{
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP old;
    int f = drag == DRAG_FACE && on_face ? FACE_PRESSED
          : drag == DRAG_ONE || drag == DRAG_AROUND ? FACE_CAREFUL
          : g.state == MG_WON ? FACE_COOL : g.state == MG_LOST ? FACE_DEAD : FACE_SMILE;
    if (!mem)
        return;
    old = SelectObject(mem, hbmFaces);
    BitBlt(hdc, face_x(), YDIGITS, FACE, FACE, mem, 0, f * FACE, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
}

/** @brief An edge round the pixels from x0, y0 to x1, y1.
 * @param n how many wide @param a the pen left and above @param b the other */
static void edge(HDC hdc, int x0, int y0, int x1, int y1, int n, HPEN a, HPEN b)
{
    for (; n > 0; n--, x0++, y0++, x1--, y1--) {
        SelectObject(hdc, a);
        MoveTo(hdc, x0, y1 - 1);
        LineTo(hdc, x0, y0);
        LineTo(hdc, x1, y0);
        SelectObject(hdc, b);
        MoveTo(hdc, x0 + 1, y1);
        LineTo(hdc, x1, y1);
        LineTo(hdc, x1, y0);
    }
}

/** @brief WM_PAINT. */
static void paint(HDC hdc, const RECT *clip)
{
    HPEN white = GetStockObject(WHITE_PEN), dark, old;
    int w = cxClient, h = cyClient, x = clock_x();
    dark = color ? CreatePen(PS_SOLID, 1, low ? RGB(64, 64, 64) : RGB(128, 128, 128)) : GetStockObject(BLACK_PEN);
    old = SelectObject(hdc, white);
    edge(hdc, 0, 0, w - 1, h - 1, 3, white, dark);
    edge(hdc, 9, 9, w - 10, 45, 2, dark, white);
    edge(hdc, XDIGITS - 1, 15, XDIGITS + 39, 39, 1, dark, white);
    edge(hdc, x - 1, 15, x + 39, 39, 1, dark, white);
    edge(hdc, face_x() - 1, 15, face_x() + FACE, 40, 1, dark, dark);
    edge(hdc, 9, 52, w - 10, h - 10, 3, dark, white);
    SelectObject(hdc, old);
    if (color)
        DeleteObject(dark);
    draw_mines(hdc);
    draw_number(hdc, x, seconds);
    draw_face(hdc);
    draw_cells(hdc, clip);
}

/** @brief What the game or the mouse has changed, on the screen. */
static void refresh(void)
{
    HDC hdc = GetDC(hwndMain);
    draw_cells(hdc, NULL);
    draw_mines(hdc);
    draw_face(hdc);
    ReleaseDC(hwndMain, hdc);
}

static void refresh_clock(void)
{
    HDC hdc = GetDC(hwndMain);
    draw_number(hdc, clock_x(), seconds);
    ReleaseDC(hwndMain, hdc);
}

/* ---- the window's size and menu ---- */

/** @brief The menu's check marks. */
static void check_menu(void)
{
    int i;
    for (i = 0; i <= 3; i++)
        CheckMenuItem(hmenu, IDM_BEGINNER + i, level == i ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(hmenu, IDM_MARKS, marks ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(hmenu, IDM_COLOR, color ? MF_CHECKED : MF_UNCHECKED);
}

/** @brief The window's place and size for the field, all of it on the screen
 * if it fits. */
static void window_rect(RECT *r)
{
    int top = GetSystemMetrics(SM_CYCAPTION) + 1, side = GetSystemMetrics(SM_CXBORDER) + 1;
    if (menu != 1)
        top += GetSystemMetrics(SM_CYMENU) + 1;
    cxClient = cols * CELL + 24;
    cyClient = rows * CELL + 67;
    if (xpos + cxClient > GetSystemMetrics(SM_CXSCREEN))
        xpos = GetSystemMetrics(SM_CXSCREEN) - cxClient;
    if (ypos + cyClient > GetSystemMetrics(SM_CYSCREEN))
        ypos = GetSystemMetrics(SM_CYSCREEN) - cyClient;
    if (xpos < side)
        xpos = side;
    if (ypos < top)                     /* (the title bar can be reached) */
        ypos = top;
    r->left = xpos - side;
    r->top = ypos - top;
    r->right = r->left + cxClient + side;
    r->bottom = r->top + cyClient + top;
}

/** @brief The window made to fit the field: as Windows 3.1's frame is, and
 * put right when it is another (a later Windows, a menu on two lines). */
static void fit(void)
{
    RECT r, c;
    POINT at;
    int w, h;
    if (IsIconic(hwndMain) || fitting)
        return;
    fitting = TRUE;
    window_rect(&r);
    w = r.right - r.left;
    h = r.bottom - r.top;
    MoveWindow(hwndMain, r.left, r.top, w, h, TRUE);
    GetClientRect(hwndMain, &c);
    at.x = at.y = 0;
    ClientToScreen(hwndMain, &at);
    if (c.right != cxClient || c.bottom != cyClient || at.x != xpos - 1 || at.y != ypos - 1)
        MoveWindow(hwndMain, r.left + xpos - 1 - at.x, r.top + ypos - 1 - at.y,
                   w + cxClient - c.right, h + cyClient - c.bottom, TRUE);
    fitting = FALSE;
}

/** @brief The menu shown or hidden (WINMINE.INI's Menu lets F5 and F6). */
static void show_menu(int how)
{
    menu = how;
    SetMenu(hwndMain, menu == 1 ? NULL : hmenu);
    fit();
}

/* ---- the game ---- */

/** @brief Runs a dialog. @return what it ended with */
static int dialog(int id, FARPROC proc)
{
    FARPROC p = MakeProcInstance(proc, hinst);
    int r = DialogBox(hinst, MAKEINTRESOURCE(id), hwndMain, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}

/** @brief A new game on a field of rows by cols. */
static void new_game(void)
{
    BOOL size = g.w != cols || g.h != rows;
    running = FALSE;
    seconds = 0;
    mg_new(&g, cols, rows, mines, &seed);
    if (size) {
        fit();
        InvalidateRect(hwndMain, NULL, TRUE);
    } else {
        refresh();
        refresh_clock();
    }
}

/** @brief Another size. */
static void new_size(int l, int w, int h, int n)
{
    level = l;
    cols = w;
    rows = h;
    mines = n;
    dirty = TRUE;
    check_menu();
    new_game();
}

/** @brief Enter your name. */
BOOL FAR PASCAL __export NameDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static const char *const what[3] = { "Beginner", "Intermediate", "Expert" };
    char s[96];
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        wsprintf(s, "%d seconds: the best time yet for %s. Please type your name.",
                 best[level], (LPSTR)what[level]);
        SetDlgItemText(dlg, IDC_PROMPT, s);
        SendDlgItemMessage(dlg, IDC_NAME, EM_LIMITTEXT, NAMELEN - 1, 0);
        SetDlgItemText(dlg, IDC_NAME, names[level]);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK || wp == IDCANCEL) {
            GetDlgItemText(dlg, IDC_NAME, names[level], NAMELEN);
            EndDialog(dlg, IDOK);
        }
        return TRUE;
    }
    return FALSE;
}

/** @brief Best Times. */
BOOL FAR PASCAL __export BestDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char s[24];
    int i;
    (void)lp;
    if (msg == WM_COMMAND && wp == IDC_RESET) {
        for (i = 0; i < 3; i++) {
            best[i] = 999;
            lstrcpy(names[i], szNobody);
        }
        dirty = TRUE;
        msg = WM_INITDIALOG;
    }
    if (msg == WM_INITDIALOG) {
        for (i = 0; i < 3; i++) {
            wsprintf(s, "%d seconds", best[i]);
            SetDlgItemText(dlg, IDC_TIME1 + 2 * i, s);
            SetDlgItemText(dlg, IDC_TIME1 + 2 * i + 1, names[i]);
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && (wp == IDOK || wp == IDCANCEL)) {
        EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief A field of a dialog's as a number between lo and hi. */
static int field(HWND dlg, int id, int lo, int hi)
{
    BOOL ok;
    UINT v = GetDlgItemInt(dlg, id, &ok, FALSE);
    return !ok || v < (UINT)lo ? lo : v > (UINT)hi ? hi : (int)v;
}

/** @brief Custom: ends with IDOK when a field was chosen. */
BOOL FAR PASCAL __export CustomDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int w, h;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemInt(dlg, IDC_HEIGHT, rows, FALSE);
        SetDlgItemInt(dlg, IDC_WIDTH, cols, FALSE);
        SetDlgItemInt(dlg, IDC_MINES, mines, FALSE);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDCANCEL)
            EndDialog(dlg, IDCANCEL);
        else if (wp == IDOK) {
            h = field(dlg, IDC_HEIGHT, MG_MINH, low ? 16 : MG_MAXH);
            w = field(dlg, IDC_WIDTH, MG_MINW, MG_MAXW);
            mines = field(dlg, IDC_MINES, MG_MINMINES, mg_most(w, h));
            rows = h;
            cols = w;
            EndDialog(dlg, IDOK);
        }
        return TRUE;
    }
    return FALSE;
}

/** @brief The game may have ended: the tune, a best time. */
static void look(void)
{
    if (g.state == MG_PLAYING)
        return;
    running = FALSE;
    play(g.state == MG_WON ? tune_won : tune_lost, 16);
    if (g.state == MG_WON && level < 3 && seconds < best[level]) {
        best[level] = seconds;
        dirty = TRUE;
        dialog(IDD_NAME, (FARPROC)NameDlg);
        dialog(IDD_BEST, (FARPROC)BestDlg);
    }
}

/** @brief The first cell is open: the clock goes, from 1. */
static void start_clock(void)
{
    seconds = 1;
    running = TRUE;
    SetTimer(hwndMain, TIMER, 1000, NULL);      /* (a whole second from now) */
    refresh_clock();
    if (tick)
        play(tune_tick, 32);
}

/* ---- the mouse ---- */

/** @brief Finds what is under the mouse; shows it when it has changed. */
static void track(LPARAM lp, BOOL show)
{
    int x = (int)LOWORD(lp), y = (int)HIWORD(lp), cx = 0, cy = 0;
    BOOL f = x >= face_x() && x < face_x() + FACE && y >= YDIGITS && y < YDIGITS + FACE;
    if (x >= XFIELD && y >= YFIELD) {
        cx = (x - XFIELD) / CELL + 1;
        cy = (y - YFIELD) / CELL + 1;
        if (!mg_inside(&g, cx, cy))
            cx = cy = 0;
    }
    if (cx == xat && cy == yat && f == on_face)
        show = FALSE;
    xat = cx;
    yat = cy;
    on_face = f;
    if (show)
        refresh();
}

/** @brief A button goes down that holds cells or the face. */
static void begin(int how)
{
    if (drag == DRAG_NONE)
        SetCapture(hwndMain);
    drag = how;
    refresh();
}

/** @brief The mouse let go of everything. @param act what it held is done */
static void end(BOOL act)
{
    int how = drag;
    BOOL first = !g.opened, did = FALSE;
    drag = DRAG_NONE;
    if (how == DRAG_NONE)
        return;
    if (GetCapture() == hwndMain)
        ReleaseCapture();
    if (act && how == DRAG_FACE && on_face) {
        new_game();
        return;
    }
    if (act && xat && how != DRAG_FACE)
        did = how == DRAG_ONE ? mg_open(&g, xat, yat) : mg_chord(&g, xat, yat);
    if (did && first)
        start_clock();
    refresh();
    if (did)
        look();
}

/** @brief A mouse button pressed. @param msg WM_?BUTTONDOWN */
static void press(UINT msg, WPARAM keys, LPARAM lp)
{
    if (drag == DRAG_FACE)
        return;
    track(lp, FALSE);
    if (drag != DRAG_NONE) {            /* a second button */
        begin(DRAG_AROUND);
        return;
    }
    if (msg == WM_LBUTTONDOWN && on_face) {
        begin(DRAG_FACE);
        return;
    }
    if (!xat || g.state != MG_PLAYING)
        return;
    if (msg == WM_RBUTTONDOWN) {
        if (mg_mark(&g, xat, yat, marks))
            refresh();
    } else
        begin(msg == WM_MBUTTONDOWN || keys & (MK_RBUTTON | MK_SHIFT) ? DRAG_AROUND : DRAG_ONE);
}

/** @brief The mouse moved without holding anything: for who knows the word,
 * the screen's first pixel is black over a mine, white elsewhere. */
static void whisper(WPARAM keys)
{
    HDC hdc;
    if (!told || !xat || !always && !(keys & MK_CONTROL))
        return;
    hdc = GetDC(NULL);
    SetPixel(hdc, 0, 0, g.c[yat][xat] & MG_MINE ? RGB(0, 0, 0) : RGB(255, 255, 255));
    ReleaseDC(NULL, hdc);
}

/* ---- commands and keys ---- */

/** @brief A menu command. */
static void command(int id)
{
    static const int sizes[3][3] = { { 8, 8, 10 }, { 16, 16, 40 }, { 30, 16, 99 } };
    int i = id - IDM_BEGINNER;
    end(FALSE);
    switch (id) {
    case IDM_NEW:
        new_game();
        break;
    case IDM_BEGINNER:
    case IDM_BEGINNER + 1:
    case IDM_BEGINNER + 2:
        new_size(i, sizes[i][0], sizes[i][1], sizes[i][2]);
        break;
    case IDM_CUSTOM:
        if (dialog(IDD_CUSTOM, (FARPROC)CustomDlg) == IDOK)
            new_size(3, cols, rows, mines);
        break;
    case IDM_MARKS:
        marks = !marks;
        dirty = TRUE;
        check_menu();
        break;
    case IDM_COLOR:
        color = !color;
        if (!load_pictures()) {
            color = !color;
            if (!load_pictures())
                DestroyWindow(hwndMain);
            break;
        }
        dirty = TRUE;
        check_menu();
        InvalidateRect(hwndMain, NULL, TRUE);
        break;
    case IDM_BEST:
        dialog(IDD_BEST, (FARPROC)BestDlg);
        break;
    case IDM_EXIT:
        PostMessage(hwndMain, WM_CLOSE, 0, 0);
        break;
    case IDM_CONTENTS:
        WinHelp(hwndMain, szHelp, HELP_INDEX, 0);
        break;
    case IDM_SEARCH:
        WinHelp(hwndMain, szHelp, HELP_PARTIALKEY, (DWORD)(LPSTR)"");
        break;
    case IDM_HELPHELP:
        WinHelp(hwndMain, NULL, HELP_HELPONHELP, 0);
        break;
    case IDM_ABOUT:
        ShellAbout(hwndMain, szApp, "w16 Minesweeper", LoadIcon(hinst, MAKEINTRESOURCE(IDI_MINE)));
        break;
    }
}

/** @brief A key. */
static void key(WPARAM vk)
{
    switch (vk) {
    case VK_ESCAPE:
        end(FALSE);
        PostMessage(hwndMain, WM_SYSCOMMAND, SC_MINIMIZE, 0);
        return;
    case VK_F4:
        if (sound > 1) {
            sound = sound == 2 ? 3 : 2;
            sound_on(sound == 3);
            dirty = TRUE;
        }
        return;
    case VK_F5:
    case VK_F6:
        if (menu)
            show_menu(vk == VK_F5 ? 1 : 2);
        return;
    case VK_SHIFT:
        if (told)
            always = !always;
        return;
    case VK_CONTROL:
        return;
    }
    if (told)
        return;
    typed = vk == (WPARAM)word[typed] ? typed + 1 : vk == (WPARAM)word[0];
    told = !word[typed];
}

/** @brief The main window's procedure. */
LONG FAR PASCAL __export MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (msg) {
    case WM_CREATE:
        hwndMain = hwnd;
        fitting = TRUE;                 /* (until it stands: WinMain) */
        return 0;
    case WM_PAINT:
        BeginPaint(hwnd, &ps);
        paint(ps.hdc, &ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    case WM_MOVE:
        if (!IsIconic(hwnd) && !fitting && (xpos != (int)LOWORD(lp) + 1 || ypos != (int)HIWORD(lp) + 1)) {
            xpos = (int)LOWORD(lp) + 1;
            ypos = (int)HIWORD(lp) + 1;
            dirty = TRUE;
        }
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED) {
            end(FALSE);
            if (voice)
                StopSound();
        } else {                        /* (the size may have changed while it was an icon) */
            RECT r;
            GetClientRect(hwnd, &r);
            if (r.right != cxClient || r.bottom != cyClient)
                fit();
        }
        return 0;
    case WM_MOUSEACTIVATE:              /* the click that brings it up does nothing else */
        if (LOWORD(lp) == HTCLIENT)
            return MA_ACTIVATEANDEAT;
        break;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        press(msg, wp, lp);
        return 0;
    case WM_MOUSEMOVE:
        if (drag != DRAG_NONE && !(wp & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)))
            end(FALSE);                 /* (let go elsewhere) */
        track(lp, drag != DRAG_NONE);
        if (drag == DRAG_NONE)
            whisper(wp);
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        if (drag == DRAG_FACE && msg != WM_LBUTTONUP)
            return 0;
        track(lp, FALSE);
        end(TRUE);
        return 0;
    case WM_CANCELMODE:
    case WM_KILLFOCUS:
        end(FALSE);
        break;
    case WM_KEYDOWN:
        key(wp);
        return 0;
    case WM_TIMER:
        if (running && seconds < 999 && !IsIconic(hwnd)) {
            seconds++;
            refresh_clock();
            if (tick)
                play(tune_tick, 32);
        }
        return 0;
    case WM_COMMAND:
        command(wp);
        return 0;
    case WM_ENDSESSION:
        if (wp)
            save_settings();
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER);
        if (menu == 1)
            DestroyMenu(hmenu);         /* (not the window's then) */
        WinHelp(hwnd, szHelp, HELP_QUIT, 0);
        save_settings();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

/** @brief Something is missing to start. */
static int sorry(void)
{
    MessageBox(NULL, "There is not enough memory, or there are too many timers in use. Close another program and try again.",
               szApp, MB_OK | MB_ICONHAND);
    return 1;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    WNDCLASS wc;
    HACCEL haccel;
    HDC hdc;
    HWND w;
    RECT r;
    MSG m;
    (void)cmdline;
    hinst = inst;
    if (prev) {                         /* one is enough: that one comes up */
        w = FindWindow(szApp, NULL);
        if (w) {
            BringWindowToTop(GetLastActivePopup(w));
            if (IsIconic(w) && show != SW_SHOWMINIMIZED && show != SW_SHOWMINNOACTIVE)
                SendMessage(w, WM_SYSCOMMAND, SC_RESTORE, 0);
        }
        return 0;
    }
    low = GetSystemMetrics(SM_CYSCREEN) < 351;
    hdc = GetDC(NULL);
    mono = (UINT)GetDeviceCaps(hdc, NUMCOLORS) <= 2;
    ReleaseDC(NULL, hdc);
    load_settings();
    seed = (unsigned long)GetPrivateProfileInt("Test", "Seed", 0, szIni);
    if (!seed)
        seed = GetTickCount() | 1;
    wc.style = 0;
    wc.lpfnWndProc = MainWndProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = inst;
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_MINE));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = low ? CreateSolidBrush(RGB(128, 128, 128)) : GetStockObject(LTGRAY_BRUSH);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = szApp;
    hmenu = LoadMenu(inst, MAKEINTRESOURCE(IDM_MENU));
    haccel = LoadAccelerators(inst, MAKEINTRESOURCE(IDA_ACCEL));
    if (!RegisterClass(&wc) || !hmenu || !load_pictures())
        return sorry();
    if (mono)
        EnableMenuItem(hmenu, IDM_COLOR, MF_DISABLED | MF_GRAYED);
    check_menu();
    mg_new(&g, cols, rows, mines, &seed);
    window_rect(&r);
    if (!CreateWindow(szApp, szApp, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                      r.left, r.top, r.right - r.left, r.bottom - r.top,
                      NULL, menu == 1 ? NULL : hmenu, inst, NULL)
            || !SetTimer(hwndMain, TIMER, 1000, NULL))
        return sorry();
    if (sound == 3)
        sound_on(TRUE);
    fitting = FALSE;
    fit();
    ShowWindow(hwndMain, show == SW_SHOWMAXIMIZED ? SW_SHOWNORMAL : show);
    UpdateWindow(hwndMain);
    while (GetMessage(&m, NULL, 0, 0)) {
        if (!TranslateAccelerator(hwndMain, haccel, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    sound_on(FALSE);
    free_pictures();
    return m.wParam;
}
