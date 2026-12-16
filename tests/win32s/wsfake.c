/*
 * wsfake.c - WINSOCK.DLL, a fake 16-bit Windows Sockets 1.1 DLL for the
 * W32WS probes (tests/win32s/w32ws.c; ARCHITECTURE.md 12.23a): no network,
 * every function at its WINSOCK 1.1 ordinal (the specification's), each
 * call appended to C:\WSFAKE.LOG with its arguments as they arrive in 16
 * bits (structures shown field by field) and given canned answers, so that
 * what Win32s's WSOCK32 makes of a Win32 program's calls can be seen, and
 * w16's compared with it.
 */
#include <windows.h>

typedef unsigned int SOCKET;            /* (16 bits) */
typedef unsigned long u_long;
typedef unsigned short u_short;

struct sockaddr_in {
    short sin_family;
    u_short sin_port;
    u_long sin_addr;
    char sin_zero[8];
};
struct fd_set {
    u_short fd_count;
    SOCKET fd_array[64];
};
struct timeval {
    long tv_sec, tv_usec;
};
struct hostent {
    char FAR *h_name;
    char FAR *FAR *h_aliases;
    short h_addrtype, h_length;
    char FAR *FAR *h_addr_list;
};
struct servent {
    char FAR *s_name;
    char FAR *FAR *s_aliases;
    short s_port;
    char FAR *s_proto;
};
struct protoent {
    char FAR *p_name;
    char FAR *FAR *p_aliases;
    short p_proto;
};
typedef struct {
    WORD wVersion, wHighVersion;
    char szDescription[257];
    char szSystemStatus[129];
    u_short iMaxSockets, iMaxUdpDg;
    char FAR *lpVendorInfo;
} WSADATA;

static int lasterr;

int FAR __cdecl libmain(void)
{
    return 1;
}

static FARPROC hook;

static void out(LPCSTR s)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\W32WS.WSF", &of, OF_WRITE | OF_SHARE_DENY_NONE);
    if (f == HFILE_ERROR)
        f = OpenFile("C:\\W32WS.WSF", &of, OF_CREATE | OF_WRITE | OF_SHARE_DENY_NONE);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lclose(f);
}

static void logf(LPCSTR fmt, ...)
{
    char b[400];
    wvsprintf(b, fmt, (LPSTR)(&fmt + 1));
    lstrcat(b, "\r\n");
    out(b);
}

static void sa(LPCSTR what, const struct sockaddr_in FAR *a, int len)
{
    if (!a) {
        logf("  %s null len=%d", what, len);
        return;
    }
    logf("  %s family=%d port=%04X addr=%08lX len=%d", what, a->sin_family, a->sin_port, a->sin_addr, len);
}

static void fds(LPCSTR what, const struct fd_set FAR *s)
{
    char b[200];
    int i, n;
    if (!s) {
        logf("  %s null", what);
        return;
    }
    n = wsprintf(b, "  %s count=%u:", what, s->fd_count);
    for (i = 0; i < (int)s->fd_count && i < 8; i++)
        n += wsprintf(b + n, " %u", s->fd_array[i]);
    out(b);
    out("\r\n");
}

/* ---- the canned world: one host, one service, one protocol ---- */

static char hname[] = "fake.w16";
static char alias1[] = "fake";
static char FAR *aliases[2] = { 0, 0 };
static u_long addr1 = 0x0100007FUL;     /* 127.0.0.1 in network order */
static char FAR *addrs[2] = { 0, 0 };
static struct hostent he;
static char sname[] = "echo", sproto[] = "tcp";
static struct servent se;
static char pname[] = "tcp";
static struct protoent pe;
static char ntoa[20];

static void world(void)
{
    aliases[0] = alias1;
    addrs[0] = (char FAR *)&addr1;
    he.h_name = hname;
    he.h_aliases = aliases;
    he.h_addrtype = 2;
    he.h_length = 4;
    he.h_addr_list = addrs;
    se.s_name = sname;
    se.s_aliases = aliases;
    se.s_port = 0x0700;                 /* 7, network order */
    se.s_proto = sproto;
    pe.p_name = pname;
    pe.p_aliases = aliases;
    pe.p_proto = 6;
}

/* ---- the functions, by ordinal ---- */

SOCKET FAR PASCAL __loadds accept(SOCKET s, struct sockaddr_in FAR *a, int FAR *len)
{
    logf("accept s=%u len=%d", s, len ? *len : -1);
    if (a) {
        a->sin_family = 2;
        a->sin_port = 0x3412;
        a->sin_addr = 0x0403020AUL;
    }
    if (len)
        *len = 16;
    return 9;
}

int FAR PASCAL __loadds bind(SOCKET s, const struct sockaddr_in FAR *a, int len)
{
    logf("bind s=%u", s);
    sa("name", a, len);
    return 0;
}

int FAR PASCAL __loadds closesocket(SOCKET s)
{
    logf("closesocket s=%u", s);
    return 0;
}

int FAR PASCAL __loadds connect(SOCKET s, const struct sockaddr_in FAR *a, int len)
{
    logf("connect s=%u", s);
    sa("name", a, len);
    return 0;
}

int FAR PASCAL __loadds getpeername(SOCKET s, struct sockaddr_in FAR *a, int FAR *len)
{
    logf("getpeername s=%u len=%d", s, len ? *len : -1);
    if (a) {
        a->sin_family = 2;
        a->sin_port = 0x5000;
        a->sin_addr = 0x0100007FUL;
    }
    if (len)
        *len = 16;
    return 0;
}

int FAR PASCAL __loadds getsockname(SOCKET s, struct sockaddr_in FAR *a, int FAR *len)
{
    logf("getsockname s=%u len=%d", s, len ? *len : -1);
    if (a) {
        a->sin_family = 2;
        a->sin_port = 0x0904;
        a->sin_addr = 0x0100007FUL;
    }
    if (len)
        *len = 16;
    return 0;
}

int FAR PASCAL __loadds getsockopt(SOCKET s, int level, int name, char FAR *v, int FAR *len)
{
    logf("getsockopt s=%u level=%04X name=%04X len=%d", s, level, name, len ? *len : -1);
    if (v && len && *len >= 2) {
        *(int FAR *)v = 1;
        *len = 2;
    }
    return 0;
}

u_long FAR PASCAL __loadds htonl(u_long v)
{
    logf("htonl %08lX", v);
    return ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

u_short FAR PASCAL __loadds htons(u_short v)
{
    logf("htons %04X", v);
    return (u_short)((v << 8) | (v >> 8));
}

u_long FAR PASCAL __loadds inet_addr(const char FAR *s)
{
    u_long r = 0, part = 0;
    int k = 0;
    logf("inet_addr [%s]", s ? s : "(null)");
    if (!s)
        return 0xFFFFFFFFUL;
    for (;; s++) {
        if (*s >= '0' && *s <= '9')
            part = (part << 3) + (part << 1) + (*s - '0');
        else {
            r |= part << (8 * k++);
            part = 0;
            if (*s != '.')
                break;
        }
    }
    return r;
}

char FAR *FAR PASCAL inet_ntoa(u_long a)
{
    logf("inet_ntoa %08lX", a);
    wsprintf(ntoa, "%u.%u.%u.%u", (int)(a & 0xFF), (int)((a >> 8) & 0xFF), (int)((a >> 16) & 0xFF),
             (int)(a >> 24));
    return ntoa;
}

int FAR PASCAL __loadds ioctlsocket(SOCKET s, long cmd, u_long FAR *arg)
{
    logf("ioctlsocket s=%u cmd=%08lX arg=%08lX", s, cmd, arg ? *arg : 0xDEADUL);
    if (arg && cmd == 0x4004667FL)      /* FIONREAD */
        *arg = 5;
    return 0;
}

int FAR PASCAL __loadds listen(SOCKET s, int n)
{
    logf("listen s=%u backlog=%d", s, n);
    return 0;
}

u_long FAR PASCAL __loadds ntohl(u_long v)
{
    logf("ntohl %08lX", v);
    return ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

u_short FAR PASCAL __loadds ntohs(u_short v)
{
    logf("ntohs %04X", v);
    return (u_short)((v << 8) | (v >> 8));
}

int FAR PASCAL __loadds recv(SOCKET s, char FAR *buf, int len, int flags)
{
    logf("recv s=%u len=%d flags=%d", s, len, flags);
    if (buf && len >= 5) {
        lstrcpy(buf, "HELLO");
        return 5;
    }
    return 0;
}

int FAR PASCAL __loadds recvfrom(SOCKET s, char FAR *buf, int len, int flags, struct sockaddr_in FAR *a,
                                int FAR *alen)
{
    logf("recvfrom s=%u len=%d flags=%d alen=%d", s, len, flags, alen ? *alen : -1);
    if (a) {
        a->sin_family = 2;
        a->sin_port = 0x3500;
        a->sin_addr = 0x08080808UL;
    }
    if (alen)
        *alen = 16;
    if (buf && len >= 3) {
        lstrcpy(buf, "UDP");
        return 3;
    }
    return 0;
}

int FAR PASCAL __loadds select(int n, struct fd_set FAR *r, struct fd_set FAR *w, struct fd_set FAR *e,
                              const struct timeval FAR *t)
{
    logf("select n=%d timeout=%s%ld.%06ld", n, t ? "" : "none ", t ? t->tv_sec : 0L, t ? t->tv_usec : 0L);
    fds("read", r);
    fds("write", w);
    fds("except", e);
    if (w)
        w->fd_count = 0;
    if (e)
        e->fd_count = 0;
    return r ? r->fd_count : 0;
}

int FAR PASCAL __loadds send(SOCKET s, const char FAR *buf, int len, int flags)
{
    char b[40];
    int i;
    for (i = 0; i < len && i < 30; i++)
        b[i] = buf[i];
    b[i] = 0;
    logf("send s=%u len=%d flags=%d [%s]", s, len, flags, (LPSTR)b);
    return len;
}

int FAR PASCAL __loadds sendto(SOCKET s, const char FAR *buf, int len, int flags, const struct sockaddr_in FAR *a,
                              int alen)
{
    logf("sendto s=%u len=%d flags=%d", s, len, flags);
    sa("to", a, alen);
    (void)buf;
    return len;
}

int FAR PASCAL __loadds setsockopt(SOCKET s, int level, int name, const char FAR *v, int len)
{
    logf("setsockopt s=%u level=%04X name=%04X len=%d v=%d", s, level, name, len, v && len >= 2 ? *(int FAR *)v : -1);
    return 0;
}

int FAR PASCAL __loadds shutdown(SOCKET s, int how)
{
    logf("shutdown s=%u how=%d", s, how);
    return 0;
}

SOCKET FAR PASCAL __loadds socket(int af, int type, int proto)
{
    static SOCKET next = 5;
    logf("socket af=%d type=%d proto=%d", af, type, proto);
    return next++;
}

struct hostent FAR *FAR PASCAL gethostbyaddr(const char FAR *a, int len, int type)
{
    logf("gethostbyaddr addr=%08lX len=%d type=%d", a ? *(u_long FAR *)a : 0UL, len, type);
    world();
    return &he;
}

struct hostent FAR *FAR PASCAL gethostbyname(const char FAR *name)
{
    logf("gethostbyname [%s]", name ? name : "(null)");
    world();
    if (name && !lstrcmp(name, "nohost")) {
        lasterr = 11001;                /* WSAHOST_NOT_FOUND */
        return 0;
    }
    return &he;
}

struct protoent FAR *FAR PASCAL getprotobyname(const char FAR *name)
{
    logf("getprotobyname [%s]", name ? name : "(null)");
    world();
    return &pe;
}

struct protoent FAR *FAR PASCAL getprotobynumber(int n)
{
    logf("getprotobynumber %d", n);
    world();
    return &pe;
}

struct servent FAR *FAR PASCAL getservbyname(const char FAR *name, const char FAR *proto)
{
    logf("getservbyname [%s] [%s]", name ? name : "(null)", proto ? proto : "(null)");
    world();
    return &se;
}

struct servent FAR *FAR PASCAL getservbyport(int port, const char FAR *proto)
{
    logf("getservbyport %04X [%s]", port, proto ? proto : "(null)");
    world();
    return &se;
}

int FAR PASCAL __loadds gethostname(char FAR *name, int len)
{
    logf("gethostname len=%d", len);
    if (name && len > 8)
        lstrcpy(name, "w16fake");
    return 0;
}

int FAR PASCAL __loadds WSAAsyncSelect(SOCKET s, HWND h, unsigned m, long ev)
{
    logf("WSAAsyncSelect s=%u hwnd=%s msg=%04X events=%08lX", s, IsWindow(h) ? "window" : "bad", m, ev);
    return 0;
}

static HANDLE async(LPCSTR what, HWND h, unsigned m, char FAR *buf, int len)
{
    logf("%s hwnd=%s msg=%04X buflen=%d", what, IsWindow(h) ? "window" : "bad", m, len);
    (void)buf;
    return 0x1234;
}

HANDLE FAR PASCAL __loadds WSAAsyncGetHostByAddr(HWND h, unsigned m, const char FAR *a, int alen, int type,
                                                 char FAR *buf, int len)
{
    (void)a, (void)alen, (void)type;
    return async("WSAAsyncGetHostByAddr", h, m, buf, len);
}

HANDLE FAR PASCAL __loadds WSAAsyncGetHostByName(HWND h, unsigned m, const char FAR *name, char FAR *buf, int len)
{
    static HANDLE next = 0x1234;
    HANDLE t;
    logf("  name [%s]", name ? name : "(null)");
    t = async("WSAAsyncGetHostByName", h, m, buf, len);
    t = next++;
    if (name && !lstrcmp(name, "async.w16") && buf && len >= 64) {
        /* the answer in the caller's buffer: the hostent, then its
           pointers' arrays and strings, far pointers into the buffer */
        struct hostent FAR *e = (struct hostent FAR *)buf;
        char FAR *p = buf + sizeof *e;
        char FAR *FAR *al = (char FAR *FAR *)p;
        char FAR *FAR *ad;
        al[0] = 0;
        p += 4;
        ad = (char FAR *FAR *)p;
        p += 8;
        *(u_long FAR *)p = 0x0405060AUL;
        ad[0] = p;
        ad[1] = 0;
        p += 4;
        lstrcpy(p, "async.fake");
        e->h_name = p;
        p += 11;
        e->h_aliases = al;
        e->h_addrtype = 2;
        e->h_length = 4;
        e->h_addr_list = ad;
        PostMessage(h, m, t, MAKELONG((int)(p - buf), 0));
        logf("  posted size=%d", (int)(p - buf));
    } else if (name && !lstrcmp(name, "nohost")) {
        PostMessage(h, m, t, MAKELONG(0, 11001));
        logf("  posted error 11001");
    }
    return t;
}

HANDLE FAR PASCAL __loadds WSAAsyncGetProtoByNumber(HWND h, unsigned m, int n, char FAR *buf, int len)
{
    (void)n;
    return async("WSAAsyncGetProtoByNumber", h, m, buf, len);
}

HANDLE FAR PASCAL __loadds WSAAsyncGetProtoByName(HWND h, unsigned m, const char FAR *name, char FAR *buf, int len)
{
    (void)name;
    return async("WSAAsyncGetProtoByName", h, m, buf, len);
}

HANDLE FAR PASCAL __loadds WSAAsyncGetServByPort(HWND h, unsigned m, int port, const char FAR *proto, char FAR *buf,
                                                 int len)
{
    (void)port, (void)proto;
    return async("WSAAsyncGetServByPort", h, m, buf, len);
}

HANDLE FAR PASCAL __loadds WSAAsyncGetServByName(HWND h, unsigned m, const char FAR *name, const char FAR *proto,
                                                 char FAR *buf, int len)
{
    (void)name, (void)proto;
    return async("WSAAsyncGetServByName", h, m, buf, len);
}

int FAR PASCAL __loadds WSACancelAsyncRequest(HANDLE t)
{
    logf("WSACancelAsyncRequest %04X", t);
    return 0;
}

FARPROC FAR PASCAL __loadds WSASetBlockingHook(FARPROC f)
{
    FARPROC old = hook;
    logf("WSASetBlockingHook %s", f ? "proc" : "null");
    hook = f;
    return old;
}

int FAR PASCAL __loadds WSAUnhookBlockingHook(void)
{
    logf("WSAUnhookBlockingHook");
    hook = 0;
    return 0;
}

int FAR PASCAL __loadds WSAGetLastError(void)
{
    logf("WSAGetLastError -> %d", lasterr);
    return lasterr;
}

void FAR PASCAL __loadds WSASetLastError(int e)
{
    logf("WSASetLastError %d", e);
    lasterr = e;
}

int FAR PASCAL __loadds WSACancelBlockingCall(void)
{
    logf("WSACancelBlockingCall");
    return 0;
}

BOOL FAR PASCAL __loadds WSAIsBlocking(void)
{
    logf("WSAIsBlocking");
    return FALSE;
}

int FAR PASCAL __loadds WSAStartup(WORD ver, WSADATA FAR *d)
{
    logf("WSAStartup %04X", ver);
    if (d) {
        d->wVersion = 0x0101;
        d->wHighVersion = 0x0101;
        lstrcpy(d->szDescription, "w16 fake WINSOCK");
        lstrcpy(d->szSystemStatus, "Running");
        d->iMaxSockets = 32;
        d->iMaxUdpDg = 512;
        /* [w32ws] novendor=1: lpVendorInfo left as the caller's buffer
           had it, which is logged (what a WINSOCK that never writes it,
           WfW 3.11's by its answers, hands back) */
        if (GetProfileInt("w32ws", "novendor", 0))
            logf("WSAStartup vendor in %08lX", (DWORD)d->lpVendorInfo);
        else
            d->lpVendorInfo = 0;
    }
    return 0;
}

int FAR PASCAL __loadds WSACleanup(void)
{
    logf("WSACleanup");
    return 0;
}

int FAR PASCAL __loadds __WSAFDIsSet(SOCKET s, struct fd_set FAR *set)
{
    int i;
    logf("__WSAFDIsSet s=%u", s);
    for (i = 0; set && i < (int)set->fd_count; i++)
        if (set->fd_array[i] == s)
            return 1;
    return 0;
}

int FAR PASCAL __loadds WEP(int how)
{
    (void)how;
    return 1;
}
