/**
 * @file names.c
 * @brief WINSOCK.DLL: names and addresses (ARCHITECTURE.md 12.36): HOSTS,
 * NETWORKS, PROTOCOL and SERVICES in the Windows directory, this computer
 * itself, DNS, NetBIOS over TCP/IP; what was found is kept for a while.
 */
#include "ws.h"

#define INI "system.ini"

/* ---- text ---- */

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c | 0x20) : c; }
/** @brief The same but for upper and lower case? */
static BOOL same(LPCSTR a, LPCSTR b)
{
    for (; low(*a) == low(*b); a++, b++)
        if (!*a)
            return TRUE;
    return FALSE;
}
static void copy(LPVOID d, const void FAR *s, WORD n)
{
    BYTE FAR *p = d;
    const BYTE FAR *q = s;
    while (n--)
        *p++ = *q++;
}
static void clear(LPVOID d, WORD n) { BYTE FAR *p = d; while (n--) *p++ = 0; }
static BOOL blank(char c) { return c == ' ' || c == '\t'; }
static BOOL digit(char c) { return c >= '0' && c <= '9'; }

/** @brief A setting in SYSTEM.INI. @return its length */
static int setting(LPCSTR section, LPCSTR key, LPSTR to, int n) { return GetPrivateProfileString(section, key, "", to, n, INI); }

/* ---- the tables ---- */

/** @brief A table read line by line. */
typedef struct { HFILE f; int at, n; char buf[512]; } TABLEFILE;

static BOOL table_open(TABLEFILE FAR *t, LPCSTR name)
{
    char path[160];
    OFSTRUCT of;
    int n = GetWindowsDirectory(path, 140);
    if (n && path[n - 1] != '\\')
        path[n++] = '\\';
    lstrcpy(path + n, name);
    t->f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_NONE);
    t->at = t->n = 0;
    return t->f != HFILE_ERROR;
}
/** @brief The next line, without its remark. @return FALSE at the end */
static BOOL table_line(TABLEFILE FAR *t, LPSTR line, int max)
{
    int n = 0;
    BOOL any = FALSE, remark = FALSE;
    char c;
    for (;;) {
        if (t->at == t->n) {
            t->at = 0;
            t->n = (int)_lread(t->f, t->buf, sizeof t->buf);
            if (t->n <= 0) {
                t->n = 0;
                break;
            }
        }
        c = t->buf[t->at++];
        any = TRUE;
        if (c == '\n' || c == 0x1A)
            break;
        if (c == '#')
            remark = TRUE;
        if (!remark && c != '\r' && n < max - 1)
            line[n++] = c;
    }
    line[n] = 0;
    return any;
}
/** @brief The words of a line, each ended by a 0 in it. @return how many */
static int words(LPSTR line, LPSTR FAR *w, int max)
{
    int n = 0;
    while (n < max) {
        while (blank(*line))
            line++;
        if (!*line)
            break;
        w[n++] = line;
        while (*line && !blank(*line))
            line++;
        if (*line)
            *line++ = 0;
    }
    return n;
}
/** @brief A number that is all of a text. @return FALSE: it is not */
static BOOL number(LPCSTR s, DWORD FAR *v)
{
    *v = 0;
    if (!digit(*s))
        return FALSE;
    for (; digit(*s); s++)
        *v = *v * 10 + *s - '0';
    return !*s && *v < 0x10000;
}

/** @brief A line of a table with this name, or with this number; its words
 *         are NAME, NUMBER[/PROTOCOL], aliases.
 *  @param t the task @param file the table @param name or 0
 *  @param num with name 0 @param proto SERVICES': only this protocol, 0 any
 *  @param line kept there @param alias the aliases there, 0 behind them
 *  @param found the number @param which the protocol */
static BOOL lookup(LPCSTR file, LPCSTR name, DWORD num, LPCSTR proto, BOOL services,
                   LPSTR line, LPSTR FAR *alias, DWORD FAR *found, LPSTR FAR *which)
{
    TABLEFILE t;
    LPSTR w[MAXALIAS + 2], p;
    BOOL hit = FALSE;
    int n, i;
    if (!table_open(&t, file))
        return FALSE;
    while (!hit && table_line(&t, line, 270)) {
        n = words(line, w, MAXALIAS + 2);
        if (n < 2)
            continue;
        if (services) {
            for (p = w[1]; *p && *p != '/' && *p != ','; p++) ;
            if (!*p)
                continue;
            *p++ = 0;
            *which = p;
            if (proto && !same(p, proto))
                continue;
        }
        if (file[0] == 'n')                             /* NETWORKS: an address */
            *found = INET_ADDR(w[1]);
        else if (!number(w[1], found))
            continue;
        if (!name)
            hit = *found == num;
        else
            for (i = 0; i < n && !hit; i++)
                hit = i != 1 && same(w[i], name);
        if (hit) {
            for (i = 2; i < n; i++)
                alias[i - 2] = w[i];
            alias[n - 2] = 0;
        }
    }
    _lclose(t.f);
    return hit;
}

static SERVENT FAR *service(TASK FAR *t, LPCSTR name, WORD port, LPCSTR proto)
{
    DWORD v;
    LPSTR which;
    if (name && !*name || proto && !*proto
        || !lookup("services", name, swap16(port), proto, TRUE, t->servline, t->servalias, &v, &which)) {
        t->error = ENODATA;
        return 0;
    }
    for (t->serv.name = t->servline; blank(*t->serv.name); t->serv.name++) ;
    t->serv.aliases = t->servalias; t->serv.port = swap16((WORD)v); t->serv.proto = which;
    return &t->serv;
}
static PROTOENT FAR *protocol(TASK FAR *t, LPCSTR name, int num)
{
    DWORD v;
    if (name && !*name || !lookup("protocol", name, (WORD)num, 0, FALSE, t->protoline, t->protoalias, &v, 0)) {
        t->error = ENODATA;
        return 0;
    }
    for (t->proto.name = t->protoline; blank(*t->proto.name); t->proto.name++) ;
    t->proto.aliases = t->protoalias; t->proto.number = (int)v;
    return &t->proto;
}
SERVENT FAR *WSAPI GETSERVBYNAME(LPCSTR name, LPCSTR proto)
{
    TASK FAR *t = enter(TRUE);
    if (t && !name) { t->error = ENODATA; return 0; }
    return t ? service(t, name, 0, proto) : 0;
}
SERVENT FAR *WSAPI GETSERVBYPORT(WORD port, LPCSTR proto) { TASK FAR *t = enter(TRUE); return t ? service(t, 0, port, proto) : 0; }
PROTOENT FAR *WSAPI GETPROTOBYNAME(LPCSTR name)
{
    TASK FAR *t = enter(TRUE);
    if (t && !name) { t->error = ENODATA; return 0; }
    return t ? protocol(t, name, 0) : 0;
}
PROTOENT FAR *WSAPI GETPROTOBYNUMBER(int n) { TASK FAR *t = enter(TRUE); return t ? protocol(t, 0, n) : 0; }
NETENT FAR *WSAPI GETNETBYNAME(LPCSTR name)
{
    TASK FAR *t = enter(TRUE);
    DWORD v;
    if (!t)
        return 0;
    if (!name || !*name || !lookup("networks", name, 0, 0, FALSE, t->netline, t->netalias, &v, 0)) {
        t->error = ENODATA;
        return 0;
    }
    for (t->net.name = t->netline; blank(*t->net.name); t->net.name++) ;
    t->net.aliases = t->netalias; t->net.type = 2; t->net.net = v;
    return &t->net;
}

/* ---- settings about names ---- */

/** @brief VDHCP.386's answer. @param what 7 DNS servers, 9 domain name (the
 *         index of the length in an adapter's record) @return bytes */
static WORD dhcp(int what, LPSTR to, WORD max)
{
    DWORD api = vxd_entry(0x49A), need = 0, FAR *d, FAR *a;
    HGLOBAL h;
    WORD n = 0, i;
    if (!api)
        return 0;
    vxd_call(api, 1, 4, &need, 0);
    if (need < 8 || need > 0x4000)
        return 0;
    h = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, need + 64);
    if (!h)
        return 0;
    d = (DWORD FAR *)GlobalLock(h);
    if (!vxd_call(api, 1, (WORD)need + 64, d, 0))
        for (i = 0; i < LOWORD(d[0]) && !n; i++) {      /* the first adapter that has it */
            a = (DWORD FAR *)((LPSTR)(d + 1) + 0x2C * i);
            n = LOWORD(a[what]);
            if (n > max)
                n = max;
            copy(to, (LPSTR)d + LOWORD(a[what + 1]), n);
        }
    GlobalUnlock(h);
    GlobalFree(h);
    return n;
}
/** @brief Our domain. */
static void domain(LPSTR to, int max)
{
    if (setting("DNS", "DomainName", to, max))
        return;
    to[dhcp(9, to, max - 1)] = 0;
}
/** @brief This computer's name: DNS's, or Windows' in small letters.
 *  @param full with its domain @return its length, 0: none */
static int ourname(LPSTR to, int max, BOOL full)
{
    int n = setting("DNS", "HostName", to, max), i;
    if (!n) {
        n = setting("Network", "ComputerName", to, max);
        for (i = 0; i < n; i++) {
            to[i] = low(to[i]);
            if (!digit(to[i]) && (to[i] < 'a' || to[i] > 'z') && to[i] != '-' && to[i] != '.')
                to[i] = '-';
        }
    }
    if (n && full && n < max - 2) {
        domain(to + n + 1, max - n - 1);
        if (to[n + 1]) {
            to[n] = '.';
            n = lstrlen(to);
        }
    }
    return n;
}
int WSAPI GETHOSTNAME(LPSTR to, int max)
{
    TASK FAR *t = enter(TRUE);
    char name[256];
    int n;
    if (!t)
        return -1;
    n = ourname(name, sizeof name, TRUE);
    if (!n)
        return fail(t, ENETDOWN);
    if (!to || n >= max)
        return fail(t, EFAULT);
    lstrcpy(to, name);
    return 0;
}

/* ---- something found ---- */

/** @brief Text kept with it. @return its place, FFFFh: no room */
static WORD keep(FOUND FAR *f, LPCSTR s)
{
    WORD n = lstrlen(s) + 1, at = f->used;
    if (at + n > TEXTMAX)
        return 0xFFFF;
    copy(f->text + at, s, n);
    f->used += n;
    return at;
}
static void add_alias(FOUND FAR *f, LPCSTR s)
{
    WORD at;
    if (f->nalias < MAXALIAS && (at = keep(f, s)) != 0xFFFF)
        f->alias[f->nalias++] = at;
}
static void add_ip(FOUND FAR *f, DWORD ip) { if (f->nip < MAXIP) f->ip[f->nip++] = ip; }

/** @brief As the program gets it. */
static HOSTENT FAR *hostent(TASK FAR *t)
{
    FOUND FAR *f = &t->found;
    int i;
    t->host.name = f->text + f->name;
    for (i = 0; i < f->nalias; i++)
        t->hostalias[i] = f->text + f->alias[i];
    t->hostalias[i] = 0;
    for (i = 0; i < f->nip; i++)
        t->hostlist[i] = (LPSTR)&f->ip[i];
    t->hostlist[i] = 0;
    t->host.aliases = t->hostalias; t->host.list = t->hostlist;
    t->host.type = 2; t->host.length = 4;
    return &t->host;
}

/* ---- what is remembered ---- */

typedef struct { HGLOBAL h; DWORD start, life, used; char key[80]; } KEPT;     /* (start: seconds) */
#define NKEPT 32
static KEPT kept[NKEPT];
static DWORD seconds(void) { return GetTickCount() / 1000; }

static void forget(KEPT *k) { if (k->h) GlobalFree(k->h); k->h = 0; }
/** @brief Was this asked not long ago? @param key a name, or 0: ip, which
 *         the answer to a name will do for too */
static BOOL recall(TASK FAR *t, LPCSTR key, DWORD ip)
{
    int i, k;
    DWORD now = seconds();
    FOUND FAR *f;
    for (i = 0; i < NKEPT; i++) {
        if (kept[i].h && now - kept[i].start >= kept[i].life)
            forget(&kept[i]);
        if (!kept[i].h || key && !same(kept[i].key, key))
            continue;
        f = (FOUND FAR *)GlobalLock(kept[i].h);
        for (k = 0; !key && k < f->nip && f->ip[k] != ip; k++) ;
        if (key || k < f->nip) {
            copy(&t->found, f, sizeof(FOUND));
            if (!key) {
                t->found.nip = 1;
                t->found.ip[0] = ip;
            }
            kept[i].used = now;
            GlobalUnlock(kept[i].h);
            return TRUE;
        }
        GlobalUnlock(kept[i].h);
    }
    return FALSE;
}
/** @brief Keep an answer for so many seconds; the one not asked for longest
 *         makes room. */
static void remember(TASK FAR *t, LPCSTR key, DWORD life)
{
    int i, max = GetPrivateProfileInt("DNS", "ResolverCacheEntries", 10, INI), best = 0;
    if (max < 1 || !life || lstrlen(key) >= sizeof kept[0].key)
        return;
    if (max > NKEPT)
        max = NKEPT;
    for (i = 0; i < max; i++) {
        if (!kept[i].h) {
            best = i;
            break;
        }
        if (kept[i].used < kept[best].used)
            best = i;
    }
    forget(&kept[best]);
    kept[best].h = GlobalAlloc(GMEM_SHARE | GMEM_MOVEABLE, sizeof(FOUND));
    if (!kept[best].h)
        return;
    copy(GlobalLock(kept[best].h), &t->found, sizeof(FOUND));
    GlobalUnlock(kept[best].h);
    lstrcpy(kept[best].key, key);
    kept[best].start = kept[best].used = seconds();
    kept[best].life = life > 86400 ? 86400 : life;
}
void names_end(void) { int i; for (i = 0; i < NKEPT; i++) forget(&kept[i]); }

/* ---- the places to ask ---- */

/** @brief Our own addresses, from IP. */
static int ouraddresses(DWORD FAR *ip, int max)
{
    DWORD in[9], list[64], table[6 * 16], inlen, n, m, i, j;
    int k = 0;
    clear(in, sizeof in);
    in[2] = in[3] = 0x100; inlen = 36; n = sizeof list;
    if (WSCONTROL(6, 0, in, &inlen, list, &n))
        return 0;
    for (i = 0; i < n / 8; i++) {
        if (list[2 * i] != 0x301)
            continue;
        clear(in, sizeof in);
        in[0] = 0x301; in[1] = list[2 * i + 1]; in[2] = 0x200; in[3] = 0x100; in[4] = 0x102;
        inlen = 36; m = sizeof table;
        if (WSCONTROL(6, 0, in, &inlen, table, &m))
            continue;
        for (j = 0; j < m / 24 && k < max; j++)
            if (table[6 * j] && LOBYTE(LOWORD(table[6 * j])) != 127)
                ip[k++] = table[6 * j];
    }
    return k;
}
/** @brief This computer itself. @param name or 0 @param ip with name 0 */
static BOOL local(TASK FAR *t, LPCSTR name, DWORD ip)
{
    FOUND FAR *f = &t->found;
    char us[256];
    int i, n;
    BOOL loop;
    n = ourname(us, sizeof us, TRUE);
    if (!n)
        lstrcpy(us, "localhost");
    loop = name ? same(name, "localhost") || same(name, "loopback") : ip == 0x0100007F;
    if (!loop) {
        if (!n || name && !same(name, us))
            return FALSE;
        f->nip = ouraddresses(f->ip, MAXIP);
        if (!name) {
            for (i = 0; i < f->nip && f->ip[i] != ip; i++) ;
            if (i == f->nip)
                return FALSE;
            f->nip = 0;
        } else if (!f->nip)
            return FALSE;
    }
    if (loop || !name) {
        f->nip = 0;
        add_ip(f, loop ? 0x0100007F : ip);
    }
    f->name = keep(f, us);
    return TRUE;
}
/** @brief HOSTS: every line with the name counts. */
static BOOL hosts(TASK FAR *t, LPCSTR name, DWORD ip)
{
    FOUND FAR *f = &t->found;
    TABLEFILE file;
    char line[270];
    LPSTR w[MAXALIAS + 2];
    DWORD a;
    int n, i;
    if (!table_open(&file, "hosts"))
        return FALSE;
    while (table_line(&file, line, sizeof line)) {
        n = words(line, w, MAXALIAS + 2);
        if (n < 2 || (a = INET_ADDR(w[0])) == 0xFFFFFFFF && lstrcmp(w[0], "255.255.255.255"))
            continue;
        for (i = 1; name && i < n && !same(w[i], name); i++) ;
        if (name ? i == n : a != ip)
            continue;
        add_ip(f, a);
        if (f->nip == 1) {
            f->name = keep(f, w[1]);
            for (i = 2; i < n; i++)
                add_alias(f, w[i]);
        }
        if (!name)
            break;
    }
    _lclose(file.f);
    return f->nip != 0;
}

/* ---- DNS ---- */

#define MAXMSG 1024
/** what a question is asked with; global memory, not the program's stack */
typedef struct {
    DWORD server[8]; int nserver;
    char suffix[7][128]; int nsuffix;
    BYTE q[300], a[MAXMSG + 2];
    int qn;
    DWORD life;
    char text[256], full[400];
} DNS;

static WORD be16(const BYTE FAR *p) { return p[0] << 8 | p[1]; }

/** @brief Servers and suffixes, from SYSTEM.INI or DHCP. @return FALSE: no server */
static BOOL dns_settings(DNS FAR *d)
{
    LPSTR p, w;
    int i;
    d->nserver = d->nsuffix = 0;
    for (setting("DNS", "DNSServers", d->full, sizeof d->full), p = d->full; *p && d->nserver < 8; ) {
        while (blank(*p) || *p == ',')
            p++;
        for (w = p; *p && *p != ',' && !blank(*p); p++) ;
        if (*p)
            *p++ = 0;
        if (*w && (d->server[d->nserver] = INET_ADDR(w)) != 0xFFFFFFFF && d->server[d->nserver])
            d->nserver++;
    }
    if (!d->nserver)
        d->nserver = dhcp(7, (LPSTR)d->server, sizeof d->server) / 4;
    if (!d->nserver)
        return FALSE;
    for (setting("DNS", "DNSDomains", d->full, sizeof d->full), p = d->full; *p && d->nsuffix < 6; ) {
        while (blank(*p) || *p == ',')
            p++;
        for (w = p; *p && *p != ',' && !blank(*p); p++) ;
        if (*p)
            *p++ = 0;
        if (*w && lstrlen(w) < sizeof d->suffix[0])
            lstrcpy(d->suffix[d->nsuffix++], w);
    }
    if (!d->nsuffix) {                  /* our domain, then what it is part of, two labels at least */
        domain(d->text, 128);
        for (p = d->text; *p && d->nsuffix < 3; ) {
            lstrcpy(d->suffix[d->nsuffix++], p);
            for (; *p && *p != '.'; p++) ;
            if (*p)
                p++;
            for (w = p, i = 0; *w; w++)
                i += *w == '.';
            if (!i)
                break;
        }
    }
    return TRUE;
}
/** @brief A question's packet. @return FALSE: no name DNS could have */
static BOOL dns_question(DNS FAR *d, LPCSTR name, WORD type)
{
    static WORD serial;
    BYTE FAR *p = d->q + 12, FAR *len;
    clear(d->q, 12);
    serial += (WORD)GetTickCount() * 2 + 1;             /* (not easily guessed) */
    *(WORD FAR *)d->q = serial;
    d->q[2] = 1; d->q[5] = 1;           /* recursion wanted; one question */
    while (*name) {
        len = p++;
        while (*name && *name != '.') {
            if (p - d->q > 260 || p - len > 63)
                return FALSE;
            *p++ = *name++;
        }
        *len = (BYTE)(p - len - 1);
        if (!*len)
            return FALSE;
        if (*name)
            name++;
    }
    *p++ = 0;
    *p++ = 0; *p++ = (BYTE)type; *p++ = 0; *p++ = 1;
    d->qn = (int)(p - d->q);
    return TRUE;
}
/** @brief A name out of a message. @param at where it begins @param to room
 *         for 256 @return behind it, 0: broken */
static int dns_name(DNS FAR *d, int n, int at, LPSTR to)
{
    int end = 0, k = 0, hops = 0, len;
    for (;;) {
        if (at >= n)
            return 0;
        len = d->a[at++];
        if (len >= 0xC0) {
            if (at >= n || ++hops > 20)
                return 0;
            if (!end)
                end = at + 1;
            at = (len & 0x3F) << 8 | d->a[at];
            continue;
        }
        if (!len)
            break;
        if (len > 63 || at + len > n || k + len > 253)
            return 0;
        if (k)
            to[k++] = '.';
        copy(to + k, d->a + at, len);
        k += len;
        at += len;
    }
    to[k] = 0;
    return end ? end : at;
}
/** @brief One server asked. @return the answer's length, 0: none in time,
 *         -1: it cannot be asked, -2: the program gave up */
static int dns_ask(TASK FAR *t, DWORD server, DNS FAR *d, DWORD ms, BOOL tcp)
{
    ADDR a;
    SOCK s;
    int n = -1, got, want, k;
    DWORD start = GetTickCount(), gone;
    clear(&a, sizeof a);
    a.family = 2; a.port = swap16(53); a.ip = server;
    s = SOCKET(2, tcp ? 1 : 2, 0);
    if (s == NOSOCK)
        return -1;
    if (!CONNECT(s, &a, sizeof a)) {
        if (tcp) {
            BYTE len[2];
            len[0] = HIBYTE(d->qn); len[1] = LOBYTE(d->qn);
            n = SEND(s, (LPSTR)len, 2, 0) == 2 && SEND(s, (LPSTR)d->q, d->qn, 0) == d->qn ? 0 : -1;
        } else
            n = SEND(s, (LPSTR)d->q, d->qn, 0) == d->qn ? 0 : -1;
    }
    got = 0; want = 2;
    while (!n) {
        gone = GetTickCount() - start;
        if (gone >= ms)
            break;
        k = wait_read(s, ms - gone);
        if (k <= 0) {
            n = k;
            break;
        }
        if (tcp) {                      /* its length, then it */
            k = RECV(s, (LPSTR)d->a + got, want - got, 0);
            if (k <= 0) {
                n = -1;
                break;
            }
            got += k;
            if (got == 2 && want == 2) {
                want = be16(d->a);
                got = 0;
                if (want < 12)
                    n = -1;
                if (want > MAXMSG)
                    want = MAXMSG;
            } else if (got == want)
                n = got;
        } else {
            k = RECV(s, (LPSTR)d->a, MAXMSG, 0);
            if (k < 0) {
                n = -1;
                break;
            }
            if (k >= 12 && *(WORD FAR *)d->a == *(WORD FAR *)d->q && d->a[2] & 0x80)
                n = k;                  /* (another one's: go on waiting) */
        }
    }
    if (n < 0 && t->error == EINTR)
        n = -2;
    CLOSESOCKET(s);
    return n;
}
/** @brief What an answer says. @param type 1 addresses, 12 a name
 *  @return 0 it is there, or the error */
static int dns_read(TASK FAR *t, DNS FAR *d, int n, WORD type)
{
    FOUND FAR *f = &t->found;
    int at = 12, count, i, len;
    WORD kind;
    DWORD life;
    switch (d->a[3] & 15) {
    case 0: break;
    case 2: return ETRYAGAIN;
    case 3: return EHOSTNOTFOUND;
    default: return ENORECOVERY;
    }
    for (i = be16(d->a + 4); i; i--)
        if (!(at = dns_name(d, n, at, d->text)) || (at += 4) > n)
            return ENORECOVERY;
    d->life = 0xFFFFFFFF;
    for (count = be16(d->a + 6); count; count--) {
        at = dns_name(d, n, at, d->text);
        if (!at || at + 10 > n)
            break;
        kind = be16(d->a + at);
        life = (DWORD)be16(d->a + at + 4) << 16 | be16(d->a + at + 6);
        len = be16(d->a + at + 8);
        at += 10;
        if (len < 0 || at + len > n)
            break;
        if (kind == 5 && type == 1)     /* another name for the one that follows */
            add_alias(f, d->text);
        else if (kind == type) {
            if (type == 1 && len == 4) {
                if (!f->nip)
                    f->name = keep(f, d->text);
                add_ip(f, *(DWORD FAR *)(d->a + at));
            } else if (type == 12 && dns_name(d, n, at, d->text)) {
                if (f->name == 0xFFFF)
                    f->name = keep(f, d->text);
                else
                    add_alias(f, d->text);
            }
        }
        if ((kind == 5 || kind == type) && life < d->life)
            d->life = life;
        at += len;
    }
    return type == 1 ? f->nip ? 0 : ENODATA : f->name == 0xFFFF ? ENODATA : 0;
}
/** @brief One question to all servers, four times, more patient each time.
 *  @return 0 or the error */
static int dns_query(TASK FAR *t, DNS FAR *d, LPCSTR name, WORD type)
{
    int round, i, n, last = ETRYAGAIN;
    DWORD ms;
    if (!dns_question(d, name, type))
        return EHOSTNOTFOUND;
    for (round = 0; round < 4; round++) {
        ms = 4000L * (round + 1);
        if (round)
            ms /= d->nserver;
        for (i = 0; i < d->nserver; i++) {
            if (t->namecancel)
                return EINTR;
            n = dns_ask(t, d->server[i], d, ms, FALSE);
            if (n > 0 && d->a[2] & 2) {                 /* cut short: all of it by TCP */
                int m = dns_ask(t, d->server[i], d, 8000, TRUE);
                if (m == -2)
                    return EINTR;
                if (m > 0)
                    n = m;
            }
            if (n == -2)
                return EINTR;
            if (n <= 0)
                continue;
            last = dns_read(t, d, n, type);
            if (last != ETRYAGAIN && last != ENORECOVERY)
                return last;
        }
    }
    return last;
}
static void nothing(FOUND FAR *f) { f->nip = f->nalias = 0; f->used = 0; f->name = 0xFFFF; }

/** @brief A name asked for, unless its answer is still known. */
static int dns_known(TASK FAR *t, DNS FAR *d, LPCSTR name)
{
    int r;
    if (recall(t, name, 0))
        return 0;
    nothing(&t->found);
    r = dns_query(t, d, name, 1);
    if (!r)
        remember(t, name, d->life);
    return r;
}

/** @brief DNS asked for a name, with our domains behind it, or an address.
 *  @return 0 or the error; ENODATA too when there is no server */
static int dns(TASK FAR *t, LPCSTR name, DWORD ip)
{
    HGLOBAL h = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, sizeof(DNS));
    DNS FAR *d;
    LPCSTR p;
    int r, i, n;
    BOOL dots = FALSE, some = FALSE;    /* (some: a name is there, without an address) */
    if (!h)
        return ENOBUFS;
    d = (DNS FAR *)GlobalLock(h);
    if (!dns_settings(d))
        r = ENODATA;
    else if (!name) {
        wsprintf(d->full, "%d.%d.%d.%d.in-addr.arpa", HIBYTE(HIWORD(ip)), LOBYTE(HIWORD(ip)), HIBYTE(LOWORD(ip)), LOBYTE(LOWORD(ip)));
        r = dns_query(t, d, d->full, 12);
        if (!r) {
            add_ip(&t->found, ip);
            remember(t, d->full, d->life);
        }
    } else {
        n = lstrlen(name);
        for (p = name; *p; p++)
            dots |= *p == '.';
        r = EHOSTNOTFOUND;
        if (n > 253)
            n = 0;
        if (n && dots)
            some = (r = dns_known(t, d, name)) == ENODATA;
        if (n && name[n - 1] != '.')
            for (i = 0; i < d->nsuffix && (r == EHOSTNOTFOUND || r == ENODATA); i++) {
                lstrcpy(d->full, name);
                d->full[n] = '.';
                lstrcpy(d->full + n + 1, d->suffix[i]);
                r = dns_known(t, d, d->full);
                some |= r == ENODATA;
            }
        if (n && !dots && (r == EHOSTNOTFOUND || r == ENODATA)) {
            r = dns_known(t, d, name);
        }
        if (some && r == EHOSTNOTFOUND)
            r = ENODATA;
    }
    GlobalUnlock(h);
    GlobalFree(h);
    return r;
}

/* ---- NetBIOS ---- */

/** @brief NetBIOS over TCP/IP asked for a computer's address (WINS,
 *         broadcast, LMHOSTS). It waits without the program's hook. */
static BOOL netbt(TASK FAR *t, LPCSTR name)
{
    DWORD api = vxd_entry(0x49B);
    HGLOBAL h;
    BYTE FAR *b;                        /* NCB, then room for the answers */
    int n = lstrlen(name), i;
    BOOL ok = FALSE;
    if (!api || n > 15)
        return FALSE;
    h = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 64 + 512);
    if (!h)
        return FALSE;
    b = (BYTE FAR *)GlobalLock(h);
    if (!vxd_call(api, 0, 0x74, b + 64, 0x1B7) && *(WORD FAR *)(b + 64)) {
        b[0x30] = b[66];                /* the first adapter */
        clear(b + 64, 512);
        b[0] = 0x78;                    /* find a name */
        *(DWORD FAR *)(b + 4) = (DWORD)(LPSTR)(b + 64);
        *(WORD FAR *)(b + 8) = 256;
        for (i = 0; i < 15; i++)
            b[10 + i] = i < n ? (BYTE)(low(name[i]) >= 'a' && low(name[i]) <= 'z' ? name[i] & ~0x20 : name[i]) : ' ';
        netbios(b);
        if (!b[1] && *(WORD FAR *)(b + 64) == 1 && !(b[67] & 0x80)) {
            add_ip(&t->found, *(DWORD FAR *)(b + 64 + 15));
            t->found.name = keep(&t->found, name);
            ok = t->found.ip[0] != 0;
        }
    }
    GlobalUnlock(h);
    GlobalFree(h);
    return ok;
}

/* ---- the search ---- */

/** @brief Ask one after the other, in the order SYSTEM.INI [DNS] gives:
 *         ourselves, HOSTS, DNS, NetBIOS. @return what is found, or 0 */
static HOSTENT FAR *resolve(TASK FAR *t, LPCSTR name, DWORD ip)
{
    static const char *const keys[4] = { "LocalPriority", "HostsPriority", "DnsPriority", "NetbtPriority" };
    static const int normal[4] = { 499, 500, 2000, 2001 };
    int prio[4], i, best, r, error = ENODATA;
    BOOL use[4], any = FALSE, done = FALSE;
    char b[16];
    for (i = 0; i < 4; i++) {
        use[i] = setting("DNS", keys[i], b, 16) != 0;
        prio[i] = use[i] ? GetPrivateProfileInt("DNS", keys[i], 0, INI) : normal[i];
        any |= use[i];
    }
    if (!any)
        use[0] = use[1] = use[2] = use[3] = TRUE;
    t->naming = TRUE;
    t->namecancel = FALSE;
    done = recall(t, name, ip);
    while (!done) {
        for (best = -1, i = 0; i < 4; i++)
            if (use[i] && (best < 0 || prio[i] < prio[best]))
                best = i;
        if (best < 0)
            break;
        use[best] = FALSE;
        nothing(&t->found);
        switch (best) {
        case 0: done = local(t, name, ip); break;
        case 1: done = hosts(t, name, ip); break;
        case 2:
            r = dns(t, name, ip);
            done = !r;
            if (r)
                error = r;
            break;
        case 3:
            if (name && !t->namecancel && (done = netbt(t, name)) != 0)
                remember(t, name, 300);
            break;
        }
        if (t->namecancel || error == EINTR) {
            error = EINTR;
            done = FALSE;
            break;
        }
    }
    t->naming = t->namecancel = FALSE;
    if (!done) {
        t->error = error;
        return 0;
    }
    return hostent(t);
}

HOSTENT FAR *WSAPI GETHOSTBYNAME(LPCSTR name)
{
    TASK FAR *t = enter(TRUE);
    DWORD ip;
    if (!t)
        return 0;
    if (!name || IsBadStringPtr(name, 256) || !*name) {
        t->error = ENORECOVERY;
        return 0;
    }
    ip = digit(*name) ? INET_ADDR(name) : 0xFFFFFFFF;
    if (ip != 0xFFFFFFFF) {             /* an address already: itself */
        nothing(&t->found);
        t->found.name = keep(&t->found, name);
        add_ip(&t->found, ip);
        return hostent(t);
    }
    return resolve(t, name, 0);
}
HOSTENT FAR *WSAPI GETHOSTBYADDR(DWORD FAR *addr, int len, int type)
{
    TASK FAR *t = enter(TRUE);
    if (!t)
        return 0;
    if (!addr || len != 4 || type != 2 || IsBadReadPtr(addr, 4) || !*addr || *addr == 0xFFFFFFFF) {
        t->error = ENORECOVERY;
        return 0;
    }
    return resolve(t, 0, *addr);
}

/* ---- answers by message ---- */

static HWND server;
static WORD serial;
/** @brief WSASRV.EXE's window; it is started if need be. @return 0: there is none */
static HWND async(void)
{
    if (server && IsWindow(server))
        return server;
    server = FindWindow(SRV_CLASS, SRV_TITLE);
    if (!server && WinExec("WSASRV.EXE", SW_HIDE) >= 32)
        server = FindWindow(SRV_CLASS, SRV_TITLE);
    return server;
}
void async_start(void) { async(); }
static HANDLE next(void) { if (!++serial) serial = 1; return (HANDLE)serial; }

/** @brief A name or address for WSASRV.EXE to look up. */
static HANDLE hand_over(HWND w, UINT msg, WORD op, LPCSTR what, int len, int type, LPSTR buf, int buflen)
{
    TASK FAR *t = enter(TRUE);
    REQUEST FAR *q;
    LPSTR p;
    HGLOBAL h;
    HANDLE id;
    if (!t)
        return 0;
    if (!what) {
        t->error = EFAULT;
        return 0;
    }
    if (op == 2)
        len = lstrlen(what) + 1;
    if (!async() || !(h = GlobalAlloc(GMEM_SHARE | GMEM_ZEROINIT | GMEM_FIXED, sizeof *q))) {
        t->error = ENOBUFS;
        return 0;
    }
    q = (REQUEST FAR *)GlobalLock(h);
    h = GlobalAlloc(GMEM_SHARE | GMEM_ZEROINIT | GMEM_FIXED, len);
    if (!h) {
        GlobalFree((HGLOBAL)HIWORD(q));
        t->error = ENOBUFS;
        return 0;
    }
    p = (LPSTR)GlobalLock(h);
    copy(p, what, len);
    id = next();
    q->handle = (WORD)id; q->op = op; q->wnd = w; q->msg = msg; q->what = p;
    q->len = op == 1 ? len : 0; q->type = op == 1 ? type : 0;
    q->buf = buf; q->buflen = buflen; q->task = GetCurrentTask();
    if (!PostMessage(server, WM_REQUEST, 0, (LPARAM)q)) {
        GlobalFree((HGLOBAL)HIWORD(p));
        GlobalFree((HGLOBAL)HIWORD(q));
        t->error = ENOBUFS;
        return 0;
    }
    Yield();
    return id;
}
HANDLE WSAPI WSAASYNCGETHOSTBYNAME(HWND w, UINT msg, LPCSTR name, LPSTR buf, int len) { return hand_over(w, msg, 2, name, 0, 0, buf, len); }
HANDLE WSAPI WSAASYNCGETHOSTBYADDR(HWND w, UINT msg, LPCSTR a, int alen, int type, LPSTR buf, int len)
{
    return hand_over(w, msg, 1, a, alen, type, buf, len);
}
int WSAPI WSACANCELASYNCREQUEST(HANDLE h)
{
    TASK FAR *t = enter(FALSE);
    LRESULT r;
    if (!t)
        return -1;
    if (!server || !IsWindow(server))
        return fail(t, EINVAL);
    r = SendMessage(server, WM_CANCEL, (WPARAM)h, 0L);
    return r ? fail(t, (int)r) : 0;
}

/** @brief A protocol or service as one piece behind a pointer: the record,
 *         the aliases' list, the names; its message is posted at once.
 *  @param head bytes of the record @param more SERVICES' protocol, or 0 */
static HANDLE deliver(TASK FAR *t, HWND w, UINT msg, LPVOID rec, int head, LPSTR name, LPSTR FAR *alias, LPSTR more, LPSTR buf, int len)
{
    HANDLE id = next();
    int need = 0, n, i, error = 0;
    LPSTR p;
    LPSTR FAR *list;
    if (!rec)
        error = t->error;
    else {
        for (n = 0; alias[n]; n++)
            need += lstrlen(alias[n]) + 1;
        need += head + (n + 1) * 4 + lstrlen(name) + 1 + (more ? lstrlen(more) + 1 : 0);
        if (len < need || !buf)
            error = ENOBUFS;
        else {
            clear(buf, need);
            copy(buf, rec, head);
            list = (LPSTR FAR *)(buf + head);
            p = (LPSTR)(list + n + 1);
            lstrcpy(p, name); *(LPSTR FAR *)buf = p; p += lstrlen(p) + 1;
            *(LPSTR FAR *FAR *)(buf + 4) = list;
            if (more) { lstrcpy(p, more); *(LPSTR FAR *)(buf + 10) = p; p += lstrlen(p) + 1; }
            for (i = 0; i < n; i++) { lstrcpy(p, alias[i]); list[i] = p; p += lstrlen(p) + 1; }
        }
    }
    if (!PostMessage(w, msg, (WPARAM)id, MAKELPARAM(need, error))) {
        t->error = ENOBUFS;
        return 0;
    }
    return id;
}
static HANDLE async_serv(HWND w, UINT msg, LPCSTR name, WORD port, LPCSTR proto, LPSTR buf, int len)
{
    TASK FAR *t = enter(TRUE);
    SERVENT FAR *s;
    if (!t)
        return 0;
    s = service(t, name, port, proto);
    return deliver(t, w, msg, s, sizeof *s, t->serv.name, t->servalias, t->serv.proto, buf, len);
}
static HANDLE async_proto(HWND w, UINT msg, LPCSTR name, int num, LPSTR buf, int len)
{
    TASK FAR *t = enter(TRUE);
    PROTOENT FAR *p;
    if (!t)
        return 0;
    p = protocol(t, name, num);
    return deliver(t, w, msg, p, sizeof *p, t->proto.name, t->protoalias, 0, buf, len);
}
HANDLE WSAPI WSAASYNCGETSERVBYNAME(HWND w, UINT msg, LPCSTR name, LPCSTR proto, LPSTR buf, int len)
{
    return async_serv(w, msg, name ? name : "", 0, proto, buf, len);
}
HANDLE WSAPI WSAASYNCGETSERVBYPORT(HWND w, UINT msg, WORD port, LPCSTR proto, LPSTR buf, int len) { return async_serv(w, msg, 0, port, proto, buf, len); }
HANDLE WSAPI WSAASYNCGETPROTOBYNAME(HWND w, UINT msg, LPCSTR name, LPSTR buf, int len) { return async_proto(w, msg, name ? name : "", 0, buf, len); }
HANDLE WSAPI WSAASYNCGETPROTOBYNUMBER(HWND w, UINT msg, int num, LPSTR buf, int len) { return async_proto(w, msg, 0, num, buf, len); }
