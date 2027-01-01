/**
 * @file emul.h
 * @brief w16 Terminal: the screen and the terminals it can be (a plain
 * one, DEC's VT-100 and VT-52). No Windows calls: tests/termtest.c builds
 * emul.c on the host too.
 */
#ifndef W16_TERMINAL_EMUL_H
#define W16_TERMINAL_EMUL_H

#ifdef TERM_HOST
#define TFAR
#else
#define TFAR __far
#endif
typedef unsigned char TBYTE;

#define EM_ROWS     24                  /* the terminal's own screen */
#define EM_MAXCOLS  132
#define EM_MINLINES 25
#define EM_MAXLINES 399

/* the kinds, as a settings file numbers them */
#define EM_TTY      0x0B
#define EM_VT52     0x0D
#define EM_VT100    0x0E

/* a character's attributes */
#define EA_BOLD     0x01
#define EA_UNDER    0x02
#define EA_BLINK    0x04
#define EA_REVERSE  0x08
#define EA_GRAPHIC  0x10                /* DEC's line drawing set */

/* a line's size */
#define EL_NORMAL   0
#define EL_WIDE     1                   /* characters twice as wide */
#define EL_TOP      2                   /* and the upper, the lower half of them twice as high */
#define EL_BOTTOM   3

/** @brief What the rest of the program sees and sets. Lines are counted from
 * the oldest one kept; the terminal's screen is the last EM_ROWS. */
typedef struct {
    int kind;                           /* EM_TTY ... */
    int cols, lines;                    /* the width; how many lines are kept at most */
    int used;                           /* how many there are, EM_ROWS at least */
    int row, col;                       /* the cursor, on the screen */
    /* settings */
    int wrap, crlf, national;           /* long lines go on below; CR gives a new line; ISO 646 set */
    /* what the other side has chosen */
    int app_cursor, app_keypad;         /* keys send other sequences */
    int newline;                        /* LF begins a line, Enter sends both */
    int reverse;                        /* the whole screen */
    int hidden;                         /* no cursor */
    int want_cols;                      /* 80 or 132 asked for: em_put has stopped there */
    int bells;                          /* to ring */
    /* since em_clean() */
    int scrolled;                       /* whole lines the screen's contents went up */
    int lost;                           /* the oldest lines given up */
    int all;                            /* everything is another */
} EMUL;

extern EMUL em;

unsigned long em_need(int cols, int lines);
void em_setup(TBYTE TFAR *chars, TBYTE TFAR *attrs, int cols, int lines);
void em_resize(TBYTE TFAR *chars, TBYTE TFAR *attrs, int cols, int lines);
void em_kind(int kind);
void em_reset(void);
void em_clear(void);
int em_put(const TBYTE TFAR *s, int n);
const TBYTE TFAR *em_chars(int line);
const TBYTE TFAR *em_attrs(int line);
int em_size(int line);
int em_dirty(int line);
void em_clean(void);

/** @brief The terminal answers the other side. */
extern void em_reply(const char *s, int n);

int em_national_in(int set, int c);
int em_national_out(int set, int c);

#endif
