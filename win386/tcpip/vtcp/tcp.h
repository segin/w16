/**
 * @file tcp.h
 * @brief w16's VTCP.386 (VTCP, device 048Ah): TCP and UDP of TCP/IP-32 for
 * Windows for Workgroups, w16's own (ARCHITECTURE.md 12.33). What its parts
 * share.
 *
 * vtcpd.asm   the DDB, entry points, dynamic links, checksum
 * main.c      start-up, settings, memory, what is to be called, the timer
 * tdi.c       the transport interface: addresses, connections, questions
 * udp.c       datagrams
 * tcp.c       connections: the state machine, sending, receiving
 *
 * Interrupts: packets come at interrupt time, at any point of what a caller
 * began. All state changes with interrupts off (lock, unlock) and nothing
 * is called out to there: a completion, an event or a segment is noted and
 * work() does it with the caller's interrupt flag back, one at a time, so
 * that another call may come in meanwhile, or from the one called.
 */
#ifndef W16_TCP_H
#define W16_TCP_H

#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

/* TDI's results */
#define T_OK        0x00
#define T_NOMEM     0x01
#define T_INUSE     0x02
#define T_BADADDR   0x03
#define T_NOADDR    0x04
#define T_ADDRINV   0x06
#define T_OVERFLOW  0x09
#define T_BADEVENT  0x0A
#define T_REFUSED   0x0E
#define T_NOCONN    0x0F
#define T_NOTASSOC  0x11
#define T_ASSOC     0x12
#define T_ACTIVE    0x13
#define T_RESET     0x14
#define T_ABORTED   0x15
#define T_NOTTAKEN  0x17
#define T_MORE      0x18
#define T_STATE     0x19
#define T_PARAM     0x1A
#define T_UNREACH   0x1C
#define T_QUERY     0x1F
#define T_TIMEOUT   0x20
#define T_SMALL     0x21
#define T_TOOBIG    0x23
#define T_REQUEST   0xFE
#define T_PENDING   0xFF

/* events */
#define EV_CONNECT  0
#define EV_DISC     1
#define EV_ERROR    2
#define EV_RECEIVE  3
#define EV_DGRAM    4
#define EV_URGENT   5
#define NEV         6

/* disconnecting: how */
#define D_ABORT     2
#define D_RELEASE   4
/* data's flags */
#define R_NORMAL    0x20
#define R_URGENT    0x40
#define R_COPY      0x200
#define R_ENTIRE    0x400
#define R_NOW       0x800

/* IP's */
#define IP_PENDING      0x2BF7
#define IP_NOPORT       0x2B2A
#define IP_NET_UNREACH  0x2AFA
#define IP_PROT_UNREACH 0x2AFC
#define IP_QUENCH       0x2B08
#define IP_ADDR_DELETED 0x2B0B
#define IP_SPEC_MTU     0x2B0C
#define IP_MTU_CHANGE   0x2B0D
#define A_NOTONE        1               /* an address type's bit: several, or none */
#define A_REMOTE        0x10            /* (a route's: not on our network) */
#define IPF_DF          2

typedef void (__cdecl *DONE)(void *ctx, vu32 status, vu32 bytes);
typedef vu32 (__cdecl *ANYFN)(void *, ...);

#pragma pack(1)
/** NDIS's buffer */
typedef struct ndisbuf { vu32 sig; struct ndisbuf *next; vu8 *data; vu32 offset, size; } NBUF;
#define NBUF_SIG 0x4655424E
/** what IP received */
typedef struct rcvbuf { struct rcvbuf *next; vu32 owner; vu8 *data; vu32 size; } RBUF;
/** IP's options */
typedef struct { vu8 *options; vu32 hop; vu8 len, ttl, tos, flags; } IPOPT;
/** IP's route cache entry, as far as we look */
typedef struct { vu32 next, rte, dest, src; vu8 valid, type; } RCE;
/** a transport address */
typedef struct { vu32 count; vu16 len, type, port; vu32 ip; vu8 zero[8]; } TADDR;
#define TADDR_SIZE 0x16
/** a TDI request */
typedef struct { vu32 handle; DONE done; void *ctx; vu32 status; } TREQ;
/** who the other side is */
typedef struct { vu32 datalen; void *data; vu32 optlen; void *opt; vu32 addrlen; TADDR *addr; } TINFO;
/** a question's subject */
typedef struct { vu32 entity, instance, class, type, id; } TID;
/** where a client wants data an event told it of */
typedef struct { NBUF *buf; vu32 size; DONE done; void *ctx; vu16 *flags; } ERECV;
/** how a client takes a connection */
typedef struct { DONE done; void *ctx; TINFO *accept, *info; } ECONN;

struct tcphdr { vu16 sport, dport; vu32 seq, ack; vu8 off, flags; vu16 win, sum, urg; };
struct udphdr { vu16 sport, dport, len, sum; };
#pragma pack()

#define FIN 0x01
#define SYN 0x02
#define RST 0x04
#define PSH 0x08
#define ACK 0x10
#define URG 0x20

/** IP's interface */
struct ipinfo {
    vu32 version, hsize;
    vu32 (__cdecl *transmit)(void *prot, void *ctx, NBUF *b, vu32 size, vu32 dest, vu32 src, IPOPT *o, RCE *r);
    ANYFN reg;
    vu32 (__cdecl *openrce)(vu32 dest, vu32 src, RCE **r, vu8 *type, vu16 *mss, IPOPT *o);
    void (__cdecl *closerce)(RCE *r);
    vu8 (__cdecl *addrtype)(vu32 ip);   /* (only AL counts) */
    vu8 (__cdecl *localmtu)(vu32 ip, vu16 *mtu);
    ANYFN pinfo;
    void (__cdecl *checkroute)(vu32 dest, vu32 src);
    void (__cdecl *initopts)(IPOPT *o);
    vu32 (__cdecl *updateopts)(IPOPT *n, IPOPT *old, vu32 dest);
    vu32 (__cdecl *copyopts)(vu8 *raw, vu32 n, IPOPT *o);
    vu32 (__cdecl *freeopts)(IPOPT *o);
    vu32 (__cdecl *qinfo)(TID *id, NBUF *b, vu32 *size, void *ctx);
    vu32 (__cdecl *setinfo)(TID *id, void *b, vu32 size);
    vu32 (__cdecl *getelist)(vu32 *list, vu32 *count);
    vu32 (__cdecl *setmcast)(vu32 group, vu32 ifc, vu32 add);
};
extern struct ipinfo ip;

/** a datagram receive request */
struct dreq { struct dreq *next; vu32 ip; vu16 port; TINFO *info; NBUF *buf; vu32 size, *got; DONE done; void *ctx; };
/** a group an address is in */
struct mcast { struct mcast *next; vu32 group, ifc; };
/** an address object */
struct addr {
    struct addr *next;
    vu32 handle, ip, mif;
    vu16 port, serial;
    vu8 proto, valid, xsum, dhcp, reuse;
    vu8 ttl, mttl;
    IPOPT opt;
    struct { ANYFN proc; void *ctx; } ev[NEV];
    struct dreq *rcvq;
    struct mcast *groups;
    struct conn *listens;
};
/** a connection object */
struct conn {
    struct conn *nextlisten;
    vu32 handle;
    void *ctx;
    struct addr *ao;
    struct tcb *t;
    TREQ req;                           /* a listen's */
    TINFO *listeninfo;
    vu16 listenflags;
};

/** data to send: the client's own buffers until it is acknowledged */
struct sreq { struct sreq *next; NBUF *buf; vu32 size, seq; DONE done; void *ctx; };
/** where received data goes */
struct rreq { struct rreq *next; NBUF *buf; vu32 size, got; DONE done; void *ctx; vu16 *flags; vu32 *len; };
/** received data kept: its bytes behind it */
struct dblk { struct dblk *next; vu32 seq, len, off; vu8 push, fin, urg; };

enum { S_CLOSED, S_LISTEN, S_SYNSENT, S_SYNRCVD, S_ESTAB, S_FIN1, S_FIN2, S_CLOSEWAIT, S_CLOSING, S_LASTACK, S_TIMEWAIT };

/** a connection */
struct tcb {
    struct tcb *next, *nextwork;
    struct conn *c;
    void *cctx;                         /* the client's name for it */
    vu8 state, refs, onlist, closing;   /* (closing: freed with its last reference) */
    vu32 laddr, raddr;
    vu16 lport, rport;
    RCE *rce;
    IPOPT opt;
    /* sending */
    vu32 iss, una, nxt, max, end;       /* end: behind the last byte queued */
    vu32 wnd, wl1, wl2, maxwnd, cwnd, ssthresh, mss, remmss, pathmss;
    struct sreq *sendq, *sendlast;
    vu32 up;                            /* urgent data ends there */
    vu8 upvalid, finq, needack, needout, force, probing, nodelay, keepalive, inlin, bsdurg;
    /* receiving */
    vu32 irs, rcvnxt, adv, defwin, rup;
    vu8 rupvalid, winset, gotfin, delivering, askconn, bhprobes, dying;
    struct rreq *rcvq;
    struct dblk *pend, *pendlast, *reasm, *urgq;
    vu32 pending;                       /* bytes */
    /* time, in ticks of 100 ms */
    vu32 rtt, rttseq, srtt, rttvar, rto, tries, alive, kacount;
    vu32 trexmit, tsws, tpush, tdelack, treq;
    /* what is under way with the client */
    DONE reqdone;                       /* connecting, accepting or disconnecting */
    void *reqctx;
    TINFO *reqinfo;
    vu8 discev, discsaid;               /* the disconnect event: its flags, said */
    vu32 softerr;
};

/* main.c */
extern vu32 set_deadgw, set_pmtu, set_blackhole, set_katime, set_kaint, set_window, set_maxconn, set_synretries,
            set_retries, set_bsdurg;
extern vu32 tcpstats[15], udpstats[5], tick, starttime, elist[64], nelist;
enum { ts_algo, ts_rtomin, ts_rtomax, ts_maxconn, ts_active, ts_passive, ts_fails, ts_resets, ts_estab, ts_in, ts_out,
       ts_retrans, ts_inerr, ts_rst, ts_conns };
enum { us_in, us_noport, us_inerr, us_out, us_addrs };
vu32 lock(void);                        /* interrupts off; how they were */
void unlock(vu32 f);
void *alloc(vu32 n);                    /* zeroed, 0: none */
void mfree(void *p);
vu32 now_ms(void);
void stir(vu32 v);                      /* chance for the key of first_seq() */
vu32 first_seq(vu32 laddr, vu32 raddr, vu32 ports);
void later(DONE done, void *ctx, vu32 status, vu32 bytes);      /* a completion, by work() */
void work(vu32 f);                      /* called locked, with lock()'s f; comes back unlocked */
void run_done(vu32 f);
void workon(struct tcb *t);             /* work() sees to it */
vu32 bufs_put(NBUF *b, vu32 at, const vu8 *s, vu32 n);  /* into a chain, at so many bytes; how many */
vu32 bufs_get(NBUF *b, vu32 at, vu8 *d, vu32 n);
void rbuf_get(RBUF *b, vu32 at, vu8 *d, vu32 n);
/** a packet to send: our copy of all of it */
struct pkt { NBUF b[2]; vu32 room; vu8 data[1]; };
struct pkt *pkt_new(vu32 hdr, vu32 n);  /* headers behind IP's, and data; pkt_hdr, pkt_data */
#define pkt_hdr(p)  ((p)->data + 20)
#define pkt_data(p) ((p)->b[1].data)
void pkt_free(struct pkt *p);
void __cdecl pkt_sent(void *ctx, NBUF *b);
extern void *prot_tcp, *prot_udp;

/* tdi.c */
extern struct addr *addrs;
struct addr *addr_find(vu32 ip, vu16 port, vu32 proto, struct addr *after);
struct conn *conn_find(struct addr *ao, void *ctx);
void taddr(TADDR *a, vu32 ip, vu16 port);
void info_fill(TINFO *i, vu32 ip, vu16 port);
vu32 tdi_init(void);
void addr_deleted(vu32 ip);

/* udp.c */
vu32 __cdecl udp_rcv(void *ctx, vu32 dest, vu32 src, vu32 local, RBUF *b, vu32 size, vu8 bcast, vu8 proto, IPOPT *o);
void __cdecl udp_status(vu8 type, vu32 code, vu32 dest, vu32 src, vu32 from, vu32 param, void *data);
vu32 __cdecl tdi_senddg(TREQ *r, TINFO *to, vu32 n, vu32 *sent, NBUF *b);
vu32 __cdecl tdi_recvdg(TREQ *r, TINFO *from, TINFO *back, vu32 n, vu32 *got, NBUF *b);

/* tcp.c */
extern struct tcb *tcbs[32];
vu32 __cdecl tcp_rcv(void *ctx, vu32 dest, vu32 src, vu32 local, RBUF *b, vu32 size, vu8 bcast, vu8 proto, IPOPT *o);
void __cdecl tcp_status(vu8 type, vu32 code, vu32 dest, vu32 src, vu32 from, vu32 param, void *data);
void tcp_tick(void);
void tcb_work(struct tcb *t, vu32 f);   /* called locked, comes back locked */
void tcb_unref(struct tcb *t);
void tcb_close(struct tcb *t, vu32 status, vu32 ev);
void tcb_abort(struct tcb *t, vu32 status);
struct tcb *tcb_find(vu32 laddr, vu16 lport, vu32 raddr, vu16 rport);
vu32 tcp_connect(struct conn *c, TINFO *to, vu32 ticks, TREQ *r, TINFO *back);
vu32 tcp_disconnect(struct tcb *t, vu32 flags, vu32 ticks, TREQ *r);
vu32 tcp_send(struct tcb *t, vu32 flags, vu32 n, NBUF *b, TREQ *r);
vu32 tcp_receive(struct tcb *t, vu16 *flags, vu32 *n, NBUF *b, TREQ *r);
void tcp_accept(struct tcb *t, struct conn *c, DONE done, void *ctx, TINFO *back);
void window_update(struct tcb *t);

/* vtcpd.asm */
vu32 __cdecl cksum(const void *p, vu32 n, vu32 sum);    /* a one's complement sum going on, 32 bits; p's start even */
vu32 __cdecl cksum_end(vu32 sum);                       /* folded to 16 bits, not inverted */
void __cdecl copy(void *d, const void *s, vu32 n);
void __cdecl zero(void *d, vu32 n);
vu32 swap32(vu32 v);
#pragma aux swap32 = "xchg al, ah" "rol eax, 16" "xchg al, ah" parm [eax] value [eax] modify exact [eax];
vu16 swap16(vu16 v);
#pragma aux swap16 = "xchg al, ah" parm [ax] value [ax] modify exact [ax];
vu32 pseudo(vu32 src, vu32 dst, vu32 proto, vu32 n);    /* the header checksums cover, summed */

vu32 __cdecl td_start(void *t, vu32 ms, void *proc, vu32 arg);
vu32 __cdecl td_schedule(void *e, vu32 arg);
vu32 __cdecl td_register(const char *name, void *table);
vu32 __cdecl ip_getinfo(struct ipinfo *i, vu32 n);
void *__cdecl ip_register(vu32 proto, void *rcv, void *sent, void *status, void *rcvdone);
void *__cdecl ifs_getheap(vu32 n);
void __cdecl ifs_retheap(void *p);
void __cdecl ifs_fillspare(void);
void __cdecl vmm_time(struct vregs *r);
void __cdecl vtd_real_time(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_cur_vm(struct vregs *r);
vu32 __cdecl vmm_sel_flat(vu32 vm, vu32 sel, vu32 flags);
void __cdecl vmm_profile_int(struct vregs *r);
void __cdecl vmm_profile_bool(struct vregs *r);
void __cdecl vtdi_version(struct vregs *r);
void __cdecl vip_version(struct vregs *r);
void __cdecl ifs_version(struct vregs *r);

#define BEFORE(a, b) ((int)((a) - (b)) < 0)     /* sequence numbers */
#define UPTO(a, b)   ((int)((a) - (b)) <= 0)
#endif
