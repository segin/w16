/*
 * tk86.h - what TK86 (tests/apps/tk86.c) and its helper task TK86A
 * (tk86a.c) share: TK86 passes the address of this record on TK86A's
 * command line (DS and offset in hex).
 */
typedef struct tk86sh {
    WORD task;          /* TK86A's hTask */
    WORD dta;           /* "D": its DTA is in a block of its own */
    WORD done;          /* it got as far as its end */
} tk86sh;
