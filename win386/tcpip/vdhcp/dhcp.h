/**
 * @file dhcp.h
 * @brief w16's VDHCP.386 (VDHCP, device 049Ah): the DHCP client of TCP/IP-32
 * for Windows for Workgroups, w16's own (ARCHITECTURE.md 12.33). What its
 * parts share.
 *
 * vdhcpd.asm  the DDB, entry points, dynamic links
 * main.c      start-up, the clock, DHCP.BIN, messages, the services, the API
 * dhcp.c      the protocol: packets, options, what a card goes through
 *
 * All of it runs in events of the system VM (a tick every half second, a
 * packet that came) or in a caller's VM; only received() may come at
 * interrupt time: it keeps the packet for the next event.
 */
#ifndef W16_DHCP_H
#define W16_DHCP_H

#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#define MAXNIC  16
#define OPTROOM 1500
#define FOREVER 0xFFFFFFFF
#define ALLONES 0xFFFFFFFF

/* results of the API */
#define R_OK        0
#define R_NONE      3
#define R_REFUSED   5
#define R_PARAM     0x57
#define R_SMALL     0x6F
#define R_TIMEOUT   0x79

/* messages */
enum { M_DISCOVER = 1, M_OFFER, M_REQUEST, M_DECLINE, M_ACK, M_NAK, M_RELEASE };

/* options */
#define O_MASK      1
#define O_ROUTER    3
#define O_DNS       6
#define O_NAME      12
#define O_DOMAIN    15
#define O_TTL       23
#define O_MTU       26
#define O_STATIC    33
#define O_VENDOR    43
#define O_WANTED    50
#define O_LEASE     51
#define O_OVERLOAD  52
#define O_TYPE      53
#define O_SERVER    54
#define O_LIST      55
#define O_MAXSIZE   57
#define O_T1        58
#define O_T2        59
#define O_ID        61
#define O_RAPID     80
#define O_CLASSLESS 121
#define O_MSCLASSLESS 249

/** what a card goes through */
enum { N_IDLE, N_WAIT, N_SELECTING, N_REQUESTING, N_REBOOTING, N_BOUND, N_RENEWING };

/** a network card without an address of its own */
struct nic {
    vu16 context;                       /* VIP's name for its address */
    vu32 ifindex, instance;
    vu8 hwtype, hwlen, hw[16];
    vu32 slot, dirty;                   /* its place in DHCP.BIN; to be written */
    vu8 state, tries, up, first, stopped;       /* up: VIP has the address; stopped: released, by the user */
    vu32 wait;                          /* half seconds until something is due */
    vu32 since;                         /* half seconds: this round's begin (secs) */
    vu32 xid;
    vu32 ip, mask, server, wanted;
    vu32 lease, got, t1, t2, ends;      /* seconds; since 1980 */
    vu32 offer, offerfrom;              /* one kept while a better one may come */
    vu32 sock, sockip, open;
    vu32 result, block[2], waiting;     /* who asked waits for the result */
    vu8 *opts;                          /* what the server said: tag, length (16 bits), data */
    vu32 optn;
};
extern struct nic nics[MAXNIC];
extern vu32 nnics;

/** a packet that came */
struct rx { vu32 full, n, from; vu8 d[OPTROOM]; };
#define NRX 4
extern struct rx rxs[NRX];

/* main.c */
extern vu32 halves, booting, set_ttl;
extern char hostname[64];
vu32 lock(void);
void unlock(vu32 f);
void *alloc(vu32 n);
void mfree(void *p);
void copy(void *d, const void *s, vu32 n);
void zero(void *d, vu32 n);
int same(const void *a, const void *b, vu32 n);
vu32 clock(void);                       /* seconds since 1980, local time */
vu32 chance(void);
void tell(const char *text);            /* a message to the user, once Windows can */
void notify(struct nic *n, vu32 old, vu32 now, vu32 mask);
int set_address(struct nic *n, vu32 ip, vu32 mask);     /* VIP's, routes and all */
void set_routes(struct nic *n);
int sock_open(struct nic *n, vu32 ip);
void sock_close(struct nic *n);
int sock_send(struct nic *n, vu32 to, const vu8 *d, vu32 len);

/* dhcp.c */
void begin(struct nic *n);              /* get an address, or renew it */
void release(struct nic *n);
void tick(struct nic *n, vu32 h);       /* h half seconds went by */
void packet(struct rx *r);
const vu8 *opt_find(struct nic *n, vu32 tag, vu32 *len);
int opt_set(struct nic *n, vu32 tag, const vu8 *d, vu32 len);

vu16 swap16(vu16 v);
#pragma aux swap16 = "xchg al, ah" parm [ax] value [ax] modify exact [ax];
vu32 swap32(vu32 v);
#pragma aux swap32 = "xchg al, ah" "rol eax, 16" "xchg al, ah" parm [eax] value [eax] modify exact [eax];
#endif
