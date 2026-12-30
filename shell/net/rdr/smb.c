/**
 * @file smb.c
 * @brief NETRDR.EXE: servers, connections and the Server Message Blocks that
 * are sent for DOS's functions: one at a time, each with its answer.
 */
#include <dos.h>
#include <i86.h>
#include <stdlib.h>
#include <string.h>
#include "rdr.h"

struct conn conns[CONNS];
static struct server servers[SERVERS];
char my_name[16], my_group[16], my_user[21], my_password[15], kept[16], my_root[80];
u8 kept_length;

/* ---- one message ---- */

#define HEAD 33                         /* to the words: FFh SMB, command, ... */
static u8 m[HEAD + 64 + ROOM + 2 * LONGEST];    /* the request, then the answer */
static u16 m_length;                    /* the request's length; the answer's */
static u8 *put;                         /* where the next byte of the request goes */
static u8 *words;                       /* the answer's words */
static u8 *data;                        /* and its bytes */
static u16 ndata;

#define W(p) (*(u16 *)(p))
#define D(p) (*(u32 *)(p))

static void begin(u8 command, int nwords)
{
    memset(m, 0, HEAD + nwords * 2);
    D(m) = 0x424D53FF;
    m[4] = command;
    W(m + 26) = _psp;
    m[32] = nwords;
    put = m + HEAD;
}

static void word(u16 w) { W(put) = w; put += 2; }
static void dword(u32 d) { D(put) = d; put += 4; }
/** @brief After the words: the bytes, whose number finish() fills in */
static void bytes(void) { put = m + HEAD + m[32] * 2 + 2; }

static void text(const char *s)
{
    while ((*put++ = *s++) != 0) ;
}

/** @brief A password's length as it is sent to this server, and then it itself. */
static u16 password_length(struct server *s, const char *password)
{
#ifdef FULL
    if (s->encrypts && *password) return 24;
#endif
    (void)s;
    return strlen(password) + 1;
}

static void put_password(struct server *s, const char *password)
{
#ifdef FULL
    if (s->encrypts && *password) {
        lm_answer(password, s->challenge, put);
        put += 24;
        return;
    }
#endif
    (void)s;
    text(password);
}

static void with(u8 kind, const char *s) { *put++ = kind; text(s); }

static void finish(void)
{
    W(m + HEAD + m[32] * 2) = put - (m + HEAD + m[32] * 2 + 2);
    m_length = put - m;
}

/** @brief The error in an answer, as DOS's */
static int error_in(void)
{
    u16 code = W(m + 7);
    switch (m[5]) {
    case 0: return 0;
    case 1: return code;                /* DOS's own */
    case 3: return code < 32 ? code : E_GENERAL;    /* the hardware's: 19 and on */
    case 2:
        switch (code) {
        case 2: return E_PASSWORD;
        case 4: return E_DENIED;
        case 5: return E_DELETED;       /* the tree's number is none */
        case 6: return E_NONAME;
        case 7: return E_TYPE;
        case 49: return 61;
        case 50: return 62;
        case 51: return 63;
        case 81: case 82: return 72;
        case 87: case 88: case 89: case 90: return 71;
        case 91: return E_GONE;         /* the user's number is none */
        case 0xFFFF: case 64: return E_NOTSUPP;
        }
    }
    return E_NETERR;
}

/** @brief The session is lost, and what belonged to it. */
static void drop(struct server *s)
{
    int i;
    if (s->on) nb_hangup(s->adapter, s->session);
    s->on = 0;
    for (i = 0; i < CONNS; i++)
        if (conns[i].server == s && conns[i].on) {
            conns[i].on = 0;
            files_lost(conns + i);
        }
}

/** @brief Takes the answer in m apart. @return -1: it is none */
static int look(u16 n)
{
    u8 *p;
    if (n < HEAD + 2 || D(m) != 0x424D53FF) return -1;
    words = m + HEAD;
    p = words + m[32] * 2;
    if (p + 2 > m + n) return -1;
    data = p + 2;
    ndata = W(p);
    if (ndata > m + n - data) return -1;
    memset(m + n, 0, sizeof m - n > 16 ? 16 : sizeof m - n);        /* (words that are not there are 0) */
    return error_in();
}

static void nothing_ahead(void);

/** @brief Sends the request and takes the answer. */
static int talk(struct server *s, struct conn *c)
{
    u16 n = sizeof m;
    int e;
    u8 command = m[4];
    if (command != 0x0A) nothing_ahead();
    W(m + 28) = s->uid;
    if (c) W(m + 24) = c->tid;
    finish();
    if (!(e = nb_send(s->adapter, s->session, m, m_length)))
        do {
            n = sizeof m;
            e = nb_receive(s->adapter, s->session, m, &n);
        } while (!e && n > 9 && !(m[9] & 0x80));                /* (a request of the server's: not for us) */
    if (e && e != E_MORE) { drop(s); return e; }
    e = look(n);
    if (e < 0 || m[4] != command) {     /* (nobody knows what it has done: the server is to forget it all) */
        drop(s);
        return E_NETERR;
    }
    if (e == E_DELETED && c) { c->on = 0; files_lost(c); }
    if (e == E_GONE) drop(s);
    return e;
}

/* ---- servers ---- */

/** @brief The answer to the negotiation, and the logon where it needs one. */
static int greet(struct server *s)
{
    static const char dialects[] = "\2PC NETWORK PROGRAM 1.0\0\2MICROSOFT NETWORKS 3.0\0\2DOS LM1.2X002";
    int e;
    s->uid = 0;
    begin(0x72, 0);
    bytes();
    memcpy(put, dialects, sizeof dialects);
    put += sizeof dialects;
    if ((e = talk(s, 0)) != 0) return e;
    if (W(words) > 2) return E_NOTSUPP;
    s->dialect = W(words);
    s->user_level = 0;
    s->room = 0;                        /* (the core protocol says it with each connection) */
    if (!s->dialect || m[32] < 13) return 0;
    s->user_level = words[2] & 1;
    s->room = W(words + 4);
    s->raw = W(words + 10);
    s->key = D(words + 12);
#ifdef FULL
    s->encrypts = words[2] & 2 && ndata >= 8;
    memcpy(s->challenge, data, 8);
#endif
    begin(0x73, 10);
    word(0xFF);                         /* nothing follows this one */
    word(0);
    word(sizeof m);
    word(1);
    word(0);
    dword(s->key);
    word(password_length(s, my_password));
    dword(0);
    bytes();
    put_password(s, my_password);
    text(my_user);
    if ((e = talk(s, 0)) != 0) return e;
    s->uid = W(m + 28);
    return 0;
}

static int server_ready(struct server *s)
{
    int e;
    if (s->on) return 0;
    if ((e = nb_call(s->name, &s->adapter, &s->session)) != 0) return e;
    s->on = 1;
    if ((e = greet(s)) != 0) drop(s);
    return e;
}

/** @brief The server of \\SERVER\NAME; a new one when there is none. */
static struct server *server_of(const char *remote)
{
    struct server *s, *free = 0;
    int n = strcspn(remote + 2, "\\");
    if (n < 1 || n > 15) return 0;
    for (s = servers; s < servers + SERVERS; s++) {
        if (s->uses && !memcmp(s->name, remote + 2, n) && !s->name[n]) return s;
        if (!s->uses && !free) free = s;
    }
    if (!free) return 0;
    memset(free, 0, sizeof *free);
    memcpy(free->name, remote + 2, n);
    return free;
}

/* ---- connections ---- */

static u8 user_password;
static const char *const kinds[] = { "?????", "IPC", "?????", "LPT1:", "A:" };

static int tree(struct conn *c)
{
    struct server *s = c->server;
    const char *password = *c->password ? c->password : s->user_level ? "" : my_password;
    int e;
    if (s->dialect) {
        begin(0x75, 4);
        word(0xFF);
        word(0);
        word(0);
        word(password_length(s, password));
        bytes();
        put_password(s, password);
        text(c->remote);
        text(kinds[c->kind]);
        if ((e = talk(s, 0)) != 0) return e;
    } else {
        begin(0x70, 0);
        bytes();
        with(4, c->remote);
        with(4, password);
        with(4, kinds[c->kind]);
        if ((e = talk(s, 0)) != 0) return e;
        s->room = W(words);
    }
    c->tid = s->dialect ? W(m + 24) : W(words + 2);
    c->on = 1;
    user_password = s->user_level;
    return 0;
}

int conn_ready(struct conn *c)
{
    int e = server_ready(c->server);
    return e || c->on ? e : tree(c);
}

struct conn *conn_find(const char *local, const char *remote)
{
    struct conn *c;
    for (c = conns; c < conns + CONNS; c++)
        if (c->used && !strcmp(c->local, local) && (*local || !strcmp(c->remote, remote))) return c;
    return 0;
}

struct conn *conn_of_drive(int letter)
{
    struct conn *c;
    for (c = conns; c < conns + CONNS; c++)
        if (c->used && c->local[0] == letter && c->local[1] == ':') return c;
    return 0;
}

int conn_add(const char *local, const char *remote, const char *password, int kind, int later, struct conn **made)
{
    struct conn *c;
    int e;
    if (remote[0] != '\\' || remote[1] != '\\' || strlen(remote) >= sizeof c->remote || !strchr(remote + 2, '\\')) return E_NONAME;
    for (c = conns; c < conns + CONNS && c->used; c++) ;
    if (c == conns + CONNS) return 84;
    memset(c, 0, sizeof *c);
    strcpy(c->local, local);
    strcpy(c->remote, remote);
    strncpy(c->password, password, sizeof c->password - 1);
    c->kind = kind;
    if (!(c->server = server_of(remote))) return 71;
    if (!strncmp(remote + 2, my_name, strlen(my_name)) && remote[2 + strlen(my_name)] == '\\') return 2106;
    if (!later && (e = conn_ready(c)) != 0) {
        if (c->server->on && !c->server->uses) drop(c->server);
        return e;
    }
    c->used = 1;
    c->server->uses++;
    if (made) *made = c;
    return 0;
}

int last_was_user(void) { return user_password; }

int conn_delete(struct conn *c, int force)
{
    struct server *s = c->server;
    if (c->opens && !force) return 2401;
    if (c->on) {
        files_lost(c);
        begin(0x71, 0);
        bytes();
        talk(s, c);
    }
    c->on = c->used = 0;
    if (!--s->uses) drop(s);
    return 0;
}


#define READY(c) { int e_ = conn_ready(c); if (e_) return e_; }

static int is_lost(int e) { return e == E_GONE || e == E_DELETED || e == E_NETERR; }

/* ---- files ---- */

int smb_path(struct conn *c, u8 command, u16 attr, const char *path, const char *other)
{
    int e, i;
    for (i = 0; ; i++) {
        READY(c);
        begin(command, command == 6 || command == 7 ? 1 : 0);
        if (m[32]) word(attr);
        bytes();
        with(4, path);
        if (other) with(4, other);
        e = talk(c->server, c);
        if (!is_lost(e) || i) return e;
    }
}

/** @brief SMB's time: seconds since 1970, by the clock on the wall */
static u32 to_seconds(u16 time, u16 date)
{
    static const u16 before[] = { 0, 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 334, 334, 334 };
    u16 y = date >> 9, mon = date >> 5 & 15, d = date & 31;
    u32 days;
    if (!date) return 0;
    days = 3652 + y * 365UL + (y + 3) / 4 + before[mon] + d - 1 + (mon > 2 && !(y & 3));
    return days * 86400 + (time >> 11) * 3600UL + (time >> 5 & 63) * 60 + (time & 31) * 2;
}

static void from_seconds(u32 t, struct found *f)
{
    static const u8 length[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    u32 days = t / 86400, rest = t % 86400;
    u16 y, mon, n;
    f->time = f->date = 0;
    if (days < 3652) return;
    days -= 3652;
    for (y = 0; days >= (n = y & 3 ? 365 : 366); y++) days -= n;
    for (mon = 0; days >= (n = length[mon] + (mon == 1 && !(y & 3))); mon++) days -= n;
    f->date = y << 9 | mon + 1 << 5 | (u16)days + 1;
    f->time = (u16)(rest / 3600) << 11 | (u16)(rest % 3600 / 60) << 5 | (u16)(rest % 60) / 2;
}

int smb_open(struct conn *c, const char *path, u16 mode, u16 *fid, struct found *f)
{
    int e, i;
    for (i = 0; ; i++) {
        READY(c);
        begin(2, 2);
        word(mode);
        word(0x16);                     /* hidden ones, too */
        bytes();
        with(4, path);
        e = talk(c->server, c);
        if (!is_lost(e) || i) break;
    }
    if (e) return e;
    *fid = W(words);
    f->attr = words[2];
    from_seconds(D(words + 4), f);
    f->size = D(words + 8);
    c->opens++;
    return 0;
}

int smb_create(struct conn *c, const char *path, u8 attr, int only_new, u16 *fid)
{
    int e;
    READY(c);
    begin(only_new ? 0x0F : 3, 3);
    word(attr);
    dword(0);
    bytes();
    with(4, path);
    if ((e = talk(c->server, c)) != 0) return e;
    *fid = W(words);
    c->opens++;
    return 0;
}

int smb_close(struct conn *c, u16 fid, u16 time, u16 date)
{
    if (!c->on) return E_HANDLE;
    begin(4, 3);
    word(fid);
    dword(to_seconds(time, date));
    bytes();
    if (c->opens) c->opens--;
    return talk(c->server, c);
}

int smb_flush(struct conn *c, u16 fid)
{
    if (!c->on) return E_HANDLE;
    begin(5, 1);
    word(fid);
    bytes();
    return talk(c->server, c);
}

/** @brief How many bytes of data fit into a message to or from this server */
static u16 fits(struct conn *c)
{
    u16 n = c->server->room;
    n = n > 64 + 48 ? n - 48 : 64;
    return n > ROOM ? ROOM : n;
}

/* What small reads one after the other get: a piece of one file, that was read ahead. It counts
 * for two ticks of the clock (0.1 s), and not past anything else that is asked of a server. */
static struct { struct conn *c; u16 fid, n; u32 at, next, time; u8 data[ROOM]; } ahead;

static void nothing_ahead(void) { ahead.n = 0; }

static u32 clock(void) { return *(u32 far *)MK_FP(0x40, 0x6C); }

static int read_now(struct conn *c, u16 fid, u32 at, void far *to, u16 *n);

int smb_read(struct conn *c, u16 fid, u32 at, void far *to, u16 *n)
{
    u16 skip;
    int e, goes_on = ahead.c == c && ahead.fid == fid && ahead.next == at;
    if (!c->on) { *n = 0; return E_HANDLE; }
    if (*n >= ROOM / 2) return read_now(c, fid, at, to, n);
    if (goes_on && ahead.n && clock() - ahead.time < 2 && at >= ahead.at && at + *n <= ahead.at + ahead.n) {
        skip = (u16)(at - ahead.at);
        _fmemcpy(to, ahead.data + skip, *n);
        ahead.next = at + *n;
        return 0;
    }
    ahead.c = c;
    ahead.fid = fid;
    ahead.n = 0;
    if (goes_on) {                      /* the second small one in a row: as much as fits */
        u16 got = fits(c);
        if ((e = read_now(c, fid, at, ahead.data, &got)) != 0) { *n = 0; return e; }
        ahead.n = got;
        ahead.at = at;
        ahead.time = clock();
        if (*n > got) *n = got;
        _fmemcpy(to, ahead.data, *n);
        e = 0;
    } else
        e = read_now(c, fid, at, to, n);
    ahead.next = at + *n;
    return e;
}

static int read_now(struct conn *c, u16 fid, u32 at, void far *to, u16 *n)
{
    u16 wanted = *n, one;
    int e;
    u8 huge *p = to;
    *n = 0;
    if (!c->on) return E_HANDLE;
    while (wanted) {
        one = wanted > fits(c) ? fits(c) : wanted;
        begin(0x0A, 5);
        word(fid);
        word(one);
        dword(at);
        word(wanted);
        bytes();
        if ((e = talk(c->server, c)) != 0) return *n && !is_lost(e) ? 0 : e;
        if (ndata < 3) break;
        ndata -= 3;
        if (ndata > W(words)) ndata = W(words);
        if (ndata > one) ndata = one;
        _fmemcpy(p, data + 3, ndata);
        p += ndata;
        at += ndata;
        *n += ndata;
        wanted -= ndata;
        if (ndata < one) break;
    }
    return 0;
}

int smb_write(struct conn *c, u16 fid, u32 at, const void far *from, u16 *n)
{
    u16 left = *n, one, empty = !left;
    int e;
    const u8 huge *p = from;
    *n = 0;
    if (!c->on) return E_HANDLE;
    while (left || empty) {             /* (0 bytes: the file ends here) */
        one = left > fits(c) ? fits(c) : left;
        begin(0x0B, 5);
        word(fid);
        word(one);
        dword(at);
        word(left);
        bytes();
        *put++ = 1;
        word(one);
        _fmemcpy(put, p, one);
        put += one;
        if ((e = talk(c->server, c)) != 0) return e;
        one = W(words) < one ? W(words) : one;
        if (empty || !one) break;       /* (a full disk: DOS sees it by the number) */
        p += one;
        at += one;
        *n += one;
        left -= one;
    }
    return 0;
}

int smb_lock(struct conn *c, u16 fid, int unlock, u32 at, u32 n)
{
    if (!c->on) return E_HANDLE;
    begin(unlock ? 0x0D : 0x0C, 5);
    word(fid);
    dword(n);
    dword(at);
    bytes();
    return talk(c->server, c);
}

int smb_end(struct conn *c, u16 fid, u32 *size)
{
    int e;
    if (!c->on) return E_HANDLE;
    begin(0x12, 4);
    word(fid);
    word(2);
    dword(0);
    bytes();
    if (!(e = talk(c->server, c))) *size = D(words);
    return e;
}

int smb_get_attr(struct conn *c, const char *path, struct found *f)
{
    int e = smb_path(c, 8, 0, path, 0);
    if (e) return e;
    f->attr = words[0];
    from_seconds(D(words + 2), f);
    f->size = D(words + 6);
    return 0;
}

int smb_set_attr(struct conn *c, const char *path, u16 attr)
{
    READY(c);
    begin(9, 8);
    word(attr);
    dword(0);
    bytes();
    with(4, path);
    with(4, "");
    return talk(c->server, c);
}

int smb_room(struct conn *c, u16 *units, u16 *blocks, u16 *size, u16 *free)
{
    int e, i;
    for (i = 0; ; i++) {
        READY(c);
        begin(0x80, 0);
        bytes();
        e = talk(c->server, c);
        if (!is_lost(e) || i) break;
    }
    if (e) return e;
    *units = W(words);
    *blocks = W(words + 2);
    *size = W(words + 4);
    *free = W(words + 6);
    return 0;
}

int smb_search(struct conn *c, const char *pattern, u8 attr, u8 *key, int next, struct found *f)
{
    int e, i;
    for (i = 0; ; i++) {
        READY(c);
        begin(0x81, 2);
        word(1);
        word(attr);
        bytes();
        with(4, next ? "" : pattern);
        *put++ = 5;
        word(next ? 21 : 0);
        if (next) { memcpy(put, key, 21); put += 21; }
        e = talk(c->server, c);
        if (!is_lost(e) || i || next) break;
    }
    if (e) return e;
    if (!W(words) || ndata < 3 + 43) return E_NOMORE;
    data += 3;
    memcpy(key, data, 21);
    f->attr = data[21];
    f->time = W(data + 22);
    f->date = W(data + 24);
    f->size = D(data + 26);
    memcpy(f->name, data + 30, 13);
    f->name[12] = 0;
    return 0;
}

/* ---- printers ---- */

int smb_print_open(struct conn *c, u16 *fid)
{
    int e, i;
    for (i = 0; ; i++) {
        READY(c);
        begin(0xC0, 2);
        word(0);
        word(1);                        /* as it is, no tabs made into blanks */
        bytes();
        with(4, my_user);
        e = talk(c->server, c);
        if (!is_lost(e) || i) break;
    }
    if (e) return e;
    *fid = W(words);
    c->opens++;
    return 0;
}

int smb_print(struct conn *c, u16 fid, const void far *from, u16 n)
{
    const u8 far *p = from;
    u16 one;
    int e;
    if (!c->on) return E_HANDLE;
    for (; n; n -= one, p += one) {
        one = n > fits(c) ? fits(c) : n;
        begin(0xC1, 2);
        word(fid);
        word(one);
        bytes();
        *put++ = 1;
        word(one);
        _fmemcpy(put, p, one);
        put += one;
        if ((e = talk(c->server, c)) != 0) return e;
    }
    return 0;
}

int smb_print_close(struct conn *c, u16 fid)
{
    if (!c->on) return E_HANDLE;
    begin(0xC2, 1);
    word(fid);
    bytes();
    if (c->opens) c->opens--;
    return talk(c->server, c);
}

/* ---- transactions ---- */

int smb_transact(u8 far *b)
{
    static char name[48];
    char far *s = *(char far * far *)b;
    u8 far *par = *(u8 far * far *)(b + 8), far *dat = *(u8 far * far *)(b + 0xC);
    u8 far *rpar = *(u8 far * far *)(b + 0x14), far *rdat = *(u8 far * far *)(b + 0x18);
    u16 npar = par ? *(u16 far *)(b + 0x1C) : 0, nsend = dat ? *(u16 far *)(b + 0x1E) : 0;
    u16 maxpar = rpar ? *(u16 far *)(b + 0x20) : 0, maxdat = rdat ? *(u16 far *)(b + 0x22) : 0;
    u16 gotp = 0, gotd = 0, n, at, move;
    struct conn *c;
    int i, e, made = 0;
    u8 *q;
    for (i = 0; i < 16 + 2 && s[i] && (i < 2 || s[i] != '\\'); i++) name[i] = s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i];
    if (i < 3 || s[i] != '\\') return E_PARAM;
    s += i;                             /* \PIPE\... */
    strcpy(name + i, "\\IPC$");
    if (npar + nsend + 64 + 64 > ROOM) return E_PARAM;
    if (!(c = conn_find("", name))) {
        if ((e = conn_add("", name, "", 1, 0, &c)) != 0) return e == E_NONAME ? 2141 : e;
        made = 1;
    }
    if ((e = conn_ready(c)) != 0) goto out;
    begin(0x25, 14);
    word(npar);
    word(nsend);
    word(maxpar);
    word(maxdat);
    word(0);
    word(0);
    dword(*(u32 far *)(b + 0x28));
    word(0);
    q = put;                            /* four more: the parameters' number and place, the data's */
    bytes();
    for (i = 0; s[i] && i < 40; i++) *put++ = s[i];
    *put++ = 0;
    if ((put - m) & 1) *put++ = 0;
    W(q) = npar;
    W(q + 2) = put - m;
    _fmemcpy(put, par, npar);
    put += npar;
    if ((put - m) & 1) *put++ = 0;
    W(q + 4) = nsend;
    W(q + 6) = put - m;
    _fmemcpy(put, dat, nsend);
    put += nsend;
    if ((e = talk(c->server, c)) != 0) goto out;
    if (m[32] < 10) {                   /* (go on, says the server: the answer comes by itself) */
        n = sizeof m;
        if ((e = nb_receive(c->server->adapter, c->server->session, m, &n)) != 0 || (e = look(n)) != 0) { if (e < 0) e = E_NETERR; goto out; }
    }
    for (;;) {                          /* the answer, in as many messages as it takes */
        n = W(words + 6);
        at = W(words + 8);
        move = W(words + 10);
        if (at + n <= sizeof m && move + n <= maxpar) { _fmemcpy(rpar + move, m + at, n); gotp += n; }
        n = W(words + 12);
        at = W(words + 14);
        move = W(words + 16);
        if (at + n <= sizeof m && move + n <= maxdat) { _fmemcpy(rdat + move, m + at, n); gotd += n; }
        if (gotp >= W(words) && gotd >= W(words + 2) || !W(words + 6) && !W(words + 12)) break;
        n = sizeof m;
        if ((e = nb_receive(c->server->adapter, c->server->session, m, &n)) != 0 || (e = look(n)) != 0) { if (e < 0) e = E_NETERR; break; }
    }
    *(u16 far *)(b + 0x20) = gotp;
    *(u16 far *)(b + 0x22) = gotd;
out:
    if (made) conn_delete(c, 1);
    return e;
}
