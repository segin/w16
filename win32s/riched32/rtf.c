/**
 * @file rtf.c
 * @brief w16's RICHED32: EM_STREAMIN and EM_STREAMOUT, RTF and text, and
 *        the RTF the clipboard gets.
 *
 * The RTF written is 3.1's Win32s's (W32RE): "{\rtf1\ansi\deff0\deftab720",
 * a font table of MS Sans Serif (\fnil) and Symbol (\fnil\fcharset2) then
 * the document's fonts in the order they are first used (\fswiss etc. by
 * the family, \fprqN by the pitch), CR LF, a colour table of black then
 * the document's colours in order, CR LF, "\deflang1033"; each paragraph
 * "\pard" and its indents, alignment and tab stops when its format is not
 * the one before's (\li \ri \fi \qc \qr \txN, the tab stops left out when
 * they are the default 720 alone); each run "\plain\fN\fsM" then \cfN for
 * a colour that is not automatic, \b \i \ul \strike, and a space; a tab
 * "\tab ", a character above 127 "\'xx", a paragraph mark "CR LF\par ";
 * "}", CR LF and a NUL, the NUL counted. EM_STREAMOUT's RTF comes in one
 * call, its text in two (the second empty); EM_STREAMIN's RTF stops at the
 * group's end, its text at an empty read.
 * The RTF read: groups, \fonttbl, \colortbl, \plain, \b \i \ul \ulnone
 * \strike \fN \fsN \cfN \up \dn \protect, \pard \par \ql \qc \qr \qj \li
 * \ri \fi \tx, \tab \line \'xx \~ \_ and the quote and dash symbols;
 * \fN gives the font table's face, charset, family and pitch (the default
 * font keeps the control's pitch: W32RE, Arial from "\fswiss Arial" reads
 * back with 22h); \cfN sets the colour, automatic no more, even entry 0
 * (W32RE: written back as \cf0); Word's bullet group (\*\pn) makes the
 * paragraph's PFN_BULLET; other destinations (\*, \info,
 * \stylesheet, \pict, ...) are skipped. A whole document read: its last
 * paragraph mark is the document's own.
 * UNVERIFIED (not yet observed on 3.1): \ri's and \fcharset's places,
 * \up and \dn written, the size a \plain gives.
 */
#include "re.h"

/* ---- a growing buffer ---- */

typedef struct {
    char *p;
    LONG n, cap;
} BUF;

static void put(BUF *b, const char *s, LONG n)
{
    if (b->n + n + 1 > b->cap) {
        LONG c = (b->n + n + 1) * 2 + 256;
        char *t = re_realloc(b->p, c);
        if (!t)
            return;
        b->p = t;
        b->cap = c;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void puts_(BUF *b, const char *s)
{
    put(b, s, lstrlenA(s));
}

static void putf(BUF *b, const char *f, LONG v)
{
    char t[40];
    wsprintfA(t, f, v);
    puts_(b, t);
}

/* ---- writing ---- */

/** A font of the font table. */
typedef struct {
    char face[LF_FACESIZE];
    BYTE pf, cs;
} FENT;

typedef struct {
    FENT f[64];
    int nf;
    COLORREF c[64];
    int nc;
} TABLES;

static int font_of(TABLES *t, const CHARFORMATA *f)
{
    int i;
    for (i = 0; i < t->nf; i++)
        if (!lstrcmpA(t->f[i].face, f->szFaceName) && t->f[i].pf == f->bPitchAndFamily && t->f[i].cs == f->bCharSet)
            return i;
    if (t->nf == 64)
        return 0;
    lstrcpynA(t->f[t->nf].face, f->szFaceName, LF_FACESIZE);
    t->f[t->nf].pf = f->bPitchAndFamily;
    t->f[t->nf].cs = f->bCharSet;
    return t->nf++;
}

static int color_of(TABLES *t, COLORREF c)
{
    int i;
    for (i = 0; i < t->nc; i++)
        if (t->c[i] == c)
            return i;
    if (t->nc == 64)
        return 0;
    t->c[t->nc] = c;
    return t->nc++;
}

/**
 * @brief The tables: MS Sans Serif and Symbol, then the whole document's
 *        fonts in their order; black, then its colours.
 */
static void tables(RE *e, TABLES *t)
{
    CHARFORMATA f;
    LONG i;
    ZeroMemory(t, sizeof *t);
    ZeroMemory(&f, sizeof f);
    lstrcpyA(f.szFaceName, "MS Sans Serif");
    font_of(t, &f);
    lstrcpyA(f.szFaceName, "Symbol");
    f.bCharSet = SYMBOL_CHARSET;
    font_of(t, &f);
    font_of(t, &e->cfs[e->defcf]);     /* (the default's next, used or not: W32RE) */
    color_of(t, RGB(0, 0, 0));
    for (i = 0; i < e->len; i++) {
        const CHARFORMATA *c = &e->cfs[e->cf[i]];
        font_of(t, c);
        if (!(c->dwEffects & CFE_AUTOCOLOR))
            color_of(t, c->crTextColor);
    }
}

static BOOL tabs_default(const PARAFORMAT *p)
{
    return p->cTabCount == 0 || (p->cTabCount == 1 && p->rgxTabs[0] == 720);
}

/**
 * @brief A static object as RTF's picture (W32RO: 3.1's
 *        {\pict\wmetafile8\picwW\pichH\picwgoalX\pichgoalY, the
 *        HIMETRIC extent and its twips cut down, then the metafile's bytes
 *        in hexadecimal, 39 to a line, each line after a CR LF, and "}").
 *        All GetMetaFileBitsEx gives: 3.1's 192 bytes for a metafile of 146
 *        (its GDI32's answer, the metafile's block).
 */
static void write_pict(BUF *o, REOBJ *b)
{
    HMETAFILE mf = re_obj_metafile(b);
    UINT n = mf ? GetMetaFileBitsEx(mf, 0, 0) : 0, k, all;
    BYTE *bits;
    puts_(o, "{\\pict\\wmetafile8");
    putf(o, "\\picw%ld", b->size.cx);
    putf(o, "\\pich%ld", b->size.cy);
    putf(o, "\\picwgoal%ld", b->size.cx * 1440L / 2540L);
    putf(o, "\\pichgoal%ld", b->size.cy * 1440L / 2540L);
    all = n;
    bits = n ? re_alloc(all) : 0;
    if (bits) {
        GetMetaFileBitsEx(mf, n, bits);
        for (k = 0; k < all; k++) {
            char h[3];
            if (k % 39 == 0)
                puts_(o, "\r\n");
            h[0] = "0123456789ABCDEF"[bits[k] >> 4];
            h[1] = "0123456789ABCDEF"[bits[k] & 15];
            put(o, h, 2);
        }
        re_free(bits);
    }
    puts_(o, "\r\n}");
    if (mf)
        DeleteMetaFile(mf);
}

/**
 * @brief The RTF of a..b (a selection: without the closing paragraph
 *        mark's \par when it is not in it) into b.
 */
static void write_rtf(RE *e, BUF *o, LONG a, LONG b)
{
    TABLES t;
    int i;
    LONG cp;
    WORD lastcf = 0xFFFF, lastpf = 0xFFFF;
    BOOL head = TRUE, bullet = FALSE;
    int sym = 0;
    static const char *const fam[] = { "fnil", "froman", "fswiss", "fmodern", "fscript", "fdecor", "fnil", "fnil" };
    tables(e, &t);
    for (i = 0; i < t.nf; i++)
        if (!lstrcmpA(t.f[i].face, "Symbol"))
            sym = i;
    puts_(o, "{\\rtf1\\ansi\\deff0\\deftab720{\\fonttbl");
    for (i = 0; i < t.nf; i++) {
        putf(o, "{\\f%d", i);
        puts_(o, "\\");
        puts_(o, fam[(t.f[i].pf >> 4) & 7]);
        if (t.f[i].cs)
            putf(o, "\\fcharset%d", t.f[i].cs);
        if (t.f[i].pf & 15)
            putf(o, "\\fprq%d", t.f[i].pf & 15);
        puts_(o, " ");
        puts_(o, t.f[i].face);
        puts_(o, ";}");
    }
    puts_(o, "}\r\n{\\colortbl");
    for (i = 0; i < t.nc; i++) {
        putf(o, "\\red%d", GetRValue(t.c[i]));
        putf(o, "\\green%d", GetGValue(t.c[i]));
        putf(o, "\\blue%d;", GetBValue(t.c[i]));
    }
    puts_(o, "}\r\n\\deflang1033");
    for (cp = a; cp < b; cp++) {
        char ch = e->txt[cp];
        WORD pp = e->pf[cp];
        if (pp != lastpf && (cp == a || e->txt[cp - 1] == '\n')) {
            const PARAFORMAT *p = &e->pfs[pp];
            LONG li = p->dxStartIndent + p->dxOffset, fi = -p->dxOffset;
            puts_(o, "\\pard");
            if (li)
                putf(o, "\\li%ld", li);
            if (p->dxRightIndent)
                putf(o, "\\ri%ld", p->dxRightIndent);
            if (fi)
                putf(o, "\\fi%ld", fi);
            if (p->wAlignment == PFA_CENTER)
                puts_(o, "\\qc");
            else if (p->wAlignment == PFA_RIGHT)
                puts_(o, "\\qr");
            if (!tabs_default(p))
                for (i = 0; i < p->cTabCount; i++)
                    putf(o, "\\tx%ld", p->rgxTabs[i] & 0x00FFFFFF);
            if (p->wNumbering == PFN_BULLET) {
                /* (W32RE: Word's bullet group, the offset as \pnindent) */
                putf(o, "{\\*\\pn\\pnlvlblt\\pnf%d", sym);
                putf(o, "\\pnindent%ld{\\pntxtb\\'b7}}", p->dxOffset);
            }
            lastpf = pp;
            head = TRUE;
        }
        if (ch == '\n')
            continue;
        /* a bulleted paragraph's text starts with the bullet's own group
           (W32RE: {\pntext\f1\'b7\tab} after the run's format) */
        bullet = e->pfs[pp].wNumbering == PFN_BULLET && (cp == a || e->txt[cp - 1] == '\n');
        if (head || e->cf[cp] != lastcf) {
            const CHARFORMATA *f = &e->cfs[e->cf[cp]];
            putf(o, "\\plain\\f%d", font_of(&t, f));
            putf(o, "\\fs%ld", (f->yHeight + 5) / 10);
            if (!(f->dwEffects & CFE_AUTOCOLOR))
                putf(o, "\\cf%d", color_of(&t, f->crTextColor));
            if (f->dwEffects & CFE_BOLD)
                puts_(o, "\\b");
            if (f->dwEffects & CFE_ITALIC)
                puts_(o, "\\i");
            if (f->dwEffects & CFE_UNDERLINE)
                puts_(o, "\\ul");
            if (f->dwEffects & CFE_STRIKEOUT)
                puts_(o, "\\strike");
            if (f->dwEffects & CFE_PROTECTED)
                puts_(o, "\\protect");
            if (f->yOffset > 0)
                putf(o, "\\up%ld", f->yOffset / 10);
            else if (f->yOffset < 0)
                putf(o, "\\dn%ld", -f->yOffset / 10);
            puts_(o, " ");
            lastcf = e->cf[cp];
            head = FALSE;
        }
        if (bullet)
            putf(o, "{\\pntext\\f%d\\'b7\\tab}", sym);
        if (ch == ' ' && e->nobjs && re_obj_at(e, cp) && (re_obj_at(e, cp)->flags & 0x40000000UL)) {
            /* a static object: its picture, the next run's format again */
            write_pict(o, re_obj_at(e, cp));
            head = TRUE;
        } else if (ch == '\r')
            puts_(o, "\r\n\\par ");
        else if (ch == '\t')
            puts_(o, "\\tab ");
        else if (ch == '\\' || ch == '{' || ch == '}') {
            char s[2];
            s[0] = '\\';
            s[1] = ch;
            put(o, s, 2);
        } else if ((BYTE)ch > 127) {
            char s[8];
            wsprintfA(s, "\\'%02x", (BYTE)ch);
            puts_(o, s);
        } else
            put(o, &ch, 1);
    }
    puts_(o, "}\r\n");
    put(o, "", 1);                      /* (the NUL, written and counted) */
}

/**
 * @brief Gives a buffer to an EDITSTREAM's callback (in pieces of 4096).
 * @return the bytes taken
 */
static LONG give(EDITSTREAM *es, const char *p, LONG n)
{
    LONG done = 0;
    while (done < n) {
        LONG k = n - done > 4096 ? 4096 : n - done, got = 0;
        es->dwError = es->pfnCallback(es->dwCookie, (LPBYTE)(p + done), k, &got);
        if (es->dwError || got <= 0)
            break;
        done += got;
    }
    return done;
}

LONG rtf_write(RE *e, EDITSTREAM *es, LONG a, LONG b, BOOL sel)
{
    BUF o;
    LONG r;
    (void)sel;
    ZeroMemory(&o, sizeof o);
    write_rtf(e, &o, a, b);
    r = give(es, o.p, o.n);
    re_free(o.p);
    return r;
}

LONG text_write(RE *e, EDITSTREAM *es, LONG a, LONG b)
{
    LONG r, got = 0;
    if (b > doc_textlen(e))
        b = doc_textlen(e);
    if (a > b)
        a = b;
    r = give(es, e->txt + a, b - a);
    /* (a second call, empty, after an edit: W32RE, text edited after its
       WM_SETTEXT gave two calls, text just set or read in one; UNVERIFIED
       what 3.1 counts) */
    if (!es->dwError && e->edited)
        es->dwError = es->pfnCallback(es->dwCookie, (LPBYTE)e->txt + b, 0, &got);
    return r;
}

HGLOBAL rtf_to_global(RE *e, LONG a, LONG b)
{
    BUF o;
    HGLOBAL g;
    ZeroMemory(&o, sizeof o);
    write_rtf(e, &o, a, b);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, o.n);
    if (g) {
        memcpy(GlobalLock(g), o.p, o.n);
        GlobalUnlock(g);
    }
    re_free(o.p);
    return g;
}

/* ---- reading ---- */

/** The input: an EDITSTREAM's callback, or a string. */
typedef struct {
    EDITSTREAM *es;
    const char *s;
    char buf[4096];
    LONG n, at;
    BOOL eof;
} RIN;

static int get(RIN *in)
{
    if (in->at >= in->n) {
        if (in->eof)
            return -1;
        if (in->s) {
            in->eof = TRUE;
            return -1;
        }
        in->n = 0;
        in->at = 0;
        in->es->dwError = in->es->pfnCallback(in->es->dwCookie, (LPBYTE)in->buf, sizeof in->buf, &in->n);
        if (in->es->dwError || in->n <= 0) {
            in->n = 0;
            in->eof = TRUE;
            return -1;
        }
    }
    return (BYTE)(in->s ? in->s[in->at++] : in->buf[in->at++]);
}

static void unget(RIN *in)
{
    if (in->at > 0)
        in->at--;
}

#define D_TEXT 0
#define D_FONTTBL 1
#define D_COLORTBL 2
#define D_SKIP 3

typedef struct {
    CHARFORMATA cf;
    PARAFORMAT pf;
    int dest;
} STATE;

typedef struct {
    int num;
    char face[LF_FACESIZE];
    BYTE family, pitch, cs;
    BOOL pitchset;
} RFONT;

typedef struct {
    RE *e;
    RIN *in;
    STATE st[64];
    int depth;
    BOOL star;                          /**< a \\* just read: the next word's destination is skipped */
    RFONT fonts[64];
    int nfonts;
    RFONT cur;                          /**< the font being read in the table */
    COLORREF colors[64];
    int ncolors;
    int r, g, b;
    int deff;
    CHARFORMATA plain;
    /* the text read */
    char *t;
    WORD *tc, *tp;
    LONG n, cap, parstart;
} RD;

static void add(RD *d, char c)
{
    if (d->n + 2 > d->cap) {
        LONG cap = d->cap * 2 + 256;
        char *t = re_realloc(d->t, cap);
        WORD *tc = re_realloc(d->tc, cap * sizeof(WORD));
        WORD *tp = re_realloc(d->tp, cap * sizeof(WORD));
        if (t) d->t = t;
        if (tc) d->tc = tc;
        if (tp) d->tp = tp;
        if (!t || !tc || !tp)
            return;
        d->cap = cap;
    }
    d->t[d->n] = c;
    d->tc[d->n] = cf_add(d->e, &d->st[d->depth].cf);
    d->tp[d->n] = 0;
    d->n++;
}

/**
 * @brief Ends a paragraph: CR LF, and the paragraph's format to each of
 *        its characters.
 */
static void par(RD *d)
{
    WORD p;
    LONG i;
    add(d, '\r');
    add(d, '\n');
    p = pf_add(d->e, &d->st[d->depth].pf);
    for (i = d->parstart; i < d->n; i++)
        d->tp[i] = p;
    d->parstart = d->n;
}

static RFONT *rfont(RD *d, int num)
{
    int i;
    for (i = 0; i < d->nfonts; i++)
        if (d->fonts[i].num == num)
            return &d->fonts[i];
    return 0;
}

/**
 * @brief A font of the table into a character format.
 */
static void use_font(RD *d, CHARFORMATA *c, int num)
{
    RFONT *f = rfont(d, num);
    if (!f)
        return;
    lstrcpynA(c->szFaceName, f->face, sizeof c->szFaceName);
    c->bCharSet = f->cs;
    if (num == d->deff && !f->pitchset)
        c->bPitchAndFamily = (BYTE)(f->family | (d->e->cfs[d->e->defcf].bPitchAndFamily & 15));
    else
        c->bPitchAndFamily = (BYTE)(f->family | f->pitch);
}

static void pard(PARAFORMAT *p)
{
    ZeroMemory(p, sizeof *p);
    p->cbSize = sizeof *p;
    p->wAlignment = PFA_LEFT;
}

static BOOL is(const char *w, const char *s)
{
    return !lstrcmpA(w, s);
}

/**
 * @brief A control word with its parameter (has: one was given).
 */
static void word(RD *d, const char *w, LONG v, BOOL has)
{
    STATE *s = &d->st[d->depth];
    CHARFORMATA *c = &s->cf;
    PARAFORMAT *p = &s->pf;
    BOOL on = !has || v != 0;
    if (d->star) {
        /* \\*'s destination skipped, but for Word's bullet (\\pn) */
        d->star = FALSE;
        if (s->dest != D_SKIP && is(w, "pn")) {
            if (d->depth > 0)
                d->st[d->depth - 1].pf.wNumbering = PFN_BULLET;
            s->pf.wNumbering = PFN_BULLET;
        }
        s->dest = D_SKIP;
        return;
    }
    if (s->dest == D_SKIP)
        return;
    if (s->dest == D_FONTTBL) {
        if (is(w, "f")) {
            ZeroMemory(&d->cur, sizeof d->cur);
            d->cur.num = (int)v;
        } else if (is(w, "fnil")) d->cur.family = FF_DONTCARE;
        else if (is(w, "froman")) d->cur.family = FF_ROMAN;
        else if (is(w, "fswiss")) d->cur.family = FF_SWISS;
        else if (is(w, "fmodern")) d->cur.family = FF_MODERN;
        else if (is(w, "fscript")) d->cur.family = FF_SCRIPT;
        else if (is(w, "fdecor")) d->cur.family = FF_DECORATIVE;
        else if (is(w, "fcharset")) d->cur.cs = (BYTE)v;
        else if (is(w, "fprq")) {
            d->cur.pitch = (BYTE)v;
            d->cur.pitchset = TRUE;
        }
        return;
    }
    if (s->dest == D_COLORTBL) {
        if (is(w, "red")) d->r = (int)v;
        else if (is(w, "green")) d->g = (int)v;
        else if (is(w, "blue")) d->b = (int)v;
        return;
    }
    /* destinations */
    if (is(w, "pn")) {
        /* Word's paragraph numbering: a bullet, set on the paragraph the
           group is in (W32RE: {\*\pn\pnlvlblt...} reads back as PFN_BULLET);
           the rest of the group skipped */
        if (d->depth > 0)
            d->st[d->depth - 1].pf.wNumbering = PFN_BULLET;
        s->pf.wNumbering = PFN_BULLET;
        s->dest = D_SKIP;
        return;
    }
    if (is(w, "fonttbl")) { s->dest = D_FONTTBL; return; }
    if (is(w, "colortbl")) { s->dest = D_COLORTBL; d->r = d->g = d->b = -1; return; }
    if (is(w, "info") || is(w, "stylesheet") || is(w, "pict") || is(w, "object") || is(w, "header") ||
        is(w, "footer") || is(w, "headerl") || is(w, "headerr") || is(w, "footerl") || is(w, "footerr") ||
        is(w, "footnote") || is(w, "fldinst") || is(w, "pntext") || is(w, "listtable") ||
        is(w, "listoverridetable") || is(w, "rsidtbl") || is(w, "themedata") || is(w, "latentstyles") ||
        is(w, "xmlnstbl") || is(w, "generator") || is(w, "colorschememapping") || is(w, "datastore") ||
        is(w, "pntxta") || is(w, "pntxtb") || is(w, "bkmkstart") || is(w, "bkmkend")) {
        s->dest = D_SKIP;
        return;
    }
    if (is(w, "deff")) { d->deff = (int)v; return; }
    /* characters */
    if (is(w, "plain")) {
        *c = d->plain;
        use_font(d, c, d->deff);
    }
    else if (is(w, "b")) c->dwEffects = on ? c->dwEffects | CFE_BOLD : c->dwEffects & ~CFE_BOLD;
    else if (is(w, "i")) c->dwEffects = on ? c->dwEffects | CFE_ITALIC : c->dwEffects & ~CFE_ITALIC;
    else if (is(w, "ul") || is(w, "uld") || is(w, "uldb") || is(w, "ulw"))
        c->dwEffects = on ? c->dwEffects | CFE_UNDERLINE : c->dwEffects & ~CFE_UNDERLINE;
    else if (is(w, "ulnone")) c->dwEffects &= ~CFE_UNDERLINE;
    else if (is(w, "strike")) c->dwEffects = on ? c->dwEffects | CFE_STRIKEOUT : c->dwEffects & ~CFE_STRIKEOUT;
    else if (is(w, "protect")) c->dwEffects = on ? c->dwEffects | CFE_PROTECTED : c->dwEffects & ~CFE_PROTECTED;
    else if (is(w, "f")) use_font(d, c, (int)v);
    else if (is(w, "fs")) c->yHeight = (has ? v : 24) * 10;
    else if (is(w, "cf")) {
        c->dwEffects &= ~CFE_AUTOCOLOR;
        c->crTextColor = v >= 0 && v < d->ncolors ? d->colors[v] : 0;
    }
    else if (is(w, "up")) c->yOffset = (has ? v : 6) * 10;
    else if (is(w, "dn")) c->yOffset = -(has ? v : 6) * 10;
    /* paragraphs */
    else if (is(w, "pard")) pard(p);
    else if (is(w, "par")) par(d);
    else if (is(w, "line")) par(d);
    else if (is(w, "ql") || is(w, "qj")) p->wAlignment = PFA_LEFT;
    else if (is(w, "qc")) p->wAlignment = PFA_CENTER;
    else if (is(w, "qr")) p->wAlignment = PFA_RIGHT;
    else if (is(w, "li") || is(w, "fi")) {
        /* (dxStartIndent the first line's, dxOffset the others' from it) */
        LONG li = p->dxStartIndent + p->dxOffset, fi = -p->dxOffset;
        if (is(w, "li"))
            li = v;
        else
            fi = v;
        p->dxStartIndent = li + fi;
        p->dxOffset = -fi;
    }
    else if (is(w, "ri")) p->dxRightIndent = v;
    else if (is(w, "tx") || is(w, "tb")) {
        if (p->cTabCount < MAX_TAB_STOPS)
            p->rgxTabs[p->cTabCount++] = v;
    }
    /* symbols */
    else if (is(w, "tab")) add(d, '\t');
    else if (is(w, "emdash")) add(d, (char)151);
    else if (is(w, "endash")) add(d, (char)150);
    else if (is(w, "lquote")) add(d, (char)145);
    else if (is(w, "rquote")) add(d, (char)146);
    else if (is(w, "ldblquote")) add(d, (char)147);
    else if (is(w, "rdblquote")) add(d, (char)148);
    else if (is(w, "bullet")) add(d, (char)149);
}

static int hexv(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

/**
 * @brief Text in a destination: a font's name, a colour's end, or the
 *        document's.
 */
static void textc(RD *d, char ch)
{
    STATE *s = &d->st[d->depth];
    if (s->dest == D_SKIP)
        return;
    if (s->dest == D_FONTTBL) {
        int n = lstrlenA(d->cur.face);
        if (ch == ';') {
            if (d->nfonts < 64)
                d->fonts[d->nfonts++] = d->cur;
            if (d->cur.num == d->deff)
                use_font(d, &d->plain, d->deff);
        } else if (n < LF_FACESIZE - 1 && !(n == 0 && ch == ' ')) {
            d->cur.face[n] = ch;
            d->cur.face[n + 1] = 0;
        }
        return;
    }
    if (s->dest == D_COLORTBL) {
        if (ch == ';' && d->ncolors < 64) {
            d->colors[d->ncolors++] = d->r < 0 ? 0 : RGB(d->r, d->g, d->b);
            d->r = d->g = d->b = -1;
        }
        return;
    }
    add(d, ch);
}

/**
 * @brief Reads RTF into a..b (a whole document: its last paragraph mark
 *        the document's own).
 * @return the characters read in
 */
static LONG read_rtf(RE *e, RIN *in, LONG a, LONG b, BOOL whole)
{
    RD *d = re_alloc(sizeof *d);
    int c;
    LONG n;
    BOOL ended = FALSE;
    if (!d)
        return 0;
    d->e = e;
    d->in = in;
    /* (the default format without its effects: W32RE, "\\f0\\fs20 One" in a
       control whose default is the bold System font reads as not bold) */
    d->plain = e->cfs[e->defcf];
    d->plain.dwEffects &= CFE_AUTOCOLOR;
    d->st[0].cf = d->plain;
    pard(&d->st[0].pf);
    d->st[0].pf = e->pfs[e->pf[doc_parend(e, a)]];
    while (!ended && (c = get(in)) >= 0) {
        if (c == '{') {
            if (d->depth < 63) {
                d->st[d->depth + 1] = d->st[d->depth];
                d->depth++;
            }
        } else if (c == '}') {
            if (d->depth == 1)
                ended = TRUE;
            if (d->depth > 0) {
                /* the paragraph format lives on past a group's end */
                PARAFORMAT p = d->st[d->depth].pf;
                d->depth--;
                if (d->st[d->depth].dest == D_TEXT && d->st[d->depth + 1].dest == D_TEXT)
                    d->st[d->depth].pf = p;
            }
        } else if (c == '\\') {
            char w[32];
            int k = 0;
            LONG v = 0;
            BOOL has = FALSE, neg = FALSE;
            c = get(in);
            if (c < 0)
                break;
            if (c == '\'') {
                int h1 = get(in), h2 = get(in);
                textc(d, (char)(hexv(h1) * 16 + hexv(h2)));
                continue;
            }
            if (c == '*') {
                d->star = TRUE;
                continue;
            }
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
                if (c == '~')
                    textc(d, (char)160);
                else if (c == '_')
                    textc(d, '-');
                else if (c == '\\' || c == '{' || c == '}')
                    textc(d, (char)c);
                else if (c == '\r' || c == '\n')
                    word(d, "par", 0, FALSE);
                continue;
            }
            while ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
                if (k < 31)
                    w[k++] = (char)c;
                c = get(in);
            }
            w[k] = 0;
            if (c == '-') {
                neg = TRUE;
                c = get(in);
            }
            while (c >= '0' && c <= '9') {
                v = v * 10 + (c - '0');
                has = TRUE;
                c = get(in);
            }
            if (neg)
                v = -v;
            if (c != ' ' && c >= 0)
                unget(in);
            word(d, w, v, has);
        } else if (c == '\r' || c == '\n') {
            /* (line breaks in RTF are nothing) */
        } else
            textc(d, (char)c);
    }
    /* the last paragraph's format; a whole document's last mark its own */
    {
        WORD p = pf_add(e, &d->st[d->depth].pf);
        LONG i;
        for (i = d->parstart; i < d->n; i++)
            d->tp[i] = p;
        if (whole && d->n >= 2 && d->t[d->n - 1] == '\n' && d->t[d->n - 2] == '\r') {
            d->n -= 2;
            e->cf[e->len - 2] = e->cf[e->len - 1] = d->tc[d->n];
            e->pf[e->len - 2] = e->pf[e->len - 1] = d->tp[d->n];
        } else if (whole && d->n == d->parstart) {
            e->pf[e->len - 2] = e->pf[e->len - 1] = p;
        }
    }
    n = d->n;
    doc_replace(e, a, b, d->t ? d->t : "", n, d->tc, d->tp, 0, FALSE, FALSE);
    re_free(d->t);
    re_free(d->tc);
    re_free(d->tp);
    re_free(d);
    return n;
}

LONG rtf_read(RE *e, EDITSTREAM *es, LONG a, LONG b)
{
    RIN *in = re_alloc(sizeof *in);
    LONG r;
    if (!in)
        return 0;
    in->es = es;
    r = read_rtf(e, in, a, b, a == 0 && b >= doc_textlen(e));
    re_free(in);
    return r;
}

LONG rtf_from_string(RE *e, const char *s, LONG a, LONG b)
{
    RIN in;
    ZeroMemory(&in, sizeof in);
    in.s = s;
    in.n = lstrlenA(s);
    return read_rtf(e, &in, a, b, FALSE);
}

/**
 * @brief Reads plain text into a..b, in the insertion point's format.
 * @return the characters read
 */
LONG text_read(RE *e, EDITSTREAM *es, LONG a, LONG b)
{
    BUF o;
    char buf[4096];
    LONG n, total = 0;
    WORD cf = doc_inscf(e);
    ZeroMemory(&o, sizeof o);
    for (;;) {
        n = 0;
        es->dwError = es->pfnCallback(es->dwCookie, (LPBYTE)buf, sizeof buf, &n);
        if (es->dwError || n <= 0)
            break;
        put(&o, buf, n);
        total += n;
    }
    doc_replace(e, a, b, o.p ? o.p : "", o.n, 0, 0, cf, FALSE, FALSE);
    re_free(o.p);
    return total;
}
