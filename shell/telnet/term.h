/**
 * @file term.h
 * @brief TELNET.EXE's terminal: a VT100 (with what programs expect of its
 * successors) or VT52, as a field of characters (ARCHITECTURE.md 15.23). It
 * knows nothing of windows or of the network.
 */
#ifndef W16_TERM_H
#define W16_TERM_H

/** a character on the screen; four bytes, so that none crosses a segment */
typedef struct { unsigned char ch, attr, fg, bg; } CELL;
#define A_REVERSE   1
#define A_BOLD      2
#define A_UNDER     4
#define A_BLINK     8
#define A_GRAPH     0x10                /* ch is one of the VT100's graphics, 60h-7Eh */
#define NOCOLOUR    0xFF                /* the window's */

#define MAXCOLS     255
#define SCREEN      25                  /* lines of the terminal itself; the others are what scrolled away */

/** the terminal */
typedef struct {
    CELL __huge *cells;
    int lines, cols;                    /* of the buffer */
    int height;                         /* the terminal's lines: the last ones */
    int first;                          /* where in cells line 0 is */
    int row, col;                       /* the cursor, in the terminal */
    int top, bottom;                    /* the scrolling region */
    CELL pen;                           /* how new characters look */
    unsigned char graph[2], shift;      /* character sets G0, G1, and which is used */
    unsigned char wrapped;              /* behind the last column: wrap with the next one */
    unsigned char vt52, origin, autowrap, insert, newline, appkeys, keypad, reverse, hidden;
    struct { int row, col; CELL pen; unsigned char graph[2], shift, origin; } saved;
    unsigned char state, mark, mark2;   /* in an escape sequence */
    int par[16], npar;
    unsigned char tabs[MAXCOLS];
    /* told to the window */
    int dirty0, dirty1;                 /* lines of the buffer that changed (dirty1 excluded) */
    int scrolled;                       /* so many lines went up since asked */
    int bell;
    void (*answer)(const char *s, int n);
} TERM;

/** @brief A cell. @param r line of the buffer */
#define CELLP(t, r, c) ((t)->cells + ((long)(((t)->first + (r)) % (t)->lines) * (t)->cols + (c)))

void term_reset(TERM *t);
void term_clear(TERM *t);
void term_put(TERM *t, const unsigned char __far *s, int n);
#endif
