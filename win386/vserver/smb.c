/**
 * @file smb.c
 * @brief VSERVER.386: the SMB commands (ARCHITECTURE.md 12.28).
 *
 * The requests and replies are the published core and LAN Manager 1.0
 * protocols'; which errors come when, and what the words nobody defines
 * hold, as Windows for Workgroups 3.11's server was seen to do
 * (tests/smb/smbprobe.py). Files are DOS's: every call is made for the
 * client (sdos), so that SHARE keeps the clients apart.
 */
#include "srv.h"

#define NOREPLY 0xFFFFFFFFu             /* a command answers for itself */

/** @brief The command being done. */
static struct {
    struct sess *s;
    vu8 *h;                             /* the request */
    vu32 cmd, pid;
    vu8 *w; vu32 wc;                    /* its words */
    vu8 *d; vu32 dn;                    /* its data */
    vu8 *o;                             /* the reply's block: count, words, data */
    vu32 rw, rd;                        /* its words and data bytes */
    struct tree *t;
} C = { 0 };

#define PATH1 0x22                      /* in the transfer buffer, behind sdos's block */
#define PATH2 0xB0
#define DTA   0x140
#define DATA  0x400
#define CHUNK 0x3800

/* ---- a reply's parts ---- */

/** @brief The reply's words, zeroed. */
static vu8 *words(vu32 n)
{
    C.rw = n;
    zero(C.o + 1, 2 * n + 2);
    return C.o + 1;
}
/** @brief Where its data goes (after words()). */
static vu8 *bytes(void) { return C.o + 1 + 2 * C.rw + 2; }
static void word(vu32 i, vu32 v) { w16(C.o + 1 + 2 * i, v); }
static void dword(vu32 i, vu32 v) { w32(C.o + 1 + 2 * i, v); }
static vu32 W(vu32 i) { return i < C.wc ? r16(C.w + 2 * i) : 0; }
static vu32 D(vu32 i) { return W(i) | W(i + 1) << 16; }

/** @brief The next string of the request's data: skips a buffer format
 * byte, ends inside the data. @param pos moved past it; 0 when none */
static const char *string(vu32 *pos, int fmt)
{
    vu32 a = *pos + (fmt ? 1 : 0), e;
    if (a >= C.dn)
        return 0;
    for (e = a; e < C.dn && C.d[e]; e++) ;
    if (e == C.dn)
        return 0;
    *pos = e + 1;
    return (const char *)C.d + a;
}

/* ---- times ---- */

static const vu16 mdays[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };

/** @brief Seconds since 1970 as DOS has it: date << 16 | time. */
vu32 unix_to_dos(vu32 t)
{
    vu32 days = t / 86400, s = t % 86400, y = 1970, m;
    for (;; y++) {
        vu32 n = y % 4 ? 365 : 366;
        if (days < n)
            break;
        days -= n;
    }
    for (m = 11; m > 0; m--) {
        vu32 b = mdays[m] + (m > 1 && !(y % 4));
        if (days >= b) {
            days -= b;
            break;
        }
    }
    if (y < 1980)
        return 0x00210000;
    return ((y - 1980) << 9 | (m + 1) << 5 | (days + 1)) << 16 |
           (s / 3600 << 11 | s / 60 % 60 << 5 | s % 60 / 2);
}
vu32 dos_to_unix(vu32 d)
{
    vu32 y = (d >> 25) + 1980, m = (d >> 21 & 15), day = d >> 16 & 31, days;
    if (!d || !m || m > 12 || !day)
        return 0;
    days = (y - 1970) * 365 + (y - 1969) / 4 + mdays[m - 1] + (m > 2 && !(y % 4)) + day - 1;
    return days * 86400 + (d >> 11 & 31) * 3600 + (d >> 5 & 63) * 60 + (d & 31) * 2;
}

/* ---- DOS for the client ---- */

static struct dosregs R = { 0 };        /* the last call's */

/** @brief An SMB error from DOS's: hardware ones in their class, ones an
 * older client does not know as a general failure. */
static vu32 smb_error(int e)
{
    if (!e)
        return 0;
    if (e >= 19 && e <= 31)
        return ERR(ERRHRD, e);
    if (C.s && C.s->proto < 5 && e > 0x58)
        return e == 0x6E ? E_BADFILE : ERR(ERRHRD, 31);
    return ERR(ERRDOS, e);
}

/** @brief A DOS call for this client: function, BX, CX, and a path (its
 * place in the transfer buffer) in DX. @return the SMB error */
static vu32 call(vu32 ax, vu32 bx, vu32 cx, vu32 dx)
{
    zero(&R, sizeof R);
    R.ax = ax;
    R.bx = bx;
    R.cx = cx;
    R.dx = xoff + dx;
    R.ds = R.es = xseg;
    R.di = xoff + PATH2;
    return smb_error(sdos(C.s, C.pid, &R));
}
/** @brief The same with DX a number. */
static vu32 calln(vu32 ax, vu32 bx, vu32 cx, vu32 dx) { return call(ax, bx, cx, dx - xoff & 0xFFFF); }

static void put_path(const char *p, vu32 at) { copys((char *)xlin + at, p, 0x90); }

/** @brief What a FindFirst or FindNext left. */
#define DT ((vu8 *)xlin + DTA)

/* ---- names ---- */

static struct tree *find_tree(struct sess *s, vu32 tid)
{
    vu32 i = tid & 0xFF;
    if (i < NTREE && T->tree[i].s == s && T->tree[i].tid == tid)
        return &T->tree[i];
    return 0;
}
static struct file *find_file(vu32 fid)
{
    vu32 i = fid & 0xFF;
    if (i < NFILE && T->file[i].s == C.s && T->file[i].fid == fid)
        return &T->file[i];
    return 0;
}

/**
 * @brief A client's name as DOS's full path: below the share's directory,
 * in capitals, each part cut to 8.3.
 * @param name the client's
 * @param out 130 bytes
 * @return 0, or the error (a part ".." or a ':' does not leave the share:
 *         path not found)
 */
static vu32 full_path(const char *name, char *out)
{
    int n, any = 0;
    copys(out, C.t->sh->path, 130);
    n = len(out);
    if (n && out[n - 1] == '\\')
        n--;                            /* (File Manager gives it with one) */
    while (*name) {
        int k = 0, dot = 0;
        while (*name == '\\' || *name == '/')
            name++;
        if (!*name)
            break;
        if (n > 114)
            return E_BADPATH;
        out[n++] = '\\';
        any = 1;
        if (*name == '.')
            return E_BADPATH;
        for (; *name && *name != '\\' && *name != '/'; name++) {
            if (*name == ':' || (vu8)*name < ' ')
                return E_BADPATH;
            if (*name == '.') {
                if (dot++)
                    return E_BADPATH;
                out[n++] = '.';
                k = 0;
            } else if (k < (dot ? 3 : 8)) {
                out[n++] = up(*name);
                k++;
            }
        }
        if (dot && out[n - 1] == '.')
            n--;
    }
    if (!any && n == 2)
        out[n++] = '\\';
    out[n] = 0;
    return 0;
}
static int wild(const char *s)
{
    for (; *s; s++)
        if (*s == '*' || *s == '?')
            return 1;
    return 0;
}

/** @brief The request's tree connection, which must be a disk. */
static vu32 disk(int write)
{
    if (!C.t)
        return E_INVTID;
    if (C.t->sh->type != SH_DISK || (write && !C.t->full))
        return E_ACCESS;
    return 0;
}

static char P1[130] = { 1 }, P2[130] = { 1 };

/** @brief The request's first path (P1), in the transfer buffer too. */
static vu32 path_arg(int write)
{
    vu32 e = disk(write), pos = 0;
    const char *n = string(&pos, 1);
    if (e)
        return e;
    if (!n)
        return E_BADPATH;
    if ((e = full_path(n, P1)) != 0)
        return e;
    put_path(P1, PATH1);
    return 0;
}

/** @brief Attributes, time and size of P1. */
static vu32 look(vu32 *attr, vu32 *time, vu32 *size)
{
    vu32 e;
    *time = *size = 0;
    if (len(P1) == 3) {                 /* a drive's root */
        *attr = 0x10;
        return 0;
    }
    if (wild(P1))
        return E_BADFILE;
    if ((e = call(0x4300, 0, 0, PATH1)) != 0)
        return e;
    *attr = R.cx & 0x3F;
    if (!(*attr & 0x10) && !call(0x4E00, 0, 0x06, PATH1)) {
        *time = dos_to_unix(r32(DT + 22));
        *size = r32(DT + 26);
    }
    return 0;
}

/* ---- files ---- */

/** @brief A new entry of the file table for DOS's handle h. */
static struct file *new_file(vu32 h, vu32 mode)
{
    int i;
    for (i = 0; i < NFILE; i++) {
        struct file *f = &T->file[i];
        vu8 gen = f->gen;
        if (f->s)
            continue;
        zero(f, sizeof *f);
        f->gen = (vu8)(gen + 1);
        f->fid = (vu16)(i | (f->gen & 0x7F) << 8);
        f->s = C.s;
        f->t = C.t;
        f->pid = (vu16)C.pid;
        f->h = (vu16)h;
        f->mode = (vu16)mode;
        copys(f->path, P1, 130);
        return f;
    }
    calln(0x3E00, h, 0, 0);
    return 0;
}

/** @brief Closes a file; time: seconds since 1970, 0 or -1 as DOS has it. */
void smb_close_file(struct file *f, vu32 time)
{
    static struct dosregs d = { 0 };
    struct job *j = f->job;
    if (time && time != 0xFFFFFFFF) {
        zero(&d, sizeof d);
        d.ax = 0x5701;
        d.bx = f->h;
        d.dx = unix_to_dos(time);
        d.cx = d.dx & 0xFFFF;
        d.dx >>= 16;
        sdos(f->s, f->pid, &d);
    }
    zero(&d, sizeof d);
    d.ax = 0x3E00;
    d.bx = f->h;
    sdos(f->s, f->pid, &d);
    if (j)
        audit(AU_JOB, f->s, j->sh, 1);
    f->s = 0;
    f->job = 0;
    if (j)
        spool_done(j);
}

static vu32 seek(struct file *f, vu32 how, vu32 off, vu32 *at)
{
    vu32 e = calln(0x4200 | how, f->h, off >> 16, off & 0xFFFF);
    if (at)
        *at = R.dx << 16 | R.ax;
    return e;
}

/** @brief Reads up to n bytes at off into buf. */
static vu32 file_read(struct file *f, vu32 off, vu8 *buf, vu32 n, vu32 *got)
{
    vu32 e, k;
    *got = 0;
    if ((e = seek(f, 0, off, 0)) != 0)
        return e;
    while (n) {
        k = n < CHUNK ? n : CHUNK;
        if ((e = call(0x3F00, f->h, k, DATA)) != 0)
            return e;
        copy(buf + *got, (vu8 *)xlin + DATA, R.ax);
        *got += R.ax;
        n -= R.ax;
        if (R.ax < k)
            break;
    }
    return 0;
}

/** @brief Writes n bytes at off; none: the file is cut there. A full disk
 * shows in *done. */
vu32 file_write(struct file *f, vu32 off, const vu8 *data, vu32 n, vu32 *done)
{
    vu32 e, k;
    *done = 0;
    if ((e = seek(f, 0, off, 0)) != 0)
        return e;
    f->wrote = 1;
    if (!n)
        return call(0x4000, f->h, 0, DATA);
    while (n) {
        k = n < CHUNK ? n : CHUNK;
        copy((vu8 *)xlin + DATA, data + *done, k);
        if ((e = call(0x4000, f->h, k, DATA)) != 0)
            return e;
        *done += R.ax;
        n -= R.ax;
        if (R.ax < k)
            break;
    }
    return 0;
}

/** @brief The file of a request's word i, which must be this process's or
 * at least this client's. */
static vu32 file_arg(vu32 i, struct file **f)
{
    vu32 e;
    *f = find_file(W(i));
    if (!*f)
        return E_BADFID;
    e = (*f)->late;                     /* an earlier write's error, told now */
    (*f)->late = 0;
    return e;
}

/** @brief Opens P1. @param mode the client's: access and share mode, FFh as
 * a file control block would */
static vu32 open_file(vu32 mode, vu32 attr, struct file **f)
{
    vu32 e, m = mode & 0x73;
    if ((mode & 0xFF) == 0xFF) {
        m = 0x02;
        if ((e = call(0x3D02, 0, attr, PATH1)) != 0) {
            m = 0;
            e = call(0x3D00, 0, attr, PATH1);
        }
    } else {
        if ((m & 7) == 3)               /* to run it: to read */
            m &= 0x70;
        e = call(0x3D00 | m, 0, attr, PATH1);
    }
    if (e)
        return e;
    *f = new_file(R.ax, m);
    return *f ? 0 : ERR(ERRDOS, 4);
}
static int writes(vu32 mode) { return (mode & 0xFF) != 0xFF && ((mode & 7) == 1 || (mode & 7) == 2); }

static vu32 create_file(vu32 attr, int fresh, struct file **f)
{
    vu32 e;
    if (wild(P1))
        return E_BADFILE;
    e = call(fresh ? 0x5B00 : 0x3C00, 0, attr & 0x27, PATH1);
    if (e)
        return e;
    *f = new_file(R.ax, 2);
    return *f ? 0 : ERR(ERRDOS, 4);
}

/** @brief A print job's file, for a printer's share. */
static vu32 print_file(const char *name, struct file **f)
{
    struct job *j;
    vu32 e;
    if (!C.t->full)
        return E_ACCESS;
    if (!(j = spool_new(C.s, C.t->sh, name)))
        return ERR(ERRSRV, 49);         /* the queue is full */
    copys(P1, C.t->sh->path, 116);
    if (P1[len(P1) - 1] != '\\')
        copys(P1 + len(P1), "\\", 2);
    copys(P1 + len(P1), j->file, 13);
    put_path(P1, PATH1);
    if ((e = create_file(0, 0, f)) != 0) {
        j->used = 0;
        return e;
    }
    (*f)->job = j;
    j->f = *f;
    return 0;
}

static vu32 c_open(void)
{
    struct file *f;
    vu32 e, attr, time, size;
    if (C.t && C.t->sh->type != SH_DISK)
        return E_BADFILE;
    if ((e = path_arg(writes(W(0)))) != 0 || (e = look(&attr, &time, &size)) != 0)
        return e;
    if (attr & 0x10)
        return E_BADFILE;
    if ((e = open_file(W(0), W(1) | 0x21, &f)) != 0)
        return e;
    words(7);
    word(0, f->fid);
    word(1, attr);
    dword(2, time);
    dword(4, size);
    word(6, W(0));
    return 0;
}

static vu32 c_create(void)
{
    struct file *f;
    vu32 e;
    if (C.t && C.t->sh->type == SH_PRINT) {
        vu32 pos = 0;
        const char *n = string(&pos, 1);
        e = print_file(n ? n : "", &f);
    } else {
        if ((e = path_arg(1)) != 0)
            return e;
        e = create_file(W(0), C.cmd == 0x0F, &f);
    }
    if (e)
        return e;
    words(1);
    word(0, f->fid);
    return 0;
}

static vu32 c_openx(void)
{
    struct file *f;
    vu32 e, attr = 0, time = 0, size = 0, mode = W(3), how = W(8), act, there, pos = 0;
    const char *n = string(&pos, 0);
    if (!C.t)
        return E_INVTID;
    if (!n)
        return E_BADPATH;
    if (C.t->sh->type == SH_PRINT) {
        if ((e = print_file(n, &f)) != 0)
            return e;
        act = 2;
    } else {
        if ((e = disk(writes(mode) || (how & 0x0F) == 2)) != 0)
            return e;
        if ((e = full_path(n, P1)) != 0)
            return e;
        put_path(P1, PATH1);
        e = look(&attr, &time, &size);
        there = !e;
        if (there && (attr & 0x10))
            return E_NOACCESS;
        if (e && e != E_BADFILE)
            return e;
        if (there) {
            if (!(how & 0x0F))
                return ERR(ERRDOS, 80);
            if ((e = open_file(mode, W(4) | 0x21, &f)) != 0)
                return e;
            act = 1;
            if ((how & 0x0F) == 2) {
                vu32 k;
                file_write(f, 0, 0, 0, &k);
                size = 0;
                act = 3;
            }
        } else {
            if (!(how & 0x10))
                return E_BADFILE;
            if (!C.t->full)
                return E_ACCESS;
            attr = W(5) & 0x27;
            if ((e = create_file(attr, 0, &f)) != 0)
                return e;
            smb_close_file(f, 0);       /* again, with the share mode asked for */
            if ((e = open_file(mode, 0x27, &f)) != 0)
                return e;
            act = 2;
        }
    }
    words(15);
    word(2, f->fid);
    word(3, attr);
    dword(4, time);
    dword(6, size);
    word(8, mode);
    word(11, act);
    word(12, f->fid);
    return 0;
}

static vu32 c_close(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f);
    if (e)
        return e;
    smb_close_file(f, D(1));
    return 0;
}

/** @brief READ, LOCK AND READ. */
static vu32 c_read(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), got, n = W(1), off = D(2);
    vu8 *p;
    if (e)
        return e;
    if (n > BUFSIZE)
        return ERR(ERRDOS, 87);
    if (C.cmd == 0x13) {
        zero(&R, sizeof R);
        R.ax = 0x5C00;
        R.bx = f->h;
        R.cx = off >> 16;
        R.dx = off & 0xFFFF;
        R.di = n;
        if ((e = smb_error(sdos(C.s, C.pid, &R))) != 0)
            return e;
    }
    words(5);
    p = bytes();
    if ((e = file_read(f, off, p + 3, n, &got)) != 0)
        return e;
    word(0, got);
    p[0] = 1;
    w16(p + 1, got);
    C.rd = got + 3;
    return 0;
}

static vu32 c_readx(void)
{
    struct file *f;
    vu32 e = file_arg(2, &f), got, n = W(5);
    vu8 *p;
    if (e)
        return e;
    if (n > BUFSIZE)
        return ERR(ERRDOS, 87);
    words(12);
    p = bytes();
    *p = 0;                             /* (the data on an even place) */
    if ((e = file_read(f, D(3), p + 1, n, &got)) != 0)
        return e;
    word(2, 0xFFFF);
    word(5, got);
    word(6, (vu32)(p + 1 - C.s->tx));
    C.rd = got + 1;
    return 0;
}

/** @brief The data of a write: n bytes of the request at off of it. */
static const vu8 *payload(vu32 off, vu32 n)
{
    if (off > C.dn || n > C.dn - off)
        return 0;
    return C.d + off;
}

/** @brief WRITE, WRITE AND UNLOCK. */
static vu32 c_write(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), n = W(1), off = D(2), done;
    const vu8 *p = payload(3, n);
    if (e)
        return e;
    if (!p)
        return E_ERROR;
    if (C.cmd == 0x14 && !n)            /* (never cuts the file) */
        done = 0;
    else if ((e = file_write(f, off, p, n, &done)) != 0)
        return e;
    if (C.cmd == 0x14) {
        zero(&R, sizeof R);
        R.ax = 0x5C01;
        R.bx = f->h;
        R.cx = off >> 16;
        R.dx = off & 0xFFFF;
        R.di = n;
        if ((e = smb_error(sdos(C.s, C.pid, &R))) != 0)
            return e;
    }
    words(1);
    word(0, done);
    return 0;
}

static vu32 c_writex(void)
{
    struct file *f;
    vu32 e = file_arg(2, &f), n = W(10), at = W(11), done = 0;
    const vu8 *p = C.h + at;
    if (e)
        return e;
    if (p < C.d || n > C.dn - (vu32)(p - C.d) || (vu32)(p - C.d) > C.dn)
        return E_ERROR;
    if (n && (e = file_write(f, D(3), p, n, &done)) != 0)
        return e;
    words(6);
    word(2, done);
    return 0;
}

static vu32 c_writeclose(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), n = W(1), done;
    const vu8 *p = payload(1, n);
    if (e)
        return e;
    if (!p)
        return E_ERROR;
    e = file_write(f, D(2), p, n, &done);
    smb_close_file(f, D(4));
    if (e)
        return e;
    words(1);
    word(0, done);
    return 0;
}

static vu32 c_seek(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), at;
    if (e)
        return e;
    if (W(1) > 2)
        return E_BADFUNC;
    if ((e = seek(f, W(1), D(2), &at)) != 0)
        return e;
    words(2);
    dword(0, at);
    return 0;
}

static vu32 c_flush(void)
{
    struct file *f;
    vu32 e;
    int i;
    if (W(0) != 0xFFFF) {
        if ((e = file_arg(0, &f)) != 0)
            return e;
        return calln(0x6800, f->h, 0, 0);
    }
    for (i = 0; i < NFILE; i++)
        if (T->file[i].s == C.s)
            calln(0x6800, T->file[i].h, 0, 0);
    return 0;
}

/** @brief LOCK and UNLOCK BYTE RANGE. */
static vu32 lock(struct file *f, int off_, vu32 pid, vu32 off, vu32 n)
{
    zero(&R, sizeof R);
    R.ax = 0x5C00 | off_;
    R.bx = f->h;
    R.cx = off >> 16;
    R.dx = off & 0xFFFF;
    R.si = n >> 16;
    R.di = n & 0xFFFF;
    return smb_error(sdos(C.s, pid, &R));
}
static vu32 c_lock(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f);
    return e ? e : lock(f, C.cmd == 0x0D, C.pid, D(3), D(1));
}

/**
 * @brief LOCKING ANDX: ranges unlocked, then others locked: all or none. A
 * range held by someone is waited for as long as the client says: the
 * request is done again now and then (smb_retry), its unlocking left out.
 */
static vu32 c_lockx(void)
{
    struct file *f;
    vu32 e = file_arg(2, &f), wait = D(4), nu = W(6), nl = W(7), i;
    const vu8 *p = payload(0, (nu + nl) * 10);
    if (e)
        return e;
    if (!p)
        return E_ERROR;
    if ((W(3) & 2) && !nu && !nl)       /* an oplock given back: none are given */
        return NOREPLY;
    for (i = 0; i < nu; i++, p += 10)
        if ((e = lock(f, 1, r16(p), r32(p + 2), r32(p + 6))) != 0)
            return e;
    for (i = 0; i < nl; i++, p += 10)
        if ((e = lock(f, 0, r16(p), r32(p + 2), r32(p + 6))) != 0)
            break;
    if (e) {
        while (i--) {
            p -= 10;
            lock(f, 1, r16(p), r32(p + 2), r32(p + 6));
        }
        if (e == ERR(ERRDOS, 33) && wait && C.s->retry != 1) {
            if (!C.s->retry) {
                C.s->retry = ticks() + (wait > 60000 ? 60000 : wait);
                if (C.s->retry < 2)
                    C.s->retry = 2;
                w16(C.w + 12, 0);       /* (the unlocking is done) */
                copy(C.d, C.d + nu * 10, nl * 10);
            }
            C.s->op = OP_WAIT;
            return NOREPLY;
        }
        return e;
    }
    words(2);
    return 0;
}

/** @brief A waiting request once more; 1 in retry: for the last time. */
void smb_retry(struct sess *s)
{
    if (!s->retry)
        return;
    if ((int)(ticks() - s->retry) >= 0)
        s->retry = 1;
    smb_request(s);
}

/* ---- names on the disk ---- */

static vu32 c_getatr(void)
{
    vu32 e, attr, time, size;
    if ((e = path_arg(0)) != 0 || (e = look(&attr, &time, &size)) != 0)
        return e;
    words(10);
    word(0, attr);
    dword(1, time);
    dword(3, size);
    return 0;
}
static vu32 c_setatr(void)
{
    vu32 e, t = D(1), h, a;
    if ((e = path_arg(1)) != 0)
        return e;
    if ((e = call(0x4300, 0, 0, PATH1)) != 0)
        return e;
    a = R.cx;
    if (t && t != 0xFFFFFFFF && !(a & 0x10)) {  /* its time: through a handle */
        if (a & 1)
            call(0x4301, 0, a & 0x26, PATH1);
        if ((e = call(0x3D02, 0, 0x27, PATH1)) != 0)
            return e;
        h = R.ax;
        t = unix_to_dos(t);
        e = calln(0x5701, h, t & 0xFFFF, t >> 16);
        calln(0x3E00, h, 0, 0);
        if (e)
            return e;
    }
    return call(0x4301, 0, W(0) & 0x3F, PATH1);
}
static vu32 c_getatre(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), size, at, attr;
    if (e)
        return e;
    words(11);
    if ((e = calln(0x5700, f->h, 0, 0)) != 0)
        return e;
    word(4, R.dx);
    word(5, R.cx);
    seek(f, 1, 0, &at);
    if ((e = seek(f, 2, 0, &size)) != 0)
        return e;
    seek(f, 0, at, 0);
    dword(6, size);
    dword(8, size + 2047 & ~2047u);
    put_path(f->path, PATH1);
    attr = call(0x4300, 0, 0, PATH1) ? 0x20 : R.cx & 0x3F;
    word(10, attr);
    return 0;
}
static vu32 c_setatre(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f);
    if (e || !W(5))
        return e;
    return calln(0x5701, f->h, W(6), W(5));
}
static vu32 c_unlink(void)
{
    vu32 e = path_arg(1);
    return e ? e : call(0x4100, 0, W(0) & 0x27, PATH1);
}
static vu32 c_rename(void)
{
    vu32 e = path_arg(1), pos = 0;
    const char *n;
    if (e)
        return e;
    string(&pos, 1);
    if (!(n = string(&pos, 1)) || (e = full_path(n, P2)) != 0)
        return n ? e : E_BADPATH;
    put_path(P2, PATH2);
    return call(0x5600, 0, W(0) & 0x37, PATH1);
}
static vu32 c_mkdir(void)
{
    vu32 e = path_arg(1);
    return e ? e : call(C.cmd ? 0x3A00 : 0x3900, 0, 0, PATH1);
}
static vu32 c_chkpth(void)
{
    vu32 e, attr, time, size;
    if (C.t && C.t->sh->type == SH_PRINT)
        return 0;
    if ((e = path_arg(0)) != 0)
        return e;
    e = look(&attr, &time, &size);
    if (e == E_BADFILE)
        return E_BADPATH;
    return e || attr & 0x10 ? e : E_NOACCESS;     /* (a file) */
}
static vu32 c_dskattr(void)
{
    vu32 u;
    if (!C.t)
        return E_INVTID;
    if (C.t->sh->type != SH_DISK)
        return E_ACCESS;
    calln(0x3600, 0, 0, C.t->sh->path[0] - 'A' + 1);
    if (R.ax == 0xFFFF)
        return ERR(ERRHRD, 21);
    u = 0;
    words(5);
    word(0, R.dx);
    word(1, R.ax);
    word(2, R.cx);
    word(3, R.bx);
    word(4, u);
    return 0;
}

/* ---- searches ---- */

/**
 * @brief A search a client may go on with. DOS's own state (21 bytes: the
 * directory's place on the disk is in it) stays here; the key the client
 * sends back has its number and the entry reached, so that it cannot name
 * another directory.
 */
static struct search {
    struct sess *s;
    vu16 tid;
    vu8 gen, n;
    vu32 used;
    vu8 dta[21];
} searches[48] = { 0 };

static vu32 c_search(void)
{
    vu32 e, pos = 0, max = W(0), n = 0, klen, i;
    const char *name = string(&pos, 1);
    vu8 *p, *key;
    struct search *q = 0;
    static char pat[130] = { 1 };
    int vol = (W(1) & 8) != 0;
    if ((e = disk(0)) != 0)
        return e;
    if (!name || pos + 3 > C.dn)
        return E_BADPATH;
    klen = r16(C.d + pos + 1);
    key = C.d + pos + 3;
    if (C.cmd == 0x84) {                /* FIND CLOSE */
        if (klen == 21 && key[0] < 48 && searches[key[0]].s == C.s)
            searches[key[0]].s = 0;
        words(1);
        p = bytes();
        p[0] = 5;
        w16(p + 1, 0);
        C.rd = 3;
        return 0;
    }
    i = ((C.s->maxbuf < BUFSIZE ? C.s->maxbuf : BUFSIZE) - 64) / 43;
    if (max > i)
        max = i;
    if (klen) {
        if (klen < 21 || pos + 3 + 21 > C.dn || key[0] >= 48)
            return ERR(ERRDOS, 18);
        q = &searches[key[0]];
        if (q->s != C.s || q->gen != key[12] || q->tid != C.t->tid)
            return ERR(ERRDOS, 18);
        copy(DT, q->dta, 21);
        copy(DT + 13, key + 13, 2);     /* the entry it is at */
        e = call(0x4F00, 0, 0, 0);
    } else {
        if ((e = full_path(name, pat)) != 0)
            return e;
        put_path(pat, PATH1);
        if (vol)                        /* (a label is in the root only) */
            copys((char *)xlin + PATH1 + 3, "*.*", 4);
        e = call(0x4E00, 0, W(1) & 0x3F, PATH1);
        for (i = 0; i < 48; i++) {
            struct search *x = &searches[i];
            if (!x->s) {
                q = x;
                break;
            }
            if (!q || x->used < q->used)
                q = x;
        }
        q->s = C.s;
        q->tid = C.t->tid;
        q->gen++;
        copy(q->dta, DT, 21);
    }
    q->used = ticks();
    words(1);
    p = bytes();
    while (!e && n < max) {
        vu8 *r = p + 3 + 43 * n;
        zero(r, 43);
        r[0] = (vu8)(q - searches);
        copy(r + 1, DT + 1, 11);
        r[12] = q->gen;
        copy(r + 13, DT + 13, 2);
        copy(r + 21, DT + 21, 9);       /* attributes, time, date, size */
        copys((char *)r + 30, (char *)DT + 30, 13);
        n++;
        if (n < max)
            e = call(0x4F00, 0, 0, 0);
    }
    if (!n) {
        q->s = 0;
        return e == E_BADFILE ? ERR(ERRDOS, 18) : e;
    }
    word(0, n);
    p[0] = 5;
    w16(p + 1, n * 43);
    C.rd = 3 + n * 43;
    return 0;
}

/* ---- long transfers ---- */

/** @brief READ RAW: the bytes alone, none for any error. */
static vu32 c_readraw(void)
{
    struct sess *s = C.s;
    struct file *f = find_file(W(0));
    vu32 n = W(3), got = 0;
    if (s->big)
        _HeapFree((vu32)s->big, 0);
    s->big = (vu8 *)_HeapAllocate(n + 4, 0);
    if (!f || !s->big || file_read(f, D(1), s->big, n, &got))
        got = 0;
    send_raw(s, s->big ? s->big : s->tx, got);
    return NOREPLY;
}

/** @brief The header of the request being answered, as a reply's. */
static void head(struct sess *s, vu32 cmd, vu32 err)
{
    copy(s->tx, s->rx, 32);
    s->tx[4] = (vu8)cmd;
    s->tx[5] = (vu8)err;
    s->tx[6] = 0;
    w16(s->tx + 7, err >> 16);
    s->tx[9] |= 0x80;
}

/** @brief WRITE RAW's data has come: written; answered with WRITE COMPLETE
 * when the client asked for that. */
static int raw_written(struct sess *s)
{
    vu32 e = 0, done = 0;
    C.s = s;
    C.pid = r16(s->rx + 26);
    if (s->mf && s->mf->s == s)
        e = file_write(s->mf, s->moff, s->big, s->rxlen, &done);
    if (s->mleft) {
        head(s, 0x20, e);
        s->tx[32] = 1;
        w16(s->tx + 33, s->mdone + done);
        w16(s->tx + 35, 0);
        _HeapFree((vu32)s->big, 0);
        s->big = 0;
        send_reply(s, 37);
        return 0;
    }
    if (e)
        s->mf->late = e;
    _HeapFree((vu32)s->big, 0);
    s->big = 0;
    return 0;                           /* (still OP_RECV: the next request) */
}
static vu32 c_writeraw(void)
{
    struct sess *s = C.s;
    struct file *f;
    vu32 e = file_arg(0, &f), total = W(1), n = W(10), at = W(11), done = 0;
    const vu8 *p = C.h + at;
    if (e)
        return e;
    if (n && (p < C.d || (vu32)(p - C.d) > C.dn || n > C.dn - (vu32)(p - C.d)))
        return E_ERROR;
    if (n && (e = file_write(f, D(3), p, n, &done)) != 0)
        return e;
    if (total > n) {
        if (!(s->big = (vu8 *)_HeapAllocate(total - n + 16, 0)))
            return ERR(ERRSRV, 89);     /* no room now: the ordinary way */
        s->bigsize = total - n;
        s->raw = raw_written;
        s->mf = f;
        s->moff = D(3) + n;
        s->mdone = done;
        s->mleft = W(7) & 1;            /* WRITE COMPLETE wanted */
    }
    words(1);
    word(0, 0);
    if (total <= n) {                   /* all of it was here */
        C.s->rx[4] = 0x20;
        word(0, done);
    }
    return 0;
}

/** @brief The end of a WRITE MULTIPLEXED: WRITE COMPLETE with the count. */
static int mpx_complete(struct sess *s)
{
    struct file *f = s->mf;
    vu32 e = 0, n = 0;
    s->more = 0;
    if (f && f->s == s) {
        n = f->mpxdone;
        e = f->late;
        f->late = 0;
        f->mpx = 0;
    }
    head(s, 0x20, e);
    s->tx[32] = 1;
    w16(s->tx + 33, n);
    w16(s->tx + 35, 0);
    send_reply(s, 37);
    return 1;
}

/** @brief One part's data written, its error kept for the end. */
static void mpx_data(struct file *f, vu32 off, const vu8 *p, vu32 n)
{
    vu32 e = 0, done = 0;
    if (n && (e = file_write(f, off, p, n, &done)) == 0 && done < n)
        e = ERR(ERRDOS, 112);
    if (e)
        f->late = e;
    f->mpxdone += n;
}

/**
 * @brief WRITE MULTIPLEXED: the first part answered at once, the others (1Fh)
 * not; with bit 0 of the mode WRITE COMPLETE when all have come. Bit 7, for
 * transports without connections: every part is a 1Eh with a bit of its own,
 * and the one with a sequence number is answered with all bits come.
 */
static vu32 c_writempx(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), n = W(10), at = W(11), mode = W(7);
    const vu8 *p = C.h + at;
    if (e)
        return e;
    if (n && (p < C.d || (vu32)(p - C.d) > C.dn || n > C.dn - (vu32)(p - C.d)))
        return E_ERROR;
    if ((f->mode & 7) == 0) {
        C.s->rx[4] = 0x20;              /* (refused as WRITE COMPLETE) */
        return E_NOACCESS;
    }
    if (mode & 0x80) {
        if (!f->mpx)
            f->mpxmask = f->mpxdone = 0;
        f->mpx = 1;
        mpx_data(f, D(3), p, n);
        f->mpxmask |= D(8);
        if (!r16(C.h + 20))
            return NOREPLY;
        f->mpx = 0;
        e = f->late;
        f->late = 0;
        if (e)
            return e;
        words(2);
        dword(0, f->mpxmask);
        return 0;
    }
    f->mpx = mode & 1 ? 2 : 1;
    f->mpxtotal = W(1);
    f->mpxdone = 0;
    mpx_data(f, D(3), p, n);
    if (f->late) {
        e = f->late;
        f->late = 0;
        f->mpx = 0;
        C.s->rx[4] = 0x20;
        return e;
    }
    words(1);
    word(0, 0xFFFF);
    if (f->mpxdone >= f->mpxtotal) {
        if (f->mpx == 2) {
            C.s->mf = f;
            C.s->more = mpx_complete;
        } else
            f->mpx = 0;
    }
    return 0;
}
static vu32 c_writempx2(void)
{
    struct file *f = find_file(W(0));
    vu32 n = W(6), at = W(7);
    const vu8 *p = C.h + at;
    if (!f || !f->mpx || (n && (p < C.d || (vu32)(p - C.d) > C.dn || n > C.dn - (vu32)(p - C.d))))
        return NOREPLY;
    mpx_data(f, D(2), p, n);
    if (f->mpxdone >= f->mpxtotal) {
        if (f->mpx == 2) {
            C.s->mf = f;
            mpx_complete(C.s);
        } else
            f->mpx = 0;
    }
    return NOREPLY;
}

/** @brief READ MULTIPLEXED: replies of the client's size, one after the
 * other. @return 0 when there is no more */
static int mpx_part(struct sess *s)
{
    vu32 n, got = 0, e = 0, room = s->maxbuf - 53;
    vu8 *p = s->tx;
    if (!s->mleft && s->mdone)
        return 0;
    if (room > TXSIZE - 60)
        room = TXSIZE - 60;
    C.s = s;
    C.pid = r16(s->rx + 26);
    n = s->mleft < room ? s->mleft : room;
    if (!s->mf || s->mf->s != s)
        e = E_BADFID;
    else
        e = file_read(s->mf, s->moff, p + 52, n, &got);
    if (got < n)                        /* the file's end */
        s->mtotal -= s->mleft - got, s->mleft = got;
    head(s, 0x1B, e);
    p[32] = e ? 0 : 8;
    zero(p + 33, 19);
    if (e) {
        s->mleft = 0;
        s->mdone = 1;
        send_reply(s, 35);
        return 1;
    }
    w32(p + 33, s->moff);
    w16(p + 37, s->mtotal);
    w16(p + 39, 0xFFFF);
    w16(p + 45, got);
    w16(p + 47, 52);
    w16(p + 49, got + 1);
    s->moff += got;
    s->mleft -= got;
    s->mdone = 1;
    send_reply(s, 52 + got);
    return 1;
}
static vu32 c_readmpx(void)
{
    struct sess *s = C.s;
    struct file *f;
    vu32 e = file_arg(0, &f);
    if (e)
        return e;
    s->mf = f;
    s->moff = D(1);
    s->mleft = s->mtotal = W(3);
    s->mdone = 0;
    s->more = mpx_part;
    mpx_part(s);
    return NOREPLY;
}

/* ---- printing ---- */

static vu32 c_openprint(void)
{
    struct file *f;
    vu32 e, pos = 0;
    const char *n = string(&pos, 1);
    if (!C.t)
        return E_INVTID;
    if (C.t->sh->type != SH_PRINT)
        return E_INVDEV;
    if ((e = print_file(n ? n : "", &f)) != 0)
        return e;
    words(1);
    word(0, f->fid);
    return 0;
}
static vu32 c_writeprint(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), n, done, at;
    if (e)
        return e;
    if (C.dn < 3)
        return E_ERROR;
    n = r16(C.d + 1);
    if (!payload(3, n))
        return E_ERROR;
    if (!n)
        return 0;
    if ((e = seek(f, 2, 0, &at)) != 0)
        return e;
    return file_write(f, at, C.d + 3, n, &done);
}
/** @brief IOCTL: only a print job's number (category 53h, function 60h). */
static vu32 c_ioctl(void)
{
    struct file *f;
    vu32 e = file_arg(0, &f), off;
    vu8 *p;
    if (e)
        return e;
    if (!f->job)
        return E_BADFID;
    if (W(1) != 0x53 || W(2) != 0x60)
        return ERR(ERRDOS, 50);
    words(8);
    p = bytes();
    *p = 0;
    off = 1;
    zero(p + off, 32);
    w16(p + off, f->job->id);
    copys((char *)p + off + 2, own_name(), 16);
    copys((char *)p + off + 18, f->job->sh->name, 13);
    word(1, 32);
    word(5, 32);
    word(6, (vu32)(p + off - C.s->tx));
    C.rd = off + 32;
    return 0;
}

/* ---- sessions and trees ---- */

static const struct { const char *name; vu8 kind, proto; } dialects[] = {
    { "PC NETWORK PROGRAM 1.0", 0, 1 },
    { "MICROSOFT NETWORKS 1.03", 1, 1 },
    { "MICROSOFT NETWORKS 3.0", 1, 2 },
    { "DOS LM1.2X002", 1, 3 },
    { "LANMAN1.0", 1, 5 },
    { "Windows for Workgroups 3.1a", 2, 4 }
};

/** @brief NEGOTIATE: the best dialect both know; WfW's own brings a
 * challenge, so that passwords need not be sent. */
static vu32 c_negotiate(void)
{
    vu32 pos = 0, i, t;
    int idx = -1, best = -1, n = 0;
    struct sess *s = C.s;
    const char *d;
    while ((d = string(&pos, 1)) != 0) {
        for (i = 0; i < sizeof dialects / sizeof dialects[0]; i++)
            if (same_case(d, dialects[i].name) && (int)i > best) {
                best = (int)i;
                idx = n;
            }
        n++;
    }
    s->dialect = best;
    s->proto = best < 0 ? 1 : dialects[best].proto;
    if (best < 0 || !dialects[best].kind) {
        words(1);
        word(0, idx);
        return 0;
    }
    words(13);
    word(0, idx);
    word(1, dialects[best].kind == 2 ? 2 : 0);
    word(2, s->ipx ? IPXBUF : BUFSIZE);
    word(3, s->ipx ? 1 : 2);            /* requests at once */
    word(4, 1);
    word(5, s->ipx ? 0 : 3);            /* raw reads and writes */
    t = now();
    dword(6, ((vu32)(s - T->sess) + 1) << 16 | (vu32)s->lana << 8 | s->lsn);
    i = unix_to_dos(t);
    word(8, i & 0xFFFF);
    word(9, i >> 16);
    if (dialects[best].kind == 2) {
        dword(6, r32(C.o + 13));
        w32(s->challenge, r32(C.o + 13) ^ t * 0x343FD + 0x269EC3);
        w32(s->challenge + 4, t ^ ticks() << 7);
        copy(bytes(), s->challenge, 8);
        word(11, 0);
        C.rd = 8;
    }
    return 0;
}

static vu32 c_echo(void)
{
    if (!C.t)
        return E_INVTID;
    if (!W(0))
        return NOREPLY;
    words(1);
    word(0, 1);
    copy(bytes(), C.d, C.dn > BUFSIZE ? BUFSIZE : C.dn);
    C.rd = C.dn > BUFSIZE ? BUFSIZE : C.dn;
    return 0;
}

static vu32 c_setupx(void)
{
    vu32 pos = W(7);
    const char *u;
    if (W(2) >= 200)
        C.s->maxbuf = W(2);
    if ((u = string(&pos, 0)) != 0)
        copys(C.s->user, u, 21);
    words(3);
    return 0;
}

/** @brief Does the password (n bytes, or a 24-byte answer to the challenge)
 * open pw? No password asked for: anything does. */
static int password_ok(const char *pw, const vu8 *given, vu32 n)
{
    int i, k = len(pw);
    /* (VNETSUP works in the answer's buffer: well over 100 bytes) */
    static vu8 answer[512] = { 1 }, key[16] = { 1 };
    if (!k)
        return 1;
    if (n == 24 && C.s->dialect == 5) {
        zero(key, sizeof key);
        zero(answer, sizeof answer);
        for (i = 0; i < k; i++)
            key[i] = (vu8)up(pw[i]);
        if (vnetsup_answer((vu32)C.s->challenge, (vu32)key, (vu32)answer))
            return 0;
        for (i = 0; i < 24 && answer[i] == given[i]; i++) ;
        return i == 24;
    }
    while (n && !given[n - 1])
        n--;
    if ((int)n != k)
        return 0;
    for (i = 0; i < k; i++)
        if ((vu8)pw[i] != given[i])
            return 0;
    return 1;
}

static const char *const devs[4] = { "A:", "LPT1:", "COMM", "IPC" };

/** @brief A tree connection to the share a client names (\\\\SERVER\\SHARE or
 * SHARE). @return 0 and *t, or the error */
static vu32 connect(const char *path, const char *dev, const vu8 *pw, vu32 n, struct tree **t)
{
    const char *name = path;
    struct share *sh;
    int i, full;
    for (; *path; path++)
        if (*path == '\\')
            name = path + 1;
    if (!(sh = share_find(name)))
        return E_INVNET;
    if (sh->has_full && sh->has_ro && n && pw[0] == ' ' && (n == 1 || !pw[1]))
        return ERR(ERRSRV, 2118);       /* asked: which kind of share? */
    if (sh->has_full && password_ok(sh->full, pw, n))
        full = 1;
    else if (sh->has_ro && password_ok(sh->ro, pw, n))
        full = 0;
    else {
        if (!n || !pw[0])               /* (none given: not in the log) */
            return E_BADPW;
        audit(AU_BADPW, C.s, sh, 0);
        return E_BADPW;
    }
    if (!same_case(dev, "?????") && !same_case(dev, devs[sh->type])) {
        /* logged as a connection all the same, as 3.11's log has it, and
           as one ended with the session */
        audit(AU_CONNECT, C.s, sh, full);
        if (C.s->nodd < 8) {
            C.s->odd[C.s->nodd] = sh;
            C.s->oddfull[C.s->nodd++] = (vu8)full;
        }
        C.s->tries = 1;
        return E_INVDEV;
    }
    for (i = 0; i < NTREE; i++)
        if (!T->tree[i].s) {
            struct tree *x = &T->tree[i];
            x->gen = (vu8)((x->gen + 8) | 0xC0);
            x->s = C.s;
            x->sh = sh;
            x->full = (vu8)full;
            x->tid = (vu16)(i | x->gen << 8);
            x->since = now();
            sh->users++;
            *t = x;
            C.s->tries = 1;
            audit(AU_CONNECT, C.s, sh, full);
            return 0;
        }
    return ERR(ERRSRV, 2239);           /* too many connections */
}

/** @brief A tree connection goes, with its files. */
void smb_drop_tree(struct tree *t)
{
    int i;
    for (i = 0; i < NFILE; i++)
        if (T->file[i].s && T->file[i].t == t)
            smb_close_file(&T->file[i], 0);
    audit(AU_DISCONN, t->s, t->sh, t->full);
    if (!--t->sh->users && t->sh->used == 2)
        t->sh->used = 0;
    t->s = 0;
}

static vu32 c_tcon(void)
{
    vu32 pos = 0, e, n;
    const char *path = string(&pos, 1), *dev;
    vu8 *pw = C.d + pos + 1;
    struct tree *t;
    if (!path || !string(&pos, 1))
        return E_ERROR;
    n = (vu32)(C.d + pos - 1 - pw);
    if (!(dev = string(&pos, 1)))
        return E_ERROR;
    if (!C.s->tries)                    /* (the first one says who it is: the computer) */
        C.s->user[0] = 0;
    if ((e = connect(path, dev, pw, n, &t)) != 0)
        return e;
    words(2);
    word(0, BUFSIZE);
    word(1, t->tid);
    return 0;
}
static vu32 c_tconx(void)
{
    vu32 n = W(3), pos = n, e;
    const char *path, *dev;
    struct tree *t;
    vu8 *p;
    if ((W(2) & 1) && C.t) {
        smb_drop_tree(C.t);
        C.t = 0;
    }
    if (n > C.dn || !(path = string(&pos, 0)) || !(dev = string(&pos, 0)))
        return E_ERROR;
    if ((e = connect(path, dev, C.d, n, &t)) != 0)
        return e;
    C.t = t;
    w16(C.h + 24, t->tid);              /* (for what is chained to it) */
    words(2);
    p = bytes();
    copys((char *)p, devs[t->sh->type], 8);
    C.rd = len((char *)p) + 1;
    return 0;
}
static vu32 c_tdis(void)
{
    if (!C.t)
        return E_INVTID;
    smb_drop_tree(C.t);
    return 0;
}
static vu32 c_exit(void)
{
    int i;
    for (i = 0; i < NFILE; i++)
        if (T->file[i].s == C.s && T->file[i].pid == C.pid)
            smb_close_file(&T->file[i], 0);
    return 0;
}
static vu32 c_trans(void)
{
    if (!C.t)
        return E_INVTID;
    trans_request(C.s);
    return NOREPLY;
}

static const struct { vu8 cmd, words; vu32 (*f)(void); } commands[] = {
    { 0x00, 0, c_mkdir }, { 0x01, 0, c_mkdir }, { 0x02, 2, c_open }, { 0x03, 3, c_create },
    { 0x04, 3, c_close }, { 0x05, 1, c_flush }, { 0x06, 1, c_unlink }, { 0x07, 1, c_rename },
    { 0x08, 0, c_getatr }, { 0x09, 3, c_setatr }, { 0x0A, 5, c_read }, { 0x0B, 5, c_write },
    { 0x0C, 5, c_lock }, { 0x0D, 5, c_lock }, { 0x0F, 3, c_create }, { 0x10, 0, c_chkpth },
    { 0x11, 0, c_exit }, { 0x12, 4, c_seek }, { 0x13, 5, c_read }, { 0x14, 5, c_write },
    { 0x1A, 4, c_readraw }, { 0x1B, 4, c_readmpx }, { 0x1D, 12, c_writeraw },
    { 0x1E, 12, c_writempx }, { 0x1F, 8, c_writempx2 },
    { 0x22, 7, c_setatre }, { 0x23, 1, c_getatre }, { 0x24, 8, c_lockx },
    { 0x25, 14, c_trans }, { 0x26, 8, c_trans }, { 0x27, 3, c_ioctl }, { 0x2B, 1, c_echo },
    { 0x2C, 6, c_writeclose }, { 0x2D, 15, c_openx }, { 0x2E, 10, c_readx }, { 0x2F, 12, c_writex },
    { 0x70, 0, c_tcon }, { 0x71, 0, c_tdis }, { 0x72, 0, c_negotiate }, { 0x73, 10, c_setupx },
    { 0x75, 4, c_tconx }, { 0x80, 0, c_dskattr }, { 0x81, 2, c_search }, { 0x82, 2, c_search },
    { 0x83, 2, c_search }, { 0x84, 2, c_search }, { 0xC0, 2, c_openprint },
    { 0xC1, 1, c_writeprint }, { 0xC2, 1, c_close }
};

/** @brief Is it one of the commands another can be chained to? */
static int chains(vu32 c)
{
    return c == 0x24 || c == 0x2D || c == 0x2E || c == 0x2F || c == 0x73 || c == 0x75;
}

/** @brief Does the request in s->rx (and what is chained to it): sends the
 * reply, or has the command arrange for one. */
void smb_request(struct sess *s)
{
    vu8 *h = s->rx, *end = h + s->rxlen, *p = h + 32, *link = 0;
    vu32 e = E_ERROR, cmd, i;
    if (s->rxlen < 35 || r32(h) != 0x424D53FF) {
        hangup(s);
        s->op = OP_WAIT;
        return;
    }
    zero(&C, sizeof C);
    C.s = s;
    C.h = h;
    C.pid = r16(h + 26);
    C.t = find_tree(s, r16(h + 24));
    cmd = h[4];
    C.o = s->tx + 32;
    for (;;) {
        C.cmd = cmd;
        C.rw = C.rd = 0;
        if (p + 1 > end || p + 1 + 2 * *p + 2 > end) {
            e = E_ERROR;
            break;
        }
        C.wc = *p;
        C.w = p + 1;
        C.d = C.w + 2 * C.wc + 2;
        C.dn = r16(C.d - 2);
        if (C.dn > (vu32)(end - C.d))
            C.dn = (vu32)(end - C.d);
        e = E_ERROR;
        for (i = 0; i < sizeof commands / sizeof commands[0]; i++)
            if (commands[i].cmd == cmd) {
                if (C.wc >= commands[i].words)
                    e = commands[i].f();
                break;
            }
        if (e == NOREPLY)
            return;
        s->retry = 0;
        if (e) {
            C.rw = C.rd = 0;
            zero(C.o + 1, 2);
        } else if (!C.rw && !C.rd)
            zero(C.o + 1, 2);
        C.o[0] = (vu8)C.rw;
        w16(C.o + 1 + 2 * C.rw, C.rd);
        if (link) {
            link[0] = (vu8)cmd;
            w16(link + 2, (vu32)(C.o - s->tx));
        }
        if (e || !chains(cmd) || C.w[0] == 0xFF) {
            if (chains(cmd) && !e)
                w16(C.o + 1, 0xFF);
            break;
        }
        link = C.o + 1;
        w16(link, 0xFF);
        cmd = C.w[0];
        p = h + r16(C.w + 2);
        if (p < C.d || p >= end)
            break;
        C.o += 1 + 2 * C.rw + 2 + C.rd;
        if ((C.o - s->tx) & 1)
            *C.o++ = 0;
    }
    copy(s->tx, h, 32);
    s->tx[5] = (vu8)e;
    s->tx[6] = 0;
    w16(s->tx + 7, e >> 16);
    s->tx[9] |= 0x80;
    send_reply(s, (vu32)(C.o - s->tx) + 1 + 2 * C.rw + 2 + C.rd);
}
