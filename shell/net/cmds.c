/**
 * @file cmds.c
 * @brief NET.EXE: CONFIG, USE, VIEW, TIME and PRINT, for a redirector that is
 * running already (ARCHITECTURE.md 15.27).
 */
#include <conio.h>
#include <ctype.h>
#include <dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "lan.h"

/** @brief A line across the screen */
static void line(void)
{
    static char t[81];
    memset(t, 0xC4, 79);
    t[79] = '\n';
    say("%s", t);
}

/** @brief Is the input the keyboard? (NUL is a device, too.) */
static int is_keyboard(void)
{
    union REGS r;
    r.x.ax = 0x4400;
    r.x.bx = 0;
    intdos(&r, &r);
    return !r.x.cflag && (r.x.dx & 0x81) == 0x81;
}

static int read_one(char *c)
{
    unsigned n;
    return !_dos_read(0, c, 1, &n) && n == 1;
}

/** @brief The next character of the input: nothing is read ahead, so that a line and a
 * password can follow each other in a file. A line's end is '\n'. @return EOF at its end */
static int next_char(void)
{
    static char after_cr;
    char c;
    while (read_one(&c)) {
        if (c == '\n' && after_cr) { after_cr = 0; continue; }
        after_cr = c == '\r';
        return c == '\r' ? '\n' : c == 26 ? EOF : (unsigned char)c;
    }
    return EOF;
}

int read_line(char *to, int size)
{
    int c, n = 0;
    fflush(stdout);
    while ((c = next_char()) != '\n' && c != EOF)
        if (n < size - 1) to[n++] = c;
    to[n] = 0;
    new_line();
    return n || c != EOF;
}

int ask(int otherwise, const char *form, const char *a, const char *b, const char *c)
{
    static char answer[80];
    int i;
    for (i = 0; i < 5; i++) {
        say(form, a, b, c);
        say("%s", otherwise ? " (Y/N) [Y]:" : " (Y/N) [N]:");
        if (!read_line(answer, sizeof answer) || !*answer) return otherwise;
        if (toupper(*answer) == 'Y') return 1;
        if (toupper(*answer) == 'N') return 0;
        say("This is an invalid response.\n");
    }
    return -1;
}

void ask_password(char *to, const char *form, const char *a)
{
    int n = 0, c, keyboard = is_keyboard();
    say(form, a);
    fflush(stdout);
    while ((c = keyboard ? getch() : next_char()) != '\r' && c != '\n' && c != EOF) {
        if (c == 3) exit(255);
        if (c == '\b' && keyboard) {
            if (n) { n--; fputs("\b \b", stdout); }
        } else if (n < 14) {
            to[n++] = c;
            if (keyboard) putchar('*');
        }
        fflush(stdout);
    }
    to[n] = 0;
    say("\n");
}

/* ---- CONFIG ---- */

int config(void)
{
    static char name[24], root[80], group[24];
    int v = redirector_version();
    computer_info(INFO_COMPUTER, name, sizeof name);
    strcpy(root, ini_dir());            /* (the basic redirector does not know it) */
    if (strlen(root) > 3) root[strlen(root) - 1] = 0;
    computer_info(INFO_WORKGROUP, group, sizeof group);
    say("%-31s\\\\%s\n", "Computer name", name);
    say("%-31s%s\n\n", "User name", user());
    say("%-31s%s\n", "Software version", "3.11");
    say("%-31s%d.%02d\n", "Redirector version", v / 100, v % 100);
    say("%-31s%s\n\n", "Workstation root directory", root);
    say("%-31s%s\n", "Workgroup", group);
    return 0;
}

/* ---- VIEW ---- */

/** @brief The workgroup that is meant: the option's or this computer's */
static const char *workgroup(void)
{
    static char group[24];
    if (given[O_WORKGROUP]) strncpy(group, given[O_WORKGROUP], sizeof group - 1);
    else computer_info(INFO_WORKGROUP, group, sizeof group);
    return strupr(group);
}

int view(void)
{
    struct item *t;
    int n, i, shown = 0, e;
    if (nwords) {
        strupr(words[0]);
        if ((e = list_shares(words[0], &t, &n)) != 0) return e;
        say("\nShared resources at %s\n", words[0]);
        for (i = 0; i < n; i++) {
            if (!*t[i].name || t[i].name[strlen(t[i].name) - 1] == '$' || t[i].kind > 1) continue;
            if (!shown++) { say("%-13s%-13s%s\n", "Sharename", "Type", "Comment"); line(); }
            say("%-13s%-13s%s\n", t[i].name, t[i].kind ? "Print" : "Disk", t[i].text);
        }
        if (!shown) { say("\n"); return nothing(); }
        return 0;
    }
    if ((e = list_computers(workgroup(), 0xFFFFFFFF, &t, &n)) != 0) return e;
    if (!n) return ERR_NO_LIST;
    say("Servers available in workgroup %s.\n", workgroup());
    say("%-23s%s\n", "Server Name", "Remark");
    line();
    for (i = 0; i < n; i++) say("\\\\%-21s%s\n", t[i].name, t[i].text);
    return 0;
}

/* ---- TIME ---- */

/** @brief Date and time as the country in CONFIG.SYS writes them */
static char *written(char *to, const struct clock *c)
{
    static unsigned char country[64];
    union REGS r;
    struct SREGS s;
    char *p = to;
    unsigned hour = c->hour;
    segread(&s);
    s.ds = FP_SEG(country);
    r.x.ax = 0x3800;
    r.x.dx = FP_OFF(country);
    int86x(0x21, &r, &r, &s);
    if (r.x.cflag) { memset(country, 0, sizeof country); country[11] = '/'; country[13] = ':'; }
    if (country[0] == 2) p += sprintf(p, "%u%c%02u%c%02u", c->year, country[11], c->month, country[11], c->day);
    else p += sprintf(p, "%u%c%02u%c%u", country[0] ? c->day : c->month, country[11], country[0] ? c->month : c->day, country[11], c->year);
    if (country[17] & 1) sprintf(p, " %u%c%02u", hour, country[13], c->minute);
    else sprintf(p, " %u%c%02u%s", hour % 12 ? hour % 12 : 12, country[13], c->minute, hour < 12 ? "AM" : "PM");
    return to;
}

int show_time(void)
{
    static char server[24], there[40], here[40];
    struct clock c;
    struct item *t;
    struct dosdate_t d;
    struct dostime_t h;
    int n, e, yes;
    if (nwords) strncpy(server, strupr(words[0]), sizeof server - 1);
    else {
        if ((e = list_computers(workgroup(), 0x20, &t, &n)) == ERR_NOT_SUPPORTED) return e;
        if (e || !n) return ERR_NO_TIME;
        sprintf(server, "\\\\%s", t->name);
    }
    if ((e = remote_clock(server, &c)) != 0) return e;
    say("Current time at %s is %s\n", server, written(there, &c));
    if (!given[O_SET]) return 0;
    if (!given[O_YES]) {
        struct clock own;
        _dos_getdate(&d);
        _dos_gettime(&h);
        own.year = d.year; own.month = d.month; own.day = d.day;
        own.hour = h.hour; own.minute = h.minute;
        yes = ask(1, "The clock on the local machine is currently set at %s.\n"
                     "Do you want to set the local machine's clock to match %s?", written(here, &own), server, "");
        if (yes < 0) return ERR_NO_ANSWER;
        if (!yes) return DONE;
        if ((e = remote_clock(server, &c)) != 0) return e;     /* (the answer may have taken its time) */
    }
    d.year = c.year; d.month = c.month; d.day = c.day;
    h.hour = c.hour; h.minute = c.minute; h.second = c.second; h.hsecond = c.hundredth;
    if (_dos_settime(&h) || _dos_setdate(&d)) return 87;
    return 0;
}

/* ---- PRINT ---- */

static const char *state(unsigned status)
{
    static const char *const main_states[] = { "Waiting", "Held in queue", "Spooling", "Printing" };
    if ((status & 3) == 3) {
        if (status & 0x10) return "Error";
        if (status & 0x40) return "Intervention required";
        if (status & 0x20) return "Offline";
        if (status & 0x80) return "Paused";
        if (status & 0x100) return "Out of paper";
    }
    return main_states[status & 3];
}

static int show_queue(const struct queue *q, void *headed)
{
    static const char *const states[] = { "Queue Active", "Queue held", "Queue error", "Queue being deleted" };
    static char name[24];
    int i;
    if (!*(int *)headed) {
        *(int *)headed = 1;
        say("%-29s%-11s%-16s%s\n", "Name", "Job #", "Size", "Status");
        line();
    }
    sprintf(name, "%s Queue", q->name);
    say("%-21s%8u %-5s%21s*%s*\n", name, q->njobs, q->njobs == 1 ? "job" : "jobs", "", states[q->status & 3]);
    for (i = 0; i < q->njobs; i++)
        say("     %-23s%6u%10lu%12s%s\n", q->jobs[i].user, q->jobs[i].number, q->jobs[i].size, "", state(q->jobs[i].status));
    return 0;
}

struct search { unsigned number; int found; };

static int show_job(const struct queue *q, void *with)
{
    struct search *s = with;
    struct job *j;
    for (j = q->jobs; j < q->jobs + q->njobs; j++)
        if (j->number == s->number) {
            s->found = 1;
            say("\nPrint job detail\n\n");
            say("%-20s%u\n", "Job #", j->number);
            say("%-20s%s\n", "Printer", q->name);
            say("%-20s%s\n", "Status", state(j->status));
            say("%-20s%lu\n", "Size", j->size);
            say("%-20s%s\n", "Submitting user", j->user);
            say("%-20s%s\n", "Notify", j->notify);
            say("%-20s%s\n", "Job data type", j->kind);
            say("%-20s%s\n", "Job parameters", j->parameters);
            say("%-20s%s\n", "Additional info", j->comment);
            return 1;
        }
    return 0;
}

int print(void)
{
    static char server[128];
    static struct use u;
    char *queue = NULL, *p;
    int e, headed = 0;
    if (*words[0] == '\\') strncpy(server, words[0], sizeof server - 1);
    else {
        if (!use_find(port_name(words[0]), &u)) return ERR_NO_CONNECTION;
        strcpy(server, u.remote);
    }
    strupr(server);
    if ((p = strchr(server + 2, '\\')) != NULL) { *p = 0; queue = p + 1; }
    if (nwords == 2) {
        struct search s;
        unsigned long number = strtoul(words[1], NULL, 10);
        if (number > 0xFFFF) return ERR_NO_JOB;
        s.number = number;
        s.found = 0;
        if (given[O_PAUSE] || given[O_RESUME] || given[O_DELETE])
            return job_change(server, s.number, given[O_DELETE] ? JOB_DELETE : given[O_PAUSE] ? JOB_PAUSE : JOB_RESUME);
        e = list_queues(server, queue, show_job, &s);
        return e ? e : s.found ? 0 : ERR_NO_JOB;
    }
    /* (the heading comes with the first queue, so that an error has none) */
    {
        struct search none;
        none.number = 0;
        none.found = 0;
        if ((e = list_queues(server, queue, show_job, &none)) != 0) return e;
    }
    say("\nPrinter queues at %s\n\n", server);
    e = list_queues(server, queue, show_queue, &headed);
    return e ? e : headed ? 0 : nothing();
}

/* ---- connections that last: CONNECT.DAT, 40 bytes each, every byte with AAh ---- */

#define MOST 50

struct lasting { char local[9], remote[31]; };
static struct lasting kept[MOST];
static int nkept;

static char *lasting_file(void)
{
    static char name[96];
    sprintf(name, "%sCONNECT.DAT", ini_dir());
    return name;
}

static void read_lasting(void)
{
    FILE *f = fopen(lasting_file(), "rb");
    int i;
    nkept = 0;
    if (!f) return;
    nkept = fread(kept, sizeof *kept, MOST, f);
    fclose(f);
    for (i = 0; i < nkept * sizeof *kept; i++) ((char *)kept)[i] ^= 0xAA;
    for (i = 0; i < nkept; i++) kept[i].local[8] = kept[i].remote[30] = 0;
}

static int write_lasting(void)
{
    FILE *f = fopen(lasting_file(), "wb");
    int i, ok;
    if (!f) return 5;
    for (i = 0; i < nkept * sizeof *kept; i++) ((char *)kept)[i] ^= 0xAA;
    ok = fwrite(kept, sizeof *kept, nkept, f) == nkept;
    for (i = 0; i < nkept * sizeof *kept; i++) ((char *)kept)[i] ^= 0xAA;
    return fclose(f) || !ok ? 5 : 0;
}

/** @brief The name a connection has in the file: a port's ends with a colon there. */
static char *lasting_name(const char *local)
{
    static char name[16];
    return strcat(strcpy(name, local), local[1] == ':' ? "" : ":");
}

/** @brief Takes a connection out of the list. @return was it in it? */
static int forget(const char *local)
{
    int i;
    for (i = 0; i < nkept; i++)
        if (!stricmp(kept[i].local, lasting_name(local))) {
            memmove(kept + i, kept + i + 1, (--nkept - i) * sizeof *kept);
            return 1;
        }
    return 0;
}

static void keep(const char *local, const char *remote)
{
    forget(local);
    if (nkept == MOST || strlen(remote) > 30) return;
    memset(kept + nkept, 0, sizeof *kept);
    strcpy(kept[nkept].local, lasting_name(local));
    strcpy(kept[nkept++].remote, remote);
}

static int lasting_on(void)
{
    static char value[16];
    return !setting("network", "reconnect", value, sizeof value) || is_yes(value);
}

static int persistent(void)
{
    const char *v = given[O_PERSISTENT];
    static struct use u;
    int i;
    if (begins(v, strlen(v), "LIST")) {
        read_lasting();
        say("\nPersistent connections are %s\n\n", lasting_on() ? "enabled" : "disabled");
        if (!nkept) return nothing();
        say("%-16s%s\n", "Local name", "Remote name");
        line();
        for (i = 0; i < nkept; i++) {
            if (kept[i].local[1] != ':') kept[i].local[strcspn(kept[i].local, ":")] = 0;
            say("%-16s%s\n", kept[i].local, kept[i].remote);
        }
        return 0;
    }
    if (begins(v, strlen(v), "SAVE")) {
        nkept = 0;
        for (i = 0; !use_get(i, &u); i++)
            if (*u.local) keep(u.local, u.remote);
        return write_lasting();
    }
    if (begins(v, 2, "CLEAR") || begins(v, strlen(v), "CLR")) { nkept = 0; return write_lasting(); }
    return write_setting("network", "reconnect", is_yes(v) ? "yes" : "no");
}

void restore_uses(void)
{
    static struct lasting old[MOST];
    static struct use u;
    static char password[20], local[16];
    int i, n, e, yes, gone = 0;
    read_lasting();
    memcpy(old, kept, sizeof old);
    for (i = 0, n = nkept; i < n; i++) {
        strcpy(local, old[i].local);
        if (local[1] != ':') local[strcspn(local, ":")] = 0;
        say("    Connecting %s to %s.", local, old[i].remote);
        if (local[1] == ':' && drive_kind(*local) == DRIVE_LOCAL) {
            say("    Drive %s exists locally.\n", local);
            e = 85;
        } else {
            saved_password(old[i].remote, password, sizeof password);
            e = use_find(local, &u) ? 85 : use_add_later(local, old[i].remote, password);
            if (!e) { say("    %s connected to %s.\n", local, old[i].remote); continue; }
            say("\n    Cannot reconnect %s to %s (Error %d).\n", local, old[i].remote, e);
        }
        if (given[O_YES]) continue;
        if (i + 1 < n && e != 85 && ask(1, "    Do you want to continue restoring connections?", "", "", "") != 1) break;
        yes = ask(0, "    Do you wish to continue connecting %s to %s\n    in future logon attempts?", local, old[i].remote, "");
        if (!yes) gone |= forget(local);
    }
    memset(password, 0, sizeof password);
    if (gone) write_lasting();
}

/* ---- USE ---- */

static const char *use_state(int status)
{
    static const char *const states[] = { "OK", "Paused", "Disconnected", "Error", "Connecting", "Reconnecting" };
    return states[status < 0 || status > 5 ? 3 : status];
}

static int show_uses(void)
{
    static struct use u;
    int i, e;
    for (i = 0; !(e = use_get(i, &u)); i++) {
        if (!i) { say("\n%-16s%-16s%s\n", "Status", "Local name", "Remote name"); line(); }
        say("%-16s%-16s%s\n", use_state(u.status), u.local, u.remote);
    }
    return e != 18 ? e : i ? 0 : nothing();
}

static int show_use(const char *name)
{
    static struct use u;
    int e = use_info(name, &u);
    if (e) return e;
    say("%-18s%s\n", "Local name", u.local);
    say("%-18s%s\n", "Remote name", u.remote);
    say("%-18s%s\n", "Resource type", u.type == 3 ? "Print" : "Disk");
    say("%-18s%s\n", "Status", use_state(u.status));
    if (u.opens >= 0) {
        say("%-18s%d\n", "# Opens", u.opens);
        say("%-18s%d\n", "# Connections", u.connections);
    }
    return 0;
}

static int is_refused(int e) { return e == 86 || e == 5 || e == 65 || e == 2403; }

/** @brief Connects, with the password as it was typed too, and asks for one when it is refused. */
static int connect(const char *local, const char *remote, const char *password)
{
    static char given_one[40], upper[40];
    int e;
    *given_one = 0;
    if (password && (!strcmp(password, "?") || !strcmp(password, "*")))
        ask_password(given_one, "%s", "Type the password for the shared resource:");
    else if (password) {
        if (strlen(password) > 14) return 2203;
        strcpy(given_one, password);
    }
    strupr(strcpy(upper, given_one));
    e = use_add(local, remote, upper);
    if (is_refused(e) && strcmp(upper, given_one)) { e = use_add(local, remote, given_one); strcpy(upper, given_one); }
    if (is_refused(e) && !password && saved_password(remote, given_one, 15)) {
        if (!(e = use_add(local, remote, given_one))) return 0;
        *upper = 0;
    }
    if (!is_refused(e)) {
        if (!e) save_password(remote, upper, use_was_for_server());
        return e;
    }
    say("\nThe password is invalid for %s.\n", remote);
    ask_password(given_one, "Type the password for %s:", remote);
    strupr(strcpy(upper, given_one));
    e = use_add(local, remote, upper);
    if (is_refused(e) && strcmp(upper, given_one)) { e = use_add(local, remote, given_one); strcpy(upper, given_one); }
    if (!e) save_password(remote, upper, use_was_for_server());
    return e;
}

/** @brief Ends one connection, or asks first when it is in use. */
static int disconnect(const char *name)
{
    static struct use u;
    int e = use_info(name, &u), yes;
    if (e) return e;
    if (u.opens > 0 && !given[O_YES]) {
        yes = ask(0, "There are open files on the connection.\nDo you want to continue this operation?", "", "", "");
        if (yes < 0) return ERR_NO_ANSWER;
        if (!yes) return DONE;
    }
    e = use_delete(name, 2);
    if (e == 2404 && !given[O_YES]) {
        yes = ask(0, "The device is being used by an active process.\nDo you want to continue this operation?", "", "", "");
        if (yes < 0) return ERR_NO_ANSWER;
        if (!yes) return DONE;
    }
    if (e == 2404 || e == 2401) e = use_delete(name, 3);
    return e;
}

static int delete_all(void)
{
    static struct use u;
    int i = 0, e, bad = 0;
    while (!use_get(i, &u))
        if ((e = use_delete(*u.local ? u.local : u.remote, 3)) != 0) { bad = e; i++; }
    read_lasting();
    if (nkept) { nkept = 0; write_lasting(); }
    return bad;
}

int use(void)
{
    static struct use u;
    char *local = "", *remote = NULL, *password = NULL;
    static char next[3];
    int i = 0, e, yes, any = 0;
    if (!*user() && (e = log_on(NULL, NULL)) != 0) return e;    /* (Microsoft's asks again and again) */
    if (!nwords) return given[O_PERSISTENT] ? persistent() : show_uses();
    if (*words[0] != '\\') { local = port_name(words[0]); i = 1; any = !strcmp(local, "*") || !strcmp(local, "?"); }
    if (i < nwords) remote = strupr(words[i++]);
    if (i < nwords) password = words[i];
    if (given[O_HOME]) {                /* the user's home directory, as the domain has it */
        static char domain[20], server[20], home[128];
        char *p;
        if (!*local || any || nwords > 1) return wrong_syntax();
        if (*given[O_HOME]) return ERR_NOT_SUPPORTED;
        if (!full_there()) return ERR_ONLY_FULL;
        if (!domain_checks()) return ERR_NOT_SUPPORTED;
        domain_name(domain);
        if ((e = find_domain(domain, NULL, server)) != 0) return e;
        if ((e = home_directory(server, user(), home, sizeof home)) != 0) return e;
        if (home[0] != '\\' || home[1] != '\\' || !(p = strchr(home + 2, '\\'))) return 3;    /* (none, or not on the network) */
        say("Your home directory is %s.\n", home);
        if ((p = strchr(p + 1, '\\')) != NULL) *p = 0;
        remote = strupr(home);
    }
    if (given[O_DELETE]) {
        if (any) return delete_all();
        if (!*local) return disconnect(remote);
        if ((e = disconnect(local)) != 0) return e;
        read_lasting();
        return forget(local) ? write_lasting() : 0;
    }
    if (!remote) return any ? wrong_syntax() : show_use(local);
    if (!strchr(remote + 2, '\\') || !strchr(remote + 2, '\\')[1]) return wrong_syntax();
    if (!*local) {
        if (!full_there()) return ERR_ONLY_FULL;
        if (!password && !(e = show_use(remote))) return 0;
        return connect("", remote, password);
    }
    if (any) {
        for (next[0] = 'C'; next[0] <= 'Z' && drive_kind(next[0]) != DRIVE_NONE; next[0]++) ;
        if (next[0] > 'Z') return ERR_NO_DRIVES;
        next[1] = ':';
        local = next;
    } else if (use_find(local, &u)) {
        if (given[O_NO]) return DONE;
        if (!given[O_YES]) {
            yes = ask(0, "%s is currently %s.\nThe local device name %s is already in use.\nDo you want to continue?", local, u.remote, local);
            if (yes < 0) return ERR_NO_ANSWER;
            if (!yes) return DONE;
        }
        if ((e = use_delete(local, 3)) != 0) return e;
    } else if (local[1] == ':' && drive_kind(*local) == DRIVE_LOCAL)
        return 85;
    if ((e = connect(local, remote, password)) != 0) return e;
    if (given[O_PERSISTENT] ? is_yes(given[O_PERSISTENT]) : lasting_on()) {
        read_lasting();
        keep(local, remote);
        write_lasting();
    }
    if (any) { say("%s connected to %s.\n", local, remote); return DONE; }
    return 0;
}
