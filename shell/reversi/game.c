/**
 * @file game.c
 * @brief w16 Reversi: the rules and the computer player (ARCHITECTURE.md
 * 15.17), w16's own.
 *
 * The computer looks ahead with an alpha-beta search over a board of bytes.
 * A position is judged by its squares (corners high, the squares beside an
 * empty corner low), by how many moves each side has and by the empty
 * squares around each side's pieces; a finished game by its count. The
 * levels differ in how far they look and how much they leave to chance.
 */
#include "game.h"

static const int dirs[8] = { -11, -10, -9, -1, 1, 9, 10, 11 };

/* what a square is worth; the squares beside a corner only while it is empty */
static const signed char worth[RV_CELLS] = {
    0,   0,   0,  0,  0,  0,  0,   0,   0, 0,
    0, 100, -20, 12,  6,  6, 12, -20, 100, 0,
    0, -20, -45, -4, -3, -3, -4, -45, -20, 0,
    0,  12,  -4,  3,  1,  1,  3,  -4,  12, 0,
    0,   6,  -3,  1,  1,  1,  1,  -3,   6, 0,
    0,   6,  -3,  1,  1,  1,  1,  -3,   6, 0,
    0,  12,  -4,  3,  1,  1,  3,  -4,  12, 0,
    0, -20, -45, -4, -3, -3, -4, -45, -20, 0,
    0, 100, -20, 12,  6,  6, 12, -20, 100, 0,
    0,   0,   0,  0,  0,  0,  0,   0,   0, 0
};

/* the squares in the order they are tried: likely good ones first, which
 * lets the search leave out more */
static const RVB order[60] = {
    11, 18, 81, 88,
    13, 16, 31, 38, 61, 68, 83, 86,
    14, 15, 41, 48, 51, 58, 84, 85,
    33, 36, 63, 66, 34, 35, 43, 46, 53, 56, 64, 65,
    23, 26, 32, 37, 62, 67, 73, 76, 24, 25, 42, 47, 52, 57, 74, 75,
    12, 17, 21, 28, 71, 78, 82, 87,
    22, 27, 72, 77
};

/** @brief How far a level looks: plies, the empty squares from which it
 * plays the game out, the chance in its choice (points). */
static const struct { RVB plies, solve, chance; } levels[RV_LEVELS] = {
    { 1, 0, 40 }, { 2, 4, 6 }, { 4, 8, 2 }, { 12, 12, 0 }
};

#define INF     20000
#define WON     10000                   /* a finished game: this and the count */

static RVB sb[RV_CELLS];                /* the search's board */
static RVPOLL spoll;
static int stopped, polls;

/**
 * @brief The pieces a move would turn.
 * @param b the board
 * @param sq where
 * @param side who
 * @param flip gets their squares, or NULL to ask only whether there are any
 * @return how many (1 at the first when flip is NULL); 0: not a move
 */
int rv_flips(const RVB *b, int sq, int side, RVB *flip)
{
    int d, n = 0, other = RV_OTHER(side);
    if (b[sq] != RV_NONE)
        return 0;
    for (d = 0; d < 8; d++) {
        int step = dirs[d], q = sq + step;
        if (b[q] != other)
            continue;
        do
            q += step;
        while (b[q] == other);
        if (b[q] != side)
            continue;
        if (!flip)
            return 1;
        for (q -= step; q != sq; q -= step)
            flip[n++] = (RVB)q;
    }
    return n;
}

/** @brief Has a side any move? */
int rv_can_move(const RVB *b, int side)
{
    int i;
    for (i = 0; i < 60; i++)
        if (rv_flips(b, order[i], side, 0))
            return 1;
    return 0;
}

/** @brief A side's pieces. */
int rv_count(const RVB *b, int side)
{
    int q, n = 0;
    for (q = 11; q <= 88; q++)
        n += b[q] == side;
    return n;
}

/** @brief The start of a game: Black moves first. */
void rv_new(RVGAME *g)
{
    int q;
    for (q = 0; q < RV_CELLS; q++)
        g->b[q] = (RVB)(RV_ROW(q) < 1 || RV_ROW(q) > 8 || RV_COL(q) < 1 || RV_COL(q) > 8
                        ? RV_EDGE : RV_NONE);
    g->b[44] = g->b[55] = RV_WHITE;
    g->b[45] = g->b[54] = RV_BLACK;
    g->side = RV_BLACK;
    g->passed = RV_NONE;
    g->n = 0;
}

/**
 * @brief Plays a move for the side whose turn it is, and finds whose turn
 * comes next: the other side's, or, when that has no move, the same one's
 * again (passed says so), or nobody's.
 * @return the pieces turned; 0: not a move, nothing changed
 */
int rv_play(RVGAME *g, int sq)
{
    RVMOVE *m = &g->m[g->n];
    int i, side = g->side, n;
    if (side == RV_NONE || g->n >= 60 || !(n = rv_flips(g->b, sq, side, m->flip)))
        return 0;
    m->sq = (RVB)sq;
    m->side = (RVB)side;
    m->n = (RVB)n;
    g->b[sq] = (RVB)side;
    for (i = 0; i < n; i++)
        g->b[m->flip[i]] = (RVB)side;
    g->n++;
    g->passed = RV_NONE;
    if (rv_can_move(g->b, RV_OTHER(side)))
        g->side = RV_OTHER(side);
    else if (rv_can_move(g->b, side))
        g->passed = RV_OTHER(side);
    else
        g->side = RV_NONE;
    return n;
}

/** @brief Takes the last move back. @return its side, RV_NONE at the start */
int rv_undo(RVGAME *g)
{
    RVMOVE *m;
    int i;
    if (!g->n)
        return RV_NONE;
    m = &g->m[--g->n];
    g->b[m->sq] = RV_NONE;
    for (i = 0; i < m->n; i++)
        g->b[m->flip[i]] = (RVB)RV_OTHER(m->side);
    g->side = m->side;
    g->passed = RV_NONE;
    return m->side;
}

/* ---- the computer ---- */

/** @brief The search's position, judged for side. */
static int judge(int side)
{
    int i, d, v = 0, moves = 0, open = 0, other = RV_OTHER(side);
    for (i = 0; i < 60; i++) {
        int q = order[i], w;
        if (sb[q] != RV_NONE) {
            w = worth[q];
            if (w <= -20) {             /* beside a corner: taken, no harm */
                int r = RV_ROW(q) < 5 ? 1 : 8, c = RV_COL(q) < 5 ? 1 : 8;
                if (sb[RV_SQ(r, c)] != RV_NONE)
                    w = 4;
            }
            v += sb[q] == side ? w : -w;
            continue;
        }
        moves += rv_flips(sb, q, side, 0) - rv_flips(sb, q, other, 0);
        for (d = 0; d < 8; d++) {       /* an empty square beside a piece */
            int p = sb[q + dirs[d]];
            if (p == side)
                open++;
            else if (p == other)
                open--;
        }
    }
    return v + 5 * moves - open;
}

/** @brief A finished game's worth for side. */
static int final(int side)
{
    int n = rv_count(sb, side) - rv_count(sb, RV_OTHER(side));
    return n > 0 ? WON + n : n < 0 ? -WON + n : 0;
}

/**
 * @brief Alpha-beta over the search's board.
 * @param side to move
 * @param plies to look on
 * @param lo what side has already
 * @param hi what the other side will not let it exceed
 * @param passed the other side had no move
 * @return the position's worth for side (of no use once stopped is set)
 */
static int search(int side, int plies, int lo, int hi, int passed)
{
    RVB flip[RV_MAXFLIP];
    int i, k, n, v, any = 0, other = RV_OTHER(side);
    if (++polls >= 48) {
        polls = 0;
        if (spoll && (k = spoll()) != 0)
            stopped = k;
    }
    if (stopped)
        return 0;
    if (plies <= 0)
        return judge(side);
    for (i = 0; i < 60; i++) {
        int q = order[i];
        if (sb[q] != RV_NONE || !(n = rv_flips(sb, q, side, flip)))
            continue;
        any = 1;
        sb[q] = (RVB)side;
        for (k = 0; k < n; k++)
            sb[flip[k]] = (RVB)side;
        v = -search(other, plies - 1, -hi, -lo, 0);
        sb[q] = RV_NONE;
        for (k = 0; k < n; k++)
            sb[flip[k]] = (RVB)other;
        if (stopped)
            return 0;
        if (v > lo && (lo = v) >= hi)
            return lo;
    }
    if (any)
        return lo;
    return passed ? final(side) : -search(other, plies, -hi, -lo, 1);
}

/** @brief A number from 0 to n - 1. */
static int chance(unsigned long *seed, int n)
{
    *seed = *seed * 1103515245UL + 12345UL;
    return (int)((unsigned)(*seed >> 16) % (unsigned)n);
}

/**
 * @brief The computer's move.
 * @param g the game; its side to move plays
 * @param level 0 to RV_LEVELS - 1
 * @param seed the random numbers' state
 * @param poll see RVPOLL; NULL for none
 * @return the square; 0 when there is no move or poll gave it up
 */
int rv_think(const RVGAME *g, int level, unsigned long *seed, RVPOLL poll)
{
    int mv[34], nmv = 0, i, k, n, empty = 0, plies, last, best = 0;
    int side = g->side, luck = levels[level].chance;
    if (side == RV_NONE)
        return 0;
    for (i = 0; i < RV_CELLS; i++) {
        sb[i] = g->b[i];
        empty += sb[i] == RV_NONE;
    }
    for (i = 0; i < 60; i++)
        if (rv_flips(sb, order[i], side, 0) && nmv < 34)
            mv[nmv++] = order[i];
    if (nmv <= 1)
        return nmv ? mv[0] : 0;
    spoll = poll;
    stopped = polls = 0;
    last = levels[level].plies;
    if (empty <= levels[level].solve) { /* to the end: no chance in it */
        last = empty;
        luck = 0;
    } else if (last > empty)
        last = empty;
    /* deeper and deeper (each depth's best is tried first in the next), so
     * that there is a move whenever time is up; without a clock at once */
    for (plies = luck || !poll ? last : 1; plies <= last; plies++) {
        int top = -INF, at = 0;
        for (i = 0; i < nmv; i++) {
            RVB flip[RV_MAXFLIP];
            int v, q = mv[i], lo = top == -INF ? -INF : top - luck;
            n = rv_flips(sb, q, side, flip);
            sb[q] = (RVB)side;
            for (k = 0; k < n; k++)
                sb[flip[k]] = (RVB)side;
            v = -search(RV_OTHER(side), plies - 1, -INF, -lo, 0);
            sb[q] = RV_NONE;
            for (k = 0; k < n; k++)
                sb[flip[k]] = (RVB)RV_OTHER(side);
            if (stopped)
                break;
            if (luck)
                v += chance(seed, luck);
            if (v > top) {
                top = v;
                at = i;
            }
        }
        if (stopped == 1)
            return 0;
        if (stopped && best)
            break;                      /* the last whole depth's */
        best = mv[at];
        for (; at > 0; at--)
            mv[at] = mv[at - 1];
        mv[0] = best;
        if (stopped)
            break;
    }
    return best;
}
