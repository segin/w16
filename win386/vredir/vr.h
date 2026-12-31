/**
 * @file vr.h
 * @brief w16's VREDIR.386 (VRedir, device 0481h): Windows for Workgroups
 * 3.11's redirector, the client of SMB file servers, w16's own
 * (ARCHITECTURE.md 12.29). What its parts share.
 *
 * vrd.asm     the DDB, entry points, dynamic links
 * main.c      start-up and end, settings, small things
 * nb.c        NetBIOS: names, sessions, NCBs
 * nw.c        the same straight over IPX
 * smb.c       requests and replies, sessions with servers, tree connections
 * trans.c     transactions, named pipes
 * file.c      IFSMGR's requests: connections, files, directories
 * cache.c     files' data kept here, oplocks
 * lock.c      locks in files
 * net.c       the network functions of INT 21h and 2Fh, remote administration
 * mail.c      mailslots, the browser's part, messages, the services
 * message.c   messages from one user to another
 * list.c      the list of servers
 *
 * Strings and paths are as IFSMGR hands them over. What comes from the
 * network is never trusted: every count and offset in a reply is checked
 * against the message (struct reply).
 */
#ifndef W16_VR_H
#define W16_VR_H

#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#define NLANA       8
#define NIPX        16                  /* the "LANA" of what goes straight over IPX (nw.c) */
#define NNET        17
#define MSGSIZE     0x0B68              /* the largest message a server may send us */
#define RXSIZE      0x0C00
#define TXSIZE      0x1200              /* the largest we send */
#define RAWSIZE     0x8000              /* a raw transfer */
#define MAXREQ      24
#define HEAPZERO    1

/* DOS's errors */
#define E_FUNC      1
#define E_NOFILE    2
#define E_NOPATH    3
#define E_ACCESS    5
#define E_HANDLE    6
#define E_NOMEM     8
#define E_NOMORE    18
#define E_SHARE     32
#define E_LOCKED    33
#define E_NOTSUPP   50
#define E_NOSERVER  53
#define E_DEVGONE   55                  /* the session is gone */
#define E_BADREPLY  58
#define E_NETERR    59
#define E_NETNAME   64
#define E_NETACCESS 65
#define E_DEVTYPE   66
#define E_NOSHARE   67
#define E_EXISTS    80
#define E_PASSWORD  86
#define E_PARAM     87
#define E_NOUSE     2250

#pragma pack(1)
/** @brief A NetBIOS control block. */
struct ncb {
    vu8 cmd, ret, lsn, num;
    vu32 buf;
    vu16 len;
    char call[16], name[16];
    vu8 rto, sto;
    vu32 post;
    vu8 lana, done;
    vu8 rsv[14];
};

/** @brief IFSMGR's request block, as its calls showed it. */
struct ioreq {
    vu32 len;                           /* 00 bytes; a file's attributes */
    vu8 flags, user;                    /* 04 what is asked */
    vu16 sfn;
    vu32 pid;                           /* 08 */
    char *path;                         /* 0C */
    vu32 aux1;                          /* 10 a second name; where an open's procedures go */
    vu8 *data;                          /* 14 */
    vu16 options, error;                /* 18 */
    vu32 rh;                            /* 1C the connection: a struct res */
    vu32 fh;                            /* 20 the file: a struct file; a connection's own number at IFSMGR */
    vu32 pos;                           /* 24 */
    vu32 aux2;                          /* 28 */
    vu32 aux3;                          /* 2C */
    vu32 r30, size, r38, r3c, r40, time;
};
#pragma pack()

/** @brief Which of the two users that can be logged on a request is from: 0
 * the one programs are (IFSMGR numbers it 1), 1 the other (IFSMGR's 0); more
 * is nobody. */
#define user_slot(n) ((vu32)(n) ^ 1)
#define user_of(p) ((p) ? user_slot((p)->user) : 0)

/** @brief An NCB with what follows its end. */
struct xncb {
    struct ncb n;                       /* first: the POST gets its address */
    void (*fn)(struct xncb *);          /* called from a global event */
    void *ctx;
    struct xncb *next;
    vu32 ended;
};

struct req;
struct ioreq;
/** @brief IFSMGR's event: fn(event, request block) is called later, with a
 * request block (to be freed) when flags has EV_IOREQ: it may wait then. */
struct event {
    vu32 r0, r4, r8;
    void (__cdecl *fn)(struct event *e, struct ioreq *p);
    void *ctx;
    vu32 flags;
};

/** @brief A session with a server (a virtual circuit). */
struct vc {
    struct vc *next;
    char server[17];
    vu8 state;                          /* VC_* */
    vu8 lana, lsn;
    vu8 busy;                           /* being connected or logged on by someone */
    vu8 dialect, sec, caps;             /* negotiated: DIA_*, security mode, CAP_* */
    vu8 key[8];                         /* the server's challenge */
    vu32 maxbuf, maxmpx, sesskey;
    vu16 uid[2];                        /* 0xFFFF: not logged on */
    vu32 gen;                           /* counts its connections */
    vu32 refs;                          /* connections (struct res) and callers in it */
    vu32 urgent;                        /* so many requests more than maxmpx */
    vu32 nreq, excl;                    /* requests under way; one alone */
    vu32 calls, callerr;
    vu32 used;                          /* ticks when last used */
    vu32 rxbusy, hangbusy;
    struct xncb rxn, hang;
    vu8 *rx;
    vu16 mid, srvmpx;                   /* the last request's number; what the server said it takes */
    struct req *rawq;                   /* waits for bare data */
    struct link *nw;                    /* nw.c's */
    vu32 calling;                       /* LANAs it is called on, a bit each */
    struct event grace;                 /* when a preferred way has had its time */
    vu8 gracing;                        /* that event is to come: vc must stay */
    struct xncb *held;                  /* a CALL that got through while IPX may be faster (nb.c) */
    vu8 ipx;                            /* the session goes straight over IPX */
    vu8 nompx;                          /* the server has no multiplexed reads or writes */
};
#define VC_NONE     0
#define VC_CALLING  1
#define VC_UP       2

#define DIA_NONE    0xFF
#define DIA_CORE    0
#define DIA_LM21    3
#define CAP_RRAW    1
#define CAP_WRAW    2
#define CAP_COREOPEN 4
#define CAP_LM21    8
#define CAP_CORE    0x10
#define CAP_LM      0x20                /* session set-up, X commands */
#define CAP_LM12    0x40

/** @brief A connection to a share (a tree connection). */
struct res {
    struct res *next;
    struct vc *vc;
    vu8 type;                           /* RT_*: what was asked for, then what it is */
    vu8 flags;                          /* RF_* */
    vu16 tid;
    vu32 gen;                           /* of vc's, when tid was given */
    vu32 ifs;                           /* IFSMGR's number for it */
    vu32 files;                         /* open */
    vu32 expire;                        /* ticks: when to forget it, 0 no */
    vu32 pins;                          /* callers in it */
    char share[46], password[17];
};
#define RT_ANY      0
#define RT_DISK     1
#define RT_PRINT    2
#define RT_COMM     3
#define RT_IPC      4
#define RF_CONN     1                   /* tid is good while gen is */
#define RF_UNC      2                   /* made by a UNC name */
#define RF_DEAD     4                   /* disconnected: gone with its last file */
#define RF_PASS     8

/** @brief An open file. */
struct file {
    struct file *next;
    struct res *res;
    vu16 fid;
    vu32 gen;                           /* of the session it was opened in */
    vu8 mode, user, wrote, timeset;
    vu8 print;                          /* a job opened by the core protocol */
    vu8 shut;                           /* closed at the server already */
    vu16 attr;
    vu32 pid, size, time;               /* time: DOS's */
    vu8 pipe;
    vu16 pipe_size;
    vu32 pipe_timeout, pipe_state;
    vu8 busy, keep_read, keep_write;    /* what may be kept here (cache.c) */
    vu8 oplock, breaking;
    vu16 late;                          /* an error to be told */
    vu32 pins;                          /* callers in it */
    vu8 *rbuf, *wbuf;
    vu32 rpos, nread;                   /* what was read: a page at rpos */
    vu32 dirty, ndirty, since;          /* what was written: from dirty on, since when */
    vu32 behind;                        /* writes under way nobody waits for */
    struct lock *locks;                 /* (lock.c) */
    vu8 parked;                         /* closed by the program, still open at the server: PARK_* */
    vu32 idle;                          /* since when (ticks) */
    char path[1];
};

#define PARK_NO     0
#define PARK_YES    1
#define PARK_ENDS   2                   /* being closed */

/** @brief A request to a server and its reply. */
struct req {
    struct req *next;                   /* all of them */
    struct vc *vc;
    struct res *res;
    vu32 gen;                           /* of vc's when it was made */
    vu8 used, cmd, user;
    vu8 sent, replied;                  /* its message has gone; an answer or an error is here */
    vu8 patient;                        /* the answer may take as long as it likes */
    struct answer *tr;                  /* a transaction's (trans.c) */
    vu8 noreply, forget;                /* there is no answer; nobody waits: it frees itself at its end */
    void (*fin)(struct req *q);         /* with forget: called at the end */
    struct file *f;                     /* (cache.c's writes) */
    vu32 want;
    vu16 mid;
    vu32 err;                           /* DOS's error, 0 fine */
    vu32 limit;                         /* ticks when it is given up, 0 never */
    struct xncb n;
    vu8 *tx, *rx;
    vu32 txlen, rxlen;                  /* rxlen 0: no reply came */
    vu32 wat, bat;                      /* while it is put together: where its words and its bytes start */
    vu8 *raw;                           /* a raw reply goes here */
    vu32 rawmax, rawgot, rawat;         /* rawat: its place in the file (multiplexed) */
    struct req *wait;                   /* (nw.c) */
};

/** @brief A reply's fields, checked. */
struct reply {
    vu8 *w;                             /* its words */
    vu32 nw;                            /* how many */
    vu8 *b;                             /* its bytes */
    vu32 nb;
};

/** @brief What SYSTEM.INI says. */
struct settings {
    char computer[17], workgroup[17], comment[49], user[21];
    char windir[80];                    /* no backslash at its end */
    vu32 timeout;                       /* seconds a server may take */
    vu32 keep;                          /* seconds an unused connection by a UNC name stays */
    int raw_read, raw_write;
    int cache;                          /* files' data may be kept here */
    int lm_announce;                    /* LAN Manager 1.0's announcements, too */
    vu32 debug;
};
/** @brief A LANA's place in [network] PrefTrans, 0 the first; those not there come after. */
extern vu8 rank[NNET];
extern struct settings set;
extern vu32 sys_vm, provider, started;

/* the services linked to (vrd.asm) */
vu32 __cdecl _HeapAllocate(vu32 n, vu32 flags);
vu32 __cdecl _HeapFree(vu32 p, vu32 flags);
vu32 __cdecl _SelectorMapFlat(vu32 vm, vu32 sel, vu32 flags);
void __cdecl vmm_get_cur_vm(struct vregs *r);
void __cdecl vmm_get_sys_vm(struct vregs *r);
void __cdecl vmm_call_global_event(struct vregs *r);
void __cdecl vmm_system_time(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_config_dir(struct vregs *r);
void __cdecl vmm_hook_service(struct vregs *r);
void __cdecl vmm_profile_string(struct vregs *r);
void __cdecl vnetbios_version(struct vregs *r);
void __cdecl vnetbios_submit(struct vregs *r);
void __cdecl vnetbios_enum(struct vregs *r);
void __cdecl vnetsup_version(struct vregs *r);
void __cdecl vnetsup_config(struct vregs *r);
vu32 __cdecl vnetsup_shutdown(void (__cdecl *f)(void));
vu32 __cdecl vnetsup_status(vu32 what, vu32 version, vu32 device);
vu32 __cdecl vnetsup_answer(vu32 challenge, vu32 password, vu32 answer);
vu32 __cdecl ifs_register_net(int (__cdecl *f)(struct ioreq *), vu32 version);
vu32 __cdecl ifs_register_mailslot(int (__cdecl *f)(struct ioreq *), vu32 version);
void __cdecl ifs_net_time(struct vregs *r);
vu32 __cdecl ifs_block(void *key);
vu32 __cdecl ifs_wakeup(void *key);
vu32 __cdecl ifs_yield(void);
struct event;
vu32 __cdecl ifs_sched_event(struct event *e, vu32 ms);
vu32 __cdecl ifs_queue_event(struct event *e);
vu32 __cdecl ifs_free_ioreq(struct ioreq *p);
vu32 __cdecl ifs_make_mailslot(void *fn, const char *name, vu32 *handle);
/** @brief A message for a mailslot here. @param lana where it came in (a byte)
 * @param from its sender's NetBIOS name @param addr the sender's address when
 * it came straight over IPX (left 0 here), else 0 @return DOS's error */
vu32 __cdecl ifs_write_mailslot(const char *name, void *data, vu32 n, vu32 lana, const void *from, vu32 addr);
vu32 __cdecl ifs_deregister(vu32 id, vu32 what);
vu32 __cdecl ifs_mount_name(const vu8 *use, vu32 provider, vu32 level);
void __cdecl server_version(struct vregs *r);
void __cdecl server_register(struct vregs *r);
void __cdecl nwlink_version(struct vregs *r);
void __cdecl nwlink_call(struct vregs *r);
extern vu32 p_nb_post, p_nb_event, p_nw_esr, vr_hook26_prev;
void __cdecl vr_hook26(void);
void __cdecl vr_dos_name(const char *name, vu32 number);
vu32 __cdecl vr_dos_redirector(void);   /* 1: one is loaded in real mode */

#define EV_IOREQ 0x10

/* interrupts off, and back as they were */
vu32 cli_(void);
void sti_(vu32 f);
#pragma aux cli_ = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
#pragma aux sti_ = "push eax" "popfd" parm [eax] modify exact [];

/* main.c */
void dbg(const char *s);
void dbgx(vu32 v);
vu32 ticks(void);                       /* milliseconds */
vu32 now(void);                         /* seconds since 1970 */
void *alloc(vu32 n);                    /* zeroed */
void mfree(void *p);
void copy(void *d, const void *s, vu32 n);
void zero(void *d, vu32 n);
vu32 len(const char *s);
int same(const char *a, const char *b);
void copys(char *d, const char *s, vu32 size);
char up(char c);
vu32 r16(const vu8 *p);
vu32 r32(const vu8 *p);
void w16(vu8 *p, vu32 v);
void w32(vu8 *p, vu32 v);
const char *setting(const char *key, const char *def);
vu32 unix_to_dos(vu32 t);               /* date << 16 | time */
vu32 dos_to_unix(vu32 d);

/* nb.c */
/* our names on a LANA */
#define NAME_COMPUTER   0
#define NAME_GROUP      1
#define NAME_MASTER     2               /* the workgroup's master browser */
#define NAME_ELECT      3               /* its elections */
#define NAME_BROWSE     4               /* all masters */
#define NAME_MESSAGE    5               /* messages to this computer */
#define NAME_USER       6               /* messages to the user */
#define NAMES           7
vu8 nb_num(vu32 lana, vu32 which);      /* its number, 0 not there */
void nb_name(vu32 which, char *d);
void nb_name16(char *d, const char *name, vu32 kind);
void nb_add_name(vu32 lana, vu32 which, void (*fn)(vu32 lana, vu32 which, vu32 ret));
void nb_drop_name(vu32 lana, vu32 which);
extern vu32 lana_mask;
void submit(struct xncb *x);
int nb_start(void);
void nb_stop(void);
vu32 nb_list(vu8 *rec);                 /* the transports: 6 bytes each, their number */
vu32 nb_call(struct vc *vc);            /* connects: 0 or DOS's error */
void nb_send(struct req *q, vu8 *buf, vu32 n);
void nb_drop(struct vc *vc, vu32 err);  /* the session ends, its requests with err */
void nb_settle(struct vc *vc);          /* waits until nothing of an ended session is left */
vu32 nrc_error(vu32 nrc);

void __cdecl nb_post(struct vregs *r);

/* nw.c */
extern int nw_ready;                    /* there is IPX */
int nw_start(void);
void nw_stop(void);
void nw_find(struct vc *vc);
void nw_found(struct vc *vc);
vu32 nw_size(struct vc *vc);            /* its largest message */
void nw_send(struct req *q);
void nw_drop(struct vc *vc);
int nw_busy(struct vc *vc);
#define GRACE 150                       /* ms a preferred way has to answer */
int nw_asking(struct vc *vc);           /* the server has just been asked for over IPX */
void nb_held(struct vc *vc);
void nw_mail(const char *to, const vu8 *m, vu32 n);
int nw_user_find(const char *name, void *key);
int nw_user_state(void);                /* 0 being looked for, 1 there, -1 not */
vu32 nw_user_ask(vu8 *b, vu32 n, vu32 room);
void nw_user_end(void);

/* smb.c */
extern struct vc *vcs;
extern struct res *ress;
struct vc *vc_get(const char *server);
void vc_put(struct vc *vc);
struct res *res_find(struct vc *vc, const char *share, vu32 type);
struct res *res_make(struct vc *vc, const char *share, vu32 type);
vu32 res_connect(struct res *res, vu32 user);
void res_drop(struct res *res);         /* disconnects and forgets it */
void smb_tick(void);
void vc_message(struct vc *vc, vu8 *m, vu32 n, int more);       /* a message has come (nb.c) */
void vc_requests_end(struct vc *vc, vu32 err);

struct req *rq_new(struct vc *vc, vu32 cmd, vu32 pid);
void rq_free(struct req *q);
struct req *rq_begin(struct res *res, struct ioreq *p, vu32 cmd, vu32 *err);
void rq_w(struct req *q, vu32 v);       /* a word */
void rq_d(struct req *q, vu32 v);       /* two */
void rq_bytes(struct req *q);           /* the words end here */
void rq_put(struct req *q, const void *p, vu32 n);
void rq_str(struct req *q, const char *s);
void rq_buf4(struct req *q, const char *s);     /* 04h, a name */
void rq_send(struct req *q);            /* sends it; no waiting */
void rq_ready(struct req *q);           /* its counts and numbers filled in */
vu32 rq_wait(struct req *q);
vu32 rq_call(struct req *q);            /* sends it and waits: 0 or DOS's error */
vu32 rq_reply(struct req *q, vu32 words, struct reply *r);      /* at least that many words: 0 or an error */
void vc_alone(struct vc *vc);           /* waits until no other request is under way and keeps them out */
void vc_shared(struct vc *vc);
void vc_new_user(vu32 user);            /* sessions are to log on again */

void rq_again(struct req *q, vu32 cmd); /* another message of the same request */
void rq_over(struct req *q);            /* its message has gone, or its answer is here */

/* trans.c */
/** @brief A transaction: what goes out; where the answer goes. */
struct trans {
    const char *name;
    const vu16 *setup;
    vu32 cmd, ns;                       /* 25h or 32h; words of setup */
    const vu8 *par, *data;
    vu32 np, nd;
    vu8 *rp, *rd;
    vu32 maxp, maxd;                    /* the rooms there; then how much came */
    vu32 timeout, patient;
    vu32 gen;                           /* of the session a file belongs to, 0 any */
};
vu32 transact(struct res *res, struct ioreq *p, struct trans *t);
int tr_part(struct req *q, vu8 *m, vu32 n);
void tr_more(struct req *q);            /* made a request for the rest of the answer */

/* cache.c */
void file_lock(struct file *f);
void file_unlock(struct file *f);
void cache_open(struct file *f, int oplock);
vu32 cache_flush(struct ioreq *p, struct file *f);
void cache_flush_all(struct ioreq *p, struct res *res);
vu32 cache_read(struct ioreq *p, struct file *f, vu32 pos, vu8 *d, vu32 n, vu32 *got);
vu32 cache_write(struct ioreq *p, struct file *f, vu32 pos, const vu8 *d, vu32 n, vu32 *put);
void cache_free(struct file *f);
void start_work(void);
void cache_lost(struct vc *vc);
void cache_tick(vu32 t);
void file_break(struct vc *vc, vu8 *m, vu32 n);

/* lock.c */
int __cdecl vr_lock(struct ioreq *p);
int lock_hit(struct file *f, vu32 pid, vu32 at, vu32 n);        /* locked by another process? */
void lock_release(struct ioreq *p, struct file *f);     /* a process closes f: its locks */
void lock_give(struct file *f, int back);       /* the server is told of those only we know */
void lock_free(struct file *f);

/* file.c */
extern struct file *files;
void file_unpark(struct ioreq *p, struct res *res, const char *path);   /* closed at the server, too; path 0: all */
void file_end(struct ioreq *p, struct file *f);
vu32 net_read(struct ioreq *p, struct file *f, vu32 pos, vu8 *d, vu32 n, vu32 *got);
vu32 net_write(struct ioreq *p, struct file *f, vu32 pos, const vu8 *d, vu32 n, vu32 *put);
typedef int (__cdecl *ifsproc)(struct ioreq *);
/** @brief A table of procedures as IFSMGR wants it. */
struct proctable { vu32 head; ifsproc f[7]; };
extern struct proctable pipe_misc;      /* (trans.c) */
extern ifsproc pipe_procs[4];
int __cdecl vr_mount(struct ioreq *p);
int __cdecl vr_close(struct ioreq *p);
int __cdecl unsupported(struct ioreq *p);
int __cdecl nothing(struct ioreq *p);
int done(struct ioreq *p, vu32 e);      /* stores the error, returns it */
vu32 file_ok(struct file *f);
struct req *begin_file(struct ioreq *p, struct file *f, vu32 cmd, vu32 *e);
vu32 write_raw(struct ioreq *p, struct file *f, vu32 pos, const vu8 *d, vu32 n, vu32 *put);
struct res *ipc_get(const char *server, vu32 user, vu32 *err);  /* its IPC$, pinned */

/* mail.c */
#define NBACKUP 8
/** @brief What is known of the browsers of a LANA. */
struct browsers {
    char master[17];
    vu8 answered;
    char backup[NBACKUP][17];
    vu32 nbackup, token;
};
extern struct browsers browsers[NNET];
void mail_start(void);
void mail_stop(void);
void mail_tick(vu32 t);
void mail_listen(vu32 lana, vu32 which);
void mail_datagram(vu32 l, vu32 which, vu8 *p, vu32 n, const char *from);
void mail_send(vu32 lana, const char *to, const char *slot, const vu8 *d, vu32 n);
int __cdecl vr_mailslot(struct ioreq *p);

/* message.c */
void message_listen(vu32 lana, vu32 which);
vu32 message_send(const char *to, const vu8 *d, vu32 n);
int message_ours(const char *name);
vu32 message_packet(vu8 *d, vu32 n, const vu8 *from);

/* list.c */
void list_start(void);
vu32 list_of(struct ioreq *p, vu8 *b);  /* 5F88h */
vu32 server_list(struct ioreq *p, vu32 level, vu8 *out, vu32 size, vu32 base, vu32 kinds, const char *group,
                 vu32 *n, vu32 *total);

/* net.c */
int net_user(vu32 user, char *name, char *password);    /* who is logged on */
extern char user_domain[17];
void net_start(void);
void net_server(void);                  /* SERVER is told of NetWkstaGetInfo */

#endif
