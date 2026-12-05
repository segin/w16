/*
 * hfs.c - w16 Windows Help: writing the help file system, for the files
 * WINHELP keeps: WINHELP.BMK (bookmarks) and <name>.ANN (annotations).
 * Portable, as hlp.c (tests/winhelp/hfstest.c builds it on the host).
 *
 * The layout is the help file's (hlp.c; Winterhoff's helpfile.txt also
 * describes the annotation file): a 16-byte header (magic 00035F3Fh, the
 * directory's offset, the first free block or -1, the size), blocks each
 * behind a 9-byte FILEHEADER (reserved size including the header, used
 * size, flags: 4 for the directory), and the directory, a B+ tree of
 * names and offsets ("z4", flags 0402h). How 3.1's WINHELP allocates was
 * observed in the files it left (WH3, WH4):
 *  - a file is written when it is closed: at the end of the file system,
 *    its reserved size exactly its size; the directory is written after
 *    each file, in place when it still fits (the annotation file:
 *    @LINK at 10h, the directory at 1Bh, @VERSION at CAh; the bookmark
 *    file: the one bookmark file at 10h, the directory at 34h);
 *  - a file that grows past its block moves to the end; its old block
 *    goes on the free list: its first 8 bytes become the block's size and
 *    the next free block's offset (-1), the rest is left as it was;
 *  - directory pages: 128 bytes in .ANN files, 1024 in WINHELP.BMK; the
 *    directory's reserved size is 9 + 38 + its pages.
 * UNVERIFIED (not observed): which free block a new file takes (w16: the
 * first big enough, whole), and directories of more than one page (w16:
 * the leaves in order, under index pages in as many levels as they take,
 * each index page's first child without a name, each other child named
 * by the first name under it).
 *
 * The whole file system is one segment (0FF00h bytes at most), its
 * directory as many files as fit in that. Files read from disk may be
 * damaged: nothing is taken from them that does not lie within them.
 */
#include "hfs.h"

static void w16le(LPB p, WORD v) { p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); }
static void w32le(LPB p, DWORD v) { w16le(p, (WORD)v); w16le(p + 2, (WORD)(v >> 16)); }

#define SEG 0xFF00UL

/* a block grown to hold need bytes, its first used bytes kept (first:
   the size of a new one) */
static BOOL grow_block(LPB FAR *buf, DWORD used, DWORD FAR *cap, DWORD need, DWORD first)
{
    LPB n;
    DWORD c = *cap;
    if (need <= *cap)
        return TRUE;
    if (need > SEG)
        return FALSE;
    while (c < need)
        c = c ? c * 2 : first;
    if (c > SEG)
        c = SEG;
    n = (LPB)hio_alloc(c);
    if (!n)
        return FALSE;
    if (*buf) {
        hlp_memcpy(n, *buf, used);
        hio_free(*buf);
    }
    *buf = n;
    *cap = c;
    return TRUE;
}

static BOOL grow(HFS FAR *f, DWORD need)
{
    return grow_block(&f->buf, f->size, &f->cap, need, 1024);
}

static void header(HFS FAR *f)
{
    w32le(f->buf, 0x00035F3FUL);
    w32le(f->buf + 4, f->dirstart);
    w32le(f->buf + 8, f->freelist);
    w32le(f->buf + 12, f->size);
}

static void init(HFS FAR *f)
{
    f->buf = NULL;
    f->cap = f->size = 0;
    f->dirstart = 0;
    f->freelist = 0xFFFFFFFFUL;
    f->ent = NULL;
    f->n = f->maxent = 0;
    f->names = NULL;
    f->nnames = f->maxnames = 0;
}

BOOL hfs_new(HFS FAR *f, WORD pagesize)
{
    init(f);
    f->pagesize = pagesize;
    if (!grow(f, 16))
        return FALSE;
    f->size = 16;
    header(f);
    return TRUE;
}

void hfs_free(HFS FAR *f)
{
    if (f->buf)
        hio_free(f->buf);
    if (f->ent)
        hio_free(f->ent);
    if (f->names)
        hio_free(f->names);
    init(f);
}

static char FAR *ent_name(HFS FAR *f, WORD i)
{
    return f->names + f->ent[i].name;
}

/* a directory entry more: name's first k characters (FALSE: no room) */
static BOOL add_entry(HFS FAR *f, const char FAR *name, WORD k, DWORD off)
{
    DWORD cap;
    if (f->n == f->maxent) {
        LPB e = (LPB)f->ent;
        cap = (DWORD)f->maxent * sizeof(HFSENT);
        if (!grow_block(&e, cap, &cap, cap + sizeof(HFSENT), 16 * sizeof(HFSENT)))
            return FALSE;
        f->ent = (HFSENT FAR *)e;
        f->maxent = (WORD)(cap / sizeof(HFSENT));
    }
    {
        LPB nm = (LPB)f->names;
        cap = f->maxnames;
        if (!grow_block(&nm, f->nnames, &cap, (DWORD)f->nnames + k + 1, 256))
            return FALSE;
        f->names = (char FAR *)nm;
        f->maxnames = (WORD)cap;
    }
    hlp_memcpy(f->names + f->nnames, name, k);
    f->names[f->nnames + k] = 0;
    f->ent[f->n].name = f->nnames;
    f->ent[f->n].off = off;
    f->nnames += k + 1;
    f->n++;
    return TRUE;
}

/* the length of the string at s with its NUL, if it ends before end */
static WORD strn(LPCB s, LPCB end)
{
    LPCB p;
    for (p = s; p < end; p++)
        if (!*p)
            return (WORD)(p - s) + 1;
    return 0;
}

/* a file system as found: its directory's pages must lie in it, their
   entries in their pages and the files they name in the file system; a
   chain of leaves ends after as many pages as there are */
BOOL hfs_load(HFS FAR *f, LPCB data, DWORD n)
{
    DWORD d, base, npages, visits = 0;
    short page;
    WORD ps, lev, nlev;
    init(f);
    if (n < 16 || n > SEG || hlp_rl(data) != 0x00035F3FUL)
        return FALSE;
    f->dirstart = hlp_rl(data + 4);
    f->freelist = hlp_rl(data + 8);
    d = f->dirstart + 9;
    if (f->dirstart > n || d + 38 > n || hlp_rw(data + d) != 0x293B)
        return FALSE;
    ps = hlp_rw(data + d + 4);
    base = d + 38;
    if (ps < 16)
        return FALSE;
    npages = (n - base) / ps;
    f->pagesize = ps;
    if (!grow(f, n))
        return FALSE;
    hlp_memcpy(f->buf, data, n);
    f->size = n;
    /* the first leaf: down the first children */
    page = (short)hlp_rw(data + d + 26);
    nlev = hlp_rw(data + d + 32);
    for (lev = 1; lev < nlev; lev++) {
        if (page < 0 || (DWORD)page >= npages)
            goto bad;
        page = (short)hlp_rw(data + base + (DWORD)page * ps + 4);
    }
    while (page >= 0) {
        LPCB p, e, end;
        WORD cnt, i;
        if ((DWORD)page >= npages || visits++ >= npages)
            goto bad;
        p = data + base + (DWORD)page * ps;
        end = p + ps;
        cnt = hlp_rw(p + 2);
        e = p + 8;
        for (i = 0; i < cnt; i++) {
            WORD k = strn(e, end);
            DWORD off;
            if (!k || end - e < k + 4)
                goto bad;
            off = hlp_rl(e + k);
            /* (a file that is not there is left out) */
            if (off >= 16 && off <= n - 9 && hlp_rl(data + off + 4) <= n - 9 - off &&
                !add_entry(f, (const char FAR *)e, k - 1, off))
                goto bad;
            e += k + 4;
        }
        page = (short)hlp_rw(p + 6);
    }
    return TRUE;
bad:
    hfs_free(f);
    return FALSE;
}

static int find(HFS FAR *f, const char FAR *name)
{
    WORD i;
    for (i = 0; i < f->n; i++)
        if (!hlp_strcmp(ent_name(f, i), name))
            return i;
    return -1;
}

LPB hfs_get(HFS FAR *f, const char FAR *name, DWORD FAR *len)
{
    int i = find(f, name);
    DWORD off;
    if (i < 0)
        return NULL;
    off = f->ent[i].off;
    if (off > f->size - 9 || hlp_rl(f->buf + off + 4) > f->size - 9 - off)
        return NULL;
    *len = hlp_rl(f->buf + off + 4);
    return f->buf + off + 9;
}

/* a block on the free list: its size and the old list head */
static void release(HFS FAR *f, DWORD off)
{
    DWORD size = hlp_rl(f->buf + off);
    w32le(f->buf + off, size);
    w32le(f->buf + off + 4, f->freelist);
    f->freelist = off;
}

/* a block of exactly n bytes, or the first free one that is big enough
   (a free list as found is followed while it stays in the file, at most
   as many blocks as could be there) */
static DWORD alloc(HFS FAR *f, DWORD n, DWORD FAR *reserved)
{
    DWORD prev = 0, cur = f->freelist, at, visits = 0;
    while (cur != 0xFFFFFFFFUL && cur >= 16 && cur + 8 <= f->size && visits++ < f->size / 8) {
        DWORD size = hlp_rl(f->buf + cur), next = hlp_rl(f->buf + cur + 4);
        if (size >= n && size <= f->size - cur) {
            if (prev)
                w32le(f->buf + prev + 4, next);
            else
                f->freelist = next;
            *reserved = size;
            return cur;
        }
        prev = cur;
        cur = next;
    }
    if (!grow(f, f->size + n))
        return 0;
    at = f->size;
    f->size += n;
    hlp_memset(f->buf + at, 0, n);
    *reserved = n;
    return at;
}

/* write a block's contents: in place when they fit, else elsewhere, the
   old block let go only then (on failure nothing has changed) */
static DWORD put_block(HFS FAR *f, DWORD old, LPCB data, DWORD n, BYTE flags)
{
    DWORD at, reserved;
    if (old && hlp_rl(f->buf + old) >= n + 9) {
        at = old;
        reserved = hlp_rl(f->buf + old);
    } else {
        at = alloc(f, n + 9, &reserved);
        if (!at)
            return 0;
        if (old)
            release(f, old);
    }
    w32le(f->buf + at, reserved);
    w32le(f->buf + at + 4, n);
    f->buf[at + 8] = flags;
    hlp_memcpy(f->buf + at + 9, data, n);
    return at;
}

/* one index level over n nodes (pg: their pages, ky: the first entry
   under each), its pages numbered from first; its own nodes into npg and
   nky; the pages written when d is given. Returns how many pages. (Every
   name fits a leaf, so at least two children fit an index page: each
   level has fewer pages than the one below.) */
static WORD index_level(HFS FAR *f, WORD n, WORD FAR *pg, WORD FAR *ky, WORD first,
                        WORD FAR *npg, WORD FAR *nky, LPB d)
{
    WORD ps = f->pagesize, c, np = 0, fill = 0, cnt = 0;
    LPB p = NULL, e = NULL;
    for (c = 0; c < n; c++) {
        WORD k = hlp_strlen(ent_name(f, ky[c])) + 1;
        if (c == 0 || fill + k + 2 > ps) {
            if (p) {
                w16le(p, (WORD)(ps - (e - p)));
                w16le(p + 2, cnt);
            }
            npg[np] = first + np;
            nky[np] = ky[c];
            if (d) {
                p = d + 38 + (DWORD)(first + np) * ps;
                e = p + 6;
                w16le(p + 4, pg[c]);
            }
            np++;
            fill = 6;
            cnt = 0;
            continue;
        }
        if (d) {
            hlp_memcpy(e, ent_name(f, ky[c]), k);
            w16le(e + k, pg[c]);
            e += k + 2;
        }
        fill += k + 2;
        cnt++;
    }
    if (p) {
        w16le(p, (WORD)(ps - (e - p)));
        w16le(p + 2, cnt);
    }
    return np;
}

/* the directory: leaf pages in name order, index pages over them */
static BOOL write_dir(HFS FAR *f)
{
    WORD ps = f->pagesize, i, j, nleaves, npages, nlev, n, root, pass;
    WORD FAR *w;            /* four lists of nleaves words */
    WORD FAR *pg, FAR *ky, FAR *npg, FAR *nky;
    DWORD used = 0, at;
    LPB d = NULL;
    if (ps < 16)
        return FALSE;
    /* sort (insertion; few entries) */
    for (i = 1; i < f->n; i++)
        for (j = i; j > 0 && hlp_strcmp(ent_name(f, j - 1), ent_name(f, j)) > 0; j--) {
            HFSENT t = f->ent[j];
            f->ent[j] = f->ent[j - 1];
            f->ent[j - 1] = t;
        }
    /* count the leaves */
    {
        WORD fill = 8;
        nleaves = 1;
        for (i = 0; i < f->n; i++) {
            WORD k = hlp_strlen(ent_name(f, i)) + 1 + 4;
            if (k > ps - 8)
                return FALSE;           /* a name too long for a page */
            if (fill + k > ps) {
                nleaves++;
                fill = 8;
            }
            fill += k;
        }
    }
    w = (WORD FAR *)hio_alloc((DWORD)nleaves * 4 * sizeof(WORD));
    if (!w)
        return FALSE;
    /* the index levels: counted first, then written */
    npages = nleaves;
    nlev = 1;
    root = 0;
    for (pass = 0; pass < 2; pass++) {
        WORD fill = 8;
        pg = w;
        ky = w + nleaves;
        npg = w + 2 * nleaves;
        nky = w + 3 * nleaves;
        /* the leaves' nodes (and, the second time, the leaves) */
        n = 0;
        for (i = 0; i < f->n || n == 0; i++) {
            WORD k = i < f->n ? hlp_strlen(ent_name(f, i)) + 1 + 4 : 0;
            if (n == 0 || fill + k > ps) {
                pg[n] = n;
                ky[n] = i;
                n++;
                fill = 8;
            }
            if (i >= f->n)
                break;
            fill += k;
        }
        if (d) {
            for (j = 0; j < nleaves; j++) {
                LPB p = d + 38 + (DWORD)j * ps, e = p + 8;
                WORD end = j + 1 < nleaves ? ky[j + 1] : f->n, cnt = 0;
                for (i = ky[j]; i < end; i++) {
                    WORD k = hlp_strlen(ent_name(f, i)) + 1;
                    hlp_memcpy(e, ent_name(f, i), k);
                    w32le(e + k, f->ent[i].off);
                    e += k + 4;
                    cnt++;
                }
                w16le(p, (WORD)(ps - (e - p)));
                w16le(p + 2, cnt);
                w16le(p + 4, j ? j - 1 : 0xFFFF);
                w16le(p + 6, j + 1 < nleaves ? j + 1 : 0xFFFF);
            }
        }
        npages = nleaves;
        nlev = 1;
        root = 0;
        while (n > 1) {
            WORD m = index_level(f, n, pg, ky, npages, npg, nky, d), FAR *t;
            npages += m;
            nlev++;
            root = npg[m - 1];
            n = m;
            t = pg; pg = npg; npg = t;
            t = ky; ky = nky; nky = t;
        }
        if (d)
            break;
        used = 38 + (DWORD)npages * ps;
        if (used > SEG)
            break;
        d = (LPB)hio_alloc(used);
        if (!d)
            break;
    }
    hio_free(w);
    if (!d)
        return FALSE;
    w16le(d, 0x293B);
    w16le(d + 2, 0x0402);
    w16le(d + 4, ps);
    d[6] = 'z';
    d[7] = '4';
    w16le(d + 22, 0);
    w16le(d + 24, 0);
    w16le(d + 26, root);
    w16le(d + 28, 0xFFFF);
    w16le(d + 30, npages);
    w16le(d + 32, nlev);
    w32le(d + 34, f->n);
    at = put_block(f, f->dirstart, d, used, 4);
    hio_free(d);
    if (!at)
        return FALSE;
    f->dirstart = at;
    header(f);
    return TRUE;
}

BOOL hfs_put(HFS FAR *f, const char FAR *name, LPCB data, DWORD n)
{
    int i = find(f, name);
    DWORD at;
    LPB copy = (LPB)hio_alloc(n ? n : 1);   /* data may live in the buffer */
    if (!copy)
        return FALSE;
    hlp_memcpy(copy, data, n);
    at = put_block(f, i >= 0 ? f->ent[i].off : 0, copy, n, 0);
    hio_free(copy);
    if (!at)
        return FALSE;
    if (i >= 0)
        f->ent[i].off = at;
    else if (!add_entry(f, name, hlp_strlen(name), at))
        return FALSE;
    return write_dir(f);
}

BOOL hfs_del(HFS FAR *f, const char FAR *name)
{
    int i = find(f, name);
    WORD k;
    if (i < 0)
        return FALSE;
    release(f, f->ent[i].off);
    for (k = (WORD)i + 1; k < f->n; k++)
        f->ent[k - 1] = f->ent[k];
    f->n--;
    return write_dir(f);
}
