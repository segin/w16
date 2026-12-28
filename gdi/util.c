/**
 * @file util.c
 * @brief Small helpers of w16's GDI: the debug log (C:\W16GDI.LOG, only when SYSTEM.INI
 *        [w16] gdilog=1), memory and string helpers.
 */
#include "gdi.h"

#define LOG_FILE        "C:\\W16GDI.LOG"
/** A log line's text before its number, at most. */
#define LOG_TEXT        36
/** The ordinals whose first call is noted. */
#define NORDINALS       512

extern void __cdecl __far gdi_append(const char __far *path, const char __far *buf, WORD len);

/* ---- the log ---- */

/** @brief Whether the log is kept. */
static int logging(void)
{
    static int on = -1;                 /* not read yet */
    if (on < 0)
        on = GetPrivateProfileInt("w16", "gdilog", 0, "SYSTEM.INI") != 0;
    return on;
}

/** @brief Adds a text to the log. */
void gdi_log(const char __far *s)
{
    if (logging())
        gdi_append(LOG_FILE, s, lstrlen(s));
}

/** @brief Adds a text, cut at 36 characters, and a number in hex, on a line. */
void gdi_loghex(const char __far *what, WORD v)
{
    char b[LOG_TEXT + 12];
    int i, n;
    if (!logging())
        return;
    for (n = 0; what[n] && n < LOG_TEXT; n++)
        b[n] = what[n];
    b[n++] = ' ';
    for (i = 12; i >= 0; i -= 4)
        b[n++] = "0123456789ABCDEF"[(v >> i) & 15];
    b[n++] = '\r';
    b[n++] = '\n';
    b[n] = 0;
    gdi_log(b);
}

/** @brief Notes the first call of an export w16 does not implement yet
 *         (gdi/stubs.asm). */
void __cdecl __far gdi_unimpl(WORD ord)
{
    static WORD seen[NORDINALS / 16];   /* a bit per ordinal */
    WORD bit = 1 << (ord & 15);
    if (ord >= NORDINALS || (seen[ord >> 4] & bit))
        return;
    seen[ord >> 4] |= bit;
    gdi_loghex("unimplemented GDI ordinal (hex)", ord);
}

/* ---- memory ----
   Forward string moves, words then the odd byte (a byte loop with two far
   pointers reloads ES twice a byte; REP MOVSW moves a word in 4 clocks on
   a 286). DS, the direction flag aside, is kept; n = 0 does nothing
   (CX = 0). */

void far_copy(void __far *d, const void __far *s, WORD n);
#pragma aux far_copy = \
    "push ds" "mov ds, dx" "cld" "shr cx, 1" "rep movsw" "adc cx, cx" \
    "rep movsb" "pop ds" \
    parm [es di] [dx si] [cx] modify exact [si di cx];

void far_fill(void __far *d, BYTE v, WORD n);
#pragma aux far_fill = \
    "cld" "mov ah, al" "shr cx, 1" "rep stosw" "adc cx, cx" "rep stosb" \
    parm [es di] [al] [cx] modify exact [di cx ah];

/** @brief Copies n bytes, forwards. */
void mem_copy(void __far *d, const void __far *s, WORD n)
{
    far_copy(d, s, n);
}

/** @brief Sets n bytes to v. */
void mem_set(void __far *d, BYTE v, WORD n)
{
    far_fill(d, v, n);
}

/* ---- strings ---- */

/** @brief An ASCII capital's small letter; anything else as it is. */
static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

/** @brief Compares strings without regard to ASCII case. @return 0 when equal, else the
 *         difference of the first characters that differ */
int str_icmp(const char __far *a, const char __far *b)
{
    int x, y;
    do {
        x = lower(*a++);
        y = lower(*b++);
    } while (x && x == y);
    return x - y;
}

/**
 * @brief Compares strings without regard to ASCII case, at most n characters.
 * @param a a string
 * @param b another
 * @param n at most this many characters
 * @return 0 when equal, else the difference of the first that differ
 */
int str_nicmp(const char __far *a, const char __far *b, int n)
{
    int x = 0, y = 0;
    while (n-- > 0) {
        x = lower(*a++);
        y = lower(*b++);
        if (!x || x != y)
            break;
    }
    return x - y;
}

/* ---- memory over 64K ---- */

/**
 * @brief A byte of a global block of any size.
 * @param base the locked block, or any address in its first 64K at offset 0
 * @param off  the byte's place
 * @return its address, good up to the next multiple of 64K
 */
void __far *huge_ptr(void __far *base, DWORD off)
{
    return MAKELP(SELECTOROF(base) + HIWORD(off) * gdi_ahincr, LOWORD(off));
}

/**
 * @brief Copies any number of bytes, across 64K boundaries on either side.
 * @param db   the block copied to, as huge_ptr takes it
 * @param doff the first byte's place there
 * @param sb   the block copied from
 * @param soff the first byte's place there
 * @param n    the bytes
 */
void huge_copy(void __far *db, DWORD doff, const void __far *sb, DWORD soff, DWORD n)
{
    while (n) {
        WORD dleft = 0 - LOWORD(doff), sleft = 0 - LOWORD(soff);    /* (0: 64K) */
        WORD k = n > 0x8000L ? 0x8000 : (WORD)n;
        if (dleft && k > dleft)
            k = dleft;
        if (sleft && k > sleft)
            k = sleft;
        mem_copy(huge_ptr(db, doff), huge_ptr((void __far *)sb, soff), k);
        doff += k;
        soff += k;
        n -= k;
    }
}

/* ---- numbers ---- */

/** @brief a * b / c, rounded to nearest (halves away from zero). @return -1 for c 0 */
int mul_div(int a, int b, int c)
{
    long p = (long)a * b;
    if (!c)
        return -1;
    if ((p < 0) != (c < 0))
        return (int)((p - c / 2) / c);
    return (int)((p + c / 2) / c);
}

/**
 * @brief Cuts a rectangle to another.
 * @param c it
 * @param d the other
 * @return FALSE: nothing is left
 */
BOOL rect_cut(RECT *c, const RECT *d)
{
    if (c->left < d->left)
        c->left = d->left;
    if (c->top < d->top)
        c->top = d->top;
    if (c->right > d->right)
        c->right = d->right;
    if (c->bottom > d->bottom)
        c->bottom = d->bottom;
    return c->left < c->right && c->top < c->bottom;
}
