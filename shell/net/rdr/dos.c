/**
 * @file dos.c
 * @brief NETRDR.EXE: what DOS and programs ask of it (INT 2Fh AH=11h, INT 21h
 * AH=5Fh, INT 17h), DOS's tables of drives and open files, printers.
 */
#include <dos.h>
#include <i86.h>
#include <stdlib.h>
#include <string.h>
#include "rdr.h"

/* ---- DOS's tables ---- */

static u8 far *sda;                     /* its swappable data */
static u8 far *cds;                     /* the drives */
static u16 cds_size, drives;
static u8 dos4;                         /* 4.00 and later */
/* in the swappable data, 3.3 and 4.00 on: */
static u16 at_name1, at_name2, at_search, at_found, at_attr;

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))

/* a drive's entry */
#define CDS_FLAGS 0x43
#define CDS_ROOT  0x4F
/* an open file's */
#define SF_COUNT 0
#define SF_MODE  2
#define SF_ATTR  4
#define SF_FLAGS 5
#define SF_TIME  0x0D
#define SF_DATE  0x0F
#define SF_SIZE  0x11
#define SF_POS   0x15
#define SF_FID   0x19
#define SF_CONN  0x1B                   /* the connection's number + 1, and 5716h that says that it is ours */
#define SF_MARK  0x1D
#define SF_NAME  0x20
#define MARK     0x5716

int dos_start(void)
{
    union REGS r;
    struct SREGS s;
    u8 far *lists;
    segread(&s);
    r.x.ax = 0x5D06;
    intdosx(&r, &r, &s);
    sda = MK_FP(s.ds, r.x.si);
    r.h.ah = 0x52;
    intdosx(&r, &r, &s);
    lists = MK_FP(s.es, r.x.bx);
    dos4 = _osmajor >= 4;
    if (_osmajor < 3 || _osmajor == 3 && _osminor < 30) return 1;
    cds = *(u8 far * far *)(lists + 0x16);
    drives = lists[0x21];
    cds_size = dos4 ? 0x58 : 0x51;
    at_name1 = dos4 ? 0x292 : 0x27C;    /* (where the names' places are) */
    at_name2 = at_name1 + 2;
    at_search = dos4 ? 0x19E : 0x192;
    at_found = dos4 ? 0x1B3 : 0x1A7;
    at_attr = dos4 ? 0x24D : 0x23A;
    return 0;
}

static u8 far *drive_entry(int letter) { return cds + (letter - 'A') * cds_size; }

/** @brief What there is: 0 nothing, 1 a drive, -1 past LASTDRIVE */
int is_drive(int letter)
{
    if (letter < 'A' || letter - 'A' >= drives) return -1;
    return W(drive_entry(letter) + CDS_FLAGS) != 0;
}

/** @brief A drive's entry says that it is a network's. */
static void enter_drive(struct conn *c)
{
    u8 far *d = drive_entry(c->local[0]);
    d[0] = c->local[0];
    d[1] = ':';
    d[2] = '\\';
    d[3] = 0;
    _fmemset(d + 0x45, 0, 10);
    W(d + CDS_ROOT) = 2;
    W(d + CDS_FLAGS) = 0xC000;
}

int drive_take(struct conn *c)
{
    c->flags = W(drive_entry(c->local[0]) + CDS_FLAGS);
    enter_drive(c);
    return 0;
}

void drive_give(struct conn *c)
{
    u8 far *d = drive_entry(c->local[0]);
    W(d + CDS_FLAGS) = c->flags;
    d[3] = 0;
}

/** @brief Windows starts (1605h) and has ended (1606h; INT 2Fh, on the caller's stack). Each virtual machine has its own
 * table of drives, but we are there once: what Windows has connected and ended must be entered into DOS's own. */
void windows_does(int ends)
{
    static u16 before[26];              /* the flags of drives of ours, from before; 1: it was none */
    struct conn *c;
    int i;
    if (!ends) for (i = 0; i < 26; i++) before[i] = 1;
    else
        for (i = 0; i < 26 && i < drives; i++)
            if (before[i] != 1 && W(drive_entry('A' + i) + CDS_FLAGS) == 0xC000) {
                W(drive_entry('A' + i) + CDS_FLAGS) = before[i];
                drive_entry('A' + i)[3] = 0;
            }
    for (c = conns; c < conns + CONNS; c++)
        if (c->used && c->local[0] && c->local[1] == ':') {
            if (ends) enter_drive(c); else before[c->local[0] - 'A'] = c->flags;
        }
}

/** @brief Runs through all of DOS's open files. */
static u8 far *next_file(u8 far *f)
{
    static u8 far *block;
    static u16 left;
    u16 one = dos4 ? 0x3B : 0x35;
    if (!f) {
        union REGS r;
        struct SREGS s;
        static u8 far *first;
        if (!first) {
            segread(&s);
            r.h.ah = 0x52;
            intdosx(&r, &r, &s);
            first = *(u8 far * far *)MK_FP(s.es, r.x.bx + 4);
        }
        block = first;
        left = W(block + 4);
        f = block + 6 - one;
    }
    while (!left) {
        if (FP_OFF(*(u8 far * far *)block) == 0xFFFF) return 0;
        block = *(u8 far * far *)block;
        left = W(block + 4);
        f = block + 6 - one;
    }
    left--;
    return f + one;
}

struct conn *conn_of_file(u8 far *f)
{
    u16 n = W(f + SF_CONN);
    if (!(W(f + SF_FLAGS) & 0x8000) || W(f + SF_MARK) != MARK || !n || n > CONNS) return 0;
    return conns + n - 1;
}

#ifdef FULL
u16 running(void) { return W(sda + 0x10); }

u8 far *file_of_handle(u16 handle)
{
    u8 far *psp = MK_FP(W(sda + 0x10), 0), far *f;
    int n;
    if (handle >= W(psp + 0x32)) return 0;
    n = (*(u8 far * far *)(psp + 0x34))[handle];
    if (n == 0xFF) return 0;
    for (f = next_file(0); f && n; n--) f = next_file(f);
    return f && W(f + SF_COUNT) ? f : 0;
}

u16 file_number(u8 far *f) { return W(f + SF_FID); }

u16 far *file_state(u8 far *f) { return (u16 far *)(f + SF_SIZE); }
#endif

/** @brief The files of a connection that is no more: their numbers mean nothing now. */
void files_lost(struct conn *c)
{
    u8 far *f;
    for (f = next_file(0); f; f = next_file(f))
        if (W(f + SF_COUNT) && conn_of_file(f) == c) W(f + SF_FID) = 0xFFFF;
    c->opens = 0;
}

/* ---- names ---- */

static char path1[LONGEST], path2[LONGEST];

/** @brief The connection a name of DOS's belongs to, T:\DIR\FILE or \\SERVER\NAME\DIR\FILE; its
 * path on the server goes to path. @param made a connection that is only for this call */
static int name_error;                  /* why a name that is a computer's has no connection; 0: not such a name */

static struct conn *conn_of_name(u16 at, char *path)
{
    static char name[LONGEST];
    struct conn *c;
    char *p;
    int i;
    name_error = 0;
    at = W(sda + at);
    _fstrncpy(name, (char far *)MK_FP(FP_SEG(sda), at), LONGEST - 1);
    if (name[1] == ':') {
        if (!(c = conn_of_drive(name[0]))) return 0;
        p = name + 2;
    } else if (name[0] == '\\' && name[1] == '\\') {
        for (p = name + 2, i = 0; *p && (*p != '\\' || !i++); p++) ;
        if (!i) return 0;
        i = *p;
        *p = 0;
#ifdef FULL
        {
            char *q = strchr(name + 2, '\\');
            if (q && !strcmp(q, "\\PIPE")) {               /* \\COMPUTER\PIPE\NAME: below its IPC$ */
                strcpy(q, "\\IPC$");
                _fstrncpy(name + 64, (char far *)MK_FP(FP_SEG(sda), at + (q - name)), LONGEST - 65);
                strcpy(path, name + 64);
                if ((c = conn_find("", name)) != 0) return c;
                return (name_error = conn_add("", name, "", 1, 0, &c)) != 0 ? 0 : c;
            }
        }
#endif
        c = conn_find("", name);
        if (!c) {
            struct conn *o;             /* (one with a drive will do) */
            for (o = conns; o < conns + CONNS && !c; o++)
                if (o->used && !strcmp(o->remote, name)) c = o;
        }
        if (!c && (name_error = conn_add("", name, "", 2, 0, &c)) != 0) return 0;
        *p = i;
    } else
        return 0;
    strcpy(path, *p ? p : "\\");
    return c;
}

/* ---- open files ---- */

/** @brief A file's 11 letters in DOS's table */
static void name_11(u8 far *to, const char *path)
{
    const char *p = strrchr(path, '\\');
    int i = 0;
    _fmemset(to, ' ', 11);
    for (p = p ? p + 1 : path; *p; p++) {
        if (*p == '.') { i = 8; continue; }
        if (i < 11) to[i++] = *p;
    }
}

static void file_opened(u8 far *f, struct conn *c, const char *path, u16 fid, u16 mode, struct found *how)
{
    if (W(f + SF_MODE) & 0x8000) W(f + SF_MODE) |= 0xF0;       /* an FCB's */
    else W(f + SF_MODE) = mode & 0xFF;
    f[SF_ATTR] = how->attr;
    W(f + SF_FLAGS) = 0x8040 | (c->local[1] == ':' ? c->local[0] - 'A' : 0x3F);
    D(f + 7) = 0;
    W(f + SF_TIME) = how->time;
    W(f + SF_DATE) = how->date;
    D(f + SF_SIZE) = how->size;
    D(f + SF_POS) = 0;
    W(f + SF_FID) = fid;
    W(f + SF_CONN) = c - conns + 1;
    W(f + SF_MARK) = MARK;
    f[0x1F] = 0;
    name_11(f + SF_NAME, path);
}

/** @brief The clock, as a file has it */
static void now(u16 *time, u16 *date)
{
    u32 t = call_2f12(0x0D, 0);
    *date = (u16)t;
    *time = t >> 16;
}

static int open_file(u8 far *f, struct conn *c, u16 mode)
{
    struct found how;
    u16 fid;
    int e;
#ifdef FULL
    if (c->kind == 1) {
        u16 state;
        if ((e = smb_open_pipe(c, path1, mode & 0x7F, &fid, &state)) != 0) return e;
        memset(&how, 0, sizeof how);
        how.size = state;
        file_opened(f, c, path1, fid, mode, &how);
        return 0;
    }
#endif
    e = smb_open(c, path1, mode & 0x7F, &fid, &how);
    if (!e) file_opened(f, c, path1, fid, mode, &how);
    return e;
}

static int create_file(u8 far *f, struct conn *c, u16 attr, u16 mode, int only_new)
{
    struct found how;
    u16 fid;
    int e = smb_create(c, path1, attr, only_new, &fid);
    if (e) return e;
    if (mode != 2) {                    /* (the server opens it for all, compatibly) */
        smb_close(c, fid, 0, 0);
        if ((e = smb_open(c, path1, mode & 0x7F, &fid, &how)) != 0) return e;
    }
    now(&how.time, &how.date);
    how.attr = attr | 0x20;
    how.size = 0;
    file_opened(f, c, path1, fid, mode, &how);
    return 0;
}

/** @brief INT 21h AH=6Ch */
static int extended_open(u8 far *f, struct conn *c, struct regs far *g)
{
    u16 action = W(sda + 0x2DD), attr = W(sda + 0x2DF), mode = W(sda + 0x2E1), did;
    struct found how;
    int e = smb_get_attr(c, path1, &how);
    if (!e && how.attr & 0x18) return E_ACCESS;
    if (!e) {
        if (!(action & 3)) return E_EXISTS;
        did = action & 1 ? 1 : 3;
        e = did == 1 ? open_file(f, c, mode) : create_file(f, c, attr, mode, 0);
        goto end;
    }
    if (e != E_FILE) return e;
    if (!(action & 0x10)) return E_FILE;
    did = 2;
    e = create_file(f, c, attr, mode, 1);
end:
    if (!e) {                           /* (DOS does not hand it on: into the program's own CX, on its stack) */
        g->cx = did;
        W(*(u8 far * far *)(sda + 0x264) + 4) = did;
    }
    return e;
}

static int close_file(u8 far *f, struct conn *c)
{
    u16 flags = W(f + SF_FLAGS);
    int e;
    call_2f12(8, f);                    /* one less has it */
    if (W(f + SF_COUNT) != 0xFFFF && W(f + SF_COUNT)) return 0;
    W(f + SF_COUNT) = 0;
    if (W(f + SF_FID) == 0xFFFF) return E_HANDLE;
    /* (4000h: a program has set the time; 40h clear: written to) */
    e = flags & 0x4000 ? smb_close(c, W(f + SF_FID), W(f + SF_TIME), W(f + SF_DATE)) : smb_close(c, W(f + SF_FID), 0, 0);
    return e == E_HANDLE ? 0 : e;       /* (deleted meanwhile: there is nothing left to close) */
}

static int transfer(u8 far *f, struct conn *c, struct regs far *g, int out)
{
    void far *buffer = *(void far * far *)(sda + 0x0C);
    u16 n = g->cx;
    u32 at = D(f + SF_POS);
    int e;
    if (W(f + SF_FID) == 0xFFFF) return E_GONE;
    if (out ? (W(f + SF_MODE) & 3) == 0 : (W(f + SF_MODE) & 3) == 1) return E_ACCESS;
    if (out) {
        e = smb_write(c, W(f + SF_FID), at, buffer, &n);
        if (!g->cx) D(f + SF_SIZE) = at;
        else if (at + n > D(f + SF_SIZE) && c->kind != 1) D(f + SF_SIZE) = at + n;
        W(f + SF_FLAGS) &= ~0x40;
        if (!e) {
            u16 time, date;
            now(&time, &date);
            W(f + SF_TIME) = time;
            W(f + SF_DATE) = date;
        }
    } else
        e = smb_read(c, W(f + SF_FID), at, buffer, &n);
    D(f + SF_POS) = at + n;
    g->cx = n;
    return e;
}

/* ---- searches ---- */

/* The 21 bytes that DOS keeps between two calls are the server's, but for the first:
 * the drive and 80h. Of the last four, which a server leaves alone: the connection's number, what was looked for,
 * the server's first byte. */

static int answer_search(struct conn *c, u8 *key, struct found *f, u8 attr)
{
    u8 far *b = sda + at_search, far *e = sda + at_found;
    key[17] = c - conns + 1;
    key[18] = attr;
    key[19] = key[0];
    key[20] = 0x57;
    key[0] = 0x80 | (c->local[1] == ':' ? c->local[0] - 'A' : 0x3F);
    _fmemcpy(b, key, 21);
    name_11(e, f->name);
    if (f->name[0] == '.') { _fmemset(e, ' ', 11); _fmemcpy(e, f->name, strlen(f->name)); }
    e[11] = f->attr;
    _fmemset(e + 12, 0, 10);
    W(e + 0x16) = f->time;
    W(e + 0x18) = f->date;
    W(e + 0x1A) = 0;
    D(e + 0x1C) = f->size;
    return 0;
}

static int search(struct conn *c, int next)
{
    static u8 key[21];
    struct found f;
    u8 attr = sda[at_attr];
    int e;
    if (next) {
        _fmemcpy(key, sda + at_search, 21);
        c = conns + key[17] - 1;
        attr = key[18];
        key[0] = key[19];
    }
    e = smb_search(c, path1, attr, key, next, &f);
    if (e) return e == E_NOMORE && !next ? E_NOMORE : e;
    return answer_search(c, key, &f, attr);
}

/* ---- INT 2Fh AH=11h ---- */

static int name_call(u8 al, struct conn *c, struct regs far *g)
{
    u8 far *f = MK_FP(g->es, g->di);
    struct found how;
    int e;
    switch (al) {
    case 1: case 2: return smb_path(c, 1, 0, path1, 0);
    case 3: case 4: return smb_path(c, 0, 0, path1, 0);
    case 5:
        if (path1[1] && (e = smb_path(c, 0x10, 0, path1, 0)) != 0) return e == E_FILE ? E_PATH : e;
        return 0;
    case 0x0D: case 0x0E: return smb_set_attr(c, path1, g->word);
    case 0x0F: case 0x10:
        if ((e = smb_get_attr(c, path1, &how)) != 0) return e;
        g->ax = how.attr;
        g->bx = how.size >> 16;
        g->di = (u16)how.size;
        g->cx = how.time;
        g->dx = how.date;
        return -1;
    case 0x11: case 0x12: {
        struct conn *o = conn_of_name(at_name2, path2);
        return o != c ? E_DEVICE : smb_path(c, 7, 0x16, path1, path2);
    }
    case 0x13: case 0x14: return smb_path(c, 6, 0x06, path1, 0);
    case 0x15: case 0x16: return open_file(f, c, g->word);
    case 0x17: case 0x18: return create_file(f, c, g->word & 0xFF, 2, g->word >> 8);
    case 0x19: case 0x1B: return search(c, 0);
    case 0x2E: return extended_open(f, c, g);
    }
    return E_NOTSUPP;
}

static int file_call(u8 al, u8 far *f, struct conn *c, struct regs far *g)
{
    u32 size;
    int e;
    switch (al) {
    case 6: return close_file(f, c);
    case 7: return smb_flush(c, W(f + SF_FID));
    case 8: return transfer(f, c, g, 0);
    case 9: return transfer(f, c, g, 1);
    case 0x0A: case 0x0B:
        if (dos4) {
            u8 far *what = MK_FP(g->ds, g->dx);
            return smb_lock(c, W(f + SF_FID), (u8)g->bx, D(what), D(what + 4));
        }
        return smb_lock(c, W(f + SF_FID), al == 0x0B, (u32)g->cx << 16 | g->dx, (u32)g->si << 16 | g->word);
    case 0x21:
        if ((e = smb_end(c, W(f + SF_FID), &size)) != 0) return e;
        size += (u32)g->cx << 16 | g->dx;
        g->dx = size >> 16;
        g->ax = (u16)size;
        return -1;
    }
    return E_NOTSUPP;
}

static void put_text(struct regs far *g, const char *s, u16 room)
{
    char far *to = MK_FP(g->es, g->di);
    u16 n = strlen(s) + 1;
    if (room && n > room) n = room;
    _fmemcpy(to, s, n);
    if (n) to[n - 1] = 0;
}

static void get_text(char *to, const char far * far *from, int size)
{
    int i = 0;
    while (**from) {
        if (i < size - 1) to[i++] = **from;
        ++*from;
    }
    ++*from;
    to[i] = 0;
}

void far *helper;

/** @brief Ends everything. @return 0: another program has taken our interrupts */
static int end_all(void)
{
    int i;
    if (!unhook()) return 0;
#ifdef FULL
    mail_stop();
#endif
    if (helper) call_helper(7);
    print_all();
    for (i = 0; i < CONNS; i++)
        if (conns[i].used) {
            int drive = conns[i].kind == 4 && *conns[i].local;
            conn_delete(conns + i, 1);
            if (drive) drive_give(conns + i);
        }
    nb_stop();
    ipx_stop();
    return 1;
}

#ifdef FULL
static char logon_domain[16];
#endif

/** @brief What NET.EXE asks */
static int own_call(u8 al, struct regs far *g)
{
    const char far *p = MK_FP(g->ds, g->si);
    switch (al) {
    case 0x80: put_text(g, my_user, g->cx); g->cx = 0; return 0;
    case 0x81:
        get_text(my_user, &p, sizeof my_user);
        get_text(my_password, &p, sizeof my_password);
        return 0;
    case 0x84:
        switch ((u8)g->bx) {
        case 2: put_text(g, my_root, 0); return 0;
        case 3: put_text(g, my_name, 0); return 0;
        case 4: put_text(g, my_user, 0); return 0;
        case 5: put_text(g, my_group, 0); return 0;
        case 13:
            kept_length = g->cx < 15 ? g->cx : 15;
            _fmemcpy(kept, MK_FP(g->es, g->di), kept_length);
            return 0;
        case 14:
            if (g->cx > kept_length) g->cx = kept_length;
            _fmemcpy(MK_FP(g->es, g->di), kept, g->cx);
            return 0;
        }
        return E_FUNCTION;
    case 0x87:                          /* is it w16's? BX: its segment, to be freed when it has ended */
        if (g->cx != 0x5716) return -2;
        g->ax = 0x5716;
        if (g->bx == 1) g->bx = end_all() ? _psp : 0;           /* it ends */
        else g->bx = _psp;
        return -1;
#ifdef FULL                             /* the domain of the logon: the workgroup stays what it is */
    case 0x8D: put_text(g, logon_domain, g->cx); return 0;
    case 0x8E: get_text(logon_domain, &p, sizeof logon_domain); return 0;
#else
    case 0x8E: get_text(my_group, &p, sizeof my_group); return 0;
#endif
    }
    return -2;
}

/** @brief @return 0: not for us */
int serve_2f(struct regs far *g)
{
    u8 al = (u8)g->ax;
    struct conn *c = 0;
    u8 far *f;
    int e = -2;
    if (!al) { g->ax = 0x11FF; g->flags &= ~1; return 1; }
    switch (al) {
    case 6: case 7: case 8: case 9: case 0x0A: case 0x0B: case 0x21:
        f = MK_FP(g->es, g->di);
        if ((c = conn_of_file(f)) != 0) e = file_call(al, f, c, g);
        break;
    case 0x0C:
        f = MK_FP(g->es, g->di);
        if (FP_OFF(f) != 0xFFFF && f[1] == ':' && W(f + CDS_FLAGS) & 0x8000) c = conn_of_drive(f[0]);
        if (c) {
            u16 units, blocks, size, free;
            if (!(e = smb_room(c, &units, &blocks, &size, &free))) {
                g->ax = blocks & 0xFF;
                g->bx = units;
                g->cx = size;
                g->dx = free;
                e = -1;
            }
        }
        break;
    case 0x1A: case 0x1C:
        f = sda + at_search;
        if (f[0] & 0x80 && f[20] == 0x57 && f[17] && f[17] <= CONNS) e = conns[f[17] - 1].used ? search(0, 1) : E_NOMORE;
        break;
    case 0x1D: case 0x22:               /* a program ends, and with it what it has printed */
        print_all();
#ifdef FULL
        mail_program_ends(running());
#endif
        break;
    case 0x2D:
        if (conn_of_file(MK_FP(g->es, g->di))) e = 0;
        break;
    default:
        if (al >= 0x80) e = own_call(al, g);
        else if (al >= 1 && al <= 5 || al >= 0x0D && al <= 0x19 || al == 0x1B || al == 0x2E) {
            if ((c = conn_of_name(at_name1, path1)) != 0) e = name_call(al, c, g);
            else if (name_error) e = name_error;
        }
    }
    if (e == -2) return 0;
    if (e > 0) { g->ax = e; g->flags |= 1; }
    else {
        if (!e && al < 0x80) g->ax &= 0xFF;
        g->flags &= ~1;
    }
    return 1;
}

/* ---- INT 21h AH=5Fh ---- */

int get_name(char *to, const char far *from, int size)
{
    int i;
    for (i = 0; from[i]; i++) {
        if (i == size - 1) return 0;
        to[i] = from[i] >= 'a' && from[i] <= 'z' ? from[i] - 32 : from[i] == '/' ? '\\' : from[i];
    }
    to[i] = 0;
    return 1;
}

void port_only(char *name)
{
    if (name[1] != ':' && name[4] == ':') name[4] = 0;
    if (!strcmp(name, "PRN")) strcpy(name, "LPT1");
}

int connect(char *local, const char *remote, const char *password, int kind)
{
    struct conn *c;
    int e, later = kind & 0x80;
    kind &= 0x7F;
    if (*local) {
        if (local[1] == ':' && !local[2]) {
            if (kind != 4) return E_TYPE;
            if (conn_of_drive(local[0])) return E_REDIRECTED;
            if ((e = is_drive(local[0])) != 0) return e < 0 ? E_DRIVE : E_REDIRECTED;
        } else {
            port_only(local);
            if (memcmp(local, "LPT", 3) || local[3] < '1' || local[3] > '0' + PORTS || local[4]) return E_PARAM;
            if (kind != 3) return E_TYPE;
            if (conn_find(local, "")) return E_REDIRECTED;
        }
    } else {
        if (conn_find("", remote)) return 0;
        if (kind != 1) kind = 2;
    }
    if ((e = conn_add(local, remote, password, kind, later, &c)) != 0) return e;
    if (kind == 4) drive_take(c);
    return 0;
}

static int redirect(struct regs far *g)
{
    static char local[6], remote[48], password[15];
    const char far *p = MK_FP(g->es, g->di);
    int kind = (u8)g->bx, e;
    if (kind != 3 && kind != 4) return E_PARAM;
    if (!get_name(local, MK_FP(g->ds, g->si), sizeof local)) return E_PARAM;
    if (!get_name(remote, p, sizeof remote)) return E_NONAME;
    while (*p++) ;
    if (_fstrlen(p) >= sizeof password) return E_PASSWORD;
    _fstrcpy(password, p);
    e = connect(local, remote, password, kind);
    memset(password, 0, sizeof password);
#ifdef FULL
    if (!e) { g->ax = last_was_user() ? 3 : 2; return -1; }     /* (what kind of password it was) */
#endif
    return e;
}

static void print_end(int port);

int disconnect(struct conn *c, int force)
{
    int e;
    if (c->kind == 3) print_end(c->local[3] - '1');
    if ((e = conn_delete(c, force >= 2)) != 0) return e;
    if (c->kind == 4) drive_give(c);
    return 0;
}

static int unredirect(struct regs far *g)
{
    static char name[48];
    struct conn *c;
    if (!get_name(name, MK_FP(g->ds, g->si), sizeof name)) return E_DRIVE;
    if (name[0] == '\\') c = conn_find("", name);
    else {
        port_only(name);
        c = conn_find(name, "");
    }
    if (!c) return name[1] == ':' || name[0] == '\\' ? E_DRIVE : E_NOCONN;
    return disconnect(c, 0);
}

/** @brief A connection's place in the list: the drives, the printers, those without a name */
static int place(struct conn *c)
{
    return !*c->local ? 200 : c->kind == 3 ? 100 + c->local[3] - '0' : c->local[0];
}

struct conn *conn_number(int n)
{
    int i, at, best;
    for (at = 0; ; at = best) {         /* (each time the next one after the last) */
        struct conn *next = 0;
        best = 0x7FFF;
        for (i = 0; i < CONNS; i++) {
            int p = conns[i].used && conns[i].kind != 1 ? place(conns + i) : 0;
            if (p == 200) p += CONNS - i;       /* (the newest first) */
            if (p > at && p < best) { best = p; next = conns + i; }
        }
        if (!next || !n--) return next;
    }
}

/** @brief 5F02h, 5F05h: the list */
static int entry(struct regs far *g)
{
    struct conn *c = conn_number(g->bx);
    if (!c) return E_NOMORE;
    _fstrcpy(MK_FP(g->ds, g->si), c->local);
    _fstrcpy(MK_FP(g->es, g->di), c->remote);
    g->bx = (c->on ? 0 : 0x200) | (c->kind == 3 ? 3 : 4);
    g->cx = 0;
    return 0;
}

int serve_21(struct regs far *g)
{
    int e;
#ifdef FULL
    if (g->ax >> 8 == 0x5E) return serve_5e(g);
#endif
    switch ((u8)g->ax) {
    case 0: case 1: case 6: case 7: case 8: return 0;           /* DOS's own */
    case 2: case 5: e = entry(g); break;
    case 3: e = redirect(g); break;
    case 4: e = unredirect(g); break;
#ifdef FULL
    case 0x30: g->ax = 251; e = -1; break;
#else
    case 0x30: g->ax = 100; e = -1; break;
#endif
    case 0x3D: e = smb_transact(MK_FP(g->ds, g->si)); break;
    case 0x81: {                        /* the adapters, 6 bytes each: its number, 1, flags */
        u8 far *to = MK_FP(g->es, g->di);
        u16 n = 0;
        int a;
        for (a = 0; a < 8; a++)
            if (adapters & 1 << a && n + 6 <= g->cx) {
                W(to + n) = a;
                W(to + n + 2) = 0;
                W(to + n + 4) = 0;
                n += 6;
            }
        g->cx = n;
        e = 0;
        break;
    }
#ifdef FULL
    default: e = full_21(g);
#else
    case 0x84: g->ax = 0; e = -1; break;
    default: e = E_NOTSUPP;
#endif
    }
    if (e > 0) { g->ax = e; g->flags |= 1; }
    else g->flags &= ~1;
    return 1;
}

/* ---- printers: INT 17h ---- */

static struct { u8 open, idle; u16 fid, n; char data[256]; } jobs[PORTS];

static struct conn *printer(int port)
{
    static char name[] = "LPT1";
    name[3] = '1' + port;
    return conn_find(name, "");
}

static int print_out(int port)
{
    struct conn *c = printer(port);
    int e = 0;
    if (!c) { jobs[port].open = 0; jobs[port].n = 0; return E_GONE; }
    if (!jobs[port].open) {
#ifdef FULL
        char *setup;
        int mode, n = printer_setting(port, &setup, &mode);
        if ((e = smb_print_open(c, n, mode, &jobs[port].fid)) != 0) return e;
        if (n) smb_print(c, jobs[port].fid, setup, n);
#else
        if ((e = smb_print_open(c, 0, 1, &jobs[port].fid)) != 0) return e;
#endif
        jobs[port].open = 1;
    }
    if (jobs[port].n && (e = smb_print(c, jobs[port].fid, jobs[port].data, jobs[port].n)) != 0) jobs[port].open = 0;
    jobs[port].n = 0;
    return e;
}

static void print_end(int port)
{
    struct conn *c = printer(port);
    if (jobs[port].n) print_out(port);
    if (jobs[port].open && c) smb_print_close(c, jobs[port].fid);
    jobs[port].open = 0;
}

void print_all(void)
{
    int i;
    for (i = 0; i < PORTS; i++) print_end(i);
}

int serve_17(struct regs far *g)
{
    int port = g->dx, e = 0;
    if (port >= PORTS || !printer(port)) return 0;
    if (g->ax >> 8 == 0) {
        jobs[port].data[jobs[port].n++] = (char)g->ax;
        jobs[port].idle = 0;
        if (jobs[port].n == sizeof jobs[port].data) e = print_out(port);
    }
    g->ax = (e ? 0x0800 : 0xD000) | (u8)g->ax;
    return 1;
}

/** @brief 18 times a second, when nobody is in here: a printer that has had nothing for five
 * seconds has had all; what is there goes out after a third of one. */
void tick(void)
{
    int i;
    if (*sda || sda[1]) return;         /* (DOS is busy: NetBIOS may be its caller) */
    for (i = 0; i < PORTS; i++) {
        if (!jobs[i].open && !jobs[i].n) continue;
        if (++jobs[i].idle == 6 && jobs[i].n) print_out(i);
        if (jobs[i].idle >= 90) print_end(i);
    }
}
