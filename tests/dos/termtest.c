/**
 * @file termtest.c
 * @brief TERMTEST: TELNET.EXE's terminal (shell/telnet/term.c) fed with fixed
 * input, what is on its screen compared. Runs on the host (tests/termtest.sh).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "term.h"

static TERM t;
static char replies[200];
static int bad, n;
static void answer(const char *s, int k) { strncat(replies, s, k); }

/** @brief Input to a cleared terminal of 10 columns; then its rows, joined
 *         by |, trailing blanks and empty last rows left out; the cursor. */
static void check(const char *name, const char *in, const char *want, int row, int col, const char *reply)
{
    char got[600], *p = got;
    int r, c, k, last = 0;
    t.vt52 = 0;
    term_reset(&t); term_clear(&t); replies[0] = 0;
    term_put(&t, (const unsigned char *)in, strlen(in));
    for (r = 0; r < t.height; r++) {
        CELL *l = CELLP(&t, r + t.lines - t.height, 0);
        for (k = t.cols; k && l[k - 1].ch == ' '; k--) ;
        if (k) last = r;
        for (c = 0; c < k; c++) *p++ = l[c].ch;
        *p++ = '|';
    }
    *p = 0;
    for (r = t.height - 1; r > last; r--) *--p = 0;
    if (p > got) p[-1] = 0;
    n++;
    if (strcmp(got, want) || t.row != row || t.col != col || strcmp(replies, reply)) {
        bad++;
        printf("FAIL %s: \"%s\" at %d,%d, answered \"%s\"\n     not \"%s\" at %d,%d, \"%s\"\n", name, got, t.row, t.col,
            replies[0] ? replies + 1 : "", want, row, col, reply[0] ? reply + 1 : "");
    }
}

int main(void)
{
    static CELL cells[8 * 10];
    t.cells = cells; t.lines = 8; t.cols = 10; t.height = 5; t.answer = answer;
    check("text", "abc\r\ndef", "abc|def", 1, 3, "");
    check("wrap", "0123456789", "0123456789", 0, 9, "");
    check("wrap 2", "0123456789a", "0123456789|a", 1, 1, "");
    check("wrap, CR LF", "0123456789\r\na", "0123456789|a", 1, 1, "");
    check("no wrap", "\033[?7l0123456789ab", "012345678b", 0, 9, "");
    check("scroll", "a\r\nb\r\nc\r\nd\r\ne\r\nf", "b|c|d|e|f", 4, 1, "");
    check("backspace", "abc\b\bX", "aXc", 0, 2, "");
    check("tab", "a\tb", "a       b", 0, 9, "");
    check("tab set", "\033[3g\033[4G\033H\r\tx", "   x", 0, 4, "");
    check("position", "\033[3;4Hx\033[Hy", "y||   x", 0, 1, "");
    check("position too far", "\033[99;99Hx", "||||         x", 4, 9, "");
    check("up down", "\033[3;3H\033[Aa\033[2Bb\033[3Dc", "|  a|| c b", 3, 2, "");
    check("erase line", "abcdef\033[3D\033[K", "abc", 0, 3, "");
    check("erase line 1", "abcdef\033[3D\033[1K", "    ef", 0, 3, "");
    check("erase screen", "a\r\nbcd\r\ne\033[2;2H\033[J", "a|b", 1, 1, "");
    check("erase screen 1", "a\r\nbcd\r\ne\033[2;2H\033[1J", "|  d|e", 1, 1, "");
    check("insert chars", "abcd\033[2G\033[2@", "a  bcd", 0, 1, "");
    check("delete chars", "abcdef\033[2G\033[2P", "adef", 0, 1, "");
    check("erase chars", "abcdef\033[2G\033[2X", "a  def", 0, 1, "");
    check("insert mode", "abc\r\033[4hXY\033[4lZ", "XYZbc", 0, 3, "");
    check("insert lines", "a\r\nb\r\nc\033[2;1H\033[L", "a||b|c", 1, 0, "");
    check("delete lines", "a\r\nb\r\nc\r\nd\033[2;1H\033[2M", "a|d", 1, 0, "");
    check("region", "a\r\nb\r\nc\r\nd\r\ne\033[2;4r\033[4;1H\nX", "a|c|d|X|e", 3, 1, "");
    check("region, reverse", "a\r\nb\r\nc\r\nd\r\ne\033[2;4r\033[2;1H\033MX", "a|X|b|c|e", 1, 1, "");
    check("delete lines 1", "a\r\nb\r\nc\r\nd\r\ne\033[H\033[M", "b|c|d|e", 0, 0, "");
    check("origin", "\033[2;4r\033[?6h\033[1;1Hx\033[9;1Hy", "|x||y", 3, 1, "");
    check("save", "ab\0337cd\0338X", "abXd", 0, 3, "");
    check("cursor report", "\033[3;4H\033[6n", "", 2, 3, "\033[3;4R");
    check("status report", "\033[5n", "", 0, 0, "\033[0n");
    check("identify", "\033[c\033Z", "", 0, 0, "\033[?1;2c\033[?1;2c");
    check("title", "\033]0;a title\007x\033]2;b\033\\y", "xy", 0, 2, "");
    check("unknown", "a\033[?2004hb\033[>cc\033[1 qd", "abcd", 0, 4, "");
    check("in pieces", "\033[2\r;3Hx", "|  x", 1, 3, "");
    check("cancelled", "\033[2\030a", "a", 0, 1, "");
    check("graphics", "\033(0lqk\033(Bq", "lqkq", 0, 4, "");
    check("VT52", "\033[?2l\033Y\"#x\033A\033Dy\033Z\033<\033[6n", "|   y|   x", 1, 4, "\033/Z\033[2;5R");
    check("reset", "abc\033[2;3r\033c\033[9;1Hx", "||||x", 4, 1, "");
    check("8-bit", "\344\366", "\344\366", 0, 2, "");
    /* what looks different */
    term_reset(&t); term_clear(&t);
    term_put(&t, (const unsigned char *)"\033[7;1;31;42ma\033[0mb\033(0x", 22);
    if (CELLP(&t, 3, 0)->attr != (A_REVERSE | A_BOLD) || CELLP(&t, 3, 0)->fg != 1 || CELLP(&t, 3, 0)->bg != 2
        || CELLP(&t, 3, 1)->attr || CELLP(&t, 3, 1)->fg != NOCOLOUR || CELLP(&t, 3, 2)->attr != A_GRAPH) { bad++; printf("FAIL attributes\n"); }
    n++;
    /* what scrolled away is kept */
    term_reset(&t); term_clear(&t);
    term_put(&t, (const unsigned char *)"1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7", 19);
    if (CELLP(&t, 1, 0)->ch != '1' || CELLP(&t, 2, 0)->ch != '2' || CELLP(&t, 7, 0)->ch != '7') { bad++; printf("FAIL kept lines\n"); }
    n++;
    printf("terminal: %d of %d ok\n", n - bad, n);
    return bad != 0;
}
