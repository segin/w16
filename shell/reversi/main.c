/**
 * @file main.c
 * @brief w16 Reversi: the window, the board's drawing, the mouse and
 * keyboard, the menus, dialogs and settings (ARCHITECTURE.md 15.17).
 *
 * While the computer thinks, its search calls poll(), which hands on the
 * window's messages: the window can be moved, covered, minimized. A
 * command that changes the game then stops the search first and is posted
 * again. Settings and results are kept in REVERSI.INI; its [Test] Seed=N
 * makes the computer's choices the same every time (tests).
 */
#include "reversi.h"

#define FRAME       18                  /* round the board, with its letters */
#define STATUS      26                  /* the strip below it */
#define TIMER_TURN  1                   /* pieces turning over */
#define TIMER_THINK 2                   /* a moment before the computer plays */
#define THINK_MS    4000                /* the most it takes over a move */

static HINSTANCE hinst;
static HWND hwndMain;
static HACCEL haccel;
static RVGAME g;
static OPTIONS opt;
static long won[RV_LEVELS], lost[RV_LEVELS], drawn[RV_LEVELS];
static unsigned long seed;
static char szApp[] = "Reversi", szIni[] = "REVERSI.INI";
static char message[80];                /* the status strip's */

static int cxClient, cyClient;
static int cell = 36, xBoard, yBoard;   /* a square's side, the board's corner */
static int cursor;                      /* the keyboard's square, 0 not shown */
static int hinted;                      /* the hint's square, 0 none */

static int step = -1;                   /* pieces turning: 0.., -1 none */
static const RVB widths[] = { 80, 45, 12, 45, 80 };  /* a turning piece's width, % */
#define STEPS (sizeof widths)

static BOOL thinking, counted;
static int cancel;                      /* stop the search: 1 */
static DWORD t0;                        /* when it began */

/* ---- settings ---- */

/** @brief A number from REVERSI.INI, def when it is not there or not from 0
 * to max. */
static int ini_get(LPCSTR sec, LPCSTR key, int def, int max)
{
    int v = GetPrivateProfileInt(sec, key, def, szIni);
    return v < 0 || v > max ? def : v;
}

/** @brief Writes a number to REVERSI.INI. */
static void ini_put(LPCSTR sec, LPCSTR key, long v)
{
    char s[16];
    wsprintf(s, "%ld", v);
    WritePrivateProfileString(sec, key, s, szIni);
}

/** @brief Loads the options and results. */
static void load_settings(void)
{
    char k[12];
    int i;
    opt.play = ini_get("Options", "Play", PLAY_BLACK, PLAY_BOTH);
    opt.level = ini_get("Options", "Level", 1, RV_LEVELS - 1);
    opt.marks = ini_get("Options", "Marks", 1, 1);
    opt.animate = ini_get("Options", "Animate", 1, 1);
    for (i = 0; i < RV_LEVELS; i++) {
        wsprintf(k, "Won%d", i + 1);
        won[i] = ini_get("Results", k, 0, 32767);
        wsprintf(k, "Lost%d", i + 1);
        lost[i] = ini_get("Results", k, 0, 32767);
        wsprintf(k, "Drawn%d", i + 1);
        drawn[i] = ini_get("Results", k, 0, 32767);
    }
}

/** @brief Saves the options. */
static void save_options(void)
{
    ini_put("Options", "Play", opt.play);
    ini_put("Options", "Level", opt.level);
    ini_put("Options", "Marks", opt.marks);
    ini_put("Options", "Animate", opt.animate);
}

/** @brief Saves the results. */
static void save_results(void)
{
    char k[12];
    int i;
    for (i = 0; i < RV_LEVELS; i++) {
        wsprintf(k, "Won%d", i + 1);
        ini_put("Results", k, won[i]);
        wsprintf(k, "Lost%d", i + 1);
        ini_put("Results", k, lost[i]);
        wsprintf(k, "Drawn%d", i + 1);
        ini_put("Results", k, drawn[i]);
    }
}

/* ---- the board on the screen ---- */

/** @brief Is it a person's turn (and nothing under way)? */
static BOOL persons_turn(void)
{
    if (g.side == RV_NONE || step >= 0 || thinking)
        return FALSE;
    return opt.play == PLAY_BOTH || g.side == (opt.play == PLAY_BLACK ? RV_BLACK : RV_WHITE);
}

/** @brief A square's rectangle, its right and bottom lines included. */
static void square_rect(int sq, RECT *r)
{
    r->left = xBoard + (RV_COL(sq) - 1) * cell;
    r->top = yBoard + (RV_ROW(sq) - 1) * cell;
    r->right = r->left + cell;
    r->bottom = r->top + cell;
}

/** @brief A piece in the middle of r.
 * @param side its colour
 * @param wide its width, % of its height */
static void draw_piece(HDC hdc, const RECT *r, int side, int wide)
{
    int d = (r->right - r->left) * 5 / 12, x = (r->left + r->right - 1) / 2,
        y = (r->top + r->bottom - 1) / 2, dx = (int)((unsigned)d * wide / 100);
    HBRUSH br = SelectObject(hdc, GetStockObject(side == RV_BLACK ? BLACK_BRUSH : WHITE_BRUSH));
    HPEN pen = SelectObject(hdc, GetStockObject(BLACK_PEN)), shade;
    if (dx < 1)
        dx = 1;
    Ellipse(hdc, x - dx, y - d, x + dx + 1, y + d + 1);
    if (wide == 100 && d >= 8) {        /* light from the upper left */
        int e = d - 3;
        shade = CreatePen(PS_SOLID, 1, side == RV_BLACK ? RGB(128, 128, 128) : RGB(192, 192, 192));
        SelectObject(hdc, shade);
        if (side == RV_BLACK)
            Arc(hdc, x - e, y - e, x + e + 1, y + e + 1, x, y - e, x - e, y);
        else
            Arc(hdc, x - e, y - e, x + e + 1, y + e + 1, x, y + e, x + e, y);
        SelectObject(hdc, pen);
        DeleteObject(shade);
    }
    SelectObject(hdc, pen);
    SelectObject(hdc, br);
}

/** @brief Is sq one of the pieces turning over? */
static BOOL turning(int sq)
{
    const RVMOVE *m;
    int i;
    if (step < 0 || !g.n)
        return FALSE;
    m = &g.m[g.n - 1];
    for (i = 0; i < (int)m->n; i++)
        if (m->flip[i] == sq)
            return TRUE;
    return FALSE;
}

/** @brief Draws one square with all that is on it. */
static void draw_square(HDC hdc, int sq)
{
    RECT r;
    HBRUSH br = CreateSolidBrush(RGB(0, 128, 0));
    int side = g.b[sq];
    square_rect(sq, &r);
    FillRect(hdc, &r, br);
    DeleteObject(br);
    SelectObject(hdc, GetStockObject(BLACK_PEN));
    MoveTo(hdc, r.right - 1, r.top);
    LineTo(hdc, r.right - 1, r.bottom - 1);
    LineTo(hdc, r.left - 1, r.bottom - 1);
    if (turning(sq)) {
        if (step < (int)STEPS / 2)
            side = RV_OTHER(side);
        draw_piece(hdc, &r, side, widths[step]);
    } else if (side != RV_NONE) {
        draw_piece(hdc, &r, side, 100);
        if (g.n && g.m[g.n - 1].sq == sq) {     /* the last move */
            int x = (r.left + r.right - 1) / 2, y = (r.top + r.bottom - 1) / 2;
            br = CreateSolidBrush(RGB(255, 0, 0));
            SetRect(&r, x - 1, y - 1, x + 2, y + 2);
            FillRect(hdc, &r, br);
            DeleteObject(br);
            square_rect(sq, &r);
        }
    } else if (opt.marks && persons_turn() && rv_flips(g.b, sq, g.side, NULL)) {
        int x = (r.left + r.right - 1) / 2, y = (r.top + r.bottom - 1) / 2;
        br = CreateSolidBrush(RGB(0, 255, 0));
        SetRect(&r, x - 2, y - 2, x + 3, y + 3);
        FillRect(hdc, &r, br);
        DeleteObject(br);
        square_rect(sq, &r);
    }
    if (sq == hinted || sq == cursor) {
        br = CreateSolidBrush(sq == hinted ? RGB(0, 255, 255) : RGB(255, 255, 0));
        r.right--;
        r.bottom--;
        FrameRect(hdc, &r, br);
        InflateRect(&r, -1, -1);
        FrameRect(hdc, &r, br);
        DeleteObject(br);
    }
}

/** @brief An edge one pixel wide round r: sunken or raised. */
static void edge(HDC hdc, const RECT *r, BOOL sunken)
{
    HPEN dark = CreatePen(PS_SOLID, 1, RGB(128, 128, 128)), old;
    old = SelectObject(hdc, sunken ? dark : GetStockObject(WHITE_PEN));
    MoveTo(hdc, r->left, r->bottom - 1);
    LineTo(hdc, r->left, r->top);
    LineTo(hdc, r->right - 1, r->top);
    SelectObject(hdc, sunken ? GetStockObject(WHITE_PEN) : dark);
    LineTo(hdc, r->right - 1, r->bottom - 1);
    LineTo(hdc, r->left - 1, r->bottom - 1);
    SelectObject(hdc, old);
    DeleteObject(dark);
}

/** @brief The strip below the board: both counts, the side to move framed,
 * and the message. */
static void draw_status(HDC hdc)
{
    RECT r, p;
    HBRUSH br = CreateSolidBrush(RGB(192, 192, 192));
    char s[8];
    int i, x = 8;
    SetRect(&r, 0, cyClient - STATUS, cxClient, cyClient);
    FillRect(hdc, &r, br);
    DeleteObject(br);
    edge(hdc, &r, FALSE);
    SelectObject(hdc, GetStockObject(ANSI_VAR_FONT));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(0, 0, 0));
    for (i = RV_BLACK; i <= RV_WHITE; i++) {
        SetRect(&p, x, r.top + 4, x + 18, r.top + 22);
        draw_piece(hdc, &p, i, 100);
        if (g.side == i) {
            SetRect(&p, x - 2, r.top + 3, x + 42, r.bottom - 3);
            edge(hdc, &p, TRUE);
        }
        wsprintf(s, "%d", rv_count(g.b, i));
        SetRect(&p, x + 20, r.top, x + 40, r.bottom);
        DrawText(hdc, s, -1, &p, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        x += 50;
    }
    SetRect(&p, x + 6, r.top, cxClient - 6, r.bottom);
    DrawText(hdc, message, -1, &p, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

/** @brief WM_PAINT. */
static void paint(HDC hdc, const RECT *clip)
{
    RECT r, x;
    HBRUSH br;
    char s[2];
    int i, sq;
    SetRect(&r, xBoard - 1, yBoard - 1, xBoard + 8 * cell, yBoard + 8 * cell);
    SaveDC(hdc);
    ExcludeClipRect(hdc, r.left, r.top, r.right, r.bottom);
    ExcludeClipRect(hdc, 0, cyClient - STATUS, cxClient, cyClient);
    br = CreateSolidBrush(RGB(192, 192, 192));
    SetRect(&x, 0, 0, cxClient, cyClient);
    FillRect(hdc, &x, br);
    DeleteObject(br);
    InflateRect(&r, 1, 1);
    edge(hdc, &r, TRUE);
    SelectObject(hdc, GetStockObject(ANSI_VAR_FONT));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(0, 0, 0));
    s[1] = 0;
    for (i = 0; i < 8; i++) {           /* the squares' names: a1 to h8 */
        s[0] = (char)('a' + i);
        SetRect(&x, xBoard + i * cell, yBoard - FRAME, xBoard + (i + 1) * cell, yBoard - 1);
        DrawText(hdc, s, 1, &x, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        s[0] = (char)('1' + i);
        SetRect(&x, xBoard - FRAME, yBoard + i * cell, xBoard - 1, yBoard + (i + 1) * cell);
        DrawText(hdc, s, 1, &x, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    RestoreDC(hdc, -1);
    SelectObject(hdc, GetStockObject(BLACK_PEN));
    MoveTo(hdc, xBoard + 8 * cell - 1, yBoard - 1);
    LineTo(hdc, xBoard - 1, yBoard - 1);
    LineTo(hdc, xBoard - 1, yBoard + 8 * cell);
    for (sq = 11; sq <= 88; sq++) {
        if (g.b[sq] == RV_EDGE)
            continue;
        square_rect(sq, &r);
        if (IntersectRect(&x, &r, clip))
            draw_square(hdc, sq);
    }
    SetRect(&r, 0, cyClient - STATUS, cxClient, cyClient);
    if (IntersectRect(&x, &r, clip))
        draw_status(hdc);
}

/** @brief Has a square, or with 0 the whole board, painted again. */
static void refresh(int sq)
{
    RECT r;
    if (sq)
        square_rect(sq, &r);
    else
        SetRect(&r, xBoard, yBoard, xBoard + 8 * cell, yBoard + 8 * cell);
    InvalidateRect(hwndMain, &r, FALSE);
}

/** @brief A new message in the strip, and the counts with it. */
static void say(LPCSTR s)
{
    RECT r;
    lstrcpy(message, s);
    SetRect(&r, 0, cyClient - STATUS, cxClient, cyClient);
    InvalidateRect(hwndMain, &r, FALSE);
}

/** @brief The hint and its frame away. */
static void no_hint(void)
{
    int h = hinted;
    if (h) {
        hinted = 0;
        refresh(h);
    }
}

/* ---- the game ---- */

static const char *const names[3] = { "", "Black", "White" };

/** @brief Runs a dialog. @return what it ended with */
static int dialog(int id, FARPROC proc)
{
    FARPROC p = MakeProcInstance(proc, hinst);
    int r = DialogBox(hinst, MAKEINTRESOURCE(id), hwndMain, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}

/** @brief The search asks: hands on messages; stops it for a command or
 * when its time is up (RVPOLL). */
static int poll(void)
{
    MSG m;
    while (!cancel && PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) {
            PostQuitMessage(m.wParam);
            cancel = 1;
            break;
        }
        if (!TranslateAccelerator(hwndMain, haccel, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    if (cancel)
        return 1;
    return GetTickCount() - t0 >= THINK_MS ? 2 : 0;
}

/** @brief The computer's choice for the side to move. @return 0 when it was
 * stopped */
static int think(int level)
{
    int sq;
    thinking = TRUE;
    cancel = 0;
    t0 = GetTickCount();
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    sq = rv_think(&g, level, &seed, poll);
    thinking = FALSE;
    SetCursor(LoadCursor(NULL, IDC_ARROW));
    return cancel ? 0 : sq;
}

static void new_game(void);

/** @brief The game is over: the result, the statistics, another? */
static void game_over(void)
{
    int b = rv_count(g.b, RV_BLACK), w = rv_count(g.b, RV_WHITE);
    char s[80], t[120];
    if (b == w)
        wsprintf(s, "A draw, %d all.", b);
    else
        wsprintf(s, "%s wins, %d to %d.", (LPSTR)names[b > w ? RV_BLACK : RV_WHITE],
                 b > w ? b : w, b > w ? w : b);
    say(s);
    refresh(0);
    UpdateWindow(hwndMain);
    if (counted)                        /* taken back and finished again */
        return;
    counted = TRUE;
    if (opt.play != PLAY_BOTH) {
        if (b == w)
            drawn[opt.level]++;
        else if ((b > w) == (opt.play == PLAY_BLACK))
            won[opt.level]++;
        else
            lost[opt.level]++;
        save_results();
    }
    wsprintf(t, "%s\n\nAnother game?", (LPSTR)s);
    if (MessageBox(hwndMain, t, szApp, MB_YESNO | MB_ICONQUESTION) == IDYES)
        new_game();
}

/** @brief The board is at rest: whose turn it is, said; the computer's
 * started. */
static void next_turn(void)
{
    char s[80];
    if (g.side == RV_NONE) {
        game_over();
        return;
    }
    refresh(0);
    s[0] = 0;
    if (g.passed != RV_NONE)
        wsprintf(s, "%s cannot move. ", (LPSTR)names[g.passed]);
    if (!persons_turn()) {
        lstrcat(s, "Thinking...");
        SetTimer(hwndMain, TIMER_THINK, 300, NULL);
    } else if (opt.play == PLAY_BOTH)
        wsprintf(s + lstrlen(s), "%s to move.", (LPSTR)names[g.side]);
    else
        lstrcat(s, "Your turn.");
    say(s);
}

/** @brief Plays sq for the side to move, the pieces turning over first. */
static void play(int sq)
{
    int i, last = g.n ? g.m[g.n - 1].sq : 0;
    hinted = 0;
    if (!rv_play(&g, sq)) {
        MessageBeep(0);
        return;
    }
    if (last)
        refresh(last);
    if (!opt.animate || IsIconic(hwndMain)) {
        next_turn();
        return;
    }
    step = 0;
    refresh(0);                         /* (the marks go) */
    say("");
    for (i = 0; i < (int)g.m[g.n - 1].n; i++)
        refresh(g.m[g.n - 1].flip[i]);
    SetTimer(hwndMain, TIMER_TURN, 60, NULL);
}

/** @brief The next picture of the pieces turning over. */
static void turn_step(void)
{
    int i;
    if (step < 0)
        return;
    if (++step >= (int)STEPS) {
        step = -1;
        KillTimer(hwndMain, TIMER_TURN);
        next_turn();
        return;
    }
    for (i = 0; i < (int)g.m[g.n - 1].n; i++)
        refresh(g.m[g.n - 1].flip[i]);
}

/** @brief The computer's move, its moment over. */
static void computer_moves(void)
{
    int sq;
    KillTimer(hwndMain, TIMER_THINK);
    if (thinking || step >= 0 || g.side == RV_NONE || persons_turn())
        return;
    sq = think(opt.level);
    if (sq)
        play(sq);
}

/** @brief Whatever is under way ended at once (the search is not running). */
static void settle(void)
{
    KillTimer(hwndMain, TIMER_TURN);
    KillTimer(hwndMain, TIMER_THINK);
    step = -1;
    hinted = 0;
}

/** @brief Starts a game. */
static void new_game(void)
{
    settle();
    rv_new(&g);
    counted = FALSE;
    next_turn();
}

/** @brief Undo: back to the person's last move (two players: one move). */
static void undo(void)
{
    int side;
    settle();
    if (opt.play == PLAY_BOTH)
        rv_undo(&g);
    else
        do
            side = rv_undo(&g);
        while (side != RV_NONE && side != (opt.play == PLAY_BLACK ? RV_BLACK : RV_WHITE));
    next_turn();
}

/** @brief Is there a move of the person's to take back? */
static BOOL can_undo(void)
{
    int i;
    for (i = 0; i < g.n; i++)
        if (opt.play == PLAY_BOTH || g.m[i].side == (opt.play == PLAY_BLACK ? RV_BLACK : RV_WHITE))
            return TRUE;
    return FALSE;
}

/** @brief Hint: a good move framed. */
static void hint(void)
{
    int sq;
    no_hint();
    sq = think(2);
    if (sq) {
        hinted = sq;
        refresh(sq);
    }
}

/* ---- dialogs ---- */

/** @brief Options: ends with IDOK when they changed or IDCANCEL. */
BOOL FAR PASCAL __export OptionsDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        CheckRadioButton(dlg, IDC_BLACK, IDC_BOTH, IDC_BLACK + opt.play);
        CheckRadioButton(dlg, IDC_LEVEL, IDC_LEVEL + RV_LEVELS - 1, IDC_LEVEL + opt.level);
        CheckDlgButton(dlg, IDC_MARKS, opt.marks);
        CheckDlgButton(dlg, IDC_ANIMATE, opt.animate);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDCANCEL)
            EndDialog(dlg, IDCANCEL);
        else if (wp == IDOK) {
            for (i = 0; i <= PLAY_BOTH; i++)
                if (IsDlgButtonChecked(dlg, IDC_BLACK + i))
                    opt.play = i;
            for (i = 0; i < RV_LEVELS; i++)
                if (IsDlgButtonChecked(dlg, IDC_LEVEL + i))
                    opt.level = i;
            opt.marks = IsDlgButtonChecked(dlg, IDC_MARKS) != 0;
            opt.animate = IsDlgButtonChecked(dlg, IDC_ANIMATE) != 0;
            EndDialog(dlg, IDOK);
        }
        return TRUE;
    }
    return FALSE;
}

/** @brief A column of the results. */
static void column(HWND dlg, int id, const long *v)
{
    char s[64];
    wsprintf(s, "%ld\n%ld\n%ld\n%ld", v[0], v[1], v[2], v[3]);
    SetDlgItemText(dlg, id, s);
}

/** @brief Games Against the Computer. */
BOOL FAR PASCAL __export StatsDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    if (msg == WM_COMMAND && wp == IDC_CLEAR
            && MessageBox(dlg, "Clear all the results?", szApp, MB_YESNO | MB_ICONQUESTION) == IDYES) {
        for (i = 0; i < RV_LEVELS; i++)
            won[i] = lost[i] = drawn[i] = 0;
        save_results();
        msg = WM_INITDIALOG;
    }
    if (msg == WM_INITDIALOG) {
        column(dlg, IDC_STATTEXT, won);
        column(dlg, IDC_STATTEXT + 2, lost);
        column(dlg, IDC_STATTEXT + 3, drawn);
        return TRUE;
    }
    if (msg == WM_COMMAND && (wp == IDOK || wp == IDCANCEL)) {
        EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief How to Play. */
BOOL FAR PASCAL __export RulesDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG)
        return TRUE;
    if (msg == WM_COMMAND && (wp == IDOK || wp == IDCANCEL)) {
        EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/* ---- the window ---- */

/** @brief A menu command. While the computer thinks, one that needs the game
 * stops it and comes again. */
static void command(int id)
{
    if (thinking) {
        cancel = 1;
        PostMessage(hwndMain, WM_COMMAND, id, 0);
        return;
    }
    KillTimer(hwndMain, TIMER_THINK);   /* (not under a dialog; next_turn) */
    switch (id) {
    case IDM_NEW:
        new_game();
        return;
    case IDM_UNDO:
        if (can_undo()) {
            undo();
            return;
        } else
            MessageBeep(0);
        break;
    case IDM_HINT:
        if (persons_turn()) {
            hint();
            return;
        }
        MessageBeep(0);
        break;
    case IDM_OPTIONS:
        if (dialog(IDD_OPTIONS, (FARPROC)OptionsDlg) == IDOK) {
            save_options();
            hinted = 0;
        }
        break;
    case IDM_STATS:
        dialog(IDD_STATS, (FARPROC)StatsDlg);
        break;
    case IDM_RULES:
        dialog(IDD_RULES, (FARPROC)RulesDlg);
        break;
    case IDM_ABOUT:
        ShellAbout(hwndMain, szApp, "w16 Reversi", LoadIcon(hinst, MAKEINTRESOURCE(IDI_REVERSI)));
        break;
    case IDM_EXIT:
        PostMessage(hwndMain, WM_CLOSE, 0, 0);
        return;
    default:
        return;
    }
    /* (its thinking may have been stopped for the dialog) */
    if (step < 0 && g.side != RV_NONE)
        next_turn();
}

/** @brief The square at a point of the window, 0 none. */
static int square_at(int x, int y)
{
    x -= xBoard;
    y -= yBoard;
    if (x < 0 || y < 0 || x >= 8 * cell || y >= 8 * cell)
        return 0;
    return RV_SQ(y / cell + 1, x / cell + 1);
}

/** @brief A key: the arrows move the frame, Space and Enter play there.
 * @return FALSE when it is not one of ours */
static BOOL key(WPARAM vk)
{
    int old = cursor, r = RV_ROW(cursor), c = RV_COL(cursor);
    switch (vk) {
    case VK_LEFT:  c--; break;
    case VK_RIGHT: c++; break;
    case VK_UP:    r--; break;
    case VK_DOWN:  r++; break;
    case VK_SPACE:
    case VK_RETURN:
        if (persons_turn() && cursor)
            play(cursor);
        else
            MessageBeep(0);
        return TRUE;
    default:
        return FALSE;
    }
    if (!old)                           /* first shown: beside the middle */
        r = 3, c = 4;
    if (r >= 1 && r <= 8 && c >= 1 && c <= 8)
        cursor = RV_SQ(r, c);
    if (old)
        refresh(old);
    refresh(cursor);
    return TRUE;
}

/** @brief The main window's procedure. */
LONG FAR PASCAL __export MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    int sq, old;
    switch (msg) {
    case WM_CREATE:
        hwndMain = hwnd;
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED)
            return 0;
        cxClient = LOWORD(lp);
        cyClient = HIWORD(lp);
        cell = (cxClient - 2 * FRAME) / 8;
        if (cell > (cyClient - STATUS - 2 * FRAME) / 8)
            cell = (cyClient - STATUS - 2 * FRAME) / 8;
        if (cell < 8)
            cell = 8;
        xBoard = (cxClient - 8 * cell) / 2;
        yBoard = (cyClient - STATUS - 8 * cell) / 2;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO FAR *)lp)->ptMinTrackSize.x = 240;
        ((MINMAXINFO FAR *)lp)->ptMinTrackSize.y = 250;
        return 0;
    case WM_PAINT:
        BeginPaint(hwnd, &ps);
        paint(ps.hdc, &ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    case WM_ERASEBKGND:
        return 1;                       /* (paint covers everything) */
    case WM_SETCURSOR:
        if (thinking && LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursor(NULL, IDC_WAIT));
            return 1;
        }
        break;
    case WM_LBUTTONDOWN:
        sq = square_at((int)LOWORD(lp), (int)HIWORD(lp));
        if (cursor) {                   /* the keyboard's frame goes */
            old = cursor;
            cursor = 0;
            refresh(old);
        }
        if (sq && persons_turn())
            play(sq);
        return 0;
    case WM_KEYDOWN:
        if (key(wp))
            return 0;
        break;
    case WM_TIMER:
        if (wp == TIMER_TURN)
            turn_step();
        else if (wp == TIMER_THINK)
            computer_moves();
        return 0;
    case WM_INITMENUPOPUP:
        EnableMenuItem((HMENU)wp, IDM_UNDO, can_undo() ? MF_ENABLED : MF_GRAYED);
        EnableMenuItem((HMENU)wp, IDM_HINT, persons_turn() ? MF_ENABLED : MF_GRAYED);
        return 0;
    case WM_COMMAND:
        command(wp);
        return 0;
    case WM_CLOSE:
        if (thinking) {                 /* out of the search first */
            cancel = 1;
            PostMessage(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        break;
    case WM_DESTROY:
        settle();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    WNDCLASS wc;
    RECT r;
    MSG m;
    (void)cmdline;
    hinst = inst;
    if (!prev) {
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = MainWndProc;
        wc.cbClsExtra = wc.cbWndExtra = 0;
        wc.hInstance = inst;
        wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_REVERSI));
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = NULL;
        wc.lpszMenuName = MAKEINTRESOURCE(IDM_MENU);
        wc.lpszClassName = "w16Reversi";
        if (!RegisterClass(&wc))
            return 1;
    }
    load_settings();
    seed = (unsigned long)GetPrivateProfileInt("Test", "Seed", 0, szIni);
    if (!seed)
        seed = GetTickCount() | 1;
    rv_new(&g);
    SetRect(&r, 0, 0, 8 * cell + 2 * FRAME, 8 * cell + 2 * FRAME + STATUS);
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, TRUE);
    if (!CreateWindow("w16Reversi", szApp, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                      r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL))
        return 1;
    haccel = LoadAccelerators(inst, MAKEINTRESOURCE(IDA_ACCEL));
    ShowWindow(hwndMain, show);
    new_game();
    UpdateWindow(hwndMain);
    while (GetMessage(&m, NULL, 0, 0)) {
        if (!TranslateAccelerator(hwndMain, haccel, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    return m.wParam;
}
