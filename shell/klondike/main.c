/**
 * @file main.c
 * @brief w16 Klondike: the window, the mouse and keyboard, the menus,
 * dialogs and settings.
 *
 * Cards are moved by dragging them, or by clicking them and then where
 * they go; a double click sends a card up to its foundation, a right
 * click plays up everything that can go. The keyboard: the arrow keys
 * pick a pile, Space or Enter takes its cards (Up and Down then choose
 * how many of a column's) and puts them down, Esc lets go. Settings and
 * statistics are kept in KLONDIKE.INI. The command line /D<number>
 * (or KLONDIKE.INI's [Test] Deal=<number>) deals that deal.
 */
#include "klondike.h"

static HINSTANCE hinst;
static HWND hwndMain;
static HMENU hmenu;
static int cxClient, cyClient;
static char szIni[] = "KLONDIKE.INI";
static char szApp[] = "Klondike";
static STATS st;

/* dragging */
static BOOL tracking, dragging;
static int dragPile, dragIndex;
static POINT ptDown, ptOff;             /* the press, the grip in the card */
static RECT rcDrag;                     /* where the dragged cards are */
static HDC hdcBack;                     /* the table without them */
static HBITMAP hbmBack, hbmBackOld;

/* the back's animation and the clock */
#define TIMER_CLOCK     1
#define TIMER_ANIM      2
#define TIMER_WIN       3
static int animFrame, animWait;

/* the win: cards laid out in a ring, one a tick */
static int winStep;
static BYTE ringCards[NCARDS];          /* in the order they left */
static const int sinq[14] = {0, 121, 239, 355, 465, 568, 663, 749, 823,
                             885, 935, 971, 993, 1000};

BOOL FAR PASCAL __export StatsDlg(HWND hdlg, UINT msg, WPARAM wp, LPARAM lp);
static int dialog_owned(HWND owner, int id, FARPROC proc);

/* ---- settings ---- */

/**
 * @brief Reads a number from KLONDIKE.INI.
 * @param sec section
 * @param key key
 * @param def default
 * @return the value
 */
static long ini_get(LPCSTR sec, LPCSTR key, long def)
{
    char s[16];
    long v = 0;
    int i, neg = 0;
    GetPrivateProfileString(sec, key, "", s, sizeof s, szIni);
    if (!s[0])
        return def;
    i = 0;
    if (s[0] == '-')
        neg = 1, i = 1;
    for (; s[i] >= '0' && s[i] <= '9'; i++)
        v = v * 10 + (s[i] - '0');
    return neg ? -v : v;
}

/**
 * @brief Writes a number to KLONDIKE.INI.
 * @param sec section
 * @param key key
 * @param v value
 */
static void ini_put(LPCSTR sec, LPCSTR key, long v)
{
    char s[16];
    wsprintf(s, "%ld", v);
    WritePrivateProfileString(sec, key, s, szIni);
}

/**
 * @brief Loads the options and statistics.
 */
static void load_settings(void)
{
    opt.draw = ini_get("Options", "Draw", 1) == 3 ? 3 : 1;
    opt.passes = (int)ini_get("Options", "Passes", 0);
    if (opt.passes != 1 && opt.passes != 3)
        opt.passes = 0;
    opt.scoring = (int)ini_get("Options", "Scoring", SC_POINTS);
    if (opt.scoring < SC_NONE || opt.scoring > SC_CASH)
        opt.scoring = SC_POINTS;
    opt.timer = ini_get("Options", "Timer", 1) != 0;
    opt.autofound = ini_get("Options", "AutoFoundation", 1) != 0;
    opt.back = (int)ini_get("Options", "Back", 0);
    if (opt.back < 0 || opt.back >= NBACKS)
        opt.back = 0;
    st.played = ini_get("Statistics", "Played", 0);
    st.won = ini_get("Statistics", "Won", 0);
    st.best = ini_get("Statistics", "BestTime", 0);
    st.streak = ini_get("Statistics", "Streak", 0);
    st.longest = ini_get("Statistics", "LongestStreak", 0);
    st.cash = ini_get("Statistics", "Cash", 0);
}

/**
 * @brief Saves the options and statistics.
 */
static void save_settings(void)
{
    ini_put("Options", "Draw", opt.draw);
    ini_put("Options", "Passes", opt.passes);
    ini_put("Options", "Scoring", opt.scoring);
    ini_put("Options", "Timer", opt.timer);
    ini_put("Options", "AutoFoundation", opt.autofound);
    ini_put("Options", "Back", opt.back);
    ini_put("Statistics", "Played", st.played);
    ini_put("Statistics", "Won", st.won);
    ini_put("Statistics", "BestTime", st.best);
    ini_put("Statistics", "Streak", st.streak);
    ini_put("Statistics", "LongestStreak", st.longest);
    ini_put("Statistics", "Cash", st.cash);
}

/* ---- the game's end and start ---- */

/**
 * @brief Counts the game in progress in the statistics (once), and its
 * cash.
 */
static void finish_game(void)
{
    if (g.counted)
        return;
    if (g.started || g.won) {
        st.played++;
        if (g.won) {
            st.won++;
            st.streak = st.streak > 0 ? st.streak + 1 : 1;
            if (opt.timer && (st.best == 0 || g.seconds < st.best))
                st.best = g.seconds;
        } else
            st.streak = 0;
        if (st.streak > st.longest)
            st.longest = st.streak;
        if (opt.scoring == SC_CASH)
            st.cash += g.score;
        g.counted = TRUE;
    }
}

/**
 * @brief Deals (a new deal, or the same one again).
 * @param same the same cards as now
 */
static void new_game(BOOL same)
{
    finish_game();
    KillTimer(hwndMain, TIMER_WIN);
    winStep = -1;
    game_deal(same ? g.seed : GetTickCount() ^ ((DWORD)GetCurrentTime() << 7));
    animFrame = 0;
    animWait = 8;
    InvalidateRect(hwndMain, NULL, FALSE);
}

/* ---- drawing ---- */

/**
 * @brief The status line: moves, time, score.
 * @param hdc where
 */
static void draw_status(HDC hdc)
{
    char s[80];
    int n;
    n = wsprintf(s, "Moves: %d", g.nmoves);
    if (opt.timer)
        n += wsprintf(s + n, "     Time: %ld:%02ld", g.seconds / 60, g.seconds % 60);
    if (opt.scoring == SC_POINTS)
        n += wsprintf(s + n, "     Points: %ld", g.score);
    else if (opt.scoring == SC_CASH) {
        long c = st.cash + (g.counted ? 0 : g.score);
        n += wsprintf(s + n, "     Cash: %s$%ld", (LPSTR)(c < 0 ? "-" : ""), c < 0 ? -c : c);
    }
    if (opt.passes && g.p[P_STOCK].n == 0 && game_stock_exhausted())
        n += wsprintf(s + n, "     Stock used up");
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    TextOut(hdc, 8, cyClient - 20, s, n);
}

/**
 * @brief The win's ring: where card @p k of 52 goes.
 * @param k 0-51
 * @param pt receives its top left
 */
static void ring_pos(int k, POINT *pt)
{
    int q = k / 13, i = k % 13, s, c;
    long rx = (cxClient - dxCard) / 2 - 8, ry = (cyClient - dyCard) / 2 - 24;
    switch (q) {
    case 0: s = sinq[i]; c = sinq[13 - i]; break;
    case 1: s = sinq[13 - i]; c = -sinq[i]; break;
    case 2: s = -sinq[i]; c = -sinq[13 - i]; break;
    default: s = -sinq[13 - i]; c = sinq[i]; break;
    }
    pt->x = (int)(cxClient / 2 - dxCard / 2 + rx * s / 1000);
    pt->y = (int)(cyClient / 2 - 10 - dyCard / 2 - ry * c / 1000);
}

/**
 * @brief Paints the table (through a bitmap, so nothing flickers).
 * @param hdc the window's DC
 */
static void paint(HDC hdc)
{
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bm = CreateCompatibleBitmap(hdc, cxClient, cyClient), old;
    HBRUSH br = CreateSolidBrush(rgbTable);
    RECT r;
    int k;
    if (!mem || !bm) {
        if (bm)
            DeleteObject(bm);
        if (mem)
            DeleteDC(mem);
        DeleteObject(br);
        return;
    }
    old = SelectObject(mem, bm);
    SetRect(&r, 0, 0, cxClient, cyClient);
    FillRect(mem, &r, br);
    if (winStep >= 0) {
        /* the win: the foundations giving up their cards to the ring */
        POINT pt;
        for (k = 0; k < winStep && k < NCARDS; k++) {
            ring_pos(k, &pt);
            cdtDraw(mem, pt.x, pt.y, ringCards[k], MD_FACEUP, rgbTable);
        }
        if (winStep < NCARDS)
            for (k = P_FOUND; k < P_TABLE; k++)
                draw_pile(mem, k, -1);
    } else {
        draw_table(mem, NULL, dragging ? dragPile : -1, dragging ? dragIndex : -1);
        if (GetFocus() == hwndMain && selPile < 0 && !dragging) {
            PILE *p = &g.p[focusPile];
            layout_card_rect(focusPile, p->n ? p->n - 1 : 0, &r);
            if (focusPile == P_STOCK)
                layout_card_rect(P_STOCK, 0, &r);
            InflateRect(&r, 3, 3);
            DrawFocusRect(mem, &r);
        }
    }
    draw_status(mem);
    BitBlt(hdc, 0, 0, cxClient, cyClient, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bm);
    DeleteDC(mem);
    DeleteObject(br);
}

/**
 * @brief Redraws the table now.
 */
static void refresh(void)
{
    InvalidateRect(hwndMain, NULL, FALSE);
    UpdateWindow(hwndMain);
}

/* ---- after each move ---- */

/**
 * @brief After a move: cards up by themselves, the win, the clock.
 */
static void after_move(void)
{
    if (opt.autofound)
        game_autoplay(TRUE);
    if (g.started && opt.timer)
        SetTimer(hwndMain, TIMER_CLOCK, 1000, NULL);
    if (!g.won && game_is_won()) {
        g.won = TRUE;
        KillTimer(hwndMain, TIMER_CLOCK);
        finish_game();
        save_settings();
        winStep = 0;
        SetTimer(hwndMain, TIMER_WIN, 60, NULL);
    }
    refresh();
}

/**
 * @brief The win's ring is laid: tell the score, offer another deal.
 */
static void win_done(void)
{
    char s[200];
    int n;
    KillTimer(hwndMain, TIMER_WIN);
    n = wsprintf(s, "You won in %d moves", g.nmoves);
    if (opt.timer)
        n += wsprintf(s + n, " and %ld:%02ld", g.seconds / 60, g.seconds % 60);
    n += wsprintf(s + n, ".\n\nGames won: %ld of %ld.  Deal again?", st.won, st.played);
    if (MessageBox(hwndMain, s, szApp, MB_YESNO | MB_ICONINFORMATION) == IDYES)
        new_game(FALSE);
}

/* ---- the mouse ---- */

/**
 * @brief Starts dragging the selected cards: the table is drawn without
 * them into a bitmap that is put back as they move.
 * @param pt where the mouse is
 */
static void drag_begin(POINT pt)
{
    HDC hdc = GetDC(hwndMain);
    HBRUSH br = CreateSolidBrush(rgbTable);
    RECT r, rl;
    hdcBack = CreateCompatibleDC(hdc);
    hbmBack = CreateCompatibleBitmap(hdc, cxClient, cyClient);
    if (!hdcBack || !hbmBack) {
        if (hbmBack)
            DeleteObject(hbmBack);
        if (hdcBack)
            DeleteDC(hdcBack);
        hdcBack = 0;
        ReleaseDC(hwndMain, hdc);
        DeleteObject(br);
        return;
    }
    hbmBackOld = SelectObject(hdcBack, hbmBack);
    SetRect(&r, 0, 0, cxClient, cyClient);
    FillRect(hdcBack, &r, br);
    DeleteObject(br);
    dragging = TRUE;
    draw_table(hdcBack, NULL, dragPile, dragIndex);
    draw_status(hdcBack);
    BitBlt(hdc, 0, 0, cxClient, cyClient, hdcBack, 0, 0, SRCCOPY);
    layout_card_rect(dragPile, dragIndex, &r);
    layout_card_rect(dragPile, g.p[dragPile].n - 1, &rl);
    rcDrag.left = pt.x - ptOff.x;
    rcDrag.top = pt.y - ptOff.y;
    rcDrag.right = rcDrag.left + dxCard;
    rcDrag.bottom = rcDrag.top + (rl.bottom - r.top);
    draw_cards_at(hdc, dragPile, dragIndex, rcDrag.left, rcDrag.top, FALSE);
    ReleaseDC(hwndMain, hdc);
}

/**
 * @brief Moves the dragged cards with the mouse.
 * @param pt where the mouse is
 */
static void drag_move(POINT pt)
{
    HDC hdc;
    RECT old = rcDrag;
    if (!hdcBack)
        return;
    hdc = GetDC(hwndMain);
    OffsetRect(&rcDrag, pt.x - ptOff.x - rcDrag.left, pt.y - ptOff.y - rcDrag.top);
    draw_cards_at(hdc, dragPile, dragIndex, rcDrag.left, rcDrag.top, FALSE);
    /* what the old place leaves bare */
    if (old.top < rcDrag.top)
        BitBlt(hdc, old.left, old.top, old.right - old.left, rcDrag.top - old.top,
               hdcBack, old.left, old.top, SRCCOPY);
    if (old.bottom > rcDrag.bottom)
        BitBlt(hdc, old.left, rcDrag.bottom, old.right - old.left, old.bottom - rcDrag.bottom,
               hdcBack, old.left, rcDrag.bottom, SRCCOPY);
    if (old.left < rcDrag.left)
        BitBlt(hdc, old.left, old.top, rcDrag.left - old.left, old.bottom - old.top,
               hdcBack, old.left, old.top, SRCCOPY);
    if (old.right > rcDrag.right)
        BitBlt(hdc, rcDrag.right, old.top, old.right - rcDrag.right, old.bottom - old.top,
               hdcBack, rcDrag.right, old.top, SRCCOPY);
    ReleaseDC(hwndMain, hdc);
}

/**
 * @brief Ends dragging (the table is drawn again by the caller).
 */
static void drag_end(void)
{
    if (hdcBack) {
        SelectObject(hdcBack, hbmBackOld);
        DeleteObject(hbmBack);
        DeleteDC(hdcBack);
        hdcBack = 0;
    }
    dragging = FALSE;
}

/**
 * @brief The pile the dragged cards are mostly over.
 * @return a pile they can go to, -1 none
 */
static int drop_target(void)
{
    int pile, best = -1;
    long bestArea = 0;
    RECT r, x;
    for (pile = P_FOUND; pile < NPILES; pile++) {
        PILE *p = &g.p[pile];
        if (!game_can_move(dragPile, dragIndex, pile))
            continue;
        layout_card_rect(pile, p->n ? p->n - 1 : 0, &r);
        if (IntersectRect(&x, &r, &rcDrag)) {
            long a = (long)(x.right - x.left) * (x.bottom - x.top);
            if (a > bestArea)
                bestArea = a, best = pile;
        }
    }
    return best;
}

/**
 * @brief Puts the selected cards (selPile, selIndex) on a pile, if they
 * can go there.
 * @param to the pile
 * @return TRUE if moved
 */
static BOOL put_selection(int to)
{
    int from = selPile, index = selIndex;
    selPile = selIndex = -1;
    if (from < 0)
        return FALSE;
    if (to >= 0 && game_move(from, index, to)) {
        after_move();
        return TRUE;
    }
    refresh();
    return FALSE;
}

/**
 * @brief The left button goes down.
 * @param x client x
 * @param y client y
 */
static void lbutton_down(int x, int y)
{
    int pile, index;
    RECT r;
    if (winStep >= 0)
        return;
    pile = layout_pile_at(x, y, &index);
    if (selPile >= 0) {
        /* a selection: this click says where it goes */
        if (pile != selPile || index < selIndex) {
            put_selection(pile);
            return;
        }
    }
    if (pile < 0)
        return;
    if (pile == P_STOCK) {
        selPile = selIndex = -1;
        if (game_stock_click())
            after_move();
        return;
    }
    if (index >= g.p[pile].n || !(g.p[pile].c[index] & FACEUP))
        return;
    if (pile >= P_FOUND && pile < P_TABLE)
        index = g.p[pile].n - 1;
    focusPile = pile;
    tracking = TRUE;
    dragPile = pile;
    dragIndex = index;
    ptDown.x = x;
    ptDown.y = y;
    layout_card_rect(pile, index, &r);
    ptOff.x = x - r.left;
    ptOff.y = y - r.top;
    SetCapture(hwndMain);
}

/**
 * @brief The mouse moves (with the button down: a drag beyond a few
 * pixels starts one).
 * @param x client x
 * @param y client y
 */
static void mouse_move(int x, int y)
{
    POINT pt;
    pt.x = x;
    pt.y = y;
    if (!tracking)
        return;
    if (!dragging) {
        if (x - ptDown.x < 4 && ptDown.x - x < 4 && y - ptDown.y < 4 && ptDown.y - y < 4)
            return;
        selPile = selIndex = -1;
        drag_begin(pt);
        return;
    }
    drag_move(pt);
}

/**
 * @brief The left button comes up: the drop, or a click that selects.
 * @param x client x
 * @param y client y
 */
static void lbutton_up(int x, int y)
{
    int to;
    (void)x, (void)y;
    if (!tracking)
        return;
    tracking = FALSE;
    ReleaseCapture();
    if (dragging) {
        to = drop_target();
        drag_end();
        if (to >= 0 && game_move(dragPile, dragIndex, to))
            after_move();
        else
            refresh();
        return;
    }
    /* a click: these cards are selected; the next click puts them */
    selPile = dragPile;
    selIndex = dragIndex;
    refresh();
}

/**
 * @brief A double click: the card goes up to its foundation.
 * @param x client x
 * @param y client y
 */
static void lbutton_dbl(int x, int y)
{
    int pile, index;
    if (winStep >= 0)
        return;
    selPile = selIndex = -1;
    pile = layout_pile_at(x, y, &index);
    if (pile == P_STOCK) {
        if (game_stock_click())
            after_move();
        return;
    }
    if (pile >= 0 && (pile == P_WASTE || pile >= P_TABLE) &&
        g.p[pile].n && index == g.p[pile].n - 1 && game_to_foundation(pile))
        after_move();
    else
        refresh();
}

/* ---- the keyboard ---- */

/**
 * @brief A key: piles chosen with the arrows, cards taken and put with
 * Space or Enter.
 * @param vk the key
 * @return TRUE if used
 */
static BOOL key_down(int vk)
{
    static const BYTE right[NPILES] = {P_WASTE, P_FOUND, P_FOUND + 1, P_FOUND + 2,
        P_FOUND + 3, P_STOCK, P_TABLE + 1, P_TABLE + 2, P_TABLE + 3, P_TABLE + 4,
        P_TABLE + 5, P_TABLE + 6, P_TABLE};
    int i;
    if (winStep >= 0)
        return FALSE;
    switch (vk) {
    case VK_RIGHT:
        focusPile = right[focusPile];
        break;
    case VK_LEFT:
        for (i = 0; i < NPILES; i++)
            if (right[i] == focusPile) {
                focusPile = i;
                break;
            }
        break;
    case VK_DOWN:
        if (selPile >= P_TABLE && selPile == focusPile && selIndex < g.p[selPile].n - 1) {
            selIndex++;                 /* fewer of the column's cards */
            break;
        }
        if (focusPile < P_TABLE)
            focusPile = focusPile == P_STOCK ? P_TABLE :
                        focusPile == P_WASTE ? P_TABLE + 1 : P_TABLE + 3 + focusPile - P_FOUND;
        break;
    case VK_UP:
        if (selPile >= P_TABLE && selPile == focusPile && selIndex > 0 &&
            (g.p[selPile].c[selIndex - 1] & FACEUP)) {
            selIndex--;                 /* more of them */
            break;
        }
        if (focusPile >= P_TABLE) {
            i = focusPile - P_TABLE;
            focusPile = i == 0 ? P_STOCK : i == 1 || i == 2 ? P_WASTE : P_FOUND + i - 3;
        }
        break;
    case VK_SPACE:
    case VK_RETURN:
        if (selPile >= 0) {
            if (selPile == focusPile) {
                selPile = selIndex = -1;
                break;
            }
            put_selection(focusPile);
            return TRUE;
        }
        if (focusPile == P_STOCK) {
            if (game_stock_click())
                after_move();
            return TRUE;
        }
        if (g.p[focusPile].n && (g.p[focusPile].c[g.p[focusPile].n - 1] & FACEUP)) {
            selPile = focusPile;
            selIndex = g.p[focusPile].n - 1;
        }
        break;
    case VK_ESCAPE:
        selPile = selIndex = -1;
        break;
    default:
        return FALSE;
    }
    refresh();
    return TRUE;
}

/* ---- dialogs ---- */

/**
 * @brief The Options dialog.
 */
BOOL FAR PASCAL __export OptionsDlg(HWND hdlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        CheckRadioButton(hdlg, IDC_DRAW1, IDC_DRAW3, opt.draw == 3 ? IDC_DRAW3 : IDC_DRAW1);
        CheckRadioButton(hdlg, IDC_PASSANY, IDC_PASS1,
                         opt.passes == 3 ? IDC_PASS3 : opt.passes == 1 ? IDC_PASS1 : IDC_PASSANY);
        CheckRadioButton(hdlg, IDC_SCORENONE, IDC_SCORECASH, IDC_SCORENONE + opt.scoring);
        CheckDlgButton(hdlg, IDC_TIMER, opt.timer);
        CheckDlgButton(hdlg, IDC_AUTOFOUND, opt.autofound);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK) {
            OPTIONS o = opt;
            o.draw = IsDlgButtonChecked(hdlg, IDC_DRAW3) ? 3 : 1;
            o.passes = IsDlgButtonChecked(hdlg, IDC_PASS3) ? 3 :
                       IsDlgButtonChecked(hdlg, IDC_PASS1) ? 1 : 0;
            o.scoring = IsDlgButtonChecked(hdlg, IDC_SCORECASH) ? SC_CASH :
                        IsDlgButtonChecked(hdlg, IDC_SCOREPTS) ? SC_POINTS : SC_NONE;
            o.timer = IsDlgButtonChecked(hdlg, IDC_TIMER);
            o.autofound = IsDlgButtonChecked(hdlg, IDC_AUTOFOUND);
            EndDialog(hdlg, (o.draw != opt.draw || o.passes != opt.passes ||
                             o.scoring != opt.scoring) ? 2 : 1);
            opt = o;
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(hdlg, 0);
            return TRUE;
        }
        if (wp == IDC_STATS) {
            dialog_owned(hdlg, IDD_STATS, (FARPROC)StatsDlg);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Fills the Statistics dialog's text.
 * @param hdlg the dialog
 */
static void stats_text(HWND hdlg)
{
    char s[300];
    int n;
    n = wsprintf(s, "Games played:\t%ld\nGames won:\t%ld", st.played, st.won);
    if (st.played)
        n += wsprintf(s + n, " (%ld%%)", st.won * 100 / st.played);
    n += wsprintf(s + n, "\nWinning streak:\t%ld\nLongest streak:\t%ld", st.streak, st.longest);
    if (st.best)
        n += wsprintf(s + n, "\nFastest win:\t%ld:%02ld", st.best / 60, st.best % 60);
    if (opt.scoring == SC_CASH || st.cash)
        n += wsprintf(s + n, "\nCash:\t\t%s$%ld", (LPSTR)(st.cash < 0 ? "-" : ""),
                      st.cash < 0 ? -st.cash : st.cash);
    SetDlgItemText(hdlg, IDC_STATTEXT, s);
}

/**
 * @brief The Statistics dialog.
 */
BOOL FAR PASCAL __export StatsDlg(HWND hdlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        stats_text(hdlg);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDC_RESETSTATS) {
            if (MessageBox(hdlg, "Clear all the statistics?", szApp,
                           MB_YESNO | MB_ICONQUESTION) == IDYES) {
                st.played = st.won = st.best = st.streak = st.longest = st.cash = 0;
                save_settings();
                stats_text(hdlg);
            }
            return TRUE;
        }
        if (wp == IDOK || wp == IDCANCEL) {
            EndDialog(hdlg, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief The How to Play dialog.
 */
BOOL FAR PASCAL __export RulesDlg(HWND hdlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG)
        return TRUE;
    if (msg == WM_COMMAND && (wp == IDOK || wp == IDCANCEL)) {
        EndDialog(hdlg, 0);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief The Select Card Back dialog (as Windows 3.1's Solitaire's: each
 * button a back drawn smaller, 46 x 78, three pixels in, on the window
 * colour; the focused one framed two pixels deep in the highlight colour;
 * the arrow keys and a click move the focus, a double click chooses and
 * closes, OK takes the focused back). Its buttons' IDs are the backs.
 */
BOOL FAR PASCAL __export DeckDlg(HWND hdlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static int sel;
    switch (msg) {
    case WM_INITDIALOG:
        sel = FIRST_BACK + opt.back;
        SetFocus(GetDlgItem(hdlg, sel));
        return FALSE;
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT FAR *d = (const DRAWITEMSTRUCT FAR *)lp;
        HBRUSH br = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
        RECT r = d->rcItem;
        FillRect(d->hDC, &r, br);
        DeleteObject(br);
        if (d->itemState & ODS_FOCUS) {
            HBRUSH hl = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
            int k;
            sel = d->CtlID;
            for (k = 0; k < 2; k++) {
                FrameRect(d->hDC, &r, hl);
                InflateRect(&r, -1, -1);
            }
            DeleteObject(hl);
        }
        cdtDrawExt(d->hDC, d->rcItem.left + 3, d->rcItem.top + 3,
                   d->rcItem.right - d->rcItem.left - 6,
                   d->rcItem.bottom - d->rcItem.top - 6, d->CtlID, MD_FACEDOWN,
                   GetSysColor(COLOR_WINDOW));
        return TRUE;
    }
    case WM_COMMAND:
        if (wp >= FIRST_BACK && wp < FIRST_BACK + NBACKS) {
            sel = wp;
            if (HIWORD(lp) == BN_DOUBLECLICKED) {
                opt.back = sel - FIRST_BACK;
                EndDialog(hdlg, IDOK);
            }
            return TRUE;
        }
        if (wp == IDOK) {
            opt.back = sel - FIRST_BACK;
            EndDialog(hdlg, IDOK);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(hdlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Runs a dialog.
 * @param owner its owner
 * @param id its template
 * @param proc its procedure
 * @return what it ended with
 */
static int dialog_owned(HWND owner, int id, FARPROC proc)
{
    FARPROC p = MakeProcInstance(proc, hinst);
    int r = DialogBox(hinst, MAKEINTRESOURCE(id), owner, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}

/**
 * @brief Runs a dialog owned by the main window.
 * @param id its template
 * @param proc its procedure
 * @return what it ended with
 */
static int dialog(int id, FARPROC proc)
{
    return dialog_owned(hwndMain, id, proc);
}

/**
 * @brief A menu command.
 * @param id the command
 */
static void command(int id)
{
    int from, index, to;
    switch (id) {
    case IDM_DEAL:
        new_game(FALSE);
        break;
    case IDM_RESTART:
        if (g.started && !g.won)
            new_game(TRUE);
        break;
    case IDM_UNDO:
        if (winStep < 0 && game_undo())
            refresh();
        else
            MessageBeep(0);
        break;
    case IDM_HINT:
        if (winStep >= 0)
            break;
        if (game_hint(&from, &index, &to)) {
            selPile = from;
            selIndex = index;
            focusPile = to;
            refresh();
        } else {
            focusPile = P_STOCK;
            refresh();
            MessageBox(hwndMain, game_stock_exhausted() && !g.p[P_WASTE].n ?
                       "No more moves." : "Turn the stock.", szApp, MB_OK);
        }
        break;
    case IDM_AUTOPLAY:
        selPile = selIndex = -1;
        if (winStep < 0 && game_autoplay(FALSE))
            after_move();
        break;
    case IDM_OPTIONS:
        switch (dialog(IDD_OPTIONS, (FARPROC)OptionsDlg)) {
        case 2:
            save_settings();
            if (!g.started || MessageBox(hwndMain,
                    "These options apply to a new deal. Deal now?", szApp,
                    MB_YESNO | MB_ICONQUESTION) == IDYES)
                new_game(FALSE);
            break;
        case 1:
            save_settings();
            if (!opt.timer)
                KillTimer(hwndMain, TIMER_CLOCK);
            refresh();
            break;
        }
        break;
    case IDM_DECK:
        if (dialog(IDD_DECK, (FARPROC)DeckDlg) == IDOK) {
            save_settings();
            animFrame = 0;
            animWait = 4;
            refresh();
        }
        break;
    case IDM_EXIT:
        PostMessage(hwndMain, WM_CLOSE, 0, 0);
        break;
    case IDM_HELPCONTENTS:
    case IDM_HELPSEARCH:
        /* (no help file of its own: How to Play) */
        dialog(IDD_RULES, (FARPROC)RulesDlg);
        break;
    case IDM_HELPHELP:
        WinHelp(hwndMain, "WINHELP.HLP", HELP_HELPONHELP, 0);
        break;
    case IDM_ABOUT:
        ShellAbout(hwndMain, szApp, "w16 Klondike, a game of patience",
                   LoadIcon(hinst, MAKEINTRESOURCE(IDI_KLONDIKE)));
        break;
    }
}

/**
 * @brief The animated back on the stock: one frame a tick, a rest between
 * the runs.
 */
static void animate_back(void)
{
    RECT r;
    HDC hdc;
    if (IsIconic(hwndMain) || dragging || winStep >= 0 || !g.p[P_STOCK].n)
        return;
    if (animWait > 0) {
        animWait--;
        return;
    }
    layout_card_rect(P_STOCK, 0, &r);
    hdc = GetDC(hwndMain);
    if (!cdtAnimate(hdc, FIRST_BACK + opt.back, r.left, r.top, animFrame)) {
        animFrame = 0;
        animWait = 20;
    } else
        animFrame++;
    ReleaseDC(hwndMain, hdc);
}

/**
 * @brief The main window's procedure.
 */
LONG FAR PASCAL __export MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (msg) {
    case WM_CREATE:
        hwndMain = hwnd;
        hmenu = GetMenu(hwnd);
        SetTimer(hwnd, TIMER_ANIM, 300, NULL);
        return 0;
    case WM_INITMENUPOPUP:
        /* Undo grayed when there is nothing to take back (as Solitaire's
           after a deal: state 3) */
        EnableMenuItem(hmenu, IDM_UNDO, (g.nmoves && winStep < 0) ? MF_ENABLED : MF_GRAYED | MF_DISABLED);
        return 0;
    case WM_SIZE:
        cxClient = LOWORD(lp);
        cyClient = HIWORD(lp);
        layout_size(cxClient, cyClient);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;                       /* (paint covers all of it) */
    case WM_PAINT:
        BeginPaint(hwnd, &ps);
        paint(ps.hdc);
        EndPaint(hwnd, &ps);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        lbutton_down(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_MOUSEMOVE:
        mouse_move((int)LOWORD(lp), (int)HIWORD(lp));
        return 0;
    case WM_LBUTTONUP:
        lbutton_up(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_LBUTTONDBLCLK:
        lbutton_dbl(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_RBUTTONDOWN:
        command(IDM_AUTOPLAY);
        return 0;
    case WM_CANCELMODE:
        if (tracking) {
            tracking = FALSE;
            ReleaseCapture();
            drag_end();
            refresh();
        }
        return 0;
    case WM_KEYDOWN:
        if (key_down(wp))
            return 0;
        break;
    case WM_TIMER:
        if (wp == TIMER_CLOCK) {
            if (g.started && !g.won && !IsIconic(hwnd)) {
                RECT r;
                g.seconds++;
                SetRect(&r, 0, cyClient - 24, cxClient, cyClient);
                InvalidateRect(hwnd, &r, FALSE);
            }
        } else if (wp == TIMER_ANIM) {
            animate_back();
        } else if (wp == TIMER_WIN && winStep >= 0) {
            if (winStep < NCARDS) {
                /* the next card leaves its foundation for the ring */
                int f = P_FOUND + winStep % 4;
                ringCards[winStep] = g.p[f].n ? CARD(g.p[f].c[--g.p[f].n]) : 0;
                winStep++;
                InvalidateRect(hwnd, NULL, FALSE);
            } else {
                winStep = NCARDS + 1;
                win_done();
            }
        }
        return 0;
    case WM_COMMAND:
        command(wp);
        return 0;
    case WM_CLOSE:
        finish_game();
        save_settings();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_CLOCK);
        KillTimer(hwnd, TIMER_ANIM);
        KillTimer(hwnd, TIMER_WIN);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

/**
 * @brief The program.
 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG m;
    HACCEL acc;
    RECT r;
    hinst = inst;
    if (!cdtInit(&dxCard, &dyCard)) {
        MessageBox(0, "The cards cannot be loaded (CARDS.DLL).", szApp, MB_OK | MB_ICONSTOP);
        return 0;
    }
    if (!prev) {
        wc.style = CS_DBLCLKS | CS_BYTEALIGNWINDOW;
        wc.lpfnWndProc = MainWndProc;
        wc.cbClsExtra = 0;
        wc.cbWndExtra = 0;
        wc.hInstance = inst;
        wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_KLONDIKE));
        wc.hCursor = LoadCursor(0, IDC_ARROW);
        wc.hbrBackground = 0;
        wc.lpszMenuName = MAKEINTRESOURCE(IDM_MENU);
        wc.lpszClassName = "w16Klondike";
        if (!RegisterClass(&wc)) {
            cdtTerm();
            return 0;
        }
    }
    load_settings();
    winStep = -1;
    /* room for seven columns and a long run in one of them */
    SetRect(&r, 0, 0, 7 * dxCard + 8 * 12, dyCard * 4 + 80);
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, TRUE);
    if (r.bottom - r.top > GetSystemMetrics(SM_CYSCREEN))
        r.bottom = r.top + GetSystemMetrics(SM_CYSCREEN);
    hwndMain = CreateWindow("w16Klondike", szApp, WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, 0, r.right - r.left, r.bottom - r.top,
                            0, 0, inst, NULL);
    if (!hwndMain) {
        cdtTerm();
        return 0;
    }
    /* /D<number>, or KLONDIKE.INI's [Test] Deal=<number> (for a program
       started by WIN.INI's run=, which takes no arguments): that deal, the
       same cards every time */
    {
        DWORD seed = GetTickCount();
        LPSTR c = cmd;
        long d = ini_get("Test", "Deal", -1);
        if (d >= 0)
            seed = (DWORD)d;
        while (*c == ' ')
            c++;
        if ((c[0] == '/' || c[0] == '-') && (c[1] == 'd' || c[1] == 'D')) {
            seed = 0;
            for (c += 2; *c >= '0' && *c <= '9'; c++)
                seed = seed * 10 + (*c - '0');
        }
        game_deal(seed);
    }
    ShowWindow(hwndMain, show);
    UpdateWindow(hwndMain);
    acc = LoadAccelerators(inst, MAKEINTRESOURCE(IDA_ACCEL));
    while (GetMessage(&m, 0, 0, 0)) {
        if (!TranslateAccelerator(hwndMain, acc, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    if (g.hmoves) {
        GlobalUnlock(g.hmoves);
        GlobalFree(g.hmoves);
    }
    cdtTerm();
    return m.wParam;
}
