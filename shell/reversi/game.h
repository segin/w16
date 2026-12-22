/**
 * @file game.h
 * @brief w16 Reversi: the rules and the computer player. No Windows calls:
 * tests/reversitest.c builds game.c on the host too.
 */
#ifndef W16_REVERSI_GAME_H
#define W16_REVERSI_GAME_H

typedef unsigned char RVB;

/* a square's contents; a side */
#define RV_NONE     0
#define RV_BLACK    1
#define RV_WHITE    2
#define RV_EDGE     3                   /* round the board */
#define RV_OTHER(s) (3 - (s))

/* squares: 10 * row + column, both 1..8, in a 10 x 10 board */
#define RV_SQ(r, c) (10 * (r) + (c))
#define RV_ROW(q)   ((q) / 10)
#define RV_COL(q)   ((q) % 10)
#define RV_CELLS    100
#define RV_MAXFLIP  18                  /* the most one move can turn */
#define RV_LEVELS   4

/** @brief A move played, enough to take it back. */
typedef struct {
    RVB sq, side, n;
    RVB flip[RV_MAXFLIP];
} RVMOVE;

/** @brief A game. */
typedef struct {
    RVB b[RV_CELLS];
    int side;                           /* to move; RV_NONE when it is over */
    int passed;                         /* the side that had no move just now, or RV_NONE */
    int n;                              /* moves played */
    RVMOVE m[60];
} RVGAME;

void rv_new(RVGAME *g);
int rv_flips(const RVB *b, int sq, int side, RVB *flip);
int rv_can_move(const RVB *b, int side);
int rv_play(RVGAME *g, int sq);
int rv_undo(RVGAME *g);
int rv_count(const RVB *b, int side);

/** @brief Asked now and then while the computer thinks: 0 go on, 1 give the
 * move up, 2 time is up (the best move found so far is played). */
typedef int (*RVPOLL)(void);
int rv_think(const RVGAME *g, int level, unsigned long *seed, RVPOLL poll);

#endif
