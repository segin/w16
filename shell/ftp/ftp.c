/**
 * @file ftp.c
 * @brief w16's FTP.EXE: files to and from other computers, by commands typed
 * in a window or read from a file (ARCHITECTURE.md 15.24). Written from RFC
 * 959 and a specification of what that of Microsoft TCP/IP-32 3.11b does and
 * says; what is different on purpose is listed there.
 *
 * It runs like a program for a terminal: Windows Sockets' calls wait, and
 * the window's messages go on meanwhile (its blocking hook). Ctrl+C or
 * closing the window cancels the call that waits.
 */
#include <windows.h>
#include <direct.h>
#include <dos.h>
#include <stdlib.h>
#include <string.h>
#include "con.h"

/* ---- Windows Sockets (the ordinals: ftp.lnk) ---- */
typedef WORD SOCK;
#define NOSOCK 0xFFFF
typedef struct { short family; WORD port; DWORD ip; char zero[8]; } ADDR;
typedef struct { LPSTR name; LPSTR FAR *aliases; short type, length; DWORD FAR * FAR *list; } HOSTENT;
typedef struct { WORD count; SOCK s[2]; } SET;
SOCK FAR PASCAL ACCEPT(SOCK, ADDR FAR *, int FAR *);
int FAR PASCAL BIND(SOCK, ADDR FAR *, int);
int FAR PASCAL CLOSESOCKET(SOCK);
int FAR PASCAL CONNECT(SOCK, ADDR FAR *, int);
int FAR PASCAL GETSOCKNAME(SOCK, ADDR FAR *, int FAR *);
int FAR PASCAL LISTEN(SOCK, int);
int FAR PASCAL RECV(SOCK, LPSTR, int, int);
int FAR PASCAL SELECT(int, SET FAR *, SET FAR *, SET FAR *, void FAR *);
int FAR PASCAL SEND(SOCK, LPCSTR, int, int);
int FAR PASCAL SETSOCKOPT(SOCK, int, int, LPCSTR, int);
int FAR PASCAL SHUTDOWN(SOCK, int);
SOCK FAR PASCAL SOCKET(int, int, int);
DWORD FAR PASCAL INET_ADDR(LPCSTR);
HOSTENT FAR * FAR PASCAL GETHOSTBYNAME(LPCSTR);
int FAR PASCAL WSASTARTUP(WORD, LPSTR);
int FAR PASCAL WSACLEANUP(void);
int FAR PASCAL WSAGETLASTERROR(void);
int FAR PASCAL WSACANCELBLOCKINGCALL(void);
BOOL FAR PASCAL WSAISBLOCKING(void);
#define swap(v) ((WORD)((WORD)(v) << 8 | (WORD)(v) >> 8))

/* ---- the state ---- */
#define LINE 512
static SOCK ctl = NOSOCK, data = NOSOCK;
static ADDR server;
static char host[128];
static BOOL verbose = TRUE, bell, debug, trace, hash, globbing = TRUE, interactive = TRUE, autologin = TRUE, passive;
static char type = 'A';                 /* TYPE: A, I or L */
static char sent;                       /* what the server was told last */
static HFILE script = HFILE_ERROR;
static char answer[LINE];               /* the reply's last line */
static int code;
static BYTE cbuf[1024];                 /* the control connection's bytes */
static int cn, cat;
static char start[80];                  /* the directory at the start */
static BYTE buf[4096];
static BOOL leaving;

static char line[LINE], *argv[64];
static int argc;

static const char *onoff(BOOL b) { return b ? "On" : "Off"; }
#define S(p) ((LPCSTR)(p))
static BOOL over(void) { return con_closing || con_stop; }

/* ---- errors ---- */

static void why(const char *what)
{
    static const struct { int e; const char *s; } t[] = { { 10004, "stopped" }, { 10050, "the network is not working" },
        { 10051, "there is no way to that network" }, { 10053, "the connection was given up" }, { 10054, "the other computer cut the connection off" },
        { 10055, "no memory left for the network" }, { 10060, "the other computer does not answer" }, { 10061, "the other computer refuses the connection" },
        { 10065, "there is no way to that computer" }, { 0, 0 } };
    int e = WSAGETLASTERROR(), i;
    for (i = 0; t[i].e && t[i].e != e; i++) ;
    if (t[i].e) con_print("%s: %s.\n", S(what), S(t[i].s)); else con_print("%s: Windows Sockets error %d.\n", S(what), e);
}
static void stop(void) { if (WSAISBLOCKING()) WSACANCELBLOCKINGCALL(); }

/* ---- lines typed, or a script's ---- */

/** @brief A line. @return its length, -1: the end */
static int getline(char *b, int size, BOOL echo)
{
    int n = 0;
    char c;
    if (script == HFILE_ERROR) return con_gets(b, size, echo);
    con_yield();
    if (con_closing) return -1;
    while (_lread(script, &c, 1) == 1) {
        if (c == '\n' || c == 26) { b[n] = 0; if (echo) con_print("%s\n", S(b)); return n; }
        if (c != '\r' && n < size - 1) b[n++] = c;
    }
    b[n] = 0;
    if (n) { if (echo) con_print("%s\n", S(b)); return n; }
    return -1;
}
/** @brief The line's words; "..." is one. */
static void words(char *p)
{
    argc = 0;
    while (argc < 63) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') { argv[argc++] = ++p; while (*p && *p != '"') p++; }
        else { argv[argc++] = p; while (*p && *p != ' ' && *p != '\t') p++; }
        if (*p) *p++ = 0;
    }
    argv[argc] = 0;
}
/** @brief A command's missing words are asked for. @return FALSE: none given */
static BOOL need(int n, const char *ask)
{
    static char more[2][200];
    if (argc >= n) return TRUE;
    con_print("%s", S(ask));
    if (getline(more[n & 1], sizeof more[0], TRUE) <= 0) { con_print("usage: %s %s\n", S(argv[0]), S(ask)); return FALSE; }
    {
        char *keep[3];
        int i, k = argc < 3 ? argc : 3;
        for (i = 0; i < k; i++) keep[i] = argv[i];
        words(more[n & 1]);
        for (i = argc < 60 ? argc : 60; i >= 0; i--) argv[i + k] = argv[i];
        for (i = 0; i < k; i++) argv[i] = keep[i];
        argc += k;
    }
    return argc >= n;
}

/* ---- the control connection ---- */

static void lost(void)
{
    if (ctl != NOSOCK) CLOSESOCKET(ctl);
    if (data != NOSOCK) CLOSESOCKET(data);
    ctl = data = NOSOCK; cn = cat = 0; sent = 0;
    SetWindowText(con, "FTP");
}
static int control(void)
{
    if (cat == cn) {
        cat = 0;
        cn = RECV(ctl, (LPSTR)cbuf, sizeof cbuf, 0);
        if (cn <= 0) {
            BOOL cut = cn < 0;
            cn = 0;
            if (cut && WSAGETLASTERROR() == 10004) return -2;
            if (cut) why("ftp"); else con_print("Connection closed by remote host.\n");
            return -1;
        }
    }
    return cbuf[cat++];
}
/** @brief The server's reply, all lines of it. @return its first digit, 0:
 *         the connection is gone */
static int reply(void)
{
    int c, n, whole = 0;
    if (ctl == NOSOCK) return 0;
    for (;;) {
        n = 0;
        while ((c = control()) >= 0 && c != '\n') if (c != '\r' && n < LINE - 1) {
            if (c == 255) { control(); control(); continue; }   /* (telnet's options: not for us) */
            answer[n++] = (char)c;
        }
        if (c < 0) { if (c == -2 && !con_closing) con_print("The server did not finish its answer: disconnected.\n"); lost(); code = 0; return 0; }
        answer[n] = 0;
        code = answer[0] >= '1' && answer[0] <= '5' && answer[1] >= '0' && answer[1] <= '9' && answer[2] >= '0' && answer[2] <= '9' ? atoi(answer) : 0;
        if (verbose || answer[0] == '5' && code) con_print("%s\n", S(answer));
        if (!whole) { if (answer[3] != '-' || !code) break; whole = code; }
        else if (code == whole && answer[3] == ' ') break;
    }
    if (code == 421) { lost(); return 0; }
    return code / 100;
}
/** @brief A command to the server. @return the reply's first digit */
static int command(const char *verb, const char *arg)
{
    static char b[LINE + 8];
    int n, k, m;
    if (ctl == NOSOCK) { con_print("Not connected.\n"); return 0; }
    n = wsprintf(b, arg && *arg ? "%s %s" : "%s", S(verb), S(arg ? arg : ""));
    if (debug) con_print("---> %s\n", !strcmp(verb, "PASS") ? S("PASS ********") : S(b));
    b[n++] = '\r'; b[n++] = '\n';
    for (k = 0; k < n; k += m) if ((m = SEND(ctl, b + k, n - k, 0)) <= 0) { why("ftp"); lost(); return 0; }
    con_stop = FALSE;                   /* (the answer is waited for, even after Ctrl+C before) */
    return reply();
}
/** @brief TYPE, if the server has another one now. */
static BOOL settype(char t)
{
    char b[4];
    if (sent == t) return TRUE;
    b[0] = t; b[1] = 0;
    if (t == 'L') strcpy(b, "L 8");
    if (command("TYPE", b) != 2) return FALSE;
    sent = t;
    return TRUE;
}

/* ---- data connections ---- */

/** @brief Get ready for data. @return FALSE: it does not work */
static BOOL ready(void)
{
    ADDR a;
    int n = sizeof a, yes = 1, v[6], i;
    char b[40], *p;
    DWORD ip;
    WORD port;
    data = SOCKET(2, 1, 0);
    if (data == NOSOCK) { why("ftp: socket"); return FALSE; }
    if (passive) {
        if (command("PASV", 0) != 2) goto bad;
        for (p = answer + 4; *p && (*p < '0' || *p > '9'); p++) ;
        for (i = 0; i < 6; i++) { v[i] = atoi(p); while (*p >= '0' && *p <= '9') p++; if (*p) p++; }
        a = server;                     /* (the address is the server's, whatever it says) */
        a.port = (WORD)(v[5] << 8 | v[4]);
        if (!a.port || CONNECT(data, &a, sizeof a)) { why("ftp: connect"); goto bad; }
        return TRUE;
    }
    if (GETSOCKNAME(ctl, &a, &n)) { why("ftp: getsockname"); goto bad; }
    ip = a.ip; a.port = 0;
    SETSOCKOPT(data, 0xFFFF, 4, (LPCSTR)&yes, sizeof yes);
    if (BIND(data, &a, sizeof a) || LISTEN(data, 1) || GETSOCKNAME(data, &a, &n)) { why("ftp: bind"); goto bad; }
    port = a.port;
    wsprintf(b, "%d,%d,%d,%d,%d,%d", LOBYTE(LOWORD(ip)), HIBYTE(LOWORD(ip)), LOBYTE(HIWORD(ip)), HIBYTE(HIWORD(ip)), LOBYTE(port), HIBYTE(port));
    if (command("PORT", b) == 2) return TRUE;
    if (code == 500 || code == 501 || code == 502 || code == 425) con_print("(\"passive\" may help here.)\n");
bad:
    if (data != NOSOCK) CLOSESOCKET(data);
    data = NOSOCK;
    return FALSE;
}
/** @brief The server's call for data. The control connection is looked at
 *         too: it may say that there will be none. */
static BOOL called(void)
{
    SET r;
    SOCK s;
    if (passive) return TRUE;
    for (;;) {
        r.count = 2; r.s[0] = data; r.s[1] = ctl;
        if (SELECT(0, &r, NULL, NULL, NULL) <= 0) { if (WSAGETLASTERROR() != 10004) why("ftp: accept"); return FALSE; }
        if (r.s[0] == data) break;      /* (it comes first in the set) */
        return FALSE;                   /* the final answer already */
    }
    s = ACCEPT(data, NULL, NULL);
    if (s == NOSOCK) { why("ftp: accept"); return FALSE; }
    CLOSESOCKET(data);
    data = s;
    return TRUE;
}
/** @brief Bytes per time, and hash marks. */
static DWORD began, marks;
static int markcol;
static void mark(DWORD total)
{
    while (hash && total - marks >= 2048) {
        con_write("#", 1); marks += 2048;
        if (++markcol >= con_width() - 1) { con_write("\n", 1); markcol = 0; }
    }
}
/** @brief The last line of marks ends. */
static void marked(void) { if (markcol) con_write("\n", 1); markcol = 0; }
static void summary(DWORD n, const char *what)
{
    DWORD ms = GetTickCount() - began, rate;
    if (!n || !verbose) return;
    if (ms < 10) ms = 10;
    rate = n < 40000000UL ? n * 100 / ms : n / ms * 100;        /* (bytes in a ms are kilobytes in a second) */
    con_print("%lu bytes %s in %lu.%02lu seconds (%lu.%02lu Kbytes/sec)\n", n, S(what), ms / 1000, ms % 1000 / 10, rate / 100, rate % 100);
}
/** @brief A file, or a list, from the server. @param to its name here, 0:
 *         into the window @param add behind what is there @return 0 failed,
 *         1 done, -1 the connection is gone */
static int fetch(const char *verb, const char *what, const char *to, BOOL add, BOOL text)
{
    HFILE f = HFILE_ERROR;
    DWORD total = 0;
    BOOL bad = FALSE, cr = FALSE;
    int n, r;
    OFSTRUCT of;
    if (!settype(text ? 'A' : type) || !ready()) goto out;
    r = command(verb, what);
    if (r != 1) goto out;
    if (to) {
        /* (only now: a file is not emptied for one that the server does not have) */
        if (add) { f = _lopen(to, OF_WRITE | OF_SHARE_DENY_WRITE); if (f != HFILE_ERROR) _llseek(f, 0, 2); }
        if (f == HFILE_ERROR) f = _lcreat(to, 0);
        if (f == HFILE_ERROR) { con_print("Error opening local file %s\n", S(to)); bad = TRUE; }
    }
    began = GetTickCount(); marks = 0; markcol = 0;
    if (!called()) bad = TRUE;
    while (!bad && !over()) {
        n = RECV(data, (LPSTR)buf, sizeof buf / 2, 0);
        if (n < 0) { if (WSAGETLASTERROR() != 10004) why("ftp get"); bad = TRUE; break; }
        if (!n) break;
        total += n;
        if (to && (text || type == 'A')) {      /* ends of lines: CR LF, also from servers that forget the CR */
            static BYTE o[sizeof buf];
            int i, k = 0;
            for (i = 0; i < n; i++) { if (buf[i] == '\n' && !cr) o[k++] = '\r'; o[k++] = buf[i]; cr = buf[i] == '\r'; }
            if ((int)_lwrite(f, o, k) != k) { con_print("write failed: is the disk full?\n"); bad = TRUE; }
        } else if (to) { if ((int)_lwrite(f, buf, n) != n) { con_print("write failed: is the disk full?\n"); bad = TRUE; } }
        else con_write((LPSTR)buf, n);
        if (to) mark(total);
        con_yield();
    }
    if (over()) bad = TRUE;
    CLOSESOCKET(data); data = NOSOCK;
    marked();
    if (f != HFILE_ERROR) _lclose(f);
    if (con_closing) { if (to && bad && f != HFILE_ERROR && !add) OpenFile(to, &of, OF_DELETE); return -1; }
    con_stop = FALSE;
    r = reply();
    if (bad || r != 2) {
        if (to && f != HFILE_ERROR && !add) { OpenFile(to, &of, OF_DELETE); con_print("%s: not complete, deleted.\n", S(to)); }
        return ctl == NOSOCK ? -1 : 0;
    }
    summary(total, "received");
    return 1;
out:
    if (data != NOSOCK) CLOSESOCKET(data);
    data = NOSOCK;
    return ctl == NOSOCK ? -1 : 0;
}
/** @brief Everything in b out. */
static BOOL push(const BYTE *b, int n)
{
    int k;
    while (n) {
        k = SEND(data, (LPCSTR)b, n, 0);
        if (k <= 0) { if (WSAGETLASTERROR() != 10004) why("netout"); return FALSE; }
        b += k; n -= k;
    }
    return TRUE;
}
/** @brief A file to the server. @return as fetch() */
static int store(const char *verb, const char *from, const char *to)
{
    static BYTE o[sizeof buf];
    HFILE f = _lopen(from, OF_READ | OF_SHARE_DENY_WRITE);
    DWORD total = 0;
    BOOL bad = FALSE, cr = FALSE, end = FALSE;
    int n, i, k;
    if (f == HFILE_ERROR) { con_print("Error opening local file %s\n", S(from)); return 0; }
    if (!settype(type) || !ready()) goto out;
    if (command(verb, to) != 1) goto out;
    began = GetTickCount(); marks = 0; markcol = 0;
    if (!called()) bad = TRUE;
    while (!bad && !end && !over()) {
        n = _lread(f, buf, sizeof buf / 2);
        if (n < 0) { con_print("%s: cannot be read.\n", S(from)); bad = TRUE; break; }
        if (!n) break;
        if (type == 'A') {              /* lines end with CR LF on the way; Ctrl+Z ends a DOS text */
            for (i = k = 0; i < n; i++) {
                if (buf[i] == 26) { end = TRUE; break; }
                if (buf[i] == '\n' && !cr) o[k++] = '\r';
                o[k++] = buf[i]; cr = buf[i] == '\r';
            }
            if (!push(o, k)) bad = TRUE;
            total += k;
        } else { if (!push(buf, n)) bad = TRUE; total += n; }
        mark(total);
        con_yield();
    }
    if (over()) bad = TRUE;
    _lclose(f);
    if (bad) { static const int off[2] = { 1, 0 }; SETSOCKOPT(data, 0xFFFF, 0x80, (LPCSTR)off, 4); }   /* (cut off, not ended: the server is not to think it is all) */
    CLOSESOCKET(data); data = NOSOCK;
    marked();
    if (con_closing) return -1;
    con_stop = FALSE;
    if (reply() != 2 || bad) return ctl == NOSOCK ? -1 : 0;
    summary(total, "sent");
    return 1;
out:
    _lclose(f);
    if (data != NOSOCK) CLOSESOCKET(data);
    data = NOSOCK;
    return ctl == NOSOCK ? -1 : 0;
}

/* ---- file names ---- */

/** @brief A name DOS can have, made of a server's. */
static const char *dosname(const char *s)
{
    static char b[14];
    const char *p, *dot = 0;
    int n = 0, k;
    for (p = s; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') s = p + 1;
    for (p = s; *p && *p != ';'; p++) if (*p == '.' && p > s) dot = p;          /* (the last dot; VMS's ;1 away) */
#define GOOD(c) ((BYTE)(c) > ' ' && !strchr("\"*+,./:;<=>?[\\]|", c))
    for (p = s; *p && *p != ';' && p != dot && n < 8; p++) { if (GOOD(*p)) b[n++] = *p; else if (*p != '.' || p > s) b[n++] = '_'; }
    if (!n) b[n++] = '_';
    if (dot) {
        b[n++] = '.';
        for (p = dot + 1, k = 0; *p && *p != ';' && k < 3; p++) if (GOOD(*p)) { b[n++] = *p; k++; }
    }
    b[n] = 0;
    return b;
}
static const char *base(const char *s)
{
    const char *p;
    for (p = s; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') s = p + 1;
    return s;
}
/** @brief Really? Nothing typed is yes, too. */
static BOOL sure(const char *what, const char *name)
{
    char b[80];
    int n;
    if (!interactive) return TRUE;
    con_print("%s %s? ", S(what), S(name));
    n = getline(b, sizeof b, TRUE);
    return n == 0 || n > 0 && (*b == 'y' || *b == 'Y');
}

/* ---- the commands ---- */

static BOOL login(const char *user, const char *pass, const char *acct)
{
    char u[80], p[80];
    int r;
    if (!user) {
        con_print("User (%s:(none)): ", S(host));
        if (getline(u, sizeof u, TRUE) < 0) return FALSE;
        user = *u ? u : "anonymous";
    }
    r = command("USER", user);
    if (r == 3) {
        if (!pass) { con_print("Password: "); r = getline(p, sizeof p, FALSE); if (r < 0) { con_print("\n"); return FALSE; } pass = p; }
        if (script != HFILE_ERROR) con_print("\n");
        r = command("PASS", pass);
        memset(p, 0, sizeof p);
    }
    if (r == 3) {
        if (!acct) { con_print("Account: "); if (getline(u, sizeof u, TRUE) < 0) return FALSE; acct = u; }
        r = command("ACCT", acct);
    }
    if (r != 2) { con_print("Login failed.\n"); return FALSE; }
    return TRUE;
}
static void c_open(void)
{
    char t[150];
    HOSTENT FAR *h;
    int port = 21, yes = 1;
    if (ctl != NOSOCK) { con_print("Already connected to %s, use disconnect first.\n", S(host)); return; }
    if (!need(2, "(to) ")) return;
    if (argc > 3) { con_print("usage: %s host-name [port]\n", S(argv[0])); return; }
    if (argc == 3 && (port = atoi(argv[2])) == 0) { con_print("%s: bad port number-- %s\n", S(argv[0]), S(argv[2])); return; }
    _fmemset(&server, 0, sizeof server);
    server.family = 2; server.port = swap(port);
    server.ip = INET_ADDR(argv[1]);
    lstrcpyn(host, argv[1], sizeof host);
    if (server.ip == 0xFFFFFFFF) {
        h = GETHOSTBYNAME(argv[1]);
        if (!h) { if (!over()) con_print("%s: Unknown host.\n", S(argv[1])); return; }
        server.ip = *h->list[0];
        lstrcpyn(host, h->name, sizeof host);
    }
    ctl = SOCKET(2, 1, 0);
    if (ctl == NOSOCK) { why("ftp: socket"); return; }
    if (CONNECT(ctl, &server, sizeof server)) { why("ftp: connect"); lost(); return; }
    SETSOCKOPT(ctl, 0xFFFF, 8, (LPCSTR)&yes, sizeof yes);
    cn = cat = 0; sent = 'A'; type = 'A';
    if (verbose) con_print("Connected to %s.\n", S(host));
    if (reply() != 2) { if (ctl != NOSOCK) lost(); return; }
    wsprintf(t, "FTP - [%s]", S(host));
    SetWindowText(con, t);
    if (autologin) login(0, 0, 0);
}
static void c_close(void) { command("QUIT", 0); if (ctl != NOSOCK) lost(); }
static void c_quit(void) { if (ctl != NOSOCK) c_close(); leaving = TRUE; }
static void c_user(void)
{
    if (!need(2, "(username) ")) return;
    login(argv[1], argc > 2 ? argv[2] : 0, argc > 3 ? argv[3] : 0);
}
static void showtype(void) { con_print("Using %s mode to transfer files.\n", S(type == 'A' ? "ascii" : type == 'I' ? "binary" : "tenex")); }
static void c_ascii(void) { type = 'A'; settype(type); }
static void c_binary(void) { type = 'I'; settype(type); }
static void c_type(void)
{
    if (argc < 2) showtype();
    else if (!stricmp(argv[1], "ascii")) c_ascii();
    else if (!stricmp(argv[1], "binary") || !stricmp(argv[1], "image")) c_binary();
    else if (!stricmp(argv[1], "tenex")) { type = 'L'; settype(type); }
    else con_print("%s: unknown mode\n", S(argv[1]));
}
static void c_cd(void)
{
    if (!need(2, "(remote-directory) ")) return;
    if (!strcmp(argv[1], "..")) command("CDUP", 0); else command("CWD", argv[1]);
}
/** @brief RFC 959's command, or what older servers know. */
static void either(const char *verb, const char *old, const char *arg) { if (command(verb, arg) == 5 && (code == 500 || code == 502)) command(old, arg); }
static void c_pwd(void) { BOOL v = verbose; verbose = TRUE; either("PWD", "XPWD", 0); verbose = v; }
static void c_mkdir(void) { if (need(2, "(directory-name) ")) either("MKD", "XMKD", argv[1]); }
static void c_rmdir(void) { if (need(2, "(directory-name) ")) either("RMD", "XRMD", argv[1]); }
static void c_delete(void) { if (need(2, "(remote-file) ")) command("DELE", argv[1]); }
static void c_rename(void)
{
    if (!need(2, "(from-name) ") || !need(3, "(to-name) ")) return;
    if (command("RNFR", argv[1]) == 3) command("RNTO", argv[2]);
}
static void c_quote(void)
{
    char b[LINE];
    int i;
    if (!need(2, "(command line to send) ")) return;
    for (*b = 0, i = 1; i < argc; i++) { if (strlen(b) + strlen(argv[i]) + 2 > sizeof b) break; if (i > 1) strcat(b, " "); strcat(b, argv[i]); }
    sent = 0;                           /* (it may have been TYPE) */
    if (command(b, 0) == 1) while (reply() == 1) ;
}
static void c_help2(void) { BOOL v = verbose; verbose = TRUE; command("HELP", argc > 1 ? argv[1] : 0); verbose = v; }
static void list(const char *verb) { fetch(verb, argc > 1 ? argv[1] : 0, argc > 2 && strcmp(argv[2], "-") ? argv[2] : 0, FALSE, TRUE); }
static void c_dir(void) { list("LIST"); }
static void c_ls(void) { list("NLST"); }
static void lists(const char *verb)
{
    const char *to;
    int i, r;
    if (!need(2, "(remote-files) ") || !need(3, "(local-file) ")) return;
    to = argv[argc - 1];
    if (!strcmp(to, "-")) to = 0; else if (!sure("output to local-file:", to)) return;
    for (i = 1; i < argc - 1 && !over(); i++) { r = fetch(verb, argv[i], to, i > 1, TRUE); if (r < 0) return; }
}
static void c_mdir(void) { lists("LIST"); }
static void c_mls(void) { lists("NLST"); }
static void c_get(void)
{
    if (argc < 2 && (!need(2, "(remote-file) ") || !need(3, "(local-file) "))) return;
    fetch("RETR", argv[1], argc > 2 ? (strcmp(argv[2], "-") ? argv[2] : 0) : dosname(argv[1]), FALSE, FALSE);
}
static void put(const char *verb)
{
    if (argc < 2 && (!need(2, "(local-file) ") || !need(3, "(remote-file) "))) return;
    store(verb, argv[1], argc > 2 ? argv[2] : base(argv[1]));
}
static void c_put(void) { put("STOR"); }
static void c_append(void) { put("APPE"); }
static void c_mput(void)
{
    struct find_t f;
    char path[160], *end;
    int i, r;
    if (!need(2, "(local-files) ")) return;
    for (i = 1; i < argc && !over(); i++) {
        if (!globbing || !strpbrk(argv[i], "*?")) { if (sure("mput", argv[i]) && store("STOR", argv[i], base(argv[i])) < 0) return; continue; }
        strncpy(path, argv[i], 140); path[140] = 0;
        end = (char *)base(path);
        if (_dos_findfirst(path, _A_NORMAL | _A_RDONLY | _A_ARCH, &f)) { con_print("%s: File not found\n", S(argv[i])); continue; }
        do {
            struct find_t keep = f;     /* (Windows' own calls to DOS meanwhile) */
            strcpy(end, f.name);
            strlwr(end);
            if (!sure("mput", path)) { r = 0; if (over()) return; } else r = store("STOR", path, end);
            if (r < 0) return;
            f = keep;
        } while (!over() && !_dos_findnext(&f));
    }
}
/** @brief What the server's names are for what was typed, one after another
 *         from a file. @return the file, or HFILE_ERROR */
static HFILE names(char *tmp)
{
    int i, any = 0;
    BOOL v = verbose;
    GetTempFileName(0, "ftp", 0, tmp);
    verbose = debug;
    for (i = 1; i < argc && !over(); i++) { int r = fetch("NLST", argv[i], tmp, any, TRUE); if (r > 0) any = 1; if (r < 0) break; }
    verbose = v;
    return any ? _lopen(tmp, OF_READ) : HFILE_ERROR;
}
static void each(const char *what, int (*act)(const char *name))
{
    static char tmp[144];
    char b[200], c;
    HFILE f;
    OFSTRUCT of;
    int n, i;
    if (!need(2, "(remote-files) ")) return;
    if (!globbing) { for (i = 1; i < argc && !over(); i++) if (sure(what, argv[i]) && act(argv[i]) < 0) return; return; }
    f = names(tmp);
    if (f == HFILE_ERROR) con_print("There are no such files.\n");
    else {
        for (;;) {
            for (n = 0; (i = _lread(f, &c, 1)) == 1 && c != '\n'; ) if (c != '\r' && n < (int)sizeof b - 1) b[n++] = c;
            b[n] = 0;
            if (n && sure(what, b) && act(b) < 0) break;
            if (i != 1 || over()) break;
        }
        _lclose(f);
    }
    OpenFile(tmp, &of, OF_DELETE);
}
static int getone(const char *n) { return fetch("RETR", n, dosname(n), FALSE, FALSE); }
static int delone(const char *n) { return command("DELE", n) ? 1 : -1; }
static void c_mget(void) { each("mget", getone); }
static void c_mdelete(void) { each("mdelete", delone); }
static void c_lcd(void)
{
    char b[80];
    const char *to = argc > 1 ? argv[1] : start;
    unsigned was, d;
    _dos_getdrive(&was);
    if (to[0] && to[1] == ':') { _dos_setdrive((to[0] | 32) - 'a' + 1, &d); _dos_getdrive(&d); if (d != (unsigned)((to[0] | 32) - 'a' + 1)) { con_print("%s: there is no such drive\n", S(to)); return; } }
    if (chdir(to) && !(to[1] == ':' && !to[2])) { con_print("%s: there is no such directory\n", S(to)); _dos_setdrive(was, &d); return; }
    if (getcwd(b, sizeof b)) con_print("Local directory now %s\n", S(b));
}
static void toggle(BOOL *b, const char *say) { *b = !*b; con_print("%s %s.\n", S(say), S(onoff(*b))); }
static void c_bell(void) { toggle(&bell, "Bell mode"); }
static void c_debug(void) { toggle(&debug, "Debugging"); }
static void c_glob(void) { toggle(&globbing, "Globbing"); }
static void c_prompt(void) { toggle(&interactive, "Interactive mode"); }
static void c_trace(void) { toggle(&trace, "Packet tracing"); }
static void c_verbose(void) { toggle(&verbose, "Verbose mode"); }
static void c_passive(void) { toggle(&passive, "Passive mode"); }
static void c_hash(void) { hash = !hash; con_print(hash ? "Hash mark printing On (2048 bytes/hash mark).\n" : "Hash mark printing Off.\n"); }
static void c_status(void)
{
    if (ctl == NOSOCK) con_print("Not connected.\n"); else con_print("Connected to %s.\n", S(host));
    con_print("Type: %s; Verbose: %s; Bell: %s; Prompting: %s; Globbing: %s\n", S(type == 'A' ? "ascii" : type == 'I' ? "binary" : "tenex"),
        S(onoff(verbose)), S(onoff(bell)), S(onoff(interactive)), S(onoff(globbing)));
    con_print("Debugging: %s; Hash mark printing: %s; Passive: %s\n", S(onoff(debug)), S(onoff(hash)), S(onoff(passive)));
}
static void c_help(void);

/** name, needs a connection, rings the bell, what it does */
static const struct cmd { const char *name; BYTE conn, bell; void (*act)(void); const char *help; } cmds[] = {
    { "?", 0, 0, c_help, "what the commands do" },
    { "append", 1, 1, c_append, "put a file behind one that is there" },
    { "ascii", 1, 0, c_ascii, "files are text: ends of lines are adapted" },
    { "bell", 0, 0, c_bell, "beep when a command is done, or not" },
    { "binary", 1, 0, c_binary, "files are sent as they are" },
    { "bye", 0, 0, c_quit, "end the connection and FTP" },
    { "cd", 1, 0, c_cd, "change the directory on the server" },
    { "close", 1, 0, c_close, "end the connection" },
    { "delete", 1, 0, c_delete, "delete a file on the server" },
    { "debug", 0, 0, c_debug, "show what is said to the server, or not" },
    { "dir", 1, 1, c_dir, "list a directory of the server" },
    { "disconnect", 1, 0, c_close, "end the connection" },
    { "get", 1, 1, c_get, "fetch a file" },
    { "glob", 0, 0, c_glob, "* and ? in file names stand for others, or not" },
    { "hash", 0, 0, c_hash, "show a # for each 2048 bytes, or not" },
    { "help", 0, 0, c_help, "what the commands do" },
    { "lcd", 0, 0, c_lcd, "change the directory on this computer" },
    { "literal", 1, 1, c_quote, "send the server a command as it is" },
    { "ls", 1, 1, c_ls, "list the names in a directory of the server" },
    { "mdelete", 1, 1, c_mdelete, "delete several files on the server" },
    { "mdir", 1, 1, c_mdir, "list several directories into a file" },
    { "mget", 1, 1, c_mget, "fetch several files" },
    { "mkdir", 1, 0, c_mkdir, "make a directory on the server" },
    { "mls", 1, 1, c_mls, "list the names in several directories into a file" },
    { "mput", 1, 1, c_mput, "send several files" },
    { "open", 0, 0, c_open, "connect to a server" },
    { "passive", 0, 0, c_passive, "this computer makes the connections for data, or not" },
    { "prompt", 0, 0, c_prompt, "ask for each of several files, or not" },
    { "put", 1, 1, c_put, "send a file" },
    { "pwd", 1, 0, c_pwd, "which directory of the server this is" },
    { "quit", 0, 0, c_quit, "end the connection and FTP" },
    { "quote", 1, 1, c_quote, "send the server a command as it is" },
    { "recv", 1, 1, c_get, "fetch a file" },
    { "remotehelp", 1, 0, c_help2, "ask the server for its commands" },
    { "rename", 1, 0, c_rename, "give a file on the server another name" },
    { "rmdir", 1, 0, c_rmdir, "delete a directory on the server" },
    { "send", 1, 1, c_put, "send a file" },
    { "status", 0, 0, c_status, "show all settings" },
    { "trace", 0, 0, c_trace, "(does nothing here)" },
    { "type", 1, 0, c_type, "ascii, binary or tenex; without: which it is" },
    { "user", 1, 0, c_user, "log on, or as somebody else" },
    { "verbose", 0, 0, c_verbose, "show what the server says, or not" } };
#define NCMD ((int)(sizeof cmds / sizeof cmds[0]))

/** @brief A command by its name or its beginning. @return its number, -1:
 *         several, -2: none */
static int find(const char *s)
{
    int i, k = -2, n = strlen(s);
    for (i = 0; i < NCMD; i++) {
        if (!strcmp(cmds[i].name, s)) return i;
        if (!strncmp(cmds[i].name, s, n)) k = k == -2 ? i : -1;
    }
    return k;
}
static void c_help(void)
{
    int i, k, rows = (NCMD + 4) / 5;
    if (argc < 2) {
        con_print("Commands may be abbreviated.  Commands are:\n\n");
        for (i = 0; i < rows; i++) {
            for (k = i; k < NCMD; k += rows) con_print("%-14s", S(cmds[k].name));
            con_print("\n");
        }
        return;
    }
    for (i = 1; i < argc; i++) {
        k = find(argv[i]);
        if (k < 0) con_print("?%s help command %s\n", S(k == -1 ? "Ambiguous" : "Invalid"), S(argv[i]));
        else con_print("%-10s\t%s\n", S(cmds[k].name), S(cmds[k].help));
    }
}
static void commands(void)
{
    int k;
    while (!leaving && !con_closing) {
        con_print("ftp> ");
        k = getline(line, sizeof line, TRUE);
        if (con_closing) return;
        if (k < 0) { if (script != HFILE_ERROR) c_quit(); else con_print("\n"); continue; }
        words(line);
        if (!argc) continue;
        k = find(argv[0]);
        if (k < 0) { con_print("?%s command\n", S(k == -1 ? "Ambiguous" : "Invalid")); continue; }
        argv[0] = (char *)cmds[k].name;
        if (cmds[k].conn && ctl == NOSOCK) { con_print("Not connected.\n"); continue; }
        con_stop = FALSE;
        cmds[k].act();
        if (bell && cmds[k].bell) MessageBeep(0xFFFF);
    }
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int how)
{
    static char args[200], data0[400], *av[2];
    const char *bad = 0;
    int i, r = 0;
    if (!con_open(hi, prev, how, "FTP")) return 1;
    con_interrupt = stop;
    if (!getcwd(start, sizeof start)) *start = 0;
    lstrcpyn(args, cmd, sizeof args);
    words(args);
    for (av[0] = 0, i = 0; i < argc && !bad; i++) {
        char *p = argv[i];
        if (*p != '-') { if (av[0]) bad = p; av[0] = p; continue; }
        while (*++p && !bad) {
            if (*p == 'v') verbose = FALSE;
            else if (*p == 'n') autologin = FALSE;
            else if (*p == 'i') interactive = FALSE;
            else if (*p == 'd') debug = TRUE;
            else if (*p == 'g') globbing = FALSE;
            else if (*p == 't') trace = TRUE;
            else if (*p == 's' && p[1] == ':' && p[2]) {
                script = _lopen(p + 2, OF_READ);
                if (script == HFILE_ERROR) { con_print("error opening script file %s\n", S(p + 2)); bad = p; }
                break;
            } else bad = p;
        }
    }
    if (bad) {
        char b[4];
        con_print("\nFTP [-v] [-d] [-i] [-n] [-g] [-s:filename] [host]\n\n"
            "  -v             Not every answer of the server is shown.\n"
            "  -n             Not logged on by itself after connecting.\n"
            "  -i             Not asked for each of several files.\n"
            "  -d             What is said to the server is shown.\n"
            "  -g             * and ? in file names stand for themselves.\n");
        con_print("  -s:filename    Commands come from this text file.\n"
            "  host           The computer to connect to, its name or IP address.\n\nPress Enter. ");
        con_gets(b, sizeof b, FALSE);
        DestroyWindow(con);
        return 2;
    }
    if (WSASTARTUP(0x101, data0)) { con_print("The network is not working (WSOCK.386). Press Enter. "); con_gets(line, 4, FALSE); DestroyWindow(con); return 1; }
    if (av[0]) {
        argv[0] = "open"; argv[1] = av[0]; argv[2] = 0; argc = 2;
        c_open();
    }
    commands();
    if (ctl != NOSOCK) lost();
    if (script != HFILE_ERROR) _lclose(script);
    WSACLEANUP();
    DestroyWindow(con);
    return r;
}
