/**
 * @file ip.h
 * @brief w16's VIP.386 (VIP, device 0489h): the Internet Protocol of
 * TCP/IP-32 for Windows for Workgroups, w16's own (ARCHITECTURE.md 12.33).
 * What its parts share.
 *
 * vipd.asm    the DDB, entry points, dynamic links, checksum
 * main.c      start-up, settings, memory, addresses, the services
 * link.c      network cards by way of NDIS 3.0, ARP, the loopback
 * ip.c        packets out and in, fragments, routes
 * icmp.c      ICMP, echoes for PING, groups (IGMP)
 * query.c     what programs ask and set: the MIB's tables
 *
 * Addresses, ports and what is in packets are in the network's byte order.
 * An MTU here is what fits behind the IP header, as the transports are told.
 * Every packet sent is a copy: a transport's buffers are its own again when
 * ip_transmit() is back. Tables change with interrupts off; nothing is
 * called out to so.
 */
#ifndef W16_IP_H
#define W16_IP_H

#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#define MAXIF   17                      /* the loopback and 16 cards */
#define MAXADDR 17
#define MAXGW   8
#define NHASH   32

/* results */
#define OK              0
#define S_SMALL         0x2AF9
#define S_NET           0x2AFA
#define S_HOST          0x2AFB
#define S_PROT          0x2AFC
#define S_PORT          0x2AFD
#define S_NOMEM         0x2AFE
#define S_BADOPT        0x2AFF
#define S_HW            0x2B00
#define S_TOOBIG        0x2B01
#define S_TIMEOUT       0x2B02
#define S_BADREQ        0x2B03
#define S_BADROUTE      0x2B04
#define S_TTL           0x2B05
#define S_REASM         0x2B06
#define S_PARAM         0x2B07
#define S_QUENCH        0x2B08
#define S_DELETED       0x2B0B
#define S_SPECMTU       0x2B0C
#define S_MTU           0x2B0D
#define S_FAILED        0x2B2A
#define S_PENDING       0x2BF7
/* TDI's, for query.c */
#define T_OVERFLOW      0x09
#define T_PARAM         0x1A
#define T_SMALL         0x21
#define T_REQUEST       0xFE

/* kinds of addresses */
#define A_LOCAL         0
#define A_BCAST         1
#define A_SNBCAST       3
#define A_MCAST         5
#define A_REMOTE        6
#define A_REMBCAST      7
#define A_REMMCAST      9
#define A_INVALID       0xFF
#define A_OFFNET        0x10            /* (a route's: by way of a gateway) */

#define ALLONES         0xFFFFFFFF
#define LOCALHOST       0x0100007F
#define ALLHOSTS        0x010000E0

#pragma pack(1)
typedef struct ndisbuf { vu32 sig; struct ndisbuf *next; vu8 *data; vu32 offset, size; } NBUF;
#define NBUF_SIG 0x4655424E
typedef struct rcvbuf { struct rcvbuf *next; vu32 owner; vu8 *data; vu32 size; } RBUF;
typedef struct { vu8 *options; vu32 hop; vu8 len, ttl, tos, flags; } IPOPT;
#define F_DF 2
typedef struct { vu32 entity, instance, class, type, id; } TID;

struct iphdr { vu8 verlen, tos; vu16 len, id, frag; vu8 ttl, proto; vu16 sum; vu32 src, dst; };
struct arphdr { vu16 htype, ptype; vu8 hlen, plen; vu16 op; vu8 sha[6]; vu32 spa; vu8 tha[6]; vu32 tpa; };
struct icmphdr { vu8 type, code; vu16 sum; vu16 id, seq; };
#pragma pack()

/** a protocol above */
struct prot {
    void (__cdecl *sent)(void *ctx, NBUF *b);
    vu32 (__cdecl *rcv)(void *ctx, vu32 dest, vu32 src, vu32 local, RBUF *b, vu32 size, vu32 bcast, vu32 proto, IPOPT *o);
    void (__cdecl *status)(vu32 type, vu32 code, vu32 dest, vu32 src, vu32 from, vu32 param, void *data);
    void (__cdecl *rcvdone)(void);
    vu8 proto, used;
};
extern struct prot prots[4];
extern vu32 nprots;

/** a group we are in */
struct group { struct group *next; vu32 ip, refs, timer; };

/** an address, on a card (addr[0]: 127.0.0.1) */
struct addr {
    struct link *link;
    vu32 ip, mask, mtu;
    vu16 context;
    vu8 valid, zerobcast, claiming;     /* (claiming: seconds in which a conflict makes us give way) */
    vu8 ngw;
    vu32 gw[MAXGW];
    struct group *groups;
};
extern struct addr addrs[MAXADDR];
extern vu32 naddrs;
extern struct addr *dhcp_addr;          /* the one DHCP sends for */

/** what is known of a neighbour */
struct arp {
    struct arp *next;
    vu32 ip, used, made;                /* seconds */
    vu8 mac[6], state;                  /* 0 asked for, 1 known, 2 for ever */
    struct pkt *held;                   /* one packet waits for it */
};
/** the MIB's interface table, its counters */
struct ifstats { vu32 inoctets, inucast, innucast, indiscards, inerrors, inunknown, outoctets, outucast, outnucast, outdiscards, outerrors; };
/** a network card, or the loopback (links[0]) */
struct link {
    vu32 bind;                          /* NDIS's handle, 0: the loopback */
    vu32 mtu, speed, filter, admin, oper;
    vu8 mac[6], snap;
    char name[64], *descr;
    vu32 descrlen;
    struct arp *arps[NHASH];
    struct ifstats st;
    vu32 block[2];                      /* VTDI's, while NDIS works on something */
};
extern struct link links[MAXIF];
extern vu32 nlinks;

/** a packet sent, or fetched: NDIS's descriptor, its buffer, room */
struct pkt {
    struct pkt *next;
    vu8 *ndis;                          /* NDIS_PACKET */
    NBUF b;
    struct link *link;
    vu32 n;                             /* of IP or ARP, behind the room for the card's header */
    vu32 nexthop;
    vu8 tx, bcast;
    vu8 data[1536];
};
#define HEADROOM 24
#define PAYLOAD(p) ((p)->data + HEADROOM)

/** a route */
struct route {
    struct route *next;
    vu32 dest, mask, gw, metric, proto, made, mtu, seen;        /* gw 0: at hand */
    struct addr *a;
    vu8 dead;                           /* a gateway that does not answer */
};
extern struct route *routes[NHASH];

/** a way chosen, held by a transport */
typedef struct rce { struct rce *next; struct route *r; vu32 dest, src; vu8 valid, type; vu16 uses; vu32 busy; vu32 room[2]; } RCE;

/* main.c */
extern vu32 set_deadgw, set_pmtu, set_igmp, set_ttl, set_tos, set_snap, secs;
enum { ip_fwd, ip_ttl, ip_in, ip_hdrerr, ip_addrerr, ip_fwded, ip_unknown, ip_indisc, ip_deliv, ip_outreq, ip_rtdisc,
       ip_outdisc, ip_noroute, ip_rtmo, ip_rreq, ip_rok, ip_rfail, ip_fok, ip_ffail, ip_fnew, ip_nif, ip_naddr, ip_nroute };
extern vu32 ipstats[23], icmpin[13], icmpout[13];
vu32 lock(void);
void unlock(vu32 f);
void *alloc(vu32 n);
void mfree(void *p);
vu32 now_ms(void);
struct pkt *pkt_new(void);
void pkt_free(struct pkt *p);
struct addr *addr_of(vu32 ip);          /* ours, or 0 */
vu8 __cdecl addr_type(vu32 ip);
void say(const char *a, vu32 ip, const vu8 *mac, const char *b);

/* link.c */
int link_open(struct link *l, const char *binding);
int link_start(struct link *l);
void link_stop(struct link *l);
int ndis_start(void);
void arp_out(struct pkt *p);            /* a packet for p->nexthop on p->link */
void raw_out(struct pkt *p, const vu8 *mac, vu32 type);
void arp_claim(struct addr *a);         /* say that this address is ours */
void arp_flush(struct link *l);
struct arp *arp_find(struct link *l, vu32 ip);
void arp_second(void);
void loop_out(struct pkt *p);
void link_groups(struct link *l);       /* the card's multicast list anew */

/* ip.c */
vu32 __cdecl ip_transmit(struct prot *pr, void *ctx, NBUF *b, vu32 size, vu32 dest, vu32 src, IPOPT *o, RCE *r);
vu32 __cdecl ip_openrce(vu32 dest, vu32 src, RCE **r, vu8 *type, vu16 *mss, IPOPT *o);
void __cdecl ip_closerce(RCE *r);
vu32 __cdecl ip_getpinfo(vu32 dest, vu32 src, vu32 *mtu, vu32 *speed);
void __cdecl ip_checkroute(vu32 dest, vu32 src);
void ip_input(struct link *l, vu8 *d, vu32 n, int bcast);
vu32 ip_send(vu32 proto, const void *data, vu32 n, vu32 dest, vu32 src, IPOPT *o);
struct route *route_add(vu32 dest, vu32 mask, vu32 gw, struct addr *a, vu32 metric, vu32 proto);
int route_del(vu32 dest, vu32 mask, vu32 gw, struct addr *a);
int route_own(vu32 dest, vu32 mask, vu32 gw);
void routes_of(struct addr *a, int add);
struct route *route_find(vu32 dest, struct addr *a);
void rce_stale(void);
void ip_second(void);
void tell(vu32 type, vu32 code, vu32 dest, vu32 src, vu32 from, vu32 param, void *data, vu32 proto);

/* icmp.c */
void icmp_input(struct addr *a, vu32 dest, vu32 src, vu8 *d, vu32 n, int bcast, vu8 ttl, vu8 tos, vu8 *opt, vu32 optlen);
void icmp_error(vu8 *packet, vu32 n, vu32 type, vu32 code, vu32 param, vu32 from);
void igmp_input(struct addr *a, vu32 src, vu8 *d, vu32 n);
void icmp_tick(void);                   /* every 500 ms */
vu32 __cdecl set_mcast(vu32 group, vu32 ifaddr, vu32 add);
int in_group(struct link *l, vu32 ip);
void leave_all(struct addr *a);
/** an echo asked for */
struct echo {
    struct echo *next;
    vu32 sem, status, done;             /* the VMM's semaphore it is waited for with */
    vu32 due, sent, from, rtt, n, ttl, tos, optlen;
    vu16 seq;
    vu8 *data, opt[40];                 /* the answer's */
    vu32 told;                          /* an ICMP error came: from tells who sent it */
};
vu32 echo(struct echo *e, vu32 dest, vu32 ms, const vu8 *data, vu32 n, IPOPT *o);  /* waits; the status */

/* query.c */
vu32 __cdecl ip_query(TID *id, NBUF *b, vu32 *size, void *ctx);
vu32 __cdecl ip_set(TID *id, void *buf, vu32 size);
vu32 __cdecl ip_getelist(vu32 *list, vu32 *count);

/* vipd.asm */
vu32 __cdecl cksum(const void *p, vu32 n, vu32 sum);
vu32 __cdecl cksum_end(vu32 sum);
void __cdecl copy(void *d, const void *s, vu32 n);
void __cdecl zero(void *d, vu32 n);
int same(const void *a, const void *b, vu32 n);
vu32 swap32(vu32 v);
#pragma aux swap32 = "xchg al, ah" "rol eax, 16" "xchg al, ah" parm [eax] value [eax] modify exact [eax];
vu16 swap16(vu16 v);
#pragma aux swap16 = "xchg al, ah" parm [ax] value [ax] modify exact [ax];
#define sum16(p, n) ((vu16)~cksum_end(cksum((p), (n), 0)))
static vu32 bucket(vu32 a);
#pragma aux bucket = "mov edx, eax" "shr edx, 16" "add al, ah" "add al, dl" "add al, dh" "and eax, 1Fh" \
    parm [eax] value [eax] modify exact [eax edx];

vu32 __cdecl td_start(void *t, vu32 ms, void *proc, vu32 arg);
vu32 __cdecl td_schedule(void *e, vu32 arg);
vu32 __cdecl td_block(void *b);
vu32 __cdecl td_signal(void *b, vu32 result);
void *__cdecl ifs_getheap(vu32 n);
void __cdecl ifs_retheap(void *p);
void __cdecl ifs_fillspare(void);
void __cdecl vmm_time(struct vregs *r);
void __cdecl vmm_create_sem(struct vregs *r);
void __cdecl vmm_destroy_sem(struct vregs *r);
void __cdecl vmm_wait_sem(struct vregs *r);
void __cdecl vmm_signal_sem(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_cur_vm(struct vregs *r);
void __cdecl vmm_sys_vm(struct vregs *r);
vu32 __cdecl vmm_sel_flat(vu32 vm, vu32 sel, vu32 flags);
void __cdecl vmm_profile_string(struct vregs *r);
void __cdecl vtdi_version(struct vregs *r);
void __cdecl ifs_version(struct vregs *r);
void __cdecl shell_message(struct vregs *r);
void __cdecl nd_alloc_pool(vu32 *st, vu32 *pool, vu32 n, vu32 room);
void __cdecl nd_alloc_packet(vu32 *st, vu8 **p, vu32 pool);
void __cdecl nd_reinit(vu8 *p);
void __cdecl nd_chain(vu8 *p, NBUF *b);
void __cdecl nd_register(vu32 *st, vu32 *h, void *chars, vu32 n);
void __cdecl nd_open(vu32 *st, vu32 *err, vu32 *bind, vu32 *medium, vu32 *media, vu32 n, vu32 prot, void *ctx, void *name, vu32 opt, void *addr);
void __cdecl nd_close(vu32 *st, vu32 bind);
void __cdecl nd_send(vu32 *st, vu32 bind, vu8 *p);
void __cdecl nd_transfer(vu32 *st, vu32 bind, void *mac, vu32 at, vu32 n, vu8 *p, vu32 *got);
void __cdecl nd_request(vu32 *st, vu32 bind, void *req);
#define ND_PENDING 0x103
#endif
