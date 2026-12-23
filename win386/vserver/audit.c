/**
 * @file audit.c
 * @brief VSERVER.386: the event log, AUDIT.LOG in the Windows directory
 * (ARCHITECTURE.md 12.28), which Net Watcher reads.
 *
 * As Windows for Workgroups 3.11 writes it (tests/smb/auditread.py): a ring
 * of records in a file that grows by 1 KB up to [network] AuditLogSize. A
 * record: its length (a multiple of 4) and type as words, seconds since
 * 1970, the payload, the length again as its last word. Type 0101h is the
 * free space (its oldest neighbour follows it), 0102h the rest of the file
 * when the next record is at its start. Payloads: 0 (the server started)
 * and 1 (ended) none; 2 connected, 3 disconnected, 4 a wrong password, 5 a
 * print job: the share's type and access (BFh all, 89h to read) as bytes,
 * the computer, the user (16 bytes each, blanks), the share's name. Others
 * come from Print Manager through the API.
 *
 * Events are kept in memory until the server's loop writes them: they come
 * from the System VM too.
 */
#include "srv.h"

#define REC_MAX 96
#define QUEUE   32
#define T_FREE  0x0101
#define T_WRAP  0x0102
#define GAP_MIN 8                       /* what a free space needs for itself */

static struct { vu32 n; vu8 b[REC_MAX]; } queue[QUEUE] = { 1 };
static vu32 q_in = 0, q_out = 0, cleared = 0;
static vu32 h = 0, opened = 0;          /* the file */
static vu32 fsize = 0, tail = 0, gap = 0;
static vu32 round = 0;                  /* the ring has begun again: records follow the space */
static vu32 newest = 0, reading = 0, wipe = 0, wiped = 0;

/* ---- the file (the server's machine only) ---- */

/** @brief Reads (3Fh) or writes (40h) n bytes at pos, in BUF; 40h with none
 * cuts the file there. */
static int file_at(vu32 fn, vu32 pos, vu32 n)
{
    static struct dosregs d = { 1 };
    zero(&d, sizeof d);
    d.ax = 0x4200;
    d.bx = h;
    d.cx = pos >> 16;
    d.dx = pos & 0xFFFF;
    if (dos(&d))
        return 0;
    zero(&d, sizeof d);
    d.ax = fn << 8;
    d.bx = h;
    d.cx = n;
    d.ds = xseg;
    d.dx = xoff + 0x400;
    return !dos(&d) && d.ax == n;
}
#define BUF ((vu8 *)xlin + 0x400)

/** @brief A free space's or a turning point's record at pos, n bytes. */
static void mark(vu32 pos, vu32 n, vu32 type)
{
    w16(BUF, n);
    w16(BUF + 2, type);
    file_at(0x40, pos, 4);
    w16(BUF, n);
    file_at(0x40, pos + n - 2, 2);
}

/** @brief The file 1 KB longer. */
static int grow(void)
{
    zero(BUF, 1024);
    if (!file_at(0x40, fsize, 1024))
        return 0;
    fsize += 1024;
    gap += 1024;
    return 1;
}

/** @brief Opens the file or makes it, and finds the free space. */
static int open_log(void)
{
    static struct dosregs d = { 1 };
    vu32 p;
    copys((char *)xlin + 0x20, windir, 110);
    copys((char *)xlin + 0x20 + len(windir), "AUDIT.LOG", 10);
    zero(&d, sizeof d);
    d.ax = 0x3D22;                      /* others may read */
    d.ds = xseg;
    d.dx = xoff + 0x20;
    fsize = 0;
    if (dos(&d)) {
        zero(&d, sizeof d);
        d.ax = 0x3C00;
        d.ds = xseg;
        d.dx = xoff + 0x20;
        if (dos(&d))
            return 0;
        h = d.ax;                       /* (again, shared) */
        d.ax = 0x3E00;
        d.bx = h;
        dos(&d);
        zero(&d, sizeof d);
        d.ax = 0x3D22;
        d.ds = xseg;
        d.dx = xoff + 0x20;
        if (dos(&d))
            return 0;
    }
    h = d.ax;
    if (wipe) {                         /* cut to nothing */
        wipe = 0;
        file_at(0x40, 0, 0);
    }
    zero(&d, sizeof d);
    d.ax = 0x4202;
    d.bx = h;
    if (dos(&d))
        return 0;
    fsize = d.dx << 16 | d.ax;
    tail = gap = 0;
    for (p = 0; p + 4 <= fsize;) {
        vu32 n;
        if (!file_at(0x3F, p, 4))
            break;
        n = r16(BUF);
        if (r16(BUF + 2) == T_FREE && n >= 4 && p + n <= fsize) {
            tail = p;
            gap = n;
            round = p + n + 4 <= fsize;
            opened = 1;
            return 1;
        }
        if (r16(BUF + 2) == T_WRAP || n < 12 || n > REC_MAX || p + n > fsize)
            break;
        newest = p;
        p += n;
    }
    round = 0;
    tail = p;                           /* new, or damaged from here on */
    gap = fsize - p;
    opened = 1;
    return 1;
}
static void close_log(void)
{
    static struct dosregs d = { 1 };
    if (!opened)
        return;
    zero(&d, sizeof d);
    d.ax = 0x3E00;
    d.bx = h;
    dos(&d);
    opened = 0;
}

/** @brief One record into the ring: the file longer, or the oldest records
 * gone for it. */
static void put(const vu8 *rec, vu32 n)
{
    vu32 most = audit_kb < 2 ? 2048 : audit_kb * 1024, i;
    for (i = 0; i < 200 && gap < n + GAP_MIN; i++) {
        if (tail + gap >= fsize) {
            if (fsize < most) {
                if (!grow())
                    return;
            } else {                    /* round again */
                if (gap >= GAP_MIN)
                    mark(tail, gap, T_WRAP);
                tail = gap = 0;
                round = 1;
            }
            continue;
        }
        if (!file_at(0x3F, tail + gap, 4))
            return;
        if (r16(BUF + 2) == T_WRAP || r16(BUF) < 12 || tail + gap + r16(BUF) > fsize)
            gap = fsize - tail;
        else
            gap += r16(BUF);
    }
    copy(BUF, rec, n);
    if (!file_at(0x40, tail, n))
        return;
    newest = tail;
    tail += n;
    gap -= n;
    mark(tail, gap, T_FREE);
}

/** @brief Where reading starts: after the free space once the ring has gone
 * round, else at the file's start. */
static vu32 oldest(void)
{
    return round && tail + gap < fsize ? tail + gap : 0;
}

/** @brief The events not yet in the file written, unless someone reads it. */
void audit_idle(void)
{
    if (wipe) {
        close_log();
        newest = 0;
        open_log();
        wipe = 0;
        if (opened && grow())
            mark(0, gap, T_FREE);
        close_log();
    }
    if (q_in == q_out || reading)
        return;
    if (!opened && !open_log()) {
        q_out = q_in;
        return;
    }
    while (q_out != q_in) {
        put(queue[q_out % QUEUE].b, queue[q_out % QUEUE].n);
        q_out++;
    }
    close_log();                        /* (so that its directory entry is right) */
}

/* ---- events ---- */

/** @brief A record begun: type and time. @return its payload, 0 when full */
static vu8 *begin(vu32 type)
{
    vu8 *b;
    if (!cleared) {
        zero(queue, sizeof queue);
        cleared = 1;
    }
    if (q_in - q_out >= QUEUE)
        return 0;
    b = queue[q_in % QUEUE].b;
    zero(b, REC_MAX);
    w16(b + 2, type);
    w32(b + 4, now());
    return b + 8;
}
/** @brief The record ended, its payload n bytes. */
static void end(vu32 n)
{
    vu8 *b = queue[q_in % QUEUE].b;
    n = 8 + n + 2 + 3 & ~3u;
    w16(b, n);
    w16(b + n - 2, n);
    queue[q_in % QUEUE].n = n;
    q_in++;
}

/** @brief An event for the log. @param arg the access: 1 all, 0 to read */
void audit(int what, struct sess *s, const struct share *sh, vu32 arg)
{
    vu8 *p;
    vu32 i;
    if (!audit_on || !(audit_events >> what & 1) || (sh && sh->type == SH_IPC) || !(p = begin(what)))
        return;
    if (s && sh) {
        p[0] = sh->type;
        p[1] = arg ? 0xBF : 0x89;
        copy(p + 2, s->client, 15);
        copys((char *)p + 18, s->user[0] ? s->user : s->client, 16);
        for (i = len((char *)p + 18); i < 15; i++)
            p[18 + i] = ' ';
        copys((char *)p + 34, sh->name, 13);
        end(34 + len(sh->name) + 1);
    } else
        end(0);
}

/** @brief The API's functions for the log: 16h an event (type, length,
 * payload), 17h clear, 18h and 19h the settings, 1Ah and 1Bh reading it:
 * back the places of the oldest record and the newest. */
vu32 audit_api(vu32 fn, vu32 lin)
{
    vu8 *b = (vu8 *)lin, *p;
    vu32 n;
    switch (fn) {
    case 0x18:
        w32(b, audit_on);
        w32(b + 4, audit_events);
        w32(b + 8, audit_kb);
        return 0;
    case 0x19:
        audit_on = r16(b) != 0;
        audit_events = r32(b + 4);
        audit_kb = r32(b + 8);
        return 0;
    case 0x1B:
        reading = 0;
        wake();
        return 0;
    }
    if (!audit_on)
        return fn == 0x16 ? 0 : 0x32;   /* (an event nobody wants) */
    switch (fn) {
    case 0x16:
        n = r16(b + 2);
        if (r16(b) < 32 && !(audit_events >> r16(b) & 1))
            return 0;
        if (n > REC_MAX - 12)
            return 0x57;
        if ((p = begin(r16(b))) != 0) {
            copy(p, b + 4, n);
            end(n);
            wake();
        }
        return 0;
    case 0x17:
        wipe = 1;
        wiped++;
        q_out = q_in;
        wake();
        return 0;
    case 0x1A:
        reading = 1;
        w32(b, oldest());
        w32(b + 4, newest ? newest : wiped);    /* (3.11's: 1, 2... after clearing it) */
        return 0;
    }
    return 0x32;
}
