/**
 * @file sock.c
 * @brief WINSOCK.DLL: programs, sockets, waiting (ARCHITECTURE.md 12.36).
 * A call goes to WSOCK.386 as a block of dwords, pointers first. FFFFh back
 * means that it waits: the device writes a status and a byte into the task's
 * record (the block's last pointer) when something came, and the call is made
 * once more.
 */
#include "ws.h"

#define NSOCK 256
#define PENDING 0xFFFF
#define NOPROC  0xFFFFFFFF              /* "no procedure": the record is written */

DWORD wsock;
static BOOL started;
static TASK FAR *tasks;
static DWORD vxd[NSOCK];                /* the device's name for a socket, 0: free */
static HTASK owner[NSOCK];
static int cursor;                      /* the last one given */

/* ---- programs ---- */

/** @brief The device asked. @return 0, FFFFh or an error */
static WORD ask(WORD func, LPVOID block, WORD size) { return vxd_call(wsock, func, size, block, 0); }

/** @brief The default blocking hook. WM_QUIT stays for the program, whose
 *         call ends then (Microsoft's swallows it). */
BOOL WSAPI default_hook(void)
{
    MSG m;
    if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) {
            TASK FAR *t = me(FALSE);
            PostQuitMessage(m.wParam);
            if (t)
                t->cancelled = TRUE;
            return FALSE;
        }
        TranslateMessage(&m);
        DispatchMessage(&m);
        return TRUE;
    }
    return FALSE;
}

/** @brief Close a program's sockets, without waiting. @param who 0: all */
static void close_all(HTASK who)
{
    int i;
    for (i = 1; i < NSOCK; i++)
        if (vxd[i] && (!who || owner[i] == who)) {
            DWORD b[6];
            DWORD one = 1;
            b[0] = (DWORD)(LPVOID)&one; b[1] = vxd[i]; b[2] = 0xFFFF; b[3] = 0xFF7F; b[4] = 4; b[5] = 1;     /* don't linger */
            ask(0x10E, b, sizeof b);
            b[0] = vxd[i];
            ask(0x102, b, 4);
            vxd[i] = 0;
        }
}
/** @brief A program's record away. */
static void drop(TASK FAR *t)
{
    TASK FAR *FAR *p;
    for (p = &tasks; *p && *p != t; p = &(*p)->next) ;
    if (*p)
        *p = t->next;
    GlobalFree((HGLOBAL)HIWORD(t));
}
/** @brief This program's record. @param make it anew if there is none (those
 *         of programs that are gone are cleared away then) */
TASK FAR *me(BOOL make)
{
    HTASK now = GetCurrentTask();
    TASK FAR *t, FAR *next;
    HGLOBAL h;
    for (t = tasks; t; t = t->next)
        if (t->task == now)
            return t;
    if (!make)
        return 0;
    for (t = tasks; t; t = next) {
        next = t->next;
        if (!IsTask(t->task)) {
            close_all(t->task);
            drop(t);
        }
    }
    h = GlobalAlloc(GMEM_SHARE | GMEM_ZEROINIT | GMEM_FIXED, sizeof *t);
    if (!h)
        return 0;
    t = (TASK FAR *)GlobalLock(h);
    t->task = now;
    t->hook = default_hook;
    t->next = tasks;
    tasks = t;
    return t;
}
/** @brief Set the error. @return -1 */
int fail(TASK FAR *t, int error)
{
    if (t)
        t->error = error;
    return -1;
}
/** @brief What every call begins with. @param blocking it may not be made
 *         while another one waits */
TASK FAR *enter(BOOL blocking)
{
    TASK FAR *t = me(TRUE);
    if (!t)
        return 0;
    if (!t->starts) {
        t->error = ENOTINIT;
        return 0;
    }
    if (blocking && t->waiting) {
        t->error = EINPROGRESS;
        return 0;
    }
    return t;
}
/** @brief The same, for a socket. @param v the device's name for it */
static TASK FAR *entersock(SOCK s, DWORD *v)
{
    TASK FAR *t = enter(TRUE);
    if (!t)
        return 0;
    if (s >= NSOCK || !vxd[s]) {
        t->error = ENOTSOCK;
        return 0;
    }
    *v = vxd[s];
    return t;
}
/** @brief A result: 0 or an error. */
static int result(TASK FAR *t, WORD r) { return r ? fail(t, r) : 0; }

/** @brief Wait until the device has something, the time is up, or the
 *         program does not want to any more. @return 0, EINTR or ETIMEDOUT */
static int wait(TASK FAR *t, DWORD ms)
{
    DWORD start = GetTickCount();
    BOOL (FAR PASCAL *hook)(void) = t->hook;
    int r = 0;
    t->waiting = TRUE;
    for (;;) {
        if (t->done)
            break;
        if (ms != NOPROC && GetTickCount() - start >= ms) {
            r = ETIMEDOUT;
            break;
        }
        while (hook())
            if (t->cancelled)
                break;
        if (t->cancelled) {
            r = EINTR;
            break;
        }
    }
    t->done = 0;
    t->cancelled = FALSE;
    t->waiting = FALSE;
    return r;
}
/** @brief A free number for a socket. @return it, 0: none */
static int slot(void)
{
    int i;
    for (i = 1; i < NSOCK; i++) {
        if (++cursor >= NSOCK)
            cursor = 1;
        if (!vxd[cursor])
            return cursor;
    }
    return 0;
}
/** @brief The library's end. */
void __cdecl far __loadds winsock_end(void)
{
    if (wsock)
        close_all(0);
    names_end();
    while (tasks)
        drop(tasks);
}

/* ---- start and end ---- */

/** @brief The device, and the way it posts messages. */
static void start(void)
{
    DWORD p;
    if (started)
        return;
    started = TRUE;
    wsock = vxd_entry(0x3E);
    if (wsock) {
        p = (DWORD)GetProcAddress(GetModuleHandle("USER"), "POSTMESSAGE");
        ask(0x119, &p, 4);
    }
}

int WSAPI WSASTARTUP(WORD version, WSADATA FAR *d)
{
    TASK FAR *t;
    start();
    t = me(TRUE);
    if (!t)
        return ESYSNOTREADY;
    if (t->waiting) {
        t->error = EINPROGRESS;
        return ESYSNOTREADY;
    }
    async_start();
    if (LOBYTE(version) < 1 || LOBYTE(version) == 1 && HIBYTE(version) < 1) {
        if (!t->starts)
            drop(t);
        return EVERNOTSUPP;
    }
    t->starts++;
    if (d) {
        d->version = d->high = 0x0101;
        lstrcpy(d->descr, "w16 Windows Sockets Version 1.1.");
        lstrcpy(d->status, wsock ? "Running." : "WSOCK.386 is not loaded.");
        d->maxsock = NSOCK;
        d->maxdg = 65467u;
        d->vendor = 0;
    }
    return 0;
}

int WSAPI WSACLEANUP(void)
{
    TASK FAR *t = enter(TRUE);
    if (!t)
        return -1;
    if (--t->starts > 0)
        return 0;
    close_all(t->task);
    drop(t);
    return 0;
}
/** @brief A program ended (WSASRV.EXE says so). @return how many are left */
DWORD WSAPI WSTASKCLEANUP(HTASK who)
{
    TASK FAR *t;
    DWORD n = 0;
    close_all(who);
    for (t = tasks; t; t = t->next)
        if (t->task == who) {
            drop(t);
            break;
        }
    for (t = tasks; t; t = t->next)
        n++;
    return n;
}

int WSAPI WSAGETLASTERROR(void) { TASK FAR *t = me(FALSE); return t ? t->error : ENOTINIT; }
void WSAPI WSASETLASTERROR(int e) { TASK FAR *t = me(FALSE); if (t) t->error = e; }
BOOL WSAPI WSAISBLOCKING(void) { TASK FAR *t = me(FALSE); return t ? t->waiting : FALSE; }

FARPROC WSAPI WSASETBLOCKINGHOOK(FARPROC p)
{
    TASK FAR *t = enter(TRUE);
    FARPROC old;
    if (!t)
        return 0;
    old = (FARPROC)t->hook;
    t->hook = (BOOL (FAR PASCAL *)(void))p;
    return old;
}
int WSAPI WSAUNHOOKBLOCKINGHOOK(void)
{
    TASK FAR *t = enter(TRUE);
    if (!t)
        return -1;
    t->hook = default_hook;
    return 0;
}
int WSAPI WSACANCELBLOCKINGCALL(void)
{
    TASK FAR *t = enter(FALSE);
    if (!t)
        return -1;
    if (t->waiting)
        t->cancelled = TRUE;
    if (t->naming)
        t->namecancel = TRUE;
    return 0;
}

/* ---- sockets ---- */

SOCK WSAPI SOCKET(int af, int type, int proto)
{
    TASK FAR *t = enter(TRUE);
    DWORD b[5];
    WORD r;
    int s;
    if (!t)
        return NOSOCK;
    if (!wsock)
        return (SOCK)fail(t, EAFNOSUPPORT);
    s = slot();
    if (!s)
        return (SOCK)fail(t, EMFILE);
    b[0] = (long)af; b[1] = (long)type; b[2] = (long)proto; b[3] = 0; b[4] = s;
    r = ask(0x110, b, sizeof b);
    if (r)
        return (SOCK)fail(t, r);
    vxd[s] = b[3];
    owner[s] = t->task;
    return s;
}
int WSAPI CLOSESOCKET(SOCK s)
{
    DWORD v;
    TASK FAR *t = entersock(s, &v);
    WORD r;
    if (!t)
        return -1;
    r = ask(0x102, &v, 4);
    if (!r)
        vxd[s] = 0;
    return result(t, r);
}
SOCK WSAPI ACCEPT(SOCK s, ADDR FAR *a, int FAR *len)
{
    DWORD v, b[7];
    TASK FAR *t = entersock(s, &v);
    int n;
    WORD r;
    if (!t)
        return NOSOCK;
    n = slot();
    if (!n)
        return (SOCK)fail(t, EMFILE);
    if (!a || !len) {
        a = 0;
        len = 0;
    }
    for (;;) {
        t->done = 0;
        b[0] = (DWORD)a; b[1] = v; b[2] = 0; b[3] = len ? *len : 0; b[4] = n; b[5] = NOPROC; b[6] = (DWORD)&t->status;
        r = ask(0x100, b, sizeof b);
        if (r != PENDING)
            break;
        r = wait(t, NOPROC);
        if (r)
            break;
    }
    if (r)
        return (SOCK)fail(t, r);
    vxd[n] = b[2];
    owner[n] = t->task;
    if (len)
        *len = (int)b[3];
    return n;
}
/** @brief bind and connect: an address goes down, a status comes back. */
static int address(WORD func, SOCK s, ADDR FAR *a, int len)
{
    DWORD v, b[5];
    TASK FAR *t = entersock(s, &v);
    WORD r;
    if (!t)
        return -1;
    if (!a || len <= 0)
        return fail(t, EFAULT);
    t->done = 0;
    b[0] = (DWORD)a; b[1] = v; b[2] = len; b[3] = NOPROC; b[4] = (DWORD)&t->status;
    r = ask(func, b, sizeof b);
    if (r == PENDING) {
        r = wait(t, NOPROC);
        if (!r)
            r = LOWORD(t->status);
    }
    return result(t, r);
}
int WSAPI BIND(SOCK s, ADDR FAR *a, int len) { return address(0x101, s, a, len); }
int WSAPI CONNECT(SOCK s, ADDR FAR *a, int len) { return address(0x103, s, a, len); }

/** @brief getpeername and getsockname. */
static int whois(WORD func, SOCK s, ADDR FAR *a, int FAR *len)
{
    DWORD v, b[3];
    TASK FAR *t = entersock(s, &v);
    WORD r;
    if (!t)
        return -1;
    if (!a || !len)
        return fail(t, EFAULT);
    b[0] = (DWORD)a; b[1] = v; b[2] = (long)*len;
    r = ask(func, b, sizeof b);
    if (!r)
        *len = (int)b[2];
    return result(t, r);
}
int WSAPI GETPEERNAME(SOCK s, ADDR FAR *a, int FAR *len) { return whois(0x104, s, a, len); }
int WSAPI GETSOCKNAME(SOCK s, ADDR FAR *a, int FAR *len) { return whois(0x105, s, a, len); }

int WSAPI LISTEN(SOCK s, int backlog)
{
    DWORD v, b[2];
    TASK FAR *t = entersock(s, &v);
    if (!t)
        return -1;
    b[0] = v; b[1] = (long)backlog;
    return result(t, ask(0x108, b, sizeof b));
}
int WSAPI SHUTDOWN(SOCK s, int how)
{
    DWORD v, b[2];
    TASK FAR *t = entersock(s, &v);
    if (!t)
        return -1;
    if (how < 0 || how > 2)
        return fail(t, EINVAL);
    b[0] = v; b[1] = how;
    return result(t, ask(0x10F, b, sizeof b));
}
int WSAPI GETSOCKOPT(SOCK s, int level, int name, LPSTR val, int FAR *len)
{
    DWORD v, b[6];
    TASK FAR *t = entersock(s, &v);
    WORD r;
    if (!t)
        return -1;
    if (!val || !len || *len < 2)
        return fail(t, EFAULT);
    b[0] = (DWORD)val; b[1] = v; b[2] = (WORD)level; b[3] = (WORD)name; b[4] = *len; b[5] = 0;
    r = ask(0x106, b, sizeof b);
    if (r)
        return fail(t, r);
    if (!b[0] && !b[4]) {               /* a number */
        *(WORD FAR *)val = LOWORD(b[5]);
        *len = 2;
    } else
        *len = (int)b[4];
    return 0;
}
int WSAPI SETSOCKOPT(SOCK s, int level, int name, LPSTR val, int len)
{
    DWORD v, b[6];
    TASK FAR *t = entersock(s, &v);
    if (!t)
        return -1;
    if (!val || len < 2)
        return fail(t, EFAULT);
    b[0] = (DWORD)val; b[1] = v; b[2] = (WORD)level; b[3] = (WORD)name; b[4] = (long)len; b[5] = *(WORD FAR *)val;
    return result(t, ask(0x10E, b, sizeof b));
}
int WSAPI IOCTLSOCKET(SOCK s, long cmd, DWORD FAR *arg)
{
    DWORD v, b[3];
    TASK FAR *t = entersock(s, &v);
    WORD r;
    if (!t)
        return -1;
    b[0] = v; b[1] = cmd; b[2] = arg ? *arg : 0;
    r = ask(0x107, b, sizeof b);
    if (arg)
        *arg = b[2];
    return result(t, r);
}

int WSAPI RECVFROM(SOCK s, LPSTR buf, int len, int flags, ADDR FAR *from, int FAR *fromlen)
{
    DWORD v, b[10];
    TASK FAR *t = entersock(s, &v);
    WORD r;
    if (!t)
        return -1;
    if (!len)
        return 0;
    if (!buf || len < 0)
        return fail(t, EFAULT);
    if (flags & ~(OOB | PEEK))
        return fail(t, EOPNOTSUPP);
    for (;;) {
        t->done = 0;
        b[0] = (DWORD)buf; b[1] = (DWORD)from; b[2] = v; b[3] = len; b[4] = flags; b[5] = fromlen ? (long)*fromlen : 0;
        b[6] = 0; b[7] = NOPROC; b[8] = (DWORD)&t->status; b[9] = NOPROC;
        r = ask(0x109, b, sizeof b);
        if (r != PENDING)
            break;
        r = wait(t, b[9]);
        if (r)
            break;
    }
    if (r)
        return fail(t, r);
    if (fromlen)
        *fromlen = (int)b[5];
    return (int)b[6];
}
int WSAPI RECV(SOCK s, LPSTR buf, int len, int flags) { return RECVFROM(s, buf, len, flags, 0, 0); }
int WSAPI WSARECVEX(SOCK s, LPSTR buf, int len, int FAR *flags)
{
    int r = RECVFROM(s, buf, len, *flags, 0, 0);
    *flags = 0;
    return r;
}
int WSAPI SENDTO(SOCK s, LPSTR buf, int len, int flags, ADDR FAR *to, int tolen)
{
    DWORD v, b[10];
    TASK FAR *t = entersock(s, &v);
    WORD r;
    int total = 0;
    if (!t)
        return -1;
    if (!buf || len < 0)
        return fail(t, EFAULT);
    if (flags & ~(OOB | DONTROUTE))
        return fail(t, EOPNOTSUPP);
    do {
        t->done = 0;
        b[0] = (DWORD)buf; b[1] = (DWORD)to; b[2] = v; b[3] = len; b[4] = flags; b[5] = (long)tolen;
        b[6] = 0; b[7] = NOPROC; b[8] = (DWORD)&t->status; b[9] = NOPROC;
        r = ask(0x10D, b, sizeof b);
        if (r == PENDING) {
            r = wait(t, b[9]);
            if (!r)
                r = LOWORD(t->status);
            if (r)
                break;
            continue;
        }
        if (r)
            break;
        buf += (int)b[6];
        total += (int)b[6];
        len -= (int)b[6];
    } while (len > 0);
    if (r && !(r == EWOULDBLOCK && total))
        return fail(t, r);
    return total;
}
int WSAPI SEND(SOCK s, LPSTR buf, int len, int flags) { return SENDTO(s, buf, len, flags, 0, 0); }

DWORD WSAPI WSCONTROL(DWORD proto, DWORD action, LPVOID in, DWORD FAR *inlen, LPVOID out, DWORD FAR *outlen)
{
    TASK FAR *t = enter(TRUE);
    DWORD b[6];
    WORD r;
    if (!t)
        return (DWORD)-1;
    if (!wsock)
        return ESYSNOTREADY;
    b[0] = (DWORD)in; b[1] = (DWORD)out; b[2] = *inlen; b[3] = *outlen; b[4] = proto; b[5] = action;
    r = ask(0x118, b, sizeof b);
    *inlen = b[2];
    *outlen = b[3];
    return r;
}

/* ---- several sockets ---- */

typedef struct { WORD count; SOCK s[1]; } SET;
typedef struct { DWORD v, events, name; } ENTRY;

/** @brief A set for the device. @return it; 0: no memory, or an empty set */
static ENTRY FAR *list(SET FAR *f, DWORD events)
{
    ENTRY FAR *e;
    WORD i;
    if (!f || !f->count || f->count > 5400)
        return 0;
    e = (ENTRY FAR *)GlobalLock(GlobalAlloc(GMEM_SHARE | GMEM_ZEROINIT | GMEM_FIXED, (DWORD)f->count * sizeof *e));
    for (i = 0; e && i < f->count; i++) {
        e[i].v = f->s[i] < NSOCK ? vxd[f->s[i]] : 0;
        e[i].events = events;
        e[i].name = f->s[i];
    }
    return e;
}
/** @brief The sockets that are ready stay in the set. @return how many */
static int ready(SET FAR *f, ENTRY FAR *e)
{
    WORD i, n = 0;
    if (!f)
        return 0;
    for (i = 0; e && i < f->count; i++)
        if (e[i].v)
            f->s[n++] = (SOCK)e[i].name;
    f->count = n;
    return n;
}
int WSAPI SELECT(int nfds, SET FAR *rd, SET FAR *wr, SET FAR *ex, long FAR *timeout)
{
    TASK FAR *t = enter(TRUE);
    ENTRY FAR *r = 0, FAR *w = 0, FAR *x = 0;
    DWORD b[8], ms = NOPROC;
    WORD st;
    int n = 0;
    (void)nfds;
    if (!t)
        return -1;
    if (!(rd && rd->count) && !(wr && wr->count) && !(ex && ex->count))
        return 0;
    r = list(rd, 0x29); w = list(wr, 0x12); x = list(ex, 0x104);
    if (rd && rd->count && !r || wr && wr->count && !w || ex && ex->count && !x)
        st = ENOBUFS;
    else {
        if (timeout)
            ms = timeout[0] * 1000 + timeout[1] / 1000;
        t->done = 0;
        b[0] = (DWORD)r; b[1] = (DWORD)w; b[2] = (DWORD)x;
        b[3] = r ? rd->count : 0; b[4] = w ? wr->count : 0; b[5] = x ? ex->count : 0;
        b[6] = NOPROC; b[7] = (DWORD)&t->status;
        st = ask(0x10A, b, sizeof b);
        if (!st) {
            int why = wait(t, ms);
            b[0] = (DWORD)r; b[1] = (DWORD)w; b[2] = (DWORD)x;          /* (the device made its own of them) */
            st = ask(0x10B, b, 24);
            if (why == EINTR)
                st = EINTR;
        }
        if (!st)
            n = ready(rd, r) + ready(wr, w) + ready(ex, x);
    }
    if (r) GlobalFree((HGLOBAL)HIWORD(r));
    if (w) GlobalFree((HGLOBAL)HIWORD(w));
    if (x) GlobalFree((HGLOBAL)HIWORD(x));
    return st ? fail(t, st) : n;
}
int WSAPI __WSAFDISSET(SOCK s, SET FAR *f)
{
    WORD i;
    for (i = 0; i < f->count; i++)
        if (f->s[i] == s)
            return 1;
    return 0;
}
/** @brief Is there something to read within so many ms? For names.c. */
int wait_read(SOCK s, DWORD ms)
{
    SET f;
    long tv[2];
    f.count = 1; f.s[0] = s;
    tv[0] = ms / 1000; tv[1] = ms % 1000 * 1000;
    return SELECT(0, &f, 0, 0, tv);
}

int WSAPI WSAASYNCSELECT(SOCK s, HWND w, UINT msg, long events)
{
    DWORD v, b[4];
    TASK FAR *t = entersock(s, &v);
    if (!t)
        return -1;
    if (!IsWindow(w) || events & ~0x3FL)
        return fail(t, EINVAL);
    b[0] = v; b[1] = (WORD)w; b[2] = msg; b[3] = events;
    return result(t, ask(0x10C, b, sizeof b));
}

/* ---- numbers and addresses ---- */

DWORD WSAPI HTONL(DWORD v) { return swap32(v); }
WORD WSAPI HTONS(WORD v) { return swap16(v); }
DWORD WSAPI NTOHL(DWORD v) { return swap32(v); }
WORD WSAPI NTOHS(WORD v) { return swap16(v); }
void WSAPI ___EXPORTEDSTUB(void) { }

/** @brief Up to four numbers with dots. @param v they @return how many, 0:
 *         none, -1: not an address */
static int parts(LPCSTR s, DWORD *v)
{
    int n = 0, base;
    char c;
    if (!*s)
        return 0;
    for (;;) {
        DWORD x = 0;
        if (*s < '0' || *s > '9' || n == 4)
            return -1;
        base = 10;
        if (*s == '0') {
            base = 8;
            s++;
            if (*s == 'x' || *s == 'X') {
                base = 16;
                s++;
            }
        }
        for (;; s++) {
            c = *s;
            if (c >= '0' && c <= '9')
                x = x * base + (c - '0');
            else if (base == 16 && ((c | 0x20) >= 'a' && (c | 0x20) <= 'f'))
                x = x * 16 + ((c | 0x20) - 'a' + 10);
            else
                break;
        }
        v[n++] = x;
        if (c == '.') {
            s++;
            continue;
        }
        return !c || c == ' ' || c == '\t' || c == '\r' || c == '\n' ? n : -1;
    }
}
DWORD WSAPI INET_ADDR(LPCSTR s)
{
    DWORD v[4], a;
    int n = parts(s, v), i;
    if (n < 0)
        return 0xFFFFFFFF;
    if (!n)
        return 0;
    for (i = 0; i < n - 1; i++)
        if (v[i] > 255)
            return 0xFFFFFFFF;
    if (n > 1 && v[n - 1] > 0xFFFFFFFF >> 8 * (n - 1))
        return 0xFFFFFFFF;
    a = v[n - 1];
    for (i = 0; i < n - 1; i++)
        a |= v[i] << (24 - 8 * i);
    return swap32(a);
}
DWORD WSAPI INET_NETWORK(LPCSTR s)
{
    DWORD v[4], a = 0;
    int n = parts(s, v), i;
    if (n < 0)
        return 0xFFFFFFFF;
    for (i = 0; i < n; i++)
        a = a << 8 | v[i] & 255;
    return a;
}
LPSTR WSAPI INET_NTOA(DWORD ip)
{
    TASK FAR *t = me(TRUE);
    if (!t)
        return 0;
    wsprintf(t->ntoa, "%d.%d.%d.%d", LOBYTE(LOWORD(ip)), HIBYTE(LOWORD(ip)), LOBYTE(HIWORD(ip)), HIBYTE(HIWORD(ip)));
    return t->ntoa;
}
