/* termtest - w16 Terminal's parts without Windows (shell/terminal) on the
 * host: make termtest. termtest emul FILE: the screen against
 * tests/scripts/terminal/emul.txt. termtest noise: random input to it.
 * termtest xfer FILE: the transfers in xfer.txt; termtest loop: our two ends; termtest trm;
 * termtest mktrm FILE: a settings file */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../shell/terminal/emul.h"
/* proto.c is there twice, for both ends of a line: a_ and b_ */
#define PROTO(x) \
    extern PXSTATE x##_px; \
    void x##_begin(int, int, const char *, int, unsigned long); \
    int x##_step(const TBYTE *, int, unsigned long); \
    void x##_cancel(void);
#include "../shell/terminal/proto.h"
#include "../shell/terminal/trm.h"
PROTO(a)
PROTO(b)

static char said[256];
static int nsaid, fails, cases;
static TBYTE c1[EM_MAXCOLS * EM_MAXLINES], a1[EM_MAXCOLS * EM_MAXLINES], c2[sizeof c1], a2[sizeof a1];

void em_reply(const char *s, int n)
{
    memcpy(said + nsaid, s, n);
    nsaid += n;
}

/* \xNN and \\ taken out @return the length */
static int unescape(char *s)
{
    char *p = s, *q = s;
    unsigned v;
    while (*p) {
        if (*p == '\\' && p[1] == 'x' && sscanf(p + 2, "%2x", &v) == 1)
            *q++ = (char)v, p += 4;
        else {
            if (*p == '\\')
                p++;
            *q++ = *p++;
        }
    }
    *q = 0;
    return (int)(q - s);
}

static char name[64], want[EM_MAXLINES][EM_MAXCOLS + 1], input[1024], reply[64];
static int ninput, nreply, nlines;

static void check(void)
{
    int l, n, bad = 0, chunk;
    if (!*name)
        return;
    for (chunk = 1; chunk <= 2; chunk++) {      /* (at once and byte for byte) */
        int kind = em.kind;
        em_setup(c1, a1, 80, 100);
        em.wrap = 1;
        em_kind(kind);
        nsaid = 0;
        for (n = 0; n < ninput; )
            n += em_put((TBYTE *)input + n, chunk == 1 ? ninput - n : 1);
        if (em.used != nlines)
            printf("%s: %d lines, not %d\n", name, em.used, nlines), bad = 1;
        for (l = 0; l < em.used; l++) {
            char got[EM_MAXCOLS + 1];
            memcpy(got, em_chars(l), em.cols);
            for (n = em.cols; n && got[n - 1] == ' '; n--)
                ;
            got[n] = 0;
            if (strcmp(got, want[l]))
                printf("%s: line %d is \"%s\", not \"%s\"\n", name, l, got, want[l]), bad = 1;
        }
        if (nsaid != nreply || memcmp(said, reply, nsaid))
            printf("%s: another reply\n", name), bad = 1;
        em.kind = kind;
    }
    cases++;
    fails += bad;
}

static void emul_file(const char *file)
{
    FILE *f = fopen(file, "r");
    char line[1200], kind[16];
    int l, n;
    if (!f)
        exit(2);
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (sscanf(line, "case %63s %15s", said, kind) == 2) {
            check();
            strcpy(name, said);
            em.kind = !strcmp(kind, "tty") ? EM_TTY : !strcmp(kind, "vt52") ? EM_VT52 : EM_VT100;
            memset(want, 0, sizeof want);
            nlines = EM_ROWS;
            nreply = 0;
        } else if (!strncmp(line, "in ", 3))
            strcpy(input, line + 3), ninput = unescape(input);
        else if (!strncmp(line, "reply ", 6))
            strcpy(reply, line + 6), nreply = unescape(reply);
        else if (sscanf(line, "lines %d", &n) == 1)
            nlines = n;
        else if (sscanf(line, "line %d%n", &l, &n) == 1)
            strcpy(want[l], line + n + 1), unescape(want[l]);
    }
    fclose(f);
    check();
    printf("termtest: %d of %d screens as they must be\n", cases - fails, cases);
}

/* random bytes, sequences among them: nothing may be written outside, the
 * cursor stays on the screen */
static void noise(void)
{
    static const char *const bits[] = { "\033[", "\033#", "\033(0", "\033Y", "\033[?3h", "\033[?3l", "\033<", "\033[?2l",
        "\033[5;9r", "\033[r", "\033[20;24r", "\033[?6h", "\033M", "\033D", "\n\n\n", "\033[4h", "\033#6", "\033#5", "\r", "\t" };
    static const int sizes[][2] = { {80,25}, {132,25}, {80,399}, {132,399}, {80,100} };
    int round, i, n, k = 0;
    TBYTE b[64];
    TBYTE *c = c1, *a = a1;
    srand(1);
    em_setup(c, a, 80, 25);
    for (round = 0; round < 60000; round++) {
        n = 0;
        while (n < 40) {
            if (rand() % 3) {
                b[n++] = (TBYTE)(rand() % 4 ? 32 + rand() % 95 : rand());
            } else {
                const char *s = bits[rand() % (sizeof bits / sizeof *bits)];
                strcpy((char *)b + n, s);
                n += (int)strlen(s);
            }
        }
        em.wrap = rand() & 1;
        for (i = 0; i < n; i += em_put(b + i, n - i)) {
            if (em.want_cols) {
                c = c == c1 ? c2 : c1, a = a == a1 ? a2 : a1;
                em_resize(c, a, em.want_cols, em.lines);
                em.want_cols = 0;
            }
        }
        nsaid = 0;
        if (!(round & 1023)) {
            if (em.kind == EM_TTY || !(round & 4095))
                em_kind(round & 8192 ? EM_VT52 : EM_VT100);
            k = (k + 1) % 5;
            c = c == c1 ? c2 : c1, a = a == a1 ? a2 : a1;
            em_resize(c, a, sizes[k][0], sizes[k][1]);
        }
        if (em.row < 0 || em.row >= EM_ROWS || em.col < 0 || em.col >= em.cols || em.used < EM_ROWS || em.used > em.lines) {
            printf("noise: round %d: %d,%d in %d x %d\n", round, em.row, em.col, em.cols, em.used);
            fails++;
            return;
        }
        em_clean();
    }
    printf("termtest: %d rounds of noise\n", round);
}

/* ---- settings files ---- */

static TBYTE t[TRM_SIZE];
#define OK(c) do { if (!(c)) printf("line %d: %s\n", __LINE__, #c), fails++; } while (0)

static void settings(void)
{
    static const struct { int at; TBYTE was, is; } f1[] = { {0x580,2,0}, {0x596,0,'L'}, {0x597,0,'o'} };
    TBYTE old[TRM_OLDSIZE], d[TRM_SIZE];
    char s[64];
    unsigned i;
    trm_default(t, 1, 1);
    memcpy(d, t, sizeof d);
    OK(!memcmp(t, "DCS 3.30", 9) && t[0x3F] == 0x1A && trm_word(t, 0x40) == TRM_SIZE);
    OK(trm_word(t, T_BAUD) == 1200 && t[T_EMUL] == EM_VT100 && trm_word(t, T_BUFFER) == 100);
    OK(!strcmp((char *)t + T_MODEM + 2 * 32, "+++") && !strcmp((char *)t + T_MODEM + 9 * 32, "ATQ0V1E1S0=0"));
    trm_set_phone(t, "555-1234");
    for (i = 0; i < sizeof t; i++)
        OK(t[i] == (i >= 0x282 && i < 0x28A ? "555-1234"[i - 0x282] : d[i]));
    trm_set_phone(t, "0123456789012345678901234567890123456789");
    OK(t[0x2A1] == 0 && t[0x560] == '1' && !strcmp(trm_phone(t, s), "0123456789012345678901234567890123456789"));
    trm_default(t, 1, 1);
    trm_set_key(t, 0, 0, "Login", "user^M");
    for (i = 0; i < 3; i++)
        OK(d[f1[i].at] == f1[i].was && t[f1[i].at] == f1[i].is);
    OK(!strcmp((char *)t + 0x816, "user^M"));
    trm_set_key(t, 3, 7, "End", "x");
    OK(!strcmp((char *)t + 0x802, "End") && !strcmp((char *)t + 0xD6A, "x"));
    /* nonsense: every field is brought back into its range */
    srand(3);
    for (i = 0; i < 20000; i++) {
        t[rand() % sizeof t] = (TBYTE)rand();
        if (i % 50 == 0) {
            trm_mend(t);
            OK(trm_word(t, T_BUFFER) >= EM_MINLINES && trm_word(t, T_BUFFER) <= EM_MAXLINES);
            OK(t[T_EMUL] == EM_TTY || t[T_EMUL] == EM_VT52 || t[T_EMUL] == EM_VT100);
            OK(t[T_DATABITS] >= 0x16 && t[T_DATABITS] <= 0x19 && trm_word(t, T_COUNTRY) <= 10);
            OK(strlen(trm_phone(t, s)) < sizeof s && strlen((char *)t + T_TITLES) < 20);
        }
    }
    /* Windows/386's */
    memset(old, 0, sizeof old);
    old[0x0A] = 1, old[0x0C] = 1, old[0x14] = 50, old[0x16] = 0x60, old[0x17] = 9, old[0x18] = 1;
    old[0x1A] = 7, old[0x1E] = 2;
    strcpy((char *)old + 0x26, "12-34");
    trm_old(t, old, 1);
    OK(t[T_EMUL] == EM_VT52 && trm_word(t, T_BUFFER) == 50 && trm_word(t, T_BAUD) == 2400 && t[T_PORT] == 2);
    OK(!strcmp(trm_phone(t, s), "12-34"));
    printf("termtest: settings files\n");
}

/* ---- transfers ---- */

typedef struct { TBYTE line[4096]; int nline; TBYTE *file; int nfile, at; } END;
static END ends[2];

static void to_line(END *e, const TBYTE *s, int n)
{
    if (e->nline + n <= (int)sizeof e->line)
        memcpy(e->line + e->nline, s, n), e->nline += n;
}
static int from_file(END *e, TBYTE *s, int n)
{
    if (n > e->nfile - e->at)
        n = e->nfile - e->at;
    memcpy(s, e->file + e->at, n);
    e->at += n;
    return n;
}
static int to_file(END *e, const TBYTE *s, int n)
{
    memcpy(e->file + e->at, s, n);
    e->at += n;
    return 1;
}
void a_send(const TBYTE *s, int n) { to_line(&ends[0], s, n); }
int a_read(TBYTE *s, int n) { return from_file(&ends[0], s, n); }
int a_write(const TBYTE *s, int n) { return to_file(&ends[0], s, n); }
void b_send(const TBYTE *s, int n) { to_line(&ends[1], s, n); }
int b_read(TBYTE *s, int n) { return from_file(&ends[1], s, n); }
int b_write(const TBYTE *s, int n) { return to_file(&ends[1], s, n); }

static int hex(const char *s, TBYTE *b)
{
    int n = 0, k;
    unsigned v;
    while (sscanf(s, " %2x%n", &v, &k) == 1)
        b[n++] = (TBYTE)v, s += k;
    return n;
}

/* what 3.1's Terminal sent and received, again */
static void xfer_file(const char *name_)
{
    FILE *f = fopen(name_, "r");
    static char line[8192];
    static TBYTE mine[65536], want_[65536], got[2048];
    int n, k, nwant = 0, status = 0, runs = 0, bad = 0, i;
    unsigned long now = 0, at;
    double t;
    char proto[16], way[16];
    if (!f)
        exit(2);
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "run %63s %15s %15s", name, proto, way) == 3) {
            long here = ftell(f);
            runs++;
            bad = 0;
            now = 1000;
            nwant = status = 0;
            memset(&ends[0], 0, sizeof ends[0]);
            ends[0].file = mine;
            if (!strcmp(way, "send")) {         /* the file, out of what was sent */
                static TBYTE b[4096];
                char l2[8192];
                int all = 0, q;
                while (fgets(l2, sizeof l2, f) && strncmp(l2, "end", 3))
                    if (*l2 == '<') {
                        n = hex(l2 + 1, b);
                        if (*proto == 'x') {
                            if (n == 133)
                                memcpy(mine + all, b + 3, 128), all += 128;
                        } else if (b[3] == 'D')
                            for (q = 4; q < n - 2; q++) {
                                int c = b[q];
                                if (c == '#') {
                                    c = b[++q];
                                    if (c >= 63 && c <= 95)
                                        c ^= 64;
                                }
                                mine[all++] = (TBYTE)c;
                            }
                    }
                while (all && mine[all - 1] == 0x1A)
                    all--;
                ends[0].nfile = all;
                fseek(f, here, SEEK_SET);
            }
            a_begin(*proto == 'x' ? PX_XMODEM : PX_KERMIT, *way == 's', "SEND.BIN", 0, now);
        } else if (*line == '<') {
            nwant += hex(line + 1, want_ + nwant);
        } else if (sscanf(line, "%lf > %n", &t, &k) == 1 || !strncmp(line, "end", 3)) {
            int last = *line == 'e';
            at = last ? now : 1000 + (unsigned long)(t * 1000);
            n = last ? 0 : hex(line + k, got);
            /* until our side has sent as much, 0.8 s late at most */
            while (now < at + (ends[0].nline < nwant || last ? 800 : 0) && !status)
                status = a_step(0, 0, now += 50);
            if (ends[0].nline != nwant || memcmp(ends[0].line, want_, nwant)) {
                if (!bad++) {
                    printf("%s at %.2f s: sent", name, (now - 1000) / 1000.0);
                    for (i = 0; i < ends[0].nline; i++)
                        printf(" %02x", ends[0].line[i]);
                    printf("\nnot");
                    for (i = 0; i < nwant; i++)
                        printf(" %02x", want_[i]);
                    printf("\n");
                }
            }
            ends[0].nline = nwant = 0;
            if (last) {
                if (status != (strstr(line, "done") ? PX_DONE : PX_FAILED))
                    printf("%s: ends as %d\n", name, status), bad++;
                fails += bad != 0;
            } else if (!status)
                status = a_step(got, n, now);
        }
    }
    fclose(f);
    printf("termtest: %d of %d recorded transfers the same\n", runs - fails, runs);
}

/* our two ends, over a line that loses and changes bytes */
static void loop(void)
{
    static TBYTE data[20000], back[20600], pass[4096];
    int round, i, j, n, ra, rb, done = 0, gave_up = 0, calm = 0;
    unsigned long now;
    srand(7);
    for (round = 0; round < 600; round++) {
        int kermit = round & 1, seven = kermit && round & 2, noise = round % 3, len = round % 7 ? rand() % 3000 : rand() % 20000;
        if (round < 8)
            len = (round >> 1) * 128;   /* (none, whole blocks) */
        for (i = 0; i < len; i++)
            data[i] = (TBYTE)(rand() % 5 ? rand() : "\032#&\0\177"[rand() % 5]);
        if (!kermit && len)
            data[len - 1] = 1;          /* (XMODEM cannot tell a last 1Ah) */
        memset(ends, 0, sizeof ends);
        ends[0].file = data, ends[0].nfile = len;
        ends[1].file = back;
        now = 5;
        a_begin(kermit ? PX_KERMIT : PX_XMODEM, 1, "A.BIN", seven, now);
        b_begin(kermit ? PX_KERMIT : PX_XMODEM, 0, "", seven, now);
        ra = rb = PX_GOING;
        while ((ra == PX_GOING || rb == PX_GOING) && now < 40000000UL) {
            for (i = 0; i < 2; i++) {
                END *e = &ends[i];
                n = 0;
                for (j = 0; j < e->nline; j++) {
                    int c = e->line[j];
                    if (noise && rand() % 2000 == 0)
                        continue;
                    if (noise == 2 && rand() % 2000 == 0 && calm > 100) /* (one a packet: Kermit's check finds no more) */
                        c ^= 1 << rand() % 5, calm = 0;
                    calm++;
                    pass[n++] = (TBYTE)(seven ? c & 0x7F : c);
                }
                e->nline = 0;
                if (i)
                    ra = a_step(pass, n, now);
                else
                    rb = b_step(pass, n, now);
            }
            now += 50;
        }
        if (rb == PX_DONE && (ends[1].at != len || memcmp(data, back, len))) {
            printf("loop %d: %s, %d bytes: %d arrived, another file\n", round, kermit ? "Kermit" : "XMODEM", len, ends[1].at);
            fails++;
        } else if (rb != PX_DONE || ra != PX_DONE) {
            gave_up++;
            if (!noise)
                printf("loop %d: %s, %d bytes: ended as %d, %d\n", round, kermit ? "Kermit" : "XMODEM", len, ra, rb), fails++;
        } else
            done++;
    }
    printf("termtest: %d files sent and received whole, %d given up on a bad line\n", done, gave_up);
    if (gave_up > 30)
        fails++;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "emul")) {
        emul_file(argv[2]);
    } else if (argc == 2 && !strcmp(argv[1], "noise"))
        noise();
    else if (argc == 3 && !strcmp(argv[1], "xfer"))
        xfer_file(argv[2]);
    else if (argc == 3 && !strcmp(argv[1], "mktrm")) {      /* for boot-test case terminal */
        FILE *f = fopen(argv[2], "wb");
        trm_default(t, 1, 1);
        trm_put(t, T_BAUD, 9600);
        t[T_CHOSEN] = 0xFF;
        trm_set_phone(t, "555-1234");
        trm_set_key(t, 0, 0, "Login", "user^M^^");
        fwrite(t, 1, sizeof t, f);
        fails = fclose(f) != 0;
    } else if (argc == 2 && !strcmp(argv[1], "trm"))
        settings();
    else if (argc == 2 && !strcmp(argv[1], "loop"))
        loop();
    return fails != 0;
}
