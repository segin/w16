/**
 * @file wsock32.c
 * @brief w16's WSOCK32.DLL for its own Win32s (ARCHITECTURE.md 12.23a):
 *        Windows Sockets 1.1 for Win32 programs over the 16-bit WINSOCK.DLL
 *        the system has (a TCP/IP vendor's), as Win32s's does.
 *
 * What it makes of each call is what Win32s's WSOCK32 makes of it (W32WS,
 * tests/win32s/w32ws.c, with w16's fake WINSOCK.DLL, tests/win32s/
 * wsfake.c, logging each call as it arrives in 16 bits):
 *  - WINSOCK.DLL is loaded when WSOCK32 is (16-bit KERNEL says "Cannot
 *    find WINSOCK.DLL" without one; WSOCK32 loads all the same and every
 *    call then answers 0);
 *  - sockets are the 16-bit ones (INVALID_SOCKET and SOCKET_ERROR widened);
 *    addresses and buffers go through as they are (16:16 pointers over the
 *    program's); lengths in and out are 16-bit ints;
 *  - setsockopt of 4 bytes passes a 16-bit int (2 bytes); getsockopt and
 *    ioctlsocket pass copies and give nothing back (3.1's: a program's
 *    FIONREAD reads 0);
 *  - select's sets are converted both ways; the byte order functions and
 *    inet_addr go to WINSOCK too;
 *  - the database functions' structures are copied into WSOCK32's own
 *    (one each, as a thread's in Windows Sockets);
 *  - the asynchronous requests go to WINSOCK with WSOCK32's own window and
 *    message (1001h) and a buffer of its own; the answer converted into the
 *    program's buffer, the program's message posted;
 *  - WSASetBlockingHook gives WINSOCK a 16-bit procedure that calls the
 *    program's (set twice, as 3.1's does).
 * The functions Windows NT's WSOCK32 adds (1000, 1100-1120, 1130, 1140)
 * answer -1 with last error 120, as 3.1's; so does WEP (500), without
 * arguments. Ordinal 24 is WIN32SYSDLL, accept again (W32WS). A process's
 * own (the database answers, the requests under way and their window,
 * the blocking hook) is in a TLS slot (PROC): a Win32s DLL's data is
 * every process's.
 * UNVERIFIED (3.1's WSOCK32 never delivers an asynchronous answer, over
 * w16's fake WINSOCK or Microsoft's TCP/IP-32 on WfW 3.11, whose WINSOCK
 * itself answers at once: ARCHITECTURE.md): the converted buffer's layout,
 * w16's own.
 */
#include "thunk32.h"

#define W32API __stdcall
#define SOCKET_ERROR32 0xFFFFFFFFu
#define WM_ASYNC 0x1001u

u32 __stdcall SetLastError(u32);
u32 __stdcall PostMessageA(u32, u32, u32, u32);
u32 __stdcall CreateWindowExA(u32, const char *, const char *, u32, s32, s32, s32, s32, u32, u32, u32, void *);
u32 __stdcall RegisterClassA(const void *);
u32 __stdcall DefWindowProcA(u32, u32, u32, u32);
u32 __stdcall DestroyWindow(u32);
u32 __stdcall TlsAlloc(void);
void *__stdcall TlsGetValue(u32);
u32 __stdcall TlsSetValue(u32, void *);
u32 __stdcall TlsFree(u32);
void *__stdcall LocalAlloc(u32, u32);
void *__stdcall LocalFree(void *);

static u32 tls = 0xFFFFFFFFu;           /**< the slot of every process's own (PROC) */
static u32 attached;                    /**< processes attached */
static void proc_done(void);

static u32 inst;

/* ---- WINSOCK's procedures, by ordinal ---- */

static int missing;                     /**< WINSOCK.DLL could not be loaded: asked once */

static u32 ws16(u32 ord)
{
    static u32 cache[160];
    if (ord >= 160 || missing)
        return 0;
    if (!cache[ord]) {
        cache[ord] = t32_proc("WINSOCK", (const char *)ord);
        /* (the first, at the DLL's load: without WINSOCK.DLL, 16-bit
           KERNEL's box once, as 3.1's, then every call answers 0) */
        if (!cache[ord] && ord == 115)
            missing = 1;
    }
    return cache[ord];
}

static u32 call(u32 ord, T16ARGS *a)
{
    return t32_call(ws16(ord), a);
}

/** A 16-bit int result widened. */
static u32 i16(u32 r)
{
    return (u32)(s32)(s16)r;
}

/** A 16-bit SOCKET widened (INVALID_SOCKET ~0). */
static u32 sock32(u32 r)
{
    r &= 0xFFFFu;
    return r == 0xFFFFu ? 0xFFFFFFFFu : r;
}

/* ---- the entry ---- */

static u32 __stdcall wnd(u32 h, u32 m, u32 w, u32 l);

u32 __stdcall wsock32_entry(u32 hi, u32 reason, u32 res)
{
    (void)res;
    if (reason == 1) {
        inst = hi;
        /* (a TLS slot for every process's own, made with the first) */
        if (!attached++)
            tls = TlsAlloc();
        TlsSetValue(tls, 0);
        /* (WINSOCK.DLL loaded now: 16-bit KERNEL's box without one) */
        ws16(115);
    } else if (reason == 0) {
        /* a process going: its own freed; the slot with the last */
        proc_done();
        if (attached && !--attached) {
            TlsFree(tls);
            tls = 0xFFFFFFFFu;
        }
    }
    return 1;
}

/* ---- the sockets ---- */

u32 W32API accept(u32 s, void *addr, s32 *len)
{
    T16ARGS a;
    s16 l16 = len ? (s16)*len : 0;
    u32 pa = addr ? t32_ptr(addr, len && *len > 0 ? (u32)*len : 16) : 0, pl = len ? t32_ptr(&l16, 2) : 0, r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, pa);
    t32_d(&a, pl);
    r = sock32(call(1, &a));
    t32_free(pa);
    t32_free(pl);
    if (len)
        *len = l16;
    return r;
}

/** bind and connect: a socket, an address, its length. */
static u32 sock_addr(u32 ord, u32 s, const void *addr, s32 len)
{
    T16ARGS a;
    u32 pa = addr ? t32_ptr(addr, len > 0 ? (u32)len : 16) : 0, r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, pa);
    t32_w(&a, len);
    r = i16(call(ord, &a));
    t32_free(pa);
    return r;
}

u32 W32API bind(u32 s, const void *addr, s32 len) { return sock_addr(2, s, addr, len); }
u32 W32API connect(u32 s, const void *addr, s32 len) { return sock_addr(4, s, addr, len); }

static u32 sock_only(u32 ord, u32 s)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, s);
    return i16(call(ord, &a));
}

u32 W32API closesocket(u32 s) { return sock_only(3, s); }

/** getpeername and getsockname: the address out, its length in and out. */
static u32 sock_name(u32 ord, u32 s, void *addr, s32 *len)
{
    T16ARGS a;
    s16 l16 = len ? (s16)*len : 0;
    u32 pa = addr ? t32_ptr(addr, len && *len > 0 ? (u32)*len : 16) : 0, pl = len ? t32_ptr(&l16, 2) : 0, r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, pa);
    t32_d(&a, pl);
    r = i16(call(ord, &a));
    t32_free(pa);
    t32_free(pl);
    if (len)
        *len = l16;
    return r;
}

u32 W32API getpeername(u32 s, void *addr, s32 *len) { return sock_name(5, s, addr, len); }
u32 W32API getsockname(u32 s, void *addr, s32 *len) { return sock_name(6, s, addr, len); }

/** getsockopt: copies in, nothing back (3.1's: W32WS reads 0 and its
    length as it gave it) */
u32 W32API getsockopt(u32 s, u32 level, u32 name, char *val, s32 *len)
{
    T16ARGS a;
    s16 l16 = len ? (s16)*len : 0;
    u32 n = len && *len > 0 ? (u32)*len : 0, pv = 0, pl, r;
    char *copy = n ? (char *)t32_alloc(n) : 0;
    if (copy && val)
        t32_copy(copy, val, n);
    pv = copy ? t32_ptr(copy, n) : 0;
    pl = len ? t32_ptr(&l16, 2) : 0;
    a.n = 0;
    t32_w(&a, s);
    t32_w(&a, level);
    t32_w(&a, name);
    t32_d(&a, pv);
    t32_d(&a, pl);
    r = i16(call(7, &a));
    t32_free(pv);
    t32_free(pl);
    t32_mfree(copy);
    return r;
}

u32 W32API htonl(u32 v)
{
    T16ARGS a;
    a.n = 0;
    t32_d(&a, v);
    return call(8, &a);
}

u32 W32API htons(u32 v)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, v);
    return call(9, &a) & 0xFFFFu;
}

u32 W32API inet_addr(const char *s)
{
    T16ARGS a;
    u32 p = t32_str(s), r;
    a.n = 0;
    t32_d(&a, p);
    r = call(10, &a);
    t32_unstr(p, s);
    return r;
}

/** inet_ntoa: WINSOCK's own buffer, as 3.1's passes it back */
char *W32API inet_ntoa(u32 in)
{
    T16ARGS a;
    u32 r;
    a.n = 0;
    t32_d(&a, in);
    r = call(11, &a);
    return r ? (char *)t32_flat(r) : 0;
}

/** ioctlsocket: a copy of the argument in, nothing back (3.1's) */
u32 W32API ioctlsocket(u32 s, s32 cmd, u32 *arg)
{
    T16ARGS a;
    u32 copy = arg ? *arg : 0, p = arg ? t32_ptr(&copy, 4) : 0, r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, cmd);
    t32_d(&a, p);
    r = i16(call(12, &a));
    t32_free(p);
    return r;
}

u32 W32API listen(u32 s, s32 n)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, s);
    t32_w(&a, n);
    return i16(call(13, &a));
}

u32 W32API ntohl(u32 v)
{
    T16ARGS a;
    a.n = 0;
    t32_d(&a, v);
    return call(14, &a);
}

u32 W32API ntohs(u32 v)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, v);
    return call(15, &a) & 0xFFFFu;
}

/** recv and send: a buffer as it is */
static u32 sock_buf(u32 ord, u32 s, const char *buf, s32 len, s32 flags)
{
    T16ARGS a;
    u32 pb = buf && len > 0 ? t32_ptr(buf, (u32)len) : 0, r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, pb);
    t32_w(&a, len);
    t32_w(&a, flags);
    r = i16(call(ord, &a));
    t32_free(pb);
    return r;
}

u32 W32API recv(u32 s, char *buf, s32 len, s32 flags) { return sock_buf(16, s, buf, len, flags); }
u32 W32API send(u32 s, const char *buf, s32 len, s32 flags) { return sock_buf(19, s, buf, len, flags); }

u32 W32API recvfrom(u32 s, char *buf, s32 len, s32 flags, void *from, s32 *flen)
{
    T16ARGS a;
    s16 l16 = flen ? (s16)*flen : 0;
    u32 pb = buf && len > 0 ? t32_ptr(buf, (u32)len) : 0;
    u32 pf = from ? t32_ptr(from, flen && *flen > 0 ? (u32)*flen : 16) : 0, pl = flen ? t32_ptr(&l16, 2) : 0, r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, pb);
    t32_w(&a, len);
    t32_w(&a, flags);
    t32_d(&a, pf);
    t32_d(&a, pl);
    r = i16(call(17, &a));
    t32_free(pb);
    t32_free(pf);
    t32_free(pl);
    if (flen)
        *flen = l16;
    return r;
}

/* fd_set: Win32's u_int count and u_int sockets, 16 bits' u_short ones */
#pragma pack(push, 1)
typedef struct {
    u16 count;
    u16 s[64];
} FDSET16;
#pragma pack(pop)
typedef struct {
    u32 count;
    u32 s[64];
} FDSET32;

static u32 fd_in(FDSET16 *d, const FDSET32 *s)
{
    u32 i;
    if (!s)
        return 0;
    d->count = (u16)(s->count > 64 ? 64 : s->count);
    for (i = 0; i < d->count; i++)
        d->s[i] = (u16)s->s[i];
    return t32_ptr(d, sizeof *d);
}

static void fd_out(FDSET32 *d, const FDSET16 *s)
{
    u32 i;
    if (!d)
        return;
    d->count = s->count;
    for (i = 0; i < s->count && i < 64; i++)
        d->s[i] = s->s[i];
}

u32 W32API select(s32 n, FDSET32 *r, FDSET32 *w, FDSET32 *e, const void *tv)
{
    T16ARGS a;
    FDSET16 r16, w16, e16;
    u32 pr = fd_in(&r16, r), pw = fd_in(&w16, w), pe = fd_in(&e16, e), pt = tv ? t32_ptr(tv, 8) : 0, res;
    a.n = 0;
    t32_w(&a, n);
    t32_d(&a, pr);
    t32_d(&a, pw);
    t32_d(&a, pe);
    t32_d(&a, pt);
    res = i16(call(18, &a));
    fd_out(r, &r16);
    fd_out(w, &w16);
    fd_out(e, &e16);
    t32_free(pr);
    t32_free(pw);
    t32_free(pe);
    t32_free(pt);
    return res;
}

u32 W32API sendto(u32 s, const char *buf, s32 len, s32 flags, const void *to, s32 tolen)
{
    T16ARGS a;
    u32 pb = buf && len > 0 ? t32_ptr(buf, (u32)len) : 0, pt = to ? t32_ptr(to, tolen > 0 ? (u32)tolen : 16) : 0, r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, pb);
    t32_w(&a, len);
    t32_w(&a, flags);
    t32_d(&a, pt);
    t32_w(&a, tolen);
    r = i16(call(20, &a));
    t32_free(pb);
    t32_free(pt);
    return r;
}

/** setsockopt: a 4-byte value as a 16-bit int (W32WS: length 2) */
u32 W32API setsockopt(u32 s, u32 level, u32 name, const char *val, s32 len)
{
    T16ARGS a;
    s16 v16;
    u32 pv, r;
    if (val && len == 4) {
        v16 = (s16)*(const s32 *)val;
        pv = t32_ptr(&v16, 2);
        len = 2;
    } else
        pv = val && len > 0 ? t32_ptr(val, (u32)len) : 0;
    a.n = 0;
    t32_w(&a, s);
    t32_w(&a, level);
    t32_w(&a, name);
    t32_d(&a, pv);
    t32_w(&a, len);
    r = i16(call(21, &a));
    t32_free(pv);
    return r;
}

u32 W32API shutdown(u32 s, s32 how)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, s);
    t32_w(&a, how);
    return i16(call(22, &a));
}

u32 W32API socket(s32 af, s32 type, s32 proto)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, af);
    t32_w(&a, type);
    t32_w(&a, proto);
    return sock32(call(23, &a));
}

/* ---- the database: 16-bit structures copied into WSOCK32's own ---- */

#pragma pack(push, 1)
typedef struct {
    u32 name, aliases;
    s16 type, len;
    u32 addrs;
} HOSTENT16;
typedef struct {
    u32 name, aliases;
    s16 port;
    u32 proto;
} SERVENT16;
typedef struct {
    u32 name, aliases;
    s16 proto;
} PROTOENT16;
#pragma pack(pop)
typedef struct {
    char *h_name;
    char **h_aliases;
    s16 h_addrtype, h_length;
    char **h_addr_list;
} HOSTENT32;
typedef struct {
    char *s_name;
    char **s_aliases;
    s16 s_port;
    char *s_proto;
} SERVENT32;
typedef struct {
    char *p_name;
    char **p_aliases;
    s16 p_proto;
} PROTOENT32;

/** Room in a buffer: strings and arrays copied into it. */
typedef struct {
    char *p;
    u32 left;
} ARENA;

static void *take(ARENA *a, u32 n)
{
    void *r;
    n = (n + 3) & ~3u;
    if (n > a->left)
        return 0;
    r = a->p;
    a->p += n;
    a->left -= n;
    return r;
}

static char *copy_str(ARENA *a, u32 p16)
{
    const char *s = (const char *)t32_flat(p16);
    char *d;
    u32 n;
    if (!s)
        return 0;
    n = t32_slen(s) + 1;
    d = (char *)take(a, n);
    if (d)
        t32_copy(d, s, n);
    return d;
}

/** A 16-bit array of far pointers (to strings, or to len bytes each) as a
    Win32 one. */
static char **copy_list(ARENA *a, u32 p16, u32 len)
{
    const u32 *v = (const u32 *)t32_flat(p16);
    char **d;
    u32 n = 0, i;
    if (!v)
        return 0;
    while (v[n] && n < 35)
        n++;
    d = (char **)take(a, (n + 1) * 4);
    if (!d)
        return 0;
    for (i = 0; i < n; i++) {
        if (len) {
            d[i] = (char *)take(a, len);
            if (d[i])
                t32_copy(d[i], (const void *)t32_flat(v[i]), len);
        } else
            d[i] = copy_str(a, v[i]);
    }
    d[n] = 0;
    return d;
}

static HOSTENT32 *host32(u32 p16, HOSTENT32 *h, ARENA *a)
{
    const HOSTENT16 *s = (const HOSTENT16 *)t32_flat(p16);
    if (!s)
        return 0;
    h->h_name = copy_str(a, s->name);
    h->h_aliases = copy_list(a, s->aliases, 0);
    h->h_addrtype = s->type;
    h->h_length = s->len;
    h->h_addr_list = copy_list(a, s->addrs, (u32)(u16)s->len);
    return h;
}

static SERVENT32 *serv32(u32 p16, SERVENT32 *v, ARENA *a)
{
    const SERVENT16 *s = (const SERVENT16 *)t32_flat(p16);
    if (!s)
        return 0;
    v->s_name = copy_str(a, s->name);
    v->s_aliases = copy_list(a, s->aliases, 0);
    v->s_port = s->port;
    v->s_proto = copy_str(a, s->proto);
    return v;
}

static PROTOENT32 *proto32(u32 p16, PROTOENT32 *v, ARENA *a)
{
    const PROTOENT16 *s = (const PROTOENT16 *)t32_flat(p16);
    if (!s)
        return 0;
    v->p_name = copy_str(a, s->name);
    v->p_aliases = copy_list(a, s->aliases, 0);
    v->p_proto = s->proto;
    return v;
}

/** A request under way: the program's window, message, buffer; ours. */
typedef struct {
    u32 task;                           /**< WINSOCK's handle */
    u32 hwnd, msg, kind;
    char *buf;
    u32 len;
    char *b16;                          /**< WINSOCK's buffer */
    u32 p16;
} ASYNC;

/**
 * A process's own (3.1's in a TLS slot, per process: the database
 * functions' answers, the requests under way and their window, the
 * blocking hook). A Win32s DLL's data is every process's, so these are
 * not static.
 */
typedef struct {
    HOSTENT32 he;
    SERVENT32 se;
    PROTOENT32 pe;
    char hbuf[1024], sbuf[512], pbuf[512];
    ASYNC req[16];
    u32 hidden;                         /**< the window WINSOCK answers requests to */
    u32 hook32;                         /**< the program's blocking hook */
} PROC;

/** The calling process's (made at its first need). */
static PROC *me(void)
{
    static PROC spare;                  /* (when there is no memory for one) */
    PROC *p = (PROC *)TlsGetValue(tls);
    if (!p) {
        p = (PROC *)LocalAlloc(0x40, sizeof *p);        /* (LPTR) */
        if (!p)
            return &spare;
        TlsSetValue(tls, p);
    }
    return p;
}

/** The calling process's own gone: its requests under way dropped, their
    window destroyed (3.1's frees its translation nodes at detach). */
static void proc_done(void)
{
    PROC *p = (PROC *)TlsGetValue(tls);
    u32 i;
    if (!p)
        return;
    for (i = 0; i < 16; i++)
        if (p->req[i].task) {
            t32_free(p->req[i].p16);
            t32_mfree(p->req[i].b16);
        }
    if (p->hidden)
        DestroyWindow(p->hidden);
    LocalFree(p);
    TlsSetValue(tls, 0);
}

static HOSTENT32 *host_ret(u32 p16)
{
    ARENA a;
    PROC *m = me();
    a.p = m->hbuf;
    a.left = sizeof m->hbuf;
    return host32(p16, &m->he, &a);
}

HOSTENT32 *W32API gethostbyaddr(const char *addr, s32 len, s32 type)
{
    T16ARGS a;
    u32 p = addr ? t32_ptr(addr, len > 0 ? (u32)len : 4) : 0, r;
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, len);
    t32_w(&a, type);
    r = call(51, &a);
    t32_free(p);
    return host_ret(r);
}

HOSTENT32 *W32API gethostbyname(const char *name)
{
    T16ARGS a;
    u32 p = t32_str(name), r;
    a.n = 0;
    t32_d(&a, p);
    r = call(52, &a);
    t32_unstr(p, name);
    return host_ret(r);
}

static PROTOENT32 *proto_ret(u32 p16)
{
    ARENA a;
    PROC *m = me();
    a.p = m->pbuf;
    a.left = sizeof m->pbuf;
    return proto32(p16, &m->pe, &a);
}

PROTOENT32 *W32API getprotobyname(const char *name)
{
    T16ARGS a;
    u32 p = t32_str(name), r;
    a.n = 0;
    t32_d(&a, p);
    r = call(53, &a);
    t32_unstr(p, name);
    return proto_ret(r);
}

PROTOENT32 *W32API getprotobynumber(s32 n)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, n);
    return proto_ret(call(54, &a));
}

static SERVENT32 *serv_ret(u32 p16)
{
    ARENA a;
    PROC *m = me();
    a.p = m->sbuf;
    a.left = sizeof m->sbuf;
    return serv32(p16, &m->se, &a);
}

SERVENT32 *W32API getservbyname(const char *name, const char *proto)
{
    T16ARGS a;
    u32 p = t32_str(name), q = t32_str(proto), r;
    a.n = 0;
    t32_d(&a, p);
    t32_d(&a, q);
    r = call(55, &a);
    t32_unstr(p, name);
    t32_unstr(q, proto);
    return serv_ret(r);
}

SERVENT32 *W32API getservbyport(s32 port, const char *proto)
{
    T16ARGS a;
    u32 q = t32_str(proto), r;
    a.n = 0;
    t32_w(&a, port);
    t32_d(&a, q);
    r = call(56, &a);
    t32_unstr(q, proto);
    return serv_ret(r);
}

u32 W32API gethostname(char *name, s32 len)
{
    T16ARGS a;
    u32 p = name && len > 0 ? t32_ptr(name, (u32)len) : 0, r;
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, len);
    r = i16(call(57, &a));
    t32_free(p);
    return r;
}

/* ---- the asynchronous functions ---- */

#define K_HOST 1
#define K_SERV 2
#define K_PROTO 3


static u32 __stdcall wnd(u32 h, u32 m, u32 w, u32 l)
{
    u32 i;
    ASYNC *req;
    if (m != WM_ASYNC)
        return DefWindowProcA(h, m, w, l);
    req = me()->req;
    for (i = 0; i < 16; i++)
        if (req[i].task && req[i].task == (w & 0xFFFFu)) {
            ASYNC *q = &req[i];
            ARENA a;
            /* the answer into the program's buffer: the structure first,
               what it points at after it */
            if (!(l >> 16) && q->buf && q->len > 16) {
                u32 hdr = q->kind == K_HOST ? sizeof(HOSTENT32) : q->kind == K_SERV ? sizeof(SERVENT32)
                                                                                     : sizeof(PROTOENT32);
                a.p = q->buf + ((hdr + 3) & ~3u);
                a.left = q->len - ((hdr + 3) & ~3u);
                if (q->kind == K_HOST)
                    host32(q->p16, (HOSTENT32 *)q->buf, &a);
                else if (q->kind == K_SERV)
                    serv32(q->p16, (SERVENT32 *)q->buf, &a);
                else
                    proto32(q->p16, (PROTOENT32 *)q->buf, &a);
            }
            PostMessageA(q->hwnd, q->msg, q->task, l);
            t32_free(q->p16);
            t32_mfree(q->b16);
            q->task = 0;
            break;
        }
    return 0;
}

static u32 window(void)
{
    static int registered;
    PROC *m = me();
    if (!m->hidden) {
        struct {
            u32 style, proc;
            s32 cls, wnd;
            u32 inst, icon, cursor, bg;
            const char *menu, *name;
        } wc;
        t32_zero(&wc, sizeof wc);
        wc.proc = (u32)wnd;
        wc.inst = inst;
        wc.name = "WSOCK32";
        if (!registered)
            registered = RegisterClassA(&wc) != 0;
        m->hidden = CreateWindowExA(0, "WSOCK32", "", 0, 0, 0, 0, 0, 0, 0, inst, 0);
    }
    return m->hidden;
}

/** A request: WINSOCK's function called with our window, message and
    buffer (the arguments before them in a, after them none). */
static u32 async_call(u32 ord, u32 kind, u32 hwnd, u32 msg, T16ARGS *args, char *buf, s32 len)
{
    T16ARGS a;
    u32 i, k, t, n = len > 0 ? (u32)len : 0;
    ASYNC *q = 0, *req = me()->req;
    for (k = 0; k < 16 && req[k].task; k++)
        ;
    if (k < 16)
        q = &req[k];
    a.n = 0;
    t32_w(&a, window());
    t32_w(&a, WM_ASYNC);
    for (i = 0; i < args->n; i++)
        a.w[a.n++] = args->w[i];
    {
        char *b = n ? (char *)t32_alloc(n) : 0;
        u32 p = b ? t32_ptr(b, n) : 0;
        t32_d(&a, p);
        t32_w(&a, len);
        t = call(ord, &a) & 0xFFFFu;
        if (!t || !q) {
            t32_free(p);
            t32_mfree(b);
            return t;
        }
        q->task = t;
        q->hwnd = hwnd;
        q->msg = msg;
        q->kind = kind;
        q->buf = buf;
        q->len = n;
        q->b16 = b;
        q->p16 = p;
    }
    return t;
}

u32 W32API WSAAsyncGetHostByAddr(u32 hwnd, u32 msg, const char *addr, s32 alen, s32 type, char *buf, s32 len)
{
    T16ARGS a;
    u32 p = addr ? t32_ptr(addr, alen > 0 ? (u32)alen : 4) : 0, r;
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, alen);
    t32_w(&a, type);
    r = async_call(102, K_HOST, hwnd, msg, &a, buf, len);
    t32_free(p);
    return r;
}

u32 W32API WSAAsyncGetHostByName(u32 hwnd, u32 msg, const char *name, char *buf, s32 len)
{
    T16ARGS a;
    u32 p = t32_str(name), r;
    a.n = 0;
    t32_d(&a, p);
    r = async_call(103, K_HOST, hwnd, msg, &a, buf, len);
    t32_unstr(p, name);
    return r;
}

u32 W32API WSAAsyncGetProtoByNumber(u32 hwnd, u32 msg, s32 n, char *buf, s32 len)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, n);
    return async_call(104, K_PROTO, hwnd, msg, &a, buf, len);
}

u32 W32API WSAAsyncGetProtoByName(u32 hwnd, u32 msg, const char *name, char *buf, s32 len)
{
    T16ARGS a;
    u32 p = t32_str(name), r;
    a.n = 0;
    t32_d(&a, p);
    r = async_call(105, K_PROTO, hwnd, msg, &a, buf, len);
    t32_unstr(p, name);
    return r;
}

u32 W32API WSAAsyncGetServByPort(u32 hwnd, u32 msg, s32 port, const char *proto, char *buf, s32 len)
{
    T16ARGS a;
    u32 q = t32_str(proto), r;
    a.n = 0;
    t32_w(&a, port);
    t32_d(&a, q);
    r = async_call(106, K_SERV, hwnd, msg, &a, buf, len);
    t32_unstr(q, proto);
    return r;
}

u32 W32API WSAAsyncGetServByName(u32 hwnd, u32 msg, const char *name, const char *proto, char *buf, s32 len)
{
    T16ARGS a;
    u32 p = t32_str(name), q = t32_str(proto), r;
    a.n = 0;
    t32_d(&a, p);
    t32_d(&a, q);
    r = async_call(107, K_SERV, hwnd, msg, &a, buf, len);
    t32_unstr(p, name);
    t32_unstr(q, proto);
    return r;
}

u32 W32API WSAAsyncSelect(u32 s, u32 hwnd, u32 msg, s32 events)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, s);
    t32_w(&a, hwnd);
    t32_w(&a, msg);
    t32_d(&a, events);
    return i16(call(101, &a));
}

u32 W32API WSACancelAsyncRequest(u32 t)
{
    T16ARGS a;
    u32 i, r;
    ASYNC *req = me()->req;
    a.n = 0;
    t32_w(&a, t);
    r = i16(call(108, &a));
    for (i = 0; i < 16; i++)
        if (req[i].task && req[i].task == (t & 0xFFFFu)) {
            t32_free(req[i].p16);
            t32_mfree(req[i].b16);
            req[i].task = 0;
        }
    return r;
}

/* ---- blocking, errors, startup ---- */

/** The default hook WSASetBlockingHook gives back when none was set. */
static u32 __stdcall default_hook(void)
{
    return 0;
}

u32 W32API WSASetBlockingHook(u32 f)
{
    T16ARGS a;
    PROC *m = me();
    u32 old = m->hook32 ? m->hook32 : (u32)default_hook, cb = t32_cb(f, 0, T32_CB_WORDS);
    m->hook32 = f;
    /* (3.1's: WINSOCK given the procedure twice, W32WS) */
    a.n = 0;
    t32_d(&a, cb);
    call(109, &a);
    /* (the answer follows WINSOCK's to the second: none without a WINSOCK,
       W32WS) */
    return call(109, &a) ? old : 0;
}

u32 W32API WSAUnhookBlockingHook(void)
{
    T16ARGS a;
    a.n = 0;
    me()->hook32 = 0;
    return i16(call(110, &a));
}

u32 W32API WSAGetLastError(void)
{
    T16ARGS a;
    a.n = 0;
    return i16(call(111, &a));
}

void W32API WSASetLastError(s32 e)
{
    T16ARGS a;
    a.n = 0;
    t32_w(&a, e);
    call(112, &a);
}

u32 W32API WSACancelBlockingCall(void)
{
    T16ARGS a;
    a.n = 0;
    return i16(call(113, &a));
}

u32 W32API WSAIsBlocking(void)
{
    T16ARGS a;
    a.n = 0;
    return call(114, &a) & 0xFFFFu;
}

/* WSADATA: the same fields, the vendor information a far pointer in 16 bits */
#pragma pack(push, 1)
typedef struct {
    u16 ver, high;
    char desc[257], status[129];
    u16 maxsock, maxudp;
    u32 vendor;
} WSADATA16;
#pragma pack(pop)
typedef struct {
    u16 ver, high;
    char desc[257], status[129];
    u16 maxsock, maxudp;
    char *vendor;
} WSADATA32;

u32 W32API WSAStartup(u32 ver, WSADATA32 *d)
{
    T16ARGS a;
    WSADATA16 d16;
    u32 p, r;
    t32_zero(&d16, sizeof d16);
    p = d ? t32_ptr(&d16, sizeof d16) : 0;
    a.n = 0;
    t32_w(&a, ver);
    t32_d(&a, p);
    r = call(115, &a) & 0xFFFFu;
    t32_free(p);
    if (d) {
        d->ver = d16.ver;
        d->high = d16.high;
        t32_copy(d->desc, d16.desc, sizeof d->desc);
        t32_copy(d->status, d16.status, sizeof d->status);
        d->maxsock = d16.maxsock;
        d->maxudp = d16.maxudp;
        d->vendor = (char *)t32_flat(d16.vendor);
    }
    return r;
}

u32 W32API WSACleanup(void)
{
    T16ARGS a;
    a.n = 0;
    return i16(call(116, &a));
}

u32 W32API __WSAFDIsSet(u32 s, FDSET32 *set)
{
    T16ARGS a;
    FDSET16 f;
    u32 p = fd_in(&f, set), r;
    a.n = 0;
    t32_w(&a, s);
    t32_d(&a, p);
    r = call(151, &a) & 0xFFFFu;
    t32_free(p);
    return r;
}

/* ---- Windows NT's additions: not here (-1, last error 120: 3.1's) ---- */

#define NOTIMPL(name, args, list)                                                                          \
    u32 W32API name args                                                                                   \
    {                                                                                                      \
        (void)list;                                                                                        \
        SetLastError(120);                                                                                 \
        return 0xFFFFFFFFu;                                                                                \
    }

NOTIMPL(WSApSetPostRoutine, (u32 a), a)
NOTIMPL(inet_network, (u32 a), a)
NOTIMPL(getnetbyname, (u32 a), a)
NOTIMPL(rcmd, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f), (a, b, c, d, e, f))
NOTIMPL(rexec, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f), (a, b, c, d, e, f))
NOTIMPL(rresvport, (u32 a), a)
NOTIMPL(sethostname, (u32 a, u32 b), (a, b))
NOTIMPL(dn_expand, (u32 a, u32 b, u32 c, u32 d, u32 e), (a, b, c, d, e))
NOTIMPL(WSARecvEx, (u32 a, u32 b, u32 c, u32 d), (a, b, c, d))
NOTIMPL(s_perror, (u32 a), a)
NOTIMPL(GetAddressByNameA, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j),
        (a, b, c, d, e, f, g, h, i, j))
NOTIMPL(GetAddressByNameW, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j),
        (a, b, c, d, e, f, g, h, i, j))
NOTIMPL(EnumProtocolsA, (u32 a, u32 b, u32 c), (a, b, c))
NOTIMPL(EnumProtocolsW, (u32 a, u32 b, u32 c), (a, b, c))
NOTIMPL(GetTypeByNameA, (u32 a, u32 b), (a, b))
NOTIMPL(GetTypeByNameW, (u32 a, u32 b), (a, b))
NOTIMPL(GetNameByTypeA, (u32 a, u32 b, u32 c), (a, b, c))
NOTIMPL(GetNameByTypeW, (u32 a, u32 b, u32 c), (a, b, c))
NOTIMPL(SetServiceA, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f), (a, b, c, d, e, f))
NOTIMPL(SetServiceW, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f), (a, b, c, d, e, f))
NOTIMPL(GetServiceA, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g), (a, b, c, d, e, f, g))
NOTIMPL(GetServiceW, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g), (a, b, c, d, e, f, g))
NOTIMPL(NPLoadNameSpaces, (u32 a, u32 b, u32 c), (a, b, c))
NOTIMPL(TransmitFile, (u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g), (a, b, c, d, e, f, g))

/** WEP (500): a stub as the NT additions are, without arguments (W32WS:
    3.1's answers -1, last error 120, and takes nothing off the stack) */
u32 W32API WEP(void)
{
    SetLastError(120);
    return 0xFFFFFFFFu;
}
