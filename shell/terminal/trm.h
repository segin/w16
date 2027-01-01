/**
 * @file trm.h
 * @brief w16 Terminal: the settings, kept as a settings file (.TRM) has
 * them, Windows 3.1's 4096 bytes. No Windows calls.
 */
#ifndef W16_TERMINAL_TRM_H
#define W16_TERMINAL_TRM_H

#include "emul.h"

#define TRM_SIZE    4096
#define TRM_OLDSIZE 198                 /* Windows/386's */

/* where what is; bytes, if nothing else is said */
#define T_COMM      0x080               /* bit 0: parity checked; 1: carrier detect */
#define T_CHOSEN    0x082               /* FFh once Communications was used */
#define T_CONNECT   0x083               /* 0: no port */
#define T_PORT      0x085               /* 1 to 4 */
#define T_BAUD      0x08C               /* word */
#define T_DATABITS  0x08E               /* 16h to 19h: 5 to 8 */
#define T_PARITY    0x08F               /* 29h none, odd, even, mark, space */
#define T_STOPBITS  0x090               /* 1Fh one, 1.5, 2 */
#define T_FLOW      0x091               /* 33h Xon/Xoff, hardware, none */
#define T_TERM      0x101               /* bit 6: IBM to ANSI; 7: function keys shown */
#define T_EMUL      0x102               /* EM_* */
#define T_WRAP      0x130
#define T_ECHO      0x131
#define T_SOUND     0x132
#define T_CRIN      0x133
#define T_CROUT     0x134
#define T_COLUMNS   0x135               /* 1Fh 80, 20h 132 */
#define T_CURSOR    0x136               /* 29h block, 2Ah underline */
#define T_BLINK     0x137
#define T_FONT      0x138               /* 32 */
#define T_FONTSIZE  0x158               /* word */
#define T_COUNTRY   0x15A               /* word: ISO 646 set, 0 to 10 */
#define T_BUFFER    0x15C               /* word: lines */
#define T_NOSCROLL  0x15E               /* scroll bars hidden */
#define T_WINKEYS   0x15F               /* function, arrow and Ctrl keys are Windows' */
#define T_BINARY    0x182               /* PX_* */
#define T_TEXTFLOW  0x202               /* 0Bh standard, a character, a line at a time */
#define T_CHARMODE  0x203               /* 15h delay, 16h wait for its echo */
#define T_CHARDELAY 0x204               /* tenths of a second */
#define T_LINEMODE  0x205               /* 1Fh delay, 20h wait for a text */
#define T_LINEDELAY 0x206
#define T_PROMPT    0x207               /* 24 */
#define T_WORDWRAP  0x21F
#define T_WRAPCOL   0x220
#define T_PHONE     0x282               /* 32; the rest at T_PHONE2 */
#define T_TIMEOUT   0x2A2               /* seconds */
#define T_REDIAL    0x2A3
#define T_SIGNAL    0x2A4
#define T_MODEMKIND 0x302               /* 29h Hayes, MultiTech, TrailBlazer, none */
#define T_MODEM     0x303               /* ten texts of 32, M_* */
#define T_PHONE2    0x560               /* 32 */
#define T_NOKEYS    0x580               /* 2 as long as no function key has a text */
#define T_TITLES    0x596               /* 4 levels of 8 keys: 20 */
#define T_COMMANDS  0x816               /* 44 */

#define M_DIAL      0                   /* before the number, behind it */
#define M_HANGUP    2
#define M_BINTX     4
#define M_BINRX     6
#define M_ANSWER    8
#define M_ORIGINATE 9
#define M_COUNT     10

#define TITLE_LEN   20
#define COMMAND_LEN 44
#define PHONE_LEN   62

unsigned trm_word(const TBYTE *t, int at);
void trm_put(TBYTE *t, int at, unsigned v);
void trm_text(TBYTE *t, int at, const char *s, int size);
void trm_default(TBYTE *t, int country, int port);
void trm_old(TBYTE *t, const TBYTE *o, int country);
void trm_mend(TBYTE *t);
char *trm_phone(const TBYTE *t, char *s);
void trm_set_phone(TBYTE *t, const char *s);
void trm_set_key(TBYTE *t, int level, int key, const char *title, const char *command);
void trm_modem(TBYTE *t, int kind);

#endif
