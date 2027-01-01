/**
 * @file game.h
 * @brief w16 Minesweeper: the rules. No Windows calls: tests/minetest.c
 * builds game.c on the host too.
 */
#ifndef W16_WINMINE_GAME_H
#define W16_WINMINE_GAME_H

#define MG_MAXW     30
#define MG_MAXH     24
#define MG_MINW     8
#define MG_MINH     8
#define MG_MINMINES 10
#define MG_MAXMINES 999

/* a cell: MG_MINE and MG_OPEN, MG_BLOWN for a mine that went off; in the low
 * bits an open cell's count of mines around it, a covered one's mark */
#define MG_MINE     0x80
#define MG_OPEN     0x40
#define MG_BLOWN    0x20
#define MG_LOW      0x0F
#define MG_BLANK    0
#define MG_FLAG     1
#define MG_QUERY    2

/* how the game stands */
#define MG_PLAYING  0
#define MG_WON      1
#define MG_LOST     2

/** @brief A game. Cells are [row][column], both from 1; a row and column of
 * nothing lie around them. */
typedef struct {
    unsigned char c[MG_MAXH + 2][MG_MAXW + 2];
    int w, h, mines;
    int opened;
    int flags;
    int state;                          /* MG_PLAYING ... */
} MGAME;

int mg_most(int w, int h);
void mg_new(MGAME *g, int w, int h, int mines, unsigned long *seed);
int mg_inside(const MGAME *g, int x, int y);
int mg_open(MGAME *g, int x, int y);
int mg_can_chord(const MGAME *g, int x, int y);
int mg_chord(MGAME *g, int x, int y);
int mg_mark(MGAME *g, int x, int y, int query);

#endif
