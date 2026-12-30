/**
 * @file net.h
 * @brief NET.EXE: what its parts share.
 */
#ifndef W16_NET_H
#define W16_NET_H

/** @brief Numbers of errors that are used by name */
enum {
    DONE = -2,                  /**< no error, and nothing more to say: exit code 0 */
    ERR_SYNTAX = -1,            /**< the command line: exit code 255 */
    ERR_NOT_SUPPORTED = 50,
    ERR_NOT_STARTED = 2184, ERR_BAD_SERVICE = 2185, ERR_CANNOT_STOP = 2191,
    ERR_NO_QUEUE = 2150, ERR_NO_JOB = 2151, ERR_NO_CONNECTION = 2250,
    ERR_NO_WORKSTATION = 3521, ERR_ONLY_FULL = 3652, ERR_IN_WINDOWS = 3545, ERR_NO_NETWORK = 3653,
    ERR_NOT_LOGGED_ON = 3672, ERR_NO_MATCH = 3728, ERR_NO_ANSWER = 3757, ERR_NO_TIME = 3912, ERR_NO_DRIVES = 4872, ERR_NO_LIST = 6118,
    ERR_NO_DOMAIN = 7363, ERR_SHORT_PASSWORD = 7382, ERR_PLAIN_PASSWORD = 7383, ERR_BAD_RULES = 7385
};

/** @brief Options of the commands */
enum {
    O_YES = 1, O_NO, O_NAMES, O_STATUS, O_DYNAMIC, O_VERBOSE, O_DOMAIN, O_DISCONNECTED, O_SAVEPW,
    O_PAUSE, O_RESUME, O_DELETE, O_LIST, O_NOHIGH, O_SET, O_WORKGROUP, O_HOME, O_PERSISTENT, O_COUNT
};

/** @brief One error: its number, its text, and what `NET HELP NUMBER` adds */
struct error { int number; const char *text, *more; };

/** @brief A command's help */
struct topic { const char *name, *text; };

extern const struct error errors[];             /* ends with number 0 */
extern const struct topic topics[];             /* ends with name NULL */
extern const char overview[];

/** @brief Prints text, lines broken at a blank before column 79 when they are longer. */
void say(const char *form, ...);
/** @brief The cursor is at a line's start: an answer has been typed. */
void new_line(void);
/** @brief Says that a list is empty. @return DONE */
int nothing(void);
int wrong_syntax(void);

/** @brief The command line, taken apart: what is no option, and the options'
 * values ("" for one without, NULL: not given) */
extern char *words[];
extern int nwords;
extern const char *given[];

/** @brief Is a word, of this length, a name or its beginning? */
int begins(const char *word, int length, const char *name);
int is_yes(const char *value);
/** @brief A drive or port as the redirector writes it: T:, LPT2 */
char *port_name(char *name);
/** @brief Does the full redirector (or Windows's own) answer? */
int full_there(void);
/** @brief Who is logged on */
const char *user(void);
/** @brief SYSTEM.INI's directory, with \\ at its end: the network's, else this program's */
const char *ini_dir(void);
int setting(const char *section, const char *key, char *to, int size);
/** @brief Writes a setting to SYSTEM.INI; all else there stays as it is. @return an error */
int write_setting(const char *section, const char *key, const char *value);

/** @brief Asks a question. @param otherwise the answer when only Enter is pressed
 * @return 1 yes, 0 no, -1: five answers that were none */
int ask(int otherwise, const char *form, const char *a, const char *b, const char *c);
/** @brief Reads a line of the input. @return 0 at its end */
int read_line(char *to, int size);
/** @brief Reads a password; the keyboard's is shown as stars. @param to 15 bytes */
void ask_password(char *to, const char *form, const char *a);
/** @brief The connections of CONNECT.DAT are made again. */
void restore_uses(void);

/** @brief Logs on (logon.c). @param name,password NULL: asked for */
int log_on(const char *name, const char *password);
/** @brief A password from the user's list. @param remote \\COMPUTER\NAME @return is there one? */
int saved_password(const char *remote, char *to, int size);
/** @brief Keeps a password there. @param whole_server for all this computer shares */
void save_password(const char *remote, const char *password, int whole_server);

/* The commands that need the redirector (cmds.c): 0, DONE or an error */
int config(void);
int logoff(void);
int logon(void);
int password(void);
int print(void);
int show_time(void);
int use(void);
int view(void);

#endif
