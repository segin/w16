/**
 * @file trm.c
 * @brief w16 Terminal: settings files (ARCHITECTURE.md 15.38).
 */
#include "trm.h"

unsigned trm_word(const TBYTE *t, int at)
{
    return t[at] | (unsigned)t[at + 1] << 8;
}

void trm_put(TBYTE *t, int at, unsigned v)
{
    t[at] = (TBYTE)v;
    t[at + 1] = (TBYTE)(v >> 8);
}

/** @brief A text in its field of size bytes, zeros behind it. */
void trm_text(TBYTE *t, int at, const char *s, int size)
{
    for (; size > 1 && *s; size--)
        t[at++] = (TBYTE)*s++;
    while (size-- > 0)
        t[at++] = 0;
}

/** @brief The usual commands of a modem. @param kind T_MODEMKIND's; 2Ch none */
void trm_modem(TBYTE *t, int kind)
{
    static const char *const usual[M_COUNT] = { "ATDT", "", "+++", "ATH", "", "", "", "", "ATQ1E0S0=1", "ATQ0V1E1S0=0" };
    int i;
    t[T_MODEMKIND] = (TBYTE)kind;
    for (i = 0; i < M_COUNT; i++)
        trm_text(t, T_MODEM + 32 * i, kind == 0x2C ? "" : usual[i], 32);
}

/** @brief The ISO 646 set a country uses. @param country its telephone code */
static int set_of(int country)
{
    static const struct { int country, set; } sets[] = { { 44, 1 }, { 45, 2 }, { 47, 2 }, { 358, 3 }, { 33, 4 },
        { 2, 5 }, { 49, 6 }, { 39, 7 }, { 34, 8 }, { 46, 9 }, { 41, 10 }, { 0, 0 } };
    int i;
    for (i = 0; sets[i].country; i++)
        if (sets[i].country == country)
            return sets[i].set;
    return 0;
}

/** @brief A new file's settings. @param port 1 to 4, 0 none */
void trm_default(TBYTE *t, int country, int port)
{
    int i;
    for (i = 0; i < TRM_SIZE; i++)
        t[i] = 0;
    trm_text(t, 0, "DCS 3.30", 16);
    t[0x3F] = 0x1A;
    trm_put(t, 0x40, TRM_SIZE);
    t[T_CHOSEN] = 1;
    t[T_CONNECT] = (TBYTE)(port != 0);
    t[T_PORT] = (TBYTE)(port ? port : 1);
    trm_put(t, T_BAUD, 1200);
    t[T_DATABITS] = 0x19;
    t[T_PARITY] = 0x29;
    t[T_STOPBITS] = 0x1F;
    t[T_FLOW] = 0x33;
    t[T_EMUL] = EM_VT100;
    trm_text(t, 0x104, "Terminal^M", 44);
    t[T_WRAP] = t[T_SOUND] = 1;
    t[T_COLUMNS] = 0x1F;
    t[T_CURSOR] = 0x29;
    t[T_BLINK] = 1;
    trm_text(t, T_FONT, "Fixedsys", 32);
    trm_put(t, T_FONTSIZE, 8);
    trm_put(t, T_COUNTRY, set_of(country));
    trm_put(t, T_BUFFER, 100);
    t[T_WINKEYS] = 1;
    t[T_BINARY] = 0x0D;
    trm_put(t, 0x183, 2000);
    trm_put(t, 0x185, 2000);
    t[0x187] = 20;
    t[T_TEXTFLOW] = 0x0B;
    t[T_CHARMODE] = 0x15;
    t[T_CHARDELAY] = 1;
    t[T_LINEMODE] = 0x1F;
    t[T_LINEDELAY] = 1;
    trm_text(t, T_PROMPT, "^M", 24);
    t[T_WRAPCOL] = 79;
    t[T_TIMEOUT] = 30;
    trm_modem(t, 0x29);
    t[T_NOKEYS] = 2;
}

static void range(TBYTE *t, int at, int lo, int hi, int def)
{
    if (t[at] < lo || t[at] > hi)
        t[at] = (TBYTE)def;
}

/** @brief Whatever a file holds, every setting is one there is, and every
 * text ends. */
void trm_mend(TBYTE *t)
{
    static const unsigned bauds[] = { 110, 300, 600, 1200, 2400, 4800, 9600, 19200 };
    static const int yes[] = { T_WRAP, T_ECHO, T_SOUND, T_CRIN, T_CROUT, T_BLINK, T_NOSCROLL, T_WINKEYS, T_WORDWRAP,
        T_REDIAL, T_SIGNAL, T_CONNECT };
    unsigned i, v = trm_word(t, T_BAUD);
    for (i = 0; i < 8 && bauds[i] != v; i++)
        ;
    if (i == 8)
        trm_put(t, T_BAUD, 1200);
    for (i = 0; i < sizeof yes / sizeof *yes; i++)
        t[yes[i]] = t[yes[i]] != 0;
    range(t, T_PORT, 1, 4, 1);
    range(t, T_DATABITS, 0x16, 0x19, 0x19);
    range(t, T_PARITY, 0x29, 0x2D, 0x29);
    range(t, T_STOPBITS, 0x1F, 0x21, 0x1F);
    range(t, T_FLOW, 0x33, 0x35, 0x33);
    range(t, T_EMUL, 0x0B, 0x0E, EM_VT100);
    if (t[T_EMUL] == 0x0C)
        t[T_EMUL] = EM_VT100;
    range(t, T_COLUMNS, 0x1F, 0x20, 0x1F);
    range(t, T_CURSOR, 0x29, 0x2A, 0x29);
    range(t, T_BINARY, 0x0C, 0x0D, 0x0D);
    range(t, T_TEXTFLOW, 0x0B, 0x0D, 0x0B);
    range(t, T_CHARMODE, 0x15, 0x16, 0x15);
    range(t, T_LINEMODE, 0x1F, 0x20, 0x1F);
    range(t, T_TIMEOUT, 30, 255, 30);
    range(t, T_MODEMKIND, 0x29, 0x2C, 0x29);
    if (trm_word(t, T_COUNTRY) > 10)
        trm_put(t, T_COUNTRY, 0);
    v = trm_word(t, T_BUFFER);
    if (v < EM_MINLINES || v > EM_MAXLINES)
        trm_put(t, T_BUFFER, v < EM_MINLINES ? EM_MINLINES : EM_MAXLINES);
    v = trm_word(t, T_FONTSIZE);
    if (v < 1 || v > 200)
        trm_put(t, T_FONTSIZE, 8);
    t[T_FONT + 31] = t[T_PROMPT + 23] = t[T_PHONE + 31] = t[T_PHONE2 + 31] = 0;
    for (i = 0; i < M_COUNT; i++)
        t[T_MODEM + 32 * i + 31] = 0;
    for (i = 0; i < 32; i++)
        t[T_TITLES + TITLE_LEN * i + TITLE_LEN - 1] = t[T_COMMANDS + COMMAND_LEN * i + COMMAND_LEN - 1] = 0;
}

/** @brief Settings out of a file of Windows/386's. @param o its 198 bytes */
void trm_old(TBYTE *t, const TBYTE *o, int country)
{
    unsigned v = trm_word(o, 0x18);
    int i;
    char s[33];
    trm_default(t, country, v <= 1 ? (int)v + 1 : 0);
    t[T_CROUT] = (TBYTE)(trm_word(o, 0x06) != 0);
    t[T_ECHO] = (TBYTE)(trm_word(o, 0x08) != 0);
    t[T_WRAP] = (TBYTE)(trm_word(o, 0x0A) != 0);
    t[T_EMUL] = trm_word(o, 0x0C) == 1 ? EM_VT52 : EM_VT100;
    trm_put(t, T_BUFFER, trm_word(o, 0x14));
    trm_put(t, T_BAUD, trm_word(o, 0x16));
    v = trm_word(o, 0x1A);
    if (v >= 5 && v <= 8)
        t[T_DATABITS] = (TBYTE)(0x16 + v - 5);
    v = trm_word(o, 0x1C);
    if (v <= 2)
        t[T_STOPBITS] = (TBYTE)(0x1F + v);
    v = trm_word(o, 0x1E);
    if (v <= 4)
        t[T_PARITY] = (TBYTE)(0x29 + v);
    v = trm_word(o, 0x20);
    if (v <= 2)
        t[T_FLOW] = (TBYTE)(0x33 + v);
    for (i = 0; i < 32; i++)
        s[i] = (char)o[0x26 + i];
    s[32] = 0;
    trm_set_phone(t, s);
    trm_mend(t);
}

/** @brief The telephone number, out of its two places. @param s has PHONE_LEN + 1 */
char *trm_phone(const TBYTE *t, char *s)
{
    int i, n = 0;
    for (i = 0; i < 31 && t[T_PHONE + i]; i++)
        s[n++] = (char)t[T_PHONE + i];
    for (i = 0; n >= 31 && i < 31 && t[T_PHONE2 + i]; i++)
        s[n++] = (char)t[T_PHONE2 + i];
    s[n] = 0;
    return s;
}

void trm_set_phone(TBYTE *t, const char *s)
{
    int n = 0;
    while (s[n] && n < 31)
        n++;
    trm_text(t, T_PHONE, s, 32);
    trm_text(t, T_PHONE2, s + n, 32);
}

/** @brief A function key's name and text. @param level 0 to 3 @param key 0 to 7 */
void trm_set_key(TBYTE *t, int level, int key, const char *title, const char *command)
{
    int i = 8 * level + key;
    trm_text(t, T_TITLES + TITLE_LEN * i, title, TITLE_LEN);
    trm_text(t, T_COMMANDS + COMMAND_LEN * i, command, COMMAND_LEN);
    t[T_NOKEYS] = 0;
}
