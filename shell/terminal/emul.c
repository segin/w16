/**
 * @file emul.c
 * @brief w16 Terminal: the screen and the terminals (ARCHITECTURE.md 15.38).
 *
 * The lines lie in a ring of em.lines; what scrolls off the top stays until
 * the ring is full. em_put() takes what the line brings. Each line changed
 * is marked, so that the window draws only those.
 */
#include "emul.h"

EMUL em;

static TBYTE TFAR *chars, TFAR *attrs;
static int first;                       /* the oldest line's place in the ring */
static TBYTE sizes[EM_MAXLINES], dirty[EM_MAXLINES];
static TBYTE tabs[EM_MAXCOLS];
static int top, bottom;                 /* the rows that scroll */
static int origin;                      /* rows count from top */
static int insert;
static int attr;
static int charset[2], shift;           /* 'B' US, 'A' UK, '0' graphics; G0 or G1 */
static int pending;                     /* the last column is written: the next character goes below */
static struct { int row, col, attr, set0, set1, shift, origin; } saved;

/* the sequence under way */
enum { GROUND, ESCAPE, CSI, HASH, SET0, SET1, ROW, COL, SKIP };
static int state;
#define MAXPAR 16
static int par[MAXPAR], npar, private, strange, yrow;

/** @brief The bytes each of the two memory blocks must have. */
unsigned long em_need(int cols, int lines)
{
    return (unsigned long)cols * lines;
}

static int place(int line)
{
    line += first;
    return line >= em.lines ? line - em.lines : line;
}

static unsigned offset(int line)
{
    return (unsigned)place(line) * (unsigned)em.cols;
}

/** @brief A line's characters. @param line from the oldest */
const TBYTE TFAR *em_chars(int line) { return chars + offset(line); }
const TBYTE TFAR *em_attrs(int line) { return attrs + offset(line); }
int em_size(int line) { return sizes[place(line)]; }
int em_dirty(int line) { return dirty[place(line)]; }

/** @brief All is drawn. */
void em_clean(void)
{
    int i;
    for (i = 0; i < em.lines; i++)
        dirty[i] = 0;
    em.scrolled = em.lost = em.all = 0;
}

/** @brief The line a row of the screen is. */
static int line_of(int row)
{
    return em.used - EM_ROWS + row;
}

static void touch(int row)
{
    dirty[place(line_of(row))] = 1;
}

/** @brief Blanks from column a up to b in a row. */
static void blank(int row, int a, int b)
{
    unsigned o = offset(line_of(row));
    for (; a < b; a++) {
        chars[o + a] = ' ';
        attrs[o + a] = 0;
    }
    touch(row);
}

static void blank_row(int row)
{
    sizes[place(line_of(row))] = EL_NORMAL;
    blank(row, 0, em.cols);
}

/** @brief One row's contents to another. */
static void copy_row(int to, int from)
{
    unsigned a = offset(line_of(to)), b = offset(line_of(from));
    int i;
    for (i = 0; i < em.cols; i++) {
        chars[a + i] = chars[b + i];
        attrs[a + i] = attrs[b + i];
    }
    sizes[place(line_of(to))] = sizes[place(line_of(from))];
    touch(to);
}

/** @brief Rows a to b go down n; blank ones come in. */
static void down(int a, int b, int n)
{
    int r;
    for (r = b; r >= a; r--)
        if (r - n >= a)
            copy_row(r, r - n);
        else
            blank_row(r);
}

/** @brief Rows a to b go up n; blank ones come in. */
static void up(int a, int b, int n)
{
    int r;
    for (r = a; r <= b; r++)
        if (r + n <= b)
            copy_row(r, r + n);
        else
            blank_row(r);
}

/** @brief Two rows change places (-1: the line above the screen). */
static void swap_rows(int p, int q)
{
    unsigned a = offset(line_of(p)), b = offset(line_of(q));
    TBYTE t;
    int i;
    for (i = 0; i < em.cols; i++) {
        t = chars[a + i], chars[a + i] = chars[b + i], chars[b + i] = t;
        t = attrs[a + i], attrs[a + i] = attrs[b + i], attrs[b + i] = t;
    }
    p = place(line_of(p));
    q = place(line_of(q));
    t = sizes[p], sizes[p] = sizes[q], sizes[q] = t;
}

/** @brief A line more: the screen's rows are all one further up, the last is
 * blank. */
static void advance(void)
{
    if (em.used < em.lines)
        em.used++;
    else {
        first = first + 1 >= em.lines ? 0 : first + 1;
        em.lost++;
    }
    blank_row(EM_ROWS - 1);
}

/** @brief The rows from a to b go up by one. The one that leaves is kept
 * above the screen, wherever the part begins (as 3.1's does). */
static void scroll(int a, int b)
{
    int r;
    advance();
    if (a == 0 && b == EM_ROWS - 1) {
        em.scrolled++;
        return;
    }
    /* what was row r is r - 1 now, row 0 the line above the screen. The rows
     * below the region go back; those above it too, the region's first past
     * them to the line above the screen */
    for (r = EM_ROWS - 1; r > b; r--)
        copy_row(r, r - 1);
    blank_row(b);
    for (r = a - 1; r >= 0; r--)
        swap_rows(r, r - 1);
    em.all = 1;
}

/* ---- the cursor ---- */

static int width(void)
{
    return sizes[place(line_of(em.row))] ? em.cols / 2 : em.cols;
}

static void go(int row, int col)
{
    if (row < 0)
        row = 0;
    if (row > EM_ROWS - 1)
        row = EM_ROWS - 1;
    em.row = row;
    if (col > width() - 1)
        col = width() - 1;
    em.col = col < 0 ? 0 : col;
    pending = 0;
}

/** @brief To a place given by the other side, counted from 1. */
static void address(int row, int col)
{
    if (origin) {
        row += top;
        if (row - 1 > bottom)
            row = bottom + 1;
    }
    go(row - 1, col - 1);
}

static void index_down(void)
{
    if (em.row == bottom)
        scroll(top, bottom);
    else if (em.row < EM_ROWS - 1)
        em.row++;
    if (em.col > width() - 1)
        em.col = width() - 1;
    pending = 0;
}

static void index_up(void)
{
    if (em.row == top)
        down(top, bottom, 1);
    else if (em.row > 0)
        em.row--;
    pending = 0;
}

static void tab(void)
{
    int c = em.col + 1;
    while (c < width() - 1 && !tabs[c])
        c++;
    go(em.row, c);
}

/** @brief A character on the screen, c as it came. */
static void print(int c)
{
    unsigned o;
    int i, a = attr, set = charset[shift];
    if (pending) {
        pending = 0;
        if (em.wrap) {
            em.col = 0;
            index_down();
        }
    }
    if (em.kind != EM_TTY && set == '0' && c >= 0x5F && c <= 0x7E)
        a |= EA_GRAPHIC;
    else if (em.kind == EM_VT100 && set == 'A' && c == '#')
        c = 0xA3;
    else
        c = em_national_in(em.national, c);
    o = offset(line_of(em.row));
    if (insert)
        for (i = em.cols - 1; i > em.col; i--) {
            chars[o + i] = chars[o + i - 1];
            attrs[o + i] = attrs[o + i - 1];
        }
    chars[o + em.col] = (TBYTE)c;
    attrs[o + em.col] = (TBYTE)a;
    touch(em.row);
    if (em.col < width() - 1)
        em.col++;
    else
        pending = 1;
}

/** @brief Erases: 0 from the cursor, 1 up to it, 2 all. @param page the
 * screen, else the line */
static void erase(int how, int page)
{
    int r;
    if (how == 0 || how == 2)
        blank(em.row, how ? 0 : em.col, em.cols);
    else if (how == 1)
        blank(em.row, 0, em.col + 1);
    if (!page)
        return;
    for (r = 0; r < EM_ROWS; r++)
        if (how == 2 || how == 0 && r > em.row || how == 1 && r < em.row)
            blank_row(r);
}

/* ---- setting up ---- */

static void tab_stops(void)
{
    int i;
    for (i = 0; i < EM_MAXCOLS; i++)
        tabs[i] = (TBYTE)(i && !(i & 7));
}

/** @brief The terminal as just switched on; what is on the screen stays. */
static void defaults(void)
{
    state = GROUND;
    top = 0;
    bottom = EM_ROWS - 1;
    origin = insert = attr = shift = 0;
    charset[0] = charset[1] = 'B';
    em.app_cursor = em.app_keypad = em.newline = em.hidden = 0;
    if (em.reverse)
        em.all = 1;
    em.reverse = 0;
    saved.row = saved.col = saved.attr = saved.shift = saved.origin = 0;
    saved.set0 = saved.set1 = 'B';
    tab_stops();
    pending = 0;
}

/** @brief Switched off and on. */
void em_reset(void)
{
    int r;
    defaults();
    for (r = 0; r < EM_ROWS; r++)
        blank_row(r);
    go(0, 0);
}

/** @brief Another kind of terminal: the screen stays as it is. */
void em_kind(int kind)
{
    em.kind = kind;
    defaults();
}

/** @brief Everything kept is gone. */
void em_clear(void)
{
    int r;
    first = 0;
    em.used = EM_ROWS;
    for (r = 0; r < EM_ROWS; r++)
        blank_row(r);
    go(0, 0);
    em.all = 1;
}

/** @brief The first memory. Both blocks have em_need() bytes. */
void em_setup(TBYTE TFAR *c, TBYTE TFAR *a, int cols, int lines)
{
    chars = c;
    attrs = a;
    em.cols = cols;
    em.lines = lines;
    em.used = EM_ROWS;
    first = 0;
    defaults();
    em_clear();
    em.want_cols = em.bells = 0;
}

/** @brief Other memory, as large as another size needs; the last lines are
 * taken along. */
void em_resize(TBYTE TFAR *c, TBYTE TFAR *a, int cols, int lines)
{
    TBYTE newsize[EM_MAXLINES];
    int used = em.used < lines ? em.used : lines, skip = em.used - used, l, i;
    for (l = 0; l < used; l++) {
        unsigned from = offset(l + skip), to = (unsigned)l * (unsigned)cols;
        newsize[l] = sizes[place(l + skip)];
        for (i = 0; i < cols; i++) {
            c[to + i] = (TBYTE)(i < em.cols ? chars[from + i] : ' ');
            a[to + i] = (TBYTE)(i < em.cols ? attrs[from + i] : 0);
        }
    }
    for (l = 0; l < used; l++)
        sizes[l] = newsize[l];
    chars = c;
    attrs = a;
    em.cols = cols;
    em.lines = lines;
    em.used = used;
    first = 0;
    go(em.row, em.col);
    em.all = 1;
}

/* ---- what comes in ---- */

static void answer(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    em_reply(s, n);
}

/** @brief A number in tens. @return behind it */
static char *digits(char *p, int v)
{
    if (v >= 100)
        *p++ = (char)('0' + v / 100);
    if (v >= 10)
        *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10);
    return p;
}

/** @brief The cursor and what goes with it kept, or brought back. */
static void save(void)
{
    saved.row = em.row;
    saved.col = em.col;
    saved.attr = attr;
    saved.set0 = charset[0];
    saved.set1 = charset[1];
    saved.shift = shift;
    saved.origin = origin;
}

static void restore(void)
{
    attr = saved.attr;
    charset[0] = saved.set0;
    charset[1] = saved.set1;
    shift = saved.shift;
    origin = saved.origin;
    go(saved.row, saved.col);
}

/** @brief CSI ... h and l. */
static void mode(int on)
{
    int i;
    for (i = 0; i < npar; i++)
        switch (private ? par[i] : 1000 + par[i]) {
        case 1: em.app_cursor = on; break;
        case 2:
            if (!on)
                em_kind(EM_VT52);
            break;
        case 3:                         /* (the window's affair; the screen is cleared) */
            em.want_cols = on ? 132 : 80;
            em_reset();
            break;
        case 5:
            if (em.reverse != on)
                em.all = 1;
            em.reverse = on;
            break;
        case 6:
            origin = on;
            address(1, 1);
            break;
        case 7: em.wrap = on; break;
        case 25: em.hidden = !on; break;
        case 1004: insert = on; break;
        case 1020: em.newline = on; break;
        }
}

static void sgr(void)
{
    int i;
    for (i = 0; i < npar; i++)
        switch (par[i]) {
        case 0: attr = 0; break;
        case 1: attr |= EA_BOLD; break;
        case 4: attr |= EA_UNDER; break;
        case 5: attr |= EA_BLINK; break;
        case 7: attr |= EA_REVERSE; break;
        case 22: attr &= ~EA_BOLD; break;
        case 24: attr &= ~EA_UNDER; break;
        case 25: attr &= ~EA_BLINK; break;
        case 27: attr &= ~EA_REVERSE; break;
        }
}

/** @brief The end of a CSI sequence. */
static void csi(int c)
{
    int n = par[0] ? par[0] : 1, r = em.row, i;
    unsigned o;
    char s[16], *p;
    if (strange || private && c != 'h' && c != 'l')
        return;
    switch (c) {
    case 'A': go(r >= top && r - n < top ? top : r - n, em.col); break;
    case 'B': go(r <= bottom && r + n > bottom ? bottom : r + n, em.col); break;
    case 'C': go(r, n > em.cols ? em.cols : em.col + n); break;
    case 'D': go(r, em.col - n); break;
    case 'H':
    case 'f': address(n, npar > 1 && par[1] ? par[1] : 1); break;
    case 'J':
        erase(par[0], 1);
        if (par[0] == 2)                /* (3.1's goes home; programs clear so) */
            address(1, 1);
        break;
    case 'K': erase(par[0], 0); break;
    case 'L':
    case 'M':
        if (r < top || r > bottom)
            break;
        if (n > bottom - r + 1)
            n = bottom - r + 1;
        if (c == 'L')
            down(r, bottom, n);
        else
            up(r, bottom, n);
        go(r, 0);
        break;
    case 'P':
        o = offset(line_of(r));
        for (i = em.col; i < em.cols; i++) {
            int from = n < em.cols - i ? i + n : -1;
            chars[o + i] = (TBYTE)(from < 0 ? ' ' : chars[o + from]);
            attrs[o + i] = (TBYTE)(from < 0 ? 0 : attrs[o + from]);
        }
        touch(r);
        pending = 0;
        break;
    case 'c':
        if (!par[0])
            answer("\033[?1;2c");
        break;
    case 'g':
        if (par[0] == 0)
            tabs[em.col] = 0;
        else if (par[0] == 3)
            for (i = 0; i < EM_MAXCOLS; i++)
                tabs[i] = 0;
        break;
    case 'h': mode(1); break;
    case 'l': mode(0); break;
    case 'm': sgr(); break;
    case 'n':
        if (par[0] == 5)
            answer("\033[0n");
        else if (par[0] == 6) {
            p = s;
            *p++ = 033, *p++ = '[';
            p = digits(p, em.row + 1 - (origin ? top : 0));
            *p++ = ';';
            p = digits(p, em.col + 1);
            *p++ = 'R';
            em_reply(s, (int)(p - s));
        }
        break;
    case 'r':
        i = npar > 1 && par[1] && par[1] <= EM_ROWS ? par[1] : EM_ROWS;
        if (n < i) {
            top = n - 1;
            bottom = i - 1;
            address(1, 1);
        }
        break;
    }
}

/** @brief A character after ESC, of a VT-100. */
static void escape(int c)
{
    switch (c) {
    case '[':
        state = CSI;
        npar = 1;
        par[0] = private = strange = 0;
        return;
    case '#': state = HASH; return;
    case '(': state = SET0; return;
    case ')': state = SET1; return;
    case '*': case '+': case ' ': case '%': state = SKIP; return;
    case 'D': index_down(); break;
    case 'E': em.col = 0; index_down(); break;
    case 'M': index_up(); break;
    case 'H': tabs[em.col] = 1; break;
    case '7': save(); break;
    case '8': restore(); break;
    case '=': em.app_keypad = 1; break;
    case '>': em.app_keypad = 0; break;
    case 'Z': answer("\033[?1;2c"); break;
    case 'c': em_reset(); break;
    }
    state = GROUND;
}

/** @brief ESC # and a digit: the line's size; 8 fills the screen with E. */
static void hash(int c)
{
    int r, i;
    unsigned o;
    if (c == '8') {
        for (r = 0; r < EM_ROWS; r++) {
            blank_row(r);
            o = offset(line_of(r));
            for (i = 0; i < em.cols; i++)
                chars[o + i] = 'E';
        }
        go(0, 0);
    } else if (c >= '3' && c <= '6') {
        sizes[place(line_of(em.row))] = (TBYTE)(c == '3' ? EL_TOP : c == '4' ? EL_BOTTOM : c == '5' ? EL_NORMAL : EL_WIDE);
        touch(em.row);
        go(em.row, em.col);
    }
}

/** @brief A character after ESC, of a VT-52. */
static void escape52(int c)
{
    state = GROUND;
    switch (c) {
    case 'A': go(em.row - 1, em.col); break;
    case 'B': go(em.row + 1, em.col); break;
    case 'C': go(em.row, em.col + 1); break;
    case 'D': go(em.row, em.col - 1); break;
    case 'F': charset[0] = '0'; break;
    case 'G': charset[0] = 'B'; break;
    case 'H': go(0, 0); break;
    case 'I': index_up(); break;
    case 'J': erase(0, 1); break;
    case 'K': erase(0, 0); break;
    case 'Y': state = ROW; break;
    case 'Z': answer("\033/Z"); break;
    case '=': em.app_keypad = 1; break;
    case '>': em.app_keypad = 0; break;
    case '<': em_kind(EM_VT100); break;
    }
}

/** @brief A control character. @return 0: nothing to it */
static int control(int c)
{
    switch (c) {
    case 0x07: em.bells++; break;
    case 0x08: go(em.row, em.col - 1); break;
    case 0x09: tab(); break;
    case 0x0B:
    case 0x0C:
        if (em.kind == EM_TTY)
            break;
    case 0x0A:
        if (em.newline)
            em.col = 0;
        index_down();
        break;
    case 0x0D:
        go(em.row, 0);
        if (em.crlf)
            index_down();
        break;
    case 0x0E:
    case 0x0F:
        if (em.kind == EM_VT100)
            shift = c == 0x0E;
        break;
    case 0x18:
    case 0x1A: state = GROUND; break;
    case 0x1B:
    case 0x9B: state = ESCAPE; break;
    case 0x7F: break;
    default: return c < 0x20;
    }
    return 1;
}

/**
 * @brief Takes what has come.
 * @return how many bytes: less than n when em.want_cols has been set, which
 *         is to be seen to first
 */
int em_put(const TBYTE TFAR *s, int n)
{
    int i, c;
    for (i = 0; i < n && !em.want_cols; i++) {
        c = s[i];
        if (control(c))
            continue;
        switch (state) {
        case GROUND:
            print(c);
            break;
        case ESCAPE:
            if (em.kind == EM_VT100)
                escape(c);
            else if (em.kind == EM_VT52)
                escape52(c);
            else                        /* (a plain terminal leaves out this one too) */
                state = GROUND;
            break;
        case CSI:
            if (c >= '0' && c <= '9') {
                if (par[npar - 1] < 1000)
                    par[npar - 1] = par[npar - 1] * 10 + c - '0';
            } else if (c == ';') {
                if (npar < MAXPAR)
                    par[npar++] = 0;
                else
                    strange = 1;
            } else if (c == '?')
                private = 1;
            else if (c < 0x40)
                strange = 1;
            else {
                state = GROUND;
                csi(c);
            }
            break;
        case HASH:
            state = GROUND;
            hash(c);
            break;
        case SET0:
        case SET1:
            charset[state == SET1] = c == '0' || c == '2' ? '0' : c == 'A' ? 'A' : 'B';
            state = GROUND;
            break;
        case ROW:
            yrow = c - 32;
            state = COL;
            break;
        case COL:
            state = GROUND;
            go(yrow >= 0 && yrow < EM_ROWS ? yrow : em.row, c - 32);
            break;
        default:
            state = GROUND;
        }
    }
    return i;
}

/* ---- ISO 646: seven bits with a country's letters in the places of some
   signs, here as Windows' characters ---- */

static const char places[] = "#@[\\]^`{|}~";
static const TBYTE sets[10][12] = {
    { 0xA3, '@', '[', '\\', ']', '^', '`', '{', '|', '}', '~' },            /* United Kingdom */
    { '#', '@', 0xC6, 0xD8, 0xC5, '^', '`', 0xE6, 0xF8, 0xE5, '~' },        /* Denmark, Norway */
    { '#', '@', 0xC4, 0xD6, 0xC5, 0xDC, 0xE9, 0xE4, 0xF6, 0xE5, 0xFC },     /* Finland */
    { 0xA3, 0xE0, 0xB0, 0xE7, 0xA7, '^', '`', 0xE9, 0xF9, 0xE8, 0xA8 },     /* France */
    { '#', 0xE0, 0xE2, 0xE7, 0xEA, 0xEE, 0xF4, 0xE9, 0xF9, 0xE8, 0xFB },    /* French Canada */
    { '#', 0xA7, 0xC4, 0xD6, 0xDC, '^', '`', 0xE4, 0xF6, 0xFC, 0xDF },      /* Germany */
    { 0xA3, 0xA7, 0xB0, 0xE7, 0xE9, '^', 0xF9, 0xE0, 0xF2, 0xE8, 0xEC },    /* Italy */
    { 0xA3, 0xA7, 0xA1, 0xD1, 0xBF, '^', '`', 0xB0, 0xF1, 0xE7, '~' },      /* Spain */
    { '#', 0xC9, 0xC4, 0xD6, 0xC5, 0xDC, 0xE9, 0xE4, 0xF6, 0xE5, 0xFC },    /* Sweden */
    { 0xF9, 0xE0, 0xE9, 0xE7, 0xEA, 0xEE, 0xF4, 0xE4, 0xF6, 0xFC, 0xFB },   /* Switzerland */
};

/** @brief A character from the line in Windows' set. @param set 0 none, 1 to 10 */
int em_national_in(int set, int c)
{
    int i;
    if (set >= 1 && set <= 10)
        for (i = 0; places[i]; i++)
            if (c == places[i])
                return sets[set - 1][i];
    return c;
}

/** @brief One typed, for the line. */
int em_national_out(int set, int c)
{
    int i;
    if (set >= 1 && set <= 10 && c >= 0x80)
        for (i = 0; places[i]; i++)
            if (c == sets[set - 1][i])
                return places[i];
    return c;
}
