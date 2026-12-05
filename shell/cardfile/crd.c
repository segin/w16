/*
 * crd.c - w16 Cardfile: .CRD files.
 *
 * The format as observed on Windows 3.1 (docs/crd-format.md; probes CF2-
 * CF7) agrees with Microsoft's published description (KB Q99340, "Windows
 * 3.1 Card File Format", facts only) and the Cardwin project's notes:
 *   "MGC" WORD count                          (3.0, and 3.1 without objects)
 *   "RRG" DWORD next object number, WORD count (3.1 with objects)
 *   count index entries of 52 bytes: 6 zero bytes, DWORD offset of the
 *   card's body, a zero byte, the 40-byte index field, a zero byte;
 *   then the bodies in index order:
 *   MGC: WORD picture size; if not 0: WORD width, height, x, y, the bits;
 *        WORD text length, the text
 *   RRG: WORD 1 if there is an object; then DWORD its number, the object
 *        as OleSaveToStream writes it, WORD character width and height,
 *        RECT (left, top, right, bottom), WORD 0 embedded/1 linked/2
 *        static; WORD text length, the text.
 * Cardfile 3.1 writes MGC unless a card has an object (CF2, CF6).
 */
#include "cardfile.h"

char g_srcpath[144];                    /* the file bodies are read from */
static HFILE src = HFILE_ERROR;

#define ENTRY_SIZE  52

HFILE g_srcfile_handle(void)
{
    if (src == HFILE_ERROR && g_srcpath[0]) {
        OFSTRUCT of;
        src = OpenFile(g_srcpath, &of, OF_READ | OF_SHARE_DENY_NONE);
        if (src == HFILE_ERROR)
            msg_box(IDS_REOPEN, g_srcpath, MB_OK | MB_ICONEXCLAMATION);
    }
    return src;
}

static void src_close(void)
{
    if (src != HFILE_ERROR)
        _lclose(src);
    src = HFILE_ERROR;
}

static BOOL rd_word(HFILE f, WORD *w)
{
    return f_read(f, w, 2);
}

static BOOL wr_word(HFILE f, WORD w)
{
    return f_write(f, &w, 2);
}

/* ---- bodies ---- */

/* set by a body read that failed for want of memory (not a bad body) */
BOOL g_nomem;

/* MGC pictures: WORD size, width, height, x, y, then the bitmap's bits
   (monochrome, rows of whole words: what GetBitmapBits gives for a
   one-plane bitmap). UNVERIFIED beyond the 3.0 files we made (CF6). */
static BOOL mgc_pic_read(HFILE f, WORD size, PICTURE *p)
{
    WORD hdr[4];
    HGLOBAL h;
    LPSTR bits;
    HBITMAP bm;
    if (!f_read(f, hdr, sizeof hdr))
        return FALSE;
    /* The header must describe the bits that follow: a width and height
       of 1 to 32767 whose rows of whole words fit in size bytes. A file
       whose header claims 2000 x 2000 over 4 bytes made CreateBitmap read
       past the block (an outside audit, C3); 3.1 says "This card cannot
       be viewed. Delete the card." and shows the card empty. */
    if (!hdr[0] || !hdr[1] || hdr[0] > 0x7FFF || hdr[1] > 0x7FFF ||
        ((DWORD)hdr[0] + 15) / 16 * 2 * hdr[1] > size)
        return FALSE;
    h = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!h) {
        g_nomem = TRUE;
        return FALSE;
    }
    bits = GlobalLock(h);
    if (!f_read(f, bits, size)) {
        GlobalUnlock(h);
        GlobalFree(h);
        return FALSE;
    }
    bm = CreateBitmap(hdr[0], hdr[1], 1, 1, bits);
    GlobalUnlock(h);
    GlobalFree(h);
    if (!bm) {
        g_nomem = TRUE;
        return FALSE;
    }
    p->kind = PIC_BITMAP;
    p->bmp = bm;
    p->cx = hdr[0];
    p->cy = hdr[1];
    /* a 3.0 file places pictures in eighths of a character cell: a picture
       15 pixels down (cy 15) was written as 8 (picture scenario).
       UNVERIFIED: reading back (convert scenario, PIC30Y.CRD) */
    p->x = MulDiv(hdr[2], g_cx, 8);
    p->y = MulDiv(hdr[3], g_cy, 8);
    return TRUE;
}

static BOOL text_read(HFILE f, HGLOBAL FAR *text, WORD FAR *cb)
{
    WORD n;
    LPSTR t;
    if (!rd_word(f, &n))
        return FALSE;
    *cb = n;
    *text = GlobalAlloc(GMEM_MOVEABLE, (DWORD)n + 1);
    if (!*text) {
        g_nomem = TRUE;
        return FALSE;
    }
    t = GlobalLock(*text);
    if (!f_read(f, t, n)) {
        GlobalUnlock(*text);
        GlobalFree(*text);
        *text = NULL;
        return FALSE;
    }
    t[n] = 0;
    GlobalUnlock(*text);
    return TRUE;
}

static BOOL body_parts(HFILE f, int fmt, DWORD pos, HGLOBAL FAR *text, WORD FAR *cb, PICTURE *p);

/* Read a body at pos: its text (a global block with a NUL) and picture.
   On a failure the picture read so far is freed (an outside audit, M1:
   a bitmap or object read before a short text was left behind). */
BOOL body_read(HFILE f, int fmt, DWORD pos, HGLOBAL FAR *text, WORD FAR *cb, PICTURE *p)
{
    g_nomem = FALSE;
    if (body_parts(f, fmt, pos, text, cb, p))
        return TRUE;
    pic_free(p);
    return FALSE;
}

static BOOL body_parts(HFILE f, int fmt, DWORD pos, HGLOBAL FAR *text, WORD FAR *cb, PICTURE *p)
{
    WORD w;
    *text = NULL;
    *cb = 0;
    if (_llseek(f, pos, 0) != (LONG)pos || !rd_word(f, &w))
        return FALSE;
    if (fmt == FMT_MGC) {
        if (w && !mgc_pic_read(f, w, p))
            return FALSE;
    } else if (w) {
        WORD tail[8];
        DWORD at;
        if (!f_read(f, &p->id, 4))
            return FALSE;
        at = _llseek(f, 0, 1);
        if (!ole_load(f, p, &at))
            return FALSE;
        _llseek(f, at, 0);
        if (!f_read(f, tail, 14))
            return FALSE;
        p->ccx = tail[0];
        p->ccy = tail[1];
        /* the rectangle was made with characters of ccx by ccy pixels */
        p->x = MulDiv(tail[2], g_cx, p->ccx ? p->ccx : g_cx);
        p->y = MulDiv(tail[3], g_cy, p->ccy ? p->ccy : g_cy);
        p->cx = MulDiv(tail[4], g_cx, p->ccx ? p->ccx : g_cx) - p->x;
        p->cy = MulDiv(tail[5], g_cy, p->ccy ? p->ccy : g_cy) - p->y;
        p->otype = tail[6];
    }
    return text_read(f, text, cb);
}

/* The picture as a monochrome bitmap, the way a 3.0 file keeps it. An
   object becomes one a pixel wider and higher than its rectangle, drawn
   into the rectangle (CF6; the original leaves the extra row and column
   as they were in memory, here black). Returns the bitmap and its size;
   *own: the caller deletes it. */
static HBITMAP pic_mono(PICTURE *p, int *w, int *h, BOOL *own)
{
    *own = FALSE;
    if (p->kind == PIC_BITMAP) {
        *w = p->cx;
        *h = p->cy;
        return p->bmp;
    }
    if (p->kind == PIC_OBJECT && p->obj) {
        HDC scr = GetDC(NULL), mem = CreateCompatibleDC(scr);
        HBITMAP bm = CreateBitmap(p->cx + 1, p->cy + 1, 1, 1, NULL), old;
        RECT r;
        ReleaseDC(NULL, scr);
        if (!bm || !mem) {
            if (bm)
                DeleteObject(bm);
            if (mem)
                DeleteDC(mem);
            return NULL;
        }
        old = SelectObject(mem, bm);
        /* the original's extra column read mostly white, its last row
           black (it is uninitialised memory there) */
        PatBlt(mem, 0, 0, p->cx + 1, p->cy + 1, WHITENESS);
        PatBlt(mem, 0, p->cy, p->cx + 1, 1, BLACKNESS);
        SetRect(&r, 0, 0, p->cx, p->cy);
        ole_draw(p, mem, &r);
        SelectObject(mem, old);
        DeleteDC(mem);
        *w = p->cx + 1;
        *h = p->cy + 1;
        *own = TRUE;
        return bm;
    }
    return NULL;
}

/* a bitmap's bits as GetBitmapBits gives them, in a global block */
static HGLOBAL bitmap_bits(HBITMAP bm, BITMAP *info, DWORD *size)
{
    HGLOBAL h;
    GetObject(bm, sizeof *info, (LPSTR)info);
    *size = (DWORD)info->bmWidthBytes * info->bmHeight * info->bmPlanes;
    h = GlobalAlloc(GMEM_MOVEABLE, *size ? *size : 1);
    if (h)
        GetBitmapBits(bm, *size, GlobalLock(h));
    return h;
}

static BOOL write_block(HFILE f, HGLOBAL h, DWORD size)
{
    BOOL ok;
    if (size > 0xFFFFu)
        return FALSE;                   /* larger than a WORD can say */
    ok = f_write(f, GlobalLock(h), (WORD)size);
    GlobalUnlock(h);
    return ok;
}

/* A 3.0 picture in a 3.1 file: the static BITMAP object the original
   makes of it (CF8): HIMETRIC size 0 x 0, the monochrome bitmap as
   presentation (a 14-byte BITMAP, then the bits), the rectangle x, y,
   x + width - 1, y + height - 1, type 2. */
static BOOL write_static_bitmap(HFILE f, PICTURE *p)
{
    static const BYTE head[] = {
        0x01, 0x05, 0, 0,               /* OLE 1.0 stream */
        3, 0, 0, 0,                     /* static */
        7, 0, 0, 0, 'B', 'I', 'T', 'M', 'A', 'P', 0,
        0, 0, 0, 0, 0, 0, 0, 0          /* width, height (HIMETRIC) */
    };
    BITMAP bm;
    DWORD size, total;
    WORD info[7], tail[7];
    HGLOBAL h = bitmap_bits(p->bmp, &bm, &size);
    BOOL ok;
    if (!h)
        return FALSE;
    total = size + 14;
    info[0] = 0;
    info[1] = bm.bmWidth;
    info[2] = bm.bmHeight;
    info[3] = bm.bmWidthBytes;
    info[4] = bm.bmPlanes | (bm.bmBitsPixel << 8);
    info[5] = info[6] = 0;
    tail[0] = g_cx;
    tail[1] = g_cy;
    tail[2] = p->x;
    tail[3] = p->y;
    tail[4] = p->x + p->cx - 1;
    tail[5] = p->y + p->cy - 1;
    tail[6] = 2;
    ok = f_write(f, head, sizeof head) && f_write(f, &total, 4) && f_write(f, info, 14) &&
         write_block(f, h, size) && f_write(f, tail, sizeof tail);
    GlobalUnlock(h);
    GlobalFree(h);
    return ok;
}

/* Write a body at the file's position; returns its offset or -1. */
DWORD body_write(HFILE f, int fmt, LPCSTR text, WORD cb, PICTURE *p)
{
    DWORD pos = _llseek(f, 0, 1);
    if (fmt == FMT_MGC) {
        int w, h;
        BOOL own;
        HBITMAP bm = pic_mono(p, &w, &h, &own);
        if (bm) {
            BITMAP info;
            DWORD size;
            WORD hdr[5];
            HGLOBAL bits = bitmap_bits(bm, &info, &size);
            BOOL ok;
            if (own)
                DeleteObject(bm);
            if (!bits)
                return (DWORD)-1;
            hdr[0] = (WORD)size;
            hdr[1] = w;
            hdr[2] = h;
            hdr[3] = MulDiv(p->x, 8, g_cx);  /* eighths of a cell (above) */
            hdr[4] = MulDiv(p->y, 8, g_cy);
            ok = size <= 0xFFFFu && f_write(f, hdr, sizeof hdr) && write_block(f, bits, size);
            GlobalUnlock(bits);
            GlobalFree(bits);
            if (!ok)
                return (DWORD)-1;
        } else if (!wr_word(f, 0)) {
            return (DWORD)-1;
        }
    } else {
        if (p->kind == PIC_OBJECT && p->obj) {
            WORD tail[7];
            if (!wr_word(f, 1) || !f_write(f, &p->id, 4) || !ole_save(f, p))
                return (DWORD)-1;
            tail[0] = g_cx;
            tail[1] = g_cy;
            tail[2] = p->x;
            tail[3] = p->y;
            tail[4] = p->x + p->cx;
            tail[5] = p->y + p->cy;
            tail[6] = p->otype;
            if (!f_write(f, tail, sizeof tail))
                return (DWORD)-1;
        } else if (p->kind == PIC_BITMAP && p->bmp) {
            /* the next number (crd_open sets where they start) */
            DWORD id = g_lastobj++;
            if (!wr_word(f, 1) || !f_write(f, &id, 4) || !write_static_bitmap(f, p))
                return (DWORD)-1;
        } else
        if (!wr_word(f, 0))
            return (DWORD)-1;
    }
    if (!wr_word(f, cb) || !f_write(f, text, cb))
        return (DWORD)-1;
    return pos;
}

/* The length of the body at pos, found by reading it (the format stores
   no lengths; an object's is found by parsing it, as Q99340 says). */
static DWORD body_len(HFILE f, int fmt, DWORD pos)
{
    WORD w, n;
    DWORD at = pos + 2;
    if (_llseek(f, pos, 0) != (LONG)pos || !rd_word(f, &w))
        return 0;
    if (fmt == FMT_MGC) {
        if (w)
            at += 8 + (DWORD)w;
    } else if (w) {
        at = ole_skip(f, at + 4);
        if (!at)
            return 0;
        at += 14;
    }
    if (_llseek(f, at, 0) != (LONG)at || !rd_word(f, &n))
        return 0;
    return at + 2 + n - pos;
}

/* A card's text alone (a global block with a NUL; NULL for a blank
   card), its picture skipped: what Find searches. */
BOOL body_text(LPCARD c, HGLOBAL FAR *text, WORD FAR *cb)
{
    HFILE f;
    DWORD at;
    *text = NULL;
    *cb = 0;
    if (c->where == WHERE_BLANK)
        return TRUE;
    f = body_file(c);
    if (f == HFILE_ERROR || !body_len(f, c->fmt, c->pos))
        return FALSE;
    /* body_len leaves the file after the text's length word */
    at = _llseek(f, 0, 1) - 2;
    return _llseek(f, at, 0) == (LONG)at && text_read(f, text, cb);
}

/* set when body_copy failed because a body to convert could not be read */
static BOOL bad_body;

/* Copy a body from one file to another (the same format), or convert it
   when the formats differ. */
BOOL body_copy(HFILE from, int ffmt, DWORD pos, HFILE to, int tfmt, DWORD FAR *newpos)
{
    bad_body = FALSE;
    *newpos = _llseek(to, 0, 1);
    if (ffmt == tfmt) {
        DWORD n = body_len(from, ffmt, pos);
        return n && _llseek(from, pos, 0) == (LONG)pos && f_copy(from, to, n);
    } else {
        HGLOBAL text;
        WORD cb;
        PICTURE pic;
        BOOL ok;
        LPSTR t;
        mem_set(&pic, 0, sizeof pic);
        if (!body_read(from, ffmt, pos, &text, &cb, &pic)) {
            bad_body = !g_nomem;
            return FALSE;
        }
        t = GlobalLock(text);
        ok = body_write(to, tfmt, t, cb, &pic) != (DWORD)-1;
        GlobalUnlock(text);
        GlobalFree(text);
        pic_free(&pic);
        return ok;
    }
}

/* ---- whole files ---- */

/* Read a card file: replace the cards (Open) or add its cards (Merge). */
BOOL crd_open(LPCSTR path, BOOL merge)
{
    OFSTRUCT of;
    HFILE f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_NONE);
    char sig[3];
    WORD n, i;
    DWORD next = 0;
    int fmt;
    BOOL cut = FALSE;
    static BYTE entry[ENTRY_SIZE];

    if (f == HFILE_ERROR) {
        msg_box(IDS_NOTFOUND, path, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (!f_read(f, sig, 3))
        goto bad;
    if (sig[0] == 'M' && sig[1] == 'G' && sig[2] == 'C')
        fmt = FMT_MGC;
    else if (sig[0] == 'R' && sig[1] == 'R' && sig[2] == 'G')
        fmt = FMT_RRG;
    else
        goto bad;
    if (fmt == FMT_RRG && !f_read(f, &next, 4))
        goto bad;
    if (!rd_word(f, &n))
        goto bad;
    if (!merge) {
        cards_reset();
        src_close();
        s_cpy(g_srcpath, of.szPathName, sizeof g_srcpath);
        g_fmt = fmt;
        g_lastobj = next;
    }
    for (i = 0; i < n; i++) {
        WORD at;
        LPCARD c;
        DWORD pos;
        if (!f_read(f, entry, ENTRY_SIZE)) {
            if (!merge)
                goto bad;
            cut = TRUE;                 /* Merge: the cards so far */
            break;
        }
        at = card_insert_at((LPCSTR)entry + 11, merge);
        if (at == 0xFFFF) {
            /* no room for the headers: the file is not taken, as 3.1
               refuses one of more cards than it keeps ("Not enough
               memory to perform this operation.", (Untitled)); w16 kept
               the cards read so far, and a save then lost the rest */
            msg_box(IDS_NOMEM, NULL, MB_OK | MB_ICONEXCLAMATION);
            if (merge) {
                WORD k;
                for (k = g_ncards; k-- > 0; )
                    if (card_hdr(k)->spare)
                        card_remove(k);
                if (g_cur >= g_ncards)
                    g_cur = 0;
            }
            _lclose(f);
            return FALSE;
        }
        c = card_hdr(at);
        pos = *(DWORD FAR *)(entry + 6);
        c->fmt = (BYTE)fmt;
        if (!merge) {
            c->where = WHERE_FILE;
            c->pos = pos;
        } else {
            /* merged bodies go to the scratch file: the merged file is
               not kept */
            c->where = WHERE_FILE;
            c->pos = pos;
            c->spare = 1;               /* marks: from the merged file */
        }
    }
    if (merge) {
        /* Copy the new cards' bodies out of the merged file now. Observed
           on 3.1 (an outside audit, H5): a merged file cut short in its
           last body gave "This card cannot be viewed. Delete the card."
           (string 261) once, and the cards before it merged, that one
           left out; cut short in its index, the same message and no card
           merged (their bodies were gone too). So the first card that
           cannot be read goes, with the merged ones after it, and the
           message is said once. w16 used to keep such cards, blank or
           pointing into the wrong file. */
        WORD k = 0;
        BOOL failed = FALSE;
        while (k < g_ncards) {
            LPCARD c = card_hdr(k);
            if (!c->spare) {
                k++;
            } else if (!failed && merge_body(f, c)) {
                c->spare = 0;
                k++;
            } else {
                failed = TRUE;
                card_remove(k);
            }
        }
        if (g_cur >= g_ncards)
            g_cur = 0;
        if (failed || cut)
            msg_box(IDS_CANTVIEW, NULL, MB_OK | MB_ICONEXCLAMATION);
        if (fmt == FMT_RRG && next > g_lastobj)
            g_lastobj = next;
        _lclose(f);
    } else {
        src = f;
        /* A 3.0 file's pictures get object numbers from P + 1 on, P the
           number of pictures in it, in card order, when saved as 3.1:
           one picture became object 2 (counter 3), two 3 and 4 (counter
           5) (CF8, CF12, convert scenario). UNVERIFIED: why P + 1, and a
           file whose front card has no picture. */
        if (fmt == FMT_MGC) {
            DWORD pics = 0;
            WORD k;
            for (k = 0; k < g_ncards; k++) {
                LPCARD c = card_hdr(k);
                WORD w;
                if (_llseek(f, c->pos, 0) == (LONG)c->pos && rd_word(f, &w) && w)
                    pics++;
            }
            g_lastobj = pics ? pics + 1 : 0;
        }
    }
    return TRUE;
bad:
    _lclose(f);
    msg_box(IDS_BADFORMAT, path, MB_OK | MB_ICONEXCLAMATION);
    return FALSE;
}

/* Has any card a picture? (On 3.1 every picture is an object, also one
   from a 3.0 file: such a file is saved as RRG, CF8.) */
BOOL crd_has_objects(void)
{
    WORD i;
    for (i = 0; i < g_ncards; i++) {
        LPCARD c = card_hdr(i);
        if (c->where != WHERE_BLANK) {
            HFILE f = body_file(c);
            WORD w;
            if (f != HFILE_ERROR && _llseek(f, c->pos, 0) == (LONG)c->pos && rd_word(f, &w) && w)
                return TRUE;
        }
    }
    return FALSE;
}

/* Write all cards to the file f (positioned at 0) in format fmt; the
   bodies' new offsets go to each header's newpos. Returns WC_OK,
   WC_HEAD when the file's first bytes could not be written (no room at
   all), WC_LATER when something failed after them, WC_VIEW when a card
   to convert could not be read (a bad picture). */
#define WC_OK       0
#define WC_HEAD     1
#define WC_LATER    2
#define WC_VIEW     3

#define BLOCK_ENTRIES   10              /* index entries written at once */

static int write_cards(HFILE f, int fmt)
{
    static BYTE block[BLOCK_ENTRIES * ENTRY_SIZE];
    DWORD pos;
    WORD i, k;
    static const BYTE blank[4] = { 0, 0, 0, 0 };

    if (fmt == FMT_MGC) {
        if (!f_write(f, "MGC", 3))
            return WC_HEAD;
    } else if (!f_write(f, "RRG", 3) || !f_write(f, &g_lastobj, 4)) {
        return WC_HEAD;
    }
    if (!wr_word(f, g_ncards))
        return WC_HEAD;
    /* The index comes first, written as zeros now and filled in at the
       end: written, not skipped by a seek past the end of the file,
       which a FAT floppy in DOSBox refuses (w16's saves to B: failed) */
    mem_set(block, 0, sizeof block);
    for (i = 0; i < g_ncards; i += k) {
        k = g_ncards - i < BLOCK_ENTRIES ? g_ncards - i : BLOCK_ENTRIES;
        if (!f_write(f, block, k * ENTRY_SIZE))
            return WC_HEAD;
    }
    pos = (fmt == FMT_MGC ? 5 : 9) + (DWORD)g_ncards * ENTRY_SIZE;
    if (_llseek(f, 0, 1) != (LONG)pos)
        return WC_LATER;
    for (i = 0; i < g_ncards; i++) {
        LPCARD c = card_hdr(i);
        if (c->where == WHERE_BLANK) {
            c->newpos = _llseek(f, 0, 1);
            if (!f_write(f, blank, 4))
                return WC_LATER;
        } else {
            HFILE from = body_file(c);
            if (from == HFILE_ERROR)
                return WC_LATER;
            if (!body_copy(from, c->fmt, c->pos, f, fmt, &c->newpos))
                return bad_body ? WC_VIEW : WC_LATER;
        }
    }
    /* the object counter as it is after the bodies (conversions number
       their objects) */
    if (fmt == FMT_RRG) {
        _llseek(f, 3, 0);
        if (!f_write(f, &g_lastobj, 4))
            return WC_LATER;
    }
    _llseek(f, fmt == FMT_MGC ? 5 : 9, 0);
    for (i = 0; i < g_ncards; i += k) {
        k = g_ncards - i < BLOCK_ENTRIES ? g_ncards - i : BLOCK_ENTRIES;
        mem_set(block, 0, sizeof block);
        for (pos = 0; pos < k; pos++) {
            LPCARD c = card_hdr(i + (WORD)pos);
            BYTE *e = block + (WORD)pos * ENTRY_SIZE;
            *(DWORD *)(e + 6) = c->newpos;
            mem_cpy(e + 11, c->index, INDEX_BYTES);
        }
        if (!f_write(f, block, k * ENTRY_SIZE))
            return WC_LATER;
    }
    return WC_OK;
}

/* ---- saving ----
   Observed on Windows 3.1 (an outside audit, C2; the probes are in
   docs/notes/cardfile-audit-triage.md, in git history): a failed save leaves the file it
   would replace as it was. With TEMP on a full disk an in-place save
   still works: the new file is not made in TEMP. When the new file
   cannot be made, or not even its first bytes written (a full floppy),
   or the old one is read-only: "Cardfile cannot save B:\X.CRD." (string
   54, the full path) in place, and for Save As to another file string 55
   ("... Try using the Save As command ..."). When writing fails later
   (room for some of it), or a card cannot be read (a body cut short):
   "Not enough disk space to save file." (26), then Save As with the
   file's name in the box. So the new file is written beside the old one
   under a scratch name and replaces it only once complete (a DOS
   rename). w16 used to write it to TEMP and copy it over the old one: it
   deleted the old one when the writing failed, and left it cut short
   when the copy did. */

extern void FAR PASCAL DOS3Call(void);     /* KERNEL.102: INT 21h */

/* DOS rename (INT 21h AH=56h): from and to in the same drive */
static BOOL dos_rename(LPCSTR from, LPCSTR to)
{
    WORD fsel = SELECTOROF(from), foff = OFFSETOF(from);
    WORD tsel = SELECTOROF(to), toff = OFFSETOF(to);
    WORD bad = 0;
    _asm {
        push ds
        push es
        push di
        mov dx, foff
        mov di, toff
        mov es, tsel
        mov ds, fsel
        mov ah, 56h
        call DOS3Call
        pop di
        pop es
        pop ds
        jnc done
        mov bad, 1
    done:
    }
    return !bad;
}

/* Is the file read-only (DOS INT 21h AX=4300h, its attributes)? Opening
   it for writing does not tell on every file system: DOSBox's FAT
   floppy allows it. */
static BOOL dos_readonly(LPCSTR path)
{
    WORD psel = SELECTOROF(path), poff = OFFSETOF(path);
    WORD attr = 0;
    _asm {
        push ds
        mov dx, poff
        mov ds, psel
        mov ax, 4300h
        call DOS3Call
        pop ds
        jc done
        mov attr, cx
    done:
    }
    return (attr & 1) != 0;
}

/* Has the drive of path no free cluster at all (DOS INT 21h AH=36h)? 3.1
   says it cannot save before writing anything when a floppy is full,
   and writes (and fails part way) when one cluster is free; DOSBox's
   FAT floppy took w16's writes on a full disk. UNVERIFIED: 3.1's exact
   threshold. */
static BOOL dos_disk_full(LPCSTR path)
{
    BYTE drive = (BYTE)(path[0] | 0x20) - 'a' + 1;
    WORD spc = 0xFFFF, clusters = 1;
    if (path[1] != ':')
        return FALSE;
    _asm {
        mov dl, drive
        mov ah, 36h
        call DOS3Call
        mov spc, ax
        mov clusters, bx
    }
    return spc != 0xFFFF && clusters == 0;
}

/* a scratch name beside full: "~CRDnnnn.TMP" in its directory, unused */
static BOOL temp_beside(const char *full, char *tmp, int size)
{
    static const char hex[] = "0123456789ABCDEF";
    OFSTRUCT of;
    int d = OFFSETOF(base_name(full)) - OFFSETOF(full), k;
    WORD n = (WORD)GetCurrentTime();
    if (d + 13 > size)
        return FALSE;
    for (k = 0; k < 256; k++, n++) {
        mem_cpy(tmp, full, d);
        s_cpy(tmp + d, "~CRD0000.TMP", size - d);
        tmp[d + 4] = hex[(n >> 12) & 15];
        tmp[d + 5] = hex[(n >> 8) & 15];
        tmp[d + 6] = hex[(n >> 4) & 15];
        tmp[d + 7] = hex[n & 15];
        if (OpenFile(tmp, &of, OF_EXIST) == HFILE_ERROR)
            return TRUE;
    }
    return FALSE;
}

/* the bodies are in the file just written: point the headers there */
static void now_in(LPCSTR path, int fmt)
{
    WORD i;
    src_close();
    s_cpy(g_srcpath, path, sizeof g_srcpath);
    for (i = 0; i < g_ncards; i++) {
        LPCARD c = card_hdr(i);
        if (c->where != WHERE_BLANK) {
            c->where = WHERE_FILE;
            c->pos = c->newpos;
            c->fmt = (BYTE)fmt;
        }
    }
    temp_reset();
    g_fmt = fmt;
}

/* Save the cards to path. fmt -1: RRG if a card has an object, else MGC
   (as the original chooses, CF2/CF6); FMT_MGC: the 3.0 format. Returns
   SAVE_OK, SAVE_FAILED (said), or SAVE_RETRY (said; the caller offers
   Save As, as 3.1 does). */
int crd_save(LPCSTR path, int fmt)
{
    OFSTRUCT of;
    char full[144], tmp[144];
    HFILE f;
    BOOL same, exists;
    int r;
    UINT cant;
    DWORD lastobj = g_lastobj;

    if (fmt < 0)
        fmt = crd_has_objects() ? FMT_RRG : FMT_MGC;
    if (OpenFile(path, &of, OF_PARSE) == HFILE_ERROR) {
        msg_box(IDS_BADNAME, path, MB_OK | MB_ICONEXCLAMATION);
        return SAVE_FAILED;
    }
    s_cpy(full, of.szPathName, sizeof full);
    /* is the target the file the bodies are read from? */
    same = g_srcpath[0] && !lstrcmpi(full, g_srcpath);
    cant = same ? IDS_CANTSAVE2 : IDS_CANTSAVE3;
    /* a file there must be one we may replace (read-only: left alone) */
    exists = OpenFile(full, &of, OF_EXIST) != HFILE_ERROR;
    if (exists) {
        f = dos_readonly(full) ? HFILE_ERROR : OpenFile(full, &of, OF_WRITE | OF_SHARE_DENY_NONE);
        if (f == HFILE_ERROR) {
            msg_box(cant, full, MB_OK | MB_ICONEXCLAMATION);
            return SAVE_FAILED;
        }
        _lclose(f);
    }
    if (dos_disk_full(full) || !temp_beside(full, tmp, sizeof tmp) ||
        (f = OpenFile(tmp, &of, OF_CREATE | OF_READWRITE)) == HFILE_ERROR) {
        msg_box(cant, full, MB_OK | MB_ICONEXCLAMATION);
        return SAVE_FAILED;
    }
    r = write_cards(f, fmt);
    _lclose(f);
    if (r == WC_OK) {
        if (same)
            src_close();
        if (exists && OpenFile(full, &of, OF_DELETE) == HFILE_ERROR) {
            r = WC_HEAD;
        } else if (!dos_rename(tmp, full)) {
            /* (the old file is gone: the cards stay in the new one) */
            now_in(tmp, fmt);
            msg_box(cant, full, MB_OK | MB_ICONEXCLAMATION);
            return SAVE_FAILED;
        }
    }
    if (r != WC_OK) {
        OpenFile(tmp, &of, OF_DELETE);
        g_lastobj = lastobj;            /* conversions numbered nothing */
        if (r == WC_HEAD) {
            msg_box(cant, full, MB_OK | MB_ICONEXCLAMATION);
            return SAVE_FAILED;
        }
        if (r == WC_VIEW) {
            /* 3.1 saving a file with a bad 3.0 picture (as 3.1, the
               picture converted): "This card cannot be viewed. Delete
               the card." and no file */
            msg_box(IDS_CANTVIEW, NULL, MB_OK | MB_ICONEXCLAMATION);
            return SAVE_FAILED;
        }
        msg_box(IDS_DISKFULL, NULL, MB_OK | MB_ICONEXCLAMATION);
        return SAVE_RETRY;
    }
    now_in(full, fmt);
    return SAVE_OK;
}

/* a merged card's body: from the merged file into the scratch file */
BOOL merge_body(HFILE f, LPCARD c)
{
    HFILE t = temp_file();
    DWORD at;
    if (t == HFILE_ERROR)
        return FALSE;
    _llseek(t, 0, 2);
    if (!body_copy(f, c->fmt, c->pos, t, c->fmt, &at))
        return FALSE;
    c->where = WHERE_TEMP;
    c->pos = at;
    temp_grew();
    return TRUE;
}
