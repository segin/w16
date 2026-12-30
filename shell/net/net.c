/**
 * @file net.c
 * @brief NET.EXE, the network's command for DOS: its command line, help,
 * version and errors as Windows for Workgroups 3.11's has them (ARCHITECTURE.md
 * 15.27). The commands for a redirector that is running are cmds.c's. What
 * starts, stops or logs on is handed to Microsoft's, when that is beside this
 * one as NETMS.EXE: w16 has no network for DOS of its own yet.
 */
#include <ctype.h>
#include <dos.h>
#include <io.h>
#include <process.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "lan.h"
#include "load.h"

#define WIDTH 79                        /* columns of a line */

/** @brief What may follow an option */
enum { V_NONE, V_TEXT, V_MAYBE, V_YESNO, V_LASTING };

struct option { const char *name; int id, value; };

#define YES { "YES", O_YES, V_NONE }
#define END { NULL, 0, 0 }

static const struct option o_none[] = { END }, o_yes[] = { YES, END },
    o_diag[] = { { "NAMES", O_NAMES, V_NONE }, { "STATUS", O_STATUS, V_NONE }, END },
    o_init[] = { { "DYNAMIC", O_DYNAMIC, V_NONE }, { "VERBOSE", O_VERBOSE, V_NONE }, END },
    o_logon[] = { { "DOMAIN", O_DOMAIN, V_TEXT }, { "WORKGROUP", O_DOMAIN, V_TEXT }, { "WRKGROUP", O_DOMAIN, V_TEXT },
        { "DISCONNECTED", O_DISCONNECTED, V_NONE }, { "SAVEPW", O_SAVEPW, V_YESNO }, { "SAVEPASSWORD", O_SAVEPW, V_YESNO }, YES, END },
    o_password[] = { { "DOMAIN", O_DOMAIN, V_TEXT }, { "WORKGROUP", O_DOMAIN, V_TEXT }, { "WRKGROUP", O_DOMAIN, V_TEXT }, YES, END },
    o_print[] = { { "PAUSE", O_PAUSE, V_NONE }, { "HOLD", O_PAUSE, V_NONE }, { "RESUME", O_RESUME, V_NONE },
        { "RELEASE", O_RESUME, V_NONE }, { "DELETE", O_DELETE, V_NONE }, YES, END },
    o_start[] = { { "LIST", O_LIST, V_NONE }, { "NOHIGH", O_NOHIGH, V_NONE }, { "VERBOSE", O_VERBOSE, V_NONE }, YES, END },
    o_time[] = { { "WORKGROUP", O_WORKGROUP, V_TEXT }, { "WRKGROUP", O_WORKGROUP, V_TEXT }, { "DOMAIN", O_WORKGROUP, V_TEXT },
        { "SET", O_SET, V_NONE }, YES, END },
    o_use[] = { { "DELETE", O_DELETE, V_NONE }, { "HOME", O_HOME, V_MAYBE }, { "PERSISTENT", O_PERSISTENT, V_LASTING },
        { "SAVEPW", O_SAVEPW, V_YESNO }, { "SAVEPASSWORD", O_SAVEPW, V_YESNO }, YES, { "NO", O_NO, V_NONE }, END },
    o_view[] = { { "WORKGROUP", O_WORKGROUP, V_TEXT }, { "WRKGROUP", O_WORKGROUP, V_TEXT }, { "DOMAIN", O_WORKGROUP, V_TEXT }, YES, END };

static const char *const yesno[] = { "YES", "ON", "NO", "OFF", NULL };
static const char *const lasting[] = { "YES", "ON", "NO", "OFF", "LIST", "SAVE", "CLEAR", "CLR", NULL };

/** @brief The command line, taken apart */
char *words[8];                         /* what is no option */
int nwords;
const char *given[O_COUNT];             /* an option's value, "" if it has none; NULL: not given */

static char tail[128];                  /* the command line as it was typed */
char own_dir[80];           /* this program's directory, with \ at its end */
static const char *command = "";        /* the command, for "For help, ..." */

static int column;                      /* where the next character goes */

/** @brief Prints text as it is, but breaks lines at a blank that would go past the last column. */
static void put(const char *s)
{
    static char word[WIDTH + 1];
    int n;
    while (*s) {
        if (*s == '\n') { putchar('\n'); column = 0; s++; continue; }
        for (n = 0; s[n] == ' '; n++) ;                 /* the blanks, and the word after them */
        while (s[n] && s[n] != ' ' && s[n] != '\n' && n < WIDTH) n++;
        memcpy(word, s, n);
        word[n] = 0;
        s += n;
        if (column + n > WIDTH) {
            putchar('\n');
            column = 0;
            n = strlen(strcpy(word, word + strspn(word, " ")));
        }
        fputs(word, stdout);
        column += n;
    }
}

void say(const char *form, ...)
{
    static char text[512];
    va_list a;
    va_start(a, form);
    vsnprintf(text, sizeof text, form, a);
    va_end(a);
    put(text);
}

void new_line(void) { column = 0; }

int nothing(void)
{
    say("There are no entries in the list.\n");
    return DONE;
}

/** @brief An error of the command line. @return ERR_SYNTAX */
static int wrong(const char *form, const char *what)
{
    say(form, what);
    say("\nFor help, type NET %s%s/?\n", command, *command ? " " : "");
    return ERR_SYNTAX;
}

int wrong_syntax(void) { return wrong("The syntax is incorrect.", ""); }

/** @brief The error with this number, or NULL */
static const struct error *find_error(int number)
{
    const struct error *e;
    for (e = errors; e->number; e++)
        if (e->number == number) return e;
    return NULL;
}

/** @brief Is a word an option's or a part of its beginning? */
int begins(const char *word, int length, const char *name)
{
    return length && length <= strlen(name) && !strnicmp(word, name, length);
}

int is_yes(const char *value)
{
    return *value == '1' || begins(value, strlen(value), "YES") || strlen(value) == 2 && !stricmp(value, "ON");
}

static int is_switch(const char *s) { return *s == '/' || *s == '-'; }

/** @brief Finds a value among those there are. */
static int is_one_of(const char *value, const char *const *list)
{
    int n = 0;
    const char *first = NULL;
    for (; *list; list++)
        if (begins(value, strlen(value), *list)) {
            if (first && begins("CL", 2, first) && begins("CL", 2, *list)) continue;    /* CLEAR and CLR are one */
            first = *list;
            n++;
        }
    return n == 1;
}

/** @brief Takes the words after the command apart. @param most words that are no options @return 0 or ERR_SYNTAX */
static int take_apart(int argc, char **argv, const struct option *options, int most)
{
    static char list[128];
    int i, length, found, different;
    const struct option *o, *match;
    const char *s, *value;
    for (i = 0; i < argc; i++) {
        s = argv[i];
        if (!is_switch(s)) {
            if (nwords == most) return wrong_syntax();
            words[nwords++] = argv[i];
            continue;
        }
        length = strcspn(++s, ":=");
        value = s[length] ? s + length + 1 : "";
        match = NULL;
        found = different = 0;
        list[0] = 0;
        for (o = options; o->name; o++)
            if (begins(s, length, o->name)) {
                if (found++) strcat(list, " | ");
                strcat(list, o->name);
                if (match && match->id != o->id) different = 1;
                match = o;
            }
        if (!match) {
            argv[i][1 + length] = 0;
            return wrong("The option \"%s\" is unknown.", s);
        }
        if (different) {
            argv[i][1 + length] = 0;
            say("Keyword %s is ambiguous.  ", s);
            return wrong("Use one of [ %s ].", list);
        }
        if (match->value == V_NONE ? s[length] != 0 : match->value == V_TEXT ? !*value :
            match->value == V_YESNO ? !is_one_of(value, yesno) : match->value == V_LASTING ? !is_one_of(value, lasting) : 0)
            return wrong("You used an option with an invalid value.", "");
        given[match->id] = value;
    }
    return 0;
}

/* ---- what is running ---- */

int device_there(const char *name)
{
    int f;
    if (_dos_open(name, 0, &f)) return 0;
    _dos_close(f);
    return 1;
}

/** @brief A network function that fails (carry) when nobody knows it: carry is set before.
 * @return is it done? */
extern int call_21(unsigned ax, unsigned bx, unsigned cx, void far *to);
#pragma aux call_21 = "push bp" "stc" "int 21h" "pop bp" "sbb ax,ax" "inc ax" \
    parm [ax] [bx] [cx] [es di] value [ax] modify exact [ax bx cx dx si di es];
extern int call_2f(unsigned ax, unsigned cx, void far *to);
#pragma aux call_2f = "push bp" "stc" "int 2Fh" "pop bp" "sbb ax,ax" "inc ax" \
    parm [ax] [cx] [es di] value [ax] modify exact [ax bx cx dx si di es];

static char answer[0x800];

/** @brief The full redirector (or Windows's own) answers for this workstation. */
int full_there(void) { return call_21(0x5F44, 0, sizeof answer, answer); }

/** @brief The basic one knows only who is logged on. */
int basic_there(void) { return call_2f(0x1180, 256, answer); }

/** @brief Is the pop-up loaded? It answers one of INT 2Fh's functions C0h to FFh. */
int popup_there(void)
{
    union REGS r;
    unsigned n;
    for (n = 0xC0; n <= 0xFF; n++) {
        r.x.ax = n << 8;
        r.x.bx = r.x.cx = r.x.dx = 0;
        int86(0x2F, &r, &r);
        if (r.h.al == 0xFF && r.x.cx == 0x73EE && r.x.dx == 0x7A47) return 1;
    }
    return 0;
}

/** @brief Is there NetBIOS over the network drivers for DOS? */
int netbeui_there(void)
{
    static unsigned char ncb[64];
    union REGS r;
    struct SREGS s;
    r.x.ax = 0xF001;                    /* (w16's answers when it is bound to a card) */
    r.x.bx = 0;
    int86(0x2F, &r, &r);
    if (!r.h.al) return 1;
    /* Microsoft's, which does not always answer that: NetBIOS on NDISHLP.SYS (3: no such command) */
    if (!_dos_getvect(0x5C) || !device_there("NDISHLP$")) return 0;
    memset(ncb, 0, sizeof ncb);
    ncb[0] = 0x7F;
    segread(&s);
    s.es = FP_SEG(ncb);
    r.x.bx = FP_OFF(ncb);
    r.x.ax = 0x100;
    int86x(0x5C, &r, &r, &s);
    return ncb[1] == 3;
}

int windows_there(void)
{
    union REGS r;
    r.x.ax = 0x1600;
    int86(0x2F, &r, &r);
    if (r.h.al && r.h.al != 0x80) return 1;
    r.x.ax = 0x4680;
    int86(0x2F, &r, &r);
    return !r.x.ax;
}

/* ---- SYSTEM.INI ---- */

const char *ini_dir(void)
{
    static char dir[80];
    int n;
    if (*dir) return dir;
    if (!(full_there() || basic_there()) || computer_info(INFO_ROOT, dir, sizeof dir - 1) || !*dir) strcpy(dir, own_dir);
    n = strlen(dir);
    if (n && dir[n - 1] != '\\') strcpy(dir + n, "\\");
    return dir;
}

/** @brief Reads a setting of SYSTEM.INI. @return is it there? */
int setting(const char *section, const char *key, char *to, int size)
{
    static char line[256];
    char *p, *q;
    int in = 0, found = 0;
    FILE *f;
    sprintf(line, "%sSYSTEM.INI", ini_dir());
    if (!(f = fopen(line, "r"))) return 0;
    while (!found && fgets(line, sizeof line, f)) {
        for (p = line; isspace(*p); p++) ;
        for (q = p + strlen(p); q > p && isspace(q[-1]); q--) ;
        *q = 0;
        if (*p == '[') {
            if ((q = strchr(p, ']')) != NULL) *q = 0;
            in = !stricmp(p + 1, section);
        } else if (in && *p != ';' && (q = strchr(p, '=')) != NULL) {
            char *e = q++;
            while (e > p && isspace(e[-1])) e--;
            *e = 0;
            if (stricmp(p, key)) continue;
            while (isspace(*q)) q++;
            strncpy(to, q, size - 1);
            to[size - 1] = 0;
            found = 1;
        }
    }
    fclose(f);
    return found;
}

int write_setting(const char *section, const char *key, const char *value)
{
    static char line[512], name[96], temp[96], head[40];
    char *p;
    int in = 0, done = 0, n, whole = 1, starts, blank = 0;
    FILE *f, *to;
    sprintf(name, "%sSYSTEM.INI", ini_dir());
    sprintf(temp, "%sSYSTEM.$$$", ini_dir());
    if (!(f = fopen(name, "rb"))) return 2;
    if (!(to = fopen(temp, "wb"))) { fclose(f); return 5; }
    sprintf(head, "[%s]", section);
    while (fgets(line, sizeof line, f)) {
        starts = whole;                                 /* (a longer line comes in pieces) */
        n = strlen(line);
        whole = n && line[n - 1] == '\n';
        p = line + strspn(line, " \t");
        if (starts && !done && !*(p + strspn(p, "\r\n")) && in) { blank++; continue; }   /* (the key goes before the blank lines) */
        if (starts && *p == '[') {
            if (in && !done) { fprintf(to, "%s=%s\r\n", key, value); done = 1; }
            in = !strnicmp(p, head, strlen(head));
        } else if (starts && in && !done && !strnicmp(p, key, strlen(key)) && *(p + strlen(key) + strspn(p + strlen(key), " \t")) == '=') {
            for (; blank; blank--) fputs("\r\n", to);
            fprintf(to, "%s=%s\r\n", key, value);
            done = 1;
            while (!whole && fgets(line, sizeof line, f)) whole = line[strlen(line) - 1] == '\n';
            whole = 1;
            continue;
        }
        for (; blank; blank--) fputs("\r\n", to);
        fputs(line, to);
    }
    if (!done) {
        if (!whole) fputs("\r\n", to);
        if (!in) fprintf(to, "%s\r\n", head);
        fprintf(to, "%s=%s\r\n", key, value);
    }
    for (; blank; blank--) fputs("\r\n", to);
    n = ferror(f) || ferror(to);
    fclose(f);
    if (fclose(to) || n) { remove(temp); return 5; }    /* (a full disk: the old file stays) */
    if (remove(name)) { remove(temp); return 5; }
    return rename(temp, name) ? 5 : 0;
}

/* ---- the commands ---- */

/** @brief Runs a program of this program's directory with its output where ours goes. */
int run_own(const char *name, const char *arguments)
{
    static char program[96];
    int e;
    fflush(stdout);
    sprintf(program, "%s%s", own_dir, name);
    low_memory(1);
    e = spawnl(P_WAIT, program, program, arguments, NULL);
    low_memory(0);
    return e < 0 ? e : e & 0xFF;        /* (above it is how it ended: 3 for one that stays) */
}

int run_theirs(const char *arguments)
{
    int e, nul, out;
    fflush(stdout);                     /* (what it says is ours to say) */
    if (_dos_open("NUL", 1, &nul)) return -1;
    out = dup(1);
    dup2(nul, 1);
    e = run_own("NETMS.EXE", arguments);
    dup2(out, 1);
    close(out);
    _dos_close(nul);
    return e;
}

/** @brief Lets Microsoft's NET.EXE do it, when it is there as NETMS.EXE. @return its exit code, or -1 */
static int hand_over(void) { return run_own("NETMS.EXE", tail); }

/** @brief A command that needs a network. */
static int needs_network(int otherwise)
{
    int code = hand_over();
    if (code == -1) return otherwise;
    exit(code);
    return 0;
}

static int with_redirector(void)
{
    return needs_network(full_there() || basic_there() ? ERR_NOT_SUPPORTED : ERR_NO_WORKSTATION);
}

const char *user(void)
{
    return basic_there() ? answer : "";
}

/** @brief A command that w16 has itself, when a redirector is running. */
static int own(int (*act)(void))
{
    int e;
    if (!full_there() && !basic_there()) return with_redirector();
    e = act();
    return e == ERR_NOT_SUPPORTED && !given[O_HOME] ? with_redirector() : e;
}

static int do_config(void) { return own(config); }

static int is_computer(const char *s) { return s[0] == '\\' && s[1] == '\\' && s[2] && s[2] != '\\'; }

static int is_port(const char *s)
{
    if (!strnicmp(s, "PRN", 3)) return !s[3] || !strcmp(s + 3, ":");
    return !strnicmp(s, "LPT", 3) && isdigit(s[3]) && (!s[4] || !strcmp(s + 4, ":"));
}

char *port_name(char *name)
{
    strupr(name);
    if (!strncmp(name, "PRN", 3)) return "LPT1";
    if (!strncmp(name, "LPT", 3)) name[4] = 0;
    return name;
}

static int is_device(const char *s) { return isalpha(s[0]) && s[1] == ':' && !s[2] || is_port(s); }

static int do_diag(void) { return diagnose(); }

static int do_init(void) { return windows_there() ? ERR_IN_WINDOWS : initialize(); }

static int do_logon(void) { return own(logon); }

static int do_logoff(void) { return own(logoff); }

static int do_password(void)
{
    if (nwords && is_computer(words[0]) ? given[O_DOMAIN] != NULL : !given[O_DOMAIN] && nwords > 2 || nwords > 3)
        return wrong_syntax();
    return own(password);
}

static int do_print(void)
{
    int change = given[O_PAUSE] || given[O_RESUME] || given[O_DELETE];
    if (!nwords || !is_computer(words[0]) && !is_port(words[0]) || nwords < 2 && change ||
        nwords == 2 && words[1][strspn(words[1], "0123456789")])
        return wrong_syntax();
    return own(print);
}

/** @brief TIME and VIEW: a computer or a workgroup */
static int is_other(void) { return !nwords || !given[O_WORKGROUP] && is_computer(words[0]); }

static int do_time(void) { return is_other() ? own(show_time) : wrong_syntax(); }

static int do_view(void) { return is_other() ? own(view) : wrong_syntax(); }

static int do_use(void)
{
    int i = 0;
    if (nwords) {
        if (is_device(words[0]) || !strcmp(words[0], "*") || !strcmp(words[0], "?")) i = 1;
        else if (!is_computer(words[0])) return wrong_syntax();
        if (i < nwords && !is_computer(words[i])) return wrong_syntax();
        if (nwords > i + 2 || given[O_DELETE] && nwords > 1 || given[O_HOME] && nwords > 1) return wrong_syntax();
    } else if (given[O_DELETE] || given[O_HOME])
        return wrong_syntax();
    return own(use);
}

static const struct { const char *name; int id; } services[] = {
    { "WORKSTATION", S_WORKSTATION }, { "RDR", S_WORKSTATION }, { "REDIR", S_WORKSTATION }, { "WKSTA", S_WORKSTATION },
    { "WRKSTA", S_WORKSTATION }, { "FULL", S_FULL }, { "ENHANCED", S_FULL }, { "ENHRDR", S_FULL }, { "BASIC", S_BASIC },
    { "STANDARD", S_BASIC }, { "STDRDR", S_BASIC }, { "POPUP", S_POPUP }, { "NETPOP", S_POPUP }, { "NETBEUI", S_NETBEUI },
    { "NETBIOS", S_NETBEUI }, { "NETBIND", S_NETBIND }, { "BIND", S_NETBIND }, { "NETCARD", S_NETCARD }
};

/** @brief The service with this name or this beginning of one. @return 0: none, or more than one */
int service_id(const char *name)
{
    int i, id = 0;
    for (i = 0; i < sizeof services / sizeof *services; i++)
        if (begins(name, strlen(name), services[i].name)) {
            if (id && id != services[i].id) return 0;
            id = services[i].id;
        }
    return id;
}

static int do_start(void)
{
    static char value[64];
    if (given[O_LIST]) {
        int full, basic, popup, netbeui;
        if (nwords) return wrong_syntax();
        full = full_there();
        basic = !full && basic_there();
        popup = popup_there();
        netbeui = netbeui_there();
        if (full || basic || popup || netbeui) {
            say("These services are started:\n");
            say("%s%s%s%s", basic ? "BASIC" : full ? "FULL" : "", popup && (basic || full) ? "  POPUP" : popup ? "POPUP" : "",
                netbeui && (basic || full || popup) ? "  NETBEUI" : netbeui ? "NETBEUI" : "", "\n");
        } else
            say("No network services are started.\n");
        return 0;
    }
    if (nwords && !service_id(words[0])) return ERR_BAD_SERVICE;
    if (windows_there()) return ERR_IN_WINDOWS;
    /* (NET START in AUTOEXEC.BAT: nothing, when SYSTEM.INI has nothing for DOS) */
    if (!nwords && !device_there("PROTMAN$") && !setting("network", "autostart", value, sizeof value) &&
        !(setting("network drivers", "LoadRMDrivers", value, sizeof value) && !stricmp(value, "yes")))
        exit(0);
    return nwords ? start(service_id(words[0])) : start_defaults();
}

static int do_stop(void)
{
    int id = nwords ? service_id(words[0]) : 0;
    if (nwords && (!id || id == S_NETCARD)) return ERR_BAD_SERVICE;
    if (id == S_NETBIND) return ERR_CANNOT_STOP;
    if (windows_there()) return !id ? ERR_IN_WINDOWS : id <= S_BASIC && (full_there() || basic_there()) ? ERR_CANNOT_STOP : ERR_NOT_STARTED;
    return stop(id);
}

static const struct command {
    const char *name;
    const struct option *options;
    int most;                           /* words */
    int (*act)(void);
} commands[] = {
    { "CONFIG", o_yes, 0, do_config },
    { "DIAGNOSTICS", o_diag, 0, do_diag },
    { "HELP", o_none, 1, NULL },
    { "?", o_none, 1, NULL },
    { "INITIALIZE", o_init, 1, do_init },
    { "LOGOFF", o_yes, 0, do_logoff },
    { "LOGON", o_logon, 2, do_logon },
    { "PASSWORD", o_password, 4, do_password },
    { "PRINT", o_print, 2, do_print },
    { "START", o_start, 1, do_start },
    { "STOP", o_yes, 1, do_stop },
    { "TIME", o_time, 1, do_time },
    { "USE", o_use, 3, do_use },
    { "VERSION", o_none, 0, NULL },
    { "VIEW", o_view, 1, do_view },
    { NULL, NULL, 0, NULL }
};

/** @brief The command with this name or this beginning of one.
 * @param list gets the names when there is more than one @return NULL: none, or more than one */
static const struct command *find_command(const char *name, char *list)
{
    const struct command *c, *match = NULL;
    int found = 0;
    *list = 0;
    for (c = commands; c->name; c++)
        if (begins(name, strlen(name), c->name)) {
            if (found++) strcat(list, " | ");
            strcat(list, c->name);
            match = c;
        }
    if (found == 1) *list = 0;
    return found == 1 ? match : NULL;
}

/** @brief The help for a command or an error's number; the list of commands for all others. */
static void help(const char *name)
{
    static char list[128];
    const struct command *c;
    const struct topic *t;
    const struct error *e;
    put("\n");
    if (name && *name && !name[strspn(name, "0123456789")]) {
        if (!(e = find_error(atoi(name)))) {
            say("There is no help for %s, or it is not a valid error number.\n", name);
            return;
        }
        say("Error %d: %s\n", e->number, e->text);
        if (e->more) { put("\n"); put(e->more); put("\n"); }
        return;
    }
    if (name && (c = find_command(name, list)) != NULL)
        for (t = topics; t->name; t++)
            if (!strcmp(t->name, *c->name == '?' ? "HELP" : c->name)) { put(t->text); return; }
    put(overview);
}

static void version(void)
{
    say("\nw16 Network Client%s. Version 3.11\n", full_there() ? " - Full Redirector" : basic_there() ? " - Basic Redirector" : "");
}

/** @brief Is it /? or a beginning of /HELP? */
static int asks_help(const char *s) { return is_switch(s) && (!strcmp(s + 1, "?") || begins(s + 1, strlen(s + 1), "HELP")); }

int main(int argc, char **argv)
{
    static char list[128];
    const struct command *c;
    const struct error *e;
    char *p;
    int i, code;
    /* (START and INITIALIZE leave something resident) */
    if (argc > 1 && strchr("SsIi", *argv[1]) && (code = go_high(argv[0])) != 0) { printf("Error %d: there is not enough memory available.\n", code); return code; }
    getcmd(tail);
    strcpy(own_dir, argv[0]);
    *((p = strrchr(own_dir, '\\')) ? p + 1 : own_dir) = 0;
    if (argc < 2) {                     /* the window, for a person at the screen whose network is running */
        if (!isatty(1) || !(full_there() || basic_there()) || !*user() || run_own("NETPOP.EXE", "/R")) help(NULL);
        return 0;
    }
    for (i = 1; i < argc; i++)
        if (asks_help(argv[i])) {
            help(argc == 2 ? NULL : argv[i == 1 ? 2 : 1]);
            return 0;
        }
    if (!(c = find_command(argv[1], list))) {
        if (*list) {
            say("Keyword %s is ambiguous.  ", argv[1]);
            wrong("Use one of [ %s ].", list);
        } else
            wrong("The command %s is unknown.", argv[1]);
        return 255;
    }
    command = *c->name == '?' ? "HELP" : !strcmp(c->name, "VERSION") ? "VER" : c->name;
    if (!strcmp(command, "VER")) { version(); return 0; }
    code = take_apart(argc - 2, argv + 2, c->options, c->most);
    if (code) return 255;
    if (!c->act) { help(nwords ? words[0] : NULL); return 0; }
    code = c->act();
    if (code == ERR_SYNTAX) return 255;
    if (code == DONE) return 0;
    if (!code) { say("The command completed successfully.\n"); return 0; }
    e = find_error(code);
    say("\nError %d: %s\n\n", code, e ? e->text : "An unexpected error occurred.");
    return code & 255;
}
