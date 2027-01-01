/*
 * profile.c - .INI files: GetProfileInt/String, WriteProfileString and
 * the private-profile versions.
 *
 * Behaviour observed black-box on Windows 3.1 with tests/apps/tk14.c
 * (Standard and 386 Enhanced mode agree); ARCHITECTURE.md 9.2 lists the
 * findings. The model that reproduces them:
 *
 *  - Two cached files: WIN.INI and one private file (the last one used).
 *    Every call looks for the file; if it is gone the cache is dropped
 *    and the file reads as empty; if it is the cached one, the cached
 *    copy is used even when the file changed on disk. Using another
 *    private file, or WritePrivateProfileString(NULL, NULL, NULL, f) /
 *    WriteProfileString(NULL, NULL, NULL) (which return 0), drops it.
 *  - The cached copy is normalised when the file is read: blanks (space,
 *    tab) at the start of every line go, and on lines that do not start
 *    with '[' the blanks around the first '=' too; a Ctrl-Z at the very
 *    end is dropped. Writes change the cached copy without normalising
 *    what they insert, and write the whole copy back to the file at once.
 *  - A file name without a path means the Windows directory (no search).
 *
 * The cached copy is a global block of any size, addressed as a huge
 * buffer; lines may be of any length.
 */
#include "kfile.h"

#define GMEM_FIXED_     0x0000

typedef struct pcache {
    char path[128];             /* full path */
    int  valid;                 /* the copy holds path's file */
    u16  hnd, sel;              /* the copy (sel 0 when empty) */
    u32  len;
    u16  gen;                   /* counts load() calls (flush_out) */
} pcache;

static pcache win_ini, priv_ini;

/* a byte of the copy: inline in its first 64K (a far call to huge_at
   and a multiplication for every byte read made a GetProfileString scan
   of WIN.INI cost much: the second KERNEL audit, performance 1). off
   must have no side effects (it is evaluated twice). */
#define AT(pc, off) ((u16)((u32)(off) >> 16) ? HUGE_AT((pc)->sel, (off)) \
                     : (u8 FAR *)MK_FP((pc)->sel, (u16)(off)))

typedef struct line {
    u32 start, cend, next;      /* content [start, cend), next line */
    int term;                   /* ends in LF */
} line;

static int blank(u8 c)
{
    return c == ' ' || c == '\t';
}

static u8 fold(u8 c)
{
    /* UNVERIFIED: how names above 7Fh compare (ASCII folding here) */
    return (c >= 'a' && c <= 'z') ? (u8)(c - 32) : c;
}

static void drop(pcache *pc)
{
    if (pc->hnd)
        GlobalFree(pc->hnd);
    pc->hnd = pc->sel = 0;
    pc->len = 0;
    pc->valid = 0;
}

static void get_line(const pcache *pc, u32 pos, line *ln)
{
    u32 e = pos;
    ln->start = pos;
    while (e < pc->len && *AT(pc, e) != '\n')
        e++;
    ln->term = e < pc->len;
    ln->next = ln->term ? e + 1 : e;
    if (ln->term && e > pos && *AT(pc, e - 1) == '\r')
        e--;
    ln->cend = e;
}

/* first '=' of the line's content, or 0xFFFFFFFF */
static u32 equals_of(const pcache *pc, const line *ln)
{
    u32 i;
    for (i = ln->start; i < ln->cend; i++)
        if (*AT(pc, i) == '=')
            return i;
    return 0xFFFFFFFFUL;
}

static void normalise(pcache *pc)
{
    u32 r = 0, w = 0, q, i;
    line ln;
    if (pc->len && *AT(pc, pc->len - 1) == 0x1A)       /* Ctrl-Z at the end */
        pc->len--;
    while (r < pc->len) {
        while (r < pc->len && blank(*AT(pc, r)))
            r++;
        get_line(pc, r, &ln);
        q = (ln.start < ln.cend && *AT(pc, ln.start) != '[') ? equals_of(pc, &ln)
                                                            : 0xFFFFFFFFUL;
        i = ln.start;
        if (q != 0xFFFFFFFFUL) {
            u32 k = q;
            while (k > ln.start && blank(*AT(pc, k - 1)))
                k--;
            for (; i < k; i++) {
                *AT(pc, w) = *AT(pc, i);
                w++;
            }
            *AT(pc, w) = '=';
            w++;
            for (i = q + 1; i < ln.cend && blank(*AT(pc, i)); i++)
                ;
        }
        for (; i < ln.next; i++) {
            *AT(pc, w) = *AT(pc, i);
            w++;
        }
        r = ln.next;
    }
    pc->len = w;
}

/* The full path of profile `file`: the Windows directory if it has no
   path. 0 if the name is not valid. */
/* in KERNEL's data, not on the caller's stack: these paths made
   OpenFile, the profiles and AddAtom take 600-900 bytes of it (KERNEL
   audit #16); KERNEL does not yield in them, and none calls itself */
static char rs_tmp[160], cf_win[128], api_path[128];
static int cf_win_ok;

static int resolve(const char FAR *file, char *path)
{
    char *tmp = rs_tmp;
    u16 n, err;
    if (file_has_path(file))
        return file_canon(file, path, &err);
    n = GetWindowsDirectory(tmp, 128);
    if (n >= 128)                       /* did not fit: tmp not set */
        return 0;
    if (n && tmp[n - 1] != '\\')
        tmp[n++] = '\\';
    while (*file && n < sizeof rs_tmp - 1)
        tmp[n++] = *file++;
    if (*file)
        return 0;       /* (cut short it named another file: the second
                           KERNEL audit, low 13) */
    tmp[n] = 0;
    return file_canon(tmp, path, &err);
}

static int same_path(const char *a, const char *b)
{
    while (*a && fold(*a) == fold(*b)) {
        a++;
        b++;
    }
    return *a == *b;
}

/* the cache for a private profile: WIN.INI has its own */
static pcache *cache_for(const char *path)
{
    if (!cf_win_ok)
        cf_win_ok = resolve("WIN.INI", cf_win);
    if (cf_win_ok && same_path(cf_win, path))
        return &win_ini;
    return &priv_ini;
}

/* Make pc hold `path`. Returns 1 if the file exists; 0 if not (the cache
   empty and pc->path set, for a write that creates the file); -1 if it
   exists but could not be read (no memory, a read error): the cache is
   empty and its path cleared, so that no write goes to a file whose
   copy is not there (a write after such a failure used to flush an
   empty copy to the previous file's path, WIN.INI's for one; KERNEL
   audit #9). */
static int load(pcache *pc, const char *path)
{
    u16 fh, err, sel;
    u32 size, got;

    pc->gen++;
    if (pc->valid && same_path(pc->path, path)) {
        regs16 r;
        r.ax = 0x4300;                  /* Get File Attributes: 1 DOS call vs open+close */
        r.dx = FP_OFF((const char FAR *)path);
        r.ds = FP_SEG((const char FAR *)path);
        r.es = 0;
        r.bx = r.cx = r.si = r.di = 0;
        if (dos_call(&r)) {
            if (!(r.cx & 0x10))         /* exists and is not a directory */
                return 1;
            drop(pc);
            pc->path[0] = 0;
            return -1;
        }
        err = r.ax;
        drop(pc);
        if (err != DOSE_NOFILE && err != DOSE_NOPATH) {
            pc->path[0] = 0;
            return -1;
        }
        kmemcpy(pc->path, path, sizeof pc->path);
        return 0;
    }

    fh = dos_open(path, 0, &err);
    if (fh == HFILE_ERROR) {
        drop(pc);
        /* only a file that is not there is made by a write: one that
           could not be opened (no handle left, sharing, access) would
           have been replaced by the written key alone (KERNEL audit,
           H24) */
        if (err != DOSE_NOFILE && err != DOSE_NOPATH) {
            pc->path[0] = 0;
            return -1;
        }
        kmemcpy(pc->path, path, sizeof pc->path);
        return 0;
    }
    drop(pc);
    size = dos_seek(fh, 0, 2);
    if (size == 0xFFFFFFFFUL || dos_seek(fh, 0, 0) == 0xFFFFFFFFUL) {
        dos_close(fh);                  /* (not an empty file: audit H24) */
        pc->path[0] = 0;
        return -1;
    }
    if (size) {
        pc->hnd = galloc(GMEM_FIXED_, size, 0, &sel);
        if (!pc->hnd) {
            dos_close(fh);
            pc->path[0] = 0;
            return -1;
        }
        pc->sel = sel;
        got = dos_rw(0x3F, fh, sel, 0, size);
        if (got != size) {
            dos_close(fh);
            drop(pc);
            pc->path[0] = 0;
            return -1;
        }
    }
    dos_close(fh);
    pc->len = size;
    kmemcpy(pc->path, path, sizeof pc->path);
    pc->valid = 1;
    normalise(pc);
    return 1;
}

/* ---- names ---- */

typedef struct str {
    const char FAR *p;
    u16 n;
} str;

static str trimmed(const char FAR *s, int lead)
{
    str r;
    r.p = s;
    r.n = s ? kstrlen(s) : 0;
    while (lead && r.n && blank((u8)*r.p)) {
        r.p++;
        r.n--;
    }
    while (r.n && blank((u8)r.p[r.n - 1]))
        r.n--;
    return r;
}

static int name_is(const pcache *pc, u32 at, u32 end, str s)
{
    u16 i;
    if (end - at != s.n)
        return 0;
    for (i = 0; i < s.n; i++)
        if (fold(*AT(pc, at + i)) != fold((u8)s.p[i]))
            return 0;
    return 1;
}

/* Section header line for `sec`: its line in *hdr; 0 if none. Only the
   first section of a name counts (observed). A header is a line that
   starts with '[' and has a ']'; text after the ']' is ignored. */
static int find_section(const pcache *pc, str sec, line *hdr)
{
    u32 pos = 0, q;
    while (pos < pc->len) {
        get_line(pc, pos, hdr);
        if (hdr->start < hdr->cend && *AT(pc, hdr->start) == '[') {
            for (q = hdr->start + 1; q < hdr->cend && *AT(pc, q) != ']'; q++)
                ;
            if (q < hdr->cend && name_is(pc, hdr->start + 1, q, sec))
                return 1;
        }
        pos = hdr->next;
    }
    return 0;
}

/* end of the section whose header is hdr: the next line that starts
   with '[' (UNVERIFIED: also one without ']'), or the end */
static u32 section_end(const pcache *pc, const line *hdr)
{
    u32 pos = hdr->next;
    line ln;
    while (pos < pc->len) {
        get_line(pc, pos, &ln);
        if (ln.start < ln.cend && *AT(pc, ln.start) == '[')
            return pos;
        pos = ln.next;
    }
    return pc->len;
}

/* the line of key `key` in the section after hdr; *eq = its '=' */
static int find_key(const pcache *pc, const line *hdr, str key, line *ln, u32 *eq)
{
    u32 pos = hdr->next;
    /* to the section's end as section_end finds it, in the same walk
       (it was walked twice: performance 1) */
    while (pos < pc->len) {
        get_line(pc, pos, ln);
        if (ln->start < ln->cend && *AT(pc, ln->start) == '[')
            break;
        *eq = equals_of(pc, ln);
        if (*eq != 0xFFFFFFFFUL && name_is(pc, ln->start, *eq, key))
            return 1;
        pos = ln->next;
    }
    return 0;
}

/* ---- reading ---- */

/* Copy bytes [from, to) of sel (huge) with GetProfileString's value
   rules: trailing blanks dropped, then one pair of enclosing quotes
   (" or '); at most cap - 1 characters and a NUL. Returns the count. */
static u16 put_value(u16 sel, u32 from, u32 to, char FAR *buf, u32 cap)
{
    u32 i, n;
    while (to > from && blank(*HUGE_AT(sel, to - 1)))
        to--;
    if (to - from >= 2) {
        u8 q = *HUGE_AT(sel, from);
        if ((q == '"' || q == '\'') && *HUGE_AT(sel, to - 1) == q) {
            from++;
            to--;
        }
    }
    n = to - from;
    if (n > cap - 1)
        n = cap - 1;
    for (i = 0; i < n; i++)
        buf[(u16)i] = *HUGE_AT(sel, from + i);
    buf[(u16)n] = 0;
    return (u16)n;
}

static u16 put_default(const char FAR *def, char FAR *buf, u32 cap)
{
    if (!def)
        def = "";
    return put_value(FP_SEG(def), FP_OFF(def), FP_OFF(def) + kstrlen(def), buf, cap);
}

/* value bytes of a key line: after '=', up to the end or a NUL */
static u32 value_end(const pcache *pc, u32 eq, const line *ln)
{
    u32 i;
    for (i = eq + 1; i < ln->cend && *AT(pc, i); i++)
        ;
    return i;
}

/* The key names of a section, each with a NUL, and one more NUL.
   Observed: when the list and the extra NUL do not fit (n < total + 2),
   the first n - 2 bytes are copied, the bytes at n - 3 and n - 2 become
   NUL and n - 2 is returned. Lines without '=' and lines starting with
   ';' are not listed. */
static u16 put_keys(const pcache *pc, const line *hdr, char FAR *buf, u32 cap)
{
    u32 pos, end = section_end(pc, hdr), total = 0, limit, w = 0, eq, i;
    line ln;
    int pass;
    for (pass = 0; pass < 2; pass++) {
        if (pass)
            limit = total + 2 <= cap ? total : (cap >= 2 ? cap - 2 : 0);
        for (pos = hdr->next; pos < end; pos = ln.next) {
            get_line(pc, pos, &ln);
            eq = equals_of(pc, &ln);
            if (eq == 0xFFFFFFFFUL || *AT(pc, ln.start) == ';')
                continue;
            if (!pass)
                total += eq - ln.start + 1;
            else
                for (i = ln.start; i <= eq && w < limit; i++, w++)
                    buf[(u16)w] = i < eq ? *AT(pc, i) : 0;
        }
    }
    if (total + 2 <= cap) {
        buf[(u16)total] = 0;
        if (!total)
            buf[1] = 0;
        return (u16)total;
    }
    if (cap >= 3)
        buf[(u16)(cap - 3)] = 0;
    buf[(u16)(cap >= 2 ? cap - 2 : 0)] = 0;
    return (u16)limit;
}

static int read_string(const char FAR *sec, const char FAR *key, const char FAR *def,
                       char FAR *buf, int n, const char *path, pcache *pc)
{
    u32 cap = n ? (u32)(u16)n : 0x10000UL;      /* observed: n = 0 is no limit */
    line hdr, ln;
    u32 eq;

    if (sec && load(pc, path) > 0 && find_section(pc, trimmed(sec, 1), &hdr)) {
        if (!key)
            return put_keys(pc, &hdr, buf, cap);
        if (find_key(pc, &hdr, trimmed(key, 1), &ln, &eq))
            return put_value(pc->sel, eq + 1, value_end(pc, eq, &ln), buf, cap);
    }
    return put_default(def, buf, cap);
}

/* GetProfileInt's number (fitted to the observations): blanks, then an
   optional '-', an optional "0x" or "x" (hexadecimal; "x5" is 5), then
   another optional '-' ("0x-5" is -5); digits up to the first other
   character, in 16 bits. Anything else ("+7", "abc", "") reads 0. */
static u16 parse_int(const pcache *pc, u32 i, u32 end)
{
    u16 v = 0, base = 10, d;
    int neg = 0;
    while (i < end && blank(*AT(pc, i)))
        i++;
    if (i < end && *AT(pc, i) == '-') {
        neg = 1;
        i++;
    }
    if (i + 1 < end && *AT(pc, i) == '0' && fold(*AT(pc, i + 1)) == 'X') {
        base = 16;
        i += 2;
    } else if (i < end && fold(*AT(pc, i)) == 'X') {
        base = 16;
        i++;
    }
    if (i < end && *AT(pc, i) == '-') {
        neg = 1;
        i++;
    }
    for (; i < end; i++) {
        u8 c = fold(*AT(pc, i));
        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (base == 16 && c >= 'A' && c <= 'F')
            d = c - 'A' + 10;
        else
            break;
        v = (u16)(v * base + d);
    }
    return neg ? (u16)-v : v;
}

static u16 read_int(const char FAR *sec, const char FAR *key, u16 def,
                    const char *path, pcache *pc)
{
    line hdr, ln;
    u32 eq;
    if (sec && key && load(pc, path) > 0 && find_section(pc, trimmed(sec, 1), &hdr) &&
        find_key(pc, &hdr, trimmed(key, 1), &ln, &eq))
        return parse_int(pc, eq + 1, value_end(pc, eq, &ln));
    return def;
}

/* ---- writing ---- */

typedef struct piece {
    u16 sel;
    u32 off, n;
} piece;

static void hcopy(u16 dsel, u32 doff, u16 ssel, u32 soff, u32 n)
{
    while (n) {
        u32 c = n, room;
        room = 0x10000UL - (u16)doff;
        if (c > room)
            c = room;
        room = 0x10000UL - (u16)soff;
        if (c > room)
            c = room;
        if (c > 0x8000UL)
            c = 0x8000UL;
        kmemcpy(HUGE_AT(dsel, doff), HUGE_AT(ssel, soff), (u16)c);
        doff += c;
        soff += c;
        n -= c;
    }
}

static piece far_piece(const char FAR *s, u32 n)
{
    piece p;
    p.sel = FP_SEG(s);
    p.off = FP_OFF(s);
    p.n = n;
    return p;
}

/* Replace bytes [a, b) of the copy by the pieces. */
static int splice(pcache *pc, u32 a, u32 b, const piece *pcs, u16 np)
{
    u32 len = pc->len - (b - a), w;
    u16 i, sel = 0, h = 0;
    for (i = 0; i < np; i++)
        len += pcs[i].n;
    if (len) {
        h = galloc(GMEM_FIXED_, len, 0, &sel);
        if (!h)
            return 0;
    }
    w = 0;
    if (a) {
        hcopy(sel, 0, pc->sel, 0, a);
        w = a;
    }
    for (i = 0; i < np; i++) {
        if (pcs[i].n)
            hcopy(sel, w, pcs[i].sel, pcs[i].off, pcs[i].n);
        w += pcs[i].n;
    }
    if (pc->len > b)
        hcopy(sel, w, pc->sel, b, pc->len - b);
    if (pc->hnd)
        GlobalFree(pc->hnd);
    pc->hnd = h;
    pc->sel = sel;
    pc->len = len;
    return 1;
}

/* write the whole copy back; 0 if the file cannot be made or not all of
   it was written (a full disk: the copy is dropped, to be read again).
   Observed on 3.1 (TK86 "cdrprof", both kernels): a file that is there is
   written without a FileCdr call (w16 made it again with INT 21h 3Ch,
   which calls FileCdr's callback: File Manager heard of every profile
   write); a new one is made (3Ch, one call). The callback runs inside
   that create and may use the profiles itself: the copy is taken out of
   the cache meanwhile, and the cache dropped after it if the callback
   used it. (3.1 lost both its own write and the callback's there; w16
   keeps both: the second KERNEL audit, H4) */
static int flush_out(pcache *pc)
{
    u16 err, fh, hnd = pc->hnd, sel = pc->sel, gen = pc->gen;
    u32 len = pc->len, put;
    int ok, touched;

    pc->hnd = pc->sel = 0;
    pc->len = 0;
    pc->valid = 0;
    fh = dos_open(pc->path, 1, &err);           /* write only */
    if (fh == HFILE_ERROR && (err == DOSE_NOFILE || err == DOSE_NOPATH))
        fh = dos_create(pc->path, 0, &err);
    /* (any load: one of a file that is not there left the cache empty
       under that file's name, and ours was put back under it) */
    touched = pc->gen != gen;
    if (touched) {
        /* the callback loaded a profile: ours is written, the cache is
           read again when next used */
        drop(pc);
        pc->path[0] = 0;
    } else {
        pc->hnd = hnd;
        pc->sel = sel;
        pc->len = len;
        hnd = 0;
    }
    ok = fh != HFILE_ERROR;
    if (ok) {
        put = len ? dos_rw(0x40, fh, sel, 0, len) : 0;
        /* (a write of 0 bytes ends the file there: what was longer) */
        ok = put == len && dos_rw(0x40, fh, FP_SEG((void FAR *)&put), 0, 0) == 0;
        dos_close(fh);
    }
    if (hnd)
        GlobalFree(hnd);
    if (!ok) {
        drop(pc);
        return 0;
    }
    if (!touched)
        pc->valid = 1;
    return 1;
}

/* the last line in [from, to) whose content is not empty */
static int last_nonblank(const pcache *pc, u32 from, u32 to, line *last)
{
    line ln;
    int found = 0;
    while (from < to) {
        get_line(pc, from, &ln);
        if (ln.cend > ln.start) {
            *last = ln;
            found = 1;
        }
        from = ln.next;
    }
    return found;
}

static int write_string(const char FAR *sec, const char FAR *key, const char FAR *val,
                        const char *path, pcache *pc)
{
    piece pcs[8];
    line hdr, ln;
    str s, k;
    u32 eq, vn = 0;
    u16 np = 0;

    if (!sec)
        return 0;               /* UNVERIFIED: 3.1 wrote a garbage section */
    if (load(pc, path) < 0)
        return 0;
    /* observed: a written section or key loses trailing blanks only */
    s = trimmed(sec, 0);
    if (find_section(pc, s, &hdr)) {
        if (!key) {
            if (!splice(pc, hdr.start, section_end(pc, &hdr), NULL, 0))
                return 0;
            return flush_out(pc);
        }
        k = trimmed(key, 0);
        if (!val) {
            if (find_key(pc, &hdr, k, &ln, &eq) && !splice(pc, ln.start, ln.next, NULL, 0))
                return 0;
            return flush_out(pc);
        }
        /* observed: the value ends at the first control character, and
           loses trailing blanks */
        while (val[vn] && (u8)val[vn] >= 0x20)
            vn++;
        while (vn && blank((u8)val[vn - 1]))
            vn--;
        if (find_key(pc, &hdr, k, &ln, &eq)) {
            /* the key keeps its spelling in the file */
            pcs[0] = far_piece(val, vn);
            if (!splice(pc, eq + 1, ln.cend, pcs, 1))
                return 0;
            return flush_out(pc);
        }
        /* a new key goes after the section's last line that is not
           blank (comments count) */
        last_nonblank(pc, hdr.start, section_end(pc, &hdr), &ln);
        if (!ln.term)
            pcs[np++] = far_piece("\r\n", 2);
        pcs[np++] = far_piece(k.p, k.n);
        pcs[np++] = far_piece("=", 1);
        pcs[np++] = far_piece(val, vn);
        if (ln.term)
            pcs[np++] = far_piece("\r\n", 2);
        if (!splice(pc, ln.next, ln.next, pcs, np))
            return 0;
        return flush_out(pc);
    }
    if (!key || !val)
        return flush_out(pc);   /* nothing to delete; the file is made */
    k = trimmed(key, 0);
    while (val[vn] && (u8)val[vn] >= 0x20)
        vn++;
    while (vn && blank((u8)val[vn - 1]))
        vn--;
    /* a new section goes after the file's last line that is not blank,
       a blank line before it; in a file of blank lines, at the start */
    if (last_nonblank(pc, 0, pc->len, &ln)) {
        pcs[np++] = far_piece(ln.term ? "\r\n" : "\r\n\r\n", ln.term ? 2 : 4);
        eq = ln.next;
    } else
        eq = 0;
    pcs[np++] = far_piece("[", 1);
    pcs[np++] = far_piece(s.p, s.n);
    pcs[np++] = far_piece("]\r\n", 3);
    pcs[np++] = far_piece(k.p, k.n);
    pcs[np++] = far_piece("=", 1);
    pcs[np++] = far_piece(val, vn);
    if (!eq || ln.term)
        pcs[np++] = far_piece("\r\n", 2);
    if (!splice(pc, eq, eq, pcs, np))
        return 0;
    return flush_out(pc);
}

/* ---- [w16] profilelog=1 (a debugging aid; winboot.c): each read to
   the debuglog: the file, section, key, size, result and what the buffer
   got (NULs as '|', up to 80 characters) ---- */
u16 profile_log;

static void plog_str(const char FAR *p)
{
    if (!p) {
        kdbg("(null)");
        return;
    }
    if (!FP_SEG(p)) {
        kdbg("#");
        kdbghex(FP_OFF(p));
        return;
    }
    kdbg("\"");
    kdbg(p);
    kdbg("\"");
}

static int plog(const char FAR *file, const char FAR *sec, const char FAR *key,
                const char FAR *buf, int n, int r)
{
    static char b[84];
    int i;
    if (!profile_log)
        return r;
    kdbg("w16: profile ");
    plog_str(file);
    kdbg(" [");
    plog_str(sec);
    kdbg("] ");
    plog_str(key);
    kdbg(" n=");
    kdbghex((u16)n);
    kdbg(" -> ");
    kdbghex((u16)r);
    kdbg(" ");
    for (i = 0; buf && i < r + 1 && i < 80 && i < n; i++)
        b[i] = buf[i] ? buf[i] : '|';
    b[i] = 0;
    kdbg(b);
    kdbg("\r\n");
    return r;
}

/* ---- the APIs ---- */

extern int ptr_dead(const void FAR *p);                 /* kmisc.c */
extern u32 ptr_room(const void FAR *p, int write);      /* kmisc.c */

/* A string argument with a freed or not-present selector: Windows 3.1
   faults on it and recovers through KERNEL's "__GP" table, returning 0
   with nothing done (TK94, both kernels: the buffer, the section, the
   value) */
static int any_dead(const char FAR *a, const char FAR *b, const char FAR *c,
                    const char FAR *d)
{
    return ptr_dead(a) || ptr_dead(b) || ptr_dead(c) || ptr_dead(d);
}

/* 0 for a string read with nothing done; the buffer's first byte cleared
   when it can be (TK94: GetPrivateProfileString with a dead section left
   the buffer empty) */
static int dead_read(char FAR *buf, int n)
{
    if (n && ptr_room(buf, 1))
        buf[0] = 0;
    return 0;
}

/* A value that runs past its segment's limit (no NUL before it): 3.1
   writes what can be read, "" for an offset past the limit and "abcd"
   for four bytes at its end (TK94 ProfWrite.L and .E). w16 copies those
   bytes into a block of their own; *h is the block (0: none needed). */
static const char FAR *readable(const char FAR *s, u16 *h)
{
    u32 room, i;
    u16 sel;
    char FAR *c;
    *h = 0;
    if (!FP_SEG(s))
        return s;
    room = ptr_room(s, 0);
    for (i = 0; i < room; i++)
        if (!s[i])
            return s;
    /* (the copy and its NUL in one segment: a whole 64K segment without
       one put the NUL at c[10000h], which is c[0]) */
    if (room > 0xFFFFUL)
        room = 0xFFFFUL;
    *h = galloc(GMEM_FIXED_, room + 1, 0, &sel);
    if (!*h)
        return "";
    c = (char FAR *)MK_FP(sel, 0);
    for (i = 0; i < room; i++)
        c[i] = s[i];
    c[room] = 0;
    return c;
}

static int win_ini_path(char *path)
{
    return resolve("WIN.INI", path);
}

u16 KAPI GetProfileInt(const char FAR *sec, const char FAR *key, u16 def)  /* KERNEL.57 */
{
    char *path = api_path;
    /* (a freed or not-present section or key: the default; it was read
       and faulted in KERNEL. UNVERIFIED what 3.1 gives: its String
       functions give 0 characters there, TK94, and its Int functions
       the default for no string) */
    if (any_dead(sec, key, 0, 0))
        return def;
    if (!win_ini_path(path))
        return def;
    return read_int(sec, key, def, path, &win_ini);
}

int KAPI GetProfileString(const char FAR *sec, const char FAR *key,
                          const char FAR *def, char FAR *buf, int n)  /* KERNEL.58 */
{
    char *path = api_path;
    if (any_dead(sec, key, def, buf))
        return dead_read(buf, n);
    if (!win_ini_path(path))
        return put_default(def, buf, n ? (u32)(u16)n : 0x10000UL);
    return plog("WIN.INI", sec, key, buf, n, read_string(sec, key, def, buf, n, path, &win_ini));
}

u16 KAPI WriteProfileString(const char FAR *sec, const char FAR *key,
                            const char FAR *val)                /* KERNEL.59 */
{
    char *path = api_path;
    if (!sec && !key && !val) {         /* observed: returns 0 */
        drop(&win_ini);
        return 0;
    }
    if (any_dead(sec, key, val, 0) || !win_ini_path(path))
        return 0;
    {
        u16 h, r;
        val = readable(val, &h);
        r = write_string(sec, key, val, path, &win_ini);
        if (h)
            GlobalFree(h);
        return r;
    }
}

u16 KAPI GetPrivateProfileInt(const char FAR *sec, const char FAR *key, u16 def,
                              const char FAR *file)             /* KERNEL.127 */
{
    char *path = api_path;
    if (any_dead(sec, key, file, 0))    /* (as GetProfileInt's) */
        return def;
    if (!file || !resolve(file, path))
        return def;
    return read_int(sec, key, def, path, cache_for(path));
}

int KAPI GetPrivateProfileString(const char FAR *sec, const char FAR *key,
                                 const char FAR *def, char FAR *buf, int n,
                                 const char FAR *file)          /* KERNEL.128 */
{
    char *path = api_path;
    u16 h[5], i;
    int r;
    if (any_dead(sec, key, def, buf) || ptr_dead(file))
        return dead_read(buf, n);
    /* names as far as they can be read (TK94 ProfSec.L and .E) */
    sec = readable(sec, &h[0]);
    key = readable(key, &h[1]);
    def = readable(def, &h[2]);
    file = readable(file, &h[3]);
    h[4] = 0;
    /* a buffer that cannot be written: the length all the same, nothing
       stored (ProfBuf.N and .R) */
    if (!FP_SEG(buf) || (ptr_room(buf, 0) && !ptr_room(buf, 1))) {
        u16 sel;
        h[4] = galloc(GMEM_FIXED_, n ? (u32)(u16)n : 0x10000UL, 0, &sel);
        buf = h[4] ? (char FAR *)MK_FP(sel, 0) : 0;
    }
    if (!FP_SEG(buf))
        r = 0;
    else if (!file || !resolve(file, path))
        r = plog(file, sec, key, buf, n, put_default(def, buf, n ? (u32)(u16)n : 0x10000UL));
    else
        r = plog(file, sec, key, buf, n, read_string(sec, key, def, buf, n, path, cache_for(path)));
    for (i = 0; i < 5; i++)
        if (h[i])
            GlobalFree(h[i]);
    return r;
}

u16 KAPI WritePrivateProfileString(const char FAR *sec, const char FAR *key,
                                   const char FAR *val,
                                   const char FAR *file)        /* KERNEL.129 */
{
    char *path = api_path;
    if (!sec && !key && !val) {         /* observed: returns 0 */
        /* the named file's copy: WIN.INI's when it names WIN.INI (the
           private one went, and WIN.INI's stayed: KERNEL audit, H25) */
        drop(file && !ptr_dead(file) && resolve(file, path) ? cache_for(path) : &priv_ini);
        return 0;
    }
    if (any_dead(sec, key, val, file) || !file || !resolve(file, path))
        return 0;
    {
        u16 h, r;
        val = readable(val, &h);
        r = write_string(sec, key, val, path, cache_for(path));
        if (h)
            GlobalFree(h);
        return r;
    }
}
