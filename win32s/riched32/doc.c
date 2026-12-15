/**
 * @file doc.c
 * @brief w16's RICHED32: the document (re.h): its characters and their
 *        formats, replacing a range, formats set and read back, undo,
 *        word breaks.
 *
 * As 3.1's Win32s's (W32RE): EM_GETCHARFORMAT over a selection gives the
 * mask of what is the same throughout (all of CFM_BOLD, ITALIC,
 * UNDERLINE, STRIKEOUT, PROTECTED, OFFSET, CHARSET, COLOR, SIZE, FACE:
 * F800001Fh; a colour that varies clears CFM_COLOR); at an insertion point
 * the format is the character's before it (the one after at a
 * paragraph's start). Undo is one level and undoes itself (after EM_UNDO,
 * EM_CANUNDO is still TRUE: the next EM_UNDO redoes); typing goes on in
 * one record. A paragraph's format is the one at its CR.
 */
#include "re.h"

void *memset(void *d, int c, size_t n)
{
    BYTE *p = d;
    while (n--)
        *p++ = (BYTE)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    BYTE *p = d;
    const BYTE *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

/**
 * @brief Memory from the process heap, zeroed.
 */
void *re_alloc(DWORD n)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

void *re_realloc(void *p, DWORD n)
{
    if (!p)
        return re_alloc(n);
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n ? n : 1);
}

void re_free(void *p)
{
    if (p)
        HeapFree(GetProcessHeap(), 0, p);
}

/**
 * @brief Moves memory that may overlap.
 */
static void move(void *d, const void *s, DWORD n)
{
    BYTE *p = d;
    const BYTE *q = s;
    if (p < q)
        while (n--)
            *p++ = *q++;
    else {
        p += n;
        q += n;
        while (n--)
            *--p = *--q;
    }
}

/* ---- the formats ---- */

static BOOL cf_same(const CHARFORMATA *a, const CHARFORMATA *b)
{
    return a->dwEffects == b->dwEffects && a->yHeight == b->yHeight && a->yOffset == b->yOffset &&
           a->crTextColor == b->crTextColor && a->bCharSet == b->bCharSet &&
           a->bPitchAndFamily == b->bPitchAndFamily && !lstrcmpA(a->szFaceName, b->szFaceName);
}

/**
 * @brief The index of a character format in the table (added if new).
 * @return the index
 */
WORD cf_add(RE *e, const CHARFORMATA *f)
{
    int i;
    for (i = 0; i < e->ncfs; i++)
        if (cf_same(&e->cfs[i], f))
            return (WORD)i;
    if (e->ncfs == e->capcfs) {
        int n = e->capcfs ? e->capcfs * 2 : 16;
        CHARFORMATA *t = re_realloc(e->cfs, n * sizeof *t);
        if (!t)
            return 0;
        e->cfs = t;
        e->capcfs = n;
    }
    e->cfs[e->ncfs] = *f;
    e->cfs[e->ncfs].cbSize = sizeof *f;
    e->cfs[e->ncfs].dwMask = RE_CFM_ALL;
    return (WORD)e->ncfs++;
}

static BOOL pf_same(const PARAFORMAT *a, const PARAFORMAT *b)
{
    int i;
    if (a->wNumbering != b->wNumbering || a->dxStartIndent != b->dxStartIndent ||
        a->dxRightIndent != b->dxRightIndent || a->dxOffset != b->dxOffset || a->wAlignment != b->wAlignment ||
        a->cTabCount != b->cTabCount)
        return FALSE;
    for (i = 0; i < a->cTabCount; i++)
        if (a->rgxTabs[i] != b->rgxTabs[i])
            return FALSE;
    return TRUE;
}

/**
 * @brief The index of a paragraph format in the table (added if new).
 */
WORD pf_add(RE *e, const PARAFORMAT *f)
{
    int i;
    for (i = 0; i < e->npfs; i++)
        if (pf_same(&e->pfs[i], f))
            return (WORD)i;
    if (e->npfs == e->cappfs) {
        int n = e->cappfs ? e->cappfs * 2 : 8;
        PARAFORMAT *t = re_realloc(e->pfs, n * sizeof *t);
        if (!t)
            return 0;
        e->pfs = t;
        e->cappfs = n;
    }
    e->pfs[e->npfs] = *f;
    e->pfs[e->npfs].cbSize = sizeof *f;
    e->pfs[e->npfs].dwMask = RE_PFM_ALL;
    return (WORD)e->npfs++;
}

/**
 * @brief The default character format from a font: its face, its size in
 *        twips of its em (the height less the internal leading), bold at
 *        weight 700, its pitch and family, automatic colour (W32RE: the
 *        System font gives "System", 195, bold, 22h).
 * @param e the control
 * @param f the font (0: the System font)
 */
void cf_default_from_font(RE *e, HFONT f)
{
    CHARFORMATA c;
    LOGFONTA lf;
    TEXTMETRICA tm;
    HDC dc = GetDC(NULL);
    HFONT old;
    if (!f)
        f = GetStockObject(SYSTEM_FONT);
    ZeroMemory(&lf, sizeof lf);
    GetObjectA(f, sizeof lf, &lf);
    old = SelectObject(dc, f);
    GetTextMetricsA(dc, &tm);
    if (!lf.lfFaceName[0])
        GetTextFaceA(dc, sizeof lf.lfFaceName, lf.lfFaceName);
    SelectObject(dc, old);
    ZeroMemory(&c, sizeof c);
    c.cbSize = sizeof c;
    c.dwMask = RE_CFM_ALL;
    c.dwEffects = CFE_AUTOCOLOR | (tm.tmWeight >= FW_BOLD ? CFE_BOLD : 0) | (tm.tmItalic ? CFE_ITALIC : 0) |
                  (tm.tmUnderlined ? CFE_UNDERLINE : 0) | (tm.tmStruckOut ? CFE_STRIKEOUT : 0);
    c.yHeight = MulDiv(tm.tmHeight - tm.tmInternalLeading, 1440, GetDeviceCaps(dc, LOGPIXELSY));
    c.bCharSet = tm.tmCharSet;
    c.bPitchAndFamily = lf.lfPitchAndFamily;
    lstrcpynA(c.szFaceName, lf.lfFaceName, sizeof c.szFaceName);
    ReleaseDC(NULL, dc);
    e->defcf = cf_add(e, &c);
}

/* ---- the text ---- */

/**
 * @brief Room for n more characters.
 */
static BOOL grow(RE *e, LONG n)
{
    LONG cap;
    char *t;
    WORD *c, *p;
    if (e->len + n <= e->cap)
        return TRUE;
    cap = (e->len + n) * 3 / 2 + 64;
    t = re_realloc(e->txt, cap + 1);
    c = re_realloc(e->cf, cap * sizeof(WORD));
    p = re_realloc(e->pf, cap * sizeof(WORD));
    if (t)
        e->txt = t;
    if (c)
        e->cf = c;
    if (p)
        e->pf = p;
    if (!t || !c || !p)
        return FALSE;
    e->cap = cap;
    return TRUE;
}

/**
 * @brief An empty document: its final paragraph mark in the default
 *        formats; the paragraph format: left, no indents, one tab stop at
 *        720 (W32RE: 3.1's default).
 */
BOOL doc_init(RE *e)
{
    PARAFORMAT p;
    WORD pi;
    ZeroMemory(&p, sizeof p);
    p.cbSize = sizeof p;
    p.wAlignment = PFA_LEFT;
    p.cTabCount = 1;
    p.rgxTabs[0] = 720;
    pi = pf_add(e, &p);
    cf_default_from_font(e, 0);
    e->len = 0;
    if (!grow(e, 2))
        return FALSE;
    e->txt[0] = '\r';
    e->txt[1] = '\n';
    e->cf[0] = e->cf[1] = e->defcf;
    e->pf[0] = e->pf[1] = pi;
    e->len = 2;
    e->txt[2] = 0;
    e->inscf = 0xFFFF;
    return TRUE;
}

void doc_done(RE *e)
{
    re_objs_free(e);
    doc_undo_clear(e);
    re_free(e->txt);
    re_free(e->cf);
    re_free(e->pf);
    re_free(e->cfs);
    re_free(e->pfs);
}

/**
 * @brief A position taken into the document, and back to the CR when it
 *        falls between CR and LF.
 */
LONG doc_snap(RE *e, LONG cp)
{
    if (cp < 0)
        cp = 0;
    if (cp > e->len)
        cp = e->len;
    if (cp > 0 && cp < e->len && e->txt[cp - 1] == '\r' && e->txt[cp] == '\n')
        cp--;
    return cp;
}

/**
 * @brief The text's length: the document less its final paragraph mark.
 */
LONG doc_textlen(RE *e)
{
    return e->len - 2;
}

/**
 * @brief The start of the paragraph holding cp.
 */
LONG doc_parstart(RE *e, LONG cp)
{
    while (cp > 0 && e->txt[cp - 1] != '\n')
        cp--;
    return cp;
}

/**
 * @brief The CR ending the paragraph holding cp.
 */
LONG doc_parend(RE *e, LONG cp)
{
    while (cp < e->len && e->txt[cp] != '\r')
        cp++;
    return cp < e->len ? cp : e->len - 2;
}

/**
 * @brief The format new text at the selection takes: the one set for the
 *        insertion point, else the character's before it (the one after at
 *        a paragraph's start).
 */
WORD doc_inscf(RE *e)
{
    LONG a = e->selmin;
    if (e->inscf != 0xFFFF)
        return e->inscf;
    if (a > 0 && e->txt[a - 1] != '\n')
        return e->cf[a - 1];
    return e->cf[a < e->len ? a : e->len - 1];
}

/* ---- undo ---- */

void doc_undo_clear(RE *e)
{
    re_free(e->undo.txt);
    re_free(e->undo.cf);
    re_free(e->undo.pf);
    ZeroMemory(&e->undo, sizeof e->undo);
}

/**
 * @brief Keeps what a replacement of a..b by n characters takes out.
 */
static void undo_keep(RE *e, LONG a, LONG b, LONG n, BOOL typing)
{
    UNDO *u = &e->undo;
    if (typing && u->can && u->typing && u->cp + u->ins == a && b == a) {
        u->ins += n;                    /* (typing on: the same record) */
        return;
    }
    doc_undo_clear(e);
    u->can = TRUE;
    u->typing = typing;
    u->cp = a;
    u->ins = n;
    u->n = b - a;
    u->txt = re_alloc(u->n + 1);
    u->cf = re_alloc(u->n * sizeof(WORD) + 2);
    u->pf = re_alloc(u->n * sizeof(WORD) + 2);
    if (!u->txt || !u->cf || !u->pf) {
        doc_undo_clear(e);
        return;
    }
    memcpy(u->txt, e->txt + a, u->n);
    memcpy(u->cf, e->cf + a, u->n * sizeof(WORD));
    memcpy(u->pf, e->pf + a, u->n * sizeof(WORD));
}

/**
 * @brief Replaces a..b by n characters (CR LF pairs paragraph marks; a lone
 *        CR or LF made one), in format cf or each in cfs[] (and pfs[] for
 *        their paragraph formats, else the paragraph's), keeping an undo
 *        record if undoable.
 * @return FALSE when there was no room (or the limit was reached)
 */
BOOL doc_replace(RE *e, LONG a, LONG b, const char *s, LONG n, const WORD *cfs, const WORD *pfs, WORD cf,
                 BOOL undoable, BOOL typing)
{
    LONG i, k, m;
    WORD parpf;
    char *t;
    WORD *tc, *tp;
    e->edited = undoable;
    if (a > b) {
        LONG x = a;
        a = b;
        b = x;
    }
    a = doc_snap(e, a);
    b = doc_snap(e, b);
    if (b > e->len - 2)
        b = e->len - 2;                 /* (the final mark stays) */
    if (a > b)
        a = b;
    /* the text normalised: CR LF for every line break */
    t = re_alloc(n * 2 + 1);
    tc = re_alloc(n * 2 * sizeof(WORD) + 2);
    tp = re_alloc(n * 2 * sizeof(WORD) + 2);
    if (!t || !tc || !tp) {
        re_free(t);
        re_free(tc);
        re_free(tp);
        return FALSE;
    }
    parpf = e->pf[doc_parend(e, a)];
    for (i = 0, m = 0; i < n; i++) {
        WORD c1 = cfs ? cfs[i] : cf, p1 = pfs ? pfs[i] : parpf;
        if (s[i] == '\r' || s[i] == '\n') {
            if (s[i] == '\r' && i + 1 < n && s[i + 1] == '\n')
                i++;
            t[m] = '\r';
            tc[m] = c1;
            tp[m++] = p1;
            t[m] = '\n';
            tc[m] = c1;
            tp[m++] = p1;
        } else {
            t[m] = s[i];
            tc[m] = c1;
            tp[m++] = p1;
        }
    }
    if (e->limit && doc_textlen(e) - (b - a) + m > e->limit) {
        m = e->limit - (doc_textlen(e) - (b - a));
        if (m < 0)
            m = 0;
        if (m && t[m - 1] == '\r')
            m--;
    }
    if (undoable)
        undo_keep(e, a, b, m, typing);
    /* (the objects in a..b gone, those after moved) */
    re_objs_edit(e, a, b, m);
    if (!grow(e, m - (b - a))) {
        re_free(t);
        re_free(tc);
        re_free(tp);
        return FALSE;
    }
    move(e->txt + a + m, e->txt + b, e->len - b);
    move(e->cf + a + m, e->cf + b, (e->len - b) * sizeof(WORD));
    move(e->pf + a + m, e->pf + b, (e->len - b) * sizeof(WORD));
    memcpy(e->txt + a, t, m);
    memcpy(e->cf + a, tc, m * sizeof(WORD));
    memcpy(e->pf + a, tp, m * sizeof(WORD));
    e->len += m - (b - a);
    e->txt[e->len] = 0;
    /* the paragraphs touched: each character's paragraph format its CR's */
    k = doc_parend(e, a + m);
    i = doc_parstart(e, a);
    while (i <= k) {
        LONG end = doc_parend(e, i), j;
        WORD pp = e->pf[end];
        for (j = i; j <= end + 1 && j < e->len; j++)
            e->pf[j] = pp;
        i = end + 2;
    }
    re_free(t);
    re_free(tc);
    re_free(tp);
    e->dirty = TRUE;
    e->modified = TRUE;
    return TRUE;
}

/**
 * @brief Undoes the last change (and makes the undo its own undo).
 */
BOOL doc_undo(RE *e)
{
    UNDO u = e->undo;
    if (!u.can)
        return FALSE;
    ZeroMemory(&e->undo, sizeof e->undo);
    if (!doc_replace(e, u.cp, u.cp + u.ins, u.txt, u.n, u.cf, u.pf, 0, TRUE, FALSE)) {
        e->undo = u;
        return FALSE;
    }
    re_free(u.txt);
    re_free(u.cf);
    re_free(u.pf);
    /* the text put back selected (W32RE on 3.1: an undone Backspace
       selects its character) */
    e->selmin = e->anchor = u.cp;
    e->selmax = u.cp + u.n;
    return TRUE;
}

/* ---- formats over ranges ---- */

/**
 * @brief Applies what a CHARFORMAT's mask names to a..b.
 */
void doc_set_cf(RE *e, LONG a, LONG b, const CHARFORMATA *f)
{
    LONG i;
    WORD last = 0xFFFF, made = 0;
    for (i = a; i < b && i < e->len; i++) {
        CHARFORMATA c;
        WORD k = e->cf[i];
        if (k == last) {
            e->cf[i] = made;
            continue;
        }
        c = e->cfs[k];
        if (f->dwMask & CFM_BOLD)
            c.dwEffects = (c.dwEffects & ~CFE_BOLD) | (f->dwEffects & CFE_BOLD);
        if (f->dwMask & CFM_ITALIC)
            c.dwEffects = (c.dwEffects & ~CFE_ITALIC) | (f->dwEffects & CFE_ITALIC);
        if (f->dwMask & CFM_UNDERLINE)
            c.dwEffects = (c.dwEffects & ~CFE_UNDERLINE) | (f->dwEffects & CFE_UNDERLINE);
        if (f->dwMask & CFM_STRIKEOUT)
            c.dwEffects = (c.dwEffects & ~CFE_STRIKEOUT) | (f->dwEffects & CFE_STRIKEOUT);
        if (f->dwMask & CFM_PROTECTED)
            c.dwEffects = (c.dwEffects & ~CFE_PROTECTED) | (f->dwEffects & CFE_PROTECTED);
        if (f->dwMask & CFM_COLOR) {
            c.dwEffects = (c.dwEffects & ~CFE_AUTOCOLOR) | (f->dwEffects & CFE_AUTOCOLOR);
            c.crTextColor = f->crTextColor;
        }
        if (f->dwMask & CFM_SIZE)
            c.yHeight = f->yHeight;
        if (f->dwMask & CFM_OFFSET)
            c.yOffset = f->yOffset;
        if (f->dwMask & CFM_CHARSET)
            c.bCharSet = f->bCharSet;
        if (f->dwMask & CFM_FACE) {
            lstrcpynA(c.szFaceName, f->szFaceName, sizeof c.szFaceName);
            c.bPitchAndFamily = f->bPitchAndFamily;
        }
        last = k;
        made = cf_add(e, &c);
        e->cf[i] = made;
    }
    e->dirty = TRUE;
}

/**
 * @brief Applies what a PARAFORMAT's mask names to the paragraphs of a..b.
 */
void doc_set_pf(RE *e, LONG a, LONG b, const PARAFORMAT *f)
{
    LONG i = doc_parstart(e, a), end;
    do {
        PARAFORMAT p;
        WORD k;
        LONG j;
        end = doc_parend(e, i);
        p = e->pfs[e->pf[end]];
        if (f->dwMask & PFM_STARTINDENT)
            p.dxStartIndent = f->dxStartIndent;
        if (f->dwMask & PFM_RIGHTINDENT)
            p.dxRightIndent = f->dxRightIndent;
        if (f->dwMask & PFM_OFFSET)
            p.dxOffset = f->dxOffset;
        if (f->dwMask & PFM_ALIGNMENT)
            p.wAlignment = f->wAlignment;
        if (f->dwMask & PFM_NUMBERING)
            p.wNumbering = f->wNumbering;
        if (f->dwMask & PFM_TABSTOPS) {
            p.cTabCount = f->cTabCount > MAX_TAB_STOPS ? MAX_TAB_STOPS : f->cTabCount;
            for (j = 0; j < p.cTabCount; j++)
                p.rgxTabs[j] = f->rgxTabs[j];
        }
        k = pf_add(e, &p);
        for (j = i; j <= end + 1 && j < e->len; j++)
            e->pf[j] = k;
        i = end + 2;
    } while (i < e->len && i <= b);
    e->dirty = TRUE;
}

/**
 * @brief The character format of a..b (an insertion point: the one new
 *        text takes), the mask what is the same throughout.
 * @return the mask
 */
DWORD doc_get_cf(RE *e, LONG a, LONG b, CHARFORMATA *out)
{
    DWORD mask = RE_CFM_ALL;
    CHARFORMATA f;
    LONG i;
    if (a >= b) {
        f = e->cfs[doc_inscf(e)];
        f.dwMask = mask;
        f.cbSize = sizeof f;
        *out = f;
        return mask;
    }
    if (b > e->len)
        b = e->len;
    f = e->cfs[e->cf[a]];
    for (i = a + 1; i < b; i++) {
        const CHARFORMATA *c = &e->cfs[e->cf[i]];
        if ((c->dwEffects ^ f.dwEffects) & CFE_BOLD) mask &= ~CFM_BOLD;
        if ((c->dwEffects ^ f.dwEffects) & CFE_ITALIC) mask &= ~CFM_ITALIC;
        if ((c->dwEffects ^ f.dwEffects) & CFE_UNDERLINE) mask &= ~CFM_UNDERLINE;
        if ((c->dwEffects ^ f.dwEffects) & CFE_STRIKEOUT) mask &= ~CFM_STRIKEOUT;
        if ((c->dwEffects ^ f.dwEffects) & CFE_PROTECTED) mask &= ~CFM_PROTECTED;
        if (((c->dwEffects ^ f.dwEffects) & CFE_AUTOCOLOR) || c->crTextColor != f.crTextColor)
            mask &= ~CFM_COLOR;
        if (c->yHeight != f.yHeight) mask &= ~CFM_SIZE;
        if (c->yOffset != f.yOffset) mask &= ~CFM_OFFSET;
        if (c->bCharSet != f.bCharSet) mask &= ~CFM_CHARSET;
        if (lstrcmpA(c->szFaceName, f.szFaceName) || c->bPitchAndFamily != f.bPitchAndFamily)
            mask &= ~CFM_FACE;
    }
    f.dwMask = mask;
    f.cbSize = sizeof f;
    *out = f;
    return mask;
}

/**
 * @brief The paragraph format of a..b's paragraphs, the mask what is the
 *        same throughout.
 * @return the mask
 */
DWORD doc_get_pf(RE *e, LONG a, LONG b, PARAFORMAT *out)
{
    DWORD mask = RE_PFM_ALL;
    PARAFORMAT f, p;
    LONG i = doc_parend(e, a), j;
    f = e->pfs[e->pf[i]];
    for (i = i + 2; i < e->len && i <= b; i = doc_parend(e, i) + 2) {
        p = e->pfs[e->pf[doc_parend(e, i)]];
        if (p.dxStartIndent != f.dxStartIndent) mask &= ~PFM_STARTINDENT;
        if (p.dxRightIndent != f.dxRightIndent) mask &= ~PFM_RIGHTINDENT;
        if (p.dxOffset != f.dxOffset) mask &= ~PFM_OFFSET;
        if (p.wAlignment != f.wAlignment) mask &= ~PFM_ALIGNMENT;
        if (p.wNumbering != f.wNumbering) mask &= ~PFM_NUMBERING;
        if (p.cTabCount != f.cTabCount)
            mask &= ~PFM_TABSTOPS;
        else
            for (j = 0; j < p.cTabCount; j++)
                if (p.rgxTabs[j] != f.rgxTabs[j])
                    mask &= ~PFM_TABSTOPS;
    }
    f.dwMask = mask;
    f.cbSize = sizeof f;
    *out = f;
    return mask;
}

/* ---- word breaks ---- */

/**
 * @brief A character's class: 0 white space, 1 a paragraph mark, 2 a
 *        delimiter, 3 a word's.
 */
static int klass(char c)
{
    if (c == ' ' || c == '\t')
        return 0;
    if (c == '\r' || c == '\n')
        return 1;
    if (c == ',' || c == '.' || c == ';' || c == ':' || c == '!' || c == '?' || c == '(' || c == ')' ||
        c == '"' || c == '-')
        return 2;
    return 3;
}

/**
 * @brief EM_FINDWORDBREAK (W32RE on 3.1: from 3 in "Hello world" right
 *        to 6, from 8 left to 6; a space a delimiter).
 */
LONG doc_wordbreak(RE *e, int code, LONG cp)
{
    LONG n = e->len;
    if (cp < 0)
        cp = 0;
    if (cp > n)
        cp = n;
    if (e->wbproc && code != WB_CLASSIFY)
        return e->wbproc(e->txt, (int)cp, (int)n, code);
    switch (code) {
    case WB_ISDELIMITER:
        return cp < n && klass(e->txt[cp]) == 0;
    case WB_CLASSIFY:
        return cp < n ? (klass(e->txt[cp]) == 0 ? WBF_ISWHITE | WBF_BREAKAFTER : 0) : 0;
    case WB_MOVEWORDRIGHT:
    case WB_RIGHT:
    case WB_RIGHTBREAK:
        if (cp < n && e->txt[cp] == '\r')
            return cp + 2 <= n ? cp + 2 : n;
        if (cp < n) {
            int k = klass(e->txt[cp]);
            while (cp < n && klass(e->txt[cp]) == k && k != 1)
                cp++;
        }
        while (cp < n && klass(e->txt[cp]) == 0)
            cp++;
        return cp;
    case WB_MOVEWORDLEFT:
    case WB_LEFT:
    case WB_LEFTBREAK:
    default:
        if (cp >= 2 && e->txt[cp - 1] == '\n')
            return cp - 2;
        while (cp > 0 && klass(e->txt[cp - 1]) == 0)
            cp--;
        if (cp > 0) {
            int k = klass(e->txt[cp - 1]);
            if (k == 1)
                return cp;
            while (cp > 0 && klass(e->txt[cp - 1]) == k)
                cp--;
        }
        return cp;
    }
}
