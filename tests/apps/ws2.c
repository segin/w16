/**
 * @file ws2.c
 * @brief WS2.EXE, a test program: Windows Sockets by a script, through
 *        whatever WINSOCK.DLL there is (tests/tcp/wsrun.sh; ARCHITECTURE.md
 *        12.33): both ends of a connection in one program over 127.0.0.1, or
 *        a peer on the network.
 *
 * Reads C:\WS2.TXT, one call a line; writes C:\WS2.LOG, the line and what
 * came of it. Sockets are numbered 0 to 15 and do not block; a call that
 * would is tried again for WAIT (wait MS; 5000). Data is a pattern that the
 * receiving side checks. At the end Windows ends.
 *
 *   socket N tcp|udp|raw     bind N ADDR PORT       listen N BACKLOG
 *   connect N ADDR PORT      accept N NEW           shutdown N 0|1|2
 *   send N BYTES [oob]       recv N BYTES [oob|peek] (until so many are there)
 *   sendto N BYTES ADDR PORT recvfrom N SIZE [peek]
 *   opt N NAME VALUE [V2]    getopt N NAME          name N    peer N
 *   avail N    mark N        async N MASK           events    (what was posted)
 *   close N    wait MS       sleep MS               startup   (again)
 *   fill N BYTES             (send without the other side reading; how many)
 *   dos COMMAND              a DOS program and what it says (NETSTAT -a)
 *   nb S CMD KEY=VALUE...    NetBIOS: command block S (0-15), CMD in hex, not waited for; lana=
 *                            (2: TCP/IP's here), lsn= and num= (a number, or sS: block S's), call=
 *                            name= (NAME<20>), n= the buffer's length, n2= a second one's, rto= sto=,
 *                            tgt=S (what to cancel), wait=1 without 80h, fill=B
 *   nbw S MS                 wait for block S: its result, what came
 *   win COMMAND              a Windows program, until it ends (2 minutes)
 *   block N 1|0              the socket's calls wait, or not
 *   brecv N BYTES            one call that may wait; how long it took (s)
 *   baccept N NEW            the same
 *   cancel MS                WSACancelBlockingCall after so long, from a
 *                            timer; before that a second call is tried
 *   quit MS                  WM_QUIT posted after so long, then looked for
 *   select N r|w|x MS        one socket in one set; N 99: none; how long
 *   host NAME  addr ADDR  hname [SIZE]    looked up, waited for
 *   ahost NAME SIZE  aaddr ADDR SIZE  aserv NAME PROTO SIZE  aport N PROTO SIZE
 *   aproto NAME SIZE         by message; what is in the buffer
 *   acancel NAME             asked for and cancelled at once
 *   inet TEXT                inet_addr, inet_network, inet_ntoa of it
 *   versions                 WSAStartup with one version after the other
 *   ctl                      WSControl: IP's address table
 *   #...                     a remark
 */
#include <windows.h>

typedef WORD SOCK;
typedef struct { short family; WORD port; DWORD addr; char zero[8]; } ADDR;

static int  (FAR PASCAL *startup)(WORD, LPVOID);
static int  (FAR PASCAL *cleanup)(void);
static int  (FAR PASCAL *lasterr)(void);
static SOCK (FAR PASCAL *s_accept)(SOCK, ADDR FAR *, int FAR *);
static int  (FAR PASCAL *s_bind)(SOCK, ADDR FAR *, int);
static int  (FAR PASCAL *s_close)(SOCK);
static int  (FAR PASCAL *s_connect)(SOCK, ADDR FAR *, int);
static int  (FAR PASCAL *s_peer)(SOCK, ADDR FAR *, int FAR *);
static int  (FAR PASCAL *s_name)(SOCK, ADDR FAR *, int FAR *);
static int  (FAR PASCAL *s_getopt)(SOCK, int, int, LPVOID, int FAR *);
static int  (FAR PASCAL *s_ioctl)(SOCK, long, DWORD FAR *);
static int  (FAR PASCAL *s_listen)(SOCK, int);
static int  (FAR PASCAL *s_recv)(SOCK, LPVOID, int, int);
static int  (FAR PASCAL *s_recvfrom)(SOCK, LPVOID, int, int, ADDR FAR *, int FAR *);
static int  (FAR PASCAL *s_send)(SOCK, LPVOID, int, int);
static int  (FAR PASCAL *s_sendto)(SOCK, LPVOID, int, int, ADDR FAR *, int);
static int  (FAR PASCAL *s_setopt)(SOCK, int, int, LPVOID, int);
static int  (FAR PASCAL *s_shutdown)(SOCK, int);
static SOCK (FAR PASCAL *s_socket)(int, int, int);
static int  (FAR PASCAL *s_async)(SOCK, HWND, UINT, long);
typedef struct { LPSTR name; LPSTR FAR *aliases; short type, length; LPSTR FAR *list; } HOSTENT;
static int  (FAR PASCAL *s_select)(int, WORD FAR *, WORD FAR *, WORD FAR *, long FAR *);
static int  (FAR PASCAL *cancelcall)(void);
static BOOL (FAR PASCAL *isblocking)(void);
static HOSTENT FAR *(FAR PASCAL *byname)(LPCSTR);
static HOSTENT FAR *(FAR PASCAL *byaddr)(DWORD FAR *, int, int);
static int  (FAR PASCAL *hname)(LPSTR, int);
static HANDLE (FAR PASCAL *a_name)(HWND, UINT, LPCSTR, LPSTR, int);
static HANDLE (FAR PASCAL *a_addr)(HWND, UINT, LPVOID, int, int, LPSTR, int);
static HANDLE (FAR PASCAL *a_serv)(HWND, UINT, LPCSTR, LPCSTR, LPSTR, int);
static HANDLE (FAR PASCAL *a_port)(HWND, UINT, WORD, LPCSTR, LPSTR, int);
static HANDLE (FAR PASCAL *a_proto)(HWND, UINT, LPCSTR, LPSTR, int);
static int  (FAR PASCAL *a_cancel)(HANDLE);
static DWORD (FAR PASCAL *toaddr)(LPCSTR);
static DWORD (FAR PASCAL *tonet)(LPCSTR);
static LPSTR (FAR PASCAL *totext)(DWORD);
static DWORD (FAR PASCAL *control)(DWORD, DWORD, LPVOID, DWORD FAR *, LPVOID, DWORD FAR *);
static struct { FARPROC NEAR *p; int ord; } procs[] = {
    { (FARPROC NEAR *)&startup, 115 }, { (FARPROC NEAR *)&cleanup, 116 }, { (FARPROC NEAR *)&lasterr, 111 },
    { (FARPROC NEAR *)&s_accept, 1 }, { (FARPROC NEAR *)&s_bind, 2 }, { (FARPROC NEAR *)&s_close, 3 },
    { (FARPROC NEAR *)&s_connect, 4 }, { (FARPROC NEAR *)&s_peer, 5 }, { (FARPROC NEAR *)&s_name, 6 },
    { (FARPROC NEAR *)&s_getopt, 7 }, { (FARPROC NEAR *)&s_ioctl, 12 }, { (FARPROC NEAR *)&s_listen, 13 },
    { (FARPROC NEAR *)&s_recv, 16 }, { (FARPROC NEAR *)&s_recvfrom, 17 }, { (FARPROC NEAR *)&s_send, 19 },
    { (FARPROC NEAR *)&s_sendto, 20 }, { (FARPROC NEAR *)&s_setopt, 21 }, { (FARPROC NEAR *)&s_shutdown, 22 },
    { (FARPROC NEAR *)&s_socket, 23 }, { (FARPROC NEAR *)&s_async, 101 },
    { (FARPROC NEAR *)&s_select, 18 }, { (FARPROC NEAR *)&cancelcall, 113 }, { (FARPROC NEAR *)&isblocking, 114 },
    { (FARPROC NEAR *)&byname, 52 }, { (FARPROC NEAR *)&byaddr, 51 }, { (FARPROC NEAR *)&hname, 57 },
    { (FARPROC NEAR *)&a_name, 103 }, { (FARPROC NEAR *)&a_addr, 102 }, { (FARPROC NEAR *)&a_serv, 107 },
    { (FARPROC NEAR *)&a_port, 106 }, { (FARPROC NEAR *)&a_proto, 105 }, { (FARPROC NEAR *)&a_cancel, 108 },
    { (FARPROC NEAR *)&toaddr, 10 }, { (FARPROC NEAR *)&tonet, 1100 }, { (FARPROC NEAR *)&totext, 11 },
    { (FARPROC NEAR *)&control, 1001 }, { 0, 0 } };

/** options by name: level, number, bytes */
static struct { char *nm; int level, opt, size; } opts[] = {
    { "reuse", -1, 4, 2 }, { "keepalive", -1, 8, 2 }, { "broadcast", -1, 0x20, 2 }, { "linger", -1, 0x80, 4 },
    { "oobinline", -1, 0x100, 2 }, { "dontlinger", -1, ~0x80, 2 }, { "dontroute", -1, 0x10, 2 },
    { "sndbuf", -1, 0x1001, 2 }, { "rcvbuf", -1, 0x1002, 2 }, { "error", -1, 0x1007, 2 }, { "type", -1, 0x1008, 2 },
    { "acceptconn", -1, 2, 2 }, { "nodelay", 6, 1, 2 }, { "ttl", 0, 7, 2 }, { "mttl", 0, 3, 2 }, { "mif", 0, 2, 4 },
    { "join", 0, 5, 8 }, { "leave", 0, 6, 8 }, { 0, 0, 0, 0 } };

#define NSOCK 16
#define WOULDBLOCK 10035
#define WM_SOCK (WM_USER + 1)

static SOCK so[NSOCK];
static DWORD outpos[NSOCK], inpos[NSOCK];       /* where in the pattern */
static WORD ev[NSOCK][24], everr[NSOCK][24];
static int nev[NSOCK];
static HFILE lf;
static HWND win;
static WPARAM asyncid;
static LPARAM asyncl;

/* ---- NetBIOS ---- */
typedef struct { BYTE cmd, ret, lsn, num; BYTE FAR *buf; WORD len; char call[16], name[16]; BYTE rto, sto; void FAR *post;
    BYTE lana, done, res[14]; } NCB5;
static NCB5 FAR *nb[16];                /* each with 8 KB behind it */
void FAR PASCAL NetBiosCall(void);
void submit(void FAR *n);
#pragma aux submit = "push si" "push di" "push bp" "call far ptr NetBiosCall" "pop bp" "pop di" "pop si" parm [es bx] modify [ax bx cx dx es];
static void nbname(LPSTR d, LPCSTR v)
{
    int i;
    for (i = 0; i < 16; i++) d[i] = ' ';
    d[15] = 0;
    for (i = 0; i < 16 && *v; i++) {
        if (*v == '<') {
            BYTE h = 0;
            for (v++; *v && *v != '>'; v++) h = (BYTE)(h * 16 + (*v <= '9' ? *v - '0' : (*v | 32) - 'a' + 10));
            d[*v && v[1] ? i : 15] = h;
            if (*v) v++;
        } else d[i] = *v++;
    }
}
static void nbshow(LPSTR b, LPCSTR n)
{
    int i, e;
    for (e = 15; e && n[e - 1] == ' '; e--) ;
    for (i = 0; i < e; i++) *b++ = n[i] > ' ' ? n[i] : '.';
    wsprintf(b, "<%02x>", (BYTE)n[15]);
}
static int asyncn;
#define WM_ASYNC (WM_USER + 2)
static int result(int r);
static DWORD patience = 5000;
static char script[24000], b[400], wsadata[512], data[8192];

/** @brief Text to the log. */
/* (written through: what comes before a hang is wanted most) */
static void commit(HFILE f);
#pragma aux commit = "mov ah, 68h" "int 21h" parm [bx] modify [ax];
static void out(LPCSTR s) { _lwrite(lf, s, lstrlen(s)); commit(lf); }
/** @brief Network order. */
static WORD swap(WORD v) { return (WORD)(v << 8 | v >> 8); }
/** @brief The pattern's byte at a place. */
static BYTE pat(DWORD i) { return (BYTE)(i ^ i >> 8 ^ i >> 13); }

/** @brief Messages meanwhile: what WSAAsyncSelect posts is kept. */
static void pump(void)
{
    MSG m;
    while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
}
/** @brief The window: a socket's event. */
LRESULT FAR PASCAL __export proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int i;
    if (m == WM_TIMER) {
        KillTimer(h, w);
        if (w == 2) { PostQuitMessage(7); return 0; }
        wsprintf(b, "(blocking %d, ", isblocking()); out(b);
        out("another call: "); result(s_listen(so[0], 1)); out(", cancel: "); result(cancelcall()); out(") ");
        return 0;
    }
    if (m == WM_ASYNC) { asyncid = w; asyncl = l; asyncn++; return 0; }
    if (m == WM_SOCK) {
        for (i = 0; i < NSOCK; i++) if (so[i] == (SOCK)w && nev[i] < 24) {
            ev[i][nev[i]] = LOWORD(l); everr[i][nev[i]++] = HIWORD(l);
        }
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/** @brief A number, decimal, hexadecimal with 0x, or negative; p past it. */
static long num(LPSTR FAR *p)
{
    long v = 0;
    int neg = 0;
    while (**p == ' ') ++*p;
    if (**p == '-') { neg = 1; ++*p; }
    if (**p == '0' && (*p)[1] == 'x')
        for (*p += 2; ; ++*p) {
            char c = **p;
            if (c >= '0' && c <= '9') v = v * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10;
            else return v;
        }
    while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return neg ? -v : v;
}
/** @brief A dotted address. */
static DWORD dotted(LPSTR p)
{
    BYTE a[4];
    int i;
    for (i = 0; i < 4; i++) { a[i] = (BYTE)num(&p); if (*p == '.') p++; }
    return *(DWORD FAR *)a;
}
/** @brief An address, to the log; ports a system picks are only "own". */
static void where(ADDR FAR *a)
{
    BYTE FAR *q = (BYTE FAR *)&a->addr;
    WORD port = swap(a->port);
    wsprintf(b, "family %d %d.%d.%d.%d ", a->family, q[0], q[1], q[2], q[3]); out(b);
    if (port >= 1025 && port <= 5000) out("picked"); else { wsprintf(b, "%u", port); out(b); }
}
/** @brief How a call went. @param r its result */
static int result(int r)
{
    if (r == -1) { wsprintf(b, "error %d", lasterr()); out(b); return 0; }
    out("ok"); return 1;
}
/** @brief Again? A call that would block, within the time. */
static int again(DWORD t0)
{
    if (lasterr() != WOULDBLOCK || GetTickCount() - t0 > patience) return 0;
    pump();
    return 1;
}

/** @brief How long it took, in seconds. */
static void took(DWORD t0) { wsprintf(b, " %lus", (GetTickCount() - t0 + 500) / 1000); out(b); }
/** @brief A computer's names and addresses. */
static void host(HOSTENT FAR *h)
{
    LPSTR FAR *p;
    if (!h) { result(-1); return; }
    out(h->name);
    for (p = h->aliases; *p; p++) { out(" ("); out(*p); out(")"); }
    for (p = h->list; *p; p++) {
        BYTE FAR *q = (BYTE FAR *)*p;
        wsprintf(b, " %d.%d.%d.%d", q[0], q[1], q[2], q[3]); out(b);
    }
}

/** @brief One line of the script. */
static void step(LPSTR s)
{
    static char copy[200];
    LPSTR w[6], p = copy;
    int n = 0, i, r, len, flags;
    SOCK k;
    DWORD t0 = GetTickCount(), v, want, got;
    ADDR a;
    if (*s == '#' || !*s) return;
    if (s[0] == 'n' && s[1] == 'b') {
        BOOL waits = s[2] == 'w';
        char t[40];
        NCB5 FAR *q;
        lstrcpyn(copy, s + (waits ? 4 : 3), sizeof copy);
        out(s); out(": ");
        i = (int)num(&p) & 15;
        if (!nb[i]) nb[i] = (NCB5 FAR *)GlobalLock(GlobalAlloc(GMEM_FIXED | GMEM_SHARE | GMEM_ZEROINIT, sizeof(NCB5) + 8192));
        q = nb[i];
        while (*p == ' ') p++;
        if (waits) {
            v = num(&p);
            while (q->done == 0xFF && GetTickCount() - t0 < v) pump();
            if (q->done == 0xFF) { out("still waits\r\n"); return; }
            /* (how long a status is Microsoft's VNBT does not say) */
            wsprintf(b, (q->cmd & 0x7F) == 0x33 ? "%02x lsn %d num %d" : "%02x lsn %d num %d len %u", q->done, q->lsn, q->num, q->len); out(b);
            nbshow(t, q->call); wsprintf(b, " call %s", (LPSTR)t); out(b);
            n = (q->cmd & 0x7F) >= 0x33 && (q->cmd & 0x7F) <= 0x34 ? 0 : q->len < 24 ? q->len : 24;
            if (q->done && q->done != 6) n = 0;
            if (n && q->buf) { out(" "); for (r = 0; r < n; r++) { wsprintf(b, "%02x", q->buf[r]); out(b); }
                for (v = r = 0; r < (int)q->len; r++) v = v * 31 + q->buf[r];
                wsprintf(b, " sum %08lx", v); out(b); }
            if ((q->cmd & 0x7F) == 0x33 && (!q->done || q->done == 6)) {        /* an adapter's status: its names */
                BYTE FAR *a = q->buf;
                wsprintf(b, " card %02x%02x%02x%02x%02x%02x %d names", a[0], a[1], a[2], a[3], a[4], a[5], *(WORD FAR *)(a + 58)); out(b);
                for (r = 0; r < (int)*(WORD FAR *)(a + 58) && r < 40; r++) {
                    nbshow(t, (LPSTR)a + 60 + 18 * r); wsprintf(b, "\r\n  %s %d %02x", (LPSTR)t, a[60 + 18 * r + 16], a[60 + 18 * r + 17]); out(b); }
            }
            if ((q->cmd & 0x7F) == 0x34 && (!q->done || q->done == 6)) {        /* sessions */
                BYTE FAR *a = q->buf;
                wsprintf(b, " name %d sess %d dg %d any %d", a[0], a[1], a[2], a[3]); out(b);
                for (r = 0; r < a[1] && 4 + 36 * r + 36 <= (int)q->len; r++) {
                    BYTE FAR *e = a + 4 + 36 * r;
                    nbshow(t, (LPSTR)e + 2); wsprintf(b, "\r\n  lsn %d state %d %s", e[0], e[1], (LPSTR)t); out(b);
                    nbshow(t, (LPSTR)e + 18); wsprintf(b, " with %s recv %d send %d", (LPSTR)t, e[34], e[35]); out(b); }
            }
            out("\r\n");
            return;
        }
        if (q->done == 0xFF && q->cmd) { out("in use\r\n"); return; }
        for (r = 0; r < sizeof *q; r++) ((char FAR *)q)[r] = 0;
        for (v = 0; *p && *p != ' '; p++) v = v * 16 + (*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10);
        q->cmd = (BYTE)(v | 0x80); q->lana = 2; q->buf = (BYTE FAR *)(q + 1);
        nbname(q->call, ""); nbname(q->name, "");
        flags = 0;
        while (*p) {
            LPSTR k2 = p, e;
            while (*p == ' ') { p++; k2 = p; }
            while (*p && *p != '=') p++;
            if (!*p) break;
            *p++ = 0; e = p;
            while (*p && *p != ' ') p++;
            if (*p) *p++ = 0;
            if (!lstrcmp(k2, "call")) { nbname(q->call, e); continue; }
            if (!lstrcmp(k2, "name")) { nbname(q->name, e); continue; }
            if (*e == 's') { e++; r = (int)num(&e) & 15; v = nb[r] ? (*k2 == 'l' ? nb[r]->lsn : nb[r]->num) : 0; } else v = num(&e);
            if (!lstrcmp(k2, "lana")) q->lana = (BYTE)v;
            if (!lstrcmp(k2, "lsn")) q->lsn = (BYTE)v;
            if (!lstrcmp(k2, "num")) q->num = (BYTE)v;
            if (!lstrcmp(k2, "n")) q->len = (WORD)v;
            if (!lstrcmp(k2, "rto")) q->rto = (BYTE)v;
            if (!lstrcmp(k2, "sto")) q->sto = (BYTE)v;
            if (!lstrcmp(k2, "fill")) flags = (int)v;
            if (!lstrcmp(k2, "wait")) q->cmd &= 0x7F;
            if (!lstrcmp(k2, "tgt") && nb[(int)v & 15]) q->buf = (BYTE FAR *)nb[(int)v & 15];
            if (!lstrcmp(k2, "n2")) { *(WORD FAR *)q->call = (WORD)v; *(void FAR * FAR *)(q->call + 2) = (BYTE FAR *)(q + 1) + 4096; }
        }
        if (q->buf == (BYTE FAR *)(q + 1)) for (r = 0; r < 8192; r++) q->buf[r] = (BYTE)(flags ? flags + r % 23 : 0);
        q->done = 0xFF;
        submit(q);
        if (!(q->cmd & 0x80) && q->done == 0xFF) q->done = q->ret;
        wsprintf(b, "%02x\r\n", q->ret); out(b);
        return;
    }
    if (s[0] == 'w' && s[1] == 'i' && s[2] == 'n' && s[3] == ' ') {
        UINT h = WinExec(s + 4, SW_SHOWNORMAL);
        out(s);
        if (h < 32) { wsprintf(b, ": not started, %u\r\n", h); out(b); return; }
        while (GetTickCount() - t0 < 120000 && GetModuleUsage((HINSTANCE)h)) pump();
        out(GetTickCount() - t0 < 120000 ? ": ended\r\n" : ": still there\r\n");
        return;
    }
    if (s[0] == 'd' && s[1] == 'o' && s[2] == 's' && s[3] == ' ') {
        /* (from a batch file, whose last act is a file that says so) */
        static char f[] = "C:\\WS2DOS.BAT", o[] = "C:\\WS2DOS.OUT", e[] = "C:\\WS2DOS.END";
        OFSTRUCT of;
        HFILE h;
        out(s); out(":\r\n");
        OpenFile(e, &of, OF_DELETE); OpenFile(o, &of, OF_DELETE);
        h = _lcreat(f, 0);
        wsprintf(b, "@ECHO OFF\r\n%s > %s\r\nECHO end > %s\r\n", (LPSTR)(s + 4), (LPSTR)o, (LPSTR)e);
        _lwrite(h, b, lstrlen(b)); _lclose(h);
        WinExec("COMMAND.COM /C C:\\WS2DOS.BAT", SW_SHOWNORMAL);
        while (GetTickCount() - t0 < 60000 && OpenFile(e, &of, OF_EXIST) == HFILE_ERROR) pump();
        for (t0 = GetTickCount(); GetTickCount() - t0 < 500; ) pump();
        h = _lopen(o, OF_READ);
        if (h == HFILE_ERROR) { out("nothing\r\n"); return; }
        while ((n = _lread(h, data, sizeof data)) > 0) _lwrite(lf, data, n);
        _lclose(h);
        return;
    }
    lstrcpyn(copy, s, sizeof copy);
    while (n < 6) {
        while (*p == ' ') p++;
        if (!*p) break;
        w[n++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
    }
    while (n < 6) w[n++] = "";
    p = w[1]; i = (int)num(&p) & (NSOCK - 1); k = so[i];
    out(s); out(": ");
    for (r = 0; r < sizeof a; r++) ((char *)&a)[r] = 0;
    a.family = 2; len = sizeof a;
    if (!lstrcmp(w[0], "socket")) {
        k = so[i] = s_socket(2, *w[2] == 't' ? 1 : *w[2] == 'u' ? 2 : 3, 0);
        outpos[i] = inpos[i] = 0; nev[i] = 0;
        if (result(k == 0xFFFF ? -1 : 0)) { v = 1; s_ioctl(k, 0x8004667EL, &v); }
    } else if (!lstrcmp(w[0], "bind") || !lstrcmp(w[0], "connect")) {
        a.addr = dotted(w[2]); p = w[3]; a.port = swap((WORD)num(&p));
        if (*w[0] == 'b') result(s_bind(k, &a, sizeof a));
        else {
            r = s_connect(k, &a, sizeof a);
            if (r == -1 && lasterr() == WOULDBLOCK) {
                /* (until it is writable, or has an error) */
                out("waits, ");
                for (;;) {
                    int e = 0, el = 2;
                    r = s_peer(k, &a, &len);
                    if (r != -1) break;
                    s_getopt(k, -1, 0x1007, &e, &el);
                    if (e) { wsprintf(b, "error %d", e); out(b); r = -2; break; }
                    if (GetTickCount() - t0 > patience) { out("nothing"); r = -2; break; }
                    pump(); len = sizeof a;
                }
                if (r != -2) out("ok");
            } else result(r);
        }
    } else if (!lstrcmp(w[0], "listen")) { p = w[2]; result(s_listen(k, (int)num(&p))); }
    else if (!lstrcmp(w[0], "accept")) {
        int j;
        p = w[2]; j = (int)num(&p) & (NSOCK - 1);
        do so[j] = s_accept(k, &a, &len); while (so[j] == 0xFFFF && again(t0));
        outpos[j] = inpos[j] = 0; nev[j] = 0;
        if (result(so[j] == 0xFFFF ? -1 : 0)) { out(", "); where(&a); v = 1; s_ioctl(so[j], 0x8004667EL, &v); }
    } else if (!lstrcmp(w[0], "shutdown")) { p = w[2]; result(s_shutdown(k, (int)num(&p))); }
    else if (!lstrcmp(w[0], "close")) { result(s_close(k)); so[i] = 0xFFFF; }
    else if (!lstrcmp(w[0], "send") || !lstrcmp(w[0], "fill")) {
        p = w[2]; want = num(&p); flags = !lstrcmp(w[3], "oob"); r = 0;
        for (got = 0; got < want; ) {
            len = (int)(want - got > sizeof data ? sizeof data : want - got);
            for (r = 0; r < len; r++) data[r] = pat(outpos[i] + r);
            r = s_send(k, data, len, flags);
            if (r == -1) { if (again(t0)) continue; break; }
            got += r; outpos[i] += r; t0 = GetTickCount();
        }
        wsprintf(b, "%lu bytes", got); out(b);
        if (r == -1) { out(", "); result(-1); }
        if (want == 0) { out(", "); result(s_send(k, data, 0, flags)); }
    } else if (!lstrcmp(w[0], "recv")) {
        int peek = !lstrcmp(w[3], "peek"), bad = 0;
        p = w[2]; want = num(&p); flags = !lstrcmp(w[3], "oob") ? 1 : peek ? 2 : 0; r = 1;
        for (got = 0; got < want; ) {
            len = (int)(want - got > sizeof data ? sizeof data : want - got);
            r = s_recv(k, data, len, flags);
            if (r == -1 && again(t0)) continue;
            if (r <= 0) break;
            if (!(flags & 1)) for (n = 0; n < r; n++) if ((BYTE)data[n] != pat(inpos[i] + n)) bad++;
            if (peek) { wsprintf(b, "%d seen", r); out(b); if (bad) out(" WRONG"); out("\r\n"); return; }
            inpos[i] += r;              /* (urgent bytes are part of the pattern too) */
            got += r; t0 = GetTickCount();
        }
        wsprintf(b, "%lu bytes", got); out(b);
        if (flags & 1 && got) { wsprintf(b, " (%02x)", (BYTE)data[0]); out(b); }
        if (bad) { wsprintf(b, ", %d WRONG", bad); out(b); }
        if (r == 0) out(", closed"); else if (r == -1) { out(", "); result(-1); }
    } else if (!lstrcmp(w[0], "sendto")) {
        p = w[2]; len = (int)num(&p); a.addr = dotted(w[3]); p = w[4]; a.port = swap((WORD)num(&p));
        for (n = 0; n < len && n < sizeof data; n++) data[n] = pat(n);
        r = s_sendto(k, data, len, 0, &a, sizeof a);
        if (r == -1) result(r); else { wsprintf(b, "%d", r); out(b); }
    } else if (!lstrcmp(w[0], "recvfrom")) {
        int bad = 0;
        p = w[2]; n = (int)num(&p);
        do r = s_recvfrom(k, data, n, !lstrcmp(w[3], "peek") ? 2 : 0, &a, &len); while (r == -1 && again(t0));
        if (r == -1) result(r);
        else {
            for (n = 0; n < r; n++) if ((BYTE)data[n] != pat(n)) bad++;
            wsprintf(b, "%d%s from ", r, (LPSTR)(bad ? " WRONG" : "")); out(b); where(&a);
        }
    } else if (!lstrcmp(w[0], "opt") || !lstrcmp(w[0], "getopt")) {
        long o[2];
        for (n = 0; opts[n].nm && lstrcmp(opts[n].nm, w[2]); n++) ;
        if (!opts[n].nm) { out("?\r\n"); return; }
        o[0] = o[1] = 0; len = opts[n].size;
        if (*w[0] == 'o') {
            if (len == 8) { o[0] = dotted(w[3]); o[1] = dotted(w[4]); }
            else if (opts[n].level == 0 && len == 4) o[0] = dotted(w[3]);
            else { p = w[3]; o[0] = num(&p); p = w[4]; ((WORD *)o)[1] = (WORD)num(&p); }
            result(s_setopt(k, opts[n].level, opts[n].opt, o, len));
        } else if (result(s_getopt(k, opts[n].level, opts[n].opt, o, &len))) {
            wsprintf(b, " %lu (%d bytes)", o[0], len); out(b);
        }
    } else if (!lstrcmp(w[0], "name") || !lstrcmp(w[0], "peer")) {
        if (result((*w[0] == 'n' ? s_name : s_peer)(k, &a, &len))) { out(", "); where(&a); }
    } else if (!lstrcmp(w[0], "avail") || !lstrcmp(w[0], "mark")) {
        v = 0;
        if (result(s_ioctl(k, *w[0] == 'a' ? 0x4004667FL : 0x40047307L, &v))) { wsprintf(b, " %lu", v); out(b); }
    } else if (!lstrcmp(w[0], "async")) { p = w[2]; result(s_async(k, win, WM_SOCK, num(&p))); }
    else if (!lstrcmp(w[0], "events")) {
        static char *nm[] = { "read", "write", "oob", "accept", "connect", "close" };
        for (i = 0; i < NSOCK; i++) if (nev[i]) {
            wsprintf(b, "\r\n  %d:", i); out(b);
            for (n = 0; n < nev[i]; n++) {
                for (r = 0; r < 6; r++) if (ev[i][n] & 1 << r) { out(" "); out(nm[r]); }
                if (everr[i][n]) { wsprintf(b, "(%u)", everr[i][n]); out(b); }
            }
            nev[i] = 0;
        }
    } else if (!lstrcmp(w[0], "wait")) { p = w[1]; patience = num(&p); out("ok"); }
    else if (!lstrcmp(w[0], "sleep")) { p = w[1]; v = num(&p); while (GetTickCount() - t0 < v) pump(); out("ok"); }
    else if (!lstrcmp(w[0], "block")) { v = *w[2] != '1'; result(s_ioctl(k, 0x8004667EL, &v)); }
    else if (!lstrcmp(w[0], "brecv")) {
        p = w[2]; r = s_recv(k, data, (int)num(&p), 0);
        if (r == -1) result(r); else { wsprintf(b, "%d", r); out(b); inpos[i] += r; }
        took(t0);
    } else if (!lstrcmp(w[0], "baccept")) {
        p = w[2]; n = (int)num(&p) & (NSOCK - 1); len = sizeof a;
        so[n] = s_accept(k, &a, &len); result(so[n] == 0xFFFF ? -1 : 0); took(t0);
        outpos[n] = inpos[n] = 0; nev[n] = 0;
    } else if (!lstrcmp(w[0], "cancel") || !lstrcmp(w[0], "quit")) {
        p = w[1]; SetTimer(win, *w[0] == 'q' ? 2 : 1, (UINT)num(&p), 0); out("ok");
    } else if (!lstrcmp(w[0], "quitted")) {
        MSG m;
        out(PeekMessage(&m, 0, WM_QUIT, WM_QUIT, PM_REMOVE) || PeekMessage(&m, 0, 0, 0, PM_REMOVE) && m.message == WM_QUIT ? "yes" : "no");
    } else if (!lstrcmp(w[0], "select")) {
        WORD set[2];
        long tv[2];
        set[0] = 1; set[1] = k; p = w[1]; if (num(&p) == 99) set[0] = 0;
        p = w[3]; v = num(&p); tv[0] = v / 1000; tv[1] = v % 1000 * 1000;
        r = s_select(0, *w[2] == 'r' ? set : 0, *w[2] == 'w' ? set : 0, *w[2] == 'x' ? set : 0, tv);
        if (r == -1) result(r); else { wsprintf(b, "%d, left %d", r, set[0]); out(b); }
        took(t0);
    } else if (!lstrcmp(w[0], "host")) { host(byname(w[1])); took(t0); }
    else if (!lstrcmp(w[0], "addr")) { v = dotted(w[1]); host(byaddr(&v, 4, 2)); took(t0); }
    else if (!lstrcmp(w[0], "hname")) { p = w[1]; len = *p ? (int)num(&p) : 200; if (result(hname(data, len))) { out(" "); out(data); } }
    else if (*w[0] == 'a' && (!lstrcmp(w[0], "ahost") || !lstrcmp(w[0], "aaddr") || !lstrcmp(w[0], "aserv") || !lstrcmp(w[0], "aport")
             || !lstrcmp(w[0], "aproto") || !lstrcmp(w[0], "acancel"))) {
        HANDLE h;
        for (n = 0; n < 1000; n++) data[n] = 0x55;
        asyncn = 0; v = dotted(w[1]); p = w[1];
        if (w[0][1] == 'c') {
            h = a_name(win, WM_ASYNC, w[1], data, 1000);
            result(a_cancel(h)); out(", again: "); result(a_cancel(h));
        } else if (w[0][1] == 'h') { p = w[2]; h = a_name(win, WM_ASYNC, w[1], data, (int)num(&p)); }
        else if (w[0][1] == 'a') { p = w[2]; h = a_addr(win, WM_ASYNC, &v, 4, 2, data, (int)num(&p)); }
        else if (w[0][1] == 's') { p = w[3]; h = a_serv(win, WM_ASYNC, w[1], w[2], data, (int)num(&p)); }
        else if (w[0][2] == 'o') { WORD port = swap((WORD)num(&p)); p = w[3]; h = a_port(win, WM_ASYNC, port, w[2], data, (int)num(&p)); }
        else { p = w[2]; h = a_proto(win, WM_ASYNC, w[1], data, (int)num(&p)); }
        if (!h) result(-1);
        else {
            while (!asyncn && GetTickCount() - t0 < (w[0][1] == 'c' ? 3000 : 70000)) pump();
            if (!asyncn) out(", no message");
            else {
                wsprintf(b, "message%s, needs %u, error %u ", (LPSTR)(asyncid == (WPARAM)h ? "" : " of another"),
                         HIWORD(asyncl) && HIWORD(asyncl) != 10055 ? 0 : LOWORD(asyncl), HIWORD(asyncl)); out(b);
                if (!HIWORD(asyncl)) {
                    if (w[0][1] == 'h' || w[0][2] == 'a' || w[0][1] == 'a') host((HOSTENT FAR *)(LPSTR)data);
                    else {
                        LPSTR FAR *al;
                        out(*(LPSTR FAR *)data);
                        wsprintf(b, " %u", w[0][2] == 'r' ? *(WORD FAR *)(data + 8) : swap(*(WORD FAR *)(data + 8))); out(b);
                        for (al = *(LPSTR FAR *FAR *)(data + 4); *al; al++) { out(" "); out(*al); }
                        if (w[0][2] != 'r') { out("/"); out(*(LPSTR FAR *)(data + 10)); }
                    }
                }
            }
        }
    } else if (!lstrcmp(w[0], "inet")) {
        LPSTR t = s + 5;
        v = toaddr(t); wsprintf(b, "%08lx %08lx %s", v, tonet(t), totext(v)); out(b);
    } else if (!lstrcmp(w[0], "versions")) {
        static WORD vs[] = { 0, 0x100, 1, 0x101 };
        for (n = 0; n < 4; n++) { wsprintf(b, " %04x: %d", vs[n], r = startup(vs[n], wsadata)); out(b); if (!r) cleanup(); }
    } else if (!lstrcmp(w[0], "ctl")) {
        DWORD in[9], il = 36, ol = sizeof data;
        for (n = 0; n < 9; n++) in[n] = 0;
        in[0] = 0x301; in[2] = 0x200; in[3] = 0x100; in[4] = 0x102;
        v = control(6, 0, in, &il, data, &ol); wsprintf(b, "%ld, %ld bytes; ", v, ol); out(b);
        in[0] = 77; ol = sizeof data; v = control(6, 0, in, &il, data, &ol); wsprintf(b, "%ld; ", v); out(b);
        v = control(6, 9, in, &il, data, &ol); wsprintf(b, "%ld", v); out(b);
    } else if (!lstrcmp(w[0], "startup")) { wsprintf(b, "%d", startup(0x0101, wsadata)); out(b); }
    else out("?");
    out("\r\n");
    _lclose(lf);                /* (kept if Windows stops) */
    lf = _lopen("C:\\WS2.LOG", OF_WRITE);
    _llseek(lf, 0, 2);
}

/** @brief The script, line by line. @return 0 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static WNDCLASS wc;
    HINSTANCE ws;
    HFILE f;
    char *p, *e;
    int n;
    (void)prev; (void)cmd; (void)show;
    lf = _lcreat("C:\\WS2.LOG", 0);
    f = _lopen("C:\\WS2.TXT", OF_READ);
    n = f == HFILE_ERROR ? 0 : _lread(f, script, sizeof script - 1);
    script[n > 0 ? n : 0] = 0;
    _lclose(f);
    wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = "WS2";
    RegisterClass(&wc);
    win = CreateWindow("WS2", "WS2", WS_OVERLAPPED, 0, 0, 10, 10, 0, 0, inst, 0);
    for (n = 0; n < NSOCK; n++) so[n] = 0xFFFF;
    ws = LoadLibrary("WINSOCK.DLL");
    if (ws < HINSTANCE_ERROR) { out("no WINSOCK.DLL\r\n"); goto end; }
    for (n = 0; procs[n].ord; n++) *procs[n].p = GetProcAddress(ws, MAKEINTRESOURCE(procs[n].ord));
    if ((n = startup(0x0101, wsadata)) != 0) { wsprintf(b, "WSAStartup %d\r\n", n); out(b); goto end; }
    for (p = script; *p; p = e) {
        for (e = p; *e && *e != '\r' && *e != '\n'; e++) ;
        while (*e == '\r' || *e == '\n') *e++ = 0;
        step(p);
    }
    cleanup();
    out("end\r\n");
end:
    _lclose(lf);
    ExitWindows(0, 0);
    return 0;
}
