/**
 * @file proto.h
 * @brief w16 Terminal: files sent and received by XMODEM and Kermit. No
 * Windows calls: tests/termtest.c builds proto.c on the host too.
 */
#ifndef W16_TERMINAL_PROTO_H
#define W16_TERMINAL_PROTO_H

#include "emul.h"

#define PX_XMODEM   0x0D                /* as a settings file numbers them */
#define PX_KERMIT   0x0C

/* px_step's results */
#define PX_GOING    0
#define PX_DONE     1
#define PX_FAILED   2

/* why it failed */
#define PX_SILENCE  1                   /* the other side does not answer */
#define PX_ERRORS   2                   /* too many errors */
#define PX_REMOTE   3                   /* the other side has given up */
#define PX_FILE     4                   /* the file cannot be read or written */
#define PX_ORDER    5                   /* the other side is somewhere else */

typedef struct {
    int why;
    int retries;                        /* errors one after the other */
    unsigned long bytes;                /* of the file, so far */
    char text[96];                      /* what the other side says (Kermit's error) */
} PXSTATE;
extern PXSTATE px;

void px_begin(int protocol, int send, const char *name, int seven, unsigned long now);
int px_step(const TBYTE TFAR *s, int n, unsigned long now);
void px_cancel(void);

/* the rest of the program's: bytes to the line; the file. px_read: how many,
 * 0 at the end, -1 an error; px_write: 0 an error */
extern void px_send(const TBYTE *s, int n);
extern int px_read(TBYTE *s, int n);
extern int px_write(const TBYTE *s, int n);

#endif
