/**
 * @file start.c
 * @brief NET.EXE: START, STOP and INITIALIZE (ARCHITECTURE.md 15.27).
 */
#include <ctype.h>
#include <dos.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "lan.h"
#include "load.h"

static int is_verbose(void) { return given[O_VERBOSE] || *(unsigned char far *)MK_FP(0x40, 0x17) & 8; }     /* (Alt held down) */

/** @brief Loads one driver of the network's directory. @param extra options of ours */
static int load(const char *name, const char *extra)
{
    static char command[160], key[24], own[96], options[64];
    char *p;
    int high, was_high, e;
    static char value[8], dir[80];
    if (!setting("network drivers", "devdir", dir, sizeof dir - 1) || !*dir) strcpy(dir, ini_dir());
    if (dir[strlen(dir) - 1] != '\\') strcat(dir, "\\");
    high = !given[O_NOHIGH] && !(setting("network drivers", "loadhigh", value, sizeof value) && !is_yes(value));
    strncpy(key, name, sizeof key - 1);
    if ((p = strrchr(name, '\\')) != NULL) strncpy(key, p + 1, sizeof key - 1);
    *options = 0;
    if (setting("network drivers", key, own, sizeof own)) {     /* DRIVER='its options',LOW */
        if ((p = strchr(own, '\'')) != NULL) {
            strncpy(options, p + 1, sizeof options - 1);
            options[strcspn(options, "'")] = 0;
        }
        if (strstr(strupr(own), "LOW")) high = 0;
    }
    sprintf(command, "%s%s%s%s%s%s%s", strchr(name, ':') || *name == '\\' ? "" : dir, name, *extra ? " " : "", extra,
        *options ? " " : "", options, is_verbose() ? " /V" : "");
    e = load_driver(command, high, &was_high);
    if (is_verbose()) {
        if (e) say("Loading %s... (error %d)\n", name, e);
        else say("Loading %s... (%s)\n", name, was_high ? "HIGH" : "LOW");
    }
    return e;
}

int next_part(char **list, char *to, int size)
{
    int n;
    *list += strspn(*list, " ,\t");
    n = strcspn(*list, " ,\t");
    if (!n) return 0;
    memset(to, 0, size);
    strncpy(to, *list, n < size ? n : size - 1);
    strupr(to);
    *list += n;
    return 1;
}

/** @brief Is NDISHLP.SYS of no use? w16's NetBEUI does without it, and must: as nobody occupies it then,
 * NDIS2SUP.386 would load and call NDIS.386, which stays away when a redirector runs in DOS. */
static int no_helper(void)
{
    static char list[128], name[80];
    char *p;
    int netbeui = 0;
    sprintf(name, "%sNETBEUI.EXE", own_dir);
    if (access(name, 0) || !setting("network drivers", "transport", list, sizeof list)) return 0;
    for (p = list; next_part(&p, name, sizeof name); )
        if (!strcmp(name, "*NETBEUI")) netbeui = 1;
        else if (!strstr(name, "NDISHLP")) return 0;    /* (another transport may need it) */
    return netbeui;
}

/** @brief PROTMAN, the cards' drivers and the other ones. @param dynamic protocols may come and go later */
static int load_all(int dynamic)
{
    static char list[128], name[80], dir[80], extra[96], value[8];
    char *p;
    int e, good = 0;
    if (!device_there("IFS$HLP$")) return ERR_NO_IFSHLP;
    if (device_there("PROTMAN$")) return 0;
    if (!setting("network drivers", "devdir", dir, sizeof dir) || !*dir) {
        strcpy(dir, ini_dir());
        if (strlen(dir) > 3) dir[strlen(dir) - 1] = 0;
    }
    if (!dynamic) dynamic = setting("network drivers", "dynamic", value, sizeof value) && is_yes(value);
    sprintf(extra, "/i:%s%s", dir, dynamic ? "" : " /m");
    if ((e = load("PROTMAN.DOS", extra)) != 0) return e == 2 ? ERR_NO_NETWORK : e;
    if (!device_there("PROTMAN$")) return ERR_NO_NETWORK;
    if (setting("network drivers", "netcard", list, sizeof list))
        for (p = list; next_part(&p, name, sizeof name); )
            if ((e = load(name, "")) != 0) say("The driver %s could not be loaded (error %d).\n", name, e);
            else good++;
    if (!good) return ERR_NO_ADAPTER;
    if (setting("network drivers", "transport", list, sizeof list))
        for (p = list; next_part(&p, name, sizeof name); ) {
            if (*name == '*' || strstr(name, "NDISHLP") && (no_helper() || device_there("NDISHLP$"))) continue;
            if ((e = load(name, "")) != 0) {
                say("The driver %s could not be loaded (error %d).\n", name, e);
                return ERR_NO_TRANSPORT;
            }
        }
    return 0;
}

int initialize(void)
{
    if (device_there("PROTMAN$")) return ERR_ALREADY;
    return load_all(given[O_DYNAMIC] != NULL);
}

/** @brief Loads all and binds it together. w16's NetBEUI is a protocol of its own and has to be there
 * before that. @param netbeui it is wanted, whether SYSTEM.INI names it or not */
static int bind(int netbeui)
{
    static char list[128], name[80];
    char *p;
    int e = load_all(0);
    if (e) return e;
    if (setting("network drivers", "transport", list, sizeof list))
        for (p = list; next_part(&p, name, sizeof name); ) if (!strcmp(name, "*NETBEUI")) netbeui = 1;
    if (netbeui && !netbeui_there()) {
        e = run_own("NETBEUI.EXE", ""); /* (without it, or too late for it: start_netbeui) */
        if (e > 0 && e != 4 && is_verbose()) say("Loading %s... (error %d)\n", "NETBEUI.EXE", e);
    }
    return bind_all();
}

static int start_netbeui(void)
{
    int e;
    if (netbeui_there()) return ERR_ALREADY;
    if ((e = bind(1)) != 0 && e != ERR_ALREADY) return e;
    if (netbeui_there()) return 0;
    if (!device_there("NDISHLP$")) return ERR_NO_NDISHLP;       /* (Microsoft's needs it) */
    e = run_theirs("START NETBEUI /YES");
    return e || !netbeui_there() ? ERR_NO_NETBIOS : 0;
}

/** @brief The drivers and the transports SYSTEM.INI names, before a redirector */
static int start_transports(void)
{
    static char list[128], name[80];
    char *p;
    int e;
    if (!setting("network drivers", "transport", list, sizeof list) || !*list) return 0;
    if ((e = bind(0)) != 0 && e != ERR_ALREADY) return e;
    for (p = list; next_part(&p, name, sizeof name); )
        if (!strcmp(name, "*NETBEUI") && (e = start_netbeui()) != 0 && e != ERR_ALREADY) return e;
    return 0;
}

/** @brief Is a NetBIOS there, whoever's? */
static int netbios_there(void)
{
    static unsigned char ncb[64];
    union REGS r;
    struct SREGS s;
    int adapter;
    if (!_dos_getvect(0x5C)) return 0;
    for (adapter = 0; adapter < 8; adapter++) {         /* (LANABASE= may have moved it) */
        memset(ncb, 0, sizeof ncb);
        ncb[0] = 0x7F;
        ncb[48] = adapter;
        segread(&s);
        s.es = FP_SEG(ncb);
        r.x.bx = FP_OFF(ncb);
        r.x.ax = 0x100;
        int86x(0x5C, &r, &r, &s);
        if (ncb[1] == 3) return 1;
    }
    return 0;
}

static int start_redirector(int full)
{
    static char command[160], name[24], group[24], value[8];
    int e, direct;
    if (full_there() || basic_there()) return ERR_ALREADY;
    if ((e = start_transports()) != 0) return e;
    direct = !setting("network", "directhost", value, sizeof value) || is_yes(value);
    if (!netbios_there() && !(direct && ipx_there())) return ERR_NO_NETBIOS;
    if (!setting("network", "computername", name, sizeof name)) return 2102;
    if (!setting("network", "workgroup", group, sizeof group)) strcpy(group, "WORKGROUP");
    sprintf(command, "/N:%s /G:%s", name, group);
    if (full) {                         /* (the small one does not know the network's directory) */
        strcat(strcat(command, " /R:"), ini_dir());
        if (strlen(ini_dir()) > 3) command[strlen(command) - 1] = 0;
    }
    if (!direct) strcat(command, " /D");
    e = run_own(full ? "NETFULL.EXE" : "NETRDR.EXE", command);
    if (e < 0) return 2;
    if (e) return e == 4 ? 52 : e == 1 ? ERR_NO_NETBIOS : e == 3 ? ERR_ALREADY : e == 8 ? 8 : 50;
    if (setting("network", "autologon", value, sizeof value) && !is_yes(value)) return 0;
    e = log_on(NULL, NULL);
    return e == DONE ? 0 : e;
}

/** @brief WORKSTATION: the redirector SYSTEM.INI names */
static int preferred(void)
{
    static char list[128], name[24];
    char *p;
    if (setting("network", "PreferredRedir", list, sizeof list)) return begins(list, strlen(list), "FULL") && *list;
    if (setting("network", "autostart", list, sizeof list))
        for (p = list; next_part(&p, name, sizeof name); ) {
            if (!strcmp(name, "FULL")) return 1;
            if (!strcmp(name, "BASIC")) return 0;
        }
    return 0;
}

int start(int service)
{
    switch (service) {
    case S_WORKSTATION: return start_redirector(preferred());
    case S_FULL: return start_redirector(1);
    case S_BASIC: return start_redirector(0);
    case S_NETBEUI: return start_netbeui();
    case S_NETBIND: return bind(0);
    case S_POPUP: {
        static char key[8], command[8];
        int e;
        if (popup_there()) return ERR_ALREADY;
        if (!full_there() && !basic_there()) return ERR_NO_WORKSTATION;
        if (!setting("network", "dospophotkey", key, sizeof key) || !isalpha(*key)) strcpy(key, "N");
        sprintf(command, "/K:%c", *key);
        e = run_own("NETPOP.EXE", command);
        return e < 0 ? 2 : e == 3 ? ERR_ALREADY : e == 7 ? ERR_NO_WORKSTATION : e;
    }
    case S_NETCARD: return initialize();
    }
    return ERR_NO_NETWORK;
}

int start_defaults(void)
{
    static char list[128], name[24];
    char *p;
    int e, id, done = 0;
    if ((e = load_all(0)) != 0) return e;
    if (setting("network drivers", "transport", list, sizeof list) && *list && (e = bind(0)) != 0 && e != ERR_ALREADY) return e;
    if (setting("network", "autostart", list, sizeof list))
        for (p = list; next_part(&p, name, sizeof name); ) {
            if (!(id = service_id(name))) return ERR_BAD_SERVICE;
            if ((e = start(id)) != 0 && e != ERR_ALREADY) return e;
            if (!e) done++;
        }
    return done ? 0 : ERR_ALL_ALREADY;
}

/* ---- STOP ---- */

/** @brief The redirector: whoever is logged on is logged off, connections end. */
static int stop_redirector(void)
{
    static struct use u;
    int e, yes, i, n = 0;
    if (*user()) {
        say("You are currently logged on as %s.\n", user());
        if (!given[O_YES]) {
            yes = ask(0, "Do you want to log off?", "", "", "");
            if (yes < 0) return ERR_NO_ANSWER;
            if (!yes) return DONE;
        }
        if ((e = logoff()) != 0 && e != DONE) return e;
        if (*user()) return DONE;       /* (the connections are to stay) */
    }
    if (!use_get(0, &u)) {
        for (i = 0; !use_get(i, &u); i++) n++;
        if (n && !given[O_YES]) {
            say("You have these remote connections:\n");
            for (i = 0; !use_get(i, &u); i++) say("    %-16s%s\n", u.local, u.remote);
            yes = ask(0, "Continuing will cancel the connections.\nDo you want to continue this operation?", "", "", "");
            if (yes < 0) return ERR_NO_ANSWER;
            if (!yes) return DONE;
        }
        while (!use_get(0, &u))
            if ((e = use_delete(*u.local ? u.local : u.remote, 3)) != 0) return e;
    }
    e = run_own("NETRDR.EXE", "/U");
    if (e == 5) e = run_theirs("STOP WORKSTATION /YES");        /* (Microsoft's) */
    return e == 6 ? ERR_CANNOT_STOP : e < 0 ? ERR_CANNOT_STOP : e;
}

static int stop_netbeui(void)
{
    int e;
    if (full_there() || basic_there()) return ERR_NETBEUI_USED;
    e = run_own("NETBEUI.EXE", "/U");
    if (e < 0 || e == 5) e = run_theirs("STOP NETBEUI /YES");
    return e ? ERR_CANNOT_STOP : 0;
}

int stop(int service)
{
    int e = 0, done = 0, full = full_there(), basic = !full && basic_there();
    switch (service) {
    case 0:                             /* all: first what needs the others */
        if (popup_there()) { if ((e = stop(S_POPUP)) != 0) return e; done++; }
        if (full || basic) { if ((e = stop_redirector()) != 0) return e; done++; }
        if (netbeui_there()) { if ((e = stop_netbeui()) != 0) return e; done++; }
        return done ? 0 : ERR_NOT_STARTED;
    case S_NETBIND: return ERR_CANNOT_STOP;
    case S_WORKSTATION: case S_FULL: case S_BASIC:
        return full || basic ? stop_redirector() : ERR_NOT_STARTED;
    case S_NETBEUI: return netbeui_there() ? stop_netbeui() : ERR_NOT_STARTED;
    case S_POPUP: {
        int e;
        if (!popup_there()) return ERR_NOT_STARTED;
        e = run_own("NETPOP.EXE", "/U");
        return e ? ERR_CANNOT_STOP : 0;
    }
    }
    return ERR_BAD_SERVICE;
}
