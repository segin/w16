/**
 * @file logon.c
 * @brief NET.EXE: LOGON, LOGOFF and PASSWORD, the lists of passwords, and the
 * administrator's rules in WFWSYS.CFG (ARCHITECTURE.md 15.27).
 */
#include <ctype.h>
#include <dos.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "lan.h"
#include "pwl.h"

/* ---- WFWSYS.CFG ---- */

static struct { int no_lists, shortest, mixed, domain, days, servers; } rules;

/** @brief A rule's number. The names and the values have their 0 with them there. */
static int rule(const char *name)
{
    static char value[70], whole[8];
    whole[0] = *name;
    whole[1] = 0;
    /* (the 0 is a part of the name: pwl_get takes a text, so it is asked for by its length) */
    return pwl_get_long(PWL_SETTING, whole, 2, value, sizeof value) < 0 ? 0 : atoi(value);
}

/** @brief Reads the rules. Without a file there are none; one that is damaged, or is
 * another computer's, is an error: it would be a way around them. */
static int read_rules(void)
{
    static char name[96], here[8];
    long there;
    int e;
    memset(&rules, 0, sizeof rules);
    sprintf(name, "%sWFWSYS.CFG", ini_dir());
    e = pwl_open(name, "SYSTEM", "23skidoo");
    if (e == PWL_NO_FILE) return 0;
    if (e) return ERR_BAD_RULES;
    rules.no_lists = rule("G");
    rules.shortest = rule("I");
    rules.mixed = rule("J");
    rules.domain = rule("K");
    rules.days = rule("U");
    rules.servers = rule("1");
    there = pwl_get_long(PWL_SETTING, "5", 2, here, sizeof here) < 0 ? 0 : atol(here);
    pwl_close();
    if (there) {                        /* (the same number is in the list of the shares' passwords) */
        if (!setting("Password Lists", "*Shares", name, sizeof name)) sprintf(name, "%sSHARES.PWL", ini_dir());
        e = pwl_open(name, "*Shares", "");
        if (e && e != PWL_NO_FILE) return ERR_BAD_RULES;
        if (!e) {
            e = pwl_get_long(PWL_SETTING, "5", 2, here, sizeof here) >= 0 && atol(here) != there;
            pwl_close();
            if (e) return ERR_BAD_RULES;
        }
    }
    return 0;
}

/** @brief Are lists of passwords used? */
static int lists_on(void)
{
    static char value[16];
    return !rules.no_lists && (!given[O_SAVEPW] || is_yes(given[O_SAVEPW])) &&
        (!setting("network", "PasswordCaching", value, sizeof value) || is_yes(value));
}

/* ---- the user's list ---- */

/** @brief Opens the list of who is logged on, with the password the redirector keeps for us. */
static int own_list(void)
{
    static char file[96], password[20];
    int e;
    if ((e = read_rules()) != 0) return e;
    if (!lists_on() || !setting("Password Lists", user(), file, sizeof file) || kept_password(password, sizeof password))
        return PWL_NO_FILE;
    e = pwl_open(file, user(), password);
    memset(password, 0, sizeof password);
    return e;
}

int saved_password(const char *remote, char *to, int size)
{
    static char server[24];
    int n;
    *to = 0;
    if (own_list()) return 0;
    if ((n = pwl_get(PWL_SHARE, remote + 2, to, size)) < 0) {
        strncpy(server, remote + 2, sizeof server - 1);
        server[strcspn(server, "\\")] = 0;
        n = pwl_get(PWL_SERVER, server, to, size);
    }
    pwl_close();
    return n > 0;
}

void save_password(const char *remote, const char *password, int whole_server)
{
    static char name[128];
    if (!*password || own_list()) return;
    strcpy(name, remote + 2);
    if (whole_server) name[strcspn(name, "\\")] = 0;
    if ((!whole_server || rules.servers) && !pwl_put(whole_server ? PWL_SERVER : PWL_SHARE, name, password, strlen(password)))
        pwl_save();
    pwl_close();
}

/** @brief The name of a new list: the user's name's first 8 letters, or 5 and a number */
static int new_file(const char *name, char *file)
{
    char base[9];
    int n = 0, i;
    for (; *name && n < 8; name++)
        if (!strchr(" .*", *name)) base[n++] = toupper(*name);
    base[n] = 0;
    if (n) {
        sprintf(file, "%s%s.PWL", ini_dir(), base);
        if (access(file, 0)) return 0;
    }
    base[5] = 0;
    for (i = 0; i < 1000; i++) {
        sprintf(file, "%s%s%03d.PWL", ini_dir(), base, i);
        if (access(file, 0)) return 0;
    }
    return PWL_NO_NAME;
}

/* ---- domains ---- */

void domain_name(char *to)
{
    *to = 0;
    if (given[O_DOMAIN]) strncat(to, given[O_DOMAIN], 15);
    else if (!setting("network", "logondomain", to, 16) || !*to) computer_info(INFO_WORKGROUP, to, 16);
    strupr(to);
}

/** @brief Is the logon to be checked by a domain? (/DOMAIN: alone only names one, as with Microsoft's.) */
int domain_checks(void)
{
    static char value[8];
    return rules.domain || setting("network", "lmlogon", value, sizeof value) && is_yes(value);
}

/** @brief The password for the domain: the kept one, or it is asked for. */
static void domain_password(const char *domain, char *password)
{
    static char kept[20];
    int n = -1;
    if (!own_list()) {
        n = pwl_get(PWL_DOMAIN, domain, kept, sizeof kept);
        pwl_close();
    }
    if (n >= 0) { strcpy(password, kept); return; }
    ask_password(password, "Type your password for the domain %s:", domain);
    strupr(password);
}

/** @brief The domain is asked about who has logged on. */
static int check_logon(const char *name, const char *domain, const char *password)
{
    static const char *kinds[] = { "a guest", "a user", "an administrator" };
    static char server[20];
    int rights = 0, e;
    if ((e = find_domain(domain, name, server)) == 0) e = domain_logon(server, name, &rights);
    if (e == ERR_NO_SERVER && !rules.domain) {
        say("You are logged on, but no computer of the domain %s has checked it:\nothers on the network may turn you away.\n", domain);
        return 0;
    }
    if (e) {
        set_user("", "", "");
        keep_password("");
        return e == ERR_NO_SERVER || e == 86 ? 5 : e;
    }
    say("%s has checked your logon as %s: you are %s of the domain.\n", server + 2, name, kinds[rights < 0 || rights > 2 ? 0 : rights]);
    if (*password && !own_list()) {
        if (!pwl_put(PWL_DOMAIN, domain, password, strlen(password))) pwl_save();
        pwl_close();
    }
    return 0;
}

/* ---- logging on and off ---- */

/** @brief The connections that are there. @return how many */
static int list_uses(int show)
{
    static struct use u;
    int i, n = 0;
    for (i = 0; !use_get(i, &u); i++) {
        const char *p = strrchr(u.remote, '\\');
        if (!*u.local && p && !stricmp(p, "\\IPC$")) continue;
        if (!n++ && show) say("Continuing will cancel these connections:\n");
        if (show) say("    %-16s%s\n", u.local, u.remote);
    }
    return n;
}

int logoff(void)
{
    static struct use u;
    static char name[24];
    int i, yes, e;
    strcpy(name, user());
    if (!*name) return ERR_NOT_LOGGED_ON;
    if (list_uses(1) && !given[O_YES]) {
        yes = ask(0, "Do you want to continue this operation?", "", "", "");
        if (yes < 0) return ERR_NO_ANSWER;
        if (!yes) return DONE;
    }
    for (i = 0; !use_get(i, &u); )
        if (use_delete(*u.local ? u.local : u.remote, 3)) i++;
    if (!read_rules() && domain_checks()) {   /* (for its records: if it does not answer, so be it) */
        static char domain[20], server[20];
        domain_name(domain);
        if (!find_domain(domain, name, server)) domain_logoff(server, name);
    }
    if ((e = set_user("", "", "")) != 0) return e;
    keep_password("");
    say("%s was logged off successfully.\n", name);
    return DONE;
}

static int is_name(const char *s)
{
    int n = strlen(s), i;
    if (n < 1 || n > 20 || s[strspn(s, ". ")] == 0) return 0;
    for (i = 0; i < n; i++)
        if ((unsigned char)s[i] < 32 || strchr("\"/\\[]:|<>+=;,?*", s[i])) return 0;
    return 1;
}

/** @brief Days since 1.1.1980 */
static long day_number(int year, int month, int day)
{
    static const int before[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    if (month < 1 || month > 12 || year < 1980) return 0;
    return (year - 1980) * 365L + (year - 1980) / 4 + 1 - (year % 4 == 0 && month < 3) + before[month - 1] + day;
}

/** @brief Writes today's date into the open list, as the password's */
static void date_password(void)
{
    static char text[12];
    struct dosdate_t d;
    _dos_getdate(&d);
    sprintf(text, "%02d/%02d/%04d", d.month, d.day, d.year);
    pwl_put(PWL_SETTING, "PasswordDate", text, 10);
}

/** @brief How many days ago the password of the open list was changed; a list without a date gets today's. */
static long password_age(void)
{
    static char text[16];
    struct dosdate_t d;
    int day, month, year;
    if (pwl_get(PWL_SETTING, "PasswordDate", text, sizeof text) < 0 || sscanf(text, "%d/%d/%d", &month, &day, &year) != 3) {
        date_password();
        pwl_save();
        return 0;
    }
    _dos_getdate(&d);
    return day_number(d.year, d.month, d.day) - day_number(year, month, day);
}

/** @brief Checks the password with the user's list, or makes one. @param old gets the password's age in days */
static int check_list(const char *name, const char *password, long *old)
{
    static char file[96], again[20];
    int e, yes;
    *old = 0;
    if (setting("Password Lists", name, file, sizeof file)) {
        e = pwl_open(file, name, password);
        if (!e) {
            if (rules.days) *old = password_age();
            pwl_close();
            return 0;
        }
        if (e == PWL_WRONG) return 86;
        if (e != PWL_NO_FILE) return e;
    }
    if (!given[O_YES]) {
        yes = ask(0, "There is no password-list file for %s.\nDo you want to create one?", name, "", "");
        if (yes < 0) return ERR_NO_ANSWER;
        if (!yes) return PWL_NO_FILE;
    }
    ask_password(again, "%s", "Please confirm your password so that a password list may be created:");
    e = stricmp(again, password);
    memset(again, 0, sizeof again);
    if (e) return ERR_NO_MATCH;
    if ((e = new_file(name, file)) != 0) return e;
    pwl_make(file, name, password);
    if (rules.days) date_password();
    e = pwl_save();
    pwl_close();
    return e ? e : write_setting("Password Lists", name, file);
}

static int change_password(const char *name, char *old, char *new);

int log_on(const char *name_given, const char *password_given)
{
    static char name[84], password[20], group[24], value[24];
    long old = 0;
    int e, yes;
    if ((e = read_rules()) != 0) return e;
    if (*user()) {
        say("You are currently logged on as %s.\nYou must first log off before logging on again.\n", user());
        if (!given[O_YES]) {
            yes = ask(0, "Do you want to log off?", "", "", "");
            if (yes < 0) return ERR_NO_ANSWER;
            if (!yes) return DONE;
        }
        if ((e = logoff()) != DONE) return e;
        if (*user()) return DONE;
    }
    if ((given[O_DOMAIN] || domain_checks()) && !full_there()) return ERR_NO_DOMAIN;
    if (name_given)
        strncpy(name, name_given, sizeof name - 1);
    else {
        if (!setting("network", "username", value, sizeof value) && !setting("network", "computername", value, sizeof value)) *value = 0;
        if (given[O_YES]) strcpy(name, value);
        else {
            if (*value) say("Type your user name, or press ENTER if it is %s:", value);
            else say("Type your user name:");
            if (!read_line(name, sizeof name) || !*name) strcpy(name, value);
        }
    }
    if (!is_name(strupr(name))) return 2202;
    *password = 0;
    if (password_given && strcmp(password_given, "?") && strcmp(password_given, "*"))
        strncpy(password, password_given, sizeof password - 1);
    else if (password_given || !given[O_YES])
        ask_password(password, "%s", "Type your password:");
    strupr(password);
    if (strlen(password) > 14) return 86;
    keep_password("");
    if (lists_on()) {
        e = check_list(name, password, &old);
        if (e && e != PWL_NO_FILE) return e;
        if (!e) keep_password(password);
    }
    if (domain_checks()) {
        domain_name(group);
        domain_password(group, password);
        if ((e = set_user(name, password, group)) != 0 || (e = check_logon(name, group, password)) != 0) return e;
        kept_password(password, sizeof password);       /* (the list's, for what follows) */
    } else {
        if (given[O_DOMAIN]) strncpy(group, given[O_DOMAIN], 15);
        else computer_info(INFO_WORKGROUP, group, sizeof group);
        if ((e = set_user(name, password, strupr(group))) != 0) return e;
    }
    if (rules.days && old >= rules.days) {
        say("Your password is older than %d days: it has to be changed.\n", rules.days);
        *value = 0;
        if ((e = change_password(name, password, value)) != 0) { say("(Error %d: the old one is still valid.)\n", e); e = 0; }
    }
    memset(password, 0, sizeof password);
    if (!given[O_DISCONNECTED]) restore_uses();
    return 0;
}

int logon(void) { return log_on(nwords ? words[0] : NULL, nwords > 1 ? words[1] : NULL); }

/* ---- PASSWORD ---- */

/** @brief Another password for a user's list. @param new "": asked for */
static int change_password(const char *name, char *old, char *new)
{
    static char file[96], again[20], digits[] = "0123456789";
    int e, i, letters = 0, n;
    if (!*new) {
        ask_password(new, "%s", "Type the new password:");
        ask_password(again, "%s", "Confirm the password by typing it again:");
        if (stricmp(again, new)) return ERR_NO_MATCH;
        if (!stricmp(old, new)) {
            say("Your new password cannot be the same as your old password.\nTry specifying a different password.\n");
            return ERR_NO_MATCH;
        }
    }
    strupr(new);
    n = strlen(new);
    if (n < rules.shortest) return ERR_SHORT_PASSWORD;
    for (i = 0; i < n; i++) letters |= strchr(digits, new[i]) ? 2 : 1;
    if (rules.mixed && letters != 3) return ERR_PLAIN_PASSWORD;
    if (!setting("Password Lists", name, file, sizeof file)) return PWL_NO_FILE;
    e = pwl_open(file, name, old);
    if (e) return e == PWL_WRONG ? 86 : e;
    pwl_password(new);
    date_password();
    e = pwl_save();
    pwl_close();
    if (!e && !stricmp(name, user())) keep_password(new);
    return e;
}

int password(void)
{
    static char old[20], new[20];
    int e;
    if (given[O_DOMAIN] || nwords && *words[0] == '\\') {       /* \\computer [user [old [new]]]: that computer's own list of users; or a domain's */
        static char server[20], domain[20];
        const char *name;
        if (given[O_DOMAIN]) {
            int i;
            if (!full_there()) return ERR_NO_DOMAIN;
            domain_name(domain);
            if ((e = find_domain(domain, NULL, server)) != 0) return e;
            for (i = nwords++; i > 0; i--) words[i] = words[i - 1];
            words[0] = server;
        }
        name = nwords > 1 ? words[1] : user();
        if (!*name) return 2202;
        if (nwords > 2) strncpy(old, words[2], 14); else ask_password(old, "%s", "Type the old password:");
        if (nwords > 3) strncpy(new, words[3], 14);
        else {
            static char again[20];
            ask_password(new, "%s", "Type the new password:");
            ask_password(again, "%s", "Confirm the password by typing it again:");
            if (strcmp(again, new)) return ERR_NO_MATCH;
        }
        e = remote_password(strupr(words[0]), name, strupr(old), strupr(new));
        if (!e && given[O_DOMAIN] && !stricmp(name, user()) && !own_list()) {
            if (!pwl_put(PWL_DOMAIN, domain, new, strlen(new))) pwl_save();
            pwl_close();
        }
        return e;
    }
    if (nwords && strlen(words[0]) > 14 || nwords > 1 && strlen(words[1]) > 14) return wrong_syntax();
    if (!*user() && (e = log_on(NULL, NULL)) != 0) return e;
    if ((e = read_rules()) != 0) return e;
    if (nwords) strcpy(old, words[0]); else ask_password(old, "%s", "Type the old password:");
    if (nwords > 1) strcpy(new, words[1]);
    return change_password(user(), strupr(old), new);
}
