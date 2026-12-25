/**
 * @file resolve.c
 * @brief Names and addresses for w16's TCP/IP programs in DOS boxes
 * (stack.h): this computer itself, HOSTS, DNS and NetBIOS, in the order
 * SYSTEM.INI [DNS] says, as WINSOCK.DLL does it for Windows' programs.
 */
#include <ctype.h>
#include <dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

#define NOPROC  0xFFFFFFFFul
#define WOULDBLOCK 10035
static char dir[128], text[512], ourname[256], domain[256];
static BYTE info[2048];                 /* VDHCP's */
static DWORD servers[8];
static int nservers, ready;
static char suffix[7][128];
static int nsuffix;
static int order[4], norder;            /* 0 local, 1 HOSTS, 2 DNS, 3 NetBIOS */

DWORD address(const char *s)
{
    DWORD v[4], r;
    int n = 0;
    char *e;
    for (;;) {
        if (*s < '0' || *s > '9' || n == 4) return NOADDRESS;
        v[n++] = strtoul(s, &e, 0);
        s = e;
        if (*s != '.') break;
        s++;
    }
    if (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') return NOADDRESS;
    if (n > 1 && v[0] > 255 || n > 2 && v[1] > 255 || n > 3 && v[2] > 255) return NOADDRESS;
    if (n == 1) r = v[0];
    else if (n == 2) { if (v[1] > 0xFFFFFFul) return NOADDRESS; r = v[0] << 24 | v[1]; }
    else if (n == 3) { if (v[2] > 0xFFFFul) return NOADDRESS; r = v[0] << 24 | v[1] << 16 | v[2]; }
    else { if (v[3] > 255) return NOADDRESS; r = v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3]; }
    return swapped(r);
}
DWORD swapped(DWORD v)
{
    BYTE *b = (BYTE *)&v;
    return (DWORD)b[0] << 24 | (DWORD)b[1] << 16 | (DWORD)b[2] << 8 | b[3];
}
DWORD ticks(void)
{
    static DWORD last, days;
    union REGS r;
    DWORD t;
    r.h.ah = 0x2C;
    intdos(&r, &r);
    t = ((r.h.ch * 60ul + r.h.cl) * 60 + r.h.dh) * 1000 + r.h.dl * 10;
    if (t < last) days += 86400000ul;   /* midnight */
    last = t;
    return days + t;
}
void idle(void)
{
    union REGS r;
    r.x.ax = 0x1680;
    int86(0x2F, &r, &r);
}

/* ---- settings ---- */

static int blank(char c) { return c == ' ' || c == '\t' || c == ','; }
/** @brief The next of a list. @return 0: no more */
static char *word(char **p)
{
    char *w;
    while (blank(**p)) ++*p;
    if (!**p) return 0;
    for (w = *p; **p && !blank(**p); ++*p) ;
    if (**p) *(*p)++ = 0;
    return w;
}
/** @brief Once: names, servers, suffixes, the order. */
static void settings(void)
{
    static const char *const keys[4] = { "LocalPriority", "HostsPriority", "DnsPriority", "NetbtPriority" };
    static const int usual[4] = { 499, 500, 2000, 2001 };
    int prio[4], i, j, k, any = 0;
    DWORD api, n;
    char *p, *w;
    if (ready) return;
    ready = 1;
    if (!windows_dir(dir)) dir[0] = 0;
    if (!ini(dir, "DNS", "HostName", ourname, sizeof ourname) && ini(dir, "Network", "ComputerName", ourname, sizeof ourname)) strlwr(ourname);
    ini(dir, "DNS", "DomainName", domain, sizeof domain);
    ini(dir, "DNS", "DNSServers", text, sizeof text);
    for (p = text; nservers < 8 && (w = word(&p)) != 0; ) if ((n = address(w)) != NOADDRESS && n) servers[nservers++] = n;
    if ((!nservers || !domain[0]) && (api = driver(DEV_VDHCP)) != 0 && !call_driver(api, 1, sizeof info, info, 0, 0, 0)) {
        int had = nservers, haddom = domain[0];
        for (k = 0; k < (int)*(DWORD *)info && k < 8; k++) {
            DWORD *a = (DWORD *)(info + 4 + 0x2C * k);
            for (i = 0; !had && i < (int)a[7] / 4 && nservers < 8; i++) {
                n = ((DWORD *)(info + (int)a[8]))[i];
                for (j = 0; j < nservers && servers[j] != n; j++) ;
                if (j == nservers) servers[nservers++] = n;
            }
            if (!haddom && !domain[0] && a[9] && a[9] < sizeof domain) { memcpy(domain, info + (int)a[10], (int)a[9]); domain[(int)a[9]] = 0; }
        }
    }
    ini(dir, "DNS", "DNSDomains", text, sizeof text);
    for (p = text; nsuffix < 6 && (w = word(&p)) != 0; ) if (strlen(w) < sizeof suffix[0]) strcpy(suffix[nsuffix++], w);
    if (!nsuffix) for (p = domain; p && *p && nsuffix < 3 && strlen(p) < sizeof suffix[0]; ) {
        /* our domain, then what it is part of, two labels at least */
        strcpy(suffix[nsuffix++], p);
        p = strchr(p, '.');
        if (p && !strchr(++p, '.')) break;
    }
    for (i = 0; i < 4; i++) { prio[i] = 0; if (ini(dir, "DNS", keys[i], text, sizeof text)) { prio[i] = atoi(text); any = 1; } }
    for (i = 0; i < 4; i++) {
        if (!any) prio[i] = usual[i];
        for (j = norder++; j && prio[order[j - 1]] > prio[i]; j--) order[j] = order[j - 1];
        order[j] = i;
    }
}

/* ---- this computer, HOSTS ---- */

/** @brief This computer's name as others know it, domain and all. */
static void full_name(char *found) { sprintf(found, *domain ? "%s.%s" : "%s", ourname[0] ? ourname : "localhost", domain); }
static int same_name(const char *a, const char *b)
{
    int n = strlen(a), m = strlen(b);
    if (n && a[n - 1] == '.') n--;
    if (m && b[m - 1] == '.') m--;
    return n == m && !strnicmp(a, b, n);
}
static int local(const char *name, DWORD *ip, char *found)
{
    static DWORD list[64], table[6 * 16];
    DWORD n = sizeof list, m;
    int i, j, loop = name ? same_name(name, "localhost") || same_name(name, "loopback") : *ip == 0x0100007Ful;
    if (loop) { full_name(found); *ip = 0x0100007Ful; return 1; }
    if (!ourname[0]) return 0;
    if (name) {
        sprintf(text, "%s.%s", ourname, domain);
        if (!same_name(name, ourname) && !same_name(name, text)) return 0;
    }
    if (ask(E_LIST, 0, 0x100, 0x100, 0, 0, list, &n)) return 0;
    for (i = 0; i < (int)(n / 8); i++) {
        if (list[2 * i] != E_IP) continue;
        m = sizeof table;
        if (ask(E_IP, list[2 * i + 1], 0x200, 0x100, 0x102, 0, table, &m)) continue;
        for (j = 0; j < (int)(m / 24); j++) {
            if (!table[6 * j] || (BYTE)table[6 * j] == 127 || !name && table[6 * j] != *ip) continue;
            *ip = table[6 * j];
            full_name(found);
            return 1;
        }
    }
    return 0;
}
static int hosts(const char *name, DWORD *ip, char *found)
{
    FILE *f;
    char *p, *w, *first;
    DWORD a;
    int hit = 0;
    sprintf(text, "%s\\HOSTS", dir);
    if ((f = fopen(text, "r")) == 0) return 0;
    while (!hit && fgets(text, sizeof text, f)) {
        if ((p = strpbrk(text, "#\r\n")) != 0) *p = 0;
        p = text;
        if (!(w = word(&p)) || (a = address(w)) == NOADDRESS || !(first = word(&p))) continue;
        if (!name) hit = a == *ip;
        else for (w = first; w && !hit; w = word(&p)) hit = same_name(w, name);
        if (hit) { *ip = a; strncpy(found, first, 255); found[255] = 0; }
    }
    fclose(f);
    return hit;
}

/* ---- DNS ---- */

static BYTE q[300], a[1026];
static int qn;
static WORD be(const BYTE *p) { return p[0] << 8 | p[1]; }
static WORD sock(WORD fn, DWORD *b, WORD n)
{
    static DWORD entry;
    if (!entry && !(entry = driver(DEV_WSOCK))) return 10050;
    return call_driver(entry, fn, n, b, 0, 0, 0);
}
static int question(const char *name, int type)
{
    static WORD serial;
    BYTE *p = q + 12, *len;
    memset(q, 0, 12);
    serial += (WORD)ticks() * 2 + 1;
    *(WORD *)q = serial;
    q[2] = 1; q[5] = 1;                 /* recursion wanted; one question */
    while (*name) {
        for (len = p++; *name && *name != '.'; *p++ = *name++) if (p - q > 260 || p - len > 63) return 0;
        *len = (BYTE)(p - len - 1);
        if (!*len) return 0;
        if (*name) name++;
    }
    *p++ = 0; *p++ = 0; *p++ = (BYTE)type; *p++ = 0; *p++ = 1;
    qn = (int)(p - q);
    return 1;
}
/** @brief A name out of a message. @return behind it, 0: broken */
static int message_name(int n, int at, char *to)
{
    int end = 0, k = 0, hops = 0, len;
    while (at < n) {
        len = a[at++];
        if (len >= 0xC0) {
            if (at >= n || ++hops > 20) return 0;
            if (!end) end = at + 1;
            at = (len & 0x3F) << 8 | a[at];
            continue;
        }
        if (!len) { to[k] = 0; return end ? end : at; }
        if (len > 63 || at + len > n || k + len > 253) return 0;
        if (k) to[k++] = '.';
        memcpy(to + k, a + at, len); k += len; at += len;
    }
    return 0;
}
/** @brief One server asked. @return the answer's length, 0: none in time */
static int ask_server(DWORD server, DWORD ms, int tcp)
{
    static struct { WORD family, port; DWORD ip; char zero[8]; } to;
    DWORD b[10], s, start = ticks();
    WORD r;
    int n = 0, got = 0, want = 2;
    memset(b, 0, sizeof b);
    b[0] = 2; b[1] = tcp ? 1 : 2; b[4] = 1;
    if (sock(0x110, b, 20)) return 0;
    s = b[3];
    b[0] = s; b[1] = 0x8004667Eul; b[2] = 1;            /* nothing waits in there */
    sock(0x107, b, 12);
    to.family = 2; to.port = 53 << 8; to.ip = server;
    b[0] = (DWORD)(void far *)&to; b[1] = s; b[2] = sizeof to; b[3] = NOPROC; b[4] = 0; b[5] = NOPROC;
    r = sock(0x103, b, 24);
    if (r && r != WOULDBLOCK && r != 0xFFFF) goto out;
    if (tcp) { memmove(q + 2, q, qn); q[0] = (BYTE)(qn >> 8); q[1] = (BYTE)qn; }
    do {                                /* (TCP: when it is connected) */
        b[0] = (DWORD)(void far *)q; b[1] = 0; b[2] = s; b[3] = qn + (tcp ? 2 : 0); b[4] = b[5] = b[6] = 0; b[7] = NOPROC; b[8] = (DWORD)(void far *)&n; b[9] = NOPROC;
        r = sock(0x10D, b, sizeof b);
        if (r) idle();
    } while (tcp && r && (r == WOULDBLOCK || r == 10057) && ticks() - start < ms);
    if (tcp) memmove(q, q + 2, qn);
    n = 0;
    while (!r && ticks() - start < ms) {
        b[0] = (DWORD)(void far *)(a + got); b[1] = 0; b[2] = s; b[3] = tcp ? want - got : sizeof a - 2; b[4] = b[5] = b[6] = 0; b[7] = NOPROC; b[8] = (DWORD)(void far *)&n; b[9] = NOPROC;
        r = sock(0x109, b, sizeof b);
        n = 0;
        if (r == WOULDBLOCK) { r = 0; idle(); continue; }
        if (r) break;
        if (tcp) {
            if (!b[6]) break;
            got += (int)b[6];
            if (got < want) continue;
            if (want == 2) { want = be(a); got = 0; if (want < 12) break; if (want > 1024) want = 1024; continue; }
            n = got;
            break;
        }
        if (b[6] >= 12 && *(WORD *)a == *(WORD *)q && a[2] & 0x80) { n = (int)b[6]; break; }
    }
out:
    b[0] = s;
    sock(0x102, b, 4);
    return n;
}
/** @brief One name, all servers. @return 1: found, 0: not, -1: nobody says */
static int ask_dns(const char *name, int type, DWORD *ip, char *found)
{
    static char owner[256], want[256];
    int round, i, n, at, k, code, ty, len;
    DWORD ms;
    if (!question(name, type)) return 0;
    for (round = 0; round < 4; round++) for (i = 0; i < nservers; i++) {
        ms = 5000ul * (round + 1);
        if (round) { ms /= nservers; if (ms < 1000) ms = 1000; }
        if (!(n = ask_server(servers[i], ms, 0))) continue;
        if (a[2] & 2 && (k = ask_server(servers[i], 10000, 1)) != 0) n = k;     /* cut off: by TCP */
        code = a[3] & 15;
        if (code == 3) return 0;
        if (code) continue;
        if (!(at = message_name(n, 12, want))) continue;
        at += 4;
        for (k = be(a + 6); k; k--, at += len) {
            if (!(at = message_name(n, at, owner)) || at + 10 > n) break;
            ty = be(a + at); len = be(a + at + 8); at += 10;
            if (at + len > n) break;
            if (ty == 5 && type == 1) { message_name(n, at, want); continue; }
            if (ty != type) continue;
            if (type == 1 && len == 4) { memcpy(ip, a + at, 4); strcpy(found, owner); return 1; }
            if (type == 12 && message_name(n, at, found)) return 1;
        }
        return 0;
    }
    return -1;
}
static int dns(const char *name, DWORD *ip, char *found)
{
    static char full[400];
    int i, r = 0, dots, n;
    BYTE *b = (BYTE *)ip;
    if (!nservers) return 0;
    if (!name) {
        sprintf(full, "%u.%u.%u.%u.in-addr.arpa", b[3], b[2], b[1], b[0]);
        return ask_dns(full, 12, ip, found) > 0;
    }
    n = strlen(name);
    dots = strchr(name, '.') != 0;
    if (n > 253) return 0;
    if (dots && (r = ask_dns(name, 1, ip, found)) != 0) return r > 0;
    if (n && name[n - 1] != '.') for (i = 0; i < nsuffix; i++) {
        sprintf(full, "%s.%s", name, suffix[i]);
        if ((r = ask_dns(full, 1, ip, found)) != 0) return r > 0;
    }
    return !dots && ask_dns(name, 1, ip, found) > 0;
}

/* ---- NetBIOS ---- */

#pragma pack(1)
static struct { BYTE cmd, ret, lsn, num; void far *buf; WORD len; char call[16], name[16]; BYTE rto, sto; void far *post; BYTE lana, done, res[14]; } ncb;
#pragma pack()
static BYTE netbios(void)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    s.es = FP_SEG((void far *)&ncb); r.x.bx = FP_OFF((void far *)&ncb); r.x.ax = 0x100;
    int86x(0x5C, &r, &r, &s);
    return ncb.ret;
}
static int netbt(const char *name, DWORD *ip, char *found)
{
    int i, n = strlen(name);
    if (n > 15 || !getvector(0x5C)) return 0;
    memset(&ncb, 0, sizeof ncb);
    ncb.cmd = 0x7F;
    if (netbios() != 3) return 0;       /* (nobody there) */
    memset(&ncb, 0, sizeof ncb);
    ini(dir, "NBT", "LANABASE", text, sizeof text);
    ncb.lana = (BYTE)atoi(text);
    ncb.cmd = 0x78; ncb.buf = info; ncb.len = 256;
    memset(info, 0, 256);
    for (i = 0; i < 15; i++) ncb.call[i] = i < n ? (char)toupper(name[i]) : ' ';
    if (netbios() || info[0] != 1 || info[3]) return 0;
    memcpy(ip, info + 0x0F, 4);
    strcpy(found, name);
    return 1;
}

/* ---- all of them ---- */

static int find(const char *name, DWORD *ip, char *found)
{
    int i, r = 0;
    settings();
    for (i = 0; i < norder && !r; i++) switch (order[i]) {
        case 0: r = local(name, ip, found); break;
        case 1: r = hosts(name, ip, found); break;
        case 2: r = dns(name, ip, found); break;
        case 3: r = name && netbt(name, ip, found); break;
    }
    return r;
}
int address_of(const char *name, DWORD *ip, char *found) { return *name && find(name, ip, found); }
int name_of(DWORD ip, char *found) { return find(0, &ip, found); }
const char *our_name(void)
{
    static char name[256];
    settings();
    if (*ourname) full_name(name);
    return name;
}
int service_of(WORD port, const char *proto, char *name)
{
    FILE *f;
    char *p, *w, *n;
    int hit = 0;
    settings();
    sprintf(text, "%s\\SERVICES", dir);
    if ((f = fopen(text, "r")) == 0) return 0;
    while (!hit && fgets(text, sizeof text, f)) {
        if ((p = strpbrk(text, "#\r\n")) != 0) *p = 0;
        p = text;
        if (!(w = word(&p)) || !(n = word(&p)) || (WORD)strtoul(n, &n, 10) != port || *n != '/' && *n) continue;
        if (*n ? stricmp(n + 1, proto) : !(n = word(&p)) || stricmp(n, proto)) continue;    /* (21/tcp or 21,tcp) */
        strncpy(name, w, 31); name[31] = 0;
        hit = 1;
    }
    fclose(f);
    return hit;
}
