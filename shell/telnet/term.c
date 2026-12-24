/**
 * @file term.c
 * @brief TELNET.EXE's terminal (term.h). Written from ECMA-48, DEC's VT100
 * and VT52 manuals and a list of what Microsoft's TELNET understands.
 */
#include <string.h>
#include "term.h"

enum { S_NONE, S_ESC, S_HASH, S_SET0, S_SET1, S_CSI, S_STRING, S_STRESC, S_ROW, S_COL };

static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/** @brief The terminal's line r changed; as a line of the buffer. */
static int touch(TERM *t, int r)
{
    r += t->lines - t->height;
    if (r < t->dirty0) t->dirty0 = r;
    if (r >= t->dirty1) t->dirty1 = r + 1;
    return r;
}
/** @brief Blanks from one column to another (excluded). */
static void blank(TERM *t, int r, int from, int to)
{
    CELL __huge *p = CELLP(t, touch(t, r), from);
    for (; from < to; from++, p++) { *p = t->pen; p->ch = ' '; p->attr = 0; }
}
static void blanklines(TERM *t, int from, int to) { for (; from < to; from++) blank(t, from, 0, t->cols); }
static void copyline(TERM *t, int to, int from)
{
    CELL __huge *d = CELLP(t, touch(t, to), 0), __huge *s = CELLP(t, from + t->lines - t->height, 0);
    int i;
    for (i = 0; i < t->cols; i++) d[i] = s[i];
}
/** @brief Lines top to bottom go up. The whole terminal: into the buffer. */
static void up(TERM *t, int top, int n)
{
    int r;
    n = within(n, 0, t->bottom - top + 1);
    if (!top && t->bottom == t->height - 1 && top == t->top) {
        while (n--) { t->first = (t->first + 1) % t->lines; t->scrolled++; blank(t, t->height - 1, 0, t->cols); }
        t->dirty0 = 0; t->dirty1 = t->lines;
        return;
    }
    for (r = top; r + n <= t->bottom; r++) copyline(t, r, r + n);
    blanklines(t, t->bottom + 1 - n, t->bottom + 1);
}
static void down(TERM *t, int top, int n)
{
    int r;
    n = within(n, 0, t->bottom - top + 1);
    for (r = t->bottom; r - n >= top; r--) copyline(t, r, r - n);
    blanklines(t, top, top + n);
}
static void linefeed(TERM *t)
{
    if (t->row == t->bottom) up(t, t->top, 1);
    else if (t->row < t->height - 1) t->row++;
}
static void go(TERM *t, int r, int c)
{
    t->row = t->origin ? within(r + t->top, t->top, t->bottom) : within(r, 0, t->height - 1);
    t->col = within(c, 0, t->cols - 1);
    t->wrapped = 0;
}
static void save(TERM *t)
{
    t->saved.row = t->row; t->saved.col = t->col; t->saved.pen = t->pen; t->saved.shift = t->shift; t->saved.origin = t->origin;
    memcpy(t->saved.graph, t->graph, 2);
}
static void restore(TERM *t)
{
    t->row = within(t->saved.row, 0, t->height - 1); t->col = within(t->saved.col, 0, t->cols - 1);
    t->pen = t->saved.pen; t->shift = t->saved.shift; t->origin = t->saved.origin; t->wrapped = 0;
    memcpy(t->graph, t->saved.graph, 2);
}
void term_clear(TERM *t) { blanklines(t, t->height - t->lines, t->height); go(t, 0, 0); }
void term_reset(TERM *t)
{
    int i, vt52 = t->vt52;
    t->row = t->col = t->top = 0; t->bottom = t->height - 1;
    t->pen.ch = ' '; t->pen.attr = 0; t->pen.fg = t->pen.bg = NOCOLOUR;
    t->graph[0] = t->graph[1] = t->shift = t->wrapped = 0;
    t->origin = t->insert = t->newline = t->appkeys = t->keypad = t->reverse = t->hidden = 0;
    t->autowrap = 1; t->state = S_NONE; t->vt52 = (unsigned char)vt52;
    for (i = 0; i < MAXCOLS; i++) t->tabs[i] = !(i & 7) && i;
    save(t);
}

/** @brief A character that shows. */
static void show(TERM *t, unsigned char c)
{
    CELL __huge *p;
    int i, r;
    if (t->wrapped && t->autowrap) { t->col = 0; t->wrapped = 0; linefeed(t); }
    r = touch(t, t->row);
    p = CELLP(t, r, 0);
    if (t->insert) for (i = t->cols - 1; i > t->col; i--) p[i] = p[i - 1];
    p += t->col;
    *p = t->pen; p->ch = c;
    if (t->graph[t->shift] && c >= 0x5F && c <= 0x7E) { if (c == 0x5F) p->ch = ' '; else p->attr |= A_GRAPH; }
    if (t->col < t->cols - 1) t->col++; else t->wrapped = 1;
}
/** @brief Erase. @param how 0 from the cursor, 1 up to it, 2 all */
static void erase(TERM *t, int how, int screen)
{
    blank(t, t->row, how ? 0 : t->col, how == 1 ? t->col + 1 : t->cols);
    if (screen && how != 1) blanklines(t, t->row + 1, t->height);
    if (screen && how) blanklines(t, 0, t->row);
}
static void colours(TERM *t)
{
    int i, p;
    for (i = 0; i < t->npar; i++) {
        p = t->par[i] < 0 ? 0 : t->par[i];
        if (!p) { t->pen.attr = 0; t->pen.fg = t->pen.bg = NOCOLOUR; }
        else if (p == 1) t->pen.attr |= A_BOLD;
        else if (p == 4) t->pen.attr |= A_UNDER;
        else if (p == 5) t->pen.attr |= A_BLINK;
        else if (p == 7) t->pen.attr |= A_REVERSE;
        else if (p == 22) t->pen.attr &= ~A_BOLD;
        else if (p == 24) t->pen.attr &= ~A_UNDER;
        else if (p == 25) t->pen.attr &= ~A_BLINK;
        else if (p == 27) t->pen.attr &= ~A_REVERSE;
        else if (p >= 30 && p <= 37) t->pen.fg = (unsigned char)(p - 30);
        else if (p == 39) t->pen.fg = NOCOLOUR;
        else if (p >= 40 && p <= 47) t->pen.bg = (unsigned char)(p - 40);
        else if (p == 49) t->pen.bg = NOCOLOUR;
        else if (p >= 90 && p <= 97) t->pen.fg = (unsigned char)(p - 82);
        else if (p >= 100 && p <= 107) t->pen.bg = (unsigned char)(p - 92);
        else if (p == 38 || p == 48) i += i + 1 < t->npar && t->par[i + 1] == 5 ? 2 : 4;     /* (256 colours: not here) */
    }
}
static void mode(TERM *t, int on)
{
    int i, p;
    for (i = 0; i < t->npar; i++) {
        p = t->par[i];
        if (t->mark == '?') switch (p) {
        case 1: t->appkeys = (unsigned char)on; break;
        case 2: if (!on) t->vt52 = 1; break;
        case 3: erase(t, 2, 1); go(t, 0, 0); break;             /* (80 or 132 columns: the width stays) */
        case 5: t->reverse = (unsigned char)on; t->dirty0 = 0; t->dirty1 = t->lines; break;
        case 6: t->origin = (unsigned char)on; go(t, 0, 0); break;
        case 7: t->autowrap = (unsigned char)on; break;
        case 25: t->hidden = (unsigned char)!on; break;
        case 47: case 1047: case 1049:                          /* another screen: ours is cleared for it */
            if (on) { save(t); erase(t, 2, 1); } else { erase(t, 2, 1); restore(t); }
            break;
        } else if (!t->mark) {
            if (p == 4) t->insert = (unsigned char)on;
            if (p == 20) t->newline = (unsigned char)on;
        }
    }
}
static void say(TERM *t, const char *s) { t->answer(s, strlen(s)); }

/** @brief A mark and a number (below 1000) written behind i characters. */
static int number(char *s, int i, char mark, int v)
{
    if (!i) s[i++] = 27;
    s[i++] = mark;
    if (v >= 100) s[i++] = (char)('0' + v / 100);
    if (v >= 10) s[i++] = (char)('0' + v / 10 % 10);
    s[i++] = (char)('0' + v % 10);
    return i;
}
/** @brief A control sequence is complete. */
static void sequence(TERM *t, unsigned char c)
{
    int n = t->par[0] < 1 ? 1 : t->par[0], p0 = t->par[0] < 0 ? 0 : t->par[0], i;
    CELL __huge *p;
    char s[24];
    if (t->mark2 || (t->mark && (t->mark != '?' || (c != 'h' && c != 'l' && c != 'J' && c != 'K')))) return;
    switch (c) {
    case 'A': t->row = within(t->row - n, t->row >= t->top ? t->top : 0, t->height); t->wrapped = 0; break;
    case 'B': case 'e': t->row = within(t->row + n, 0, t->row <= t->bottom ? t->bottom : t->height - 1); t->wrapped = 0; break;
    case 'C': case 'a': t->col = within(t->col + n, 0, t->cols - 1); t->wrapped = 0; break;
    case 'D': t->col = within(t->col - n, 0, t->cols - 1); t->wrapped = 0; break;
    case 'E': go(t, t->row + n - (t->origin ? t->top : 0), 0); break;
    case 'F': go(t, t->row - n - (t->origin ? t->top : 0), 0); break;
    case 'G': case '`': t->col = within(n - 1, 0, t->cols - 1); t->wrapped = 0; break;
    case 'H': case 'f': go(t, n - 1, t->npar > 1 && t->par[1] > 0 ? t->par[1] - 1 : 0); break;
    case 'd': go(t, n - 1, t->col); break;
    case 'J': if (p0 <= 2) erase(t, p0, 1); break;
    case 'K': if (p0 <= 2) erase(t, p0, 0); break;
    case 'L': if (t->row >= t->top && t->row <= t->bottom) down(t, t->row, n); t->col = 0; break;
    case 'M':
        if (t->row >= t->top && t->row <= t->bottom) {
            n = within(n, 0, t->bottom - t->row + 1);
            for (i = t->row; i + n <= t->bottom; i++) copyline(t, i, i + n);
            blanklines(t, t->bottom + 1 - n, t->bottom + 1);
        }
        t->col = 0;
        break;
    case 'S': up(t, t->top, n); break;
    case 'T': down(t, t->top, n); break;
    case '@': case 'P': case 'X':
        n = within(n, 0, t->cols - t->col);
        p = CELLP(t, touch(t, t->row), 0);
        if (c == '@') { for (i = t->cols - 1; i >= t->col + n; i--) p[i] = p[i - n]; blank(t, t->row, t->col, t->col + n); }
        else if (c == 'P') { for (i = t->col; i + n < t->cols; i++) p[i] = p[i + n]; blank(t, t->row, t->cols - n, t->cols); }
        else blank(t, t->row, t->col, t->col + n);
        t->wrapped = 0;
        break;
    case 'c': if (!p0) say(t, "\033[?1;2c"); break;
    case 'g': if (!p0) t->tabs[t->col] = 0; else if (p0 == 3) memset(t->tabs, 0, sizeof t->tabs); break;
    case 'h': mode(t, 1); break;
    case 'l': mode(t, 0); break;
    case 'm': case '}': colours(t); break;
    case 'n':
        if (p0 == 5) say(t, "\033[0n");
        if (p0 == 6) {
            i = number(s, 0, '[', t->row + 1 - (t->origin ? t->top : 0));
            i = number(s, i, ';', t->col + 1);
            s[i++] = 'R'; s[i] = 0;
            say(t, s);
        }
        break;
    case 'r':
        i = t->npar > 1 && t->par[1] > 0 ? within(t->par[1], 1, t->height) : t->height;
        if (n < i) { t->top = n - 1; t->bottom = i - 1; go(t, 0, 0); }
        break;
    case 's': save(t); break;
    case 'u': restore(t); break;
    }
}
/** @brief The character behind ESC. */
static void escape(TERM *t, unsigned char c)
{
    t->state = S_NONE;
    if (t->vt52) switch (c) {
    case 'A': if (t->row) t->row--; t->wrapped = 0; return;
    case 'B': if (t->row < t->height - 1) t->row++; t->wrapped = 0; return;
    case 'C': if (t->col < t->cols - 1) t->col++; t->wrapped = 0; return;
    case 'D': if (t->col) t->col--; t->wrapped = 0; return;
    case 'F': t->graph[t->shift] = 1; return;
    case 'G': t->graph[t->shift] = 0; return;
    case 'H': go(t, 0, 0); return;
    case 'I': c = 'M'; break;
    case 'J': erase(t, 0, 1); return;
    case 'K': erase(t, 0, 0); return;
    case 'Y': t->state = S_ROW; return;
    case 'Z': say(t, "\033/Z"); return;
    case '<': t->vt52 = 0; return;
    }
    switch (c) {
    case '\f': go(t, 0, 0); erase(t, 2, 1); break;
    case '[': t->state = S_CSI; t->npar = 1; t->par[0] = -1; t->mark = t->mark2 = 0; break;
    case '#': t->state = S_HASH; break;
    case '(': t->state = S_SET0; break;
    case ')': t->state = S_SET1; break;
    case ']': case 'P': case '^': case '_': t->state = S_STRING; break;
    case '7': save(t); break;
    case '8': restore(t); break;
    case '=': t->keypad = 1; break;
    case '>': t->keypad = 0; break;
    case 'D': t->wrapped = 0; linefeed(t); break;
    case 'E': t->wrapped = 0; t->col = 0; linefeed(t); break;
    case 'H': t->tabs[t->col] = 1; break;
    case 'M':
        t->wrapped = 0;
        if (t->row == t->top) down(t, t->top, 1); else if (t->row) t->row--;
        break;
    case 'Z': say(t, "\033[?1;2c"); break;
    case 'c': term_reset(t); erase(t, 2, 1); break;
    }
}
/** @brief A control character: works within sequences too. */
static void control(TERM *t, unsigned char c)
{
    switch (c) {
    case 7: if (t->state == S_STRING) t->state = S_NONE; else t->bell = 1; break;
    case 8: if (t->col) t->col--; t->wrapped = 0; break;
    case 9: while (t->col < t->cols - 1 && !t->tabs[++t->col]) ; t->wrapped = 0; break;
    case 10: case 11: case 12: t->wrapped = 0; if (t->newline) t->col = 0; linefeed(t); break;
    case 13: t->col = 0; t->wrapped = 0; break;
    case 14: t->shift = 1; if (!t->graph[0] && !t->graph[1]) t->graph[1] = 1; break;    /* (as Microsoft's: always the graphics) */
    case 15: t->shift = 0; break;
    case 24: case 26: t->state = S_NONE; break;
    }
}

void term_put(TERM *t, const unsigned char __far *s, int n)
{
    unsigned char c;
    while (n-- > 0) {
        c = *s++;
        if (t->state == S_STRING || t->state == S_STRESC) {     /* a title or the like: up to BEL or ESC \ */
            if (t->state == S_STRESC && c != '\\') { escape(t, c); continue; }
            if (t->state == S_STRESC || c == 7 || c == 24 || c == 26) t->state = S_NONE;
            else if (c == 27) t->state = S_STRESC;
            continue;
        }
        if (t->state == S_ESC && c == '\f') { escape(t, c); continue; }
        if (c == 27) { t->state = S_ESC; continue; }
        if (c < 32) { control(t, c); continue; }
        if (c == 127) continue;
        switch (t->state) {
        case S_NONE: show(t, c); break;
        case S_ESC: escape(t, c); break;
        case S_HASH:
            t->state = S_NONE;
            if (c == '8') { int r, k; for (r = 0; r < t->height; r++) { CELL __huge *p = CELLP(t, touch(t, r), 0);
                for (k = 0; k < t->cols; k++) { p[k].ch = 'E'; p[k].attr = 0; p[k].fg = p[k].bg = NOCOLOUR; } } go(t, 0, 0); }
            break;
        case S_SET0: case S_SET1: t->graph[t->state == S_SET1] = c == '0' || c == '2'; t->state = S_NONE; break;
        case S_ROW: t->par[0] = c - 32; t->state = S_COL; break;
        case S_COL: t->state = S_NONE; go(t, t->par[0], c - 32); break;
        case S_CSI:
            if (c >= '0' && c <= '9') {
                int *p = &t->par[t->npar - 1];
                if (*p < 0) *p = 0;
                if (*p < 3000) *p = *p * 10 + c - '0';
            } else if (c == ';' || c == ':') { if (t->npar < 16) t->par[t->npar++] = -1; }
            else if (c >= '<' && c <= '?') t->mark = c;
            else if (c < '0') t->mark2 = c;
            else { t->state = S_NONE; if (c >= '@') sequence(t, c); }
            break;
        }
    }
}
