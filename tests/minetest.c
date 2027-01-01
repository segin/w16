/* minetest - w16 Minesweeper's rules (shell/winmine/game.c) on the host:
 * make minetest. minetest FILE: a game replayed (boot-test case winmine) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../shell/winmine/game.h"

static MGAME g, before;
static long checks;
#define OK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s (seed %ld)\n", __LINE__, #c, round_); exit(1); } } while (0)
static long round_;

static int count(int bit)
{
    int x, y, n = 0;
    for (y = 1; y <= g.h; y++)
        for (x = 1; x <= g.w; x++)
            n += (g.c[y][x] & bit) != 0;
    return n;
}

static int mines_at(int x, int y)
{
    int i, j, n = 0;
    for (j = y - 1; j <= y + 1; j++)
        for (i = x - 1; i <= x + 1; i++)
            n += (i != x || j != y) && (g.c[j][i] & MG_MINE);
    return n;
}

/* what must always hold */
static void sound(void)
{
    int x, y, i, j, flags = 0;
    OK(count(MG_MINE) == g.mines);
    OK(count(MG_OPEN) == g.opened);
    for (y = 0; y < MG_MAXH + 2; y++)
        for (x = 0; x < MG_MAXW + 2; x++) {
            unsigned char c = g.c[y][x];
            if (!mg_inside(&g, x, y)) {
                OK(!c);
                continue;
            }
            flags += !(c & MG_OPEN) && (c & MG_LOW) == MG_FLAG;
            if (!(c & MG_OPEN))
                continue;
            OK(!(c & MG_MINE));
            OK((c & MG_LOW) == mines_at(x, y));
            if (!(c & MG_LOW) && !(round_ & 1))     /* all around it is open (no wrong flags in even rounds) */
                for (j = y - 1; j <= y + 1; j++)
                    for (i = x - 1; i <= x + 1; i++)
                        OK(!mg_inside(&g, i, j) || (g.c[j][i] & MG_OPEN));
        }
    OK(flags == g.flags);
    OK((g.state == MG_WON) == (g.state != MG_LOST && g.opened == g.w * g.h - g.mines));
    OK((g.state == MG_LOST) == (count(MG_BLOWN) > 0));
}

/* a game by the moves in a file (tests/scripts/input/winmine.play), the field
 * printed at each "see", as tests/mineplay.py reads it from a picture */
static int replay(const char *name)
{
    FILE *f = fopen(name, "r");
    char line[128], what[32], arg[64];
    unsigned long seed = 0;
    int x, y, r, c;
    while (f && fgets(line, sizeof line, f)) {
        x = y = 0;
        r = sscanf(line, "%31s %d %d", what, &x, &y);
        if (r < 1 || *what == ';')
            continue;
        if (!strcmp(what, "seed"))
            seed = (unsigned long)x, mg_new(&g, 8, 8, 10, &seed);
        else if (!strcmp(what, "new"))
            mg_new(&g, 8, 8, 10, &seed);
        else if (!strcmp(what, "open"))
            mg_open(&g, x, y);
        else if (!strcmp(what, "around"))
            mg_chord(&g, x, y);
        else if (!strcmp(what, "mark"))
            mg_mark(&g, x, y, 1);
        else if (!strcmp(what, "hold") && sscanf(line, "%*s %*d %*d %63s", arg) == 1)
            printf("held %s careful\n", arg);
        else if (!strcmp(what, "see") && sscanf(line, "%*s %63s", arg) == 1) {
            printf("%s: %d left, %s\n", arg, g.state == MG_WON ? 0 : g.mines - g.flags,
                   g.state == MG_WON ? "cool" : g.state == MG_LOST ? "dead" : "smile");
            for (y = 1; y <= g.h; y++, putchar('\n'))
                for (x = 1; x <= g.w; x++) {
                    c = g.c[y][x];
                    r = c & MG_LOW;
                    putchar(c & MG_OPEN ? '0' + r : c & MG_BLOWN ? '#' : g.state == MG_WON ? 'F'
                            : r == MG_FLAG ? (g.state == MG_LOST && !(c & MG_MINE) ? 'X' : 'F')
                            : g.state == MG_LOST && c & MG_MINE ? '*' : r == MG_QUERY ? '?' : '.');
                }
        }
    }
    return f == NULL;
}

int main(int argc, char **argv)
{
    static const int size[][3] = { {8,8,10}, {16,16,40}, {30,16,99}, {30,24,10}, {30,24,667}, {8,8,49}, {8,24,10}, {30,8,203} };
    unsigned long seed;
    long won = 0, lost = 0, moved = 0;
    int k, x, y, n;
    if (argc > 1)
        return replay(argv[1]);
    OK(mg_most(8, 8) == 49 && mg_most(30, 8) == 203 && mg_most(30, 24) == 667);
    for (round_ = 1; round_ <= 4000; round_++) {
        const int *s = size[round_ % 8];
        seed = round_;
        mg_new(&g, s[0], s[1], s[2], &seed);
        sound();
        /* the first cell: every kind of place, its mine moved */
        x = rand() % g.w + 1, y = rand() % g.h + 1;
        before = g;
        OK(mg_open(&g, x, y));
        OK(g.c[y][x] & MG_OPEN);
        moved += (before.c[y][x] & MG_MINE) != 0;
        OK(g.state != MG_LOST);
        sound();
        for (n = 0; g.state == MG_PLAYING && n < 3000; n++) {
            unsigned char c;
            x = rand() % g.w + 1, y = rand() % g.h + 1;
            c = g.c[y][x];
            k = rand() % 100;
            before = g;
            if (c & MG_OPEN) {
                int can = mg_can_chord(&g, x, y);
                OK(mg_chord(&g, x, y) == can);
                OK(can || !memcmp(&g, &before, sizeof g));
                OK(!mg_open(&g, x, y) && !mg_mark(&g, x, y, 1));
            } else if (k < 3 && (round_ & 1)) {         /* a careless player's flag */
                OK(mg_mark(&g, x, y, 1));
            } else if (c & MG_MINE) {
                if ((c & MG_LOW) != MG_FLAG)
                    OK(mg_mark(&g, x, y, k & 1));
            } else if ((c & MG_LOW) == MG_FLAG) {
                OK(!mg_open(&g, x, y) && !memcmp(&g, &before, sizeof g));
                OK(mg_mark(&g, x, y, k & 1));
                OK((g.c[y][x] & MG_LOW) == (k & 1 ? MG_QUERY : MG_BLANK));
            } else
                OK(mg_open(&g, x, y) && (g.c[y][x] & MG_OPEN));
            if (!(n & 15) || g.state != MG_PLAYING)
                sound();
        }
        won += g.state == MG_WON;
        lost += g.state == MG_LOST;
        before = g;
        if (g.state != MG_PLAYING) {
            OK(!mg_open(&g, 1, 1) && !mg_mark(&g, 1, 1, 1) && !mg_chord(&g, 1, 1));
            OK(!memcmp(&g, &before, sizeof g));
        }
        if (round_ % 10 == 0) {         /* a mine opened ends it */
            seed = round_;
            mg_new(&g, s[0], s[1], s[2], &seed);
            mg_open(&g, 1, 1);
            for (y = 1; y <= g.h && g.state == MG_PLAYING; y++)
                for (x = 1; x <= g.w && g.state == MG_PLAYING; x++)
                    if (g.c[y][x] & MG_MINE)
                        OK(mg_open(&g, x, y) && g.state == MG_LOST && g.c[y][x] & MG_BLOWN);
            sound();
        }
    }
    OK(won > 100 && lost > 100 && moved > 100);
    printf("minetest: %ld checks; %ld games won, %ld lost, %ld first mines moved\n", checks, won, lost, moved);
    return 0;
}
