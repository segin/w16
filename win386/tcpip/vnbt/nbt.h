/**
 * @file nbt.h
 * @brief w16's VNBT.386 (VNBT, device 049Bh): NetBIOS over TCP/IP (RFC 1001,
 * 1002; ARCHITECTURE.md 12.39). What its parts share.
 *
 * vnbtd.asm   the DDB, entry points, dynamic links
 * main.c      start-up, settings, memory, the timer, addresses, the API
 * ncb.c       the commands (NCBs) from VNETBIOS, those that wait
 * name.c      names: ours, others', the name service (UDP 137), WINS
 * files.c     LMHOSTS and HOSTS; DNS
 * sess.c      sessions (TCP 139)
 * dgram.c     datagrams (UDP 138)
 *
 * Interrupts: VTCP's events and the timer come at any time. State changes
 * with interrupts off, between lock() and work(); whatever calls out (a
 * POST routine, VTCP) is noted with later() meanwhile, and work() does it
 * in that order with the caller's interrupt flag back.
 */
#ifndef W16_NBT_H
#define W16_NBT_H
#include "w16vxd.h"
#pragma data_seg("_TEXT", "CODE")

/* NetBIOS's results */
#define NR_OK       0x00
#define NR_BUFLEN   0x01
#define NR_BADCMD   0x03
#define NR_TIMEOUT  0x05
#define NR_INCOMP   0x06
#define NR_LSN      0x08
#define NR_NORES    0x09
#define NR_CLOSED   0x0A
#define NR_CANCELLED 0x0B
#define NR_DUPNAME  0x0D
#define NR_NAMFUL   0x0E
#define NR_ACTSES   0x0F
#define NR_SESFULL  0x11
#define NR_REFUSED  0x12
#define NR_NUM      0x13
#define NR_NOCALL   0x14
#define NR_NAME     0x15
#define NR_CONFLICT 0x16
#define NR_DELETED  0x17
#define NR_ABORTED  0x18
#define NR_LANA     0x23
#define NR_CANNOT   0x24
#define NR_CANCEL   0x26
#define NR_PENDING  0xFF

/* TDI's */
#define T_OK        0
#define T_NOTTAKEN  0x17
#define T_MORE      0x18
#define T_PENDING   0xFF
#define EV_CONNECT  0
#define EV_DISC     1
#define EV_RECEIVE  3
#define EV_DGRAM    4
#define D_ABORT     2
#define D_RELEASE   4
#define NBUF_SIG    0x4655424E

#define TICK        125                 /* ms */
/* for a timer: from now on, behind the ticks still to be made up for when
   ours comes late */
#define TICKS(ms)   (SPAN(ms) + backlog())
#define SPAN(ms)    (((ms) + TICK - 1) / TICK)
vu32 backlog(void);
#define NODEV       8
#define NNAMES      255
#define NIPS        25                  /* of a group */

typedef void (__cdecl *DONE)(void *ctx, vu32 status, vu32 bytes);
#pragma pack(1)
struct ncb {
    vu8 cmd, ret, lsn, num;
    vu8 *buf;
    vu16 len;
    char call[16], name[16];
    vu8 rto, sto;
    vu32 post;
    vu8 lana, done;
    vu8 res[14];                        /* (VNETBIOS's, not ours) */
};
/** a command that waits: what it said, for its block may lie anywhere */
struct req {
    struct req *next;
    struct ncb *n;
    vu8 *buf;
    vu32 len, got, left;                /* left: ticks until it times out, 0: never */
    vu8 num;
    char call[16], name[16];
};
typedef struct ndisbuf { vu32 sig; struct ndisbuf *next; vu8 *data; vu32 offset, size; } NBUF;
typedef struct { vu32 count; vu16 len, type, port; vu32 ip; vu8 zero[8]; } TADDR;
typedef struct { vu32 handle; DONE done; void *ctx; vu32 status; } TREQ;
typedef struct { vu32 datalen; void *data; vu32 optlen; void *opt; vu32 addrlen; TADDR *addr; } TINFO;
typedef struct { vu32 entity, instance, class, type, id; } TID;
typedef struct { NBUF *buf; vu32 size; DONE done; void *ctx; vu16 *flags; } ERECV;
typedef struct { DONE done; void *ctx; TINFO *accept, *info; } ECONN;
struct tdi {
    vu32 (__cdecl *openaddr)(TREQ *r, TADDR *where, vu32 proto, vu8 *opt);
    vu32 (__cdecl *closeaddr)(TREQ *r);
    vu32 (__cdecl *openconn)(TREQ *r, void *ctx);
    vu32 (__cdecl *closeconn)(TREQ *r);
    vu32 (__cdecl *assoc)(TREQ *r, vu32 addr);
    vu32 (__cdecl *disassoc)(TREQ *r);
    vu32 (__cdecl *connect)(TREQ *r, vu32 *ms, TINFO *to, TINFO *back);
    vu32 (__cdecl *disconnect)(TREQ *r, vu32 *ms, vu32 flags, TINFO *info, TINFO *back);
    void *listen, *accept;
    vu32 (__cdecl *receive)(TREQ *r, vu16 *flags, vu32 *n, NBUF *b);
    vu32 (__cdecl *send)(TREQ *r, vu32 flags, vu32 n, NBUF *b);
    vu32 (__cdecl *senddg)(TREQ *r, TINFO *to, vu32 n, vu32 *sent, NBUF *b);
    void *recvdg;
    vu32 (__cdecl *setevent)(vu32 handle, vu32 type, void *proc, void *ctx);
    void *none[3];
    vu32 (__cdecl *query_ex)(TREQ *r, TID *id, NBUF *b, vu32 *size, void *ctx);
    vu32 (__cdecl *set_ex)(TREQ *r, TID *id, void *buf, vu32 size);
};
/** the head of a name service packet; all numbers the network's way round */
struct nshdr { vu16 id, flags, qd, an, ns, ar; };
#pragma pack()

struct dev;
struct conn;

/** a name of ours */
struct lname {
    char name[16];
    vu8 group, num;
    vu8 state;                          /* L_... */
    vu8 stage, tries;                   /* registering: whom is told, how often still */
    vu16 id;
    vu32 timer, refresh;                /* ticks */
    vu32 ttl;                           /* a WINS server's, in ticks */
    vu8 silent;                         /* a WINS server did not answer */
    vu8 refreshing;
    vu8 told;                           /* a WINS server has it */
    vu32 sessions;
    struct ncb *add, *del;              /* waits for that */
    struct req *listens, *any, *dgs, *bcasts;
};
enum { L_REGISTERING = 1, L_OURS, L_CONFLICT, L_LEAVING };

/** a card with an address */
struct dev {
    vu8 used, lana, wins_down;          /* (ticks are below) */
    vu32 ip, mask, bcast, wins[2];      /* the network's way round; 0: none */
    vu32 windown;                       /* ticks: WINS servers are not asked */
    vu8 card[6];
    vu32 h137, h138, h139;              /* VTCP's addresses; opened with an IP address */
    vu8 open;
    struct lname *names[NNAMES];        /* by number; 0 is "*" */
    vu32 nextname, nextlsn;
    struct conn *sess[NNAMES];          /* by session number */
    struct conn *idle;                  /* waiting to be called */
    vu32 nidle;
    struct req *any, *dgs;              /* for all names (FFh) */
    vu32 nsess;
};

/** a name of somebody else's, known for a while */
struct known {
    struct known *next;
    char name[16];
    vu32 ip[NIPS];
    vu8 n, group, preset;               /* preset: LMHOSTS's #PRE */
    vu32 life;                          /* ticks */
};
/** somebody who waits for a name: called with 0 if nobody has it */
struct asker { struct asker *next; void (*fn)(struct asker *a, struct known *k); void *arg; };

extern struct dev devs[NODEV];
extern vu32 set_refresh;
extern vu32 ndevs, nodetype;            /* 1 B, 2 P, 4 M, 8 H */
extern struct tdi *tdi;
extern char scope[256];                 /* as on the wire, without the last 0 */
extern vu32 scopelen;
extern vu32 set_bcount, set_btime, set_scount, set_stime, set_cache, set_names, set_sess, set_keep, set_dns,
    set_down, set_nsport, set_dnsport, set_refreshop, set_proxy, set_regcheck, set_random, set_lmtime;
extern vu32 dns[2];
extern char lmhosts[130], windir[130], domains[512];
extern vu32 stat_byb, stat_regb, stat_byw, stat_regw, stat_at;
extern char stat_names[8][16];

vu32 flags_cli(void);
#pragma aux flags_cli = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
void flags_back(vu32 f);
#pragma aux flags_back = "push eax" "popfd" "cld" parm [eax] modify exact [];
#define lock() flags_cli()
void work(vu32 f);                      /* the interrupts as they were, and what is noted done */
void later(void (*fn)(void *a, vu32 b), void *a, vu32 b);
void *alloc(vu32 n);                    /* zeroed; also at interrupt time; 0: none */
void mfree(void *p);

vu16 swap16(vu16 v);
#pragma aux swap16 = "xchg al, ah" parm [ax] value [ax] modify exact [ax];
vu32 swap32(vu32 v);
#pragma aux swap32 = "xchg al, ah" "rol eax, 16" "xchg al, ah" parm [eax] value [eax] modify exact [eax];
void copy(void *d, const void *s, vu32 n);
void zero(void *d, vu32 n);
int same(const void *a, const void *b, vu32 n);
int samename(const char *a, const char *b);     /* 16 bytes */
void request(TREQ *r, vu32 handle, DONE done, void *ctx);
void address(TADDR *a, vu32 ip, vu16 port);
void __cdecl nothing(void *ctx, vu32 status, vu32 bytes);
vu32 now(void);                         /* ticks */
vu32 chance(void);

/** a packet to send by UDP, and its bytes behind it */
struct pkt { NBUF b; TREQ r; vu32 handle, ip, n; vu16 port; };
#define PDATA(p) ((vu8 *)((p) + 1))
struct pkt *pkt_new(vu32 n);
void pkt_send(struct pkt *p, vu32 handle, vu32 ip, vu16 port);  /* by later() */
/** @brief A datagram for port 137, 138 or DNS's answer, complete. */
typedef void (*DGFN)(struct dev *d, vu32 ip, vu16 port, vu8 *p, vu32 n);
vu32 udp_open(struct dev *d, vu16 port, DGFN fn);
void dev_up(struct dev *d, vu32 ip, vu32 mask);
void dev_down(struct dev *d);
struct dev *dev_of(vu32 lana);

/* ncb.c */
vu32 ncb_command(struct ncb *n);
vu32 ncb_wait(struct ncb *n);
void complete(struct ncb *n, vu32 err); /* locked: by later() */
struct req *put_ncb(struct req **list, struct ncb *n);  /* behind the others; 0: no memory */
int take_ncb(struct req **list, struct ncb *n);         /* 0: it is not there */
void end_req(struct req *q, vu32 err);                  /* off its list already */
void end_list(struct req **list, vu32 err);

/* name.c */
vu32 name_encode(vu8 *to, const char *name);            /* with the scope; its length */
vu32 name_decode(const vu8 *p, vu32 n, vu32 at, char *name, vu32 *ours);        /* where it ends, 0: bad; ours: our scope */
void name_packet(struct dev *d, vu32 ip, vu16 port, vu8 *p, vu32 n);
struct lname *name_find(struct dev *d, const char *name);
struct lname *name_num(struct dev *d, vu32 num);
vu32 name_add(struct dev *d, struct ncb *n, int group);
vu32 name_delete(struct dev *d, struct ncb *n);
void name_gone(struct dev *d, struct lname *l);         /* no sessions any more: one that leaves goes */
void name_drop(struct dev *d, struct lname *l, vu32 err, int tell);
void name_all(struct dev *d);                           /* a new address: all told again */
void name_tick(struct dev *d);
struct known *known_find(const char *name);
struct known *known_new(const char *name, vu32 life);
void known_purge(int preset);
extern struct known *knowns;
void ask_name(struct dev *d, const char *name, struct asker *a);
void ask_tick(void);
void files_done(void);                  /* (name.c) those who wait for LMHOSTS go on */
vu32 status_write(struct dev *d, vu8 *b, vu32 room, vu32 kind, vu32 *n);
vu32 status_ask(struct dev *d, struct ncb *n, vu32 ip, const char *name);
int status_cancel(struct ncb *n);

/* files.c */
void files_read(void);                  /* not at interrupt time */
int files_want(void);                   /* 1: files on servers are being read: wait for files_done() */
void files_tick(void);
int files_find(const char *name, struct known *k);      /* LMHOSTS, HOSTS */
vu32 dns_ask(vu8 *b, const char *name, vu32 which, vu32 id);     /* a question: which suffix and server; 0: no more */
vu32 dns_server(vu32 which);
vu32 dns_answer(vu8 *p, vu32 n, vu32 *ip);              /* its id; ip 0: none */

/* sess.c */
vu32 sess_call(struct dev *d, struct ncb *n);
vu32 sess_listen(struct dev *d, struct ncb *n);
vu32 sess_hangup(struct dev *d, struct ncb *n);
vu32 sess_send(struct dev *d, struct ncb *n);
vu32 sess_receive(struct dev *d, struct ncb *n);
vu32 sess_any(struct dev *d, struct ncb *n);
vu32 sess_status(struct dev *d, struct ncb *n);
vu32 sess_cancel(struct dev *d, struct ncb *n);
void sess_all(struct dev *d);                           /* all of them end */
void sess_open(struct dev *d);
void sess_close(struct dev *d);
void sess_tick(struct dev *d);
vu32 sess_list(vu8 *b, vu32 room);                      /* NBTSTAT -s */
void sess_limit(struct dev *d, vu32 n);

/* dgram.c */
vu32 dg_send(struct dev *d, struct ncb *n, int bcast);
vu32 dg_receive(struct dev *d, struct ncb *n, int bcast);
void dg_packet(struct dev *d, vu32 ip, vu16 port, vu8 *p, vu32 n);
#endif
