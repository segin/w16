/**
 * @file ws.h
 * @brief What w16's WSOCK.386 and WSTCP.386 share (ARCHITECTURE.md 12.37):
 * a socket's record, whose first 74h bytes are the interface between
 * WSOCK.386 and the drivers for a family of protocols (WSTCP.386 is the only
 * one), and their table of procedures.
 */
#ifndef W16_WSVXD_H
#define W16_WSVXD_H

#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

/* Windows Sockets' errors */
#define EINTR           10004
#define EACCES          10013
#define EFAULT          10014
#define EINVAL          10022
#define EWOULDBLOCK     10035
#define EALREADY        10037
#define ENOTSOCK        10038
#define EDESTADDRREQ    10039
#define EMSGSIZE        10040
#define EPROTOTYPE      10041
#define ENOPROTOOPT     10042
#define EPROTONOSUPPORT 10043
#define ESOCKTNOSUPPORT 10044
#define EOPNOTSUPP      10045
#define EAFNOSUPPORT    10047
#define EADDRINUSE      10048
#define EADDRNOTAVAIL   10049
#define ENETDOWN        10050
#define ENETUNREACH     10051
#define ECONNABORTED    10053
#define ECONNRESET      10054
#define ENOBUFS         10055
#define EISCONN         10056
#define ENOTCONN        10057
#define ESHUTDOWN       10058
#define ETIMEDOUT       10060
#define ECONNREFUSED    10061
#define EHOSTUNREACH    10065

/* events */
#define FD_READ         1
#define FD_WRITE        2
#define FD_OOB          4
#define FD_ACCEPT       8
#define FD_CONNECT      0x10
#define FD_CLOSE        0x20
#define FD_FAILED       0x100           /* a connection that did not come about, for select */

/* a socket's state */
enum { ST_OPEN = 1, ST_BOUND = 2, ST_LISTEN = 3, ST_CONNECTING = 5, ST_CONNECTED = 6, ST_ENDED = 7, ST_DEAD = 10 };
/* its options */
#define OPT_BROADCAST   1
#define OPT_DEBUG       2
#define OPT_DONTROUTE   4
#define OPT_KEEPALIVE   8
#define OPT_OOBINLINE   0x10
#define OPT_REUSE       0x20
#define OPT_NOSEND      0x40            /* shut down */
#define OPT_NORECV      0x80
#define OPT_BLOCKING    0x100

#define SOL_SOCKET      0xFFFF
#define SO_DEBUG        1
#define SO_ACCEPTCONN   2
#define SO_REUSEADDR    4
#define SO_KEEPALIVE    8
#define SO_DONTROUTE    0x10
#define SO_BROADCAST    0x20
#define SO_LINGER       0x80
#define SO_OOBINLINE    0x100
#define SO_DONTLINGER   0xFF7F
#define SO_SNDBUF       0x1001
#define SO_RCVBUF       0x1002
#define SO_SNDTIMEO     0x1005
#define SO_RCVTIMEO     0x1006
#define SO_ERROR        0x1007
#define SO_TYPE         0x1008

#define FIONBIO         0x8004667E
#define FIONREAD        0x4004667F
#define SIOCATMARK      0x40047307

#pragma pack(1)
struct sockaddr { vu16 family, port; vu32 ip; vu8 zero[8]; };
struct note;
struct sock;

/** a protocol driver's procedures, all __cdecl; none waits */
struct provider {
    vu32 (__cdecl *knows)(vu32 af, vu32 type, vu32 proto);
    struct sock *(__cdecl *create)(void);
    vu32 (__cdecl *close)(struct sock *s);
    vu32 (__cdecl *bind)(struct sock *s, struct sockaddr *a, vu32 len);
    vu32 (__cdecl *accept)(struct sock *s, struct sock **made, vu32 handle);
    vu32 (__cdecl *connect)(struct sock *s, struct sockaddr *a, vu32 len);
    vu32 (__cdecl *listen)(struct sock *s, vu32 backlog);
    vu32 (__cdecl *recv)(struct sock *s, vu8 *buf, vu32 len, vu32 flags, struct sockaddr *from, vu32 *fromlen, vu32 *got);
    vu32 (__cdecl *send)(struct sock *s, vu8 *buf, vu32 len, vu32 flags, struct sockaddr *to, vu32 tolen, vu32 *sent);
    vu32 (__cdecl *unused)(void);
    vu32 (__cdecl *getopt)(struct sock *s, vu32 level, vu32 name, vu8 *val, vu32 *len);
    vu32 (__cdecl *setopt)(struct sock *s, vu32 level, vu32 name, vu8 *val, vu32 len);
    vu32 (__cdecl *ioctl)(struct sock *s, vu32 cmd, vu32 *arg);
    vu32 (__cdecl *shutdown)(struct sock *s, vu32 how);
    vu32 (__cdecl *control)(vu32 action, vu8 *in, vu32 *inlen, vu8 *out, vu32 *outlen);
};

/** a socket: made by the protocol driver, which has more behind it */
struct sock {
    struct sock *next, *prev;           /* WSOCK's list */
    struct note *notes; vu32 notes2;    /* WSOCK's: who waits for it */
    vu16 linger, lingertime;
    struct sockaddr *local, *remote;
    struct provider *prov;
    vu32 locallen, remotelen;
    vu32 af, type, proto;
    vu32 sndbuf, rcvbuf;
    vu32 errors;                        /* 1: the other side cut the connection off */
    vu32 options;
    vu32 backlog, pending;
    vu32 state;
    vu32 active;                        /* FD_...: what is so now */
    vu32 disabled;                      /* not told of (again) for now */
    vu32 wnd, msg, events;              /* WSAAsyncSelect's */
    vu32 vm, handle;
    vu32 rcvtimeo, sndtimeo;
};
#pragma pack()

vu32 flags_cli(void);
void flags_back(vu32 f);
#pragma aux flags_cli = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
#pragma aux flags_back = "push eax" "popfd" "cld" parm [eax] modify exact [];
#define lock()          flags_cli()
#define unlock(f)       flags_back(f)

void *__cdecl ifs_getheap(vu32 n);
void __cdecl ifs_retheap(void *p);
void __cdecl ifs_fillspare(void);
void __cdecl ifs_version(struct vregs *r);
#endif
