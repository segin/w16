/**
 * @file srv.h
 * @brief w16's VSERVER.386 (SERVER, device 0032h): Windows for Workgroups
 * 3.11's file and print server, w16's own (ARCHITECTURE.md 12.28). What
 * its parts share.
 *
 * srvd.asm    the DDB, entry points, dynamic links
 * stub.asm    the DOS program that runs in the server's virtual machine
 * main.c      start-up, that machine, its loop, DOS calls, NetBIOS sessions
 * smb.c       the SMB commands
 * share.c     shares, and the API of File Manager, Net Watcher and others
 * rap.c       remote administration (TRANSACTION to \PIPE\LANMAN)
 * spool.c     print jobs
 * audit.c     the event log
 * browser.c   the workgroup's list of servers
 * nwlink.c    sessions straight over IPX
 */
#ifndef W16_SRV_H
#define W16_SRV_H

#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#define NSESS       28                  /* NetBIOS sessions, those listening included */
#define NIDLE       3                   /* listening on each LANA */
#define NTREE       128
#define NFILE       128                 /* files clients have open */
#define NSHARE      48
#define NJOB        32
#define NLANA       8
#define NIPX        16                  /* the "LANA" of what goes straight over IPX (VREDIR's number) */
#define NNET        17
#define IPXBUF      0x0596              /* the message size there */
#define BUFSIZE     0x0B68              /* the message size told to clients */
#define RXSIZE      0x1100
#define TXSIZE      0x1100
#define XSIZE       0x4400              /* the DOS program's transfer buffer */

/* errors: class and code as an SMB has them (class | code << 16) */
#define ERRDOS      1
#define ERRSRV      2
#define ERRHRD      3
#define ERR(c, n)   ((vu32)(c) | (vu32)(n) << 16)
#define E_ERROR     ERR(ERRSRV, 1)
#define E_BADPW     ERR(ERRSRV, 2)
#define E_ACCESS    ERR(ERRSRV, 4)
#define E_INVTID    ERR(ERRSRV, 5)
#define E_INVNET    ERR(ERRSRV, 6)
#define E_INVDEV    ERR(ERRSRV, 7)
#define E_BADFILE   ERR(ERRDOS, 2)
#define E_BADPATH   ERR(ERRDOS, 3)
#define E_NOACCESS  ERR(ERRDOS, 5)
#define E_BADFID    ERR(ERRDOS, 6)
#define E_BADFUNC   ERR(ERRDOS, 1)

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
#pragma pack()

/** @brief A share. */
struct share {
    vu8 used;                           /* 2: removed, its last user not gone */
    vu8 type;                           /* 0 disk, 1 printer, 2 device, 3 IPC */
    char name[13];
    char path[130];                     /* as given: C:\DIR\ */
    char remark[49];
    vu8 has_full, has_ro;               /* that access is there */
    char full[9], ro[9];                /* its password */
    vu32 users;                         /* tree connections */
};
#define SH_DISK     0
#define SH_PRINT    1
#define SH_COMM     2
#define SH_IPC      3

struct sess;
/** @brief A tree connection. */
struct tree {
    struct sess *s;                     /* 0: free */
    struct share *sh;
    vu16 tid;
    vu8 full;                           /* may write */
    vu8 gen;
    vu32 since;
};

/** @brief A file a client has open. */
struct file {
    struct sess *s;                     /* 0: free */
    struct tree *t;
    vu16 fid, pid, h;                   /* ours, the client's process, DOS's handle */
    vu16 mode;                          /* the open mode asked for */
    vu8 gen, wrote, kill;
    vu32 late;                          /* an error of a write nobody waited for */
    vu32 mpxtotal, mpxdone, mpxmask;    /* WRITE MULTIPLEXED: bytes to come, come; parts */
    vu8 mpx;                            /* 1 under way, 2 with an answer at its end */
    struct job *job;                    /* a print job's file */
    vu32 pos;
    char path[130];
};

/** @brief A session: one operation of the transport's at a time. */
struct sess {
    vu32 op;                            /* OP_* */
    vu32 done;                          /* the operation has ended (set by the NCB's POST) */
    struct ncb n, hn;                   /* the operation's; the hang-up's */
    vu32 hdone;
    vu8 lana, lsn, closing, kill;       /* kill: Net Watcher ends it */
    vu8 ipx;                            /* no NetBIOS session: nwlink.c's */
    char client[17];                    /* its computer name, blanks to 15, a NUL */
    char user[21];
    vu32 since, active;                 /* seconds since 1970 */
    int dialect, proto;
    vu8 challenge[8];
    vu32 maxbuf;                        /* the client's */
    vu8 *rx;
    vu32 rxlen;
    vu8 *tx;
    vu32 txlen;
    vu8 *big;                           /* a buffer for a long or raw transfer */
    vu32 bigsize;
    int (*more)(struct sess *s);        /* called when the reply has gone; nonzero: another is on its way */
    int (*raw)(struct sess *s);         /* what a raw message received is for */
    /* a request being carried on */
    struct file *mf;
    vu32 moff, mleft, mtotal, mdone;
    struct xact *x;
    struct share *odd[8];               /* connections refused for their device (event log) */
    vu8 oddfull[8], nodd, tries;
    vu32 retry;                         /* a lock waited for: when to give up (ms), 0 none */
};
#define OP_FREE     0
#define OP_LISTEN   1
#define OP_RECV     2
#define OP_SEND     3
#define OP_WAIT     4                   /* no operation: the request is tried again */
#define OP_IDLE     5                   /* a listen that failed: again later */

/** @brief DOS's registers for a call. */
struct dosregs { vu32 ax, bx, cx, dx, si, di, ds, es, cf; };

/** @brief All the big tables, in one block of the VMM's heap. */
struct tables {
    struct sess sess[NSESS];
    struct tree tree[NTREE];
    struct file file[NFILE];
    struct share share[NSHARE];
};
extern struct tables *T;

/* the services linked to (srvd.asm) */
void vxd_call_proc(vu32 proc, struct vregs *r);
vu32 __cdecl _HeapAllocate(vu32 n, vu32 flags);
vu32 __cdecl _HeapFree(vu32 p, vu32 flags);
vu32 __cdecl _SelectorMapFlat(vu32 vm, vu32 sel, vu32 flags);
vu32 __cdecl vnetsup_answer(vu32 challenge, vu32 password, vu32 answer);
#define HEAPZERO 1

/* main.c */
extern char computer[17], comment[49], workgroup[17], windir[130];
extern vu32 srv_vm, sys_vm, priority, cpu_server;
extern vu32 xlin, xseg, xoff;           /* the transfer buffer: linear (this VM's), segment, offset */
extern int audit_on, audit_kb;
extern vu32 audit_events;
void dbg(const char *s);
void dbgx(vu32 v);
vu32 now(void);                         /* seconds since 1970 */
vu32 ticks(void);                       /* milliseconds */
void start_server(struct vregs *r);
int dos(struct dosregs *d);             /* INT 21h; DOS's error or 0 */
int sdos(struct sess *s, vu32 pid, struct dosregs *d);  /* the same for a client (5D00h) */
void ncb_submit(struct ncb *n, vu32 *done);
vu32 lana_name(vu32 l);                 /* the number of our name on it */
void hangup(struct sess *s);
struct sess *sess_new(void);            /* a free one with its buffers, or 0 */
void sess_begin(struct sess *s, const vu8 *client);
void session_event(struct sess *s);
void session_gone(struct sess *s);
void wake(void);
void set_priority(void);

/* strings */
void copy(void *d, const void *s, vu32 n);
void zero(void *d, vu32 n);
int len(const char *s);
int same(const char *a, const char *b); /* any case */
int same_bytes(const void *a, const void *b, vu32 n);
int same_case(const char *a, const char *b);
void copys(char *d, const char *s, int size);
char up(char c);
vu32 r16(const vu8 *p);
vu32 r32(const vu8 *p);
void w16(vu8 *p, vu32 v);
void w32(vu8 *p, vu32 v);

/* smb.c */
void smb_request(struct sess *s);       /* s->rx: a reply sent, or something begun */
void smb_retry(struct sess *s);
void smb_close_file(struct file *f, vu32 time);
void smb_drop_tree(struct tree *t);
void send_reply(struct sess *s, vu32 n);
void send_raw(struct sess *s, vu8 *buf, vu32 n);
vu32 unix_to_dos(vu32 t);               /* date << 16 | time */
vu32 dos_to_unix(vu32 d);
/* a file's own calls for spool.c */
vu32 file_write(struct file *f, vu32 off, const vu8 *data, vu32 n, vu32 *done);

/* share.c */
struct share *share_find(const char *name);
struct share *share_older(struct share *last);
void share_init(void);
void pm_api(struct vregs *r);

/* rap.c */
void trans_request(struct sess *s);
void trans_free(struct sess *s);
const char *own_name(void);             /* the computer's, without blanks */
int rap_register(vu32 api, vu32 desc);

/* spool.c */
struct job {
    vu8 used;                           /* 1 being written, 2 ready */
    vu16 id;
    struct share *sh;
    struct file *f;
    char file[13], name[49], client[17], user[21];
    vu32 size, when;
};
extern struct job jobs[NJOB];
struct job *spool_new(struct sess *s, struct share *sh, const char *name);
void spool_done(struct job *j);
void spool_drop(struct job *j);
vu32 spool_op(vu32 job, vu32 op, vu32 arg); /* 2 hold, 3 go on, 4 delete, 5 move (arg the place) */
vu8 *spool_queue(const struct share *sh);
vu32 spool_api(vu32 fn, vu32 lin, struct client_regs *c);

/* browser.c */
void browser_init(vu32 maintain);       /* at Init_Complete */
void browser_up(vu32 lana);             /* our name is on it */
void browser_work(void);
void browser_end(void);                 /* Windows ends */
int browser_post(struct ncb *n);        /* was it one of the browser's? */
int browser_has(vu32 lana);
int browser_next(vu32 l, vu32 type, int *at, const char **name, vu32 *version, vu32 *kind, const char **text);

/* nwlink.c */
void nw_init(void);                     /* at Init_Complete */
void nw_work(void);
void nw_send(struct sess *s, const vu8 *buf, vu32 n);
void nw_gone(struct sess *s);
void nw_say(const char *name, vu32 kind, const vu8 *data, vu32 n);
void nw_ask(const char *name, struct ncb *n, vu32 *done);   /* another server's address, */
void nw_ask_send(vu8 *buf, vu32 n, vu32 room);      /* a request to it, its reply */
void nw_ask_more(void);
void nw_ask_end(void);
void nw_end(void);

/* audit.c */
#define AU_START    0
#define AU_STOP     1
#define AU_CONNECT  2
#define AU_DISCONN  3
#define AU_BADPW    4
#define AU_JOB      5
void audit(int what, struct sess *s, const struct share *sh, vu32 arg);
void audit_idle(void);
vu32 audit_api(vu32 fn, vu32 lin);

#endif
