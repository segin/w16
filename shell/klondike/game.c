/**
 * @file game.c
 * @brief w16 Klondike: the rules, the moves, the table's layout and its
 * drawing.
 *
 * Klondike as usually played: seven columns dealt one to seven cards,
 * the top one shown; cards build down in alternating colours, kings on
 * empty columns, foundations up by suit from the ace; the stock turned
 * one or three cards at a time, through as many times as the options
 * allow. Scoring is w16's own (see SCORE_*).
 */
#include "klondike.h"

GAME g;
OPTIONS opt = {1, 0, SC_POINTS, 1, 1, 0};
int dxCard = 71, dyCard = 96;
COLORREF rgbTable = RGB(0, 128, 128);
int selPile = -1, selIndex = -1;
int focusPile = P_STOCK;

/* w16's points: a card onto a foundation, off one, a column card turned
   up, the waste turned back into the stock; cash: the stake for a deal,
   paid for each card on a foundation */
#define SCORE_FOUND     10
#define SCORE_UNFOUND   (-10)
#define SCORE_TURN      5
#define SCORE_RECYCLE   (-20)
#define CASH_STAKE      (-52)
#define CASH_CARD       5

/* layout */
static int colX[7];
static int rowY, tabY, cyClient;
static int upStep = 18;
#define DOWNSTEP        5
#define WASTEFAN        15

static DWORD rnd;

/**
 * @brief The next number of the deal's generator (a 32-bit LCG).
 * @return 15 random bits
 */
static WORD next_rand(void)
{
    rnd = rnd * 1103515245UL + 12345UL;
    return (WORD)(rnd >> 16) & 0x7FFF;
}

/**
 * @brief Records a move for Undo (the list grows as needed).
 * @param m the move
 */
static void push_move(const MOVE *m)
{
    if (g.nmoves == g.maxmoves) {
        HGLOBAL h;
        MOVE FAR *n;
        int i, size = g.maxmoves ? g.maxmoves * 2 : 64;
        h = GlobalAlloc(GMEM_MOVEABLE, (DWORD)size * sizeof(MOVE));
        if (!h)
            return;                     /* no undo past here */
        n = (MOVE FAR *)GlobalLock(h);
        for (i = 0; i < g.nmoves; i++)
            n[i] = g.moves[i];
        if (g.hmoves) {
            GlobalUnlock(g.hmoves);
            GlobalFree(g.hmoves);
        }
        g.hmoves = h;
        g.moves = n;
        g.maxmoves = size;
    }
    g.moves[g.nmoves++] = *m;
}

/**
 * @brief Adds to the score (points never go below 0).
 * @param d the change
 * @return the change made
 */
static int add_score(int d)
{
    if (opt.scoring == SC_NONE)
        return 0;
    if (opt.scoring == SC_POINTS && g.score + d < 0)
        d = (int)-g.score;
    g.score += d;
    return d;
}

/**
 * @brief Deals a new game.
 * @param seed the deal (the same seed, the same cards)
 */
void game_deal(DWORD seed)
{
    BYTE deck[NCARDS];
    int i, j, k;
    for (i = 0; i < NPILES; i++)
        g.p[i].n = 0;
    g.nmoves = 0;                       /* (the undo list is kept) */
    g.passes = 0;
    g.score = opt.scoring == SC_CASH ? CASH_STAKE : 0;
    g.seconds = 0;
    g.started = g.won = g.counted = FALSE;
    g.seed = seed;
    rnd = seed;
    for (i = 0; i < NCARDS; i++)
        deck[i] = (BYTE)i;
    for (i = NCARDS - 1; i > 0; i--) {
        BYTE t;
        j = next_rand() % (i + 1);
        t = deck[i];
        deck[i] = deck[j];
        deck[j] = t;
    }
    k = 0;
    for (i = 0; i < 7; i++)
        for (j = i; j < 7; j++) {
            PILE *p = &g.p[P_TABLE + j];
            p->c[p->n++] = deck[k++] | (j == i ? FACEUP : 0);
        }
    while (k < NCARDS)
        g.p[P_STOCK].c[g.p[P_STOCK].n++] = deck[k++];
    selPile = selIndex = -1;
}

/**
 * @brief Whether the stock can be turned over again.
 * @return TRUE if the waste may go back to the stock
 */
static BOOL can_recycle(void)
{
    return opt.passes == 0 || g.passes + 1 < opt.passes;
}

/**
 * @brief Whether the stock is used up (empty and no turning over left).
 * @return TRUE if so
 */
BOOL game_stock_exhausted(void)
{
    return g.p[P_STOCK].n == 0 && !can_recycle();
}

/**
 * @brief Can cards from @p index up in pile @p from go onto pile @p to?
 * @param from the pile they come from
 * @param index the first of them
 * @param to the pile they would go to
 * @return TRUE if the rules allow it
 */
BOOL game_can_move(int from, int index, int to)
{
    PILE *f = &g.p[from], *t = &g.p[to];
    int count = f->n - index, c, i;
    if (from == to || from == P_STOCK || to == P_STOCK || to == P_WASTE)
        return FALSE;
    if (index < 0 || count <= 0 || !(f->c[index] & FACEUP))
        return FALSE;
    if (from < P_TABLE && count != 1)
        return FALSE;
    /* the moving cards must be a built run (always, when shown) */
    for (i = index; i + 1 < f->n; i++) {
        int a = CARD(f->c[i]), b = CARD(f->c[i + 1]);
        if (RANK(b) + 1 != RANK(a) || ISRED(a) == ISRED(b))
            return FALSE;
    }
    c = CARD(f->c[index]);
    if (to >= P_FOUND && to < P_TABLE) {
        if (count != 1)
            return FALSE;
        if (t->n == 0)
            return RANK(c) == 0;
        return SUIT(CARD(t->c[t->n - 1])) == SUIT(c) &&
               RANK(CARD(t->c[t->n - 1])) + 1 == RANK(c);
    }
    if (t->n == 0)
        return RANK(c) == 12;
    {
        int top = CARD(t->c[t->n - 1]);
        if (!(t->c[t->n - 1] & FACEUP))
            return FALSE;
        return RANK(top) == RANK(c) + 1 && ISRED(top) != ISRED(c);
    }
}

/**
 * @brief Moves cards, turns up the card they uncover, scores, records.
 * @param from the pile
 * @param index the first card moved
 * @param to the destination
 * @return TRUE if moved
 */
BOOL game_move(int from, int index, int to)
{
    PILE *f = &g.p[from], *t = &g.p[to];
    MOVE m;
    int i, count;
    if (!game_can_move(from, index, to))
        return FALSE;
    count = f->n - index;
    m.from = (BYTE)from;
    m.to = (BYTE)to;
    m.count = (BYTE)count;
    m.flipped = 0;
    m.recycle = 0;
    m.score = 0;
    for (i = 0; i < count; i++)
        t->c[t->n++] = f->c[index + i];
    f->n = (BYTE)index;
    if (to >= P_FOUND && to < P_TABLE)
        m.score += add_score(opt.scoring == SC_CASH ? CASH_CARD : SCORE_FOUND);
    if (from >= P_FOUND && from < P_TABLE)
        m.score += add_score(opt.scoring == SC_CASH ? -CASH_CARD : SCORE_UNFOUND);
    if (from >= P_TABLE && f->n && !(f->c[f->n - 1] & FACEUP)) {
        f->c[f->n - 1] |= FACEUP;
        m.flipped = 1;
        if (opt.scoring == SC_POINTS)
            m.score += add_score(SCORE_TURN);
    }
    push_move(&m);
    g.started = TRUE;
    return TRUE;
}

/**
 * @brief The stock clicked: turns cards onto the waste, or the waste back
 * over when the stock is empty (if the options allow).
 * @return TRUE if anything moved
 */
BOOL game_stock_click(void)
{
    PILE *s = &g.p[P_STOCK], *w = &g.p[P_WASTE];
    MOVE m;
    int i, k;
    m.from = P_STOCK;
    m.to = P_WASTE;
    m.flipped = 0;
    m.score = 0;
    if (s->n) {
        k = s->n < opt.draw ? s->n : opt.draw;
        for (i = 0; i < k; i++)
            w->c[w->n++] = s->c[--s->n] | FACEUP;
        m.count = (BYTE)k;
        m.recycle = 0;
    } else {
        if (!w->n || !can_recycle())
            return FALSE;
        k = w->n;
        for (i = 0; i < k; i++)
            s->c[s->n++] = CARD(w->c[--w->n]);
        m.count = (BYTE)k;
        m.recycle = 1;
        g.passes++;
        if (opt.scoring == SC_POINTS)
            m.score = add_score(SCORE_RECYCLE);
    }
    push_move(&m);
    g.started = TRUE;
    return TRUE;
}

/**
 * @brief Takes back the last move.
 * @return TRUE if there was one
 */
BOOL game_undo(void)
{
    MOVE m;
    PILE *f, *t;
    int i;
    if (!g.nmoves)
        return FALSE;
    m = g.moves[--g.nmoves];
    f = &g.p[m.from];
    t = &g.p[m.to];
    g.score -= m.score;
    if (m.from == P_STOCK && m.to == P_WASTE) {
        if (m.recycle) {
            for (i = 0; i < m.count; i++)
                t->c[t->n++] = f->c[--f->n] | FACEUP;
            g.passes--;
        } else {
            for (i = 0; i < m.count; i++)
                f->c[f->n++] = CARD(t->c[--t->n]);
        }
        return TRUE;
    }
    if (m.flipped)
        f->c[f->n - 1] &= ~FACEUP;
    for (i = 0; i < m.count; i++)
        f->c[f->n++] = t->c[t->n - m.count + i];
    t->n -= m.count;
    return TRUE;
}

/**
 * @brief Moves the top card of @p from to whichever foundation takes it.
 * @param from a pile
 * @return TRUE if moved
 */
BOOL game_to_foundation(int from)
{
    int i, n = g.p[from].n;
    if (!n)
        return FALSE;
    for (i = P_FOUND; i < P_TABLE; i++)
        if (game_move(from, n - 1, i))
            return TRUE;
    return FALSE;
}

/**
 * @brief How many cards of a suit are on the foundations.
 * @param suit 0-3
 * @return 0-13
 */
static int found_count(int suit)
{
    int i;
    for (i = P_FOUND; i < P_TABLE; i++)
        if (g.p[i].n && SUIT(CARD(g.p[i].c[0])) == suit)
            return g.p[i].n;
    return 0;
}

/**
 * @brief Whether a card may go up without spoiling a build: no card of
 * the other colour one rank lower can still need it (both of those are
 * up already). Aces and twos always may.
 * @param c the card
 * @return TRUE if safe
 */
static BOOL safe_up(int c)
{
    int r = RANK(c), a, b;
    if (r <= 1)
        return TRUE;
    a = ISRED(c) ? found_count(0) : found_count(1);
    b = ISRED(c) ? found_count(3) : found_count(2);
    return a >= r && b >= r;
}

/**
 * @brief Plays cards up onto the foundations while any can go.
 * @param safeonly only the cards no build needs
 * @return how many went up
 */
int game_autoplay(BOOL safeonly)
{
    int moved = 0, i;
    BOOL any = TRUE;
    while (any) {
        any = FALSE;
        for (i = P_WASTE; i < NPILES; i++) {
            PILE *p = &g.p[i];
            if (i >= P_FOUND && i < P_TABLE)
                continue;
            if (!p->n || !(p->c[p->n - 1] & FACEUP))
                continue;
            if (safeonly && !safe_up(CARD(p->c[p->n - 1])))
                continue;
            if (game_to_foundation(i)) {
                moved++;
                any = TRUE;
            }
        }
    }
    return moved;
}

/**
 * @brief Whether every card is on a foundation.
 * @return TRUE if the game is won
 */
BOOL game_is_won(void)
{
    int i;
    for (i = P_FOUND; i < P_TABLE; i++)
        if (g.p[i].n != 13)
            return FALSE;
    return TRUE;
}

/**
 * @brief A useful move: up to a foundation, from the waste, or one that
 * uncovers a card or empties a column for a king.
 * @param from receives the pile
 * @param index receives the first card
 * @param to receives the destination
 * @return TRUE if one was found (else: turn the stock)
 */
BOOL game_hint(int *from, int *index, int *to)
{
    int f, t, i;
    for (f = P_WASTE; f < NPILES; f++) {
        if (f >= P_FOUND && f < P_TABLE)
            continue;
        for (t = P_FOUND; t < P_TABLE; t++)
            if (g.p[f].n && game_can_move(f, g.p[f].n - 1, t)) {
                *from = f, *index = g.p[f].n - 1, *to = t;
                return TRUE;
            }
    }
    for (f = P_TABLE; f < NPILES; f++) {
        PILE *p = &g.p[f];
        for (i = 0; i < p->n && !(p->c[i] & FACEUP); i++)
            ;
        if (i == p->n || i == 0)
            continue;                   /* nothing to uncover */
        for (t = P_TABLE; t < NPILES; t++)
            if (game_can_move(f, i, t)) {
                *from = f, *index = i, *to = t;
                return TRUE;
            }
    }
    if (g.p[P_WASTE].n)
        for (t = P_TABLE; t < NPILES; t++)
            if (game_can_move(P_WASTE, g.p[P_WASTE].n - 1, t)) {
                *from = P_WASTE, *index = g.p[P_WASTE].n - 1, *to = t;
                return TRUE;
            }
    return FALSE;
}

/* ---- layout ---- */

/**
 * @brief Places the piles for a client area of cx by cy.
 * @param cx width
 * @param cy height
 */
void layout_size(int cx, int cy)
{
    int gap = (cx - 7 * dxCard) / 8, i;
    if (gap < 6)
        gap = 6;
    for (i = 0; i < 7; i++)
        colX[i] = gap + i * (dxCard + gap);
    rowY = 8;
    tabY = rowY + dyCard + 16;
    cyClient = cy;
}

/**
 * @brief The step between shown cards of a column, so it fits the window.
 * @param pile a column
 * @return pixels
 */
static int col_step(int pile)
{
    PILE *p = &g.p[pile];
    int down = 0, up = 0, i, room, step = upStep;
    for (i = 0; i < p->n; i++)
        if (p->c[i] & FACEUP)
            up++;
        else
            down++;
    if (up <= 1)
        return step;
    room = cyClient - 22 - tabY - dyCard - down * DOWNSTEP;
    if ((up - 1) * step > room)
        step = room / (up - 1);
    if (step < 7)
        step = 7;
    return step;
}

/**
 * @brief Where card @p index of a pile is (the slot for index == n).
 * @param pile pile
 * @param index card
 * @param r receives its rectangle
 */
void layout_card_rect(int pile, int index, RECT *r)
{
    int x, y = rowY, i;
    PILE *p = &g.p[pile];
    if (pile == P_STOCK)
        x = colX[0];
    else if (pile == P_WASTE) {
        int shown = opt.draw == 3 ? (p->n < 3 ? p->n : 3) : 1;
        int first = p->n - shown;
        x = colX[1];
        if (opt.draw == 3 && index >= first && index < p->n)
            x += (index - first) * WASTEFAN;
        else if (opt.draw == 3 && index >= p->n && p->n)
            x += (shown - 1) * WASTEFAN;
    } else if (pile < P_TABLE)
        x = colX[3 + pile - P_FOUND];
    else {
        int step = col_step(pile);
        x = colX[pile - P_TABLE];
        y = tabY;
        for (i = 0; i < index && i < p->n; i++)
            y += (p->c[i] & FACEUP) ? step : DOWNSTEP;
    }
    r->left = x;
    r->top = y;
    r->right = x + dxCard;
    r->bottom = y + dyCard;
}

/**
 * @brief The pile (and card) at a point.
 * @param x client x
 * @param y client y
 * @param index receives the card (the pile's count when on its empty
 *        place or below its cards)
 * @return the pile, -1 none
 */
int layout_pile_at(int x, int y, int *index)
{
    POINT pt;
    RECT r;
    int pile, i;
    pt.x = x;
    pt.y = y;
    for (pile = 0; pile < NPILES; pile++) {
        PILE *p = &g.p[pile];
        if (pile >= P_TABLE) {
            for (i = p->n - 1; i >= 0; i--) {
                layout_card_rect(pile, i, &r);
                if (PtInRect(&r, pt)) {
                    *index = i;
                    return pile;
                }
            }
            layout_card_rect(pile, 0, &r);
            if (p->n == 0 && PtInRect(&r, pt)) {
                *index = 0;
                return pile;
            }
            continue;
        }
        layout_card_rect(pile, p->n ? p->n - 1 : 0, &r);
        if (PtInRect(&r, pt)) {
            *index = p->n ? p->n - 1 : 0;
            if (pile == P_STOCK)
                *index = p->n;
            return pile;
        }
    }
    return -1;
}

/* ---- drawing ---- */

/**
 * @brief Draws one card at its place.
 * @param hdc where
 * @param pile its pile
 * @param i its index
 */
static void draw_card(HDC hdc, int pile, int i)
{
    RECT r;
    BYTE b = g.p[pile].c[i];
    int md = (b & FACEUP) ? MD_FACEUP : MD_FACEDOWN;
    int cd = (b & FACEUP) ? CARD(b) : FIRST_BACK + opt.back;
    if ((b & FACEUP) && pile == selPile && i >= selIndex)
        md = MD_HILITE;
    layout_card_rect(pile, i, &r);
    cdtDraw(hdc, r.left, r.top, cd, md, rgbTable);
}

/**
 * @brief Draws a pile.
 * @param hdc where
 * @param pile which
 * @param skipFrom its cards from this one on are not drawn (being
 *        dragged); -1 all of them
 */
void draw_pile(HDC hdc, int pile, int skipFrom)
{
    PILE *p = &g.p[pile];
    RECT r;
    int n = skipFrom >= 0 && skipFrom < p->n ? skipFrom : p->n, i, first;
    layout_card_rect(pile, 0, &r);
    if (n == 0) {
        if (pile == P_STOCK && g.p[P_WASTE].n)
            cdtDraw(hdc, r.left, r.top, 0, can_recycle() ? MD_DECKO : MD_DECKX, rgbTable);
        else
            cdtDraw(hdc, r.left, r.top, 0, MD_INVISGHOST, rgbTable);
        return;
    }
    if (pile < P_TABLE) {
        first = n - 1;
        if (pile == P_WASTE && opt.draw == 3)
            first = n >= 3 ? n - 3 : 0;
        if (pile == P_WASTE && n < p->n && first > 0 && opt.draw == 3)
            first = n - 1;
        for (i = first; i < n; i++)
            draw_card(hdc, pile, i);
        return;
    }
    for (i = 0; i < n; i++)
        draw_card(hdc, pile, i);
}

/**
 * @brief Draws a pile's cards from @p from on, with the first at x, y.
 * @param hdc where
 * @param pile which
 * @param from first card
 * @param x left
 * @param y top
 * @param hilite drawn selected
 */
void draw_cards_at(HDC hdc, int pile, int from, int x, int y, BOOL hilite)
{
    PILE *p = &g.p[pile];
    int i, step = pile >= P_TABLE ? col_step(pile) : 0;
    for (i = from; i < p->n; i++) {
        cdtDraw(hdc, x, y, CARD(p->c[i]), hilite ? MD_HILITE : MD_FACEUP, rgbTable);
        y += step;
    }
}

/**
 * @brief Draws the whole table.
 * @param hdc where (already the table's colour)
 * @param clip what needs drawing (NULL: all)
 * @param skipPile a pile whose cards from @p skipFrom on are left out
 * @param skipFrom see above
 */
void draw_table(HDC hdc, const RECT *clip, int skipPile, int skipFrom)
{
    int pile;
    (void)clip;
    for (pile = 0; pile < NPILES; pile++)
        draw_pile(hdc, pile, pile == skipPile ? skipFrom : -1);
}
