/**
 * @file rdr.h
 * @brief NETRDR.EXE, w16's network redirector for DOS (ARCHITECTURE.md 15.28):
 * what its parts share.
 */
#ifndef W16_RDR_H
#define W16_RDR_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

/** @brief A program's registers, on its own stack; then what the INT pushed */
struct regs { u16 di, si, bp, bx, dx, cx, ax, ds, es, ip, cs, flags, word; };  /* word: what DOS has pushed for INT 2Fh */

enum { E_FUNCTION = 1, E_FILE = 2, E_PATH = 3, E_HANDLES = 4, E_ACCESS = 5, E_HANDLE = 6, E_MEMORY = 8, E_DRIVE = 15, E_DEVICE = 17,
    E_NOMORE = 18, E_NOTREADY = 21, E_WRITE = 29, E_READ = 30, E_GENERAL = 31, E_SHARING = 32, E_LOCK = 33, E_NOTSUPP = 50, E_NOTLISTEN = 51, E_NOPATH = 53,
    E_BUSY = 54, E_GONE = 55, E_NETERR = 59, E_DELETED = 64, E_DENIED = 65, E_TYPE = 66, E_NONAME = 67, E_NAMES = 68, E_EXISTS = 80, E_REDIRECTED = 85,
    E_PASSWORD = 86, E_PARAM = 87, E_MORE = 234, E_NOCONN = 2250 };

/* ---- NetBIOS (nb.c) ---- */

struct ncb {
    u8 command, result, session, number;
    void far *buffer;
    u16 length;
    char to[16], name[16];
    u8 receive, send;
    void far *post;
    u8 adapter, done;
    u8 reserved[14];
};

extern struct ncb ncb;
extern u8 adapters;                     /* a bit for each one that has our name */
int nb_start(void);
void nb_stop(void);
/** @brief Calls a computer. @return an error */
int nb_call(const char *server, u8 *adapter, u8 *session);
int nb_send(u8 adapter, u8 session, void far *data, u16 n);
/** @brief @param n the room, and then what came */
int nb_receive(u8 adapter, u8 session, void far *data, u16 *n);
void nb_hangup(u8 adapter, u8 session);
extern void int_5c(struct ncb far *n);
#pragma aux int_5c = "push bp" "mov ax,100h" "int 5Ch" "pop bp" parm [es bx] modify exact [ax cx dx si di];
/** @brief A datagram to a name's 00h, on every adapter. @return an error */
int nb_datagram(const char *to, void far *data, u16 n);

/* ---- IPX (ipx.c) ---- */

struct server;
#define IPX 0x10                        /* such a server's adapter */
extern u8 ipx_there;
int ipx_start(void);
void ipx_stop(void);
/** @brief Looks for a computer. @param times how often it is asked, half a second each @return an error */
int ipx_call(struct server *s, int times);
/** @brief Sends a request until its answer is here, in its place. @param n the room, then what came @return an error */
int ipx_ask(struct server *s, u8 *m, u16 length, u16 *n);
/** @brief The longest message to it */
u16 ipx_size(struct server *s);
void ipx_mail(const char *to, int master, const u8 *m, u16 n);
void ipx_mail_in(void);
/** @brief A message block for a mailslot has come (mail.c). There is a byte of room behind it. */
void mail_in(u8 *m, u16 n);

/* ---- servers and connections (smb.c) ---- */

#define SERVERS 10
#define CONNS   26
#define LONGEST 128                     /* a path */
#define ROOM    1024                    /* data in one message */

struct server {
    char name[16];
    u8 adapter, session, on, dialect;   /* dialect: 0 the core protocol, 1 and 2 LAN Manager's */
    u8 user_level, uses;
    u16 uid, room, raw;
    u32 key;
    u8 station[10], next[6];            /* over IPX: where it is, the next station on the way there, */
    u16 cid, sequence;                  /* its number for us, and the last request's */
#ifdef FULL
    u8 encrypts, challenge[8];          /* passwords go as answers to it */
#endif
};

struct conn {
    char local[6];                      /* "T:", "LPT2", "" */
    char remote[48];                    /* \\SERVER\NAME */
    char password[15];
    u8 used, on, kind;                  /* kind: 3 a printer, 4 a disk, 1 pipes; on: the server knows it (tid) */
    struct server *server;
    u16 tid, opens;
    u16 flags;                          /* the drive's flags in DOS's table before */
};

extern struct conn conns[CONNS];
extern char my_name[16], my_group[16], my_user[21], my_password[15], kept[16], my_root[80];
extern u8 kept_length;

struct conn *conn_of_drive(int letter);
struct conn *conn_find(const char *local, const char *remote);
/** @param later the server is only asked at the first use */
int conn_add(const char *local, const char *remote, const char *password, int kind, int later, struct conn **made);
int conn_delete(struct conn *c, int force);
/** @brief Connects a session and a tree if there is none. */
int conn_ready(struct conn *c);

struct found { u8 attr; u16 time, date; u32 size; char name[13]; };

int smb_open(struct conn *c, const char *path, u16 mode, u16 *fid, struct found *f);
int smb_create(struct conn *c, const char *path, u8 attr, int only_new, u16 *fid);
int smb_close(struct conn *c, u16 fid, u16 time, u16 date);
int smb_flush(struct conn *c, u16 fid);
int smb_read(struct conn *c, u16 fid, u32 at, void far *to, u16 *n);
int smb_write(struct conn *c, u16 fid, u32 at, const void far *from, u16 *n);
int smb_lock(struct conn *c, u16 fid, int unlock, u32 at, u32 n);
int smb_end(struct conn *c, u16 fid, u32 *size);
/** @brief Something with a path, or two: SMB's commands 0, 1, 6, 7, 10h */
int smb_path(struct conn *c, u8 command, u16 attr, const char *path, const char *other);
int smb_get_attr(struct conn *c, const char *path, struct found *f);
int smb_set_attr(struct conn *c, const char *path, u16 attr);
int smb_room(struct conn *c, u16 *units, u16 *blocks, u16 *size, u16 *free);
/** @brief A search's next entry. @param key 21 bytes, as the server gave them; 0: the first */
int smb_search(struct conn *c, const char *pattern, u8 attr, u8 *key, int next, struct found *f);
int smb_print_open(struct conn *c, u16 setup, u16 mode, u16 *fid);
int smb_print(struct conn *c, u16 fid, const void far *data, u16 n);
int smb_print_close(struct conn *c, u16 fid);
/** @brief A transaction: what goes, and where the answer goes; maxpar and maxdat then say how much came */
struct trans {
    const char *name;
    const u16 *setup;                   /* two words, or 0 */
    u8 far *par, far *data, far *rpar, far *rdat;
    u16 npar, ndata, maxpar, maxdat;
    u32 ms;
};
int smb_trans(struct conn *c, struct trans *t);
int smb_open_pipe(struct conn *c, const char *path, u16 mode, u16 *fid, u16 *state);
/** @brief INT 21h AX=5F3Dh */
int smb_transact(u8 far *block);

/* ---- DOS (dos.c) ---- */

int dos_start(void);
void dos_stop(void);
int drive_take(struct conn *c);
void drive_give(struct conn *c);
int is_drive(int letter);
void print_all(void);
void files_lost(struct conn *c);

/** @brief A name of a program's in capitals. @return is it one? */
int get_name(char *to, const char far *from, int size);
/** @brief "LPT2:" and "PRN" as "LPT2" and "LPT1" */
void port_only(char *name);
/** @brief Connects a drive, a port or neither. @param kind 80h: the server is only asked at the first use */
int connect(char *local, const char *remote, const char *password, int kind);
int disconnect(struct conn *c, int force);
/** @brief The connections in the order they are listed, 0: no more */
struct conn *conn_number(int n);
/** @brief Did the last connection need a user's password, not a share's? */
int last_was_user(void);
/** @brief 24 bytes that show that one knows a password (des.c) */
void lm_answer(const char *password, const u8 *challenge, u8 *answer);
/** @brief DOS's entry of an open file of the running program, 0: none */
u8 far *file_of_handle(u16 handle);
struct conn *conn_of_file(u8 far *f);
/** @brief The running program's segment */
u16 running(void);
u16 file_number(u8 far *f);
u16 far *file_state(u8 far *f);
/** @brief The connection \\COMPUTER\PIPE\... needs. @param made it is only for this call @return 0: last_error */
struct conn *conn_of_text(const char far *name, char *path, int size, int *made);
extern int last_error;
/** @brief Mailslots (mail.c) */
int mail_21(struct regs far *g, u16 psp);
extern u8 number[8], group_number[8];  /* our names' (nb.c) */
void mail_start(void);
void mail_stop(void);
void mail_program_ends(u16 psp);
/** @brief A message for a mailslot of another computer. @param slot "MAILSLOT\NAME" */
int smb_mail(const char *to, const char *slot, const u8 far *data, u16 n, u16 priority, u16 class_);
/** @brief Pipes, remote functions, services (pipe.c) */
int pipe_21(struct regs far *g);
int serve_5e(struct regs far *g);
/** @brief What a print job begins with, and its mode. @return its length */
int printer_setting(int port, char **text, int *mode);
/** @brief The large redirector's functions of INT 21h AH=5Fh (full.c) */
int full_21(struct regs far *g);

#ifdef FULL
#define PORTS 9                         /* LPT1 to LPT9 */
#else
#define PORTS 3
#endif

/** @brief One of DOS's own functions, INT 2Fh AH=12h, with ES:DI */
extern u32 call_2f12(int function, void far *sft);
/** @brief IFSHLP.SYS's far entry, 0: it is not there. Its functions 6 and 7 tell Windows's network that a redirector
 * of DOS has the network, and that it has it no more. */
extern void far *helper;
extern void call_helper(int function);
#pragma aux call_helper = "push bp" "push ax" "call dword ptr helper" "add sp,2" "pop bp" parm [ax] modify exact [ax bx cx dx si di es];
/** @brief Takes the interrupts; gives them back (0: another program has one of them now). */
extern void hook(void);
extern int unhook(void);

#endif
