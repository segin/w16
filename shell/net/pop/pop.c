/**
 * @file pop.c
 * @brief NETPOP.EXE: the network's window for DOS, what Windows for
 * Workgroups 3.11's NET START POPUP is: drives and printers connected from inside
 * any program that shows text (ARCHITECTURE.md 15.29). Ctrl+Alt+N, or
 * another letter.
 *   NETPOP /K:LETTER    stays resident
 *   NETPOP /R           shows it at once, and ends
 *   NETPOP /U           ends the one that is there
 * Exit codes: 0; 3 there is one already; 5 there is none; 6 a later program
 * has its interrupts; 7 nobody is logged on, or there is no network.
 */
#include <bios.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../net.h"
#include "../lan.h"

extern void far hook(void);
extern unsigned char hot_scan, pending, my_number;
extern unsigned char far *indos;
extern unsigned my_psp;
extern unsigned _WCNEAR _STACKTOP;      /* the end of all data */

/* ---- the screen ---- */

static unsigned far *screen;            /* 80 x 25, a letter and its colour each */
static unsigned below[80 * 25];         /* what was there before */
static int mono;

/* colours: on a colour screen, on one without */
enum { C_BOX, C_TITLE, C_HINT, C_FOCUS, C_FIELD, C_ERROR };
static const unsigned char colours[2][6] = { { 0x17, 0x70, 0x3F, 0x31, 0x30, 0x4F }, { 0x07, 0x70, 0x70, 0x70, 0x70, 0x70 } };

static unsigned colour(int what) { return (unsigned)colours[mono][what] << 8; }

static void put(int x, int y, unsigned how, const char *s, int width)
{
    unsigned far *p = screen + y * 80 + x;
    while (width-- > 0) *p++ = how | (*s ? (unsigned char)*s++ : ' ');
}

/** @brief A box with a title above it and a line of keys below. */
static void box(int x, int y, int w, int h, const char *title, unsigned how)
{
    static char line[81];
    int i;
    memset(line, 0xCD, 80);
    put(x, y, colour(C_TITLE), title, w);
    for (i = 1; i < h; i++) {
        put(x, y + i, how, i == 1 || i == h - 1 ? line : "", w);
        put(x, y + i, how, i == 1 ? "\xC9" : i == h - 1 ? "\xC8" : "\xBA", 1);
        put(x + w - 1, y + i, how, i == 1 ? "\xBB" : i == h - 1 ? "\xBC" : "\xBA", 1);
    }
}

static unsigned long ticks(void) { return *(volatile unsigned long far *)MK_FP(0x40, 0x6C); }

static void beep(void)
{
    union REGS r;
    r.x.ax = 0x0E07;
    r.x.bx = 0;
    int86(0x10, &r, &r);
}

static void cursor(int x, int y)
{
    union REGS r;
    r.h.ah = 2;
    r.h.bh = 0;
    r.h.dh = y;
    r.h.dl = x;
    int86(0x10, &r, &r);
}

/* ---- controls ---- */

enum { BUTTON, EDIT, SECRET, CHECK, LIST };
struct control { unsigned char kind, x, y, w, h; int key; int id; const char *label; };   /* key: the letter with Alt; label's ~ before it */

static char fields[4][34];              /* the edit fields' texts, by id - 100 */
static int checked;
#define LINES 48
static char lines[2][LINES][70];        /* the lists' lines, by id - 200 */
static int nlines[2], chosen[2], first[2];

enum { ESCAPE = 0, HELP = 1, TIME = 2 };

static void draw(const struct control *c, int focus)
{
    static char t[82];
    unsigned how = colour(focus ? C_FOCUS : C_BOX);
    int i, k;
    switch (c->kind) {
    case BUTTON:
        sprintf(t, "[%-*s]", c->w - 2, c->label);
        put(c->x, c->y, how, t, c->w);
        break;
    case CHECK:
        sprintf(t, "[%c] %s", checked ? 'X' : ' ', c->label);
        put(c->x, c->y, how, t, c->w);
        break;
    case EDIT: case SECRET:
        put(c->x - strlen(c->label), c->y, colour(C_BOX), c->label, strlen(c->label));
        strcpy(t, fields[c->id - 100]);
        if (c->kind == SECRET) memset(t, '*', strlen(t));
        put(c->x, c->y, colour(focus ? C_FIELD : C_TITLE), t, c->w);
        if (focus) cursor(c->x + strlen(t), c->y);
        break;
    case LIST:
        k = c->id - 200;
        if (chosen[k] >= nlines[k]) chosen[k] = nlines[k] ? nlines[k] - 1 : 0;
        if (chosen[k] < first[k]) first[k] = chosen[k];
        if (chosen[k] >= first[k] + c->h) first[k] = chosen[k] - c->h + 1;
        for (i = 0; i < c->h; i++) {
            int n = first[k] + i;
            put(c->x, c->y + i, n < nlines[k] && n == chosen[k] ? colour(focus ? C_FOCUS : C_TITLE) : colour(C_BOX), n < nlines[k] ? lines[k][n] : "", c->w);
        }
        break;
    }
    if (c->kind != EDIT && c->kind != SECRET && focus) cursor(0, 25);
}

/** @brief Alt and a letter as INT 16h gives them: the key's place */
static int alt_letter(int code)
{
    static const char rows[] = "QWERTYUIOP\0\0\0\0ASDFGHJKL\0\0\0\0\0ZXCVBNM";
    int n = (code >> 8) - 16;
    return code & 0xFF || n < 0 || n >= sizeof rows - 1 ? 0 : rows[n];
}

/**
 * @brief Waits for something to be done in a window.
 * @param focus where the cursor is, kept for the next time
 * @param n how many controls @param most 0, or after how many ticks without a key TIME comes
 * @return a button's id, ESCAPE, HELP, TIME; a list's or a check box's when it has changed
 */
static int run(const struct control *c, int n, int *focus, int most)
{
    int i, code, k;
    unsigned long from = ticks();
    char *t;
    for (i = 0; i < n; i++) draw(c + i, i == *focus);
    draw(c + *focus, 1);
    for (;;) {
        union REGS r;
        while (!_bios_keybrd(_KEYBRD_READY)) {
            int86(0x28, &r, &r);        /* (others may work meanwhile) */
            if (most && ticks() - from > most) return TIME;
        }
        code = _bios_keybrd(_KEYBRD_READ);
        from = ticks();
        if ((code & 0xFF) == 27) return ESCAPE;
        if (code == 0x3B00) return HELP;
        if (code == 0x0F09 || code == 0x0F00) {
            draw(c + *focus, 0);
            *focus = (*focus + (code & 0xFF ? 1 : n - 1)) % n;
            draw(c + *focus, 1);
            continue;
        }
        if ((k = alt_letter(code)) != 0) {
            for (i = 0; i < n && c[i].key != k; i++) ;
            if (i == n) { beep(); continue; }
            draw(c + *focus, 0);
            draw(c + (*focus = i), 1);
            if (c[i].kind == BUTTON) return c[i].id;
            if (c[i].kind == CHECK) { checked = !checked; draw(c + i, 1); return c[i].id; }
            continue;
        }
        c += *focus;
        k = code & 0xFF;
        switch (c->kind) {
        case BUTTON:
            if (k == '\r' || k == ' ') return c->id;
            break;
        case CHECK:
            if (k == ' ') { checked = !checked; draw(c, 1); return c->id; }
            break;
        case EDIT: case SECRET:
            t = fields[c->id - 100];
            i = strlen(t);
            if (k == '\b') { if (i) t[i - 1] = 0; }
            else if (k >= ' ' && i < c->w - 1) { t[i] = c->kind == EDIT ? toupper(k) : k; t[i + 1] = 0; }
            else if (k == '\r') return c->id;
            else beep();
            draw(c, 1);
            break;
        case LIST:
            i = chosen[c->id - 200];
            switch (code >> 8) {
            case 0x48: i--; break;
            case 0x50: i++; break;
            case 0x49: i -= c->h; break;
            case 0x51: i += c->h; break;
            case 0x47: i = 0; break;
            case 0x4F: i = LINES; break;
            default: if (k == '\r') return c->id + 100; beep();
            }
            if (i >= nlines[c->id - 200]) i = nlines[c->id - 200] - 1;
            if (i < 0) i = 0;
            if (i != chosen[c->id - 200]) { chosen[c->id - 200] = i; draw(c, 1); return c->id; }
        }
        c -= *focus;
    }
}

/* ---- messages ---- */

static const struct { int number; const char *text; } known[] = {
    { 3, "This connection is not there." }, { 5, "Access is denied." }, { 15, "There is no such drive: LASTDRIVE= in CONFIG.SYS may have to be higher." },
    { 50, "The network cannot do that." }, { 51, "The computer does not answer." }, { 53, "There is no computer with this name." },
    { 54, "The network is busy." }, { 55, "What was connected is no longer there." }, { 65, "Access is denied." },
    { 66, "A drive needs a directory, a port a printer." }, { 67, "The computer shares nothing with this name." }, { 71, "The computer has as many connections as it takes." },
    { 85, "This drive or port is in use." }, { 86, "The password is not right." }, { 87, "The path is \\\\COMPUTER\\NAME." }, { 121, "The computer took too long." },
    { 2141, "This computer gives no lists." }, { 2150, "There is no such printer." }, { 2151, "The print job is no longer there." },
    { 2250, "This connection is not there." }, { 2401, "Files are open on it: close them first." }, { 2404, "It is in use." }, { ERR_NO_LIST, "Nobody keeps a list of the computers now." }
};

/** @brief A window with a text, lines broken at blanks; any key ends it. */
static void message(int x, int y, int w, int h, const char *title, unsigned how, const char *text)
{
    static unsigned under[80 * 20];
    static char line[80];
    int i, n, k;
    for (i = 0; i < h + 1; i++) _fmemcpy(under + i * w, screen + (y + i) * 80 + x, w * 2);
    box(x, y, w, h, title, how);
    put(x, y + h, colour(C_HINT), "Esc=Back", w);
    for (i = 2; *text && i < h - 1; i++) {
        for (n = 0, k = 0; text[n] && text[n] != '\n' && n < w - 4; n++) if (text[n] == ' ') k = n;
        if (text[n] && text[n] != '\n' && k) n = k;
        memcpy(line, text, n);
        line[n] = 0;
        put(x + 2, y + i, how, line, w - 4);
        text += n;
        if (*text == ' ' || *text == '\n') text++;
    }
    cursor(0, 25);
    _bios_keybrd(_KEYBRD_READ);
    for (i = 0; i < h + 1; i++) _fmemcpy(screen + (y + i) * 80 + x, under + i * w, w * 2);
}

static void error(int e)
{
    static char title[24];
    int i;
    for (i = 0; i < sizeof known / sizeof *known && known[i].number != e; i++) ;
    sprintf(title, "Error %d", e);
    message(14, 7, 52, 7, title, colour(C_ERROR), i < sizeof known / sizeof *known ? known[i].text : "The network reports this number.");
}

static void help(void)
{
    message(4, 5, 72, 16, "Help", colour(C_BOX),
        "Tab and Shift+Tab go from field to field, Alt and a letter straight to one.\n"
        "Up and Down choose in a list, Space marks a box, Enter presses a button, Esc goes back.\n\n"
        "Connect: the drive (or the port's number) and the path, \\\\COMPUTER\\NAME; Browse shows what there is.\n"
        "Disconnect: ends the connection chosen in the list.\n"
        "Reconnect at startup: the connection comes back at the next logon.\n"
        "Show Printers, Show Disks: the other kind. Show Queue: what waits at the connected printers.\n");
}

/** @brief Asks for a password. @return 0: no */
static int ask_for(const char *path)
{
    static const struct control c[] = { { SECRET, 10, 8, 15, 1, 'P', 103, "" }, { BUTTON, 52, 8, 10, 1, 'O', 10, "OK" }, { BUTTON, 63, 8, 10, 1, 'C', ESCAPE, "Cancel" } };
    static unsigned under[80 * 8];
    static char t[72];
    int i, focus = 0;
    for (i = 0; i < 7; i++) _fmemcpy(under + i * 71, screen + (4 + i) * 80 + 6, 142);
    sprintf(t, "The password for %s:", path);
    box(6, 4, 71, 7, "Password", colour(C_BOX));
    put(8, 6, colour(C_BOX), t, 66);
    fields[3][0] = 0;
    do i = run(c, 3, &focus, 0); while (i == HELP);
    if (i == 103) i = 10;
    {
        int k;
        for (k = 0; k < 7; k++) _fmemcpy(screen + (4 + k) * 80 + 6, under + k * 71, 142);
    }
    return i == 10;
}

/* ---- connections that come back: CONNECT.DAT ---- */

static int lasting(const char *local, const char *remote, int add)
{
    static char name[96], all[50][40], one[40];
    unsigned n = 0, i, k;
    int f;
    computer_info(INFO_ROOT, name, 80);
    if (!*name) return 50;
    if (name[strlen(name) - 1] != '\\') strcat(name, "\\");
    strcat(name, "CONNECT.DAT");
    if (!_dos_open(name, 0, &f)) { _dos_read(f, all, sizeof all, &n); _dos_close(f); }
    n /= 40;
    memset(one, 0, sizeof one);
    strcpy(one, local);
    if (one[1] != ':') strcat(one, ":");
    strncpy(one + 9, remote, 30);
    for (i = 0; i < 40; i++) one[i] ^= 0xAA;
    for (i = 0, k = 0; i < n; i++) if (memcmp(all[i], one, 9)) memmove(all[k++], all[i], 40);
    if (add && k < 50) memcpy(all[k++], one, 40);
    if (_dos_creat(name, 0, &f)) return 5;
    _dos_write(f, all, k * 40, &n);
    _dos_close(f);
    return 0;
}

/* ---- the windows ---- */

static void busy_note(int y) { put(2, y, colour(C_HINT), "One moment...", 55); }

/** @brief The computers and what they share. @return 1: one was chosen, its name is the path now */
static int browse(int printers)
{
    static const struct control c[] = { { LIST, 4, 7, 68, 6, 'S', 200, "" }, { LIST, 4, 14, 68, 5, 'D', 201, "" },
        { BUTTON, 40, 19, 10, 1, 'O', 10, "OK" }, { BUTTON, 51, 19, 10, 1, 'C', ESCAPE, "Cancel" }, { BUTTON, 62, 19, 10, 1, 'H', HELP, "Help" } };
    static char group[24], server[24];
    struct item *t;
    int n, i, e, what, focus = 0, shown = -1;
    busy_note(23);
    computer_info(INFO_WORKGROUP, group, sizeof group);
    nlines[0] = nlines[1] = chosen[0] = chosen[1] = first[0] = first[1] = 0;
    e = list_computers(group, 0xFFFFFFFF, &t, &n);
    _fmemcpy(screen + 23 * 80, below + 23 * 80, 160);
    if (e) { error(e); return 0; }
    for (i = 0; i < n && i < LINES; i++) sprintf(lines[0][i], "\\\\%-17s%.44s", t[i].name, t[i].text);
    nlines[0] = i;
    box(2, 4, 72, 17, "Browse", colour(C_BOX));
    put(4, 6, colour(C_BOX), printers ? "Show shared printers on" : "Show shared directories on", 40);
    put(4, 13, colour(C_BOX), printers ? "Shared printers" : "Shared directories", 40);
    put(2, 21, colour(C_HINT), "Esc=Back  Tab=Next Field  Up or Down=Select Item", 72);
    for (;;) {
        what = run(c, 5, &focus, shown == chosen[0] ? 0 : 15);
        if (what == ESCAPE) return 0;
        if (what == HELP) { help(); continue; }
        if (what == TIME && nlines[0]) {        /* the choice stays for a moment: what does this one share? */
            shown = chosen[0];
            strncpy(server, lines[0][shown], sizeof server - 1);
            server[strcspn(server, " ")] = 0;
            nlines[1] = chosen[1] = first[1] = 0;
            if (!(e = list_shares(server, &t, &n)))
                for (i = 0; i < n && nlines[1] < LINES; i++)
                    if (t[i].kind == printers && t[i].name[strlen(t[i].name) - 1] != '$')
                        sprintf(lines[1][nlines[1]++], "%-14s%.50s", t[i].name, t[i].text);
            if (e) sprintf(lines[1][nlines[1]++], "(error %d)", e);
        }
        if ((what == 10 || what == 301) && nlines[1] && shown >= 0 && lines[1][chosen[1]][0] != '(') {
            sprintf(fields[1], "%s\\%s", server, lines[1][chosen[1]]);
            fields[1][strcspn(fields[1], " ")] = 0;
            return 1;
        }
    }
}

static unsigned job_numbers[LINES];
static char job_servers[LINES][20];

static const char *queue_server;

static int add_queue(const struct queue *q, void *port)
{
    static const char *const states[] = { "Active", "Held", "Error", "Being deleted" }, *const jobs[] = { "Waiting", "Held", "Spooling", "Printing" };
    int i;
    if (nlines[0] < LINES) {
        job_numbers[nlines[0]] = 0;
        sprintf(lines[0][nlines[0]++], "%s: %-19s%8s%s", (char *)port, q->name, "", states[q->status & 3]);
    }
    for (i = 0; i < q->njobs && nlines[0] < LINES; i++) {
        job_numbers[nlines[0]] = q->jobs[i].number;
        strncpy(job_servers[nlines[0]], queue_server, 19);
        sprintf(lines[0][nlines[0]++], "  %-22s%5u   %-9s%8lu", q->jobs[i].user, q->jobs[i].number, jobs[q->jobs[i].status & 3], q->jobs[i].size);
    }
    return 0;
}

static void queues(void)
{
    static const struct control c[] = { { LIST, 4, 6, 52, 10, 'L', 200, "" }, { BUTTON, 57, 6, 10, 1, 'O', ESCAPE, "OK" }, { BUTTON, 57, 8, 10, 1, 'P', JOB_PAUSE, "Pause" },
        { BUTTON, 57, 9, 10, 1, 'R', JOB_RESUME, "Resume" }, { BUTTON, 57, 10, 10, 1, 'D', JOB_DELETE, "Delete" }, { BUTTON, 57, 12, 10, 1, 'H', HELP, "Help" } };
    static struct use u;
    static char server[128];
    int i, what = TIME, focus = 0, e;
    char *p;
    chosen[0] = first[0] = 0;
    box(2, 3, 66, 14, "Print Queue", colour(C_BOX));
    put(4, 5, colour(C_BOX), "Printer/User             ID   Status       Size", 52);
    put(2, 17, colour(C_HINT), "Esc=Back  Tab=Next Field  Up or Down=Select Item", 66);
    for (;;) {
        if (what == TIME) {
            nlines[0] = 0;
            for (i = 0; !use_get(i, &u); i++) {
                if (u.type != 3) continue;
                strcpy(server, u.remote);
                if (!(p = strchr(server + 2, '\\'))) continue;
                *p = 0;
                queue_server = server;
                if ((e = list_queues(server, p + 1, add_queue, u.local)) != 0 && nlines[0] < LINES) {
                    job_numbers[nlines[0]] = 0;
                    sprintf(lines[0][nlines[0]++], "%s: %.30s (error %d)", u.local, u.remote, e);
                }
            }
            if (!nlines[0]) { job_numbers[0] = 0; strcpy(lines[0][nlines[0]++], "No port is connected to a printer."); }
        }
        what = run(c, 6, &focus, 60);
        if (what == ESCAPE) return;
        if (what == HELP) help();
        if (what >= JOB_DELETE && what <= JOB_RESUME) {
            if (!job_numbers[chosen[0]]) { beep(); continue; }
            if ((e = job_change(job_servers[chosen[0]], job_numbers[chosen[0]], what)) != 0) error(e);
            what = TIME;
        }
    }
}

enum { B_CONNECT = 10, B_BROWSE, B_DISCONNECT, B_EXIT, B_OTHER, B_QUEUE };

static const struct control disks[] = {
    { EDIT, 11, 2, 2, 1, 'V', 100, "Drive: " }, { EDIT, 11, 3, 32, 1, 'P', 101, "Path:  " }, { CHECK, 3, 4, 30, 1, 'R', 120, "Reconnect at startup" },
    { LIST, 4, 8, 38, 6, 'U', 200, "" }, { BUTTON, 44, 2, 12, 1, 'C', B_CONNECT, "Connect" }, { BUTTON, 44, 3, 12, 1, 'B', B_BROWSE, "Browse" },
    { BUTTON, 44, 4, 12, 1, 'D', B_DISCONNECT, "Disconnect" }, { BUTTON, 44, 5, 12, 1, 'X', B_EXIT, "Exit" }, { BUTTON, 44, 6, 12, 1, 'H', HELP, "Help" },
    { BUTTON, 41, 0, 16, 1, 'S', B_OTHER, "Show Printers" } };
static const struct control printers_[] = {
    { EDIT, 14, 2, 2, 1, 'T', 100, "Port: LPT" }, { EDIT, 11, 3, 32, 1, 'P', 101, "Path:  " }, { CHECK, 3, 4, 30, 1, 'R', 120, "Reconnect at startup" },
    { LIST, 4, 8, 38, 6, 'U', 200, "" }, { BUTTON, 44, 2, 12, 1, 'C', B_CONNECT, "Connect" }, { BUTTON, 44, 3, 12, 1, 'B', B_BROWSE, "Browse" },
    { BUTTON, 44, 4, 12, 1, 'D', B_DISCONNECT, "Disconnect" }, { BUTTON, 44, 5, 12, 1, 'X', B_EXIT, "Exit" }, { BUTTON, 44, 6, 12, 1, 'H', HELP, "Help" },
    { BUTTON, 41, 0, 16, 1, 'S', B_OTHER, "Show Disks" }, { BUTTON, 44, 8, 12, 1, 'Q', B_QUEUE, "Show Queue" } };

/** @brief The connections of a kind into the list; the first free drive or port into its field */
static void fill(int printers)
{
    static struct use u;
    int i;
    nlines[0] = 0;
    for (i = 0; !use_get(i, &u) && nlines[0] < LINES; i++)
        if (*u.local && (u.type == 3) == printers) sprintf(lines[0][nlines[0]++], "%s: is %.31s", printers ? u.local : (u.local[1] = 0, u.local), u.remote);
    if (!printers) for (i = 'D'; i < 'Z' && drive_kind(i) != DRIVE_NONE; i++) ;
    else for (i = '1'; i < '9'; i++) {
        static char port[] = "LPT1";
        port[3] = i;
        if (!use_find(port, &u)) break;
    }
    fields[0][0] = i;
    fields[0][1] = 0;
}

static int connect(int printers)
{
    static char local[8], pw[16];
    int e;
    if (!fields[0][0] || printers && !isdigit(fields[0][0]) || !printers && !isalpha(fields[0][0])) return 15;
    if (fields[1][0] != '\\' || fields[1][1] != '\\' || !strchr(fields[1] + 2, '\\')) return 87;
    sprintf(local, printers ? "LPT%c" : "%c:", fields[0][0]);
    if (!printers && drive_kind(fields[0][0]) != DRIVE_NONE) return 85;
    e = use_add(local, fields[1], "");
    while (e == 5 || e == 86 || e == 65 || e == 2203) {
        if (!ask_for(fields[1])) return 0;
        strcpy(pw, fields[3]);
        if ((e = use_add(local, fields[1], strupr(pw))) != 0) e = use_add(local, fields[1], fields[3]);
        memset(pw, 0, sizeof pw);
        memset(fields[3], 0, sizeof fields[3]);
        if (e == 86) error(e);
    }
    if (!e) { e = lasting(local, fields[1], checked); fields[1][0] = 0; }
    return e;
}

static int disconnect(int printers)
{
    static char local[8];
    int e;
    if (!nlines[0]) return 2250;
    sprintf(local, "%.*s", printers ? 4 : 1, lines[0][chosen[0]]);
    if (!printers) strcat(local, ":");
    if (!(e = use_delete(local, 1))) lasting(local, "", 0);
    return e;
}

/** @brief The first window, until it is left */
static void connections(void)
{
    static int printers;
    int focus = 0, what, e, i;
    checked = 1;
    fields[1][0] = 0;
    for (;;) {
        const struct control *c = printers ? printers_ : disks;
        for (i = 0; i < 25; i++) _fmemcpy(screen + i * 80, below + i * 80, 160);
        box(0, 0, 57, 16, printers ? "Printer Connections" : "Disk Connections", colour(C_BOX));
        put(12, 7, colour(C_BOX), "Current connections", 24);
        put(0, 16, colour(C_HINT), "Esc=Exit  Tab=Next Field  Up or Down=Select Item  F1=Help", 57);
        fill(printers);
        do what = run(c, printers ? 11 : 10, &focus, 0); while (what == 120 || what == 200);
        e = 0;
        if (what == 100 || what == 101 || what == B_CONNECT) e = connect(printers);
        else if (what == B_BROWSE) { if (browse(printers)) e = connect(printers); }
        else if (what == B_DISCONNECT) e = disconnect(printers);
        else if (what == B_OTHER) { printers = !printers; focus = 0; fields[1][0] = 0; }
        else if (what == B_QUEUE) queues();
        else if (what == HELP) help();
        else if (what == B_EXIT || what == ESCAPE) return;
        if (e) error(e);
    }
}

static int __far fails(unsigned a, unsigned b, unsigned __far *c) { (void)a; (void)b; (void)c; return _HARDERR_FAIL; }
static void __interrupt __far nothing_at_all(void) { }

/** @brief The key was pressed and it is time: everything the program had is kept meanwhile. */
void __far pop_up(void)
{
    static union REGS r;
    static struct SREGS s;
    static unsigned psp, dta_o, dta_s, where, shape;
    static void (__interrupt __far *old1b)(), (__interrupt __far *old23)();
    static unsigned long old24;
    static char name[24];
    unsigned char far *mode = MK_FP(0x40, 0x49);
    if (*mode != 2 && *mode != 3 && *mode != 7) return;        /* (text of 80 columns only) */
    mono = *mode == 7;
    screen = MK_FP(mono ? 0xB000 : 0xB800, *(unsigned far *)MK_FP(0x40, 0x4E));
    _fmemcpy(below, screen, sizeof below);
    r.h.ah = 3;
    r.h.bh = 0;
    int86(0x10, &r, &r);
    where = r.x.dx;
    shape = r.x.cx;
    r.h.ah = 0x51;
    intdos(&r, &r);
    psp = r.x.bx;
    r.h.ah = 0x2F;
    segread(&s);
    intdosx(&r, &r, &s);
    dta_o = r.x.bx;
    dta_s = s.es;
    if (_dos_getvect(0x33)) { r.x.ax = 2; int86(0x33, &r, &r); }
    r.h.ah = 0x50;
    r.x.bx = my_psp;
    intdos(&r, &r);
    old1b = _dos_getvect(0x1B);
    old23 = _dos_getvect(0x23);
    old24 = (unsigned long)_dos_getvect(0x24);
    _dos_setvect(0x1B, nothing_at_all);
    _dos_setvect(0x23, nothing_at_all);
    _harderr(fails);
    r.h.ah = 1;
    r.x.cx = 0x0607;
    int86(0x10, &r, &r);
    (void)name;
    connections();
    _dos_setvect(0x1B, old1b);
    _dos_setvect(0x23, old23);
    _dos_setvect(0x24, (void (__interrupt __far *)())old24);
    r.h.ah = 0x50;
    r.x.bx = psp;
    intdos(&r, &r);
    segread(&s);
    s.ds = dta_s;
    r.h.ah = 0x1A;
    r.x.dx = dta_o;
    intdosx(&r, &r, &s);
    _fmemcpy(screen, below, sizeof below);
    r.h.ah = 1;
    r.x.cx = shape;
    int86(0x10, &r, &r);
    r.h.ah = 2;
    r.h.bh = 0;
    r.x.dx = where;
    int86(0x10, &r, &r);
    if (_dos_getvect(0x33)) { r.x.ax = 1; int86(0x33, &r, &r); }
}

/* ---- loading and unloading ---- */

/** @brief The number INT 2Fh finds one with, 0: none is there */
static int loaded(void)
{
    union REGS r;
    unsigned n;
    for (n = 0xC0; n <= 0xFF; n++) {
        r.x.ax = n << 8;
        r.x.bx = r.x.cx = r.x.dx = 0;
        int86(0x2F, &r, &r);
        if (r.h.al == 0xFF && r.x.cx == 0x73EE && r.x.dx == 0x7A47) return n;
    }
    return 0;
}

int main(int argc, char **argv)
{
    static const char scans[] = "\x1E\x30\x2E\x20\x12\x21\x22\x23\x17\x24\x25\x26\x32\x31\x18\x19\x10\x13\x1F\x14\x16\x2F\x11\x2D\x15\x2C";
    union REGS r;
    struct SREGS s;
    unsigned n;
    int what = argc > 1 && argv[1][0] == '/' ? toupper(argv[1][1]) : 0;
    r.h.ah = 0x34;
    segread(&s);
    intdosx(&r, &r, &s);
    indos = MK_FP(s.es, r.x.bx);
    my_psp = _psp;
    if (what == 'U') {
        if (!(n = loaded())) return 5;
        r.x.ax = n << 8 | 0x10;
        r.x.bx = 0;
        int86(0x2F, &r, &r);
        if (!r.x.bx) return 6;
        segread(&s);
        s.es = r.x.bx;
        r.h.ah = 0x49;
        intdosx(&r, &r, &s);
        return 0;
    }
    if (!redirector_version()) return 7;
    if (what == 'R') { pop_up(); return 0; }
    if (loaded()) return 3;
    if (what == 'K' && argv[1][2] && isalpha(argv[1][3])) hot_scan = scans[toupper(argv[1][3]) - 'A'];
    for (n = 0xC9; n < 0xFF; n++) {     /* a number nobody has */
        r.x.ax = n << 8;
        int86(0x2F, &r, &r);
        if (!r.h.al) break;
    }
    my_number = n;
    hook();
    segread(&s);
    s.es = *(unsigned far *)MK_FP(_psp, 0x2C);
    r.h.ah = 0x49;
    intdosx(&r, &r, &s);
    segread(&s);
    _dos_keep(0, s.ds - _psp + (_STACKTOP + 15 >> 4));
    return 0;
}
