/**
 * @file game.c
 * @brief w16 Minesweeper: the rules (ARCHITECTURE.md 15.37).
 */
#include "game.h"

/* cells without mines around them whose neighbours are still to be opened:
 * each cell is put here once at most, so there is always room */
static unsigned todo[MG_MAXW * MG_MAXH];

/** @brief The most mines a board may have. */
int mg_most(int w, int h)
{
    int n = (w - 1) * (h - 1);
    return n < MG_MAXMINES ? n : MG_MAXMINES;
}

/** @brief A number from 0 to n - 1. */
static int chance(unsigned long *seed, int n)
{
    *seed = (*seed * 1103515245UL + 12345UL) & 0xFFFFFFFFUL;
    return (int)((unsigned)(*seed >> 16 & 0x7FFF) % (unsigned)n);
}

/** @brief A new game, its mines laid. @param seed the random numbers' state */
void mg_new(MGAME *g, int w, int h, int mines, unsigned long *seed)
{
    int x, y, n;
    for (y = 0; y < MG_MAXH + 2; y++)
        for (x = 0; x < MG_MAXW + 2; x++)
            g->c[y][x] = MG_BLANK;
    if (mines > mg_most(w, h))
        mines = mg_most(w, h);
    g->w = w;
    g->h = h;
    g->mines = mines;
    g->opened = g->flags = 0;
    g->state = MG_PLAYING;
    for (n = mines; n; ) {
        x = chance(seed, w) + 1;
        y = chance(seed, h) + 1;
        if (!(g->c[y][x] & MG_MINE)) {
            g->c[y][x] |= MG_MINE;
            n--;
        }
    }
}

/** @brief Is there a cell at x, y? */
int mg_inside(const MGAME *g, int x, int y)
{
    return x >= 1 && x <= g->w && y >= 1 && y <= g->h;
}

/** @brief How many of the cells around x, y are mines, or carry a flag. */
static int around(const MGAME *g, int x, int y, int flags)
{
    int i, j, n = 0;
    for (j = y - 1; j <= y + 1; j++)
        for (i = x - 1; i <= x + 1; i++)
            if (i != x || j != y)
                n += flags ? !(g->c[j][i] & MG_OPEN) && (g->c[j][i] & MG_LOW) == MG_FLAG
                           : (g->c[j][i] & MG_MINE) != 0;
    return n;
}

static unsigned ntodo;

/** @brief Opens one cell that is covered, not flagged and no mine; noted in
 * todo when there is no mine around it. */
static void uncover(MGAME *g, int x, int y)
{
    unsigned char *c = &g->c[y][x];
    if (!mg_inside(g, x, y) || (*c & (MG_OPEN | MG_MINE)) || (*c & MG_LOW) == MG_FLAG)
        return;
    *c = (unsigned char)(MG_OPEN | around(g, x, y, 0));
    g->opened++;
    if (*c == MG_OPEN)
        todo[ntodo++] = (unsigned)(y << 8 | x);
}

/** @brief Opens a cell that is no mine, and when none is around it those
 * around it, and so on. Flags stop it, question marks do not. */
static void spread(MGAME *g, int x, int y)
{
    unsigned k;
    int i, j;
    ntodo = 0;
    uncover(g, x, y);
    for (k = 0; k < ntodo; k++) {
        x = todo[k] & 0xFF;
        y = todo[k] >> 8;
        for (j = y - 1; j <= y + 1; j++)
            for (i = x - 1; i <= x + 1; i++)
                uncover(g, i, j);
    }
}

/** @brief Won, when every cell without a mine is open. */
static void check(MGAME *g)
{
    if (g->state == MG_PLAYING && g->opened == g->w * g->h - g->mines)
        g->state = MG_WON;
}

/**
 * @brief Opens one cell. The first one of a game is never a mine: that goes
 * to the first place, from the top left, that has none.
 * @return 1, 0 when it cannot be opened (open, flagged, no game)
 */
int mg_open(MGAME *g, int x, int y)
{
    int i, j;
    unsigned char *c = &g->c[y][x];
    if (g->state != MG_PLAYING || !mg_inside(g, x, y) || (*c & MG_OPEN) || (*c & MG_LOW) == MG_FLAG)
        return 0;
    if (*c & MG_MINE) {
        if (g->opened) {
            *c |= MG_BLOWN;
            g->state = MG_LOST;
            return 1;
        }
        for (j = 1, i = 1; g->c[j][i] & MG_MINE; )
            if (++i > g->w)
                i = 1, j++;
        *c &= (unsigned char)~MG_MINE;
        g->c[j][i] |= MG_MINE;
    }
    spread(g, x, y);
    check(g);
    return 1;
}

/** @brief Is x, y open with as many flags around it as mines? */
int mg_can_chord(const MGAME *g, int x, int y)
{
    return g->state == MG_PLAYING && mg_inside(g, x, y) && (g->c[y][x] & MG_OPEN)
        && (g->c[y][x] & MG_LOW) == around(g, x, y, 1);
}

/** @brief Opens all around an open cell but the flagged ones; each mine
 * among them goes off. @return 1, 0 when it is not allowed there */
int mg_chord(MGAME *g, int x, int y)
{
    int i, j;
    if (!mg_can_chord(g, x, y))
        return 0;
    for (j = y - 1; j <= y + 1; j++)
        for (i = x - 1; i <= x + 1; i++) {
            unsigned char *c = &g->c[j][i];
            if (!mg_inside(g, i, j) || (*c & MG_OPEN) || (*c & MG_LOW) == MG_FLAG)
                continue;
            if (*c & MG_MINE) {
                *c |= MG_BLOWN;
                g->state = MG_LOST;
            } else
                spread(g, i, j);
        }
    check(g);
    return 1;
}

/** @brief The next mark on a covered cell: none, flag, question mark (when
 * query says so), none. @return 1, 0 when it cannot be marked */
int mg_mark(MGAME *g, int x, int y, int query)
{
    unsigned char *c = &g->c[y][x];
    int m;
    if (g->state != MG_PLAYING || !mg_inside(g, x, y) || (*c & MG_OPEN))
        return 0;
    m = *c & MG_LOW;
    if (m == MG_FLAG)
        g->flags--;
    m = m == MG_BLANK ? MG_FLAG : m == MG_FLAG && query ? MG_QUERY : MG_BLANK;
    if (m == MG_FLAG)
        g->flags++;
    *c = (unsigned char)(*c & ~MG_LOW | m);
    return 1;
}
