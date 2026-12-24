/**
 * @file ws1.c
 * @brief WS1.EXE, a test program: Windows Sockets' name tables (HOSTS,
 * NETWORKS, PROTOCOL, SERVICES; LMHOSTS by way of NetBIOS over TCP/IP)
 * asked by a script through whatever WINSOCK.DLL there is (Microsoft's
 * TCP/IP-32's: tests/wsdb.sh, ARCHITECTURE.md 12.32).
 *
 * Reads C:\WS1.TXT, one call a line; writes C:\WS1.LOG, the line and the
 * answer: name, number, aliases, or the error. At the end Windows ends.
 *
 *   serv NAME PROTO|-    getservbyname      port N PROTO|-   getservbyport
 *   proto NAME           getprotobyname     pnum N           getprotobynumber
 *   net NAME             getnetbyname (TCP/IP-32's own, ordinal 1101)
 *   host NAME            gethostbyname      addr A.B.C.D     gethostbyaddr
 *   ports LO HI PROTO    the ports there are services for
 *   pnums                every protocol there is
 *   sleep MS
 */
#include <windows.h>

typedef struct { LPSTR name; LPSTR FAR *aliases; short a, b; LPSTR FAR *list; } ENT;    /* hostent */
typedef struct { LPSTR name; LPSTR FAR *aliases; short port; LPSTR proto; } SERVENT;
typedef struct { LPSTR name; LPSTR FAR *aliases; short number; } PROTOENT;
typedef struct { LPSTR name; LPSTR FAR *aliases; short type; DWORD net; } NETENT;

static int (FAR PASCAL *startup)(WORD, LPVOID);
static int (FAR PASCAL *cleanup)(void);
static int (FAR PASCAL *lasterr)(void);
static SERVENT FAR *(FAR PASCAL *servbyname)(LPCSTR, LPCSTR);
static SERVENT FAR *(FAR PASCAL *servbyport)(int, LPCSTR);
static PROTOENT FAR *(FAR PASCAL *protobyname)(LPCSTR);
static PROTOENT FAR *(FAR PASCAL *protobynumber)(int);
static NETENT FAR *(FAR PASCAL *netbyname)(LPCSTR);
static ENT FAR *(FAR PASCAL *hostbyname)(LPCSTR);
static ENT FAR *(FAR PASCAL *hostbyaddr)(LPCSTR, int, int);

static HFILE lf;
static char script[16000], b[600], wsadata[512];

/** @brief Text to the log. */
static void out(LPCSTR s) { _lwrite(lf, s, lstrlen(s)); }

/** @brief Aliases, then the line's end. */
static void aliases(LPSTR FAR *a)
{
    for (; a && *a; a++) { out(" "); out(*a); }
    out("\r\n");
}
/** @brief No answer: the error. */
static void none(void) { wsprintf(b, "error %d\r\n", lasterr()); out(b); }
/** @brief Network order. */
static WORD swap(WORD v) { return (WORD)(v << 8 | v >> 8); }

static void serv(SERVENT FAR *s)
{
    if (!s) { none(); return; }
    wsprintf(b, "%s %u/%s", s->name, swap(s->port), s->proto);
    out(b); aliases(s->aliases);
}
static void prot(PROTOENT FAR *p)
{
    if (!p) { none(); return; }
    wsprintf(b, "%s %d", p->name, p->number);
    out(b); aliases(p->aliases);
}
static void host(ENT FAR *h)
{
    LPSTR FAR *l;
    if (!h) { none(); return; }
    out(h->name);
    for (l = h->list; *l; l++) {
        BYTE FAR *a = (BYTE FAR *)*l;
        wsprintf(b, " %d.%d.%d.%d", a[0], a[1], a[2], a[3]); out(b);
    }
    aliases(h->aliases);
}

/** @brief A decimal number; p past it. */
static long num(LPSTR FAR *p)
{
    long v = 0;
    while (**p == ' ') ++*p;
    while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return v;
}

/** @brief One line. @param s it @param w its words */
static void step(LPSTR s)
{
    static char copy[200];
    LPSTR w[4];
    int n = 0;
    LPSTR p = copy, pr;
    lstrcpyn(copy, s, sizeof copy);
    while (n < 4) {
        while (*p == ' ') p++;
        if (!*p) break;
        w[n++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
    }
    while (n < 4) w[n++] = "";
    out(s); out(": ");
    pr = lstrcmp(w[2], "-") ? w[2] : NULL;
    if (!lstrcmp(w[0], "serv")) serv(servbyname(w[1], pr));
    else if (!lstrcmp(w[0], "port")) { p = w[1]; serv(servbyport((int)swap((WORD)num(&p)), pr)); }
    else if (!lstrcmp(w[0], "proto")) prot(protobyname(w[1]));
    else if (!lstrcmp(w[0], "pnum")) { p = w[1]; prot(protobynumber((int)num(&p))); }
    else if (!lstrcmp(w[0], "host")) host(hostbyname(w[1]));
    else if (!lstrcmp(w[0], "addr")) {
        BYTE a[4]; int i;
        p = w[1];
        for (i = 0; i < 4; i++) { a[i] = (BYTE)num(&p); if (*p == '.') p++; }
        host(hostbyaddr((LPCSTR)a, 4, 2));
    } else if (!lstrcmp(w[0], "net")) {
        NETENT FAR *e = netbyname ? netbyname(w[1]) : NULL;
        if (!e) none();
        else { wsprintf(b, "%s %08lx type %d", e->name, e->net, e->type); out(b); aliases(e->aliases); }
    } else if (!lstrcmp(w[0], "ports")) {
        WORD i, hi;
        MSG m;
        p = w[2]; hi = (WORD)num(&p); p = w[1];
        pr = lstrcmp(w[3], "-") ? w[3] : NULL;
        out("\r\n");
        for (i = (WORD)num(&p); i <= hi; i++) {
            SERVENT FAR *e = servbyport((int)swap(i), pr);
            if (e) { out("  "); serv(e); }
            if (!(i & 63)) while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
        }
    } else if (!lstrcmp(w[0], "pnums")) {
        int i;
        out("\r\n");
        for (i = 0; i < 256; i++) { PROTOENT FAR *e = protobynumber(i); if (e) { out("  "); prot(e); } }
    } else if (!lstrcmp(w[0], "sleep")) {
        DWORD t = GetTickCount(), ms;
        MSG m;
        p = w[1]; ms = num(&p);
        while (GetTickCount() - t < ms) if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
        out("ok\r\n");
    } else out("?\r\n");
    _lclose(lf);                /* (kept if Windows stops) */
    lf = _lopen("C:\\WS1.LOG", OF_WRITE);
    _llseek(lf, 0, 2);
}

/** @brief The script, line by line. @return 0 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HINSTANCE ws;
    HFILE f;
    char *p, *e;
    int n, r;
    (void)inst; (void)prev; (void)cmd; (void)show;
    lf = _lcreat("C:\\WS1.LOG", 0);
    f = _lopen("C:\\WS1.TXT", OF_READ);
    n = f == HFILE_ERROR ? 0 : _lread(f, script, sizeof script - 1);
    script[n > 0 ? n : 0] = 0;
    _lclose(f);
    ws = LoadLibrary("WINSOCK.DLL");
    if (ws < HINSTANCE_ERROR) { out("no WINSOCK.DLL\r\n"); goto end; }
    *(FARPROC *)&startup = GetProcAddress(ws, MAKEINTRESOURCE(115));
    *(FARPROC *)&cleanup = GetProcAddress(ws, MAKEINTRESOURCE(116));
    *(FARPROC *)&lasterr = GetProcAddress(ws, MAKEINTRESOURCE(111));
    *(FARPROC *)&servbyname = GetProcAddress(ws, MAKEINTRESOURCE(55));
    *(FARPROC *)&servbyport = GetProcAddress(ws, MAKEINTRESOURCE(56));
    *(FARPROC *)&protobyname = GetProcAddress(ws, MAKEINTRESOURCE(53));
    *(FARPROC *)&protobynumber = GetProcAddress(ws, MAKEINTRESOURCE(54));
    *(FARPROC *)&hostbyname = GetProcAddress(ws, MAKEINTRESOURCE(52));
    *(FARPROC *)&hostbyaddr = GetProcAddress(ws, MAKEINTRESOURCE(51));
    *(FARPROC *)&netbyname = GetProcAddress(ws, MAKEINTRESOURCE(1101));
    r = startup(0x0101, wsadata);
    if (r) { wsprintf(b, "WSAStartup %d\r\n", r); out(b); goto end; }
    for (p = script; *p; p = e) {
        for (e = p; *e && *e != '\r' && *e != '\n'; e++) ;
        while (*e == '\r' || *e == '\n') *e++ = 0;
        if (*p && *p != ';') step(p);
    }
    cleanup();
end:
    out("end\r\n");
    _lclose(lf);
    ExitWindows(0, 0);
    return 0;
}
