/**
 * @file lan.h
 * @brief NET.EXE: the calls to the redirector and to other computers (lan.c).
 */
#ifndef W16_NET_LAN_H
#define W16_NET_LAN_H

/** @brief One connection */
struct use {
    char local[16];                     /**< "T:", "LPT2", or "" */
    char remote[128];                   /**< "\\COMPUTER\NAME" */
    int status;                         /**< 0 OK, 1 paused, 2 disconnected, 4 connecting, 5 reconnecting, else an error */
    int type;                           /**< 3 a printer, 4 a disk */
    int opens, connections;             /**< (use_info only; -1: not known) */
};

/** @brief A computer or something it shares. kind: 0 a directory, 1 a printer */
struct item { char name[17]; unsigned kind; char *text; };

struct clock { unsigned year, month, day, hour, minute, second, hundredth; };

struct job {
    unsigned number, status;
    unsigned long size;
    char user[22], notify[17], kind[11];
    char *parameters, *comment;
};

struct queue { char name[14]; unsigned status, njobs; struct job *jobs; };

enum { INFO_ROOT = 2, INFO_COMPUTER = 3, INFO_WORKGROUP = 5 };
enum { DRIVE_NONE, DRIVE_LOCAL, DRIVE_NETWORK };
enum { JOB_DELETE = 81, JOB_PAUSE, JOB_RESUME };

/** @brief A name of this workstation: INFO_ROOT, INFO_COMPUTER, INFO_WORKGROUP */
int computer_info(int what, char *to, int size);
/** @brief The redirector's version in hundredths, 0: not known */
int redirector_version(void);

/** @brief Tells the redirector who is logged on; "": nobody. */
int set_user(const char *name, const char *password, const char *group);
/** @brief The redirector keeps the logon password for this program (15 bytes). */
void keep_password(const char *password);
int kept_password(char *to, int size);

/** @brief The connection with this number, from 0. @return 18: there are no more */
int use_get(int number, struct use *u);
/** @brief Finds the connection of a drive or port. */
int use_find(const char *local, struct use *u);
/** @brief Connects. @param local "" for a connection without drive or port */
int use_add(const char *local, const char *remote, const char *password);
/** @brief The same, but the computer is only asked at the first use, if the redirector can do that. */
int use_add_later(const char *local, const char *remote, const char *password);
/** @brief Was the password of the last connection for the whole computer, not only for what was named? */
int use_was_for_server(void);
int use_delete(const char *name, int force);
/** @brief A connection's details, by its drive, port or (without either) \\COMPUTER\NAME */
int use_info(const char *name, struct use *u);
int drive_kind(int letter);

int list_shares(const char *server, struct item **list, int *n);
/** @brief The computers of a workgroup, sorted. @param kinds the kinds that are asked for, all: 0xFFFFFFFF */
int list_computers(const char *group, unsigned long kinds, struct item **list, int *n);
int remote_clock(const char *server, struct clock *c);
/** @brief Changes a user's password on another computer. */
int remote_password(const char *server, const char *name, const char *old, const char *new);
/** @brief Calls each for every queue of a server, or for one. It ends when each returns something. */
int list_queues(const char *server, const char *queue, int (*each)(const struct queue *, void *), void *with);
int job_change(const char *server, unsigned job, int function);

/** @brief Domains: who checks a logon there (user) or is the first (NULL)? A logon, its end, a home directory */
int find_domain(const char *domain, const char *user, char *server);
int domain_logon(const char *server, const char *user, int *rights);
int domain_logoff(const char *server, const char *user);
int home_directory(const char *server, const char *user, char *to, int size);

#endif
