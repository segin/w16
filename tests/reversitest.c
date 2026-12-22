/**
 * @file reversitest.c
 * @brief w16 Reversi's rules and computer player on the host (cc
 * tests/reversitest.c shell/reversi/game.c; make reversitest):
 * - the positions after 1 to 8 moves counted against the published numbers
 * - games with passes, undone move by move back to the start
 * - each level against the one below it, both colours, several seeds
 * - a move given up and one cut short by poll
 */
#include <stdio.h>
#include <string.h>
#include "../shell/reversi/game.h"

static int bad;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    bad += !ok;
}

/** @brief The move sequences of a length (a pass counts as one). */
static long paths(RVB *b, int side, int depth, int passed)
{
    RVB f[RV_MAXFLIP];
    long n = 0;
    int q, i, k, any = 0;
    if (!depth)
        return 1;
    for (q = 11; q <= 88; q++) {
        if (!(k = rv_flips(b, q, side, f)))
            continue;
        any = 1;
        b[q] = (RVB)side;
        for (i = 0; i < k; i++) b[f[i]] = (RVB)side;
        n += paths(b, RV_OTHER(side), depth - 1, 0);
        b[q] = RV_NONE;
        for (i = 0; i < k; i++) b[f[i]] = (RVB)RV_OTHER(side);
    }
    if (any)
        return n;
    return passed ? 1 : paths(b, RV_OTHER(side), depth - 1, 1);
}

static int polled;
static int poll_stop(void) { return ++polled >= 3 ? 1 : 0; }
static int poll_time(void) { return ++polled >= 200 ? 2 : 0; }

/** @brief A game between two levels. @return Black's pieces less White's */
static int game(int black, int white, unsigned long seed, int *passes)
{
    static RVGAME g, s;
    int q, n = 0;
    rv_new(&g);
    s = g;
    while (g.side) {
        q = rv_think(&g, g.side == RV_BLACK ? black : white, &seed, 0);
        if (!q || !rv_play(&g, q)) { check(0, "a legal move from the computer"); return 0; }
        n += g.passed != RV_NONE;
    }
    *passes += n;
    q = rv_count(g.b, RV_BLACK) - rv_count(g.b, RV_WHITE);
    while (rv_undo(&g)) ;
    if (memcmp(g.b, s.b, sizeof g.b) || g.side != RV_BLACK) check(0, "undone to the start");
    return q;
}

int main(void)
{
    static const long want[9] = { 1, 4, 12, 56, 244, 1396, 8200, 55092, 390216 };
    static RVGAME g;
    char t[80];
    unsigned long seed = 1;
    int d, l, i, passes = 0;
    rv_new(&g);
    for (d = 1; d <= 8; d++) {
        long n = paths(g.b, RV_BLACK, d, 0);
        sprintf(t, "%d moves: %ld positions", d, n);
        check(n == want[d], t);
    }
    for (l = 1; l < 3; l++) {
        int won = 0, lost = 0;
        for (i = 0; i < 40; i++) {
            int v = i & 1 ? game(l, l - 1, i, &passes) : -game(l - 1, l, i, &passes);
            won += v > 0;
            lost += v < 0;
        }
        sprintf(t, "level %d against %d: won %d, lost %d of 40", l + 1, l, won, lost);
        check(won >= 2 * lost, t);
    }
    check(passes > 0, "some of the games had a pass");
    rv_play(&g, 34);
    check(rv_think(&g, 3, &seed, poll_stop) == 0, "given up when asked to");
    polled = 0;
    i = rv_think(&g, 3, &seed, poll_time);
    check(i && rv_flips(g.b, i, g.side, 0), "a move when time is up");
    return bad != 0;
}
