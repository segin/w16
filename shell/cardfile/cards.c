/*
 * cards.c - w16 Cardfile: the cards in memory.
 *
 * Every card has a 64-byte header (CARDHDR): its index line and where its
 * body is. Headers live in 64K blocks of 1024, so the number of cards is
 * bounded only by the file format's card count (a WORD: 65535) and by
 * memory. The 40 bytes of an index field are kept whole, including what
 * follows the line's NUL: the original writes that back unchanged (CF4,
 * CF5), and so do we.
 *
 * Bodies stay in files: the open .CRD file, or the scratch file (made by
 * GetTempFileName, as the original's messages about a "temporary file"
 * suggest) where a card's body goes when it was changed. Only the front
 * card's body is in memory: its text in the edit control, its picture in
 * g_pic.
 */
#include "cardfile.h"

#define PER_SEG     1024                /* 64K / sizeof(CARDHDR) (64) */

WORD g_ncards;
WORD g_cur;

/* one pointer per block of PER_SEG headers, in a fixed local block that
   grows with the cards (at most 64 blocks: the format's 65535 cards) */
static LPCARD *segs;
static WORD nsegs;

static char temp_path[144];             /* the scratch file */
static HFILE temp = HFILE_ERROR;
static DWORD temp_end;

LPCARD card_hdr(WORD i)
{
    return segs[i / PER_SEG] + i % PER_SEG;
}

/* room for n cards. The block of pointers is fixed (its handle is its
   address), so nothing stays locked; a failure leaves what was there
   (an outside audit, H2: the lock count grew with every card added, and
   a failed GlobalAlloc after the pointers' block had grown left it
   unlocked but in use). */
static BOOL reserve(DWORD n)
{
    while ((DWORD)nsegs * PER_SEG < n) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)PER_SEG * sizeof(CARDHDR));
        HLOCAL nh;
        if (!h)
            return FALSE;
        nh = segs ? LocalReAlloc((HLOCAL)segs, (nsegs + 1) * sizeof(LPCARD), LMEM_MOVEABLE)
                  : LocalAlloc(LMEM_FIXED, sizeof(LPCARD));
        if (!nh) {
            GlobalFree(h);
            return FALSE;
        }
        segs = (LPCARD *)nh;
        segs[nsegs++] = (LPCARD)GlobalLock(h);
    }
    return TRUE;
}

BOOL cards_init(void)
{
    return reserve(1);
}

/* no cards, no files (New starts from here) */
void cards_reset(void)
{
    g_ncards = 0;
    g_cur = 0;
    temp_close();
}

/* The order of the index: Windows' language order, ignoring case (CF2:
   apple, Mango, Zebra); lstrcmpi gives that. */
int index_cmp(LPCSTR a, LPCSTR b)
{
    return lstrcmpi(a, b);
}

static void move_hdr(WORD to, WORD from)
{
    mem_cpy(card_hdr(to), card_hdr(from), sizeof(CARDHDR));
}

/* Where a card with this index goes: after the cards that sort before
   it and, unless before_equal, after those equal to it; card skip (one
   being moved, 0xFFFF for none) left out of the search. Returns the
   place among the others, which is the card's place once it is moved
   there. A merged card goes before an equal one (3.1 put a merged "Card
   00001" before the file's own; an outside audit, H5); UNVERIFIED for
   Add. (H1: the search used to step over skip by dropping the half below
   it, so a card given an index that sorts earlier could stay where it
   was.) */
static WORD sorted_pos(LPCSTR index, WORD skip, BOOL before_equal)
{
    WORD lo = 0, hi = g_ncards;
    if (skip < g_ncards)
        hi--;
    while (lo < hi) {
        WORD mid = lo + (hi - lo) / 2;
        WORD real = skip < g_ncards && mid >= skip ? mid + 1 : mid;
        int d = index_cmp(card_hdr(real)->index, index);
        if (d < 0 || (d == 0 && !before_equal))
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* A new card with this 40-byte index field (copied whole); its body is
   blank. Returns its position, or 0xFFFF when there is no room. */
WORD card_insert(LPCSTR index)
{
    return card_insert_at(index, FALSE);
}

WORD card_insert_at(LPCSTR index, BOOL before_equal)
{
    WORD at, i;
    LPCARD c;
    if (g_ncards == 0xFFFF || !reserve((DWORD)g_ncards + 1))
        return 0xFFFF;
    at = sorted_pos(index, 0xFFFF, before_equal);
    for (i = g_ncards; i > at; i--)
        move_hdr(i, i - 1);
    g_ncards++;
    c = card_hdr(at);
    mem_set(c, 0, sizeof(CARDHDR));
    mem_cpy(c->index, index, INDEX_BYTES);
    c->index[INDEX_BYTES] = 0;
    c->where = WHERE_BLANK;
    return at;
}

void card_remove(WORD i)
{
    for (; i + 1 < g_ncards; i++)
        move_hdr(i, i + 1);
    g_ncards--;
}

/* Card i's index changed: move it to its place; returns the new one. */
WORD card_resort(WORD i)
{
    CARDHDR save;
    WORD to, k;
    mem_cpy(&save, card_hdr(i), sizeof save);
    to = sorted_pos(save.index, i, FALSE);
    if (to > i)
        for (k = i; k < to; k++)
            move_hdr(k, k + 1);
    else
        for (k = i; k > to; k--)
            move_hdr(k, k - 1);
    mem_cpy(card_hdr(to), &save, sizeof save);
    return to;
}

/* ---- the scratch file ---- */

static BOOL temp_open(void)
{
    if (temp != HFILE_ERROR)
        return TRUE;
    {
        OFSTRUCT of;
        GetTempFileName(0, "CRD", 0, temp_path);
        temp = OpenFile(temp_path, &of, OF_CREATE | OF_READWRITE);
    }
    temp_end = 0;
    return temp != HFILE_ERROR;
}

HFILE temp_file(void)
{
    return temp_open() ? temp : HFILE_ERROR;
}

void temp_grew(void)
{
    temp_end = _llseek(temp, 0, 2);
}

void temp_close(void)
{
    if (temp != HFILE_ERROR) {
        OFSTRUCT of;
        _lclose(temp);
        OpenFile(temp_path, &of, OF_DELETE);
        temp = HFILE_ERROR;
    }
}

BOOL temp_reset(void)
{
    temp_close();
    return TRUE;
}

/* the file a card's body is in (positioned nowhere in particular) */
HFILE body_file(LPCARD c)
{
    if (c->where == WHERE_TEMP)
        return temp;
    if (c->where == WHERE_FILE)
        return g_srcfile_handle();
    return HFILE_ERROR;
}

/* ---- the front card's body ---- */

void pic_free(PICTURE *p)
{
    if (p->kind == PIC_BITMAP && p->bmp)
        DeleteObject(p->bmp);
    if (p->kind == PIC_OBJECT)
        ole_free(p);
    mem_set(p, 0, sizeof *p);
}

/* Card i becomes the front card: its text into the edit control, its
   picture into g_pic. */
BOOL body_load(WORD i)
{
    LPCARD c = card_hdr(i);
    HGLOBAL text = NULL;
    WORD cb = 0;
    BOOL ok = TRUE;

    pic_free(&g_pic);
    if (c->where != WHERE_BLANK) {
        HFILE f = body_file(c);
        ok = f != HFILE_ERROR && body_read(f, c->fmt, c->pos, &text, &cb, &g_pic);
        /* a body that cannot be read: "This card cannot be viewed.
           Delete the card." and the card empty, as 3.1 (a bad 3.0
           picture; an outside audit, C3); "Not enough memory to read
           card." only when memory ran out */
        if (!ok)
            msg_box(f != HFILE_ERROR && g_nomem ? IDS_NOMEMREAD : IDS_CANTVIEW, NULL,
                    MB_OK | MB_ICONEXCLAMATION);
    }
    if (text) {
        LPSTR p = GlobalLock(text);
        SetWindowText(g_edit, p);
        GlobalUnlock(text);
        GlobalFree(text);
    } else {
        SetWindowText(g_edit, "");
    }
    SendMessage(g_edit, EM_SETMODIFY, FALSE, 0);
    g_carddirty = FALSE;
    return ok;
}

/* The front card changed (its text or picture): write its body to the
   scratch file and point the header there. */
BOOL body_store(void)
{
    LPCARD c;
    HLOCAL h;
    WORD cb;
    LPSTR text;
    DWORD pos;
    int fmt;

    if (!g_ncards)
        return TRUE;
    if (SendMessage(g_edit, EM_GETMODIFY, 0, 0))
        g_carddirty = TRUE;
    if (!g_carddirty)
        return TRUE;
    c = card_hdr(g_cur);
    cb = GetWindowTextLength(g_edit);
    if (cb == 0 && g_pic.kind == PIC_NONE) {
        c->where = WHERE_BLANK;
        c->fmt = (BYTE)g_fmt;
        g_carddirty = FALSE;
        SendMessage(g_edit, EM_SETMODIFY, FALSE, 0);
        g_dirty = TRUE;
        return TRUE;
    }
    h = LocalAlloc(LMEM_MOVEABLE, cb + 1);
    if (!h) {
        msg_box(IDS_NOMEMCARD, NULL, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    text = (LPSTR)LocalLock(h);
    GetWindowText(g_edit, text, cb + 1);
    if (!temp_open()) {
        LocalUnlock(h);
        LocalFree(h);
        msg_box(IDS_NOTEMP, NULL, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    _llseek(temp, temp_end, 0);
    fmt = g_pic.kind == PIC_BITMAP ? FMT_MGC : FMT_RRG;
    pos = body_write(temp, fmt, text, cb, &g_pic);
    LocalUnlock(h);
    LocalFree(h);
    if (pos == (DWORD)-1) {
        msg_box(IDS_DISKFULL, NULL, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    c->where = WHERE_TEMP;
    c->fmt = (BYTE)fmt;
    c->pos = temp_end;
    temp_end = _llseek(temp, 0, 1);
    g_carddirty = FALSE;
    SendMessage(g_edit, EM_SETMODIFY, FALSE, 0);
    g_dirty = TRUE;
    return TRUE;
}
